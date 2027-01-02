#include "simulation/RollingStock.h"
#include "scene/SignallingLevel.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/RunOutputFile.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <limits>
#include <list>
#include <string>
#include <vector>

using namespace std;

namespace {
// A standing train is at a point, such as a stop, a signal, a node with a train order or an end of authority, when its head is
// less than this many metres before it.
constexpr double kAtPointM = 4;
// A train that leaves the point where it stood starts this many metres past it, at kRestartSpeedMs. A train held at the point
// stands kStopHoldbackM before it.
constexpr double kRestartOffsetM = 0.0001;
// The speed in m/s at which a train that stood at a point leaves it.
constexpr double kRestartSpeedMs = 0.0001;
// The share of its service braking deceleration with which a coupled train drops back inside a grown safety margin where coasting
// does not slow it.
constexpr double kDropBackBrakingShare = 0.1;

// True when arc As ends where section Bs of route ends, Bs is of level 3 or 4, and the next section of the route is of another
// level and occupied. A section of level 3 or 4 has no signal aspect of its own; manageEtcs3TransitionsToOtherSignalling gives
// it the end speed 0 then, and this holds a standing train at its end as a red signal does: at a stop, at a node with a train order
// and at the signal. Uses BsIndex directly when it names Bs on route, and searches route by Bs.ID otherwise.
bool isClosedBorder(const Route& route, const Section& Bs, int BsIndex, const Arc& As) {
	if (!isMovingBlockLevel(Bs.SignallingLevel) || Bs.total_arcs <= 0
		|| std::fabs(Bs.arcs_in_signalling_block_section[Bs.total_arcs - 1].endNode.X - As.endNode.X) >= 1e-9)
		return false;
	if (BsIndex >= 0 && BsIndex < route.N_Block_Sections && route.sequence_of_block_sections[BsIndex].ID == Bs.ID) {
		if (BsIndex + 1 >= route.N_Block_Sections)
			return false;
		const Section& next = route.sequence_of_block_sections[BsIndex + 1];
		return !isMovingBlockLevel(next.SignallingLevel) && next.code == 0;
	}
	for (int index = 0; index + 1 < route.N_Block_Sections; ++index)
		if (route.sequence_of_block_sections[index].ID == Bs.ID) {
			const Section& next = route.sequence_of_block_sections[index + 1];
			return !isMovingBlockLevel(next.SignallingLevel) && next.code == 0;
		}
	return false;
}
} // namespace

double Train::train_energy_consumption(int t) {
	double Pot1 = 0;
	double Pot2 = 0;
	if (instant_train_power_consumption[t - 1] >= 0)
		Pot1 = instant_train_power_consumption[t - 1];
	else
		Pot1 = 0;
	if (instant_train_power_consumption[t] >= 0)
		Pot2 = instant_train_power_consumption[t];
	else
		Pot2 = 0;
	instant_train_energy_consumption[t] = instant_train_energy_consumption[t - 1] + ((Pot1 + Pot2) / 2000000) * timestep;
	return instant_train_energy_consumption[t];
}

bool Train::isEntrySectionFailed(const Section& section, int step, bool handedOver) const {
	// The authority of a failed section names it as the next section, also when it stands at the end of the section before. A train
	// that takes over at its handover takes the place of its predecessors in a single-track zone that only they hold.
	for (const MovementAuthority& authority : run_->etcsMa)
		if (authority.type == AuthorityKind::SignalFailure && authority.TrainInfo.NextSectionID == section.ID && obeysAuthority(authority)
			&& !(handedOver && singleTrackHeldOnlyByPredecessors(*run_, *this, authority.TrainInfo.trainDescription, step)))
			return true;
	return false;
}

void Train::checkEntrance(int i, Section* BS) {
	// Once a train has entered, or before it is due, entry checks have nothing left to do.
	if (CanEnter || !(i >= departure_time))
		return;
	// Where a signalling level applies, one train enters a section per step: a train that entered earlier in
	// this step has put the section in BlocksOccupied, which the aspect only shows from the next step. The list
	// is cleared at the end of every step, so here it holds only entries of this step. Waiting trains are
	// visited in the order in which they are due, so the one due first enters first.
	// A train formed from another one enters only through its handover, which lists the sections that it takes over. A standby train
	// that no short turn has formed does not enter at all.
	if (takeoverSectionIds.empty() && waitsToBeFormed(*run_, *this))
		return;
	const auto takenOver = [this](const Section& section) {
		return std::find(takeoverSectionIds.begin(), takeoverSectionIds.end(), section.ID) != takeoverSectionIds.end();
	};
	const Section& entry = BS[entrySection];
	// A section shows clear, or the train takes it over. Through its handover the train may also start on a section that is free
	// but whose signal the trains it is formed from hold at danger; it stands there for its turnaround. So may a train whose approach
	// to the trains that it joins is clear: they wait for it, and a restrictive aspect behind them would keep it out for good. At
	// levels 3 and 4 its head may also be in the section where they stand, and it may start ahead of them on one that only they occupy.
	const bool startsBehindOthers = !takeoverSectionIds.empty() || joinApproachClear;
	const auto clear = [this, i, &takenOver, &entry, startsBehindOthers](const Section& section) {
		return section.code == 270 || section.code == 180 || takenOver(section) || (startsBehindOthers && section.code != 0)
			|| (isMovingBlockLevel(entry.SignallingLevel) && isMovingBlockLevel(section.SignallingLevel)
				&& ((joinApproachClear && &section == &entry) || heldOnlyByOwnJoin(*run_, *this, section, i)));
	};
	const auto occupiedThisStep = [this](const Section& section) {
		return std::find(run_->blocksOccupied.begin(), run_->blocksOccupied.end(), section.ID) != run_->blocksOccupied.end();
	};
	// A train that starts at its first stop stands on the sections from its tail (tailSection) to its head. Each of them has to be
	// free, which its code shows at every level: a section that is failed, or in a single-track stretch that the other direction
	// holds, counts as occupied for this route.
	const bool startsAtStop = entrySection > 0 || Start_Node_X > entry.start_node.X;
	int tailSection = entrySection;
	while (startsAtStop && tailSection > 0 && BS[tailSection - 1].end_node.X * 1000 > Start_Node_X * 1000 - train_length)
		--tailSection;
	// Through its handover it may also stand on a single-track zone, or the closed way into it (RunInfrastructure::singleTrackClosures),
	// that only the trains it is formed from hold, which leave the network as it enters: the return of a short turn at a station at
	// the end of the zone starts beyond their sections, on sections that the zone closes to its route.
	const std::vector<int>& closures = run_->infra.singleTrackClosures;
	const std::size_t routeCount = run_->infra.routes.size();
	const auto heldForPredecessors = [&](int section) {
		for (std::size_t l = 0; !takeoverSectionIds.empty() && l < run_->infra.singleTrackHeld.size(); ++l) {
			const SingleTrackZone& zone = singleTrackZone(*run_, l, indexOfRoute);
			const std::size_t slot = l * routeCount + static_cast<std::size_t>(indexOfRoute);
			const bool closed = slot < closures.size() && closures[slot] >= 0 && closures[slot] <= section && section < zone.first;
			if ((closed || std::find(zone.sectionIDs.begin(), zone.sectionIDs.end(), BS[section].ID) != zone.sectionIDs.end())
				&& singleTrackHeldOnlyByPredecessors(*run_, *this, l, i))
				return true;
		}
		return false;
	};
	if (startsAtStop)
		for (int under = entrySection; under >= tailSection; --under)
			if ((!clear(BS[under]) && !heldForPredecessors(under)) || (!takenOver(BS[under]) && occupiedThisStep(BS[under])))
				return;
	const bool separated = entry.SignallingLevel >= levelValue(SignallingLevel::Atb);
	if (separated && !takenOver(entry) && occupiedThisStep(entry))
		return;
	// In a single-track zone it takes the place of the trains it is formed from, which leave the network as it enters, also where it
	// starts beyond their sections, as the return of a short turn does at a station at the end of the zone.
	const bool handedOver = !takeoverSectionIds.empty();
	if (isEntrySectionFailed(entry, i, handedOver)) // enters when the failure has ended, at any signalling level
		return;
	// Nor does it start on the closed way out of a single-track zone (RunInfrastructure::singleTrackClosures), unless the trains it
	// is formed from alone hold the zone.
	for (std::size_t slot = static_cast<std::size_t>(indexOfRoute); routeCount > 0 && slot < closures.size(); slot += routeCount)
		if (closures[slot] >= 0 && closures[slot] <= entrySection && entrySection < singleTrackZone(*run_, slot / routeCount, indexOfRoute).first
			&& !(handedOver && singleTrackHeldOnlyByPredecessors(*run_, *this, slot / routeCount, i)))
			return;
	// Nor while the single-track rule keeps it out (RunInfrastructure::singleTrackKeptOut).
	const std::vector<char>& keptOut = run_->infra.singleTrackKeptOut;
	const Train* const first = run_->trains.data();
	const Train* const end = first + std::min(keptOut.size(), run_->trains.size());
	if (!std::less<const Train*>()(this, first) && std::less<const Train*>()(this, end)
		&& keptOut[static_cast<std::size_t>(this - first)] != 0)
		return;
	if (separated && (entryConflictsWithCrossover(i, entry) || entryCutsOffTrain(i, BS)))
		return;
	// The authorities of the trains it is formed from, which leave the network as it enters, do not keep it out, also where it does
	// not stand on their sections, as after a short turn at a stop in the middle of their route. Nor does the authority of a
	// single-track zone that only they hold, which lies at its entry when its route starts on the closed way into the zone.
	const auto ofPredecessor = [this, i](const MovementAuthority& authority) {
		if (takeoverSectionIds.empty() || !isPendingHandover(*run_, formedIn))
			return false;
		const Train* const holder = run_->trainNamed(authority.TrainInfo.trainDescription);
		return holder != nullptr ? holder->continuesIn == formedIn
								 : singleTrackHeldOnlyByPredecessors(*run_, *this, authority.TrainInfo.trainDescription, i);
	};
	const auto waitsForThisTrain = [this, i, &entry](const MovementAuthority& authority) {
		const Train* const other = run_->trainNamed(authority.TrainInfo.trainDescription);
		return other && (waitsForTakeover(*other, i, entry) || (i > 0 && waitsForJoin(*other, static_cast<std::size_t>(i - 1))));
	};
	if (isMovingBlockLevel(entry.SignallingLevel)) { // if the signalling system of the entry section is ETCS Level 3 or Level 4 (Virtual Coupling)
		bool IsRouteStartingPointOccupied = false;	 // this bool is true if start_node of signalling_block_sections[0] is present in the list of Movement Authorities ETCS_MA, i.e. if the beginning of the train route is occupied by another train
		for (const MovementAuthority& authority : run_->etcsMa) {
			// Keep the origin free of an opposing train anywhere in the section, as well as an authority at the entry point. Behind a
			// train that takes over at its stop, or that is to join others, such an authority is that of a train that waits for it.
			if ((authority.BSID == entry.ID) && !ofPredecessor(authority)
				&& ((!(startsBehindOthers && startsAtStop) && std::abs(authority.AbsPosEoA - entry.GeoXBegNode) < 0.001)
					|| (authority.type == AuthorityKind::TrainEnd && authority.ReversedDirection != run_->infra.routes[indexOfRoute].reversed_direction
						&& !waitsForThisTrain(authority)))
				&& (authority.TrainInfo.trainDescription != this->trainDescription) && obeysAuthority(authority)) {
				IsRouteStartingPointOccupied = true;
				break;
			}
		}
		// Nor while a train of the other direction can no longer stop before the track of the entry section.
		if (!IsRouteStartingPointOccupied)
			IsRouteStartingPointOccupied = entryMeetsOpposingTrain(i, entry);
		if (!IsRouteStartingPointOccupied) {
			counter2++;
			if (counter2 == 1)
				CanEnter = true;
		}

	} else { // if instead the signalling system of the first block section is a fixed-block signalling system
		if (clear(entry) || heldForPredecessors(entrySection)) {
			counter2++;
			if (counter2 == 1)
				CanEnter = true;
		}
	}
	if (separated && CanEnter) // the entering train occupies the sections under it at once
		for (int under = tailSection; under <= entrySection; ++under)
			occupyBlockAndConnected(*run_, BS[under], BS[under], Start_Node_X * 1000, Start_Node_X * 1000);
	if (CanEnter) // in the network its approach counts from the next step, when updateJoinApproaches lets one train at a time close up
		joinApproachClear = false;
}

