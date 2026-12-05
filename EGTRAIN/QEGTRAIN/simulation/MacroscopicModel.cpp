#include "simulation/MacroscopicModel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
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
	return left(point) && std::abs(point.departure - point.arrival) <= kBlockingTimeToleranceSeconds;
}

/// The ids of the events of a train at its first timetable point at a station; 0 for an event it does not have.
struct StationEvents {
	int arrival = 0;		///< id of the arrival
	int departure = 0;		///< id of the departure
	double positionM = 0.0; ///< Scene position of the timetable point
};

/// A train that called at a station and occupies its area, with its occupations on each side of its timetable point.
struct CallingTrain {
	std::size_t train = 0;									///< index of the train
	StationEvents events;									///< its events at the station
	double entry = std::numeric_limits<double>::infinity(); ///< its first start of occupation in the area
	std::vector<PreparedBlockingTime> before;				///< occupations that reach below the timetable point
	std::vector<PreparedBlockingTime> after;				///< occupations that reach above it
};

/// A validated, interned occupation with its geographic extent in scene metres.
struct PreparedOccupation {
	PreparedBlockingTime times; ///< Validated and resource-interned blocking time
	double lowM = 0.0;			///< Lower scene position in metres
	double highM = 0.0;			///< Upper scene position in metres
};

