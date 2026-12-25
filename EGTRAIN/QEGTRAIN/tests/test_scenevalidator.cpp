#include "scene/SceneModel.h"
#include "scene/SectionInventory.h"
#include "scene/SceneValidator.h"
#include "scene/SignallingLevel.h"
#include "scene/RuntimeLimits.h"
#include "scene/PassengerDwellModel.h"
#include "scene/SceneFields.h"
#include "scene/SceneWriter.h"

// The Qt headers come before the undef: Qt defines `signals`, and the scene model has a member of that name.
#include <QByteArray>
#include <QDir>
#include <QString>
#include <QTemporaryDir>
#include <QTest>
#ifdef signals
#undef signals
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

static bool hasCode(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code) {
	for (const auto& diagnostic : diagnostics) {
		if (diagnostic.code == code)
			return true;
	}
	return false;
}

static bool hasCodeAndSeverity(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code,
	SceneSeverity severity) {
	for (const auto& diagnostic : diagnostics) {
		if (diagnostic.code == code && diagnostic.severity == severity)
			return true;
	}
	return false;
}

static bool hasCodeAndPath(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code,
	const std::string& path) {
	for (const auto& diagnostic : diagnostics) {
		if (diagnostic.severity == SceneSeverity::Error
			&& diagnostic.code == code && diagnostic.path == path)
			return true;
	}
	return false;
}

static const SceneDiagnostic* findCode(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code) {
	for (const auto& diagnostic : diagnostics) {
		if (diagnostic.code == code)
			return &diagnostic;
	}
	return nullptr;
}

static std::vector<SceneDiagnostic> findAll(const std::vector<SceneDiagnostic>& diagnostics,
	const std::string& code) {
	std::vector<SceneDiagnostic> found;
	for (const auto& diagnostic : diagnostics) {
		if (diagnostic.code == code)
			found.push_back(diagnostic);
	}
	return found;
}

static bool contains(const std::string& text, const std::string& part) {
	return text.find(part) != std::string::npos;
}

// Text for a data tag: "empty" for no text, and a byte outside printable ASCII as \xNN.
static std::string printable(const std::string& text) {
	if (text.empty())
		return "empty";
	std::string result;
	for (const unsigned char byte : text) {
		if (byte < 0x20 || byte > 0x7e) {
			char escaped[5];
			std::snprintf(escaped, sizeof(escaped), "\\x%02X", byte);
			result += escaped;
		} else {
			result += static_cast<char>(byte);
		}
	}
	return result;
}

static SceneModel completeScene() {
	SceneModel scene;
	scene.schemaVersion = 1;
	scene.name = "Validator scene";
	scene.baseTime = "08:00:00";
	scene.settings.hasDuration = true;
	scene.settings.durationSeconds = 3600.0;
	scene.tracks.push_back({"track-1"});
	scene.nodes.push_back({"node-1", "track-1", 0.0, 0.0});
	scene.nodes.push_back({"node-2", "track-1", 1.0, 0.0});
	scene.nodes.push_back({"node-3", "track-1", 2.0, 0.0});
	scene.arcs.push_back({"arc-1", "track-1", "node-1", "node-2", 0.0, 0.0, 40.0});
	scene.arcs.push_back({"arc-2", "track-1", "node-2", "node-3", 1000.0, -1.0, 35.0});
	scene.blocks.push_back({"block-1", "track-1", 1.0});
	scene.blocks.push_back({"block-2", "track-1", 1.0});
	scene.connections.push_back({"connection-1", "node-1", "node-2", false, 0.0});

	SceneStation origin;
	origin.id = "station-1";
	origin.name = "Origin";
	origin.platforms.push_back({"platform-1", {"node-1"}});
	scene.stations.push_back(origin);
	SceneStation destination;
	destination.id = "station-2";
	destination.name = "Destination";
	destination.platforms.push_back({"platform-2", {"node-3"}});
	scene.stations.push_back(destination);

	scene.signals.push_back({"signal-1", "block-1"});
	scene.routes.push_back({"route-1", {"block-1", "block-2"}, false, "", false});
	scene.signallingAreas.push_back({"area-1", 0.0, 2.0, 0, {}});

	SceneTrainUnit unit;
	unit.id = "unit-1";
	unit.hasPhysical = true;
	unit.physical.max_speed_ms = 40.0;
	unit.tractionCurve.push_back({{0.0, 40.0, 100000.0, 0.0, 0.0}});
	scene.trainUnits.push_back(unit);
	scene.compositions.push_back({"composition-1", {"unit-1"}});

	SceneService service;
	service.id = "service-1";
	service.composition = "composition-1";
	service.route = "route-1";
	SceneStop first;
	first.stationId = "station-1";
	first.platformId = "platform-1";
	first.hasPlannedDeparture = true;
	first.plannedDepartureSeconds = 100.0;
	SceneStop last;
	last.stationId = "station-2";
	last.platformId = "platform-2";
	last.hasPlannedArrival = true;
	last.plannedArrivalSeconds = 200.0;
	service.stops = {first, last};
	scene.services.push_back(service);

	SceneScenario scenario;
	scenario.id = "baseline";
	scenario.name = "Baseline";
	scenario.incidents.push_back({"incident-1", IncidentType::SignalFailure, "signal-1", 300.0, 600.0});
	scenario.entranceDelays.push_back({"service-1", 1, "station-1", 10.0});
	scene.scenarios.push_back(scenario);
	scene.defaultScenarioId = "baseline";

	ScenePassenger passenger;
	passenger.id = "passenger-1";
	ScenePassengerJourney journey;
	journey.id = "journey-1";
	journey.originStationId = "station-1";
	journey.destinationStationId = "station-2";
	journey.plannedDepartureStartSeconds = 0.0;
	journey.plannedDepartureEndSeconds = 120.0;
	journey.plannedArrivalStartSeconds = 180.0;
	journey.plannedArrivalEndSeconds = 300.0;
	journey.legs.push_back({"leg-1", "station-1", "station-2", "service-1", 1});
	passenger.journeys.push_back(journey);
	scene.passengers.push_back(passenger);
	return scene;
}

// Rolling stock of the Assignment scene (SLT_Sprinter). The limits are
// 1.09 * 0.75 / 9.81 = 0.08333 for braking and 209000 / (9.81 * 151000) = 0.1411
// for starting.
static SceneTrainUnit sprinterUnit() {
	SceneTrainUnit unit;
	unit.id = "unit-1";
	unit.hasPhysical = true;
	unit.physical.mass_of_traction_unit_kg = 151000.0;
	unit.physical.max_speed_ms = 36.111111111111;
	unit.physical.max_deceleration_ms2 = 0.75;
	unit.tractionCurve.push_back({{0.0, 8.611111111111, 209000.0, 0.0, 0.0}});
	unit.tractionCurve.push_back({{8.611111111111, 36.111111111111, 324607.2915, -17671.4923, 292.9005}});
	return unit;
}

// Rolling stock of the Paimpol scene (Draisy). Its larger deceleration gives
// a braking limit of 0.1643.
static SceneTrainUnit paimpolUnit() {
	SceneTrainUnit unit;
	unit.id = "unit-2";
	unit.hasPhysical = true;
	unit.physical.mass_of_traction_unit_kg = 19000.0;
	unit.physical.mass_of_a_wagon_kg = 19000.0;
	unit.physical.number_of_wagons = 1.0;
	unit.physical.max_speed_ms = 27.7778;
	unit.physical.max_deceleration_ms2 = 1.5;
	unit.tractionCurve.push_back({{0.0, 6.111, 50000.0, 0.0, 0.0}});
	unit.tractionCurve.push_back({{6.111, 16.6667, 100439.0, -10241.0, 318.41}});
	return unit;
}

// The first block holds arc-1 and the second block arc-2.
static SceneModel steepGradientScene(double firstGradient, double secondGradient) {
	SceneModel scene = completeScene();
	scene.trainUnits = {sprinterUnit()};
	scene.arcs[0].gradientPercent = firstGradient;
	scene.arcs[1].gradientPercent = secondGradient;
	return scene;
}

static int steepGradientWarningCount(const SceneModel& scene) {
	const auto diagnostics = validateScene(scene);
	return static_cast<int>(std::count_if(diagnostics.begin(), diagnostics.end(),
		[](const SceneDiagnostic& diagnostic) { return diagnostic.code == "scene.route.gradient.steep"; }));
}

// Three tracks without stations or routes. Connection a-to-b joins switch-a to switch-b, b-to-c joins switch-b to
// switch-c, and a-to-c joins switch-a to switch-c.
static SceneModel switchTopologyScene() {
	SceneModel switchTopology;
	switchTopology.tracks = {{"switch-a"}, {"switch-b"}, {"switch-c"}};
	switchTopology.nodes = {{"a.0", "switch-a", 0.0, 0.0}, {"a.1", "switch-a", 1.0, 0.0},
		{"b.0", "switch-b", 2.0, 0.0}, {"b.1", "switch-b", 4.0, 0.0},
		{"c.0", "switch-c", 5.0, 0.0}, {"c.1", "switch-c", 6.0, 0.0}};
	switchTopology.arcs = {{"a.arc", "switch-a", "a.0", "a.1", 0.0, 0.0, 20.0},
		{"b.arc", "switch-b", "b.0", "b.1", 0.0, 0.0, 20.0},
		{"c.arc", "switch-c", "c.0", "c.1", 0.0, 0.0, 20.0}};
	switchTopology.blocks = {{"a.block", "switch-a", 1.0}, {"b.block", "switch-b", 2.0},
		{"c.block", "switch-c", 1.0}};
	switchTopology.connections = {{"a-to-b", "a.1", "b.0", false, 0.0},
		{"b-to-c", "b.1", "c.0", false, 0.0}, {"a-to-c", "a.1", "c.0", false, 0.0}};
	return switchTopology;
}

// The id of the last section of the inventory that the connection derives, or empty when it derives none.
static std::string connectionSection(const SceneSectionInventory& inventory, const std::string& connectionId) {
	std::string id;
	for (const auto& section : inventory.sections) {
		if (section.sourceConnectionId == connectionId)
			id = section.id;
	}
	return id;
}

// The complete scene with a second track whose first node node-4 connects to node-3, the last node of track-1, and an
// area on each track that gives the other level.
static SceneModel conflictingDerivedAreasScene() {
	SceneModel conflictingDerivedAreas = completeScene();
	conflictingDerivedAreas.tracks.push_back({"track-2"});
	conflictingDerivedAreas.nodes.push_back({"node-4", "track-2", 3.0, 0.0});
	conflictingDerivedAreas.nodes.push_back({"node-5", "track-2", 4.0, 0.0});
	conflictingDerivedAreas.arcs.push_back(
		{"arc-3", "track-2", "node-4", "node-5", 0.0, 0.0, 35.0});
	conflictingDerivedAreas.blocks.push_back({"block-3", "track-2", 1.0});
	conflictingDerivedAreas.connections = {
		{"connection-1", "node-3", "node-4", false, 0.0}};
	conflictingDerivedAreas.signallingAreas = {
		{"first", 0.0, 4.0, 2, "track-1"}, {"second", 0.0, 4.0, 3, "track-2"}};
	return conflictingDerivedAreas;
}

// The message of the runnable warning about route sections without a signalling level, or empty when there is none.
static std::string levelMissingMessage(const SceneModel& candidate) {
	const SceneDiagnostic* warning = nullptr;
	const auto candidateDiagnostics = validateRunnableScene(candidate);
	warning = findCode(candidateDiagnostics, "scene.signalling.level.missing");
	return warning == nullptr ? std::string() : warning->message;
}

// Which area decides the level of each section.
static SceneSignallingAnalysis analyze(const SceneModel& candidate) {
	return analyzeSignallingAreas(candidate, buildSceneSectionInventory(candidate));
}

static SceneSectionSignalling sectionOf(const SceneSignallingAnalysis& analysis, const char* id) {
	const SceneSectionSignalling* section = analysis.section(id);
	return section == nullptr ? SceneSectionSignalling() : *section;
}

