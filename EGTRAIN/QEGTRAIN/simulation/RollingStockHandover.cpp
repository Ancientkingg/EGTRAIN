#include "simulation/RollingStockHandover.h"

#include "scene/SignallingLevel.h"
#include "simulation/RunOutputFile.h"
#include "simulation/Signalling.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"
#include "util/TimeFormat.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <list>
#include <limits>
#include <string_view>

namespace {
// Why the pending handover can no longer be done; empty while it can.
std::string dissolveReason(const SimulationRun& run, const RollingStockHandover& handover) {
	for (std::size_t k = 0; k < handover.predecessors.size(); ++k) {
		const Train& predecessor = run.trains[static_cast<std::size_t>(handover.predecessors[k])];
		if (predecessor.OutOfSimulation)
			return "train " + predecessor.trainDescription + " does not run";
		if (predecessor.runEndStop != handover.predecessorStops[k])
			return "train " + predecessor.trainDescription + " ends its run before "
				+ predecessor.Stations[static_cast<std::size_t>(handover.predecessorStops[k])].stationName;
		if (predecessor.runEndStandUntil > 0.0)
			return "train " + predecessor.trainDescription + " has broken down";
	}
	for (const int index : handover.successors) {
		const Train& successor = run.trains[static_cast<std::size_t>(index)];
		if (successor.OutOfSimulation)
			return "train " + successor.trainDescription + " does not run";
	}
	return {};
}

// True when every predecessor stands at its stop in step t with its dwell over, as serviceStopStep would let it leave there, and no
// breakdown holds it.
bool handoverDue(const SimulationRun& run, const RollingStockHandover& handover, int t) {
	for (std::size_t k = 0; k < handover.predecessors.size(); ++k) {
		const Train& predecessor = run.trains[static_cast<std::size_t>(handover.predecessors[k])];
		const int stop = handover.predecessorStops[k];
		if (!predecessor.CanEnter || !predecessor.StoppedForServiceStop || predecessor.serviceStopOf(predecessor.CurrentServiceStop) != stop
			|| t - predecessor.stop <= predecessor.Stations[static_cast<std::size_t>(stop)].StopTime
			|| Incident_Holds_Train(run, predecessor.trainDescription, t))
			return false;
	}
	return true;
}

// The text "A-1, B-2" of the trains with these indices.
std::string trainsText(const SimulationRun& run, const std::vector<int>& indices) {
	std::string text;
	for (const int index : indices)
		text += (text.empty() ? "" : ", ") + run.trains[static_cast<std::size_t>(index)].trainDescription;
	return text;
}

// The station where the first predecessor of handover hands over.
const std::string& handoverStation(const SimulationRun& run, const RollingStockHandover& handover) {
	const Train& predecessor = run.trains[static_cast<std::size_t>(handover.predecessors.front())];
	return predecessor.Stations[static_cast<std::size_t>(handover.predecessorStops.front())].stationName;
}

// True when id is in ids.
bool containsId(const std::vector<std::string>& ids, const std::string& id) {
	return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// Appends id to ids when it is not already present.
void appendUniqueId(std::vector<std::string>& ids, const std::string& id) {
	if (!containsId(ids, id))
		ids.push_back(id);
}

// The IDs of section and every section directly kept occupied with it: its own IDConnectedBS and any base section whose
// IDConnectedBS lists section.
std::vector<std::string> occupiedWithSection(const SimulationRun& run, const Section& section) {
	std::vector<std::string> ids{section.ID};
	for (int c = 0; c < section.N_ConnectedBS; ++c)
		appendUniqueId(ids, section.IDConnectedBS[c]);
	for (int i = 0; i < run.infra.numBlocks; ++i) {
		const Section& candidate = run.infra.sections[static_cast<std::size_t>(i)];
		if (std::find(candidate.IDConnectedBS, candidate.IDConnectedBS + candidate.N_ConnectedBS, section.ID)
			!= candidate.IDConnectedBS + candidate.N_ConnectedBS)
			appendUniqueId(ids, candidate.ID);
	}
	return ids;
}

// The index of the section of route that holds metres, or -1.
int sectionIndexAt(const Route& route, double metres) {
	for (int h = 0; h < route.N_Block_Sections; ++h) {
		const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		if (metres >= section.start_node.X * 1000 && metres < section.end_node.X * 1000)
			return h;
	}
	return -1;
}

// True when the first arc (first) or the last one of the two sections, of routes in one direction, begins or ends at the same place, as
// for a switch section and the block that it lies on. That place need not be a node of the scene.
bool shareEnd(const Section& one, const Section& other, bool first) {
	if (one.ID == other.ID)
		return true;
	if (one.total_arcs < 1 || other.total_arcs < 1)
		return false;
	const auto arc = [first](const Section& section) -> const std::string& {
		return section.arcs_in_signalling_block_section[first ? 0 : static_cast<std::size_t>(section.total_arcs - 1)].sceneArcId;
	};
	const double apart = first ? one.GeoXBegNode - other.GeoXBegNode : one.GeoXEndNode - other.GeoXEndNode;
	return !arc(one).empty() && arc(one) == arc(other) && std::abs(apart) < 0.001;
}

// For the train other, with its head at otherHead (m) on its route, and place (m) on route, when both routes run in one direction: whether
// the head is behind place, where one of the routes leads over both. Empty when the two are on different tracks.
std::optional<bool> behindOnTrack(const SimulationRun& run, const Route& route, double place, const Train& other, double otherHead) {
	const Route& otherRoute = run.infra.routes[static_cast<std::size_t>(other.indexOfRoute)];
	if (const auto placeAhead = placeOnRoute(route, otherRoute, place))
		return otherHead < *placeAhead;
	if (const auto headOnRoute = placeOnRoute(otherRoute, route, otherHead))
		return *headOnRoute < place;
	return std::nullopt;
}

// True when the train other runs in step, on another track than that at place (m) on route. It can then be past the last place where it
// stops before the switch between the two.
bool runsBeside(const SimulationRun& run, const Route& route, double place, const Train& other, std::size_t step) {
	return other.instant_train_speed[step] != 0 && !behindOnTrack(run, route, place, other, other.instant_spatial_position[step]);
}

// True when the train other, with its head at otherHead (m) on its route, runs behind place (m) on route: in the same direction, on the
// same track or on one that joins or leaves it at a switch, and there further back from the place where the sections of the two begin or
// end together.
bool runsBehind(const SimulationRun& run, const Route& route, double place, const Train& other, double otherHead) {
	const Route& otherRoute = run.infra.routes[static_cast<std::size_t>(other.indexOfRoute)];
	const int index = sectionIndexAt(route, place);
	const int otherIndex = sectionIndexAt(otherRoute, otherHead);
	if (index < 0 || otherIndex < 0 || otherRoute.reversed_direction != route.reversed_direction)
		return false;
	if (const auto behind = behindOnTrack(run, route, place, other, otherHead))
		return *behind;
	const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(index)];
	const Section& otherSection = otherRoute.sequence_of_block_sections[static_cast<std::size_t>(otherIndex)];
	return (shareEnd(section, otherSection, false) && otherSection.end_node.X * 1000 - otherHead > section.end_node.X * 1000 - place)
		|| (shareEnd(section, otherSection, true) && otherHead - otherSection.start_node.X * 1000 < place - section.start_node.X * 1000);
}

// True when the train other, with its head at otherHead (m) on its route after step, does not come in the way of successor where that
// starts: it stands waiting for one of the trains that leave, or it runs in the same direction and is behind successor on the same track
// or, from another track, behind one of the trains that leave. Any other train on another track can reach the switch at the same time as
// successor.
bool staysBehind(const SimulationRun& run, const RollingStockHandover& handover, const Train& successor, const Train& other, double otherHead,
	std::size_t step) {
	const Route& route = run.infra.routes[static_cast<std::size_t>(successor.indexOfRoute)];
	const bool reversed = run.infra.routes[static_cast<std::size_t>(other.indexOfRoute)].reversed_direction;
	const bool waits = waitsFor(run, other, step, [&](const Train& train) {
		return std::find(handover.predecessors.begin(), handover.predecessors.end(), static_cast<int>(&train - run.trains.data())) != handover.predecessors.end();
	});
	if (reversed != route.reversed_direction)
		return waits;
	// A train of a join lets one that runs up behind it pass first, unless a train that it joins stands ahead or, as below, is ahead of
	// that one: it would else keep the two trains of the join apart for good.
	const bool startsForJoin = successor.continuesIn >= 0 && &run.handovers[static_cast<std::size_t>(successor.continuesIn)] == &handover;
	const auto behind = behindOnTrack(run, route, successor.Start_Node_X * 1000 - successor.train_length, other, otherHead);
	if (behind && (!*behind || !startsForJoin || successor.joinApproachClear))
		return *behind;
	return waits || std::any_of(handover.predecessors.begin(), handover.predecessors.end(), [&](int index) {
		const Train& leaving = run.trains[static_cast<std::size_t>(index)];
		const Route& leavingRoute = run.infra.routes[static_cast<std::size_t>(leaving.indexOfRoute)];
		return leaving.CanEnter && leavingRoute.reversed_direction == reversed
			&& behindOnTrack(run, leavingRoute, leaving.instant_spatial_position[step] - leaving.train_length, other, otherHead).value_or(false);
	});
}

// True when section is free of every bystander train, active incident and opposing single-track hold, so that its occupation
// comes only from the handover's predecessors through a connected section. A predecessor of a join that still runs up over another track
// than that of successor counts as a bystander (runsBeside). At levels 3 and 4 a train that stays behind successor (staysBehind) does
// not count: it waits until successor has left. At the other levels no train waits on such a section.
bool connectedSectionHeldOnlyByHandover(SimulationRun& run, const RollingStockHandover& handover, const Train& successor,
	const Section& section, const std::vector<std::string>& related, int step) {
	const auto previous = static_cast<std::size_t>(step - 1);
	const Route& route = run.infra.routes[static_cast<std::size_t>(successor.indexOfRoute)];
	const auto member = [&handover](int index) {
		return std::find(handover.predecessors.begin(), handover.predecessors.end(), index) != handover.predecessors.end()
			|| std::find(handover.successors.begin(), handover.successors.end(), index) != handover.successors.end();
	};
	for (std::size_t index = 0; index < run.trains.size(); ++index) {
		const Train& other = run.trains[index];
		if (!other.CanEnter || other.OutOfSimulation || other.indexOfRoute < 0 || previous >= other.instant_spatial_position.size())
			continue;
		const double otherHead = other.instant_spatial_position[previous];
		const bool isMember = member(static_cast<int>(index));
		if (isMember && !runsBeside(run, route, successor.Start_Node_X * 1000, other, previous))
			continue;
		const std::vector<std::string> under =
			routeSectionsUnder(run.infra.routes[static_cast<std::size_t>(other.indexOfRoute)], otherHead, other.train_length);
		if (std::any_of(under.begin(), under.end(), [&related](const std::string& id) { return containsId(related, id); })
			&& (isMember || !isMovingBlockLevel(section.SignallingLevel) || !staysBehind(run, handover, successor, other, otherHead, previous)))
			return false;
	}
	for (const MovementAuthority& authority : run.etcsMa)
		if (authority.type == AuthorityKind::SignalFailure && authority.TrainInfo.NextSectionID == section.ID
			&& successor.obeysAuthority(authority)
			&& !singleTrackHeldOnlyByPredecessors(run, successor, authority.TrainInfo.trainDescription, step))
			return false;
	for (const SimulationIncident& incident : run.incidents) {
		if ((incident.type != IncidentType::SignalFailure && incident.type != IncidentType::TrackClosure)
			|| step < incident.startSeconds)
			continue;
		const bool hasEnd = incident.hasEndSeconds || incident.endSeconds != 0.0;
		if (hasEnd && step > incident.endSeconds)
			continue;
		if (containsId(incident.resolvedSectionIDs, section.ID))
			return false;
	}
	const int direction = route.reversed_direction ? -1 : 1;
	for (std::size_t l = 0; l < run.infra.singleTrackHeld.size(); ++l) {
		if (run.infra.singleTrackHeld[l] == 0 || run.infra.singleTrackHeld[l] == direction)
			continue;
		const SingleTrackZone& zone = singleTrackZone(run, l, successor.indexOfRoute);
		if (containsId(zone.sectionIDs, section.ID) && !singleTrackHeldOnlyByPredecessors(run, successor, l, step))
			return false;
	}
	return true;
}

// True when the body of a train whose head is at headMetres on the route of section and that is lengthMetres long is on section.
bool bodyOnSection(const Section& section, double headMetres, double lengthMetres) {
	return section.end_node.X * 1000 > headMetres - lengthMetres && section.start_node.X * 1000 <= headMetres;
}

// The state of handover as RollingStockHandovers.txt gives it: "done", "pending" or "dissolved: " with the reason.
std::string stateText(const RollingStockHandover& handover) {
	switch (handover.state) {
		case RollingStockHandover::State::Done: return "done";
		case RollingStockHandover::State::Pending: return "pending";
		case RollingStockHandover::State::Dissolved: break;
	}
	return "dissolved: " + handover.reason;
}
} // namespace

