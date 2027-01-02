#include "simulation/PassengerJourneys.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>

using namespace std;
using passenger_routing::Leg;
using passenger_routing::Plan;
using passenger_routing::TrainState;

namespace {
int stopCount(const Train& train) {
	return max(0, min(train.numStations, static_cast<int>(train.Stations.size())));
}

// The stops that the train still serves, from the first of its timetable: all of them, those up to the stop where a dispatching
// measure ends its run (Train::runEndStop), or none for a dormant standby train (Train::dormant), which does not run.
int servedStopCount(const Train& train) {
	if (train.dormant())
		return 0;
	return train.runEndStop >= 0 ? min(stopCount(train), train.runEndStop + 1) : stopCount(train);
}

// The stops where the train can still be boarded, from the first of its timetable: all of them, those before the stop where a
// dispatching measure or a breakdown ends its run, or none when a measure cancelled it before it entered the network (it is out
// of the simulation and never entered, Train::CanEnter) or it is a dormant standby train, also one whose short turn was
// dissolved after its stops were opened. A passenger can miss the train only at a stop before this count.
int boardableStopCount(const Train& train) {
	if ((train.OutOfSimulation && !train.CanEnter) || train.dormant())
		return 0;
	return train.runEndStop >= 0 ? min(stopCount(train), train.runEndStop) : stopCount(train);
}

// Why the train no longer serves the stops after the one where its run ends (Train::runEndStop): a breakdown that keeps it there
// (Train::runEndStandUntil above 0) ended its run, a dispatching measure cancelled it.
PassengerEventReason runEndReason(const Train& train) {
	return train.runEndStandUntil > 0.0 ? PassengerEventReason::TrainEnded : PassengerEventReason::TrainCancelled;
}

// The last stop where the train stood (Node::StepStopped), or -1.
int lastStoodAt(const Train& train) {
	int last = -1;
	for (int stop = 0; stop < stopCount(train); ++stop)
		if (train.Stations[static_cast<size_t>(stop)].StepStopped > 0)
			last = stop;
	return last;
}

bool isStationName(const string& name) {
	return !name.empty() && !isNoneId(name);
}

int roundedSeconds(double seconds) {
	return static_cast<int>(lround(seconds));
}

// The journey the passenger is on, or null.
Journey* activeJourney(Passenger& passenger) {
	for (Journey& journey : passenger.Journeys)
		if (journey.ID == passenger.current_JourneyID && !journey.isFinished())
			return &journey;
	return nullptr;
}

// The number of trips before the trip with this ID; all of them when it is not there.
size_t tripsBefore(const Journey& journey, const string& tripId) {
	size_t before = 0;
	for (const Trip& trip : journey.Trips) {
		if (trip.TripID == tripId)
			break;
		++before;
	}
	return before;
}

// The passenger leaves the network at the station.
void leaveNetwork(Passenger& passenger, const string& station, const string& platformId, int now) {
	passenger.IsIntheNetwork = false;
	passenger.TimeExitedTheNetwork = now;
	passenger.StationExitedTheNetworkID = station;
	passenger.PlatformExitedTheNetworkID = platformId;
	passenger.current_location_ID = station;
	passenger.CurrentStatus = PassengerStatus::Outside;
	passenger.current_TripID = passenger.current_JourneyID = kNoneId;
	passenger.Current_Train_Boarded = passenger.Current_Train_To_Wait = kNoneId;
	passenger.Current_Arrival_Station = passenger.Current_Arrival_Platform = kNoneId;
	passenger.Current_WaitingStationID = passenger.Current_WaitingStationPlatformID = kNoneId;
}

// The passenger waits on the platform for the trip, which starts now.
void waitForTrip(Passenger& passenger, Trip& trip, int now) {
	trip.IsTripStarted = true;
	trip.Actual_Departure_Time = now;
	passenger.CurrentStatus = PassengerStatus::OnPlatform;
	passenger.IsIntheNetwork = true;
	passenger.current_location_ID = passenger.Current_WaitingStationID = trip.Dep_Station_ID;
	passenger.Current_WaitingStationPlatformID = trip.Dep_Station_Platform_ID;
	passenger.current_TripID = trip.TripID;
	passenger.Current_Train_To_Wait = trip.TrainServiceDescription;
	passenger.Current_Train_Boarded = kNoneId;
	passenger.Current_Arrival_Station = trip.Arr_Station_ID;
	passenger.Current_Arrival_Platform = trip.Arr_Station_Platform_ID;
}

// Where a passenger who gives up the trip `givenUp` (null for none) plans from at `now`: the time it is ready (seconds of the day)
// and the number of its platform. A passenger who has just alighted at alightedAtPlatform is there now. A passenger who waits for
// the trip is on its platform once the walk there is over; second 0 of the day is a time, and a trip that nothing has started
// has -9999, which leaves the passenger ready now without a platform.
pair<int, int> replanStart(const Trip* givenUp, int now, optional<int> alightedAtPlatform) {
	if (alightedAtPlatform || givenUp == nullptr || !givenUp->IsTripStarted || givenUp->Actual_Departure_Time < 0)
		return {now, alightedAtPlatform.value_or(0)};
	return {max(now, givenUp->Actual_Departure_Time), givenUp->depPlatformNumber};
}

// The kind of event of a plan made for this reason: the first plan, a better plan that the passenger chose, or a new plan because
// the old one could not be followed.
PassengerEventKind planKind(PassengerEventReason reason) {
	if (reason == PassengerEventReason::FirstPlan)
		return PassengerEventKind::Planned;
	return reason == PassengerEventReason::TrainLate || reason == PassengerEventReason::DirectTrain
			|| reason == PassengerEventReason::TimetableSwitch
		? PassengerEventKind::Switched
		: PassengerEventKind::Replanned;
}

// A time of the router as whole seconds of the day, -1 for none.
int32_t historyTime(double seconds) {
	return seconds >= 0 ? static_cast<int32_t>(lround(seconds)) : -1;
}

// Whether the incident applies in step t: from its start second up to its end second, and to the end of the run without an end.
// A signal failure or a track closure still blocks its sections in the step of its end; a breakdown releases its train then
// (Signalling.cpp).
bool incidentApplies(const SimulationIncident& incident, int t) {
	if (t < incident.startSeconds)
		return false;
	if (!incident.hasEndSeconds && incident.endSeconds == 0.0)
		return true;
	const bool blocksSections = incident.type == IncidentType::SignalFailure || incident.type == IncidentType::TrackClosure;
	return blocksSections ? t <= incident.endSeconds : t < incident.endSeconds;
}

// Whole minutes in seconds, rounded down and held to the range of an int, before the cast; not a number counts as the largest int.
int wholeMinutes(double seconds) {
	const double minutes = floor(seconds / 60.0);
	constexpr double kLargest = static_cast<double>(numeric_limits<int>::max());
	constexpr double kSmallest = static_cast<double>(numeric_limits<int>::min());
	if (std::isnan(minutes) || minutes >= kLargest)
		return numeric_limits<int>::max();
	return minutes <= kSmallest ? numeric_limits<int>::min() : static_cast<int>(minutes);
}

// Whether a time has both a planned and a predicted time.
bool hasLateness(double predicted, double planned) {
	return planned >= 0.0 && predicted >= 0.0;
}

// How much later than `reference` the lateness of a predicted time is, in whole minutes, with a millisecond of tolerance so that
// two times shifted by the same lateness count as equal; -1 where the time has no planned or no predicted time.
int extraLateMinutes(double predicted, double planned, double reference) {
	constexpr double kToleranceSeconds = 0.001;
	return hasLateness(predicted, planned) ? wholeMinutes(predicted - planned - reference + kToleranceSeconds) : -1;
}
// Updates flow and entrance-hold state after a waiting or held passenger was replanned.
void settleReplannedWaiting(SimulationRun& run, PassengerFlow& flow, int position, bool wasHeld,
	const string& oldStation, const string& oldPlatform, Journey* journey, int now) {
	Passenger& passenger = flow.passenger(position);
	if (!wasHeld) {
		flow.alighted(position);
		return;
	}
	if (passenger.IsIntheNetwork && passenger.CurrentStatus == PassengerStatus::OnPlatform
		&& passenger.Current_WaitingStationID == oldStation && passenger.Current_WaitingStationPlatformID == oldPlatform) {
		// Stay held at the same platform in the same FIFO place.
		passenger.CurrentStatus = PassengerStatus::HeldAtEntrance;
		flow.updateHeldTrain(position);
		return;
	}
	if (passenger.HeldSince >= 0) {
		if (journey != nullptr && now > passenger.HeldSince)
			journey->Heldtime += now - passenger.HeldSince;
		passenger.HeldSince = -1;
	}
	if (run.settings.passengerPlatformCapacityLimit)
		holdIfPlatformFull(run, flow, passenger, now);
	flow.alighted(position);
}
} // namespace

vector<int> predictionSignature(const passenger_routing::TrainTimetable& timetable, const TrainState& state) {
	vector<int> seen;
	if (!state.late && !state.slowed)
		return seen;
	const size_t count = timetable.stops.size();
	// The lateness of the first time ahead that has a planned and a predicted time.
	double reference = 0.0;
	bool found = false;
	for (size_t stop = state.firstStop; stop < count && !found; ++stop) {
		const double arrival = state.arrival(timetable, stop);
		const double departure = state.departure(timetable, stop);
		if (hasLateness(arrival, timetable.stops[stop].arrival)) {
			reference = arrival - timetable.stops[stop].arrival;
			found = true;
		} else if (hasLateness(departure, timetable.stops[stop].departure)) {
			reference = departure - timetable.stops[stop].departure;
			found = true;
		}
	}
	seen.reserve(3 + 2 * (count - min(count, state.firstStop)));
	seen.push_back(state.late ? 1 : 0);
	seen.push_back(state.slowed ? 1 : 0);
	seen.push_back(found ? wholeMinutes(reference) : -1);
	for (size_t stop = state.firstStop; stop < count; ++stop) {
		seen.push_back(extraLateMinutes(state.arrival(timetable, stop), timetable.stops[stop].arrival, reference));
		seen.push_back(extraLateMinutes(state.departure(timetable, stop), timetable.stops[stop].departure, reference));
	}
	return seen;
}

// The stops are followed by their index. A halt belongs to one call (Train::serviceStopOf), so a train that visits a station twice
// marks only the call it stands at as stood at.
int advanceFirstStop(const Train& train, int from) {
	const int count = stopCount(train);
	if (train.OutOfSimulation)
		return count;
	// The stops before the last one where the train stood are behind it, however many it passed without standing.
	const int lastStood = lastStoodAt(train);
	int stop = max(train.runStartStop, from);
	while (stop < count) {
		const bool stoppedHere = train.Stations[static_cast<size_t>(stop)].StepStopped > 0;
		const bool stoppedLater = lastStood > stop;
		// Left a stop that it stood at, or passed a stop where it never stood because a later one was reached.
		if ((stoppedHere && (!train.StoppedForServiceStop || stoppedLater)) || (!stoppedHere && stoppedLater))
			++stop;
		else
			break;
	}
	return stop;
}

bool haltsAtStop(const Train& train, int stop) {
	constexpr double kEntryToleranceKm = 0.001;
	if (stop < train.runStartStop)
		return false;
	if (stop == train.runStartStop && train.formedIn >= 0)
		return true;
	return std::fabs(train.Stations[static_cast<size_t>(stop)].X - train.Start_Node_X) >= kEntryToleranceKm;
}