const MovementAuthority* Train::authorityWaitedAt(double head, double margin) const {
	if (IsTrainStoppedForEoA)
		return &Last_MA_StoppedAt;
	const bool brakes = BrakingForEoA && Last_Received_MA.type != AuthorityKind::None && currentVob == 0
		&& stepBranch != static_cast<int>(TrajectoryBranch::Accelerate) && stepBranch != static_cast<int>(TrajectoryBranch::Cruise);
	return brakes && currentXob - head < margin + kAtPointM ? &Last_Received_MA : nullptr;
}

void Train::checkIfMovementAuthorityStillValid(double speed, double head, const Section& section) {
	if (!IsTrainStoppedForEoA)
		return;
	const MovementAuthority& saved = Last_MA_StoppedAt;
	const double distance = saved.RelativePosEoA - head;
	bool valid = false;
	if (speed == 0 && distance >= 0 && distance < kAtPointM && section.ID == saved.BSID && isInTheWay(saved) && !joinsBehind(saved)
		&& !goesBefore(saved))
		for (const MovementAuthority& authority : run_->etcsMa)
			if (authority.BSID == saved.BSID && authority.type == saved.type && authority.typePart == saved.typePart
				&& authority.ReversedDirection == saved.ReversedDirection && obeysAuthority(authority)
				&& authority.TrainInfo.trainDescription == saved.TrainInfo.trainDescription
				&& std::abs(authority.AbsPosEoA - saved.AbsPosEoA) < 0.001) {
				valid = true;
				break;
			}
	IsTrainStoppedForEoA = valid;
	if (!valid)
		BrakingForEoA = false;
}

void Train::leaveFollowingModeWhenLeaderIsGone(int time_seconds) {
	if (IsTrainInFollowingMode == 0)
		return;
	Route& route = run_->infra.routes[indexOfRoute];
	// The level of the section of the head at the end of the last step; a head on no section of the route leaves it as it is.
	bool virtualCoupling = true;
	const bool placed = time_seconds >= 1 && static_cast<std::size_t>(time_seconds) <= instant_spatial_position.size()
		&& static_cast<std::size_t>(time_seconds) <= instant_train_speed.size();
	const double head = placed ? instant_spatial_position[static_cast<std::size_t>(time_seconds - 1)] : 0.0;
	if (placed)
		for (int block = 0; block < route.N_Block_Sections; ++block) {
			const Section& section = route.sequence_of_block_sections[block];
			if (head >= section.start_node.X * 1000 && head < section.end_node.X * 1000)
				virtualCoupling = section.SignallingLevel == levelValue(SignallingLevel::VirtualCoupling);
		}
	// The leader still reports an end on the route of this train, and its tail does not run on into a fixed-block section that this
	// train has to brake for now (fixedBlockBorder).
	bool onRoute = false, border = false;
	if (virtualCoupling && canFollowLeader(LeadingTrainInFollowingMode))
		for (const MovementAuthority& authority : run_->etcsMa)
			if (authority.type == AuthorityKind::TrainEnd && authority.TrainInfo.trainDescription == LeadingTrainInFollowingMode)
				for (int block = 0; block < route.N_Block_Sections; ++block)
					if (route.sequence_of_block_sections[block].ID == authority.BSID) {
						onRoute = true;
						if (placed && authority.typePart == AuthorityTrainEnd::Tale
							&& !std::isnan(fixedBlockBorder(LeadingTrainInFollowingMode, block, route.sequence_of_block_sections.data(),
								route.N_Block_Sections, head, instant_train_speed[static_cast<std::size_t>(time_seconds - 1)])))
							border = true;
					}
	if (onRoute && !border)
		return;
	EG_LOG(SimEvents, Info) << "At time instant " << time_seconds << " train " << trainDescription << " is decoupled from train " << LeadingTrainInFollowingMode
							<< (!virtualCoupling ? ", because it has left level 4\n"
									   : border	 ? ", because it stops at the signal of a fixed-block section that the leader runs into\n"
												 : ", which is no longer available to follow on this route\n");
	run_->vcMsgTimestep.push_back(time_seconds);
	run_->vcMsgTrain.push_back(trainDescription);
	run_->vcMsgText.push_back("Decoupled");
	IsTrainCoupling = false;
	IsTrainInFollowingMode = false;
	LeadingTrainInFollowingMode = kNoneId;
	IsInUnintentionalDecoupling = false;
	CounterFollowingMode = 0;
}

void Train::PrintTrajectory() {
	string path;
	path = path + run_->settings.OutputMainFolder + "/TEMP/Traj_Train_" + runOutputFileName(trainDescription) + ".txt";
	ofstream trainout = openRunOutputFile(path, ios::binary);
	trainout << "Time[s]\tSpeed[m/s]\tPosition[m]\tTail_Position[m]\tPower_Cons[kW]\tBX[m]\tinstant_train_energy_consumption[KWh]\tBlock" << "\n";
	const auto segments = validTrajectorySegments(instant_spatial_position, earliestActiveTrajectoryIndex, End_Time);
	bool firstSegment = true;
	if (run_->infra.routes[indexOfRoute].reversed_direction == 0) {
		for (const auto& segment : segments) {
			if (!firstSegment)
				trainout << "\n";
			firstSegment = false;
			for (int i = segment.first; i <= segment.last; i++) {
				trainout << i * timestep << "\t" << instant_train_speed[i] << "\t" << instant_spatial_position[i] << "\t" << instant_spatial_position[i] - train_length << "\t" << instant_train_power_consumption[i] / 1000 << "\t" <<

					BX[i] << "\t" << instant_train_energy_consumption[i] * 0.27778 << "\t" << blockSectionIdAt(i) <<

					// Bs.
					"\n";
			}
		}
	} else { // If instead the train runs on a reversed route then subtract the instant_spatial_position[i] from the Total Length of the route
		// Written positions fall on a reversed route, so the tail is the position plus the train length.
		for (const auto& segment : segments) {
			if (!firstSegment)
				trainout << "\n";
			firstSegment = false;
			for (int i = segment.first; i <= segment.last; i++) {
				trainout << i * timestep << "\t" << instant_train_speed[i] << "\t" << run_->infra.routes[indexOfRoute].OriginalRefReversedRoute - instant_spatial_position[i] << "\t" << run_->infra.routes[indexOfRoute].OriginalRefReversedRoute - instant_spatial_position[i] + train_length << "\t" << instant_train_power_consumption[i] / 1000 << "\t" << BX[i] << "\t" << instant_train_energy_consumption[i] * 0.27778 << "\t" << blockSectionIdAt(i) << "\n";
			}
		}
	}
	closeRunOutputFile(trainout, path);
}