bool isPendingHandover(const SimulationRun& run, int handover) {
	return handover >= 0 && run.handovers[static_cast<std::size_t>(handover)].state == RollingStockHandover::State::Pending;
}

bool waitsToBeFormed(const SimulationRun& run, const Train& train) {
	return !train.CanEnter && (train.dormant() || isPendingHandover(run, train.formedIn));
}

std::vector<int> laterTrains(const SimulationRun& run, const Train& train, int except) {
	std::vector<int> trains;
	std::vector<int> handovers; // each listed once, so that a cycle ends the walk
	const auto follow = [&](int handover) {
		if (handover != except && isPendingHandover(run, handover) && std::find(handovers.begin(), handovers.end(), handover) == handovers.end())
			handovers.push_back(handover);
	};
	follow(train.continuesIn);
	for (std::size_t h = 0; h < handovers.size(); ++h)
		for (const int successor : run.handovers[static_cast<std::size_t>(handovers[h])].successors) {
			trains.push_back(successor);
			follow(run.trains[static_cast<std::size_t>(successor)].continuesIn);
		}
	return trains;
}

std::vector<std::string> routeSectionsUnder(const Route& route, double headMetres, double lengthMetres) {
	std::vector<std::string> ids;
	for (int h = 0; h < route.N_Block_Sections; ++h) {
		const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		if (bodyOnSection(section, headMetres, lengthMetres))
			ids.push_back(section.ID);
	}
	return ids;
}

