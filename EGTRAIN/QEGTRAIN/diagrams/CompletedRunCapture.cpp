#include "diagrams/CompletedRunData.h"

#include "diagrams/SimulationHeaders.h"
#include "simulation/DispatchMeasures.h"
#include "simulation/PassengerMonitor.h"
#include "simulation/SimulationRun.h"
#include "scene/SceneModel.h"
#include "scene/SectionInventory.h"
#include "scene/SignallingLevel.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>
#include <utility>

RouteDiagramPath routeDiagramPath(const Route& route, const SceneModel* scene) {
	RouteDiagramPath path;
	path.id = route.ID;
	std::map<std::string, std::pair<std::string, std::string>> stationNodes;
	if (scene)
		for (const auto& station : scene->stations)
			for (const auto& platform : station.platforms)
				for (const auto& id : platform.nodeIds)
					stationNodes[id] = {station.id, sceneStationLabel(station)};
	const auto add = [&](const Node& node) {
		if (!std::isfinite(node.X)) return;
		RouteDiagramNode point;
		point.nodeId = node.sceneNodeId;
		point.positionKm = node.X;
		const auto station = stationNodes.find(point.nodeId);
		if (station != stationNodes.end()) {
			point.stationId = station->second.first;
			point.stationName = station->second.second;
		}
		path.nodes.push_back(std::move(point));
	};
	for (int s = 0; s < route.N_Block_Sections; ++s) {
		const Section& section = route.sequence_of_block_sections[s];
		add(section.start_node);
		for (int a = 0; a < section.total_arcs; ++a)
			add(section.arcs_in_signalling_block_section[a].endNode);
		add(section.end_node);
	}
	return path;
}

std::vector<BlockSectionInput> blockSectionInputsForRoute(const Route& route) {
	std::vector<BlockSectionInput> inputs;
	const std::size_t count = std::min(static_cast<std::size_t>(std::max(route.N_Block_Sections, 0)),
		route.sequence_of_block_sections.size());
	inputs.reserve(count);
	for (std::size_t i = 0; i < count; ++i) {
		const Section& section = route.sequence_of_block_sections[i];
		inputs.push_back({section.ID, section.start_node.X, section.end_node.X, section.GeoXBegNode / 1000.0,
			section.GeoXEndNode / 1000.0, section.withSwitchDiv});
	}
	return inputs;
}

namespace {

BlockingTimeDiagramInput blockingTimeInputFrom(const BlockingTimes& source) {
	BlockingTimeDiagramInput block;
	block.blockId = source.BlockID;
	block.startOccTime = source.StartOccTime;
	block.endOccTime = source.EndOccTime;
	block.posStart = source.PosStart;
	block.posEnd = source.PosEnd;
	block.switchName = source.SwitchName;
	block.stationName = source.stationName;
	block.isComplete = source.IsComplete;
	block.startApproachTime = source.StartApproachTime;
	block.startRunTime = source.StartRunTime;
	block.endRunTime = source.EndRunTime;
	block.endClearTime = source.EndClearTime;
	block.setupTime = source.setupTime;
	block.sightReactionTime = source.sightReacTime;
	block.releaseTime = source.ReleaseTime;
	block.runTimeMargin = source.RunTimeMargin;
	return block;
}

std::vector<const Train*> runResultTrainPointers(const SimulationRun& run) {
	std::vector<const Train*> trains;
	trains.reserve(static_cast<std::size_t>(std::max(0, run.numTrains)));
	for (int i = 0; i < run.numTrains; ++i)
		trains.push_back(&run.trains[static_cast<std::size_t>(i)]);
	return trains;
}

std::vector<BlockingTimeDiagramInput> convertBlockTimes(const Train& train) {
	std::vector<BlockingTimeDiagramInput> blocks;
	blocks.reserve(static_cast<std::size_t>(std::max(0, train.N_BlockSections)));
	for (int j = 0; j < train.N_BlockSections; ++j)
		blocks.push_back(blockingTimeInputFrom(train.BlockTime[j]));
	return blocks;
}

// Each distinct block name of a trajectory is stored once.
class BlockNameTable {
public:
	explicit BlockNameTable(std::vector<std::string>& names) : m_names(names) {}

