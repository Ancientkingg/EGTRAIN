#include "simulation/PassengerRouting.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace passenger_routing {

namespace {
// The planned time at which the train leaves the stop: its departure, or its arrival when it has none; below 0 for neither.
double plannedLeave(const Stop& stop) {
	return stop.departure >= 0.0 ? stop.departure : stop.arrival;
}

// The planned time at which the train reaches the stop: its arrival, or its departure when it has none; below 0 for neither.
double plannedReach(const Stop& stop) {
	return stop.arrival >= 0.0 ? stop.arrival : stop.departure;
}

// A planned time moved by seconds; a missing time stays missing.
double shifted(double planned, double seconds) {
	return planned >= 0.0 ? planned + seconds : planned;
}

// The running time from stop `from` to the next stop of a train that leaves at `leave`, under the limit of progress that applies
// then; below 0 when no limit applies or the running time is not known.
double limitedRun(const TrainProgress& progress, std::size_t from, double leave) {
	for (const LimitPeriod& period : progress.limits)
		if (leave < period.ends)
			return from < period.runs.size() ? period.runs[from] : -1.0;
	return -1.0;
}

// The seconds that the speed restrictions of progress add to a run that starts at leave: the current run, or the run from stop
// `from`. runSeconds becomes the running time of the run without them, and setOff when the current run starts.
double restrictionLoss(const TrainProgress& progress, bool current, std::size_t from, double leave, double& runSeconds, double& setOff) {
	double lost = 0.0;
	for (const RestrictionPassage& passage : progress.passages) {
		if (passage.current != current || (!current && passage.from != from))
			continue;
		if (!passage.appliesTo(current ? passage.setOff : leave))
			continue;
		lost += passage.lostSeconds;
		runSeconds = passage.runSeconds;
		setOff = passage.setOff;
	}
	return lost;
}

// True when the state has no predicted times, or one of each per stop of the train.
bool fits(const TrainState& state, const TrainTimetable& train) {
	return (state.arrivals.empty() && state.departures.empty())
		|| (state.arrivals.size() == train.stops.size() && state.departures.size() == train.stops.size());
}
} // namespace

double walkingSeconds(int fromPlatformNumber, int toPlatformNumber, double secondsPerPlatform) {
	if (fromPlatformNumber == 0 || toPlatformNumber == 0)
		return 0.0;
	return secondsPerPlatform * std::abs(fromPlatformNumber - toPlatformNumber);
}

double limitedStretchSeconds(double lengthMetres, double speedMs, double limitMs) {
	const double speed = speedMs > 0.0 && std::isfinite(speedMs) ? std::min(speedMs, limitMs) : limitMs;
	return lengthMetres / speed;
}