const std::string& Train::blockSectionIdAt(int t) const {
	static const std::string noSection, outsideRoute = "-";
	const std::int32_t index = instant_block_section_occupied[static_cast<std::size_t>(t)];
	if (index == kOutsideRoute)
		return outsideRoute;
	if (index == kNoBlockSection)
		return noSection;
	return run_->infra.routes[static_cast<std::size_t>(indexOfRoute)].sequence_of_block_sections[static_cast<std::size_t>(index)].ID;
}

void Train::recordDirectIncidentId(const std::string& incidentId, double timeSeconds,
	double locationMeters) {
	if (incidentId.empty())
		return;
	if (std::find(directIncidentIds.begin(), directIncidentIds.end(), incidentId)
		== directIncidentIds.end())
		directIncidentIds.push_back(incidentId);
	if (firstDirectIncidentTime < 0.0) {
		firstDirectIncidentTime = timeSeconds;
		firstDirectIncidentLocation = locationMeters;
	}
}

void Train::recordDirectIncident(const SimulationIncident& incident, double timeSeconds,
	double locationMeters) {
	recordDirectIncidentId(incident.id.empty() ? incident.target : incident.id,
		timeSeconds, locationMeters);
}

void Train::recordDirectSignalFailure(const MovementAuthority& authority, double timeSeconds) {
	if (authority.type != AuthorityKind::SignalFailure)
		return;
	const std::string& encoded = authority.TrainInfo.trainDescription;
	for (const std::string prefix : {"signal_failure:", "track_closure:"}) {
		if (encoded.rfind(prefix, 0) == 0) {
			recordDirectIncidentId(encoded.substr(prefix.size()), timeSeconds, authority.AbsPosEoA);
			return;
		}
	}
}

namespace {
// Records the signal failures that hold a standing train at a red aspect: the failed section is the next section on the
// route of the train, and the train stands within 4 m of its entry, like a train stopped for the authority.
void recordSignalFailuresAtRedAspect(Train& train, double head, double timeSeconds) {
	if (train.Bs.state != SignalState::Red)
		return;
	const Route& route = train.run_->infra.routes[train.indexOfRoute];
	for (const MovementAuthority& authority : train.run_->etcsMa) {
		if (authority.type != AuthorityKind::SignalFailure || authority.BSID != train.Bs.ID || !train.obeysAuthority(authority))
			continue;
		const double distance = train.authorityRoutePosition(authority, train.Bs) - head;
		if (distance < 0 || distance >= kAtPointM)
			continue;
		for (int block = 0; block + 1 < route.N_Block_Sections; ++block)
			if (route.sequence_of_block_sections[block].ID == train.Bs.ID
				&& route.sequence_of_block_sections[block + 1].ID == authority.TrainInfo.NextSectionID)
				train.recordDirectSignalFailure(authority, timeSeconds);
	}
}
} // namespace

double Train::effectiveIncidentSpeedLimit(double candidate, int timestepIndex) {
	const SimulationIncident* incident = Active_Train_Breakdown(*run_, trainDescription, timestepIndex);
	const double cap = incident ? incident->reducedSpeedKmh / 3.6 : 0.0;
	if (incident && incident->hasReducedSpeed && cap > 0.0 && std::isfinite(cap)
		&& cap < candidate) {
		recordDirectIncident(*incident, timestepIndex * timestep,
			instant_spatial_position.empty() ? 0.0 : instant_spatial_position[std::max(0, timestepIndex - 1)]);
		return cap;
	}
	return candidate;
}

double Train::speedRestrictionLimit(double candidate, int timestepIndex, double head) {
	// The lowest restriction that covers the train governs it, and only that one is recorded.
	const RouteSpeedRestriction* governing = nullptr;
	for (const RouteSpeedRestriction& restriction : run_->infra.routes[static_cast<std::size_t>(indexOfRoute)].speedRestrictions)
		if (restriction.activeAt(timestepIndex) && head >= restriction.entryM && head - train_length < restriction.exitM
			&& restriction.speedMs < (governing ? governing->speedMs : candidate))
			governing = &restriction;
	if (!governing)
		return candidate;
	recordDirectIncident(run_->incidents[governing->incident], timestepIndex * timestep, head);
	return governing->speedMs;
}

bool Train::leaderTailAhead(double authorityPosition, double head) const {
	return head < authorityPosition + run_->settings.endOfAuthorityMarginM;
}

bool Train::canFollowLeader(const std::string& leader) const {
	const Train* const train = run_->trainNamed(leader);
	return !train
		|| (train->CanEnter && !train->OutOfSimulation && !train->StoppedForServiceStop
			&& (train->numStations == 0 || train->Stations[train->numStations - 1].StepStopped == 0));
}

const MovementAuthority* Train::currentFollowingAuthority(double head, double speed, double& leaderHead) {
	const std::string& leader = IsTrainInFollowingMode ? LeadingTrainInFollowingMode : Predicted_MA_To_CoupleAt.TrainInfo.trainDescription;
	if (isNoneId(leader) || !canFollowLeader(leader))
		return nullptr;
	Route& route = run_->infra.routes[indexOfRoute];
	int current = -1;
	for (int block = 0; block < route.N_Block_Sections; ++block)
		if (head >= route.sequence_of_block_sections[block].start_node.X * 1000
			&& head < route.sequence_of_block_sections[block].end_node.X * 1000) {
			current = block;
			break;
		}
	if (current < 0)
		return nullptr;
	const int last = lastSectionAhead(head, speed, route.sequence_of_block_sections.data(), route.N_Block_Sections, current);
	for (int block = current; block <= last; ++block) {
		const Section& section = route.sequence_of_block_sections[block];
		if (section.SignallingLevel != levelValue(SignallingLevel::VirtualCoupling))
			continue;
		for (const MovementAuthority& authority : run_->etcsMa)
			if (authority.BSID == section.ID && authority.type == AuthorityKind::TrainEnd && authority.typePart == AuthorityTrainEnd::Tale
				&& authority.ReversedDirection == route.reversed_direction
				&& authority.TrainInfo.trainDescription == leader) {
				const double reported = unsnappedTail(authority, authorityRoutePosition(authority, section));
				if (leaderTailAhead(reported, head)) {
					const Train* const ahead = run_->settings.safetyMargin.kind == SafetyMarginKind::Dynamic ? run_->trainNamed(leader) : nullptr;
					leaderHead = ahead ? dynamicMarginEnd(*ahead, reported)
									   : reported - extraSafetyMargin(authority, authority.TrainInfo.TrainSpeed, authority.TrainInfo.TrainSpeed);
					return &authority;
				}
			}
	}
	return nullptr;
}