static bool listed(const std::vector<std::string>& ids, const char* id) {
	return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// The complete scene whose incident is a breakdown of service-1 that reduces its speed and has no end.
static SceneModel reducedBreakdownScene() {
	SceneModel reducedBreakdown = completeScene();
	SceneIncident& reducedIncident = reducedBreakdown.scenarios[0].incidents[0];
	reducedIncident.type = IncidentType::TrainBreakdown;
	reducedIncident.target = "service-1";
	reducedIncident.startSeconds = 300.0;
	reducedIncident.endSeconds = 0.0;
	reducedIncident.hasEndSeconds = false;
	reducedIncident.hasReducedSpeed = true;
	reducedIncident.reducedSpeedKmh = 40.0;
	reducedIncident.hasOccurrence = true;
	reducedIncident.occurrence = 1;
	return reducedBreakdown;
}

static std::vector<SceneDiagnostic> implausible(const SceneModel& scene) {
	return findAll(validateScene(scene), "scene.train.value.implausible");
}

// Every number of a rolling stock unit is plausible up to its bound and gets one warning beyond it, above or below.
// value is the number in scene.
static void checkRange(const SceneModel& scene, double& value, const SceneValueRange& range, const std::string& path) {
	value = range.plausibleMax;
	QVERIFY2(implausible(scene).empty(), ("the upper bound is plausible at " + path).c_str());
	for (const double beyond : {range.plausibleMax * 2.0 + 1.0, range.plausibleMin - 1.0}) {
		value = beyond;
		const auto found = implausible(scene);
		// A value beyond the bound gets one warning at the path.
		QCOMPARE(found.size(), std::size_t(1));
		QVERIFY(found[0].severity == SceneSeverity::Warning);
		QCOMPARE(found[0].path, path);
	}
}

// A change to the complete scene that names its data row.
struct SceneChange {
	const char* name;
	void (*apply)(SceneModel&);
};

// Scenes whose areas are correct: the complete scene, a network-wide and a track-scoped area of different levels,
// and two areas of different levels that meet on a section edge.
static const SceneChange kCorrectAreaScenes[] = {
	{"clean", [](SceneModel&) {}},
	{"alignedAreas", [](SceneModel& alignedAreas) {
		 alignedAreas.signallingAreas = {{"network", 0.0, 2.0, 2, {}}, {"track", 0.0, 2.0, 4, "track-1"}};
	 }},
	{"edgesAdjacent", [](SceneModel& edgesAdjacent) {
		 edgesAdjacent.signallingAreas = {{"first", 0.0, 1.0, 2, {}}, {"second", 1.0, 2.0, 3, {}}};
	 }},
};

// The names of the signalling levels.
static const std::pair<int, const char*> kLevelLabels[] = {
	{kSignallingLevelUnset, "No signalling"}, {0, "0 ATB fixed block"},
	{1, "1 ETCS Level 1 fixed block"}, {2, "2 ETCS Level 2 fixed block"},
	{3, "3 ETCS Level 3 moving block"}, {4, "4 Virtual coupling"}, {5, "5 BACC track circuits"},
	{-1, "Invalid level -1"}, {6, "Invalid level 6"}, {-99999998, "Invalid level -99999998"}};

// The numbers of the signalling levels in the file format.
static const std::pair<SignallingLevel, int> kLevelNumbers[] = {{SignallingLevel::Atb, 0},
	{SignallingLevel::EtcsLevel1, 1}, {SignallingLevel::EtcsLevel2, 2}, {SignallingLevel::EtcsLevel3, 3},
	{SignallingLevel::VirtualCoupling, 4}, {SignallingLevel::Bacc, 5}};

struct FailureCase {
	const char* name;
	void (*mutate)(SceneModel&);
	const char* code;
	const char* path = nullptr;
	const char* message = nullptr;
	const char* suggestedFix = nullptr;
};

// The message and the fix of the order error of the case "descending chain order" below.
static const char kOrderMessage[] = "X goes down from 0 km at node node-1 to -1 km at node node-2 on arc arc-1 of track track-1";
static const char kOrderFix[] =
	"X (km) is the distance along the track, not a map coordinate. Give the nodes X values that do not go down along the arcs";

// Changes to the complete scene that runnable validation reports with code, at path and with message and fix when they
// are given.
static const FailureCase kFailureCases[] = {
	{"empty track id", [](SceneModel& scene) { scene.tracks[0].id.clear(); }, "scene.id.empty",
		"tracks[0].id"},
	{"empty node id", [](SceneModel& scene) { scene.nodes[0].id.clear(); }, "scene.id.empty",
		"nodes[0].id"},
	{"empty arc id", [](SceneModel& scene) { scene.arcs[0].id.clear(); }, "scene.id.empty",
		"arcs[0].id"},
	{"empty block id", [](SceneModel& scene) { scene.blocks[0].id.clear(); }, "scene.id.empty",
		"blocks[0].id"},
	{"empty connection id", [](SceneModel& scene) { scene.connections[0].id.clear(); }, "scene.id.empty",
		"connections[0].id"},
	{"empty station id", [](SceneModel& scene) { scene.stations[0].id.clear(); }, "scene.id.empty",
		"stations[0].id"},
	{"tab in a station id", [](SceneModel& scene) { scene.stations[0].id += "\t2"; }, "scene.id.separator",
		"stations[0].id"},
	{"line break in a track id", [](SceneModel& scene) { scene.tracks[0].id += "\n"; }, "scene.id.separator",
		"tracks[0].id"},
	{"empty platform id", [](SceneModel& scene) { scene.stations[0].platforms[0].id.clear(); }, "scene.id.empty",
		"stations[0].platforms[0].id"},
	{"duplicate route id", [](SceneModel& scene) { scene.routes.push_back(scene.routes[0]); },
		"scene.id.duplicate"},
	{"unknown composition unit", [](SceneModel& scene) { scene.compositions[0].units[0] = "missing-unit"; },
		"scene.ref.unresolved"},
	{"unknown stop platform", [](SceneModel& scene) { scene.services[0].stops[0].platformId = "missing-platform"; },
		"scene.ref.platform"},
	{"unknown scenario incident target", [](SceneModel& scene) {
		 scene.scenarios[0].incidents[0].target = "missing-signal";
	 },
		"scene.ref.unresolved"},
	{"missing base time", [](SceneModel& scene) { scene.baseTime.clear(); }, "scene.basetime.missing"},
	{"out-of-range base time", [](SceneModel& scene) { scene.baseTime = "24:00:00"; }, "scene.basetime.invalid"},
	{"non-positive duration", [](SceneModel& scene) { scene.settings.durationSeconds = 0.0; }, "scene.duration.invalid"},
	{"non-finite duration", [](SceneModel& scene) {
		 scene.settings.durationSeconds = std::numeric_limits<double>::quiet_NaN();
	 },
		"scene.duration.invalid"},
	{"performance below range", [](SceneModel& scene) {
		 scene.services[0].performancePercent = 0.5;
	 },
		"scene.performance.invalid", "services[service-1].performance_percent"},
	{"non-finite maximum speed", [](SceneModel& scene) {
		 scene.services[0].hasMaximumSpeed = true;
		 scene.services[0].maximumSpeedKmh = std::numeric_limits<double>::infinity();
	 },
		"scene.speed.invalid", "services[service-1].maximum_speed_kmh"},
	{"non-positive repeat count", [](SceneModel& scene) {
		 scene.services[0].hasRepeat = true;
		 scene.services[0].headwaySeconds = 30.0;
		 scene.services[0].hasRepeatCount = true;
		 scene.services[0].repeatCount = 0;
	 },
		"scene.repeat.count.invalid", "services[service-1].repeat.count"},
	{"non-decimal operating-code step", [](SceneModel& scene) {
		 scene.services[0].operatingCode = "R100";
		 scene.services[0].hasRepeat = true;
		 scene.services[0].headwaySeconds = 30.0;
		 scene.services[0].hasOperatingCodeStep = true;
		 scene.services[0].operatingCodeStep = 2;
	 },
		"scene.repeat.step.invalid", "services[service-1].repeat.operating_code_step"},
	{"overflowing operating-code step", [](SceneModel& scene) {
		 scene.services[0].operatingCode = "9223372036854775806";
		 scene.services[0].hasRepeat = true;
		 scene.services[0].headwaySeconds = 30.0;
		 scene.services[0].hasRepeatCount = true;
		 scene.services[0].repeatCount = 2;
		 scene.services[0].hasOperatingCodeStep = true;
		 scene.services[0].operatingCodeStep = 2;
	 },
		"scene.repeat.step.invalid", "services[service-1].repeat.operating_code_step"},
	{"entrance delay beyond explicit pattern", [](SceneModel& scene) {
		 scene.services[0].hasRepeat = true;
		 scene.services[0].headwaySeconds = 30.0;
		 scene.services[0].hasRepeatCount = true;
		 scene.services[0].repeatCount = 1;
		 scene.scenarios[0].entranceDelays[0].occurrence = 2;
	 },
		"scene.entrance.occurrence.out_of_horizon", "scenarios[0].entrance_delays[0].occurrence"},
	{"non-finite entrance delay", [](SceneModel& scene) {
		 scene.scenarios[0].entranceDelays[0].delaySeconds = std::numeric_limits<double>::quiet_NaN();
	 },
		"scene.delay.invalid", "scenarios[0].entrance_delays[0].delay_seconds"},
	{"entrance delay station outside service stops", [](SceneModel& scene) {
		 scene.stations.push_back({"station-3", "Unused", false, 0.0, {}});
		 scene.scenarios[0].entranceDelays[0].stationId = "station-3";
	 },
		"scene.entrance.station", "scenarios[0].entrance_delays[0].station"},
	{"entrance delay stop without departure", [](SceneModel& scene) {
		 scene.scenarios[0].entranceDelays[0].stationId = "station-2";
	 },
		"scene.entrance.timetable", "scenarios[0].entrance_delays[0].station"},
	{"conflicting entrance delays", [](SceneModel& scene) {
		 scene.scenarios[0].entranceDelays.push_back({"service-1", 1, "station-1", 20.0});
	 },
		"scene.entrance.conflict", "scenarios[0].entrance_delays[1].delay_seconds"},
	{"measure unknown service", [](SceneModel& scene) {
		 scene.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-x", false, 1, 300.0, ""});
	 },
		"scene.ref.unresolved", "scenarios[0].measures[0].service"},
	{"measure occurrence beyond repeat range", [](SceneModel& scene) {
		 scene.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-1", true, 2, 300.0, ""});
	 },
		"scene.occurrence.invalid", "scenarios[0].measures[0].occurrence"},
	{"measure station outside service stops", [](SceneModel& scene) {
		 scene.stations.push_back({"station-3", "Unused", false, 0.0, {}});
		 scene.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-1", false, 1, 300.0, "station-3"});
	 },
		"scene.measure.station", "scenarios[0].measures[0].from_station"},
	{"measure after the run", [](SceneModel& scene) {
		 scene.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-1", false, 1, 3600.0, ""});
	 },
		"scene.measure.time", "scenarios[0].measures[0].time_seconds"},
	{"connection hold measure in a scenario", [](SceneModel& scene) {
		 scene.scenarios[0].measures.push_back({"measure-1", MeasureType::HoldConnection, "service-1", false, 1, 300.0, ""});
	 },
		"scene.measure.type", "scenarios[0].measures[0].type"},
	{"duplicate measure id", [](SceneModel& scene) {
		 scene.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-1", false, 1, 300.0, ""});
		 scene.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-1", false, 1, 400.0, "station-2"});
	 },
		"scene.id.duplicate", "scenarios[0].measures[1].id"},
	{"non-finite node coordinate", [](SceneModel& scene) {
		 scene.nodes[0].xKm = std::numeric_limits<double>::quiet_NaN();
	 },
		"scene.node.coordinate.invalid", "nodes[0].x_km"},
	{"negative arc curvature", [](SceneModel& scene) {
		 scene.arcs[0].curvatureRadiusM = -1.0;
	 },
		"scene.arc.curvature.invalid", "arcs[0].curvature_radius_m"},
	{"non-positive arc speed", [](SceneModel& scene) { scene.arcs[0].speedLimitMs = 0.0; }, "scene.arc.speed.invalid", "arcs[0].speed_limit_ms"},
	{"non-positive block length", [](SceneModel& scene) { scene.blocks[0].lengthKm = 0.0; }, "scene.block.length.invalid", "blocks[0].length_km"},
	{"invalid optional connection speed", [](SceneModel& scene) {
		 scene.connections[0].hasSpeedLimit = true;
		 scene.connections[0].speedLimitMs = 0.0;
	 },
		"scene.connection.speed.invalid", "connections[0].speed_limit_ms"},
	{"arc endpoint on another track", [](SceneModel& scene) {
		 scene.tracks.push_back({"track-2"});
		 scene.nodes[1].trackId = "track-2";
	 },
		"scene.topology.track", "arcs[0].to"},
	{"arc self-loop", [](SceneModel& scene) { scene.arcs[0].toNodeId = "node-1"; }, "scene.topology.loop", "arcs[0].to"},
	{"ambiguous outgoing arc", [](SceneModel& scene) { scene.arcs[1].fromNodeId = "node-1"; }, "scene.topology.ambiguous", "tracks[0].nodes"},
	{"disconnected node", [](SceneModel& scene) {
		 scene.nodes.push_back({"node-4", "track-1", 3.0, 0.0});
	 },
		"scene.topology.disconnected", "tracks[0].nodes"},
	{"descending chain order", [](SceneModel& scene) { scene.nodes[1].xKm = -1.0; }, "scene.topology.order", "arcs[0].to", kOrderMessage, kOrderFix},
	{"empty tracks", [](SceneModel& scene) { scene.tracks.clear(); }, "scene.topology.tracks.none"},
	{"empty nodes", [](SceneModel& scene) { scene.nodes.clear(); }, "scene.topology.nodes.none"},
	{"empty arcs", [](SceneModel& scene) { scene.arcs.clear(); }, "scene.topology.arcs.none"},
	{"empty blocks", [](SceneModel& scene) { scene.blocks.clear(); }, "scene.topology.blocks.none"},
	{"empty routes", [](SceneModel& scene) { scene.routes.clear(); }, "scene.routes.none"},
	{"unbound platform", [](SceneModel& scene) {
		 scene.stations[0].platforms[0].nodeIds.clear();
	 },
		"scene.platform.nodes.none", "stations[0].platforms[0].nodes"},
	{"unanchored station", [](SceneModel& scene) { scene.stations[0].platforms.clear(); }, "scene.station.anchor.missing", "stations[0]"},
	{"non-finite station position", [](SceneModel& scene) {
		 scene.stations[0].hasPosition = true;
		 scene.stations[0].positionKm = std::numeric_limits<double>::quiet_NaN();
	 },
		"scene.station.position.invalid", "stations[0].position_km"},
	{"station area that ends at its start", [](SceneModel& scene) {
		 scene.stations[0].hasArea = true;
		 scene.stations[0].areaStartKm = 0.5;
		 scene.stations[0].areaEndKm = 0.5;
	 },
		"scene.station.area.invalid", "stations[0].area_start_km"},
	{"non-finite station area", [](SceneModel& scene) {
		 scene.stations[0].hasArea = true;
		 scene.stations[0].areaEndKm = std::numeric_limits<double>::infinity();
	 },
		"scene.station.area.invalid", "stations[0].area_start_km"},
	{"conflicting platform node", [](SceneModel& scene) {
		 scene.stations[1].platforms[0].nodeIds = {"node-1"};
	 },
		"scene.platform.node.conflict", "stations[1].platforms[0].nodes[0]"},
	{"platform outside service route", [](SceneModel& scene) {
		 scene.tracks.push_back({"track-2"});
		 scene.nodes.push_back({"node-4", "track-2", 0.0, 1.0});
		 scene.nodes.push_back({"node-5", "track-2", 1.0, 1.0});
		 scene.arcs.push_back({"arc-3", "track-2", "node-4", "node-5", 0.0, 0.0, 35.0});
		 scene.blocks.push_back({"block-3", "track-2", 1.0});
		 scene.stations[1].platforms[0].nodeIds = {"node-5"};
	 },
		"scene.ref.platform.route", "services[service-1].stops[1].platform"},
	{"platform outside composite switch route", [](SceneModel& scene) {
		 scene.tracks = {{"track-A"}, {"track-B"}};
		 scene.nodes = {
			 {"a-0", "track-A", 0.0, 0.0}, {"a-05", "track-A", 0.5, 0.0},
			 {"a-2", "track-A", 2.0, 0.0}, {"b-0", "track-B", 0.0, 1.0},
			 {"b-15", "track-B", 1.5, 1.0}, {"b-2", "track-B", 2.0, 1.0}};
		 scene.arcs = {
			 {"a-1", "track-A", "a-0", "a-05", 0.0, 0.0, 40.0},
			 {"a-2", "track-A", "a-05", "a-2", 0.0, 0.0, 40.0},
			 {"b-1", "track-B", "b-0", "b-15", 0.0, 0.0, 40.0},
			 {"b-2", "track-B", "b-15", "b-2", 0.0, 0.0, 40.0}};
		 scene.blocks = {{"A", "track-A", 2.0}, {"B", "track-B", 2.0}};
		 scene.connections = {{"switch", "a-05", "b-15", false, 0.0}};
		 scene.stations[0].platforms[0].nodeIds = {"a-0"};
		 scene.stations[1].platforms[0].nodeIds = {"a-2"};
		 scene.routes[0].blocks = {"@A@-0.500000/@B@-1.500000"};
	 },
		"scene.ref.platform.route", "services[service-1].stops[1].platform"},
	{"unknown route block", [](SceneModel& scene) { scene.routes[0].blocks[0] = "missing-block"; }, "scene.ref.unresolved"},
	{"unknown default scenario", [](SceneModel& scene) { scene.defaultScenarioId = "missing"; }, "scene.ref.unresolved"},
	{"discontinuous passenger leg", [](SceneModel& scene) {
		 scene.passengers[0].journeys[0].legs[0].destinationStationId = "station-1";
	 },
		"scene.passenger.continuity"},
	{"empty passenger name", [](SceneModel& scene) { scene.passengers[0].name = ""; }, "scene.passenger.name", "passengers[0].name", "Passenger name must not be empty"},
	{"tab in a passenger name", [](SceneModel& scene) { scene.passengers[0].name = "Marie\tLe Goff"; }, "scene.passenger.name", "passengers[0].name", "Passenger name must not hold a tab or a line break"},
	{"line break in a passenger name", [](SceneModel& scene) { scene.passengers[0].name = "Marie\nLe Goff"; }, "scene.passenger.name", "passengers[0].name", "Passenger name must not hold a tab or a line break"},
};

// completeScene() with service-2, which leaves Destination at 800 s back to Origin on the reversed route-2, and the connection
// turn-1 by which service-1 continues as service-2 at Destination.
static SceneModel connectedScene() {
	SceneModel scene = completeScene();
	scene.routes.push_back({"route-2", {"block-2", "block-1"}, false, "", true});
	SceneService back = scene.services[0];
	back.id = "service-2";
	back.route = "route-2";
	back.stops[0].stationId = "station-2";
	back.stops[0].platformId = "platform-2";
	back.stops[0].plannedDepartureSeconds = 800.0;
	back.stops[1].stationId = "station-1";
	back.stops[1].platformId = "platform-1";
	back.stops[1].plannedArrivalSeconds = 900.0;
	scene.services.push_back(back);
	scene.rollingStockConnections.push_back({"turn-1", "service-1", "service-2", "station-2"});
	return scene;
}

/// connectedScene() with station-3 beyond station-2, where service-1 now ends and service-2 starts, and the short turn turn of
/// service-1 at station-2, its stop in the middle, into service-2, which calls there too.
static SceneModel shortTurnScene() {
	SceneModel scene = connectedScene();
	scene.rollingStockConnections.clear();
	scene.nodes.push_back({"node-4", "track-1", 3.0, 0.0});
	scene.arcs.push_back({"arc-3", "track-1", "node-3", "node-4", 0.0, 0.0, 40.0});
	scene.blocks.push_back({"block-3", "track-1", 1.0});
	scene.signallingAreas[0].endKm = 3.0;
	SceneStation terminus;
	terminus.id = "station-3";
	terminus.platforms.push_back({"platform-3", {"node-4"}});
	scene.stations.push_back(terminus);
	scene.routes[0].blocks.push_back("block-3");
	scene.routes[1].blocks.insert(scene.routes[1].blocks.begin(), "block-3");
	SceneStop last = scene.services[0].stops.back();
	last.stationId = "station-3";
	last.platformId = "platform-3";
	last.plannedArrivalSeconds = 300.0;
	scene.services[0].stops[1].hasPlannedDeparture = true;
	scene.services[0].stops[1].plannedDepartureSeconds = 220.0;
	scene.services[0].stops.push_back(last);
	SceneStop first = scene.services[1].stops.front();
	first.stationId = "station-3";
	first.platformId = "platform-3";
	first.plannedDepartureSeconds = 700.0;
	scene.services[1].stops.insert(scene.services[1].stops.begin(), first);
	scene.trainUnits[0].physical.length_m = 50.0;
	scene.scenarios[0].measures.push_back({"turn", MeasureType::ShortTurn, "service-1", true, 1, 150.0, "station-2", "service-2", 1});
	return scene;
}

// A change to connectedScene() and the error that it gives.
struct ConnectionFailure {
	const char* name;
	void (*change)(SceneModel&);
	const char* code;
	const char* path;
};

static const ConnectionFailure kConnectionFailures[] = {
	{"nonpositive part without links", [](SceneModel& scene) { scene.rollingStockConnections[0].hasPart = true; scene.rollingStockConnections[0].occurrences = {0}; }, "scene.connection.part", "rolling_stock_connections[0].part"},

	{"part on turnaround", [](SceneModel& scene) { scene.rollingStockConnections[0].hasPart = true; scene.rollingStockConnections[0].part = 1; }, "scene.connection.part", "rolling_stock_connections[0].part"},
	{"negative split time", [](SceneModel& scene) { scene.settings.defaultSplitSeconds = -1; }, "scene.split.invalid", "simulation_settings.default_split_seconds"},
	{"split time above a day", [](SceneModel& scene) { scene.settings.defaultSplitSeconds = 86401; }, "scene.split.invalid", "simulation_settings.default_split_seconds"},
	{"negative join time", [](SceneModel& scene) { scene.settings.defaultJoinSeconds = -1; }, "scene.join.invalid", "simulation_settings.default_join_seconds"},
	{"join time above a day", [](SceneModel& scene) { scene.settings.defaultJoinSeconds = 86401; }, "scene.join.invalid", "simulation_settings.default_join_seconds"},

	{"duplicate id", [](SceneModel& scene) { scene.rollingStockConnections.push_back(scene.rollingStockConnections[0]); }, "scene.id.duplicate",
		"rolling_stock_connections[1].id"},
	{"unknown arriving service", [](SceneModel& scene) { scene.rollingStockConnections[0].fromServiceId = "service-x"; }, "scene.ref.unresolved",
		"rolling_stock_connections[0].from_service"},
	{"no leaving service", [](SceneModel& scene) { scene.rollingStockConnections[0].toServiceId.clear(); }, "scene.ref.unresolved",
		"rolling_stock_connections[0].to_service"},
	{"unknown station", [](SceneModel& scene) { scene.rollingStockConnections[0].stationId = "station-x"; }, "scene.ref.unresolved",
		"rolling_stock_connections[0].station"},
	{"station not the last stop", [](SceneModel& scene) { scene.rollingStockConnections[0].stationId = "station-1"; }, "scene.connection.station",
		"rolling_stock_connections[0].station"},
	{"other composition", [](SceneModel& scene) {
		 scene.compositions.push_back({"composition-2", {"unit-1", "unit-1"}});
		 scene.services[1].composition = "composition-2";
	 },
		"scene.connection.composition", "rolling_stock_connections[0].to_service"},
	{"turnaround below 0", [](SceneModel& scene) {
		 scene.rollingStockConnections[0].hasMinTurnaround = true;
		 scene.rollingStockConnections[0].minTurnaroundSeconds = -1;
	 },
		"scene.connection.turnaround", "rolling_stock_connections[0].min_turnaround_seconds"},
	{"occurrence 0", [](SceneModel& scene) { scene.rollingStockConnections[0].occurrences = {0}; }, "scene.occurrence.invalid", "rolling_stock_connections[0].occurrences[0]"},
	{"occurrence that the arriving service does not have", [](SceneModel& scene) { scene.rollingStockConnections[0].occurrences = {2}; }, "scene.occurrence.invalid", "rolling_stock_connections[0].occurrences[0]"},
	{"offset past the leaving service", [](SceneModel& scene) {
		 scene.rollingStockConnections[0].occurrences = {1};
		 scene.rollingStockConnections[0].occurrenceOffset = 1;
	 },
		"scene.occurrence.invalid", "rolling_stock_connections[0].occurrences[0]"},
	{"same occurrence of one service", [](SceneModel& scene) { scene.rollingStockConnections[0].toServiceId = "service-1"; }, "scene.connection.self", "rolling_stock_connections[0].occurrence_offset"},
	{"two successors", [](SceneModel& scene) {
		 scene.services.push_back(scene.services[1]);
		 scene.services.back().id = "service-3";
		 scene.rollingStockConnections.push_back({"turn-2", "service-1", "service-3", "station-2"});
	 },
		"scene.connection.successor", "rolling_stock_connections[1]"},
	{"two predecessors", [](SceneModel& scene) {
		 scene.services.push_back(scene.services[0]);
		 scene.services.back().id = "service-3";
		 scene.rollingStockConnections.push_back({"turn-2", "service-3", "service-2", "station-2"});
	 },
		"scene.connection.predecessor", "rolling_stock_connections[1]"},
	{"cycle", [](SceneModel& scene) { scene.rollingStockConnections.push_back({"turn-2", "service-2", "service-1", "station-1"}); }, "scene.connection.cycle", "rolling_stock_connections"},
	{"default turnaround above a day", [](SceneModel& scene) { scene.settings.defaultTurnaroundSeconds = kMaxTurnaroundSeconds + 1; }, "scene.turnaround.invalid", "simulation_settings.default_turnaround_seconds"},
};

// connectedScene() without its rolling stock connection, and with transfer connection t1 in which service-2 waits at station-2,
// where it leaves at 800 s, for service-1, which arrives there at 200 s.
static SceneModel transferScene() {
	SceneModel scene = connectedScene();
	scene.rollingStockConnections.clear();
	scene.transferConnections.push_back({"t1", "service-1", "service-2", "station-2"});
	return scene;
}

// A change to transferScene() and the error that it gives.
static const ConnectionFailure kTransferFailures[] = {
	{"duplicate id", [](SceneModel& scene) { scene.transferConnections.push_back(scene.transferConnections[0]); }, "scene.id.duplicate",
		"transfer_connections[1].id"},
	{"unknown feeder", [](SceneModel& scene) { scene.transferConnections[0].fromServiceId = "service-x"; }, "scene.ref.unresolved",
		"transfer_connections[0].from_service"},
	{"no connecting service", [](SceneModel& scene) { scene.transferConnections[0].toServiceId.clear(); }, "scene.ref.unresolved",
		"transfer_connections[0].to_service"},
	{"unknown station", [](SceneModel& scene) { scene.transferConnections[0].stationId = "station-x"; }, "scene.ref.unresolved",
		"transfer_connections[0].station"},
	{"no service calls at the station",
		[](SceneModel& scene) {
			SceneStation other;
			other.id = "station-3";
			scene.stations.push_back(other);
			scene.transferConnections[0].stationId = "station-3";
		},
		"scene.transfer.station", "transfer_connections[0].station"},
	{"feeder starts there",
		[](SceneModel& scene) {
			SceneService onward = scene.services[1];
			onward.id = "service-3";
			scene.services.push_back(onward);
			scene.transferConnections[0].fromServiceId = "service-2";
			scene.transferConnections[0].toServiceId = "service-3";
		},
		"scene.transfer.station", "transfer_connections[0].station"},
	{"waits for itself", [](SceneModel& scene) { scene.transferConnections[0].fromServiceId = "service-2"; }, "scene.transfer.same_train",
		"transfer_connections[0].from_service"},
	{"connecting service ends there",
		[](SceneModel& scene) {
			scene.transferConnections[0].fromServiceId = "service-2";
			scene.transferConnections[0].toServiceId = "service-1";
		},
		"scene.transfer.station", "transfer_connections[0].station"},
	{"standby service", [](SceneModel& scene) { scene.services[1].standby = true; }, "scene.transfer.standby",
		"transfer_connections[0].to_service"},
	{"max wait above an hour",
		[](SceneModel& scene) {
			scene.transferConnections[0].hasMaxWait = true;
			scene.transferConnections[0].maxWaitSeconds = kMaxConnectionHoldMaxSeconds + 1;
		},
		"scene.transfer.max_wait", "transfer_connections[0].max_wait_seconds"},
	{"occurrence 0", [](SceneModel& scene) { scene.transferConnections[0].occurrences = {0}; }, "scene.occurrence.invalid",
		"transfer_connections[0].occurrences[0]"},
	{"occurrence that the connecting service does not have", [](SceneModel& scene) { scene.transferConnections[0].occurrences = {2}; },
		"scene.occurrence.invalid", "transfer_connections[0].occurrences[0]"},
	{"offset beyond the feeder",
		[](SceneModel& scene) {
			scene.transferConnections[0].occurrences = {1};
			scene.transferConnections[0].occurrenceOffset = 1;
		},
		"scene.occurrence.invalid", "transfer_connections[0].occurrences[0]"},
};

class TestSceneValidator : public QObject {
	Q_OBJECT

private slots:
	/// Standby starts at the turn, is referenced by a short turn and cannot take fixed connections or passenger legs.
	void standbyServicesValidate();
	/// Services name a listed variant, variants replace regular services, and no passenger leg rides a variant service.
	void timetableVariantsValidate();
	/// A timetable switch names a variant of the case, ends after it starts, is announced no later than it starts and does not overlap
	/// another switch of its scenario.
	void timetableSwitchesValidate();
	/// A transition rule names a train of a replaced service that leaves before the switch, once, a later stop of it or next, and
	/// optionally a train of the variant that starts at that station in the window, which no other rule continues as.
	void timetableTransitionsValidate();
	/// Provides split/join error mutations with their diagnostic paths.
	void splitJoinErrors_data();
	/// Rejects invalid parts, shapes, compositions and branching cycles.
	void splitJoinErrors();
	/// Checks ordered composition concatenation, identical units, warnings and shared times.
	void splitJoinCompositionsAndOrder();
	void completeSceneValidates();
	void measuresValidate();
	void shortTurnsValidate();
	void shortTurnErrors_data();
	void shortTurnErrors();
	void rollingStockConnectionsValidate();
	void rollingStockConnectionErrors_data();
	void rollingStockConnectionErrors();
	void rollingStockConnectionWarnings();
	/// A transfer connection between two services that call at its station is valid, and so is its own max wait.
	void transferConnectionsValidate();
	void transferConnectionErrors_data();
	/// Each error of kTransferFailures.
	void transferConnectionErrors();
	/// A feeder planned at the station at or after the departure of the connecting train is a warning.
	void transferConnectionOrderWarning();
	/// A feeder without a planned arrival at the station is waited for only once it arrives, which is a warning.
	void transferConnectionArrivalWarning();
	void runnableValidationNeedsTrains();
	void acceptsValidServiceColour_data();
	void acceptsValidServiceColour();
	void warnsAboutInvalidServiceColour_data();
	void warnsAboutInvalidServiceColour();
	void parsesColourChannels();
	void rejectsMalformedColourText_data();
	void rejectsMalformedColourText();
	void looksUpServiceColour();
	void ordersTimetableEvents();
	void keepsShortDwellWindowAdvisory();
	void checksStationMinimumDwell();
	void warnsWhenPlannedStopIsShorterThanStationMinimum();
	void rejectsInvalidTimes_data();
	void rejectsInvalidTimes();
	void ignoresNegativeOffRouteContext();
	void stopsOverrideThroughFlag();
	void makesSafeOutputComponent_data();
	void makesSafeOutputComponent();
	void rejectsUnsafeSceneNames();
	void limitsTimetableStops();
	void limitsExpandedTrains();
	void rejectsNonFinitePlatformLength();
	void rejectsNonPositivePlatformWidth();
	void needsUsablePlatformCapacity();
	void platformHoldsAtLeastOnePassenger();
	void defaultPlatformHoldsAbout99Passengers();
	void rejectsNonFinitePassengerWindow();
	void limitsPassengerTransfers();
	void limitsPassengerWalkingTime();
	void limitsPassengerLateThreshold();
	void limitsConnectionHoldSettings();
	void limitsPassengerNoRouteWait();
	void limitsPassengerMass();
	void warnsAboutDemandWithoutService();
	void limitsRouteChoiceWeights();
	void validatesPassengerDemandArrivals();
	/// The kind of safety margin is one of its four keys, and each number of a kind stays within its range.
	void validatesSafetyMargin();
	/// The emergency deceleration of a unit is not below its service deceleration, and its control delay is from 0 to 60 s.
	void validatesEmergencyDecelerationAndControlDelay();
	void validatesScenarioSignalling();
	void validatesPassengerHistory();
	void checksPassengerDwellSettings();
	void limitsVirtualCouplingSettings_data();
	void limitsVirtualCouplingSettings();
	/// Valid and invalid dwell control settings.
	void limitsDwellControlSettings_data();
	/// Checks the diagnostic for each setting.
	void limitsDwellControlSettings();
	void rejectsUnknownVirtualCouplingService();
	void rejectsUnknownDwellControlIds();
	void limitsPassengerCapacity();
	void legDestinationIsStopOfService();
	void rejectsReversePassengerLeg();
	void acceptsJourneyWithoutLegs();
	void warnsAboutArrivalWindowBeforeDeparture();
	void warnsAboutLegLeavingBeforePreviousArrives();
	void resolvesRepeatedServiceStations();
	void derivesSectionInventory();
	void doesNotResolveDuplicateBaseIds();
	void rejectsDisconnectedRouteOrder();
	void resolvesStopsOnReversedRoute();
	void rejectsDirectionChange();
	void rejectsMarkedForwardRoute_data();
	void rejectsMarkedForwardRoute();
	void rejectsMarkedOneSectionRoute();
	void skipsDirectionOfUnresolvedMarkedRoute();
	void joinsConnectionDerivedSections();
	void sharesLegacySectionTokenMatching();
	void rejectsWrongSwitchBranch();
	void rejectsLegacyWrongBranchFork();
	void rejectsLegacyDerivedReversal();
	void rejectsLegacyRegionalUTurn();
	void reportsCrossRegionJumps();
	void reportsUnboundSignal();
	void rejectsMalformedSignalBinding();
	void acceptsBlockSignalFailureTarget();
	void rejectsAmbiguousSignalFailureTarget();
	void validatesNetworkAndTrackAreas();
	void rejectsDuplicateAreaIds();
	void rejectsAreaRangeThatDoesNotIncrease();
	void rangeErrorNamesTrackWithoutBlocks();
	void rangeErrorGivesExtentOfTrack();
	void rejectsAreaLevelAboveFive();
	void resolvesAreaTrack();
	void allowsOverlapWithoutSharedSection();
	void rejectsConflictingNetworkAreas();
	void rejectsConflictingTrackAreas();
	void rejectsConflictOnDerivedSection();
	void measuresBlockExtent();
	void warnsAboutRouteSectionsWithoutArea();
	void partialAreaNamesUncoveredSections();
	void trackAreaCoversDerivedSection();
	void skipsSectionsOnNoRoute();
	void sceneWithoutRoutesHasNoLevelWarning();
	void levelWarningIgnoresRouteDirection();
	void levelWarningFollowsAreaEdges();
	void reportsConflictOncePerPair();
	void namesTheOneConflictingSection();
	void agreeingOrSeparateAreasDoNotConflict();
	void sameLevelOverlapDoesNotConflict();
	void warnsAboutAreaEndInsideSection();
	void warnsAboutAreaStartInsideSection();
	void warnsAboutEachCuttingEdge();
	void skipsCutSectionOnNoRoute();
	void alignedAreaEdgeGivesNoSplitWarning_data();
	void alignedAreaEdgeGivesNoSplitWarning();
	void oneWarningNamesSectionsOfOtherTracks();
	void warnsAboutAreaOutsideNetwork();
	void areaInsideOneSectionIsEmpty();
	void emptyTrackAreaGivesExtentOfTrack();
	void invalidAreasGetNoEmptyOrSplitWarning();
	void correctSceneGetsNoAreaWarning_data();
	void correctSceneGetsNoAreaWarning();
	void fixWithoutAreasGivesNetworkRange();
	void namesAreaBeforeStretch();
	void namesBothAreasAroundStretch();
	void givesEachTrackItsOwnStretch();
	void namesAreaInsideStretch();
	void listsSeparateStretchesOfTrack();
	void namesSignallingLevels_data();
	void namesSignallingLevels();
	void describesSignallingLevels();
	void numbersSignallingLevels_data();
	void numbersSignallingLevels();
	void acceptsLevelsZeroToFive_data();
	void acceptsLevelsZeroToFive();
	void rejectsLevelsOutsideZeroToFive_data();
	void rejectsLevelsOutsideZeroToFive();
	void fixedBlockLevels_data();
	void fixedBlockLevels();
	void movingBlockLevels_data();
	void movingBlockLevels();
	void levelsOutsideZeroToFiveHaveNoKind_data();
	void levelsOutsideZeroToFiveHaveNoKind();
	void storesUnsetLevel();
	void acceptsAreaOfLevelFive();
	void rejectsAreaOfLevelMinusOne();
	void invalidLevelAreaIsNotEmpty();
	void areaWithoutSystemHasOwnMessage();
	void otherInvalidLevelKeepsLevelMessage();
	void networkAreaDecidesItsSections();
	void trackAreaOverridesNetworkArea();
	void listsConflictsInAreaOrder();
	void firstOfAgreeingAreasDecides();
	void areaEdgesNameCutSections();
	void areaEdgesFollowTolerance();
	void unusableAreasTakeNoPart();
	void areaWithoutSystemTakesNoPart();
	void countsRouteSectionsOfArea();
	void restrictionActsAtEveryLevel_data();
	void restrictionActsAtEveryLevel();
	void warnsAboutRestrictionWithoutLevel();
	void warnsAboutSteepDescent();
	void countsSteepGradientWarnings_data();
	void countsSteepGradientWarnings();
	void reversedRouteTurnsAscentIntoDescent();
	void reversedRouteTurnsDescentIntoAscent();
	void servicesOfOneCompositionShareWarning();
	void judgesEachCompositionOnItsOwnLimit();
	void skipsGradientOfUnknownComposition();
	void skipsGradientOfUnresolvedRoute();
	void boundsPhysicalValues_data();
	void boundsPhysicalValues();
	void boundsTractionValues_data();
	void boundsTractionValues();
	void namesAtMostFiveSectionsOfLongRoute();
	void acceptsTrackOfManyNodes();
	void acceptsSceneOfManySections();
	void suggestsNegativeChainage();
	void conflictingSectionHasNoLevelWarning();
	void rejectsBrokenScene_data();
	void rejectsBrokenScene();
	void rejectsReservedSlashInBlockId();
	void reducedBreakdownMayOmitEnd();
	void durationOverrideAppliesToOccurrences();
	void fullHoldBreakdownNeedsEnd();
	void breakdownOccurrenceMustBePositive();
	void breakdownOccurrenceMustBeInRepeatRange();
	void reducedBreakdownSpeedMustBePositive();
	void breakdownEndMustFollowStart();
	void signalFailureRejectsBreakdownFields();
	void breakdownEndAtStationRules();
	void expandsRepeatedService();
	void namesOccurrencesWithoutStep();
	void allowsNegativeArcGradient();
	void keepsCoordinateTolerance();
	void rejectsBlockLayoutOverflow();
	void warnsAboutClippedFinalBlock();
	void enforcesBlockArcCapacity();
	void rejectsDerivedSectionIdCollision();
	void rejectsRuntimeBlockIdCollision();
	void enforcesRouteTokenCapacity();
	void enforcesEndpointFanout();
	void enforcesDependencyFanout();
	void validatesCompositeRouteEntries();
	void countsOccurrencesInWindow();
	void validatesHistoricalFixture();
	void reportsMissingSceneDirectory();
	void formatsDialogText();
	void namesIncompleteEntries();
	void validatesTrackClosure();
	void validatesSpeedRestriction();
};

/// A split with distinct units, or its mirror join, at station-2.
static SceneModel splitJoinScene(bool join) {
	SceneModel scene = connectedScene();
	SceneTrainUnit second = scene.trainUnits[0];
	second.id = "unit-2";
	scene.trainUnits.push_back(second);
	scene.compositions.push_back({"rear", {"unit-2"}});
	scene.compositions.push_back({"whole", {"unit-1", "unit-2"}});
	SceneService rear = scene.services[join ? 0 : 1];
	rear.id = "service-3";
	rear.composition = "rear";
	scene.services.push_back(rear);
	scene.services[join ? 1 : 0].composition = "whole";
	scene.rollingStockConnections.push_back({"part-2", join ? "service-3" : "service-1", join ? "service-2" : "service-3", "station-2"});
	for (std::size_t index = 0; index < scene.rollingStockConnections.size(); ++index) {
		auto& connection = scene.rollingStockConnections[index];
		connection.hasPart = true;
		connection.part = static_cast<int>(index + 1);
	}
	return scene;
}

/// Component errors identify the connection field that needs repair.
static const ConnectionFailure kPartFailures[] = {
	{"same leaving train twice", [](SceneModel& scene) {
		 scene.compositions.back().units = {"unit-1", "unit-1", "unit-2"};
		 scene.rollingStockConnections.push_back(scene.rollingStockConnections[0]);
		 scene.rollingStockConnections.back().id = "duplicate";
		 scene.rollingStockConnections.back().part = 2;
		 scene.rollingStockConnections[1].part = 3;
	 },
		"scene.connection.part", "rolling_stock_connections[1].part"},

	{"missing part", [](SceneModel& scene) { scene.rollingStockConnections[1].hasPart = false; }, "scene.connection.part", "rolling_stock_connections[1].part"},
	{"zero part", [](SceneModel& scene) { scene.rollingStockConnections[1].part = 0; }, "scene.connection.part", "rolling_stock_connections[1].part"},
	{"negative part", [](SceneModel& scene) { scene.rollingStockConnections[1].part = -1; }, "scene.connection.part", "rolling_stock_connections[1].part"},
	{"duplicate part", [](SceneModel& scene) { scene.rollingStockConnections[1].part = 1; }, "scene.connection.part", "rolling_stock_connections[1].part"},
	{"gap in parts", [](SceneModel& scene) { scene.rollingStockConnections[1].part = 3; }, "scene.connection.part", "rolling_stock_connections[1].part"},
	{"many to many", [](SceneModel& scene) { scene.rollingStockConnections.push_back({"extra", "service-3", "service-2", "station-2"}); }, "scene.connection.shape", "rolling_stock_connections"},
	{"wrong rear units", [](SceneModel& scene) { scene.services[2].composition = scene.services[1].composition; }, "scene.connection.composition", "rolling_stock_connections[1].to_service"},
	{"reversed part order", [](SceneModel& scene) { scene.rollingStockConnections[0].part = 2; scene.rollingStockConnections[1].part = 1; }, "scene.connection.composition", "rolling_stock_connections[1].to_service"},
	{"missing units", [](SceneModel& scene) { scene.compositions.back().units.push_back("unit-1"); }, "scene.connection.composition", "rolling_stock_connections[1].to_service"},
	{"cycle through split", [](SceneModel& scene) { scene.rollingStockConnections.push_back({"back", "service-2", "service-1", "station-1"}); }, "scene.connection.cycle", "rolling_stock_connections"},
};

void TestSceneValidator::splitJoinErrors_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(std::size(kPartFailures)); ++index)
		QTest::newRow(kPartFailures[index].name) << index;
}

void TestSceneValidator::splitJoinErrors() {
	QFETCH(int, index);
	SceneModel scene = splitJoinScene(false);
	const auto& failure = kPartFailures[index];
	failure.change(scene);
	QVERIFY2(hasCodeAndPath(validateScene(scene), failure.code, failure.path), failure.name);
}

void TestSceneValidator::splitJoinCompositionsAndOrder() {
	SceneModel mixed = splitJoinScene(false);
	for (auto& service : mixed.services) {
		service.hasRepeat = true;
		service.hasRepeatCount = true;
		service.repeatCount = 2;
		service.headwaySeconds = 1000;
	}
	mixed.rollingStockConnections[1].occurrences = {2};
	QVERIFY(hasCodeAndPath(validateScene(mixed), "scene.connection.composition", "rolling_stock_connections[0].to_service"));

	for (const bool join : {false, true}) {
		SceneModel scene = splitJoinScene(join);
		QVERIFY2(validateRunnableScene(scene).empty(), "front-first parts concatenate to the whole train");
		// Identical units still need explicit part positions and remain valid.
		scene.compositions.back().units = {"unit-1", "unit-1"};
		scene.services[2].composition = scene.services[join ? 0 : 1].composition;
		QVERIFY2(validateRunnableScene(scene).empty(), "[U, U] splits into [U] and [U], and joins back");
		scene.services[2].composition = "rear";
		const auto wrong = validateScene(scene);
		QVERIFY(hasCodeAndPath(wrong, "scene.connection.composition", join ? "rolling_stock_connections[1].from_service" : "rolling_stock_connections[1].to_service"));
		scene = splitJoinScene(join);
		// These routes reverse, so part 1 is the rear part in physical arrival or departure order.
		if (join) {
			scene.services[2].stops.back().plannedArrivalSeconds = scene.services[0].stops.back().plannedArrivalSeconds + 1;
		} else {
			scene.services[2].stops.front().plannedDepartureSeconds = scene.services[1].stops.front().plannedDepartureSeconds + 1;
		}
		const auto diagnostics = validateScene(scene);
		const char* const code = join ? "scene.connection.join_order" : "scene.connection.split_order";
		QVERIFY(hasCodeAndSeverity(diagnostics, code, SceneSeverity::Warning));
		const auto* orderWarning = findCode(diagnostics, code);
		if (orderWarning == nullptr)
			QFAIL("The planned order warning is missing");
		QCOMPARE(orderWarning->path, std::string("rolling_stock_connections[0].part"));
		QVERIFY(!hasErrors(diagnostics));
		// With three reversing parts, blaming follows physical order rather than part number order:
		// part 3 is first, part 2 second, and part 1 is planned ahead of part 2.
		scene = splitJoinScene(join);
		scene.trainUnits.push_back(scene.trainUnits[0]);
		scene.trainUnits.back().id = "unit-3";
		scene.compositions.push_back({"tail", {"unit-3"}});
		scene.compositions[scene.compositions.size() - 2].units = {"unit-1", "unit-2", "unit-3"};
		SceneService third = scene.services[join ? 0 : 1];
		third.id = "service-4";
		third.composition = "tail";
		scene.services.push_back(third);
		scene.rollingStockConnections.push_back({"part-3", join ? "service-4" : "service-1", join ? "service-2" : "service-4", "station-2"});
		scene.rollingStockConnections.back().hasPart = true;
		scene.rollingStockConnections.back().part = 3;
		if (join) {
			scene.services[3].stops.back().plannedArrivalSeconds = 190.0;
			scene.services[2].stops.back().plannedArrivalSeconds = 205.0;
			scene.services[0].stops.back().plannedArrivalSeconds = 200.0;
		} else {
			scene.services[3].stops.front().plannedDepartureSeconds = 790.0;
			scene.services[2].stops.front().plannedDepartureSeconds = 805.0;
			scene.services[1].stops.front().plannedDepartureSeconds = 800.0;
		}
		const auto threeDiagnostics = validateScene(scene);
		const auto* threeWarning = findCode(threeDiagnostics, code);
		if (threeWarning == nullptr)
			QFAIL("The three-part reversing order warning is missing");
		QCOMPARE(threeWarning->path, std::string("rolling_stock_connections[0].part"));
		QVERIFY(!hasErrors(threeDiagnostics));
		// Same-direction split or join still blames part 2 (connections[1]) when planned ahead of part 1.
		scene = splitJoinScene(join);
		scene.nodes.push_back({"node-4", "track-1", 3.0, 0.0});
		scene.arcs.push_back({"arc-3", "track-1", "node-3", "node-4", 0.0, 0.0, 40.0});
		scene.blocks.push_back({"block-3", "track-1", 1.0});
		scene.signallingAreas[0].endKm = 3.0;
		SceneStation terminus;
		terminus.id = "station-3";
		terminus.platforms.push_back({"platform-3", {"node-4"}});
		scene.stations.push_back(terminus);
		scene.routes[1].blocks = {"block-2", "block-3"};
		scene.routes[1].reversed = false;
		for (SceneService& service : scene.services)
			if (service.route == "route-2") {
				service.stops.back().stationId = "station-3";
				service.stops.back().platformId = "platform-3";
			}
		if (join) {
			scene.services[2].stops.back().plannedArrivalSeconds = scene.services[0].stops.back().plannedArrivalSeconds - 1;
		} else {
			scene.services[2].stops.front().plannedDepartureSeconds = scene.services[1].stops.front().plannedDepartureSeconds - 1;
		}
		const auto sameDirDiagnostics = validateScene(scene);
		const auto* sameDirWarning = findCode(sameDirDiagnostics, code);
		if (sameDirWarning == nullptr)
			QFAIL("The same-direction planned order warning is missing");
		QCOMPARE(sameDirWarning->path, std::string("rolling_stock_connections[1].part"));
		QVERIFY(!hasErrors(sameDirDiagnostics));
		scene = splitJoinScene(join);
		scene.rollingStockConnections[1].hasMinTurnaround = true;
		scene.rollingStockConnections[1].minTurnaroundSeconds = 700;
		const auto shortDiagnostics = validateScene(scene);
		const auto* shortWarning = findCode(shortDiagnostics, "scene.connection.turnaround.short");
		if (shortWarning == nullptr)
			QFAIL("The shared component time must warn on the first connection too");
		QCOMPARE(shortWarning->path, std::string("rolling_stock_connections[0].min_turnaround_seconds"));
		if (join) {
			scene.services[2].stops.back().stationId = "station-1";
			QVERIFY(hasCodeAndPath(validateScene(scene), "scene.connection.station", "rolling_stock_connections[1].station"));
		}
	}
	SceneModel scene = connectedScene();
	scene.services[1].composition = "other";
	const auto diagnostics = validateScene(scene);
	const auto found = std::find_if(diagnostics.begin(), diagnostics.end(), [](const SceneDiagnostic& diagnostic) {
		return diagnostic.code == "scene.connection.composition";
	});
	QVERIFY(found != diagnostics.end());
	QCOMPARE(found->message, std::string("The two services have different compositions, but one train runs both"));
	scene = connectedScene();
	scene.rollingStockConnections.push_back(scene.rollingStockConnections[0]);
	scene.rollingStockConnections.back().id = "duplicate";
	for (const auto& diagnostic : validateScene(scene)) {
		if (diagnostic.code == "scene.connection.successor")
			QCOMPARE(diagnostic.suggestedFix, std::string("Name the occurrences of the connections so that each train continues once"));
		if (diagnostic.code == "scene.connection.predecessor")
			QCOMPARE(diagnostic.suggestedFix, std::string("Name the occurrences of the connections so that each train is formed once"));
	}
}

void TestSceneValidator::completeSceneValidates() {
	const SceneModel clean = completeScene();
	QVERIFY2(!hasCode(validateScene(clean), "scene.topology.tracks.none"),
		"semantic validation does not reject complete topology");
	QVERIFY2(validateScene(clean).empty(), "complete scene passes semantic validation");
	QVERIFY2(validateRunnableScene(clean).empty(), "complete scene passes runnable validation");
	SceneModel named = clean;
	named.passengers[0].name = "Marie Le Goff";
	QVERIFY2(validateRunnableScene(named).empty(), "a passenger name passes runnable validation");
	SceneModel withArea = clean;
	withArea.stations[0].hasArea = true;
	withArea.stations[0].areaStartKm = -0.25;
	withArea.stations[0].areaEndKm = 0.25;
	QVERIFY2(validateRunnableScene(withArea).empty(), "a station area that starts before it ends passes runnable validation");
}

void TestSceneValidator::measuresValidate() {
	SceneModel scene = completeScene();
	scene.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-1", true, 1, 0.0, ""});
	scene.scenarios[0].measures.push_back({"measure-2", MeasureType::CancelService, "service-1", false, 1, 150.0, "station-2"});
	QVERIFY2(validateRunnableScene(scene).empty(), "a complete cancellation and one from a stop of the service are valid");
}

void TestSceneValidator::shortTurnsValidate() {
	SceneModel scene = shortTurnScene();
	QVERIFY2(validateRunnableScene(scene).empty(), "a return that calls at the station and runs on");
	scene.scenarios[0].measures[0].hasTurnaroundSeconds = true;
	scene.scenarios[0].measures[0].turnaroundSeconds = 0;
	QVERIFY2(validateRunnableScene(scene).empty(), "a turnaround of 0 s");
	scene.services[1].hasRepeat = true;
	scene.services[1].headwaySeconds = 1800.0;
	scene.scenarios[0].measures[0].returnOccurrence = 3;
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.occurrence.invalid"));
	QVERIFY2(!hasCode(validateRunnableScene(scene, {}, 6000.0), "scene.occurrence.invalid"), "the third occurrence within 6000 s");
}

void TestSceneValidator::shortTurnErrors_data() {
	QTest::addColumn<int>("index");
	QTest::addColumn<QString>("code");
	QTest::addColumn<QString>("path");
	const char* const measure = "scenarios[0].measures[0].";
	QTest::newRow("no station") << 0 << "scene.ref.unresolved" << QString(measure) + "station";
	QTest::newRow("station not a stop of the train") << 1 << "scene.measure.station" << QString(measure) + "station";
	QTest::newRow("return does not call there") << 2 << "scene.measure.short_turn.return_station" << QString(measure) + "return_service";
	QTest::newRow("return ends there") << 3 << "scene.measure.short_turn.return_station" << QString(measure) + "return_service";
	QTest::newRow("unknown return") << 4 << "scene.ref.unresolved" << QString(measure) + "return_service";
	QTest::newRow("return occurrence 0") << 5 << "scene.occurrence.invalid" << QString(measure) + "return_occurrence";
	QTest::newRow("return occurrence missing") << 6 << "scene.occurrence.invalid" << QString(measure) + "return_occurrence";
	QTest::newRow("every occurrence") << 7 << "scene.occurrence.invalid" << QString(measure) + "occurrence";
	QTest::newRow("turnaround too long") << 8 << "scene.measure.short_turn.turnaround" << QString(measure) + "turnaround_seconds";
	QTest::newRow("other composition") << 9 << "scene.measure.short_turn.composition" << QString(measure) + "return_service";
	QTest::newRow("same train") << 10 << "scene.measure.short_turn.self" << QString(measure) + "return_occurrence";
}

