#include "simulation/MacroscopicModelFiles.h"

#include "simulation/RunOutputFile.h"
#include "simulation/SimulationRun.h"
#include "util/CsvWriter.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <ios>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <utility>
#include <vector>

namespace {

/// Kilometre tolerance when matching node coordinates on a track.
constexpr double kTrackNodeToleranceKm = 1e-6;
/// Metre tolerance when checking whether a connected switch node lies inside a section.
constexpr double kSectionInteriorToleranceM = 1e-3;

/// Expands `range` to include `value`.
void includePosition(std::optional<std::pair<double, double>>& range, double value) {
	if (!std::isfinite(value))
		return;
	range = range ? std::make_pair(std::min(range->first, value), std::max(range->second, value))
				  : std::make_pair(value, value);
}

/// Converts a route position in kilometres inside `section` to its scene position in metres.
double sectionScenePositionM(const Section& section, double routeKm) {
	const double spanKm = section.end_node.X - section.start_node.X;
	if (std::abs(spanKm) <= 1e-12)
		return section.GeoXBegNode;
	const double fraction = (routeKm - section.start_node.X) / spanKm;
	return section.GeoXBegNode + fraction * (section.GeoXEndNode - section.GeoXBegNode);
}

/// Appends `stationName` to `stations` when it is non-empty and not already present.
void addUniqueStation(std::vector<std::string>& stations, const std::string& stationName) {
	if (stationName.empty())
		return;
	if (std::find(stations.begin(), stations.end(), stationName) == stations.end())
		stations.push_back(stationName);
}

/// Extracts the scene span, switch extent and station names of a route section.
MacroscopicSection macroscopicSection(const Section& section) {
	MacroscopicSection result;
	result.geoStartM = section.GeoXBegNode;
	result.geoEndM = section.GeoXEndNode;
	const double minRouteX = std::min(section.start_node.X, section.end_node.X);
	const double maxRouteX = std::max(section.start_node.X, section.end_node.X);
	const double minGeoM = std::min(section.GeoXBegNode, section.GeoXEndNode);
	const double maxGeoM = std::max(section.GeoXBegNode, section.GeoXEndNode);

	if (section.withSwitchDiv) {
		const bool startInSection = section.XStartSwitch >= minRouteX - kTrackNodeToleranceKm
			&& section.XStartSwitch <= maxRouteX + kTrackNodeToleranceKm;
		const bool endInSection = section.XEndSwitch >= minRouteX - kTrackNodeToleranceKm
			&& section.XEndSwitch <= maxRouteX + kTrackNodeToleranceKm;
		if (std::abs(maxRouteX - minRouteX) > 1e-12 && startInSection && endInSection) {
			includePosition(result.switchExtentM, sectionScenePositionM(section, section.XStartSwitch));
			includePosition(result.switchExtentM, sectionScenePositionM(section, section.XEndSwitch));
		} else {
			includePosition(result.switchExtentM, minGeoM);
			includePosition(result.switchExtentM, maxGeoM);
		}
	}

	const auto inspectNode = [&](const Node& node) {
		addUniqueStation(result.stations, node.stationName);
		if (node.numConnections <= 0)
			return;
		const std::size_t connectionCount = std::min(static_cast<std::size_t>(node.numConnections),
			RuntimeLimits::kNativeMaxNodeConnections);
		const bool interior = node.X > minRouteX + kTrackNodeToleranceKm && node.X < maxRouteX - kTrackNodeToleranceKm;
		const double nodePosM = sectionScenePositionM(section, node.X);
		if (interior) {
			includePosition(result.switchExtentM, nodePosM);
			for (std::size_t c = 0; c < connectionCount; ++c)
				includePosition(result.switchExtentM, node.connectXNode[c] * 1000.0);
			return;
		}
		for (std::size_t c = 0; c < connectionCount; ++c) {
			const double connectedPosM = node.connectXNode[c] * 1000.0;
			if (section.withSwitchDiv
				|| (connectedPosM > minGeoM + kSectionInteriorToleranceM && connectedPosM < maxGeoM - kSectionInteriorToleranceM)) {
				includePosition(result.switchExtentM, nodePosM);
				includePosition(result.switchExtentM, connectedPosM);
			}
		}
	};

	inspectNode(section.start_node);
	inspectNode(section.end_node);
	const std::size_t arcCount = section.total_arcs > 0
		? std::min(static_cast<std::size_t>(section.total_arcs), section.arcs_in_signalling_block_section.size())
		: section.arcs_in_signalling_block_section.size();
	for (std::size_t arcIndex = 0; arcIndex < arcCount; ++arcIndex) {
		const Arc& arc = section.arcs_in_signalling_block_section[arcIndex];
		inspectNode(arc.startNode);
		inspectNode(arc.endNode);
	}
	return result;
}

/// Returns `planned` when finite and non-negative, otherwise empty.
std::optional<double> optionalPlanned(double planned) {
	if (std::isfinite(planned) && planned >= 0.0)
		return planned;
	return std::nullopt;
}

/// The timetable points, blocking times and route sections of a train of a finished run.
MacroscopicTrain macroscopicTrain(const SimulationRun& run, const Train& source) {
	const Route& route = run.infra.routes[static_cast<std::size_t>(source.indexOfRoute)];
	MacroscopicTrain train;
	train.description = source.trainDescription;
	train.number = static_cast<int>(source.ID);
	train.reversed = route.reversed_direction;

	std::unordered_map<const TrainEvent*, int> stopOfPoint;
	const int stopLimit = std::min(source.numStations, static_cast<int>(Train::kMaxTimetableStations));
	if (stopLimit > 0)
		stopOfPoint.reserve(static_cast<std::size_t>(stopLimit));
	for (int stop = 0; stop < stopLimit; ++stop) {
		if (stop >= static_cast<int>(source.Stations.size()) && isNoneId(source.StationArrivalNames[stop]))
			continue;
		if (const TrainEvent* point = source.timetablePointOfStop(stop))
			stopOfPoint.emplace(point, stop);
	}
	for (const TrainEvent& point : source.TimetablePoints) {
		MacroscopicTimetablePoint macroPoint;
		macroPoint.station = point.SuccessorID;
		macroPoint.arrival = point.Time;
		macroPoint.departure = point.Time2;
		macroPoint.positionM = point.Position;
		const auto stopIt = stopOfPoint.find(&point);
		if (stopIt != stopOfPoint.end()) {
			macroPoint.plannedArrival = optionalPlanned(source.ScheduledArrivals[stopIt->second]);
			macroPoint.plannedDeparture = optionalPlanned(source.ScheduledDepartures[stopIt->second]);
		}
		train.points.push_back(std::move(macroPoint));
	}

	for (int index = 0; index < source.N_BlockSections; ++index) {
		const BlockingTimes& blockingTime = source.BlockTime[index];
		MacroscopicOccupation occupation;
		occupation.times.blockId = blockingTime.BlockID;
		occupation.times.startOccTime = blockingTime.StartOccTime;
		occupation.times.endOccTime = blockingTime.EndOccTime;
		occupation.times.posStart = blockingTime.PosStart;
		occupation.times.posEnd = blockingTime.PosEnd;
		occupation.times.isComplete = blockingTime.IsComplete;
		occupation.geoStartM = blockingTime.GeoPosStart;
		occupation.geoEndM = blockingTime.GeoPosEnd;
		train.occupations.push_back(std::move(occupation));
	}

	const std::size_t sectionCount = route.N_Block_Sections > 0
		? std::min(static_cast<std::size_t>(route.N_Block_Sections), route.sequence_of_block_sections.size())
		: route.sequence_of_block_sections.size();
	train.routeSections.reserve(sectionCount);
	for (std::size_t index = 0; index < sectionCount; ++index)
		train.routeSections.push_back(macroscopicSection(route.sequence_of_block_sections[index]));
	return train;
}

/// Station node coordinate on one track, used to stop switch walks at other stations.
struct TrackStationNode {
	double xKm = 0.0;	 ///< Position along the track in kilometres
	std::string station; ///< Name of the station at this node
};

/// True when `xKm` on `track` sits on a node of a station other than `station`.
bool isOtherStationNode(const std::vector<std::vector<TrackStationNode>>& trackNodes, std::size_t track, double xKm,
	const std::string& station) {
	if (track >= trackNodes.size())
		return false;
	for (const TrackStationNode& node : trackNodes[track]) {
		if (node.station != station && std::abs(node.xKm - xKm) <= kTrackNodeToleranceKm)
			return true;
	}
	return false;
}

/// True when `connection` shares an endpoint node with any endpoint in `endpoints`.
bool sharesSwitchEndpoint(const Connections& connection, const std::vector<std::pair<int, double>>& endpoints) {
	for (const auto& endpoint : endpoints) {
		if ((connection.idFirstTrackLine == endpoint.first
				&& std::abs(connection.xFirstNode - endpoint.second) <= kTrackNodeToleranceKm)
			|| (connection.idSecondTrackLine == endpoint.first
				&& std::abs(connection.xSecondNode - endpoint.second) <= kTrackNodeToleranceKm))
			return true;
	}
	return false;
}

/// Writes one CSV record to `file` with RFC 4180 quoting, ended by a line feed as in the research format.
void writeCsvRow(std::ofstream& file, const std::vector<std::string>& row) {
	file << csv::makeRow(row) << '\n';
}

/// A time as a whole number of seconds.
std::string wholeSeconds(double time) {
	return std::to_string(static_cast<long long>(time));
}

/// 1 for a train that runs its route reversed, otherwise 0.
std::string direction(const MacroscopicTrain& train) {
	return train.reversed ? "1" : "0";
}

/// The maximum duration of a process, or an empty field when it has none.
std::string maximumText(const MacroscopicProcess& process) {
	return process.maximum ? csv::formatDouble(*process.maximum) : csv::kMissingValue;
}

/// The scheduled duration of a process, or an empty field when a planned time is missing.
std::string scheduledText(const MacroscopicProcess& process) {
	return process.scheduled ? csv::formatDouble(*process.scheduled) : csv::kMissingValue;
}

} // namespace