void Train::trajectoryComputationIncludingMovingBlock(int time_seconds) {
	// The target that the step before kept, and no target or branch yet of this step
	previousXob = currentXob;
	previousVob = currentVob;
	currentXob = currentVob = 0;
	stepBranch = static_cast<int>(TrajectoryBranch::None);
	if (OutOfSimulation == 0) {
		if (time_seconds == 0) {
			CanEnter = false;
			instant_train_speed[0] = 0.0;
			instant_spatial_position[0] = Start_Node_X * 1000;
			instant_block_section_occupied[0] = kOutsideRoute;
			instant_train_power_consumption[0] = 0.0;
			instant_train_tractive_effort[0] = 0.0;
			instant_train_energy_consumption[0] = 0.0;
			return;
		}
		// A breakdown stops the train for the whole incident window. A standing train holds its last state; entrance
		// processing is also suspended, so a train whose window covers its entry time simply enters after the window. A
		// running train first brakes to a stand from where the breakdown finds it, in the steps below, which occupy and
		// release the sections that it runs through.
		// A dormant standby train is not in the network, and a breakdown does not act on it.
		const bool brokenDown = time_seconds > 0 && !dormant() && Incident_Holds_Train(*run_, trainDescription, time_seconds);
		if (brokenDown) {
			if (const SimulationIncident* incident = Active_Train_Breakdown(*run_, trainDescription, time_seconds))
				recordDirectIncident(*incident, time_seconds * timestep, instant_spatial_position[time_seconds - 1]);
			if (instant_train_speed[time_seconds - 1] == 0) {
				// A train that stands at a stop of its own that it has not begun, such as one that the breakdown brought to a
				// stand there, begins the stop as standingTrainStep would: its arrival, dwell and passenger exchange start now.
				// The first step of a stop never leaves it. The steps after it hold the train below until the breakdown ends,
				// as for a train that was already at its stop when the breakdown began.
				const double head = instant_spatial_position[time_seconds - 1];
				for (int s = 0; CanEnter && s < numStations; s++) {
					if (stationBlockSection[s] < 0 || Stations[s].StepStopped > 0)
						continue;
					const Arc& stopArc = run_->infra.routes[indexOfRoute].sequence_of_block_sections[stationBlockSection[s]].arcs_in_signalling_block_section[stationArc[s]];
					const double stopAt = s == shortCallStop ? stopRouteMetres(s) : stopArc.endNode.X * 1000;
					if (head < stopAt && stopAt - head < kAtPointM) {
						if (s == shortCallStop)
							serviceStopStep(time_seconds, shortCallArc(stopArc), head, IsTrainStoppedForEoA);
						else
							serviceStopStep(time_seconds, stopArc, head, IsTrainStoppedForEoA);
						recordTrainAheadWhileHeld(time_seconds);
						return;
					}
				}
				instant_train_speed[time_seconds] = 0;
				instant_spatial_position[time_seconds] = instant_spatial_position[time_seconds - 1];
				instant_train_power_consumption[time_seconds] = 0;
				instant_train_tractive_effort[time_seconds] = 0;
				train_energy_consumption(time_seconds);
				setStepBranch(TrajectoryBranch::BreakdownHold);
				recordTrainAheadWhileHeld(time_seconds);
				return;
			}
		}

		// Determine if the Train can enter the route
		checkEntrance(time_seconds, run_->infra.routes[indexOfRoute].sequence_of_block_sections.data());
		if ((time_seconds >= departure_time) && (CanEnter == 1)) {
			double V_lim;
			Arc As; // use local variable instead of Train class member (faster simulation)
			// Indices of Bs on the route and of As in Bs; -1 when they are not found in this step
			int BsIndex = -1, AsIndex = -1;

			locateHead(time_seconds, As, BsIndex, AsIndex);
			// A stop of this train: the node that it brakes for to call there. A platform where it does not call is an ordinary node.
			const bool stopAtEndOfAs = isStopArc(BsIndex, AsIndex);
			// Determination of the right speed limit to observe. The service performance scales the maximum speed of the train
			// (already in max_train_speed) and the track speed limit, not the signal speed limit.
			double Speeds[3];
			Speeds[0] = max_train_speed;
			Speeds[1] = trackSpeedLimit(As);
			// On its join approach the train passes a zero signal speed limit toward the partner, and from joinCapFromMetres runs
			// at no more than the approach speed (below).
			const bool joinApproach = inJoinApproach(instant_spatial_position[time_seconds - 1]);
			Speeds[2] = As.signalSpeedLimit == 0 && joinApproach ? max_train_speed : As.signalSpeedLimit;
			V_lim = Speeds[0];
			for (int k = 0; k < 3; k++) {
				if (Speeds[k] <= V_lim)
					V_lim = Speeds[k];
			}
			if (joinApproach && instant_spatial_position[time_seconds - 1] >= joinCapFromMetres)
				V_lim = std::min(V_lim, kJoinApproachSpeedMs);
			// A broken-down train may not run on: its speed limit is 0.
			V_lim = brokenDown ? 0.0 : effectiveIncidentSpeedLimit(V_lim, time_seconds);
			// A speed restriction holds from the head entering the first restricted section until the tail leaves the last.
			V_lim = speedRestrictionLimit(V_lim, time_seconds, instant_spatial_position[time_seconds - 1]);

			// Determination of the Movement Authority that has been previouly respected by the train (especially if it stopped at a given EoA)
			// determining Last_MA_StoppedAt for the train
			if ((instant_train_speed[time_seconds - 1] == 0)
				&& (this->BrakingForEoA == 1)
				&& (IsTrainStoppedForEoA == 0)
				&& (this->Last_Received_MA.RelativePosEoA - instant_spatial_position[time_seconds - 1] >= 0)
				&& (this->Last_Received_MA.RelativePosEoA - instant_spatial_position[time_seconds - 1] < kAtPointM)) {

				Last_MA_StoppedAt = Last_Received_MA;
				IsTrainStoppedForEoA = true;
				recordDirectSignalFailure(Last_MA_StoppedAt, time_seconds * timestep);
			}

			// At the aspect levels a train is held by the red aspect before a failed section, and may never brake for the
			// authority: it can stand there already when the failure begins.
			if (instant_train_speed[time_seconds - 1] == 0)
				recordSignalFailuresAtRedAspect(*this, instant_spatial_position[time_seconds - 1], time_seconds * timestep);

			checkIfMovementAuthorityStillValid(instant_train_speed[time_seconds - 1], instant_spatial_position[time_seconds - 1], Bs);

			leaveFollowingModeWhenLeaderIsGone(time_seconds);

			const double head = instant_spatial_position[time_seconds - 1];
			const double speed = instant_train_speed[time_seconds - 1];
			// Keep a reached speed target until its boundary, but only while it is still present.
			if (previousVob > 0 && speed <= previousVob && head < previousXob) {
				const Route& route = run_->infra.routes[indexOfRoute];
				for (int section = 0; section < route.N_Block_Sections; ++section)
					for (int arc = 0; arc < route.sequence_of_block_sections[section].total_arcs; ++arc)
						if (route.sequence_of_block_sections[section].arcs_in_signalling_block_section[arc].endNode.X * 1000 == previousXob
							&& arcEndTargetSpeed(route.sequence_of_block_sections.data(), route.N_Block_Sections, section, arc, time_seconds) == previousVob)
							V_lim = std::min(V_lim, previousVob);
			}
			const bool accelerating = speed < V_lim;
			double candidateSpeed = speed, candidateHead = head + speed * timestep;
			if (accelerating)
				accelerationCandidate(time_seconds, As, V_lim, candidateSpeed, candidateHead);
			bool marginCapped = false;
			// The dynamic margin can grow while the train runs at a constant speed, so it also slows a train down.
			const bool dynamicMargin = run_->settings.safetyMargin.kind == SafetyMarginKind::Dynamic;
			if (dynamicMargin || (accelerating && candidateSpeed > speed && run_->settings.safetyMargin.kind != SafetyMarginKind::Fixed)) {
				const double slowsBy = total_train_resistances(speed, As.gradient, As.curvature) / (total_train_mass * massFactor) * timestep;
				const double coasting = std::max(0.0, speed - std::max(0.0, slowsBy));
				const double marginCap = marginSafeSpeedLimit(head, speed, candidateSpeed,
					run_->infra.routes[indexOfRoute].sequence_of_block_sections.data(),
					run_->infra.routes[indexOfRoute].N_Block_Sections, coasting);
				const double lowest = dynamicMargin ? std::min(candidateSpeed, brakingCurveSpeed(speed, As)) : speed;
				if (marginCap < candidateSpeed) {
					candidateSpeed = std::max(lowest, marginCap);
					candidateHead = head + (candidateSpeed < speed ? candidateSpeed : 0.5 * (speed + candidateSpeed)) * timestep;
					marginCapped = true;
				}
			}
			bool continueCached;
			const double Braking_Distance = europeanVitalComputerWithListsImproved(head, std::max(speed, candidateSpeed),
				time_seconds - 1, run_->infra.routes[indexOfRoute].sequence_of_block_sections.data(),
				run_->infra.routes[indexOfRoute].N_Block_Sections, continueCached);
			const bool mustBrake = continueCached || speed > V_lim || !isShortOfBrakingPoint(head, Braking_Distance)
				|| (candidateSpeed > Vobmin && candidateHead >= Braking_Distance)
				|| overrunsTrainAhead(candidateHead, candidateSpeed)
				|| overrunsOwnStop(candidateHead, candidateSpeed)
				// Before a fall that its brakes cannot hold every start gives up a lower limit there: a standing train starts all the same.
				|| (speed > 0 && givesUpLimit(time_seconds, candidateHead, candidateSpeed));
			// Check only non-braking candidates; an active plan keeps its own force-bounded step.
			const bool infeasibleCandidate = !mustBrake && speed > 0 && candidateSpeed < brakingCurveSpeed(speed, As);
			// Acceleration phase
			if (!mustBrake && !infeasibleCandidate && (accelerating || marginCapped)) {
				instant_train_speed[time_seconds] = candidateSpeed;
				instant_spatial_position[time_seconds] = candidateHead;

				setStepBranch(marginCapped && dynamicMargin ? TrajectoryBranch::FollowLeader : TrajectoryBranch::Accelerate);
				instant_train_tractive_effort[time_seconds] = marginCapped
					? total_train_mass * massFactor * (candidateSpeed - speed) / timestep + total_train_resistances(speed, As.gradient, As.curvature)
					: tractiveEffort(instant_train_speed[time_seconds - 1]);
				instant_train_power_consumption[time_seconds] = instant_train_tractive_effort[time_seconds] * instant_train_speed[time_seconds - 1];
				train_energy_consumption(time_seconds);
				temp = time_seconds;
				stop = time_seconds;
				if (!BX.empty())
					BX[time_seconds] = Braking_Distance;
				currentXob = Xobmin;
				currentVob = Vobmin;
				counter = 0;
				GradientExceptionInBraking = false;
			}

			// Braking Phase
			else if ((mustBrake || infeasibleCandidate)
				&& (instant_spatial_position[time_seconds - 1] < run_->infra.routes[indexOfRoute].x_of_end_node * 1000)
				&& (speed > 0 || (speed == 0 && mustBrake))) {

				if (brokenDown) {
					// A broken-down train brakes to a stand on its braking curve from where it is, as for a stop target at the
					// end of that curve. A braking plan for a stop ahead brakes no harder, so the train stands at that stop or
					// before it.
					instant_train_speed[time_seconds] = brakingCurveSpeed(speed, As);
					instant_spatial_position[time_seconds] = head + instant_train_speed[time_seconds] * timestep;
					GradientExceptionInBraking = false;
					setStepBranch(TrajectoryBranch::BreakdownBraking);
					counter = 0;
				} else if (speed == 0 || infeasibleCandidate || (speed > V_lim && isShortOfBrakingPoint(head, Braking_Distance))) {
					fullBrakingStep(time_seconds, As);
					counter = 0;
				} else
					brakingStep(time_seconds, As, run_->infra.routes[indexOfRoute].sequence_of_block_sections.data(),
						run_->infra.routes[indexOfRoute].N_Block_Sections, V_lim);
				// The dynamic margin may ask for more than the braking plan, which counts on the track ahead of both trains.
				if (dynamicMargin && marginCapped && candidateSpeed < instant_train_speed[time_seconds]) {
					counter = 0;
					// A slower train stays longer on a fall, which can take it past its next stop. Full braking holds that stop.
					if (overrunsOwnStop(candidateHead, candidateSpeed) || givesUpLimit(time_seconds, candidateHead, candidateSpeed)) {
						fullBrakingStep(time_seconds, As, true);
					} else {
						instant_train_speed[time_seconds] = candidateSpeed;
						instant_spatial_position[time_seconds] = candidateHead;
						setStepBranch(TrajectoryBranch::FollowLeader);
						GradientExceptionInBraking = false;
					}
				}

				if (stepBranch == static_cast<int>(TrajectoryBranch::FullBraking)) {
					instant_train_tractive_effort[time_seconds] =
						-(brakingEffort((time_seconds - temp - 1) * timestep)
							+ gradient_resistances(As.gradient)
							+ curvature_resistances(As.curvature)
							- total_train_resistances(instant_train_speed[time_seconds - 1], As.gradient, As.curvature));
				} else {
					instant_train_tractive_effort[time_seconds] = total_train_mass * massFactor * (instant_train_speed[time_seconds] - speed) / timestep
						+ total_train_resistances(speed, As.gradient, As.curvature);
				}
				instant_train_power_consumption[time_seconds] =
					instant_train_tractive_effort[time_seconds] * instant_train_speed[time_seconds - 1];
				train_energy_consumption(time_seconds);
				// A fallback from rest must not restart an active station's dwell clock.
				if (speed > 0)
					stop = time_seconds;
				if (!BX.empty())
					BX[time_seconds] = Braking_Distance;
				currentXob = Xobmin;
				currentVob = Vobmin;
				if (speed > 0 && instant_train_speed[time_seconds] == 0)
					noteStandingTrainForLockups(*run_, *this, time_seconds);
			}

			// Cruising Phase
			else if (!mustBrake && !accelerating && speed > 0) {
				instant_train_speed[time_seconds] = candidateSpeed;
				instant_spatial_position[time_seconds] = candidateHead;
				const double cruisingEffort = total_train_resistances(speed, As.gradient, As.curvature);
				instant_train_tractive_effort[time_seconds] = cruisingEffort;
				instant_train_power_consumption[time_seconds] = cruisingEffort * speed;
				setStepBranch(TrajectoryBranch::Cruise);
				train_energy_consumption(time_seconds);
				temp = time_seconds;
				stop = time_seconds;
				if (!BX.empty())
					BX[time_seconds] = Braking_Distance;
				currentXob = Xobmin;
				currentVob = Vobmin;
				counter = 0;
				GradientExceptionInBraking = false;
			}

			double leaderHead = 0;
			const MovementAuthority* liveLeader = IsTrainCoupling || IsTrainInFollowingMode
				? currentFollowingAuthority(head, speed, leaderHead)
				: nullptr;
			const bool followingStep = updateVirtualCoupling(time_seconds, liveLeader, leaderHead, head);

			/*******************  Virtual Coupling Following mode equations  ***************************************************************************************************************************/

			// With the dynamic margin marginSafeSpeedLimit already holds a train back to the speed of its leader.
			if (followingStep && !dynamicMargin) {
				// The first coupling step keeps the normal result. Later steps are proposals, not overrides.
				const bool stationaryHold = speed == 0 && (V_lim == 0 || (As.endNode.X * 1000 - head < kAtPointM && (stopAtEndOfAs || As.endNode.respectOrder || Bs.state == SignalState::Red)));
				if (CounterFollowingMode > 1 && liveLeader && liveLeader->TrainInfo.trainDescription == LeadingTrainInFollowingMode
					&& !mustBrake && !infeasibleCandidate && !IsTrainStoppedForEoA && !StoppedForServiceStop && !stationaryHold
					&& std::isfinite(liveLeader->TrainInfo.TrainSpeed) && std::isfinite(liveLeader->TrainInfo.Acceleration)) {
					const double mass = total_train_mass * massFactor;
					const double resistance = total_train_resistances(speed, As.gradient, As.curvature);
					const double minimum = brakingCurveSpeed(speed, As);
					const double maximum = std::max(0.0, speed + (tractiveEffort(speed) - resistance) / mass * timestep);
					// Hold the speed of the leader plus the step of its acceleration, within the force bounds of this train.
					double proposedSpeed = liveLeader->TrainInfo.TrainSpeed + liveLeader->TrainInfo.Acceleration * timestep;
					// Inside a safety margin that grew with speed, cut traction and coast until the gap is as long as the margin again,
					// less the distance that the gap still grows by while this train speeds up to the leader. Where coasting would not
					// slow the train, downhill, a train that is not slower than its leader brakes gently, so that the gap still opens.
					if (run_->settings.safetyMargin.kind != SafetyMarginKind::Fixed) {
						const double behind = std::max(0.0, liveLeader->TrainInfo.TrainSpeed - speed);
						const double gain = (maximum - speed) / timestep;
						const double growth = gain > 0 ? behind * behind / (2 * gain) : 0.0;
						if (head - growth > leaderHead) {
							double coasting = speed - resistance / mass * timestep;
							if (coasting >= speed && speed >= liveLeader->TrainInfo.TrainSpeed)
								coasting = speed - kDropBackBrakingShare * max_train_decelaration * timestep;
							proposedSpeed = std::min(proposedSpeed, std::min(speed, coasting));
						}
					}
					// Bound the final leader-relative intent by this train's own actual-start force interval.
					proposedSpeed = std::min(V_lim, std::max(minimum, std::min(maximum, std::max(0.0, proposedSpeed))));
					const double proposedHead = head + speed * timestep;
					if (std::isfinite(proposedHead) && std::isfinite(proposedSpeed) && proposedHead >= head && proposedSpeed >= 0
						&& proposedSpeed >= minimum && proposedSpeed <= maximum && proposedSpeed <= V_lim
						&& proposedHead <= instant_spatial_position[time_seconds] && proposedSpeed <= instant_train_speed[time_seconds]
						&& isShortOfBrakingPoint(proposedHead, Braking_Distance) && !overrunsOwnStop(proposedHead, proposedSpeed)) {
						instant_spatial_position[time_seconds] = proposedHead;
						instant_train_speed[time_seconds] = proposedSpeed;
						instant_train_tractive_effort[time_seconds] = mass * (proposedSpeed - speed) / timestep + resistance;
						instant_train_power_consumption[time_seconds] = instant_train_tractive_effort[time_seconds] * speed;
						train_energy_consumption(time_seconds);
						temp = time_seconds;
						stop = time_seconds;
						counter = 0;
						setStepBranch(TrajectoryBranch::FollowLeader);
					}
				}
			}

			/**************************************************************************************************************************/

			// Release of signalling system when the train exits simulation
			if (instant_spatial_position[time_seconds - 1] >= run_->infra.routes[indexOfRoute].x_of_end_node * 1000)
				leaveRouteAtEnd(time_seconds);
			/*else if (instant_spatial_position[i-1]<0){instant_train_speed[i]=0; instant_spatial_position[i]=-9999; instant_train_power_consumption[i]=-9999; }*/

			/**************************************************************************************************************************/

			// Standing Train Conditions
			if (instant_train_speed[time_seconds - 1] == 0) {
				standingTrainStep(time_seconds, As, head, mustBrake, stopAtEndOfAs, V_lim, BsIndex);
				if (instant_train_speed[time_seconds] == 0 && !OutOfSimulation)
					noteStandingTrainForLockups(*run_, *this, time_seconds);
			}

			if (!OutOfSimulation)
				recordTrainAhead(time_seconds);

			// Update the status of Infrastructure elements on the route of the train
			if (time_seconds > 0) {
				UpdateInfrastructureElementStatus(*run_,
					run_->infra.routes[indexOfRoute].InfrastructureElements, time_seconds,
					instant_spatial_position[time_seconds - 1],
					instant_spatial_position[time_seconds],
					instant_train_speed[time_seconds - 1],
					trainDescription);
			}
		}
		/***********************************************************************************************************************/
		else {
			instant_train_speed[time_seconds] = 0.0;
			instant_spatial_position[time_seconds] = Start_Node_X * 1000;
			instant_block_section_occupied[time_seconds] = kOutsideRoute;
			instant_train_power_consumption[time_seconds] = 0.0;
			instant_train_tractive_effort[time_seconds] = 0.0;
		}
	} else {
		instant_block_section_occupied[time_seconds] = kOutsideRoute;
	}
}

