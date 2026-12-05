#include "simulation/PassengerRouting.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <tuple>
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
	if (!chosen_.empty()) {
		// Back from the chosen label through the labels where its trains were boarded.
		auto [round, index] = chosen_[station];
		for (; round > 0; --round) {
			const CostLabel& label = costRounds_[round][index];
			const TrainTimetable& train = (*trains_)[label.train];
			result.legs.push_back({label.train, label.boardStop, label.alightStop, (*states_)[label.train].departure(train, label.boardStop),
				label.arrival});
			index = label.previous;
		}
		std::reverse(result.legs.begin(), result.legs.end());
		return result;
	}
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

Router::Router(std::vector<TrainTimetable> trains, std::size_t stationCount, double walkingSecondsPerPlatform, CostWeights weights)
	: trains_(std::move(trains)), stationCount_(stationCount), walkingSecondsPerPlatform_(walkingSecondsPerPlatform), weights_(weights),
	  departures_(stationCount), previousCall_(trains_.size()) {
	constexpr std::size_t npos = static_cast<std::size_t>(-1);
	std::vector<std::size_t> lastCall(stationCount_, npos);
	for (std::size_t train = 0; train < trains_.size(); ++train) {
		const std::vector<Stop>& stops = trains_[train].stops;
		// A departure at the last stop leads nowhere.
		for (std::size_t stop = 0; stop + 1 < stops.size(); ++stop) {
			const int station = stops[stop].station;
			if (station >= 0 && static_cast<std::size_t>(station) < stationCount_ && stops[stop].departure >= 0.0)
				departures_[static_cast<std::size_t>(station)].emplace_back(train, stop);
		}
		std::vector<std::size_t>& previous = previousCall_[train];
		previous.assign(stops.size(), npos);
		for (std::size_t stop = 0; stop < stops.size(); ++stop) {
			const int station = stops[stop].station;
			if (station < 0 || static_cast<std::size_t>(station) >= stationCount_)
				continue;
			previous[stop] = lastCall[static_cast<std::size_t>(station)];
			lastCall[static_cast<std::size_t>(station)] = stop;
			if (previous[stop] != npos && (revisitingTrains_.empty() || revisitingTrains_.back() != train))
				revisitingTrains_.push_back(train);
		}
		for (const Stop& stop : stops)
			if (stop.station >= 0 && static_cast<std::size_t>(stop.station) < stationCount_)
				lastCall[static_cast<std::size_t>(stop.station)] = npos;
	}
}

void Router::allowBoarding(std::size_t train, std::size_t stop, double departure) {
	if (train >= trains_.size() || stop + 1 >= trains_[train].stops.size() || trains_[train].stops[stop].departure >= 0.0)
		return;
	Stop& call = trains_[train].stops[stop];
	call.departure = departure;
	if (call.station < 0 || static_cast<std::size_t>(call.station) >= stationCount_)
		return;
	// The departures of a station stay in the order of the trains, as the constructor gives them.
	std::vector<std::pair<std::size_t, std::size_t>>& departures = departures_[static_cast<std::size_t>(call.station)];
	const std::pair<std::size_t, std::size_t> entry{train, stop};
	departures.insert(std::upper_bound(departures.begin(), departures.end(), entry), entry);
}