std::vector<MacroscopicStationArea> macroscopicStationAreas(const RunInfrastructure& infrastructure) {
	const std::size_t trackCount = infrastructure.numTrackLines > 0
		? std::min(static_cast<std::size_t>(infrastructure.numTrackLines), infrastructure.blockSets.size())
		: infrastructure.blockSets.size();
	const std::size_t connectionCount = infrastructure.numConnections > 0
		? std::min(static_cast<std::size_t>(infrastructure.numConnections), infrastructure.connections.size())
		: infrastructure.connections.size();
	const std::size_t stationCount = infrastructure.numStations > 0
		? std::min(static_cast<std::size_t>(infrastructure.numStations), infrastructure.stations.size())
		: infrastructure.stations.size();

	std::vector<std::set<std::string>> trackStations(trackCount);
	std::vector<std::vector<TrackStationNode>> trackStationNodes(trackCount);
	for (std::size_t trackIndex = 0; trackIndex < trackCount; ++trackIndex) {
		const BlockSet& track = infrastructure.blockSets[trackIndex];
		const std::size_t nodeCount = track.numNodes > 0
			? std::min(static_cast<std::size_t>(track.numNodes), track.N.size())
			: track.N.size();
		for (std::size_t nodeIndex = 0; nodeIndex < nodeCount; ++nodeIndex) {
			const Node& node = track.N[nodeIndex];
			if (node.stationName.empty())
				continue;
			trackStations[trackIndex].insert(node.stationName);
			trackStationNodes[trackIndex].push_back({node.X, node.stationName});
		}
	}

	std::unordered_map<std::string, std::vector<std::size_t>> exclusiveTracksByStation;
	for (std::size_t trackIndex = 0; trackIndex < trackCount; ++trackIndex) {
		if (trackStations[trackIndex].size() == 1)
			exclusiveTracksByStation[*trackStations[trackIndex].begin()].push_back(trackIndex);
	}

	std::vector<MacroscopicStationArea> areas;
	areas.reserve(stationCount);
	for (std::size_t stationIndex = 0; stationIndex < stationCount; ++stationIndex) {
		const Stations& station = infrastructure.stations[stationIndex];
		MacroscopicStationArea area;
		area.station = station.stationName;
		if (station.hasArea) {
			area.extentM = std::make_pair(station.areaStartKm * 1000.0, station.areaEndKm * 1000.0);
			areas.push_back(std::move(area));
			continue;
		}
		const auto exclusiveIt = exclusiveTracksByStation.find(station.stationName);
		if (exclusiveIt == exclusiveTracksByStation.end()) {
			areas.push_back(std::move(area));
			continue;
		}

		std::vector<char> isExclusive(trackCount, 0);
		for (const std::size_t trackIndex : exclusiveIt->second)
			isExclusive[trackIndex] = 1;

		const auto validTrack = [trackCount](int trackId) {
			return trackId >= 0 && static_cast<std::size_t>(trackId) < trackCount;
		};
		const auto belongsToOtherStationOnly = [&](int trackId) {
			if (!validTrack(trackId))
				return false;
			const auto& names = trackStations[static_cast<std::size_t>(trackId)];
			return !names.empty() && names.count(station.stationName) == 0;
		};
		const auto touchesOtherStationNode = [&](const Connections& connection) {
			return (validTrack(connection.idFirstTrackLine)
					   && isOtherStationNode(trackStationNodes, static_cast<std::size_t>(connection.idFirstTrackLine),
						   connection.xFirstNode, station.stationName))
				|| (validTrack(connection.idSecondTrackLine)
					&& isOtherStationNode(trackStationNodes, static_cast<std::size_t>(connection.idSecondTrackLine),
						connection.xSecondNode, station.stationName));
		};

		std::vector<char> included(connectionCount, 0);
		std::vector<std::pair<int, double>> activeEndpoints;
		const auto addConnection = [&](std::size_t c) {
			const Connections& connection = infrastructure.connections[c];
			included[c] = 1;
			activeEndpoints.emplace_back(connection.idFirstTrackLine, connection.xFirstNode);
			activeEndpoints.emplace_back(connection.idSecondTrackLine, connection.xSecondNode);
			includePosition(area.defaultExtentM, connection.xFirstNode * 1000.0);
			includePosition(area.defaultExtentM, connection.xSecondNode * 1000.0);
		};

		for (std::size_t c = 0; c < connectionCount; ++c) {
			const Connections& connection = infrastructure.connections[c];
			const bool firstExclusive = validTrack(connection.idFirstTrackLine)
				&& isExclusive[static_cast<std::size_t>(connection.idFirstTrackLine)] != 0;
			const bool secondExclusive = validTrack(connection.idSecondTrackLine)
				&& isExclusive[static_cast<std::size_t>(connection.idSecondTrackLine)] != 0;
			if (!firstExclusive && !secondExclusive)
				continue;
			if (belongsToOtherStationOnly(connection.idFirstTrackLine)
				|| belongsToOtherStationOnly(connection.idSecondTrackLine) || touchesOtherStationNode(connection))
				continue;
			addConnection(c);
		}

		bool expanded = !activeEndpoints.empty();
		while (expanded) {
			expanded = false;
			for (std::size_t c = 0; c < connectionCount; ++c) {
				if (included[c] != 0)
					continue;
				const Connections& connection = infrastructure.connections[c];
				if (!sharesSwitchEndpoint(connection, activeEndpoints))
					continue;
				if (belongsToOtherStationOnly(connection.idFirstTrackLine)
					|| belongsToOtherStationOnly(connection.idSecondTrackLine) || touchesOtherStationNode(connection))
					continue;
				addConnection(c);
				expanded = true;
			}
		}

		areas.push_back(std::move(area));
	}
	return areas;
}