std::vector<std::string> conflictingSectionIds(const SimulationRun& run, const Section& section) {
	std::vector<std::string> ids = occupiedWithSection(run, section);
	for (int i = 0; i < run.infra.numBlocks; ++i) {
		const Section& candidate = run.infra.sections[static_cast<std::size_t>(i)];
		if (std::find(candidate.IDConnectedBS, candidate.IDConnectedBS + candidate.N_ConnectedBS, section.ID)
			== candidate.IDConnectedBS + candidate.N_ConnectedBS)
			continue;
		for (int c = 0; c < candidate.N_ConnectedBS; ++c)
			appendUniqueId(ids, candidate.IDConnectedBS[c]);
	}
	return ids;
}

bool waitsFor(const SimulationRun& run, const Train& train, std::size_t step, const std::function<bool(const Train&)>& awaited) {
	const Train* waiting = &train;
	for (std::size_t count = 0; waiting && count < run.trains.size(); ++count) {
		const MovementAuthority* const authority = step < waiting->instant_train_speed.size() && waiting->instant_train_speed[step] == 0
			? waiting->authorityWaitedAt(waiting->instant_spatial_position[step], run.settings.endOfAuthorityMarginM)
			: nullptr;
		waiting = authority ? run.trainNamed(authority->TrainInfo.trainDescription) : nullptr;
		if (waiting && awaited(*waiting))
			return true;
	}
	return false;
}

std::optional<double> placeOnRoute(const Route& route, const Route& onto, double metres) {
	static constexpr double kPositionToleranceM = 1e-6;
	const auto sharesArc = [](const Section& from, double fromMetres, const Section& to, double toMetres) {
		const std::size_t fromCount = std::min(static_cast<std::size_t>(from.total_arcs), from.arcs_in_signalling_block_section.size());
		const std::size_t toCount = std::min(static_cast<std::size_t>(to.total_arcs), to.arcs_in_signalling_block_section.size());
		for (std::size_t sourceIndex = 0; sourceIndex < fromCount; ++sourceIndex) {
			const Arc& source = from.arcs_in_signalling_block_section[sourceIndex];
			if (!source.sceneArcId.empty() && fromMetres >= source.startNode.X * 1000 - kPositionToleranceM
				&& fromMetres <= source.endNode.X * 1000 + kPositionToleranceM)
				for (std::size_t targetIndex = 0; targetIndex < toCount; ++targetIndex) {
					const Arc& target = to.arcs_in_signalling_block_section[targetIndex];
					if (source.sceneArcId == target.sceneArcId && toMetres >= target.startNode.X * 1000 - kPositionToleranceM
						&& toMetres <= target.endNode.X * 1000 + kPositionToleranceM)
						return true;
				}
		}
		return false;
	};
	for (int a = 0; a < route.N_Block_Sections; ++a) {
		const Section& from = route.sequence_of_block_sections[static_cast<std::size_t>(a)];
		if (metres < from.start_node.X * 1000 - kPositionToleranceM
			|| metres > from.end_node.X * 1000 + kPositionToleranceM)
			continue;
		const double portion = metres - from.start_node.X * 1000;
		const double sceneMetres = from.GeoXBegNode + (route.reversed_direction ? -portion : portion);
		for (int l = 0; l < onto.N_Block_Sections; ++l) {
			const Section& to = onto.sequence_of_block_sections[static_cast<std::size_t>(l)];
			const double low = std::min(to.GeoXBegNode, to.GeoXEndNode);
			const double high = std::max(to.GeoXBegNode, to.GeoXEndNode);
			if (sceneMetres < low - kPositionToleranceM || sceneMetres > high + kPositionToleranceM)
				continue;
			const double mapped = std::clamp(
				to.start_node.X * 1000 + (onto.reversed_direction ? to.GeoXBegNode - sceneMetres : sceneMetres - to.GeoXBegNode),
				to.start_node.X * 1000, to.end_node.X * 1000);
			// A switch section can wrap the same physical arc in a different section ID.
			if (to.ID == from.ID || sharesArc(from, metres, to, mapped))
				return mapped;
		}
	}
	return std::nullopt;
}

bool singleTrackHeldOnlyByPredecessors(SimulationRun& run, const Train& train, const std::string& authorityDescription, int step) {
	if (authorityDescription.rfind(kSingleTrackAuthorityPrefix, 0) != 0)
		return false;
	const auto& limits = run.infra.singleTrackLimits;
	const auto limit = std::find_if(limits.begin(), limits.end(),
		[&authorityDescription](const auto& candidate) { return kSingleTrackAuthorityPrefix + std::get<0>(candidate) == authorityDescription; });
	return limit != limits.end() && singleTrackHeldOnlyByPredecessors(run, train, static_cast<std::size_t>(limit - limits.begin()), step);
}

