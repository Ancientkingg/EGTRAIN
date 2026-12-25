#include "simulation/RollingStock.h"
#include "scene/RollingStockConnections.h"
#include "scene/SceneModel.h"
#include "scene/SectionInventory.h"
#include "simulation/Passengers.h"
#include "simulation/SimulationRun.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <list>
#include <map>
#include <new>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

struct NativeStopPlan {
	std::size_t sourceStopIndex = 0;
	std::string stationId;
	std::string stationName;
	std::string platformId;
	Node node;
	double dwellSeconds = 0.0;
	bool dwellControlled = false; // Train::stationDwellControlled
	bool hasPlannedArrival = false;
	bool hasPlannedDeparture = false;
	double plannedArrival = -1.0;
	double plannedDeparture = -1.0;
};

struct NativeTrainPlan {
	/// True for a train that waits for a short turn to form it.
	bool standby = false;
	std::string routeId;
	std::string trainDescription;
	std::string type;
	std::string operatingCode;
	std::string serviceId;
	std::string compositionId; // SceneService::composition
	SceneTrainPhysical physical;
	int passengerCapacity = -1; // SceneCompositionRuntime::passengerCapacity
	double emergencyDecelerationMs2 = kDefaultEmergencyDecelerationMs2;
	double controlDelaySeconds = kDefaultSafetyMarginControlDelaySeconds;
	std::vector<std::array<double, 5>> tractionCurve;
	std::vector<NativeStopPlan> stops;
	int occurrence = 1;
	int routeIndex = -1;
	double servicePerformancePercent = 100.0;
	bool hasConfiguredMaximumSpeed = false;
	double configuredMaximumSpeedKmh = 0.0;
	double compositionMaximumSpeedMs = 0.0;
	double appliedMaximumSpeedMs = 0.0;
	double appliedMaximumSpeedKmh = 0.0;
	bool destinationTerminationRequested = false;
	double scheduledDeparture = 0.0;
	double entry = 0.0;				// when the train enters: scheduledDeparture, or earlier when it stands at its first stop
	bool startsAtFirstStop = false; // enters at its first stop, not at the start of the route
	double startBehindStopM = 0.0;	// signed offset before the first stop (Train::startAtStop; negative is beyond after reversal)
	double entranceDelay = 0.0;
	std::string entranceDelayStationId;
};

bool nativeFinite(double value) {
	return std::isfinite(value);
}

void addNativeDiagnostic(std::vector<SceneDiagnostic>& diagnostics, const std::string& code,
	const std::string& message, const std::string& file, const std::string& itemType,
	const std::string& itemId, const std::string& path = {}, const std::string& relatedId = {},
	const std::string& suggestedFix = {}, SceneSeverity severity = SceneSeverity::Error) {
	SceneDiagnostic diagnostic;
	diagnostic.severity = severity;
	diagnostic.code = code;
	diagnostic.message = message;
	diagnostic.file = file;
	diagnostic.itemType = itemType;
	diagnostic.itemId = itemId;
	diagnostic.path = path;
	diagnostic.relatedId = relatedId;
	diagnostic.suggestedFix = suggestedFix;
	diagnostics.push_back(std::move(diagnostic));
}

bool parseNativeBaseTime(const std::string& value, int& seconds) {
	const std::optional<int> parsed = sceneBaseTimeSeconds(value);
	if (!parsed)
		return false;
	seconds = *parsed;
	return true;
}

template <typename T>
std::unordered_map<std::string, const T*> nativeIndexById(const std::vector<T>& values,
	std::vector<SceneDiagnostic>& diagnostics, const std::string& file,
	const std::string& itemType) {
	std::unordered_map<std::string, const T*> result;
	for (const T& value : values) {
		if (value.id.empty()) {
			addNativeDiagnostic(diagnostics, "scene.native.ref.id", "Item has no ID",
				file, itemType, "");
			continue;
		}
		if (!result.emplace(value.id, &value).second)
			addNativeDiagnostic(diagnostics, "scene.native.ref.duplicate", "Duplicate ID",
				file, itemType, value.id);
	}
	return result;
}

const ScenePlatform* nativePlatformForStation(const SceneStation& station, const std::string& platformId) {
	for (const ScenePlatform& platform : station.platforms)
		if (platform.id == platformId)
			return &platform;
	return nullptr;
}

const SceneStop* nativeStopForStation(const SceneService& service, const std::string& stationId) {
	for (const SceneStop& stop : service.stops)
		if (stop.stationId == stationId)
			return &stop;
	return nullptr;
}

const NativeStopPlan* nativeStopAtSourceIndex(const NativeTrainPlan& train, std::size_t sourceStopIndex) {
	for (const NativeStopPlan& stop : train.stops)
		if (stop.sourceStopIndex == sourceStopIndex)
			return &stop;
	return nullptr;
}

int nativeRouteIndex(SimulationRun& run, const std::string& routeId) {
	for (std::size_t index = 0; index < run.infra.routes.size(); ++index)
		if (run.infra.routes[index].ID == routeId)
			return static_cast<int>(index);
	return -1;
}

const SceneStation* nativeStationForId(
	const std::unordered_map<std::string, const SceneStation*>& stations,
	const std::string& stationId) {
	const auto found = stations.find(stationId);
	return found == stations.end() ? nullptr : found->second;
}

bool nativeRuntimeNodeMatchesStation(const Node& node, const SceneStation& station,
	const std::string& stationName) {
	return (station.platforms.empty() ? node.station
									  : !node.stationPlatformId.empty() && !isNoneId(node.stationPlatformId))
		&& (node.stationName == stationName || node.stationName == station.id
			|| (node.station && node.stationName.empty()));
}

bool nativeRuntimeNodeForVisit(const Route& route, const SceneStopResolution& resolution,
	Node& result) {
	if (resolution.sectionIndex >= static_cast<std::size_t>(route.N_Block_Sections))
		return false;
	const Section& section = route.sequence_of_block_sections[resolution.sectionIndex];
	if (section.ID != resolution.sectionId)
		return false;
	const auto matches = [&resolution](const Node& node) {
		return !resolution.nodeId.empty() && node.sceneNodeId == resolution.nodeId;
	};
	if (matches(section.start_node)) {
		result = section.start_node;
		return true;
	}
	for (int arcIndex = 0; arcIndex < section.total_arcs; ++arcIndex) {
		if (!matches(section.arcs_in_signalling_block_section[arcIndex].endNode))
			continue;
		result = section.arcs_in_signalling_block_section[arcIndex].endNode;
		return true;
	}
	return false;
}

bool nativeRuntimePlatformExists(SimulationRun& run, const std::string& platformId, const std::string& stationId,
	const std::string& stationName) {
	for (const StationPlatform& platform : run.platforms)
		if (platform.ID == platformId
			&& (platform.StationID == stationId || platform.StationID == stationName))
			return true;
	return false;
}


int nativeResolveRuntimeSection(SimulationRun& run, const std::string& runtimeSectionId) {
	if (runtimeSectionId.empty())
		return -1;
	for (int index = 0; index < run.infra.numBlocks; ++index)
		if (run.infra.sections[index].ID == runtimeSectionId)
			return index;
	return -1;
}

void nativeCopyTrainPlan(SimulationRun& run, const NativeTrainPlan& plan, Train& train, int vectorSize) {
	train.run_ = &run;
	train.g = kSceneGravityMs2;
	train.ID = plan.occurrence;
	train.type = plan.type;
	train.operatingCode = plan.operatingCode;
	train.serviceId = plan.serviceId;
	train.standby = plan.standby;
	train.compositionId = plan.compositionId;
	train.serviceOccurrence = plan.occurrence;
	train.servicePerformancePercent = plan.servicePerformancePercent;
	train.hasConfiguredMaximumSpeed = plan.hasConfiguredMaximumSpeed;
	train.configuredMaximumSpeedKmh = plan.configuredMaximumSpeedKmh;
	train.compositionMaximumSpeedMs = plan.compositionMaximumSpeedMs;
	train.appliedMaximumSpeedMs = plan.appliedMaximumSpeedMs;
	train.appliedMaximumSpeedKmh = plan.appliedMaximumSpeedKmh;
	train.destinationTerminationRequested = plan.destinationTerminationRequested;
	train.destinationTerminated = false;
	train.directIncidentIds.clear();
	train.firstDirectIncidentTime = -1.0;
	train.firstDirectIncidentLocation = -1.0;
	train.peakOnBoardPassengers = 0;
	train.onBoardPassengerStepSum = 0;
	train.onBoardPassengerSteps = 0;
	train.TrainRouteID = plan.routeId;
	train.indexOfRoute = plan.routeIndex;
	train.trainDescription = plan.trainDescription;
	train.Start_Node_X = run.infra.routes[plan.routeIndex].x_of_start_node;
	train.mass_of_a_wagon = plan.physical.mass_of_a_wagon_kg;
	train.number_of_wagons = plan.physical.number_of_wagons;
	train.emptyTrain = {plan.physical.mass_of_traction_unit_kg, train.mass_of_a_wagon * train.number_of_wagons,
		sceneTrainMassFactor(plan.physical), plan.physical.max_deceleration_ms2};
	train.setPassengerMass(0);
	train.MAX_OnBoard_Passengers = plan.passengerCapacity >= 0 ? plan.passengerCapacity : trainPassengerCapacity(train.number_of_wagons);
	train.max_train_speed = plan.appliedMaximumSpeedMs;
	train.emergencyDeceleration = plan.emergencyDecelerationMs2;
	train.controlDelaySeconds = plan.controlDelaySeconds;
	train.frontal_wagon_area = plan.physical.frontal_area_m2;
	train.resistanceCoefficient = plan.physical.resistance_coefficient;
	train.Jerk = plan.physical.jerk_ms3;
	train.train_length = plan.physical.length_m;
	train.velocityIntervals = static_cast<int>(plan.tractionCurve.size());
	for (int index = 0; index < train.velocityIntervals; ++index) {
		train.Vlb[index] = plan.tractionCurve[index][0];
		train.Vub[index] = plan.tractionCurve[index][1];
		train.C0[index] = plan.tractionCurve[index][2];
		train.C1[index] = plan.tractionCurve[index][3];
		train.C2[index] = plan.tractionCurve[index][4];
	}
	train.scheduled_departure_time = plan.scheduledDeparture;
	train.departure_time = plan.entry;
	train.EntranceDelay = plan.entranceDelay;
	train.entranceDelayStationId = plan.entranceDelayStationId;
	train.TotalInputDelays = plan.entranceDelay;
	train.numStations = static_cast<int>(plan.stops.size());
	train.Stations.resize(plan.stops.size());
	for (int index = 0; index < train.numStations; ++index) {
		train.Stations[index] = plan.stops[index].node;
		train.Stations[index].stationName = plan.stops[index].stationName;
		train.Stations[index].stationPlatformId = plan.stops[index].platformId;
		train.stationPlatformNumber[index] = platformNumber(plan.stops[index].platformId);
		train.Stations[index].dwellTime = plan.stops[index].dwellSeconds;
		train.Stations[index].StopTime = plan.stops[index].dwellSeconds / timestep;
		train.stationDwellControlled[index] = plan.stops[index].dwellControlled;
		train.StationArrivalNames[index] = plan.stops[index].stationName;
		train.ScheduledArrivals[index] = plan.stops[index].plannedArrival;
		train.ScheduledDepartures[index] = plan.stops[index].plannedDeparture;
	}
	if (plan.startsAtFirstStop)
		train.startAtStop(0, plan.startBehindStopM);
	train.setTrainVectorSizesFromInput(vectorSize, initial_variables.exportDetailedTrajectories);
	train.cacheStationPositions();
}

template <typename T>
using NativeIndex = std::unordered_map<std::string, const T*>;

bool nativeOccurrenceSelected(const SceneRunSelection& selectedOccurrences, const std::string& serviceId, int occurrence) {
	return selectedOccurrences.empty()
		|| selectedOccurrences.count(SceneServiceOccurrence{serviceId, occurrence}) > 0;
}

// The simulated duration (s), once the time settings of the scene are checked. The duration of -h, when it is given, is
// checked as the value of -h and not as the duration of the scene.
double nativeSceneDuration(const SceneModel& scene, std::vector<SceneDiagnostic>& diagnostics) {
	const bool overridden = initial_variables.durationOverride;
	const double durationSeconds = overridden ? initial_variables.times : scene.settings.durationSeconds;
	const bool durationValid = nativeFinite(durationSeconds) && durationSeconds >= 1.0
		&& durationSeconds <= static_cast<double>(INT_MAX);
	if (!scene.settings.hasDuration || (!overridden && !durationValid))
		addNativeDiagnostic(diagnostics, "scene.native.time.duration", "Duration must be from 1 to " + std::to_string(INT_MAX) + " seconds",
			"scene.json", "scene", scene.name, "settings.duration_seconds");
	if (overridden && !durationValid)
		addNativeDiagnostic(diagnostics, "scene.native.time.duration",
			"The duration of -h must be from 1 to " + std::to_string(INT_MAX) + " seconds", "", "", "");
	if (scene.settings.hasBufferTime && (!nativeFinite(scene.settings.bufferTimeSeconds) || scene.settings.bufferTimeSeconds < 0.0))
		addNativeDiagnostic(diagnostics, "scene.native.settings.buffer", "Simulation buffer time cannot be negative",
			"scene.json", "scene", scene.name, "settings.buffer_time_seconds");
	if (scene.settings.hasRecoveryTime && (!nativeFinite(scene.settings.recoveryTimePercent) || scene.settings.recoveryTimePercent < 0.0))
		addNativeDiagnostic(diagnostics, "scene.native.settings.recovery", "Recovery time cannot be negative",
			"scene.json", "scene", scene.name, "settings.recovery_time_percent");
	return durationSeconds;
}

// The bytes that a train keeps for each step of the run: one element of each vector that
// Train::setTrainVectorSizesFromInput sizes to the steps of the run. BX is not one of them unless the run exports detailed
// trajectories (kDetailedTrajectoryBytesPerStep).
constexpr std::size_t kTrainBytesPerStep = sizeof(decltype(Train::instant_train_speed)::value_type)
	+ sizeof(decltype(Train::instant_spatial_position)::value_type)
	+ sizeof(decltype(Train::instant_train_power_consumption)::value_type)
	+ sizeof(decltype(Train::instant_train_tractive_effort)::value_type)
	+ sizeof(decltype(Train::instant_block_section_occupied)::value_type)
	+ sizeof(decltype(Train::instant_train_energy_consumption)::value_type);
// The bytes that a train keeps for each step of a run that exports detailed trajectories, on top of kTrainBytesPerStep: BX.
constexpr std::size_t kDetailedTrajectoryBytesPerStep = sizeof(decltype(Train::BX)::value_type);

// The most memory that the samples of the trains of one run, one for each step, may take. A run that would need more is
// refused before its trains are built.
constexpr std::uint64_t kMaxTrainSampleBytes = std::uint64_t{4} << 30; // 4 GiB

// "2 trains over 3600 s", or "over the 3600 s of -h" when the command line gave the duration.
std::string nativeRunSizeText(std::size_t trainCount, double durationSeconds) {
	std::ostringstream text;
	text << trainCount << (trainCount == 1 ? " train over " : " trains over ")
		 << (initial_variables.durationOverride ? "the " : "") << std::setprecision(12) << durationSeconds << " s"
		 << (initial_variables.durationOverride ? " of -h" : "");
	return text.str();
}