namespace {

/// Writes the three files of the model while it is computed: the events with the first part, then the processes of each part.
class MacroscopicModelWriter {
public:
	MacroscopicModelWriter(const std::vector<MacroscopicTrain>& trains, const std::string& folder)
		: trains(trains), folder(folder), m_processesPath(folder + "/Processes.csv"),
		  m_overviewPath(folder + "/Processes_And_Connected_Events_Overview.csv"),
		  m_processes(openRunOutputFile(m_processesPath, std::ios::binary)), m_overview(openRunOutputFile(m_overviewPath, std::ios::binary)) {
		std::vector<std::string> row = {"from_event_id", "to_event_id", "mindur", "scheddur", "maxdur", "process_type"};
		writeCsvRow(m_processes, row);
		row = {"Process_ID", " Process_Type", " Event_1_Type", " Line1_ID", " Direction_Line1", " Station1_ID",
			" Time_Event1", " Event_2_Type", " Line2_ID", " Direction_Line2", " Station2_ID", " Time_Event2", " MinDur",
			" MaxDur", " SchedDur"};
		writeCsvRow(m_overview, row);
	}

	void writeEvents(const MacroscopicModel& model) {
		std::vector<std::string> row;
	{
		const std::string path = folder + "/Events.csv";
		std::ofstream file = openRunOutputFile(path, std::ios::binary);
		row = {"event_id", "line_id", "hourlyrunno", "direction", "segmentno", "station_abbr", "farstation_abbr",
			"event_type", "time", "track"};
		writeCsvRow(file, row);
		for (std::size_t index = 0; index < model.events.size(); ++index) {
			const MacroscopicEvent& event = model.events[index];
			const MacroscopicTrain& train = trains[event.train];
			row[0] = std::to_string(index + 1);
			row[1] = train.description;
			row[2] = std::to_string(train.number);
			row[3] = direction(train);
			row[4] = "1";
			row[5] = event.station;
			row[6] = event.farStation;
			row[7] = macroscopicEventTypeName(event.type);
			row[8] = wholeSeconds(event.time);
			row[9] = csv::kMissingValue;
			writeCsvRow(file, row);
		}
		closeRunOutputFile(file, path);
	}
	}