bool singleTrackHeldOnlyByPredecessors(SimulationRun& run, const Train& train, std::size_t l, int step) {
	if (!isPendingHandover(run, train.formedIn) || step <= 0)
		return false;
	const RollingStockHandover& handover = run.handovers[static_cast<std::size_t>(train.formedIn)];
	// The other successors of a split take the place of the predecessors with this train.
	const auto bystander = [&handover](int index) {
		return std::find(handover.predecessors.begin(), handover.predecessors.end(), index) == handover.predecessors.end()
			&& std::find(handover.successors.begin(), handover.successors.end(), index) == handover.successors.end();
	};
	if (l < run.infra.singleTrackReservations.size())
		for (const SingleTrackReservation& reservation : run.infra.singleTrackReservations[l])
			if (bystander(reservation.trainIndex))
				return false;
	// Nor a train of the other direction that stands on the way out of the zone toward the route of this train, or cannot stop
	// before it any more: the zone would close in front of it while this train still has to leave the zone over it.
	const std::size_t slot = l * run.infra.routes.size() + static_cast<std::size_t>(train.indexOfRoute);
	if (train.indexOfRoute >= 0 && slot < run.infra.singleTrackWayOutTrains.size())
		for (const int index : run.infra.singleTrackWayOutTrains[slot])
			if (bystander(index))
				return false;
	// The positions as the single-track rule sees them (updateSingleTrackLocks): as late as the signalling delay.
	const int seen = step - 1 - static_cast<int>(run.signallingDelay / timestep);
	for (std::size_t k = 0; k < run.trains.size(); ++k) {
		const Train& other = run.trains[k];
		if (!bystander(static_cast<int>(k)) || !other.CanEnter || other.OutOfSimulation || other.indexOfRoute < 0 || seen < 0
			|| static_cast<std::size_t>(seen) >= other.instant_spatial_position.size())
			continue;
		const double head = other.instant_spatial_position[static_cast<std::size_t>(seen)];
		for (const auto& interval : singleTrackZone(run, l, other.indexOfRoute).intervals)
			if (interval.first <= head && head - other.train_length < interval.second)
				return false;
	}
	return true;
}

void applyRollingStockHandovers(SimulationRun& run, int t) {
	if (t <= 0)
		return;
	for (std::size_t index = 0; index < run.handovers.size(); ++index) {
		RollingStockHandover& handover = run.handovers[index];
		if (handover.state != RollingStockHandover::State::Pending)
			continue;
		const std::string reason = dissolveReason(run, handover);
		if (!reason.empty()) {
			dissolveRollingStockHandover(run, static_cast<int>(index), t, reason);
			continue;
		}
		if (!handoverDue(run, handover, t))
			continue;
		const Train& arriving = run.trains[static_cast<std::size_t>(handover.predecessors.front())];
		const Route& arrivingRoute = run.infra.routes[static_cast<std::size_t>(arriving.indexOfRoute)];
		const Train& leaving = run.trains[static_cast<std::size_t>(handover.successors.front())];
		if ((handover.isSplit() || handover.isJoin())
			&& arrivingRoute.reversed_direction != run.infra.routes[static_cast<std::size_t>(leaving.indexOfRoute)].reversed_direction) {
			// The arriving trains no longer move, so a successor that cannot stand where they stand never will, and the split or join
			// is dissolved. The builder checked the planned stand, and a closing train of a join can stop a few metres short of it.
			double behind = 0.0;
			std::vector<double> mappedHeads;
			mappedHeads.reserve(handover.successors.size());
			std::string unmapped;
			for (const int indexOfSuccessor : handover.successors) {
				const Train& successor = run.trains[static_cast<std::size_t>(indexOfSuccessor)];
				const Route& route = run.infra.routes[static_cast<std::size_t>(successor.indexOfRoute)];
				double head = -std::numeric_limits<double>::infinity();
				for (const int indexOfPredecessor : handover.predecessors) {
					const Train& predecessor = run.trains[static_cast<std::size_t>(indexOfPredecessor)];
					const auto mapped = placeOnRoute(run.infra.routes[static_cast<std::size_t>(predecessor.indexOfRoute)], route,
						predecessor.instant_spatial_position[static_cast<std::size_t>(t - 1)] - predecessor.train_length + behind);
					if (!mapped) {
						unmapped = "train " + predecessor.trainDescription + " does not stand on the route of train " + successor.trainDescription;
						break;
					}
					head = std::max(head, *mapped);
				}
				if (unmapped.empty() && (head - successor.train_length < route.x_of_start_node * 1000 || head >= route.x_of_end_node * 1000))
					unmapped = "the route of train " + successor.trainDescription + " does not cover its standing position";
				if (!unmapped.empty())
					break;
				mappedHeads.push_back(head);
				behind += successor.train_length;
			}
			if (!unmapped.empty()) {
				dissolveRollingStockHandover(run, static_cast<int>(index), t, unmapped);
				continue;
			}
			for (std::size_t k = 0; k < handover.successors.size(); ++k) {
				Train& successor = run.trains[static_cast<std::size_t>(handover.successors[k])];
				const int ahead = successor.partAhead;
				successor.startAtStop(successor.runStartStop,
					successor.Stations[static_cast<std::size_t>(successor.runStartStop)].X * 1000 - kStopHoldbackM - mappedHeads[k]);
				successor.partAhead = ahead;
				successor.instant_spatial_position[static_cast<std::size_t>(t - 1)] = successor.Start_Node_X * 1000;
			}
		}
		// The successors may enter on the sections under the predecessors, which the step before still occupied, and on any
		// connected switch section whose occupation comes solely from those predecessors.
		std::vector<std::string> directHeld;
		for (const int p : handover.predecessors) {
			const Train& predecessor = run.trains[static_cast<std::size_t>(p)];
			const std::vector<std::string> under = routeSectionsUnder(run.infra.routes[static_cast<std::size_t>(predecessor.indexOfRoute)],
				predecessor.instant_spatial_position[static_cast<std::size_t>(t - 1)], predecessor.train_length);
			for (const std::string& id : under)
				appendUniqueId(directHeld, id);
		}
		std::vector<std::string> held = directHeld;
		for (const int s : handover.successors) {
			const Train& successor = run.trains[static_cast<std::size_t>(s)];
			const Route& route = run.infra.routes[static_cast<std::size_t>(successor.indexOfRoute)];
			const double head = successor.Start_Node_X * 1000;
			for (int h = 0; h < route.N_Block_Sections; ++h) {
				const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
				if (section.end_node.X * 1000 <= head - successor.train_length || section.start_node.X * 1000 > head
					|| containsId(held, section.ID))
					continue;
				const std::vector<std::string> related = conflictingSectionIds(run, section);
				const bool connectedToPredecessor = std::any_of(related.begin(), related.end(),
					[&directHeld](const std::string& id) { return containsId(directHeld, id); });
				if (connectedToPredecessor && connectedSectionHeldOnlyByHandover(run, handover, successor, section, related, t))
					held.push_back(section.ID);
			}
		}
		// The successors enter now, however late their own entry, and stand at their first stop until they may leave there. Either all
		// of them enter or none does: those that entered are rolled back when another one cannot.
		const std::list<std::string> occupiedBefore = run.blocksOccupied;
		std::vector<double> entries;
		bool entered = true;
		for (std::size_t k = 0; entered && k < handover.successors.size(); ++k) {
			Train& successor = run.trains[static_cast<std::size_t>(handover.successors[k])];
			entries.push_back(successor.departure_time);
			successor.departure_time = std::min(successor.departure_time, static_cast<double>(t));
			successor.takeoverSectionIds = held;
			successor.checkEntrance(t, run.infra.routes[static_cast<std::size_t>(successor.indexOfRoute)].sequence_of_block_sections.data());
			successor.takeoverSectionIds.clear();
			entered = successor.CanEnter;
		}
		if (!entered) {
			for (std::size_t k = 0; k < entries.size(); ++k) {
				Train& successor = run.trains[static_cast<std::size_t>(handover.successors[k])];
				successor.departure_time = entries[k];
				successor.CanEnter = false;
				successor.counter2 = 0;
			}
			run.blocksOccupied = occupiedBefore;
			continue;
		}
		// The predecessors leave. The sections that a successor stands on stay occupied: it holds them at the end of this step.
		double arrival = 0.0;
		for (std::size_t k = 0; k < handover.predecessors.size(); ++k) {
			Train& predecessor = run.trains[static_cast<std::size_t>(handover.predecessors[k])];
			// The stand starts in the step after the train came to a stand, which the results give as its arrival.
			arrival = std::max(arrival, predecessor.StationStandStarts[handover.predecessorStops[k]] - timestep);
			predecessor.leaveNetworkAtStop(t);
		}
		for (const int s : handover.successors)
			run.trains[static_cast<std::size_t>(s)].departureNotBefore = arrival + handover.minTurnaroundSeconds;
		handover.arrivalSeconds = arrival;
		handover.state = RollingStockHandover::State::Done;
		handover.step = t;
		const char* const becomes = handover.isSplit() ? " splits into trains " : handover.isJoin() ? " join as train "
																									: " continues as train ";
		EG_LOG(SimEvents, Info) << "At time instant " << t << (handover.isJoin() ? " trains " : " train ") << trainsText(run, handover.predecessors)
								<< becomes << trainsText(run, handover.successors) << " at " << handoverStation(run, handover)
								<< ", ready to leave at " << arrival + handover.minTurnaroundSeconds << "\n";
	}
}