void TestSceneValidator::shortTurnErrors() {
	QFETCH(int, index);
	QFETCH(QString, code);
	QFETCH(QString, path);
	SceneModel scene = shortTurnScene();
	SceneMeasure& measure = scene.scenarios[0].measures[0];
	switch (index) {
		case 0:
			measure.fromStationId.clear();
			break;
		case 1:
			scene.services[0].stops.erase(scene.services[0].stops.begin() + 1);
			break;
		case 2:
			scene.services[1].stops.erase(scene.services[1].stops.begin() + 1);
			break;
		case 3:
			scene.services[1].stops.pop_back();
			break;
		case 4:
			measure.returnServiceId = "unknown";
			break;
		case 5:
			measure.returnOccurrence = 0;
			break;
		case 6:
			measure.returnOccurrence = 2;
			break;
		case 7:
			measure.hasOccurrence = false;
			break;
		case 8:
			measure.hasTurnaroundSeconds = true;
			measure.turnaroundSeconds = kMaxTurnaroundSeconds + 1;
			break;
		case 9:
			scene.services[1].composition = "other";
			break;
		case 10:
			measure.returnServiceId = measure.serviceId;
			break;
		default:
			QFAIL("unknown row");
	}
	const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
	QVERIFY2(std::any_of(diagnostics.begin(), diagnostics.end(),
				 [&](const SceneDiagnostic& diagnostic) {
					 return diagnostic.code == code.toStdString() && diagnostic.path == path.toStdString()
						 && diagnostic.severity == SceneSeverity::Error;
				 }),
		qPrintable(code + " at " + path));
}

// A connection from the last stop of one service to the first stop of another of the same composition is valid, and so is one
// that names an occurrence; an occurrence of a repeated service may continue as the next occurrence of the same service.
void TestSceneValidator::rollingStockConnectionsValidate() {
	SceneModel scene = connectedScene();
	QVERIFY2(validateRunnableScene(scene).empty(), "a connection at the last stop of A and the first stop of B is valid");
	scene.rollingStockConnections[0].hasMinTurnaround = true;
	scene.rollingStockConnections[0].minTurnaroundSeconds = 0;
	scene.rollingStockConnections[0].occurrences = {1};
	QVERIFY2(validateRunnableScene(scene).empty(), "a connection that names an occurrence is valid");

	SceneModel shuttle = completeScene();
	shuttle.services[0].stops[1].stationId = "station-1";
	shuttle.services[0].stops[1].platformId = "platform-1";
	shuttle.services[0].hasRepeat = true;
	shuttle.services[0].headwaySeconds = 1800.0;
	shuttle.rollingStockConnections.push_back({"loop", "service-1", "service-1", "station-1", false, 0, {}, 1});
	for (const SceneDiagnostic& diagnostic : validateScene(shuttle))
		QVERIFY2(diagnostic.file != "services.json" || diagnostic.itemType != "rolling_stock_connection",
			(diagnostic.code + " " + diagnostic.message).c_str());
}

void TestSceneValidator::rollingStockConnectionErrors_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(std::size(kConnectionFailures)); ++index)
		QTest::newRow(kConnectionFailures[index].name) << index;
}

void TestSceneValidator::rollingStockConnectionErrors() {
	QFETCH(int, index);
	const ConnectionFailure& failure = kConnectionFailures[index];
	SceneModel scene = connectedScene();
	failure.change(scene);
	const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
	std::string found;
	for (const SceneDiagnostic& diagnostic : diagnostics)
		found += "\n" + diagnostic.code + " at " + diagnostic.path;
	QVERIFY2(hasCodeAndPath(diagnostics, failure.code, failure.path), (std::string("expected ") + failure.code + " at " + failure.path + found).c_str());
}

// A turnaround that ends after the planned departure, and an entry time that connected trains ignore, are warnings.
void TestSceneValidator::rollingStockConnectionWarnings() {
	SceneModel scene = connectedScene();
	scene.settings.defaultTurnaroundSeconds = 601;
	QVERIFY(hasCodeAndSeverity(validateRunnableScene(scene), "scene.connection.turnaround.short", SceneSeverity::Warning));
	scene.settings.defaultTurnaroundSeconds = 600;
	QVERIFY(!hasCode(validateRunnableScene(scene), "scene.connection.turnaround.short"));
	scene.services[1].hasEntryTime = true;
	scene.services[1].entryTimeSeconds = 700.0;
	const std::vector<SceneDiagnostic> diagnostics = validateRunnableScene(scene);
	QVERIFY(hasCodeAndSeverity(diagnostics, "scene.connection.entry_time", SceneSeverity::Warning));
	QVERIFY(!hasErrors(diagnostics));
}

void TestSceneValidator::transferConnectionsValidate() {
	SceneModel scene = transferScene();
	scene.transferConnections[0].hasMaxWait = true;
	scene.transferConnections[0].maxWaitSeconds = kMaxConnectionHoldMaxSeconds;
	scene.transferConnections[0].occurrences = {1};
	for (const SceneDiagnostic& diagnostic : validateRunnableScene(scene))
		QVERIFY2(diagnostic.itemType != "transfer_connection", (diagnostic.code + " " + diagnostic.message).c_str());
}

void TestSceneValidator::transferConnectionErrors_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(std::size(kTransferFailures)); ++index)
		QTest::newRow(kTransferFailures[index].name) << index;
}

void TestSceneValidator::transferConnectionErrors() {
	QFETCH(int, index);
	const ConnectionFailure& failure = kTransferFailures[index];
	SceneModel scene = transferScene();
	failure.change(scene);
	const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
	std::string found;
	for (const SceneDiagnostic& diagnostic : diagnostics)
		found += "\n" + diagnostic.code + " at " + diagnostic.path;
	QVERIFY2(hasCodeAndPath(diagnostics, failure.code, failure.path), (std::string("expected ") + failure.code + " at " + failure.path + found).c_str());
}

void TestSceneValidator::transferConnectionOrderWarning() {
	SceneModel scene = transferScene();
	scene.services[0].stops[1].plannedArrivalSeconds = 799.0;
	QVERIFY(!hasCode(validateScene(scene), "scene.transfer.order"));
	scene.services[0].stops[1].plannedArrivalSeconds = 800.0;
	const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
	const SceneDiagnostic* const warning = findCode(diagnostics, "scene.transfer.order");
	QVERIFY(warning != nullptr && warning->severity == SceneSeverity::Warning);
	QCOMPARE(warning->path, std::string("transfer_connections[0].station"));
}

void TestSceneValidator::transferConnectionArrivalWarning() {
	SceneModel scene = transferScene();
	QVERIFY(!hasCode(validateScene(scene), "scene.transfer.arrival"));
	scene.services[0].stops[1].hasPlannedArrival = false;
	const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
	const SceneDiagnostic* const warning = findCode(diagnostics, "scene.transfer.arrival");
	QVERIFY(warning != nullptr && warning->severity == SceneSeverity::Warning);
	QCOMPARE(warning->path, std::string("transfer_connections[0].station"));
	QVERIFY(!hasCode(diagnostics, "scene.transfer.order"));
}

void TestSceneValidator::runnableValidationNeedsTrains() {
	const SceneModel clean = completeScene();
	SceneModel withoutTrains = clean;
	withoutTrains.services.clear();
	withoutTrains.compositions.clear();
	withoutTrains.trainUnits.clear();
	withoutTrains.scenarios[0].entranceDelays.clear();
	withoutTrains.passengers.clear();
	QVERIFY2(!hasErrors(validateScene(withoutTrains)), "a scene without trains or services passes semantic validation");
	const auto withoutTrainsRunnable = validateRunnableScene(withoutTrains);
	// Runnable validation needs trains and services.
	QVERIFY(hasCodeAndSeverity(withoutTrainsRunnable, "scene.trains.none", SceneSeverity::Error));
	QVERIFY(hasCodeAndSeverity(withoutTrainsRunnable, "scene.services.none", SceneSeverity::Error));
}

void TestSceneValidator::acceptsValidServiceColour_data() {
	QTest::addColumn<QByteArray>("value");
	for (const char* value : {"", "#112233", "#abcdef", "#ABCDEF", "#aBc012"})
		QTest::newRow(printable(value).c_str()) << QByteArray(value);
}

void TestSceneValidator::acceptsValidServiceColour() {
	QFETCH(QByteArray, value);
	SceneModel colored = completeScene();
	colored.services[0].visualizationColor = value.toStdString();
	// Unset and valid service colours give no diagnostic.
	QVERIFY(!hasCode(validateScene(colored), "scene.service.color.invalid"));
	QVERIFY(validateScene(colored).empty());
}

void TestSceneValidator::warnsAboutInvalidServiceColour_data() {
	QTest::addColumn<QByteArray>("value");
	for (const char* value : {"#fff", "#12345g", "red", "#1234567", " #112233", "#112233 "})
		QTest::newRow(printable(value).c_str()) << QByteArray(value);
}

