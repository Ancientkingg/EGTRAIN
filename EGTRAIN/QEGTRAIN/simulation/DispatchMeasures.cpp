#include "simulation/DispatchMeasures.h"

#include "scene/SceneIds.h"
#include "simulation/PassengerJourneys.h"
#include "simulation/PassengerRouting.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"
#include "util/TimeFormat.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {
std::string formatDwellSeconds(double value) {
	const double absolute = std::fabs(value);
	if (absolute == std::floor(absolute) && absolute < 1e15)
		return std::to_string(static_cast<long long>(absolute));
	char buffer[64];
	std::snprintf(buffer, sizeof buffer, "%.1f", absolute);
	return buffer;
}
// The number of stops of the train.
int stopCount(const Train& train) {
	return std::min(train.numStations, static_cast<int>(train.Stations.size()));
}

// True when the train can end its run at the stop: a stop at the end of an arc of its route where it halts.
bool endableStop(const Train& train, int stop) {
	return train.stationBlockSection[stop] >= 0 && train.stationArc[stop] >= 0 && haltsAtStop(train, stop);
}

// The first stop from `from` on where the train can end its run (endableStop), or -1 when there is none.
int endableStopFrom(const Train& train, int from) {
	for (int stop = std::max(0, from); stop < stopCount(train); ++stop)
		if (endableStop(train, stop))
			return stop;
	return -1;
}

// The first call of the train at station from its stop `from` on, or -1.
int callAt(const Train& train, const std::string& station, int from) {
	for (int stop = std::max(0, from); stop < stopCount(train); ++stop)
		if (train.Stations[static_cast<std::size_t>(stop)].stationName == station)
			return stop;
	return -1;
}

// endTrainRun from the call `requested` of the train, or for -1 from its next stop, the stop where it stands included: for a
// complete cancellation, or else for a station behind the train.
MeasureEffect endTrainRunFrom(Train& train, int requested, bool complete) {
	MeasureEffect effect;
	effect.trainDescription = train.trainDescription;
	if (train.OutOfSimulation) {
		effect.outcome = MeasureOutcome::AlreadyLeft;
		return effect;
	}
	const bool entered = train.CanEnter;
	// A train that has not entered and is cancelled completely, or from its first stop, does not enter.
	if (!entered && (complete || requested == train.runStartStop)) {
		train.OutOfSimulation = true;
		effect.outcome = MeasureOutcome::NotEntered;
		return effect;
	}
	if (complete)
		effect.outcome = MeasureOutcome::EndsAtNextStop;
	else if (requested < 0)
		effect.outcome = MeasureOutcome::StationBehind;
	else
		effect.outcome = MeasureOutcome::EndsAtStop;
	int end = endableStopFrom(train, requested >= 0 ? requested : advanceFirstStop(train, 0));
	if (end < 0) {
		if (!entered) {
			train.OutOfSimulation = true;
			effect.outcome = MeasureOutcome::NotEntered;
		} else {
			effect.outcome = MeasureOutcome::NoStopLeft;
		}
		return effect;
	}
	// The return of a short turn, which has not entered and is cancelled back to the stop where it starts, does not enter, so that
	// its handover is dissolved.
	if (!entered && train.runStartStop > 0 && end <= train.runStartStop) {
		train.OutOfSimulation = true;
		effect.outcome = MeasureOutcome::NotEntered;
		return effect;
	}
	if (end != requested && effect.outcome == MeasureOutcome::EndsAtStop)
		effect.outcome = MeasureOutcome::CannotEndThere;
	if (train.runEndStop >= 0 && train.runEndStop <= end) {
		effect.outcome = MeasureOutcome::AlreadyEndsEarlier;
		end = train.runEndStop;
	}
	train.runEndStop = end;
	effect.endStation = train.Stations[static_cast<std::size_t>(end)].stationName;
	return effect;
}

} // namespace

int shortTurnStop(const Train& train, const std::string& station) {
	return callAt(train, station, std::max(advanceFirstStop(train, 0), train.runStartStop + 1));
}

MeasureEffect endTrainRun(Train& train, const std::string& fromStation) {
	if (fromStation.empty())
		return endTrainRunFrom(train, -1, true);
	// From the first stop that the train has not left; its first stop (Train::runStartStop) before it enters.
	return endTrainRunFrom(train, callAt(train, fromStation, advanceFirstStop(train, 0)), false);
}

std::string shortTurnLayoutRefusal(const std::vector<Route>& routes, const std::list<StationPlatform>& platforms, const Train& train, int stop,
	const Train& returning) {
	const std::string code = "scene.measure.short_turn.";
	if (&train == &returning)
		return code + "self";
	if (train.compositionId != returning.compositionId)
		return code + "composition";
	if (stop <= train.runStartStop || stop >= stopCount(train) || !endableStop(train, stop))
		return code + "station";
	const int returnStop = callAt(returning, train.Stations[static_cast<std::size_t>(stop)].stationName, returning.runStartStop);
	if (returnStop < 0 || returnStop + 1 >= stopCount(returning) || returning.ScheduledDepartures[returnStop] < 0)
		return code + "return_station";
	if (returning.standby && returnStop != 0)
		return code + "return_start";
	const Node& arrival = train.Stations[static_cast<std::size_t>(stop)];
	const std::string& platformId = returning.Stations[static_cast<std::size_t>(returnStop)].stationPlatformId;
	const auto platform = std::find_if(platforms.begin(), platforms.end(), [&arrival](const StationPlatform& candidate) {
		return candidate.ID == arrival.stationPlatformId && candidate.StationID == arrival.stationName;
	});
	if (platformId != arrival.stationPlatformId || platform == platforms.end() || platform->length < train.train_length)
		return code + "platform";
	const Route& route = routes[static_cast<std::size_t>(returning.indexOfRoute)];
	// The return halts at the stop where the handover forms it (haltsAtStop), so only its place on the route counts.
	if (route.reversed_direction == routes[static_cast<std::size_t>(train.indexOfRoute)].reversed_direction
		|| returning.Stations[static_cast<std::size_t>(returnStop)].X <= route.x_of_start_node || returning.stationBlockSection[returnStop] < 0
		|| returning.stationArc[returnStop] < 0)
		return code + "turn";
	return {};
}