	std::uint32_t indexOf(const std::string& name) {
		const auto found = m_indices.find(name);
		if (found != m_indices.end())
			return found->second;
		const auto index = static_cast<std::uint32_t>(m_names.size());
		m_names.push_back(name);
		m_indices.emplace(name, index);
		return index;
	}

private:
	std::vector<std::string>& m_names;
	std::unordered_map<std::string, std::uint32_t> m_indices;
};

std::vector<double> sliceSeries(const std::vector<double>& series, int first, int last) {
	if (first >= static_cast<int>(series.size()))
		return {};
	const auto end = std::min(series.size(), static_cast<std::size_t>(last) + 1);
	return std::vector<double>(series.begin() + first, series.begin() + static_cast<std::ptrdiff_t>(end));
}

// The samples from the first to the last valid position of the train. Nothing outside the valid runs is read.
CompletedTrajectory captureTrajectory(const Train& train, BlockNameTable& blocks) {
	CompletedTrajectory trajectory;
	if (train.earliestActiveTrajectoryIndex < 0)
		return trajectory;
	trajectory.segments = validTrajectorySegments(train.instant_spatial_position,
		train.earliestActiveTrajectoryIndex, train.End_Time);
	if (trajectory.segments.empty())
		return trajectory;
	const int first = trajectory.segments.front().first;
	const int last = trajectory.segments.back().last;
	trajectory.firstSample = first;
	trajectory.position = sliceSeries(train.instant_spatial_position, first, last);
	trajectory.speed = sliceSeries(train.instant_train_speed, first, last);
	trajectory.power = sliceSeries(train.instant_train_power_consumption, first, last);
	trajectory.energy = sliceSeries(train.instant_train_energy_consumption, first, last);
	trajectory.effort = sliceSeries(train.instant_train_tractive_effort, first, last);
	const int samples = static_cast<int>(train.instant_block_section_occupied.size());
	for (int sample = first; sample <= last && sample < samples; ++sample)
		trajectory.block.push_back(blocks.indexOf(train.blockSectionIdAt(sample)));
	return trajectory;
}

// The ids of the sections of a route that hold a station node, found as Train::stationIsOnRoute finds them.
std::vector<std::string> sectionsWithStation(const Route& route, const std::string& stationName) {
	std::vector<std::string> ids;
	if (stationName.empty() || isNoneId(stationName))
		return ids;
	const auto matches = [&stationName](const Node& node) {
		return node.station && node.stationName == stationName;
	};
	const std::size_t count = std::min(static_cast<std::size_t>(std::max(route.N_Block_Sections, 0)),
		route.sequence_of_block_sections.size());
	for (std::size_t h = 0; h < count; ++h) {
		const Section& section = route.sequence_of_block_sections[h];
		bool found = matches(section.start_node) || matches(section.end_node);
		for (int arcIndex = 0; !found && arcIndex < section.total_arcs; ++arcIndex)
			found = matches(section.arcs_in_signalling_block_section[arcIndex].endNode);
		if (found && std::find(ids.begin(), ids.end(), section.ID) == ids.end())
			ids.push_back(section.ID);
	}
	return ids;
}

// Trains that run on one route share the search for a station.
class StationSections {
public:
	explicit StationSections(const std::vector<Route>& routes) : m_routes(routes) {}

	bool hasRoute(int routeIndex) const { return routeIndex >= 0 && routeIndex < static_cast<int>(m_routes.size()); }