void TestSceneValidator::warnsAboutInvalidServiceColour() {
	QFETCH(QByteArray, value);
	SceneModel colored = completeScene();
	colored.services[0].visualizationColor = value.toStdString();
	const auto diagnostics = validateScene(colored);
	const SceneDiagnostic* invalidColor = findCode(diagnostics, "scene.service.color.invalid");
	// Invalid service colour gives one warning naming the service and field.
	QCOMPARE(diagnostics.size(), std::size_t(1));
	if (invalidColor == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(invalidColor->severity == SceneSeverity::Warning);
	QCOMPARE(invalidColor->file, "services.json");
	QCOMPARE(invalidColor->itemType, "service");
	QCOMPARE(invalidColor->itemId, "service-1");
	QCOMPARE(invalidColor->path, "services[service-1].visualization_color");
	QCOMPARE(invalidColor->relatedId, value.toStdString());
	QVERIFY(contains(invalidColor->message, "The default colour is used"));
	QVERIFY(contains(invalidColor->suggestedFix, "#3C8DD2"));
	// Invalid service colour does not block a run.
	QVERIFY(!hasErrors(diagnostics));
	QCOMPARE(validateRunnableScene(colored).size(), std::size_t(1));
}

void TestSceneValidator::parsesColourChannels() {
	int red = -1, green = -1, blue = -1;
	// Upper-case colour parses to its channels.
	QVERIFY(sceneParseVisualizationColor("#3C8DD2", &red, &green, &blue));
	QCOMPARE(red, 0x3C);
	QCOMPARE(green, 0x8D);
	QCOMPARE(blue, 0xD2);
	red = green = blue = -1;
	// Lower-case colour parses to its channels.
	QVERIFY(sceneParseVisualizationColor("#3c8dd2", &red, &green, &blue));
	QCOMPARE(red, 0x3C);
	QCOMPARE(green, 0x8D);
	QCOMPARE(blue, 0xD2);
	// Colour bounds parse without outputs too.
	QVERIFY(sceneParseVisualizationColor("#000000", &red, &green, &blue));
	QCOMPARE(red, 0);
	QCOMPARE(green, 0);
	QCOMPARE(blue, 0);
	QVERIFY(sceneParseVisualizationColor("#FFffFF", &red, &green, &blue));
	QCOMPARE(red, 255);
	QCOMPARE(green, 255);
	QCOMPARE(blue, 255);
	QVERIFY(sceneParseVisualizationColor("#112233"));
}

void TestSceneValidator::rejectsMalformedColourText_data() {
	QTest::addColumn<QByteArray>("value");
	for (const char* value : {"", "#", "#fff", "#ffff", "#fffff", "#fffffff", "#AARRGGBB", "#80112233", "112233",
			 "#11223g", "#11 233", " #112233", "#112233 ", "#112233\n", "red", "#+12233", "#-12233", "#0x1233",
			 "#12345\xB2", "#1234\xC3\xA9"})
		QTest::newRow(printable(value).c_str()) << QByteArray(value);
}

void TestSceneValidator::rejectsMalformedColourText() {
	QFETCH(QByteArray, value);
	int red = -1, green = -1, blue = -1;
	// Malformed colour text is rejected and leaves outputs unchanged.
	QVERIFY(!sceneParseVisualizationColor(value.toStdString(), &red, &green, &blue));
	QCOMPARE(red, -1);
	QCOMPARE(green, -1);
	QCOMPARE(blue, -1);
}

void TestSceneValidator::looksUpServiceColour() {
	const SceneModel clean = completeScene();
	SceneModel lookup = clean;
	lookup.services[0].visualizationColor = "#3c8dd2";
	// Service colour lookup returns the stored text, or empty for none or an unknown id.
	QCOMPARE(sceneServiceVisualizationColor(lookup, "service-1"), "#3c8dd2");
	QVERIFY(sceneServiceVisualizationColor(clean, "service-1").empty());
	QVERIFY(sceneServiceVisualizationColor(lookup, "service-9").empty());
	QVERIFY(sceneServiceVisualizationColor(lookup, "").empty());
}

void TestSceneValidator::ordersTimetableEvents() {
	const SceneModel clean = completeScene();
	SceneModel timetable = clean;
	timetable.services[0].stops[0].hasPlannedArrival = true;
	timetable.services[0].stops[0].plannedArrivalSeconds = 90.0;
	QVERIFY2(!hasErrors(validateScene(timetable)), "implicit departure entry allows origin pre-departure dwell");
	timetable.services[0].hasEntryTime = true;
	timetable.services[0].entryTimeSeconds = 100.0;
	QVERIFY2(hasCodeAndSeverity(validateScene(timetable), "scene.time.order", SceneSeverity::Error),
		"first arrival before explicit entry blocks Run");
	timetable.services[0].stops[0].plannedDepartureSeconds = 95.0;
	const auto beforeEntry = validateScene(timetable);
	// Each event before entry is diagnosed without regressing the ordering cursor.
	QCOMPARE(std::count_if(beforeEntry.begin(), beforeEntry.end(), [](const SceneDiagnostic& d) {
		return d.code == "scene.time.order";
	}),
		std::ptrdiff_t(2));
	timetable.services[0].entryTimeSeconds = 0.0;
	timetable.services[0].stops[0].hasPlannedDeparture = false;
	timetable.services[0].stops[1].plannedArrivalSeconds = 80.0;
	QVERIFY2(hasCodeAndSeverity(validateScene(timetable), "scene.time.order", SceneSeverity::Error),
		"arrival-only row constrains the next event");
}

void TestSceneValidator::keepsShortDwellWindowAdvisory() {
	SceneModel timetable = completeScene();
	timetable.services[0].stops[0].hasPlannedArrival = true;
	timetable.services[0].stops[0].plannedArrivalSeconds = 90.0;
	timetable.services[0].stops[0].dwellSeconds = 20.0;
	// Short dwell window remains advisory for historical schedules.
	QVERIFY(hasCodeAndSeverity(validateScene(timetable), "scene.dwell.exceeds_window", SceneSeverity::Warning));
	QVERIFY(!hasErrors(validateScene(timetable)));
}

// The minimum dwell of a station is 0 to 86400 s, its reason holds no control character and its exceptions name services.
void TestSceneValidator::checksStationMinimumDwell() {
	SceneModel scene = completeScene();
	SceneStation& station = scene.stations[1];
	station.hasMinimumDwell = true;
	station.minimumDwellSeconds = kMaxStationMinimumDwellSeconds;
	station.minimumDwellReason = "crew change";
	station.minimumDwellExceptServices = {"service-1"};
	QVERIFY2(!hasErrors(validateScene(scene)), "a minimum dwell of one day with a reason and an exception is valid");
	station.minimumDwellSeconds = 0;
	QVERIFY(!hasErrors(validateScene(scene)));
	for (const int invalid : {-1, kMaxStationMinimumDwellSeconds + 1}) {
		station.minimumDwellSeconds = invalid;
		QVERIFY2(hasCodeAndPath(validateScene(scene), "scene.station.minimum_dwell.invalid", "stations[1].minimum_dwell_seconds"),
			std::to_string(invalid).c_str());
	}
	station.minimumDwellSeconds = 300;
	for (const char* const reason : {"crew\nchange", "crew\tchange", "crew\rchange"}) {
		station.minimumDwellReason = reason;
		QVERIFY(hasCodeAndPath(validateScene(scene), "scene.station.minimum_dwell.reason", "stations[1].minimum_dwell_reason"));
	}
	station.minimumDwellReason = "crew change";
	station.minimumDwellExceptServices = {"service-1", "service-9"};
	const std::vector<SceneDiagnostic> unknown = validateScene(scene);
	QVERIFY(hasCodeAndPath(unknown, "scene.station.minimum_dwell.service", "stations[1].minimum_dwell_except_services[1]"));
	QVERIFY2(!hasCodeAndPath(unknown, "scene.station.minimum_dwell.service", "stations[1].minimum_dwell_except_services[0]"),
		"a known service is a valid exception");
}

// A planned stop shorter than the minimum dwell of its station is a warning, because the train leaves late there. The planned
// stop runs from the planned arrival to the planned departure, or is the dwell of a stop with a departure and no arrival. A
// stop without a planned departure and a service that is an exception are not warned about.
void TestSceneValidator::warnsWhenPlannedStopIsShorterThanStationMinimum() {
	SceneModel scene = completeScene();
	SceneStation& station = scene.stations[0];
	station.hasMinimumDwell = true;
	station.minimumDwellSeconds = 300;
	SceneStop& stop = scene.services[0].stops[0];
	const auto late = [&scene] {
		const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
		const SceneDiagnostic* found = findCode(diagnostics, "scene.station.minimum_dwell.late");
		if (found != nullptr && (found->severity != SceneSeverity::Warning || found->path != "services[service-1].stops[0].planned_departure_seconds"))
			return false;
		return found != nullptr && !hasErrors(diagnostics);
	};
	QVERIFY2(late(), "a departure with a dwell of 0 s is planned shorter than 300 s");
	stop.dwellSeconds = 300.0;
	QVERIFY2(!late(), "a dwell of 300 s covers the minimum");
	stop.dwellSeconds = 30.0;
	stop.hasPlannedArrival = true;
	stop.plannedArrivalSeconds = 40.0;
	QVERIFY2(late(), "60 s from arrival to departure are shorter than 300 s");
	stop.plannedDepartureSeconds = 340.0;
	scene.services[0].stops[1].plannedArrivalSeconds = 500.0;
	QVERIFY2(!late(), "300 s from arrival to departure cover the minimum, whatever the dwell");
	stop.plannedDepartureSeconds = 100.0;
	station.minimumDwellExceptServices = {"service-1"};
	QVERIFY2(!late(), "an excepted service keeps its own dwell");
	station.minimumDwellExceptServices.clear();
	stop.hasPlannedDeparture = false;
	QVERIFY2(!late(), "without a planned departure the train cannot leave late");
}

void TestSceneValidator::rejectsInvalidTimes_data() {
	QTest::addColumn<double>("invalid");
	QTest::newRow("negative") << -1.0;
	QTest::newRow("infinity") << std::numeric_limits<double>::infinity();
	QTest::newRow("NaN") << std::numeric_limits<double>::quiet_NaN();
}

void TestSceneValidator::rejectsInvalidTimes() {
	QFETCH(double, invalid);
	SceneModel timetable = completeScene();
	timetable.services[0].hasEntryTime = true;
	timetable.services[0].entryTimeSeconds = invalid;
	timetable.services[0].stops[0].plannedDepartureSeconds = invalid;
	timetable.services[0].stops[0].dwellSeconds = invalid;
	const auto errors = validateScene(timetable);
	// Entry, planned times and dwell reject invalid numbers.
	QVERIFY(hasCode(errors, "scene.time.entry.invalid"));
	QVERIFY(hasCode(errors, "scene.time.invalid"));
	QVERIFY(hasCode(errors, "scene.dwell.invalid"));
}

void TestSceneValidator::ignoresNegativeOffRouteContext() {
	SceneModel timetable = completeScene();
	timetable.stations.push_back({"context", "Outside", true, 10.0, {}});
	timetable.services[0].stops.insert(timetable.services[0].stops.begin(),
		{"context", "", true, true, -20.0, -10.0, 0.0});
	timetable.services[0].hasEntryTime = true;
	timetable.services[0].entryTimeSeconds = 100.0;
	QVERIFY2(!hasErrors(validateScene(timetable)), "negative off-route context does not constrain runnable chronology");
}

void TestSceneValidator::stopsOverrideThroughFlag() {
	SceneModel timetable = completeScene();
	timetable.services[0].through = true;
	QVERIFY2(validateScene(timetable).empty(), "nonempty stops override historical through flag");
	timetable.services[0].through = false;
	timetable.services[0].stops.clear();
	timetable.passengers.clear();
	timetable.scenarios[0].entranceDelays.clear();
	QVERIFY2(validateRunnableScene(timetable).empty(), "empty stops need no through flag");
}

void TestSceneValidator::makesSafeOutputComponent_data() {
	QTest::addColumn<QByteArray>("name");
	QTest::addColumn<QByteArray>("expected");
	const std::vector<std::pair<std::string, std::string>> outputNameCases = {
		{"Readable Scene", "Readable Scene"},
		{"M\xC3\xBCnchen", "M\xC3\xBCnchen"},
		{".temp", ".temp"},
		{"COM10", "COM10"},
		{"LPT0", "LPT0"},
		{"auxiliary", "auxiliary"},
		{"", "scene"},
		{"../outside", "scene"},
		{"..\\outside", "scene"},
		{".", "scene"},
		{"..", "scene"},
		{"/absolute", "scene"},
		{"\\absolute", "scene"},
		{"//server/share", "scene"},
		{"\\\\server\\share", "scene"},
		{"C:", "scene"},
		{"C:\\outside", "scene"},
		{"CON", "scene"},
		{"cOn.txt", "scene"},
		{"PRN.log", "scene"},
		{"aUx.cfg", "scene"},
		{"NUL.json", "scene"},
		{"COM1", "scene"},
		{"com9.txt", "scene"},
		{"LPT1", "scene"},
		{"lpt9.csv", "scene"},
		{std::string("COM") + "\xC2\xB9.txt", "scene"},
		{std::string("lpt") + "\xC2\xB2", "scene"},
		{std::string("COM") + "\xB3", "scene"},
		{"bad<name", "scene"},
		{"bad>name", "scene"},
		{"bad:name", "scene"},
		{"bad\"name", "scene"},
		{"bad/name", "scene"},
		{"bad\\name", "scene"},
		{"bad|name", "scene"},
		{"bad?name", "scene"},
		{"bad*name", "scene"},
		{std::string("control") + '\x01', "scene"},
		{"trailing ", "scene"},
		{"trailing.", "scene"},
	};
	for (const auto& outputName : outputNameCases) {
		QTest::newRow(printable(outputName.first).c_str())
			<< QByteArray::fromStdString(outputName.first) << QByteArray::fromStdString(outputName.second);
	}
}

void TestSceneValidator::makesSafeOutputComponent() {
	QFETCH(QByteArray, name);
	QFETCH(QByteArray, expected);
	const std::filesystem::path outputRoot = "scene-output-root";
	const std::string component = sceneOutputDirectoryComponent(name.toStdString());
	const std::filesystem::path joined = outputRoot / component;
	// The scene output component is safe for the name.
	QCOMPARE(component, expected.toStdString());
	QVERIFY(joined.lexically_normal().parent_path() == outputRoot);
}

void TestSceneValidator::rejectsUnsafeSceneNames() {
	const SceneModel clean = completeScene();
	SceneModel unsafeSceneName = clean;
	unsafeSceneName.name = "../outside";
	QVERIFY2(hasCodeAndPath(validateRunnableScene(unsafeSceneName), "scene.name.path", "name"),
		"runnable validation rejects unsafe scene output names");
	SceneModel reservedSceneName = clean;
	reservedSceneName.name = "CON.txt";
	QVERIFY2(hasCodeAndPath(validateRunnableScene(reservedSceneName), "scene.name.path", "name"),
		"runnable validation rejects reserved scene output names");
}

void TestSceneValidator::limitsTimetableStops() {
	SceneModel stopLimit = completeScene();
	while (stopLimit.services[0].stops.size() < static_cast<std::size_t>(RuntimeLimits::kMaxTimetableStops))
		stopLimit.services[0].stops.push_back(stopLimit.services[0].stops.back());
	QVERIFY2(!hasCode(validateRunnableScene(stopLimit), "scene.capacity.runtime"),
		"runnable validation accepts the exact timetable stop limit");
	SceneModel tooManyStops = stopLimit;
	tooManyStops.services[0].stops.push_back(tooManyStops.services[0].stops.back());
	QVERIFY2(hasCodeAndPath(validateRunnableScene(tooManyStops), "scene.capacity.runtime",
				 "services[service-1].stops"),
		"runnable validation rejects one stop above the limit");
}

void TestSceneValidator::limitsExpandedTrains() {
	const SceneModel clean = completeScene();
	SceneModel trainLimit = clean;
	trainLimit.services[0].hasRepeat = true;
	trainLimit.services[0].headwaySeconds = 1.0;
	trainLimit.services[0].hasRepeatCount = true;
	trainLimit.services[0].repeatCount = RuntimeLimits::kMaxExpandedTrains;
	QVERIFY2(!hasCode(validateRunnableScene(trainLimit), "scene.capacity.runtime"),
		"runnable validation accepts the exact expanded train limit");
	SceneModel tooManyTrains = trainLimit;
	tooManyTrains.services[0].repeatCount = RuntimeLimits::kMaxExpandedTrains + 1;
	QVERIFY2(hasCodeAndPath(validateRunnableScene(tooManyTrains), "scene.capacity.runtime", "services"),
		"runnable validation rejects one expanded train above the limit");
	SceneModel horizonTrainLimit = clean;
	horizonTrainLimit.services[0].hasRepeat = true;
	horizonTrainLimit.services[0].headwaySeconds = 1.0;
	QVERIFY2(hasCode(validateRunnableScene(horizonTrainLimit), "scene.capacity.runtime"),
		"runnable validation rejects saved-horizon train expansion above the limit");
	QVERIFY2(!hasCode(validateRunnableScene(horizonTrainLimit, {}, std::optional<double>(1.0)),
				 "scene.capacity.runtime"),
		"runnable validation uses an effective duration override for train capacity");
	const SceneRunSelection sparseSelection{{tooManyTrains.services[0].id,
		RuntimeLimits::kMaxExpandedTrains + 1}};
	QVERIFY2(!hasCode(validateRunnableScene(tooManyTrains, sparseSelection), "scene.capacity.runtime"),
		"runnable validation applies train capacity to a sparse selected run");
	const SceneRunSelection invalidSelections{{tooManyTrains.services[0].id,
												  RuntimeLimits::kMaxExpandedTrains + 2},
		{"service-missing", 1}};
	QVERIFY2(!hasCode(validateRunnableScene(tooManyTrains, invalidSelections), "scene.capacity.runtime"),
		"invalid selected rows do not fall back to all-scene train capacity");
}

void TestSceneValidator::rejectsNonFinitePlatformLength() {
	SceneModel invalidPlatformLength = completeScene();
	invalidPlatformLength.stations[0].platforms[0].hasLength = true;
	invalidPlatformLength.stations[0].platforms[0].lengthM = std::numeric_limits<double>::infinity();
	QVERIFY2(hasCodeAndPath(validateScene(invalidPlatformLength), "scene.platform.length.invalid",
				 "stations[0].platforms[0].length_m"),
		"explicit non-finite platform length is rejected at its field");
}

void TestSceneValidator::rejectsNonPositivePlatformWidth() {
	SceneModel invalidPlatformWidth = completeScene();
	invalidPlatformWidth.stations[0].platforms[0].hasWidth = true;
	invalidPlatformWidth.stations[0].platforms[0].widthM = 0.0;
	QVERIFY2(hasCodeAndPath(validateScene(invalidPlatformWidth), "scene.platform.width.invalid",
				 "stations[0].platforms[0].width_m"),
		"explicit non-positive platform width is rejected at its field");
}

void TestSceneValidator::needsUsablePlatformCapacity() {
	const SceneModel clean = completeScene();
	SceneModel invalidPlatformCapacity = clean;
	invalidPlatformCapacity.stations[0].platforms[0].hasLength = true;
	invalidPlatformCapacity.stations[0].platforms[0].lengthM = 0.01;
	invalidPlatformCapacity.stations[0].platforms[0].hasWidth = true;
	invalidPlatformCapacity.stations[0].platforms[0].widthM = 0.01;
	QVERIFY2(hasCodeAndPath(validateScene(invalidPlatformCapacity), "scene.platform.capacity.invalid",
				 "stations[0].platforms[0]"),
		"platform geometry must produce a usable integer capacity");
	QVERIFY2(!hasCode(validateScene(clean), "scene.platform.capacity.invalid"),
		"a platform without a stated size has a usable capacity");
}

void TestSceneValidator::platformHoldsAtLeastOnePassenger() {
	SceneModel smallPlatform = completeScene();
	smallPlatform.stations[0].platforms[0].hasLength = true;
	smallPlatform.stations[0].platforms[0].lengthM = 1.0;
	smallPlatform.stations[0].platforms[0].hasWidth = true;
	smallPlatform.stations[0].platforms[0].widthM = 2.5;
	QVERIFY2(hasCode(validateScene(smallPlatform), "scene.platform.capacity.invalid"),
		"a platform that holds less than one passenger is rejected");
	smallPlatform.stations[0].platforms[0].widthM = 2.6;
	QVERIFY2(!hasCode(validateScene(smallPlatform), "scene.platform.capacity.invalid"),
		"a platform that holds one passenger is accepted");
}

void TestSceneValidator::defaultPlatformHoldsAbout99Passengers() {
	// The default platform size holds about 99 passengers.
	QVERIFY(std::abs(scenePlatformCapacity(kDefaultPlatformLengthM, kDefaultPlatformWidthM) - 99.47) < 0.01);
	QCOMPARE_EQ(ScenePlatform().lengthM, kDefaultPlatformLengthM);
	QCOMPARE_EQ(ScenePlatform().widthM, kDefaultPlatformWidthM);
}

void TestSceneValidator::rejectsNonFinitePassengerWindow() {
	SceneModel nonFinitePassengerWindow = completeScene();
	nonFinitePassengerWindow.passengers[0].journeys[0].plannedArrivalEndSeconds =
		std::numeric_limits<double>::quiet_NaN();
	QVERIFY2(hasCodeAndPath(validateScene(nonFinitePassengerWindow), "scene.passenger.window",
				 "passengers[0].journeys[0].planned_arrival"),
		"non-finite passenger windows are rejected");
}

void TestSceneValidator::limitsPassengerTransfers() {
	for (const int allowed : {0, 2, 10}) {
		SceneModel scene = completeScene();
		scene.settings.passengerMaxTransfers = allowed;
		QVERIFY2(!hasCodeAndPath(validateScene(scene), "scene.passenger.transfers.invalid", "simulation_settings.passenger_max_transfers"),
			"0 to 10 transfers are allowed");
	}
	for (const int refused : {-1, 11}) {
		SceneModel scene = completeScene();
		scene.settings.passengerMaxTransfers = refused;
		QVERIFY2(hasCodeAndPath(validateScene(scene), "scene.passenger.transfers.invalid", "simulation_settings.passenger_max_transfers"),
			"other transfer limits are rejected");
	}
}

void TestSceneValidator::limitsPassengerWalkingTime() {
	for (const int allowed : {0, 30, 600}) {
		SceneModel scene = completeScene();
		scene.settings.passengerWalkingSecondsPerPlatform = allowed;
		QVERIFY2(!hasCodeAndPath(validateScene(scene), "scene.passenger.walking.invalid", "simulation_settings.passenger_walking_seconds_per_platform"),
			"0 to 600 s are allowed");
	}
	for (const int refused : {-1, 601}) {
		SceneModel scene = completeScene();
		scene.settings.passengerWalkingSecondsPerPlatform = refused;
		QVERIFY2(hasCodeAndPath(validateScene(scene), "scene.passenger.walking.invalid", "simulation_settings.passenger_walking_seconds_per_platform"),
			"other walking times are rejected");
	}
}

void TestSceneValidator::limitsPassengerLateThreshold() {
	const char* const code = "scene.passenger.late_threshold.invalid";
	const char* const path = "simulation_settings.passenger_late_threshold_seconds";
	for (const int allowed : {0, 300, 3600}) {
		SceneModel scene = completeScene();
		scene.settings.passengerLateThresholdSeconds = allowed;
		QVERIFY2(!hasCodeAndPath(validateScene(scene), code, path), "0 to 3600 s are allowed");
	}
	for (const int refused : {-1, 3601}) {
		SceneModel scene = completeScene();
		scene.settings.passengerLateThresholdSeconds = refused;
		QVERIFY2(hasCodeAndPath(validateScene(scene), code, path), "other thresholds are rejected");
	}
}

void TestSceneValidator::limitsConnectionHoldSettings() {
	const char* const code = "scene.connection_hold.invalid";
	for (const int allowed : {0, 180, 3600}) {
		SceneModel scene = completeScene();
		scene.settings.connectionHoldMaxSeconds = allowed;
		QVERIFY2(!hasCodeAndPath(validateScene(scene), code, "simulation_settings.connection_hold_max_s"), "0 to 3600 s are allowed");
	}
	for (const int refused : {-1, 3601}) {
		SceneModel scene = completeScene();
		scene.settings.connectionHoldMaxSeconds = refused;
		QVERIFY2(hasCodeAndPath(validateScene(scene), code, "simulation_settings.connection_hold_max_s"), "other holds are rejected");
	}
}

void TestSceneValidator::limitsPassengerNoRouteWait() {
	const char* const code = "scene.passenger.no_route_wait.invalid";
	const char* const path = "simulation_settings.passenger_no_route_wait_seconds";
	for (const int allowed : {0, 3600, 86400}) {
		SceneModel scene = completeScene();
		scene.settings.passengerNoRouteWaitSeconds = allowed;
		QVERIFY2(!hasCodeAndPath(validateScene(scene), code, path), "0 to 86400 s are allowed");
	}
	for (const int refused : {-1, 86401}) {
		SceneModel scene = completeScene();
		scene.settings.passengerNoRouteWaitSeconds = refused;
		QVERIFY2(hasCodeAndPath(validateScene(scene), code, path), "other waits are rejected");
	}
}

void TestSceneValidator::limitsPassengerMass() {
	const char* const code = "scene.passenger.mass.invalid";
	const char* const path = "simulation_settings.passenger_mass_kg";
	for (const double allowed : {0.0, 75.0, 200.0}) {
		SceneModel scene = completeScene();
		scene.settings.passengerMassKg = allowed;
		QVERIFY2(!hasCodeAndPath(validateScene(scene), code, path), "0 to 200 kg are allowed");
	}
	for (const double refused : {-0.1, 200.1, std::numeric_limits<double>::quiet_NaN()}) {
		SceneModel scene = completeScene();
		scene.settings.passengerMassKg = refused;
		QVERIFY2(hasCodeAndPath(validateScene(scene), code, path), "other masses are rejected");
	}
}

// Demand pairs that no service connects within the transfer limit give one warning that names the first ten, whatever the times.
void TestSceneValidator::warnsAboutDemandWithoutService() {
	const auto unconnected = [](const SceneModel& scene) -> std::vector<SceneDiagnostic> {
		std::vector<SceneDiagnostic> found;
		for (const SceneDiagnostic& diagnostic : validateScene(scene))
			if (diagnostic.code == "scene.passenger.demand.unconnected")
				found.push_back(diagnostic);
		return found;
	};
	SceneModel scene = completeScene();
	ScenePassengerDemandSlice slice;
	slice.id = "slice-1";
	slice.startSeconds = 0.0;
	slice.endSeconds = 600.0;
	slice.cells.push_back({"station-1", "station-2", 5});
	scene.passengerDemand.push_back(slice);
	QVERIFY(unconnected(scene).empty());
	// No service runs from station-2 to station-1.
	scene.passengerDemand[0].cells.push_back({"station-2", "station-1", 3});
	std::vector<SceneDiagnostic> found = unconnected(scene);
	QCOMPARE(found.size(), std::size_t(1));
	QVERIFY(found[0].severity == SceneSeverity::Warning);
	QCOMPARE(found[0].file, std::string("passengers.json"));
	QCOMPARE(found[0].message,
		std::string("1 origin-destination pair of the demand has no service that connects it within 2 transfers: station-2 to station-1"));
	// A journey with legs is not checked, one without legs is.
	scene.passengerDemand.clear();
	QVERIFY(unconnected(scene).empty());
	scene.passengers[0].journeys[0].legs.clear();
	QVERIFY(unconnected(scene).empty());
	std::swap(scene.passengers[0].journeys[0].originStationId, scene.passengers[0].journeys[0].destinationStationId);
	QCOMPARE(unconnected(scene).size(), std::size_t(1));

	// station-1 to station-3 takes a change at station-2: allowed with one transfer, not with none.
	scene = completeScene();
	SceneStation third;
	third.id = "station-3";
	third.name = "Third";
	third.platforms.push_back({"platform-3", {"node-3"}});
	scene.stations.push_back(third);
	SceneService onward = scene.services[0];
	onward.id = "service-2";
	onward.stops[0].stationId = "station-2";
	onward.stops[0].platformId = "platform-2";
	onward.stops[1].stationId = "station-3";
	onward.stops[1].platformId = "platform-3";
	scene.services.push_back(onward);
	slice.cells = {{"station-1", "station-3", 1}};
	scene.passengerDemand.push_back(slice);
	scene.settings.passengerMaxTransfers = 1;
	QVERIFY(unconnected(scene).empty());
	scene.settings.passengerMaxTransfers = 0;
	found = unconnected(scene);
	QCOMPARE(found.size(), std::size_t(1));
	QVERIFY(found[0].message.find("within 0 transfers: station-1 to station-3") != std::string::npos);

	// Twelve pairs: ten are named and two counted.
	scene = completeScene();
	slice.cells.clear();
	for (int n = 0; n < 12; ++n) {
		SceneStation island;
		island.id = "island-" + std::to_string(n);
		island.name = island.id;
		island.platforms.push_back({"platform-i" + std::to_string(n), {"node-2"}});
		scene.stations.push_back(island);
		slice.cells.push_back({"station-1", island.id, 1});
	}
	scene.passengerDemand.push_back(slice);
	found = unconnected(scene);
	QCOMPARE(found.size(), std::size_t(1));
	QVERIFY(found[0].message.rfind("12 origin-destination pairs", 0) == 0);
	QVERIFY(found[0].message.find("station-1 to island-9 and 2 more") != std::string::npos);
	QVERIFY(found[0].message.find("island-10") == std::string::npos);
}

// The time weights take 0 to 10, the transfer penalty 0 to 3600 s and the crowding weight 1 to 10; other values and values that
// are not numbers are rejected at the path of the key.
void TestSceneValidator::limitsRouteChoiceWeights() {
	const double nan = std::numeric_limits<double>::quiet_NaN();
	struct Limit {
		double SceneSimulationSettings::* field;
		const char* code;
		const char* path;
		std::vector<double> allowed;
		std::vector<double> refused;
	};
	const std::vector<Limit> limits{
		{&SceneSimulationSettings::passengerInVehicleWeight, "scene.passenger.route_weight.invalid",
			"simulation_settings.passenger_in_vehicle_weight", {0.0, 1.0, 10.0}, {-0.1, 10.5, nan}},
		{&SceneSimulationSettings::passengerWaitingWeight, "scene.passenger.route_weight.invalid", "simulation_settings.passenger_waiting_weight",
			{0.0, 2.5, 10.0}, {-1.0, 11.0, nan}},
		{&SceneSimulationSettings::passengerWalkingWeight, "scene.passenger.route_weight.invalid", "simulation_settings.passenger_walking_weight",
			{0.0, 10.0}, {-1.0, 10.1, nan}},
		{&SceneSimulationSettings::passengerTransferPenaltySeconds, "scene.passenger.transfer_penalty.invalid",
			"simulation_settings.passenger_transfer_penalty_seconds", {0.0, 300.0, 3600.0}, {-1.0, 3601.0, nan}},
		{&SceneSimulationSettings::passengerCrowdingWeight, "scene.passenger.crowding_weight.invalid", "simulation_settings.passenger_crowding_weight",
			{1.0, 2.0, 10.0}, {0.5, 10.5, nan}},
	};
	for (const Limit& limit : limits) {
		for (const double value : limit.allowed) {
			SceneModel scene = completeScene();
			scene.settings.*limit.field = value;
			QVERIFY2(!hasCodeAndPath(validateScene(scene), limit.code, limit.path), limit.path);
		}
		for (const double value : limit.refused) {
			SceneModel scene = completeScene();
			scene.settings.*limit.field = value;
			QVERIFY2(hasCodeAndPath(validateScene(scene), limit.code, limit.path), limit.path);
		}
	}
}

void TestSceneValidator::limitsVirtualCouplingSettings_data() {
	QTest::addColumn<int>("setting");
	QTest::addColumn<double>("value");
	QTest::addColumn<bool>("allowed");
	// The settings: 0 the coupling distance, 1 the speed tolerance, 2 the margin of the ends of authority.
	QTest::newRow("distance 1") << 0 << 1.0 << true;
	QTest::newRow("distance 500") << 0 << 500.0 << true;
	QTest::newRow("distance 0.5") << 0 << 0.5 << false;
	QTest::newRow("distance 501") << 0 << 501.0 << false;
	QTest::newRow("distance nan") << 0 << std::numeric_limits<double>::quiet_NaN() << false;
	QTest::newRow("tolerance 0.01") << 1 << 0.01 << true;
	QTest::newRow("tolerance 10") << 1 << 10.0 << true;
	QTest::newRow("tolerance 0") << 1 << 0.0 << false;
	QTest::newRow("tolerance 10.5") << 1 << 10.5 << false;
	QTest::newRow("margin 1") << 2 << 1.0 << true;
	QTest::newRow("margin 500") << 2 << 500.0 << true;
	QTest::newRow("margin 0") << 2 << 0.0 << false;
	QTest::newRow("margin infinite") << 2 << std::numeric_limits<double>::infinity() << false;
}

// Each virtual coupling setting has a range and a code of its own.
void TestSceneValidator::limitsVirtualCouplingSettings() {
	QFETCH(int, setting);
	QFETCH(double, value);
	QFETCH(bool, allowed);
	const char* const codes[] = {"scene.virtual_coupling.distance.invalid", "scene.virtual_coupling.speed_tolerance.invalid",
		"scene.authority.margin.invalid"};
	const char* const paths[] = {"simulation_settings.virtual_coupling_distance_m",
		"simulation_settings.virtual_coupling_speed_tolerance_ms", "simulation_settings.end_of_authority_margin_m"};
	SceneModel scene = completeScene();
	double* const fields[] = {&scene.settings.virtualCouplingDistanceM, &scene.settings.virtualCouplingSpeedToleranceMs,
		&scene.settings.endOfAuthorityMarginM};
	*fields[setting] = value;
	const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
	QCOMPARE(hasCodeAndPath(diagnostics, codes[setting], paths[setting]), !allowed);
	QCOMPARE(hasErrors(diagnostics), !allowed);
}

void TestSceneValidator::limitsDwellControlSettings_data() {
	QTest::addColumn<int>("setting");
	QTest::addColumn<double>("value");
	QTest::addColumn<bool>("allowed");
	// 0: min dwell, 1: max hold, 2: headway fraction, 3: late threshold.
	QTest::newRow("min 0") << 0 << 0.0 << true;
	QTest::newRow("min 3600") << 0 << 3600.0 << true;
	QTest::newRow("min -1") << 0 << -1.0 << false;
	QTest::newRow("min 3601") << 0 << 3601.0 << false;
	QTest::newRow("max hold 0") << 1 << 0.0 << true;
	QTest::newRow("max hold -5") << 1 << -5.0 << false;
	QTest::newRow("max hold nan") << 1 << std::numeric_limits<double>::quiet_NaN() << false;
	QTest::newRow("fraction 0") << 2 << 0.0 << true;
	QTest::newRow("fraction 1") << 2 << 1.0 << true;
	QTest::newRow("fraction -0.1") << 2 << -0.1 << false;
	QTest::newRow("fraction 1.1") << 2 << 1.1 << false;
	QTest::newRow("late threshold 0") << 3 << 0.0 << true;
	QTest::newRow("late threshold 3600") << 3 << 3600.0 << true;
	QTest::newRow("late threshold -1") << 3 << -1.0 << false;
	QTest::newRow("late threshold inf") << 3 << std::numeric_limits<double>::infinity() << false;
}

void TestSceneValidator::limitsDwellControlSettings() {
	QFETCH(int, setting);
	QFETCH(double, value);
	QFETCH(bool, allowed);
	const char* const codes[] = {"scene.dwell_control.min.invalid", "scene.dwell_control.max_hold.invalid",
		"scene.dwell_control.headway_fraction.invalid", "scene.dwell_control.late_threshold.invalid"};
	const char* const paths[] = {"simulation_settings.dwell_control_min_s", "simulation_settings.dwell_control_max_hold_s",
		"simulation_settings.dwell_control_headway_fraction", "simulation_settings.dwell_control_late_threshold_s"};
	SceneModel scene = completeScene();
	double* const fields[] = {&scene.settings.dwellControlMinSeconds, &scene.settings.dwellControlMaxHoldSeconds,
		&scene.settings.dwellControlHeadwayFraction, &scene.settings.dwellControlLateThresholdSeconds};
	*fields[setting] = value;
	const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
	QCOMPARE(hasCodeAndPath(diagnostics, codes[setting], paths[setting]), !allowed);
	QCOMPARE(hasErrors(diagnostics), !allowed);
}

// A listed service must be a service of the case, because a misspelt one would stop the coupling of its trains.
void TestSceneValidator::rejectsUnknownVirtualCouplingService() {
	SceneModel scene = completeScene();
	scene.settings.virtualCouplingServices = {"service-1"};
	QVERIFY2(!hasErrors(validateScene(scene)), "a service of the case is allowed");
	scene.settings.virtualCouplingServices = {"service-1", "service-x"};
	QVERIFY2(hasCodeAndPath(validateScene(scene), "scene.virtual_coupling.service.unknown", "simulation_settings.virtual_coupling_services[1]"),
		"an unknown service is rejected");
	QVERIFY2(hasErrors(validateScene(scene)), "an unknown service blocks the run");
}

// Each listed service and station must be one of the case, because a misspelt one would stop dwell control there without a word.
void TestSceneValidator::rejectsUnknownDwellControlIds() {
	SceneModel scene = completeScene();
	scene.settings.dwellControlServices = {"service-1"};
	scene.settings.dwellControlStations = {"station-1"};
	QVERIFY2(!hasErrors(validateScene(scene)), "a service and a station of the case are allowed");
	scene.settings.dwellControlServices = {"service-1", "service-x"};
	scene.settings.dwellControlStations = {"station-x"};
	const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
	QVERIFY(hasCodeAndPath(diagnostics, "scene.dwell_control.service.unknown", "simulation_settings.dwell_control_services[1]"));
	QVERIFY(hasCodeAndPath(diagnostics, "scene.dwell_control.station.unknown", "simulation_settings.dwell_control_stations[0]"));
	QVERIFY2(hasErrors(diagnostics), "an unknown service or station blocks the run");
}

void TestSceneValidator::validatesSafetyMargin() {
	const char* const kindCode = "scene.safety_margin.kind.invalid";
	const char* const kindPath = "simulation_settings.safety_margin_kind";
	for (const char* const allowed : {"fixed", "time_gap", "relative_braking", "dynamic"}) {
		SceneModel scene = completeScene();
		scene.settings.safetyMarginKind = allowed;
		QVERIFY2(!hasErrors(validateScene(scene)), allowed);
	}
	for (const char* const refused : {"", "Fixed", "time gap", "absolute_braking"}) {
		SceneModel scene = completeScene();
		scene.settings.safetyMarginKind = refused;
		QVERIFY2(hasCodeAndPath(validateScene(scene), kindCode, kindPath), refused);
	}
	const struct {
		double SceneSimulationSettings::* field;
		const char* code;
		const char* path;
		double maximum;
	} numbers[] = {
		{&SceneSimulationSettings::safetyMarginTimeGapSeconds, "scene.safety_margin.time_gap.invalid",
			"simulation_settings.safety_margin_time_gap_seconds", 60.0},
		{&SceneSimulationSettings::safetyMarginDelaySeconds, "scene.safety_margin.delay.invalid",
			"simulation_settings.safety_margin_delay_seconds", 60.0},
		{&SceneSimulationSettings::safetyMarginCommunicationDelaySeconds, "scene.safety_margin.communication_delay.invalid",
			"simulation_settings.safety_margin_communication_delay_seconds", 60.0},
		{&SceneSimulationSettings::safetyMarginControlDelaySeconds, "scene.safety_margin.control_delay.invalid",
			"simulation_settings.safety_margin_control_delay_seconds", 60.0},
		{&SceneSimulationSettings::safetyMarginOdometerErrorM, "scene.safety_margin.odometer_error.invalid",
			"simulation_settings.safety_margin_odometer_error_m", 100.0},
		{&SceneSimulationSettings::safetyMarginOdometerErrorShare, "scene.safety_margin.odometer_error_share.invalid",
			"simulation_settings.safety_margin_odometer_error_share", 1.0},
		{&SceneSimulationSettings::safetyMarginGnssErrorM, "scene.safety_margin.gnss_error.invalid",
			"simulation_settings.safety_margin_gnss_error_m", 100.0},
	};
	for (const auto& number : numbers) {
		for (const double allowed : {0.0, 0.25, number.maximum}) {
			SceneModel scene = completeScene();
			scene.settings.*number.field = allowed;
			QVERIFY2(!hasErrors(validateScene(scene)), number.path);
		}
		for (const double refused : {-0.1, number.maximum + 0.5, std::numeric_limits<double>::quiet_NaN()}) {
			SceneModel scene = completeScene();
			scene.settings.*number.field = refused;
			QVERIFY2(hasCodeAndPath(validateScene(scene), number.code, number.path), number.path);
		}
	}
}

// A scenario may give a level from 0 to 5 and a kind of safety margin. The level replaces that of the signalling areas, so it
// changes nothing in a case without areas.
void TestSceneValidator::validatesScenarioSignalling() {
	const char* const levelPath = "scenarios[0].signalling_level";
	const char* const kindPath = "scenarios[0].safety_margin_kind";
	SceneModel scene = completeScene();
	QVERIFY2(!scene.signallingAreas.empty(), "the scene has a signalling area");
	for (const int allowed : {0, 3, 5}) {
		scene.scenarios[0].signallingLevel = allowed;
		scene.scenarios[0].safetyMarginKind = "relative_braking";
		const std::vector<SceneDiagnostic> diagnostics = validateScene(scene);
		QVERIFY(!hasErrors(diagnostics));
		QVERIFY(!hasCode(diagnostics, "scene.scenario.signalling_level.unused"));
	}
	for (const int refused : {-1, 6}) {
		scene.scenarios[0].signallingLevel = refused;
		QVERIFY(hasCodeAndPath(validateScene(scene), "scene.scenario.signalling_level", levelPath));
	}
	scene.scenarios[0].signallingLevel = 3;
	scene.scenarios[0].safetyMarginKind = "Relative braking";
	QVERIFY(hasCodeAndPath(validateScene(scene), "scene.safety_margin.kind.invalid", kindPath));

	scene.scenarios[0].safetyMarginKind.clear();
	scene.signallingAreas.clear();
	const std::vector<SceneDiagnostic> withoutAreas = validateScene(scene);
	const SceneDiagnostic* const unused = findCode(withoutAreas, "scene.scenario.signalling_level.unused");
	QVERIFY(unused != nullptr && unused->severity == SceneSeverity::Warning);
	QCOMPARE(unused->path, std::string(levelPath));
}

void TestSceneValidator::validatesPassengerDemandArrivals() {
	const char* const code = "scene.passenger.demand_arrivals.invalid";
	const char* const path = "simulation_settings.passenger_demand_arrivals";
	for (const char* const allowed : {"even", "random"}) {
		SceneModel scene = completeScene();
		scene.settings.passengerDemandArrivals = allowed;
		QVERIFY2(!hasCodeAndPath(validateScene(scene), code, path), "even and random are allowed");
	}
	for (const char* const refused : {"", "poisson", "uniform", "unknown"}) {
		SceneModel scene = completeScene();
		scene.settings.passengerDemandArrivals = refused;
		QVERIFY2(hasCodeAndPath(validateScene(scene), code, path), "other demand arrivals values are rejected");
	}
}

void TestSceneValidator::validatesPassengerHistory() {
	const char* const code = "scene.passenger.history.invalid";
	const char* const path = "simulation_settings.passenger_history";
	for (const char* const allowed : {"on", "off"}) {
		SceneModel scene = completeScene();
		scene.settings.passengerHistory = allowed;
		QVERIFY2(!hasCodeAndPath(validateScene(scene), code, path), "on and off are allowed");
	}
	for (const char* const refused : {"", "yes", "true", "On"}) {
		SceneModel scene = completeScene();
		scene.settings.passengerHistory = refused;
		QVERIFY2(hasCodeAndPath(validateScene(scene), code, path), "other passenger history values are rejected");
	}
}

void TestSceneValidator::checksPassengerDwellSettings() {
	const char* const coefficientsPath = "simulation_settings.passenger_dwell_coefficients";
	const char* const thresholdCode = "scene.passenger.dwell.threshold.invalid";
	SceneModel valid = completeScene();
	valid.settings.passengerDwellCoefficients = std::vector<double>(8, 1.0);
	valid.settings.passengerPlatformCrowdingThreshold = 0.0;
	valid.settings.passengerOnboardCrowdingThreshold = 1.0;
	valid.settings.passengerCarBoardingThreshold = 0;
	const auto validDiagnostics = validateScene(valid);
	QVERIFY2(!hasCodeAndPath(validDiagnostics, "scene.passenger.dwell.coefficients.invalid", coefficientsPath), "8 coefficients are allowed");
	QVERIFY2(!hasCodeAndPath(validDiagnostics, thresholdCode, "simulation_settings.passenger_platform_crowding_threshold"), "0 is allowed");
	QVERIFY2(!hasCodeAndPath(validDiagnostics, thresholdCode, "simulation_settings.passenger_onboard_crowding_threshold"), "1 is allowed");
	QVERIFY2(!hasCodeAndPath(validDiagnostics, thresholdCode, "simulation_settings.passenger_car_boarding_threshold"), "0 cars is allowed");

	SceneModel seven = completeScene();
	seven.settings.passengerDwellCoefficients = std::vector<double>(7, 1.0);
	QVERIFY2(hasCodeAndPath(validateScene(seven), "scene.passenger.dwell.coefficients.invalid", coefficientsPath),
		"7 coefficients are rejected");
	SceneModel negative = completeScene();
	negative.settings.passengerDwellCoefficients = std::vector<double>{7.0, -0.32, 18.23, 0.564, 4.838, 22.24, 0.04, 0.562};
	QVERIFY2(hasCodeAndPath(validateScene(negative), "scene.passenger.dwell.coefficients.invalid", coefficientsPath),
		"a negative coefficient is rejected");
	SceneModel atLimit = completeScene();
	atLimit.settings.passengerDwellCoefficients = std::vector<double>(8, kMaxPassengerDwellCoefficient);
	QVERIFY2(!hasCodeAndPath(validateScene(atLimit), "scene.passenger.dwell.coefficients.invalid", coefficientsPath),
		"a coefficient at the limit is allowed");
	SceneModel overLimit = completeScene();
	overLimit.settings.passengerDwellCoefficients = std::vector<double>(8, 1.0);
	(*overLimit.settings.passengerDwellCoefficients)[3] = std::nextafter(kMaxPassengerDwellCoefficient, 1e300);
	QVERIFY2(hasCodeAndPath(validateScene(overLimit), "scene.passenger.dwell.coefficients.invalid", coefficientsPath),
		"a coefficient above the limit is rejected");
	SceneModel tooHigh = completeScene();
	tooHigh.settings.passengerPlatformCrowdingThreshold = 1.5;
	QVERIFY2(hasCodeAndPath(validateScene(tooHigh), thresholdCode, "simulation_settings.passenger_platform_crowding_threshold"),
		"a threshold of 1.5 is rejected");
	SceneModel negativeCar = completeScene();
	negativeCar.settings.passengerCarBoardingThreshold = -1;
	QVERIFY2(hasCodeAndPath(validateScene(negativeCar), thresholdCode, "simulation_settings.passenger_car_boarding_threshold"),
		"a negative car threshold is rejected");
}

// The optional values of a unit for the dynamic safety margin: an emergency braking is not weaker than the service braking of the
// fixture, 0.9 m/s2, and a value beyond what trains reach gives a warning.
void TestSceneValidator::validatesEmergencyDecelerationAndControlDelay() {
	const auto severityOf = [](const std::optional<double>& emergency, const std::optional<double>& controlDelay, const char* code, const char* path) {
		SceneModel scene = completeScene();
		scene.trainUnits[0].physical.max_deceleration_ms2 = 0.9;
		scene.trainUnits[0].physical.emergency_deceleration_ms2 = emergency;
		scene.trainUnits[0].physical.control_delay_seconds = controlDelay;
		for (const SceneDiagnostic& diagnostic : validateScene(scene))
			if (diagnostic.code == code && diagnostic.path == path)
				return diagnostic.severity == SceneSeverity::Error ? 2 : 1;
		return 0;
	};
	const char* const decelerationPath = "train_units[0].physical.emergency_deceleration_ms2";
	const char* const delayPath = "train_units[0].physical.control_delay_seconds";
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const auto deceleration = [&](const std::optional<double>& value, const char* code) { return severityOf(value, std::nullopt, code, decelerationPath); };
	for (const std::optional<double>& allowed : {std::optional<double>(), std::optional<double>(0.9), std::optional<double>(1.2)}) {
		QCOMPARE(deceleration(allowed, "scene.train.emergency_deceleration"), 0);
		QCOMPARE(deceleration(allowed, "scene.train.value.implausible"), 0);
	}
	for (const double refused : {0.89, 0.0, -1.0, nan})
		QCOMPARE(deceleration(refused, "scene.train.emergency_deceleration"), 2);
	QCOMPARE(deceleration(4.0, "scene.train.value.implausible"), 1);

	const auto delay = [&](const std::optional<double>& value) { return severityOf(std::nullopt, value, "scene.train.control_delay", delayPath); };
	for (const std::optional<double>& allowed : {std::optional<double>(), std::optional<double>(0.0), std::optional<double>(60.0)})
		QCOMPARE(delay(allowed), 0);
	for (const double refused : {-0.1, 60.5, nan})
		QCOMPARE(delay(refused), 2);
}

void TestSceneValidator::limitsPassengerCapacity() {
	const auto capacityErrors = [](int capacity) {
		SceneModel scene = completeScene();
		scene.trainUnits[0].hasPassengerCapacity = true;
		scene.trainUnits[0].passengerCapacity = capacity;
		return hasCodeAndPath(validateScene(scene), "scene.train.capacity", "train_units[0].passenger_capacity");
	};
	QVERIFY2(!capacityErrors(0), "a capacity of 0 is allowed");
	QVERIFY2(!capacityErrors(kMaxPassengerCapacity), "the largest capacity is allowed");
	QVERIFY2(capacityErrors(-1), "a negative capacity is rejected");
	QVERIFY2(capacityErrors(kMaxPassengerCapacity + 1), "a capacity above the limit is rejected");
	QVERIFY2(capacityErrors(std::numeric_limits<int>::max()), "the largest int is rejected");
}

void TestSceneValidator::legDestinationIsStopOfService() {
	SceneModel passengerMissingStop = completeScene();
	passengerMissingStop.services[0].stops.pop_back();
	const auto passengerStopDiagnostics = validateScene(passengerMissingStop);
	QVERIFY2(hasCodeAndPath(passengerStopDiagnostics, "scene.passenger.leg.stop",
				 "passengers[0].journeys[0].legs[0].destination"),
		"passenger leg destination must be a stop of its service");
}

void TestSceneValidator::rejectsReversePassengerLeg() {
	SceneModel reversePassengerLeg = completeScene();
	reversePassengerLeg.passengers[0].journeys[0].originStationId = "station-2";
	reversePassengerLeg.passengers[0].journeys[0].destinationStationId = "station-1";
	reversePassengerLeg.passengers[0].journeys[0].legs[0].originStationId = "station-2";
	reversePassengerLeg.passengers[0].journeys[0].legs[0].destinationStationId = "station-1";
	QVERIFY2(hasCodeAndPath(validateScene(reversePassengerLeg), "scene.passenger.leg.order",
				 "passengers[0].journeys[0].legs[0].destination"),
		"passenger leg rejects a reverse ordered service pair");
	SceneModel legacyReversePassengerLeg = reversePassengerLeg;
	legacyReversePassengerLeg.importReport.push_back({"legacy_root", ""});
	const auto legacyReverseDiagnostics = validateScene(legacyReversePassengerLeg);
	// Legacy reverse passenger legs remain loadable with an actionable warning.
	QVERIFY(hasCodeAndSeverity(legacyReverseDiagnostics, "scene.passenger.leg.order", SceneSeverity::Warning));
	QVERIFY(!hasCodeAndPath(legacyReverseDiagnostics, "scene.passenger.leg.order",
		"passengers[0].journeys[0].legs[0].destination"));
}

// A journey without legs is planned on the timetable when the passenger appears, so it is complete as it is.
void TestSceneValidator::acceptsJourneyWithoutLegs() {
	SceneModel scene = completeScene();
	scene.passengers[0].journeys[0].legs.clear();
	for (const SceneDiagnostic& diagnostic : validateScene(scene))
		QVERIFY2(diagnostic.path.rfind("passengers[0].journeys[0]", 0) != 0, diagnostic.code.c_str());
}

void TestSceneValidator::warnsAboutArrivalWindowBeforeDeparture() {
	SceneModel scene = completeScene();
	QVERIFY(!hasCode(validateScene(scene), "scene.passenger.window.order"));
	ScenePassengerJourney& journey = scene.passengers[0].journeys[0];
	journey.plannedArrivalStartSeconds = 0.0;
	journey.plannedArrivalEndSeconds = 50.0;
	journey.plannedDepartureStartSeconds = 60.0;
	const auto diagnostics = validateScene(scene);
	const SceneDiagnostic* order = findCode(diagnostics, "scene.passenger.window.order");
	QVERIFY2(order, "an arrival window that ends before the departure window starts is reported");
	QCOMPARE(order->severity, SceneSeverity::Warning);
	QCOMPARE(order->path, std::string("passengers[0].journeys[0].planned_arrival"));
}

void TestSceneValidator::warnsAboutLegLeavingBeforePreviousArrives() {
	// Out on service-1 (arrives at station-2 at 200) and back on service-2.
	SceneModel scene = completeScene();
	SceneService back = scene.services[0];
	back.id = "service-2";
	back.stops[0].stationId = "station-2";
	back.stops[0].platformId = "platform-2";
	back.stops[0].plannedDepartureSeconds = 150.0;
	back.stops[1].stationId = "station-1";
	back.stops[1].platformId = "platform-1";
	back.stops[1].plannedArrivalSeconds = 260.0;
	scene.services.push_back(back);
	ScenePassengerJourney& journey = scene.passengers[0].journeys[0];
	journey.destinationStationId = "station-1";
	journey.legs.push_back({"leg-2", "station-2", "station-1", "service-2", 1});
	const auto early = validateScene(scene);
	const SceneDiagnostic* timing = findCode(early, "scene.passenger.leg.timing");
	QVERIFY2(timing, "a leg that leaves before the previous leg arrives is reported");
	QCOMPARE(timing->severity, SceneSeverity::Warning);
	QCOMPARE(timing->path, std::string("passengers[0].journeys[0].legs[1].occurrence"));
	scene.services[1].stops[0].plannedDepartureSeconds = 250.0;
	scene.services[1].stops[1].plannedArrivalSeconds = 360.0;
	QVERIFY2(!hasCode(validateScene(scene), "scene.passenger.leg.timing"), "a leg that leaves after the previous leg arrives is fine");
	// The second occurrence of a repeating service leaves one headway later.
	scene.services[1].stops[0].plannedDepartureSeconds = 150.0;
	scene.services[1].stops[1].plannedArrivalSeconds = 260.0;
	scene.services[1].hasRepeat = true;
	scene.services[1].headwaySeconds = 100.0;
	scene.services[1].hasRepeatCount = true;
	scene.services[1].repeatCount = 2;
	scene.passengers[0].journeys[0].legs[1].occurrence = 2;
	QVERIFY2(!hasCode(validateScene(scene), "scene.passenger.leg.timing"), "a later occurrence leaves after the previous leg arrives");
	// Without a planned arrival of the previous leg there is nothing to compare.
	scene.passengers[0].journeys[0].legs[1].occurrence = 1;
	scene.services[0].stops[1].hasPlannedArrival = false;
	QVERIFY2(!hasCode(validateScene(scene), "scene.passenger.leg.timing"), "a leg without planned times is not checked");
}

void TestSceneValidator::resolvesRepeatedServiceStations() {
	SceneModel repeatedPassengerStops = completeScene();
	repeatedPassengerStops.services[0].stops = {
		{"station-2", "platform-2", true, true, 100.0, 110.0, 0.0},
		{"station-1", "platform-1", true, true, 120.0, 130.0, 0.0},
		{"station-2", "platform-2", true, true, 140.0, 150.0, 0.0}};
	SceneServiceStopPair repeatedPair;
	// Repeated service stations resolve to an ordered stop pair.
	QVERIFY(resolveScenePassengerLegStops(repeatedPassengerStops.services[0],
		repeatedPassengerStops.passengers[0].journeys[0].legs[0], repeatedPair));
	QCOMPARE(repeatedPair.originIndex, std::size_t(1));
	QCOMPARE(repeatedPair.destinationIndex, std::size_t(2));
	QVERIFY(!hasCode(validateScene(repeatedPassengerStops), "scene.passenger.leg.order"));
}

void TestSceneValidator::derivesSectionInventory() {
	const SceneSectionInventory inventory = buildSceneSectionInventory(completeScene());
	// Section inventory derives canonical base and connection section IDs.
	QCOMPARE(inventory.sections.size(), std::size_t(4));
	QCOMPARE(inventory.sections[0].id, "@block-1@");
	QCOMPARE(inventory.sections[1].id, "@block-2@");
	QCOMPARE(inventory.sections[2].id, "@block-1@-0.000000/@block-1@-1.000000");
	QCOMPARE(inventory.sections[3].id, "@block-1@-0.000000/@block-2@-1.000000");
	// Section resolver accepts base aliases but rejects unknown compound tokens.
	QVERIFY(inventory.resolve("block-1") != nullptr);
	QCOMPARE(inventory.resolve("block-1")->id, "@block-1@");
	QVERIFY(inventory.resolve("@block-1@-0.000000/@block-2@-1.000000") != nullptr);
	QVERIFY(inventory.resolve("@block-1@-10/@block-2@-20") == nullptr);
}

void TestSceneValidator::doesNotResolveDuplicateBaseIds() {
	SceneModel duplicateSection = completeScene();
	duplicateSection.blocks.push_back({"block-1", "track-1", 0.5});
	const SceneSectionInventory duplicateInventory = buildSceneSectionInventory(duplicateSection);
	// Duplicate base IDs are not resolved ambiguously.
	QVERIFY(duplicateInventory.ambiguous("block-1"));
	QVERIFY(duplicateInventory.resolve("block-1") == nullptr);
}

void TestSceneValidator::rejectsDisconnectedRouteOrder() {
	SceneModel disconnectedRoute = completeScene();
	disconnectedRoute.routes[0].blocks = {"block-1", "block-1"};
	QVERIFY2(hasCode(validateScene(disconnectedRoute), "scene.route.disconnected"),
		"authored disconnected route order is rejected");
}

void TestSceneValidator::resolvesStopsOnReversedRoute() {
	SceneModel reverseRoute = completeScene();
	reverseRoute.routes[0].blocks = {"block-2", "block-1"};
	QVERIFY2(hasCode(validateScene(reverseRoute), "scene.ref.stop.order"),
		"stop order follows the route direction rather than unordered membership");
	std::reverse(reverseRoute.services[0].stops.begin(), reverseRoute.services[0].stops.end());
	const auto reverseTraversal = buildSceneRouteTraversal(reverseRoute, reverseRoute.routes[0]);
	// Reversed stops resolve on a reversed route.
	QVERIFY(reverseTraversal.resolved);
	QCOMPARE(reverseTraversal.direction, -1);
	QCOMPARE(reverseTraversal.visits.front().stationId, "station-2");
	QVERIFY(!hasCode(validateScene(reverseRoute), "scene.ref.stop.order"));
	QVERIFY2(!hasCode(validateScene(reverseRoute), "scene.route.disconnected"),
		"coherent reverse route order remains valid");
	const auto unmarkedReverseDiagnostics = validateScene(reverseRoute);
	QVERIFY2(!hasCode(unmarkedReverseDiagnostics, "scene.route.direction"),
		"an unmarked reverse route has no direction error");
	reverseRoute.routes[0].reversed = true;
	const auto markedReverseDiagnostics = validateScene(reverseRoute);
	// A marked reverse route has the same diagnostics as an unmarked reverse route.
	QVERIFY(!hasCode(markedReverseDiagnostics, "scene.route.direction"));
	QCOMPARE(markedReverseDiagnostics.size(), unmarkedReverseDiagnostics.size());
	QVERIFY(std::equal(markedReverseDiagnostics.begin(), markedReverseDiagnostics.end(),
		unmarkedReverseDiagnostics.begin(), [](const SceneDiagnostic& left, const SceneDiagnostic& right) {
			return toDisplayText(left) == toDisplayText(right);
		}));
}

void TestSceneValidator::rejectsDirectionChange() {
	SceneModel directionChange = completeScene();
	directionChange.routes[0].blocks = {"block-1", "block-2", "block-1"};
	const auto directionErrors = findAll(validateScene(directionChange), "scene.route.direction");
	// A route cannot change direction between connected sections, and the message gives the labels of the sections.
	QCOMPARE(directionErrors.size(), std::size_t(1));
	QCOMPARE(directionErrors[0].message, "Route changes direction between block-1 (track-1 0.000 to 1.000 km) -> block-2 "
										 "(track-1 1.000 to 2.000 km) and block-2 (track-1 1.000 to 2.000 km) -> block-1 "
										 "(track-1 0.000 to 1.000 km)");
	QCOMPARE(directionErrors[0].relatedId, "forward: block-1 -> block-2; reverse: block-2 -> block-1");
	directionChange.routes[0].reversed = true;
	const auto changeErrors = findAll(validateScene(directionChange), "scene.route.direction");
	// A marked direction-changing route gets no second direction error.
	QCOMPARE(changeErrors.size(), std::size_t(1));
	QCOMPARE(changeErrors[0].itemId, "route-1");
	QCOMPARE(changeErrors[0].path, "routes[0].blocks");
}

void TestSceneValidator::rejectsMarkedForwardRoute_data() {
	QTest::addColumn<bool>("runnable");
	QTest::newRow("validateScene") << false;
	QTest::newRow("validateRunnableScene") << true;
}

void TestSceneValidator::rejectsMarkedForwardRoute() {
	QFETCH(bool, runnable);
	SceneModel markedForward = completeScene();
	markedForward.routes[0].reversed = true;
	const auto diagnostics = runnable ? validateRunnableScene(markedForward) : validateScene(markedForward);
	const auto errors = findAll(diagnostics, "scene.route.direction");
	// Plain and runnable validation reject a marked forward route with its id and flag path.
	QCOMPARE(errors.size(), std::size_t(1));
	QVERIFY(errors[0].severity == SceneSeverity::Error);
	QCOMPARE(errors[0].itemId, "route-1");
	QCOMPARE(errors[0].path, "routes[0].reversed");
	QVERIFY(contains(errors[0].message, "route-1"));
	QCOMPARE(errors[0].file, "signalling.json");
	QCOMPARE(errors[0].itemType, "route");
	QCOMPARE(errors[0].suggestedFix, "List the sections in reverse order or remove reversed");
}

void TestSceneValidator::rejectsMarkedOneSectionRoute() {
	SceneModel markedShort = completeScene();
	markedShort.routes.push_back({"route-short", {"block-1"}, false, "", true});
	const auto shortErrors = findAll(validateScene(markedShort), "scene.route.direction");
	// Only the marked one-section route is rejected at its own index.
	QCOMPARE(shortErrors.size(), std::size_t(1));
	QVERIFY(shortErrors[0].severity == SceneSeverity::Error);
	QCOMPARE(shortErrors[0].itemId, "route-short");
	QCOMPARE(shortErrors[0].path, "routes[1].reversed");
}

void TestSceneValidator::skipsDirectionOfUnresolvedMarkedRoute() {
	SceneModel markedUnresolved = completeScene();
	markedUnresolved.routes[0].blocks = {"block-1", "missing-block"};
	markedUnresolved.routes[0].reversed = true;
	const auto unresolvedDiagnostics = validateScene(markedUnresolved);
	// A marked route with an unresolved section gets no direction error.
	QVERIFY(hasCode(unresolvedDiagnostics, "scene.ref.unresolved"));
	QVERIFY(!hasCode(unresolvedDiagnostics, "scene.route.direction"));
}

void TestSceneValidator::joinsConnectionDerivedSections() {
	const SceneModel switchTopology = switchTopologyScene();
	const SceneSectionInventory switchInventory = buildSceneSectionInventory(switchTopology);
	const std::string aToB = connectionSection(switchInventory, "a-to-b");
	const std::string bToC = connectionSection(switchInventory, "b-to-c");
	SceneModel switchChain = switchTopology;
	switchChain.routes.push_back({"switch-route", {aToB, bToC}, false, "", false});
	const auto switchChainDiagnostics = validateScene(switchChain);
	switchChain.stations = {{"A", "A", false, 0.0, {{"A.p", {"a.0"}}}},
		{"B-entry", "B entry", false, 0.0, {{"B.in", {"b.0"}}}},
		{"B-exit", "B exit", false, 0.0, {{"B.out", {"b.1"}}}},
		{"C", "C", false, 0.0, {{"C.p", {"c.1"}}}}};
	const auto switchTraversal = buildSceneRouteTraversal(switchChain, switchChain.routes[0]);
	// Overlapping connection sections retain only their clipped platform anchors.
	QVERIFY(switchTraversal.resolved);
	QCOMPARE(switchTraversal.visits.size(), std::size_t(4));
	QCOMPARE(switchTraversal.visits[1].nodeId, "b.0");
	QCOMPARE(switchTraversal.visits[1].sectionIndex, std::size_t(0));
	QCOMPARE(switchTraversal.visits[2].nodeId, "b.1");
	QCOMPARE(switchTraversal.visits[2].sectionIndex, std::size_t(1));
	// Connection-derived sections join through the shared exit and entry block.
	QVERIFY(!aToB.empty());
	QVERIFY(!bToC.empty());
	QVERIFY(!hasCode(switchChainDiagnostics, "scene.route.disconnected"));
	QVERIFY(!hasCode(switchChainDiagnostics, "scene.route.direction"));
}

void TestSceneValidator::sharesLegacySectionTokenMatching() {
	// Legacy section token matching is shared and touching intervals do not overlap.
	QVERIFY(sceneSectionsOverlap("@A@same", 0.0, 2.0, "@B@same", 1.0, 3.0));
	QVERIFY(!sceneSectionsOverlap("@A@", 0.0, 1.0, "@A@", 1.0, 2.0));
}

void TestSceneValidator::rejectsWrongSwitchBranch() {
	const SceneModel switchTopology = switchTopologyScene();
	const SceneSectionInventory switchInventory = buildSceneSectionInventory(switchTopology);
	const std::string aToB = connectionSection(switchInventory, "a-to-b");
	const std::string aToC = connectionSection(switchInventory, "a-to-c");
	SceneModel forkedSwitchChain = switchTopology;
	forkedSwitchChain.routes.push_back({"forked-route", {aToB, aToC}, false, "", false});
	// Overlapping switch sections on the wrong branch are rejected.
	QVERIFY(!aToC.empty());
	QVERIFY(hasCode(validateScene(forkedSwitchChain), "scene.route.disconnected"));
}

void TestSceneValidator::rejectsLegacyWrongBranchFork() {
	SceneModel reversedFork = switchTopologyScene();
	reversedFork.nodes[0].xKm = 100.0;
	reversedFork.nodes[1].xKm = 101.0;
	reversedFork.nodes[2].xKm = 0.0;
	reversedFork.nodes[3].xKm = 1.0;
	reversedFork.nodes[4].xKm = 2.0;
	reversedFork.nodes[5].xKm = 3.0;
	const SceneSectionInventory reversedInventory = buildSceneSectionInventory(reversedFork);
	std::string bToA;
	std::string cToA;
	for (const auto& section : reversedInventory.sections) {
		if (section.sourceConnectionId == "a-to-b")
			bToA = section.id;
		else if (section.sourceConnectionId == "a-to-c")
			cToA = section.id;
	}
	reversedFork.importReport.push_back({"legacy_root", ""});
	reversedFork.routes.push_back({"reversed-fork", {bToA, cToA}, false, "", false});
	// Legacy compatibility cannot turn a wrong-branch switch fork into a regional jump.
	QVERIFY(!bToA.empty());
	QVERIFY(!cToA.empty());
	QVERIFY(hasCode(validateScene(reversedFork), "scene.route.disconnected"));
}

void TestSceneValidator::rejectsLegacyDerivedReversal() {
	const SceneModel switchTopology = switchTopologyScene();
	const SceneSectionInventory switchInventory = buildSceneSectionInventory(switchTopology);
	const std::string aToB = connectionSection(switchInventory, "a-to-b");
	const std::string bToC = connectionSection(switchInventory, "b-to-c");
	SceneModel switchDirectionChange = switchTopology;
	switchDirectionChange.importReport.push_back({"legacy_root", ""});
	switchDirectionChange.routes.push_back(
		{"switch-u-turn", {aToB, bToC, aToB}, false, "", false});
	QVERIFY2(hasCode(validateScene(switchDirectionChange), "scene.route.direction"),
		"legacy provenance cannot hide a connection-derived route reversal");
}

void TestSceneValidator::rejectsLegacyRegionalUTurn() {
	SceneModel regionalSwitchDirectionChange = switchTopologyScene();
	regionalSwitchDirectionChange.blocks = {{"a.block", "switch-a", 1.0},
		{"b.left", "switch-b", 1.0}, {"b.right", "switch-b", 1.0},
		{"c.block", "switch-c", 1.0}};
	std::string regionalAToB;
	std::string regionalBToC;
	for (const auto& section : buildSceneSectionInventory(regionalSwitchDirectionChange).sections) {
		if (section.sourceConnectionId == "a-to-b")
			regionalAToB = section.id;
		else if (section.sourceConnectionId == "b-to-c")
			regionalBToC = section.id;
	}
	regionalSwitchDirectionChange.importReport.push_back({"legacy_root", ""});
	regionalSwitchDirectionChange.routes.push_back(
		{"regional-switch-u-turn", {regionalAToB, regionalBToC, regionalAToB}, false, "", false});
	// Legacy regional bridges cannot suppress both directions of a derived U-turn.
	QVERIFY(!regionalAToB.empty());
	QVERIFY(!regionalBToC.empty());
	QVERIFY(hasCode(validateScene(regionalSwitchDirectionChange), "scene.route.direction"));
	SceneModel mixedRegionalDirectionChange = regionalSwitchDirectionChange;
	mixedRegionalDirectionChange.routes = {{"mixed-regional-switch-u-turn",
		{"b.left", regionalBToC, regionalAToB}, false, "", false}};
	QVERIFY2(hasCode(validateScene(mixedRegionalDirectionChange), "scene.route.direction"),
		"an ordinary transition cannot hide an opposing legacy derived-section direction");
}

void TestSceneValidator::reportsCrossRegionJumps() {
	SceneModel regionJump = completeScene();
	regionJump.tracks.push_back({"region-track"});
	regionJump.nodes.push_back({"region-node-1", "region-track", 100.0, 0.0});
	regionJump.nodes.push_back({"region-node-2", "region-track", 101.0, 0.0});
	regionJump.arcs.push_back({"region-arc", "region-track", "region-node-1", "region-node-2",
		0.0, 0.0, 20.0});
	regionJump.blocks.push_back({"region-block", "region-track", 1.0});
	regionJump.routes.push_back({"region-route", {"block-2", "region-block"}, false, "", false});
	regionJump.importReport.push_back({"legacy_root", ""});
	const auto regionJumpDiagnostics = validateScene(regionJump);
	// Legacy cross-region coordinate discontinuities remain visible and compatible.
	QVERIFY(hasCode(regionJumpDiagnostics, "scene.route.region_jump"));
	QVERIFY(!hasCode(regionJumpDiagnostics, "scene.route.disconnected"));
	SceneModel segmentedRegionJump = regionJump;
	segmentedRegionJump.blocks.back().lengthKm = 0.5;
	segmentedRegionJump.blocks.push_back({"region-block-2", "region-track", 0.5});
	segmentedRegionJump.routes = {{"segmented-region-route",
		{"block-1", "block-2", "region-block-2", "region-block"}, false, "", false}};
	const auto segmentedRegionDiagnostics = validateScene(segmentedRegionJump);
	// Legacy route direction is checked independently on each connected regional segment.
	QVERIFY(hasCode(segmentedRegionDiagnostics, "scene.route.region_jump"));
	QVERIFY(!hasCode(segmentedRegionDiagnostics, "scene.route.direction"));
	regionJump.importReport.clear();
	QVERIFY2(hasCode(validateScene(regionJump), "scene.route.disconnected"),
		"new canonical scenes reject undeclared cross-region route jumps");
}

void TestSceneValidator::reportsUnboundSignal() {
	SceneModel unboundSignal = completeScene();
	unboundSignal.signals[0].protectedSection.clear();
	QVERIFY2(hasCode(validateScene(unboundSignal), "scene.signal.binding.missing"),
		"unbound signals produce an actionable binding diagnostic");
}

void TestSceneValidator::rejectsMalformedSignalBinding() {
	SceneModel invalidSignalBinding = completeScene();
	invalidSignalBinding.signals[0].protectedSection = "@block-1@-10/@block-2@-20";
	QVERIFY2(hasCode(validateScene(invalidSignalBinding), "scene.signal.binding.unresolved"),
		"malformed signal section bindings are rejected");
}

void TestSceneValidator::acceptsBlockSignalFailureTarget() {
	SceneModel directBlockIncident = completeScene();
	directBlockIncident.scenarios[0].incidents[0].target = "block-2";
	QVERIFY2(validateScene(directBlockIncident).empty(),
		"direct base-block signal-failure targets remain compatible");
}

void TestSceneValidator::rejectsAmbiguousSignalFailureTarget() {
	SceneModel ambiguousSignalTarget = completeScene();
	ambiguousSignalTarget.signals[0].id = "block-1";
	ambiguousSignalTarget.scenarios[0].incidents[0].target = "block-1";
	QVERIFY2(hasCode(validateScene(ambiguousSignalTarget), "scene.ref.ambiguous"),
		"signal failures reject an ID that identifies both a signal and section");
}

void TestSceneValidator::validatesNetworkAndTrackAreas() {
	SceneModel validAreas = completeScene();
	validAreas.signallingAreas = {
		{"network-area", 0.0, 2.0, 2, {}},
		{"track-area", 0.25, 1.75, 4, "track-1"},
	};
	QVERIFY2(validateScene(validAreas).empty(),
		"network-wide and track-scoped signalling areas validate");
}

void TestSceneValidator::rejectsDuplicateAreaIds() {
	SceneModel duplicateArea = completeScene();
	duplicateArea.signallingAreas = {{"area", 0.0, 1.0, 2, {}}, {"area", 1.0, 2.0, 2, {}}};
	QVERIFY2(hasCode(validateScene(duplicateArea), "scene.id.duplicate"),
		"signalling area IDs must be unique");
}

void TestSceneValidator::rejectsAreaRangeThatDoesNotIncrease() {
	SceneModel invalidAreaRange = completeScene();
	invalidAreaRange.signallingAreas = {{"area", 1.0, 1.0, 2, {}}};
	QVERIFY2(hasCode(validateScene(invalidAreaRange), "scene.signalling_area.range"),
		"signalling area ranges must increase");
	auto rangeErrors = findAll(validateScene(invalidAreaRange), "scene.signalling_area.range");
	const std::string rangeMessage = "Signalling area area starts at 1.000000 km and ends at 1.000000 km, but its start must be below its end "
									 "(blocks of the network cover 0.000000 to 2.000000 km)";
	// The range error names the area, both values and the extent of the network.
	QCOMPARE(rangeErrors.size(), std::size_t(1));
	QCOMPARE(rangeErrors[0].message, rangeMessage);
	invalidAreaRange.signallingAreas[0].startKm = std::numeric_limits<double>::quiet_NaN();
	QVERIFY2(hasCode(validateScene(invalidAreaRange), "scene.signalling_area.range"),
		"signalling area coordinates must be finite");
}

void TestSceneValidator::rangeErrorNamesTrackWithoutBlocks() {
	SceneModel trackWithoutBlocks = completeScene();
	trackWithoutBlocks.tracks.push_back({"track-2"});
	trackWithoutBlocks.signallingAreas = {{"other", 1.0, 0.5, 2, "track-2"}};
	const auto rangeErrors = findAll(validateScene(trackWithoutBlocks), "scene.signalling_area.range");
	// The range error of an area on a track without blocks says so.
	QCOMPARE(rangeErrors.size(), std::size_t(1));
	QVERIFY(contains(rangeErrors[0].message, "(track track-2 has no blocks)"));
}

void TestSceneValidator::rangeErrorGivesExtentOfTrack() {
	SceneModel invalidTrackRange = completeScene();
	invalidTrackRange.signallingAreas = {{"scoped", 2.5, 1.0, 2, "track-1"}};
	const auto rangeErrors = findAll(validateScene(invalidTrackRange), "scene.signalling_area.range");
	// The range error of a track-scoped area gives the extent of that track.
	QCOMPARE(rangeErrors.size(), std::size_t(1));
	QVERIFY(contains(rangeErrors[0].message, "starts at 2.500000 km and ends at 1.000000 km"));
	QVERIFY(contains(rangeErrors[0].message, "(blocks of track track-1 cover 0.000000 to 2.000000 km)"));
}

void TestSceneValidator::rejectsAreaLevelAboveFive() {
	SceneModel invalidAreaLevel = completeScene();
	invalidAreaLevel.signallingAreas = {{"area", 0.0, 1.0, 6, {}}};
	QVERIFY2(hasCode(validateScene(invalidAreaLevel), "scene.signalling_area.level"),
		"signalling area levels must be between zero and five");
	const auto levelErrors = findAll(validateScene(invalidAreaLevel), "scene.signalling_area.level");
	// The level error names the area and the offending level.
	QCOMPARE(levelErrors.size(), std::size_t(1));
	QCOMPARE(levelErrors[0].message, "Signalling area area has level 6, which is not a signalling system");
}

void TestSceneValidator::resolvesAreaTrack() {
	SceneModel unknownAreaTrack = completeScene();
	unknownAreaTrack.signallingAreas = {{"area", 0.0, 1.0, 2, "missing-track"}};
	QVERIFY2(hasCodeAndPath(validateScene(unknownAreaTrack), "scene.ref.unresolved",
				 "signalling_areas[0].track"),
		"signalling area track references must resolve");
	const auto unknownTrackDiagnostics = validateScene(unknownAreaTrack);
	const auto unknownTrackErrors = findAll(unknownTrackDiagnostics, "scene.ref.unresolved");
	const std::string unknownTrackMessage = "Signalling area area refers to unknown track missing-track. Tracks of the network: track-1. "
											"Blocks of the network cover 0.000000 to 2.000000 km";
	// The unknown track error names the area, the track, the known tracks and the extent of the network.
	QCOMPARE(unknownTrackErrors.size(), std::size_t(1));
	QCOMPARE(unknownTrackErrors[0].message, unknownTrackMessage);
}

void TestSceneValidator::allowsOverlapWithoutSharedSection() {
	SceneModel overlapWithoutSharedSection = completeScene();
	overlapWithoutSharedSection.signallingAreas = {
		{"first", 0.0, 1.5, 2, {}}, {"second", 1.0, 2.0, 3, {}}};
	QVERIFY2(!hasCode(validateRunnableScene(overlapWithoutSharedSection),
				 "scene.signalling_area.conflict"),
		"coordinate overlap is allowed when no complete section receives both levels");
}

void TestSceneValidator::rejectsConflictingNetworkAreas() {
	SceneModel conflictingNetworkAreas = completeScene();
	conflictingNetworkAreas.signallingAreas = {
		{"first", 0.0, 2.0, 2, {}}, {"second", 0.0, 2.0, 3, {}}};
	QVERIFY2(hasCode(validateRunnableScene(conflictingNetworkAreas),
				 "scene.signalling_area.conflict"),
		"network-wide areas cannot assign different levels to one runtime section");
}

void TestSceneValidator::rejectsConflictingTrackAreas() {
	SceneModel conflictingTrackAreas = completeScene();
	conflictingTrackAreas.signallingAreas = {
		{"first", 0.0, 2.0, 2, "track-1"}, {"second", 0.0, 2.0, 3, "track-1"}};
	QVERIFY2(hasCode(validateRunnableScene(conflictingTrackAreas),
				 "scene.signalling_area.conflict"),
		"same-track areas cannot assign different levels to one runtime section");
}

void TestSceneValidator::rejectsConflictOnDerivedSection() {
	const SceneModel conflictingDerivedAreas = conflictingDerivedAreasScene();
	QVERIFY2(hasCode(validateRunnableScene(conflictingDerivedAreas),
				 "scene.signalling_area.conflict"),
		"different track scopes cannot conflict on one derived switch section");
}

// The extent of the blocks of the network and of one track. The connection derives a section of track-1
// that reaches into the blocks of track-2, so a derived section would stretch the extent of track-1.
void TestSceneValidator::measuresBlockExtent() {
	const SceneSectionInventory extentInventory = buildSceneSectionInventory(conflictingDerivedAreasScene());
	bool derivedReachesPastTrack = false;
	for (const SceneSectionDescriptor& section : extentInventory.sections)
		derivedReachesPastTrack |= section.connectionDerived && section.firstTrackId == "track-1" && section.endKm > 2.0;
	const SceneBlockExtent networkExtent = sceneBlockExtent(extentInventory, "");
	// The extent of the blocks of the network spans all tracks.
	QVERIFY(networkExtent.found);
	QCOMPARE_EQ(networkExtent.startKm, 0.0);
	QCOMPARE_EQ(networkExtent.endKm, 4.0);
	const SceneBlockExtent firstTrackExtent = sceneBlockExtent(extentInventory, "track-1");
	// The extent of the blocks of a track leaves out the sections that a connection derives.
	QVERIFY(derivedReachesPastTrack);
	QVERIFY(firstTrackExtent.found);
	QCOMPARE_EQ(firstTrackExtent.startKm, 0.0);
	QCOMPARE_EQ(firstTrackExtent.endKm, 2.0);
	const SceneBlockExtent secondTrackExtent = sceneBlockExtent(extentInventory, "track-2");
	// The extent of the blocks of another track is its own.
	QVERIFY(secondTrackExtent.found);
	QCOMPARE_EQ(secondTrackExtent.startKm, 3.0);
	QCOMPARE_EQ(secondTrackExtent.endKm, 4.0);
	const SceneBlockExtent unknownTrackExtent = sceneBlockExtent(extentInventory, "no-such-track");
	QVERIFY2(!unknownTrackExtent.found, "an unknown track has no block extent");
}

void TestSceneValidator::warnsAboutRouteSectionsWithoutArea() {
	const SceneModel clean = completeScene();
	const std::string levelMissing = "scene.signalling.level.missing";
	SceneModel noAreas = clean;
	noAreas.signallingAreas.clear();
	const auto noAreaDiagnostics = validateRunnableScene(noAreas);
	const SceneDiagnostic* noAreaWarning = findCode(noAreaDiagnostics, levelMissing);
	// Route sections without any signalling area produce one warning.
	if (noAreaWarning == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(noAreaWarning->severity == SceneSeverity::Warning);
	QCOMPARE(noAreaWarning->file, "signalling.json");
	QCOMPARE(noAreaWarning->path, "signalling_areas");
	QVERIFY(noAreaWarning->message.rfind("No signalling area is defined. 2 of 2 route sections", 0) == 0);
	QVERIFY(contains(noAreaWarning->message, "(track track-1)"));
	QVERIFY(contains(noAreaWarning->suggestedFix, "0.000000 to 2.000000 km"));
	// Missing signalling level is a runnable-only warning.
	QVERIFY(!hasErrors(noAreaDiagnostics));
	QVERIFY(!hasCode(validateScene(noAreas), levelMissing));
	QVERIFY2(!hasCode(validateRunnableScene(clean), levelMissing),
		"a network-wide area covering all route sections removes the warning");
}

void TestSceneValidator::partialAreaNamesUncoveredSections() {
	SceneModel partialArea = completeScene();
	partialArea.signallingAreas = {{"partial", 0.0, 1.5, 2, {}}};
	const auto partialDiagnostics = validateRunnableScene(partialArea);
	const SceneDiagnostic* partialWarning = findCode(partialDiagnostics, "scene.signalling.level.missing");
	// A partial area names only the route sections it does not contain.
	if (partialWarning == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(contains(partialWarning->message, "1 of 2 route sections has no signalling system and runs"));
	QVERIFY(contains(partialWarning->message, "block-2"));
	QVERIFY(!contains(partialWarning->message, "block-1"));
	QVERIFY(!contains(partialWarning->message, "No signalling area"));
	QVERIFY(contains(partialWarning->suggestedFix, "1.000000 to 2.000000 km"));
}

void TestSceneValidator::trackAreaCoversDerivedSection() {
	SceneModel scopedArea = conflictingDerivedAreasScene();
	const SceneSectionInventory scopedInventory = buildSceneSectionInventory(scopedArea);
	std::string derivedSectionId;
	for (const auto& section : scopedInventory.sections) {
		if (section.connectionDerived)
			derivedSectionId = section.id;
	}
	scopedArea.routes[0].blocks = {"block-1", "block-2", derivedSectionId, "block-3"};
	scopedArea.signallingAreas = {{"scoped", 0.0, 10.0, 2, "track-1"}};
	const auto scopedDiagnostics = validateRunnableScene(scopedArea);
	const SceneDiagnostic* scopedWarning = findCode(scopedDiagnostics, "scene.signalling.level.missing");
	// A track-scoped area covers its tracks and the derived section that touches them.
	QVERIFY(!derivedSectionId.empty());
	if (scopedWarning == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(contains(scopedWarning->message, "1 of 4 route sections"));
	QVERIFY(contains(scopedWarning->message, "block-3"));
	QVERIFY(contains(scopedWarning->message, "(track track-2)"));
	QVERIFY(!contains(scopedWarning->message, derivedSectionId));
}

void TestSceneValidator::skipsSectionsOnNoRoute() {
	SceneModel unusedSection = completeScene();
	unusedSection.routes[0].blocks = {"block-1"};
	unusedSection.signallingAreas.clear();
	const auto unusedDiagnostics = validateRunnableScene(unusedSection);
	const SceneDiagnostic* unusedWarning = findCode(unusedDiagnostics, "scene.signalling.level.missing");
	// Sections on no route are not reported.
	if (unusedWarning == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(contains(unusedWarning->message, "1 of 1 route sections"));
	QVERIFY(!contains(unusedWarning->message, "block-2"));
}

void TestSceneValidator::sceneWithoutRoutesHasNoLevelWarning() {
	SceneModel noRoutes = completeScene();
	noRoutes.routes.clear();
	noRoutes.signallingAreas.clear();
	QVERIFY2(!hasCode(validateRunnableScene(noRoutes), "scene.signalling.level.missing"),
		"a scene without routes has no route sections to report");
}

// The warning does not depend on the direction of the route and follows the builder at the area edges.
void TestSceneValidator::levelWarningIgnoresRouteDirection() {
	SceneModel reversedLevels = completeScene();
	reversedLevels.routes[0].blocks = {"block-2", "block-1"};
	// The test route runs in decreasing chainage.
	QCOMPARE(buildSceneRouteTraversal(reversedLevels, reversedLevels.routes[0]).direction, -1);
	reversedLevels.signallingAreas.clear();
	// A reversed route without areas names its sections in route order.
	QVERIFY(contains(levelMissingMessage(reversedLevels), "2 of 2 route sections have no signalling system"));
	QVERIFY(contains(levelMissingMessage(reversedLevels), "@block-2@ (track-1 1.000 to 2.000 km), @block-1@ (track-1 0.000 to 1.000 km)"));
	reversedLevels.signallingAreas = {{"partial", 0.0, 1.5, 2, {}}};
	const std::string reversedPartial = levelMissingMessage(reversedLevels);
	// A reversed route gets the same warning as the forward route.
	QVERIFY(contains(reversedPartial, "1 of 2 route sections has no signalling system"));
	QVERIFY(contains(reversedPartial, "@block-2@"));
	QVERIFY(!contains(reversedPartial, "@block-1@"));
	reversedLevels.signallingAreas = {{"all", 0.0, 2.0, 2, {}}};
	QVERIFY2(levelMissingMessage(reversedLevels).empty(), "a reversed route covered by an area has no warning");
}

void TestSceneValidator::levelWarningFollowsAreaEdges() {
	SceneModel edges = completeScene();
	edges.signallingAreas = {{"first", 0.0, 1.0, 2, {}}};
	std::string edgeMessage = levelMissingMessage(edges);
	// A section that ends exactly at the area end is covered.
	QVERIFY(contains(edgeMessage, "1 of 2 route sections"));
	QVERIFY(contains(edgeMessage, "@block-2@"));
	QVERIFY(!contains(edgeMessage, "@block-1@"));
	edges.signallingAreas = {{"first", 0.0, 1.0 - 5e-9, 2, {}}};
	QVERIFY2(contains(levelMissingMessage(edges), "1 of 2 route sections"),
		"an area end just inside the tolerance still covers the section");
	edges.signallingAreas = {{"first", 0.0, 1.0 - 1e-7, 2, {}}};
	QVERIFY2(contains(levelMissingMessage(edges), "2 of 2 route sections"),
		"an area end outside the tolerance does not cover the section");
	edges.signallingAreas = {{"second", 1.0 + 5e-9, 2.0, 2, {}}};
	edgeMessage = levelMissingMessage(edges);
	// An area start just inside the tolerance still covers the section.
	QVERIFY(contains(edgeMessage, "1 of 2 route sections"));
	QVERIFY(contains(edgeMessage, "@block-1@"));
	QVERIFY(!contains(edgeMessage, "@block-2@"));
	edges.signallingAreas = {{"second", 1.0 + 1e-7, 2.0, 2, {}}};
	QVERIFY2(contains(levelMissingMessage(edges), "2 of 2 route sections"),
		"an area start outside the tolerance does not cover the section");
	edges.signallingAreas = {{"first", 0.0, 1.0, 2, {}}, {"second", 1.0, 2.0, 3, {}}};
	// Adjacent areas that meet on a section edge cover both sections without a conflict.
	QVERIFY(levelMissingMessage(edges).empty());
	QVERIFY(!hasCode(validateRunnableScene(edges), "scene.signalling_area.conflict"));
	edges.signallingAreas = {{"first", 0.0, 1.5, 2, {}}, {"second", 1.5, 2.0, 3, {}}};
	edgeMessage = levelMissingMessage(edges);
	// A section that crosses the edge between two areas is reported.
	QVERIFY(contains(edgeMessage, "1 of 2 route sections"));
	QVERIFY(contains(edgeMessage, "@block-2@"));
	edges.signallingAreas.push_back({"bridge", 0.5, 2.0, 3, {}});
	QVERIFY2(levelMissingMessage(edges).empty(),
		"a third area that contains the straddling section removes the warning");
}

// Conflicts are reported once for each pair of areas, with the number of sections and where they lie.
void TestSceneValidator::reportsConflictOncePerPair() {
	SceneModel conflictingNetworkAreas = completeScene();
	conflictingNetworkAreas.signallingAreas = {
		{"first", 0.0, 2.0, 2, {}}, {"second", 0.0, 2.0, 3, {}}};
	const auto pairDiagnostics = findAll(validateRunnableScene(conflictingNetworkAreas), "scene.signalling_area.conflict");
	// Two areas that disagree about two sections give one conflict that names both areas, levels and the sections.
	QCOMPARE(pairDiagnostics.size(), std::size_t(1));
	QCOMPARE(pairDiagnostics[0].itemId, "second");
	QCOMPARE(pairDiagnostics[0].relatedId, "first");
	QCOMPARE(pairDiagnostics[0].path, "signalling_areas[1]");
	QCOMPARE(pairDiagnostics[0].message, "Signalling area first (2 ETCS Level 2 fixed block) and signalling area "
										 "second (3 ETCS Level 3 moving block) assign different levels to 4 sections, the first being "
										 "@block-1@ (track-1 0.000 to 1.000 km), between 0.000000 and 2.000000 km");
}

void TestSceneValidator::namesTheOneConflictingSection() {
	SceneModel singleConflict = completeScene();
	singleConflict.signallingAreas = {{"wide", 0.0, 2.0, 0, {}}, {"narrow", 1.0, 2.0, 5, {}}};
	const auto singleConflictDiagnostics = findAll(validateRunnableScene(singleConflict), "scene.signalling_area.conflict");
	const std::string singleConflictMessage = "Signalling area wide (0 ATB fixed block) and signalling area narrow "
											  "(5 BACC track circuits) assign different levels to 1 section: "
											  "@block-2@ (track-1 1.000 to 2.000 km), between 1.000000 and 2.000000 km";
	// A conflict about one section names that section and its range.
	QCOMPARE(singleConflictDiagnostics.size(), std::size_t(1));
	QCOMPARE(singleConflictDiagnostics[0].message, singleConflictMessage);
}

void TestSceneValidator::agreeingOrSeparateAreasDoNotConflict() {
	const std::string conflictCode = "scene.signalling_area.conflict";
	const SceneModel clean = completeScene();
	SceneModel overlapWithoutSharedSection = clean;
	overlapWithoutSharedSection.signallingAreas = {
		{"first", 0.0, 1.5, 2, {}}, {"second", 1.0, 2.0, 3, {}}};
	// Areas that agree or share no complete section give no conflict.
	QVERIFY(findAll(validateRunnableScene(clean), conflictCode).empty());
	QVERIFY(findAll(validateRunnableScene(overlapWithoutSharedSection), conflictCode).empty());
}

void TestSceneValidator::sameLevelOverlapDoesNotConflict() {
	SceneModel sameLevelOverlap = completeScene();
	sameLevelOverlap.signallingAreas = {{"a", 0.0, 2.0, 2, {}}, {"b", 0.0, 2.0, 2, "track-1"}, {"c", 1.0, 2.0, 2, {}}};
	QVERIFY2(findAll(validateRunnableScene(sameLevelOverlap), "scene.signalling_area.conflict").empty(),
		"overlapping areas with the same level give no conflict");
}

// An area edge inside a route section leaves that section out of the area.
void TestSceneValidator::warnsAboutAreaEndInsideSection() {
	const std::string splitCode = "scene.signalling_area.splits_section";
	SceneModel splitEnd = completeScene();
	splitEnd.signallingAreas = {{"head", 0.0, 1.5, 2, {}}};
	const auto splitEndDiagnostics = validateRunnableScene(splitEnd);
	const auto splitEndWarnings = findAll(splitEndDiagnostics, splitCode);
	// An area end inside a route section gives one warning that names the section, the edge and the section range.
	QCOMPARE(splitEndWarnings.size(), std::size_t(1));
	QVERIFY(splitEndWarnings[0].severity == SceneSeverity::Warning);
	QCOMPARE(splitEndWarnings[0].file, "signalling.json");
	QCOMPARE(splitEndWarnings[0].itemId, "head");
	QCOMPARE(splitEndWarnings[0].path, "signalling_areas[0].end_km");
	QCOMPARE(splitEndWarnings[0].relatedId, "@block-2@");
	QCOMPARE(splitEndWarnings[0].message, "The end of signalling area head (1.500000 km) lies inside route section "
										  "@block-2@ (track-1 1.000 to 2.000 km), so the section is not part of the area");
	QVERIFY(contains(splitEndWarnings[0].suggestedFix, "1.000000 or 2.000000 km"));
	QVERIFY(!hasErrors(splitEndDiagnostics));
	QVERIFY(!hasCode(validateScene(splitEnd), splitCode));
}

void TestSceneValidator::warnsAboutAreaStartInsideSection() {
	SceneModel splitStart = completeScene();
	splitStart.signallingAreas = {{"tail", 0.5, 2.0, 2, {}}};
	const auto splitStartWarnings = findAll(validateRunnableScene(splitStart), "scene.signalling_area.splits_section");
	// An area start inside a route section gives one warning.
	QCOMPARE(splitStartWarnings.size(), std::size_t(1));
	QCOMPARE(splitStartWarnings[0].path, "signalling_areas[0].start_km");
	QCOMPARE(splitStartWarnings[0].message, "The start of signalling area tail (0.500000 km) lies inside route section "
											"@block-1@ (track-1 0.000 to 1.000 km), so the section is not part of the area");
}

void TestSceneValidator::warnsAboutEachCuttingEdge() {
	SceneModel splitBoth = completeScene();
	splitBoth.signallingAreas = {{"inner", 0.5, 1.5, 2, {}}};
	// Each edge that cuts a section gives its own warning.
	QCOMPARE(findAll(validateRunnableScene(splitBoth), "scene.signalling_area.splits_section").size(), std::size_t(2));
}

void TestSceneValidator::skipsCutSectionOnNoRoute() {
	SceneModel splitOffRoute = completeScene();
	splitOffRoute.routes[0].blocks = {"block-1"};
	splitOffRoute.signallingAreas = {{"head", 0.0, 1.5, 2, {}}};
	QVERIFY2(findAll(validateRunnableScene(splitOffRoute), "scene.signalling_area.splits_section").empty(),
		"an edge inside a section that is on no route gives no warning");
}

void TestSceneValidator::alignedAreaEdgeGivesNoSplitWarning_data() {
	QTest::addColumn<double>("startKm");
	QTest::addColumn<double>("endKm");
	QTest::addColumn<QString>("track");
	QTest::newRow("exact") << 0.0 << 1.0 << QString();
	QTest::newRow("inside") << 0.0 << 1.0 - 5e-9 << QString();
	QTest::newRow("start") << 1.0 + 5e-9 << 2.0 << QString();
	QTest::newRow("all") << 0.0 << 2.0 << QString("track-1");
}

void TestSceneValidator::alignedAreaEdgeGivesNoSplitWarning() {
	QFETCH(double, startKm);
	QFETCH(double, endKm);
	QFETCH(QString, track);
	SceneModel aligned = completeScene();
	aligned.signallingAreas = {SceneSignallingArea{QTest::currentDataTag(), startKm, endKm, 2, track.toStdString()}};
	QVERIFY2(findAll(validateRunnableScene(aligned), "scene.signalling_area.splits_section").empty(),
		"an area edge on a section edge, within the tolerance, gives no warning");
}

void TestSceneValidator::oneWarningNamesSectionsOfOtherTracks() {
	SceneModel splitMany = completeScene();
	splitMany.tracks.push_back({"track-2"});
	splitMany.nodes.push_back({"node-4", "track-2", 0.0, 1.0});
	splitMany.nodes.push_back({"node-5", "track-2", 2.0, 1.0});
	splitMany.arcs.push_back({"arc-3", "track-2", "node-4", "node-5", 0.0, 0.0, 35.0});
	splitMany.blocks.push_back({"block-3", "track-2", 2.0});
	splitMany.routes[0].blocks = {"block-1", "block-2", "block-3"};
	splitMany.signallingAreas = {{"head", 0.0, 1.5, 2, {}}};
	const auto splitManyWarnings = findAll(validateRunnableScene(splitMany), "scene.signalling_area.splits_section");
	// An edge that cuts sections of several tracks gives one warning that names the others.
	QCOMPARE(splitManyWarnings.size(), std::size_t(1));
	QVERIFY(contains(splitManyWarnings[0].message, "@block-2@ (track-1 1.000 to 2.000 km), so"));
	QVERIFY(contains(splitManyWarnings[0].message, ". @block-3@ (track-2 0.000 to 2.000 km) is cut the same way"));
}

// An area that contains no complete section.
void TestSceneValidator::warnsAboutAreaOutsideNetwork() {
	const std::string emptyCode = "scene.signalling_area.empty";
	SceneModel emptyArea = completeScene();
	emptyArea.signallingAreas = {{"far", 5.0, 6.0, 2, {}}, {"a", 0.0, 2.0, 2, {}}};
	const auto emptyDiagnostics = validateRunnableScene(emptyArea);
	const auto emptyWarnings = findAll(emptyDiagnostics, emptyCode);
	// An area outside the network gives one warning with the extent of the network.
	QCOMPARE(emptyWarnings.size(), std::size_t(1));
	QVERIFY(emptyWarnings[0].severity == SceneSeverity::Warning);
	QCOMPARE(emptyWarnings[0].file, "signalling.json");
	QCOMPARE(emptyWarnings[0].itemId, "far");
	QCOMPARE(emptyWarnings[0].path, "signalling_areas[0]");
	QCOMPARE(emptyWarnings[0].message, "Signalling area far (5.000000 to 6.000000 km) contains no complete section "
									   "(blocks of the network cover 0.000000 to 2.000000 km)");
	QVERIFY(!hasErrors(emptyDiagnostics));
	QVERIFY(!hasCode(validateScene(emptyArea), emptyCode));
}

void TestSceneValidator::areaInsideOneSectionIsEmpty() {
	SceneModel insideSection = completeScene();
	insideSection.signallingAreas = {{"small", 0.2, 0.8, 2, {}}, {"a", 0.0, 2.0, 2, {}}};
	const auto insideWarnings = findAll(validateRunnableScene(insideSection), "scene.signalling_area.empty");
	// An area inside one section contains no section and its edges cut that section.
	QCOMPARE(insideWarnings.size(), std::size_t(1));
	QCOMPARE(insideWarnings[0].itemId, "small");
	QCOMPARE(findAll(validateRunnableScene(insideSection), "scene.signalling_area.splits_section").size(), std::size_t(2));
}

void TestSceneValidator::emptyTrackAreaGivesExtentOfTrack() {
	SceneModel trackExtent = completeScene();
	trackExtent.signallingAreas = {{"far", 5.0, 6.0, 2, "track-1"}, {"a", 0.0, 2.0, 2, {}}};
	const auto trackExtentWarnings = findAll(validateRunnableScene(trackExtent), "scene.signalling_area.empty");
	// A track-scoped area outside its track gives the extent of that track.
	QCOMPARE(trackExtentWarnings.size(), std::size_t(1));
	QVERIFY(contains(trackExtentWarnings[0].message, "blocks of track track-1 cover 0.000000 to 2.000000 km"));
}

void TestSceneValidator::invalidAreasGetNoEmptyOrSplitWarning() {
	SceneModel unusableAreas = completeScene();
	unusableAreas.signallingAreas = {{"inverted", 2.0, 0.0, 2, {}}, {"level", 0.0, 2.0, 7, {}},
		{"track", 0.0, 2.0, 2, "missing-track"}, {"a", 0.0, 2.0, 2, {}}};
	const auto unusableDiagnostics = validateRunnableScene(unusableAreas);
	// Areas that are already invalid get no empty or split warning.
	QVERIFY(findAll(unusableDiagnostics, "scene.signalling_area.empty").empty());
	QVERIFY(findAll(unusableDiagnostics, "scene.signalling_area.splits_section").empty());
}

void TestSceneValidator::correctSceneGetsNoAreaWarning_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(std::size(kCorrectAreaScenes)); ++index)
		QTest::newRow(kCorrectAreaScenes[index].name) << index;
}

void TestSceneValidator::correctSceneGetsNoAreaWarning() {
	QFETCH(int, index);
	SceneModel correct = completeScene();
	kCorrectAreaScenes[index].apply(correct);
	const auto correctDiagnostics = validateRunnableScene(correct);
	// A correct scene gets no area warning.
	QVERIFY(!hasCode(correctDiagnostics, "scene.signalling_area.empty"));
	QVERIFY(!hasCode(correctDiagnostics, "scene.signalling_area.splits_section"));
	QVERIFY(!hasCode(correctDiagnostics, "scene.signalling_area.conflict"));
}

// The warning about route sections without a level names the stretches and the areas next to them.
void TestSceneValidator::fixWithoutAreasGivesNetworkRange() {
	SceneModel noAreas = completeScene();
	noAreas.signallingAreas.clear();
	const auto stretchNone = findAll(validateRunnableScene(noAreas), "scene.signalling.level.missing");
	const std::string stretchNoneFix = "In Infrastructure > Signalling areas add a network-wide area covering "
									   "0.000000 to 2.000000 km, or a track-scoped area for each track listed";
	// Without areas the fix gives the range of the network and no list of stretches.
	QCOMPARE(stretchNone.size(), std::size_t(1));
	QCOMPARE(stretchNone[0].suggestedFix, stretchNoneFix);
}

void TestSceneValidator::namesAreaBeforeStretch() {
	SceneModel partialArea = completeScene();
	partialArea.signallingAreas = {{"partial", 0.0, 1.5, 2, {}}};
	const auto stretchPartial = findAll(validateRunnableScene(partialArea), "scene.signalling.level.missing");
	const std::string stretchPartialMessage =
		"1 of 2 route sections has no signalling system and runs without signalling: @block-2@ (track-1 1.000 to 2.000 km) (track track-1)";
	const std::string stretchPartialFix = "or a track-scoped area for each track listed. Without a signalling system: "
										  "track-1 1.000000 to 2.000000 km (after area partial)";
	// A stretch after an area names that area.
	QCOMPARE(stretchPartial.size(), std::size_t(1));
	QCOMPARE(stretchPartial[0].message, stretchPartialMessage);
	QVERIFY(contains(stretchPartial[0].suggestedFix, stretchPartialFix));
}

void TestSceneValidator::namesBothAreasAroundStretch() {
	SceneModel gapBetween = conflictingDerivedAreasScene();
	gapBetween.routes[0].blocks = {"block-3"};
	gapBetween.signallingAreas = {{"left", 0.0, 3.0, 2, "track-2"}, {"right", 4.0, 5.0, 2, {}}};
	const auto stretchBetween = findAll(validateRunnableScene(gapBetween), "scene.signalling.level.missing");
	const std::string stretchBetweenFix =
		". Without a signalling system: track-2 3.000000 to 4.000000 km (between area left and area right)";
	// A stretch between two areas names both.
	QCOMPARE(stretchBetween.size(), std::size_t(1));
	QVERIFY(contains(stretchBetween[0].suggestedFix, stretchBetweenFix));
}

void TestSceneValidator::givesEachTrackItsOwnStretch() {
	SceneModel gapBefore = conflictingDerivedAreasScene();
	gapBefore.routes[0].blocks = {"block-1", "block-2", "block-3"};
	gapBefore.signallingAreas = {{"right", 4.0, 5.0, 2, {}}};
	const auto stretchBefore = findAll(validateRunnableScene(gapBefore), "scene.signalling.level.missing");
	const std::string stretchBeforeFix = "track-1 0.000000 to 2.000000 km (before area right), "
										 "track-2 3.000000 to 4.000000 km (before area right)";
	// Each track gets its own stretch, before the area that follows it.
	QCOMPARE(stretchBefore.size(), std::size_t(1));
	QVERIFY(contains(stretchBefore[0].suggestedFix, stretchBeforeFix));
}

void TestSceneValidator::namesAreaInsideStretch() {
	SceneModel splitBoth = completeScene();
	splitBoth.signallingAreas = {{"inner", 0.5, 1.5, 2, {}}};
	const auto stretchInside = findAll(validateRunnableScene(splitBoth), "scene.signalling.level.missing");
	// A stretch with an area inside it says so.
	QCOMPARE(stretchInside.size(), std::size_t(1));
	QVERIFY(contains(stretchInside[0].suggestedFix, "track-1 0.000000 to 2.000000 km (area inner lies inside it)"));
}

void TestSceneValidator::listsSeparateStretchesOfTrack() {
	SceneModel gapRuns = completeScene();
	gapRuns.blocks = {{"block-1", "track-1", 1.0}, {"block-2", "track-1", 1.0}, {"block-3", "track-1", 1.0}};
	gapRuns.nodes.push_back({"node-4", "track-1", 3.0, 0.0});
	gapRuns.arcs.push_back({"arc-3", "track-1", "node-3", "node-4", 0.0, 0.0, 35.0});
	gapRuns.routes[0].blocks = {"block-1", "block-2", "block-3"};
	gapRuns.signallingAreas = {{"middle", 1.0, 2.0, 2, {}}};
	const auto stretchRuns = findAll(validateRunnableScene(gapRuns), "scene.signalling.level.missing");
	// Separate uncovered stretches of one track are listed one by one.
	QCOMPARE(stretchRuns.size(), std::size_t(1));
	QVERIFY(contains(stretchRuns[0].message, "2 of 3 route sections have no signalling system"));
	QVERIFY(contains(stretchRuns[0].suggestedFix, "track-1 0.000000 to 1.000000 km (before area middle), "
												  "track-1 2.000000 to 3.000000 km (after area middle)"));
}

void TestSceneValidator::namesSignallingLevels_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("label");
	for (const auto& entry : kLevelLabels)
		QTest::newRow(entry.second) << entry.first << QString(entry.second);
}

void TestSceneValidator::namesSignallingLevels() {
	QFETCH(int, level);
	QFETCH(QString, label);
	// A signalling level has its label.
	QCOMPARE(signallingLevelName(level), label.toStdString());
}

void TestSceneValidator::describesSignallingLevels() {
	std::vector<std::string> levelDescriptions;
	for (const auto& entry : kLevelLabels)
		levelDescriptions.push_back(signallingLevelDescription(entry.first));
	QVERIFY2(std::find(levelDescriptions.begin(), levelDescriptions.end(), "") == levelDescriptions.end(),
		"every signalling level has a description");
	// The valid levels differ in description and the invalid ones say which levels are valid.
	QCOMPARE(std::set<std::string>(levelDescriptions.begin(), levelDescriptions.begin() + 7).size(), std::size_t(7));
	QCOMPARE(levelDescriptions[7], "Valid levels are 0 to 5.");
	QCOMPARE(levelDescriptions[8], levelDescriptions[7]);
}

// The numbers, the range and the unset value of the signalling levels.
void TestSceneValidator::numbersSignallingLevels_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(std::size(kLevelNumbers)); ++index)
		QTest::addRow("%d", kLevelNumbers[index].second) << index;
}