vector<double> limitedRunningSeconds(const SimulationRun& run, const Train& train, const vector<double>& positions, double limitMs,
	const vector<const RouteSpeedRestriction*>& restrictions) {
	using passenger_routing::limitedStretchSeconds;
	vector<double> seconds(positions.size(), 0.0);
	if (positions.empty())
		return seconds;
	double total = 0.0;
	// The stretch from positions.front() up to here is counted, and positions before next are recorded.
	double counted = positions.front();
	size_t next = 1;
	// Counts the stretch from counted up to `to` at speed, each piece under the limit and the restrictions that cover it: a
	// restriction from the head reaching its section until the tail leaves it.
	const auto advance = [&](double to, double speed) {
		while (counted < to) {
			double until = to;
			double limit = limitMs;
			for (const RouteSpeedRestriction* restriction : restrictions) {
				const double cleared = restriction->exitM + train.train_length;
				if (counted < restriction->entryM) {
					until = min(until, restriction->entryM);
				} else if (counted < cleared) {
					until = min(until, cleared);
					limit = min(limit, restriction->speedMs);
				}
			}
			total += limitedStretchSeconds(until - counted, speed, limit);
			counted = until;
		}
	};
	// Counts the stretch up to `to` at speed and records the positions on it.
	const auto runTo = [&](double to, double speed) {
		while (next < positions.size() && positions[next] <= to) {
			advance(positions[next], speed);
			seconds[next++] = total;
		}
		advance(to, speed);
	};
	if (train.indexOfRoute >= 0 && static_cast<size_t>(train.indexOfRoute) < run.infra.routes.size()) {
		for (const Section& section : run.infra.routes[static_cast<size_t>(train.indexOfRoute)].sequence_of_block_sections)
			for (const Arc& arc : section.arcs_in_signalling_block_section) {
				if (next >= positions.size())
					return seconds;
				if (arc.endNode.X * 1000 <= counted)
					continue;
				// A gap between two arcs has no speed data.
				runTo(min(arc.startNode.X * 1000, positions.back()), 0.0);
				double speed = train.trackSpeedLimit(arc);
				if (train.max_train_speed > 0.0)
					speed = min(speed, train.max_train_speed);
				runTo(min(arc.endNode.X * 1000, positions.back()), speed);
			}
	}
	runTo(positions.back(), 0.0);
	return seconds;
}

passenger_routing::TrainProgress liveTrainProgress(const SimulationRun& run, const Train& train, int firstStop, int elapsed) {
	passenger_routing::TrainProgress progress;
	const int count = stopCount(train);
	const double start = run.settings.startingSimulationTime;
	progress.firstStop = static_cast<size_t>(max(0, firstStop));
	progress.now = start + elapsed;
	// The latest stop that the train reached gives the delay: its departure delay once it left, else its arrival delay. A train that
	// arrived late can make up the time while it stands, so the departure is the newer of the two.
	bool arrived = false;
	for (int stop = min(firstStop, count - 1); stop >= max(0, train.runStartStop) && !arrived; --stop) {
		const size_t at = static_cast<size_t>(stop);
		if (train.StationDepartures[at] >= 0 && train.ScheduledDepartures[at] >= 0) {
			progress.delay = max(0.0, train.StationDepartures[at] - train.ScheduledDepartures[at]);
			arrived = true;
		} else if (train.StationArrivals[at] >= 0 && train.ScheduledArrivals[at] >= 0) {
			progress.delay = max(0.0, train.StationArrivals[at] - train.ScheduledArrivals[at]);
			arrived = true;
		}
	}
	// Before its first arrival, a train that entered later than it could is as late as its entry.
	const bool entered = train.CanEnter && train.earliestActiveTrajectoryIndex >= 0;
	if (!arrived && entered)
		progress.delay = max(0.0, train.earliestActiveTrajectoryIndex * timestep - train.departure_time);
	progress.standing = firstStop >= 0 && firstStop < count && train.StoppedForServiceStop && train.Stations[static_cast<size_t>(firstStop)].StepStopped > 0;
	if (progress.standing) {
		const double planned = train.ScheduledDepartures[static_cast<size_t>(firstStop)];
		if (planned >= 0 && planned + progress.delay < elapsed)
			progress.delay = elapsed - planned;
	}
	// A train formed from others leaves its first stop no earlier than its turnaround, split or join allows: once they have handed
	// over, at Train::departureNotBefore; before that, that time after the latest arrival at which one of them is predicted.
	const size_t runStart = static_cast<size_t>(train.runStartStop);
	if (train.StationDepartures[runStart] < 0 && !train.formedFrom.empty() && train.ScheduledDepartures[runStart] >= 0) {
		double ready = train.departureNotBefore;
		if (ready < 0 && isPendingHandover(run, train.formedIn)) {
			const RollingStockHandover& handover = run.handovers[static_cast<size_t>(train.formedIn)];
			for (size_t k = 0; k < handover.predecessors.size(); ++k) {
				const Train& predecessor = run.trains[static_cast<size_t>(handover.predecessors[k])];
				const size_t stop = static_cast<size_t>(handover.predecessorStops[k]);
				if (predecessor.ScheduledArrivals[stop] >= 0)
					ready = max(ready, predecessor.ScheduledArrivals[stop] + liveTrainProgress(run, predecessor, max(0, lastStoodAt(predecessor)), elapsed).delay + handover.minTurnaroundSeconds);
			}
		}
		progress.delay = max(progress.delay, ready - train.ScheduledDepartures[runStart]);
	}

	// The route position of a stop in metres; only a stop on the route has one.
	const auto onRoute = [&train](int stop) { return train.stationBlockSection[stop] >= 0; };
	const auto position = [&train](int stop) { return train.Stations[static_cast<size_t>(stop)].X * 1000; };
	// The next stop follows the real progress of the train as well: the stop where it stands, else the stop after the last one it
	// stood at.
	const int lastStood = lastStoodAt(train);
	int next = max(0, firstStop);
	if (lastStood >= 0)
		next = max(next, train.StoppedForServiceStop ? lastStood : lastStood + 1);
	// Where the head of the train is when it does not stand at a stop, and the time at which it sets off from there.
	double head = 0.0;
	double setOff = -1.0;
	if (!progress.standing) {
		// The position of the step before is known in every phase of this step: passengers who enter plan before the trains move.
		const int last = elapsed - 1;
		const bool moving = entered && train.earliestActiveTrajectoryIndex <= last && last >= 0
			&& static_cast<size_t>(last) < train.instant_spatial_position.size()
			&& std::isfinite(train.instant_spatial_position[static_cast<size_t>(last)]);
		head = moving ? train.instant_spatial_position[static_cast<size_t>(last)] : train.Start_Node_X * 1000;
		while (next < count && !(onRoute(next) && position(next) >= head))
			++next;
		// A train that has not run a step yet sets off when it may enter.
		setOff = moving ? start + last * timestep : start + max(static_cast<double>(elapsed), train.departure_time);
		// A train that has not reached its next stop is at least as late as the time since it was due there: at its planned
		// arrival, or at the planned departure of a stop without one. A train that stands at a stop, also while it is held at the
		// start of its dwell with its head short of the platform, is not on its way there.
		for (int stop = next; stop < count && !train.StoppedForServiceStop; ++stop) {
			const size_t at = static_cast<size_t>(stop);
			const double due = train.ScheduledArrivals[at] >= 0 ? train.ScheduledArrivals[at] : train.ScheduledDepartures[at];
			if (onRoute(stop) && due >= 0) {
				progress.delay = max(progress.delay, elapsed - due);
				break;
			}
		}
	}
	progress.nextStop = static_cast<size_t>(next);

	// A breakdown with a speed cap; Active_Train_Breakdown gives a hold first, and otherwise the lowest cap.
	const auto isCap = [](const SimulationIncident* incident) {
		return incident != nullptr && incident->hasReducedSpeed && incident->reducedSpeedKmh > 0.0 && std::isfinite(incident->reducedSpeedKmh);
	};
	const SimulationIncident* cap = train.OutOfSimulation ? nullptr : Active_Train_Breakdown(run, train.trainDescription, elapsed);
	// The speed restrictions on the route of the train that have not ended yet and that its tail has not left.
	vector<const RouteSpeedRestriction*> restrictions;
	if (!train.OutOfSimulation && train.indexOfRoute >= 0 && static_cast<size_t>(train.indexOfRoute) < run.infra.routes.size()) {
		const double from = progress.standing ? position(firstStop) : head;
		for (const RouteSpeedRestriction& restriction : run.infra.routes[static_cast<size_t>(train.indexOfRoute)].speedRestrictions)
			if (start + restriction.endSeconds > progress.now && restriction.exitM + train.train_length > from)
				restrictions.push_back(&restriction);
	}
	if (!isCap(cap) && restrictions.empty())
		return progress;
	progress.limited = isCap(cap);
	// Where the train sets off from when it does not stand at a stop, then the stops ahead on its route as far as they follow each
	// other along it.
	vector<double> positions;
	if (!progress.standing)
		positions.push_back(head);
	// seconds[offset + i] below is the time to stop ahead[i]. A stop off the route is passed over.
	const size_t offset = positions.size();
	vector<int> ahead;
	for (int stop = next; stop < count; ++stop) {
		if (!onRoute(stop))
			continue;
		if (!positions.empty() && position(stop) < positions.back())
			break;
		positions.push_back(position(stop));
		ahead.push_back(stop);
	}
	// The caps that apply now, as (end, limit in m/s), by end. Between two ends the lowest cap of those that still apply limits the
	// train, as the simulator takes the lowest cap at every step. A cap that starts later is not foreseen.
	vector<pair<double, double>> caps;
	if (isCap(cap))
		for (const SimulationIncident* incident : Active_Train_Breakdowns(run, train.trainDescription, elapsed))
			if (isCap(incident))
				caps.emplace_back(incident->hasEndSeconds || incident->endSeconds != 0.0 ? start + incident->endSeconds : passenger_routing::kUnreached,
					incident->reducedSpeedKmh / 3.6);
	sort(caps.begin(), caps.end());
	for (size_t c = caps.size(); c-- > 1;)
		caps[c - 1].second = min(caps[c - 1].second, caps[c].second);
	for (size_t c = 0; c < caps.size(); ++c) {
		// A cap that ends with the one before adds no period.
		if (c > 0 && caps[c].first == caps[c - 1].first)
			continue;
		passenger_routing::LimitPeriod period;
		period.ends = caps[c].first;
		const vector<double> seconds = limitedRunningSeconds(run, train, positions, caps[c].second);
		// A run is known between two stops on the route that follow each other.
		period.runs.assign(static_cast<size_t>(max(0, count)), -1.0);
		for (size_t i = 1; i < ahead.size(); ++i)
			if (ahead[i] == ahead[i - 1] + 1)
				period.runs[static_cast<size_t>(ahead[i - 1])] = seconds[offset + i] - seconds[offset + i - 1];
		// The run to the stop ahead counts under the cap that applies when the train sets off.
		if (offset > 0 && !ahead.empty() && progress.nextArrival < 0.0 && setOff < period.ends)
			progress.nextArrival = setOff + seconds[offset];
		progress.limits.push_back(std::move(period));
	}
	// Each restriction on a run still to make, as far as the train serves the stops: when the head reaches the stretch and when the
	// tail leaves it, counted from the start of the run, and the seconds the restriction adds, all under the cap that applies now.
	const double capNow = caps.empty() ? passenger_routing::kUnreached : caps.front().second;
	const int served = servedStopCount(train);
	for (size_t i = 0; i < ahead.size(); ++i) {
		if (ahead[i] >= served)
			break;
		// The run that ends at stop ahead[i]: from where the train is now, or from the stop before when it follows on the route.
		const bool current = i == 0;
		if (current ? offset == 0 : ahead[i] != ahead[i - 1] + 1)
			continue;
		const double from = positions[offset + i - 1];
		const double to = positions[offset + i];
		for (const RouteSpeedRestriction* restriction : restrictions) {
			const double entry = max(from, restriction->entryM);
			const double cleared = min(to, restriction->exitM + train.train_length);
			if (entry >= cleared)
				continue;
			const vector<double> free = limitedRunningSeconds(run, train, {from, entry, cleared, to}, capNow);
			const vector<double> slowed = limitedRunningSeconds(run, train, {from, to}, capNow, {restriction});
			passenger_routing::RestrictionPassage passage;
			passage.from = current ? static_cast<size_t>(next) : static_cast<size_t>(ahead[i - 1]);
			passage.current = current;
			passage.setOff = current ? setOff : -1.0;
			passage.runSeconds = free[3];
			passage.reaches = free[1];
			passage.clears = free[2];
			passage.starts = start + restriction->startSeconds;
			passage.ends = start + restriction->endSeconds;
			passage.lostSeconds = slowed[1] - free[3];
			if (passage.lostSeconds > 0.0)
				progress.passages.push_back(passage);
		}
	}
	return progress;
}