	const std::vector<std::string>& of(int routeIndex, const std::string& stationName) {
		auto found = m_cache.find({routeIndex, stationName});
		if (found == m_cache.end())
			found = m_cache.emplace(std::make_pair(routeIndex, stationName),
							   sectionsWithStation(m_routes[static_cast<std::size_t>(routeIndex)], stationName))
						.first;
		return found->second;
	}

private:
	const std::vector<Route>& m_routes;
	std::map<std::pair<int, std::string>, std::vector<std::string>> m_cache;
};

std::vector<CompletedStop> captureStops(const Train& train, int trainIndex, const StopCallLog& stopCalls, StationSections& sections) {
	std::vector<CompletedStop> stops;
	const int count = std::min({train.numStations, static_cast<int>(Train::kMaxTimetableStations),
		static_cast<int>(train.Stations.size())});
	const bool onKnownRoute = sections.hasRoute(train.indexOfRoute);
	for (int index = 0; index < count; ++index) {
		const Node& node = train.Stations[static_cast<std::size_t>(index)];
		CompletedStop stop;
		stop.station = train.stationNameForArrivalStats(index);
		stop.nodeId = node.sceneNodeId;
		stop.routeX = node.X;
		stop.routePositionMeters = train.stationRoutePositionMeters(index);
		stop.scheduledArrival = train.ScheduledArrivals[index];
		stop.scheduledDeparture = train.ScheduledDepartures[index];
		stop.stopped = node.StepStopped > 0;
		stop.standStartSeconds = train.StationStandStarts[index];
		if (const StopCallCounts* counts = stopCalls.find(trainIndex, index)) {
			stop.hasStopCall = true;
			stop.boarded = counts->boarded;
			stop.alighted = counts->alighted;
			stop.leftBehind = counts->leftBehind;
			stop.loadAfter = counts->loadAfter;
		}
		if (onKnownRoute)
			stop.routeBlockIds = sections.of(train.indexOfRoute, node.stationName);
		stops.push_back(std::move(stop));
	}
	return stops;
}

CompletedTrain captureTrain(const Train& source, int trainIndex, const StopCallLog& stopCalls, BlockNameTable& blocks,
	StationSections& sections) {
	CompletedTrain train;
	train.trainId = source.trainDescription;
	train.operatingCode = source.operatingCode;
	train.serviceId = source.serviceId;
	train.serviceOccurrence = source.serviceOccurrence;
	train.routeIndex = source.indexOfRoute;
	train.routeId = source.TrainRouteID;
	train.scheduledDepartureTime = source.scheduled_departure_time;
	train.runStartTime = source.RunStartTime;
	train.passengerCapacity = source.MAX_OnBoard_Passengers;
	train.blockTimes = convertBlockTimes(source);
	train.stops = captureStops(source, trainIndex, stopCalls, sections);
	train.trajectory = captureTrajectory(source, blocks);
	return train;
}

// Notes each call of the timetable whose dwell the minimum dwell of its station made longer. The stops of a train are the stops
// of its service in their order; a row whose station differs from that stop is left as it is.
void noteStationMinimumDwells(const SceneModel& scene, std::vector<TimetableResultRow>& rows) {
	if (std::none_of(scene.stations.begin(), scene.stations.end(), [](const SceneStation& station) { return station.hasMinimumDwell; }))
		return;
	for (TimetableResultRow& row : rows) {
		const auto service = std::find_if(scene.services.begin(), scene.services.end(),
			[&row](const SceneService& candidate) { return candidate.id == row.serviceId; });
		if (service == scene.services.end() || row.journeyIndex < 1 || row.journeyIndex > static_cast<int>(service->stops.size()))
			continue;
		const SceneStop& stop = service->stops[static_cast<std::size_t>(row.journeyIndex - 1)];
		const auto station = std::find_if(scene.stations.begin(), scene.stations.end(),
			[&stop](const SceneStation& candidate) { return candidate.id == stop.stationId; });
		if (station != scene.stations.end() && sceneStationLabel(*station) == row.stationId
			&& sceneStationMinimumDwellSeconds(*station, service->id) > stop.dwellSeconds)
			row.dwellNote = sceneStationMinimumDwellText(*station);
	}
}

// The timetable switches of the run with the trains that each changed: the services of its variant trains, its suspended trains, and
// the old-plan trains that a measure of the switch from a station ended (applyTimetableSwitches).
std::vector<TimetableSwitchResult> timetableSwitchResults(const SimulationRun& run) {
	std::vector<TimetableSwitchResult> results;
	for (const RunTimetableSwitch& timetableSwitch : run.timetableSwitches) {
		TimetableSwitchResult result;
		result.id = timetableSwitch.id;
		result.timetable = timetableSwitch.timetable;
		result.startSeconds = timetableSwitch.startSeconds;
		result.endSeconds = timetableSwitch.endSeconds;
		for (const int index : timetableSwitch.variantTrains) {
			const std::string& service = run.trains[static_cast<std::size_t>(index)].serviceId;
			if (std::find(result.variantServiceIds.begin(), result.variantServiceIds.end(), service) == result.variantServiceIds.end())
				result.variantServiceIds.push_back(service);
		}
		for (const int index : timetableSwitch.suspendedTrains)
			result.suspendedTrainIds.push_back(run.trains[static_cast<std::size_t>(index)].trainDescription);
		for (const AppliedMeasure& applied : run.appliedMeasures) {
			if (applied.measure.source != MeasureSource::TimetableSwitch || applied.measure.id != timetableSwitch.id
				|| applied.measure.fromStation.empty())
				continue;
			for (const MeasureEffect& effect : applied.effects)
				if (measureChangedTrain(effect))
					result.cutShortTrainIds.push_back(effect.trainDescription);
		}
		results.push_back(std::move(result));
	}
	return results;
}

} // namespace