	void writeProcesses(const MacroscopicModel& model) {
		std::vector<std::string> row(6);
		for (const MacroscopicProcess& process : model.processes) {
			row[0] = std::to_string(process.fromEvent + 1);
			row[1] = std::to_string(process.toEvent + 1);
			row[2] = csv::formatDouble(process.minimum);
			row[3] = scheduledText(process);
			row[4] = maximumText(process);
			row[5] = macroscopicProcessTypeName(process.type);
			writeCsvRow(m_processes, row);
		}
		row.resize(15);
		for (std::size_t index = 0; index < model.processes.size(); ++index) {
			const MacroscopicProcess& process = model.processes[index];
			const MacroscopicEvent& from = model.events[process.fromEvent];
			const MacroscopicEvent& to = model.events[process.toEvent];
			const MacroscopicTrain& fromTrain = trains[from.train];
			const MacroscopicTrain& toTrain = trains[to.train];
			row[0] = std::to_string(++m_written);
			row[1] = macroscopicProcessTypeName(process.type);
			row[2] = macroscopicEventTypeName(from.type);
			row[3] = fromTrain.description;
			row[4] = direction(fromTrain);
			row[5] = from.station;
			row[6] = wholeSeconds(from.time);
			row[7] = macroscopicEventTypeName(to.type);
			row[8] = toTrain.description;
			row[9] = direction(toTrain);
			row[10] = to.station;
			row[11] = wholeSeconds(to.time);
			row[12] = csv::formatDouble(process.minimum);
			row[13] = maximumText(process);
			row[14] = scheduledText(process);
			writeCsvRow(m_overview, row);
		}
	}