TrainState liveTrainState(const SimulationRun& run, const Train& train, const passenger_routing::TrainTimetable& timetable, int firstStop, int elapsed) {
	TrainState state = passenger_routing::predictTrainState(timetable, liveTrainProgress(run, train, firstStop, elapsed),
		run.settings.passengerLateThresholdSeconds);
	// The router leaves out the calls after the end of the run, and every call of a dormant train.
	if (train.runEndStop >= 0 || train.dormant())
		state.servedStops = static_cast<size_t>(servedStopCount(train));
	return state;
}

void PassengerJourneys::clear() {
	*this = PassengerJourneys();
}

void PassengerJourneys::beginPhase() {
	statesFresh_ = false;
	searches_.clear();
}

void PassengerJourneys::ensureBuilt(const SimulationRun& run) {
	if (router_)
		return;
	vector<passenger_routing::TrainTimetable> timetables;
	const double start = run.settings.startingSimulationTime;
	// A train of a timetable variant is unknown to passengers until the switch that runs it is announced (announceTrains).
	vector<double> announcements(static_cast<size_t>(run.numTrains), -1.0);
	for (const RunTimetableSwitch& timetableSwitch : run.timetableSwitches)
		for (const int train : timetableSwitch.variantTrains)
			announcements[static_cast<size_t>(train)] = timetableSwitch.announceSeconds;
	for (int n = 0; n < run.numTrains; ++n) {
		const Train& train = run.trains[static_cast<size_t>(n)];
		const bool announced = announcements[static_cast<size_t>(n)] < 0.0;
		trainIndices_.emplace(train.trainDescription, n);
		passenger_routing::TrainTimetable timetable;
		for (int s = 0; s < stopCount(train); ++s) {
			const size_t at = static_cast<size_t>(s);
			const string& name = train.Stations[at].stationName;
			int station = -1;
			if (isStationName(name))
				station = stationIndices_.try_emplace(name, static_cast<int>(stationIndices_.size())).first->second;
			timetable.stops.push_back({station, train.stationPlatformNumber[at],
				train.ScheduledArrivals[at] >= 0 ? train.ScheduledArrivals[at] + start : -1.0,
				// A train cannot be boarded at a stop where it does not halt, nor a standby train before a short turn forms it, nor a
				// variant train before its switch is announced.
				train.ScheduledDepartures[at] >= 0 && !train.dormant() && announced && haltsAtStop(train, s)
					? train.ScheduledDepartures[at] + start
					: -1.0});
		}
		timetables.push_back(std::move(timetable));
	}
	passenger_routing::CostWeights weights;
	weights.inVehicle = run.settings.passengerInVehicleWeight;
	weights.waiting = run.settings.passengerWaitingWeight;
	weights.walking = run.settings.passengerWalkingWeight;
	weights.transferSeconds = run.settings.passengerTransferPenaltySeconds;
	weights.crowding = run.settings.passengerCrowdingWeight;
	router_ = make_unique<passenger_routing::Router>(std::move(timetables), stationIndices_.size(), run.settings.passengerWalkingSecondsPerPlatform,
		weights);
	watches_.assign(static_cast<size_t>(run.numTrains), Watch());
	for (int n = 0; n < run.numTrains; ++n) {
		watches_[static_cast<size_t>(n)].dormant = run.trains[static_cast<size_t>(n)].dormant();
		watches_[static_cast<size_t>(n)].announcement = announcements[static_cast<size_t>(n)];
	}
}

void PassengerJourneys::announceTrains(const SimulationRun& run, int t) {
	for (int n = 0; n < run.numTrains; ++n) {
		Watch& watch = watches_[static_cast<size_t>(n)];
		if (watch.announcement < 0.0 || t < watch.announcement)
			continue;
		watch.announcement = -1.0;
		const Train& train = run.trains[static_cast<size_t>(n)];
		// A dormant standby train opens its stops when a short turn forms it (ensureStates). The last stop has no departure.
		const int lastOpened = stopCount(train) - 2;
		for (int stop = train.runStartStop; !train.dormant() && stop >= 0 && stop <= lastOpened && stop < stopCount(train); ++stop) {
			const size_t at = static_cast<size_t>(stop);
			if (train.ScheduledDepartures[at] >= 0 && router_->trains()[static_cast<size_t>(n)].stops[at].departure < 0 && haltsAtStop(train, stop)) {
				router_->allowBoarding(static_cast<size_t>(n), at, train.ScheduledDepartures[at] + run.settings.startingSimulationTime);
				boardingOpened_ = true;
				announcedStations_.insert(train.Stations[at].stationName);
			}
		}
	}
}

void PassengerJourneys::ensureStates(const SimulationRun& run, int t) {
	if (statesFresh_ && statesTime_ == t)
		return;
	announceTrains(run, t);
	states_.resize(static_cast<size_t>(run.numTrains));
	for (int n = 0; n < run.numTrains; ++n) {
		Watch& watch = watches_[static_cast<size_t>(n)];
		const Train& train = run.trains[static_cast<size_t>(n)];
		watch.firstStop = advanceFirstStop(train, watch.firstStop);
		// A short turn that forms the train at the stop where it starts lets passengers board it there from then on. A standby train
		// had every stop closed while it was dormant (ensureBuilt), so once formed it opens them all from there on.
		const int runStart = train.runStartStop;
		const int lastOpened = train.standby ? stopCount(train) - 2 : runStart;
		for (int stop = runStart; !train.dormant() && watch.announcement < 0.0 && stop >= 0 && stop <= lastOpened && stop < stopCount(train);
			++stop) {
			const size_t at = static_cast<size_t>(stop);
			if (train.ScheduledDepartures[at] >= 0 && router_->trains()[static_cast<size_t>(n)].stops[at].departure < 0 && haltsAtStop(train, stop)) {
				router_->allowBoarding(static_cast<size_t>(n), at, train.ScheduledDepartures[at] + run.settings.startingSimulationTime);
				boardingOpened_ = true;
			}
		}
		TrainState& state = states_[static_cast<size_t>(n)];
		state = liveTrainState(run, train, router_->trains()[static_cast<size_t>(n)], watch.firstStop, t);
		state.crowded = passengerOccupancyRatio(train.Current_OnBoard_Passengers, train.MAX_OnBoard_Passengers) > run.settings.passengerOnboardCrowdingThreshold;
	}
	statesFresh_ = true;
	statesTime_ = t;
	searches_.clear();
}

double PassengerJourneys::predictedArrival(const SimulationRun& run, int train, const string& station, int elapsed, int* call) {
	ensureBuilt(run);
	if (call != nullptr)
		*call = -1;
	const Train& feeder = run.trains[static_cast<size_t>(train)];
	const int first = advanceFirstStop(feeder, watches_[static_cast<size_t>(train)].firstStop);
	const auto& timetable = router_->trains()[static_cast<size_t>(train)];
	const int served = min(servedStopCount(feeder), Train::kMaxTimetableStations);
	for (int stop = max(0, first); stop < served; ++stop) {
		const size_t at = static_cast<size_t>(stop);
		if (feeder.Stations[at].stationName == station && feeder.stationBlockSection[at] >= 0 && haltsAtStop(feeder, stop)) {
			if (call != nullptr)
				*call = stop;
			return passenger_routing::predictTrainState(timetable, liveTrainProgress(run, feeder, first, elapsed), 0.0).arrival(timetable, at);
		}
	}
	return -1.0;
}

int PassengerJourneys::stationIndex(const string& name) const {
	const auto found = stationIndices_.find(name);
	return found == stationIndices_.end() ? -1 : found->second;
}

int PassengerJourneys::trainIndex(const string& description) const {
	const auto found = trainIndices_.find(description);
	return found == trainIndices_.end() ? -1 : found->second;
}

bool PassengerJourneys::callsAt(const SimulationRun& run, int train, const string& station, const string& platformId) const {
	const Train& T = run.trains[static_cast<size_t>(train)];
	for (int s = static_cast<int>(states_[static_cast<size_t>(train)].firstStop); s < boardableStopCount(T); ++s)
		if (haltsAtStop(T, s) && T.Stations[static_cast<size_t>(s)].stationName == station
			&& T.Stations[static_cast<size_t>(s)].stationPlatformId == platformId)
			return true;
	return false;
}

PassengerEventReason PassengerJourneys::missedReason(const SimulationRun& run, int train, const string& station, const string& platformId) const {
	const Train& T = run.trains[static_cast<size_t>(train)];
	const int boardable = boardableStopCount(T);
	const int first = min(static_cast<int>(states_[static_cast<size_t>(train)].firstStop), boardable);
	for (int s = 0; s < first; ++s)
		if (haltsAtStop(T, s) && T.Stations[static_cast<size_t>(s)].stationName == station && T.Stations[static_cast<size_t>(s)].stationPlatformId == platformId)
			return PassengerEventReason::MissedTrain;
	// A measure or a breakdown that ended the run of the train before this platform, or a cancellation before it entered, cut the
	// call, and so did a short turn that starts the train after it (runStartStop).
	for (int s = 0; s < min(T.runStartStop, stopCount(T)); ++s)
		if (T.Stations[static_cast<size_t>(s)].stationName == station && T.Stations[static_cast<size_t>(s)].stationPlatformId == platformId)
			return PassengerEventReason::TrainCancelled;
	for (int s = boardable; s < stopCount(T); ++s)
		if (T.Stations[static_cast<size_t>(s)].stationName == station && T.Stations[static_cast<size_t>(s)].stationPlatformId == platformId)
			return runEndReason(T);
	return PassengerEventReason::NoLongerCalls;
}

PassengerLegRecord PassengerJourneys::historyLeg(SimulationRun& run, int train, int boardStop, int alightStop, double predictedDeparture,
	double predictedArrival) {
	const Train& T = run.trains[static_cast<size_t>(train)];
	const passenger_routing::TrainTimetable& timetable = router_->trains()[static_cast<size_t>(train)];
	const Node& board = T.Stations[static_cast<size_t>(boardStop)];
	const Node& alight = T.Stations[static_cast<size_t>(alightStop)];
	PassengerLegRecord leg;
	leg.train = train;
	leg.board = run.passengerHistory.placeIndex(board.stationName, board.stationPlatformId);
	leg.alight = run.passengerHistory.placeIndex(alight.stationName, alight.stationPlatformId);
	leg.plannedDeparture = historyTime(timetable.stops[static_cast<size_t>(boardStop)].departure);
	leg.plannedArrival = historyTime(timetable.stops[static_cast<size_t>(alightStop)].arrival);
	leg.predictedDeparture = historyTime(predictedDeparture);
	leg.predictedArrival = historyTime(predictedArrival);
	return leg;
}