namespace {
// predictTrainState, with the train slowed or not. metRestriction, when given, becomes true when a speed restriction lengthens a
// run.
TrainState predictedState(const TrainTimetable& timetable, const TrainProgress& progress, double lateThresholdSeconds, bool slowed,
	bool* metRestriction) {
	TrainState state;
	state.firstStop = progress.firstStop;
	state.delay = progress.delay;
	state.late = progress.delay > lateThresholdSeconds;
	state.slowed = slowed;
	const std::vector<Stop>& stops = timetable.stops;
	const std::size_t count = stops.size();
	// The lateness that the train carries from stop to stop: the delay when the times are predicted, at least the time it stands
	// past its planned departure, and what it loses under a limit.
	double lateness = state.late || state.slowed ? progress.delay : 0.0;
	if (progress.standing && progress.firstStop < count && stops[progress.firstStop].departure >= 0.0)
		lateness = std::max(lateness, progress.now - stops[progress.firstStop].departure);
	if (lateness <= 0.0 && !state.slowed)
		return state;
	state.arrivals.resize(count);
	state.departures.resize(count);
	for (std::size_t stop = 0; stop < count; ++stop) {
		state.arrivals[stop] = shifted(stops[stop].arrival, lateness);
		state.departures[stop] = shifted(stops[stop].departure, lateness);
	}
	if (!state.slowed)
		return state;
	// When the train leaves the stop before; below 0 when not known.
	double atBefore = -1.0;
	for (std::size_t stop = progress.nextStop; stop < count; ++stop) {
		double reached = -1.0;
		if (stop == progress.nextStop) {
			reached = progress.nextArrival;
			double runSeconds = 0.0;
			double setOff = -1.0;
			const double lost = restrictionLoss(progress, true, stop, -1.0, runSeconds, setOff);
			if (lost > 0.0) {
				reached = (reached >= 0.0 ? reached : setOff + runSeconds) + lost;
				if (metRestriction)
					*metRestriction = true;
			}
		} else if (atBefore >= 0.0) {
			// The longer of the run under the limit that applies when the train leaves and the planned running time, where both
			// planned times are known; a train never reaches a stop before it leaves the one before.
			const std::size_t from = stop - 1;
			const double planned = plannedLeave(stops[from]) >= 0.0 && plannedReach(stops[stop]) >= 0.0
				? plannedReach(stops[stop]) - plannedLeave(stops[from])
				: 0.0;
			double run = limitedRun(progress, from, atBefore);
			double runSeconds = 0.0;
			double setOff = -1.0;
			const double lost = restrictionLoss(progress, false, from, atBefore, runSeconds, setOff);
			if (lost > 0.0) {
				run = (run >= 0.0 ? run : runSeconds) + lost;
				if (metRestriction)
					*metRestriction = true;
			}
			reached = atBefore + std::max({run, planned, 0.0});
		}
		// The lateness only grows, so the predicted times never decrease along the stops.
		if (reached >= 0.0 && plannedReach(stops[stop]) >= 0.0)
			lateness = std::max(lateness, reached - plannedReach(stops[stop]));
		state.arrivals[stop] = shifted(stops[stop].arrival, lateness);
		state.departures[stop] = shifted(stops[stop].departure, lateness);
		// The train leaves at its predicted departure, or at its arrival; a stop without planned times when it gets there. A train
		// that stands at its stop leaves it now at the earliest.
		if (state.departures[stop] >= 0.0)
			atBefore = state.departures[stop];
		else
			atBefore = state.arrivals[stop] >= 0.0 ? state.arrivals[stop] : reached;
		if (progress.standing && stop == progress.firstStop)
			atBefore = std::max(atBefore, progress.now);
	}
	return state;
}
} // namespace

TrainState predictTrainState(const TrainTimetable& timetable, const TrainProgress& progress, double lateThresholdSeconds) {
	// A train that only passes speed restrictions is slowed when one of them lengthens a run on its predicted times.
	if (!progress.limited && !progress.passages.empty()) {
		bool met = false;
		TrainState slowed = predictedState(timetable, progress, lateThresholdSeconds, true, &met);
		if (met)
			return slowed;
	}
	return predictedState(timetable, progress, lateThresholdSeconds, progress.limited, nullptr);
}

double Search::arrival(std::size_t station) const {
	return station < best_.size() ? best_[station] : kUnreached;
}

Plan Search::plan(std::size_t station) const {
	Plan result;
	if (station >= best_.size() || best_[station] == kUnreached)
		return result;
	result.arrival = best_[station];
	// The first round that reaches the earliest arrival uses the fewest trains.
	std::size_t round = 0;
	while (round < rounds_.size() && rounds_[round][station].arrival != best_[station])
		++round;
	std::size_t at = station;
	for (; round > 0; --round) {
		const Label& label = rounds_[round][at];
		const TrainTimetable& train = (*trains_)[label.train];
		result.legs.push_back({label.train, label.boardStop, label.alightStop, (*states_)[label.train].departure(train, label.boardStop),
			label.arrival});
		at = static_cast<std::size_t>(train.stops[label.boardStop].station);
	}
	std::reverse(result.legs.begin(), result.legs.end());
	return result;
}