std::string shortTurnRefusalText(const std::string& code) {
	static const std::pair<const char*, const char*> kTexts[] = {
		{"self", "a train cannot continue as itself"},
		{"composition", "the two trains have different compositions"},
		{"station", "the train cannot end its run there"},
		{"return_station", "the return train does not leave from there"},
		{"return_start", "the standby train does not start at the station where the train turns"},
		{"platform", "the return train leaves from another platform, or the platform is shorter than the train"},
		{"turn", "no route of the return train turns there"},
		{"passed", "the train has passed the station or ends its run before it"},
		{"return_entered", "the return train has entered or does not run"},
		{"cycle", "the train is to form its own return train"},
	};
	for (const auto& [key, text] : kTexts)
		if (code == std::string("scene.measure.short_turn.") + key)
			return text;
	return {};
}

namespace {
// True when train is formed from returning through a chain of pending handovers, so that returning would wait for itself.
bool isFormedFrom(const SimulationRun& run, const Train& train, const Train& returning) {
	if (!isPendingHandover(run, train.formedIn))
		return false;
	for (const int index : run.handovers[static_cast<std::size_t>(train.formedIn)].predecessors) {
		const Train& predecessor = run.trains[static_cast<std::size_t>(index)];
		if (&predecessor == &returning || isFormedFrom(run, predecessor, returning))
			return true;
	}
	return false;
}

// The short turn of the train by measure in step t (applyMeasure).
MeasureEffect shortTurn(SimulationRun& run, Train& train, const DispatchMeasure& measure, int t) {
	MeasureEffect effect;
	effect.trainDescription = train.trainDescription;
	effect.endStation = measure.fromStation;
	effect.outcome = MeasureOutcome::ShortTurnRefused;
	const auto found = std::find_if(run.trains.begin(), run.trains.end(), [&measure](const Train& candidate) {
		return candidate.serviceId == measure.returnServiceId && candidate.serviceOccurrence == measure.returnOccurrence;
	});
	effect.returnTrain = found != run.trains.end() ? found->trainDescription
												   : measure.returnServiceId + "-" + std::to_string(measure.returnOccurrence);
	const int stop = train.OutOfSimulation ? -1 : shortTurnStop(train, measure.fromStation);
	if (found == run.trains.end() || found->CanEnter || found->OutOfSimulation)
		effect.refusal = "scene.measure.short_turn.return_entered";
	else if (stop < 0 || (train.runEndStop >= 0 && train.runEndStop < stop) || train.runEndStandUntil > 0.0)
		effect.refusal = callAt(train, measure.fromStation, train.runStartStop + 1) < 0 ? "scene.measure.short_turn.station"
																						: "scene.measure.short_turn.passed";
	else
		effect.refusal = shortTurnLayoutRefusal(run.infra.routes, run.platforms, train, stop, *found);
	if (effect.refusal.empty() && isFormedFrom(run, train, *found))
		effect.refusal = "scene.measure.short_turn.cycle";
	// The call where the return starts: its first at the station (shortTurnLayoutRefusal checked that it has one).
	const int returnStop = effect.refusal.empty() ? callAt(*found, measure.fromStation, found->runStartStop) : -1;
	if (effect.refusal.empty() && returnStop < 0)
		effect.refusal = "scene.measure.short_turn.return_station";
	if (!effect.refusal.empty())
		return effect;
	Train& returning = *found;
	for (const int replaced : {train.continuesIn, returning.formedIn})
		if (isPendingHandover(run, replaced))
			dissolveRollingStockHandover(run, replaced, t, "measure " + measure.id + " short turns train " + train.trainDescription);
	// At the call that was checked: on a route that calls at the station more than once, endTrainRun could take an earlier one.
	endTrainRunFrom(train, stop, false);
	effect.outcome = MeasureOutcome::ShortTurned;
	// The return starts at its call at the station, entering when a train that starts there would, and has waited there so far.
	returning.startAtStop(returnStop);
	const auto at = static_cast<std::size_t>(returnStop);
	const double ready = returning.ScheduledDepartures[at] - returning.Stations[at].dwellTime;
	const double arrival = returning.ScheduledArrivals[at];
	returning.departure_time = std::max(0.0, arrival >= 0 ? std::min(ready, arrival) : ready);
	const auto waited = std::min(static_cast<std::size_t>(std::max(0, t)), returning.instant_spatial_position.size());
	for (std::size_t step = 0; step < waited; ++step)
		returning.instant_spatial_position[step] = returning.Start_Node_X * 1000;
	RollingStockHandover handover;
	handover.predecessors = {static_cast<int>(&train - run.trains.data())};
	handover.successors = {static_cast<int>(&returning - run.trains.data())};
	handover.predecessorStops = {stop};
	handover.minTurnaroundSeconds = measure.turnaroundSeconds >= 0 ? measure.turnaroundSeconds : run.settings.defaultTurnaroundSeconds;
	train.continuesIn = returning.formedIn = static_cast<int>(run.handovers.size());
	returning.formedFrom = train.trainDescription;
	returning.formedFromTrains = {train.trainDescription};
	run.handovers.push_back(std::move(handover));
	return effect;
}

// " (1 transferring passenger)", " (2 transferring passengers)", or empty for a connection hold that names none.
std::string transferringClause(const DispatchMeasure& measure) {
	const std::size_t count = measure.transferringPassengers.size();
	if (count == 0)
		return {};
	return " (" + std::to_string(count) + (count == 1 ? " transferring passenger)" : " transferring passengers)");
}

// Orders transfer connections, and the index of a train among them, by the train that waits.
struct ConnectingOrder {
	bool operator()(const RunTransferConnection& connection, int connecting) const { return connection.connecting < connecting; }
	bool operator()(int connecting, const RunTransferConnection& connection) const { return connecting < connection.connecting; }
};

// The effect of a connection hold on the train, which is record number `record` of SimulationRun::appliedMeasures, at step t.
MeasureEffect holdTrain(SimulationRun& run, Train& train, const DispatchMeasure& measure, int record, int t) {
	MeasureEffect effect;
	effect.trainDescription = train.trainDescription;
	effect.endStation = measure.fromStation;
	const int stop = train.StoppedForServiceStop && !train.OutOfSimulation ? train.serviceStopOf(train.CurrentServiceStop) : -1;
	if (stop < 0 || train.Stations[static_cast<std::size_t>(stop)].stationName != measure.fromStation) {
		effect.outcome = MeasureOutcome::NotStanding;
		return effect;
	}
	// A new hold takes over from one that holds the train already, which ends now.
	if (train.connectionHold >= 0)
		for (MeasureEffect& earlier : run.appliedMeasures[static_cast<std::size_t>(train.connectionHold)].effects)
			if (earlier.trainDescription == train.trainDescription && earlier.heldSeconds < 0)
				earlier.heldSeconds = t - run.appliedMeasures[static_cast<std::size_t>(train.connectionHold)].step;
	effect.outcome = MeasureOutcome::Held;
	train.connectionHold = record;
	train.connectionHeldStop = stop;
	return effect;
}

// The time of day at which the hold of the record ends: a passenger who reaches the platform before it boards the held train.
double holdEnd(const SimulationRun& run, const AppliedMeasure& record) {
	return static_cast<double>(run.settings.startingSimulationTime) + record.step + record.measure.holdSeconds;
}

// The trips around the one that the passenger rides or waits for, in the journey that the passenger is on.
struct TripsAround {
	const Trip* previous = nullptr; // The trip before, or null.
	const Trip* current = nullptr;	// The trip of Passenger::current_TripID, or null.
	const Trip* next = nullptr;		// The trip after, or null.
};

TripsAround tripsAround(const Passenger& passenger) {
	TripsAround around;
	for (const Journey& journey : passenger.Journeys) {
		if (journey.ID != passenger.current_JourneyID || journey.isFinished())
			continue;
		for (auto trip = journey.Trips.begin(); trip != journey.Trips.end(); ++trip)
			if (trip->TripID == passenger.current_TripID) {
				around.current = &*trip;
				if (trip != journey.Trips.begin())
					around.previous = &*std::prev(trip);
				if (std::next(trip) != journey.Trips.end())
					around.next = &*std::next(trip);
				break;
			}
		break;
	}
	return around;
}

bool boardsHere(const Trip* trip, const Train& train, const Node& stop) {
	return trip && trip->TrainServiceDescription == train.trainDescription && trip->Dep_Station_ID == stop.stationName
		&& trip->Dep_Station_Platform_ID == stop.stationPlatformId;
}

// The stop that the train leaves in step t + 1 unless it holds a connection there: a stop where it stands, its dwell is over, its
// planned departure has come, it can be boarded and that is not its last; -1 for none.
int departingStop(const Train& train, int t) {
	if (!train.CanEnter || train.OutOfSimulation || !train.StoppedForServiceStop || train.dwellsAtServiceStop(t))
		return -1;
	const int stop = train.serviceStopOf(train.CurrentServiceStop);
	const int count = std::min(train.numStations, static_cast<int>(train.Stations.size()));
	if (stop < 0 || stop >= count - 1 || (train.runEndStop >= 0 && stop >= train.runEndStop) || train.ScheduledDepartures[stop] < 0
		|| !haltsAtStop(train, stop))
		return -1;
	return stop;
}

// The walk in seconds of a passenger who changes from the feeder at its stop `feederStop` to the train at its stop `stop`.
double transferWalkSeconds(const SimulationRun& run, const Train& feeder, int feederStop, const Train& train, int stop) {
	return passenger_routing::walkingSeconds(feeder.stationPlatformNumber[feederStop], train.stationPlatformNumber[stop],
		run.settings.passengerWalkingSecondsPerPlatform);
}

// The time of day at which the passengers of the feeder of the connection are ready to board the train at its stop `stop`, after
// the walk from the platform of the feeder. For a feeder that has stood at the station and whose passengers are not ready at step t,
// from the step in which it came to a stand, and at least one step after it, as passengers who alight in that step may do so after
// the train has boarded. Otherwise from its predicted arrival at its next call there, unless it still stands at that call, or below 0
// when it is not predicted there.
double feederReadyTime(SimulationRun& run, const RunTransferConnection& connection, const Train& train, int stop, int t) {
	const Train& feeder = run.trains[static_cast<std::size_t>(connection.feeder)];
	const double start = run.settings.startingSimulationTime;
	// The last call at the station where the feeder has stood, and when its passengers are ready from it.
	int stood = stopCount(feeder) - 1;
	while (stood >= 0
		&& (feeder.StationStandStarts[stood] < 0 || feeder.Stations[static_cast<std::size_t>(stood)].stationName != connection.station))
		--stood;
	const double stoodReady =
		stood < 0 ? -1.0 : start + feeder.StationStandStarts[stood] + std::max(1.0, transferWalkSeconds(run, feeder, stood, train, stop));
	if (stoodReady > start + t)
		return stoodReady;
	int call = -1;
	const double arrival = run.passengerJourneys.predictedArrival(run, connection.feeder, connection.station, t + 1, &call);
	if (arrival < 0 || call < 0)
		return -1.0;
	// A feeder that still stands at that call has brought its passengers, also when it came early and is predicted at its plan.
	return call == stood ? stoodReady : arrival + transferWalkSeconds(run, feeder, call, train, stop);
}

// The time of day until which the connection needs to hold the train at its stop `stop` in step t: when the passengers of its feeder
// are ready to board (feederReadyTime), if that is after step t and before the wait of the connection ends; below 0 otherwise.
double connectionHoldUntil(SimulationRun& run, const RunTransferConnection& connection, const Train& train, int stop, int t) {
	const double start = run.settings.startingSimulationTime;
	const double waitEnd = start + train.connectionReadyStep + connection.maxWaitSeconds;
	if (connection.station != train.Stations[static_cast<std::size_t>(stop)].stationName || start + t + 1 >= waitEnd)
		return -1.0;
	const double ready = feederReadyTime(run, connection, train, stop, t);
	return ready > start + t && ready < waitEnd ? ready : -1.0;
}

// Holds the train at its stop `stop` from step t + 1 for the connection, up to the end of its wait. In a run with passengers the
// hold names the transferring passengers of the feeder: those on board of it whose next trip boards the train here, and those who
// have left it and walk to the train and reach it before the wait ends.
void holdForConnection(SimulationRun& run, Train& train, int stop, const RunTransferConnection& connection, int t) {
	const Train& feeder = run.trains[static_cast<std::size_t>(connection.feeder)];
	const Node& node = train.Stations[static_cast<std::size_t>(stop)];
	DispatchMeasure measure;
	measure.id = connection.id;
	measure.type = MeasureType::HoldConnection;
	measure.serviceId = train.serviceId;
	measure.occurrence = train.serviceOccurrence;
	measure.fromStation = node.stationName;
	measure.feederTrain = feeder.trainDescription;
	measure.holdSeconds = train.connectionReadyStep + connection.maxWaitSeconds - (t + 1);
	measure.timeSeconds = t + 1;
	measure.source = MeasureSource::Automatic;
	if (!run.passengers.empty()) {
		const PassengerFlow& flow = run.passengerFlow;
		const double now = static_cast<double>(run.settings.startingSimulationTime) + t;
		const double deadline = now + 1 + measure.holdSeconds;
		for (int position : flow.waitingFor(flow.platformNumber(node.stationName, node.stationPlatformId), flow.trainNumber(train.trainDescription))) {
			const TripsAround legs = tripsAround(flow.passenger(position));
			if (boardsHere(legs.current, train, node) && legs.previous && legs.previous->TrainServiceDescription == feeder.trainDescription
				&& legs.previous->IsTripCompleted && legs.previous->Arr_Station_ID == node.stationName
				&& legs.current->Actual_Departure_Time < deadline
				&& (legs.current->Actual_Departure_Time > now || legs.previous->Actual_Arrival_Time == now))
				measure.transferringPassengers.push_back(position);
		}
		for (int position : flow.onBoardArrivingAt(feeder.trainDescription, node.stationName))
			if (boardsHere(tripsAround(flow.passenger(position)).next, train, node))
				measure.transferringPassengers.push_back(position);
	}
	applyMeasure(run, measure, t + 1);
}

// Counts in the record the transferring passengers that it names who have boarded the train at the held stop, and says whether one
// of them still walks from the feeder to the train and reaches it before the hold ends. A transfer with no walk can alight after
// the train has boarded in the step.
bool transfersPending(const SimulationRun& run, const Train& train, AppliedMeasure& record, int t) {
	const DispatchMeasure& measure = record.measure;
	const Node& stop = train.Stations[static_cast<std::size_t>(train.connectionHeldStop)];
	const double now = static_cast<double>(run.settings.startingSimulationTime) + t;
	const double deadline = holdEnd(run, record);
	bool pending = false;
	int boarded = 0;
	for (int position : measure.transferringPassengers) {
		const Passenger& passenger = run.passengerFlow.passenger(position);
		const TripsAround legs = tripsAround(passenger);
		if (!boardsHere(legs.current, train, stop) || !legs.previous || legs.previous->TrainServiceDescription != measure.feederTrain)
			continue;
		if (passenger.Current_Train_Boarded == train.trainDescription)
			++boarded;
		else if (passenger.Current_Train_To_Wait == train.trainDescription && legs.current->Actual_Departure_Time < deadline
			&& (legs.current->Actual_Departure_Time > now || legs.previous->Actual_Arrival_Time == now))
			pending = true;
	}
	for (MeasureEffect& effect : record.effects)
		if (effect.trainDescription == train.trainDescription)
			effect.boardedPassengers = boarded;
	return pending;
}

using TransferConnections = std::vector<RunTransferConnection>::const_iterator;

// Holds the train in step t for one of its transfer connections [first, last), or keeps or ends the hold that it has.
void holdForTransfers(SimulationRun& run, Train& train, TransferConnections first, TransferConnections last, int t) {
	if (train.connectionHold >= 0) {
		AppliedMeasure& record = run.appliedMeasures[static_cast<std::size_t>(train.connectionHold)];
		const int stop = train.connectionHeldStop;
		const bool pending = !record.measure.transferringPassengers.empty() && transfersPending(run, train, record, t);
		const auto held = std::find_if(first, last, [&record](const RunTransferConnection& connection) { return connection.id == record.measure.id; });
		if (!train.OutOfSimulation && train.StoppedForServiceStop && train.runEndStop != stop && t + 1 - record.step < record.measure.holdSeconds
			&& (pending || (held != last && connectionHoldUntil(run, *held, train, stop, t) >= 0)))
			return;
		// A train that left the network in this step left at step t; one that is released leaves at step t + 1.
		for (MeasureEffect& effect : record.effects)
			if (effect.trainDescription == train.trainDescription && effect.heldSeconds < 0)
				effect.heldSeconds = (train.OutOfSimulation ? t : t + 1) - record.step;
		train.connectionHold = -1;
	}
	const int stop = departingStop(train, t);
	if (stop < 0) {
		train.connectionReadyStep = -1;
		return;
	}
	if (train.connectionReadyStep < 0)
		train.connectionReadyStep = t + 1;
	const RunTransferConnection* best = nullptr;
	double bestUntil = -1.0;
	for (auto connection = first; connection != last; ++connection) {
		const double until = connectionHoldUntil(run, *connection, train, stop, t);
		if (until > bestUntil) {
			best = &*connection;
			bestUntil = until;
		}
	}
	if (best != nullptr)
		holdForConnection(run, train, stop, *best, t);
}

// A train that dwell control holds at the stop where it stands, and whose run now ends there in step t, is held no longer: it
// leaves the network once the dwell without the hold is over, or at once when that is past. The added seconds of the stop and
// their record in SimulationRun::appliedMeasures keep only the time that the train was already held.
void endDwellControlHold(SimulationRun& run, Train& train, int t) {
	const int stop = train.runEndStop;
	if (stop < 0 || stop >= Train::kMaxTimetableStations || train.OutOfSimulation || !train.StoppedForServiceStop
		|| train.serviceStopOf(train.CurrentServiceStop) != stop || train.StationDwellControlSeconds[stop] <= 0.0)
		return;
	Node& node = train.Stations[static_cast<std::size_t>(stop)];
	const double added = train.StationDwellControlSeconds[stop];
	// Without the hold the train would have left in step `baseline`; it leaves the stop in step StationStandStarts + StopTime.
	const double baseline = train.StationStandStarts[stop] + node.StopTime - added;
	const double held = std::min(added, std::max(0.0, t - baseline));
	node.StopTime += held - added;
	train.StationDwellControlSeconds[stop] = held;
	for (auto record = run.appliedMeasures.rbegin(); record != run.appliedMeasures.rend(); ++record)
		if (record->measure.source == MeasureSource::DwellControl && !record->effects.empty()
			&& record->effects.front().trainDescription == train.trainDescription && record->effects.front().endStation == node.stationName) {
			record->effects.front().dwellDeltaSeconds = held;
			break;
		}
	EG_LOG(SimEvents, Info) << "At time instant " << t << " dwell control stops holding train " << train.trainDescription << " at "
							<< node.stationName << ", where its run ends, after " << formatDwellSeconds(held) << " s\n";
}

// Writes the effect of measure on a train at step t to the run log.
void logMeasureEffect(const DispatchMeasure& measure, const MeasureEffect& effect, int t) {
	EG_LOG(SimEvents, Info) << "At time instant " << t
							<< (measure.source == MeasureSource::TimetableSwitch ? " timetable switch " : " measure ") << measure.id
							<< (measure.type == MeasureType::HoldConnection		? " holds train "
									   : measure.type == MeasureType::ShortTurn ? " turns train "
																				: " cancels train ")
							<< effect.trainDescription << ": it " << measureEffectText(effect) << "\n";
}
} // namespace