// Adds the memory error `message` with `code`, located at the duration of the scene unless the command line gave the
// duration.
void addNativeMemoryDiagnostic(std::vector<SceneDiagnostic>& diagnostics, const SceneModel& scene, const std::string& code,
	const std::string& message) {
	if (initial_variables.durationOverride)
		addNativeDiagnostic(diagnostics, code, message, "", "", "");
	else
		addNativeDiagnostic(diagnostics, code, message, "scene.json", "scene", scene.name, "settings.duration_seconds");
}

// Whether the samples of trainCount trains over `steps` steps fit in kMaxTrainSampleBytes, with BX when the run exports
// detailed trajectories. When they do not, it adds an error that gives the estimate.
bool nativeTrainSamplesFit(const SceneModel& scene, std::size_t trainCount, int steps, double durationSeconds,
	std::vector<SceneDiagnostic>& diagnostics) {
	const std::size_t bytesPerStep = kTrainBytesPerStep
		+ (initial_variables.exportDetailedTrajectories ? kDetailedTrajectoryBytesPerStep : 0);
	const std::uint64_t bytes = static_cast<std::uint64_t>(trainCount) * static_cast<std::uint64_t>(steps) * bytesPerStep;
	if (bytes <= kMaxTrainSampleBytes)
		return true;
	std::ostringstream message;
	message << "The run needs about " << std::fixed << std::setprecision(1)
			<< static_cast<double>(bytes) / static_cast<double>(std::uint64_t{1} << 30) << " GiB of memory for "
			<< nativeRunSizeText(trainCount, durationSeconds) << ", more than the limit of "
			<< (kMaxTrainSampleBytes >> 30) << " GiB. Shorten the duration or run fewer trains.";
	addNativeMemoryDiagnostic(diagnostics, scene, "scene.native.memory.limit", message.str());
	return false;
}

const SceneScenario* nativeSelectedScenario(const SceneModel& scene, const std::string& selectedScenarioId) {
	if (!selectedScenarioId.empty()) {
		for (const SceneScenario& scenario : scene.scenarios)
			if (scenario.id == selectedScenarioId)
				return &scenario;
		return nullptr;
	}
	if (!scene.defaultScenarioId.empty()) {
		for (const SceneScenario& scenario : scene.scenarios)
			if (scenario.id == scene.defaultScenarioId)
				return &scenario;
		return nullptr;
	}
	return scene.scenarios.empty() ? nullptr : &scene.scenarios.front();
}

// The index in run.infra.routes of every scene route that the runtime infrastructure has.
std::unordered_map<std::string, int> nativeRuntimeRoutes(SimulationRun& run, const NativeIndex<SceneRoute>& routes,
	std::vector<SceneDiagnostic>& diagnostics) {
	std::unordered_map<std::string, int> routeById;
	for (const auto& pair : routes) {
		const int runtimeIndex = nativeRouteIndex(run, pair.first);
		if (runtimeIndex < 0 || runtimeIndex >= static_cast<int>(run.infra.routes.size())
			|| run.infra.routes[runtimeIndex].N_Block_Sections <= 0)
			addNativeDiagnostic(diagnostics, "scene.native.ref.route", "Route was not built",
				"signalling.json", "route", pair.first, "routes[" + pair.first + "]");
		else
			routeById[pair.first] = runtimeIndex;
	}
	return routeById;
}

void nativeCheckSelection(const SceneRunSelection& selectedOccurrences, const NativeIndex<SceneService>& serviceById,
	const std::unordered_map<std::string, int>& repeatCounts, std::vector<SceneDiagnostic>& diagnostics) {
	for (const SceneServiceOccurrence& selection : selectedOccurrences) {
		const auto serviceIt = serviceById.find(selection.serviceId);
		const auto countIt = repeatCounts.find(selection.serviceId);
		if (serviceIt == serviceById.end() || countIt == repeatCounts.end()) {
			addNativeDiagnostic(diagnostics, "scene.native.selection.service",
				"Selected occurrence refers to an unknown service", "services.json", "selection",
				selection.serviceId, "selected_occurrences", selection.serviceId);
		} else if (selection.occurrence < 1 || selection.occurrence > countIt->second) {
			addNativeDiagnostic(diagnostics, "scene.native.selection.occurrence",
				"Selected occurrence is not in the run period", "services.json", "selection",
				selection.serviceId, "selected_occurrences", selection.serviceId + "-" + std::to_string(selection.occurrence));
		}
	}
}

void nativeCheckServiceFields(const SceneService& service, std::vector<SceneDiagnostic>& diagnostics) {
	if (!nativeFinite(service.performancePercent) || service.performancePercent < 1.0
		|| service.performancePercent > 100.0)
		addNativeDiagnostic(diagnostics, "scene.native.service.performance",
			"Performance must be from 1 to 100 percent",
			"services.json", "service", service.id, "services[" + service.id + "].performance_percent");
	if (service.hasMaximumSpeed
		&& (!nativeFinite(service.maximumSpeedKmh) || service.maximumSpeedKmh <= 0.0))
		addNativeDiagnostic(diagnostics, "scene.native.service.speed",
			"Maximum speed must be above 0",
			"services.json", "service", service.id, "services[" + service.id + "].maximum_speed_kmh");
	if (service.hasRepeatCount && (!service.hasRepeat || service.repeatCount <= 0))
		addNativeDiagnostic(diagnostics, "scene.native.service.repeat_count",
			"Repeat count must be a whole number above 0 and needs a repeat interval",
			"services.json", "service", service.id, "services[" + service.id + "].repeat.count");
	if (service.hasOperatingCodeStep && sceneServiceOccurrenceOperatingCode(service, 1).empty())
		addNativeDiagnostic(diagnostics, "scene.native.service.operating_code_step",
			"Code step must not be 0, and the operating code must be a whole number",
			"services.json", "service", service.id,
			"services[" + service.id + "].repeat.operating_code_step");
	if (service.stops.size() > Train::kMaxTimetableStations)
		addNativeDiagnostic(diagnostics, "scene.native.capacity.stops", "Service has more than " + std::to_string(Train::kMaxTimetableStations) + " stops",
			"services.json", "service", service.id, "services[" + service.id + "].stops", {},
			"Reduce this service to " + std::to_string(Train::kMaxTimetableStations) + " or fewer stops");
}

// The composition of service, once its traction bands and physical values are checked.
SceneCompositionRuntime nativeServiceComposition(const SceneModel& scene, const SceneService& service,
	std::vector<SceneDiagnostic>& diagnostics) {
	SceneCompositionRuntime composition;
	std::string compositionDiagnostic;
	if (!buildSceneComposition(scene, service.composition, composition, compositionDiagnostic))
		addNativeDiagnostic(diagnostics, "scene.native.ref.composition",
			compositionDiagnostic.empty() ? "Service composition is unknown or invalid" : compositionDiagnostic,
			"trains.json", "service", service.id, "services[" + service.id + "].composition", service.composition);
	if (!composition.tractionCurve.empty()
		&& composition.tractionCurve.size() > 20)
		addNativeDiagnostic(diagnostics, "scene.native.capacity.traction", "Traction curve has more than 20 rows",
			"trains.json", "composition", service.composition, "compositions[" + service.composition + "].units");
	if (!nativeFinite(composition.physical.mass_of_traction_unit_kg)
		|| !nativeFinite(composition.physical.mass_of_a_wagon_kg)
		|| !nativeFinite(composition.physical.number_of_wagons)
		|| !nativeFinite(composition.physical.max_speed_ms)
		|| !nativeFinite(composition.physical.max_deceleration_ms2)
		|| !nativeFinite(composition.physical.frontal_area_m2)
		|| !nativeFinite(composition.physical.resistance_coefficient)
		|| !nativeFinite(composition.physical.jerk_ms3)
		|| !nativeFinite(composition.physical.length_m)
		|| !nativeFinite(composition.emergencyDecelerationMs2)
		|| !nativeFinite(composition.controlDelaySeconds)
		|| composition.physical.mass_of_traction_unit_kg < 0.0
		|| composition.physical.mass_of_a_wagon_kg < 0.0
		|| composition.physical.number_of_wagons < 0.0
		|| composition.physical.max_speed_ms <= 0.0
		|| composition.physical.max_deceleration_ms2 <= 0.0
		|| composition.physical.frontal_area_m2 < 0.0
		|| composition.physical.jerk_ms3 < 0.0
		|| composition.physical.length_m < 0.0
		|| composition.emergencyDecelerationMs2 < composition.physical.max_deceleration_ms2
		|| composition.controlDelaySeconds < 0.0
		|| composition.physical.mass_of_traction_unit_kg + composition.physical.mass_of_a_wagon_kg * composition.physical.number_of_wagons <= 0.0)
		addNativeDiagnostic(diagnostics, "scene.native.train.physical", "Composition physical values are invalid or the train has no mass",
			"trains.json", "service", service.id, "services[" + service.id + "].composition", service.composition);
	for (const auto& band : composition.tractionCurve) {
		if (!nativeFinite(band[0]) || !nativeFinite(band[1]) || !nativeFinite(band[2])
			|| !nativeFinite(band[3]) || !nativeFinite(band[4]) || band[1] <= band[0])
			addNativeDiagnostic(diagnostics, "scene.native.train.traction", "Composition has an invalid traction curve row",
				"trains.json", "service", service.id, "services[" + service.id + "].composition", service.composition);
	}
	return composition;
}

// The headway (s) of the repeat of service, 0 without one, once the repeat is checked against the occurrences in the duration.
double nativeServiceHeadway(const SceneService& service, int occurrences, double durationSeconds,
	std::vector<SceneDiagnostic>& diagnostics) {
	double headway = 0.0;
	if (service.hasRepeat) {
		headway = service.headwaySeconds;
		if (!nativeFinite(headway) || headway <= 0.0)
			addNativeDiagnostic(diagnostics, "scene.native.timetable.repeat", "Repeat interval must be above 0",
				"services.json", "service", service.id, "services[" + service.id + "].headway_seconds");
		else if (service.hasRepeatCount && service.repeatCount <= 0)
			addNativeDiagnostic(diagnostics, "scene.native.timetable.repeat_count",
				"Repeat count must be a whole number above 0", "services.json", "service", service.id,
				"services[" + service.id + "].repeat.count");
		else if (!service.hasRepeatCount) {
			const double rawCount = std::ceil(durationSeconds / headway);
			if (!nativeFinite(rawCount) || rawCount > static_cast<double>(INT_MAX))
				addNativeDiagnostic(diagnostics, "scene.native.capacity.occurrences", "Repeat interval is too short for this duration",
					"services.json", "service", service.id, "services[" + service.id + "].headway_seconds");
		}
	}
	if (service.hasOperatingCodeStep
		&& !sceneServiceOccurrenceOperatingCode(service, 1).empty()
		&& sceneServiceOccurrenceOperatingCode(service, occurrences).empty())
		addNativeDiagnostic(diagnostics, "scene.native.service.operating_code_step",
			"Code step makes the operating codes of the later occurrences too large",
			"services.json", "service", service.id,
			"services[" + service.id + "].repeat.operating_code_step");
	return headway;
}

// The occurrences of the service that a run of scenario builds (sceneOccurrenceBuilt), in order: of a selection that is not empty,
// the selected ones, and without one all of them, but at most one more than a run can hold, so that the capacity check sees too
// many.
std::vector<int> nativeOccurrencesToBuild(const SceneModel& scene, const SceneScenario* scenario, const SceneService& service, int occurrences,
	const SceneRunSelection& selectedOccurrences) {
	if (selectedOccurrences.empty())
		return sceneBuiltOccurrences(scenario, service, occurrences, Max_N_Reg + 1);
	std::vector<int> occurrencesToBuild;
	for (const SceneServiceOccurrence& selection : selectedOccurrences)
		if (selection.serviceId == service.id && selection.occurrence >= 1 && selection.occurrence <= occurrences
			&& sceneOccurrenceBuilt(scene, scenario, service, selection.occurrence))
			occurrencesToBuild.push_back(selection.occurrence);
	return occurrencesToBuild;
}

// Legacy timetables may retain stops before a train enters, or after it
// leaves, its simulated route. Keep those schedule rows without inventing
// a platform assignment; they remain inert in route station matching.
Node nativeOffRouteStopNode(const SimulationRun& run, const SceneStation& station, const std::string& stationName) {
	Node node;
	node.station = true;
	node.stationName = stationName;
	node.stationPlatformId = kNoneId;
	if (station.hasPosition)
		node.X = station.positionKm;
	else if (!station.platforms.empty()) {
		for (const StationPlatform& platform : run.platforms) {
			if (platform.ID == station.platforms.front().id) {
				node.X = platform.X;
				node.Y = platform.Y;
				break;
			}
		}
	}
	return node;
}

void nativeDiagnoseUnresolvedStop(const SceneStopResolution& resolution, const SceneService& service, std::size_t stopIndex,
	std::vector<SceneDiagnostic>& diagnostics) {
	const SceneStop& stop = service.stops[stopIndex];
	const char* code = resolution.status == SceneStopResolutionStatus::AmbiguousPlatform
		? "scene.native.ref.platform.ambiguous"
		: resolution.status == SceneStopResolutionStatus::OutOfOrder
		? "scene.native.ref.stop.order"
		: resolution.status == SceneStopResolutionStatus::UnresolvedRoute
		? "scene.native.ref.stop.route"
		: "scene.native.ref.platform";
	const char* message = resolution.status == SceneStopResolutionStatus::AmbiguousPlatform
		? "Stop has no platform and the route reaches more than one here"
		: resolution.status == SceneStopResolutionStatus::OutOfOrder
		? "The route passes this station before the previous stop"
		: resolution.status == SceneStopResolutionStatus::UnresolvedRoute
		? "The route cannot be followed, so the stop cannot be placed"
		: "The route does not use this platform";
	addNativeDiagnostic(diagnostics, code, message, "services.json", "service", service.id,
		"services[" + service.id + "].stops[" + std::to_string(stopIndex) + "]",
		stop.platformId.empty() ? stop.stationId : stop.platformId);
}

void nativeCheckStopTimes(const SceneService& service, std::size_t stopIndex, std::vector<SceneDiagnostic>& diagnostics) {
	const SceneStop& stop = service.stops[stopIndex];
	if ((stop.hasPlannedArrival && !nativeFinite(stop.plannedArrivalSeconds))
		|| (stop.hasPlannedDeparture && !nativeFinite(stop.plannedDepartureSeconds))
		|| !nativeFinite(stop.dwellSeconds) || stop.dwellSeconds < 0.0)
		addNativeDiagnostic(diagnostics, "scene.native.timetable.stop", "Planned times must be numbers and minimum dwell must be 0 or more",
			"services.json", "service", service.id, "services[" + service.id + "].stops[" + std::to_string(stopIndex) + "]");
	if (stop.hasPlannedArrival && stop.hasPlannedDeparture
		&& stop.plannedDepartureSeconds < stop.plannedArrivalSeconds)
		addNativeDiagnostic(diagnostics, "scene.native.timetable.order", "Departure before arrival",
			"services.json", "service", service.id, "services[" + service.id + "].stops[" + std::to_string(stopIndex) + "]");
}

// Whether dwell control acts on the trains of a service at a station (Train::stationDwellControlled). It goes by the ids, since two
// stations may have the same name.
bool nativeDwellControlled(const SceneSimulationSettings& settings, const std::string& serviceId, const std::string& stationId) {
	const auto listed = [](const std::vector<std::string>& ids, const std::string& id) {
		return ids.empty() || std::find(ids.begin(), ids.end(), id) != ids.end();
	};
	return settings.dwellControl && listed(settings.dwellControlServices, serviceId) && listed(settings.dwellControlStations, stationId);
}