namespace {
// The part of a scene arc between two places in the scene (m).
struct ArcPart {
	std::string_view arc;
	double low = 0, high = 0;
};

// The track that a route leads over between two places on it. A connection between two tracks is no scene arc and has its nodes only.
struct Way {
	std::vector<ArcPart> parts;
	std::vector<std::string_view> nodes; // the scene nodes between the two places
};

// The way of route between two places on it (m). With fixedBlockNodes, it leaves out the nodes in sections at levels 3 and 4, where a train
// sees the others at the switches.
Way wayBetween(const Route& route, double from, double to, bool fixedBlockNodes = false) {
	Way way;
	for (int h = 0; h < route.N_Block_Sections; ++h) {
		const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		const double start = section.start_node.X * 1000;
		const bool nodesCount = !fixedBlockNodes || !isMovingBlockLevel(section.SignallingLevel);
		for (std::size_t a = 0; a < static_cast<std::size_t>(section.total_arcs); ++a) {
			const Arc& arc = section.arcs_in_signalling_block_section[a];
			const double first = std::max(arc.startNode.X * 1000, from);
			const double last = std::min(arc.endNode.X * 1000, to);
			if (first >= last)
				continue;
			for (const Node* const node : {&arc.startNode, &arc.endNode})
				if (nodesCount && !node->sceneNodeId.empty() && node->X * 1000 > from && node->X * 1000 < to)
					way.nodes.push_back(node->sceneNodeId.str());
			if (arc.sceneArcId.empty())
				continue;
			if (route.reversed_direction)
				way.parts.push_back({arc.sceneArcId.str(), section.GeoXBegNode - (last - start), section.GeoXBegNode - (first - start)});
			else
				way.parts.push_back({arc.sceneArcId.str(), section.GeoXBegNode + first - start, section.GeoXBegNode + last - start});
		}
	}
	return way;
}

// True when a part of the two ways is the same track, or when they meet at a node, as where a train crosses a track over two switches.
bool meet(const Way& way, const Way& other) {
	return std::any_of(way.parts.begin(), way.parts.end(), [&other](const ArcPart& part) {
		return std::any_of(other.parts.begin(), other.parts.end(),
			[&part](const ArcPart& crossed) { return part.arc == crossed.arc && part.low < crossed.high && crossed.low < part.high; });
	}) || std::find_first_of(way.nodes.begin(), way.nodes.end(), other.nodes.begin(), other.nodes.end()) != way.nodes.end();
}

// The track on which train starts, up to its head and with a node right at it.
Way startWay(const SimulationRun& run, const Train& train) {
	const double head = train.Start_Node_X * 1000;
	return wayBetween(run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)], head - train.train_length, head + 2 * kStopHoldbackM);
}

// How far other gets from a place on its route before join is made (m): to the end of its run, or to a train of the join ahead of it. One
// of the same direction counts where it stops for the join, unless that is off the way of other. One that comes toward other counts where
// it is now, also when the two can pass in a loop: such a line needs a single-track restriction.
double reachBeforeJoin(const SimulationRun& run, const RollingStockHandover& join, const Train& other, double from, std::size_t step) {
	const Route& route = run.infra.routes[static_cast<std::size_t>(other.indexOfRoute)];
	double reach = other.runEndRouteMetres();
	for (std::size_t k = 0; k < join.predecessors.size(); ++k) {
		const Train& partner = run.trains[static_cast<std::size_t>(join.predecessors[k])];
		if (!partner.CanEnter || partner.OutOfSimulation || step >= partner.instant_spatial_position.size())
			continue;
		const Route& partnerRoute = run.infra.routes[static_cast<std::size_t>(partner.indexOfRoute)];
		const auto head = placeOnRoute(partnerRoute, route, partner.instant_spatial_position[step]);
		if (!head || *head <= from)
			continue;
		if (route.reversed_direction != partnerRoute.reversed_direction)
			reach = std::min(reach, *head);
		else if (const auto stop = placeOnRoute(partnerRoute, route, partner.stopNodeMetres(join.predecessorStops[k])))
			reach = std::min(reach, *stop - partner.train_length);
	}
	return reach;
}