void TestSceneValidator::numbersSignallingLevels() {
	QFETCH(int, index);
	// A signalling level has the number of the file format.
	QCOMPARE(levelValue(kLevelNumbers[index].first), kLevelNumbers[index].second);
}

void TestSceneValidator::acceptsLevelsZeroToFive_data() {
	QTest::addColumn<int>("level");
	for (int level = 0; level <= 5; ++level)
		QTest::addRow("%d", level) << level;
}

void TestSceneValidator::acceptsLevelsZeroToFive() {
	QFETCH(int, level);
	QVERIFY2(isValidSignallingLevel(level), "the numbers 0 to 5 are signalling levels");
}

// Numbers outside 0 to 5.
static void addInvalidLevelRows() {
	QTest::addColumn<int>("level");
	for (const int level : {-1, 6, kSignallingLevelUnset, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()})
		QTest::addRow("%d", level) << level;
}

void TestSceneValidator::rejectsLevelsOutsideZeroToFive_data() {
	addInvalidLevelRows();
}

void TestSceneValidator::rejectsLevelsOutsideZeroToFive() {
	QFETCH(int, level);
	QVERIFY2(!isValidSignallingLevel(level), "numbers outside 0 to 5 are not signalling levels");
}

void TestSceneValidator::fixedBlockLevels_data() {
	QTest::addColumn<int>("level");
	for (const int level : {levelValue(SignallingLevel::Atb), levelValue(SignallingLevel::EtcsLevel1), levelValue(SignallingLevel::EtcsLevel2),
			 levelValue(SignallingLevel::Bacc)})
		QTest::addRow("%d", level) << level;
}