const AppliedMeasure& applyMeasure(SimulationRun& run, const DispatchMeasure& measure, int t) {
	AppliedMeasure applied;
	applied.measure = measure;
	applied.step = t;
	for (Train& train : run.trains) {
		if (train.serviceId != measure.serviceId || (measure.occurrence > 0 && train.serviceOccurrence != measure.occurrence))
			continue;
		switch (measure.type) {
			case MeasureType::CancelService:
				applied.effects.push_back(endTrainRun(train, measure.fromStation));
				endDwellControlHold(run, train, t);
				break;
			case MeasureType::ShortTurn:
				applied.effects.push_back(shortTurn(run, train, measure, t));
				if (applied.effects.back().outcome == MeasureOutcome::ShortTurned)
					endDwellControlHold(run, train, t);
				break;
			case MeasureType::HoldConnection:
				applied.effects.push_back(holdTrain(run, train, measure, static_cast<int>(run.appliedMeasures.size()), t));
				break;
		}
		logMeasureEffect(measure, applied.effects.back(), t);
	}
	run.appliedMeasures.push_back(std::move(applied));
	return run.appliedMeasures.back();
}

void holdConnections(SimulationRun& run, int t) {
	const std::vector<RunTransferConnection>& connections = run.transferConnections;
	for (auto first = connections.begin(); first != connections.end();) {
		const int connecting = first->connecting;
		const auto last = std::find_if(
			first, connections.end(), [connecting](const RunTransferConnection& connection) { return connection.connecting != connecting; });
		holdForTransfers(run, run.trains[static_cast<std::size_t>(connecting)], first, last, t);
		first = last;
	}
}

