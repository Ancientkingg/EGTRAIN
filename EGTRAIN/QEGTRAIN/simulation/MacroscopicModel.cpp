#include "simulation/MacroscopicModel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>

namespace {

/// Scene positions that differ by no more are the same position.
constexpr double kPositionToleranceM = 1e-6;

/// True when the train reached the timetable point.
bool reached(const MacroscopicTimetablePoint& point) {
	return std::isfinite(point.arrival) && point.arrival >= 0.0;
}

/// True when the train left the timetable point.
bool left(const MacroscopicTimetablePoint& point) {
	return std::isfinite(point.departure) && point.departure >= 0.0;
}

/// True when the train left the point in the second in which it arrived, so it did not stand at the station.
bool passesThrough(const MacroscopicTimetablePoint& point) {
	return reached(point) && left(point) && std::abs(point.departure - point.arrival) <= kBlockingTimeToleranceSeconds;
}

/// Returns `planned` when it is finite and non-negative, otherwise empty.
std::optional<double> validPlannedTime(const std::optional<double>& planned) {
	if (planned && std::isfinite(*planned) && *planned >= 0.0)
		return planned;
	return std::nullopt;
}

/// Planned duration from `from` to `to`, or empty when either event lacks a planned time.
std::optional<double> scheduledDuration(const MacroscopicEvent& from, const MacroscopicEvent& to) {
	if (from.plannedTime && to.plannedTime)
		return *to.plannedTime - *from.plannedTime;
	return std::nullopt;
}

/// The indices of the events of a train at one timetable call at a station.
struct StationEvents {
	std::optional<std::size_t> arrival;	  ///< Index of the arrival in MacroscopicModel::events
	std::optional<std::size_t> departure; ///< Index of the departure in MacroscopicModel::events
	double positionM = 0.0;				  ///< Scene position of the timetable point
	double start = 0.0;					  ///< Start of this call in seconds
	double end = 0.0;					  ///< End of this call in seconds
	/// Number of the visit of the train to the station that the call belongs to. Platforms of the station that follow each
	/// other on the route are one visit with a call at each.
	std::size_t visit = 0;
};

/// A validated, interned occupation with its geographic extent in scene metres.
struct PreparedOccupation {
	PreparedBlockingTime times; ///< Validated and resource-interned blocking time
	double lowM = 0.0;			///< Lower scene position in metres
	double highM = 0.0;			///< Upper scene position in metres
};

/// A call of a train at a station that occupies its area, with its occupations on each side of its timetable point.
struct CallingTrain {
	std::size_t train = 0;									///< Index of the train
	StationEvents events;									///< Its events at this call
	double entry = std::numeric_limits<double>::infinity(); ///< First start of occupation in the area for this call
	std::vector<PreparedBlockingTime> before;				///< Occupations that reach below the timetable point
	std::vector<PreparedBlockingTime> after;				///< Occupations that reach above it
};

/// The explicit extent or, without one, the switch cluster (MacroscopicStationArea::defaultExtentM) of each station that
/// has either, by station name.
using StationExtents = std::unordered_map<std::string, std::pair<double, double>>;

/// Hash for a pair of event indices.
struct EventPairHash {
	/// Combines the two event indices into a single hash value.
	std::size_t operator()(const std::pair<std::size_t, std::size_t>& pair) const noexcept {
		const std::size_t first = std::hash<std::size_t>{}(pair.first);
		const std::size_t second = std::hash<std::size_t>{}(pair.second);
		return first ^ (second + 0x9e3779b97f4a7c15ULL + (first << 6) + (first >> 2));
	}
};

/// Adds the events of each train and returns its calls at each station in timetable order.
std::vector<std::map<std::string, std::vector<StationEvents>>> addEvents(const std::vector<MacroscopicTrain>& trains,
	MacroscopicModel& model) {
	std::vector<std::map<std::string, std::vector<StationEvents>>> stationEvents(trains.size());
	for (std::size_t trainIndex = 0; trainIndex < trains.size(); ++trainIndex) {
		const MacroscopicTrain& train = trains[trainIndex];
		std::vector<std::size_t> realised;
		for (std::size_t pointIndex = 0; pointIndex < train.points.size(); ++pointIndex) {
			if (reached(train.points[pointIndex]) || left(train.points[pointIndex]))
				realised.push_back(pointIndex);
		}
		for (std::size_t k = 0; k < realised.size(); ++k) {
			const MacroscopicTimetablePoint& point = train.points[realised[k]];
			const bool hasArrival = reached(point);
			const bool hasDeparture = left(point);
			const bool pass = passesThrough(point);
			StationEvents events;
			events.positionM = point.positionM;
			std::vector<StationEvents>& calls = stationEvents[trainIndex][point.station];
			if (!calls.empty()) {
				const MacroscopicTimetablePoint& previous = train.points[realised[k - 1]];
				const bool sameVisit = previous.station == point.station && std::abs(previous.positionM - point.positionM) > kPositionToleranceM;
				events.visit = calls.back().visit + (sameVisit ? 0 : 1);
			}
			events.start = hasArrival ? point.arrival : point.departure;
			events.end = hasDeparture ? std::max(events.start, point.departure) : events.start;
			if (k > 0 && hasArrival) {
				events.arrival = model.events.size();
				model.events.push_back({trainIndex, realised[k], point.station,
					train.points[realised[k - 1]].station,
					pass ? MacroscopicEventType::PassArrival : MacroscopicEventType::Arrival,
					std::floor(point.arrival), validPlannedTime(point.plannedArrival)});
			}
			// A train that left a point before the end of its timetable departed, also when the run ended before it
			// reached the next point or when the train started mid-route without an arrival.
			if (realised[k] + 1 < train.points.size() && hasDeparture) {
				const std::size_t next = k + 1 < realised.size() ? realised[k + 1] : realised[k] + 1;
				events.departure = model.events.size();
				model.events.push_back({trainIndex, realised[k], point.station, train.points[next].station,
					pass ? MacroscopicEventType::PassDeparture : MacroscopicEventType::Departure,
					std::floor(point.departure), validPlannedTime(point.plannedDeparture)});
			}
			calls.push_back(events);
		}
	}
	return stationEvents;
}

/// Adds a process between each two events of a train that follow each other: thru or dwell at one timetable point, run
/// between two.
void addTrainProcesses(MacroscopicModel& model) {
	for (std::size_t index = 1; index < model.events.size(); ++index) {
		const MacroscopicEvent& from = model.events[index - 1];
		const MacroscopicEvent& to = model.events[index];
		if (from.train != to.train)
			continue;
		MacroscopicProcessType type = MacroscopicProcessType::Run;
		if (from.point == to.point)
			type = from.type == MacroscopicEventType::PassArrival ? MacroscopicProcessType::Thru : MacroscopicProcessType::Dwell;
		model.processes.push_back({index - 1, index, type, to.time - from.time, std::nullopt, std::nullopt,
			scheduledDuration(from, to)});
	}
}

/// True when the stretch from low to high is in the area: a section when a stretch of it lies inside, an element at
/// levels 3 and 4 when it lies inside.
bool inArea(double low, double high, const std::pair<double, double>& extent) {
	if (high - low <= kPositionToleranceM)
		return low >= extent.first - kPositionToleranceM && low <= extent.second + kPositionToleranceM;
	return low < extent.second - kPositionToleranceM && high > extent.first + kPositionToleranceM;
}

/// True when `section` holds any station other than `station`.
bool hasOtherStation(const MacroscopicSection& section, const std::string& station) {
	return std::any_of(section.stations.begin(), section.stations.end(),
		[&station](const std::string& candidate) { return candidate != station; });
}

/// The stretch of the area of a station for a train whose timetable point there lies at positionM: the explicit extent,
/// or the stop-containing sections of its route extended through the station's connected switch sections and crossovers
/// up to the outer switches on each side without crossing another station or taking in its switches. Empty when no
/// route section contains it.
std::optional<std::pair<double, double>> areaFor(const MacroscopicStationArea& area, const MacroscopicTrain& train,
	double positionM, const StationExtents& stationExtents) {
	if (area.extentM)
		return area.extentM;
	// The outward walk through switch sections stops halfway to each timetable point of another station on the route of the
	// train, or before the extent of that station where it lies nearer, so a default area never takes in another station's
	// switches.
	double lowerLimitM = -std::numeric_limits<double>::infinity();
	double upperLimitM = std::numeric_limits<double>::infinity();
	for (const MacroscopicTimetablePoint& point : train.points) {
		if (point.station == area.station)
			continue;
		const double halfwayM = (point.positionM + positionM) / 2.0;
		const auto other = stationExtents.find(point.station);
		const bool hasExtent = other != stationExtents.end();
		if (point.positionM <= positionM)
			lowerLimitM = std::max({lowerLimitM, halfwayM, hasExtent ? other->second.second : halfwayM});
		if (point.positionM >= positionM)
			upperLimitM = std::min({upperLimitM, halfwayM, hasExtent ? other->second.first : halfwayM});
	}
	const auto withinLimits = [lowerLimitM, upperLimitM](const std::pair<double, double>& switches) {
		return switches.first >= lowerLimitM - kPositionToleranceM && switches.second <= upperLimitM + kPositionToleranceM;
	};
	std::optional<std::pair<double, double>> extent;
	const auto mergeRange = [&extent](double low, double high) {
		extent = extent ? std::make_pair(std::min(extent->first, low), std::max(extent->second, high))
						: std::make_pair(low, high);
	};
	for (std::size_t index = 0; index < train.routeSections.size(); ++index) {
		const MacroscopicSection& section = train.routeSections[index];
		const double low = std::min(section.geoStartM, section.geoEndM);
		const double high = std::max(section.geoStartM, section.geoEndM);
		if (positionM < low - kPositionToleranceM || positionM > high + kPositionToleranceM)
			continue;
		const std::size_t runFirst = index;
		std::size_t runLast = index;
		mergeRange(low, high);
		if (section.switchExtentM)
			mergeRange(section.switchExtentM->first, section.switchExtentM->second);
		while (runLast + 1 < train.routeSections.size()) {
			const MacroscopicSection& next = train.routeSections[runLast + 1];
			const double nextLow = std::min(next.geoStartM, next.geoEndM);
			const double nextHigh = std::max(next.geoStartM, next.geoEndM);
			if (positionM < nextLow - kPositionToleranceM || positionM > nextHigh + kPositionToleranceM)
				break;
			++runLast;
			mergeRange(nextLow, nextHigh);
			if (next.switchExtentM)
				mergeRange(next.switchExtentM->first, next.switchExtentM->second);
		}

		// Locate the nearest sections holding another station on each side of the stop so default areas never cross them.
		std::size_t lowerStopIndex = runFirst;
		while (lowerStopIndex > 0 && !hasOtherStation(train.routeSections[lowerStopIndex - 1], area.station))
			--lowerStopIndex;
		std::size_t upperStopIndex = runLast + 1;
		while (upperStopIndex < train.routeSections.size() && !hasOtherStation(train.routeSections[upperStopIndex], area.station))
			++upperStopIndex;

		std::size_t loIndex = runFirst;
		std::size_t hiIndex = runLast;
		if (area.defaultExtentM) {
			for (std::size_t sectionIndex = lowerStopIndex; sectionIndex < upperStopIndex; ++sectionIndex) {
				const MacroscopicSection& candidate = train.routeSections[sectionIndex];
				const double candidateLow = std::min(candidate.geoStartM, candidate.geoEndM);
				const double candidateHigh = std::max(candidate.geoStartM, candidate.geoEndM);
				if (!inArea(candidateLow, candidateHigh, *area.defaultExtentM))
					continue;
				loIndex = std::min(loIndex, sectionIndex);
				hiIndex = std::max(hiIndex, sectionIndex);
				mergeRange(std::max(candidateLow, area.defaultExtentM->first),
					std::min(candidateHigh, area.defaultExtentM->second));
				if (candidate.switchExtentM)
					mergeRange(candidate.switchExtentM->first, candidate.switchExtentM->second);
			}
		}

		// Extend outward along the route through consecutive switch sections up to the outermost switch on each side that
		// lies within the limits.
		for (std::size_t sectionIndex = loIndex; sectionIndex > lowerStopIndex; --sectionIndex) {
			const MacroscopicSection& adjacent = train.routeSections[sectionIndex - 1];
			if (!adjacent.switchExtentM || !withinLimits(*adjacent.switchExtentM))
				break;
			mergeRange(adjacent.switchExtentM->first, adjacent.switchExtentM->second);
		}
		for (std::size_t sectionIndex = hiIndex + 1; sectionIndex < upperStopIndex; ++sectionIndex) {
			const MacroscopicSection& adjacent = train.routeSections[sectionIndex];
			if (!adjacent.switchExtentM || !withinLimits(*adjacent.switchExtentM))
				break;
			mergeRange(adjacent.switchExtentM->first, adjacent.switchExtentM->second);
		}
		index = runLast;
	}
	return extent;
}

/// Adds an occupation to a calling-train entry when it falls inside `extent`.
void addOccupationToCall(const PreparedOccupation& occupation, const std::pair<double, double>& extent,
	CallingTrain& entry) {
	if (!inArea(occupation.lowM, occupation.highM, extent))
		return;
	const double point = entry.events.positionM;
	entry.entry = std::min(entry.entry, occupation.times.startOccTime);
	if (occupation.lowM < point - kPositionToleranceM)
		entry.before.push_back(occupation.times);
	if (occupation.highM > point + kPositionToleranceM)
		entry.after.push_back(occupation.times);
}

/// The calls of trains at the station of the area that occupied the area, in the order in which they entered it.
std::vector<CallingTrain> callingTrains(const MacroscopicStationArea& area, const std::vector<MacroscopicTrain>& trains,
	const std::vector<std::vector<PreparedOccupation>>& preparedOccupations,
	const std::vector<std::map<std::string, std::vector<StationEvents>>>& stationEvents,
	const StationExtents& stationExtents) {
	std::vector<CallingTrain> calling;
	for (std::size_t trainIndex = 0; trainIndex < trains.size(); ++trainIndex) {
		const auto events = stationEvents[trainIndex].find(area.station);
		if (events == stationEvents[trainIndex].end())
			continue;
		const MacroscopicTrain& train = trains[trainIndex];
		const std::vector<StationEvents>& calls = events->second;
		std::vector<CallingTrain> entries(calls.size());
		std::vector<std::optional<std::pair<double, double>>> extents(calls.size());
		for (std::size_t callIndex = 0; callIndex < calls.size(); ++callIndex) {
			entries[callIndex].train = trainIndex;
			entries[callIndex].events = calls[callIndex];
			extents[callIndex] = areaFor(area, train, calls[callIndex].positionM, stationExtents);
		}
		for (const PreparedOccupation& occupation : preparedOccupations[trainIndex]) {
			// Assign each occupation to the nearest visit so a later one cannot constrain an earlier one.
			const double middle = (occupation.times.startOccTime + occupation.times.endOccTime) / 2.0;
			std::size_t nearestVisit = 0;
			double nearestDistance = std::numeric_limits<double>::infinity();
			for (std::size_t callIndex = 0; callIndex < calls.size(); ++callIndex) {
				const double distance = std::max({calls[callIndex].start - middle, middle - calls[callIndex].end, 0.0});
				if (distance < nearestDistance) {
					nearestDistance = distance;
					nearestVisit = calls[callIndex].visit;
				}
			}
			for (std::size_t callIndex = 0; callIndex < calls.size(); ++callIndex) {
				const auto& extent = extents[callIndex];
				if (extent && calls[callIndex].visit == nearestVisit)
					addOccupationToCall(occupation, *extent, entries[callIndex]);
			}
		}
		for (CallingTrain& entry : entries) {
			if (std::isfinite(entry.entry))
				calling.push_back(std::move(entry));
		}
	}
	std::stable_sort(calling.begin(), calling.end(),
		[](const CallingTrain& a, const CallingTrain& b) { return a.entry < b.entry; });
	return calling;
}

/// Adds the headways of each ordered pair of calls of different trains at a station: after the station, then before it.
void addStationHeadways(const std::vector<CallingTrain>& calling, const std::vector<MacroscopicTrain>& trains,
	MacroscopicModel& model) {
	for (const CallingTrain& first : calling) {
		for (const CallingTrain& second : calling) {
			if (first.train == second.train)
				continue;
			for (const bool afterStation : {true, false}) {
				// After the station a forward train leaves and a reverse train arrives; before it, the other way round.
				const auto eventOf = [afterStation, &trains](const CallingTrain& entry) {
					return afterStation != trains[entry.train].reversed ? entry.events.departure : entry.events.arrival;
				};
				const std::optional<std::size_t> firstEvent = eventOf(first);
				const std::optional<std::size_t> secondEvent = eventOf(second);
				if (!firstEvent || !secondEvent)
					continue;
				const MacroscopicEvent& from = model.events[*firstEvent];
				const MacroscopicEvent& to = model.events[*secondEvent];
				const BlockingTimePairHeadway headway = blockingTimePairHeadway(afterStation ? first.after : first.before,
					afterStation ? second.after : second.before, from.time, to.time);
				if (headway.hasSharedConstraint) {
					model.processes.push_back({*firstEvent, *secondEvent, MacroscopicProcessType::Infra,
						headway.minimumHeadway, std::nullopt, headway.criticalOccupation,
						scheduledDuration(from, to)});
				}
			}
		}
	}
}

/// Gives a headway of 0 or less, and the headway between the same events the other way round, a maximum: the headway
/// minus the occupation time of its critical block.
void addMaximumDurations(MacroscopicModel& model, std::size_t firstInfra) {
	std::unordered_map<std::pair<std::size_t, std::size_t>, std::size_t, EventPairHash> byEvents;
	byEvents.reserve(model.processes.size() - firstInfra);
	for (std::size_t index = firstInfra; index < model.processes.size(); ++index)
		byEvents.emplace(std::make_pair(model.processes[index].fromEvent, model.processes[index].toEvent), index);
	const auto setMaximum = [](MacroscopicProcess& process) {
		if (process.criticalOccupation)
			process.maximum = process.minimum - *process.criticalOccupation;
	};
	for (std::size_t index = firstInfra; index < model.processes.size(); ++index) {
		MacroscopicProcess& process = model.processes[index];
		if (process.minimum > kBlockingTimeToleranceSeconds)
			continue;
		setMaximum(process);
		const auto reverse = byEvents.find({process.toEvent, process.fromEvent});
		if (reverse != byEvents.end())
			setMaximum(model.processes[reverse->second]);
	}
}

} // namespace