void TestSceneValidator::fixedBlockLevels() {
	QFETCH(int, level);
	// Levels 0, 1, 2 and 5 are fixed block levels.
	QVERIFY(isFixedBlockLevel(level));
	QVERIFY(!isMovingBlockLevel(level));
}

void TestSceneValidator::movingBlockLevels_data() {
	QTest::addColumn<int>("level");
	for (const int level : {levelValue(SignallingLevel::EtcsLevel3), levelValue(SignallingLevel::VirtualCoupling)})
		QTest::addRow("%d", level) << level;
}

void TestSceneValidator::movingBlockLevels() {
	QFETCH(int, level);
	// Levels 3 and 4 are moving block levels.
	QVERIFY(isMovingBlockLevel(level));
	QVERIFY(!isFixedBlockLevel(level));
}

void TestSceneValidator::levelsOutsideZeroToFiveHaveNoKind_data() {
	addInvalidLevelRows();
}

void TestSceneValidator::levelsOutsideZeroToFiveHaveNoKind() {
	QFETCH(int, level);
	// Numbers outside 0 to 5 are in neither kind of level.
	QVERIFY(!isFixedBlockLevel(level));
	QVERIFY(!isMovingBlockLevel(level));
}

void TestSceneValidator::storesUnsetLevel() {
	// The unset level has its stored value.
	QCOMPARE(kSignallingLevelUnset, -99999999);
}

void TestSceneValidator::acceptsAreaOfLevelFive() {
	SceneModel highestAreaLevel = completeScene();
	highestAreaLevel.signallingAreas = {{"area", 0.0, 1.0, 5, {}}};
	QVERIFY2(findAll(validateScene(highestAreaLevel), "scene.signalling_area.level").empty(),
		"an area of level 5 has a valid level");
}

void TestSceneValidator::rejectsAreaOfLevelMinusOne() {
	SceneModel negativeAreaLevel = completeScene();
	negativeAreaLevel.signallingAreas = {{"area", 0.0, 1.0, -1, {}}};
	const auto negativeLevelErrors = findAll(validateScene(negativeAreaLevel), "scene.signalling_area.level");
	// An area of level -1 has an invalid level.
	QCOMPARE(negativeLevelErrors.size(), std::size_t(1));
	QCOMPARE(negativeLevelErrors[0].message, "Signalling area area has level -1, which is not a signalling system");
}

void TestSceneValidator::invalidLevelAreaIsNotEmpty() {
	SceneModel invalidAreaLevel = completeScene();
	invalidAreaLevel.signallingAreas = {{"area", 0.0, 1.0, 6, {}}};
	QVERIFY2(findAll(validateRunnableScene(invalidAreaLevel), "scene.signalling_area.empty").empty(),
		"an area with an invalid level takes no part in the warning about empty areas");
}

void TestSceneValidator::areaWithoutSystemHasOwnMessage() {
	SceneModel unchosenAreaSystem = completeScene();
	unchosenAreaSystem.signallingAreas = {{"area", 0.0, 1.0, kSignallingLevelUnset, "track-1"}};
	const auto unchosenSystemErrors = findAll(validateScene(unchosenAreaSystem), "scene.signalling_area.level");
	// An area without a chosen signalling system has its own message and fix.
	QCOMPARE(unchosenSystemErrors.size(), std::size_t(1));
	QVERIFY(unchosenSystemErrors[0].severity == SceneSeverity::Error);
	QCOMPARE(unchosenSystemErrors[0].message, "Signalling area area has no signalling system");
	QCOMPARE(unchosenSystemErrors[0].file, "signalling.json");
	QCOMPARE(unchosenSystemErrors[0].itemType, "signalling_area");
	QCOMPARE(unchosenSystemErrors[0].itemId, "area");
	QCOMPARE(unchosenSystemErrors[0].path, "signalling_areas[0].level");
	QCOMPARE(unchosenSystemErrors[0].relatedId, "track-1");
	QCOMPARE(unchosenSystemErrors[0].suggestedFix, "Choose a signalling system (level 0 to 5) for the area in Infrastructure > Signalling areas");
}

void TestSceneValidator::otherInvalidLevelKeepsLevelMessage() {
	SceneModel nearUnsetLevel = completeScene();
	nearUnsetLevel.signallingAreas = {{"area", 0.0, 1.0, kSignallingLevelUnset + 1, "track-1"}};
	const auto nearUnsetErrors = findAll(validateScene(nearUnsetLevel), "scene.signalling_area.level");
	// Any other level outside 0 to 5 keeps the level message and fix.
	QCOMPARE(nearUnsetErrors.size(), std::size_t(1));
	QCOMPARE(nearUnsetErrors[0].message, "Signalling area area has level -99999998, which is not a signalling system");
	QCOMPARE(nearUnsetErrors[0].relatedId, "track-1");
	QCOMPARE(nearUnsetErrors[0].suggestedFix, "Choose a signalling system (level 0 to 5)");
}

void TestSceneValidator::networkAreaDecidesItsSections() {
	const SceneSignallingAnalysis cleanAnalysis = analyze(completeScene());
	// A network-wide area decides the level of the sections it contains.
	QCOMPARE(sectionOf(cleanAnalysis, "@block-1@").level, 0);
	QCOMPARE(sectionOf(cleanAnalysis, "@block-1@").decidingArea, std::size_t(0));
	QCOMPARE(sectionOf(cleanAnalysis, "@block-2@").level, 0);
	QVERIFY(sectionOf(cleanAnalysis, "@block-2@").onRoute);
	QVERIFY(sectionOf(cleanAnalysis, "@block-1@").conflicts.empty());
	QVERIFY2(cleanAnalysis.section("@no-such-block@") == nullptr, "an unknown section has no analysis");
	// An area that holds every section counts them and splits none.
	QCOMPARE(cleanAnalysis.areas.size(), std::size_t(1));
	QCOMPARE_GE(cleanAnalysis.areas[0].sectionCount, std::size_t(2));
	QCOMPARE(cleanAnalysis.areas[0].routeSectionCount, std::size_t(2));
	QVERIFY(cleanAnalysis.areas[0].sectionsSplitByStart.empty());
	QVERIFY(cleanAnalysis.areas[0].sectionsSplitByEnd.empty());
}

void TestSceneValidator::trackAreaOverridesNetworkArea() {
	SceneModel scoped = completeScene();
	scoped.signallingAreas = {{"network", 0.0, 2.0, 1, {}}, {"track", 0.0, 1.0, 3, "track-1"},
		{"elsewhere", 0.0, 2.0, 5, "track-2"}};
	const SceneSignallingAnalysis scopedAnalysis = analyze(scoped);
	// A track-scoped area overrides the network-wide area without a conflict.
	QCOMPARE(sectionOf(scopedAnalysis, "@block-1@").level, 3);
	QCOMPARE(sectionOf(scopedAnalysis, "@block-1@").decidingArea, std::size_t(1));
	QVERIFY(sectionOf(scopedAnalysis, "@block-1@").conflicts.empty());
	// The network-wide area decides where the track-scoped area does not reach.
	QCOMPARE(sectionOf(scopedAnalysis, "@block-2@").level, 1);
	QCOMPARE(sectionOf(scopedAnalysis, "@block-2@").decidingArea, std::size_t(0));
	// An area counts the sections it contains even when another area decides them, and none on another track.
	QCOMPARE(scopedAnalysis.areas[0].routeSectionCount, std::size_t(2));
	QCOMPARE(scopedAnalysis.areas[1].routeSectionCount, std::size_t(1));
	QCOMPARE(scopedAnalysis.areas[2].sectionCount, std::size_t(0));
}

void TestSceneValidator::listsConflictsInAreaOrder() {
	SceneModel conflicting = completeScene();
	conflicting.signallingAreas = {{"a", 0.0, 2.0, 2, {}}, {"b", 0.0, 1.0, 2, {}}, {"c", 0.0, 2.0, 3, {}},
		{"d", 0.0, 2.0, 4, {}}, {"t1", 0.0, 2.0, 1, "track-1"}, {"t2", 1.0, 2.0, 5, "track-1"}};
	const SceneSignallingAnalysis conflictAnalysis = analyze(conflicting);
	const SceneSectionSignalling conflictOne = sectionOf(conflictAnalysis, "@block-1@");
	// Areas that disagree with the first area of their scope are listed as conflicts in area order.
	QCOMPARE(conflictOne.level, 1);
	QCOMPARE(conflictOne.decidingArea, std::size_t(4));
	QCOMPARE(conflictOne.conflicts.size(), std::size_t(2));
	QCOMPARE(conflictOne.conflicts[0].firstArea, std::size_t(0));
	QCOMPARE(conflictOne.conflicts[0].area, std::size_t(2));
	QVERIFY(!conflictOne.conflicts[0].trackScoped);
	QCOMPARE(conflictOne.conflicts[1].area, std::size_t(3));
	QVERIFY(!conflictOne.conflicts[1].trackScoped);
	const SceneSectionSignalling conflictTwo = sectionOf(conflictAnalysis, "@block-2@");
	// Conflicts of the network-wide scope come before those of the track scope.
	QCOMPARE(conflictTwo.level, 1);
	QCOMPARE(conflictTwo.conflicts.size(), std::size_t(3));
	QVERIFY(conflictTwo.conflicts[2].trackScoped);
	QCOMPARE(conflictTwo.conflicts[2].firstArea, std::size_t(4));
	QCOMPARE(conflictTwo.conflicts[2].area, std::size_t(5));
	const auto conflictingRun = validateRunnableScene(conflicting);
	std::vector<std::string> conflictErrors;
	for (const SceneDiagnostic& diagnostic : findAll(conflictingRun, "scene.signalling_area.conflict")) {
		// An area conflict is an error on the signalling file.
		QVERIFY(diagnostic.severity == SceneSeverity::Error);
		QCOMPARE(diagnostic.file, "signalling.json");
		QCOMPARE(diagnostic.itemType, "signalling_area");
		conflictErrors.push_back(diagnostic.itemId + " " + diagnostic.path + " " + diagnostic.relatedId);
	}
	// The validator reports one conflict for each pair of areas that disagree about a section.
	QCOMPARE(conflictErrors, std::vector<std::string>({"c signalling_areas[2] a", "d signalling_areas[3] a", "t2 signalling_areas[5] t1"}));
}

void TestSceneValidator::firstOfAgreeingAreasDecides() {
	SceneModel agreeing = completeScene();
	agreeing.signallingAreas = {{"a", 0.0, 2.0, 2, {}}, {"b", 0.0, 1.5, 2, {}}};
	// Areas that give the same level do not conflict and the first one decides.
	QVERIFY(sectionOf(analyze(agreeing), "@block-1@").conflicts.empty());
	QCOMPARE(sectionOf(analyze(agreeing), "@block-1@").decidingArea, std::size_t(0));
}

void TestSceneValidator::areaEdgesNameCutSections() {
	SceneModel splitting = completeScene();
	splitting.signallingAreas = {{"head", 0.0, 1.5, 2, {}}, {"tail", 0.5, 2.0, 3, {}}};
	const SceneSignallingAnalysis splitAnalysis = analyze(splitting);
	// An area edge names the sections it cuts through.
	QVERIFY(listed(splitAnalysis.areas[0].sectionsSplitByEnd, "@block-2@"));
	QVERIFY(!listed(splitAnalysis.areas[0].sectionsSplitByEnd, "@block-1@"));
	QVERIFY(splitAnalysis.areas[0].sectionsSplitByStart.empty());
	QVERIFY(listed(splitAnalysis.areas[1].sectionsSplitByStart, "@block-1@"));
	QVERIFY(!listed(splitAnalysis.areas[1].sectionsSplitByStart, "@block-2@"));
	QVERIFY(splitAnalysis.areas[1].sectionsSplitByEnd.empty());
	// A section that crosses the edge of an area is not counted for it.
	QCOMPARE(splitAnalysis.areas[0].routeSectionCount, std::size_t(1));
	QCOMPARE(splitAnalysis.areas[1].routeSectionCount, std::size_t(1));
	QCOMPARE(sectionOf(splitAnalysis, "@block-1@").level, 2);
	QCOMPARE(sectionOf(splitAnalysis, "@block-2@").level, 3);
	splitting.signallingAreas = {{"head", 0.0, 1.5, 2, {}}, {"tail", 1.5, 2.0, 3, {}}};
	// A section cut by the edge between two areas has no level.
	QCOMPARE(sectionOf(analyze(splitting), "@block-2@").level, kSignallingLevelUnset);
	QCOMPARE(sectionOf(analyze(splitting), "@block-2@").decidingArea, SceneSectionSignalling::kNoArea);
}

void TestSceneValidator::areaEdgesFollowTolerance() {
	SceneModel tolerance = completeScene();
	tolerance.signallingAreas = {{"in", 0.0, 1.0 - 5e-9, 2, {}}};
	SceneSignallingAnalysis toleranceAnalysis = analyze(tolerance);
	// An area end just inside the tolerance holds the section and does not cut it.
	QCOMPARE(sectionOf(toleranceAnalysis, "@block-1@").level, 2);
	QVERIFY(!listed(toleranceAnalysis.areas[0].sectionsSplitByEnd, "@block-1@"));
	tolerance.signallingAreas = {{"out", 0.0, 1.0 - 1e-7, 2, {}}};
	toleranceAnalysis = analyze(tolerance);
	// An area end outside the tolerance cuts the section.
	QCOMPARE(sectionOf(toleranceAnalysis, "@block-1@").level, kSignallingLevelUnset);
	QVERIFY(listed(toleranceAnalysis.areas[0].sectionsSplitByEnd, "@block-1@"));
	tolerance.signallingAreas = {{"in", 1.0 + 5e-9, 2.0, 2, {}}};
	toleranceAnalysis = analyze(tolerance);
	// An area start just inside the tolerance holds the section and does not cut it.
	QCOMPARE(sectionOf(toleranceAnalysis, "@block-2@").level, 2);
	QVERIFY(!listed(toleranceAnalysis.areas[0].sectionsSplitByStart, "@block-2@"));
}

void TestSceneValidator::unusableAreasTakeNoPart() {
	SceneModel unusable = completeScene();
	unusable.signallingAreas = {{"inverted", 2.0, 0.0, 2, {}}, {"empty", 1.0, 1.0, 2, {}},
		{"high", 0.0, 2.0, 6, {}}, {"low", 0.0, 2.0, -1, {}},
		{"infinite", 0.0, std::numeric_limits<double>::infinity(), 2, {}}};
	const SceneSignallingAnalysis unusableAnalysis = analyze(unusable);
	bool unusableCounted = false;
	for (const SceneAreaSignalling& area : unusableAnalysis.areas)
		unusableCounted |= area.sectionCount != 0 || !area.sectionsSplitByStart.empty() || !area.sectionsSplitByEnd.empty();
	// Areas with an empty range or a level outside 0 to 5 take no part.
	QVERIFY(!unusableCounted);
	QCOMPARE(sectionOf(unusableAnalysis, "@block-1@").level, kSignallingLevelUnset);
	QVERIFY(sectionOf(unusableAnalysis, "@block-1@").conflicts.empty());
}