	void close() {
		closeRunOutputFile(m_processes, m_processesPath);
		closeRunOutputFile(m_overview, m_overviewPath);
	}

private:
	const std::vector<MacroscopicTrain>& trains;
	const std::string& folder;
	std::string m_processesPath, m_overviewPath;
	std::ofstream m_processes, m_overview;
	std::size_t m_written = 0;
};

} // namespace

void writeMacroscopicModelFiles(const std::vector<MacroscopicTrain>& trains, const MacroscopicModel& model, const std::string& folder) {
	MacroscopicModelWriter writer(trains, folder);
	writer.writeEvents(model);
	writer.writeProcesses(model);
	writer.close();
}

void writeMacroscopicModel(const SimulationRun& run, const std::string& folder) {
	std::vector<MacroscopicTrain> trains;
	trains.reserve(static_cast<std::size_t>(run.numTrains));
	for (int index = 0; index < run.numTrains; ++index)
		trains.push_back(macroscopicTrain(run, run.trains[static_cast<std::size_t>(index)]));
	const std::vector<MacroscopicStationArea> areas = macroscopicStationAreas(run.infra);
	MacroscopicModelWriter writer(trains, folder);
	bool first = true;
	computeMacroscopicModel(trains, areas, [&](const MacroscopicModel& part) {
		if (std::exchange(first, false))
			writer.writeEvents(part);
		writer.writeProcesses(part);
	});
	writer.close();
}