int transferConnectionMaxWait(const SimulationRun& run, int feeder, int connecting, const std::string& station) {
	const auto [first, last] = std::equal_range(run.transferConnections.begin(), run.transferConnections.end(), connecting,
		ConnectingOrder());
	int maxWait = -1;
	for (auto connection = first; connection != last; ++connection)
		if (connection->feeder == feeder && connection->station == station)
			maxWait = std::max(maxWait, connection->maxWaitSeconds);
	return maxWait;
}

double connectionHoldBoardingDeadline(const SimulationRun& run, const Train& train, int stop, int passenger) {
	if (train.connectionHold < 0 || train.connectionHeldStop != stop)
		return -1.0;
	const AppliedMeasure& record = run.appliedMeasures[static_cast<std::size_t>(train.connectionHold)];
	const std::vector<int>& named = record.measure.transferringPassengers;
	if (std::find(named.begin(), named.end(), passenger) == named.end())
		return -1.0;
	return holdEnd(run, record) - 1;
}

ConnectionHoldCount countConnectionHolds(const std::vector<AppliedMeasure>& applied) {
	ConnectionHoldCount count;
	// The station of the last hold of each train: a hold that follows one of the same train at the same station counts with it.
	std::unordered_map<std::string, std::string> lastHeldAt;
	for (const AppliedMeasure& record : applied)
		for (const MeasureEffect& effect : record.effects)
			if (effect.outcome == MeasureOutcome::Held) {
				std::string& station = lastHeldAt[effect.trainDescription];
				if (station != record.measure.fromStation) {
					station = record.measure.fromStation;
					++count.held;
				}
				count.passengers += effect.boardedPassengers;
			}
	return count;
}