void TestSceneValidator::areaWithoutSystemTakesNoPart() {
	SceneModel unchosenSystemAnalysis = completeScene();
	unchosenSystemAnalysis.signallingAreas = {{"unchosen", 0.0, 1.5, kSignallingLevelUnset, {}}, {"chosen", 0.0, 2.0, 2, {}}};
	const SceneSignallingAnalysis unchosenAnalysis = analyze(unchosenSystemAnalysis);
	const auto unchosenRun = validateRunnableScene(unchosenSystemAnalysis);
	// An area without a chosen system takes no part in the analysis.
	QCOMPARE(unchosenAnalysis.areas[0].sectionCount, std::size_t(0));
	QVERIFY(unchosenAnalysis.areas[0].sectionsSplitByStart.empty());
	QVERIFY(unchosenAnalysis.areas[0].sectionsSplitByEnd.empty());
	QCOMPARE(sectionOf(unchosenAnalysis, "@block-1@").level, 2);
	QCOMPARE(sectionOf(unchosenAnalysis, "@block-1@").decidingArea, std::size_t(1));
	QVERIFY(sectionOf(unchosenAnalysis, "@block-1@").conflicts.empty());
	QVERIFY(sectionOf(unchosenAnalysis, "@block-2@").conflicts.empty());
	// An area without a chosen system gives no conflict, split or empty warning.
	QVERIFY(findAll(unchosenRun, "scene.signalling_area.conflict").empty());
	QVERIFY(findAll(unchosenRun, "scene.signalling_area.splits_section").empty());
	QVERIFY(findAll(unchosenRun, "scene.signalling_area.empty").empty());
	QCOMPARE(findAll(unchosenRun, "scene.signalling_area.level").size(), std::size_t(1));
}

void TestSceneValidator::countsRouteSectionsOfArea() {
	SceneModel offRoute = completeScene();
	offRoute.routes[0].blocks = {"block-1"};
	const SceneSignallingAnalysis offRouteAnalysis = analyze(offRoute);
	// The route sections of an area are those of its sections that a route uses.
	QVERIFY(sectionOf(offRouteAnalysis, "@block-1@").onRoute);
	QVERIFY(!sectionOf(offRouteAnalysis, "@block-2@").onRoute);
	QCOMPARE(offRouteAnalysis.areas[0].routeSectionCount, std::size_t(1));
	QCOMPARE_GE(offRouteAnalysis.areas[0].sectionCount, std::size_t(2));
	offRoute.routes[0].blocks = {"block-2", "block-1"};
	// A route in decreasing chainage uses the same sections.
	QCOMPARE(analyze(offRoute).areas[0].routeSectionCount, std::size_t(2));
}

void TestSceneValidator::restrictionActsAtEveryLevel_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 1, 2, 3, 4, 5})
		QTest::addRow("%d", level) << level;
}

void TestSceneValidator::restrictionActsAtEveryLevel() {
	QFETCH(int, level);
	SceneModel restricted = completeScene();
	restricted.singleTrackRestrictions = {{"block-1", "block-2", "block-1", "block-2"}};
	restricted.signallingAreas = {{"network", 0.0, 2.0, level, {}}};
	QVERIFY2(!hasCode(validateRunnableScene(restricted), "scene.single_track.no_effect"),
		"a single-track restriction at any signalling level acts and gets no warning");
}

void TestSceneValidator::warnsAboutRestrictionWithoutLevel() {
	const std::string noEffect = "scene.single_track.no_effect";
	SceneModel restricted = completeScene();
	restricted.singleTrackRestrictions = {{"block-1", "block-2", "block-1", "block-2"}};
	restricted.signallingAreas.clear();
	const auto unsignalledDiagnostics = validateRunnableScene(restricted);
	const SceneDiagnostic* unsignalledWarning = findCode(unsignalledDiagnostics, noEffect);
	// A single-track restriction without a signalling level warns that it has no effect.
	if (unsignalledWarning == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(unsignalledWarning->severity == SceneSeverity::Warning);
	QCOMPARE(unsignalledWarning->file, "signalling.json");
	QCOMPARE(unsignalledWarning->path, "single_track_restrictions[0]");
	QVERIFY(contains(unsignalledWarning->message,
		"Single-track restriction 0 (start block-1 (track-1 0.000 to 1.000 km), end block-2 (track-1 1.000 "
		"to 2.000 km), protected start block-1 (track-1 0.000 to 1.000 km), protected end block-2 "
		"(track-1 1.000 to 2.000 km)) has no effect, because these sections have no signalling system: start block-1 "
		"(track-1 0.000 to 1.000 km), end block-2"));
	QVERIFY(contains(unsignalledWarning->message, ", protected end block-2 (track-1 1.000 to 2.000 km)"));
	QCOMPARE(unsignalledWarning->suggestedFix, "In Infrastructure > Signalling areas give these sections a signalling system");
	QVERIFY(!hasErrors(unsignalledDiagnostics));
	QVERIFY(!hasCode(validateScene(restricted), noEffect));
	QVERIFY(hasCode(unsignalledDiagnostics, "scene.signalling.level.missing"));
	restricted.singleTrackRestrictions = {{"block-1", "block-2", "block-1", "block-2"}, {"block-2", "block-1", "block-2", "block-1"}};
	std::size_t noEffectCount = 0;
	for (const SceneDiagnostic& diagnostic : validateRunnableScene(restricted))
		noEffectCount += diagnostic.code == noEffect ? 1 : 0;
	// Each single-track restriction gets one warning.
	QCOMPARE(noEffectCount, std::size_t(2));
	restricted.singleTrackRestrictions = {{"block-1", "block-2", "block-1", "block-2"}};
	restricted.signallingAreas = {{"partial", 0.0, 1.5, 2, {}}};
	const auto partialRestrictionDiagnostics = validateRunnableScene(restricted);
	const SceneDiagnostic* partialRestrictionWarning = findCode(partialRestrictionDiagnostics, noEffect);
	// The warning names only the blocks without a signalling level.
	if (partialRestrictionWarning == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(contains(partialRestrictionWarning->message, "no signalling system: end block-2 (track-1 1.000 to 2.000 km), protected end block-2"));
	QVERIFY(!contains(partialRestrictionWarning->message, "no signalling system: start"));
	restricted.singleTrackRestrictions.clear();
	restricted.signallingAreas.clear();
	QVERIFY2(!hasCode(validateRunnableScene(restricted), noEffect), "a scene without restrictions has nothing to warn about");
}

void TestSceneValidator::warnsAboutSteepDescent() {
	const std::string steepCode = "scene.route.gradient.steep";
	const SceneModel steepDescent = steepGradientScene(-0.09, 0.0);
	const auto steepDescentDiagnostics = validateScene(steepDescent);
	const SceneDiagnostic* steepDescentWarning = findCode(steepDescentDiagnostics, steepCode);
	// A descent steeper than the braking limit gives a warning that names the arc and both limits.
	if (steepDescentWarning == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(steepDescentWarning->severity == SceneSeverity::Warning);
	QCOMPARE(steepDescentWarning->file, "infrastructure.json");
	QVERIFY(contains(steepDescentWarning->message, "Route route-1 with composition composition-1: 1 of 2 arcs is"));
	QVERIFY(contains(steepDescentWarning->message, "arc-1 (-0.09)"));
	QVERIFY(contains(steepDescentWarning->message, "limit 0.08333"));
	QVERIFY(contains(steepDescentWarning->message, "limit 0.1411"));
	QVERIFY(contains(steepDescentWarning->message, "too steep for the train to brake on as a descent"));
	QVERIFY(contains(steepDescentWarning->suggestedFix, "0.01 is a 1 percent slope"));
	QVERIFY(!hasErrors(steepDescentDiagnostics));
	QVERIFY2(hasCode(validateRunnableScene(steepDescent), steepCode),
		"runnable validation reports the steep gradient too");
}

void TestSceneValidator::countsSteepGradientWarnings_data() {
	QTest::addColumn<double>("firstGradient");
	QTest::addColumn<double>("secondGradient");
	QTest::addColumn<int>("warnings");
	QTest::newRow("an ascent steeper than the starting limit gives a warning") << 0.0 << 0.15 << 1;
	QTest::newRow("an ascent above the braking limit but below the starting limit gives no warning") << 0.0 << 0.09 << 0;
	QTest::newRow("arcs just below both limits give no warning") << -0.08 << 0.14 << 0;
}

void TestSceneValidator::countsSteepGradientWarnings() {
	QFETCH(double, firstGradient);
	QFETCH(double, secondGradient);
	QFETCH(int, warnings);
	QCOMPARE(steepGradientWarningCount(steepGradientScene(firstGradient, secondGradient)), warnings);
}

void TestSceneValidator::reversedRouteTurnsAscentIntoDescent() {
	SceneModel reversedRoute = steepGradientScene(0.09, 0.0);
	reversedRoute.routes[0].blocks = {"block-2", "block-1"};
	// An ascent in the stored direction is a descent on a reversed route.
	QCOMPARE(buildSceneRouteTraversal(reversedRoute, reversedRoute.routes[0]).direction, -1);
	QCOMPARE(steepGradientWarningCount(reversedRoute), 1);
}

void TestSceneValidator::reversedRouteTurnsDescentIntoAscent() {
	SceneModel reversedRoute = steepGradientScene(-0.09, 0.0);
	reversedRoute.routes[0].blocks = {"block-2", "block-1"};
	// A descent in the stored direction is an ascent below the starting limit on a reversed route.
	QCOMPARE(steepGradientWarningCount(reversedRoute), 0);
}

void TestSceneValidator::servicesOfOneCompositionShareWarning() {
	SceneModel twoServices = steepGradientScene(-0.09, 0.0);
	twoServices.services.push_back(twoServices.services.front());
	twoServices.services.back().id = "service-2";
	// Services with the same route and composition share one warning.
	QCOMPARE(steepGradientWarningCount(twoServices), 1);
}

void TestSceneValidator::judgesEachCompositionOnItsOwnLimit() {
	const std::string steepCode = "scene.route.gradient.steep";
	SceneModel twoCompositions = steepGradientScene(-0.1, 0.0);
	twoCompositions.trainUnits.push_back(paimpolUnit());
	twoCompositions.compositions.push_back({"composition-2", {"unit-2"}});
	twoCompositions.services.push_back(twoCompositions.services.front());
	twoCompositions.services.back().id = "service-2";
	twoCompositions.services.back().composition = "composition-2";
	const auto twoCompositionDiagnostics = validateScene(twoCompositions);
	// A composition with a larger deceleration is judged on its own limit.
	QCOMPARE(steepGradientWarningCount(twoCompositions), 1);
	QVERIFY(contains(findCode(twoCompositionDiagnostics, steepCode)->message, "composition-1"));
	QVERIFY(!contains(findCode(twoCompositionDiagnostics, steepCode)->message, "composition-2"));
	twoCompositions.arcs[0].gradientPercent = -0.2;
	// Each composition on the route gets its own warning.
	QCOMPARE(steepGradientWarningCount(twoCompositions), 2);
}

void TestSceneValidator::skipsGradientOfUnknownComposition() {
	SceneModel unknownComposition = steepGradientScene(-0.09, 0.0);
	unknownComposition.services[0].composition = "missing";
	// A service without a resolvable composition gets no gradient warning.
	QCOMPARE(steepGradientWarningCount(unknownComposition), 0);
}

void TestSceneValidator::skipsGradientOfUnresolvedRoute() {
	SceneModel unknownRoute = steepGradientScene(-0.09, 0.0);
	unknownRoute.routes[0].blocks = {"missing-block"};
	// A route without resolvable sections gets no gradient warning.
	QCOMPARE(steepGradientWarningCount(unknownRoute), 0);
}

void TestSceneValidator::boundsPhysicalValues_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(kSceneTrainPhysicalFields.size()); ++index)
		QTest::newRow(kSceneTrainPhysicalFields[index].key) << index;
}

void TestSceneValidator::boundsPhysicalValues() {
	QFETCH(int, index);
	const SceneTrainPhysicalField& field = kSceneTrainPhysicalFields[index];
	SceneModel scene = completeScene();
	checkRange(scene, scene.trainUnits[0].physical.*field.member, field.range,
		std::string("train_units[0].physical.") + field.key);
}

void TestSceneValidator::boundsTractionValues_data() {
	QTest::addColumn<int>("column");
	for (int column = 0; column < static_cast<int>(kSceneTractionColumns.size()); ++column)
		QTest::newRow(kSceneTractionColumns[column].key) << column;
}

void TestSceneValidator::boundsTractionValues() {
	QFETCH(int, column);
	SceneModel scene = completeScene();
	checkRange(scene, scene.trainUnits[0].tractionCurve[0][column], kSceneTractionColumns[column].range,
		"train_units[0].traction_curve[0][" + std::to_string(column) + "]");
}

void TestSceneValidator::namesAtMostFiveSectionsOfLongRoute() {
	const std::string levelMissing = "scene.signalling.level.missing";
	SceneModel longRoute = completeScene();
	longRoute.nodes.clear();
	longRoute.arcs.clear();
	longRoute.blocks.clear();
	longRoute.connections.clear();
	longRoute.routes[0].blocks.clear();
	longRoute.signallingAreas.clear();
	for (int index = 0; index <= 200; ++index)
		longRoute.nodes.push_back({"n" + std::to_string(index), "track-1", static_cast<double>(index), 0.0});
	for (int index = 0; index < 200; ++index) {
		longRoute.arcs.push_back({"a" + std::to_string(index), "track-1", "n" + std::to_string(index),
			"n" + std::to_string(index + 1), 0.0, 0.0, 40.0});
		longRoute.blocks.push_back({"b" + std::to_string(index), "track-1", 1.0});
		longRoute.routes[0].blocks.push_back("b" + std::to_string(index));
	}
	const auto longDiagnostics = validateRunnableScene(longRoute);
	const SceneDiagnostic* longWarning = findCode(longDiagnostics, levelMissing);
	// A long route gets one warning that names at most five sections.
	QCOMPARE(std::count_if(longDiagnostics.begin(), longDiagnostics.end(), [&](const SceneDiagnostic& d) { return d.code == levelMissing; }),
		std::ptrdiff_t(1));
	if (longWarning == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(contains(longWarning->message, "200 of 200 route sections"));
	QVERIFY(contains(longWarning->message, "@b4@ (track-1 4.000 to 5.000 km) and 195 more"));
	QVERIFY(!contains(longWarning->message, "@b5@"));
	QVERIFY(contains(longWarning->message, "(track track-1)"));
}

void TestSceneValidator::acceptsTrackOfManyNodes() {
	SceneModel longTrack = completeScene();
	for (int index = 4; index <= 1601; ++index)
		longTrack.nodes.push_back({"node-" + std::to_string(index), "track-1", static_cast<double>(index - 1), 0.0});
	for (int index = 3; index <= 1600; ++index)
		longTrack.arcs.push_back({"arc-" + std::to_string(index), "track-1", "node-" + std::to_string(index),
			"node-" + std::to_string(index + 1), 0.0, 0.0, 40.0});
	for (int index = 3; index <= 96; ++index)
		longTrack.blocks.push_back({"block-" + std::to_string(index), "track-1", 17.0});
	QVERIFY2(!hasCode(validateRunnableScene(longTrack), "scene.capacity.runtime"),
		"a track with more than 1500 nodes and arcs is not rejected for size");
}

void TestSceneValidator::acceptsSceneOfManySections() {
	SceneModel manySections = completeScene();
	for (int index = 4; index <= 6002; ++index)
		manySections.nodes.push_back({"node-" + std::to_string(index), "track-1", static_cast<double>(index - 1), 0.0});
	for (int index = 3; index <= 6001; ++index) {
		manySections.arcs.push_back({"arc-" + std::to_string(index), "track-1", "node-" + std::to_string(index),
			"node-" + std::to_string(index + 1), 0.0, 0.0, 40.0});
		manySections.blocks.push_back({"block-" + std::to_string(index), "track-1", 1.0});
	}
	QVERIFY2(!hasCode(validateRunnableScene(manySections), "scene.capacity.runtime"),
		"a scene with more than 6000 sections is not rejected for size");
}

void TestSceneValidator::suggestsNegativeChainage() {
	SceneModel negativeChainage = completeScene();
	negativeChainage.nodes = {{"node-1", "track-1", -2.0, 0.0}, {"node-2", "track-1", -1.0, 0.0},
		{"node-3", "track-1", 0.0, 0.0}};
	negativeChainage.connections.clear();
	negativeChainage.signallingAreas.clear();
	const auto negativeDiagnostics = validateRunnableScene(negativeChainage);
	const SceneDiagnostic* negativeWarning = findCode(negativeDiagnostics, "scene.signalling.level.missing");
	// The suggested area range reports negative chainage.
	if (negativeWarning == nullptr)
		QFAIL("the warning is not reported");
	QVERIFY(contains(negativeWarning->suggestedFix, "-2.000000 to 0.000000 km"));
}

void TestSceneValidator::conflictingSectionHasNoLevelWarning() {
	SceneModel conflictingNetworkAreas = completeScene();
	conflictingNetworkAreas.signallingAreas = {
		{"first", 0.0, 2.0, 2, {}}, {"second", 0.0, 2.0, 3, {}}};
	const auto conflictDiagnostics = validateRunnableScene(conflictingNetworkAreas);
	// A section with conflicting areas does not also get the missing level warning.
	QVERIFY(hasCode(conflictDiagnostics, "scene.signalling_area.conflict"));
	QVERIFY(!hasCode(conflictDiagnostics, "scene.signalling.level.missing"));
}

void TestSceneValidator::rejectsBrokenScene_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(std::size(kFailureCases)); ++index)
		QTest::newRow(kFailureCases[index].name) << index;
}

void TestSceneValidator::rejectsBrokenScene() {
	QFETCH(int, index);
	const FailureCase& test = kFailureCases[index];
	SceneModel broken = completeScene();
	test.mutate(broken);
	const auto diagnostics = validateRunnableScene(broken);
	QVERIFY(hasCode(diagnostics, test.code));
	if (test.path)
		QVERIFY(hasCodeAndPath(diagnostics, test.code, test.path));
	if (test.message || test.suggestedFix) {
		const SceneDiagnostic* diagnostic = findCode(diagnostics, test.code);
		if (diagnostic == nullptr)
			QFAIL("the diagnostic is not reported");
		if (test.message)
			QCOMPARE(diagnostic->message, test.message);
		if (test.suggestedFix)
			QCOMPARE(diagnostic->suggestedFix, test.suggestedFix);
	}
}

void TestSceneValidator::rejectsReservedSlashInBlockId() {
	SceneModel reservedBlockId = completeScene();
	reservedBlockId.blocks[0].id = "Depot/1";
	reservedBlockId.routes[0].blocks[0] = "Depot/1";
	reservedBlockId.signals[0].protectedSection = "Depot/1";
	const auto reservedBlockIdDiagnostics = validateRunnableScene(reservedBlockId);
	// Reserved slash in block id reports one actionable validation error.
	QCOMPARE(reservedBlockIdDiagnostics.size(), std::size_t(1));
	QVERIFY(hasCodeAndPath(reservedBlockIdDiagnostics, "scene.id.reserved", "blocks[0].id"));
}

void TestSceneValidator::reducedBreakdownMayOmitEnd() {
	const SceneModel reducedBreakdown = reducedBreakdownScene();
	QVERIFY2(validateRunnableScene(reducedBreakdown).empty(),
		"reduced-speed breakdown may omit recovery end");
}

void TestSceneValidator::durationOverrideAppliesToOccurrences() {
	SceneModel extendedOccurrence = reducedBreakdownScene();
	extendedOccurrence.settings.durationSeconds = 1.0;
	extendedOccurrence.services[0].hasRepeat = true;
	extendedOccurrence.services[0].headwaySeconds = 10.0;
	extendedOccurrence.scenarios[0].incidents[0].occurrence = 2;
	extendedOccurrence.scenarios[0].entranceDelays[0].occurrence = 2;
	const auto savedHorizonDiagnostics = validateRunnableScene(extendedOccurrence);
	// Saved horizon rejects occurrence-specific rows outside its repeat pattern.
	QVERIFY(hasCode(savedHorizonDiagnostics, "scene.occurrence.invalid"));
	QVERIFY(hasCode(savedHorizonDiagnostics, "scene.entrance.occurrence.out_of_horizon"));
	const auto extendedHorizonDiagnostics = validateRunnableScene(
		extendedOccurrence, {}, std::optional<double>(20.0));
	// Duration override applies to breakdown and entrance-delay occurrences.
	QVERIFY(!hasCode(extendedHorizonDiagnostics, "scene.occurrence.invalid"));
	QVERIFY(!hasCode(extendedHorizonDiagnostics, "scene.entrance.occurrence.out_of_horizon"));
}

void TestSceneValidator::fullHoldBreakdownNeedsEnd() {
	SceneModel fullHoldWithoutEnd = reducedBreakdownScene();
	fullHoldWithoutEnd.scenarios[0].incidents[0].hasReducedSpeed = false;
	fullHoldWithoutEnd.scenarios[0].incidents[0].reducedSpeedKmh = 0.0;
	QVERIFY2(hasCode(validateRunnableScene(fullHoldWithoutEnd), "scene.incident.window"),
		"legacy full-hold breakdown requires an end");
}

void TestSceneValidator::breakdownOccurrenceMustBePositive() {
	SceneModel invalidBreakdown = reducedBreakdownScene();
	invalidBreakdown.scenarios[0].incidents[0].occurrence = 0;
	QVERIFY2(hasCode(validateRunnableScene(invalidBreakdown), "scene.occurrence.invalid"),
		"breakdown occurrence must be positive");
}

void TestSceneValidator::breakdownOccurrenceMustBeInRepeatRange() {
	SceneModel invalidBreakdown = reducedBreakdownScene();
	invalidBreakdown.services[0].hasRepeat = true;
	invalidBreakdown.services[0].headwaySeconds = 30.0;
	invalidBreakdown.services[0].hasRepeatCount = true;
	invalidBreakdown.services[0].repeatCount = 1;
	invalidBreakdown.scenarios[0].incidents[0].occurrence = 2;
	QVERIFY2(hasCode(validateRunnableScene(invalidBreakdown), "scene.occurrence.invalid"),
		"breakdown occurrence must be inside the configured repeat range");
}

void TestSceneValidator::reducedBreakdownSpeedMustBePositive() {
	SceneModel invalidBreakdown = reducedBreakdownScene();
	invalidBreakdown.scenarios[0].incidents[0].reducedSpeedKmh = 0.0;
	QVERIFY2(hasCode(validateRunnableScene(invalidBreakdown), "scene.incident.speed"),
		"reduced breakdown speed must be positive");
}

void TestSceneValidator::breakdownEndMustFollowStart() {
	SceneModel invalidBreakdown = reducedBreakdownScene();
	invalidBreakdown.scenarios[0].incidents[0].hasEndSeconds = true;
	invalidBreakdown.scenarios[0].incidents[0].endSeconds = 300.0;
	QVERIFY2(hasCode(validateRunnableScene(invalidBreakdown), "scene.incident.window"),
		"breakdown recovery end must be after start");
}

void TestSceneValidator::signalFailureRejectsBreakdownFields() {
	SceneModel invalidBreakdown = reducedBreakdownScene();
	invalidBreakdown.scenarios[0].incidents[0].terminateAtDestination = true;
	invalidBreakdown.scenarios[0].incidents[0].type = IncidentType::SignalFailure;
	invalidBreakdown.scenarios[0].incidents[0].target = "signal-1";
	QVERIFY2(hasCode(validateRunnableScene(invalidBreakdown), "scene.incident.fields"),
		"signal failures reject breakdown-only fields");
}

// A breakdown that ends the run at a station needs no end time; a named station must be a stop of the service, and it cannot go
// with terminate_at_destination.
void TestSceneValidator::breakdownEndAtStationRules() {
	SceneModel scene = reducedBreakdownScene();
	SceneIncident& incident = scene.scenarios[0].incidents[0];
	incident.hasReducedSpeed = false;
	incident.reducedSpeedKmh = 0.0;
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.incident.window"));
	incident.endAtStation = kEndAtNextStation;
	QVERIFY2(validateRunnableScene(scene).empty(), "an end at the next station needs no end time");
	incident.endAtStation = "station-2";
	QVERIFY2(validateRunnableScene(scene).empty(), "an end at a stop of the service is valid");
	incident.endAtStation = "nowhere";
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.ref.unresolved"));
	SceneStation other;
	other.id = other.name = "station-3";
	scene.stations.push_back(other);
	incident.endAtStation = "station-3";
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.incident.station"));
	// next names the next station, so no station may have it as its id.
	scene.stations.back().id = kEndAtNextStation;
	incident.endAtStation = kEndAtNextStation;
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.id.reserved"));
	scene.stations.pop_back();
	incident.terminateAtDestination = true;
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.incident.fields"));
	incident.terminateAtDestination = false;
	incident.type = IncidentType::SignalFailure;
	incident.target = "signal-1";
	incident.hasOccurrence = false;
	incident.hasEndSeconds = true;
	incident.endSeconds = 600.0;
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.incident.fields"));
	incident.type = IncidentType::TrackClosure;
	incident.target.clear();
	incident.sections = {"block-1"};
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.incident.fields"));
	incident.endAtStation.clear();
	QVERIFY2(validateRunnableScene(scene).empty(), "the same track closure without end_at_station is valid");
}

void TestSceneValidator::expandsRepeatedService() {
	SceneService repeated = completeScene().services[0];
	repeated.operatingCode = "1723";
	repeated.hasRepeat = true;
	repeated.headwaySeconds = 30.0;
	repeated.hasRepeatCount = true;
	repeated.repeatCount = 3;
	repeated.hasOperatingCodeStep = true;
	repeated.operatingCodeStep = 2;
	// Explicit repeat count overrides the duration horizon.
	QCOMPARE(sceneServiceOccurrenceCount(repeated, 1.0), 3);
	// Decimal operating-code step expands occurrences predictably.
	QCOMPARE(sceneServiceOccurrenceOperatingCode(repeated, 1), "1723");
	QCOMPARE(sceneServiceOccurrenceOperatingCode(repeated, 2), "1725");
	QCOMPARE(sceneServiceOccurrenceOperatingCode(repeated, 3), "1727");
}

void TestSceneValidator::namesOccurrencesWithoutStep() {
	SceneService readableRepeat = completeScene().services[0];
	readableRepeat.hasRepeat = true;
	readableRepeat.headwaySeconds = 30.0;
	// Repeated services without a step expose readable occurrence codes.
	QCOMPARE(sceneServiceOccurrenceOperatingCode(readableRepeat, 2), "service-1-2");
}

void TestSceneValidator::allowsNegativeArcGradient() {
	SceneModel negativeGradient = completeScene();
	negativeGradient.arcs[0].gradientPercent = -100.0;
	QVERIFY2(validateScene(negativeGradient).empty(), "negative arc gradient is allowed");
}

void TestSceneValidator::keepsCoordinateTolerance() {
	SceneModel coordinateTolerance = completeScene();
	coordinateTolerance.nodes[1].xKm = -5e-9;
	QVERIFY2(validateScene(coordinateTolerance).empty(), "native coordinate tolerance is preserved");
}

void TestSceneValidator::rejectsBlockLayoutOverflow() {
	SceneModel overflowingBlocks = completeScene();
	overflowingBlocks.blocks[0].lengthKm = 2.1;
	QVERIFY2(hasCode(validateRunnableScene(overflowingBlocks), "scene.capacity.runtime"),
		"block layout overflow is rejected");
}

void TestSceneValidator::warnsAboutClippedFinalBlock() {
	SceneModel clippedFinalBlock = completeScene();
	clippedFinalBlock.blocks[1].lengthKm = 1.5;
	QVERIFY2(hasCode(validateRunnableScene(clippedFinalBlock), "scene.native.block.clipped"),
		"an overlong final block retains its compatibility clipping warning");
}

void TestSceneValidator::enforcesBlockArcCapacity() {
	SceneModel twentyOneArcBlock = completeScene();
	std::string previousNode = twentyOneArcBlock.nodes.back().id;
	for (int index = 3; index <= 22; ++index) {
		const std::string node = "long-node-" + std::to_string(index);
		twentyOneArcBlock.nodes.push_back({node, "track-1", static_cast<double>(index), 0.0});
		twentyOneArcBlock.arcs.push_back({"long-arc-" + std::to_string(index), "track-1",
			previousNode, node, 0.0, 0.0, 35.0});
		previousNode = node;
	}
	twentyOneArcBlock.blocks[0].lengthKm = 21.0;
	QVERIFY2(hasCode(validateRunnableScene(twentyOneArcBlock), "scene.capacity.runtime"),
		"block section arc capacity is enforced");
}

void TestSceneValidator::rejectsDerivedSectionIdCollision() {
	SceneModel derivedIdCollision = completeScene();
	derivedIdCollision.tracks.push_back({"track-2"});
	derivedIdCollision.nodes.push_back({"node-4", "track-2", 3.0, 0.0});
	derivedIdCollision.nodes.push_back({"node-5", "track-2", 4.0, 0.0});
	derivedIdCollision.arcs.push_back({"arc-3", "track-2", "node-4", "node-5", 0.0, 0.0, 35.0});
	derivedIdCollision.blocks.push_back({"block-3", "track-2", 1.0});
	derivedIdCollision.connections.push_back({"switch-1", "node-2", "node-4", false, 0.0});
	derivedIdCollision.connections.push_back({"switch-2", "node-2", "node-4", false, 0.0});
	QVERIFY2(hasCode(validateRunnableScene(derivedIdCollision), "scene.capacity.runtime"),
		"derived switch section ID collisions are rejected");
}

void TestSceneValidator::rejectsRuntimeBlockIdCollision() {
	SceneModel runtimeIdCollision = completeScene();
	runtimeIdCollision.blocks[0].id = "block.a";
	runtimeIdCollision.blocks[1].id = "@block.a@";
	runtimeIdCollision.routes[0].blocks = {"block.a", "@block.a@"};
	QVERIFY2(hasCode(validateRunnableScene(runtimeIdCollision), "scene.capacity.runtime"),
		"runtime block ID normalization rejects collisions");
	SceneModel incompleteRuntimeIdCollision = runtimeIdCollision;
	incompleteRuntimeIdCollision.trainUnits.clear();
	incompleteRuntimeIdCollision.compositions.clear();
	incompleteRuntimeIdCollision.services.clear();
	QVERIFY2(hasCode(validateRunnableScene(incompleteRuntimeIdCollision), "scene.capacity.runtime"),
		"unrelated incomplete authoring does not hide infrastructure runtime errors");
}

void TestSceneValidator::enforcesRouteTokenCapacity() {
	SceneModel routeCapacity = completeScene();
	routeCapacity.routes[0].blocks.assign(601, "block-1");
	QVERIFY2(hasCode(validateRunnableScene(routeCapacity), "scene.capacity.runtime"),
		"route block-token capacity is enforced");
}

void TestSceneValidator::enforcesEndpointFanout() {
	SceneModel endpointFanout = completeScene();
	for (int index = 0; index < 6; ++index)
		endpointFanout.connections.push_back({"fanout-" + std::to_string(index), "node-1", "node-3", false, 0.0});
	QVERIFY2(hasCode(validateRunnableScene(endpointFanout), "scene.capacity.runtime"),
		"node endpoint fanout capacity is enforced");
}

void TestSceneValidator::enforcesDependencyFanout() {
	SceneModel dependencyFanout = completeScene();
	dependencyFanout.blocks[0].lengthKm = 0.2;
	dependencyFanout.blocks[1].lengthKm = 0.18;
	dependencyFanout.blockDependencies.push_back({"block-1", "block-2"});
	for (int index = 0; index < 9; ++index) {
		const std::string target = "dependency-target-" + std::to_string(index);
		dependencyFanout.blocks.push_back({target, "track-1", 0.18});
		dependencyFanout.blockDependencies.push_back({"block-1", target});
	}
	QVERIFY2(hasCode(validateRunnableScene(dependencyFanout), "scene.capacity.runtime"),
		"derived and explicit dependency fanout capacity is enforced");
}

// Composite route entries resolve each basic block after stripping @...@ positions.
void TestSceneValidator::validatesCompositeRouteEntries() {
	SceneModel composite = completeScene();
	composite.routes[0].blocks = {"@block-1@-0.000000/@block-2@-1.000000"};
	composite.blockDependencies.push_back({"@block-1@-0.000000/@block-2@-1.000000", "block-1"});
	composite.singleTrackRestrictions.push_back({"block-1", "block-2",
		"block-1", "block-2"});
	composite.stationBoundaries.push_back({"block-1", true, "block-2", false});
	QVERIFY2(validateScene(composite).empty(), "composite route block components validate");
	composite.scenarios[0].incidents[0].target = "block-2";
	QVERIFY2(validateScene(composite).empty(), "signal failure accepts a basic block target");
}