// The stop of service at station, which stands at least the minimum dwell of the station (sceneStopDwellSeconds).
NativeStopPlan nativeStopPlan(const SceneSimulationSettings& settings, std::size_t stopIndex, const SceneStop& stop,
	const SceneStation& station, const std::string& serviceId, const std::string& platformId, const Node& node) {
	NativeStopPlan stopPlan;
	stopPlan.sourceStopIndex = stopIndex;
	stopPlan.stationId = stop.stationId;
	stopPlan.stationName = sceneStationLabel(station);
	stopPlan.platformId = platformId;
	stopPlan.node = node;
	stopPlan.dwellSeconds = sceneStopDwellSeconds(station, serviceId, stop);
	stopPlan.dwellControlled = nativeDwellControlled(settings, serviceId, station.id);
	stopPlan.hasPlannedArrival = stop.hasPlannedArrival;
	stopPlan.hasPlannedDeparture = stop.hasPlannedDeparture;
	stopPlan.plannedArrival = stop.hasPlannedArrival ? stop.plannedArrivalSeconds : -1.0;
	stopPlan.plannedDeparture = stop.hasPlannedDeparture ? stop.plannedDepartureSeconds : -1.0;
	return stopPlan;
}

// The train of occurrence of service, whose stops are baseStops shifted by the headway (s) for each earlier occurrence.
// With startsAtFirstStop it stands at its first stop early enough to leave at the planned departure after its dwell.
NativeTrainPlan nativeTrainPlan(const SceneService& service, const SceneCompositionRuntime& composition, int routeIndex,
	int occurrence, double headway, const std::vector<NativeStopPlan>& baseStops, bool startsAtFirstStop) {
	NativeTrainPlan plan;
	plan.routeId = service.route;
	plan.trainDescription = service.id + "-" + std::to_string(occurrence);
	plan.type = service.id;
	plan.operatingCode = sceneServiceOccurrenceOperatingCode(service, occurrence);
	plan.serviceId = service.id;
	plan.standby = service.standby;
	plan.compositionId = service.composition;
	plan.physical = composition.physical;
	plan.passengerCapacity = composition.passengerCapacity;
	plan.emergencyDecelerationMs2 = composition.emergencyDecelerationMs2;
	plan.controlDelaySeconds = composition.controlDelaySeconds;
	plan.tractionCurve = composition.tractionCurve;
	plan.occurrence = occurrence;
	plan.routeIndex = routeIndex;
	plan.servicePerformancePercent = service.performancePercent;
	plan.hasConfiguredMaximumSpeed = service.hasMaximumSpeed;
	plan.configuredMaximumSpeedKmh = service.maximumSpeedKmh;
	plan.compositionMaximumSpeedMs = composition.physical.max_speed_ms;
	const double commandedMaximumSpeed = service.hasMaximumSpeed
		? std::min(composition.physical.max_speed_ms, service.maximumSpeedKmh / 3.6)
		: composition.physical.max_speed_ms;
	plan.appliedMaximumSpeedMs = service.performancePercent == 100.0
		? commandedMaximumSpeed
		: commandedMaximumSpeed * service.performancePercent / 100.0;
	plan.appliedMaximumSpeedKmh = plan.appliedMaximumSpeedMs * 3.6;
	const double offset = service.hasRepeat ? (occurrence - 1) * headway : 0.0;
	plan.scheduledDeparture = sceneServiceScheduledEntry(service, occurrence);
	plan.entry = plan.scheduledDeparture;
	plan.startsAtFirstStop = startsAtFirstStop;
	if (startsAtFirstStop) {
		const NativeStopPlan& first = baseStops.front();
		const double ready = first.plannedDeparture - first.dwellSeconds;
		plan.entry = std::max(0.0, (first.hasPlannedArrival ? std::min(ready, first.plannedArrival) : ready) + offset);
	}
	plan.stops = baseStops;
	for (NativeStopPlan& stop : plan.stops) {
		if (stop.hasPlannedArrival)
			stop.plannedArrival += offset;
		if (stop.hasPlannedDeparture)
			stop.plannedDeparture += offset;
	}
	return plan;
}

// False, with a diagnostic for each, when a field of incident does not fit its type.
bool nativeIncidentFieldsValid(const SceneIncident& incident, bool hasOccurrence, bool hasReducedSpeed, bool hasEnd,
	const std::unordered_map<std::string, int>& repeatCounts, std::vector<SceneDiagnostic>& diagnostics) {
	bool valid = true;
	const bool restriction = incident.type == IncidentType::SpeedRestriction;
	if (restriction ? !incident.maxSpeedKmh || !nativeFinite(*incident.maxSpeedKmh) || *incident.maxSpeedKmh <= 0.0
					: incident.maxSpeedKmh.has_value()) {
		addNativeDiagnostic(diagnostics, "scene.native.incident.speed",
			restriction ? "A speed restriction needs a maximum speed above 0" : "Only a speed restriction has a maximum speed",
			"scenarios.json", "incident", incident.id, "incidents[" + incident.id + "].max_speed_kmh");
		valid = false;
	}
	if (!nativeFinite(incident.startSeconds) || incident.startSeconds < 0.0) {
		addNativeDiagnostic(diagnostics, "scene.native.incident.time",
			"Incident start must be 0 or more", "scenarios.json", "incident",
			incident.id, "incidents[" + incident.id + "].start_seconds");
		valid = false;
	}
	if (incident.type == IncidentType::SignalFailure) {
		if (hasOccurrence || hasReducedSpeed || incident.terminateAtDestination || !incident.endAtStation.empty()
			|| !incident.sections.empty() || !incident.fromNodeId.empty() || !incident.toNodeId.empty()) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.fields",
				"A signal failure cannot have an occurrence, a reduced speed, a stop at the destination, an end of the run of a train or track closure fields",
				"scenarios.json", "incident",
				incident.id, "incidents[" + incident.id + "]");
			valid = false;
		}
		if (!hasEnd || !nativeFinite(incident.endSeconds)
			|| incident.endSeconds <= incident.startSeconds) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.time",
				"Signal failure needs an end after its start", "scenarios.json", "incident", incident.id,
				"incidents[" + incident.id + "].end_seconds");
			valid = false;
		}
	} else if (isTrackIncident(incident.type)) {
		if (!incident.target.empty() || hasOccurrence || hasReducedSpeed || incident.terminateAtDestination
			|| !incident.endAtStation.empty()) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.fields",
				std::string(restriction ? "A speed restriction" : "A track closure")
					+ " cannot have a target, an occurrence, a reduced speed, a stop at the destination or an end of the run of a train",
				"scenarios.json", "incident",
				incident.id, "incidents[" + incident.id + "]");
			valid = false;
		}
		if (!hasEnd || !nativeFinite(incident.endSeconds)
			|| incident.endSeconds <= incident.startSeconds) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.time",
				std::string(restriction ? "Speed restriction" : "Track closure") + " needs an end after its start", "scenarios.json", "incident", incident.id,
				"incidents[" + incident.id + "].end_seconds");
			valid = false;
		}
	} else {
		if (!incident.sections.empty() || !incident.fromNodeId.empty() || !incident.toNodeId.empty()) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.fields",
				"A train breakdown cannot have track closure sections or nodes", "scenarios.json", "incident",
				incident.id, "incidents[" + incident.id + "]");
			valid = false;
		}
		if (hasOccurrence
			&& (incident.occurrence < 1
				|| repeatCounts.find(incident.target) == repeatCounts.end()
				|| incident.occurrence > repeatCounts.at(incident.target))) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.occurrence",
				"Breakdown refers to an occurrence that the service does not have", "scenarios.json",
				"incident", incident.id, "incidents[" + incident.id + "].occurrence");
			valid = false;
		}
		if (hasReducedSpeed && (!nativeFinite(incident.reducedSpeedKmh) || incident.reducedSpeedKmh <= 0.0)) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.speed",
				"Reduced speed must be above 0", "scenarios.json", "incident",
				incident.id, "incidents[" + incident.id + "].reduced_speed_kmh");
			valid = false;
		}
		if (!hasReducedSpeed && !hasEnd && incident.endAtStation.empty()) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.time",
				"A breakdown without a reduced speed needs an end time", "scenarios.json", "incident",
				incident.id, "incidents[" + incident.id + "].end_seconds");
			valid = false;
		}
		if (!incident.endAtStation.empty() && incident.terminateAtDestination) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.fields",
				"A breakdown cannot end the run of the train both at a station and at its destination", "scenarios.json", "incident",
				incident.id, "incidents[" + incident.id + "].end_at_station");
			valid = false;
		}
		if (hasEnd && (!nativeFinite(incident.endSeconds) || incident.endSeconds <= incident.startSeconds)) {
			addNativeDiagnostic(diagnostics, "scene.native.incident.time",
				"Incident end must be after start", "scenarios.json", "incident", incident.id,
				"incidents[" + incident.id + "].end_seconds");
			valid = false;
		}
	}
	return valid;
}

// Adds to sectionIds the runtime section of a signal failure: the section that the target signal protects, or the target
// section. False, with a diagnostic, when the target is ambiguous or resolves to no runtime section.
bool nativeSignalFailureSection(SimulationRun& run, const SceneModel& scene, const SceneSectionInventory& sectionInventory,
	const SceneIncident& incident, std::vector<SceneDiagnostic>& diagnostics, std::vector<std::string>& sectionIds) {
	bool valid = true;
	const SceneSectionDescriptor* targetSection = nullptr;
	const auto signal = std::find_if(scene.signals.begin(), scene.signals.end(),
		[&incident](const SceneSignal& candidate) { return candidate.id == incident.target; });
	const SceneSectionDescriptor* directSection = sectionInventory.resolve(incident.target);
	const bool ambiguousTarget = signal != scene.signals.end() && directSection != nullptr;
	if (ambiguousTarget) {
		addNativeDiagnostic(diagnostics, "scene.native.incident.target.ambiguous",
			"Signal failure target matches both a signal and a section",
			"scenarios.json", "incident", incident.id,
			"incidents[" + incident.id + "].target", incident.target);
		valid = false;
	} else if (signal != scene.signals.end()) {
		if (!signal->protectedSection.empty())
			targetSection = sectionInventory.resolve(signal->protectedSection);
	} else {
		targetSection = directSection;
	}
	const int sectionIndex = targetSection == nullptr ? -1
													  : nativeResolveRuntimeSection(run, targetSection->id);
	if (sectionIndex >= 0)
		sectionIds.push_back(run.infra.sections[sectionIndex].ID);
	else if (!ambiguousTarget) {
		addNativeDiagnostic(diagnostics, "scene.native.incident.target", "Signal failure target matches no built section",
			"scenarios.json", "incident", incident.id, "incidents[" + incident.id + "].target", incident.target);
		valid = false;
	}
	return valid;
}

// Adds to sectionIds the runtime sections a track closure closes, or a speed restriction restricts (resolveClosedTrackSections:
// its listed sections or the unique path between its nodes, and the switch sections over its blocks). False, with a
// diagnostic, when the incident cannot be resolved to built runtime sections.
bool nativeTrackClosureSections(SimulationRun& run, const SceneModel& scene, const SceneSectionInventory& sectionInventory,
	const SceneIncident& incident, std::vector<SceneDiagnostic>& diagnostics, std::vector<std::string>& sectionIds) {
	const std::string kind = incident.type == IncidentType::SpeedRestriction ? "Speed restriction" : "Track closure";
	const SceneTrackClosureResolution resolution = resolveClosedTrackSections(scene, sectionInventory, incident);
	if (resolution.status != SceneTrackClosureStatus::Resolved) {
		addNativeDiagnostic(diagnostics, "scene.native.incident.target",
			kind + " sections could not be resolved", "scenarios.json", "incident", incident.id,
			"incidents[" + incident.id + "]", resolution.failedReference);
		return false;
	}
	bool valid = true;
	for (const std::string& resolvedId : resolution.sectionIds) {
		const int sectionIndex = nativeResolveRuntimeSection(run, resolvedId);
		if (sectionIndex >= 0) {
			sectionIds.push_back(run.infra.sections[sectionIndex].ID);
		} else {
			addNativeDiagnostic(diagnostics, "scene.native.incident.target",
				kind + " section matches no built section", "scenarios.json", "incident", incident.id,
				"incidents[" + incident.id + "].sections", resolvedId);
			valid = false;
		}
	}
	return valid && !sectionIds.empty();
}

// False, with a diagnostic, when delay names no planned departure of an occurrence of its service, or conflicts with an
// earlier delay of the occurrence in occurrenceDelay.
bool nativeEntranceDelayValid(const SceneEntranceDelay& delay, const NativeIndex<SceneService>& serviceById,
	const std::unordered_map<std::string, int>& repeatCounts, const std::map<SceneServiceOccurrence, double>& occurrenceDelay,
	std::vector<SceneDiagnostic>& diagnostics) {
	const auto serviceIt = serviceById.find(delay.serviceId);
	const auto countIt = repeatCounts.find(delay.serviceId);
	const SceneServiceOccurrence key{delay.serviceId, delay.occurrence};
	if (serviceIt == serviceById.end() || countIt == repeatCounts.end() || delay.occurrence < 1) {
		addNativeDiagnostic(diagnostics, "scene.native.entrance.ref", "Entrance delay refers to an unknown service or occurrence",
			"scenarios.json", "entrance_delay", delay.serviceId, "entrance_delays", delay.serviceId);
		return false;
	}
	const bool outsidePattern = delay.occurrence > countIt->second;
	if (outsidePattern) {
		addNativeDiagnostic(diagnostics, "scene.native.entrance.occurrence",
			"Entrance delay refers to an occurrence that the service does not have",
			"scenarios.json", "entrance_delay", delay.serviceId, "entrance_delays",
			delay.serviceId + "-" + std::to_string(delay.occurrence));
		return false;
	}
	if (!nativeFinite(delay.delaySeconds) || delay.delaySeconds < 0.0) {
		addNativeDiagnostic(diagnostics, "scene.native.entrance.value", "Entrance delay must be 0 or more",
			"scenarios.json", "entrance_delay", delay.serviceId, "entrance_delays", delay.stationId);
		return false;
	}
	const SceneStop* stop = nativeStopForStation(*serviceIt->second, delay.stationId);
	if (stop == nullptr) {
		addNativeDiagnostic(diagnostics, "scene.native.entrance.station", "Entrance delay station is not a stop of the service",
			"scenarios.json", "entrance_delay", delay.serviceId, "entrance_delays", delay.stationId);
		return false;
	}
	if (!stop->hasPlannedDeparture) {
		addNativeDiagnostic(diagnostics, "scene.native.entrance.timetable", "Entrance delay needs a planned departure at its stop",
			"scenarios.json", "entrance_delay", delay.serviceId, "entrance_delays", delay.stationId);
		return false;
	}
	const auto existing = occurrenceDelay.find(key);
	if (existing != occurrenceDelay.end() && existing->second != delay.delaySeconds) {
		addNativeDiagnostic(diagnostics, "scene.native.entrance.conflict", "Entrance delays of one occurrence differ",
			"scenarios.json", "entrance_delay", delay.serviceId, "entrance_delays", delay.stationId);
		return false;
	}
	return true;
}