Search Router::search(std::size_t origin, double readyTime, int maxTransfers, const std::vector<TrainState>& states,
	int originPlatformNumber) const {
	if (!weights_.isDefault())
		return searchByCost(origin, readyTime, maxTransfers, states, originPlatformNumber);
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

Search Router::searchByCost(std::size_t origin, double readyTime, int maxTransfers, const std::vector<TrainState>& states,
	int originPlatformNumber) const {
	using Label = Search::CostLabel;
	constexpr std::size_t npos = static_cast<std::size_t>(-1);
	Search result;
	result.trains_ = &trains_;
	result.states_ = &states;
	result.best_.assign(stationCount_, kUnreached);
	if (origin >= stationCount_ || states.size() != trains_.size())
		return result;
	for (std::size_t train = 0; train < trains_.size(); ++train)
		if (!fits(states[train], trains_[train]))
			return result;
	// The trains that call at a station twice from the first stop where they can be boarded to the last stop they serve, and the
	// stations where such a train departs twice from the same platform in those stops: see the arrivals there, below.
	std::vector<char> callsTwice(trains_.size(), 0);
	std::vector<char> departsTwice(stationCount_, 0);
	for (const std::size_t train : revisitingTrains_) {
		const std::vector<Stop>& stops = trains_[train].stops;
		const std::size_t first = states[train].firstStop;
		const std::size_t served = std::min(stops.size(), states[train].servedStops);
		for (std::size_t stop = first; stop < served; ++stop)
			for (std::size_t call = previousCall_[train][stop]; call != npos && call >= first; call = previousCall_[train][call]) {
				callsTwice[train] = 1;
				if (stop + 1 < served && stops[stop].departure >= 0.0 && stops[call].departure >= 0.0
					&& stops[call].platformNumber == stops[stop].platformNumber)
					departsTwice[static_cast<std::size_t>(stops[stop].station)] = 1;
			}
	}
	std::vector<std::vector<Label>>& rounds = result.costRounds_;
	Label start;
	start.arrival = readyTime;
	start.platformNumber = originPlatformNumber;
	start.train = npos;
	start.departure = readyTime;
	// See the arrivals at a station where a train departs twice from the same platform, below.
	if (departsTwice[origin] != 0)
		start.lock = std::numeric_limits<double>::infinity();
	rounds.push_back({start});

	// a beats b, aRound and bRound being their rounds: on the same platform, no later, and no dearer once a waits until b arrives.
	// A label that cannot board the train it left again counts what that train could save it (Label::lock), unless b left the
	// same train at the same stop, and so cannot board it either. Equal labels keep the fewer trains, then the earlier departure,
	// then the one found first.
	const auto beats = [this](const Label& a, std::size_t aRound, const Label& b, std::size_t bRound) {
		if (a.platformNumber != b.platformNumber || a.arrival > b.arrival)
			return false;
		const bool sameRide = aRound > 0 && bRound > 0 && a.train == b.train && a.alightStop == b.alightStop;
		const double through = a.cost + weights_.waiting * (b.arrival - a.arrival) + (sameRide ? 0.0 : a.lock);
		if (through != b.cost)
			return through < b.cost;
		return a.arrival < b.arrival || aRound < bRound || (aRound == bRound && a.departure <= b.departure);
	};
	// For each station and each platform of it the labels that no other label beats over all rounds so far, each with its round
	// and index (a copy, so that they lie together), and the labels of the station of the round before and of this round, as
	// indices. Only a label on the same platform can beat another.
	struct Held {
		Label label;
		std::size_t round;
		std::size_t index;
	};
	struct Platform {
		int number;
		std::vector<Held> labels;
	};
	std::vector<std::vector<Platform>> best(stationCount_);
	const auto bag = [&best](std::size_t station, int platformNumber) -> std::vector<Held>& {
		std::vector<Platform>& platforms = best[station];
		for (Platform& platform : platforms)
			if (platform.number == platformNumber)
				return platform.labels;
		platforms.push_back({platformNumber, {}});
		return platforms.back().labels;
	};
	std::vector<std::vector<std::size_t>> previous(stationCount_);
	std::vector<std::vector<std::size_t>> current(stationCount_);
	bag(origin, originPlatformNumber).push_back({start, 0, 0});
	previous[origin].push_back(0);
	std::vector<std::size_t> marked{origin};
	std::vector<char> isMarked(stationCount_, 0);
	// A boarding of a train: the stop, the cost when the train leaves there minus the cost of riding it from the start of the
	// clock (so that the boarding with the least key is the cheapest at every later stop), the cost and departure there, the label
	// it was boarded from and the round. Each train keeps its boardings by stop, one for each stop, over all rounds: what a
	// boarding of a round before reaches beats what a dearer one at the same or a later stop would reach.
	struct Boarding {
		std::size_t stop;
		double key;
		double cost;
		double departure;
		std::size_t label;
		std::size_t round;
	};
	std::vector<std::vector<Boarding>> boardings(trains_.size());
	std::vector<std::size_t> boarded;
	std::vector<std::size_t> boardedRound(trains_.size(), 0);
	std::vector<std::pair<std::size_t, std::size_t>> cheapest;
	// The arrivals of the labels of a station in that order, and the platforms among them, each with its first label and the one
	// after its last.
	std::vector<double> arrivals;
	struct Group {
		int platformNumber;
		std::size_t first;
		std::size_t end;
	};
	std::vector<Group> groups;

	const int roundCount = std::max(0, maxTransfers) + 1;
	for (std::size_t round = 1; round <= static_cast<std::size_t>(roundCount) && !marked.empty(); ++round) {
		const std::vector<Label>& before = rounds[round - 1];
		for (const std::size_t station : marked) {
			// The labels that reached the station in the round before, by platform and then by arrival. Waiting from an
			// arrival to a departure costs the same from every label of a platform, so the cheapest label from which to catch
			// a train is the one with the least cost less waiting weight times arrival among those that are on the platform
			// in time. For each first part of a platform, `cheapest` holds that label and the cheapest label that did not
			// leave the same train, for the train that the cheapest left cannot be boarded again from it.
			std::vector<std::size_t>& order = previous[station];
			std::sort(order.begin(), order.end(), [&before](std::size_t a, std::size_t b) {
				return std::tie(before[a].platformNumber, before[a].arrival, a) < std::tie(before[b].platformNumber, before[b].arrival, b);
			});
			cheapest.resize(order.size());
			arrivals.resize(order.size());
			groups.clear();
			const auto value = [&](std::size_t index) { return before[index].cost - weights_.waiting * before[index].arrival; };
			for (std::size_t at = 0; at < order.size(); ++at) {
				const std::size_t index = order[at];
				std::pair<std::size_t, std::size_t> held{index, npos};
				if (at > 0 && before[order[at - 1]].platformNumber == before[index].platformNumber) {
					held = cheapest[at - 1];
					if (value(index) < value(held.first)) {
						if (before[index].train != before[held.first].train)
							held.second = held.first;
						held.first = index;
					} else if (before[index].train != before[held.first].train && (held.second == npos || value(index) < value(held.second)))
						held.second = index;
				}
				cheapest[at] = held;
				arrivals[at] = before[index].arrival;
				if (at == 0 || before[order[at - 1]].platformNumber != before[index].platformNumber)
					groups.push_back({before[index].platformNumber, at, at});
				++groups.back().end;
			}
			for (const auto& [train, stop] : departures_[station]) {
				const TrainState& state = states[train];
				if (stop < state.firstStop || stop + 1 >= state.servedStops)
					continue;
				const double departure = state.boardingDeadline(trains_[train], stop);
				if (departure < 0.0)
					continue;
				const std::size_t boardStop = stop;
				const bool revisits = callsTwice[train] != 0;
				// A passenger boards at the first call at the station and platform that it is in time for: the latest departure of
				// the earlier such calls, or none.
				double earlier = -1.0;
				const std::vector<std::size_t>& previousCall = previousCall_[train];
				for (std::size_t call = revisits ? previousCall[boardStop] : npos; call != npos && call >= state.firstStop; call = previousCall[call]) {
					const Stop& other = trains_[train].stops[call];
					if (other.platformNumber == trains_[train].stops[boardStop].platformNumber && other.departure >= 0.0)
						earlier = std::max(earlier, state.boardingDeadline(trains_[train], call));
				}
				for (const Group& group : groups) {
					const double walking = walkingSeconds(group.platformNumber, trains_[train].stops[stop].platformNumber, walkingSecondsPerPlatform_);
					// The labels of this platform that are on the train's platform in time, after those in time for an earlier call.
					const auto onTime = [&](double by) {
						return static_cast<std::size_t>(
							std::partition_point(arrivals.begin() + static_cast<std::ptrdiff_t>(group.first), arrivals.begin() + static_cast<std::ptrdiff_t>(group.end),
								[&](double arrival) { return arrival + walking <= by; })
							- arrivals.begin());
					};
					const std::size_t inTime = onTime(departure);
					const std::size_t first = earlier < 0.0 ? group.first : onTime(earlier);
					if (inTime <= first)
						continue;
					// A passenger does not leave a train to board it again.
					std::size_t index = npos;
					if (first == group.first) {
						index = cheapest[inTime - 1].first;
						if (round > 1 && before[index].train == train)
							index = cheapest[inTime - 1].second;
					} else {
						for (std::size_t at = first; at < inTime; ++at)
							if (!(round > 1 && before[order[at]].train == train) && (index == npos || value(order[at]) < value(index)))
								index = order[at];
					}
					if (index == npos)
						continue;
					const Label& reached = before[index];
					const double cost = reached.cost + weights_.walking * walking + weights_.waiting * (departure - reached.arrival - walking)
						+ (round > 1 ? weights_.transferSeconds : 0.0);
					// Only the boarding with the least key at a stop rides on, the first found of equal keys, and a boarding
					// with a key no less than one at an earlier stop, or one of a round before at the same stop, is never taken.
					// On a train that calls at a station twice a boarding at an earlier stop may have to leave earlier, so there
					// only a boarding at the same stop counts.
					const double key = cost - weights_.ride(state) * departure;
					std::vector<Boarding>& list = boardings[train];
					auto same = list.begin();
					while (same != list.end() && same->stop < boardStop && (revisits || same->key > key))
						++same;
					if (same != list.end() && (same->stop < boardStop || (same->stop == boardStop && same->key <= key)))
						continue;
					if (boardedRound[train] != round) {
						boardedRound[train] = round;
						boarded.push_back(train);
					}
					if (same != list.end() && same->stop == boardStop)
						*same = {boardStop, key, cost, departure, index, round};
					else
						list.insert(same, {boardStop, key, cost, departure, index, round});
				}
			}
		}
		for (const std::size_t station : marked)
			previous[station].clear();

		rounds.emplace_back();
		std::vector<Label>& made = rounds.back();
		std::vector<std::size_t> reachedNow;
		for (const std::size_t train : boarded) {
			std::vector<Boarding>& list = boardings[train];
			const std::vector<Stop>& stops = trains_[train].stops;
			const TrainState& state = states[train];
			const double rate = weights_.ride(state);
			std::size_t next = 0;
			while (list[next].round != round)
				++next;
			const Boarding* riding = nullptr;
			const std::size_t served = std::min(stops.size(), state.servedStops);
			for (std::size_t stop = list[next].stop; stop < served; ++stop) {
				const Stop& alight = stops[stop];
				// A passenger leaves at the first call at a station after boarding: on a train that calls at the station before,
				// only a boarding from that call on rides to this one.
				const Boarding* from = riding;
				if (callsTwice[train] != 0 && riding != nullptr)
					for (std::size_t call = previousCall_[train][stop]; call != npos; call = previousCall_[train][call])
						if (state.alightingTime(trains_[train], call) >= 0.0) {
							from = nullptr;
							for (const Boarding& boarding : list)
								if (boarding.round == round && boarding.stop >= call && boarding.stop < stop && (from == nullptr || boarding.key < from->key))
									from = &boarding;
							break;
						}
				const double arrival = from == nullptr ? -1.0 : state.alightingTime(trains_[train], stop);
				if (arrival >= 0.0 && alight.station >= 0 && static_cast<std::size_t>(alight.station) < stationCount_) {
					const std::size_t station = static_cast<std::size_t>(alight.station);
					Label label;
					label.arrival = arrival;
					label.cost = from->cost + rate * (arrival - from->departure);
					label.platformNumber = alight.platformNumber;
					label.train = train;
					label.boardStop = from->stop;
					label.alightStop = stop;
					label.previous = from->label;
					label.departure = from->departure;
					std::vector<Held>& held = bag(station, label.platformNumber);
					const bool beaten = std::any_of(held.begin(), held.end(), [&](const Held& other) { return beats(other.label, other.round, label, round); });
					if (!beaten) {
						// What riding on would save over boarding this train again where it leaves this stop: the ride at its rate
						// instead of the wait. Nothing when a ride costs no more than a wait, nor when the train leaves before it arrives.
						const double leaves = served > stop + 1 ? state.departure(trains_[train], stop) : -1.0;
						if (rate > weights_.waiting && leaves > arrival)
							label.lock = (rate - weights_.waiting) * (leaves - arrival);
						// A passenger who rides on a train that calls at a station twice may not be able to leave it where one who
						// boards it again can, and where a train departs twice from the same platform an earlier arrival may have to
						// board it at the first call where a later one boards at the second: such an arrival beats no other.
						if (callsTwice[train] != 0 || departsTwice[station] != 0)
							label.lock = std::numeric_limits<double>::infinity();
						const std::size_t index = made.size();
						made.push_back(label);
						held.erase(
							std::remove_if(held.begin(), held.end(), [&](const Held& other) { return beats(label, round, other.label, other.round); }), held.end());
						held.push_back({label, round, index});
						std::vector<std::size_t>& here = current[station];
						here.erase(std::remove_if(here.begin(), here.end(), [&](std::size_t other) { return beats(made[index], round, made[other], round); }),
							here.end());
						here.push_back(index);
						if (!isMarked[station]) {
							isMarked[station] = 1;
							reachedNow.push_back(station);
						}
					}
				}
				// A boarding here rides from this stop on.
				for (; next < list.size() && list[next].stop == stop; ++next)
					if (list[next].round == round && (riding == nullptr || list[next].key < riding->key))
						riding = &list[next];
			}
		}
		boarded.clear();
		for (const std::size_t station : reachedNow) {
			isMarked[station] = 0;
			std::swap(previous[station], current[station]);
		}
		marked = std::move(reachedNow);
	}

	// The least cost at each station, then the earliest arrival, the fewest trains and the last train that leaves earlier.
	result.chosen_.assign(stationCount_, {npos, npos});
	for (std::size_t station = 0; station < stationCount_; ++station) {
		const Label* chosen = nullptr;
		for (const Platform& platform : best[station])
			for (const Held& held : platform.labels) {
				const Label& label = held.label;
				if (chosen == nullptr || label.cost < chosen->cost
					|| (label.cost == chosen->cost
						&& (label.arrival < chosen->arrival
							|| (label.arrival == chosen->arrival
								&& (held.round < result.chosen_[station].first
									|| (held.round == result.chosen_[station].first && label.departure < chosen->departure)))))) {
					chosen = &label;
					result.chosen_[station] = {held.round, held.index};
				}
			}
		if (chosen != nullptr)
			result.best_[station] = chosen->arrival;
	}
	return result;
}

double Router::cost(const Plan& plan, double readyTime, int platformNumber, const std::vector<TrainState>& states, std::size_t ridden,
	bool onBoard) const {
	if (!plan.reached())
		return kUnreached;
	double total = 0.0;
	double at = readyTime;
	int platform = platformNumber;
	for (std::size_t leg = 0; leg < plan.legs.size(); ++leg) {
		const Leg& ride = plan.legs[leg];
		if (ride.train >= trains_.size() || ride.train >= states.size() || ride.boardStop >= trains_[ride.train].stops.size()
			|| ride.alightStop >= trains_[ride.train].stops.size())
			return kUnreached;
		const std::vector<Stop>& stops = trains_[ride.train].stops;
		double boards = at;
		if (!onBoard || leg > 0) {
			const double walking = walkingSeconds(platform, stops[ride.boardStop].platformNumber, walkingSecondsPerPlatform_);
			const double ready = at + walking;
			boards = std::max(ready, ride.departure);
			total += weights_.walking * walking + weights_.waiting * (boards - ready) + (ridden + leg > 0 ? weights_.transferSeconds : 0.0);
		}
		total += weights_.ride(states[ride.train]) * std::max(0.0, ride.arrival - boards);
		at = ride.arrival;
		platform = stops[ride.alightStop].platformNumber;
	}
	return total;
}

} // namespace passenger_routing