void Train::locateHead(int time_seconds, Arc& As, int& BsIndex, int& AsIndex) {
	// Determination of the right Block Section
	const Route& route = run_->infra.routes[indexOfRoute];
	const Section* const sections = route.sequence_of_block_sections.data();
	const double head = instant_spatial_position[time_seconds - 1];
	int found = sectionUnder(head, sections, route.N_Block_Sections);
	// Of the first section and a later one that hold the head the later one counts.
	if (found == 0 && !route.sectionsInOrder)
		for (int h = 1; h < route.N_Block_Sections; h++)
			if (head < sections[h].end_node.X * 1000 && head >= sections[h].start_node.X * 1000) {
				found = h;
				break;
			}
	if (found >= 0) {
		const Section& source = sections[found];
		if (bsSource == &source && route.arcSpeedsSet && Bs.total_arcs == source.total_arcs && Bs.ID == source.ID) {
			// Only what the signalling writes changes between the steps.
			Bs.code = source.code;
			Bs.state = source.state;
			Bs.exit_speed = source.exit_speed;
			for (int j = 0; j < Bs.total_arcs; j++) {
				Bs.arcs_in_signalling_block_section[j].speedInBraking = source.arcs_in_signalling_block_section[j].speedInBraking;
				Bs.arcs_in_signalling_block_section[j].signalSpeedLimit = source.arcs_in_signalling_block_section[j].signalSpeedLimit;
			}
		} else {
			Bs = source;
			bsSource = &source;
		}
		BsIndex = found;
		instant_block_section_occupied[time_seconds] = found;
	}

	// Determination of the right running Arc
	for (int j = 0; j < Bs.total_arcs; j++) {
		if ((instant_spatial_position[time_seconds - 1] < Bs.arcs_in_signalling_block_section[j].endNode.X * 1000)
			&& (instant_spatial_position[time_seconds - 1] >= Bs.arcs_in_signalling_block_section[j].startNode.X * 1000)) {
			As = Bs.arcs_in_signalling_block_section[j];
			AsIndex = j;
		}
	}
}