vector<PassengerLegRecord> PassengerJourneys::historyLegs(SimulationRun& run, const Plan& plan) {
	vector<PassengerLegRecord> legs;
	if (!run.passengerHistory.enabled())
		return legs;
	for (const Leg& leg : plan.legs)
		legs.push_back(historyLeg(run, static_cast<int>(leg.train), static_cast<int>(leg.boardStop), static_cast<int>(leg.alightStop), leg.departure, leg.arrival));
	return legs;
}

vector<PassengerLegRecord> PassengerJourneys::historyLegs(SimulationRun& run, const Journey& journey, size_t from, int t) {
	vector<PassengerLegRecord> legs;
	if (!run.passengerHistory.enabled())
		return legs;
	ensureStates(run, t);
	for (auto trip = next(journey.Trips.begin(), static_cast<ptrdiff_t>(min(from, journey.Trips.size()))); trip != journey.Trips.end(); ++trip) {
		// The first call that the train still makes where it halts at the station and platform of the trip, and the first later call
		// at its arrival station that has an arrival, where a search leaves the train (tripsPlan); else the first later call there.
		const int train = trainIndex(trip->TrainServiceDescription);
		int board = -1;
		int alight = -1;
		if (train >= 0) {
			const Train& T = run.trains[static_cast<size_t>(train)];
			const TrainState& state = states_[static_cast<size_t>(train)];
			const passenger_routing::TrainTimetable& timetable = router_->trains()[static_cast<size_t>(train)];
			const int served = min(static_cast<int>(timetable.stops.size()), servedStopCount(T));
			for (int s = static_cast<int>(state.firstStop); s < min(served, boardableStopCount(T)) && board < 0; ++s) {
				const Node& node = T.Stations[static_cast<size_t>(s)];
				if (node.stationName == trip->Dep_Station_ID && haltsAtStop(T, s)
					&& (isNoneId(trip->Dep_Station_Platform_ID) || node.stationPlatformId == trip->Dep_Station_Platform_ID))
					board = s;
			}
			int withoutArrival = -1;
			for (int s = board + 1; board >= 0 && s < served && alight < 0; ++s) {
				if (T.Stations[static_cast<size_t>(s)].stationName != trip->Arr_Station_ID)
					continue;
				if (state.alightingTime(timetable, static_cast<size_t>(s)) >= 0)
					alight = s;
				else if (withoutArrival < 0)
					withoutArrival = s;
			}
			if (alight < 0)
				alight = withoutArrival;
		}
		if (alight >= 0) {
			const TrainState& state = states_[static_cast<size_t>(train)];
			const passenger_routing::TrainTimetable& timetable = router_->trains()[static_cast<size_t>(train)];
			legs.push_back(historyLeg(run, train, board, alight, state.departure(timetable, static_cast<size_t>(board)),
				state.arrival(timetable, static_cast<size_t>(alight))));
			continue;
		}
		// A train that does not make the trip: the leg as the scene gives it.
		PassengerLegRecord leg;
		leg.train = train;
		leg.board = run.passengerHistory.placeIndex(trip->Dep_Station_ID, trip->Dep_Station_Platform_ID);
		leg.alight = run.passengerHistory.placeIndex(trip->Arr_Station_ID, trip->Arr_Station_Platform_ID);
		leg.plannedDeparture = leg.predictedDeparture = trip->Planned_Departure_Time >= 0 ? trip->Planned_Departure_Time : -1;
		leg.plannedArrival = leg.predictedArrival = trip->Planned_Arrival_Time >= 0 ? trip->Planned_Arrival_Time : -1;
		legs.push_back(leg);
	}
	return legs;
}

Plan PassengerJourneys::planFrom(const SimulationRun& run, const Journey& journey, const string& origin, int t, int readyAt, int platformNumber,
	size_t ridden) {
	const int from = stationIndex(origin);
	const int to = stationIndex(journey.Arr_Station_ID);
	if (from < 0 || to < 0)
		return Plan();
	ensureStates(run, t);
	// The journey may use passengerMaxTransfers + 1 trains, the trains it has ridden included. A passenger who has used them up,
	// such as one set down by a train that ended early, may still take one train.
	const int maxTransfers = max(0, run.settings.passengerMaxTransfers);
	const int transfers = ridden >= static_cast<size_t>(maxTransfers) ? 0 : maxTransfers - static_cast<int>(ridden);
	// A train that refused the passenger here is left out while it stands at this station.
	vector<TrainState> without;
	for (const auto& [description, station] : journey.RefusedBy) {
		const int train = trainIndex(description);
		if (station != origin || train < 0)
			continue;
		const Train& T = run.trains[static_cast<size_t>(train)];
		const size_t first = states_[static_cast<size_t>(train)].firstStop;
		if (first >= static_cast<size_t>(stopCount(T)) || T.Stations[first].stationName != origin)
			continue;
		if (without.empty())
			without = states_;
		without[static_cast<size_t>(train)].firstStop = first + 1;
	}
	if (!without.empty())
		return router_->search(static_cast<size_t>(from), readyAt, transfers, without, platformNumber).plan(static_cast<size_t>(to));
	const auto key = make_tuple(from, readyAt, platformNumber, transfers);
	auto found = searches_.find(key);
	if (found == searches_.end())
		found = searches_.emplace(key, router_->search(static_cast<size_t>(from), readyAt, transfers, states_, platformNumber)).first;
	return found->second.plan(static_cast<size_t>(to));
}

void PassengerJourneys::planInto(SimulationRun& run, Passenger& passenger, Journey& journey, size_t keptTrips, int t, int readyAt, int platformNumber,
	PassengerEventReason reason, const Plan* given) {
	const int now = t + run.settings.startingSimulationTime;
	const string station = passenger.Current_WaitingStationID;
	const string platformId = passenger.Current_WaitingStationPlatformID;
	// The first plan of a journey with given legs is the last of them.
	if (journey.FirstPlanArrival == -9999 && !journey.Trips.empty())
		journey.FirstPlanArrival = journey.Trips.back().Planned_Arrival_Time;
	journey.Trips.erase(next(journey.Trips.begin(), static_cast<ptrdiff_t>(min(keptTrips, journey.Trips.size()))), journey.Trips.end());
	if (reason != PassengerEventReason::FirstPlan)
		journey.IsReplanned = true;
	if (station == journey.Arr_Station_ID) {
		// The passenger is at the destination already.
		journey.Actual_Arrival_Time = now;
		journey.totalJourneyArrivalDelay = journey.arrivalDelay(now, journey.Trips.empty() ? 0 : journey.Trips.back().totalArrivalDelay);
		journey.IsJourneyCompleted = true;
		journey.Outcome = JourneyOutcome::Completed;
		journey.N_Trips = static_cast<int>(journey.Trips.size());
		run.passengerHistory.record(passenger, PassengerEventKind::Arrived, PassengerEventReason::None, now, station, platformId, -1);
		leaveNetwork(passenger, station, platformId, now);
		return;
	}
	const Plan plan = given != nullptr ? *given : planFrom(run, journey, station, t, readyAt, platformNumber, keptTrips);
	journey.N_Trips = static_cast<int>(journey.Trips.size());
	if (!plan.reached() || plan.legs.empty()) {
		waitWithoutService(run, passenger, journey, t);
		return;
	}
	for (const Leg& leg : plan.legs) {
		const Train& T = run.trains[leg.train];
		const Node& board = T.Stations[leg.boardStop];
		const Node& alight = T.Stations[leg.alightStop];
		const passenger_routing::Stop& boardPlan = router_->trains()[leg.train].stops[leg.boardStop];
		const passenger_routing::Stop& alightPlan = router_->trains()[leg.train].stops[leg.alightStop];
		Trip trip;
		trip.TripID = journey.ID + ".live" + to_string(++journey.LiveTripCount);
		trip.JourneyID = journey.ID;
		trip.Dep_Station_ID = board.stationName;
		trip.Arr_Station_ID = alight.stationName;
		trip.Dep_Station_Platform_ID = board.stationPlatformId;
		trip.Arr_Station_Platform_ID = alight.stationPlatformId;
		trip.depPlatformNumber = T.stationPlatformNumber[leg.boardStop];
		trip.TrainServiceDescription = T.trainDescription;
		if (boardPlan.departure >= 0)
			trip.Planned_Departure_Time = roundedSeconds(boardPlan.departure);
		if (alightPlan.arrival >= 0)
			trip.Planned_Arrival_Time = roundedSeconds(alightPlan.arrival);
		journey.Trips.push_back(std::move(trip));
	}
	journey.N_Trips = static_cast<int>(journey.Trips.size());
	if (journey.FirstPlanArrival == -9999)
		journey.FirstPlanArrival = journey.Trips.back().Planned_Arrival_Time;
	Trip& first = *next(journey.Trips.begin(), static_cast<ptrdiff_t>(keptTrips));
	// A passenger who stands on another platform walks to the platform of the first train, as at a transfer.
	const int walking = static_cast<int>(passenger_routing::walkingSeconds(platformNumber, first.depPlatformNumber, run.settings.passengerWalkingSecondsPerPlatform));
	journey.Walkingtime += walking;
	journey.latestPlanReason = reason;
	if (reason != PassengerEventReason::FirstPlan)
		++run.stationPlanTotals[station].replanned;
	run.passengerHistory.record(passenger, planKind(reason), reason, now, station, platformId, -1, historyLegs(run, plan));
	waitForTrip(passenger, first, readyAt + walking);
	run.passengerHistory.record(passenger, PassengerEventKind::Waiting, PassengerEventReason::None, now, first.Dep_Station_ID, first.Dep_Station_Platform_ID, trainIndex(first.TrainServiceDescription));
}

void PassengerJourneys::replanWaiting(SimulationRun& run, Passenger& passenger, int t, PassengerEventReason reason, optional<int> alightedAtPlatform,
	const Plan* given) {
	Journey* journey = activeJourney(passenger);
	if (journey == nullptr)
		return;
	const int now = t + run.settings.startingSimulationTime;
	const size_t kept = tripsBefore(*journey, passenger.current_TripID);
	const Trip* givenUp = kept < journey->Trips.size() ? &*next(journey->Trips.begin(), static_cast<ptrdiff_t>(kept)) : nullptr;
	// The line the passenger stands in: the train, station and platform of the trip that is given up, and since when.
	optional<Trip> line;
	// Second 0 of the day is a time; a trip that nothing has started has -9999.
	if (givenUp != nullptr && givenUp->IsTripStarted && givenUp->Actual_Departure_Time >= 0) {
		if (alightedAtPlatform) {
			// The passenger has just alighted and has not set off for the platform of the train that is given up, so the
			// walk there that the transfer counted is not made: the plan starts now, on the platform of the arrival.
			journey->Walkingtime -= max(0, givenUp->Actual_Departure_Time - now);
		} else {
			line = *givenUp;
		}
	}
	// A passenger still walking to the platform cannot leave before getting there.
	const auto [readyAt, platformNumber] = replanStart(givenUp, now, alightedAtPlatform);
	planInto(run, passenger, *journey, kept, t, readyAt, platformNumber, reason, given);
	if (!line)
		return;
	// A passenger whose new plan boards the same train at the same platform keeps the place in its line and goes on waiting from
	// the same time. One who leaves the line counts the time waited in it and goes to the back of the next one.
	Trip* first = nullptr;
	if (passenger.CurrentStatus == PassengerStatus::OnPlatform && activeJourney(passenger) == journey) {
		const size_t waitedFor = tripsBefore(*journey, passenger.current_TripID);
		if (waitedFor < journey->Trips.size())
			first = &*next(journey->Trips.begin(), static_cast<ptrdiff_t>(waitedFor));
	}
	if (first != nullptr && first->TrainServiceDescription == line->TrainServiceDescription && first->Dep_Station_ID == line->Dep_Station_ID
		&& first->Dep_Station_Platform_ID == line->Dep_Station_Platform_ID)
		first->Actual_Departure_Time = line->Actual_Departure_Time;
	else if (now > line->Actual_Departure_Time)
		journey->Waitingtime += now - line->Actual_Departure_Time;
}