std::string connectionHoldText(const AppliedMeasure& applied) {
	return "Holding for " + applied.measure.feederTrain + transferringClause(applied.measure);
}

void applyDueMeasures(SimulationRun& run, int t) {
	while (run.nextMeasure < run.measures.size() && run.measures[run.nextMeasure].timeSeconds <= t)
		applyMeasure(run, run.measures[run.nextMeasure++], t);
}

namespace {
// The measure of timetableSwitch at step t for the train: a cancellation from fromStation, recorded with the source
// MeasureSource::TimetableSwitch and the id of the switch.
DispatchMeasure switchMeasure(const RunTimetableSwitch& timetableSwitch, const Train& train, const std::string& fromStation, int t) {
	DispatchMeasure measure;
	measure.id = timetableSwitch.id;
	measure.type = MeasureType::CancelService;
	measure.serviceId = train.serviceId;
	measure.occurrence = train.serviceOccurrence;
	measure.fromStation = fromStation;
	measure.timeSeconds = t;
	measure.source = MeasureSource::TimetableSwitch;
	return measure;
}

// Ends the run of the train for timetableSwitch at step t, as a cancellation from fromStation does: completely for an empty
// fromStation, else at its call `stop`, which is given by its index so that a train that calls at a station twice ends at the call
// that was meant, or at its next stop for stop -1, a station behind the train. Records it as a measure of the switch in
// SimulationRun::appliedMeasures, as applyMeasure records a cancellation.
void endRunForSwitch(SimulationRun& run, const RunTimetableSwitch& timetableSwitch, Train& train, const std::string& fromStation, int stop,
	int t) {
	AppliedMeasure applied;
	applied.measure = switchMeasure(timetableSwitch, train, fromStation, t);
	applied.step = t;
	applied.effects.push_back(endTrainRunFrom(train, stop, fromStation.empty()));
	endDwellControlHold(run, train, t);
	logMeasureEffect(applied.measure, applied.effects.back(), t);
	run.appliedMeasures.push_back(std::move(applied));
}

// Applies the transition rule of timetableSwitch at step t (applyTimetableSwitches): with a variant train, a short turn of the train
// at the station into it with the turnaround of the case; without one, or when the short turn is refused, a cancellation from the
// station, at the first call there that the train has not left.
void applyTransition(SimulationRun& run, const RunTimetableSwitch& timetableSwitch, const RunTimetableTransition& transition, int t) {
	Train& train = run.trains[static_cast<std::size_t>(transition.train)];
	if (transition.continueAs >= 0 && !train.OutOfSimulation) {
		const Train& variant = run.trains[static_cast<std::size_t>(transition.continueAs)];
		DispatchMeasure measure = switchMeasure(timetableSwitch, train, transition.station, t);
		measure.type = MeasureType::ShortTurn;
		measure.returnServiceId = variant.serviceId;
		measure.returnOccurrence = variant.serviceOccurrence;
		if (applyMeasure(run, measure, t).effects.front().outcome == MeasureOutcome::ShortTurned)
			return;
	}
	const int stop = transition.station.empty() ? -1 : callAt(train, transition.station, advanceFirstStop(train, 0));
	endRunForSwitch(run, timetableSwitch, train, transition.station, stop, t);
}

// The ids of the sections that a track closure of the run closes in step t. Like a signal failure, a closure still closes its sections
// in the step of its end.
std::unordered_set<std::string> closedSectionsAt(const SimulationRun& run, int t) {
	std::unordered_set<std::string> closed;
	for (const SimulationIncident& incident : run.incidents) {
		const bool hasEnd = incident.hasEndSeconds || incident.endSeconds != 0.0;
		if (incident.type == IncidentType::TrackClosure && t >= incident.startSeconds && (!hasEnd || t <= incident.endSeconds))
			closed.insert(incident.resolvedSectionIDs.begin(), incident.resolvedSectionIDs.end());
	}
	return closed;
}

// The sections, each by its id and the direction in which a route runs over it (Route::reversed_direction), that some route leads
// on from into a closed section: the sections before which a closure stops a train going that way.
std::set<std::pair<std::string, bool>> sectionsBeforeClosure(const SimulationRun& run, const std::unordered_set<std::string>& closed) {
	std::set<std::pair<std::string, bool>> before;
	for (const Route& route : run.infra.routes)
		for (int h = 1; h < route.N_Block_Sections; ++h)
			if (closed.count(route.sequence_of_block_sections[static_cast<std::size_t>(h)].ID) > 0)
				before.emplace(route.sequence_of_block_sections[static_cast<std::size_t>(h - 1)].ID, route.reversed_direction);
	return before;
}

// The last stop that the train has not left where it can end its run (endableStop) and that lies before the first section of its
// remaining route, from its head up to where its run ends, that is closed; -1 when its remaining route crosses no closed section or
// no such stop lies before it. Before the train enters, its head is where it enters. A train whose run ends at the end of its route
// leaves the network there, so when another route leads on from its last section into a closed section (closedAfter, from
// sectionsBeforeClosure), the closure stops it at the end of its route: that counts as a closed section there.
int stopBeforeClosure(const SimulationRun& run, const Train& train, const std::unordered_set<std::string>& closed,
	const std::set<std::pair<std::string, bool>>& closedAfter, int t) {
	constexpr double kToleranceM = 1e-6;
	const Route& route = run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
	const bool moved = train.CanEnter && t > 0 && static_cast<std::size_t>(t - 1) < train.instant_spatial_position.size();
	const double head = moved ? train.instant_spatial_position[static_cast<std::size_t>(t - 1)] : train.Start_Node_X * 1000;
	const double runEnd = train.runEndRouteMetres();
	double closedStart = -1.0;
	for (int h = 0; h < route.N_Block_Sections && closedStart < 0.0; ++h) {
		const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		if (section.end_node.X * 1000 > head + kToleranceM && section.start_node.X * 1000 < runEnd - kToleranceM && closed.count(section.ID) > 0)
			closedStart = section.start_node.X * 1000;
	}
	if (closedStart < 0.0 && train.runEndStop < 0 && route.N_Block_Sections > 0) {
		const Section& last = route.sequence_of_block_sections[static_cast<std::size_t>(route.N_Block_Sections - 1)];
		if (closedAfter.count({last.ID, route.reversed_direction}) > 0)
			closedStart = last.end_node.X * 1000;
	}
	if (closedStart < 0.0)
		return -1;
	int last = -1;
	for (int stop = advanceFirstStop(train, 0); stop < stopCount(train) && (train.runEndStop < 0 || stop <= train.runEndStop); ++stop)
		if (endableStop(train, stop) && train.stopRouteMetres(stop) <= closedStart + kToleranceM)
			last = stop;
	return last;
}
} // namespace