/// Adds the events of each train to the model and returns, for each train, its events at the first timetable point of
/// each station.
std::vector<std::map<std::string, StationEvents>> addEvents(const std::vector<MacroscopicTrain>& trains,
	MacroscopicModel& model) {
	std::vector<std::map<std::string, StationEvents>> stationEvents(trains.size());
	for (std::size_t trainIndex = 0; trainIndex < trains.size(); ++trainIndex) {
		const MacroscopicTrain& train = trains[trainIndex];
		std::vector<std::size_t> realised;
		for (std::size_t pointIndex = 0; pointIndex < train.points.size(); ++pointIndex) {
			if (reached(train.points[pointIndex]))
				realised.push_back(pointIndex);
		}
		for (std::size_t k = 0; k < realised.size(); ++k) {
			const MacroscopicTimetablePoint& point = train.points[realised[k]];
			const bool pass = passesThrough(point);
			StationEvents events;
			events.positionM = point.positionM;
			if (k > 0) {
				events.arrival = static_cast<int>(model.events.size()) + 1;
				model.events.push_back({events.arrival, trainIndex, realised[k], point.station,
					train.points[realised[k - 1]].station,
					pass ? MacroscopicEventType::PassArrival : MacroscopicEventType::Arrival, std::floor(point.arrival)});
			}
			// A train that left a point before the end of its timetable departed, also when the run ended before it
			// reached the next point.
			if (realised[k] + 1 < train.points.size() && left(point)) {
				const std::size_t next = k + 1 < realised.size() ? realised[k + 1] : realised[k] + 1;
				events.departure = static_cast<int>(model.events.size()) + 1;
				model.events.push_back({events.departure, trainIndex, realised[k], point.station, train.points[next].station,
					pass ? MacroscopicEventType::PassDeparture : MacroscopicEventType::Departure, std::floor(point.departure)});
			}
			stationEvents[trainIndex].emplace(point.station, events);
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
		model.processes.push_back({from.id, to.id, type, to.time - from.time, std::nullopt, -1.0});
	}
}

/// The stretch of the area of a station for a train whose timetable point there lies at positionM: the given extent, or
/// the sections of its route that contain the point, from the lowest to the highest of their ends. Empty when no
/// section contains it.
std::optional<std::pair<double, double>> areaFor(const MacroscopicStationArea& area, const MacroscopicTrain& train,
	double positionM) {
	if (area.extentM)
		return area.extentM;
	std::optional<std::pair<double, double>> extent;
	for (const MacroscopicSection& section : train.routeSections) {
		const double low = std::min(section.geoStartM, section.geoEndM);
		const double high = std::max(section.geoStartM, section.geoEndM);
		if (positionM < low - kPositionToleranceM || positionM > high + kPositionToleranceM)
			continue;
		extent = extent ? std::make_pair(std::min(extent->first, low), std::max(extent->second, high)) : std::make_pair(low, high);
	}
	return extent;
}

/// True when the stretch from low to high is in the area: a section when a stretch of it lies inside, an element at
/// levels 3 and 4 when it lies inside.
bool inArea(double low, double high, const std::pair<double, double>& extent) {
	if (high - low <= kPositionToleranceM)
		return low >= extent.first - kPositionToleranceM && low <= extent.second + kPositionToleranceM;
	return low < extent.second - kPositionToleranceM && high > extent.first + kPositionToleranceM;
}

/// The trains that called at the station of the area and occupied the area, in the order in which they entered it.
std::vector<CallingTrain> callingTrains(const MacroscopicStationArea& area, const std::vector<MacroscopicTrain>& trains,
	const std::vector<std::vector<PreparedOccupation>>& preparedOccupations,
	const std::vector<std::map<std::string, StationEvents>>& stationEvents) {
	std::vector<CallingTrain> calling;
	for (std::size_t trainIndex = 0; trainIndex < trains.size(); ++trainIndex) {
		const auto events = stationEvents[trainIndex].find(area.station);
		if (events == stationEvents[trainIndex].end())
			continue;
		const MacroscopicTrain& train = trains[trainIndex];
		const double point = events->second.positionM;
		const std::optional<std::pair<double, double>> extent = areaFor(area, train, point);
		if (!extent)
			continue;
		CallingTrain entry;
		entry.train = trainIndex;
		entry.events = events->second;
		for (const PreparedOccupation& occupation : preparedOccupations[trainIndex]) {
			if (!inArea(occupation.lowM, occupation.highM, *extent))
				continue;
			entry.entry = std::min(entry.entry, occupation.times.startOccTime);
			if (occupation.lowM < point - kPositionToleranceM)
				entry.before.push_back(occupation.times);
			if (occupation.highM > point + kPositionToleranceM)
				entry.after.push_back(occupation.times);
		}
		if (std::isfinite(entry.entry))
			calling.push_back(std::move(entry));
	}
	std::stable_sort(calling.begin(), calling.end(),
		[](const CallingTrain& a, const CallingTrain& b) { return a.entry < b.entry; });
	return calling;
}

/// Adds the headways of each ordered pair of trains at a station: after the station, then before it.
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
				const int firstEvent = eventOf(first);
				const int secondEvent = eventOf(second);
				if (firstEvent == 0 || secondEvent == 0)
					continue;
				const BlockingTimePairHeadway headway = blockingTimePairHeadway(afterStation ? first.after : first.before,
					afterStation ? second.after : second.before, model.events[firstEvent - 1].time,
					model.events[secondEvent - 1].time);
				if (headway.hasSharedConstraint)
					model.processes.push_back({firstEvent, secondEvent, MacroscopicProcessType::Infra, headway.minimumHeadway,
						std::nullopt, headway.criticalOccupation.value_or(-1.0)});
			}
		}
	}
}

/// Gives a headway of 0 or less, and the headway between the same events the other way round, a maximum: the headway
/// minus the occupation time of its critical block.
void addMaximumDurations(MacroscopicModel& model, std::size_t firstInfra) {
	std::map<std::pair<int, int>, std::size_t> byEvents;
	for (std::size_t index = firstInfra; index < model.processes.size(); ++index)
		byEvents.emplace(std::make_pair(model.processes[index].fromEvent, model.processes[index].toEvent), index);
	const auto setMaximum = [](MacroscopicProcess& process) { process.maximum = process.minimum - process.criticalOccupation; };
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
	MacroscopicModel model;
	const std::vector<std::map<std::string, StationEvents>> stationEvents = addEvents(trains, model);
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
	const std::size_t firstInfra = model.processes.size();
	for (const MacroscopicStationArea& area : areas)
		addStationHeadways(callingTrains(area, trains, preparedOccupations, stationEvents), trains, model);
	addMaximumDurations(model, firstInfra);
	return model;
}