void PassengerJourneys::missedTrain(SimulationRun& run, Passenger& passenger, int t, PassengerEventReason reason, optional<int> alightedAtPlatform) {
	// The trips before the one that the passenger waits for were ridden, so a missed train after them was a connection. A train
	// whose run a measure or a breakdown cut was not missed.
	Journey* journey = activeJourney(passenger);
	const bool cut = reason == PassengerEventReason::TrainCancelled || reason == PassengerEventReason::TrainEnded;
	if (journey != nullptr && !cut && tripsBefore(*journey, passenger.current_TripID) > 0) {
		++run.stationPlanTotals[passenger.Current_WaitingStationID].missedConnections;
		if (journey->MissedConnections < numeric_limits<uint16_t>::max())
			++journey->MissedConnections;
	}
	run.passengerHistory.record(passenger, PassengerEventKind::Missed, reason, t + run.settings.startingSimulationTime, passenger.Current_WaitingStationID, passenger.Current_WaitingStationPlatformID, trainIndex(passenger.Current_Train_To_Wait));
	replanWaiting(run, passenger, t, reason, alightedAtPlatform);
}

optional<Plan> PassengerJourneys::standingDirectPlan(const SimulationRun& run, const Passenger& passenger, const Journey& journey,
	const Trip& current, int t, optional<int> alightedAtPlatform, int onlyTrain) const {
	const string& station = passenger.Current_WaitingStationID;
	const string& platformId = passenger.Current_WaitingStationPlatformID;
	const int currentTrain = trainIndex(current.TrainServiceDescription);
	// The train that the passenger has just left is not another train.
	const auto self = find_if(journey.Trips.begin(), journey.Trips.end(), [&current](const Trip& trip) { return trip.TripID == current.TripID; });
	const int leftTrain = self != journey.Trips.begin() ? trainIndex(prev(self)->TrainServiceDescription) : -1;
	const int lastTrain = trainIndex(journey.Trips.back().TrainServiceDescription);
	if (lastTrain < 0)
		return nullopt;
	const double start = run.settings.startingSimulationTime;
	// When the plan reaches the destination: the arrival of its last train there, as the routing sees that train now.
	const Train& last = run.trains[static_cast<size_t>(lastTrain)];
	const passenger_routing::TrainTimetable& lastTimetable = router_->trains()[static_cast<size_t>(lastTrain)];
	const TrainState& lastState = states_[static_cast<size_t>(lastTrain)];
	double planArrival = passenger_routing::kUnreached;
	for (size_t s = lastState.firstStop; s < static_cast<size_t>(servedStopCount(last)); ++s)
		if (last.Stations[s].stationName == journey.Arr_Station_ID && lastTimetable.stops[s].arrival >= 0) {
			planArrival = lastState.arrival(lastTimetable, s);
			break;
		}
	if (planArrival == passenger_routing::kUnreached)
		return nullopt;
	// With cost weights the plan and a standing train are compared by their cost from where the passenger plans from now.
	const bool byCost = !router_->weights().isDefault();
	const size_t kept = tripsBefore(journey, current.TripID);
	const auto [costFrom, costPlatform] = replanStart(&current, t + run.settings.startingSimulationTime, alightedAtPlatform);
	double planCost = passenger_routing::kUnreached;
	if (byCost) {
		// A plan that cannot be followed is planned again instead (planFails).
		const Plan held = tripsPlan(run, journey, kept, costFrom, costPlatform, platformId, static_cast<int>(passenger.ListIndex));
		if (!held.reached() || held.arrival < 0)
			return nullopt;
		planCost = planValue(held, costFrom, costPlatform, kept, false);
	}
	optional<Plan> best;
	double bestCost = passenger_routing::kUnreached;
	for (int n = 0; n < run.numTrains; ++n) {
		const Train& T = run.trains[static_cast<size_t>(n)];
		// Only a train that stands at the platform now.
		if ((onlyTrain >= 0 && n != onlyTrain) || n == currentTrain || n == leftTrain || T.Current_OnBoard_Passengers >= T.MAX_OnBoard_Passengers
			|| !T.StoppedForServiceStop || T.OutOfSimulation || T.CurrentServiceStop != station
			|| T.CurrentServiceStopPlatform != platformId)
			continue;
		const TrainState& state = states_[static_cast<size_t>(n)];
		const passenger_routing::TrainTimetable& timetable = router_->trains()[static_cast<size_t>(n)];
		const size_t board = state.firstStop;
		// The timetable of the router has no departure where the train does not halt.
		if (board >= static_cast<size_t>(boardableStopCount(T)) || T.Stations[board].stationName != station
			|| T.Stations[board].stationPlatformId != platformId || timetable.stops[board].departure < 0)
			continue;
		const double departure = state.departure(timetable, board);
		// A passenger who alighted walks from the arrival platform; one who waits is ready when the walk to the platform ends.
		const double now = t + start;
		const double ready = alightedAtPlatform
			? now + passenger_routing::walkingSeconds(*alightedAtPlatform, T.stationPlatformNumber[board], run.settings.passengerWalkingSecondsPerPlatform)
			: (current.IsTripStarted && current.Actual_Departure_Time >= 0 ? max(now, static_cast<double>(current.Actual_Departure_Time)) : now);
		if (ready > departure)
			continue;
		for (size_t s = board + 1; s < static_cast<size_t>(servedStopCount(T)); ++s) {
			if (T.Stations[s].stationName != journey.Arr_Station_ID || timetable.stops[s].arrival < 0)
				continue;
			const double arrival = state.arrival(timetable, s);
			const Plan direct{{Leg{static_cast<size_t>(n), board, s, departure, arrival}}, arrival};
			if (byCost) {
				const double cost = planValue(direct, costFrom, costPlatform, kept, false);
				if (cost <= planCost && (!best || cost < bestCost || (cost == bestCost && arrival < best->arrival))) {
					best = direct;
					bestCost = cost;
				}
			} else if (arrival <= planArrival && (!best || arrival < best->arrival)) {
				best = direct;
			}
			break;
		}
	}
	return best;
}

bool PassengerJourneys::planFails(const SimulationRun& run, const Passenger& passenger, const Journey& journey, const Trip& current, int t,
	optional<int> alightedAtPlatform) const {
	if (router_->weights().isDefault())
		return false;
	const auto [from, platform] = replanStart(&current, t + run.settings.startingSimulationTime, alightedAtPlatform);
	const Plan plan = tripsPlan(run, journey, tripsBefore(journey, current.TripID), from, platform, passenger.Current_WaitingStationPlatformID,
		static_cast<int>(passenger.ListIndex), -1, true);
	return !plan.reached();
}

void PassengerJourneys::startJourney(SimulationRun& run, Passenger& passenger, int t) {
	ensureBuilt(run);
	Journey* journey = activeJourney(passenger);
	if (journey == nullptr)
		return;
	const int now = t + run.settings.startingSimulationTime;
	run.passengerHistory.record(passenger, PassengerEventKind::Entered, PassengerEventReason::None, now, journey->Dep_Station_ID, passenger.Current_WaitingStationPlatformID, -1);
	if (journey->Mode == JourneyMode::Live) {
		passenger.Current_WaitingStationID = journey->Dep_Station_ID;
		passenger.Current_WaitingStationPlatformID = kNoneId;
		planInto(run, passenger, *journey, 0, t, now, 0, PassengerEventReason::FirstPlan);
	} else {
		run.passengerHistory.record(passenger, PassengerEventKind::Planned, PassengerEventReason::FirstPlan, now, journey->Dep_Station_ID, passenger.Current_WaitingStationPlatformID, -1, historyLegs(run, *journey, 0, t));
		checkWaiting(run, passenger, t);
	}
}

void PassengerJourneys::checkWaiting(SimulationRun& run, Passenger& passenger, int t, optional<int> alightedAtPlatform) {
	ensureBuilt(run);
	if (!passenger.IsIntheNetwork || passenger.CurrentStatus != PassengerStatus::OnPlatform)
		return;
	const Journey* journey = activeJourney(passenger);
	if (journey == nullptr)
		return;
	const auto trip = find_if(journey->Trips.begin(), journey->Trips.end(),
		[&passenger](const Trip& candidate) { return candidate.TripID == passenger.current_TripID; });
	if (trip == journey->Trips.end())
		return;
	const int train = trainIndex(trip->TrainServiceDescription);
	run.passengerHistory.record(passenger, PassengerEventKind::Waiting, PassengerEventReason::None, t + run.settings.startingSimulationTime, passenger.Current_WaitingStationID, passenger.Current_WaitingStationPlatformID, train);
	if (train < 0)
		return;
	ensureStates(run, t);
	if (!callsAt(run, train, passenger.Current_WaitingStationID, passenger.Current_WaitingStationPlatformID)) {
		missedTrain(run, passenger, t, missedReason(run, train, passenger.Current_WaitingStationID, passenger.Current_WaitingStationPlatformID), alightedAtPlatform);
	} else if (!takesToTripEnd(run, train, passenger, *trip)) {
		// A measure or a breakdown ended the run of the train before the stop where the passenger would leave it: not a missed
		// connection.
		replanWaiting(run, passenger, t, runEndReason(run.trains[static_cast<size_t>(train)]), alightedAtPlatform);
	} else if (planFails(run, passenger, *journey, *trip, t, alightedAtPlatform)) {
		// The search of the new plan sees the trains that stand here. The plan can no longer make one of its connections in time.
		replanWaiting(run, passenger, t, PassengerEventReason::MissedTrain, alightedAtPlatform);
	} else if (const optional<Plan> direct = standingDirectPlan(run, passenger, *journey, *trip, t, alightedAtPlatform)) {
		// A train that stands here and goes direct to the destination in time is taken instead of the plan.
		replanWaiting(run, passenger, t, PassengerEventReason::DirectTrain, alightedAtPlatform, &*direct);
	} else if (states_[static_cast<size_t>(train)].late || states_[static_cast<size_t>(train)].slowed) {
		// The prediction of the train is new to this passenger.
		switchToEarlierPlan(run, passenger, t, alightedAtPlatform, PassengerEventReason::TrainLate);
	}
}

void PassengerJourneys::offerStandingTrain(SimulationRun& run, PassengerFlow& flow, int train, int t) {
	ensureBuilt(run);
	const Train& T = run.trains[static_cast<size_t>(train)];
	ensureStates(run, t);
	const int stop = T.serviceStopOf(T.CurrentServiceStop);
	if (stop < 0 || static_cast<size_t>(stop) != states_[static_cast<size_t>(train)].firstStop)
		return;
	const Node& node = T.Stations[static_cast<size_t>(stop)];
	const int platform = flow.platformNumber(node.stationName, node.stationPlatformId);
	// The passengers with no train to their destination at this station plan again, unless they did in this step: the train may
	// take them from another platform after the walk.
	if (retriedAt_ != t && retriedStations_.insert(node.stationName).second)
		retryWithoutService(run, flow, flow.waitingWithoutServiceAt(node.stationName), t);
	for (const int position : flow.waitingAt(platform)) {
		Passenger& passenger = flow.passenger(position);
		const Journey* journey = activeJourney(passenger);
		if (journey == nullptr || passenger.Current_Train_To_Wait == T.trainDescription)
			continue;
		const auto trip = find_if(journey->Trips.begin(), journey->Trips.end(),
			[&passenger](const Trip& candidate) { return candidate.TripID == passenger.current_TripID; });
		if (trip == journey->Trips.end())
			continue;
		if (planFails(run, passenger, *journey, *trip, t, nullopt)) {
			replanWaiting(run, passenger, t, PassengerEventReason::MissedTrain);
			flow.alighted(position);
		} else if (const optional<Plan> direct = standingDirectPlan(run, passenger, *journey, *trip, t, nullopt, train)) {
			replanWaiting(run, passenger, t, PassengerEventReason::DirectTrain, nullopt, &*direct);
			flow.alighted(position);
		}
	}
}