void TestSceneValidator::countsOccurrencesInWindow() {
	SceneService counted;
	counted.id = "counted";
	counted.stops.emplace_back();
	counted.stops.front().hasPlannedDeparture = true;
	counted.stops.front().plannedDepartureSeconds = 120.0;
	counted.hasRepeat = true;
	counted.headwaySeconds = 60.0;
	counted.hasRepeatCount = true;
	counted.repeatCount = 5;
	// Implicit first departure and exclusive horizon determine in-period count.
	QCOMPARE(sceneServiceInWindowCount(counted, 240.0), 2);
	counted.hasEntryTime = true;
	counted.entryTimeSeconds = -60.0;
	// Explicit entry wins and negative entries are outside the horizon.
	QCOMPARE_EQ(sceneServiceScheduledEntry(counted, 2), 0.0);
	QCOMPARE(sceneServiceInWindowCount(counted, 180.0), 3);
	// Selected in-period count retains stable identity and horizon limits.
	QCOMPARE(sceneServiceInWindowCount(counted, 180.0,
				 {{"counted", 1}, {"counted", 2}, {"counted", 5}, {"other", 2}}),
		1);
	counted.repeatCount = std::numeric_limits<int>::max();
	// Large configured totals stay intact while window counting is bounded.
	QCOMPARE(sceneServiceInWindowCount(counted, 180.0), 3);
	QCOMPARE(sceneServiceOccurrenceCount(counted, 180.0), counted.repeatCount);
}

void TestSceneValidator::validatesHistoricalFixture() {
	const std::string fixtureDir = EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/minimal";
	QVERIFY2(!hasErrors(validateSceneStructure(fixtureDir)),
		"historical fixture remains structurally loadable");
	const auto runnableFixture = validateRunnableSceneDirectory(fixtureDir);
	QVERIFY2(hasCode(runnableFixture, "scene.topology.tracks.none"),
		"incomplete historical fixture fails runnable validation");
}

void TestSceneValidator::reportsMissingSceneDirectory() {
	QVERIFY2(hasCode(validateSceneStructure("/no/such/scene/dir"), "scene.dir.missing"),
		"missing directory reports structural error");
}

// A dialog shows the message and the fix as two paragraphs, and only the message when there is no fix.
void TestSceneValidator::formatsDialogText() {
	SceneDiagnostic dialogDiagnostic;
	dialogDiagnostic.message = "Service s1 has no route";
	// A diagnostic without a fix shows its message alone.
	QCOMPARE(toDialogText(dialogDiagnostic), "Service s1 has no route");
	dialogDiagnostic.suggestedFix = "Choose a route";
	// A diagnostic with a fix shows the fix as a second paragraph.
	QCOMPARE(toDialogText(dialogDiagnostic), "Service s1 has no route\n\nChoose a route");
}

// The entries that the editors add before their references are chosen save and load, so validation is what reports
// them: each by name, with the fix to choose the reference, before a run, in Case Validation and in scene_tool validate,
// which reads the folder as validateSceneDirectory and, with --runnable, validateRunnableSceneDirectory do.
void TestSceneValidator::namesIncompleteEntries() {
	SceneModel scene = completeScene();
	SceneService service;
	service.id = "new_service";
	scene.services.push_back(service);
	SceneIncident incident;
	incident.id = "new_incident";
	incident.type = IncidentType::SignalFailure;
	incident.hasEndSeconds = true;
	scene.scenarios[0].incidents.push_back(incident);
	scene.blockDependencies.push_back({});
	scene.singleTrackRestrictions.push_back({});
	scene.stationBoundaries.push_back({});
	scene.nodes.push_back({"new_node", "", 0.0, 0.0});
	scene.arcs.push_back({"new_arc", "", "", "", 0.0, 0.0, 40.0});
	scene.connections.push_back({"new_connection", "", "", false, 0.0});
	scene.scenarios[0].entranceDelays.push_back({"", 1, "", 0.0});
	ScenePassengerJourney journey;
	journey.id = "new_journey";
	journey.legs.push_back({"new_leg", "", "", "", 1});
	scene.passengers[0].journeys.push_back(journey);

	const std::set<std::pair<std::string, std::string>> expected = {
		{"Node new_node has no track", "Choose the track"},
		{"Arc new_arc has no track", "Choose the track"},
		{"Arc new_arc has no start node", "Choose the start node"},
		{"Arc new_arc has no end node", "Choose the end node"},
		{"Connection new_connection has no start node", "Choose the start node"},
		{"Connection new_connection has no end node", "Choose the end node"},
		{"Block dependency 1 has no block", "Choose the block"},
		{"Block dependency 1 has no section it depends on", "Choose the section it depends on"},
		{"Single-track restriction 1 has no start section", "Choose the start section"},
		{"Single-track restriction 1 has no end section", "Choose the end section"},
		{"Single-track restriction 1 has no protected start section", "Choose the protected start section"},
		{"Single-track restriction 1 has no protected end section", "Choose the protected end section"},
		{"Station boundary 1 has no entrance section", "Choose the entrance section"},
		{"Service new_service has no composition", "Choose the composition"},
		{"Service new_service has no route", "Choose the route"},
		{"Incident new_incident has no target", "Choose the target"},
		{"Entrance delay 2 has no service", "Choose the service"},
		{"Entrance delay 2 has no station", "Choose the station"},
		{"Journey new_journey has no origin station", "Choose the origin station"},
		{"Journey new_journey has no destination station", "Choose the destination station"},
		{"Passenger leg new_leg has no origin station", "Choose the origin station"},
		{"Passenger leg new_leg has no destination station", "Choose the destination station"},
		{"Passenger leg new_leg has no service", "Choose the service"},
	};
	// The messages and fixes of the unresolved references among diagnostics, each an error.
	const auto unresolved = [](const std::vector<SceneDiagnostic>& diagnostics) {
		std::set<std::pair<std::string, std::string>> found;
		for (const SceneDiagnostic& diagnostic : diagnostics) {
			if (diagnostic.code == "scene.ref.unresolved" && diagnostic.severity == SceneSeverity::Error)
				found.emplace(diagnostic.message, diagnostic.suggestedFix);
		}
		return found;
	};
	const auto report = [](const std::set<std::pair<std::string, std::string>>& found) {
		std::string text;
		for (const auto& entry : found)
			text += "\n" + entry.first + " / " + entry.second;
		return text;
	};
	// Before a run and in Case Validation.
	const auto runnable = unresolved(validateRunnableScene(scene));
	QVERIFY2(runnable == expected, report(runnable).c_str());
	// In scene_tool validate without --runnable.
	QVERIFY(unresolved(validateScene(scene)) == expected);
	// The diagnostic has the file and the path of the reference, and no related id.
	const std::vector<SceneDiagnostic> semantic = validateScene(scene);
	const auto found = std::find_if(semantic.begin(), semantic.end(),
		[](const SceneDiagnostic& diagnostic) { return diagnostic.message == "Service new_service has no composition"; });
	QVERIFY(found != semantic.end());
	QCOMPARE(found->file, "services.json");
	QCOMPARE(found->path, "services[new_service].composition");
	QCOMPARE(found->itemId, "new_service");
	QVERIFY(found->relatedId.empty());

	// A saved folder of the case loads, and scene_tool validate reads it the same way.
	QTemporaryDir temp;
	QVERIFY(temp.isValid());
	const std::string folder = QDir(temp.path()).filePath("incomplete").toStdString();
	QVERIFY(saveScene(scene, folder).success());
	QVERIFY(!hasErrors(validateSceneStructure(folder)));
	QVERIFY(unresolved(validateSceneDirectory(folder)) == expected);
	QVERIFY(unresolved(validateRunnableSceneDirectory(folder)) == expected);

	// A reference to an entry that does not exist keeps its own message, with the reference as the related id.
	scene.services.back().composition = "gone";
	const std::vector<SceneDiagnostic> unknown = validateScene(scene);
	const auto gone = std::find_if(unknown.begin(), unknown.end(), [](const SceneDiagnostic& diagnostic) {
		return diagnostic.path == "services[new_service].composition";
	});
	QVERIFY(gone != unknown.end());
	QCOMPARE(gone->message, "Service refers to unknown composition");
	QCOMPARE(gone->relatedId, "gone");
}

void TestSceneValidator::validatesTrackClosure() {
	// 1. Valid explicit sections list (plain block alias + canonical id).
	SceneModel scene = completeScene();
	SceneIncident closure;
	closure.id = "closure-1";
	closure.type = IncidentType::TrackClosure;
	closure.sections = {"block-1", "@block-2@"};
	closure.startSeconds = 100.0;
	closure.endSeconds = 400.0;
	closure.hasEndSeconds = true;
	scene.scenarios[0].incidents.push_back(closure);
	QVERIFY2(!hasErrors(validateScene(scene)), "valid sections track_closure passes validation");

	// 2. Valid between-nodes closure in both forward and reverse node order.
	SceneModel nodePairScene = completeScene();
	nodePairScene.connections.clear(); // completeScene() has a parallel connection on node-1 -> node-2.
	SceneIncident nodeClosure;
	nodeClosure.id = "closure-nodes";
	nodeClosure.type = IncidentType::TrackClosure;
	nodeClosure.fromNodeId = "node-1";
	nodeClosure.toNodeId = "node-3";
	nodeClosure.startSeconds = 100.0;
	nodeClosure.endSeconds = 400.0;
	nodeClosure.hasEndSeconds = true;
	nodePairScene.scenarios[0].incidents.push_back(nodeClosure);
	QVERIFY2(!hasErrors(validateScene(nodePairScene)), "forward from_node/to_node track_closure passes");
	const SceneSectionInventory inv = buildSceneSectionInventory(nodePairScene);
	const SceneTrackClosureResolution forwardRes = resolveTrackClosureSections(nodePairScene, inv, nodeClosure);
	QCOMPARE(forwardRes.status, SceneTrackClosureStatus::Resolved);
	QCOMPARE(forwardRes.sectionIds, std::vector<std::string>({"@block-1@", "@block-2@"}));

	nodePairScene.scenarios[0].incidents.back().fromNodeId = "node-3";
	nodePairScene.scenarios[0].incidents.back().toNodeId = "node-1";
	QVERIFY2(!hasErrors(validateScene(nodePairScene)), "reverse from_node/to_node track_closure passes");
	const SceneTrackClosureResolution reverseRes =
		resolveTrackClosureSections(nodePairScene, inv, nodePairScene.scenarios[0].incidents.back());
	QCOMPARE(reverseRes.status, SceneTrackClosureStatus::Resolved);
	QCOMPARE(reverseRes.sectionIds, std::vector<std::string>({"@block-1@", "@block-2@"}));

	// 3. Valid between-nodes closure across a connection between two tracks.
	SceneModel crossTrack = conflictingDerivedAreasScene();
	crossTrack.signallingAreas.clear();
	SceneIncident crossClosure;
	crossClosure.id = "closure-cross";
	crossClosure.type = IncidentType::TrackClosure;
	crossClosure.fromNodeId = "node-2";
	crossClosure.toNodeId = "node-5";
	crossClosure.startSeconds = 100.0;
	crossClosure.endSeconds = 300.0;
	crossClosure.hasEndSeconds = true;
	crossTrack.scenarios[0].incidents.push_back(crossClosure);
	const SceneSectionInventory crossInv = buildSceneSectionInventory(crossTrack);
	const SceneTrackClosureResolution crossRes = resolveTrackClosureSections(crossTrack, crossInv, crossClosure);
	QCOMPARE(crossRes.status, SceneTrackClosureStatus::Resolved);
	QCOMPARE(crossRes.sectionIds.size(), std::size_t(3)); // block-2, switch section, block-3

	// 4. Empty closure is refused.
	SceneModel emptyClosure = completeScene();
	SceneIncident emptyInc;
	emptyInc.id = "closure-empty";
	emptyInc.type = IncidentType::TrackClosure;
	emptyInc.startSeconds = 100.0;
	emptyInc.endSeconds = 200.0;
	emptyInc.hasEndSeconds = true;
	emptyClosure.scenarios[0].incidents.push_back(emptyInc);
	QVERIFY(hasCode(validateScene(emptyClosure), "scene.incident.sections.empty"));

	// 5. Mixed sections and from_node/to_node is refused.
	SceneModel mixed = completeScene();
	SceneIncident mixedInc = closure;
	mixedInc.fromNodeId = "node-1";
	mixedInc.toNodeId = "node-3";
	mixed.scenarios[0].incidents.push_back(mixedInc);
	QVERIFY(hasCode(validateScene(mixed), "scene.incident.fields"));

	// 6. Unknown section, unknown node, same node, missing path, ambiguous path.
	SceneModel badSection = completeScene();
	SceneIncident badSecInc = closure;
	badSecInc.sections = {"no-such-block"};
	badSection.scenarios[0].incidents.push_back(badSecInc);
	QVERIFY(hasCode(validateScene(badSection), "scene.ref.unresolved"));

	SceneModel badNodes = completeScene();
	SceneIncident sameNodeInc = nodeClosure;
	sameNodeInc.toNodeId = "node-1";
	badNodes.scenarios[0].incidents.push_back(sameNodeInc);
	QVERIFY(hasCode(validateScene(badNodes), "scene.incident.path.missing"));

	SceneIncident unknownNodeInc = nodeClosure;
	unknownNodeInc.id = "closure-unknown-node";
	unknownNodeInc.toNodeId = "node-999";
	badNodes.scenarios[0].incidents.back() = unknownNodeInc;
	QVERIFY(hasCode(validateScene(badNodes), "scene.ref.unresolved"));

	// Disconnected track gives missing path.
	SceneModel disconnected = completeScene();
	disconnected.tracks.push_back({"track-2"});
	disconnected.nodes.push_back({"n2-0", "track-2", 0.0, 1.0});
	disconnected.nodes.push_back({"n2-1", "track-2", 1.0, 1.0});
	disconnected.arcs.push_back({"arc-t2", "track-2", "n2-0", "n2-1", 0.0, 0.0, 20.0});
	disconnected.blocks.push_back({"block-t2", "track-2", 1.0});
	SceneIncident noPathInc = nodeClosure;
	noPathInc.fromNodeId = "node-1";
	noPathInc.toNodeId = "n2-1";
	disconnected.scenarios[0].incidents.push_back(noPathInc);
	QVERIFY(hasCode(validateScene(disconnected), "scene.incident.path.missing"));

	// Parallel passing loop gives ambiguous path between loop endpoints.
	SceneModel loopScene = switchTopologyScene();
	// In switchTopologyScene: a.1 -> b.0 -> b.1 -> c.0 AND a.1 -> c.0 directly (two monotonic paths from a.0 to c.1).
	SceneScenario loopScenario;
	loopScenario.id = "base";
	SceneIncident ambigPath;
	ambigPath.id = "closure-ambig";
	ambigPath.type = IncidentType::TrackClosure;
	ambigPath.fromNodeId = "a.0";
	ambigPath.toNodeId = "c.1";
	ambigPath.startSeconds = 10.0;
	ambigPath.endSeconds = 50.0;
	ambigPath.hasEndSeconds = true;
	loopScenario.incidents.push_back(ambigPath);
	loopScene.scenarios.push_back(loopScenario);
	loopScene.defaultScenarioId = "base";
	QVERIFY(hasCode(validateScene(loopScene), "scene.incident.path.ambiguous"));

	// 7. End <= start or missing end, and forbidden target/breakdown fields.
	SceneModel badTiming = completeScene();
	SceneIncident eqTime = closure;
	eqTime.endSeconds = eqTime.startSeconds;
	badTiming.scenarios[0].incidents.push_back(eqTime);
	QVERIFY(hasCode(validateScene(badTiming), "scene.incident.window"));

	SceneModel forbiddenFields = completeScene();
	SceneIncident badTarget = closure;
	badTarget.target = "signal-1";
	badTarget.hasReducedSpeed = true;
	badTarget.reducedSpeedKmh = 30.0;
	forbiddenFields.scenarios[0].incidents.push_back(badTarget);
	const auto badFieldDiags = validateScene(forbiddenFields);
	QVERIFY(hasCode(badFieldDiags, "scene.incident.fields"));

	// 8. Closure fields on non-closure incident are rejected.
	SceneModel leakedFields = completeScene();
	leakedFields.scenarios[0].incidents[0].sections = {"block-1"};
	leakedFields.scenarios[0].incidents[0].fromNodeId = "node-1";
	const auto leakedDiags = validateScene(leakedFields);
	QVERIFY(hasCode(leakedDiags, "scene.incident.fields"));
}

// A speed restriction takes the sections or the two nodes of a track closure, a maximum speed above 0 and an end after a start
// that lies before the end of the run; the other types take no maximum speed.
void TestSceneValidator::validatesSpeedRestriction() {
	SceneIncident restriction;
	restriction.id = "slow-1";
	restriction.type = IncidentType::SpeedRestriction;
	restriction.sections = {"block-1", "@block-2@"};
	restriction.startSeconds = 100.0;
	restriction.endSeconds = 400.0;
	restriction.hasEndSeconds = true;
	restriction.maxSpeedKmh = 40.0;
	const auto withRestriction = [](const SceneIncident& incident) {
		SceneModel scene = completeScene();
		scene.scenarios[0].incidents.push_back(incident);
		return validateScene(scene);
	};
	QVERIFY2(!hasErrors(withRestriction(restriction)), "a speed restriction on two sections passes");

	SceneIncident unknownSection = restriction;
	unknownSection.sections = {"no-such-block"};
	QVERIFY(hasCodeAndPath(withRestriction(unknownSection), "scene.ref.unresolved", "scenarios[0].incidents[1].sections[0]"));
	SceneIncident unknownNode = restriction;
	unknownNode.sections.clear();
	unknownNode.fromNodeId = "node-1";
	unknownNode.toNodeId = "node-999";
	QVERIFY(hasCodeAndPath(withRestriction(unknownNode), "scene.ref.unresolved", "scenarios[0].incidents[1].to_node"));

	for (const double speed : {0.0, -5.0, std::numeric_limits<double>::quiet_NaN()}) {
		SceneIncident slow = restriction;
		slow.maxSpeedKmh = speed;
		QVERIFY(hasCodeAndPath(withRestriction(slow), "scene.incident.speed", "scenarios[0].incidents[1].max_speed_kmh"));
	}
	SceneIncident noSpeed = restriction;
	noSpeed.maxSpeedKmh.reset();
	QVERIFY(hasCodeAndPath(withRestriction(noSpeed), "scene.incident.speed", "scenarios[0].incidents[1].max_speed_kmh"));

	SceneIncident endBeforeStart = restriction;
	endBeforeStart.endSeconds = 100.0;
	QVERIFY(hasCodeAndPath(withRestriction(endBeforeStart), "scene.incident.window", "scenarios[0].incidents[1].end_seconds"));
	// The run lasts 3600 s: a restriction that starts at its end never applies, one that ends after it lasts to its end.
	SceneIncident afterRun = restriction;
	afterRun.startSeconds = 3600.0;
	afterRun.endSeconds = 4000.0;
	QVERIFY(hasCodeAndPath(withRestriction(afterRun), "scene.incident.window", "scenarios[0].incidents[1].start_seconds"));
	SceneIncident pastRun = restriction;
	pastRun.endSeconds = 5000.0;
	QVERIFY(!hasErrors(withRestriction(pastRun)));

	SceneIncident breakdownFields = restriction;
	breakdownFields.target = "service-1";
	breakdownFields.hasReducedSpeed = true;
	breakdownFields.reducedSpeedKmh = 30.0;
	QVERIFY(hasCodeAndPath(withRestriction(breakdownFields), "scene.incident.fields", "scenarios[0].incidents[1]"));
	SceneModel speedOnFailure = completeScene();
	speedOnFailure.scenarios[0].incidents[0].maxSpeedKmh = 40.0;
	QVERIFY(hasCodeAndPath(validateScene(speedOnFailure), "scene.incident.fields", "scenarios[0].incidents[0].max_speed_kmh"));
}

void TestSceneValidator::standbyServicesValidate() {
	SceneModel scene = shortTurnScene();
	scene.services[1].standby = true;
	QVERIFY(hasCodeAndPath(validateRunnableScene(scene), "scene.measure.short_turn.return_start", "scenarios[0].measures[0].station"));
	scene.services[1].stops.erase(scene.services[1].stops.begin());
	QVERIFY(!hasCode(validateRunnableScene(scene), "scene.measure.short_turn.return_start"));
	QVERIFY(!hasCode(validateRunnableScene(scene), "scene.service.standby.unused"));
	// The builder ignores the entry time of a standby service, so a planned time before it is in order; it must still be valid.
	SceneService& standby = scene.services[1];
	standby.hasEntryTime = true;
	standby.entryTimeSeconds = standby.stops.front().plannedDepartureSeconds + 500.0;
	QVERIFY(!hasCode(validateRunnableScene(scene), "scene.time.order"));
	standby.standby = false;
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.time.order"));
	standby.standby = true;
	standby.entryTimeSeconds = -1.0;
	QVERIFY(hasCode(validateRunnableScene(scene), "scene.time.entry.invalid"));
	standby.hasEntryTime = false;
	scene.scenarios[0].measures.clear();
	const auto unused = validateRunnableScene(scene);
	const SceneDiagnostic* warning = findCode(unused, "scene.service.standby.unused");
	QVERIFY(warning);
	QVERIFY(warning->severity == SceneSeverity::Warning);
	QCOMPARE(warning->path, std::string("services[service-2].standby"));
	SceneScenario alternative;
	alternative.id = "alternative";
	alternative.measures.push_back({"turn-other", MeasureType::ShortTurn, "service-1", true, 1, 150.0, "station-2", "service-2", 1});
	scene.scenarios.push_back(alternative);
	QVERIFY(!hasCode(validateRunnableScene(scene), "scene.service.standby.unused"));

	for (const bool join : {false, true}) {
		for (const int index : {0, 1}) {
			SceneModel connected = splitJoinScene(join);
			connected.services[index].standby = true;
			const std::string endpoint = index == 0 ? ".from_service" : ".to_service";
			QVERIFY(hasCodeAndPath(validateRunnableScene(connected), "scene.connection.standby", "rolling_stock_connections[0]" + endpoint));
		}
	}
	SceneModel passengers = completeScene();
	passengers.services[0].standby = true;
	QVERIFY(hasCodeAndPath(validateRunnableScene(passengers), "scene.passenger.leg.standby", "passengers[0].journeys[0].legs[0].service"));
}

// A service names a timetable variant that the case lists, a variant replaces services of the regular timetable, and no passenger
// leg rides a variant service. Variant ids are unique and not empty. A rolling stock connection or a transfer connection may name
// a variant service. A run builds no variant service, so a case needs a regular service to run, and the trains of variant services
// do not count towards the most that a run expands.
void TestSceneValidator::timetableVariantsValidate() {
	SceneModel scene = connectedScene();
	scene.services[1].timetable = "closure";
	scene.timetables.push_back({"closure", "Closure", {"service-1"}});
	QVERIFY(!hasErrors(validateRunnableScene(scene)));
	SceneModel transfer = scene;
	transfer.transferConnections.push_back({"wait", "service-1", "service-2", "station-2"});
	QVERIFY(!hasErrors(validateRunnableScene(transfer)));

	SceneModel unknown = scene;
	unknown.services[1].timetable = "closures";
	const auto unresolved = validateScene(unknown);
	QVERIFY(hasCodeAndPath(unresolved, "scene.ref.unresolved", "services[service-2].timetable"));
	QCOMPARE(findCode(unresolved, "scene.ref.unresolved")->relatedId, std::string("closures"));

	SceneModel replaces = scene;
	replaces.timetables[0].replaces = {"service-1", "service-9", "service-2"};
	const auto replaced = validateScene(replaces);
	QVERIFY(!hasCodeAndPath(replaced, "scene.timetable.replaces", "timetables[0].replaces[0]"));
	QVERIFY2(hasCodeAndPath(replaced, "scene.timetable.replaces", "timetables[0].replaces[1]"), "an unknown service is refused");
	QVERIFY2(hasCodeAndPath(replaced, "scene.timetable.replaces", "timetables[0].replaces[2]"), "a variant service is refused");

	SceneModel ids = scene;
	ids.timetables.push_back({"closure", "Again", {}});
	ids.timetables.push_back({"", "No id", {}});
	const auto idDiagnostics = validateScene(ids);
	QVERIFY(hasCodeAndPath(idDiagnostics, "scene.id.duplicate", "timetables[1].id"));
	QVERIFY(hasCodeAndPath(idDiagnostics, "scene.id.empty", "timetables[2].id"));

	SceneModel rider = scene;
	rider.passengers[0].journeys[0].legs[0].serviceId = "service-2";
	QVERIFY(hasCodeAndPath(validateScene(rider), "scene.timetable.passenger_leg", "passengers[0].journeys[0].legs[0].service"));
	QVERIFY(!hasCode(validateScene(scene), "scene.timetable.passenger_leg"));

	SceneModel variantsOnly = scene;
	variantsOnly.services[0].timetable = "closure";
	variantsOnly.timetables[0].replaces.clear();
	variantsOnly.passengers.clear();
	QVERIFY(hasCodeAndSeverity(validateRunnableScene(variantsOnly), "scene.services.none", SceneSeverity::Error));
	QVERIFY(!hasCode(validateRunnableScene(scene), "scene.services.none"));

	// service-2 repeats for more trains than a run may expand, which matters only while it is a regular service.
	SceneModel many = scene;
	many.services[1].hasRepeat = true;
	many.services[1].headwaySeconds = 3600.0;
	many.services[1].hasRepeatCount = true;
	many.services[1].repeatCount = RuntimeLimits::kMaxExpandedTrains + 1;
	const auto tooMany = [](const std::vector<SceneDiagnostic>& diagnostics) {
		return std::any_of(diagnostics.begin(), diagnostics.end(), [](const SceneDiagnostic& diagnostic) {
			return diagnostic.code == "scene.capacity.runtime" && contains(diagnostic.message, "The run has more than");
		});
	};
	QVERIFY2(!tooMany(validateRunnableScene(many)), "the trains of a variant service do not count");
	many.services[1].timetable.clear();
	many.timetables.clear();
	QVERIFY2(tooMany(validateRunnableScene(many)), "the trains of a regular service count");
}

// A switch names a variant that the case lists, its window ends after it starts and lies after 0, and the windows of the switches
// of a scenario may meet but not overlap. Switch ids are unique across the scenarios.
void TestSceneValidator::timetableSwitchesValidate() {
	SceneModel scene = connectedScene();
	scene.services[1].timetable = "closure";
	scene.timetables.push_back({"closure", "Closure", {"service-1"}});
	scene.scenarios[0].timetableSwitches = {{"morning", "closure", 0.0, 600.0}, {"noon", "closure", 600.0, 1200.0}};
	QVERIFY2(!hasErrors(validateRunnableScene(scene)), "windows that meet do not overlap");

	SceneModel unknown = scene;
	unknown.scenarios[0].timetableSwitches[1].timetable = "closures";
	const auto unresolved = validateScene(unknown);
	QVERIFY(hasCodeAndPath(unresolved, "scene.ref.unresolved", "scenarios[0].timetable_switches[1].timetable"));

	SceneModel window = scene;
	window.scenarios[0].timetableSwitches[0].endSeconds = 0.0;
	window.scenarios[0].timetableSwitches[1].startSeconds = -1.0;
	const auto windows = validateScene(window);
	QVERIFY2(hasCodeAndPath(windows, "scene.timetable.window", "scenarios[0].timetable_switches[0].end_seconds"), "an empty window is refused");
	QVERIFY2(hasCodeAndPath(windows, "scene.timetable.window", "scenarios[0].timetable_switches[1].start_seconds"), "a negative start is refused");
	QVERIFY2(!hasCode(windows, "scene.timetable.overlap"), "a refused window overlaps nothing");

	SceneModel overlap = scene;
	overlap.scenarios[0].timetableSwitches[0].endSeconds = 601.0;
	const auto overlaps = validateScene(overlap);
	QVERIFY(hasCodeAndPath(overlaps, "scene.timetable.overlap", "scenarios[0].timetable_switches[1].start_seconds"));
	QCOMPARE(findCode(overlaps, "scene.timetable.overlap")->relatedId, std::string("morning"));
	// A switch listed later but starting earlier overlaps too.
	std::swap(overlap.scenarios[0].timetableSwitches[0], overlap.scenarios[0].timetableSwitches[1]);
	QVERIFY(hasCodeAndPath(validateScene(overlap), "scene.timetable.overlap", "scenarios[0].timetable_switches[0].start_seconds"));
	// The switches of other scenarios do not overlap those of this one.
	SceneModel scenarios = scene;
	SceneScenario other = scenarios.scenarios[0];
	other.id = "other";
	other.timetableSwitches = {{"other-switch", "closure", 300.0, 900.0}};
	scenarios.scenarios.push_back(other);
	QVERIFY(!hasCode(validateScene(scenarios), "scene.timetable.overlap"));

	SceneModel ids = scenarios;
	ids.scenarios[1].timetableSwitches[0].id = "morning";
	QVERIFY(hasCodeAndPath(validateScene(ids), "scene.id.duplicate", "scenarios[1].timetable_switches[0].id"));

	// An announcement may come before the start or at it, not after it, and not before the run.
	SceneModel announced = scene;
	announced.scenarios[0].timetableSwitches[1].announceSeconds = 300.0;
	announced.scenarios[0].timetableSwitches[0].announceSeconds = 0.0;
	QVERIFY(!hasErrors(validateRunnableScene(announced)));
	for (const double seconds : {601.0, -1.0, std::numeric_limits<double>::infinity()}) {
		announced.scenarios[0].timetableSwitches[1].announceSeconds = seconds;
		QVERIFY(hasCodeAndPath(validateScene(announced), "scene.timetable.announce", "scenarios[0].timetable_switches[1].announce_seconds"));
	}
}

void TestSceneValidator::timetableTransitionsValidate() {
	// service-1 leaves station-1 at 100 s, before the switch, and service-2 of the variant leaves station-2 at 800 s, in it.
	SceneModel scene = connectedScene();
	scene.rollingStockConnections.clear();
	scene.services[1].timetable = "closure";
	scene.timetables.push_back({"closure", "Closure", {"service-1"}});
	SceneTimetableSwitch timetableSwitch{"morning", "closure", 150.0, 1200.0};
	timetableSwitch.transitions = {{"service-1", 1, "station-2", "service-2", 1}};
	scene.scenarios[0].timetableSwitches = {timetableSwitch};
	QVERIFY2(!hasErrors(validateRunnableScene(scene)), "a train continues as a variant train that starts where it ends");
	const std::string path = "scenarios[0].timetable_switches[0].transitions[0]";
	const auto rejects = [&scene](const std::function<void(SceneModel&, SceneTimetableTransition&)>& change, const char* code,
							 const std::string& where) {
		SceneModel changed = scene;
		change(changed, changed.scenarios[0].timetableSwitches[0].transitions[0]);
		return hasCodeAndPath(validateScene(changed), code, where);
	};
	const char* const transition = "scene.timetable.transition";
	QVERIFY(rejects([](SceneModel&, SceneTimetableTransition& rule) { rule.serviceId = "service-9"; }, "scene.ref.unresolved", path + ".service"));
	QVERIFY2(rejects([](SceneModel&, SceneTimetableTransition& rule) { rule.serviceId = "service-2"; }, transition, path + ".service"),
		"a variant service is not replaced");
	QVERIFY(rejects([](SceneModel&, SceneTimetableTransition& rule) { rule.occurrence = 2; }, transition, path + ".occurrence"));
	QVERIFY2(rejects([](SceneModel& model, SceneTimetableTransition&) { model.scenarios[0].timetableSwitches[0].startSeconds = 50.0; },
				 transition, path + ".occurrence"),
		"a train that leaves after the start is suspended");
	QVERIFY(rejects([](SceneModel&, SceneTimetableTransition& rule) { rule.endAtStation = "station-9"; }, "scene.ref.unresolved",
		path + ".end_at_station"));
	QVERIFY2(rejects([](SceneModel&, SceneTimetableTransition& rule) { rule.endAtStation = "station-1"; }, transition, path + ".end_at_station"),
		"the first stop is not a later stop");
	QVERIFY2(rejects([](SceneModel&, SceneTimetableTransition& rule) { rule.endAtStation = "next"; }, transition, path + ".end_at_station"),
		"a train that continues needs a named station");
	QVERIFY(rejects([](SceneModel&, SceneTimetableTransition& rule) { rule.continueAsServiceId = "service-1"; }, transition,
		path + ".continue_as.service"));
	QVERIFY2(rejects([](SceneModel& model, SceneTimetableTransition&) { model.services[1].stops[0].stationId = "station-1"; }, transition,
				 path + ".continue_as.service"),
		"the variant train starts elsewhere");
	QVERIFY(rejects([](SceneModel&, SceneTimetableTransition& rule) { rule.continueAsOccurrence = 2; }, transition,
		path + ".continue_as.occurrence"));
	QVERIFY2(rejects([](SceneModel& model, SceneTimetableTransition&) { model.scenarios[0].timetableSwitches[0].endSeconds = 700.0; },
				 transition, path + ".continue_as.occurrence"),
		"the switch does not run a variant train that leaves after its end");

	// A rule without a train to continue as may end at the next stop.
	SceneModel ends = scene;
	ends.scenarios[0].timetableSwitches[0].transitions[0] = {"service-1", 1, "next", "", 1};
	QVERIFY(!hasErrors(validateRunnableScene(ends)));

	// Two rules for one train, and two trains that continue as one variant train.
	SceneModel twice = scene;
	twice.services[0].hasRepeat = true;
	twice.services[0].headwaySeconds = 20.0;
	twice.services[0].hasRepeatCount = true;
	twice.services[0].repeatCount = 2;
	std::vector<SceneTimetableTransition>& rules = twice.scenarios[0].timetableSwitches[0].transitions;
	rules.push_back({"service-1", 2, "station-2", "service-2", 1});
	rules.push_back({"service-1", 2, "next", "", 1});
	const auto twiceDiagnostics = validateScene(twice);
	QVERIFY(hasCodeAndPath(twiceDiagnostics, transition, "scenarios[0].timetable_switches[0].transitions[1].continue_as.occurrence"));
	QVERIFY(hasCodeAndPath(twiceDiagnostics, transition, "scenarios[0].timetable_switches[0].transitions[2]"));
}

QTEST_APPLESS_MAIN(TestSceneValidator)
#include "test_scenevalidator.moc"