// True when a train that is in the network after step, or one that it runs on as, can still run over the track on which train starts for
// join in the other direction before the join is made. A train that stays behind train or that another train of the join keeps from the
// end of its run does not run on as another one until then, and the trains that join forms run only once train has come.
bool opposingTrainComes(const SimulationRun& run, const RollingStockHandover& join, const Train& train, std::size_t step) {
	const auto routeOf = [&run](const Train& other) -> const Route& { return run.infra.routes[static_cast<std::size_t>(other.indexOfRoute)]; };
	const Way under = startWay(run, train);
	const auto opposes = [&](const Train& other) { return routeOf(other).reversed_direction != routeOf(train).reversed_direction; };
	return std::any_of(run.trains.begin(), run.trains.end(), [&](const Train& other) {
		if (!other.CanEnter || other.OutOfSimulation || other.indexOfRoute < 0 || step >= other.instant_spatial_position.size())
			return false;
		const double head = other.instant_spatial_position[step];
		const double reach = reachBeforeJoin(run, join, other, head, step);
		if (meet(under, wayBetween(routeOf(other), head, reach)))
			return opposes(other);
		if (reach < other.runEndRouteMetres())
			return false;
		const std::vector<int> later = laterTrains(run, other, train.continuesIn);
		return std::any_of(later.begin(), later.end(), [&](int index) {
			const Train& next = run.trains[static_cast<std::size_t>(index)];
			const double start = next.Start_Node_X * 1000 - next.train_length;
			return opposes(next) && meet(under, wayBetween(routeOf(next), start, reachBeforeJoin(run, join, next, start, step)));
		});
	});
}

// Whether the join approach of train toward its partner is clear in step t, from the positions of step t - 1, or from its start while it
// waits to enter: no other train is in its way, no signal failure, closure or single-track authority that train obeys lies on the
// sections from its head to the tail of the partner or on a section that shares track with one, and no single-track zone on them is held,
// reserved or closed against it by another train. A train is in the way when its body is on one of those sections and the way from its
// tail to the end of its run, or to the partner, which stands until the join is made, meets the way from the head of train to the
// partner. A train at the next platform is not, nor one that waits to cross behind that head, nor one that crosses where this train runs at
// level 3 or 4 (fixedBlockNodes). Of a train that waits for one in standing (waitsFor) only the body counts, because it moves after the
// join. While train waits to enter at one of those levels, the track that it will stand on counts too, with every crossing: at the others
// it starts only on sections that are free.
// A reservation of a train of the same direction does not count: the bodies of the trains ahead are on the stretch, and the trains behind
// wait for this one. Nor does a train that runs behind train on these sections, as at levels 3 and 4: it waits until train has gone,
// which would then never close up. One of the same join goes first when it runs beside a train that waits to enter. The trains in
// standing, which stand at the station for the join with the partner as the rearmost, are the train that this one joins.
bool joinApproachClear(SimulationRun& run, const Train& train, const std::vector<int>& standing, int t) {
	const auto own = static_cast<int>(&train - run.trains.data());
	const Route& route = run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
	const auto previous = static_cast<std::size_t>(t - 1);
	const double head = train.instant_spatial_position[previous];
	const int from = sectionIndexAt(route, head);
	const int to = sectionIndexAt(route, train.joinStandMetres + kJoinGapM);
	if (from < 0 || to < from)
		return false;
	std::vector<std::string> stretch;
	for (int h = from; h <= to; ++h)
		for (const std::string& id : conflictingSectionIds(run, route.sequence_of_block_sections[static_cast<std::size_t>(h)]))
			appendUniqueId(stretch, id);
	const auto onStretch = [&stretch](const std::string& id) { return std::find(stretch.begin(), stretch.end(), id) != stretch.end(); };
	const Way way = wayBetween(route, head, train.joinStandMetres + kJoinGapM, true);
	const bool startsAmongOthers = !train.CanEnter && isMovingBlockLevel(route.sequence_of_block_sections[static_cast<std::size_t>(from)].SignallingLevel);
	const Way under = startsAmongOthers ? startWay(run, train) : Way{};
	const Train& partner = run.trains[static_cast<std::size_t>(train.joinPartner)];
	const auto stands = [&standing](std::size_t index) { return std::find(standing.begin(), standing.end(), static_cast<int>(index)) != standing.end(); };
	const auto standsForJoin = [&run, &stands](const Train& awaited) { return stands(static_cast<std::size_t>(&awaited - run.trains.data())); };
	for (std::size_t index = 0; index < run.trains.size(); ++index) {
		const Train& other = run.trains[index];
		if (static_cast<int>(index) == own || stands(index)
			|| !other.CanEnter || other.OutOfSimulation || previous >= other.instant_spatial_position.size())
			continue;
		// The sections that routeSectionsUnder gives for the body of the other train, without building their list.
		const Route& otherRoute = run.infra.routes[static_cast<std::size_t>(other.indexOfRoute)];
		const double otherHead = other.instant_spatial_position[previous];
		bool bodyOnStretch = false;
		for (int h = 0; h < otherRoute.N_Block_Sections && !bodyOnStretch; ++h) {
			const Section& section = otherRoute.sequence_of_block_sections[static_cast<std::size_t>(h)];
			bodyOnStretch = bodyOnSection(section, otherHead, other.train_length) && onStretch(section.ID);
		}
		const bool goesFirst = startsAmongOthers && other.continuesIn == train.continuesIn && runsBeside(run, route, head, other, previous);
		if (!bodyOnStretch || (!goesFirst && runsBehind(run, route, head, other, otherHead)))
			continue;
		double wayEnd = waitsFor(run, other, previous, standsForJoin) ? otherHead : std::max(otherHead, other.runEndRouteMetres());
		const auto partnerHead = placeOnRoute(run.infra.routes[static_cast<std::size_t>(partner.indexOfRoute)], otherRoute, partner.instant_spatial_position[previous]);
		if (partnerHead && *partnerHead > otherHead)
			wayEnd = std::min(wayEnd, *partnerHead);
		const Way otherWay = wayBetween(otherRoute, otherHead - other.train_length, wayEnd);
		if (meet(way, otherWay) || meet(under, otherWay))
			return false;
	}
	for (const MovementAuthority& authority : run.etcsMa)
		if (authority.type == AuthorityKind::SignalFailure && train.obeysAuthority(authority) && onStretch(authority.BSID))
			return false;
	const int direction = route.reversed_direction ? -1 : 1;
	const std::size_t routes = run.infra.routes.size();
	for (std::size_t l = 0; l < run.infra.singleTrackLimits.size(); ++l) {
		const SingleTrackZone& zone = singleTrackZone(run, l, train.indexOfRoute);
		const std::size_t slot = l * routes + static_cast<std::size_t>(train.indexOfRoute);
		if (slot < run.infra.singleTrackClosures.size() && run.infra.singleTrackClosures[slot] >= 0 && run.infra.singleTrackClosures[slot] <= to)
			return false;
		if (zone.first < 0 || zone.first > to || zone.last < from)
			continue;
		if (l < run.infra.singleTrackHeld.size() && run.infra.singleTrackHeld[l] != 0 && run.infra.singleTrackHeld[l] != direction)
			return false;
		// A reservation of the other direction keeps the approach closed; one of a train that follows in the same direction does not,
		// since that train is behind this one.
		if (l < run.infra.singleTrackReservations.size())
			for (const SingleTrackReservation& reservation : run.infra.singleTrackReservations[l])
				if (reservation.trainIndex != own && std::find(standing.begin(), standing.end(), reservation.trainIndex) == standing.end()
					&& (run.infra.routes[static_cast<std::size_t>(reservation.routeIndex)].reversed_direction ? -1 : 1) != direction)
					return false;
	}
	return true;
}
} // namespace