void PassengerJourneys::replanRefused(SimulationRun& run, Passenger& passenger, const Train& train, int t) {
	ensureBuilt(run);
	if (Journey* journey = activeJourney(passenger))
		journey->RefusedBy.emplace_back(train.trainDescription, passenger.Current_WaitingStationID);
	++run.stationPlanTotals[passenger.Current_WaitingStationID].leftBehind;
	// A train with room refused the passenger because dwell control shortened its dwell.
	const PassengerEventReason reason = train.Current_OnBoard_Passengers >= train.MAX_OnBoard_Passengers ? PassengerEventReason::TrainFull : PassengerEventReason::DwellShortened;
	run.passengerHistory.record(passenger, PassengerEventKind::Refused, reason, t + run.settings.startingSimulationTime, passenger.Current_WaitingStationID, passenger.Current_WaitingStationPlatformID, trainIndex(train.trainDescription));
	replanWaiting(run, passenger, t, reason);
}

void PassengerJourneys::flushLeftStops(SimulationRun& run, PassengerFlow& flow, int train, int t) {
	Watch& watch = watches_[static_cast<size_t>(train)];
	const Train& T = run.trains[static_cast<size_t>(train)];
	const int trainId = flow.trainNumber(T.trainDescription);
	const int now = t + run.settings.startingSimulationTime;
	for (; watch.handled < watch.firstStop; ++watch.handled) {
		const Node& stop = T.Stations[static_cast<size_t>(watch.handled)];
		// The train left only the stops where it could be boarded; a measure or a breakdown cut its call at the others, and a short
		// turn the calls before the stop where it starts.
		PassengerEventReason reason = watch.handled < boardableStopCount(T) ? PassengerEventReason::MissedTrain : runEndReason(T);
		if (watch.handled < T.runStartStop)
			reason = PassengerEventReason::TrainCancelled;
		for (const int position : flow.waitingFor(flow.platformNumber(stop.stationName, stop.stationPlatformId), trainId)) {
			Passenger& passenger = flow.passenger(position);
			const bool wasHeld = passenger.CurrentStatus == PassengerStatus::HeldAtEntrance;
			const string oldStation = passenger.Current_WaitingStationID;
			const string oldPlatform = passenger.Current_WaitingStationPlatformID;
			Journey* const journey = activeJourney(passenger);
			missedTrain(run, passenger, t, reason);
			settleReplannedWaiting(run, flow, position, wasHeld, oldStation, oldPlatform, journey, now);
		}
	}
}

bool PassengerJourneys::takesToTripEnd(const SimulationRun& run, int train, const Passenger& passenger, const Trip& trip) const {
	const Train& T = run.trains[static_cast<size_t>(train)];
	if (T.runEndStop < 0)
		return true;
	const int served = servedStopCount(T);
	for (int board = static_cast<int>(states_[static_cast<size_t>(train)].firstStop); board < boardableStopCount(T); ++board) {
		const Node& node = T.Stations[static_cast<size_t>(board)];
		if (!haltsAtStop(T, board) || node.stationName != passenger.Current_WaitingStationID
			|| node.stationPlatformId != passenger.Current_WaitingStationPlatformID)
			continue;
		for (int alight = board + 1; alight < served; ++alight)
			if (T.Stations[static_cast<size_t>(alight)].stationName == trip.Arr_Station_ID)
				return true;
	}
	return false;
}

void PassengerJourneys::replanCutTrips(SimulationRun& run, PassengerFlow& flow, int train, int t) {
	const Train& T = run.trains[static_cast<size_t>(train)];
	const int trainId = flow.trainNumber(T.trainDescription);
	if (trainId < 0)
		return;
	vector<int> waiting;
	for (int stop = watches_[static_cast<size_t>(train)].firstStop; stop < stopCount(T); ++stop) {
		const Node& node = T.Stations[static_cast<size_t>(stop)];
		const int platform = flow.platformNumber(node.stationName, node.stationPlatformId);
		if (platform < 0)
			continue;
		const vector<int> found = flow.waitingFor(platform, trainId);
		waiting.insert(waiting.end(), found.begin(), found.end());
	}
	// In the order of the passenger list, and once for a passenger at a platform where the train calls twice.
	sort(waiting.begin(), waiting.end());
	waiting.erase(unique(waiting.begin(), waiting.end()), waiting.end());
	ensureStates(run, t);
	const int now = t + run.settings.startingSimulationTime;
	for (const int position : waiting) {
		Passenger& passenger = flow.passenger(position);
		Journey* const journey = activeJourney(passenger);
		if (journey == nullptr)
			continue;
		const auto trip = find_if(journey->Trips.begin(), journey->Trips.end(),
			[&passenger](const Trip& candidate) { return candidate.TripID == passenger.current_TripID; });
		if (trip == journey->Trips.end())
			continue;
		const bool wasHeld = passenger.CurrentStatus == PassengerStatus::HeldAtEntrance;
		const string oldStation = passenger.Current_WaitingStationID;
		const string oldPlatform = passenger.Current_WaitingStationPlatformID;
		// As in checkWaiting: a train that no longer calls here is a missed train, one that ends before the stop where the
		// passenger would leave it is not. A passenger held at the entrance stays held, or queues again, as in flushLeftStops.
		if (!callsAt(run, train, passenger.Current_WaitingStationID, passenger.Current_WaitingStationPlatformID)) {
			missedTrain(run, passenger, t, runEndReason(T));
			settleReplannedWaiting(run, flow, position, wasHeld, oldStation, oldPlatform, journey, now);
		} else if (!takesToTripEnd(run, train, passenger, *trip)) {
			replanWaiting(run, passenger, t, runEndReason(T));
			settleReplannedWaiting(run, flow, position, wasHeld, oldStation, oldPlatform, journey, now);
		}
	}
}

void PassengerJourneys::setDownEarly(SimulationRun& run, Passenger& passenger, const Train& train, int stop, int t, PassengerEventReason reason,
	const Plan* given) {
	Journey* journey = activeJourney(passenger);
	if (journey == nullptr)
		return;
	const auto trip = find_if(journey->Trips.begin(), journey->Trips.end(),
		[&passenger](const Trip& candidate) { return candidate.TripID == passenger.current_TripID; });
	if (trip == journey->Trips.end())
		return;
	const int now = t + run.settings.startingSimulationTime;
	const Node& node = train.Stations[static_cast<size_t>(stop)];
	// The trip is cut short below, so keep the planned arrival of the first plan while it is still there.
	if (journey->FirstPlanArrival == -9999)
		journey->FirstPlanArrival = journey->Trips.back().Planned_Arrival_Time;
	const size_t tripIndex = static_cast<size_t>(distance(journey->Trips.begin(), trip));
	run.passengerHistory.record(passenger, reason == PassengerEventReason::TrainLate ? PassengerEventKind::Alighted : PassengerEventKind::SetDown, reason, now, node.stationName, node.stationPlatformId, trainIndex(train.trainDescription));
	passenger.CurrentStatus = PassengerStatus::OnPlatform;
	passenger.current_location_ID = passenger.Current_WaitingStationID = node.stationName;
	passenger.Current_WaitingStationPlatformID = node.stationPlatformId;
	passenger.Current_Train_Boarded = passenger.Current_Train_To_Wait = kNoneId;
	// A passenger who boarded while the train stood at the stop where it now ends has ridden nothing. The trip is dropped and
	// planned again from the stop, as for a passenger who never boarded, so it counts neither as a trip nor as a train ridden.
	const bool rodeNothing = trip->Dep_Station_ID == node.stationName && trip->Actual_Boarding_Time != -9999
		&& trip->Actual_Boarding_Time - run.settings.startingSimulationTime >= t - node.StepStopped - 1;
	if (rodeNothing) {
		planInto(run, passenger, *journey, tripIndex, t, now, train.stationPlatformNumber[static_cast<size_t>(stop)], reason, given);
		return;
	}
	trip->Arr_Station_ID = node.stationName;
	trip->Arr_Station_Platform_ID = node.stationPlatformId;
	trip->Actual_Arrival_Time = now;
	if (train.ScheduledArrivals[stop] >= 0)
		trip->Planned_Arrival_Time = roundedSeconds(train.ScheduledArrivals[stop] + run.settings.startingSimulationTime);
	if (trip->Planned_Arrival_Time != -9999)
		trip->totalArrivalDelay = trip->Actual_Arrival_Time - trip->Planned_Arrival_Time;
	trip->IsTripCompleted = true;
	planInto(run, passenger, *journey, tripIndex + 1, t, now, train.stationPlatformNumber[static_cast<size_t>(stop)], reason, given);
}

int PassengerJourneys::setDownAll(SimulationRun& run, PassengerFlow& flow, int train, int stop, int t, PassengerEventReason reason) {
	Train& T = run.trains[static_cast<size_t>(train)];
	const vector<int> onBoard = flow.takeAllOnBoard(T.trainDescription);
	for (const int position : onBoard) {
		--T.Current_OnBoard_Passengers;
		setDownEarly(run, flow.passenger(position), T, stop, t, reason);
		flow.alighted(position);
	}
	return static_cast<int>(onBoard.size());
}

int PassengerJourneys::setDownAtRunEnd(SimulationRun& run, PassengerFlow& flow, int train, int t) {
	const Train& T = run.trains[static_cast<size_t>(train)];
	if (T.runEndStop < 0 || T.runEndStandUntil <= 0.0 || !T.StoppedForServiceStop || T.serviceStopOf(T.CurrentServiceStop) != T.runEndStop)
		return 0;
	return setDownAll(run, flow, train, T.runEndStop, t, PassengerEventReason::TrainEnded);
}

void PassengerJourneys::setDownEndedTrain(SimulationRun& run, PassengerFlow& flow, int train, int t) {
	Train& T = run.trains[static_cast<size_t>(train)];
	if (flow.onBoard(T.trainDescription).empty())
		return;
	// The train ended at the last stop where it stood.
	int stop = stopCount(T) - 1;
	while (stop > 0 && T.Stations[static_cast<size_t>(stop)].StepStopped == 0)
		--stop;
	if (stop < 0)
		return;
	// A train that left the network at its end stop was cancelled there or ended there by a breakdown (runEndReason), unless it
	// continued there as another train at the last stop of its timetable; one that ran out of route ended its run.
	const bool handedOver = T.continuesIn >= 0 && run.handovers[static_cast<size_t>(T.continuesIn)].state == RollingStockHandover::State::Done
		&& T.runEndStop == stopCount(T) - 1;
	const PassengerEventReason reason = T.leftNetworkAtStop && !handedOver ? runEndReason(T) : PassengerEventReason::TrainEnded;
	// They alight at that stop, so the counts of its call have them.
	StopCallCounts& call = run.stopCalls.at(train, stop);
	call.alighted += setDownAll(run, flow, train, stop, t, reason);
	call.loadAfter = T.Current_OnBoard_Passengers;
}