CompletedRunData captureCompletedRun(const SimulationRun& run, const SceneModel* scene, long long startOffsetSeconds,
	const RunProvenance& provenance) {
	CompletedRunData data;
	data.settings.timestepSeconds = timestep;
	data.settings.horizonSteps = run.settings.times;
	data.settings.startOffsetSeconds = startOffsetSeconds;
	data.settings.caseName = provenance.caseName;
	data.settings.passengerOnboardCrowdingThreshold = run.settings.passengerOnboardCrowdingThreshold;
	data.settings.transferConnections = !run.transferConnections.empty();
	data.settings.hasPassengers = !run.passengers.empty();
	data.settings.dwellControl = run.settings.dwellControl;
	data.settings.movingBlock = std::any_of(run.infra.sections.begin(), run.infra.sections.end(),
		[](const Section& section) { return isMovingBlockLevel(section.SignallingLevel); });
	if (data.settings.hasPassengers) {
		data.passengerSummary = summarisePassengerRun(run);
		data.originDestinations = summariseOriginDestinations(run.passengers);
		// Only the analysis of a timetable switch reads the journeys.
		if (!run.timetableSwitches.empty())
			data.passengerJourneys = passengerJourneyRecords(run.passengers, startOffsetSeconds);
		if (run.passengerHistory.enabled()) {
			data.passengerHistory.history = run.passengerHistory;
			CompletedPassengerHistory& kept = data.passengerHistory;
			kept.passengerIds.reserve(run.passengers.size());
			kept.passengerNames = run.passengerNames;
			kept.firstJourney.reserve(run.passengers.size() + 1);
			// Each station and activity is kept once, and a journey refers to them by index.
			std::unordered_map<std::string, std::int32_t> nameIndex;
			const auto indexOf = [&kept, &nameIndex](const std::string& name) -> std::int32_t {
				if (name.empty() || isNoneId(name))
					return -1;
				const auto added = nameIndex.try_emplace(name, static_cast<std::int32_t>(kept.names.size()));
				if (added.second)
					kept.names.push_back(name);
				return added.first->second;
			};
			for (const Passenger& passenger : run.passengers) {
				kept.passengerIds.push_back(passenger.ID);
				kept.firstJourney.push_back(static_cast<std::uint32_t>(kept.journeys.size()));
				for (const Journey& journey : passenger.Journeys)
					kept.journeys.push_back({indexOf(journey.Dep_Station_ID), indexOf(journey.Arr_Station_ID), indexOf(passengerActivityWords(journey.Activity))});
			}
			kept.firstJourney.push_back(static_cast<std::uint32_t>(kept.journeys.size()));
			for (int n = 0; n < run.numTrains; ++n)
				data.passengerHistory.trainNames.push_back(run.trains[static_cast<std::size_t>(n)].trainDescription);
			data.passengerHistory.index();
		}
	}
	data.provenance = provenance;
	if (scene)
		data.sectionLabels = sceneSectionLabels(buildSceneSectionInventory(*scene));

	const std::vector<const Train*> trains = runResultTrainPointers(run);
	data.results = buildRunResults(trains, timestep, run.lockups);
	data.timetable = buildTimetableResults(trains);
	if (scene)
		noteStationMinimumDwells(*scene, data.timetable);
	for (const AppliedMeasure& applied : run.appliedMeasures) {
		data.measureLines.push_back(appliedMeasureText(applied, startOffsetSeconds));
		data.measuresChangedATrain = data.measuresChangedATrain
			|| std::any_of(applied.effects.begin(), applied.effects.end(), measureChangedTrain);
	}
	data.timetableSwitches = timetableSwitchResults(run);
	const ConnectionHoldCount holds = countConnectionHolds(run.appliedMeasures);
	data.connectionsHeld = holds.held;
	data.connectionHoldPassengers = holds.passengers;
	if (scene) {
		std::vector<SceneMeasure> byHand = byHandSceneMeasures(*scene, run.appliedMeasures);
		if (!byHand.empty())
			data.byHandMeasures = std::make_shared<const std::vector<SceneMeasure>>(std::move(byHand));
	}

	BlockNameTable blocks(data.blockNames);
	StationSections sections(run.infra.routes);
	data.trains.reserve(trains.size());
	for (std::size_t trainIndex = 0; trainIndex < trains.size(); ++trainIndex) {
		data.trains.push_back(captureTrain(*trains[trainIndex], static_cast<int>(trainIndex), run.stopCalls, blocks, sections));
		data.trains.back().separations = trainSeparations(run, *trains[trainIndex]);
	}

	data.routes.reserve(run.infra.routes.size());
	for (const Route& route : run.infra.routes) {
		CompletedRoute captured;
		captured.id = route.ID;
		captured.corridor = route.corridor;
		captured.reversedDirection = route.reversed_direction;
		captured.blocks = blockSectionInputsForRoute(route);
		captured.path = routeDiagramPath(route, scene);
		data.routes.push_back(std::move(captured));
	}
	return data;
}