void applyTimetableSwitches(SimulationRun& run, int t) {
	for (RunTimetableSwitch& timetableSwitch : run.timetableSwitches) {
		const bool started = t >= timetableSwitch.startSeconds;
		std::vector<int>& pending = timetableSwitch.pendingSuspended;
		for (auto index = pending.begin(); index != pending.end();) {
			Train& train = run.trains[static_cast<std::size_t>(*index)];
			if (t < timetableSwitch.announceSeconds && t < train.departure_time) {
				++index;
				continue;
			}
			endRunForSwitch(run, timetableSwitch, train, {}, -1, t);
			index = pending.erase(index);
		}
		if (!started || timetableSwitch.transitionApplied)
			continue;
		timetableSwitch.transitionApplied = true;
		for (const RunTimetableTransition& transition : timetableSwitch.transitions)
			applyTransition(run, timetableSwitch, transition, t);
		const std::unordered_set<std::string> closed = closedSectionsAt(run, t);
		if (closed.empty())
			continue;
		const std::set<std::pair<std::string, bool>> closedAfter = sectionsBeforeClosure(run, closed);
		const std::vector<RunTimetableTransition>& rules = timetableSwitch.transitions;
		for (const int index : timetableSwitch.oldPlanTrains) {
			Train& train = run.trains[static_cast<std::size_t>(index)];
			// A transition rule replaces the default transition for its train.
			if (train.OutOfSimulation || train.dormant()
				|| std::any_of(rules.begin(), rules.end(), [index](const RunTimetableTransition& rule) { return rule.train == index; }))
				continue;
			const int stop = stopBeforeClosure(run, train, closed, closedAfter, t);
			if (stop >= 0)
				endRunForSwitch(run, timetableSwitch, train, train.Stations[static_cast<std::size_t>(stop)].stationName, stop, t);
		}
	}
}