Plan PassengerJourneys::tripsPlan(const SimulationRun& run, const Journey& journey, size_t from, double readyAt, int platformNumber,
	const string& platformId, int passenger, int onBoardAt, bool possibleHolds) const {
	Plan plan;
	double at = readyAt;
	int platform = platformNumber;
	const auto first = next(journey.Trips.begin(), static_cast<ptrdiff_t>(min(from, journey.Trips.size())));
	for (auto trip = first; trip != journey.Trips.end(); ++trip) {
		const string& boardPlatform = trip == first ? platformId : trip->Dep_Station_Platform_ID.str();
		const int train = trainIndex(trip->TrainServiceDescription);
		if (train < 0)
			return Plan();
		const Train& T = run.trains[static_cast<size_t>(train)];
		const passenger_routing::TrainTimetable& timetable = router_->trains()[static_cast<size_t>(train)];
		const TrainState& state = states_[static_cast<size_t>(train)];
		const size_t count = timetable.stops.size();
		const size_t boardable = min(count, static_cast<size_t>(boardableStopCount(T)));
		const size_t served = min(count, static_cast<size_t>(servedStopCount(T)));
		// A train that holds the connection for the passenger waits for the passenger until the hold ends. With possibleHolds, a
		// train that a transfer connection makes wait for the train of the trip before may still hold for the passenger, up to the
		// max wait of the connection.
		const double holdSlack = possibleHolds && trip != journey.Trips.begin()
			? max(0, transferConnectionMaxWait(run, trainIndex(prev(trip)->TrainServiceDescription), train, trip->Dep_Station_ID))
			: 0;
		const auto deadlineAt = [&](size_t stop) {
			const double timetabled = state.boardingDeadline(timetable, stop);
			return max(timetabled < 0 ? timetabled : timetabled + holdSlack, connectionHoldBoardingDeadline(run, T, static_cast<int>(stop), passenger));
		};
		// The first call that the train still makes at the station and platform of the trip and that the passenger reaches in time,
		// as the router judges it (TrainState::boardingDeadline). A call without times is reached.
		// A passenger on board stays on the train from the stop where it stands.
		const bool onBoard = trip == first && onBoardAt >= 0;
		size_t board = onBoard ? static_cast<size_t>(onBoardAt) : state.firstStop;
		for (; !onBoard && board < boardable; ++board) {
			const Node& node = T.Stations[board];
			if (node.stationName != trip->Dep_Station_ID || (!isNoneId(boardPlatform) && node.stationPlatformId != boardPlatform)
				|| !haltsAtStop(T, static_cast<int>(board)))
				continue;
			const double deadline = deadlineAt(board);
			const double walking = passenger_routing::walkingSeconds(platform, timetable.stops[board].platformNumber, run.settings.passengerWalkingSecondsPerPlatform);
			if (deadline < 0 || at + walking <= deadline)
				break;
		}
		if (board >= boardable)
			return Plan();
		// The first later call at the arrival station where a search leaves the train (TrainState::alightingTime). A call there
		// without an arrival leaves the time unknown.
		size_t alight = board + 1;
		bool callWithoutArrival = false;
		for (; alight < served; ++alight) {
			if (T.Stations[alight].stationName != trip->Arr_Station_ID)
				continue;
			if (state.alightingTime(timetable, alight) >= 0)
				break;
			callWithoutArrival = true;
		}
		if (alight >= served) {
			plan.legs.clear();
			plan.arrival = callWithoutArrival ? -1.0 : passenger_routing::kUnreached;
			return plan;
		}
		at = state.alightingTime(timetable, alight);
		platform = timetable.stops[alight].platformNumber;
		plan.legs.push_back({static_cast<size_t>(train), board, alight, deadlineAt(board), at});
	}
	plan.arrival = at;
	return plan;
}

double PassengerJourneys::planValue(const Plan& plan, double readyAt, int platformNumber, size_t ridden, bool onBoard) const {
	if (router_->weights().isDefault())
		return plan.arrival;
	return router_->cost(plan, readyAt, platformNumber, states_, ridden, onBoard);
}

bool PassengerJourneys::switchToEarlierPlan(
	SimulationRun& run, Passenger& passenger, int t, optional<int> alightedAtPlatform, PassengerEventReason reason) {
	Journey* journey = activeJourney(passenger);
	if (journey == nullptr)
		return false;
	const size_t kept = tripsBefore(*journey, passenger.current_TripID);
	if (kept >= journey->Trips.size())
		return false;
	const Trip& current = *next(journey->Trips.begin(), static_cast<ptrdiff_t>(kept));
	const int now = t + run.settings.startingSimulationTime;
	// The plan the passenger has starts on the platform of its first train, once the walk there is over. A plan whose times are
	// not known is kept.
	const auto [waitFrom, waitPlatform] = replanStart(&current, now, nullopt);
	const Plan planned = tripsPlan(run, *journey, kept, waitFrom, waitPlatform, passenger.Current_WaitingStationPlatformID,
		static_cast<int>(passenger.ListIndex));
	if (planned.arrival < 0)
		return false;
	// A new plan starts where replanWaiting starts it.
	const auto [readyAt, platformNumber] = replanStart(&current, now, alightedAtPlatform);
	const optional<Plan> plan = earlierPlan(run, *journey, passenger.Current_WaitingStationID, t, readyAt, platformNumber, kept, planned, false);
	if (!plan)
		return false;
	replanWaiting(run, passenger, t, reason, alightedAtPlatform, &*plan);
	return true;
}

optional<Plan> PassengerJourneys::earlierPlan(const SimulationRun& run, const Journey& journey, const string& origin, int t, int readyAt,
	int platformNumber, size_t ridden, const Plan& planned, bool plannedOnBoard) {
	if (planned.arrival < 0)
		return nullopt;
	Plan plan = planFrom(run, journey, origin, t, readyAt, platformNumber, ridden);
	if (!plan.reached() || plan.legs.empty()
		|| planValue(plan, readyAt, platformNumber, ridden, false) + kSwitchMarginSeconds
			>= planValue(planned, readyAt, platformNumber, ridden, plannedOnBoard))
		return nullopt;
	return plan;
}

bool PassengerJourneys::hasRoomToBoard(const SimulationRun& run, const PassengerFlow& flow, const Leg& leg) const {
	const Train& T = run.trains[leg.train];
	const Node& board = T.Stations[leg.boardStop];
	const int platform = flow.platformNumber(board.stationName, board.stationPlatformId);
	const int train = flow.trainNumber(T.trainDescription);
	const size_t waiting = platform < 0 || train < 0 ? 0 : flow.waitingFor(platform, train).size();
	return static_cast<size_t>(max(0, T.Current_OnBoard_Passengers)) + waiting < static_cast<size_t>(max(0, T.MAX_OnBoard_Passengers));
}

bool PassengerJourneys::switchOnBoard(SimulationRun& run, PassengerFlow& flow, Passenger& passenger, int train, int stop, int t) {
	Journey* journey = activeJourney(passenger);
	if (journey == nullptr || stop < 0 || stop >= Train::kMaxTimetableStations)
		return false;
	const size_t kept = tripsBefore(*journey, passenger.current_TripID);
	if (kept >= journey->Trips.size())
		return false;
	Train& T = run.trains[static_cast<size_t>(train)];
	const Node& node = T.Stations[static_cast<size_t>(stop)];
	// A passenger whose trip ends here alights as usual, and one who boarded here was offered the earlier plans while waiting.
	const Trip& current = *next(journey->Trips.begin(), static_cast<ptrdiff_t>(kept));
	if (current.Arr_Station_ID == node.stationName || current.Dep_Station_ID == node.stationName)
		return false;
	const int now = t + run.settings.startingSimulationTime;
	const int platformNumber = T.currentServiceStopPlatformNumber;
	// Staying on board, and the rest of the plan, against a plan from the platform of the train now that counts the train as ridden.
	const Plan planned = tripsPlan(run, *journey, kept, now, platformNumber, node.stationPlatformId, static_cast<int>(passenger.ListIndex), stop);
	const optional<Plan> plan = earlierPlan(run, *journey, node.stationName, t, now, platformNumber, kept + 1, planned, true);
	// A plan that rides this train on from here changes further on: the passenger stays on board and looks again there. A passenger
	// does not leave the train for one that has no room.
	if (!plan || plan->legs.front().train == static_cast<size_t>(train) || !hasRoomToBoard(run, flow, plan->legs.front()))
		return false;
	--T.Current_OnBoard_Passengers;
	setDownEarly(run, passenger, T, stop, t, PassengerEventReason::TrainLate, &*plan);
	return true;
}

vector<int> PassengerJourneys::trainsWithNewPrediction(const SimulationRun& run, int t) {
	ensureBuilt(run);
	ensureStates(run, t);
	predictions_.resize(states_.size());
	vector<int> changed;
	predictionsMoved_ = false;
	for (size_t n = 0; n < states_.size(); ++n) {
		vector<int> seen = predictionSignature(router_->trains()[n], states_[n]);
		if (seen == predictions_[n])
			continue;
		predictionsMoved_ = true;
		predictions_[n] = std::move(seen);
		if (!predictions_[n].empty())
			changed.push_back(static_cast<int>(n));
	}
	return changed;
}

int PassengerJourneys::offerEarlierPlansOnBoard(SimulationRun& run, PassengerFlow& flow, int train, int t) {
	ensureBuilt(run);
	const Train& T = run.trains[static_cast<size_t>(train)];
	if (!T.StoppedForServiceStop || T.OutOfSimulation)
		return 0;
	ensureStates(run, t);
	const TrainState& state = states_[static_cast<size_t>(train)];
	// Only at the stop where the train stands, and not at its last stop, where everyone alights: the last of its timetable, or the
	// stop where a dispatching measure ends its run (setDownEndedTrain sets everyone down there).
	const int stop = T.serviceStopOf(T.CurrentServiceStop);
	if (stop < 0 || static_cast<size_t>(stop) != state.firstStop || stop + 1 >= servedStopCount(T) || (!state.late && !state.slowed))
		return 0;
	// Once when the train comes to a stand, and again when its prediction changes while it stands.
	if (T.Stations[static_cast<size_t>(stop)].StepStopped != 1 && !binary_search(newPredictions_.begin(), newPredictions_.end(), train))
		return 0;
	int alighted = 0;
	for (const int position : flow.onBoard(T.trainDescription))
		if (switchOnBoard(run, flow, flow.passenger(position), train, stop, t)) {
			flow.alighted(position);
			++alighted;
		}
	return alighted;
}

void PassengerJourneys::offerEarlierPlans(SimulationRun& run, PassengerFlow& flow, const vector<int>& trains, int t) {
	vector<int> waiting;
	for (const int train : trains) {
		const Train& T = run.trains[static_cast<size_t>(train)];
		const int trainId = flow.trainNumber(T.trainDescription);
		if (trainId < 0)
			continue;
		for (int stop = static_cast<int>(states_[static_cast<size_t>(train)].firstStop); stop < boardableStopCount(T); ++stop) {
			const Node& node = T.Stations[static_cast<size_t>(stop)];
			const int platform = flow.platformNumber(node.stationName, node.stationPlatformId);
			if (platform < 0 || !haltsAtStop(T, stop))
				continue;
			const vector<int> found = flow.waitingFor(platform, trainId);
			waiting.insert(waiting.end(), found.begin(), found.end());
		}
	}
	offerEarlierPlansTo(run, flow, std::move(waiting), t, PassengerEventReason::TrainLate);
}