// The measure as the run applies it, or none, with a diagnostic, when it names a service, occurrence or station that the run
// cannot use or has no valid time.
std::optional<DispatchMeasure> nativeMeasure(const SceneMeasure& measure, const NativeIndex<SceneService>& serviceById,
	const std::unordered_map<std::string, const SceneStation*>& stationById, const std::unordered_map<std::string, int>& repeatCounts,
	std::vector<SceneDiagnostic>& diagnostics) {
	const std::string path = "measures[" + measure.id + "]";
	const auto serviceIt = serviceById.find(measure.serviceId);
	const auto countIt = repeatCounts.find(measure.serviceId);
	if (serviceIt == serviceById.end() || countIt == repeatCounts.end()) {
		addNativeDiagnostic(diagnostics, "scene.native.measure.service", "Measure refers to unknown service", "scenarios.json", "measure",
			measure.id, path + ".service", measure.serviceId);
		return std::nullopt;
	}
	// As for incidents, an occurrence other than 1 counts as given.
	const bool namesOccurrence = measure.hasOccurrence || measure.occurrence != 1;
	if (namesOccurrence && (measure.occurrence < 1 || measure.occurrence > countIt->second)) {
		addNativeDiagnostic(diagnostics, "scene.native.measure.occurrence", "Measure refers to an occurrence that the service does not have",
			"scenarios.json", "measure", measure.id, path + ".occurrence", measure.serviceId + "-" + std::to_string(measure.occurrence));
		return std::nullopt;
	}
	if (!nativeFinite(measure.timeSeconds) || measure.timeSeconds < 0.0) {
		addNativeDiagnostic(diagnostics, "scene.native.measure.time", "Measure time must be 0 or more", "scenarios.json", "measure",
			measure.id, path + ".time_seconds");
		return std::nullopt;
	}
	DispatchMeasure runtime;
	runtime.id = measure.id;
	runtime.type = measure.type;
	runtime.serviceId = measure.serviceId;
	runtime.occurrence = namesOccurrence ? measure.occurrence : 0;
	runtime.timeSeconds = measure.timeSeconds;
	runtime.returnServiceId = measure.returnServiceId;
	runtime.returnOccurrence = measure.returnOccurrence;
	runtime.turnaroundSeconds = measure.hasTurnaroundSeconds ? measure.turnaroundSeconds : -1;
	if (measure.type == MeasureType::ShortTurn && measure.fromStationId.empty()) {
		addNativeDiagnostic(diagnostics, "scene.native.measure.station", "A short turn needs the station where the train turns",
			"scenarios.json", "measure", measure.id, path + ".station", measure.fromStationId);
		return std::nullopt;
	}
	if (!measure.fromStationId.empty()) {
		const SceneStation* station = nativeStationForId(stationById, measure.fromStationId);
		if (station == nullptr || nativeStopForStation(*serviceIt->second, measure.fromStationId) == nullptr) {
			addNativeDiagnostic(diagnostics, "scene.native.measure.station", "Measure station is not a stop of the service", "scenarios.json",
				"measure", measure.id, path + (measure.type == MeasureType::ShortTurn ? ".station" : ".from_station"), measure.fromStationId);
			return std::nullopt;
		}
		runtime.fromStation = sceneStationLabel(*station);
	}
	return runtime;
}

void nativeApplyEntranceDelay(NativeTrainPlan& train, const SceneEntranceDelay& delay) {
	train.entranceDelay = delay.delaySeconds;
	for (NativeStopPlan& trainStop : train.stops) {
		if (trainStop.stationId == delay.stationId) {
			trainStop.plannedDeparture += delay.delaySeconds;
			if (train.entranceDelayStationId.empty())
				train.entranceDelayStationId = trainStop.stationName;
			break;
		}
	}
}

void nativeMarkDestinationTermination(std::vector<NativeTrainPlan>& trains, const std::vector<SimulationIncident>& incidents) {
	for (NativeTrainPlan& train : trains) {
		for (const SimulationIncident& incident : incidents) {
			if (incident.type == IncidentType::TrainBreakdown && incident.terminateAtDestination
				&& incident.target == train.serviceId
				&& (!incident.hasOccurrence || incident.occurrence == train.occurrence)) {
				train.destinationTerminationRequested = true;
				break;
			}
		}
	}
}

// Checks the service of a passenger leg at legPath: it exists, and the origin and the destination of the leg are stops of it in
// that order.
void nativeCheckLegService(const ScenePassengerLeg& sourceLeg, const std::string& legPath, const NativeIndex<SceneService>& serviceById,
	bool hasLegacyImport, std::vector<SceneDiagnostic>& diagnostics) {
	const auto serviceIt = serviceById.find(sourceLeg.serviceId);
	if (serviceIt == serviceById.end()) {
		addNativeDiagnostic(diagnostics, "scene.native.passenger.service", "Passenger leg refers to an unknown service",
			"passengers.json", "leg", sourceLeg.id, legPath + ".service", sourceLeg.serviceId);
	} else {
		const bool hasOriginStop = std::any_of(serviceIt->second->stops.begin(), serviceIt->second->stops.end(),
			[&sourceLeg](const SceneStop& stop) { return stop.stationId == sourceLeg.originStationId; });
		const bool hasDestinationStop = std::any_of(serviceIt->second->stops.begin(), serviceIt->second->stops.end(),
			[&sourceLeg](const SceneStop& stop) { return stop.stationId == sourceLeg.destinationStationId; });
		if (!hasOriginStop)
			addNativeDiagnostic(diagnostics, "scene.native.passenger.stop",
				"Passenger leg origin is not a stop of its service",
				"passengers.json", "leg", sourceLeg.id, legPath + ".origin", sourceLeg.serviceId,
				"Choose a stop of the service as the origin");
		if (!hasDestinationStop)
			addNativeDiagnostic(diagnostics, "scene.native.passenger.stop",
				"Passenger leg destination is not a stop of its service",
				"passengers.json", "leg", sourceLeg.id, legPath + ".destination", sourceLeg.serviceId,
				"Choose a stop of the service as the destination");
		if (hasOriginStop && hasDestinationStop) {
			SceneServiceStopPair stopPair;
			if (!resolveScenePassengerLegStops(*serviceIt->second, sourceLeg, stopPair))
				addNativeDiagnostic(diagnostics, "scene.native.passenger.order",
					"Passenger leg destination must come after its origin in the stops of the service",
					"passengers.json", "leg", sourceLeg.id, legPath + ".destination", sourceLeg.serviceId,
					"Choose a destination after the origin",
					hasLegacyImport ? SceneSeverity::Warning : SceneSeverity::Error);
		}
	}
}

void nativeCheckPassengers(const SceneModel& scene, const NativeIndex<SceneStation>& stationById,
	const NativeIndex<SceneService>& serviceById, bool hasLegacyImport, std::vector<SceneDiagnostic>& diagnostics) {
	std::unordered_set<std::string> passengerIds;
	std::unordered_set<std::string> journeyIds;
	std::unordered_set<std::string> passengerLegIds;
	for (std::size_t passengerIndex = 0; passengerIndex < scene.passengers.size(); ++passengerIndex) {
		const ScenePassenger& sourcePassenger = scene.passengers[passengerIndex];
		const std::string passengerPath = "passengers[" + std::to_string(passengerIndex) + "]";
		if (!passengerIds.insert(sourcePassenger.id).second)
			addNativeDiagnostic(diagnostics, "scene.native.passenger.id", "Duplicate passenger ID",
				"passengers.json", "passenger", sourcePassenger.id, passengerPath + ".id");
		for (std::size_t journeyIndex = 0; journeyIndex < sourcePassenger.journeys.size(); ++journeyIndex) {
			const ScenePassengerJourney& sourceJourney = sourcePassenger.journeys[journeyIndex];
			const std::string journeyPath = passengerPath + ".journeys[" + std::to_string(journeyIndex) + "]";
			if (!journeyIds.insert(sourceJourney.id).second)
				addNativeDiagnostic(diagnostics, "scene.native.passenger.id", "Duplicate passenger journey ID",
					"passengers.json", "journey", sourceJourney.id, journeyPath + ".id");
			if (nativeStationForId(stationById, sourceJourney.originStationId) == nullptr)
				addNativeDiagnostic(diagnostics, "scene.native.passenger.station", "Passenger journey origin station is unknown",
					"passengers.json", "journey", sourceJourney.id, journeyPath + ".origin",
					sourceJourney.originStationId);
			if (nativeStationForId(stationById, sourceJourney.destinationStationId) == nullptr)
				addNativeDiagnostic(diagnostics, "scene.native.passenger.station", "Passenger journey destination station is unknown",
					"passengers.json", "journey", sourceJourney.id, journeyPath + ".destination",
					sourceJourney.destinationStationId);
			if (!nativeFinite(sourceJourney.plannedDepartureStartSeconds)
				|| !nativeFinite(sourceJourney.plannedDepartureEndSeconds)
				|| sourceJourney.plannedDepartureStartSeconds < 0.0
				|| sourceJourney.plannedDepartureEndSeconds < sourceJourney.plannedDepartureStartSeconds)
				addNativeDiagnostic(diagnostics, "scene.native.passenger.window", "Planned departure window must start at 0 or later and must not end before it starts",
					"passengers.json", "journey", sourceJourney.id, journeyPath + ".planned_departure");
			if (!nativeFinite(sourceJourney.plannedArrivalStartSeconds)
				|| !nativeFinite(sourceJourney.plannedArrivalEndSeconds)
				|| sourceJourney.plannedArrivalStartSeconds < 0.0
				|| sourceJourney.plannedArrivalEndSeconds < sourceJourney.plannedArrivalStartSeconds)
				addNativeDiagnostic(diagnostics, "scene.native.passenger.window", "Planned arrival window must start at 0 or later and must not end before it starts",
					"passengers.json", "journey", sourceJourney.id, journeyPath + ".planned_arrival");
			for (std::size_t legIndex = 0; legIndex < sourceJourney.legs.size(); ++legIndex) {
				const ScenePassengerLeg& sourceLeg = sourceJourney.legs[legIndex];
				const std::string legPath = journeyPath + ".legs[" + std::to_string(legIndex) + "]";
				if (!passengerLegIds.insert(sourceLeg.id).second)
					addNativeDiagnostic(diagnostics, "scene.native.passenger.id", "Duplicate passenger leg ID",
						"passengers.json", "leg", sourceLeg.id, legPath + ".id");
				if (nativeStationForId(stationById, sourceLeg.originStationId) == nullptr)
					addNativeDiagnostic(diagnostics, "scene.native.passenger.station", "Passenger leg origin station is unknown",
						"passengers.json", "leg", sourceLeg.id, legPath + ".origin",
						sourceLeg.originStationId);
				if (nativeStationForId(stationById, sourceLeg.destinationStationId) == nullptr)
					addNativeDiagnostic(diagnostics, "scene.native.passenger.station", "Passenger leg destination station is unknown",
						"passengers.json", "leg", sourceLeg.id, legPath + ".destination",
						sourceLeg.destinationStationId);
				nativeCheckLegService(sourceLeg, legPath, serviceById, hasLegacyImport, diagnostics);
				if (sourceLeg.occurrence <= 0)
					addNativeDiagnostic(diagnostics, "scene.native.passenger.occurrence",
						"Passenger leg occurrence must be positive", "passengers.json", "leg", sourceLeg.id,
						legPath + ".occurrence");
				if (legIndex == 0 && sourceLeg.originStationId != sourceJourney.originStationId)
					addNativeDiagnostic(diagnostics, "scene.native.passenger.continuity",
						"First passenger leg does not start at journey origin", "passengers.json", "journey",
						sourceJourney.id, legPath + ".origin", sourceLeg.originStationId);
				if (legIndex > 0
					&& sourceLeg.originStationId != sourceJourney.legs[legIndex - 1].destinationStationId)
					addNativeDiagnostic(diagnostics, "scene.native.passenger.continuity",
						"Passenger legs are not continuous", "passengers.json", "journey", sourceJourney.id,
						legPath + ".origin", sourceLeg.originStationId);
				if (legIndex + 1 == sourceJourney.legs.size()
					&& sourceLeg.destinationStationId != sourceJourney.destinationStationId)
					addNativeDiagnostic(diagnostics, "scene.native.passenger.continuity",
						"Last passenger leg does not end at journey destination", "passengers.json", "journey",
						sourceJourney.id, legPath + ".destination", sourceLeg.destinationStationId);
			}
		}
	}
}