Router::Router(std::vector<TrainTimetable> trains, std::size_t stationCount, double walkingSecondsPerPlatform)
	: trains_(std::move(trains)), stationCount_(stationCount), walkingSecondsPerPlatform_(walkingSecondsPerPlatform), departures_(stationCount) {
	for (std::size_t train = 0; train < trains_.size(); ++train) {
		const std::vector<Stop>& stops = trains_[train].stops;
		// A departure at the last stop leads nowhere.
		for (std::size_t stop = 0; stop + 1 < stops.size(); ++stop) {
			const int station = stops[stop].station;
			if (station >= 0 && static_cast<std::size_t>(station) < stationCount_ && stops[stop].departure >= 0.0)
				departures_[static_cast<std::size_t>(station)].emplace_back(train, stop);
		}
	}
}

Search Router::search(std::size_t origin, double readyTime, int maxTransfers, const std::vector<TrainState>& states,
	int originPlatformNumber) const {
	Search result;
	result.trains_ = &trains_;
	result.states_ = &states;
	result.best_.assign(stationCount_, kUnreached);
	if (origin >= stationCount_ || states.size() != trains_.size())
		return result;
	for (std::size_t train = 0; train < trains_.size(); ++train)
		if (!fits(states[train], trains_[train]))
			return result;

	result.rounds_.emplace_back(stationCount_);
	result.rounds_[0][origin].arrival = readyTime;
	result.rounds_[0][origin].platformNumber = originPlatformNumber;
	result.best_[origin] = readyTime;
	std::vector<std::size_t> marked{origin};
	// The earliest stop where each train can be boarded in the current round; npos when it cannot.
	constexpr std::size_t npos = static_cast<std::size_t>(-1);
	std::vector<std::size_t> boardAt(trains_.size(), npos);
	std::vector<std::size_t> boarded;
	std::vector<char> isMarked(stationCount_, 0);

	const int rounds = std::max(0, maxTransfers) + 1;
	for (int round = 1; round <= rounds && !marked.empty(); ++round) {
		const std::vector<Search::Label>& previous = result.rounds_[static_cast<std::size_t>(round - 1)];
		// Every train that departs from a station reached in the previous round, at the earliest stop where the
		// passenger is on the platform in time.
		for (const std::size_t station : marked) {
			const Search::Label& reached = previous[station];
			for (const auto& [train, stop] : departures_[station]) {
				const TrainState& state = states[train];
				if (stop < state.firstStop || stop + 1 >= state.servedStops)
					continue;
				const double walking = walkingSeconds(reached.platformNumber, trains_[train].stops[stop].platformNumber, walkingSecondsPerPlatform_);
				const double departure = state.boardingDeadline(trains_[train], stop);
				if (departure < 0.0 || reached.arrival + walking > departure)
					continue;
				if (boardAt[train] == npos)
					boarded.push_back(train);
				boardAt[train] = std::min(boardAt[train], stop);
			}
		}

		result.rounds_.emplace_back(stationCount_);
		std::vector<Search::Label>& current = result.rounds_.back();
		marked.clear();
		for (const std::size_t train : boarded) {
			const std::vector<Stop>& stops = trains_[train].stops;
			const TrainState& state = states[train];
			const std::size_t board = boardAt[train];
			for (std::size_t stop = board + 1; stop < std::min(stops.size(), state.servedStops); ++stop) {
				const Stop& alight = stops[stop];
				if (alight.station < 0 || static_cast<std::size_t>(alight.station) >= stationCount_)
					continue;
				const std::size_t station = static_cast<std::size_t>(alight.station);
				const double arrival = state.alightingTime(trains_[train], stop);
				if (arrival < 0.0)
					continue;
				// Equal arrivals keep the earlier round, which uses fewer trains. In the same round the train that leaves
				// earlier wins, and the first one found when they leave together.
				if (arrival > result.best_[station])
					continue;
				if (arrival == result.best_[station]) {
					const Search::Label& held = current[station];
					if (held.arrival != arrival
						|| state.departure(trains_[train], board) >= states[held.train].departure(trains_[held.train], held.boardStop))
						continue;
				}
				result.best_[station] = arrival;
				current[station] = {arrival, alight.platformNumber, train, board, stop};
				if (!isMarked[station]) {
					isMarked[station] = 1;
					marked.push_back(station);
				}
			}
			boardAt[train] = npos;
		}
		boarded.clear();
		for (const std::size_t station : marked)
			isMarked[station] = 0;
	}
	return result;
}

} // namespace passenger_routing