void PassengerJourneys::offerAnnouncedTrains(SimulationRun& run, PassengerFlow& flow, int t) {
	if (announcedStations_.empty())
		return;
	vector<int> waiting;
	for (const string& station : announcedStations_) {
		const vector<int> found = flow.waitingForTrainsAt(station);
		waiting.insert(waiting.end(), found.begin(), found.end());
	}
	announcedStations_.clear();
	offerEarlierPlansTo(run, flow, std::move(waiting), t, PassengerEventReason::TimetableSwitch);
}

void PassengerJourneys::offerEarlierPlansTo(SimulationRun& run, PassengerFlow& flow, vector<int> waiting, int t, PassengerEventReason reason) {
	// In the order of the passenger list, and once for a passenger listed twice, such as at a platform where a train calls twice.
	sort(waiting.begin(), waiting.end());
	waiting.erase(unique(waiting.begin(), waiting.end()), waiting.end());
	const int now = t + run.settings.startingSimulationTime;
	for (const int position : waiting) {
		Passenger& passenger = flow.passenger(position);
		const bool wasHeld = passenger.CurrentStatus == PassengerStatus::HeldAtEntrance;
		const string oldStation = passenger.Current_WaitingStationID;
		const string oldPlatform = passenger.Current_WaitingStationPlatformID;
		Journey* const journey = activeJourney(passenger);
		if (switchToEarlierPlan(run, passenger, t, nullopt, reason))
			settleReplannedWaiting(run, flow, position, wasHeld, oldStation, oldPlatform, journey, now);
	}
}

void PassengerJourneys::settleTrains(SimulationRun& run, PassengerFlow& flow, int t) {
	beginPhase();
	newPredictions_.clear();
	if (run.passengers.empty())
		return;
	ensureBuilt(run);
	// The passengers who wait for a suspended train that the announcement cancels plan again below with the variant trains.
	announceTrains(run, t);
	// Every train is brought up to date before the first passenger plans, so that the plans see all of them as they are.
	for (int n = 0; n < run.numTrains; ++n) {
		Watch& watch = watches_[static_cast<size_t>(n)];
		watch.firstStop = advanceFirstStop(run.trains[static_cast<size_t>(n)], watch.firstStop);
	}
	retriedStations_.clear();
	bool measured = false;
	for (int n = 0; n < run.numTrains; ++n) {
		flushLeftStops(run, flow, n, t);
		Watch& watch = watches_[static_cast<size_t>(n)];
		if (run.trains[static_cast<size_t>(n)].OutOfSimulation && !watch.ended) {
			watch.ended = true;
			setDownEndedTrain(run, flow, n, t);
		}
		// A standby train whose short turn was dissolved is dormant again: like a train cancelled before it entered, it no longer
		// calls anywhere, and becomes a train to plan on again when another short turn forms it.
		const Train& T = run.trains[static_cast<size_t>(n)];
		if (T.runEndStop != watch.runEndStop || T.dormant() != watch.dormant) {
			watch.runEndStop = T.runEndStop;
			watch.dormant = T.dormant();
			replanCutTrips(run, flow, n, t);
			measured = true;
		}
	}
	newPredictions_ = trainsWithNewPrediction(run, t);
	offerEarlierPlans(run, flow, newPredictions_, t);
	offerAnnouncedTrains(run, flow, t);
	// The passengers with no train to their destination plan again when the network changes, and give up after their wait.
	const bool incidents = incidentsChanged(run, t);
	if (incidents || measured || predictionsMoved_ || boardingOpened_) {
		boardingOpened_ = false;
		retriedAt_ = t;
		retryWithoutService(run, flow, flow.waitingWithoutService(), t);
	}
	giveUpWithoutService(run, flow, t);
	admitHeldPassengers(run, flow, t + run.settings.startingSimulationTime);
}

bool PassengerJourneys::incidentsChanged(const SimulationRun& run, int t) {
	vector<char> active;
	active.reserve(run.incidents.size());
	for (const SimulationIncident& incident : run.incidents)
		active.push_back(incidentApplies(incident, t) ? 1 : 0);
	// Before the first step no incident applied.
	incidentsActive_.resize(active.size(), 0);
	const bool changed = active != incidentsActive_;
	incidentsActive_ = std::move(active);
	return changed;
}

string PassengerJourneys::noServicePlatform(const SimulationRun& run, const Journey& journey, const string& station, int t) const {
	const double now = t + run.settings.startingSimulationTime;
	// The earliest call from now on, and the latest call before now, of a train that calls at the destination after it.
	const string* next = nullptr;
	const string* last = nullptr;
	double nextTime = passenger_routing::kUnreached;
	double lastTime = -passenger_routing::kUnreached;
	for (int n = 0; n < run.numTrains; ++n) {
		const Train& T = run.trains[static_cast<size_t>(n)];
		// A standby train that no short turn has formed does not run, though the router knows its arrivals, and passengers do not
		// know a variant train before its switch is announced.
		if (T.dormant() || watches_[static_cast<size_t>(n)].announcement >= 0.0)
			continue;
		const passenger_routing::TrainTimetable& timetable = router_->trains()[static_cast<size_t>(n)];
		// A train whose run a dispatching measure ends early does not call at the stops after that end.
		int destination = servedStopCount(T) - 1;
		while (destination >= 0 && T.Stations[static_cast<size_t>(destination)].stationName != journey.Arr_Station_ID)
			--destination;
		for (int s = 0; s < destination; ++s) {
			const size_t at = static_cast<size_t>(s);
			if (T.Stations[at].stationName != station || !haltsAtStop(T, s))
				continue;
			const double time = timetable.stops[at].departure >= 0 ? timetable.stops[at].departure : timetable.stops[at].arrival;
			if (time < 0)
				continue;
			if (time >= now && time < nextTime) {
				nextTime = time;
				next = &T.Stations[at].stationPlatformId.str();
			} else if (time < now && time > lastTime) {
				lastTime = time;
				last = &T.Stations[at].stationPlatformId.str();
			}
		}
	}
	if (next != nullptr)
		return *next;
	if (last != nullptr)
		return *last;
	for (const StationPlatform& platform : run.platforms)
		if (platform.StationID == station)
			return platform.ID;
	return kNoneId;
}

void PassengerJourneys::waitWithoutService(SimulationRun& run, Passenger& passenger, Journey& journey, int t) {
	const int now = t + run.settings.startingSimulationTime;
	const string station = passenger.Current_WaitingStationID;
	// A passenger who has waited the whole setting during the journey, or a setting of 0, leaves at once.
	if (journey.NoServiceWaited >= run.settings.passengerNoRouteWaitSeconds) {
		giveUpNoRoute(run, passenger, journey, t);
		return;
	}
	journey.NoServiceSince = now;
	nextGiveUp_ = min(nextGiveUp_, now + run.settings.passengerNoRouteWaitSeconds - journey.NoServiceWaited);
	passenger.IsIntheNetwork = true;
	passenger.CurrentStatus = PassengerStatus::OnPlatform;
	passenger.current_location_ID = station;
	passenger.Current_WaitingStationPlatformID = noServicePlatform(run, journey, station, t);
	passenger.current_TripID = kNoneId;
	passenger.Current_Train_To_Wait = passenger.Current_Train_Boarded = kNoneId;
	passenger.Current_Arrival_Station = passenger.Current_Arrival_Platform = kNoneId;
	EG_LOG(SimPax, Info) << "Passenger " << passenger.ID << " found no route from " << station << " to " << journey.Arr_Station_ID
						 << " for journey " << journey.ID << " and waits on " << passenger.Current_WaitingStationPlatformID << "\n";
	run.passengerHistory.record(passenger, PassengerEventKind::Waiting, PassengerEventReason::NoRoute, now, station, passenger.Current_WaitingStationPlatformID, -1);
}

void PassengerJourneys::giveUpNoRoute(SimulationRun& run, Passenger& passenger, Journey& journey, int t) {
	const int now = t + run.settings.startingSimulationTime;
	if (journey.waitsWithoutService()) {
		const int waited = max(0, now - journey.NoServiceSince);
		journey.NoServiceWaited += waited;
		journey.Waitingtime += waited;
		journey.NoServiceSince = -9999;
	}
	journey.Outcome = JourneyOutcome::NoRoute;
	const string station = passenger.Current_WaitingStationID;
	EG_LOG(SimPax, Info) << "Passenger " << passenger.ID << " found no route from " << station << " to " << journey.Arr_Station_ID
						 << " for journey " << journey.ID << (journey.NoServiceWaited > 0 ? " after waiting " + to_string(journey.NoServiceWaited) + " s" : string()) << "\n";
	run.passengerHistory.record(passenger, PassengerEventKind::GaveUp, PassengerEventReason::NoRoute, now, station, passenger.Current_WaitingStationPlatformID, -1);
	leaveNetwork(passenger, station, passenger.Current_WaitingStationPlatformID, now);
}

bool PassengerJourneys::retryWithoutService(SimulationRun& run, Passenger& passenger, int t) {
	Journey* journey = activeJourney(passenger);
	const int now = t + run.settings.startingSimulationTime;
	if (journey == nullptr || !journey->waitsWithoutService())
		return false;
	// Every trip the journey kept was ridden.
	const size_t ridden = journey->Trips.size();
	const int platform = platformNumber(passenger.Current_WaitingStationPlatformID);
	const Plan plan = planFrom(run, *journey, passenger.Current_WaitingStationID, t, now, platform, ridden);
	if (!plan.reached() || plan.legs.empty())
		return false;
	// A route is found: the wait ends and counts as waiting, and the journey follows the plan as one planned again.
	const int waited = max(0, now - journey->NoServiceSince);
	journey->NoServiceWaited += waited;
	journey->Waitingtime += waited;
	journey->NoServiceSince = -9999;
	planInto(run, passenger, *journey, ridden, t, now, platform, PassengerEventReason::NoRoute, &plan);
	return true;
}

void PassengerJourneys::retryWithoutService(SimulationRun& run, PassengerFlow& flow, const vector<int>& positions, int t) {
	const int now = t + run.settings.startingSimulationTime;
	for (const int position : positions) {
		Passenger& passenger = flow.passenger(position);
		const bool wasHeld = passenger.CurrentStatus == PassengerStatus::HeldAtEntrance;
		const string oldStation = passenger.Current_WaitingStationID;
		const string oldPlatform = passenger.Current_WaitingStationPlatformID;
		Journey* const journey = activeJourney(passenger);
		if (retryWithoutService(run, passenger, t))
			settleReplannedWaiting(run, flow, position, wasHeld, oldStation, oldPlatform, journey, now);
	}
}

void PassengerJourneys::giveUpWithoutService(SimulationRun& run, PassengerFlow& flow, int t) {
	const int now = t + run.settings.startingSimulationTime;
	// Most steps have nobody whose wait ends: only look when the earliest end has come.
	if (now < nextGiveUp_)
		return;
	nextGiveUp_ = numeric_limits<int>::max();
	for (const int position : flow.waitingWithoutService()) {
		Passenger& passenger = flow.passenger(position);
		Journey* journey = activeJourney(passenger);
		if (journey == nullptr || !journey->waitsWithoutService())
			continue;
		const int end = journey->NoServiceSince + run.settings.passengerNoRouteWaitSeconds - journey->NoServiceWaited;
		if (now < end) {
			nextGiveUp_ = min(nextGiveUp_, end);
			continue;
		}
		// A passenger held at the station entrance leaves its queue there.
		const bool wasHeld = passenger.CurrentStatus == PassengerStatus::HeldAtEntrance;
		giveUpNoRoute(run, passenger, *journey, t);
		settleReplannedWaiting(run, flow, position, wasHeld, string(), string(), journey, now);
	}
}