// The parameters of the run of scene: initial_variables with the name, start time, duration and settings of the scene.
InitialParameters nativeStagedParameters(const SceneModel& scene, int baseTime, double durationSeconds) {
	InitialParameters stagedParameters = initial_variables;
	stagedParameters.name = scene.name;
	stagedParameters.defaultTurnaroundSeconds = scene.settings.defaultTurnaroundSeconds;
	stagedParameters.startingSimulationTime = baseTime;
	stagedParameters.times = durationSeconds;
	if (!stagedParameters.bufferTimeOverride)
		stagedParameters.bufferTime = scene.settings.hasBufferTime
			? static_cast<double>(std::llround(scene.settings.bufferTimeSeconds))
			: 0.0;
	if (!stagedParameters.recoveryTimeOverride)
		stagedParameters.recoveryTimePercentage = scene.settings.hasRecoveryTime
			? static_cast<double>(std::llround(scene.settings.recoveryTimePercent))
			: 0.0;
	stagedParameters.passengerMaxTransfers = std::clamp(scene.settings.passengerMaxTransfers, 0, kMaxPassengerMaxTransfers);
	stagedParameters.passengerWalkingSecondsPerPlatform = std::clamp(scene.settings.passengerWalkingSecondsPerPlatform, 0, kMaxPassengerWalkingSeconds);
	stagedParameters.passengerLateThresholdSeconds = std::clamp(scene.settings.passengerLateThresholdSeconds, 0, kMaxPassengerLateThresholdSeconds);
	stagedParameters.passengerNoRouteWaitSeconds = std::clamp(scene.settings.passengerNoRouteWaitSeconds, 0, kMaxPassengerNoRouteWaitSeconds);
	stagedParameters.passengerDemandArrivals = scene.settings.passengerDemandArrivals == "random" ? "random" : "even";
	stagedParameters.passengerBrakesAdaptToLoad = scene.settings.passengerBrakesAdaptToLoad;
	stagedParameters.passengerPlatformCapacityLimit = scene.settings.passengerPlatformCapacityLimit;
	if (!stagedParameters.passengerHistoryOverride)
		stagedParameters.passengerHistory = scene.settings.passengerHistory != "off";
	// Not a number takes the default, as the validator refuses it.
	const auto limited = [](double value, double low, double high, double fallback) { return std::isnan(value) ? fallback : std::clamp(value, low, high); };
	stagedParameters.passengerMassKg = limited(scene.settings.passengerMassKg, 0.0, kMaxPassengerMassKg, kDefaultPassengerMassKg);
	stagedParameters.passengerInVehicleWeight = limited(scene.settings.passengerInVehicleWeight, 0.0, kMaxPassengerTimeWeight, kDefaultPassengerInVehicleWeight);
	stagedParameters.passengerWaitingWeight = limited(scene.settings.passengerWaitingWeight, 0.0, kMaxPassengerTimeWeight, kDefaultPassengerWaitingWeight);
	stagedParameters.passengerWalkingWeight = limited(scene.settings.passengerWalkingWeight, 0.0, kMaxPassengerTimeWeight, kDefaultPassengerWalkingWeight);
	stagedParameters.passengerTransferPenaltySeconds = limited(scene.settings.passengerTransferPenaltySeconds, 0.0, kMaxPassengerTransferPenaltySeconds,
		kDefaultPassengerTransferPenaltySeconds);
	stagedParameters.passengerCrowdingWeight = limited(scene.settings.passengerCrowdingWeight, kMinPassengerCrowdingWeight, kMaxPassengerCrowdingWeight,
		kDefaultPassengerCrowdingWeight);
	stagedParameters.passengerDwellCoefficients = kDefaultPassengerDwellCoefficients;
	if (scene.settings.passengerDwellCoefficients && scene.settings.passengerDwellCoefficients->size() == kPassengerDwellCoefficientCount)
		std::copy_n(scene.settings.passengerDwellCoefficients->begin(), kPassengerDwellCoefficientCount,
			stagedParameters.passengerDwellCoefficients.begin());
	stagedParameters.passengerPlatformCrowdingThreshold =
		scene.settings.passengerPlatformCrowdingThreshold.value_or(kDefaultPassengerPlatformCrowdingThreshold);
	stagedParameters.passengerOnboardCrowdingThreshold =
		scene.settings.passengerOnboardCrowdingThreshold.value_or(kDefaultPassengerOnboardCrowdingThreshold);
	stagedParameters.passengerCarBoardingThreshold =
		scene.settings.passengerCarBoardingThreshold.value_or(kDefaultPassengerCarBoardingThreshold);
	stagedParameters.virtualCouplingDistanceM =
		std::clamp(scene.settings.virtualCouplingDistanceM, kMinVirtualCouplingDistanceM, kMaxVirtualCouplingDistanceM);
	stagedParameters.virtualCouplingSpeedToleranceMs = std::clamp(scene.settings.virtualCouplingSpeedToleranceMs,
		kMinVirtualCouplingSpeedToleranceMs, kMaxVirtualCouplingSpeedToleranceMs);
	stagedParameters.endOfAuthorityMarginM =
		std::clamp(scene.settings.endOfAuthorityMarginM, kMinEndOfAuthorityMarginM, kMaxEndOfAuthorityMarginM);
	stagedParameters.safetyMargin = {safetyMarginKindNamed(scene.settings.safetyMarginKind).value_or(SafetyMarginKind::Fixed),
		limited(scene.settings.safetyMarginTimeGapSeconds, 0.0, kMaxSafetyMarginSeconds, kDefaultSafetyMarginTimeGapSeconds),
		limited(scene.settings.safetyMarginDelaySeconds, 0.0, kMaxSafetyMarginSeconds, kDefaultSafetyMarginDelaySeconds),
		limited(scene.settings.safetyMarginCommunicationDelaySeconds, 0.0, kMaxSafetyMarginSeconds, kDefaultSafetyMarginCommunicationDelaySeconds),
		limited(scene.settings.safetyMarginOdometerErrorM, 0.0, kMaxSafetyMarginErrorM, kDefaultSafetyMarginOdometerErrorM),
		limited(scene.settings.safetyMarginOdometerErrorShare, 0.0, 1.0, kDefaultSafetyMarginOdometerErrorShare),
		limited(scene.settings.safetyMarginGnssErrorM, 0.0, kMaxSafetyMarginErrorM, kDefaultSafetyMarginGnssErrorM)};
	std::vector<std::string> couplingServices = scene.settings.virtualCouplingServices;
	std::sort(couplingServices.begin(), couplingServices.end());
	couplingServices.erase(std::unique(couplingServices.begin(), couplingServices.end()), couplingServices.end());
	stagedParameters.virtualCouplingServices = std::move(couplingServices);
	stagedParameters.dwellControl = scene.settings.dwellControl;
	stagedParameters.dwellControlMinSeconds =
		std::clamp(scene.settings.dwellControlMinSeconds, kMinDwellControlSeconds, kMaxDwellControlSeconds);
	stagedParameters.dwellControlMaxHoldSeconds =
		std::clamp(scene.settings.dwellControlMaxHoldSeconds, kMinDwellControlSeconds, kMaxDwellControlSeconds);
	stagedParameters.dwellControlHeadwayFraction =
		std::clamp(scene.settings.dwellControlHeadwayFraction, 0.0, 1.0);
	stagedParameters.dwellControlLateThresholdSeconds =
		std::clamp(scene.settings.dwellControlLateThresholdSeconds, kMinDwellControlSeconds, kMaxDwellControlSeconds);
	stagedParameters.numTrackLines = static_cast<int>(scene.tracks.size());
	stagedParameters.N_Routes = static_cast<int>(scene.routes.size());
	stagedParameters.num_OrderLists = 0;
	return stagedParameters;
}

// The platforms of run, named after their station, with the size and capacity of the scene and no passengers or trains.
std::list<StationPlatform> nativeStagedPlatforms(const SimulationRun& run, const NativeIndex<SceneStation>& stationById) {
	std::list<StationPlatform> stagedPlatforms = run.platforms;
	for (StationPlatform& platform : stagedPlatforms) {
		const auto stationIt = stationById.find(platform.StationID);
		const ScenePlatform* sourcePlatform = nullptr;
		if (stationIt != stationById.end()) {
			sourcePlatform = nativePlatformForStation(*stationIt->second, platform.ID);
			platform.StationID = sceneStationLabel(*stationIt->second);
		}
		platform.length = sourcePlatform != nullptr && sourcePlatform->hasLength
			? sourcePlatform->lengthM
			: kDefaultPlatformLengthM;
		platform.width = sourcePlatform != nullptr && sourcePlatform->hasWidth
			? sourcePlatform->widthM
			: kDefaultPlatformWidthM;
		platform.Max_Passenger_Volume = static_cast<int>(scenePlatformCapacity(platform.length, platform.width));
		platform.Current_N_Passengers = 0;
		platform.Current_N_Held = 0;
		platform.Current_List_Pax_On_Platform.clear();
		platform.List_Trains_Stopping_At_Platform.clear();
	}
	return stagedPlatforms;
}

void nativeListStoppingTrains(std::list<StationPlatform>& platforms, const std::vector<NativeTrainPlan>& trains) {
	for (const NativeTrainPlan& train : trains) {
		for (const NativeStopPlan& stop : train.stops) {
			for (StationPlatform& platform : platforms) {
				if (platform.ID == stop.platformId
					&& platform.StationID == stop.stationName) {
					platform.List_Trains_Stopping_At_Platform.push_back(train.trainDescription);
					break;
				}
			}
		}
	}
}

// The planned time of a trip that nothing has set, as Trip holds it.
constexpr int kUnsetTripTime = -9999;

// Adds one passenger for each passenger of each demand slice of the scene, after the passengers of the scene. The slices come in
// the order of their start (a tie by ID) and the cells of a slice by the place of the origin station in the scene, then of the
// destination station, so that the order of the passengers does not depend on the order in the file. The passengers
// of a cell appear evenly spread over the period of their slice or at random arrival times when passenger_demand_arrivals
// is "random", and plan their route when they appear: their journey has no legs. A passenger's ID is <slice>:<origin>><destination>#<number>, and its journey has the same ID with ".1".
void nativeStageDemandPassengers(const SceneModel& scene, const NativeIndex<SceneStation>& stationById,
	std::list<Passenger>& passengers, unsigned long randomSeed) {
	// The name that the run uses for the station, or an empty string for an unknown station (the validator reports it).
	const auto stationName = [&stationById](const std::string& id) {
		const auto found = stationById.find(id);
		if (found == stationById.end())
			return std::string();
		return sceneStationLabel(*found->second);
	};
	std::unordered_map<std::string, std::size_t> stationPlace;
	for (std::size_t place = 0; place < scene.stations.size(); ++place)
		stationPlace.try_emplace(scene.stations[place].id, place);
	// The place of a station; a station that the scene does not have comes last (its cell adds no passenger).
	const auto placeOf = [&stationPlace](const std::string& id) {
		const auto found = stationPlace.find(id);
		return found == stationPlace.end() ? std::numeric_limits<std::size_t>::max() : found->second;
	};
	std::vector<const ScenePassengerDemandSlice*> slices;
	for (const ScenePassengerDemandSlice& slice : scene.passengerDemand)
		slices.push_back(&slice);
	// A start that is not a number (the validator reports it) sorts last, which keeps the order total.
	const auto start = [](const ScenePassengerDemandSlice* slice) {
		return std::isnan(slice->startSeconds) ? std::numeric_limits<double>::infinity() : slice->startSeconds;
	};
	std::stable_sort(slices.begin(), slices.end(), [&start](const ScenePassengerDemandSlice* a, const ScenePassengerDemandSlice* b) {
		return start(a) != start(b) ? start(a) < start(b) : a->id < b->id;
	});
	const bool isRandom = scene.settings.passengerDemandArrivals == "random";
	NumberGenerator demandGenerator(deriveDemandRandomSeed(randomSeed));
	for (const ScenePassengerDemandSlice* const slicePointer : slices) {
		const ScenePassengerDemandSlice& slice = *slicePointer;
		const double period = slice.endSeconds - slice.startSeconds;
		std::vector<const ScenePassengerDemandCell*> cells;
		for (const ScenePassengerDemandCell& cell : slice.cells)
			cells.push_back(&cell);
		std::stable_sort(cells.begin(), cells.end(), [&placeOf](const ScenePassengerDemandCell* a, const ScenePassengerDemandCell* b) {
			const std::size_t aOrigin = placeOf(a->originStationId);
			const std::size_t bOrigin = placeOf(b->originStationId);
			return aOrigin != bOrigin ? aOrigin < bOrigin : placeOf(a->destinationStationId) < placeOf(b->destinationStationId);
		});
		for (const ScenePassengerDemandCell* const cellPointer : cells) {
			const ScenePassengerDemandCell& cell = *cellPointer;
			const std::string prefix = slice.id + ":" + cell.originStationId + ">" + cell.destinationStationId + "#";
			const std::string origin = stationName(cell.originStationId);
			const std::string destination = stationName(cell.destinationStationId);
			if (origin.empty() || destination.empty())
				continue;
			std::vector<double> departureTimes;
			if (isRandom) {
				departureTimes.resize(static_cast<std::size_t>(cell.count));
				for (int number = 0; number < cell.count; ++number)
					departureTimes[static_cast<std::size_t>(number)] = demandGenerator.getUniformFloat(slice.startSeconds, slice.endSeconds);
				std::sort(departureTimes.begin(), departureTimes.end());
			}
			for (int number = 0; number < cell.count; ++number) {
				Journey journey;
				journey.Mode = JourneyMode::Live;
				journey.ID = prefix + std::to_string(number) + ".1";
				journey.Dep_Station_ID = origin;
				journey.Arr_Station_ID = destination;
				const double departureTime = isRandom
					? departureTimes[static_cast<std::size_t>(number)]
					: slice.startSeconds + number * period / cell.count;
				journey.Planned_Departure_Time = journey.Actual_Planned_Departure_Time = departureTime;
				Passenger passenger;
				passenger.ID = prefix + std::to_string(number);
				passenger.Journeys.push_back(std::move(journey));
				passengers.push_back(std::move(passenger));
			}
		}
	}
}

// Draws the departure and arrival of every journey of passengers from the windows of the scene, in the order of the scene.
void nativeSamplePassengerWindows(SimulationRun& run, const SceneModel& scene, std::list<Passenger>& passengers) {
	const auto sampleWindow = [&run](double minimum, double maximum) {
		return run.numberGenerator.getUniformFloat(minimum, maximum);
	};
	// The first staged passenger with each ID
	std::unordered_map<std::string, std::list<Passenger>::iterator> stagedById;
	for (auto it = passengers.begin(); it != passengers.end(); ++it)
		stagedById.try_emplace(it->ID, it);
	for (const ScenePassenger& sourcePassenger : scene.passengers) {
		const auto found = stagedById.find(sourcePassenger.id);
		if (found == stagedById.end())
			continue;
		const auto stagedPassenger = found->second;
		for (const ScenePassengerJourney& sourceJourney : sourcePassenger.journeys) {
			auto stagedJourney = std::find_if(stagedPassenger->Journeys.begin(), stagedPassenger->Journeys.end(),
				[&sourceJourney](const Journey& candidate) { return candidate.ID == sourceJourney.id; });
			if (stagedJourney == stagedPassenger->Journeys.end())
				continue;
			stagedJourney->Actual_Planned_Departure_Time = sampleWindow(
				sourceJourney.plannedDepartureStartSeconds, sourceJourney.plannedDepartureEndSeconds);
			stagedJourney->Actual_Planned_Arrival_Time = sampleWindow(
				sourceJourney.plannedArrivalStartSeconds, sourceJourney.plannedArrivalEndSeconds);
			// A trip takes its planned times from the timetable of its train (see the staging of the trips). Only a trip whose
			// train has no planned time at its stop keeps the window of the journey, at the ends of the journey.
			if (!stagedJourney->Trips.empty()) {
				Trip& first = stagedJourney->Trips.front();
				Trip& last = stagedJourney->Trips.back();
				if (first.Planned_Departure_Time == kUnsetTripTime)
					first.Planned_Departure_Time = static_cast<int>(stagedJourney->Actual_Planned_Departure_Time);
				if (last.Planned_Arrival_Time == kUnsetTripTime)
					last.Planned_Arrival_Time = static_cast<int>(stagedJourney->Actual_Planned_Arrival_Time);
			}
		}
	}
}

} // namespace

void prepareNativeOperationsState(SimulationRun& run) {
	run.reset();
}

void resetNativeOperationsState(SimulationRun& run) {
	prepareNativeOperationsState(run);
}

unsigned long deriveDemandRandomSeed(unsigned long runSeed) {
	constexpr unsigned long kDemandSeedMixConstant = 0x5bf03635UL;
	return std::clamp((runSeed ^ kDemandSeedMixConstant) & 0x7fffffffUL, 1UL, kMaxRandomSeed);
}