void Train::accelerationCandidate(int time_seconds, const Arc& As, double V_lim, double& candidateSpeed, double& candidateHead) {
	// This part of the code below instead has been updated to consider the train crusing (and not accelerating like before) is the Traction Surplus with respect to the motion resistances is null. In other words the train is now considered crusing when traction and resistance forces are equal.
	double Traction_Surplus = 0;
	Traction_Surplus = tractiveEffort(instant_train_speed[time_seconds - 1]) - total_train_resistances(instant_train_speed[time_seconds - 1], As.gradient, As.curvature);

	// Compute instant speed
	candidateSpeed = instant_train_speed[time_seconds - 1] + (Traction_Surplus) / (total_train_mass * massFactor) * timestep;

	if (candidateSpeed < 0)
		candidateSpeed = 0;

	if (candidateSpeed > V_lim)
		candidateSpeed = V_lim;

	double Scruis = 0;
	Scruis = instant_spatial_position[time_seconds - 1] + candidateSpeed * timestep;

	// Compute spatial position of the train at current time based on Traction Surplus sign (i.e. whether it is 0, negative or positive)
	if (Traction_Surplus == 0) {
		candidateHead = Scruis;
	} else {
		candidateHead = instant_spatial_position[time_seconds - 1]
			+ ((total_train_mass * massFactor) / (Traction_Surplus)) * instant_train_speed[time_seconds - 1]
				* (candidateSpeed - instant_train_speed[time_seconds - 1]);

		if (candidateHead < Scruis) {
			candidateHead = instant_spatial_position[time_seconds - 1] + instant_train_speed[time_seconds - 1] * timestep + 0.5 * ((candidateSpeed - instant_train_speed[time_seconds - 1]) / timestep) * pow(timestep, 2);
		}
	}
}

void Train::releaseSectionsUnder(double head) {
	const Route& route = run_->infra.routes[indexOfRoute];
	for (int h = 0; h < route.N_Block_Sections; ++h) {
		const Section& section = route.sequence_of_block_sections[h];
		// A train without a length at the end of its route is on the last section.
		if (section.start_node.X * 1000 <= head && (section.end_node.X * 1000 > head - train_length || h + 1 == route.N_Block_Sections))
			releaseSectionLeft(*run_, route.sequence_of_block_sections.data(), route.N_Block_Sections, h);
	}
}

void Train::leaveRouteAtEnd(int time_seconds) {
	End_Time = time_seconds - 1;
	if (destinationTerminationRequested)
		destinationTerminated = true;
	instant_train_speed[time_seconds] = 0;
	instant_spatial_position[time_seconds] = -9999;
	instant_train_power_consumption[time_seconds] = -9999;
	instant_train_tractive_effort[time_seconds] = -9999;
	Xobmin = run_->infra.routes[indexOfRoute].x_of_end_node * 1000;
	Vobmin = run_->infra.routes[indexOfRoute].sequence_of_block_sections[run_->infra.routes[indexOfRoute].N_Block_Sections - 1].arcs_in_signalling_block_section[run_->infra.routes[indexOfRoute].sequence_of_block_sections[run_->infra.routes[indexOfRoute].N_Block_Sections - 1].total_arcs - 1].speedInBraking; /*This is the speedInBraking of the last Arc of the Route*/
	releaseSectionsUnder(run_->infra.routes[indexOfRoute].x_of_end_node * 1000);
	OutOfSimulation = true;
}

void Train::leaveNetworkAtStop(int time_seconds) {
	const double head = instant_spatial_position[time_seconds - 1];
	End_Time = time_seconds - 1;
	instant_train_speed[time_seconds] = 0;
	instant_spatial_position[time_seconds] = -9999;
	instant_train_power_consumption[time_seconds] = -9999;
	instant_train_tractive_effort[time_seconds] = -9999;
	releaseSectionsUnder(head);
	// A train that follows another is decoupled from it; one that was only closing in stops doing so without a notice.
	if (IsTrainInFollowingMode) {
		EG_LOG(SimEvents, Info) << "At time instant " << time_seconds << " train " << trainDescription << " is decoupled from train "
								<< LeadingTrainInFollowingMode << ", because it ends its run\n";
		run_->vcMsgTimestep.push_back(time_seconds);
		run_->vcMsgTrain.push_back(trainDescription);
		run_->vcMsgText.push_back("Decoupled");
	}
	IsTrainCoupling = false;
	IsTrainInFollowingMode = false;
	LeadingTrainInFollowingMode = kNoneId;
	IsInUnintentionalDecoupling = false;
	CounterFollowingMode = 0;
	StoppedForServiceStop = false;
	CurrentServiceStop = kNoneId;
	CurrentServiceStopPlatform = kNoneId;
	currentServiceStopPlatformNumber = 0;
	leftNetworkAtStop = true;
	OutOfSimulation = true;
}

bool Train::updateVirtualCoupling(int time_seconds, const MovementAuthority* liveLeader, double leaderHead, double head) {
	// Determination of Train Coupling phase for Virtual Coupling
	if ((IsTrainCoupling == 1) && liveLeader
		&& liveLeader->TrainInfo.trainDescription == Predicted_MA_To_CoupleAt.TrainInfo.trainDescription
		&& ((IsTrainInFollowingMode == 0) || (IsInUnintentionalDecoupling == 1))
		&& (std::abs(instant_train_speed[time_seconds] - liveLeader->TrainInfo.TrainSpeed) < run_->settings.virtualCouplingSpeedToleranceMs)
		&& (std::abs(this->Predicted_MA_To_CoupleAt.RelativePosEoA - instant_spatial_position[time_seconds - 1]) <= run_->settings.virtualCouplingDistanceM)) {
		// When the condition above occurs then the train is transitioning towards the following mode
		IsInUnintentionalDecoupling = false;
		IsTrainCoupling = false;														   // So we set the ending of the Coupling transition period
		IsTrainInFollowingMode = true;													   // And the activation of the following mode
		LeadingTrainInFollowingMode = Predicted_MA_To_CoupleAt.TrainInfo.trainDescription; // Setting the trainDescription of the train which is leading during Virtual Coupling
																						   // Sending a message that train is in following mode
		EG_LOG(SimEvents, Info) << "At time instant " << time_seconds << " train " << trainDescription << " is virtually coupled to train " << LeadingTrainInFollowingMode << "\n";

		//-------------------------------
		// GUI notification
		run_->vcMsgTimestep.push_back(time_seconds);
		run_->vcMsgTrain.push_back(trainDescription);
		run_->vcMsgText.push_back("Virtually coupled");
		//-------------------------------
	}

	/*******************  Virtual Coupling Following mode equations  ***************************************************************************************************************************/

	if ((IsTrainInFollowingMode == 1) && (IsInUnintentionalDecoupling == 0)) {
		CounterFollowingMode++; // This sets the number of time steps that the train is in following mode
		if (run_->settings.safetyMargin.kind == SafetyMarginKind::Dynamic && liveLeader && run_->etcsMaStep > 0)
			if (const Train* const leader = run_->trainNamed(liveLeader->TrainInfo.trainDescription))
				coupledPositionErrorM = std::max(coupledPositionErrorM, positionErrorsAtNextSignals(*leader, run_->etcsMaStep));
		// if the train has fallen more than the coupling distance behind the EoA of the train ahead, then interrupt the following mode and let the train to go free
		if (liveLeader && liveLeader->TrainInfo.trainDescription == LeadingTrainInFollowingMode
			&& leaderHead - head > run_->settings.virtualCouplingDistanceM) {
			IsInUnintentionalDecoupling = true;
			CounterFollowingMode = 0; // set also the CounterFollowingMode to 0 again

			EG_LOG(SimEvents, Info) << "At time instant " << time_seconds << " train " << trainDescription << " is unintentionally decoupling from train " << LeadingTrainInFollowingMode << " because it could not reach the same speeds\n";

			//-------------------------------
			// GUI notification
			run_->vcMsgTimestep.push_back(time_seconds);
			run_->vcMsgTrain.push_back(trainDescription);
			run_->vcMsgText.push_back("Unintentional\ndecoupling");
			//-------------------------------
		}
		return true;
	}
	coupledPositionErrorM = 0;
	return false;
}