void applyBreakdownRunEnds(SimulationRun& run, int t) {
	for (std::size_t i = 0; i < run.incidents.size(); ++i) {
		const SimulationIncident& incident = run.incidents[i];
		if (incident.type != IncidentType::TrainBreakdown || !incident.endsRun)
			continue;
		// The breakdown acts on the trains that are in the network in one of its steps: those that run in step t, and those that
		// entered in step t - 1, the last step in which they moved.
		const bool hasEnd = incident.hasEndSeconds || incident.endSeconds != 0.0;
		const auto active = [&](int step) { return step >= incident.startSeconds && (!hasEnd || step < incident.endSeconds); };
		if (!active(t) && !active(t - 1))
			continue;
		for (std::size_t k = 0; k < run.trains.size(); ++k) {
			Train& train = run.trains[k];
			if (!train.CanEnter || train.OutOfSimulation || train.serviceId != incident.target
				|| (incident.hasOccurrence && train.serviceOccurrence != incident.occurrence))
				continue;
			const std::pair<std::size_t, std::size_t> applied(i, k);
			if (std::find(run.breakdownRunEnds.begin(), run.breakdownRunEnds.end(), applied) != run.breakdownRunEnds.end())
				continue;
			run.breakdownRunEnds.push_back(applied);
			const MeasureEffect effect = endTrainRun(train, incident.endStation);
			endDwellControlHold(run, train, t);
			if (train.runEndStop >= 0) {
				train.runEndStandUntil = std::max(train.runEndStandUntil, hasEnd ? incident.endSeconds : std::numeric_limits<double>::infinity());
				train.recordDirectIncident(incident, t * timestep,
					t > 0 && t - 1 < static_cast<int>(train.instant_spatial_position.size())
						? train.instant_spatial_position[static_cast<std::size_t>(t - 1)]
						: train.Start_Node_X * 1000);
			}
			EG_LOG(SimEvents, Info) << "At time instant " << t << " breakdown " << incident.id << " ends the run of train " << effect.trainDescription
									<< ": it " << measureEffectText(effect) << "\n";
		}
	}
}

const AppliedMeasure& recordDwellControlMeasure(SimulationRun& run, const Train& train, int stop, int t, double deltaSeconds) {
	const std::string station = stop >= 0 && static_cast<std::size_t>(stop) < train.Stations.size()
		? train.Stations[static_cast<std::size_t>(stop)].stationName.str()
		: std::string();
	AppliedMeasure applied;
	applied.measure.id = "dwell-control";
	applied.measure.serviceId = train.serviceId;
	applied.measure.occurrence = train.serviceOccurrence;
	applied.measure.fromStation = station;
	applied.measure.timeSeconds = t;
	applied.measure.source = MeasureSource::DwellControl;
	applied.step = t;
	MeasureEffect effect;
	effect.trainDescription = train.trainDescription;
	effect.outcome = deltaSeconds < 0.0 ? MeasureOutcome::DwellShortened : MeasureOutcome::DwellExtended;
	effect.endStation = station;
	effect.dwellDeltaSeconds = deltaSeconds;
	applied.effects.push_back(effect);
	EG_LOG(SimEvents, Info) << "At time instant " << t << " dwell control acts on train " << effect.trainDescription
							<< ": " << measureEffectText(effect) << "\n";
	run.appliedMeasures.push_back(std::move(applied));
	return run.appliedMeasures.back();
}

std::string measureEffectText(const MeasureEffect& effect) {
	switch (effect.outcome) {
		case MeasureOutcome::NotEntered:
			return "does not enter";
		case MeasureOutcome::EndsAtStop:
			return "ends at " + effect.endStation;
		case MeasureOutcome::EndsAtNextStop:
			return "ends at its next stop, " + effect.endStation;
		case MeasureOutcome::StationBehind:
			return "has passed the station and ends at its next stop, " + effect.endStation;
		case MeasureOutcome::CannotEndThere:
			return "cannot end its run at the station and ends at its next stop, " + effect.endStation;
		case MeasureOutcome::NoStopLeft:
			return "has no stop left to end at and runs to the end of its route";
		case MeasureOutcome::AlreadyLeft:
			return "had already left the network";
		case MeasureOutcome::AlreadyEndsEarlier:
			return "already ends at " + effect.endStation;
		case MeasureOutcome::Held:
			if (effect.heldSeconds < 0)
				return "waits at " + effect.endStation;
			return "waited at " + effect.endStation + " for " + std::to_string(effect.heldSeconds) + " s, "
				+ std::to_string(effect.boardedPassengers) + " boarded";
		case MeasureOutcome::NotStanding:
			return "did not stand at " + effect.endStation;
		case MeasureOutcome::DwellShortened:
			return "dwell shortened by " + formatDwellSeconds(effect.dwellDeltaSeconds) + " s at " + effect.endStation;
		case MeasureOutcome::DwellExtended:
			return "dwell extended by " + formatDwellSeconds(effect.dwellDeltaSeconds) + " s at " + effect.endStation;
		case MeasureOutcome::ShortTurned:
			return "ends at " + effect.endStation + " and continues as " + effect.returnTrain;
		case MeasureOutcome::ShortTurnRefused:
			return "does not turn at " + effect.endStation + " to continue as " + effect.returnTrain + ": " + shortTurnRefusalText(effect.refusal)
				+ " (" + effect.refusal + ")";
	}
	return {};
}