namespace {
// The text "A-1, B-2" of the plans with these indices.
std::string nativePlansText(const std::vector<NativeTrainPlan>& trains, const std::vector<int>& indices) {
	std::string text;
	for (const int index : indices)
		text += (text.empty() ? "" : ", ") + trains[static_cast<std::size_t>(index)].trainDescription;
	return text;
}

// The IDs of the sections of its route under each of the trains at its stop at the station of a handover, the last stop of a
// predecessor or the first of a successor: the first train with its head at the stop, each further one behind those before it,
// gap metres further back.
std::vector<std::string> nativeSectionsAtStop(const SimulationRun& run, const std::vector<NativeTrainPlan>& trains,
	const std::vector<int>& indices, bool last, double gap) {
	std::vector<std::string> ids;
	double behind = 0.0;
	for (const int index : indices) {
		const NativeTrainPlan& plan = trains[static_cast<std::size_t>(index)];
		const NativeStopPlan& stop = last ? plan.stops.back() : plan.stops.front();
		const std::vector<std::string> under = routeSectionsUnder(run.infra.routes[static_cast<std::size_t>(plan.routeIndex)],
			stop.node.X * 1000 - kStopHoldbackM - (last ? behind : plan.startBehindStopM), plan.physical.length_m);
		ids.insert(ids.end(), under.begin(), under.end());
		behind += plan.physical.length_m + gap;
	}
	return ids;
}

// The arcs of route, by their scene id, that lie from lengthMetres before endMetres up to endMetres, in route order. An arc without
// a scene id is named by its start relative to endMetres.
std::vector<std::string> nativeArcsBefore(const Route& route, double endMetres, double lengthMetres) {
	constexpr double kOverlapToleranceM = 1e-6;
	std::vector<std::string> ids;
	for (int h = 0; h < route.N_Block_Sections; ++h) {
		const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		for (int a = 0; a < section.total_arcs; ++a) {
			const Arc& arc = section.arcs_in_signalling_block_section[static_cast<std::size_t>(a)];
			const double from = arc.startNode.X * 1000;
			if (arc.endNode.X * 1000 > endMetres - lengthMetres + kOverlapToleranceM && from < endMetres - kOverlapToleranceM
				&& (ids.empty() || ids.back() != arc.sceneArcId || arc.sceneArcId.empty()))
				ids.push_back(arc.sceneArcId.empty() ? "@" + std::to_string(std::lround(from - endMetres)) : arc.sceneArcId);
		}
	}
	return ids;
}

// The transfer connections of the scene for the pairs of trains that the run builds (occurrenceIndex), with the max wait of each
// resolved, in the order of the trains that wait and, for each of them, of the connections and their occurrences. A connection
// with a service of a timetable variant pairs the occurrences that a timetable switch builds.
std::vector<RunTransferConnection> nativeTransferConnections(const SceneModel& scene, const std::unordered_map<std::string, int>& repeatCounts,
	const std::map<SceneServiceOccurrence, std::size_t>& occurrenceIndex, const std::unordered_map<std::string, const SceneStation*>& stationById) {
	std::vector<RunTransferConnection> result;
	for (const SceneTransferConnection& connection : scene.transferConnections) {
		const auto station = stationById.find(connection.stationId);
		const auto connectingCount = repeatCounts.find(connection.toServiceId);
		if (station == stationById.end() || connectingCount == repeatCounts.end())
			continue;
		const int maxWait =
			std::clamp(connection.hasMaxWait ? connection.maxWaitSeconds : scene.settings.connectionHoldMaxSeconds, 0, kMaxConnectionHoldMaxSeconds);
		for (int occurrence = 1; occurrence <= connectingCount->second; ++occurrence) {
			const long long partner = static_cast<long long>(occurrence) + connection.occurrenceOffset;
			if ((!connection.occurrences.empty()
					&& std::find(connection.occurrences.begin(), connection.occurrences.end(), occurrence) == connection.occurrences.end())
				|| partner < 1 || partner > INT_MAX)
				continue;
			const auto connecting = occurrenceIndex.find({connection.toServiceId, occurrence});
			const auto feeder = occurrenceIndex.find({connection.fromServiceId, static_cast<int>(partner)});
			if (connecting != occurrenceIndex.end() && feeder != occurrenceIndex.end())
				result.push_back({connection.id, static_cast<int>(feeder->second), static_cast<int>(connecting->second),
					sceneStationLabel(*station->second), maxWait});
		}
	}
	std::stable_sort(result.begin(), result.end(),
		[](const RunTransferConnection& first, const RunTransferConnection& second) { return first.connecting < second.connecting; });
	return result;
}

// The handovers of the components of the links (sceneRollingStockComponents) whose trains the run builds (occurrenceIndex), with
// the predecessors and successors in part order and the stop of each predecessor in its plan. A link whose trains do not stand on
// the same platform is an error, and so are mixed directions among arrivals or departures of a split or join, a part of a split
// or a joined train whose route does not reach back far enough for it to stand there, and arriving trains of a join that do not run
// on the same track over the length of the joined train before the station. A successor that needs sections that the
// predecessors do not hold, which must then be free, is a warning. Split successors are in departure order; signed
// NativeTrainPlan::startBehindStopM offsets map their stands after reversal.
std::vector<RollingStockHandover> nativeRollingStockHandovers(const SimulationRun& run, const SceneModel& scene,
	const std::vector<SceneRollingStockLink>& links, const std::map<SceneServiceOccurrence, std::size_t>& occurrenceIndex,
	std::vector<NativeTrainPlan>& trains, std::vector<SceneDiagnostic>& diagnostics) {
	using Kind = SceneRollingStockComponent::Kind;
	std::vector<RollingStockHandover> handovers;
	for (const SceneRollingStockComponent& component : sceneRollingStockComponents(scene, links)) {
		if (component.kind == Kind::Invalid)
			continue;
		// The trains of the component in part order, while each of them is built and can stand at its stop.
		const auto built = [&](const std::vector<SceneServiceOccurrence>& occurrences, bool leaving, std::vector<int>& indices) {
			for (const SceneServiceOccurrence& occurrence : occurrences) {
				const auto found = occurrenceIndex.find(occurrence);
				if (found == occurrenceIndex.end() || trains[found->second].stops.empty() || (leaving && !trains[found->second].startsAtFirstStop))
					return false;
				indices.push_back(static_cast<int>(found->second));
			}
			return true;
		};
		RollingStockHandover handover;
		if (!built(component.arriving, false, handover.predecessors) || !built(component.leaving, true, handover.successors))
			continue;
		const SceneRollingStockConnection& firstConnection = scene.rollingStockConnections[links[component.links.front()].connection];
		const std::string firstPath = "rolling_stock_connections[" + std::to_string(links[component.links.front()].connection) + "]";
		bool valid = true;
		for (const std::size_t index : component.links) {
			const SceneRollingStockLink& link = links[index];
			const SceneRollingStockConnection& connection = scene.rollingStockConnections[link.connection];
			const NativeTrainPlan& arriving = trains[occurrenceIndex.at({connection.fromServiceId, link.fromOccurrence})];
			const NativeTrainPlan& leaving = trains[occurrenceIndex.at({connection.toServiceId, link.toOccurrence})];
			const NativeStopPlan& last = arriving.stops.back();
			const NativeStopPlan& first = leaving.stops.front();
			if (last.stationId != connection.stationId || first.stationId != connection.stationId || last.platformId.empty()
				|| last.platformId != first.platformId) {
				addNativeDiagnostic(diagnostics, "scene.native.connection.platform",
					"Train " + arriving.trainDescription + " does not stand at the platform of " + connection.stationId + " where train "
						+ leaving.trainDescription + " leaves",
					"services.json", "rolling_stock_connection", connection.id,
					"rolling_stock_connections[" + std::to_string(link.connection) + "].station", leaving.trainDescription,
					"Let both services stop at the same platform of the station");
				valid = false;
			}
		}
		if (!valid)
			continue;
		const bool split = component.kind == Kind::Split;
		const bool join = component.kind == Kind::Join;
		if (split || join) {
			const auto reversed = [&](int index) {
				return run.infra.routes[static_cast<std::size_t>(trains[static_cast<std::size_t>(index)].routeIndex)].reversed_direction;
			};
			const auto checkSide = [&](const std::vector<int>& side, const char* role) {
				for (const int index : side)
					if (reversed(index) != reversed(side.front())) {
						addNativeDiagnostic(diagnostics, "scene.native.connection.direction",
							"Trains " + nativePlansText(trains, side) + " " + (split ? "split" : "join") + " at " + firstConnection.stationId
								+ ", but their " + role + " routes run in different directions",
							"services.json", "rolling_stock_connection", firstConnection.id, firstPath, trains[static_cast<std::size_t>(index)].trainDescription,
							"Let every arriving train run in one direction and every leaving train in one direction");
						valid = false;
						break;
					}
			};
			checkSide(handover.predecessors, "arriving");
			checkSide(handover.successors, "leaving");
			const bool reverses = reversed(handover.predecessors.front()) != reversed(handover.successors.front());
			if (reverses) {
				// Runtime order follows the direction of travel on each side, while scene part numbers keep their meaning.
				auto& parts = split ? handover.successors : handover.predecessors;
				std::reverse(parts.begin(), parts.end());
			}
			double behind = 0.0;
			for (std::size_t k = 0; valid && k < handover.successors.size(); ++k) {
				NativeTrainPlan& plan = trains[static_cast<std::size_t>(handover.successors[k])];
				const Route& route = run.infra.routes[static_cast<std::size_t>(plan.routeIndex)];
				std::optional<double> head;
				if (reverses) {
					const NativeTrainPlan& arriving = trains[static_cast<std::size_t>(handover.predecessors.front())];
					double length = 0.0;
					for (const int index : handover.predecessors)
						length += trains[static_cast<std::size_t>(index)].physical.length_m;
					length += (kJoinGapM + kStopHoldbackM) * static_cast<double>(handover.predecessors.size() - 1);
					const Route& arrivingRoute = run.infra.routes[static_cast<std::size_t>(arriving.routeIndex)];
					const double tail = arriving.stops.back().node.X * 1000 - kStopHoldbackM - length + behind;
					head = reversedHandoverPosition(arrivingRoute, route, tail);
					if (head) {
						// The whole body must stay on the arrival track, including across switches inside its length.
						auto arcs = nativeArcsBefore(arrivingRoute, tail + plan.physical.length_m, plan.physical.length_m);
						std::reverse(arcs.begin(), arcs.end());
						if (arcs != nativeArcsBefore(route, *head, plan.physical.length_m))
							head.reset();
					}
				} else {
					head = plan.stops.front().node.X * 1000 - kStopHoldbackM - (split ? behind : 0.0);
				}
				if (head)
					plan.startBehindStopM = reverses ? plan.stops.front().node.X * 1000 - kStopHoldbackM - *head : (split ? behind : 0.0);
				if ((join || k > 0 || reverses)
					&& (!head || *head - plan.physical.length_m < route.x_of_start_node * 1000 || *head >= route.x_of_end_node * 1000)) {
					addNativeDiagnostic(diagnostics, "scene.native.connection.start",
						"Train " + plan.trainDescription + (split ? " is a part of a split at " : " is joined at ") + firstConnection.stationId
							+ ", but its route does not cover its standing position",
						"services.json", "service", plan.serviceId, "services[" + plan.serviceId + "].route", {},
						"Extend the route of the service to cover the train at the platform");
					valid = false;
				}
				behind += plan.physical.length_m;
			}
			// The arriving trains of a join stand one behind the other in the order in which they arrive, so each of them runs over the
			// same track as the others over the length of the joined train before the station, and its route reaches back that far.
			if (valid && join) {
				double joinedMetres = kJoinGapM * static_cast<double>(handover.predecessors.size() - 1);
				for (const int index : handover.predecessors)
					joinedMetres += trains[static_cast<std::size_t>(index)].physical.length_m;
				std::vector<std::string> frontArcs;
				for (std::size_t k = 0; valid && k < handover.predecessors.size(); ++k) {
					const NativeTrainPlan& plan = trains[static_cast<std::size_t>(handover.predecessors[k])];
					const Route& route = run.infra.routes[static_cast<std::size_t>(plan.routeIndex)];
					const double head = plan.stops.back().node.X * 1000 - kStopHoldbackM;
					const std::vector<std::string> arcs = nativeArcsBefore(route, head, joinedMetres);
					if (k == 0)
						frontArcs = arcs;
					if (head - joinedMetres >= route.x_of_start_node * 1000 && arcs == frontArcs)
						continue;
					addNativeDiagnostic(diagnostics, "scene.native.connection.join_track",
						"Train " + plan.trainDescription + " is joined at " + firstConnection.stationId + ", but "
							+ (arcs == frontArcs ? std::string("its route does not reach back over the length of the joined train")
												 : "it does not run on the same track as train " + trains[static_cast<std::size_t>(handover.predecessors.front())].trainDescription
										+ " over the length of the joined train")
							+ " before the station",
						"services.json", "service", plan.serviceId, "services[" + plan.serviceId + "].route", {},
						"Let the routes of the joining trains share the track behind the platform over the length of the joined train");
					valid = false;
				}
			}
		}
		if (!valid)
			continue;
		const std::vector<std::string> held = nativeSectionsAtStop(run, trains, handover.predecessors, true, kJoinGapM);
		const std::vector<std::string> needed = nativeSectionsAtStop(run, trains, handover.successors, false, 0.0);
		if (!std::all_of(needed.begin(), needed.end(),
				[&held](const std::string& id) { return std::find(held.begin(), held.end(), id) != held.end(); }))
			addNativeDiagnostic(diagnostics, "scene.native.connection.footprint",
				"Train " + nativePlansText(trains, handover.successors) + " stands on sections that train "
					+ nativePlansText(trains, handover.predecessors) + " does not hold, so it leaves only once they are free",
				"services.json", "rolling_stock_connection", firstConnection.id, firstPath, nativePlansText(trains, handover.successors), {},
				SceneSeverity::Warning);
		for (const int index : handover.predecessors)
			handover.predecessorStops.push_back(static_cast<int>(trains[static_cast<std::size_t>(index)].stops.size()) - 1);
		handover.minTurnaroundSeconds = component.seconds;
		handovers.push_back(std::move(handover));
	}
	return handovers;
}
} // namespace