bool standsOnWayOf(const SimulationRun& run, const Train& train, const Train& other, std::size_t step) {
	const double head = train.instant_spatial_position[step], otherHead = other.instant_spatial_position[step];
	return meet(wayBetween(run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)], head, train.runEndRouteMetres()),
		wayBetween(run.infra.routes[static_cast<std::size_t>(other.indexOfRoute)], otherHead - other.train_length, otherHead));
}

bool heldOnlyByOwnJoin(SimulationRun& run, const Train& train, const Section& section, int step) {
	if (step <= 0 || !isPendingHandover(run, train.continuesIn))
		return false;
	const RollingStockHandover& join = run.handovers[static_cast<std::size_t>(train.continuesIn)];
	return join.isJoin() && connectedSectionHeldOnlyByHandover(run, join, train, section, conflictingSectionIds(run, section), step)
		&& (train.joinApproachClear || !opposingTrainComes(run, join, train, static_cast<std::size_t>(step - 1)));
}

void updateJoinApproaches(SimulationRun& run, int t) {
	if (t < 1)
		return;
	for (const RollingStockHandover& handover : run.handovers) {
		if (!handover.isJoin())
			continue;
		const bool pending = handover.state == RollingStockHandover::State::Pending;
		// A join that is done or dissolved gives no partners and opens no approach: below, it only closes the clear approaches of its
		// trains that stop running or are not latched. Without a clear approach left it changes nothing.
		if (!pending && std::none_of(handover.predecessors.begin(), handover.predecessors.end(), [&run](int predecessor) {
				return run.trains[static_cast<std::size_t>(predecessor)].joinApproachClear;
			}))
			continue;
		// The rearmost predecessor that stands at its stop, by the position of its tail from the stop node.
		int partner = -1;
		double partnerTail = 0.0;
		std::vector<int> standingTrains;
		for (std::size_t k = 0; pending && k < handover.predecessors.size(); ++k) {
			const Train& standing = run.trains[static_cast<std::size_t>(handover.predecessors[k])];
			const int stop = handover.predecessorStops[k];
			if (!standing.CanEnter || standing.OutOfSimulation || !standing.StoppedForServiceStop
				|| standing.serviceStopOf(standing.CurrentServiceStop) != stop)
				continue;
			standingTrains.push_back(handover.predecessors[k]);
			const double tail = standing.instant_spatial_position[static_cast<std::size_t>(t - 1)] - standing.stopNodeMetres(stop) - standing.train_length;
			if (partner < 0 || tail < partnerTail) {
				partner = handover.predecessors[k];
				partnerTail = tail;
			}
		}
		for (std::size_t k = 0; k < handover.predecessors.size(); ++k) {
			Train& train = run.trains[static_cast<std::size_t>(handover.predecessors[k])];
			const int stop = handover.predecessorStops[k];
			// A train that has not stood at its stop yet closes up to the rearmost train that stands there: when another train of the
			// join has come to stand behind its partner, it closes up to that one, unless it is already committed to its approach.
			if (partner >= 0 && partner != handover.predecessors[k] && train.joinPartner != partner && !train.joinApproachLatched
				&& train.Stations[static_cast<std::size_t>(stop)].StepStopped == 0 && !train.OutOfSimulation) {
				const Route& route = run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
				const double node = train.stopNodeMetres(stop);
				train.joinPartner = partner;
				// kJoinGapM behind the partner, or where this train already is when that is closer
				train.joinStandMetres = std::clamp(train.instant_spatial_position[static_cast<std::size_t>(t - 1)] + kStopHoldbackM,
					node + partnerTail - kJoinGapM, node + partnerTail + kStopHoldbackM);
				train.shortCallStop = stop;
				train.shortCallMetres = node - train.joinStandMetres;
				const int standSection = sectionIndexAt(route, train.joinStandMetres);
				const int tailSection = sectionIndexAt(route, train.joinStandMetres + kJoinGapM);
				if (standSection >= 0 && isMovingBlockLevel(route.sequence_of_block_sections[static_cast<std::size_t>(standSection)].SignallingLevel))
					train.joinCapFromMetres = train.joinStandMetres - run.settings.endOfAuthorityMarginM;
				else
					train.joinCapFromMetres = tailSection >= 0 ? route.sequence_of_block_sections[static_cast<std::size_t>(tailSection)].start_node.X * 1000
															   : train.joinStandMetres;
				EG_LOG(SimEvents, Info) << "At time instant " << t << " train " << train.trainDescription << " closes up to train "
										<< run.trains[static_cast<std::size_t>(partner)].trainDescription << " to join it, and stops at "
										<< train.joinStandMetres << " m\n";
			}
			if (train.joinPartner < 0)
				continue;
			const Train& partnerTrain = run.trains[static_cast<std::size_t>(train.joinPartner)];
			// A train that waits to enter counts from the step in which it is due (checkEntrance).
			const bool counts = (train.CanEnter || t >= train.departure_time) && !train.OutOfSimulation && !partnerTrain.OutOfSimulation
				&& static_cast<std::size_t>(t - 1) < train.instant_spatial_position.size();
			// One train at a time closes up to a partner: while another one is committed to that and does not stand yet, this one waits.
			bool partnerTaken = false;
			for (std::size_t other = 0; other < handover.predecessors.size() && !partnerTaken; ++other) {
				const Train& closing = run.trains[static_cast<std::size_t>(handover.predecessors[other])];
				partnerTaken = other != k && closing.joinApproachLatched && closing.joinPartner == train.joinPartner && !closing.OutOfSimulation
					&& closing.Stations[static_cast<std::size_t>(handover.predecessorStops[other])].StepStopped == 0;
			}
			if (!counts)
				train.joinApproachClear = false;
			else if (train.joinApproachLatched)
				train.joinApproachClear = true;
			else
				train.joinApproachClear = pending && !partnerTaken && joinApproachClear(run, train, standingTrains, t);
			// A train that might not be able to stop before joinCapFromMetres any more after this step is committed to its approach. So is
			// one that stands at its signal there, which it passes in this step.
			const auto previous = static_cast<std::size_t>(t - 1);
			Route& route = run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
			if (train.CanEnter && train.joinApproachClear && !train.joinApproachLatched
				&& train.mayPassStopPoint(train.instant_spatial_position[previous], train.instant_train_speed[previous], train.joinCapFromMetres,
					route.sequence_of_block_sections.data(), route.N_Block_Sections))
				train.joinApproachLatched = true;
		}
	}
}