bool measureChangedTrain(const MeasureEffect& effect) {
	switch (effect.outcome) {
		case MeasureOutcome::NotEntered:
		case MeasureOutcome::EndsAtStop:
		case MeasureOutcome::EndsAtNextStop:
		case MeasureOutcome::StationBehind:
		case MeasureOutcome::CannotEndThere:
		case MeasureOutcome::Held:
		case MeasureOutcome::DwellShortened:
		case MeasureOutcome::DwellExtended:
		case MeasureOutcome::ShortTurned:
			return true;
		case MeasureOutcome::ShortTurnRefused:
		case MeasureOutcome::NoStopLeft:
		case MeasureOutcome::AlreadyLeft:
		case MeasureOutcome::AlreadyEndsEarlier:
		case MeasureOutcome::NotStanding:
			return false;
	}
	return false;
}

void MeasureQueue::open() {
	const std::lock_guard<std::mutex> lock(mutex_);
	measures_.clear();
	open_ = true;
}

bool MeasureQueue::submit(DispatchMeasure measure) {
	const std::lock_guard<std::mutex> lock(mutex_);
	if (!open_)
		return false;
	measures_.push_back(std::move(measure));
	return true;
}

std::vector<DispatchMeasure> MeasureQueue::take(bool close) {
	const std::lock_guard<std::mutex> lock(mutex_);
	std::vector<DispatchMeasure> taken;
	taken.swap(measures_);
	if (close)
		open_ = false;
	return taken;
}

void applyQueuedMeasures(SimulationRun& run, MeasureQueue& queue, int t, bool lastStep) {
	for (DispatchMeasure& measure : queue.take(lastStep)) {
		measure.source = MeasureSource::ByHand;
		measure.timeSeconds = t;
		applyMeasure(run, measure, t);
	}
}

std::vector<RunStop> runStops(const SimulationRun& run, const Train& train) {
	std::vector<RunStop> stops;
	const int count = std::min(train.numStations, static_cast<int>(train.Stations.size()));
	for (int stop = 0; stop < count; ++stop) {
		const Node& node = train.Stations[static_cast<std::size_t>(stop)];
		RunStop result{node.stationName, node.X * 1000.0};
		// Train::checkTrainArrDep gives the first and the last stop the position of their station when the run starts.
		if (node.X == 0 && (stop == 0 || stop == count - 1))
			for (const Stations& station : run.infra.stations)
				if (station.stationName == node.stationName) {
					result.routeMetres = station.X * 1000.0;
					break;
				}
		stops.push_back(std::move(result));
	}
	return stops;
}

std::vector<std::string> stopsAhead(const std::vector<RunStop>& stops, double headMetres) {
	// A head that stands at a stop is a little short of it.
	constexpr double kStandingToleranceMetres = 1.0;
	std::vector<std::string> ahead;
	for (const RunStop& stop : stops)
		if (headMetres < 0.0 || stop.routeMetres + kStandingToleranceMetres >= headMetres)
			ahead.push_back(stop.station);
	return ahead;
}

std::vector<SceneMeasure> byHandSceneMeasures(const SceneModel& model, const std::vector<AppliedMeasure>& applied) {
	std::vector<SceneMeasure> measures;
	SceneModel withMeasures;
	withMeasures.scenarios = model.scenarios;
	withMeasures.scenarios.emplace_back();
	for (const AppliedMeasure& record : applied) {
		const DispatchMeasure& measure = record.measure;
		if (measure.source != MeasureSource::ByHand)
			continue;
		SceneMeasure scene;
		scene.id = sceneUniqueMeasureId(withMeasures, "by_hand");
		scene.type = measure.type;
		scene.serviceId = measure.serviceId;
		scene.returnServiceId = measure.returnServiceId;
		scene.returnOccurrence = measure.returnOccurrence;
		scene.hasTurnaroundSeconds = measure.turnaroundSeconds >= 0;
		scene.turnaroundSeconds = std::max(0, measure.turnaroundSeconds);
		scene.hasOccurrence = measure.occurrence > 0;
		scene.occurrence = measure.occurrence > 0 ? measure.occurrence : 1;
		scene.timeSeconds = record.step;
		// The run names a station by its label (sceneStationLabel); the label of a station that the scene lacks is its id. Of the
		// stations with that label, one at which the service calls comes first, so that the saved measure validates.
		scene.fromStationId = measure.fromStation;
		if (!measure.fromStation.empty()) {
			const auto service = std::find_if(model.services.begin(), model.services.end(),
				[&measure](const SceneService& candidate) { return candidate.id == measure.serviceId; });
			const auto servedBy = [&service, &model](const std::string& stationId) {
				return service != model.services.end()
					&& std::any_of(service->stops.begin(), service->stops.end(),
						[&stationId](const SceneStop& stop) { return stop.stationId == stationId; });
			};
			bool found = false;
			for (const SceneStation& station : model.stations)
				if (sceneStationLabel(station) == measure.fromStation && (!found || servedBy(station.id))) {
					const bool served = servedBy(station.id);
					scene.fromStationId = station.id;
					found = true;
					if (served)
						break;
				}
		}
		withMeasures.scenarios.back().measures.push_back(scene);
		measures.push_back(std::move(scene));
	}
	return measures;
}

std::string appliedMeasureText(const AppliedMeasure& applied, long long startOffsetSeconds) {
	const DispatchMeasure& measure = applied.measure;
	const char* source = " (scenario): ";
	if (measure.source == MeasureSource::ByHand)
		source = " (by hand): ";
	else if (measure.source == MeasureSource::Automatic)
		source = " (automatic): ";
	else if (measure.source == MeasureSource::DwellControl)
		source = " (dwell control): ";
	else if (measure.source == MeasureSource::TimetableSwitch)
		source = " (timetable switch): ";
	std::string text = formatSimTime(applied.step, startOffsetSeconds) + " " + measure.id + source;
	if (applied.effects.empty())
		return text + "no train of service " + measure.serviceId + " in the run";
	if (measure.type == MeasureType::HoldConnection) {
		for (std::size_t n = 0; n < applied.effects.size(); ++n)
			text += (n > 0 ? "; " : "") + applied.effects[n].trainDescription + " holds the connection from " + measure.feederTrain
				+ transferringClause(measure) + ": " + measureEffectText(applied.effects[n]);
		return text;
	}
	for (std::size_t n = 0; n < applied.effects.size(); ++n)
		text += (n > 0 ? "; " : "") + applied.effects[n].trainDescription + " " + measureEffectText(applied.effects[n]);
	return text;
}