std::vector<SceneDiagnostic> buildOperationsFromScene(SimulationRun& run, const SceneModel& scene,
	const std::string& selectedScenarioId, const SceneRunSelection& selectedOccurrences) {
	// The passenger windows below and every draw of the run come from this generator.
	run.numberGenerator = NumberGenerator(initial_variables.randomSeed);
	std::vector<SceneDiagnostic> diagnostics;
	nativeIndexById(scene.trainUnits, diagnostics, "trains.json", "train_unit");
	nativeIndexById(scene.compositions, diagnostics, "trains.json", "composition");
	const auto stationById = nativeIndexById(scene.stations, diagnostics, "stations.json", "station");
	const auto routes = nativeIndexById(scene.routes, diagnostics, "signalling.json", "route");
	const auto serviceById = nativeIndexById(scene.services, diagnostics, "services.json", "service");
	const bool hasLegacyImport = std::any_of(scene.importReport.begin(), scene.importReport.end(),
		[](const SceneImportReportRow& row) { return row.category == "legacy_root"; });
	if (std::all_of(scene.services.begin(), scene.services.end(), sceneServiceIsVariant))
		addNativeDiagnostic(diagnostics, "scene.native.services.none",
			scene.services.empty() ? "A case needs at least one service to run"
								   : "A case needs at least one service of the regular timetable to run",
			"services.json", "service", "", "services");

	int baseTime = 0;
	if (!parseNativeBaseTime(scene.baseTime, baseTime))
		addNativeDiagnostic(diagnostics, "scene.native.time.base", "Base time must be HH:MM:SS",
			"scene.json", "scene", scene.name, "base_time");
	const double durationSeconds = nativeSceneDuration(scene, diagnostics);
	std::unordered_map<std::string, int> repeatCounts;
	for (const SceneService& service : scene.services)
		repeatCounts[service.id] = sceneServiceOccurrenceCount(service, durationSeconds);

	const SceneScenario* scenario = nativeSelectedScenario(scene, selectedScenarioId);
	if (scenario == nullptr)
		addNativeDiagnostic(diagnostics, "scene.native.scenario", "The scenario to run does not exist",
			"scenarios.json", "scenario", selectedScenarioId.empty() ? scene.defaultScenarioId : selectedScenarioId);

	const std::unordered_map<std::string, int> routeById = nativeRuntimeRoutes(run, routes, diagnostics);

	std::vector<NativeTrainPlan> trains;
	std::map<SceneServiceOccurrence, std::size_t> occurrenceIndex;
	// A run builds the occurrences of the regular services and those of the services of a timetable variant that a switch of the
	// scenario covers (sceneOccurrenceBuilt); in a run without a switch, that of the case without the variant services.
	const auto occurrenceBuilt = [&scene, scenario, &serviceById](const SceneServiceOccurrence& occurrence) {
		const auto found = serviceById.find(occurrence.serviceId);
		return found == serviceById.end() || sceneOccurrenceBuilt(scene, scenario, *found->second, occurrence.occurrence);
	};
	// An occurrence that a rolling stock connection can link: one that the run builds and that a timetable switch does not suspend
	// (sceneOccurrenceSwitch). A suspended occurrence is built, so that it keeps its rows, but cancelled before it enters.
	const auto occurrenceLinkable = [&scene, scenario, &serviceById](const SceneServiceOccurrence& occurrence) {
		const auto found = serviceById.find(occurrence.serviceId);
		if (found == serviceById.end())
			return true;
		const SceneService& service = *found->second;
		return sceneServiceIsVariant(service) ? sceneOccurrenceBuilt(scene, scenario, service, occurrence.occurrence)
											  : sceneOccurrenceSwitch(scene, scenario, service, occurrence.occurrence) == nullptr;
	};
	// The trains that a rolling stock connection forms from another one that runs start at their first stop, where the other one
	// stands. A turnaround, split or join with an occurrence that cannot be linked is left out whole, so that each of its other
	// trains runs on its own: without one of its parts a split or join would become a handover that the validator never checked.
	std::vector<SceneRollingStockLink> rollingStockLinks = sceneRollingStockLinks(scene, durationSeconds);
	{
		std::vector<bool> dropped(rollingStockLinks.size(), false);
		const auto hasUnlinkable = [&occurrenceLinkable](const std::vector<SceneServiceOccurrence>& occurrences) {
			return !std::all_of(occurrences.begin(), occurrences.end(), occurrenceLinkable);
		};
		for (const SceneRollingStockComponent& component : sceneRollingStockComponents(scene, rollingStockLinks))
			if (hasUnlinkable(component.arriving) || hasUnlinkable(component.leaving))
				for (const std::size_t index : component.links)
					dropped[index] = true;
		std::vector<SceneRollingStockLink> kept;
		for (std::size_t index = 0; index < rollingStockLinks.size(); ++index)
			if (!dropped[index])
				kept.push_back(rollingStockLinks[index]);
		rollingStockLinks.swap(kept);
	}
	std::set<SceneServiceOccurrence> formedTrains;
	for (const SceneRollingStockLink& link : rollingStockLinks) {
		const SceneRollingStockConnection& connection = scene.rollingStockConnections[link.connection];
		if (nativeOccurrenceSelected(selectedOccurrences, connection.fromServiceId, link.fromOccurrence))
			formedTrains.insert({connection.toServiceId, link.toOccurrence});
	}
	nativeCheckSelection(selectedOccurrences, serviceById, repeatCounts, diagnostics);
	const SceneSectionInventory sectionInventory = buildSceneSectionInventory(scene);
	for (const SceneService& service : scene.services) {
		if (service.id.empty() || !sceneServiceInRun(scenario, service))
			continue;
		nativeCheckServiceFields(service, diagnostics);
		const auto routeIt = routeById.find(service.route);
		if (routeIt == routeById.end())
			addNativeDiagnostic(diagnostics, "scene.native.ref.route", "Service route is unknown or unavailable",
				"services.json", "service", service.id, "services[" + service.id + "].route", service.route);
		const SceneCompositionRuntime composition = nativeServiceComposition(scene, service, diagnostics);
		if (routeIt == routeById.end() || composition.tractionCurve.size() > 20)
			continue;

		const int occurrences = repeatCounts[service.id];
		const double headway = nativeServiceHeadway(service, occurrences, durationSeconds, diagnostics);
		const std::vector<int> occurrencesToBuild = nativeOccurrencesToBuild(scene, scenario, service, occurrences, selectedOccurrences);
		const std::size_t selectedCount = occurrencesToBuild.size();
		if (selectedCount > Max_N_Reg || trains.size() + selectedCount > Max_N_Reg) {
			addNativeDiagnostic(diagnostics, "scene.native.capacity.trains", "The run has more than " + std::to_string(Max_N_Reg) + " trains",
				"services.json", "service", service.id, "services[" + service.id + "].headway_seconds", {},
				"Lower the repeat counts or select fewer occurrences, to at most " + std::to_string(Max_N_Reg) + " trains");
			continue;
		}

		const Route& runtimeRoute = run.infra.routes[routeIt->second];
		const SceneRouteTraversal routeTraversal = buildSceneRouteTraversal(scene, *routes.at(service.route), sectionInventory);
		const std::vector<SceneStopResolution> stopResolutions =
			resolveSceneServiceStops(scene, service, routeTraversal);
		if (service.hasEntryTime && (!nativeFinite(service.entryTimeSeconds) || service.entryTimeSeconds < 0.0))
			addNativeDiagnostic(diagnostics, "scene.native.timetable.entry", "Entry time must be 0 or more",
				"services.json", "service", service.id, "services[" + service.id + "].entry_seconds");
		std::vector<NativeStopPlan> baseStops;
		for (std::size_t stopIndex = 0; stopIndex < service.stops.size(); ++stopIndex) {
			const SceneStop& stop = service.stops[stopIndex];
			const SceneStation* station = nativeStationForId(stationById, stop.stationId);
			if (station == nullptr) {
				addNativeDiagnostic(diagnostics, "scene.native.ref.station", "Stop station is unknown",
					"services.json", "service", service.id, "services[" + service.id + "].stops[" + std::to_string(stopIndex) + "].station_id", stop.stationId);
				continue;
			}
			const std::string stationName = sceneStationLabel(*station);
			std::string resolvedPlatformId = stop.platformId;
			const ScenePlatform* explicitPlatform = nullptr;
			if (!stop.platformId.empty()) {
				explicitPlatform = nativePlatformForStation(*station, stop.platformId);
				if (explicitPlatform == nullptr || !nativeRuntimePlatformExists(run, stop.platformId, station->id, stationName))
					addNativeDiagnostic(diagnostics, "scene.native.ref.platform", "Stop platform is not on the station or was not built",
						"services.json", "service", service.id, "services[" + service.id + "].stops[" + std::to_string(stopIndex) + "].platform_id", stop.platformId);
			}
			Node selectedNode;
			bool selected = false;
			const SceneStopResolution resolution = stopIndex < stopResolutions.size()
				? stopResolutions[stopIndex]
				: SceneStopResolution();
			if (resolution.status == SceneStopResolutionStatus::Resolved) {
				selected = nativeRuntimeNodeForVisit(runtimeRoute, resolution, selectedNode);
				if (!selected)
					addNativeDiagnostic(diagnostics, "scene.native.ref.platform",
						"Stop is not on the built route",
						"services.json", "service", service.id,
						"services[" + service.id + "].stops[" + std::to_string(stopIndex) + "].platform_id",
						resolution.nodeId);
				else if (!nativeRuntimeNodeMatchesStation(selectedNode, *station, stationName)
					|| (!stop.platformId.empty() && selectedNode.stationPlatformId != stop.platformId)) {
					addNativeDiagnostic(diagnostics, "scene.native.ref.platform",
						"Stop does not match its station or platform on the built route",
						"services.json", "service", service.id,
						"services[" + service.id + "].stops[" + std::to_string(stopIndex) + "].platform_id",
						stop.platformId);
					selected = false;
				}
				resolvedPlatformId = stop.platformId.empty()
					? (resolution.visitIndex < routeTraversal.visits.size()
							  ? routeTraversal.visits[resolution.visitIndex].platformId
							  : std::string())
					: stop.platformId;
			} else if (resolution.status == SceneStopResolutionStatus::OffRouteContext
				&& stop.platformId.empty()) {
				selectedNode = nativeOffRouteStopNode(run, *station, stationName);
				selected = true;
			} else {
				nativeDiagnoseUnresolvedStop(resolution, service, stopIndex, diagnostics);
			}
			if (!selected)
				continue;
			nativeCheckStopTimes(service, stopIndex, diagnostics);
			baseStops.push_back(nativeStopPlan(scene.settings, stopIndex, stop, *station, service.id, resolvedPlatformId, selectedNode));
		}

		// A service without an entry time starts at its first stop when that stop has a planned departure and lies past the
		// start of the route. At the start of the route there is no arc that ends at the stop, so the train cannot stand at it.
		// A train that a rolling stock connection forms starts there whatever its entry time.
		const bool canStartAtFirstStop = !baseStops.empty() && baseStops.front().sourceStopIndex == 0
			&& stopResolutions.front().status == SceneStopResolutionStatus::Resolved && baseStops.front().hasPlannedDeparture
			&& baseStops.front().node.X > runtimeRoute.x_of_start_node;
		const bool startsAtFirstStop = !service.hasEntryTime && canStartAtFirstStop;
		for (const int occurrence : occurrencesToBuild) {
			const bool formed = formedTrains.count({service.id, occurrence}) != 0;
			if (formed && !canStartAtFirstStop)
				addNativeDiagnostic(diagnostics, "scene.native.connection.start",
					"Train " + service.id + "-" + std::to_string(occurrence)
						+ " is formed from another train but cannot stand at its first stop: the stop must lie past the start of its route and have a planned departure",
					"services.json", "service", service.id, "services[" + service.id + "].stops[0]", {},
					"Start the route of the service before its first stop");
			if (service.standby && !canStartAtFirstStop)
				addNativeDiagnostic(diagnostics, "scene.native.standby.start",
					"Standby train " + service.id + "-" + std::to_string(occurrence)
						+ " cannot stand at its first stop: the stop must lie past the start of its route and have a planned departure",
					"services.json", "service", service.id, "services[" + service.id + "].stops[0]", {},
					"Start the route of the service before its first stop");
			NativeTrainPlan plan = nativeTrainPlan(service, composition, routeIt->second, occurrence, headway, baseStops,
				startsAtFirstStop || formed || (service.standby && canStartAtFirstStop));
			occurrenceIndex.emplace(SceneServiceOccurrence{service.id, occurrence}, trains.size());
			trains.push_back(std::move(plan));
		}
	}

	if (trains.size() > Max_N_Reg)
		addNativeDiagnostic(diagnostics, "scene.native.capacity.trains", "The run has more than " + std::to_string(Max_N_Reg) + " trains",
			"services.json", "scene", scene.name, "services", {},
			"Lower the repeat counts or select fewer occurrences, to at most " + std::to_string(Max_N_Reg) + " trains");

	// The timetable switches of the scenario with their trains: the variant trains that each builds, the suspended occurrences that
	// it cancels before they enter, and the old-plan trains, which it may end at S.
	std::vector<RunTimetableSwitch> stagedSwitches;
	if (scenario != nullptr && !scenario->timetableSwitches.empty()) {
		for (const SceneTimetableSwitch& timetableSwitch : scenario->timetableSwitches) {
			RunTimetableSwitch runtime;
			runtime.id = timetableSwitch.id;
			runtime.timetable = timetableSwitch.timetable;
			runtime.startSeconds = timetableSwitch.startSeconds;
			runtime.endSeconds = timetableSwitch.endSeconds;
			runtime.announceSeconds = timetableSwitch.announceSeconds.value_or(timetableSwitch.startSeconds);
			stagedSwitches.push_back(std::move(runtime));
		}
		for (std::size_t index = 0; index < trains.size(); ++index) {
			const auto service = serviceById.find(trains[index].serviceId);
			if (service == serviceById.end())
				continue;
			const int occurrence = trains[index].occurrence;
			const SceneTimetableSwitch* covering = sceneOccurrenceSwitch(scene, scenario, *service->second, occurrence);
			for (std::size_t k = 0; k < stagedSwitches.size(); ++k) {
				const SceneTimetableSwitch& timetableSwitch = scenario->timetableSwitches[k];
				RunTimetableSwitch& runtime = stagedSwitches[k];
				if (covering == &timetableSwitch)
					(sceneServiceIsVariant(*service->second) ? runtime.variantTrains : runtime.suspendedTrains).push_back(static_cast<int>(index));
				else if (covering == nullptr && sceneSwitchReplacesService(scene, timetableSwitch, *service->second)
					&& sceneServiceFirstDeparture(*service->second, occurrence) < timetableSwitch.startSeconds)
					runtime.oldPlanTrains.push_back(static_cast<int>(index));
			}
		}
		for (RunTimetableSwitch& runtime : stagedSwitches)
			runtime.pendingSuspended = runtime.suspendedTrains;
		// The transition rules of the old-plan trains that the run builds. A rule whose variant train it does not build only ends the
		// run of its train.
		for (std::size_t k = 0; k < stagedSwitches.size(); ++k)
			for (const SceneTimetableTransition& transition : scenario->timetableSwitches[k].transitions) {
				const auto train = occurrenceIndex.find({transition.serviceId, transition.occurrence});
				const std::vector<int>& oldPlan = stagedSwitches[k].oldPlanTrains;
				if (train == occurrenceIndex.end()
					|| std::find(oldPlan.begin(), oldPlan.end(), static_cast<int>(train->second)) == oldPlan.end())
					continue;
				RunTimetableTransition runtime;
				runtime.train = static_cast<int>(train->second);
				if (transition.endAtStation != kEndAtNextStation) {
					const SceneStation* station = nativeStationForId(stationById, transition.endAtStation);
					if (station == nullptr)
						continue;
					runtime.station = sceneStationLabel(*station);
				}
				const auto continued = occurrenceIndex.find({transition.continueAsServiceId, transition.continueAsOccurrence});
				const std::vector<int>& variants = stagedSwitches[k].variantTrains;
				if (!transition.continueAsServiceId.empty() && continued != occurrenceIndex.end()
					&& std::find(variants.begin(), variants.end(), static_cast<int>(continued->second)) != variants.end())
					runtime.continueAs = static_cast<int>(continued->second);
				stagedSwitches[k].transitions.push_back(std::move(runtime));
			}
	}

	std::vector<SimulationIncident> stagedIncidents;
	std::vector<DispatchMeasure> stagedMeasures;
	std::map<SceneServiceOccurrence, double> occurrenceDelay;
	std::set<std::pair<SceneServiceOccurrence, std::string>> appliedDelayStations;
	if (scenario != nullptr) {
		for (const SceneIncident& incident : scenario->incidents) {
			const bool hasOccurrence = incident.hasOccurrence || incident.occurrence != 1;
			const bool hasReducedSpeed = incident.hasReducedSpeed || incident.reducedSpeedKmh != 0.0;
			const bool hasEnd = incident.hasEndSeconds || incident.endSeconds != 0.0;
			bool valid = nativeIncidentFieldsValid(incident, hasOccurrence, hasReducedSpeed, hasEnd, repeatCounts, diagnostics);
			SimulationIncident runtimeIncident;
			runtimeIncident.id = incident.id;
			runtimeIncident.type = incident.type;
			runtimeIncident.maxSpeedKmh = incident.maxSpeedKmh.value_or(0.0);
			runtimeIncident.target = incident.target;
			runtimeIncident.hasOccurrence = hasOccurrence;
			runtimeIncident.occurrence = incident.occurrence;
			runtimeIncident.hasReducedSpeed = hasReducedSpeed;
			runtimeIncident.reducedSpeedKmh = incident.reducedSpeedKmh;
			runtimeIncident.terminateAtDestination = incident.terminateAtDestination;
			runtimeIncident.hasEndSeconds = hasEnd;
			runtimeIncident.startSeconds = incident.startSeconds;
			runtimeIncident.endSeconds = incident.endSeconds;
			runtimeIncident.endsRun = !incident.endAtStation.empty();
			const auto service = serviceById.find(incident.target);
			if (incident.type == IncidentType::SignalFailure) {
				if (!nativeSignalFailureSection(run, scene, sectionInventory, incident, diagnostics, runtimeIncident.resolvedSectionIDs))
					valid = false;
			} else if (isTrackIncident(incident.type)) {
				if (!nativeTrackClosureSections(run, scene, sectionInventory, incident, diagnostics, runtimeIncident.resolvedSectionIDs))
					valid = false;
			} else if (service == serviceById.end()) {
				addNativeDiagnostic(diagnostics, "scene.native.incident.target", "Train breakdown refers to unknown service",
					"scenarios.json", "incident", incident.id, "incidents[" + incident.id + "].target", incident.target);
				valid = false;
			} else if (runtimeIncident.endsRun && incident.endAtStation != kEndAtNextStation) {
				// The run names a station by its label, as for a measure.
				const SceneStation* station = nativeStationForId(stationById, incident.endAtStation);
				if (station == nullptr || nativeStopForStation(*service->second, incident.endAtStation) == nullptr) {
					addNativeDiagnostic(diagnostics, "scene.native.incident.station", "Breakdown station is not a stop of the service",
						"scenarios.json", "incident", incident.id, "incidents[" + incident.id + "].end_at_station", incident.endAtStation);
					valid = false;
				} else {
					runtimeIncident.endStation = sceneStationLabel(*station);
				}
			}
			if (valid)
				stagedIncidents.push_back(std::move(runtimeIncident));
		}
		for (const SceneEntranceDelay& delay : scenario->entranceDelays) {
			if (!nativeEntranceDelayValid(delay, serviceById, repeatCounts, occurrenceDelay, diagnostics))
				continue;
			const SceneServiceOccurrence key{delay.serviceId, delay.occurrence};
			occurrenceDelay[key] = delay.delaySeconds;
			if (!occurrenceBuilt(key)
				|| (!selectedOccurrences.empty() && !nativeOccurrenceSelected(selectedOccurrences, delay.serviceId, delay.occurrence)))
				continue;
			if (!appliedDelayStations.insert({key, delay.stationId}).second)
				continue;
			const auto trainIt = occurrenceIndex.find(key);
			if (trainIt == occurrenceIndex.end()) {
				addNativeDiagnostic(diagnostics, "scene.native.entrance.ref", "No train was built for the occurrence of this entrance delay",
					"scenarios.json", "entrance_delay", delay.serviceId, "entrance_delays", delay.serviceId);
				continue;
			}
			nativeApplyEntranceDelay(trains[trainIt->second], delay);
		}
		nativeMarkDestinationTermination(trains, stagedIncidents);
		for (const SceneMeasure& measure : scenario->measures)
			if (std::optional<DispatchMeasure> runtime = nativeMeasure(measure, serviceById, stationById, repeatCounts, diagnostics))
				stagedMeasures.push_back(std::move(*runtime));
		std::stable_sort(stagedMeasures.begin(), stagedMeasures.end(),
			[](const DispatchMeasure& a, const DispatchMeasure& b) { return a.timeSeconds < b.timeSeconds; });
	}

	// Validate passenger references before occurrence selection.  A filtered run
	// must not hide an invalid canonical passenger row from the native contract.
	nativeCheckPassengers(scene, stationById, serviceById, hasLegacyImport, diagnostics);

	if (hasErrors(diagnostics))
		return diagnostics;

	const InitialParameters stagedParameters = nativeStagedParameters(scene, baseTime, durationSeconds);

	const int vectorSize = std::max(1, static_cast<int>(std::ceil(durationSeconds / timestep)));
	if (!nativeTrainSamplesFit(scene, trains.size(), vectorSize, durationSeconds, diagnostics))
		return diagnostics;
	std::list<StationPlatform> stagedPlatforms = nativeStagedPlatforms(run, stationById);
	nativeListStoppingTrains(stagedPlatforms, trains);

	std::list<Passenger> stagedPassengers;
	for (const ScenePassenger& sourcePassenger : scene.passengers) {
		Passenger passenger;
		passenger.ID = sourcePassenger.id;
		for (const ScenePassengerJourney& sourceJourney : sourcePassenger.journeys) {
			Journey journey;
			journey.ID = sourceJourney.id;
			journey.Activity = passengerActivityFromText(sourceJourney.activity);
			journey.Mode = sourceJourney.legs.empty() ? JourneyMode::Live : JourneyMode::Assigned;
			const SceneStation* origin = stationById.at(sourceJourney.originStationId);
			const SceneStation* destination = stationById.at(sourceJourney.destinationStationId);
			journey.Dep_Station_ID = sceneStationLabel(*origin);
			journey.Arr_Station_ID = sceneStationLabel(*destination);
			journey.Planned_Departure_Time = sourceJourney.plannedDepartureStartSeconds;
			journey.Planned_Arrival_Time = sourceJourney.plannedArrivalStartSeconds;
			bool omitJourney = false;
			for (const ScenePassengerLeg& sourceLeg : sourceJourney.legs) {
				const SceneServiceOccurrence key{sourceLeg.serviceId, sourceLeg.occurrence};
				if (!selectedOccurrences.empty() && !nativeOccurrenceSelected(selectedOccurrences, sourceLeg.serviceId, sourceLeg.occurrence)) {
					omitJourney = true;
					break;
				}
				const auto trainIt = occurrenceIndex.find(key);
				if (trainIt == occurrenceIndex.end() && serviceById.count(sourceLeg.serviceId) != 0) {
					addNativeDiagnostic(diagnostics, "scene.native.passenger.occurrence",
						"Passenger leg refers to an occurrence that does not enter within the duration; the journey is left out",
						"passengers.json", "leg", sourceLeg.id,
						"passengers[" + sourcePassenger.id + "].journeys[" + sourceJourney.id + "].legs",
						sourceLeg.serviceId + "-" + std::to_string(sourceLeg.occurrence), {}, SceneSeverity::Warning);
					omitJourney = true;
					break;
				}
				SceneServiceStopPair stopPair;
				const auto serviceIt = serviceById.find(sourceLeg.serviceId);
				if (serviceIt == serviceById.end()
					|| !resolveScenePassengerLegStops(*serviceIt->second, sourceLeg, stopPair)) {
					omitJourney = true;
					break;
				}
				const auto originStop = nativeStopAtSourceIndex(trains[trainIt->second], stopPair.originIndex);
				const auto destinationStop = nativeStopAtSourceIndex(trains[trainIt->second], stopPair.destinationIndex);
				if (originStop == nullptr || destinationStop == nullptr) {
					addNativeDiagnostic(diagnostics, "scene.native.passenger.leg", "Passenger leg origin or destination is not a stop of its train",
						"passengers.json", "leg", sourceLeg.id, "passengers[" + sourcePassenger.id + "].journeys[" + sourceJourney.id + "].legs", sourceLeg.serviceId);
					omitJourney = true;
					break;
				}
				Trip trip;
				trip.TripID = sourceLeg.id;
				trip.JourneyID = journey.ID;
				trip.Dep_Station_ID = originStop->stationName;
				trip.Arr_Station_ID = destinationStop->stationName;
				trip.Dep_Station_Platform_ID = originStop->platformId;
				trip.depPlatformNumber = platformNumber(originStop->platformId);
				trip.Arr_Station_Platform_ID = destinationStop->platformId;
				trip.TrainServiceDescription = trains[trainIt->second].trainDescription;
				// The planned times of the stops of the train, in seconds since midnight like the other times of a passenger.
				if (originStop->hasPlannedDeparture)
					trip.Planned_Departure_Time = static_cast<int>(std::lround(originStop->plannedDeparture + baseTime));
				if (destinationStop->hasPlannedArrival)
					trip.Planned_Arrival_Time = static_cast<int>(std::lround(destinationStop->plannedArrival + baseTime));
				journey.Trips.push_back(std::move(trip));
			}
			if (omitJourney)
				continue;
			journey.N_Trips = static_cast<int>(journey.Trips.size());
			passenger.Journeys.push_back(std::move(journey));
		}
		stagedPassengers.push_back(std::move(passenger));
	}
	const std::vector<RollingStockHandover> stagedHandovers = nativeRollingStockHandovers(run, scene, rollingStockLinks, occurrenceIndex,
		trains, diagnostics);
	if (hasErrors(diagnostics))
		return diagnostics;

	nativeSamplePassengerWindows(run, scene, stagedPassengers);
	// The demand passengers and the new trains are built before the old ones are released, so passengers or trains that do not
	// fit in the memory that is free leave the trains of the run and initial_variables as they were.
	std::vector<Train> storage;
	try {
		nativeStageDemandPassengers(scene, stationById, stagedPassengers, initial_variables.randomSeed);
		storage = std::vector<Train>(trains.size());
		for (std::size_t index = 0; index < trains.size(); ++index)
			nativeCopyTrainPlan(run, trains[index], storage[index], vectorSize);
	} catch (const std::bad_alloc&) {
		// Frees the passengers and trains built so far before the message is made.
		storage = std::vector<Train>();
		stagedPassengers.clear();
		addNativeMemoryDiagnostic(diagnostics, scene, "scene.native.memory.free",
			"The run needs more memory than is free for " + nativeRunSizeText(trains.size(), durationSeconds)
				+ ". Shorten the duration, run fewer trains or close other programs.");
		return diagnostics;
	}
	// A train of a timetable variant ends its run at its last stop, which may lie short of the end of its route. A handover below
	// ends it there too.
	for (const RunTimetableSwitch& runtime : stagedSwitches)
		for (const int index : runtime.variantTrains) {
			Train& train = storage[static_cast<std::size_t>(index)];
			const int last = train.numStations - 1;
			if (last > train.runStartStop && train.stationBlockSection[last] >= 0 && train.stationArc[last] >= 0)
				train.runEndStop = last;
		}
	for (std::size_t index = 0; index < stagedHandovers.size(); ++index) {
		const RollingStockHandover& handover = stagedHandovers[index];
		std::string from;
		std::vector<std::string> fromTrains;
		for (std::size_t k = 0; k < handover.predecessors.size(); ++k) {
			Train& predecessor = storage[static_cast<std::size_t>(handover.predecessors[k])];
			predecessor.continuesIn = static_cast<int>(index);
			predecessor.runEndStop = handover.predecessorStops[k];
			predecessor.cacheStationPositions();
			from += (from.empty() ? "" : ", ") + predecessor.trainDescription;
			fromTrains.push_back(predecessor.trainDescription);
		}
		for (std::size_t k = 0; k < handover.successors.size(); ++k) {
			Train& successor = storage[static_cast<std::size_t>(handover.successors[k])];
			successor.formedIn = static_cast<int>(index);
			successor.formedFrom = from;
			successor.formedFromTrains = fromTrains;
			// Each rear part of a split leaves after the part directly ahead of it.
			if (k > 0)
				successor.partAhead = handover.successors[k - 1];
			successor.cacheStationPositions();
		}
	}
	// A short turn of the scenario has to be possible where the two trains call, whenever it takes effect.
	for (const DispatchMeasure& measure : stagedMeasures) {
		const auto arriving = occurrenceIndex.find({measure.serviceId, measure.occurrence});
		const auto returning = occurrenceIndex.find({measure.returnServiceId, measure.returnOccurrence});
		if (measure.type != MeasureType::ShortTurn || arriving == occurrenceIndex.end() || returning == occurrenceIndex.end())
			continue;
		const Train& train = storage[arriving->second];
		const Train& returnTrain = storage[returning->second];
		const std::string refusal =
			shortTurnLayoutRefusal(run.infra.routes, stagedPlatforms, train, shortTurnStop(train, measure.fromStation), returnTrain);
		if (!refusal.empty())
			addNativeDiagnostic(diagnostics, refusal,
				"Train " + train.trainDescription + " cannot turn at " + measure.fromStation + " to continue as train "
					+ returnTrain.trainDescription + ": " + shortTurnRefusalText(refusal),
				"scenarios.json", "measure", measure.id, "measures[" + measure.id + "].station", measure.fromStation);
	}
	// So does the short turn of a transition rule into a variant train, which enters no earlier than S, so that it is still outside
	// the network when the rule takes effect.
	for (RunTimetableSwitch& runtime : stagedSwitches)
		for (const RunTimetableTransition& transition : runtime.transitions) {
			if (transition.continueAs < 0)
				continue;
			const Train& train = storage[static_cast<std::size_t>(transition.train)];
			Train& variant = storage[static_cast<std::size_t>(transition.continueAs)];
			variant.departure_time = std::max(variant.departure_time, runtime.startSeconds);
			const std::string refusal =
				shortTurnLayoutRefusal(run.infra.routes, stagedPlatforms, train, shortTurnStop(train, transition.station), variant);
			// The variant train stands at the station before it leaves, which needs its route to start before its first stop.
			if (!refusal.empty())
				addNativeDiagnostic(diagnostics, refusal,
					"Train " + train.trainDescription + " cannot turn at " + transition.station + " to continue as train "
						+ variant.trainDescription + ": " + shortTurnRefusalText(refusal),
					"scenarios.json", "timetable_switch", runtime.id, "timetable_switches[" + runtime.id + "].transitions",
					transition.station,
					refusal == "scene.measure.short_turn.turn" ? "Start the route of the service before its first stop" : std::string());
		}
	if (hasErrors(diagnostics))
		return diagnostics;
	initial_variables = stagedParameters;
	run.trains = std::move(storage);
	run.numTrains = static_cast<int>(trains.size());
	run.trainIndex.clear();
	for (std::size_t index = 0; index < run.trains.size(); ++index)
		run.trainIndex.emplace(run.trains[index].trainDescription, static_cast<int>(index));
	run.platforms = std::move(stagedPlatforms);
	run.numPlatforms = static_cast<int>(run.platforms.size());
	run.passengers = std::move(stagedPassengers);
	run.numPassengers = static_cast<int>(run.passengers.size());
	run.passengerNames = PassengerNames(initial_variables.randomSeed);
	for (const ScenePassenger& sourcePassenger : scene.passengers)
		if (sourcePassenger.name)
			run.passengerNames.give(sourcePassenger.id, *sourcePassenger.name);
	run.platformIndex.build(run.platforms);
	run.passengerIndex.build(run.passengers);
	run.incidents = std::move(stagedIncidents);
	// Each speed restriction applies to the copies of its sections on every route.
	for (Route& route : run.infra.routes) {
		route.speedRestrictions.clear();
		for (std::size_t index = 0; index < run.incidents.size(); ++index) {
			const SimulationIncident& incident = run.incidents[index];
			if (incident.type != IncidentType::SpeedRestriction)
				continue;
			for (int section = 0; section < route.N_Block_Sections; ++section) {
				const Section& copy = route.sequence_of_block_sections[static_cast<std::size_t>(section)];
				if (std::find(incident.resolvedSectionIDs.begin(), incident.resolvedSectionIDs.end(), copy.ID) != incident.resolvedSectionIDs.end())
					route.speedRestrictions.push_back({index, section, copy.start_node.X * 1000, copy.end_node.X * 1000, incident.startSeconds,
						incident.endSeconds, incident.maxSpeedKmh / 3.6});
			}
		}
	}
	run.measures = std::move(stagedMeasures);
	run.nextMeasure = 0;
	run.appliedMeasures.clear();
	run.handovers = stagedHandovers;
	run.transferConnections = nativeTransferConnections(scene, repeatCounts, occurrenceIndex, stationById);
	run.timetableSwitches = std::move(stagedSwitches);
	return diagnostics;
}