void Train::standingTrainStep(int time_seconds, const Arc& As, double head, bool mustBrake, bool stopAtEndOfAs, double V_lim, int BsIndex) {
	// A replacement authority's approved stationary step also constrains node handling.
	const bool authorityHold = IsTrainStoppedForEoA || (mustBrake && BrakingForEoA && instant_train_speed[time_seconds] == 0 && instant_spatial_position[time_seconds] == head);
	// On its join approach the fixed-block section beyond holds only the partner, which the train closes up to.
	const bool closedBorder = isClosedBorder(run_->infra.routes[indexOfRoute], Bs, BsIndex, As) && !inJoinApproach(As.endNode.X * 1000);

	// Calling short of the node of a stop (shortCallStop), at the place where the train stands, until it leaves there
	const double shortCall = shortCallStop >= 0 && StationDepartures[shortCallStop] < 0 ? stopRouteMetres(shortCallStop) : -1.0;
	if (shortCall >= instant_spatial_position[time_seconds - 1] && shortCall - instant_spatial_position[time_seconds - 1] < kAtPointM) {
		serviceStopStep(time_seconds, shortCallArc(As), head, authorityHold, BsIndex);
	}

	// Stopping at a station for an estabilished dwell time
	else if (((As.endNode.X * 1000 - instant_spatial_position[time_seconds - 1]) < kAtPointM) && stopAtEndOfAs) {
		serviceStopStep(time_seconds, As, head, authorityHold, BsIndex);
	}

	// Stopping at a checkpoint Node where a certain train order must be respected
	else if ((As.endNode.X * 1000 - instant_spatial_position[time_seconds - 1] < kAtPointM) && (As.endNode.respectOrder == 1)) {
		counter = 0;
		bool Cond_To_Stop_Train = isAspectRestrictive(Bs);


		if ((Cond_To_Stop_Train == 0) && (authorityHold == 0) && !closedBorder) { // the checkpoint Node can coincide with an ETCS3 EoA, that is why the train can depart from this Node only after having verified that the checkpoint does not coincide with an ETCS3 EoA or that the EoA has been deleted
			setStepBranch(TrajectoryBranch::LeaveTrainOrder);
			instant_train_speed[time_seconds] = kRestartSpeedMs;
			instant_spatial_position[time_seconds] = As.endNode.X * 1000 + kRestartOffsetM;
			BrakingForEoA = false; // setting back to false BrakingForEoa since the train starts to move again
		}
		// otherwise it has to be stopped
		else {
			setStepBranch(TrajectoryBranch::HoldAtTrainOrder);
			instant_train_speed[time_seconds] = 0;
			instant_spatial_position[time_seconds] = authorityHold ? head : As.endNode.X * 1000 - kStopHoldbackM;
		}

		instant_train_power_consumption[time_seconds] = 0;
		instant_train_tractive_effort[time_seconds] = 0;
		train_energy_consumption(time_seconds);
	}

	// Stopping at a Red Signal
	else if (As.endNode.X * 1000 - instant_spatial_position[time_seconds - 1] < kAtPointM) {
		setStepBranch(TrajectoryBranch::AtSignal);

		// also a signal can coincide with an ETCS3 EoA, that is why a train must stop at the signal also if this not red but and ETCS 3 EoA exists
		// On its join approach a red signal toward the partner does not hold the train. A closed single-track zone that begins there does.
		const Route& route = run_->infra.routes[static_cast<std::size_t>(indexOfRoute)];
		const bool closedZone = reportedFront(head, kAtPointM, route.sequence_of_block_sections.data(), route.N_Block_Sections) < As.endNode.X * 1000;
		if ((Bs.state == SignalState::Red && !inJoinApproach(As.endNode.X * 1000)) || (authorityHold == 1) || closedBorder || closedZone) {
			instant_spatial_position[time_seconds] = authorityHold ? head : As.endNode.X * 1000 - kStopHoldbackM;
			instant_train_speed[time_seconds] = 0;
		} else {
			instant_spatial_position[time_seconds] = As.endNode.X * 1000 + kRestartOffsetM;
			instant_train_speed[time_seconds] = kRestartSpeedMs;
			BrakingForEoA = false; // setting BrakingForEoA to false since the train starts moving again
		}
		instant_train_power_consumption[time_seconds] = 0;
		instant_train_tractive_effort[time_seconds] = 0;
		train_energy_consumption(time_seconds);
		counter = 0;
	}
	// if noone of the previous conditions is verified it means that the train is stopped at an ETCS3 EoA
	else if (this->IsTrainStoppedForEoA == 1) {
		instant_train_speed[time_seconds] = 0;
		instant_spatial_position[time_seconds] = head;
		setStepBranch(TrajectoryBranch::HoldAtAuthority);
		instant_train_power_consumption[time_seconds] = 0;
		instant_train_tractive_effort[time_seconds] = 0;
		train_energy_consumption(time_seconds);
		counter = 0;
	}

	// if the speed limit on the Arc is 0: this case happens only when the BACC is implemented
	if (V_lim == 0 && !OutOfSimulation) {
		counter = 0;
		setStepBranch(TrajectoryBranch::ZeroSpeedLimit);
		instant_train_speed[time_seconds] = 0;
		instant_spatial_position[time_seconds] = instant_spatial_position[time_seconds - 1];
		instant_train_power_consumption[time_seconds] = 0;
		instant_train_tractive_effort[time_seconds] = 0;
		train_energy_consumption(time_seconds);
	}
	GradientExceptionInBraking = false;
}