const char* macroscopicEventTypeName(MacroscopicEventType type) {
	switch (type) {
		case MacroscopicEventType::Departure:
			return "0-dep";
		case MacroscopicEventType::PassDeparture:
			return "1-depthru";
		case MacroscopicEventType::PassArrival:
			return "2-arrthru";
		case MacroscopicEventType::Arrival:
			return "3-arr";
	}
	return "";
}

const char* macroscopicProcessTypeName(MacroscopicProcessType type) {
	switch (type) {
		case MacroscopicProcessType::Run:
			return "run";
		case MacroscopicProcessType::Dwell:
			return "dwell";
		case MacroscopicProcessType::Thru:
			return "thru";
		case MacroscopicProcessType::Infra:
			return "infra";
	}
	return "";
}

MacroscopicModel computeMacroscopicModel(const std::vector<MacroscopicTrain>& trains,
	const std::vector<MacroscopicStationArea>& areas) {
	MacroscopicModel result;
	computeMacroscopicModel(trains, areas, [&result](MacroscopicModel& part) {
		if (result.events.empty())
			result.events = part.events;
		result.processes.insert(result.processes.end(), part.processes.begin(), part.processes.end());
	});
	return result;
}

void computeMacroscopicModel(const std::vector<MacroscopicTrain>& trains, const std::vector<MacroscopicStationArea>& areas,
	const std::function<void(MacroscopicModel&)>& takeProcesses) {
	MacroscopicModel model;
	const std::vector<std::map<std::string, std::vector<StationEvents>>> stationEvents = addEvents(trains, model);
	addTrainProcesses(model);
	BlockingTimeResourceInterner interner;
	std::vector<std::vector<PreparedOccupation>> preparedOccupations(trains.size());
	for (std::size_t trainIndex = 0; trainIndex < trains.size(); ++trainIndex) {
		const auto& source = trains[trainIndex].occupations;
		preparedOccupations[trainIndex].reserve(source.size());
		for (std::size_t index = 0; index < source.size(); ++index) {
			if (!validBlockingTimeDiagramInput(source[index].times))
				continue;
			preparedOccupations[trainIndex].push_back({interner.prepareValidated(source[index].times, index),
				std::min(source[index].geoStartM, source[index].geoEndM),
				std::max(source[index].geoStartM, source[index].geoEndM)});
		}
	}

	StationExtents stationExtents;
	for (const MacroscopicStationArea& area : areas) {
		const std::optional<std::pair<double, double>>& extent = area.extentM ? area.extentM : area.defaultExtentM;
		if (extent)
			stationExtents.emplace(area.station, *extent);
	}
	takeProcesses(model);
	// The headways grow with the square of the trains, so they are handed over station by station. Both events of a headway
	// are at its station, so the reverse of a headway is among those of the same station.
	for (const MacroscopicStationArea& area : areas) {
		model.processes.clear();
		addStationHeadways(callingTrains(area, trains, preparedOccupations, stationEvents, stationExtents), trains, model);
		addMaximumDurations(model, 0);
		takeProcesses(model);
	}
}
