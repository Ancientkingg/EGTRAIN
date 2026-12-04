#include "simulation/RollingStockHandover.h"

#include "simulation/RunOutputFile.h"
#include "simulation/Signalling.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"
#include "util/TimeFormat.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <list>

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

std::vector<std::string> routeSectionsUnder(const Route& route, double headMetres, double lengthMetres) {
	std::vector<std::string> ids;
	for (int h = 0; h < route.N_Block_Sections; ++h) {
		const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		if (section.end_node.X * 1000 > headMetres - lengthMetres && section.start_node.X * 1000 <= headMetres)
			ids.push_back(section.ID);
	}
	return ids;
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
		// The successors may enter on the sections under the predecessors, which the step before still occupied.
		std::vector<std::string> held;
		for (const int p : handover.predecessors) {
			const Train& predecessor = run.trains[static_cast<std::size_t>(p)];
			const std::vector<std::string> under = routeSectionsUnder(run.infra.routes[static_cast<std::size_t>(predecessor.indexOfRoute)],
				predecessor.instant_spatial_position[static_cast<std::size_t>(t - 1)], predecessor.train_length);
			held.insert(held.end(), under.begin(), under.end());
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
		// The predecessors leave keeping the sections that a successor stands on, which it occupies at the end of this step.
		std::vector<std::string> kept;
		double arrival = 0.0;
		for (const int s : handover.successors) {
			const Train& successor = run.trains[static_cast<std::size_t>(s)];
			const std::vector<std::string> under = routeSectionsUnder(run.infra.routes[static_cast<std::size_t>(successor.indexOfRoute)],
				successor.Start_Node_X * 1000, successor.train_length);
			kept.insert(kept.end(), under.begin(), under.end());
		}
		for (std::size_t k = 0; k < handover.predecessors.size(); ++k) {
			Train& predecessor = run.trains[static_cast<std::size_t>(handover.predecessors[k])];
			// The stand starts in the step after the train came to a stand, which the results give as its arrival.
			arrival = std::max(arrival, predecessor.StationStandStarts[handover.predecessorStops[k]] - timestep);
			predecessor.leaveNetworkAtStop(t, kept);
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

void dissolveRollingStockHandover(SimulationRun& run, int handover, int t, const std::string& reason) {
	RollingStockHandover& record = run.handovers[static_cast<std::size_t>(handover)];
	record.state = RollingStockHandover::State::Dissolved;
	record.step = t;
	record.reason = reason;
	for (const int s : record.successors)
		run.trains[static_cast<std::size_t>(s)].formedFrom.clear();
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
	if (train.OutOfSimulation || !train.CanEnter || !train.StoppedForServiceStop)
		return {};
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
	if (now >= train.earliestDepartureAt(stop) && train.heldBehindPartAhead(step))
		return "Waits for " + run.trains[static_cast<std::size_t>(train.partAhead)].trainDescription + " to clear";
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