void Train::serviceStopStep(int time_seconds, const Arc& As, double head, bool authorityHold, int BsIndex) {
	this->StoppedForServiceStop = true; // Stating that the train is stopping at a station to perform a service stop
	setStepBranch(TrajectoryBranch::ServiceStop);
	double stoptime = 0;
	double dep_time = 0;
	counter = 0;
	// The train is held kStopHoldbackM before the node, as at every stop, also by an end of authority at the node or beyond it, such
	// as the one in front of a closure that starts at the stop: there the timetable point finds its arrival
	// (computeArrivalAndDepartureAtLocation). Only an end of authority short of that place keeps the train where it stands. It is the
	// one that the train stopped at or, in the step in which it comes to a stand for it, the one that it brakes for.
	const double holdback = As.endNode.X * 1000 - kStopHoldbackM;
	const double standAt =
		authorityHold && isPastStopHoldback(holdback, IsTrainStoppedForEoA ? Last_MA_StoppedAt.RelativePosEoA : Xobmin) ? head : holdback;
	const int s = serviceStopOf(As.endNode.stationName);
	if (s >= 0) {
		this->CurrentServiceStop = Stations[s].stationName; // Setting the name of the station the train is currently stopping at
		this->CurrentServiceStopPlatform = Stations[s].stationPlatformId;
		this->currentServiceStopPlatformNumber = stationPlatformNumber[s];
		recordCurrentServiceStopArrival(time_seconds);

		EG_LOG(SimStep, Debug) << "At time " << time_seconds << " Train" << this->trainDescription << " is stopping at " << this->CurrentServiceStop << " at " << this->CurrentServiceStopPlatform << "\n";

		stoptime = Stations[s].StopTime;
		dep_time = earliestDepartureAt(s);
		if (Stations[s].StepStopped == 0) {
			stop = time_seconds;
			StationStandStarts[s] = time_seconds * timestep;
		}
		Stations[s].StepStopped++;
		if (Stations[s].StepStopped > Stations[s].StopTime)
			stoptime = 0;
	}
	// A dispatching measure or a breakdown ends the run here: the train leaves the network once it has dwelt and a breakdown no
	// longer keeps it there (runEndStandUntil), whatever its planned departure and the signal ahead. Until then it stands. A train
	// that continues as another one here stands until the handover takes it off (applyRollingStockHandovers).
	if (s >= 0 && s == runEndStop) {
		if ((time_seconds - stop) > stoptime && time_seconds >= runEndStandUntil && !isPendingHandover(*run_, continuesIn)) {
			leaveNetworkAtStop(time_seconds);
			return;
		}
		instant_train_speed[time_seconds] = 0;
		instant_spatial_position[time_seconds] = standAt;
		instant_train_power_consumption[time_seconds] = 0;
		instant_train_tractive_effort[time_seconds] = 0;
		train_energy_consumption(time_seconds);
		return;
	}


	const bool closedBorder = isClosedBorder(run_->infra.routes[indexOfRoute], Bs, BsIndex, As) && !inJoinApproach(As.endNode.X * 1000);
	// The rear part of a split does not leave its first stop while the part ahead stands in its way.
	const bool behindPartAhead = s >= 0 && s == runStartStop && partInTheWay(time_seconds) >= 0;

	// Check if in this Station the train has also to respect a given OL Order
	if (As.endNode.respectOrder == 1) {
		bool Condition_To_Stop_Train = isAspectRestrictive(Bs);
		// The train can leave the station only if it has satisfied the min dwell time and the signal aspect is non restrictive and there is not condition to stop the train becasue of an ETCS 3 EoA
		if ((Condition_To_Stop_Train == 0) && ((time_seconds - stop) > stoptime) && (time_seconds > dep_time) && (authorityHold == 0) && !closedBorder
			&& connectionHold < 0 && !behindPartAhead) {
			instant_train_speed[time_seconds] = kRestartSpeedMs;
			instant_spatial_position[time_seconds] = As.endNode.X * 1000 + kRestartOffsetM;
			recordCurrentServiceStopDeparture(time_seconds);
			this->StoppedForServiceStop = false; // Stating that the train is no longer stoppoed at a service station
			this->CurrentServiceStop = kNoneId;	 // This states that the train is no longer stopping at the service station
		}
		// Otherwise the train has to remain stopped at the station
		else {
			instant_train_speed[time_seconds] = 0;
			instant_spatial_position[time_seconds] = standAt;
		}
	}
	// If the station Node does not have to respect a specific train order, the train has to be stopped at the station for the dwell time and can depart only after that ensuring that it does not have to respect any ETCS 3 EoA at that station
	else {
		// A platform at the end of a block section is also the stopping point of that block's signal: the train waits there while the
		// signal is red, but for a red signal toward its partner on its join approach.
		const bool signalAtPlatformIsRed = Bs.total_arcs > 0
			&& std::fabs(Bs.arcs_in_signalling_block_section[Bs.total_arcs - 1].endNode.X - As.endNode.X) < 1e-9
			&& Bs.state == SignalState::Red && !inJoinApproach(As.endNode.X * 1000);
		// A connection hold keeps the train here as well (holdConnections).
		if (((time_seconds - stop) <= stoptime) || (time_seconds <= dep_time) || (authorityHold == 1) || signalAtPlatformIsRed || closedBorder
			|| connectionHold >= 0 || behindPartAhead) {
			instant_train_speed[time_seconds] = 0;
			instant_spatial_position[time_seconds] = standAt;
		} else {
			instant_train_speed[time_seconds] = kRestartSpeedMs;
			instant_spatial_position[time_seconds] = As.endNode.X * 1000 + kRestartOffsetM;
			recordCurrentServiceStopDeparture(time_seconds);
			this->StoppedForServiceStop = false; // Stating that the train is no longer stoppoed at a service station
			this->CurrentServiceStop = kNoneId;	 // This states that the train is no longer stopping at the service station
			this->CurrentServiceStopPlatform = kNoneId;
			this->currentServiceStopPlatformNumber = 0;
			BrakingForEoA = false; // setting the variable Braking for EoA to false since the train is starting to move again
		}
	}
	instant_train_power_consumption[time_seconds] = 0;
	instant_train_tractive_effort[time_seconds] = 0;
	train_energy_consumption(time_seconds);
}

bool Train::dwellsAtServiceStop(int step) const {
	if (!StoppedForServiceStop)
		return false;
	const int s = serviceStopOf(CurrentServiceStop);
	if (s < 0)
		return false;
	if (connectionHold >= 0)
		return true;
	// serviceStopStep counts the next step before it compares, and the dwell is over once the count passes StopTime.
	const int next = step + 1;
	const double stoptime = Stations[s].StepStopped + 1 > Stations[s].StopTime ? 0 : Stations[s].StopTime;
	return (next - stop) <= stoptime || next <= earliestDepartureAt(s);
}

double Train::earliestDepartureAt(int s) const {
	return s == runStartStop && departureNotBefore > ScheduledDepartures[s] ? departureNotBefore : ScheduledDepartures[s];
}

double Train::runEndRouteMetres() const {
	if (runEndStop < 0 || runEndStop >= numStations || stationBlockSection[runEndStop] < 0 || stationArc[runEndStop] < 0)
		return std::numeric_limits<double>::infinity();
	return stopRouteMetres(runEndStop);
}

Arc Train::shortCallArc(const Arc& arc) const {
	Arc stopArc = arc;
	stopArc.endNode.X = stopRouteMetres(shortCallStop) / 1000;
	stopArc.endNode.stationName = Stations[static_cast<std::size_t>(shortCallStop)].stationName;
	stopArc.endNode.respectOrder = false;
	return stopArc;
}

int Train::partInTheWay(int step) const {
	if (step <= 0)
		return -1;
	const auto previous = static_cast<std::size_t>(step - 1);
	const Route& route = run_->infra.routes[static_cast<std::size_t>(indexOfRoute)];
	const double head = instant_spatial_position[previous];
	const auto first = route.sequence_of_block_sections.begin();
	const auto last = first + route.N_Block_Sections;
	const auto section = std::find_if(first, last, [head](const Section& candidate) {
		return head >= candidate.start_node.X * 1000 && head < candidate.end_node.X * 1000;
	});
	if (section == last)
		return -1;
	// Every part ahead counts, so that a rear part stays behind the parts ahead of one that left the network at the stop.
	for (int index = partAhead; index >= 0; index = run_->trains[static_cast<std::size_t>(index)].partAhead) {
		const Train& ahead = run_->trains[static_cast<std::size_t>(index)];
		if (!ahead.CanEnter || ahead.OutOfSimulation || previous >= ahead.instant_spatial_position.size())
			continue;
		const double aheadHead = ahead.instant_spatial_position[previous];
		if (!isMovingBlockLevel(section->SignallingLevel)) {
			const std::vector<std::string> conflicts = conflictingSectionIds(*run_, *section);
			const std::vector<std::string> under =
				routeSectionsUnder(run_->infra.routes[static_cast<std::size_t>(ahead.indexOfRoute)], aheadHead, ahead.train_length);
			if (std::any_of(under.begin(), under.end(), [&conflicts](const std::string& id) {
					return std::find(conflicts.begin(), conflicts.end(), id) != conflicts.end();
				}))
				return index;
			continue;
		}
		// Both started at the node of the same stop, from where the tail of the part ahead is measured on this route.
		const double aheadTail = stopNodeMetres(runStartStop) + aheadHead - ahead.stopNodeMetres(ahead.runStartStop) - ahead.train_length;
		if (aheadTail - head <= run_->settings.endOfAuthorityMarginM)
			return index;
	}
	return -1;
}

bool Train::joinsOnto(int other) const {
	if (!joinApproachClear)
		return false;
	// A train that stands for the join keeps its own partner, so the chain ends at the train that stood first. The count only guards
	// against a cycle.
	std::size_t count = 0;
	for (int index = joinPartner; index >= 0 && count < run_->trains.size(); index = run_->trains[static_cast<std::size_t>(index)].joinPartner, ++count)
		if (index == other)
			return true;
	return false;
}

bool Train::isPartAhead(int other) const {
	for (int index = partAhead; index >= 0; index = run_->trains[static_cast<std::size_t>(index)].partAhead)
		if (index == other)
			return true;
	return false;
}

int Train::serviceStopOf(const std::string& name) const {
	int latest = -1;
	for (int s = 0; s < numStations; s++)
		if (Stations[s].StepStopped > 0)
			latest = s;
	if (latest >= 0 && Stations[latest].stationName == name && StationDepartures[latest] < 0)
		return latest;
	int last = -1;
	for (int s = runStartStop; s < numStations; s++) {
		if (Stations[s].stationName != name)
			continue;
		if (s > latest)
			return s;
		last = s;
	}
	return last;
}

void Train::recordCurrentServiceStopArrival(int time_seconds) {
	if (time_seconds < 0 || isNoneId(CurrentServiceStop))
		return;

	const int s = serviceStopOf(CurrentServiceStop);
	if (s >= 0 && StationArrivals[s] < 0) {
		StationArrivals[s] = time_seconds * timestep;
		StationArrivalNames[s] = CurrentServiceStop;
	}
}

void Train::recordCurrentServiceStopDeparture(int time_seconds) {
	if (time_seconds < 0 || isNoneId(CurrentServiceStop))
		return;

	const int s = serviceStopOf(CurrentServiceStop);
	if (s >= 0 && Stations[s].StepStopped > 0 && StationDepartures[s] < 0)
		StationDepartures[s] = time_seconds * timestep;
}