void dissolveRollingStockHandover(SimulationRun& run, int handover, int t, const std::string& reason) {
	RollingStockHandover& record = run.handovers[static_cast<std::size_t>(handover)];
	record.state = RollingStockHandover::State::Dissolved;
	record.step = t;
	record.reason = reason;
	for (const int s : record.successors) {
		Train& successor = run.trains[static_cast<std::size_t>(s)];
		successor.formedFrom.clear();
		successor.formedFromTrains.clear();
		// A standby train runs only as the return of a short turn, so it is dormant again until another short turn forms it.
		if (successor.standby)
			successor.formedIn = -1;
	}
	EG_LOG(SimEvents, Info) << "At time instant " << t << " train " << trainsText(run, record.predecessors) << " does not continue as train "
							<< trainsText(run, record.successors) << " at " << handoverStation(run, record) << ": " << reason << "\n";
}

double turnaroundDelaySeconds(double readySeconds, double plannedSeconds, double departedSeconds) {
	if (readySeconds < 0 || plannedSeconds < 0 || departedSeconds < 0)
		return 0.0;
	return std::clamp(readySeconds - plannedSeconds, 0.0, std::max(0.0, departedSeconds - plannedSeconds));
}

double firstDepartureSeconds(const Train& train) {
	const int first = train.runStartStop;
	return train.StationDepartures[first] >= 0 ? train.StationDepartures[first] - timestep : -1.0;
}

double handoverPassedOnDelay(const SimulationRun& run, const RollingStockHandover& handover, std::size_t k) {
	if (handover.state != RollingStockHandover::State::Done)
		return 0.0;
	const Train& successor = run.trains[static_cast<std::size_t>(handover.successors[k])];
	return turnaroundDelaySeconds(successor.departureNotBefore, successor.ScheduledDepartures[successor.runStartStop],
		firstDepartureSeconds(successor));
}

std::string rollingStockHoldText(const SimulationRun& run, const Train& train, int step) {
	if (train.OutOfSimulation || !train.CanEnter)
		return {};
	if (!train.StoppedForServiceStop)
		return train.joinPartner >= 0 && train.joinApproachClear && isPendingHandover(run, train.continuesIn)
			? "Joining " + run.trains[static_cast<std::size_t>(train.joinPartner)].trainDescription
			: std::string();
	const int stop = train.serviceStopOf(train.CurrentServiceStop);
	if (isPendingHandover(run, train.continuesIn) && stop == train.runEndStop) {
		const RollingStockHandover& handover = run.handovers[static_cast<std::size_t>(train.continuesIn)];
		if (handover.isSplit())
			return "Splits into " + trainsText(run, handover.successors);
		if (!handover.isJoin())
			return "Continues as " + trainsText(run, handover.successors);
		const int own = static_cast<int>(&train - run.trains.data());
		std::vector<int> others;
		std::copy_if(handover.predecessors.begin(), handover.predecessors.end(), std::back_inserter(others), [own](int index) { return index != own; });
		return "Waits to join " + trainsText(run, others) + " as " + trainsText(run, handover.successors);
	}
	const double now = step * timestep;
	if (stop != train.runStartStop || now < train.ScheduledDepartures[stop])
		return {};
	if (!train.formedFrom.empty() && now < train.departureNotBefore) {
		const RollingStockHandover& handover = run.handovers[static_cast<std::size_t>(train.formedIn)];
		return (handover.isSplit() ? "Split from " : handover.isJoin() ? "Joined from "
																	   : "Turnaround after ")
			+ train.formedFrom
			+ ", ready at " + formatClockSeconds(std::llround(run.settings.startingSimulationTime + train.departureNotBefore));
	}
	if (const int inTheWay = now >= train.earliestDepartureAt(stop) ? train.partInTheWay(step) : -1; inTheWay >= 0)
		return "Waits for " + run.trains[static_cast<std::size_t>(inTheWay)].trainDescription + " to clear";
	return {};
}

void printRollingStockHandovers(const SimulationRun& run, const std::string& folder) {
	if (run.handovers.empty())
		return;
	const std::string path = folder + "/RollingStockHandovers.txt";
	std::ofstream output = openRunOutputFile(path, std::ios::binary);
	output << "From\tTo\tStation\tArrival[s]\tHandover[s]\tReady[s]\tDeparture[s]\tPassedOnDelay[s]\tState\n";
	for (const RollingStockHandover& handover : run.handovers)
		for (std::size_t k = 0; k < handover.successors.size(); ++k) {
			const Train& successor = run.trains[static_cast<std::size_t>(handover.successors[k])];
			const bool done = handover.state == RollingStockHandover::State::Done;
			output << trainsText(run, handover.predecessors) << "\t" << successor.trainDescription << "\t" << handoverStation(run, handover)
				   << "\t" << handover.arrivalSeconds << "\t" << (done ? handover.step * timestep : -1) << "\t"
				   << (done ? successor.departureNotBefore : -1) << "\t" << firstDepartureSeconds(successor) << "\t"
				   << handoverPassedOnDelay(run, handover, k) << "\t" << stateText(handover) << "\n";
		}
	closeRunOutputFile(output, path);
}
