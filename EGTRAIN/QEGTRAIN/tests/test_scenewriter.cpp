#include "scene/LoadedDataSummary.h"
#include "scene/SceneModel.h"
#include "scene/SceneFieldReader.h"
#include "scene/SceneWriter.h"
#include "scene/SignallingLevel.h"
#include "scene/StagedDirectory.h"
#include "scene/StopInsertion.h"

#include <QScopeGuard>
#include <QString>
#include <QTest>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <iostream>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using json = nlohmann::json;

static std::string readBytes(const fs::path& path) {
	std::ifstream input(path, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

static std::map<std::string, std::string> readDirectoryBytes(const fs::path& directory) {
	std::map<std::string, std::string> files;
	for (const auto& entry : fs::directory_iterator(directory)) {
		if (entry.is_regular_file())
			files.emplace(entry.path().filename().string(), readBytes(entry.path()));
	}
	return files;
}

static bool hasSiblingArtifact(const fs::path& destination, const std::string& kind) {
	const fs::path parent = destination.parent_path().empty() ? fs::path(".")
															  : destination.parent_path();
	const std::string prefix = destination.filename().string() + "." + kind + "-";
	for (const auto& entry : fs::directory_iterator(parent)) {
		if (entry.path().filename().string().rfind(prefix, 0) == 0)
			return true;
	}
	return false;
}

static void printErrors(const std::vector<SceneDiagnostic>& diagnostics, const char* label) {
	for (const auto& diagnostic : diagnostics) {
		if (diagnostic.severity == SceneSeverity::Error)
			std::cerr << label << ": " << toDisplayText(diagnostic) << "\n";
	}
}

#ifndef _WIN32
static bool hasOnlyFile(const fs::path& directory, const std::string& filename) {
	size_t count = 0;
	bool found = false;
	for (const auto& entry : fs::directory_iterator(directory)) {
		++count;
		found = found || entry.path().filename() == filename;
	}
	return count == 1 && found;
}

// Limits the size of files the process can grow, so that a write fails part way.
struct FileSizeLimit {
	rlimit previous{};
	bool active = false;
	void (*previousHandler)(int) = SIG_DFL;

	explicit FileSizeLimit(rlim_t bytes) {
		if (getrlimit(RLIMIT_FSIZE, &previous) != 0)
			return;
		previousHandler = std::signal(SIGXFSZ, SIG_IGN);
		rlimit limit = previous;
		limit.rlim_cur = bytes;
		active = setrlimit(RLIMIT_FSIZE, &limit) == 0;
	}

	~FileSizeLimit() {
		if (active)
			setrlimit(RLIMIT_FSIZE, &previous);
		std::signal(SIGXFSZ, previousHandler);
	}
};
#endif

struct TempDir {
	fs::path path;

	TempDir() {
		static int counter = 0;
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		path = fs::temp_directory_path() / ("scene_writer_test_" + std::to_string(stamp) + "_" + std::to_string(counter++));
		fs::create_directories(path);
	}

	~TempDir() {
		std::error_code error;
		fs::remove_all(path, error);
	}
};

static SceneModel completeScene() {
	SceneModel scene;
	scene.schemaVersion = 1;
	scene.name = "Canonical complete scene";
	scene.description = "Writer round-trip";
	scene.baseTime = "08:00:00";
	scene.settings.hasDuration = true;
	scene.settings.durationSeconds = 3600.0;
	scene.settings.hasBufferTime = true;
	scene.settings.bufferTimeSeconds = 120.0;
	scene.settings.hasRecoveryTime = true;
	scene.settings.recoveryTimePercent = 5.0;
	scene.settings.passengerMaxTransfers = 4;

	scene.tracks.push_back({"track-1"});
	scene.nodes.push_back({"node-1", "track-1", 0.0, 0.0});
	scene.nodes.push_back({"node-2", "track-1", 1.0, 0.0});
	scene.arcs.push_back({"arc-1", "track-1", "node-1", "node-2", 0.0, 0.0, 40.0});
	scene.blocks.push_back({"block-1", "track-1", 0.5});
	scene.blocks.push_back({"block-2", "track-1", 0.5});
	scene.connections.push_back({"connection-1", "node-1", "node-2", true, 30.0});
	scene.trackViews.push_back({"track-1", -2, 1, false});

	SceneStation first;
	first.id = "station-1";
	first.name = "Origin";
	first.platforms.push_back({"platform-1", {"node-1"}});
	scene.stations.push_back(first);
	SceneStation second;
	second.id = "station-2";
	second.name = "Destination";
	second.platforms.push_back({"platform-2", {"node-2"}});
	scene.stations.push_back(second);
	SceneStationView stationView;
	stationView.stationId = "station-1";
	stationView.latitude = 55.6761;
	stationView.longitude = 12.5683;
	stationView.regions = {{1, 0.25}, {2, 0.75}};
	stationView.corridors = {"main", "branch"};
	scene.stationViews.push_back(stationView);

	sceneSignals(scene).push_back({"signal-1", "@block-1@"});
	scene.signallingAreas.push_back({"area-1", 0.25, 0.75, 4, "track-1"});
	SceneRoute route;
	route.id = "route-1";
	route.blocks = {"block-1", "block-2"};
	route.hasCorridor = true;
	route.corridor = "corridor-1";
	route.reversed = true;
	scene.routes.push_back(route);
	scene.blockDependencies.push_back({"block-2", "block-1"});
	scene.singleTrackRestrictions.push_back({"block-1", "block-2", "block-1", "block-2"});
	scene.stationBoundaries.push_back({"block-1", true, "block-2", false});

	SceneTrainUnit unit;
	unit.id = "unit-1";
	unit.hasPhysical = true;
	unit.physical.mass_of_traction_unit_kg = 100000.0;
	unit.physical.max_speed_ms = 40.0;
	unit.physical.max_deceleration_ms2 = 0.7;
	unit.physical.length_m = 50.0;
	unit.tractionCurve.push_back({{0.0, 40.0, 100000.0, 0.0, 0.0}});
	unit.sourceDataFile = "/TrainData/unit-1.txt";
	scene.trainUnits.push_back(unit);
	scene.compositions.push_back({"composition-1", {"unit-1"}});

	SceneService service;
	service.id = "service-1";
	service.operatingCode = "R100";
	service.composition = "composition-1";
	service.route = "route-1";
	service.hasEntryTime = true;
	service.entryTimeSeconds = 60.0;
	SceneStop origin;
	origin.stationId = "station-1";
	origin.platformId = "platform-1";
	origin.hasPlannedDeparture = true;
	origin.plannedDepartureSeconds = 100.0;
	SceneStop destination;
	destination.stationId = "station-2";
	destination.platformId = "platform-2";
	destination.hasPlannedArrival = true;
	destination.plannedArrivalSeconds = 200.0;
	service.stops = {origin, destination};
	scene.services.push_back(service);

	SceneScenario baseline;
	baseline.id = "baseline";
	baseline.name = "Baseline";
	baseline.description = "No disruption";
	baseline.incidents.push_back({"incident-1", IncidentType::SignalFailure, "signal-1", 300.0, 600.0});
	baseline.entranceDelays.push_back({"service-1", 1, "station-1", 30.0});
	scene.scenarios.push_back(baseline);
	SceneScenario alternate;
	alternate.id = "alternate";
	alternate.name = "Alternate";
	SceneIncident enhancedBreakdown{"breakdown-2", IncidentType::TrainBreakdown, "service-1", 900.0, 0.0};
	enhancedBreakdown.hasOccurrence = true;
	enhancedBreakdown.occurrence = 2;
	enhancedBreakdown.hasReducedSpeed = true;
	enhancedBreakdown.reducedSpeedKmh = 40.0;
	enhancedBreakdown.terminateAtDestination = true;
	alternate.incidents.push_back(enhancedBreakdown);
	scene.scenarios.push_back(alternate);
	scene.defaultScenarioId = "baseline";

	ScenePassenger passenger;
	passenger.id = "passenger-1";
	ScenePassengerJourney journey;
	journey.id = "journey-1";
	journey.activity = "commute";
	journey.originStationId = "station-1";
	journey.destinationStationId = "station-2";
	journey.plannedDepartureStartSeconds = 0.0;
	journey.plannedDepartureEndSeconds = 120.0;
	journey.plannedArrivalStartSeconds = 180.0;
	journey.plannedArrivalEndSeconds = 300.0;
	journey.legs.push_back({"leg-1", "station-1", "station-2", "service-1", 1});
	passenger.journeys.push_back(journey);
	scene.passengers.push_back(passenger);

	scene.importReport.push_back({"stations", "legacy/stations", 2, 2, 0, 0});
	return scene;
}

// Every field the writer can emit holds a value that differs from its default and from the other fields of its struct,
// so that a dropped or swapped field changes the saved files. Fields that are not set here keep the value of
// completeScene(). The values are arbitrary test data.
static SceneModel populatedScene() {
	SceneModel scene = completeScene();
	scene.importReport[0] = {"stations", "legacy/stations.txt", 11, 7, 3, 2};

	scene.tracks.push_back({"track-2"});
	scene.trackViews.push_back({"track-2", 3, 4, true, true});
	scene.nodes[0] = {"node-1", "track-1", 0.5, -0.25};
	scene.nodes[1] = {"node-2", "track-2", 1.75, 0.625};
	scene.arcs[0].curvatureRadiusM = 1250.5;
	scene.arcs[0].gradientPercent = -1.5;
	scene.blocks[0].lengthKm = 0.625;
	scene.blocks[1].lengthKm = 1.125;
	scene.blocks.push_back({"block-3", "track-1", 0.875});
	scene.blocks.push_back({"block-4", "track-2", 1.25});

	scene.stations[0].hasPosition = true;
	scene.stations[0].positionKm = 12.5;
	scene.stations[0].hasArea = true;
	scene.stations[0].areaStartKm = 12.125;
	scene.stations[0].areaEndKm = 12.875;
	ScenePlatform& platform = scene.stations[0].platforms[0];
	platform.nodeIds = {"node-1", "node-2"};
	platform.hasLength = true;
	platform.lengthM = 213.5;
	platform.hasWidth = true;
	platform.widthM = 4.25;

	scene.singleTrackRestrictions[0] = {"block-1", "block-2", "block-3", "block-4"};
	scene.stationBoundaries[0].direction = true;
	scene.stationBoundaries.push_back({"block-3", false, "", false});

	SceneTrainUnit& unit = scene.trainUnits[0];
	unit.physical = {81234.5, 12345.25, 7.0, 44.5, 0.875, 9.75, 0.0125, 1.375, 63.5};
	unit.tractionCurve.clear();
	unit.tractionCurve.push_back({{1.5, 21.5, 91000.5, 410.25, 3.125}});
	unit.tractionCurve.push_back({{21.5, 41.5, 81000.25, 320.75, 2.0625}});
	unit.sourceTractionFile = "/TrainData/unit-1-traction.txt";

	SceneService& service = scene.services[0];
	service.performancePercent = 87.5;
	service.hasMaximumSpeed = true;
	service.maximumSpeedKmh = 137.5;
	service.through = true;
	service.category = "regional";
	service.visualizationColor = "#1A2B3C";
	service.hasRepeat = true;
	service.headwaySeconds = 900.0;
	service.hasRepeatCount = true;
	service.repeatCount = 3;
	service.hasOperatingCodeStep = true;
	service.operatingCodeStep = 2;
	service.stops[0].hasPlannedArrival = true;
	service.stops[0].plannedArrivalSeconds = 80.0;
	service.stops[0].dwellSeconds = 20.0;
	service.stops[1].dwellSeconds = 45.0;

	scene.defaultScenarioId = "alternate";
	scene.scenarios[0].entranceDelays[0].occurrence = 3;
	scene.scenarios[0].entranceDelays.push_back({"service-1", 1, "station-2", 12.5});
	SceneIncident& breakdown = scene.scenarios[1].incidents[0];
	breakdown.hasEndSeconds = true;
	breakdown.endSeconds = 1500.0;
	breakdown.reducedSpeedKmh = 35.5;

	ScenePassengerJourney& journey = scene.passengers[0].journeys[0];
	journey.plannedDepartureStartSeconds = 15.5;
	journey.plannedDepartureEndSeconds = 125.5;
	journey.plannedArrivalStartSeconds = 185.25;
	journey.plannedArrivalEndSeconds = 305.75;
	journey.legs.push_back({"leg-2", "station-2", "station-1", "service-1", 2});
	return scene;
}

// completeScene() with the optional platform geometry and service properties set, as saved by an older version.
static SceneModel authoredScene() {
	SceneModel source = completeScene();
	source.savedWithAppVersion = "0.9.0";
	source.stations[0].platforms[0].hasLength = true;
	source.stations[0].platforms[0].lengthM = 125.0;
	source.stations[0].platforms[0].hasWidth = true;
	source.stations[0].platforms[0].widthM = 3.75;
	source.services[0].performancePercent = 87.5;
	source.services[0].hasMaximumSpeed = true;
	source.services[0].maximumSpeedKmh = 120.0;
	source.services[0].hasRepeat = true;
	source.services[0].headwaySeconds = 900.0;
	source.services[0].hasRepeatCount = true;
	source.services[0].repeatCount = 3;
	source.services[0].hasOperatingCodeStep = true;
	source.services[0].operatingCodeStep = 2;
	return source;
}

static bool loadHasNoErrors(const fs::path& scenePath, SceneModel& scene) {
	SceneLoadResult loaded = loadScene(scenePath.string());
	printErrors(loaded.diagnostics, "load");
	scene = loaded.scene;
	return !hasErrors(loaded.diagnostics);
}

static const char* const kCanonicalSceneFiles[] = {"scene.json", "infrastructure.json", "stations.json",
	"signalling.json", "rolling_stock.json", "services.json", "scenarios.json", "passengers.json", "views.json"};

// Every save writes these. passengers.json and views.json follow the content of the scene.
static const char* const kAlwaysWrittenFiles[] = {"scene.json", "infrastructure.json", "stations.json",
	"signalling.json", "rolling_stock.json", "services.json", "scenarios.json"};

// The parsed content of a scene file, or an empty object when the file does not exist.
static json readJsonFile(const fs::path& path) {
	if (!fs::exists(path))
		return json::object();
	json value = json::parse(readBytes(path), nullptr, false);
	return value.is_discarded() ? json::object() : value;
}

// Names every file that is in one directory only or has other bytes in the two.
static bool sameDirectoryBytes(const fs::path& first, const fs::path& second, const std::string& label) {
	const auto firstFiles = readDirectoryBytes(first);
	const auto secondFiles = readDirectoryBytes(second);
	bool same = true;
	for (const auto& file : firstFiles) {
		const auto other = secondFiles.find(file.first);
		if (other == secondFiles.end()) {
			std::cerr << "scene codec " << label << ": " << file.first << " is only in the first save\n";
			same = false;
		} else if (other->second != file.second) {
			const auto difference = std::mismatch(file.second.begin(), file.second.end(), other->second.begin(),
				other->second.end());
			std::cerr << "scene codec " << label << ": " << file.first << " differs at byte "
					  << (difference.first - file.second.begin()) << "\n";
			same = false;
		}
	}
	for (const auto& file : secondFiles) {
		if (firstFiles.count(file.first) == 0) {
			std::cerr << "scene codec " << label << ": " << file.first << " is only in the second save\n";
			same = false;
		}
	}
	return same;
}

// A save holds only canonical files, always the seven that every save writes, and never the flat incidents.json.
static bool hasCanonicalFileNames(const fs::path& directory, const std::string& label) {
	const auto files = readDirectoryBytes(directory);
	bool canonical = true;
	for (const auto& file : files) {
		const std::string& name = file.first;
		if (std::none_of(std::begin(kCanonicalSceneFiles), std::end(kCanonicalSceneFiles),
				[&name](const char* known) { return name == known; })) {
			std::cerr << "scene codec " << label << ": " << name << " is not a canonical scene file\n";
			canonical = false;
		}
	}
	for (const char* name : kAlwaysWrittenFiles) {
		if (files.count(name) == 0) {
			std::cerr << "scene codec " << label << ": " << name << " is missing\n";
			canonical = false;
		}
	}
	return canonical;
}

// The entries of the array at keys[depth], or, when deeper keys follow, of the arrays below each entry added up.
// A missing file, key or array counts as zero.
static std::size_t countEntries(const json& value, const std::vector<const char*>& keys, std::size_t depth = 0) {
	if (!value.is_object() || !value.contains(keys[depth]) || !value[keys[depth]].is_array())
		return 0;
	const json& entries = value[keys[depth]];
	if (depth + 1 == keys.size())
		return entries.size();
	std::size_t total = 0;
	for (const json& entry : entries)
		total += countEntries(entry, keys, depth + 1);
	return total;
}

struct EntryCount {
	const char* file;
	std::vector<const char*> keys;
};

// The scene directories under the Scenes directory, without hidden ones. Sets error when the directory cannot be read.
static std::set<fs::path> committedSceneDirectories(std::error_code& error) {
	std::set<fs::path> directories;
	for (fs::directory_iterator entry(fs::path(EGTRAIN_SCENES_DIR), error), end; !error && entry != end;
		entry.increment(error)) {
		if (entry->is_directory(error) && entry->path().filename().string().front() != '.')
			directories.insert(entry->path());
	}
	return directories;
}

// The pointer with every array index replaced by "#", so that all entries of an array share one table row.
static std::string withoutIndexes(const std::string& pointer) {
	std::string result;
	for (std::size_t position = 0; position < pointer.size();) {
		const std::size_t end = std::min(pointer.find('/', position + 1), pointer.size());
		const std::string token = pointer.substr(position + 1, end - position - 1);
		const bool index = !token.empty() && token.find_first_not_of("0123456789") == std::string::npos;
		result += "/" + (index ? std::string("#") : token);
		position = end;
	}
	return result;
}

// Adds the pointer of every value that is neither an object nor an array of objects or arrays.
static void collectLeaves(const json& value, const std::string& pointer, std::set<std::string>& leaves) {
	if (value.is_object()) {
		for (auto member = value.begin(); member != value.end(); ++member)
			collectLeaves(member.value(), pointer + "/" + member.key(), leaves);
	} else if (value.is_array()
		&& std::any_of(value.begin(), value.end(), [](const json& item) { return item.is_structured(); })) {
		for (std::size_t index = 0; index < value.size(); ++index)
			collectLeaves(value[index], pointer + "/" + std::to_string(index), leaves);
	} else {
		leaves.insert(withoutIndexes(pointer));
	}
}

struct WrittenValue {
	const char* file;
	const char* pointer;
	json expected;
};

// One row per key the writer can emit. The populated model sets every flag that makes the writer emit an optional key.
static const std::vector<WrittenValue>& populatedSceneTable() {
	static const std::vector<WrittenValue> table = {
		{"scene.json", "/schema_version", 1},
		{"scene.json", "/name", "Canonical complete scene"},
		{"scene.json", "/description", "Writer round-trip"},
		{"scene.json", "/base_time", "08:00:00"},
		{"scene.json", "/saved_with_app_version", EGTRAIN_APP_VERSION},
		{"scene.json", "/units/distance", "m"},
		{"scene.json", "/units/time", "s"},
		{"scene.json", "/units/speed", "m/s"},
		{"scene.json", "/simulation_settings/duration_seconds", 3600.0},
		{"scene.json", "/simulation_settings/buffer_time_seconds", 120.0},
		{"scene.json", "/simulation_settings/recovery_time_percent", 5.0},
		{"scene.json", "/simulation_settings/passenger_max_transfers", 4},
		{"scene.json", "/import_report/0/category", "stations"},
		{"scene.json", "/import_report/0/source_file", "legacy/stations.txt"},
		{"scene.json", "/import_report/0/source_count", 11},
		{"scene.json", "/import_report/0/converted_count", 7},
		{"scene.json", "/import_report/0/skipped_count", 3},
		{"scene.json", "/import_report/0/unresolved_references", 2},
		{"infrastructure.json", "/tracks/0/id", "track-1"},
		{"infrastructure.json", "/tracks/1/id", "track-2"},
		{"infrastructure.json", "/nodes/0/id", "node-1"},
		{"infrastructure.json", "/nodes/0/track", "track-1"},
		{"infrastructure.json", "/nodes/0/x_km", 0.5},
		{"infrastructure.json", "/nodes/0/y_km", -0.25},
		{"infrastructure.json", "/nodes/1/id", "node-2"},
		{"infrastructure.json", "/nodes/1/track", "track-2"},
		{"infrastructure.json", "/nodes/1/x_km", 1.75},
		{"infrastructure.json", "/nodes/1/y_km", 0.625},
		{"infrastructure.json", "/arcs/0/id", "arc-1"},
		{"infrastructure.json", "/arcs/0/track", "track-1"},
		{"infrastructure.json", "/arcs/0/from", "node-1"},
		{"infrastructure.json", "/arcs/0/to", "node-2"},
		{"infrastructure.json", "/arcs/0/curvature_radius_m", 1250.5},
		{"infrastructure.json", "/arcs/0/gradient_percent", -1.5},
		{"infrastructure.json", "/arcs/0/speed_limit_ms", 40.0},
		{"infrastructure.json", "/blocks/0/id", "block-1"},
		{"infrastructure.json", "/blocks/0/track", "track-1"},
		{"infrastructure.json", "/blocks/0/length_km", 0.625},
		{"infrastructure.json", "/blocks/1/id", "block-2"},
		{"infrastructure.json", "/blocks/1/length_km", 1.125},
		{"infrastructure.json", "/blocks/2/id", "block-3"},
		{"infrastructure.json", "/blocks/3/track", "track-2"},
		{"infrastructure.json", "/blocks/3/length_km", 1.25},
		{"infrastructure.json", "/connections/0/id", "connection-1"},
		{"infrastructure.json", "/connections/0/from", "node-1"},
		{"infrastructure.json", "/connections/0/to", "node-2"},
		{"infrastructure.json", "/connections/0/speed_limit_ms", 30.0},
		{"stations.json", "/stations/0/id", "station-1"},
		{"stations.json", "/stations/0/name", "Origin"},
		{"stations.json", "/stations/0/position_km", 12.5},
		{"stations.json", "/stations/0/area_start_km", 12.125},
		{"stations.json", "/stations/0/area_end_km", 12.875},
		{"stations.json", "/stations/0/platforms/0/id", "platform-1"},
		{"stations.json", "/stations/0/platforms/0/nodes", json::array({"node-1", "node-2"})},
		{"stations.json", "/stations/0/platforms/0/length_m", 213.5},
		{"stations.json", "/stations/0/platforms/0/width_m", 4.25},
		{"stations.json", "/stations/1/id", "station-2"},
		{"stations.json", "/stations/1/name", "Destination"},
		{"stations.json", "/stations/1/platforms/0/id", "platform-2"},
		{"stations.json", "/stations/1/platforms/0/nodes", json::array({"node-2"})},
		{"signalling.json", "/signals/0/id", "signal-1"},
		{"signalling.json", "/signals/0/protected_section", "@block-1@"},
		{"signalling.json", "/signalling_areas/0/id", "area-1"},
		{"signalling.json", "/signalling_areas/0/start_km", 0.25},
		{"signalling.json", "/signalling_areas/0/end_km", 0.75},
		{"signalling.json", "/signalling_areas/0/level", 4},
		{"signalling.json", "/signalling_areas/0/track", "track-1"},
		{"signalling.json", "/routes/0/id", "route-1"},
		{"signalling.json", "/routes/0/blocks", json::array({"block-1", "block-2"})},
		{"signalling.json", "/routes/0/corridor", "corridor-1"},
		{"signalling.json", "/routes/0/reversed", true},
		{"signalling.json", "/block_dependencies/0/block", "block-2"},
		{"signalling.json", "/block_dependencies/0/depends_on", "block-1"},
		{"signalling.json", "/single_track_restrictions/0/start_block", "block-1"},
		{"signalling.json", "/single_track_restrictions/0/end_block", "block-2"},
		{"signalling.json", "/single_track_restrictions/0/protected_start_block", "block-3"},
		{"signalling.json", "/single_track_restrictions/0/protected_end_block", "block-4"},
		{"signalling.json", "/station_boundaries/0/entrance_block", "block-1"},
		{"signalling.json", "/station_boundaries/0/exit_block", "block-2"},
		{"signalling.json", "/station_boundaries/0/direction", true},
		{"signalling.json", "/station_boundaries/1/entrance_block", "block-3"},
		{"signalling.json", "/station_boundaries/1/direction", false},
		{"rolling_stock.json", "/train_units/0/id", "unit-1"},
		{"rolling_stock.json", "/train_units/0/physical/mass_of_traction_unit_kg", 81234.5},
		{"rolling_stock.json", "/train_units/0/physical/mass_of_a_wagon_kg", 12345.25},
		{"rolling_stock.json", "/train_units/0/physical/number_of_wagons", 7.0},
		{"rolling_stock.json", "/train_units/0/physical/max_speed_ms", 44.5},
		{"rolling_stock.json", "/train_units/0/physical/max_deceleration_ms2", 0.875},
		{"rolling_stock.json", "/train_units/0/physical/frontal_area_m2", 9.75},
		{"rolling_stock.json", "/train_units/0/physical/resistance_coefficient", 0.0125},
		{"rolling_stock.json", "/train_units/0/physical/jerk_ms3", 1.375},
		{"rolling_stock.json", "/train_units/0/physical/length_m", 63.5},
		{"rolling_stock.json", "/train_units/0/traction_curve/0", json::array({1.5, 21.5, 91000.5, 410.25, 3.125})},
		{"rolling_stock.json", "/train_units/0/traction_curve/1", json::array({21.5, 41.5, 81000.25, 320.75, 2.0625})},
		{"rolling_stock.json", "/train_units/0/source/data_file", "/TrainData/unit-1.txt"},
		{"rolling_stock.json", "/train_units/0/source/traction_file", "/TrainData/unit-1-traction.txt"},
		{"rolling_stock.json", "/compositions/0/id", "composition-1"},
		{"rolling_stock.json", "/compositions/0/units", json::array({"unit-1"})},
		{"services.json", "/services/0/id", "service-1"},
		{"services.json", "/services/0/composition", "composition-1"},
		{"services.json", "/services/0/route", "route-1"},
		{"services.json", "/services/0/operating_code", "R100"},
		{"services.json", "/services/0/category", "regional"},
		{"services.json", "/services/0/visualization_color", "#1A2B3C"},
		{"services.json", "/services/0/performance_percent", 87.5},
		{"services.json", "/services/0/maximum_speed_kmh", 137.5},
		{"services.json", "/services/0/through", true},
		{"services.json", "/services/0/entry_time_seconds", 60.0},
		{"services.json", "/services/0/repeat/headway_seconds", 900.0},
		{"services.json", "/services/0/repeat/count", 3},
		{"services.json", "/services/0/repeat/operating_code_step", 2},
		{"services.json", "/services/0/stops/0/station", "station-1"},
		{"services.json", "/services/0/stops/0/platform", "platform-1"},
		{"services.json", "/services/0/stops/0/planned_arrival_seconds", 80.0},
		{"services.json", "/services/0/stops/0/planned_departure_seconds", 100.0},
		{"services.json", "/services/0/stops/0/dwell_seconds", 20.0},
		{"services.json", "/services/0/stops/1/station", "station-2"},
		{"services.json", "/services/0/stops/1/planned_arrival_seconds", 200.0},
		{"services.json", "/services/0/stops/1/dwell_seconds", 45.0},
		{"scenarios.json", "/default_scenario_id", "alternate"},
		{"scenarios.json", "/scenarios/0/id", "baseline"},
		{"scenarios.json", "/scenarios/0/name", "Baseline"},
		{"scenarios.json", "/scenarios/0/description", "No disruption"},
		{"scenarios.json", "/scenarios/0/incidents/0/id", "incident-1"},
		{"scenarios.json", "/scenarios/0/incidents/0/type", "signal_failure"},
		{"scenarios.json", "/scenarios/0/incidents/0/target", "signal-1"},
		{"scenarios.json", "/scenarios/0/incidents/0/start_seconds", 300.0},
		{"scenarios.json", "/scenarios/0/incidents/0/end_seconds", 600.0},
		{"scenarios.json", "/scenarios/0/entrance_delays/0/service", "service-1"},
		{"scenarios.json", "/scenarios/0/entrance_delays/0/occurrence", 3},
		{"scenarios.json", "/scenarios/0/entrance_delays/0/station", "station-1"},
		{"scenarios.json", "/scenarios/0/entrance_delays/0/delay_seconds", 30.0},
		{"scenarios.json", "/scenarios/0/entrance_delays/1/occurrence", 1},
		{"scenarios.json", "/scenarios/0/entrance_delays/1/station", "station-2"},
		{"scenarios.json", "/scenarios/0/entrance_delays/1/delay_seconds", 12.5},
		{"scenarios.json", "/scenarios/1/id", "alternate"},
		{"scenarios.json", "/scenarios/1/name", "Alternate"},
		{"scenarios.json", "/scenarios/1/entrance_delays", json::array()},
		{"scenarios.json", "/scenarios/1/incidents/0/id", "breakdown-2"},
		{"scenarios.json", "/scenarios/1/incidents/0/type", "train_breakdown"},
		{"scenarios.json", "/scenarios/1/incidents/0/target", "service-1"},
		{"scenarios.json", "/scenarios/1/incidents/0/start_seconds", 900.0},
		{"scenarios.json", "/scenarios/1/incidents/0/end_seconds", 1500.0},
		{"scenarios.json", "/scenarios/1/incidents/0/occurrence", 2},
		{"scenarios.json", "/scenarios/1/incidents/0/reduced_speed_kmh", 35.5},
		{"scenarios.json", "/scenarios/1/incidents/0/terminate_at_destination", true},
		{"passengers.json", "/passengers/0/id", "passenger-1"},
		{"passengers.json", "/passengers/0/journeys/0/id", "journey-1"},
		{"passengers.json", "/passengers/0/journeys/0/activity", "commute"},
		{"passengers.json", "/passengers/0/journeys/0/origin", "station-1"},
		{"passengers.json", "/passengers/0/journeys/0/destination", "station-2"},
		{"passengers.json", "/passengers/0/journeys/0/planned_departure/start_seconds", 15.5},
		{"passengers.json", "/passengers/0/journeys/0/planned_departure/end_seconds", 125.5},
		{"passengers.json", "/passengers/0/journeys/0/planned_arrival/start_seconds", 185.25},
		{"passengers.json", "/passengers/0/journeys/0/planned_arrival/end_seconds", 305.75},
		{"passengers.json", "/passengers/0/journeys/0/legs/0/id", "leg-1"},
		{"passengers.json", "/passengers/0/journeys/0/legs/0/origin", "station-1"},
		{"passengers.json", "/passengers/0/journeys/0/legs/0/destination", "station-2"},
		{"passengers.json", "/passengers/0/journeys/0/legs/0/service", "service-1"},
		{"passengers.json", "/passengers/0/journeys/0/legs/0/occurrence", 1},
		{"passengers.json", "/passengers/0/journeys/0/legs/1/id", "leg-2"},
		{"passengers.json", "/passengers/0/journeys/0/legs/1/origin", "station-2"},
		{"passengers.json", "/passengers/0/journeys/0/legs/1/destination", "station-1"},
		{"passengers.json", "/passengers/0/journeys/0/legs/1/service", "service-1"},
		{"passengers.json", "/passengers/0/journeys/0/legs/1/occurrence", 2},
		{"views.json", "/tracks/0/track", "track-1"},
		{"views.json", "/tracks/0/level", -2},
		{"views.json", "/tracks/0/region", 1},
		{"views.json", "/tracks/0/visible", false},
		{"views.json", "/tracks/1/track", "track-2"},
		{"views.json", "/tracks/1/level", 3},
		{"views.json", "/tracks/1/region", 4},
		{"views.json", "/tracks/1/double_switch", true},
		{"views.json", "/stations/0/station", "station-1"},
		{"views.json", "/stations/0/latitude", 55.6761},
		{"views.json", "/stations/0/longitude", 12.5683},
		{"views.json", "/stations/0/regions/0/id", 1},
		{"views.json", "/stations/0/regions/0/position_km", 0.25},
		{"views.json", "/stations/0/regions/1/id", 2},
		{"views.json", "/stations/0/regions/1/position_km", 0.75},
		{"views.json", "/stations/0/corridors", json::array({"main", "branch"})},
	};
	return table;
}

static std::set<std::string> entryNames(const fs::path& directory) {
	std::set<std::string> names;
	for (const auto& entry : fs::directory_iterator(directory))
		names.insert(entry.path().filename().u8string());
	return names;
}

// Japanese and Thai characters, as UTF-8. No Windows code page holds both.
static const std::string kUnicodeName = "scene-\xE6\x97\xA5\xE6\x9C\xAC-\xE0\xB8\x81";

using Files = std::map<std::string, std::string>;

static void put(const fs::path& path, const std::string& bytes) {
	std::ofstream output(path, std::ios::binary);
	output << bytes;
}

// Saves authoredScene() to destination and adds a file and a folder that are not scene files.
static bool saveCaseWithOtherFiles(const fs::path& destination) {
	if (!saveScene(authoredScene(), destination.string()).success())
		return false;
	put(destination / "marker.txt", "marker\n");
	std::error_code ec;
	fs::create_directory(destination / "notes", ec);
	put(destination / "notes" / "operator.txt", "keep\n");
	return !ec && fs::is_regular_file(destination / "notes" / "operator.txt");
}

// The regular files below directory, relative to it.
static std::set<fs::path> filesBelow(const fs::path& directory) {
	std::set<fs::path> files;
	for (const auto& entry : fs::recursive_directory_iterator(directory)) {
		if (entry.is_regular_file())
			files.insert(entry.path().lexically_relative(directory).lexically_normal());
	}
	return files;
}

// The errors of a scenario file as "code path: message", in the order in which the loader reported them.
static std::vector<std::string> scenarioErrors(const ScenarioLoadResult& loaded) {
	std::vector<std::string> lines;
	for (const auto& diagnostic : loaded.diagnostics) {
		if (diagnostic.file == "scenario.json" && diagnostic.severity == SceneSeverity::Error)
			lines.push_back(diagnostic.code + " " + diagnostic.path + ": " + diagnostic.message);
	}
	return lines;
}

// One error per key, worded "<what> <key>" and located at <prefix>.<key>.
static std::vector<std::string> fieldErrors(const std::string& code, const std::string& prefix, const std::string& what,
	const std::vector<const char*>& keys) {
	std::vector<std::string> lines;
	for (const char* key : keys)
		lines.push_back(code + " " + prefix + "." + key + ": " + what + " " + key);
	return lines;
}

static void append(std::vector<std::string>& lines, const std::vector<std::string>& more) {
	lines.insert(lines.end(), more.begin(), more.end());
}

class TestSceneWriter : public QObject {
	Q_OBJECT

private slots:
	/// Standby is opt-in, requires schema 3 and survives saving without changing ordinary case bytes.
	void standbyServicesRoundTrip();
	/// The timetable of services and the timetable variants read back, save to the same bytes and are left out while unused.
	void timetableVariantsRoundTrip();
	void initTestCase();
	void savesCompleteScene();
	void failedSaveKeepsGeneration();
	void writesPlatformGeometry();
	void writesSignallingAreas();
	void omitsAbsentSignallingAreas();
	void writesPassengerTransferLimitOnlyWhenNotDefault();
	void writesPassengerWalkingTimeOnlyWhenNotDefault();
	void writesPassengerLateThresholdOnlyWhenNotDefault();
	void writesPassengerNoRouteWaitOnlyWhenNotDefault();
	void writesPassengerMassOnlyWhenNotDefault();
	void writesPassengerDemandArrivalsOnlyWhenNotDefault();
	void writesPlatformCapacityLimitOnlyWhenOn();
	void writesPassengerHistoryOnlyWhenOff();
	void writesConnectionHoldMaxOnlyWhenNotDefault();
	/// Checks omitted defaults and saved dwell control settings.
	void writesDwellControlSettingsOnlyWhenNotDefault();
	void writesRouteChoiceWeightsOnlyWhenNotDefault();
	void writesPassengerDwellSettingsOnlyWhenSet();
	void writesVirtualCouplingSettingsOnlyWhenNotDefault();
	void keepsUnchosenSignallingLevel();
	void writesServiceFields();
	void writesScenarios();
	void writesMeasuresWithSchemaTwo();
	void writesShortTurnsWithSchemaThree();
	void shortTurnFieldsParse();
	void writesBreakdownEndAtStationWithSchemaTwo();
	void writesStationMinimumDwellWithSchemaThree();
	void writesRollingStockConnectionsWithSchemaThree();
	/// Transfer connections are written as schema 4 with only the keys that differ from their defaults, and read back.
	void writesTransferConnectionsWithSchemaFour();
	/// Timetable switches are written as schema 4 only when a scenario has one, and read back; a wrong value is reported.
	void timetableSwitchesRoundTrip();
	void scenarioSignallingRoundTrips();
	/// The transition rules of a switch are written under transitions, with continue_as only when the train continues as another one,
	/// and read back to the same bytes, as is an announcement before the start. A switch without rules has no transitions key, and one
	/// announced at its start no announce_seconds.
	void timetableTransitionsRoundTrip();
	/// Round-trips optional parts and split/join settings; the settings alone do not raise the schema version.
	void writesSplitJoinFields();
	/// The safety margin keys are written only when they differ from their defaults, and a kind other than fixed makes the case
	/// schema 3.
	void writesSafetyMarginWithItsSchema();
	void savesStandaloneScenario();
	void savesDuplicatedScenario();
	void diagnosesInvalidScenario();
	void rejectsNonIntOccurrence_data();
	void rejectsNonIntOccurrence();
	void readsOccurrenceAtIntLimit();
	void writesMinimalScenarioBytes();
	void reportsBlockedScenarioDestination();
	void keepsScenarioOnFailedWrite();
	void writesPassengers();
	void encodesEmptyPassengerParts();
	void writesPassengerNameOnlyWhenSet();
	void writesStationAreaOnlyWhenSet();
	void reloadsCompleteScene();
	void omitsLegacyDefaults();
	void roundTripsServiceColour_data();
	void roundTripsServiceColour();
	void missingAppVersionIsValid();
	void summarisesLoadedData();
	void summarisesLoadedDataStatuses();
	void summarisesPassengerDemand();
	void savesBaselineScenarioWithoutScenarios();
	void readsHistoricalAliases();
	void insertsStopIntoCommittedService();
	void scenesFolderHoldsScenes();
	void sceneCodec_data();
	void sceneCodec();
	void populatedSceneKeys_data();
	void populatedSceneKeys();
	void populatedSceneTableIsComplete();
	void populatedSceneRoundTrips();
	void publishesSave();
	void savesUnderUnicodeNames();
	void createsStagedDirectory();
	void removesStagedDirectoryOutOfScope();
	void publishesIntoAbsentDestination();
	void publishesOverExistingDestination();
	void restoresDestinationAfterFailedRename();
	void reportsMissingDestination();
	void reportsScenarioFileDiagnostics();
	void savesEmptyNames();
	void savesIncompleteEntries();
	void flushesSaveBeforePublishing();
	void failedFlushKeepsCase_data();
	void failedFlushKeepsCase();
	void keepsBackupWhenParentFlushFails();
	void savesReadOnlyOtherFile();
	void flushesScenarioBeforeReplacing();
	void failedScenarioFlushKeepsFile();
	void warnsWhenScenarioFolderFlushFails();
	void flushesFileAndFolderToDisk_data();
	void flushesFileAndFolderToDisk();
	void roundTripsTrackClosureWithoutSchemaBump();
	void roundTripsSpeedRestriction();

private:
	TempDir m_temp;
	// The save of populatedScene() in m_temp, made once.
	fs::path m_populated;
	// The parsed files of that save, by file name.
	std::map<std::string, json> m_written;
};

void TestSceneWriter::initTestCase() {
	m_populated = m_temp.path / "populated";
	const SceneSaveResult saved = saveScene(populatedScene(), m_populated.string());
	printErrors(saved.diagnostics, "populated save");
	QVERIFY2(saved.success(), "scene codec populated scene: the model saves");
	for (const char* name : kCanonicalSceneFiles)
		m_written[name] = readJsonFile(m_populated / name);
}

// A save writes every canonical file and keeps the bytes it wrote as its snapshot.
void TestSceneWriter::savesCompleteScene() {
	TempDir temp;
	const SceneModel source = authoredScene();
	const SceneSaveResult saved = saveScene(source, temp.path.string());
	printErrors(saved.diagnostics, "save");
	// Complete canonical scene saves after a write attempt.
	QVERIFY(saved.success());
	QVERIFY(saved.writeAttempted);
	QVERIFY2(!saveScene(source, "").writeAttempted, "empty destination rejects before filesystem mutation");
	for (const char* file : {"scene.json", "infrastructure.json", "stations.json", "signalling.json",
			 "rolling_stock.json", "services.json", "scenarios.json", "passengers.json", "views.json"})
		QVERIFY2(fs::exists(temp.path / file), (std::string("all canonical files are written (") + file + ")").c_str());
	const std::string savedSnapshot = saved.inputSnapshot;
	const SceneInputSnapshot onDiskSnapshot = readSceneDirectorySnapshot(temp.path.string());
	// Successful save retains the exact framed canonical input snapshot.
	QVERIFY(!savedSnapshot.empty());
	QVERIFY(onDiskSnapshot.reason.empty());
	QVERIFY(savedSnapshot == onDiskSnapshot.bytes);
	QVERIFY2(!fs::exists(temp.path / "incidents.json"), "writer does not emit flat incidents.json");
	json savedScene;
	{
		std::ifstream input(temp.path / "scene.json");
		input >> savedScene;
	}
	QVERIFY2(savedScene["saved_with_app_version"] == EGTRAIN_APP_VERSION,
		"writer records the authoritative current app version");
}

// A save that fails leaves the previous save as it was, and the next save keeps the files that are not scene files.
void TestSceneWriter::failedSaveKeepsGeneration() {
	TempDir temp;
	const SceneModel source = authoredScene();
	const SceneSaveResult firstSave = saveScene(source, temp.path.string());
	QVERIFY2(firstSave.success(), "complete canonical scene saves");
	{
		std::ofstream marker(temp.path / "generation-marker.txt", std::ios::binary);
		marker << "original generation marker\n";
	}
	fs::create_directory(temp.path / "notes");
	{
		std::ofstream note(temp.path / "notes" / "operator.txt", std::ios::binary);
		note << "keep with scene\n";
	}
	const auto originalGeneration = readDirectoryBytes(temp.path);
	SceneModel malformed = source;
	malformed.passengers[0].journeys[0].activity = std::string("\xC3\x28", 2);
	const SceneSaveResult failedSave = saveScene(malformed, temp.path.string());
	// Malformed UTF-8 fails without publishing a partial generation.
	QVERIFY(!failedSave.success());
	QVERIFY(failedSave.writeAttempted);
	QVERIFY(hasErrors(failedSave.diagnostics));
	QVERIFY2(readDirectoryBytes(temp.path) == originalGeneration,
		"failed save preserves every byte of the previous generation");
	// Failed save removes sibling staging and backup artifacts.
	QVERIFY(!hasSiblingArtifact(temp.path, "staging"));
	QVERIFY(!hasSiblingArtifact(temp.path, "backup"));
	const SceneSaveResult replacementSave = saveScene(source, temp.path.string());
	// Successful generation replacement preserves unmanaged scene contents.
	QVERIFY(replacementSave.success());
	QVERIFY(fs::exists(temp.path / "generation-marker.txt"));
	QVERIFY(fs::exists(temp.path / "notes" / "operator.txt"));
	// Load retains the exact framed snapshot emitted by save, without the files that are not scene files.
	QVERIFY(loadScene(temp.path.string()).inputSnapshot == firstSave.inputSnapshot);
}

// The platform length and width are written only when they were set.
void TestSceneWriter::writesPlatformGeometry() {
	TempDir temp;
	QVERIFY2(saveScene(authoredScene(), temp.path.string()).success(), "complete canonical scene saves");
	json stations;
	{
		std::ifstream input(temp.path / "stations.json");
		input >> stations;
	}
	// Writer emits explicitly authored platform geometry.
	QVERIFY(stations["stations"][0]["platforms"][0]["length_m"] == 125.0);
	QVERIFY(stations["stations"][0]["platforms"][0]["width_m"] == 3.75);
	// Writer omits absent platform geometry.
	QVERIFY(!stations["stations"][1]["platforms"][0].contains("length_m"));
	QVERIFY(!stations["stations"][1]["platforms"][0].contains("width_m"));
}

// The signalling areas and the section a signal protects are written with all their fields.
void TestSceneWriter::writesSignallingAreas() {
	TempDir temp;
	QVERIFY2(saveScene(authoredScene(), temp.path.string()).success(), "complete canonical scene saves");
	json signalling;
	{
		std::ifstream input(temp.path / "signalling.json");
		input >> signalling;
	}
	// Writer emits signalling area fields.
	QCOMPARE(signalling["signalling_areas"].size(), std::size_t(1));
	QVERIFY(signalling["signalling_areas"][0]["id"] == "area-1");
	QVERIFY(signalling["signalling_areas"][0]["start_km"] == 0.25);
	QVERIFY(signalling["signalling_areas"][0]["end_km"] == 0.75);
	QVERIFY(signalling["signalling_areas"][0]["level"] == 4);
	QVERIFY(signalling["signalling_areas"][0]["track"] == "track-1");
	// Writer emits an explicitly bound signal section.
	QCOMPARE(signalling["signals"].size(), std::size_t(1));
	QVERIFY(signalling["signals"][0]["id"] == "signal-1");
	QVERIFY(signalling["signals"][0]["protected_section"] == "@block-1@");
}

// A scene without signalling areas and a signal without a section are written and read without either.
void TestSceneWriter::omitsAbsentSignallingAreas() {
	TempDir temp;
	SceneModel absentAreas = completeScene();
	absentAreas.signallingAreas.clear();
	sceneSignals(absentAreas)[0].protectedSection.clear();
	const fs::path absentAreasPath = temp.path / "absent-signalling-areas";
	QVERIFY2(saveScene(absentAreas, absentAreasPath.string()).success(), "scene without signalling areas saves");
	json absentSignalling;
	{
		std::ifstream input(absentAreasPath / "signalling.json");
		input >> absentSignalling;
	}
	QVERIFY2(!absentSignalling.contains("signalling_areas"), "writer preserves an absent signalling area array");
	QVERIFY2(!absentSignalling["signals"][0].contains("protected_section"),
		"writer omits an empty protected-section binding");
	SceneModel absentAreasReloaded;
	// Scene without signalling areas reloads with no inferred defaults.
	QVERIFY(loadHasNoErrors(absentAreasPath, absentAreasReloaded));
	QVERIFY(absentAreasReloaded.signallingAreas.empty());
	// ID-only signal input round-trips without inventing a binding.
	QCOMPARE(sceneSignals(absentAreasReloaded).size(), std::size_t(1));
	QVERIFY(sceneSignals(absentAreasReloaded)[0].protectedSection.empty());
}

// The transfer limit of passenger journeys is written only when it is not the default, so that existing files stay as they are.
void TestSceneWriter::writesPassengerTransferLimitOnlyWhenNotDefault() {
	TempDir temp;
	SceneModel scene = completeScene();
	scene.settings.passengerMaxTransfers = kDefaultPassengerMaxTransfers;
	const fs::path defaultPath = temp.path / "default-transfers";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with the default limit saves");
	json written;
	{
		std::ifstream input(defaultPath / "scene.json");
		input >> written;
	}
	QVERIFY2(!written["simulation_settings"].contains("passenger_max_transfers"), "the default limit is not written");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(defaultPath, reloaded));
	QCOMPARE(reloaded.settings.passengerMaxTransfers, kDefaultPassengerMaxTransfers);

	scene.settings.passengerMaxTransfers = 0;
	const fs::path zeroPath = temp.path / "zero-transfers";
	QVERIFY2(saveScene(scene, zeroPath.string()).success(), "scene with no transfers saves");
	QVERIFY(loadHasNoErrors(zeroPath, reloaded));
	QCOMPARE(reloaded.settings.passengerMaxTransfers, 0);
}

// The walking time per platform is written only when it is not the default, and a scene without the key loads as the default.
void TestSceneWriter::writesPassengerWalkingTimeOnlyWhenNotDefault() {
	TempDir temp;
	SceneModel scene = completeScene();
	scene.settings.passengerWalkingSecondsPerPlatform = kDefaultPassengerWalkingSeconds;
	const fs::path defaultPath = temp.path / "default-walking";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with the default walking time saves");
	json written;
	{
		std::ifstream input(defaultPath / "scene.json");
		input >> written;
	}
	QVERIFY2(!written["simulation_settings"].contains("passenger_walking_seconds_per_platform"), "the default is not written");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(defaultPath, reloaded));
	QCOMPARE(reloaded.settings.passengerWalkingSecondsPerPlatform, kDefaultPassengerWalkingSeconds);

	scene.settings.passengerWalkingSecondsPerPlatform = 0;
	const fs::path zeroPath = temp.path / "zero-walking";
	QVERIFY2(saveScene(scene, zeroPath.string()).success(), "scene with no walking time saves");
	QVERIFY(loadHasNoErrors(zeroPath, reloaded));
	QCOMPARE(reloaded.settings.passengerWalkingSecondsPerPlatform, 0);
}

// The late threshold is written only when it is not the default, and a scene without the key loads as the default.
void TestSceneWriter::writesPassengerLateThresholdOnlyWhenNotDefault() {
	TempDir temp;
	SceneModel scene = completeScene();
	scene.settings.passengerLateThresholdSeconds = kDefaultPassengerLateThresholdSeconds;
	const fs::path defaultPath = temp.path / "default-late-threshold";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with the default late threshold saves");
	json written;
	{
		std::ifstream input(defaultPath / "scene.json");
		input >> written;
	}
	QVERIFY2(!written["simulation_settings"].contains("passenger_late_threshold_seconds"), "the default is not written");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(defaultPath, reloaded));
	QCOMPARE(reloaded.settings.passengerLateThresholdSeconds, kDefaultPassengerLateThresholdSeconds);

	scene.settings.passengerLateThresholdSeconds = 0;
	const fs::path zeroPath = temp.path / "zero-late-threshold";
	QVERIFY2(saveScene(scene, zeroPath.string()).success(), "scene with a threshold of 0 saves");
	{
		std::ifstream input(zeroPath / "scene.json");
		input >> written;
	}
	QCOMPARE(written["simulation_settings"].value("passenger_late_threshold_seconds", -1), 0);
	QVERIFY(loadHasNoErrors(zeroPath, reloaded));
	QCOMPARE(reloaded.settings.passengerLateThresholdSeconds, 0);
}

// The wait of a passenger with no train is written only when it is not the default, and a scene without the key loads as the
// default, which is what an older release does with a scene that has the key.
void TestSceneWriter::writesPassengerNoRouteWaitOnlyWhenNotDefault() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path defaultPath = temp.path / "default-no-route-wait";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with the default wait saves");
	json written;
	{
		std::ifstream input(defaultPath / "scene.json");
		input >> written;
	}
	QVERIFY2(!written["simulation_settings"].contains("passenger_no_route_wait_seconds"), "the default is not written");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(defaultPath, reloaded));
	QCOMPARE(reloaded.settings.passengerNoRouteWaitSeconds, kDefaultPassengerNoRouteWaitSeconds);

	scene.settings.passengerNoRouteWaitSeconds = 0;
	const fs::path zeroPath = temp.path / "zero-no-route-wait";
	QVERIFY2(saveScene(scene, zeroPath.string()).success(), "scene with a wait of 0 saves");
	{
		std::ifstream input(zeroPath / "scene.json");
		input >> written;
	}
	QCOMPARE(written["simulation_settings"].value("passenger_no_route_wait_seconds", -1), 0);
	QVERIFY(loadHasNoErrors(zeroPath, reloaded));
	QCOMPARE(reloaded.settings.passengerNoRouteWaitSeconds, 0);
}

// The passenger mass and the brakes that adapt to the load are written only when they are not the default, and a scene without the
// keys loads as the defaults.
void TestSceneWriter::writesPassengerMassOnlyWhenNotDefault() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path defaultPath = temp.path / "default-passenger-mass";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with the default mass saves");
	json written;
	{
		std::ifstream input(defaultPath / "scene.json");
		input >> written;
	}
	QVERIFY2(!written["simulation_settings"].contains("passenger_mass_kg"), "the default is not written");
	QVERIFY2(!written["simulation_settings"].contains("passenger_brakes_adapt_to_load"), "the default is not written");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(defaultPath, reloaded));
	QCOMPARE_EQ(reloaded.settings.passengerMassKg, kDefaultPassengerMassKg);
	QVERIFY(!reloaded.settings.passengerBrakesAdaptToLoad);

	scene.settings.passengerMassKg = 0.0;
	scene.settings.passengerBrakesAdaptToLoad = true;
	const fs::path zeroPath = temp.path / "zero-passenger-mass";
	QVERIFY2(saveScene(scene, zeroPath.string()).success(), "scene with a mass of 0 saves");
	{
		std::ifstream input(zeroPath / "scene.json");
		input >> written;
	}
	QCOMPARE_EQ(written["simulation_settings"].value("passenger_mass_kg", -1.0), 0.0);
	QVERIFY(written["simulation_settings"].value("passenger_brakes_adapt_to_load", false));
	QVERIFY(loadHasNoErrors(zeroPath, reloaded));
	QCOMPARE_EQ(reloaded.settings.passengerMassKg, 0.0);
	QVERIFY(reloaded.settings.passengerBrakesAdaptToLoad);
}

// Demand arrivals are written only when not the default, and a scene without the key loads as the default.
void TestSceneWriter::writesPassengerDemandArrivalsOnlyWhenNotDefault() {
	TempDir temp;
	SceneModel scene = completeScene();
	scene.settings.passengerDemandArrivals = kDefaultPassengerDemandArrivals;
	const fs::path defaultPath = temp.path / "default-demand-arrivals";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with default demand arrivals saves");
	json written;
	{
		std::ifstream input(defaultPath / "scene.json");
		input >> written;
	}
	QVERIFY2(!written["simulation_settings"].contains("passenger_demand_arrivals"), "the default is not written");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(defaultPath, reloaded));
	QCOMPARE(reloaded.settings.passengerDemandArrivals, std::string(kDefaultPassengerDemandArrivals));

	scene.settings.passengerDemandArrivals = "random";
	const fs::path randomPath = temp.path / "random-demand-arrivals";
	QVERIFY2(saveScene(scene, randomPath.string()).success(), "scene with random demand arrivals saves");
	{
		std::ifstream input(randomPath / "scene.json");
		input >> written;
	}
	QCOMPARE(written["simulation_settings"].value("passenger_demand_arrivals", ""), std::string("random"));
	QVERIFY(loadHasNoErrors(randomPath, reloaded));
	QCOMPARE(reloaded.settings.passengerDemandArrivals, std::string("random"));
}

// passenger_platform_capacity_limit is omitted while off and written and loaded back when on.
void TestSceneWriter::writesPlatformCapacityLimitOnlyWhenOn() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path offPath = temp.path / "platform-limit-off";
	QVERIFY2(saveScene(scene, offPath.string()).success(), "scene with default platform capacity limit saves");
	json written;
	{
		std::ifstream input(offPath / "scene.json");
		input >> written;
	}
	QVERIFY(!written.contains("simulation_settings") || !written["simulation_settings"].contains("passenger_platform_capacity_limit"));
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(offPath, reloaded));
	QVERIFY(!reloaded.settings.passengerPlatformCapacityLimit);

	scene.settings.passengerPlatformCapacityLimit = true;
	const fs::path onPath = temp.path / "platform-limit-on";
	QVERIFY2(saveScene(scene, onPath.string()).success(), "scene with platform capacity limit on saves");
	{
		std::ifstream input(onPath / "scene.json");
		input >> written;
	}
	QCOMPARE(written["simulation_settings"].value("passenger_platform_capacity_limit", false), true);
	QVERIFY(loadHasNoErrors(onPath, reloaded));
	QVERIFY(reloaded.settings.passengerPlatformCapacityLimit);
}

// The passenger history is written only when off, and a scene without the key loads with it on.
void TestSceneWriter::writesPassengerHistoryOnlyWhenOff() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path onPath = temp.path / "history-on";
	QVERIFY2(saveScene(scene, onPath.string()).success(), "scene with the history on saves");
	json written;
	{
		std::ifstream input(onPath / "scene.json");
		input >> written;
	}
	QVERIFY2(!written["simulation_settings"].contains("passenger_history"), "the default is not written");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(onPath, reloaded));
	QCOMPARE(reloaded.settings.passengerHistory, std::string(kDefaultPassengerHistory));

	scene.settings.passengerHistory = "off";
	const fs::path offPath = temp.path / "history-off";
	QVERIFY2(saveScene(scene, offPath.string()).success(), "scene with the history off saves");
	{
		std::ifstream input(offPath / "scene.json");
		input >> written;
	}
	QCOMPARE(written["simulation_settings"].value("passenger_history", ""), std::string("off"));
	QVERIFY(loadHasNoErrors(offPath, reloaded));
	QCOMPARE(reloaded.settings.passengerHistory, std::string("off"));
}

// The max transfer connection time is written only when it differs from 180 s. The connection holding keys of older cases load
// without error but are not written again.
void TestSceneWriter::writesConnectionHoldMaxOnlyWhenNotDefault() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path defaultPath = temp.path / "hold-default";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with the default max transfer connection time saves");
	QVERIFY(!readJsonFile(defaultPath / "scene.json")["simulation_settings"].contains("connection_hold_max_s"));

	scene.settings.connectionHoldMaxSeconds = 240;
	const fs::path changedPath = temp.path / "hold-changed";
	QVERIFY2(saveScene(scene, changedPath.string()).success(), "scene with another max transfer connection time saves");
	json written = readJsonFile(changedPath / "scene.json");
	QCOMPARE(written["simulation_settings"].value("connection_hold_max_s", 0), 240);
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(changedPath, reloaded));
	QCOMPARE(reloaded.settings.connectionHoldMaxSeconds, 240);

	written["simulation_settings"]["connection_holding"] = true;
	written["simulation_settings"]["connection_hold_min_passengers"] = 12;
	std::ofstream(changedPath / "scene.json", std::ios::trunc) << written.dump(4) << "\n";
	const auto legacyHolding = [](const SceneLoadResult& loaded) {
		return static_cast<int>(std::count_if(loaded.diagnostics.begin(), loaded.diagnostics.end(), [](const SceneDiagnostic& diagnostic) {
			return diagnostic.severity == SceneSeverity::Warning && diagnostic.code == "scene.transfer.legacy_holding"
				&& diagnostic.path == "simulation_settings.connection_holding";
		}));
	};
	QCOMPARE(legacyHolding(loadScene(changedPath.string())), 1);
	QVERIFY(loadHasNoErrors(changedPath, reloaded));
	const fs::path againPath = temp.path / "hold-again";
	QVERIFY2(saveScene(reloaded, againPath.string()).success(), "the older case saves");
	written = readJsonFile(againPath / "scene.json");
	for (const char* const key : {"connection_holding", "connection_hold_min_passengers"})
		QVERIFY2(!written["simulation_settings"].contains(key), key);
	QCOMPARE(written["simulation_settings"].value("connection_hold_max_s", 0), 240);

	// A case that lists transfer connections holds for them, so the key needs no warning.
	json services = readJsonFile(changedPath / "services.json");
	services["transfer_connections"] = json::array({{{"id", "wait"}, {"from_service", "service-1"}, {"to_service", "service-1"}, {"station", "station-1"}}});
	std::ofstream(changedPath / "services.json", std::ios::trunc) << services.dump(4) << "\n";
	QCOMPARE(legacyHolding(loadScene(changedPath.string())), 0);
}

// Dwell control settings are omitted while at their defaults and written and loaded back when changed.
void TestSceneWriter::writesDwellControlSettingsOnlyWhenNotDefault() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path defaultPath = temp.path / "dwell-control-default";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with default dwell control saves");
	json written;
	{
		std::ifstream input(defaultPath / "scene.json");
		input >> written;
	}
	for (const char* key : {"dwell_control", "dwell_control_min_s", "dwell_control_max_hold_s", "dwell_control_headway_fraction",
			 "dwell_control_late_threshold_s", "dwell_control_services", "dwell_control_stations"}) {
		const bool hasKey = written.contains("simulation_settings") && written["simulation_settings"].contains(key);
		QVERIFY2(!hasKey, key);
	}
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(defaultPath, reloaded));
	QVERIFY(!reloaded.settings.dwellControl);
	QCOMPARE_EQ(reloaded.settings.dwellControlMinSeconds, kDefaultDwellControlMinSeconds);
	QCOMPARE_EQ(reloaded.settings.dwellControlMaxHoldSeconds, kDefaultDwellControlMaxHoldSeconds);
	QCOMPARE_EQ(reloaded.settings.dwellControlHeadwayFraction, kDefaultDwellControlHeadwayFraction);
	QCOMPARE_EQ(reloaded.settings.dwellControlLateThresholdSeconds, kDefaultDwellControlLateThresholdSeconds);
	QVERIFY(reloaded.settings.dwellControlServices.empty());
	QVERIFY(reloaded.settings.dwellControlStations.empty());

	scene.settings.dwellControl = true;
	scene.settings.dwellControlMinSeconds = 15.0;
	scene.settings.dwellControlMaxHoldSeconds = 90.0;
	scene.settings.dwellControlHeadwayFraction = 0.75;
	scene.settings.dwellControlLateThresholdSeconds = 45.0;
	scene.settings.dwellControlServices = {"service-1"};
	scene.settings.dwellControlStations = {"station-1"};
	const fs::path setPath = temp.path / "dwell-control-set";
	QVERIFY2(saveScene(scene, setPath.string()).success(), "scene with dwell control settings saves");
	{
		std::ifstream input(setPath / "scene.json");
		input >> written;
	}
	QCOMPARE(written["simulation_settings"].value("dwell_control", false), true);
	QCOMPARE_EQ(written["simulation_settings"].value("dwell_control_min_s", -1.0), 15.0);
	QCOMPARE_EQ(written["simulation_settings"].value("dwell_control_max_hold_s", -1.0), 90.0);
	QCOMPARE_EQ(written["simulation_settings"].value("dwell_control_headway_fraction", -1.0), 0.75);
	QCOMPARE_EQ(written["simulation_settings"].value("dwell_control_late_threshold_s", -1.0), 45.0);
	QVERIFY(written["schema_version"] == kCurrentSceneSchemaVersion);
	QVERIFY(written["simulation_settings"]["dwell_control_services"] == json::array({"service-1"}));
	QVERIFY(written["simulation_settings"]["dwell_control_stations"] == json::array({"station-1"}));
	QVERIFY(loadHasNoErrors(setPath, reloaded));
	QVERIFY(reloaded.settings.dwellControl);
	QCOMPARE_EQ(reloaded.settings.dwellControlMinSeconds, 15.0);
	QCOMPARE_EQ(reloaded.settings.dwellControlMaxHoldSeconds, 90.0);
	QCOMPARE_EQ(reloaded.settings.dwellControlHeadwayFraction, 0.75);
	QCOMPARE_EQ(reloaded.settings.dwellControlLateThresholdSeconds, 45.0);
	QVERIFY(reloaded.settings.dwellControlServices == std::vector<std::string>({"service-1"}));
	QVERIFY(reloaded.settings.dwellControlStations == std::vector<std::string>({"station-1"}));

	// An entry that is not a string is an error, and the others are read.
	written["simulation_settings"]["dwell_control_services"] = json::array({"service-1", 7});
	written["simulation_settings"]["dwell_control_stations"] = json::array({true, "station-1"});
	std::ofstream(setPath / "scene.json", std::ios::trunc) << written.dump(4) << "\n";
	const SceneLoadResult mistyped = loadScene(setPath.string());
	for (const char* path : {"simulation_settings.dwell_control_services[1]", "simulation_settings.dwell_control_stations[0]"}) {
		const bool reported = std::any_of(mistyped.diagnostics.begin(), mistyped.diagnostics.end(),
			[path](const SceneDiagnostic& diagnostic) { return diagnostic.code == "scene.field.missing" && diagnostic.path == path; });
		QVERIFY2(reported, path);
	}
	QVERIFY(mistyped.scene.settings.dwellControlServices == std::vector<std::string>({"service-1"}));
	QVERIFY(mistyped.scene.settings.dwellControlStations == std::vector<std::string>({"station-1"}));
}

// The route choice weights are written only when they are not the defaults, and a scene without the keys loads the defaults.
void TestSceneWriter::writesRouteChoiceWeightsOnlyWhenNotDefault() {
	const char* const keys[] = {"passenger_in_vehicle_weight", "passenger_waiting_weight", "passenger_walking_weight",
		"passenger_transfer_penalty_seconds", "passenger_crowding_weight"};
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path defaultPath = temp.path / "default-weights";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with the default weights saves");
	json written;
	{
		std::ifstream input(defaultPath / "scene.json");
		input >> written;
	}
	for (const char* key : keys)
		QVERIFY2(!written["simulation_settings"].contains(key), key);
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(defaultPath, reloaded));
	QCOMPARE_EQ(reloaded.settings.passengerTransferPenaltySeconds, kDefaultPassengerTransferPenaltySeconds);
	QCOMPARE_EQ(reloaded.settings.passengerCrowdingWeight, kDefaultPassengerCrowdingWeight);

	scene.settings.passengerInVehicleWeight = 1.25;
	scene.settings.passengerWaitingWeight = 2.0;
	scene.settings.passengerWalkingWeight = 0.0;
	scene.settings.passengerTransferPenaltySeconds = 300.0;
	scene.settings.passengerCrowdingWeight = 1.5;
	const fs::path setPath = temp.path / "set-weights";
	QVERIFY2(saveScene(scene, setPath.string()).success(), "scene with weights saves");
	{
		std::ifstream input(setPath / "scene.json");
		input >> written;
	}
	QCOMPARE(written["simulation_settings"].value("passenger_walking_weight", -1.0), 0.0);
	QCOMPARE(written["simulation_settings"].value("passenger_transfer_penalty_seconds", -1.0), 300.0);
	QVERIFY(loadHasNoErrors(setPath, reloaded));
	QCOMPARE_EQ(reloaded.settings.passengerInVehicleWeight, 1.25);
	QCOMPARE_EQ(reloaded.settings.passengerWaitingWeight, 2.0);
	QCOMPARE_EQ(reloaded.settings.passengerWalkingWeight, 0.0);
	QCOMPARE_EQ(reloaded.settings.passengerTransferPenaltySeconds, 300.0);
	QCOMPARE_EQ(reloaded.settings.passengerCrowdingWeight, 1.5);
}

// The dwell settings are written when the scene sets them and left out otherwise, so that existing files stay as they are.
void TestSceneWriter::writesPassengerDwellSettingsOnlyWhenSet() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path absentPath = temp.path / "dwell-absent";
	QVERIFY2(saveScene(scene, absentPath.string()).success(), "scene without dwell settings saves");
	json written;
	{
		std::ifstream input(absentPath / "scene.json");
		input >> written;
	}
	for (const char* key : {"passenger_dwell_coefficients", "passenger_platform_crowding_threshold",
			 "passenger_onboard_crowding_threshold", "passenger_car_boarding_threshold"}) {
		const bool hasKey = written.contains("simulation_settings") && written["simulation_settings"].contains(key);
		QVERIFY2(!hasKey, key);
	}
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(absentPath, reloaded));
	QVERIFY(!reloaded.settings.passengerDwellCoefficients);
	QVERIFY(!reloaded.settings.passengerPlatformCrowdingThreshold);
	QVERIFY(!reloaded.settings.passengerOnboardCrowdingThreshold);
	QVERIFY(!reloaded.settings.passengerCarBoardingThreshold);

	scene.settings.passengerDwellCoefficients = std::vector<double>{6.0, 0.5, 17.5, 0.5, 4.5, 21.0, 0.05, 0.5};
	scene.settings.passengerPlatformCrowdingThreshold = 0.5;
	scene.settings.passengerOnboardCrowdingThreshold = 0.75;
	scene.settings.passengerCarBoardingThreshold = 12;
	const fs::path setPath = temp.path / "dwell-set";
	QVERIFY2(saveScene(scene, setPath.string()).success(), "scene with dwell settings saves");
	QVERIFY(loadHasNoErrors(setPath, reloaded));
	QCOMPARE(reloaded.settings.passengerDwellCoefficients, scene.settings.passengerDwellCoefficients);
	QCOMPARE(reloaded.settings.passengerPlatformCrowdingThreshold, std::optional<double>(0.5));
	QCOMPARE(reloaded.settings.passengerOnboardCrowdingThreshold, std::optional<double>(0.75));
	QCOMPARE(reloaded.settings.passengerCarBoardingThreshold, std::optional<int>(12));
}

// The virtual coupling settings and the margin of the ends of authority are written only when they differ from the defaults,
// and a scene without them loads with the defaults.
void TestSceneWriter::writesVirtualCouplingSettingsOnlyWhenNotDefault() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path defaultPath = temp.path / "coupling-default";
	QVERIFY2(saveScene(scene, defaultPath.string()).success(), "scene with the default coupling settings saves");
	json written;
	{
		std::ifstream input(defaultPath / "scene.json");
		input >> written;
	}
	for (const char* key : {"virtual_coupling_distance_m", "virtual_coupling_speed_tolerance_ms", "end_of_authority_margin_m",
			 "virtual_coupling_services"}) {
		const bool hasKey = written.contains("simulation_settings") && written["simulation_settings"].contains(key);
		QVERIFY2(!hasKey, key);
	}
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(defaultPath, reloaded));
	QCOMPARE_EQ(reloaded.settings.virtualCouplingDistanceM, kDefaultVirtualCouplingDistanceM);
	QCOMPARE_EQ(reloaded.settings.virtualCouplingSpeedToleranceMs, kDefaultVirtualCouplingSpeedToleranceMs);
	QCOMPARE_EQ(reloaded.settings.endOfAuthorityMarginM, kDefaultEndOfAuthorityMarginM);
	QVERIFY(reloaded.settings.virtualCouplingServices.empty());

	scene.settings.virtualCouplingDistanceM = 60.0;
	scene.settings.virtualCouplingSpeedToleranceMs = 0.5;
	scene.settings.endOfAuthorityMarginM = 25.5;
	scene.settings.virtualCouplingServices = {"service-1"};
	const fs::path setPath = temp.path / "coupling-set";
	QVERIFY2(saveScene(scene, setPath.string()).success(), "scene with coupling settings saves");
	{
		std::ifstream input(setPath / "scene.json");
		input >> written;
	}
	QVERIFY(written["simulation_settings"]["virtual_coupling_services"] == json::array({"service-1"}));
	QVERIFY(loadHasNoErrors(setPath, reloaded));
	QCOMPARE_EQ(reloaded.settings.virtualCouplingDistanceM, 60.0);
	QCOMPARE_EQ(reloaded.settings.virtualCouplingSpeedToleranceMs, 0.5);
	QCOMPARE_EQ(reloaded.settings.endOfAuthorityMarginM, 25.5);
	QVERIFY(reloaded.settings.virtualCouplingServices == std::vector<std::string>({"service-1"}));

	// A service that is not a string is reported and left out of the list.
	written["simulation_settings"]["virtual_coupling_services"] = json::array({"service-1", 7});
	{
		std::ofstream output(setPath / "scene.json");
		output << written.dump(4) << "\n";
	}
	const SceneLoadResult mistyped = loadScene(setPath.string());
	QVERIFY(std::any_of(mistyped.diagnostics.begin(), mistyped.diagnostics.end(), [](const SceneDiagnostic& diagnostic) {
		return diagnostic.code == "scene.field.missing" && diagnostic.path == "simulation_settings.virtual_coupling_services[1]";
	}));
	QVERIFY(mistyped.scene.settings.virtualCouplingServices == std::vector<std::string>({"service-1"}));
}

// An area whose signalling system is not chosen keeps that level through save and load.
void TestSceneWriter::keepsUnchosenSignallingLevel() {
	TempDir temp;
	SceneModel unchosenSystem = completeScene();
	unchosenSystem.signallingAreas[0].level = kSignallingLevelUnset;
	const fs::path unchosenSystemPath = temp.path / "unchosen-signalling-system";
	QVERIFY2(saveScene(unchosenSystem, unchosenSystemPath.string()).success(),
		"scene with an area whose signalling system is not chosen saves");
	json unchosenSignalling;
	{
		std::ifstream input(unchosenSystemPath / "signalling.json");
		input >> unchosenSignalling;
	}
	// Writer emits the level of an area whose signalling system is not chosen.
	QCOMPARE(unchosenSignalling["signalling_areas"].size(), std::size_t(1));
	QVERIFY(unchosenSignalling["signalling_areas"][0]["level"] == kSignallingLevelUnset);
	SceneModel unchosenReloaded;
	// An area whose signalling system is not chosen keeps its level through save and load.
	QVERIFY(loadHasNoErrors(unchosenSystemPath, unchosenReloaded));
	QCOMPARE(unchosenReloaded.signallingAreas.size(), std::size_t(1));
	QCOMPARE(unchosenReloaded.signallingAreas[0].level, kSignallingLevelUnset);
}

// The optional service properties are written, and the stops use the planned times without the old aliases.
void TestSceneWriter::writesServiceFields() {
	TempDir temp;
	QVERIFY2(saveScene(authoredScene(), temp.path.string()).success(), "complete canonical scene saves");
	json services;
	{
		std::ifstream input(temp.path / "services.json");
		input >> services;
	}
	const json& firstStop = services["services"][0]["stops"][0];
	QVERIFY2(services["services"][0]["operating_code"] == "R100", "writer emits the service operating code");
	// Writer emits optional performance and maximum speed.
	QVERIFY(services["services"][0]["performance_percent"] == 87.5);
	QVERIFY(services["services"][0]["maximum_speed_kmh"] == 120.0);
	// Writer emits explicit repeat count and operating-code step.
	QVERIFY(services["services"][0]["repeat"]["count"] == 3);
	QVERIFY(services["services"][0]["repeat"]["operating_code_step"] == 2);
	QVERIFY2(firstStop.contains("planned_departure_seconds"), "writer emits planned departure");
	QVERIFY2(!firstStop.contains("departure_seconds"), "writer omits legacy departure alias");
	const json& lastStop = services["services"][0]["stops"][1];
	QVERIFY2(lastStop.contains("planned_arrival_seconds"), "writer emits planned arrival");
	QVERIFY2(!lastStop.contains("arrival_seconds"), "writer omits legacy arrival alias");
}

// The scenarios are written with the default scenario and the fields of an enhanced breakdown.
void TestSceneWriter::writesScenarios() {
	TempDir temp;
	QVERIFY2(saveScene(authoredScene(), temp.path.string()).success(), "complete canonical scene saves");
	json scenarios;
	{
		std::ifstream input(temp.path / "scenarios.json");
		input >> scenarios;
	}
	QVERIFY2(scenarios["default_scenario_id"] == "baseline", "writer emits default_scenario_id");
	// Writer emits named scenarios.
	QCOMPARE(scenarios["scenarios"].size(), std::size_t(2));
	const json& enhancedJson = scenarios["scenarios"][1]["incidents"][0];
	// Writer preserves occurrence-specific reduced breakdown without recovery end.
	QVERIFY(enhancedJson["occurrence"] == 2);
	QVERIFY(enhancedJson["reduced_speed_kmh"] == 40.0);
	QVERIFY(enhancedJson["terminate_at_destination"] == true);
	QVERIFY(!enhancedJson.contains("end_seconds"));
}

// A case with measures is written as schema 2, which releases that read only schema 1 refuse, and reads back. Without
// measures the case is schema 1 again and its scenarios have no measures key.
void TestSceneWriter::writesMeasuresWithSchemaTwo() {
	TempDir temp;
	SceneModel source = authoredScene();
	source.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-1", true, 2, 300.0, "station-2"});
	source.scenarios[0].measures.push_back({"measure-2", MeasureType::CancelService, "service-1", false, 1, 120.0, ""});
	QVERIFY2(saveScene(source, temp.path.string()).success(), "a case with measures saves");
	const json scene = readJsonFile(temp.path / "scene.json");
	QVERIFY(scene["schema_version"] == 2);
	const json scenarios = readJsonFile(temp.path / "scenarios.json");
	const json& measures = scenarios["scenarios"][0]["measures"];
	QCOMPARE(measures.size(), std::size_t(2));
	QVERIFY2(measures[0] == json({{"id", "measure-1"}, {"type", "cancel_service"}, {"service", "service-1"}, {"time_seconds", 300.0}, {"occurrence", 2}, {"from_station", "station-2"}}),
		measures[0].dump().c_str());
	QVERIFY2(measures[1] == json({{"id", "measure-2"}, {"type", "cancel_service"}, {"service", "service-1"}, {"time_seconds", 120.0}}),
		measures[1].dump().c_str());

	SceneModel loaded;
	QVERIFY(loadHasNoErrors(temp.path, loaded));
	QCOMPARE(loaded.schemaVersion, 2);
	const std::vector<SceneMeasure>& read = loaded.scenarios[0].measures;
	QCOMPARE(read.size(), std::size_t(2));
	QCOMPARE(read[0].id, std::string("measure-1"));
	QVERIFY(read[0].hasOccurrence);
	QCOMPARE(read[0].occurrence, 2);
	QCOMPARE(read[0].timeSeconds, 300.0);
	QCOMPARE(read[0].fromStationId, std::string("station-2"));
	QVERIFY(!read[1].hasOccurrence);
	QVERIFY(read[1].fromStationId.empty());

	loaded.scenarios[0].measures.clear();
	TempDir second;
	QVERIFY2(saveScene(loaded, second.path.string()).success(), "the case saves without measures");
	QVERIFY(readJsonFile(second.path / "scene.json")["schema_version"] == 1);
	QVERIFY(!readJsonFile(second.path / "scenarios.json")["scenarios"][0].contains("measures"));
}

void TestSceneWriter::writesShortTurnsWithSchemaThree() {
	TempDir temp;
	SceneModel source = authoredScene();
	SceneMeasure measure{"turn", MeasureType::ShortTurn, "service-1", true, 2, 150.0, "station-2", "service-2", 3};
	measure.hasTurnaroundSeconds = true;
	measure.turnaroundSeconds = 120;
	source.scenarios[0].measures.push_back(measure);
	measure.id = "default-turn";
	measure.hasTurnaroundSeconds = false;
	source.scenarios[0].measures.push_back(measure);
	QVERIFY(saveScene(source, temp.path.string()).success());
	QVERIFY(readJsonFile(temp.path / "scene.json")["schema_version"] == 3);
	const json measures = readJsonFile(temp.path / "scenarios.json")["scenarios"][0]["measures"];
	QVERIFY2(measures[0] == json({{"id", "turn"}, {"type", "short_turn"}, {"service", "service-1"}, {"occurrence", 2}, {"time_seconds", 150.0}, {"station", "station-2"}, {"return_service", "service-2"}, {"return_occurrence", 3}, {"turnaround_seconds", 120}}), measures[0].dump().c_str());
	QVERIFY(!measures[1].contains("turnaround_seconds"));
	QVERIFY(!measures[0].contains("from_station"));
	SceneModel loaded;
	QVERIFY(loadHasNoErrors(temp.path, loaded));
	const SceneMeasure& read = loaded.scenarios[0].measures[0];
	QVERIFY(read.type == MeasureType::ShortTurn);
	QCOMPARE(read.fromStationId, std::string("station-2"));
	QCOMPARE(read.returnServiceId, std::string("service-2"));
	QCOMPARE(read.returnOccurrence, 3);
	QVERIFY(read.hasTurnaroundSeconds);
	QCOMPARE(read.turnaroundSeconds, 120);
	QVERIFY(!loaded.scenarios[0].measures[1].hasTurnaroundSeconds);
	TempDir second;
	QVERIFY(saveScene(loaded, second.path.string()).success());
	QCOMPARE(readDirectoryBytes(second.path), readDirectoryBytes(temp.path));
}

void TestSceneWriter::shortTurnFieldsParse() {
	const json value = {{"id", "turn"}, {"type", "short_turn"}, {"service", "service-1"}, {"occurrence", 1},
		{"time_seconds", 150}, {"station", "station-2"}, {"return_service", "service-2"}, {"return_occurrence", 1}};
	std::vector<SceneDiagnostic> diagnostics;
	const SceneFieldReader reader("scenarios.json", kSceneFileFieldCodes, diagnostics);
	QVERIFY(decodeMeasure(reader, value, "measure").has_value());
	QVERIFY(diagnostics.empty());
	for (const char* const field : {"occurrence", "station", "return_service", "return_occurrence"}) {
		json missing = value;
		missing.erase(field);
		diagnostics.clear();
		decodeMeasure(reader, missing, "measure");
		QVERIFY2(hasErrors(diagnostics), field);
	}
	for (const json& malformed : {json(1.5), json("120"), json(2147483648LL)}) {
		json invalid = value;
		invalid["turnaround_seconds"] = malformed;
		diagnostics.clear();
		decodeMeasure(reader, invalid, "measure");
		QVERIFY(hasErrors(diagnostics));
	}
}

// A breakdown that ends the run of a train at a station is written as schema 2 too, so that releases that read only schema 1
// refuse the case instead of dropping the key. It reads back, and without it the case is schema 1 again.
void TestSceneWriter::writesBreakdownEndAtStationWithSchemaTwo() {
	TempDir temp;
	SceneModel source = authoredScene();
	source.scenarios[1].incidents[0].terminateAtDestination = false;
	source.scenarios[1].incidents[0].endAtStation = "station-2";
	SceneIncident next{"breakdown-3", IncidentType::TrainBreakdown, "service-1", 100.0, 0.0};
	next.endAtStation = kEndAtNextStation;
	source.scenarios[1].incidents.push_back(next);
	QVERIFY2(saveScene(source, temp.path.string()).success(), "a case with an end at a station saves");
	QVERIFY(readJsonFile(temp.path / "scene.json")["schema_version"] == 2);
	const json incidents = readJsonFile(temp.path / "scenarios.json")["scenarios"][1]["incidents"];
	QVERIFY(incidents[0]["end_at_station"] == "station-2");
	QVERIFY2(incidents[1] == json({{"id", "breakdown-3"}, {"type", "train_breakdown"}, {"target", "service-1"}, {"start_seconds", 100.0}, {"end_at_station", "next"}}),
		incidents[1].dump().c_str());

	SceneModel loaded;
	QVERIFY(loadHasNoErrors(temp.path, loaded));
	QCOMPARE(loaded.schemaVersion, 2);
	QCOMPARE(loaded.scenarios[1].incidents[0].endAtStation, std::string("station-2"));
	QCOMPARE(loaded.scenarios[1].incidents[1].endAtStation, std::string("next"));

	for (SceneIncident& incident : loaded.scenarios[1].incidents)
		incident.endAtStation.clear();
	TempDir second;
	QVERIFY2(saveScene(loaded, second.path.string()).success(), "the case saves without an end at a station");
	QVERIFY(readJsonFile(second.path / "scene.json")["schema_version"] == 1);
	QVERIFY(!readJsonFile(second.path / "scenarios.json")["scenarios"][1]["incidents"][0].contains("end_at_station"));
}

// A case with rolling stock connections is written as schema 3, which releases that read only schema 1 or 2 refuse, and reads back.
// Without connections the key is gone and the case is schema 2 with measures and schema 1 without, as before. The default turnaround
// is written only when it differs from 420 s and does not raise the schema.
void TestSceneWriter::writesRollingStockConnectionsWithSchemaThree() {
	TempDir temp;
	SceneModel source = authoredScene();
	SceneService back = source.services[0];
	back.id = "service-2";
	std::reverse(back.stops.begin(), back.stops.end());
	source.services.push_back(back);
	source.settings.defaultTurnaroundSeconds = 480;
	SceneRollingStockConnection turn{"turn-1", "service-1", "service-2", "station-2"};
	turn.hasMinTurnaround = true;
	turn.minTurnaroundSeconds = 300;
	turn.occurrences = {1, 3};
	turn.occurrenceOffset = 1;
	source.rollingStockConnections = {turn, {"turn-2", "service-2", "service-1", "station-1"}};
	QVERIFY2(saveScene(source, temp.path.string()).success(), "a case with connections saves");
	const json scene = readJsonFile(temp.path / "scene.json");
	QVERIFY(scene["schema_version"] == 3);
	QVERIFY(scene["simulation_settings"]["default_turnaround_seconds"] == 480);
	const json connections = readJsonFile(temp.path / "services.json")["rolling_stock_connections"];
	QCOMPARE(connections.size(), std::size_t(2));
	QVERIFY2(connections[0] == json({{"id", "turn-1"}, {"from_service", "service-1"}, {"to_service", "service-2"}, {"station", "station-2"}, {"min_turnaround_seconds", 300}, {"occurrences", {1, 3}}, {"occurrence_offset", 1}}),
		connections[0].dump().c_str());
	QVERIFY2(connections[1] == json({{"id", "turn-2"}, {"from_service", "service-2"}, {"to_service", "service-1"}, {"station", "station-1"}}),
		connections[1].dump().c_str());

	SceneModel loaded;
	QVERIFY(loadHasNoErrors(temp.path, loaded));
	QCOMPARE(loaded.schemaVersion, 3);
	QCOMPARE(loaded.settings.defaultTurnaroundSeconds, 480);
	QCOMPARE(loaded.rollingStockConnections.size(), std::size_t(2));
	const SceneRollingStockConnection& read = loaded.rollingStockConnections[0];
	QCOMPARE(read.id, std::string("turn-1"));
	QCOMPARE(read.fromServiceId, std::string("service-1"));
	QCOMPARE(read.toServiceId, std::string("service-2"));
	QCOMPARE(read.stationId, std::string("station-2"));
	QVERIFY(read.hasMinTurnaround);
	QCOMPARE(read.minTurnaroundSeconds, 300);
	QCOMPARE(read.occurrences, std::vector<int>({1, 3}));
	QCOMPARE(read.occurrenceOffset, 1);
	QVERIFY(!loaded.rollingStockConnections[1].hasMinTurnaround);
	QVERIFY(loaded.rollingStockConnections[1].occurrences.empty());

	loaded.rollingStockConnections.clear();
	TempDir second;
	QVERIFY2(saveScene(loaded, second.path.string()).success(), "the case saves without connections");
	QVERIFY(readJsonFile(second.path / "scene.json")["schema_version"] == 1);
	QVERIFY(!readJsonFile(second.path / "services.json").contains("rolling_stock_connections"));
	loaded.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-1", false, 1, 120.0, ""});
	TempDir third;
	QVERIFY2(saveScene(loaded, third.path.string()).success(), "the case saves with a measure");
	QVERIFY(readJsonFile(third.path / "scene.json")["schema_version"] == 2);
	loaded.settings.defaultTurnaroundSeconds = kDefaultTurnaroundSeconds;
	TempDir fourth;
	QVERIFY2(saveScene(loaded, fourth.path.string()).success(), "the case saves with the default turnaround");
	QVERIFY(!readJsonFile(fourth.path / "scene.json")["simulation_settings"].contains("default_turnaround_seconds"));
}

void TestSceneWriter::writesTransferConnectionsWithSchemaFour() {
	TempDir temp;
	SceneModel source = authoredScene();
	SceneService back = source.services[0];
	back.id = "service-2";
	std::reverse(back.stops.begin(), back.stops.end());
	source.services.push_back(back);
	SceneTransferConnection wait{"wait-1", "service-1", "service-2", "station-2"};
	wait.hasMaxWait = true;
	wait.maxWaitSeconds = 300;
	wait.occurrences = {1, 3};
	wait.occurrenceOffset = 1;
	source.transferConnections = {wait, {"wait-2", "service-2", "service-1", "station-1"}};
	QVERIFY2(saveScene(source, temp.path.string()).success(), "a case with transfer connections saves");
	QVERIFY(readJsonFile(temp.path / "scene.json")["schema_version"] == kTimetableVariantsSceneSchemaVersion);
	const json connections = readJsonFile(temp.path / "services.json")["transfer_connections"];
	QCOMPARE(connections.size(), std::size_t(2));
	QVERIFY2(connections[0] == json({{"id", "wait-1"}, {"from_service", "service-1"}, {"to_service", "service-2"}, {"station", "station-2"}, {"max_wait_seconds", 300}, {"occurrences", {1, 3}}, {"occurrence_offset", 1}}),
		connections[0].dump().c_str());
	QVERIFY2(connections[1] == json({{"id", "wait-2"}, {"from_service", "service-2"}, {"to_service", "service-1"}, {"station", "station-1"}}),
		connections[1].dump().c_str());

	SceneModel loaded;
	QVERIFY(loadHasNoErrors(temp.path, loaded));
	QCOMPARE(loaded.schemaVersion, kTimetableVariantsSceneSchemaVersion);
	QCOMPARE(loaded.transferConnections.size(), std::size_t(2));
	const SceneTransferConnection& read = loaded.transferConnections[0];
	QCOMPARE(read.id, std::string("wait-1"));
	QCOMPARE(read.fromServiceId, std::string("service-1"));
	QCOMPARE(read.toServiceId, std::string("service-2"));
	QCOMPARE(read.stationId, std::string("station-2"));
	QVERIFY(read.hasMaxWait);
	QCOMPARE(read.maxWaitSeconds, 300);
	QCOMPARE(read.occurrences, std::vector<int>({1, 3}));
	QCOMPARE(read.occurrenceOffset, 1);
	QVERIFY(!loaded.transferConnections[1].hasMaxWait);
	QVERIFY(loaded.transferConnections[1].occurrences.empty());
	QCOMPARE(loaded.transferConnections[1].occurrenceOffset, 0);
	TempDir second;
	QVERIFY2(saveScene(loaded, second.path.string()).success(), "the loaded case saves");
	QVERIFY2(sameDirectoryBytes(temp.path, second.path, "transfer connections"), "the second save equals the first byte for byte");

	loaded.transferConnections.clear();
	TempDir third;
	QVERIFY2(saveScene(loaded, third.path.string()).success(), "the case saves without transfer connections");
	QVERIFY(readJsonFile(third.path / "scene.json")["schema_version"] == kOldestCurrentSceneSchemaVersion);
	QVERIFY(!readJsonFile(third.path / "services.json").contains("transfer_connections"));
}

void TestSceneWriter::writesSplitJoinFields() {
	SceneModel source = authoredScene();
	const int originalVersion = sceneSchemaVersionToWrite(source);
	source.settings.defaultSplitSeconds = 240;
	source.settings.defaultJoinSeconds = 360;
	QCOMPARE(sceneSchemaVersionToWrite(source), originalVersion);
	TempDir settingsOnly;
	QVERIFY(saveScene(source, settingsOnly.path.string()).success());
	QCOMPARE(readJsonFile(settingsOnly.path / "scene.json")["schema_version"].get<int>(), originalVersion);
	QVERIFY(readJsonFile(settingsOnly.path / "scene.json")["simulation_settings"]["default_join_seconds"] == 360);
	source.rollingStockConnections = {{"part", "service-1", "service-2", "station-2"}};
	source.rollingStockConnections[0].hasPart = true;
	source.rollingStockConnections[0].part = 2;
	TempDir first;
	QVERIFY(saveScene(source, first.path.string()).success());
	const json metadata = readJsonFile(first.path / "scene.json");
	QVERIFY(metadata["simulation_settings"]["default_split_seconds"] == 240);
	QVERIFY(metadata["simulation_settings"]["default_join_seconds"] == 360);
	QVERIFY(readJsonFile(first.path / "services.json")["rolling_stock_connections"][0]["part"] == 2);
	SceneModel loaded;
	QVERIFY(loadHasNoErrors(first.path, loaded));
	QCOMPARE(loaded.settings.defaultSplitSeconds, 240);
	QCOMPARE(loaded.settings.defaultJoinSeconds, 360);
	QVERIFY(loaded.rollingStockConnections[0].hasPart);
	QCOMPARE(loaded.rollingStockConnections[0].part, 2);
	TempDir second;
	QVERIFY(saveScene(loaded, second.path.string()).success());
	QVERIFY(sameDirectoryBytes(first.path, second.path, "split and join round trip"));
	loaded.settings.defaultSplitSeconds = kDefaultSplitSeconds;
	loaded.settings.defaultJoinSeconds = kDefaultJoinSeconds;
	loaded.rollingStockConnections.clear();
	QCOMPARE(sceneSchemaVersionToWrite(loaded), originalVersion);
	TempDir defaults;
	QVERIFY(saveScene(loaded, defaults.path.string()).success());
	const json settings = readJsonFile(defaults.path / "scene.json")["simulation_settings"];
	QVERIFY(!settings.contains("default_split_seconds"));
	QVERIFY(!settings.contains("default_join_seconds"));
}

// A scenario saved on its own holds only scenario data, reads back, and is replaced by the next save.
// The minimum dwell of a station is written with its reason and exceptions as schema 3, so that releases that read only schema 1
// or 2 refuse the case instead of dropping it; a minimum of 0 does not raise it. It reads back and saves to the same bytes; without it the keys are left out and
// the case is schema 1 again.
void TestSceneWriter::writesStationMinimumDwellWithSchemaThree() {
	TempDir temp;
	SceneModel source = authoredScene();
	SceneStation& station = source.stations[1];
	station.hasMinimumDwell = true;
	station.minimumDwellSeconds = 300;
	station.minimumDwellReason = "crew change";
	station.minimumDwellExceptServices = {"service-1"};
	const fs::path first = temp.path / "first";
	QVERIFY2(saveScene(source, first.string()).success(), "a case with a station minimum dwell saves");
	QVERIFY(readJsonFile(first / "scene.json")["schema_version"] == kMinimumDwellSceneSchemaVersion);
	const json stations = readJsonFile(first / "stations.json")["stations"];
	QVERIFY(stations[1]["minimum_dwell_seconds"] == 300);
	QVERIFY(stations[1]["minimum_dwell_reason"] == "crew change");
	QVERIFY(stations[1]["minimum_dwell_except_services"] == json::array({"service-1"}));
	QVERIFY2(!stations[0].contains("minimum_dwell_seconds") && !stations[0].contains("minimum_dwell_reason")
			&& !stations[0].contains("minimum_dwell_except_services"),
		"a station without a minimum dwell is written without its keys");

	SceneModel loaded;
	QVERIFY(loadHasNoErrors(first, loaded));
	QCOMPARE(loaded.schemaVersion, kMinimumDwellSceneSchemaVersion);
	const SceneStation& read = loaded.stations[1];
	QVERIFY(read.hasMinimumDwell);
	QCOMPARE(read.minimumDwellSeconds, 300);
	QCOMPARE(read.minimumDwellReason, std::string("crew change"));
	QCOMPARE(read.minimumDwellExceptServices, std::vector<std::string>({"service-1"}));
	QVERIFY(!loaded.stations[0].hasMinimumDwell);
	const fs::path second = temp.path / "second";
	QVERIFY2(saveScene(loaded, second.string()).success(), "the loaded case saves again");
	QVERIFY2(sameDirectoryBytes(first, second, "station minimum dwell"), "the second save equals the first byte for byte");

	loaded.stations[1].minimumDwellSeconds = 0;
	const fs::path zero = temp.path / "zero";
	QVERIFY2(saveScene(loaded, zero.string()).success(), "the case saves with a minimum dwell of 0");
	QVERIFY2(readJsonFile(zero / "scene.json")["schema_version"] == kOldestCurrentSceneSchemaVersion,
		"a minimum dwell of 0 changes no run, so it does not raise the schema");
	loaded.stations[1].hasMinimumDwell = false;
	loaded.stations[1].minimumDwellReason.clear();
	loaded.stations[1].minimumDwellExceptServices.clear();
	const fs::path without = temp.path / "without";
	QVERIFY2(saveScene(loaded, without.string()).success(), "the case saves without the minimum dwell");
	QVERIFY(readJsonFile(without / "scene.json")["schema_version"] == kOldestCurrentSceneSchemaVersion);
	const fs::path authored = temp.path / "authored";
	QVERIFY2(saveScene(authoredScene(), authored.string()).success(), "the case without a minimum dwell saves");
	QVERIFY2(readBytes(without / "stations.json") == readBytes(authored / "stations.json"),
		"without the minimum dwell the stations are written as before");
}

// The numbers of the kinds of safety margin and their keys, with a value that differs from the default.
static const struct {
	const char* key;
	double SceneSimulationSettings::* field;
	double value;
} kSafetyMarginNumbers[] = {
	{"safety_margin_time_gap_seconds", &SceneSimulationSettings::safetyMarginTimeGapSeconds, 2.5},
	{"safety_margin_delay_seconds", &SceneSimulationSettings::safetyMarginDelaySeconds, 0.75},
	{"safety_margin_communication_delay_seconds", &SceneSimulationSettings::safetyMarginCommunicationDelaySeconds, 2.0},
	{"safety_margin_control_delay_seconds", &SceneSimulationSettings::safetyMarginControlDelaySeconds, 1.5},
	{"safety_margin_odometer_error_m", &SceneSimulationSettings::safetyMarginOdometerErrorM, 4.0},
	{"safety_margin_odometer_error_share", &SceneSimulationSettings::safetyMarginOdometerErrorShare, 0.0625},
	{"safety_margin_gnss_error_m", &SceneSimulationSettings::safetyMarginGnssErrorM, 10.0},
};

// A kind other than fixed changes what a run does, so releases that do not know it must refuse the case instead of dropping the kind
// or its numbers: schema 3 for a time gap and relative braking, schema 5 for the dynamic kind. The numbers alone change nothing with
// the fixed kind and keep the schema. The keys read back and save to the same bytes.
void TestSceneWriter::writesSafetyMarginWithItsSchema() {
	TempDir temp;
	SceneModel source = authoredScene();
	const fs::path plain = temp.path / "plain";
	QVERIFY2(saveScene(source, plain.string()).success(), "the case saves with the default safety margin");
	const json plainSettings = readJsonFile(plain / "scene.json").value("simulation_settings", json::object());
	QVERIFY(!plainSettings.contains("safety_margin_kind"));
	for (const auto& number : kSafetyMarginNumbers)
		QVERIFY2(!plainSettings.contains(number.key), number.key);

	for (const auto& number : kSafetyMarginNumbers)
		source.settings.*number.field = number.value;
	const fs::path numbers = temp.path / "numbers";
	QVERIFY2(saveScene(source, numbers.string()).success(), "the case saves with the numbers of the kinds");
	const json numbersScene = readJsonFile(numbers / "scene.json");
	QVERIFY2(numbersScene["schema_version"] == kOldestCurrentSceneSchemaVersion, "the numbers alone keep the schema");
	for (const auto& number : kSafetyMarginNumbers)
		QVERIFY2(numbersScene["simulation_settings"][number.key] == number.value, number.key);
	QVERIFY2(!numbersScene["simulation_settings"].contains("safety_margin_kind"), "the fixed kind is not written");
	// A case that needs schema 2 for a measure stays at schema 2 with the fixed kind and other numbers.
	SceneModel measured = source;
	measured.scenarios[0].measures.push_back({"measure-1", MeasureType::CancelService, "service-1", false, 1, 120.0, ""});
	const fs::path measuredPath = temp.path / "measured";
	QVERIFY2(saveScene(measured, measuredPath.string()).success(), "the case saves with a measure and the fixed kind");
	QVERIFY(readJsonFile(measuredPath / "scene.json")["schema_version"] == kMeasuresSceneSchemaVersion);

	// A kind other than fixed needs schema 3 even with the default numbers, which are not written.
	SceneModel defaults = authoredScene();
	defaults.settings.safetyMarginKind = "time_gap";
	const fs::path kindOnly = temp.path / "kind-only";
	QVERIFY2(saveScene(defaults, kindOnly.string()).success(), "the case saves with the time gap kind");
	const json kindOnlyScene = readJsonFile(kindOnly / "scene.json");
	QVERIFY(kindOnlyScene["schema_version"] == kMinimumDwellSceneSchemaVersion);
	QVERIFY(kindOnlyScene["simulation_settings"]["safety_margin_kind"] == "time_gap");
	for (const auto& number : kSafetyMarginNumbers)
		QVERIFY2(!kindOnlyScene["simulation_settings"].contains(number.key), number.key);

	for (const char* const kind : {"time_gap", "relative_braking", "dynamic"}) {
		const int schema = std::string(kind) == "dynamic" ? kCurrentSceneSchemaVersion : kMinimumDwellSceneSchemaVersion;
		source.settings.safetyMarginKind = kind;
		const fs::path first = temp.path / (std::string(kind) + "-first");
		QVERIFY2(saveScene(source, first.string()).success(), kind);
		const json written = readJsonFile(first / "scene.json");
		QVERIFY2(written["schema_version"] == schema, kind);
		QVERIFY(written["simulation_settings"]["safety_margin_kind"] == kind);
		SceneModel loaded;
		QVERIFY(loadHasNoErrors(first, loaded));
		QCOMPARE(loaded.schemaVersion, schema);
		QCOMPARE(loaded.settings.safetyMarginKind, std::string(kind));
		for (const auto& number : kSafetyMarginNumbers)
			QCOMPARE_EQ(loaded.settings.*number.field, number.value);
		const fs::path second = temp.path / (std::string(kind) + "-second");
		QVERIFY2(saveScene(loaded, second.string()).success(), kind);
		QVERIFY2(sameDirectoryBytes(first, second, kind), "the second save equals the first byte for byte");
	}
}

void TestSceneWriter::savesStandaloneScenario() {
	TempDir temp;
	const SceneModel source = authoredScene();
	const fs::path standaloneScenarioPath = temp.path / "baseline-scenario.json";
	const SceneSaveResult standaloneSave = saveScenarioJson(source.scenarios[0], standaloneScenarioPath.string());
	// Standalone scenario JSON saves after a write attempt.
	QVERIFY(standaloneSave.success());
	QVERIFY(standaloneSave.writeAttempted);
	json standaloneScenario;
	{
		std::ifstream input(standaloneScenarioPath);
		input >> standaloneScenario;
	}
	// Standalone scenario JSON contains only scenario data.
	QVERIFY(standaloneScenario.is_object());
	QVERIFY(standaloneScenario["id"] == "baseline");
	QCOMPARE(standaloneScenario["entrance_delays"].size(), std::size_t(1));
	QVERIFY(!standaloneScenario.contains("scenarios"));
	QVERIFY(!standaloneScenario.contains("infrastructure"));
	const ScenarioLoadResult standaloneLoad = loadScenarioJson(standaloneScenarioPath.string());
	// Standalone scenario JSON round-trips incidents and entrance delays.
	QVERIFY(standaloneLoad.success());
	QCOMPARE(standaloneLoad.scenario.id, source.scenarios[0].id);
	QCOMPARE(standaloneLoad.scenario.description, source.scenarios[0].description);
	QCOMPARE(standaloneLoad.scenario.incidents.size(), source.scenarios[0].incidents.size());
	QCOMPARE(standaloneLoad.scenario.entranceDelays.size(), std::size_t(1));
	QCOMPARE(standaloneLoad.scenario.entranceDelays[0].serviceId, "service-1");
	QCOMPARE(standaloneLoad.scenario.entranceDelays[0].occurrence, 1);
	QCOMPARE(standaloneLoad.scenario.entranceDelays[0].stationId, "station-1");
	QCOMPARE_EQ(standaloneLoad.scenario.entranceDelays[0].delaySeconds, 30.0);

	const std::string standaloneBytes = readBytes(standaloneScenarioPath);
	// Standalone scenario JSON keeps four-space indentation and a final newline.
	QCOMPARE(standaloneBytes, json::parse(standaloneBytes).dump(4) + "\n");
	SceneScenario replacement;
	replacement.id = "replacement";
	replacement.name = "Minimal";
	QVERIFY2(saveScenarioJson(replacement, standaloneScenarioPath.string()).success(),
		"standalone scenario replaces an existing file");
	// Replaced standalone scenario holds the new content.
	QCOMPARE(loadScenarioJson(standaloneScenarioPath.string()).scenario.id, "replacement");
	QVERIFY(readBytes(standaloneScenarioPath) != standaloneBytes);
	QVERIFY2(!hasSiblingArtifact(standaloneScenarioPath, "tmp"),
		"standalone scenario save leaves no temporary file after success");
}

// A copy of a scenario with new IDs saves and reads back with those IDs.
void TestSceneWriter::savesDuplicatedScenario() {
	TempDir temp;
	SceneScenario duplicateScenario = authoredScene().scenarios[0];
	duplicateScenario.id = "baseline-copy";
	duplicateScenario.incidents[0].id = "incident-copy";
	const fs::path duplicateScenarioPath = temp.path / "baseline-copy.json";
	QVERIFY2(saveScenarioJson(duplicateScenario, duplicateScenarioPath.string()).success(),
		"duplicated scenario saves through the standalone boundary");
	const ScenarioLoadResult duplicateLoad = loadScenarioJson(duplicateScenarioPath.string());
	// Duplicated scenario round-trips with independent IDs.
	QVERIFY(duplicateLoad.success());
	QCOMPARE(duplicateLoad.scenario.id, "baseline-copy");
	QCOMPARE(duplicateLoad.scenario.incidents[0].id, "incident-copy");
}

// A scenario file with a name of the wrong type and an incomplete incident is rejected.
void TestSceneWriter::diagnosesInvalidScenario() {
	TempDir temp;
	const fs::path invalidScenarioPath = temp.path / "invalid-scenario.json";
	{
		std::ofstream output(invalidScenarioPath);
		output << R"({"id":"broken","name":5,"incidents":[{"id":"only-id"}]})";
	}
	const ScenarioLoadResult invalidScenario = loadScenarioJson(invalidScenarioPath.string());
	// Standalone scenario parser diagnoses structural and type errors.
	QVERIFY(!invalidScenario.success());
	QVERIFY(hasErrors(invalidScenario.diagnostics));
	QVERIFY(!invalidScenario.diagnostics.empty());
}

void TestSceneWriter::rejectsNonIntOccurrence_data() {
	// The occurrence as JSON text.
	QTest::addColumn<QString>("occurrence");
	QTest::newRow("wraps to 2") << QString("4294967298");
	QTest::newRow("one above the int range") << QString("2147483648");
	QTest::newRow("one below the int range") << QString("-2147483649");
	QTest::newRow("fraction") << QString("1.5");
}

// An entrance delay occurrence that is not an int is rejected at its key.
void TestSceneWriter::rejectsNonIntOccurrence() {
	QFETCH(QString, occurrence);
	TempDir temp;
	const fs::path invalidScenarioPath = temp.path / "invalid-scenario.json";
	{
		std::ofstream output(invalidScenarioPath, std::ios::trunc);
		output << R"({"id":"wide","name":"wide","incidents":[],"entrance_delays":[{"service":"s","station":"t","delay_seconds":1,"occurrence":)"
			   << occurrence.toStdString() << "}]}";
	}
	const ScenarioLoadResult wideScenario = loadScenarioJson(invalidScenarioPath.string());
	// Standalone scenario rejects an occurrence that is not an int.
	QVERIFY(!wideScenario.success());
	QVERIFY(!wideScenario.diagnostics.empty());
	QCOMPARE(wideScenario.diagnostics.front().path, "entrance_delays[0].occurrence");
}

// An entrance delay occurrence at the int limit is read.
void TestSceneWriter::readsOccurrenceAtIntLimit() {
	TempDir temp;
	const fs::path invalidScenarioPath = temp.path / "invalid-scenario.json";
	{
		std::ofstream output(invalidScenarioPath, std::ios::trunc);
		output << R"({"id":"edge","name":"edge","incidents":[],"entrance_delays":[{"service":"s","station":"t","delay_seconds":1,"occurrence":2147483647}]})";
	}
	const ScenarioLoadResult edgeScenario = loadScenarioJson(invalidScenarioPath.string());
	// Standalone scenario reads an occurrence at the int limit.
	QVERIFY(edgeScenario.success());
	QCOMPARE(edgeScenario.scenario.entranceDelays.size(), std::size_t(1));
	QCOMPARE(edgeScenario.scenario.entranceDelays[0].occurrence, 2147483647);
}

// A scenario with only an ID and a name is written as these exact bytes.
void TestSceneWriter::writesMinimalScenarioBytes() {
	TempDir temp;
	SceneScenario minimal;
	minimal.id = "min";
	minimal.name = "Minimal";
	const fs::path minimalPath = temp.path / "minimal-scenario.json";
	QVERIFY2(saveScenarioJson(minimal, minimalPath.string()).success(), "minimal standalone scenario saves");
	// Standalone scenario bytes match the expected file.
	QCOMPARE(readBytes(minimalPath), "{\n"
									 "    \"entrance_delays\": [],\n"
									 "    \"id\": \"min\",\n"
									 "    \"incidents\": [],\n"
									 "    \"name\": \"Minimal\"\n"
									 "}\n");
}

// A scenario save into a folder or into a missing folder fails and changes nothing.
void TestSceneWriter::reportsBlockedScenarioDestination() {
	TempDir failing;
	const fs::path blockedPath = failing.path / "blocked.json";
	fs::create_directory(blockedPath);
	{
		std::ofstream output(blockedPath / "keep.txt");
		output << "keep";
	}
	SceneScenario scenario;
	scenario.id = "blocked";
	scenario.name = "Blocked";
	const SceneSaveResult blocked = saveScenarioJson(scenario, blockedPath.string());
	// Standalone scenario save reports a destination that cannot be replaced.
	QVERIFY(!blocked.success());
	QVERIFY(!blocked.wroteAll);
	QVERIFY(hasErrors(blocked.diagnostics));
	// Failed replace leaves the destination and no temporary file.
	QVERIFY(fs::is_directory(blockedPath));
	QCOMPARE(readBytes(blockedPath / "keep.txt"), "keep");
	QVERIFY(!hasSiblingArtifact(blockedPath, "tmp"));

	const SceneSaveResult missing = saveScenarioJson(scenario, (failing.path / "missing" / "scenario.json").string());
	// Standalone scenario save reports a missing directory.
	QVERIFY(!missing.success());
	QVERIFY(hasErrors(missing.diagnostics));
	QVERIFY(!fs::exists(failing.path / "missing"));
}

// A scenario save that cannot write its file keeps the old file and leaves no temporary file. The permissions are
// restored before the checks, so that a failing check leaves a folder that can be removed.
void TestSceneWriter::keepsScenarioOnFailedWrite() {
#ifdef _WIN32
	QSKIP("file size limits and permission bits are POSIX");
#else
	TempDir failing;
	const fs::path scenarioPath = failing.path / "scenario.json";
	const std::string original = "original scenario\n";
	{
		std::ofstream output(scenarioPath, std::ios::binary);
		output << original;
	}
	SceneScenario scenario = authoredScene().scenarios[0];
	bool limited = false;
	SceneSaveResult truncated;
	{
		// The write exceeds the limit part way and fails.
		const FileSizeLimit limit(16);
		limited = limit.active;
		truncated = saveScenarioJson(scenario, scenarioPath.string());
	}
	QVERIFY2(limited, "file size limit can be applied");
	// Standalone scenario save reports a write that cannot complete.
	QVERIFY(!truncated.success());
	QVERIFY(hasErrors(truncated.diagnostics));
	// Failed write leaves the original scenario and no temporary file.
	QCOMPARE(readBytes(scenarioPath), original);
	QVERIFY(hasOnlyFile(failing.path, "scenario.json"));

	// A read-only directory refuses the temporary file. This does not apply to root.
	fs::permissions(failing.path, fs::perms::owner_read | fs::perms::owner_exec, fs::perm_options::replace);
	const bool readOnlyDirectory = access(failing.path.c_str(), W_OK) != 0;
	SceneSaveResult readOnly;
	if (readOnlyDirectory)
		readOnly = saveScenarioJson(scenario, scenarioPath.string());
	fs::permissions(failing.path, fs::perms::owner_all, fs::perm_options::replace);
	if (readOnlyDirectory) {
		// Standalone scenario save reports a read-only directory.
		QVERIFY(!readOnly.success());
		QVERIFY(hasErrors(readOnly.diagnostics));
		// Read-only directory leaves the original scenario.
		QCOMPARE(readBytes(scenarioPath), original);
	}
	QVERIFY2(hasOnlyFile(failing.path, "scenario.json"), "read-only directory leaves no temporary file");

	// A read-only file is not replaced. This does not apply to root.
	fs::permissions(scenarioPath, fs::perms::owner_read, fs::perm_options::replace);
	const bool readOnlyFile = access(scenarioPath.c_str(), W_OK) != 0;
	SceneSaveResult readOnlyFileSave;
	if (readOnlyFile)
		readOnlyFileSave = saveScenarioJson(scenario, scenarioPath.string());
	fs::permissions(scenarioPath, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
	if (readOnlyFile) {
		// Standalone scenario save reports a read-only file.
		QVERIFY(!readOnlyFileSave.success());
		QVERIFY(hasErrors(readOnlyFileSave.diagnostics));
		// Read-only file keeps its content and no temporary file remains.
		QCOMPARE(readBytes(scenarioPath), original);
		QVERIFY(hasOnlyFile(failing.path, "scenario.json"));
	}
#endif
}

// The passengers are written as the passenger encoder writes them.
void TestSceneWriter::writesPassengers() {
	TempDir temp;
	const SceneModel source = authoredScene();
	QVERIFY2(saveScene(source, temp.path.string()).success(), "complete canonical scene saves");
	json passengers;
	{
		std::ifstream input(temp.path / "passengers.json");
		input >> passengers;
	}
	QVERIFY2(passengers["passengers"][0]["journeys"][0].contains("planned_departure"),
		"writer emits passenger departure window");
	// Writer emits ordered passenger legs.
	QCOMPARE(passengers["passengers"][0]["journeys"][0]["legs"].size(), std::size_t(1));
	QVERIFY2(passengers == encodePassengers(source.passengers), "saved passengers.json is the encoded passengers");
}

// The passenger encoder leaves out what is empty, except the windows and the leg list.
void TestSceneWriter::encodesEmptyPassengerParts() {
	ScenePassenger passenger;
	passenger.id = "p";
	passenger.journeys.resize(1);
	const json encoded = encodePassengers({passenger});
	const json& journey = encoded["passengers"][0]["journeys"][0];
	// Encoder leaves out an empty activity and keeps the windows and an empty leg list.
	QVERIFY(!journey.contains("activity"));
	QVERIFY(journey["legs"].empty());
	QCOMPARE(journey["planned_arrival"].size(), std::size_t(2));
	QVERIFY2(encodePassengers({}) == json({{"passengers", json::array()}}),
		"encoder writes an empty passenger list as an empty array");
}

// A passenger name survives a save and a reload. A scene without names writes no name key, so its passengers.json has the bytes
// that it had before names came.
void TestSceneWriter::writesPassengerNameOnlyWhenSet() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path without = temp.path / "without";
	QVERIFY2(saveScene(scene, without.string()).success(), "scene without names saves");
	const std::string unnamed = readBytes(without / "passengers.json");
	QVERIFY(unnamed.find("\"name\"") == std::string::npos);

	scene.passengers[0].name = "Marie Le Goff";
	const fs::path with = temp.path / "with";
	QVERIFY2(saveScene(scene, with.string()).success(), "scene with a name saves");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(with, reloaded));
	QCOMPARE(reloaded.passengers[0].name, std::optional<std::string>("Marie Le Goff"));

	reloaded.passengers[0].name.reset();
	const fs::path again = temp.path / "again";
	QVERIFY2(saveScene(reloaded, again.string()).success(), "scene with the name removed saves");
	QCOMPARE(readBytes(again / "passengers.json"), unnamed);
}

// A station area is written only when it is set, so a scene without one keeps its bytes, and both of its keys are needed.
void TestSceneWriter::writesStationAreaOnlyWhenSet() {
	TempDir temp;
	SceneModel scene = completeScene();
	const fs::path without = temp.path / "without";
	QVERIFY2(saveScene(scene, without.string()).success(), "scene without areas saves");
	const std::string plain = readBytes(without / "stations.json");
	QVERIFY(plain.find("area_") == std::string::npos);

	scene.stations[1].hasArea = true;
	scene.stations[1].areaStartKm = 0.75;
	scene.stations[1].areaEndKm = 1.25;
	const fs::path with = temp.path / "with";
	QVERIFY2(saveScene(scene, with.string()).success(), "scene with an area saves");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(with, reloaded));
	QVERIFY(!reloaded.stations[0].hasArea);
	QVERIFY(reloaded.stations[1].hasArea);
	QCOMPARE_EQ(reloaded.stations[1].areaStartKm, 0.75);
	QCOMPARE_EQ(reloaded.stations[1].areaEndKm, 1.25);

	reloaded.stations[1].hasArea = false;
	const fs::path again = temp.path / "again";
	QVERIFY2(saveScene(reloaded, again.string()).success(), "scene with the area removed saves");
	QCOMPARE(readBytes(again / "stations.json"), plain);

	json stations = readJsonFile(with / "stations.json");
	stations["stations"][1].erase("area_start_km");
	std::ofstream(with / "stations.json", std::ios::trunc) << stations.dump(4) << "\n";
	const SceneLoadResult half = loadScene(with.string());
	QVERIFY2(std::any_of(half.diagnostics.begin(), half.diagnostics.end(),
				 [](const SceneDiagnostic& diagnostic) {
					 return diagnostic.severity == SceneSeverity::Error && diagnostic.code == "scene.station.area.incomplete"
						 && diagnostic.file == "stations.json" && diagnostic.path == "stations[1].area_start_km";
				 }),
		"an area with one end is an error that names the missing key");
}

// A saved scene loads with every field it was saved with, and its snapshot is the bytes of the save.
void TestSceneWriter::reloadsCompleteScene() {
	TempDir temp;
	const SceneSaveResult saved = saveScene(authoredScene(), temp.path.string());
	QVERIFY2(saved.success(), "complete canonical scene saves");
	const std::string savedSnapshot = saved.inputSnapshot;
	SceneModel reloaded;
	QVERIFY2(loadHasNoErrors(temp.path, reloaded), "canonical scene reloads without structural errors");
	const SceneLoadResult loadedSnapshot = loadScene(temp.path.string());
	// Load retains the exact framed snapshot emitted by save.
	QVERIFY(!loadedSnapshot.inputSnapshot.empty());
	QVERIFY(loadedSnapshot.inputSnapshot == savedSnapshot);
	{
		std::ofstream output(temp.path / "services.json", std::ios::binary | std::ios::app);
		output << ' ';
	}
	const SceneInputSnapshot changedOnDisk = readSceneDirectorySnapshot(temp.path.string());
	// External canonical-file changes do not mutate retained snapshots.
	QVERIFY(changedOnDisk.reason.empty());
	QVERIFY(changedOnDisk.bytes != savedSnapshot);
	QVERIFY(saved.inputSnapshot == savedSnapshot);
	QVERIFY(loadedSnapshot.inputSnapshot == savedSnapshot);
	// Topology round-trips.
	QCOMPARE(reloaded.tracks.size(), std::size_t(1));
	QCOMPARE(reloaded.nodes.size(), std::size_t(2));
	QCOMPARE(reloaded.blocks.size(), std::size_t(2));
	// Authored display layout round-trips.
	QCOMPARE(reloaded.trackViews.size(), std::size_t(1));
	QCOMPARE(reloaded.trackViews[0].trackId, "track-1");
	QCOMPARE(reloaded.trackViews[0].level, -2);
	QCOMPARE(reloaded.trackViews[0].region, 1);
	QVERIFY(!reloaded.trackViews[0].visible);
	QCOMPARE(reloaded.stationViews.size(), std::size_t(1));
	QCOMPARE(reloaded.stationViews[0].stationId, "station-1");
	QVERIFY((reloaded.stationViews[0].regions == std::vector<std::pair<int, double>>({{1, 0.25}, {2, 0.75}})));
	QVERIFY((reloaded.stationViews[0].corridors == std::vector<std::string>({"main", "branch"})));
	// Route corridor and direction round-trip.
	QCOMPARE(reloaded.routes[0].corridor, "corridor-1");
	QVERIFY(reloaded.routes[0].reversed);
	// Signalling area fields round-trip.
	QCOMPARE(reloaded.signallingAreas.size(), std::size_t(1));
	QCOMPARE(reloaded.signallingAreas[0].id, "area-1");
	QCOMPARE_EQ(reloaded.signallingAreas[0].startKm, 0.25);
	QCOMPARE_EQ(reloaded.signallingAreas[0].endKm, 0.75);
	QCOMPARE(reloaded.signallingAreas[0].level, 4);
	QCOMPARE(reloaded.signallingAreas[0].trackId, "track-1");
	// Protected-section binding round-trips through folder JSON.
	QCOMPARE(sceneSignals(reloaded).size(), std::size_t(1));
	QCOMPARE(sceneSignals(reloaded)[0].protectedSection, "@block-1@");
	// Planned departure round-trips.
	QVERIFY(reloaded.services[0].stops[0].hasPlannedDeparture);
	QCOMPARE_EQ(reloaded.services[0].stops[0].plannedDepartureSeconds, 100.0);
	// Service operating code round-trips.
	QCOMPARE(reloaded.services[0].operatingCode, "R100");
	// Platform geometry presence and effective defaults round-trip.
	QVERIFY(reloaded.stations[0].platforms[0].hasLength);
	QCOMPARE_EQ(reloaded.stations[0].platforms[0].lengthM, 125.0);
	QVERIFY(reloaded.stations[0].platforms[0].hasWidth);
	QCOMPARE_EQ(reloaded.stations[0].platforms[0].widthM, 3.75);
	QVERIFY(!reloaded.stations[1].platforms[0].hasLength);
	QCOMPARE_EQ(reloaded.stations[1].platforms[0].lengthM, 100.0);
	QVERIFY(!reloaded.stations[1].platforms[0].hasWidth);
	QCOMPARE_EQ(reloaded.stations[1].platforms[0].widthM, 2.5);
	// Optional service runtime properties round-trip.
	QCOMPARE_EQ(reloaded.services[0].performancePercent, 87.5);
	QVERIFY(reloaded.services[0].hasMaximumSpeed);
	QCOMPARE_EQ(reloaded.services[0].maximumSpeedKmh, 120.0);
	QVERIFY(reloaded.services[0].hasRepeatCount);
	QCOMPARE(reloaded.services[0].repeatCount, 3);
	QVERIFY(reloaded.services[0].hasOperatingCodeStep);
	QCOMPARE(reloaded.services[0].operatingCodeStep, 2);
	// Enhanced breakdown fields round-trip through canonical scene files.
	QCOMPARE(reloaded.scenarios[1].incidents.size(), std::size_t(1));
	QVERIFY(reloaded.scenarios[1].incidents[0].hasOccurrence);
	QCOMPARE(reloaded.scenarios[1].incidents[0].occurrence, 2);
	QVERIFY(reloaded.scenarios[1].incidents[0].hasReducedSpeed);
	QCOMPARE_EQ(reloaded.scenarios[1].incidents[0].reducedSpeedKmh, 40.0);
	QVERIFY(!reloaded.scenarios[1].incidents[0].hasEndSeconds);
	QVERIFY(reloaded.scenarios[1].incidents[0].terminateAtDestination);
	// Planned arrival round-trips.
	QVERIFY(reloaded.services[0].stops[1].hasPlannedArrival);
	QCOMPARE_EQ(reloaded.services[0].stops[1].plannedArrivalSeconds, 200.0);
	// Scenario selection round-trips.
	QCOMPARE(reloaded.defaultScenarioId, "baseline");
	QCOMPARE(reloaded.scenarios.size(), std::size_t(2));
	// Passenger journey round-trips.
	QCOMPARE(reloaded.passengers.size(), std::size_t(1));
	QCOMPARE(reloaded.passengers[0].journeys.size(), std::size_t(1));
	// Rolling provenance fields are independently optional.
	QCOMPARE(reloaded.trainUnits[0].sourceDataFile, "/TrainData/unit-1.txt");
	QVERIFY(reloaded.trainUnits[0].sourceTractionFile.empty());
	// Saved app version round-trips.
	QCOMPARE(reloaded.savedWithAppVersion, EGTRAIN_APP_VERSION);
}

// A service with default properties is written without them, and the loader takes a missing category or colour and
// rejects one of the wrong type.
void TestSceneWriter::omitsLegacyDefaults() {
	TempDir temp;
	SceneModel legacyDefaults = completeScene();
	legacyDefaults.scenarios[1].incidents[0].hasReducedSpeed = false;
	legacyDefaults.scenarios[1].incidents[0].reducedSpeedKmh = 40.125;
	const fs::path legacyDefaultsPath = temp.path / "legacy-defaults";
	QVERIFY2(saveScene(legacyDefaults, legacyDefaultsPath.string()).success(), "legacy-default service still saves");
	json legacyServices;
	{
		std::ifstream input(legacyDefaultsPath / "services.json");
		input >> legacyServices;
	}
	json normalizedScenarios;
	{
		std::ifstream input(legacyDefaultsPath / "scenarios.json");
		input >> normalizedScenarios;
	}
	// Writer preserves a nonzero reduced speed when its presence flag is stale.
	QVERIFY(normalizedScenarios["scenarios"][1]["incidents"][0]["reduced_speed_kmh"] == 40.125);
	QVERIFY(!normalizedScenarios["scenarios"][1]["incidents"][0].contains("end_seconds"));
	// Default service properties remain omitted for legacy scenes.
	QVERIFY(!legacyServices["services"][0].contains("performance_percent"));
	QVERIFY(!legacyServices["services"][0].contains("category"));
	QVERIFY(!legacyServices["services"][0].contains("visualization_color"));
	QVERIFY(!legacyServices["services"][0].contains("maximum_speed_kmh"));
	QVERIFY(!legacyServices["services"][0].contains("repeat"));
	SceneModel missingCategory;
	// Missing category defaults to empty.
	QVERIFY(loadHasNoErrors(legacyDefaultsPath, missingCategory));
	QVERIFY(missingCategory.services[0].category.empty());
	legacyServices["services"][0]["category"] = 42;
	{
		std::ofstream output(legacyDefaultsPath / "services.json");
		output << legacyServices.dump(2) << "\n";
	}
	QVERIFY2(hasErrors(loadScene(legacyDefaultsPath.string()).diagnostics), "non-string category is rejected");
	SceneModel missingColor;
	legacyServices["services"][0].erase("category");
	{
		std::ofstream output(legacyDefaultsPath / "services.json");
		output << legacyServices.dump(2) << "\n";
	}
	// Missing colour defaults to empty.
	QVERIFY(loadHasNoErrors(legacyDefaultsPath, missingColor));
	QVERIFY(missingColor.services[0].visualizationColor.empty());
	legacyServices["services"][0]["visualization_color"] = 42;
	{
		std::ofstream output(legacyDefaultsPath / "services.json");
		output << legacyServices.dump(2) << "\n";
	}
	QVERIFY2(hasErrors(loadScene(legacyDefaultsPath.string()).diagnostics),
		"non-string visualization colour is rejected");
}

void TestSceneWriter::roundTripsServiceColour_data() {
	QTest::addColumn<QString>("color");
	QTest::newRow("lower case") << QString("#3c8dd2");
	QTest::newRow("upper case") << QString("#3C8DD2");
	QTest::newRow("mixed case") << QString("#3c8DD2");
	QTest::newRow("not a colour") << QString("not-a-colour");
}

// A service colour is written and read back as given, without a check of its form.
void TestSceneWriter::roundTripsServiceColour() {
	QFETCH(QString, color);
	const std::string given = color.toStdString();
	TempDir temp;
	SceneModel colored = completeScene();
	colored.services[0].visualizationColor = given;
	const fs::path coloredPath = temp.path / "colored-service";
	QVERIFY2(saveScene(colored, coloredPath.string()).success(), "service with colour saves");
	json coloredServices;
	{
		std::ifstream input(coloredPath / "services.json");
		input >> coloredServices;
	}
	SceneModel coloredReloaded;
	// Service colour is written and read back exactly as given.
	QCOMPARE(coloredServices["services"][0].value("visualization_color", ""), given);
	QVERIFY(loadHasNoErrors(coloredPath, coloredReloaded));
	QCOMPARE(coloredReloaded.services[0].visualizationColor, given);
}

// A scene.json without the saved app version loads.
void TestSceneWriter::missingAppVersionIsValid() {
	TempDir temp;
	const fs::path missingVersionPath = temp.path / "missing-version";
	QVERIFY2(saveScene(authoredScene(), missingVersionPath.string()).success(),
		"scene with saved app version saves before optional-field check");
	json missingVersionScene;
	{
		std::ifstream input(missingVersionPath / "scene.json");
		input >> missingVersionScene;
	}
	missingVersionScene.erase("saved_with_app_version");
	{
		std::ofstream output(missingVersionPath / "scene.json");
		output << missingVersionScene.dump(2) << "\n";
	}
	SceneModel missingVersion;
	// Missing saved app version remains valid and empty.
	QVERIFY(loadHasNoErrors(missingVersionPath, missingVersion));
	QVERIFY(missingVersion.savedWithAppVersion.empty());
}

// The student-facing loaded-data summary distinguishes source, parsed, optional, and validation states and carries
// only concrete editor targets.
void TestSceneWriter::summarisesLoadedData() {
	TempDir temp;
	QVERIFY2(saveScene(authoredScene(), temp.path.string()).success(), "complete canonical scene saves");
	SceneModel reloaded;
	QVERIFY2(loadHasNoErrors(temp.path, reloaded), "canonical scene reloads without structural errors");
	const std::vector<SceneLoadedData> summary = buildLoadedDataSummary(reloaded, reloaded.sourceFiles, {});
	const auto findCategory = [](const std::vector<SceneLoadedData>& rows,
								  const std::string& category) -> const SceneLoadedData* {
		for (const auto& row : rows) {
			if (row.category == category)
				return &row;
		}
		return nullptr;
	};
	const SceneLoadedData* rolling = findCategory(summary, "rolling_stock");
	const SceneLoadedData* units = rolling ? findCategory(rolling->children, "train_units") : nullptr;
	// Loaded category reports parsed canonical data.
	if (rolling == nullptr)
		QFAIL("there is no rolling_stock row");
	QCOMPARE(rolling->status, SceneLoadedStatus::Parsed);
	// Loaded train-unit row owns its editor target, data, curve, and provenance.
	if (units == nullptr)
		QFAIL("there is no train_units row");
	QVERIFY(!units->children.empty());
	QCOMPARE(units->children.front().targetType, "train_unit");
	QCOMPARE(units->children.front().category, "unit-1");
	QVERIFY(findCategory(units->children.front().children, "train_unit_parameters"));
	QVERIFY(findCategory(units->children.front().children, "tractive_effort_curve"));
	QVERIFY(findCategory(units->children.front().children, "import_provenance"));
	const SceneLoadedData* infrastructure = findCategory(summary, "infrastructure");
	// Infrastructure summary resolves to the existing network view.
	if (infrastructure == nullptr)
		QFAIL("there is no infrastructure row");
	QCOMPARE(infrastructure->targetType, "network");
	{
		SceneModel twins = reloaded;
		SceneScenario first;
		first.id = "twin_a";
		first.name = "Twin";
		SceneScenario second = first;
		second.id = "twin_b";
		SceneScenario other;
		other.id = "solo";
		other.name = "Solo";
		twins.scenarios = {first, second, other};
		twins.defaultScenarioId = "twin_a";
		const std::vector<SceneLoadedData> twinSummary = buildLoadedDataSummary(twins, twins.sourceFiles, {});
		const SceneLoadedData* scenarioRows = findCategory(twinSummary, "scenarios");
		const SceneLoadedData* available = scenarioRows ? findCategory(scenarioRows->children, "available_scenarios") : nullptr;
		std::vector<std::string> labels;
		if (available)
			for (const auto& row : available->children)
				labels.push_back(row.category);
		QVERIFY2((labels == std::vector<std::string>({"Twin (twin_a, default)", "Twin (twin_b)", "Solo"})),
			"two scenarios with one name are told apart by their IDs in the loaded data");
	}

	SceneModel withoutOptional = reloaded;
	withoutOptional.sourceFiles.erase("scenarios.json");
	withoutOptional.sourceFiles.erase("passengers.json");
	withoutOptional.scenarios.clear();
	withoutOptional.passengers.clear();
	const std::vector<SceneLoadedData> optionalSummary = buildLoadedDataSummary(withoutOptional, withoutOptional.sourceFiles, {});
	const SceneLoadedData* scenariosRow = findCategory(optionalSummary, "scenarios");
	const SceneLoadedData* passengersRow = findCategory(optionalSummary, "passengers");
	// Absent optional scene inputs are labelled explicitly.
	if (scenariosRow == nullptr)
		QFAIL("there is no scenarios row");
	QCOMPARE(scenariosRow->status, SceneLoadedStatus::MissingOptional);
	if (passengersRow == nullptr)
		QFAIL("there is no passengers row");
	QCOMPARE(passengersRow->status, SceneLoadedStatus::MissingOptional);
	QVERIFY2(withoutOptional.scenarios.empty(), "loaded-data refresh does not create canonical input");

	SceneDiagnostic rollingWarning;
	rollingWarning.severity = SceneSeverity::Warning;
	rollingWarning.file = "rolling_stock.json";
	const std::vector<SceneLoadedData> warned = buildLoadedDataSummary(reloaded, reloaded.sourceFiles, {rollingWarning});
	rolling = findCategory(warned, "rolling_stock");
	// Validation warning is visible on its loaded-data category.
	if (rolling == nullptr)
		QFAIL("there is no rolling_stock row");
	QCOMPARE(rolling->status, SceneLoadedStatus::Warning);
	QVERIFY(!rolling->children.empty());
	QCOMPARE(rolling->children.back().status, SceneLoadedStatus::Warning);
}

// A scene with demand slices and no passengers shows the slices and the passengers that they hold.
void TestSceneWriter::summarisesPassengerDemand() {
	SceneModel scene;
	scene.schemaVersion = 1;
	scene.sourceFiles = {"scene.json", "passengers.json"};
	scene.passengerDemand = {{"morning", 28800.0, 32400.0, {{"a", "b", 75}, {"b", "a", 37}}}, {"evening", 61200.0, 64800.0, {{"a", "b", 3}}}};
	const std::vector<SceneLoadedData> summary = buildLoadedDataSummary(scene, scene.sourceFiles, {});
	const auto passengers = std::find_if(summary.begin(), summary.end(), [](const SceneLoadedData& row) { return row.category == "passengers"; });
	QVERIFY(passengers != summary.end());
	QCOMPARE(passengers->parsedCount, 0);
	const auto child = [passengers](const std::string& category) -> const SceneLoadedData* {
		for (const SceneLoadedData& item : passengers->children)
			if (item.category == category)
				return &item;
		return nullptr;
	};
	const SceneLoadedData* slices = child("demand_slices");
	const SceneLoadedData* counted = child("demand_passengers");
	QVERIFY(slices != nullptr && counted != nullptr);
	QCOMPARE(slices->parsedCount, 2);
	QCOMPARE(slices->sourceFile, std::string("passengers.json"));
	QCOMPARE(slices->status, SceneLoadedStatus::Parsed);
	QCOMPARE(counted->parsedCount, 115);
}

// The Loaded Data summary of a small scene without passengers.json and with one warning gives each row its status.
void TestSceneWriter::summarisesLoadedDataStatuses() {
	SceneModel scene;
	scene.schemaVersion = 1;
	scene.sourceFiles = {"scene.json", "infrastructure.json", "stations.json", "signalling.json", "rolling_stock.json",
		"services.json", "scenarios.json"};
	scene.tracks.push_back({"track-1"});
	SceneTrainUnit unit;
	unit.id = "unit-1";
	unit.tractionCurve.push_back({0.0, 100.0, 0.0, 0.0, 0.0});
	scene.trainUnits.push_back(unit);
	SceneService service;
	service.id = "service-1";
	scene.services.push_back(service);
	scene.scenarios.push_back(makeBaselineScenario());
	scene.defaultScenarioId = scene.scenarios[0].id;
	SceneDiagnostic warning;
	warning.severity = SceneSeverity::Warning;
	warning.code = "scene.test.warning";
	warning.file = "services.json";

	const std::vector<SceneLoadedData> summary = buildLoadedDataSummary(scene, scene.sourceFiles, {warning});
	// A missing row fails the test, because the default status Parsed would pass the checks that expect it.
	const auto row = [](const std::vector<SceneLoadedData>& rows, const std::string& category) -> const SceneLoadedData& {
		static const SceneLoadedData none;
		for (const auto& item : rows)
			if (item.category == category)
				return item;
		QTest::qFail(("no row " + category).c_str(), __FILE__, __LINE__);
		return none;
	};
	QCOMPARE(summary.size(), std::size_t(8));
	// A present file is Parsed, its source file Loaded, and a validation row without diagnostics Ready.
	const SceneLoadedData& sceneRow = row(summary, "scene");
	QCOMPARE(sceneRow.status, SceneLoadedStatus::Parsed);
	QCOMPARE(row(sceneRow.children, "source_file").status, SceneLoadedStatus::Loaded);
	QCOMPARE(row(sceneRow.children, "parsed_objects").status, SceneLoadedStatus::Parsed);
	QCOMPARE(row(sceneRow.children, "validation").status, SceneLoadedStatus::Ready);
	QCOMPARE(row(sceneRow.children, "validation").parsedCount, 0);
	// A scene without an import report has it as a missing optional part.
	QCOMPARE(row(sceneRow.children, "import_report").status, SceneLoadedStatus::MissingOptional);
	QCOMPARE(row(summary, "infrastructure").status, SceneLoadedStatus::Parsed);
	QCOMPARE(row(row(summary, "infrastructure").children, "tracks").parsedCount, 1);
	// The warning of services.json marks the timetable row and its validation row.
	const SceneLoadedData& timetable = row(summary, "timetable");
	QCOMPARE(timetable.status, SceneLoadedStatus::Warning);
	QCOMPARE(timetable.children.back().category, "validation");
	QCOMPARE(timetable.children.back().status, SceneLoadedStatus::Warning);
	QCOMPARE(timetable.children.back().parsedCount, 1);
	QCOMPARE(row(timetable.children, "services").status, SceneLoadedStatus::Parsed);
	// A unit without physical values has them Invalid; its traction curve can be plotted.
	const SceneLoadedData& unitRow = row(row(row(summary, "rolling_stock").children, "train_units").children, "unit-1");
	QCOMPARE(unitRow.targetType, "train_unit");
	QCOMPARE(row(unitRow.children, "train_unit_parameters").status, SceneLoadedStatus::Invalid);
	const SceneLoadedData& curve = row(unitRow.children, "tractive_effort_curve");
	QCOMPARE(curve.status, SceneLoadedStatus::Parsed);
	QCOMPARE(row(curve.children, "Plot traction curve").status, SceneLoadedStatus::Ready);
	QCOMPARE(row(unitRow.children, "import_provenance").status, SceneLoadedStatus::MissingOptional);
	QCOMPARE(row(summary, "scenarios").status, SceneLoadedStatus::Parsed);
	// The missing optional passengers.json, and its source file and objects.
	const SceneLoadedData& passengers = row(summary, "passengers");
	QCOMPARE(passengers.status, SceneLoadedStatus::MissingOptional);
	QCOMPARE(row(passengers.children, "source_file").status, SceneLoadedStatus::MissingOptional);
	QCOMPARE(row(passengers.children, "parsed_objects").status, SceneLoadedStatus::MissingOptional);
	QCOMPARE(row(passengers.children, "validation").status, SceneLoadedStatus::Ready);

	// A required file that is missing is Invalid, and an error of its file makes its row Invalid too.
	std::set<std::string> withoutSignalling = scene.sourceFiles;
	withoutSignalling.erase("signalling.json");
	SceneDiagnostic error = warning;
	error.severity = SceneSeverity::Error;
	error.file = "stations.json";
	const std::vector<SceneLoadedData> broken = buildLoadedDataSummary(scene, withoutSignalling, {error});
	QCOMPARE(row(broken, "signalling").status, SceneLoadedStatus::Invalid);
	QCOMPARE(row(row(broken, "signalling").children, "source_file").status, SceneLoadedStatus::Invalid);
	QCOMPARE(row(broken, "stations").status, SceneLoadedStatus::Invalid);
	QCOMPARE(row(broken, "stations").children.back().status, SceneLoadedStatus::Invalid);
	QCOMPARE(row(broken, "timetable").status, SceneLoadedStatus::Parsed);
}

// A scene without scenarios is written with the baseline scenario.
void TestSceneWriter::savesBaselineScenarioWithoutScenarios() {
	const SceneScenario baseline = makeBaselineScenario();
	// The baseline scenario has no incidents or entrance delays.
	QCOMPARE(baseline.id, "baseline");
	QCOMPARE(baseline.name, "Baseline");
	QVERIFY(baseline.incidents.empty());
	QVERIFY(baseline.entranceDelays.empty());
	TempDir noScenarioDir;
	SceneModel noScenarios = authoredScene();
	noScenarios.scenarios.clear();
	noScenarios.defaultScenarioId.clear();
	const SceneSaveResult noScenarioSave = saveScene(noScenarios, noScenarioDir.path.string());
	const json noScenarioFile = readJsonFile(noScenarioDir.path / "scenarios.json");
	// A scene without scenarios is saved with the baseline scenario.
	QVERIFY(noScenarioSave.success());
	QVERIFY(noScenarioFile["default_scenario_id"] == "baseline");
	QCOMPARE(noScenarioFile["scenarios"].size(), std::size_t(1));
	QVERIFY(noScenarioFile["scenarios"][0]["id"] == "baseline");
	QVERIFY(noScenarioFile["scenarios"][0]["name"] == "Baseline");
	// A new scene and an editor request default to the baseline scenario.
	QCOMPARE(makeNewSceneModel().defaultScenarioId, baseline.id);
	QCOMPARE(defaultScenario(noScenarios)->id, baseline.id);
}

// Historical aliases and flat incidents remain readable during migration, and the next save removes the flat file.
void TestSceneWriter::readsHistoricalAliases() {
	TempDir temp;
	const SceneModel source = authoredScene();
	QVERIFY2(saveScene(source, temp.path.string()).success(), "complete canonical scene saves");
	json services;
	{
		std::ifstream input(temp.path / "services.json");
		input >> services;
	}
	fs::remove(temp.path / "scenarios.json");
	{
		std::ofstream output(temp.path / "incidents.json");
		output << R"({"incidents":[{"id":"legacy-incident","type":"signal_failure","target":"signal-1","start_seconds":10,"end_seconds":20}]})";
	}
	services["services"][0]["stops"][0]["departure_seconds"] = services["services"][0]["stops"][0]["planned_departure_seconds"];
	services["services"][0]["stops"][0].erase("planned_departure_seconds");
	services["services"][0]["stops"][1]["arrival_seconds"] = services["services"][0]["stops"][1]["planned_arrival_seconds"];
	services["services"][0]["stops"][1].erase("planned_arrival_seconds");
	{
		std::ofstream output(temp.path / "services.json");
		output << services.dump(2) << "\n";
	}
	SceneModel historical;
	QVERIFY2(loadHasNoErrors(temp.path, historical), "historical aliases and flat incidents load");
	// Flat incidents become the implicit baseline.
	QCOMPARE(historical.defaultScenarioId, "baseline");
	QCOMPARE(historical.scenarios.size(), std::size_t(1));
	// Flat incident and timetable aliases migrate into canonical fields.
	QCOMPARE(historical.scenarios[0].incidents.size(), std::size_t(1));
	QVERIFY(historical.services[0].stops[0].hasPlannedDeparture);

	// A later successful save removes the stale compatibility file.
	SceneSaveResult resaved = saveScene(source, temp.path.string());
	// Successful canonical save removes stale incidents after scenarios write.
	QVERIFY(resaved.success());
	QVERIFY(!fs::exists(temp.path / "incidents.json"));
}

// A stop inserted into a committed service keeps its place and every planned time through save and reload.
void TestSceneWriter::insertsStopIntoCommittedService() {
	TempDir temp;
	SceneModel committed;
	QVERIFY2(loadHasNoErrors(fs::path(EGTRAIN_SCENES_DIR) / "Paimpol", committed), "committed Paimpol scene loads");
	SceneService* service = nullptr;
	for (SceneService& candidate : committed.services)
		if (candidate.id == "Guin-Paim-EXPRESS-1")
			service = &candidate;
	// Committed service has three stops.
	if (service == nullptr)
		QFAIL("there is no service Guin-Paim-EXPRESS-1");
	QCOMPARE(service->stops.size(), std::size_t(3));
	const SceneStopInsertionWindow window = sceneStopInsertionWindow(committed, *service, 1);
	// A route visit is free between the first two stops.
	QVERIFY(window.ok);
	QVERIFY(!window.visits.visits.empty());
	SceneStop inserted;
	inserted.stationId = window.visits.visits.front().stationId;
	inserted.platformId = window.visits.visits.front().platformId;
	inserted.hasPlannedArrival = true;
	inserted.plannedArrivalSeconds = 800.0;
	inserted.hasPlannedDeparture = true;
	inserted.plannedDepartureSeconds = 830.0;
	inserted.dwellSeconds = 30.0;
	const std::vector<SceneStop> original = service->stops;
	const SceneStopInsertionResult insertion = insertSceneStop(committed, *service, 1, inserted);
	QVERIFY2(insertion.inserted, "a stop is inserted between the first two stops");
	const fs::path insertDir = temp.path / "inserted-stop";
	const SceneSaveResult insertSave = saveScene(committed, insertDir.string());
	printErrors(insertSave.diagnostics, "insert save");
	QVERIFY2(insertSave.success(), "a scene with an inserted stop saves");
	SceneModel reloadedInsert;
	QVERIFY2(loadHasNoErrors(insertDir, reloadedInsert), "a scene with an inserted stop reloads");
	const SceneService* reloadedService = nullptr;
	for (const SceneService& candidate : reloadedInsert.services)
		if (candidate.id == "Guin-Paim-EXPRESS-1")
			reloadedService = &candidate;
	const std::vector<SceneStop> expected = {original[0], inserted, original[1], original[2]};
	bool sameStops = reloadedService != nullptr && reloadedService->stops.size() == expected.size();
	for (std::size_t index = 0; sameStops && index < expected.size(); ++index) {
		const SceneStop& left = reloadedService->stops[index];
		const SceneStop& right = expected[index];
		sameStops = left.stationId == right.stationId && left.platformId == right.platformId
			&& left.hasPlannedArrival == right.hasPlannedArrival
			&& left.hasPlannedDeparture == right.hasPlannedDeparture
			&& left.plannedArrivalSeconds == right.plannedArrivalSeconds
			&& left.plannedDepartureSeconds == right.plannedDepartureSeconds
			&& left.dwellSeconds == right.dwellSeconds;
	}
	QVERIFY2(sameStops, "reload keeps the stop order and every planned time");
}

void TestSceneWriter::scenesFolderHoldsScenes() {
	std::error_code error;
	const std::set<fs::path> directories = committedSceneDirectories(error);
	QVERIFY2(!error, "scene codec: the Scenes directory can be read");
	QVERIFY2(!directories.empty(), "scene codec: the Scenes directory holds scene directories");
}

// Every scene directory under the Scenes directory, and the line and minimal fixtures.
void TestSceneWriter::sceneCodec_data() {
	QTest::addColumn<QString>("directory");
	std::error_code error;
	for (const fs::path& directory : committedSceneDirectories(error))
		QTest::newRow(directory.filename().string().c_str()) << QString::fromStdString(directory.u8string());
	const fs::path fixtures = fs::path(EGTRAIN_TEST_SOURCE_DIR) / "fixtures" / "scenes";
	QTest::newRow("fixture line") << QString::fromStdString((fixtures / "line").u8string());
	QTest::newRow("fixture minimal") << QString::fromStdString((fixtures / "minimal").u8string());
}

// Loads the source, saves it, loads the save and saves again. The second save must equal the first one, and the first
// save must keep every entry of the source. A save is compared with a save, because the committed files are not always
// in the writer's form (indent, key order) and the writer always writes scenarios.json. The entry counts and the
// identity keys of scene.json are compared with the source, so that a loader and a writer that both drop a field
// cannot pass.
void TestSceneWriter::sceneCodec() {
	QFETCH(QString, directory);
	const fs::path source = fs::u8path(directory.toStdString());
	const std::string label = QTest::currentDataTag();
	TempDir temp;
	SceneModel model;
	QVERIFY2(loadHasNoErrors(source, model), "the source loads without errors");
	const fs::path first = temp.path / "first";
	const SceneSaveResult firstSave = saveScene(model, first.string());
	printErrors(firstSave.diagnostics, "first save");
	QVERIFY2(firstSave.success(), "the first save succeeds");
	SceneModel reloaded;
	// The first save loads without errors and records the current app version.
	QVERIFY(loadHasNoErrors(first, reloaded));
	QCOMPARE(reloaded.savedWithAppVersion, EGTRAIN_APP_VERSION);
	const fs::path second = temp.path / "second";
	const SceneSaveResult secondSave = saveScene(reloaded, second.string());
	printErrors(secondSave.diagnostics, "second save");
	QVERIFY2(secondSave.success(), "the second save succeeds");
	QVERIFY2(sameDirectoryBytes(first, second, label), "the second save equals the first save byte for byte");
	QVERIFY2(hasCanonicalFileNames(first, label), "the first save holds the canonical files and nothing else");

	std::map<std::string, json> sourceFiles;
	std::map<std::string, json> savedFiles;
	for (const char* name : kCanonicalSceneFiles) {
		sourceFiles[name] = readJsonFile(source / name);
		savedFiles[name] = readJsonFile(first / name);
	}
	// Without scenarios.json the loader creates one baseline scenario and takes its incidents from the flat incidents.json.
	if (!fs::exists(source / "scenarios.json")) {
		json baseline = {{"incidents", json::array()}, {"entrance_delays", json::array()}};
		const json flatIncidents = readJsonFile(source / "incidents.json");
		if (flatIncidents.contains("incidents"))
			baseline["incidents"] = flatIncidents["incidents"];
		sourceFiles["scenarios.json"] = {{"scenarios", json::array({baseline})}};
	}
	const std::vector<EntryCount> counts = {
		{"scene.json", {"import_report"}},
		{"infrastructure.json", {"tracks"}},
		{"infrastructure.json", {"nodes"}},
		{"infrastructure.json", {"arcs"}},
		{"infrastructure.json", {"blocks"}},
		{"infrastructure.json", {"connections"}},
		{"stations.json", {"stations"}},
		{"stations.json", {"stations", "platforms"}},
		{"signalling.json", {"signals"}},
		{"signalling.json", {"routes"}},
		{"signalling.json", {"block_dependencies"}},
		{"signalling.json", {"single_track_restrictions"}},
		{"signalling.json", {"station_boundaries"}},
		{"signalling.json", {"signalling_areas"}},
		{"rolling_stock.json", {"train_units"}},
		{"rolling_stock.json", {"compositions"}},
		{"services.json", {"services"}},
		{"services.json", {"services", "stops"}},
		{"scenarios.json", {"scenarios"}},
		{"scenarios.json", {"scenarios", "incidents"}},
		{"scenarios.json", {"scenarios", "entrance_delays"}},
		{"passengers.json", {"passengers"}},
		{"passengers.json", {"passengers", "journeys"}},
		{"passengers.json", {"passengers", "journeys", "legs"}},
		{"views.json", {"tracks"}},
		{"views.json", {"stations"}},
	};
	for (const EntryCount& count : counts) {
		const std::size_t expected = countEntries(sourceFiles[count.file], count.keys);
		const std::size_t actual = countEntries(savedFiles[count.file], count.keys);
		std::string name = count.file;
		for (const char* key : count.keys)
			name += std::string(" ") + key;
		QVERIFY2(expected == actual, (name + ": the source has " + std::to_string(expected) + " entries and the first save has " + std::to_string(actual)).c_str());
	}
	const json& sourceScene = sourceFiles["scene.json"];
	const json& savedScene = savedFiles["scene.json"];
	for (const char* key : {"name", "description", "base_time", "schema_version", "simulation_settings"}) {
		if (sourceScene.contains(key)) {
			const std::string message = std::string("scene.json ") + key + " has the value of the source";
			QVERIFY2(savedScene.contains(key), message.c_str());
			QVERIFY2(savedScene[key] == sourceScene[key], message.c_str());
		}
	}
}

void TestSceneWriter::populatedSceneKeys_data() {
	// The index of the row in populatedSceneTable().
	QTest::addColumn<int>("row");
	const std::vector<WrittenValue>& table = populatedSceneTable();
	for (std::size_t index = 0; index < table.size(); ++index)
		QTest::newRow((std::string(table[index].file) + " " + table[index].pointer).c_str()) << static_cast<int>(index);
}

// Every key of the files written for the populated model has the value of the model.
void TestSceneWriter::populatedSceneKeys() {
	QFETCH(int, row);
	const WrittenValue& value = populatedSceneTable()[static_cast<std::size_t>(row)];
	const json::json_pointer pointer(value.pointer);
	const json& document = m_written.at(value.file);
	// Scene codec populated scene: every key of the written files has the value of the model.
	QVERIFY2(document.contains(pointer), ("should be " + value.expected.dump() + " but is missing").c_str());
	QVERIFY2(document.at(pointer) == value.expected,
		("should be " + value.expected.dump() + " but is " + document.at(pointer).dump()).c_str());
}

// The table of populatedSceneKeys has a row for every key the writer wrote.
void TestSceneWriter::populatedSceneTableIsComplete() {
	std::set<std::string> leaves;
	for (const auto& file : m_written)
		collectLeaves(file.second, "/" + file.first, leaves);
	for (const WrittenValue& value : populatedSceneTable())
		leaves.erase(withoutIndexes("/" + std::string(value.file) + value.pointer));
	std::string missing;
	for (const std::string& leaf : leaves)
		missing += " " + leaf;
	QVERIFY2(leaves.empty(),
		("scene codec populated scene: the table has a row for every key of the written files; no row for" + missing)
			.c_str());
}

// The save of the populated model loads with its views and saves again to the same bytes.
void TestSceneWriter::populatedSceneRoundTrips() {
	QVERIFY2(!m_written.at("views.json").contains(json::json_pointer("/tracks/0/double_switch")),
		"scene codec populated scene: a track view that is not a double switch is written without double_switch");
	const SceneModel model = populatedScene();
	SceneModel reloaded;
	QVERIFY2(loadHasNoErrors(m_populated, reloaded), "scene codec populated scene: the save loads without errors");
	// Scene codec populated scene: the load keeps every track view and station view.
	QCOMPARE(reloaded.trackViews.size(), model.trackViews.size());
	QCOMPARE(reloaded.stationViews.size(), model.stationViews.size());
	// Scene codec populated scene: the load keeps the double switch of a track view.
	QCOMPARE(reloaded.trackViews.size(), std::size_t(2));
	QVERIFY(!reloaded.trackViews[0].doubleSwitch);
	QVERIFY(reloaded.trackViews[1].doubleSwitch);
	TempDir temp;
	const fs::path second = temp.path / "second";
	const SceneSaveResult secondSave = saveScene(reloaded, second.string());
	printErrors(secondSave.diagnostics, "populated second save");
	QVERIFY2(secondSave.success(), "scene codec populated scene: the second save succeeds");
	QVERIFY2(sameDirectoryBytes(m_populated, second, "populated scene"),
		"scene codec populated scene: the second save equals the first save byte for byte");
}

// A save publishes its staging directory as the scene directory. The entries of a private root show every staging or
// backup sibling that a save leaves.
void TestSceneWriter::publishesSave() {
	TempDir temp;
	const fs::path root = temp.path;
	const fs::path destination = root / "scene";
	const SceneModel scene = completeScene();

	const SceneSaveResult first = saveScene(scene, destination.string());
	printErrors(first.diagnostics, "publication first save");
	QVERIFY2(first.success(), "save into an absent destination succeeds");
	{
		std::ofstream marker(destination / "marker.txt", std::ios::binary);
		marker << "marker\n";
	}
	const SceneSaveResult second = saveScene(scene, destination.string());
	printErrors(second.diagnostics, "publication second save");
	// Save over an existing destination succeeds.
	QVERIFY(second.success());
	QVERIFY(fs::exists(destination / "marker.txt"));
	QVERIFY2((entryNames(root) == std::set<std::string>{"scene"}), "saves leave no staging or backup sibling");

#ifndef _WIN32
	// The published directory is the staging directory, so it keeps its owner-only mode.
	const fs::perms groupAndOther = fs::status(destination).permissions() & (fs::perms::group_all | fs::perms::others_all);
	QVERIFY2(groupAndOther == fs::perms::none, "saved scene directory has no group and no other permission bits");

	// A read-only parent refuses the staging directory. This does not apply to root. The permissions are restored
	// before the checks.
	const fs::path other = root / "other";
	fs::permissions(root, fs::perms::owner_read | fs::perms::owner_exec, fs::perm_options::replace);
	const bool readOnly = access(root.c_str(), W_OK) != 0;
	SceneSaveResult refused;
	if (readOnly)
		refused = saveScene(scene, other.string());
	fs::permissions(root, fs::perms::owner_all, fs::perm_options::replace);
	if (readOnly) {
		const std::string expected = "Cannot create a private case staging directory: "
			+ std::make_error_code(std::errc::permission_denied).message();
		const bool reported = std::any_of(refused.diagnostics.begin(), refused.diagnostics.end(), [&expected](const SceneDiagnostic& diagnostic) {
			return diagnostic.severity == SceneSeverity::Error && diagnostic.code == "scene.save.write"
				&& diagnostic.message == expected;
		});
		printErrors(refused.diagnostics, "read-only parent save");
		// Save into a read-only parent reports the staging directory and the reason of the system.
		QVERIFY(!refused.success());
		QVERIFY(reported);
		QVERIFY2(!fs::exists(other), "failed save creates no destination");
		QVERIFY2((entryNames(root) == std::set<std::string>{"scene"}), "failed save leaves no staging sibling");
	}
#endif
}

// A scene directory and a scenario file with a Unicode name are written and read under that name, and the staging,
// backup and temporary siblings made from the name are removed again.
void TestSceneWriter::savesUnderUnicodeNames() {
	TempDir temp;
	const fs::path root = temp.path / fs::u8path(kUnicodeName);
	const fs::path destination = root / fs::u8path(kUnicodeName);
	const SceneModel scene = completeScene();

	for (int pass = 0; pass < 2; ++pass) {
		const SceneSaveResult saved = saveScene(scene, destination.u8string());
		printErrors(saved.diagnostics, "Unicode save");
		// A scene saves to a directory with a Unicode name, also over an existing one.
		QVERIFY(saved.success());
		QVERIFY(fs::is_regular_file(destination / "scene.json"));
	}
	const SceneLoadResult loaded = loadScene(destination.u8string());
	printErrors(loaded.diagnostics, "Unicode load");
	// A scene directory with a Unicode name loads.
	QVERIFY(!hasErrors(loaded.diagnostics));
	QVERIFY(loaded.inputSnapshot == readSceneDirectorySnapshot(destination.u8string()).bytes);

	const fs::path scenarioFile = root / fs::u8path(kUnicodeName + ".json");
	for (int pass = 0; pass < 2; ++pass)
		QVERIFY2(saveScenarioJson(scene.scenarios[0], scenarioFile.u8string()).success(),
			"a scenario saves to a file with a Unicode name, also over an existing one");
	// A scenario file with a Unicode name loads.
	QCOMPARE(loadScenarioJson(scenarioFile.u8string()).scenario.id, scene.scenarios[0].id);
	// Saves under Unicode names leave no staging, backup or temporary sibling.
	QVERIFY(fs::is_directory(root));
	QVERIFY((entryNames(root) == std::set<std::string>{destination.filename().u8string(), scenarioFile.filename().u8string()}));

	const std::string prefix = kUnicodeName + ".staging-";
	StagedDirectory staged;
	fs::path sibling;
	// A staged directory is named after a Unicode prefix.
	QVERIFY(!createStagedDirectory(root, prefix, false, staged));
	QVERIFY(staged.path.filename().u8string().rfind(prefix, 0) == 0);
	QVERIFY(fs::is_directory(staged.path));
	// A sibling path is named after a Unicode prefix.
	QVERIFY(!uniqueSiblingPath(root, prefix, sibling));
	QVERIFY(sibling.filename().u8string().rfind(prefix, 0) == 0);
}

// A staged directory is created empty and private in its parent, or without the owner-only mode.
void TestSceneWriter::createsStagedDirectory() {
	TempDir temp;
	StagedDirectory staged;
	const std::error_code created = createStagedDirectory(temp.path, "scene.staging-", true, staged);
	// Staged directory is created empty in the parent with the prefix.
	QVERIFY(!created);
	QVERIFY(fs::is_directory(staged.path));
	QVERIFY(fs::is_empty(staged.path));
	QVERIFY(staged.path.parent_path() == temp.path);
	QVERIFY(staged.path.filename().string().rfind("scene.staging-", 0) == 0);
#ifndef _WIN32
	const fs::perms groupAndOther = fs::status(staged.path).permissions() & (fs::perms::group_all | fs::perms::others_all);
	QVERIFY2(groupAndOther == fs::perms::none, "owner-only staged directory has no group and no other permission bits");
#endif
	StagedDirectory plain;
	// Staged directory without the owner-only mode is created.
	QVERIFY(!createStagedDirectory(temp.path, "scene.staging-", false, plain));
	QVERIFY(fs::is_directory(plain.path));
}

// A staged directory is removed when it goes out of scope, unless it was released.
void TestSceneWriter::removesStagedDirectoryOutOfScope() {
	TempDir temp;
	fs::path discardedPath, releasedPath;
	{
		StagedDirectory discarded, released;
		// Staged directories are created.
		QVERIFY(!createStagedDirectory(temp.path, "discarded-", false, discarded));
		QVERIFY(!createStagedDirectory(temp.path, "released-", false, released));
		discardedPath = discarded.path;
		releasedPath = released.path;
		released.release();
		QVERIFY2(released.path.empty(), "release clears the path");
	}
	// Staged directory is removed when it goes out of scope.
	QVERIFY(!discardedPath.empty());
	QVERIFY(!fs::exists(discardedPath));
	// Released directory stays on disk.
	QVERIFY(!releasedPath.empty());
	QVERIFY(fs::is_directory(releasedPath));
}

// Publication into an absent destination moves the staged directory into place.
void TestSceneWriter::publishesIntoAbsentDestination() {
	TempDir temp;
	const fs::path destination = temp.path / "scene";
	StagedDirectory staged;
	QVERIFY2(!createStagedDirectory(temp.path, "scene.staging-", true, staged),
		"staged directory is created for the first publication");
	put(staged.path / "new.txt", "new\n");
	const StagedPublishResult published = publishStagedDirectory(staged, destination, fs::path());
	// Publication into an absent destination succeeds.
	QVERIFY(published.step == StagedPublishStep::Published);
	QVERIFY(!published.error);
	QVERIFY(!published.restoreError);
	QVERIFY(!published.removeBackupError);
	// Published destination holds the staged files and nothing else is left.
	QVERIFY(fs::is_directory(destination));
	QVERIFY((readDirectoryBytes(destination) == Files{{"new.txt", "new\n"}}));
	QVERIFY(staged.path.empty());
	QVERIFY((entryNames(temp.path) == std::set<std::string>{"scene"}));
}

// Publication over an existing destination replaces it and removes the backup.
void TestSceneWriter::publishesOverExistingDestination() {
	TempDir temp;
	const fs::path destination = temp.path / "scene";
	fs::create_directory(destination);
	put(destination / "old.txt", "old\n");
	StagedDirectory staged;
	fs::path backup;
	// Staged directory and backup name are reserved.
	QVERIFY(!createStagedDirectory(temp.path, "scene.staging-", true, staged));
	QVERIFY(!uniqueSiblingPath(temp.path, "scene.backup-", backup));
	QVERIFY(!fs::exists(backup));
	QVERIFY(backup.filename().string().rfind("scene.backup-", 0) == 0);
	put(staged.path / "new.txt", "new\n");
	const StagedPublishResult published = publishStagedDirectory(staged, destination, backup);
	// Publication over an existing destination succeeds.
	QVERIFY(published.step == StagedPublishStep::Published);
	QVERIFY(!published.error);
	QVERIFY(!published.restoreError);
	QVERIFY(!published.removeBackupError);
	// Replaced destination holds only the new files and no backup is left.
	QVERIFY(fs::is_directory(destination));
	QVERIFY((readDirectoryBytes(destination) == Files{{"new.txt", "new\n"}}));
	QVERIFY((entryNames(temp.path) == std::set<std::string>{"scene"}));
}

// The staging directory is gone, so the rename into place fails and the old destination is moved back.
void TestSceneWriter::restoresDestinationAfterFailedRename() {
	TempDir temp;
	const fs::path destination = temp.path / "scene";
	fs::create_directory(destination);
	put(destination / "old.txt", "old\n");
	StagedDirectory staged;
	fs::path backup;
	// Staged directory and backup name are reserved for the failing rename.
	QVERIFY(!createStagedDirectory(temp.path, "scene.staging-", true, staged));
	QVERIFY(!uniqueSiblingPath(temp.path, "scene.backup-", backup));
	fs::remove_all(staged.path);
	const StagedPublishResult failed = publishStagedDirectory(staged, destination, backup);
	// Failed rename into place is reported as the Rename step.
	QVERIFY(failed.step == StagedPublishStep::Rename);
	QVERIFY(failed.error);
	QVERIFY(!failed.restoreError);
	QVERIFY(!failed.removeBackupError);
	// Failed rename into place restores the old destination and leaves no backup.
	QVERIFY(fs::is_directory(destination));
	QVERIFY((readDirectoryBytes(destination) == Files{{"old.txt", "old\n"}}));
	QVERIFY((entryNames(temp.path) == std::set<std::string>{"scene"}));
}

// A destination that is missing fails the move to the backup, and the staging directory is removed afterwards.
void TestSceneWriter::reportsMissingDestination() {
	TempDir temp;
	const fs::path destination = temp.path / "scene";
	fs::path stagingPath;
	{
		StagedDirectory staged;
		fs::path backup;
		// Staged directory and backup name are reserved for the missing destination.
		QVERIFY(!createStagedDirectory(temp.path, "scene.staging-", true, staged));
		QVERIFY(!uniqueSiblingPath(temp.path, "scene.backup-", backup));
		stagingPath = staged.path;
		const StagedPublishResult published = publishStagedDirectory(staged, destination, backup);
		// Missing destination is reported as the MoveToBackup step.
		QVERIFY(published.step == StagedPublishStep::MoveToBackup);
		QVERIFY(published.error);
		QVERIFY(!fs::exists(destination));
		QVERIFY2(fs::is_directory(stagingPath), "staging directory is still owned after a failed move to the backup");
	}
	QVERIFY2(entryNames(temp.path).empty(), "staging directory is removed after a failed move to the backup");
}

// Malformed incidents and entrance delays of a standalone scenario file.
void TestSceneWriter::reportsScenarioFileDiagnostics() {
	TempDir temp;
	const fs::path file = temp.path / "malformed-scenario.json";
	const auto load = [&](const json& incidents, const json& entranceDelays) {
		json scenario = {{"id", "s"}, {"name", "n"}};
		if (!incidents.is_null())
			scenario["incidents"] = incidents;
		if (!entranceDelays.is_null())
			scenario["entrance_delays"] = entranceDelays;
		std::ofstream(file, std::ios::trunc) << scenario.dump();
		return loadScenarioJson(file.string());
	};
	const std::string type = "scene.scenario.field.type";
	const std::string missing = "scene.scenario.field.missing";
	const json wrongTypes = {{"id", "i"}, {"type", 5}, {"target", 6}, {"start_seconds", "a"}, {"end_seconds", "b"},
		{"occurrence", 1.5}, {"reduced_speed_kmh", true}, {"terminate_at_destination", "c"}};
	// The keys of wrongTypes that are reported, in the order of the schema.
	const std::vector<const char*> wrongTypeKeys = {"type", "target", "start_seconds", "end_seconds", "occurrence",
		"reduced_speed_kmh", "terminate_at_destination"};
	const json wrongDelay = {{"service", 3}, {"occurrence", "x"}, {"delay_seconds", "d"}};

	std::vector<std::string> expected;
	append(expected, fieldErrors(type, "incidents[0]", "Invalid", wrongTypeKeys));
	append(expected, fieldErrors(missing, "incidents[1]", "Missing", {"id", "type", "target", "start_seconds"}));
	expected.push_back(type + " entrance_delays[0].service: Invalid service");
	expected.push_back(type + " entrance_delays[0].occurrence: Invalid occurrence");
	expected.push_back(missing + " entrance_delays[0].station: Missing station");
	expected.push_back(type + " entrance_delays[0].delay_seconds: Invalid delay_seconds");
	append(expected, fieldErrors(missing, "entrance_delays[1]", "Missing", {"service", "station", "delay_seconds"}));
	ScenarioLoadResult loaded = load(json::array({wrongTypes, json::object()}), json::array({wrongDelay, json::object()}));
	QVERIFY2(scenarioErrors(loaded) == expected,
		"scenario file reports malformed incident and entrance delay fields in schema order");
	// Scenario file keeps the defaults of malformed fields and still reads the items.
	QCOMPARE(loaded.scenario.incidents.size(), std::size_t(2));
	QCOMPARE(loaded.scenario.incidents[0].id, "i");
	QVERIFY(!loaded.scenario.incidents[0].hasEndSeconds);
	QVERIFY(!loaded.scenario.incidents[0].hasOccurrence);
	QCOMPARE(loaded.scenario.incidents[0].occurrence, 1);
	QVERIFY(!loaded.scenario.incidents[0].hasReducedSpeed);
	QVERIFY(!loaded.scenario.incidents[0].terminateAtDestination);
	QCOMPARE(loaded.scenario.entranceDelays.size(), std::size_t(2));

	// An item that is not an object is reported once and is not read.
	loaded = load(json::array({7}), json::array({7}));
	// Scenario file reports an incident and an entrance delay that are not objects once each.
	QVERIFY((scenarioErrors(loaded)
		== std::vector<std::string>{"scene.scenario.item.invalid incidents[0]: Incident must be an object",
			"scene.scenario.item.invalid entrance_delays[0]: Entrance delay must be an object"}));
	QVERIFY(loaded.scenario.incidents.empty());
	QVERIFY(loaded.scenario.entranceDelays.empty());

	loaded = load("x", "x");
	QVERIFY2((scenarioErrors(loaded)
				 == std::vector<std::string>{"scene.scenario.section.type incidents: incidents must be an array",
					 "scene.scenario.section.type entrance_delays: entrance_delays must be an array"}),
		"scenario file reports sections that are not arrays");
	loaded = load(nullptr, nullptr);
	QVERIFY2((scenarioErrors(loaded)
				 == std::vector<std::string>{"scene.scenario.section.type incidents: incidents must be an array"}),
		"scenario file requires the incidents section and not the entrance delay section");

	const json badSectionsNotArray = {{"id", "c1"}, {"type", "track_closure"}, {"sections", "4-B0"},
		{"start_seconds", 10.0}, {"end_seconds", 20.0}};
	const json badSectionsElement = {{"id", "c2"}, {"type", "track_closure"}, {"sections", json::array({42})},
		{"start_seconds", 10.0}, {"end_seconds", 20.0}};
	loaded = load(json::array({badSectionsNotArray, badSectionsElement}), nullptr);
	QVERIFY2((scenarioErrors(loaded)
				 == std::vector<std::string>{
					 type + " incidents[0].sections: Invalid sections",
					 type + " incidents[1].sections[0]: Track closure section reference must be a string"}),
		"scenario file reports invalid track_closure sections using the reader's invalid-field code");
}

// A case, a station and a scenario may have an empty name. A save loads what it wrote, so the loader takes an empty
// name, and a missing one is still an error.
void TestSceneWriter::savesEmptyNames() {
	TempDir temp;
	SceneModel scene = completeScene();
	scene.name.clear();
	scene.stations[0].name.clear();
	scene.scenarios[0].name.clear();
	const fs::path scenePath = temp.path / "empty-names";
	const SceneSaveResult saved = saveScene(scene, scenePath.string());
	printErrors(saved.diagnostics, "empty names save");
	QVERIFY2(saved.success(), "a scene with an empty case, station and scenario name saves");
	SceneModel reloaded;
	// The empty names load as empty.
	QVERIFY(loadHasNoErrors(scenePath, reloaded));
	QVERIFY(reloaded.name.empty());
	QCOMPARE(reloaded.stations.size(), std::size_t(2));
	QVERIFY(reloaded.stations[0].name.empty());
	QCOMPARE(reloaded.stations[1].name, scene.stations[1].name);
	QCOMPARE(reloaded.scenarios.size(), std::size_t(2));
	QVERIFY(reloaded.scenarios[0].name.empty());

	const fs::path scenarioFile = temp.path / "empty-name-scenario.json";
	QVERIFY2(saveScenarioJson(scene.scenarios[0], scenarioFile.string()).success(), "a scenario with an empty name is exported");
	const ScenarioLoadResult imported = loadScenarioJson(scenarioFile.string());
	// A scenario file with an empty name is imported.
	QVERIFY(!hasErrors(imported.diagnostics));
	QVERIFY(imported.scenario.name.empty());
	QCOMPARE(imported.scenario.id, scene.scenarios[0].id);

	json stations = readJsonFile(scenePath / "stations.json");
	stations["stations"][0].erase("name");
	std::ofstream(scenePath / "stations.json", std::ios::trunc) << stations.dump(4) << "\n";
	const SceneLoadResult missing = loadScene(scenePath.string());
	bool missingName = false;
	for (const SceneDiagnostic& diagnostic : missing.diagnostics)
		missingName = missingName
			|| (diagnostic.severity == SceneSeverity::Error && diagnostic.code == "scene.field.missing"
				&& diagnostic.file == "stations.json" && diagnostic.path == "stations[0].name");
	QVERIFY2(missingName, "a station without a name key is still an error");
}

// completeScene() with the entries that the editors add before their references are chosen: a service without a
// composition and a route, an incident without a target, block dependency, single-track restriction and station
// boundary rows without sections, a node, an arc and a connection without a track and nodes, an entrance delay without
// a service and a station, and a passenger journey and leg without stations and a service.
static SceneModel incompleteScene() {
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
	scene.connections.push_back({"new_connection", "", "", false, 30.0});
	scene.scenarios[0].entranceDelays.push_back({"", 1, "", 0.0});
	ScenePassengerJourney journey;
	journey.id = "new_journey";
	journey.legs.push_back({"new_leg", "", "", "", 1});
	scene.passengers[0].journeys.push_back(journey);
	return scene;
}

// A save loads what it wrote, so the loader takes the empty references of entries whose references are not chosen
// yet. A missing reference key is still an error.
void TestSceneWriter::savesIncompleteEntries() {
	TempDir temp;
	const SceneModel scene = incompleteScene();
	const fs::path scenePath = temp.path / "incomplete";
	const SceneSaveResult saved = saveScene(scene, scenePath.string());
	printErrors(saved.diagnostics, "incomplete entries save");
	QVERIFY2(saved.success(), "a scene with entries whose references are not chosen saves");
	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(scenePath, reloaded));
	// The entries load with their empty references.
	QCOMPARE(reloaded.services.size(), scene.services.size());
	QCOMPARE(reloaded.services.back().id, "new_service");
	QVERIFY(reloaded.services.back().composition.empty());
	QVERIFY(reloaded.services.back().route.empty());
	QCOMPARE(reloaded.scenarios[0].incidents.size(), std::size_t(2));
	QCOMPARE(reloaded.scenarios[0].incidents[1].id, "new_incident");
	QVERIFY(reloaded.scenarios[0].incidents[1].target.empty());
	QCOMPARE(reloaded.blockDependencies.size(), std::size_t(2));
	QVERIFY(reloaded.blockDependencies[1].block.empty() && reloaded.blockDependencies[1].dependsOn.empty());
	QCOMPARE(reloaded.singleTrackRestrictions.size(), std::size_t(2));
	QVERIFY(reloaded.singleTrackRestrictions[1].startBlock.empty()
		&& reloaded.singleTrackRestrictions[1].protectedEndBlock.empty());
	QCOMPARE(reloaded.stationBoundaries.size(), std::size_t(2));
	QVERIFY(reloaded.stationBoundaries[1].entranceBlock.empty());
	QCOMPARE(reloaded.nodes.back().id, "new_node");
	QVERIFY(reloaded.nodes.back().trackId.empty());
	QCOMPARE(reloaded.arcs.back().id, "new_arc");
	QVERIFY(reloaded.arcs.back().trackId.empty() && reloaded.arcs.back().fromNodeId.empty()
		&& reloaded.arcs.back().toNodeId.empty());
	QCOMPARE(reloaded.connections.back().id, "new_connection");
	QVERIFY(reloaded.connections.back().fromNodeId.empty() && reloaded.connections.back().toNodeId.empty());
	QCOMPARE(reloaded.scenarios[0].entranceDelays.size(), std::size_t(2));
	QVERIFY(reloaded.scenarios[0].entranceDelays[1].serviceId.empty()
		&& reloaded.scenarios[0].entranceDelays[1].stationId.empty());
	QCOMPARE(reloaded.passengers[0].journeys.size(), std::size_t(2));
	const ScenePassengerJourney& journey = reloaded.passengers[0].journeys[1];
	QVERIFY(journey.originStationId.empty() && journey.destinationStationId.empty());
	QCOMPARE(journey.legs.size(), std::size_t(1));
	QVERIFY(journey.legs[0].originStationId.empty() && journey.legs[0].serviceId.empty());

	json services = readJsonFile(scenePath / "services.json");
	services["services"][1].erase("composition");
	std::ofstream(scenePath / "services.json", std::ios::trunc) << services.dump(4) << "\n";
	const SceneLoadResult missing = loadScene(scenePath.string());
	const bool missingComposition = std::any_of(missing.diagnostics.begin(), missing.diagnostics.end(),
		[](const SceneDiagnostic& diagnostic) {
			return diagnostic.severity == SceneSeverity::Error && diagnostic.code == "scene.field.missing"
				&& diagnostic.file == "services.json" && diagnostic.path == "services[1].composition";
		});
	QVERIFY2(missingComposition, "a service without a composition key is still an error");
}

// A save flushes every file and folder of its staging directory to disk before the rename into place, the files that it
// copies from the previous case included, and then the parent folder, before it removes the backup.
void TestSceneWriter::flushesSaveBeforePublishing() {
	TempDir temp;
	const fs::path destination = temp.path / "scene";
	QVERIFY2(saveCaseWithOtherFiles(destination), "the case with other files is saved");
	std::vector<std::pair<fs::path, bool>> flushes;
	syncToDiskHook() = [&flushes](const fs::path& path, bool directory) {
		flushes.emplace_back(path.lexically_normal(), directory);
		return std::error_code();
	};
	SceneSaveResult saved;
	{
		const auto unhook = qScopeGuard([] { syncToDiskHook() = nullptr; });
		saved = saveScene(authoredScene(), destination.string());
	}
	printErrors(saved.diagnostics, "flushed save");
	QVERIFY(saved.success());
	QVERIFY((entryNames(temp.path) == std::set<std::string>{"scene"}));
	// The files come first, then the folder inside the case, the staging directory and the parent folder.
	QVERIFY(flushes.size() > 3);
	const auto& [parentPath, parentIsFolder] = flushes[flushes.size() - 1];
	const auto& [stagingPath, stagingIsFolder] = flushes[flushes.size() - 2];
	const auto& [notesPath, notesIsFolder] = flushes[flushes.size() - 3];
	QVERIFY(parentIsFolder && parentPath == temp.path.lexically_normal());
	QVERIFY(stagingIsFolder && stagingPath.parent_path() == temp.path.lexically_normal());
	QVERIFY(stagingPath.filename().u8string().rfind("scene.staging-", 0) == 0);
	QVERIFY(notesIsFolder && notesPath == stagingPath / "notes");
	std::set<fs::path> flushedFiles;
	for (std::size_t index = 0; index + 3 < flushes.size(); ++index) {
		QVERIFY2(!flushes[index].second, "only files are flushed before the folders");
		flushedFiles.insert(flushes[index].first.lexically_relative(stagingPath).lexically_normal());
	}
	// Each file of the saved case is flushed once, in the staging directory.
	QCOMPARE(flushedFiles.size(), flushes.size() - 3);
	QVERIFY(flushedFiles == filesBelow(destination));
	QVERIFY(flushedFiles.count(fs::path("scene.json")) == 1);
	QVERIFY(flushedFiles.count(fs::path("notes") / "operator.txt") == 1);
}

void TestSceneWriter::failedFlushKeepsCase_data() {
	QTest::addColumn<bool>("folder");
	QTest::newRow("file") << false;
	QTest::newRow("staging directory") << true;
}

// A file or the staging directory that cannot be flushed to disk fails the save with the reason of the system before
// anything is published: the previous case stays as it was and the staging directory is removed.
void TestSceneWriter::failedFlushKeepsCase() {
	QFETCH(bool, folder);
	TempDir temp;
	const fs::path destination = temp.path / "scene";
	QVERIFY2(saveCaseWithOtherFiles(destination), "the case with other files is saved");
	const Files before = readDirectoryBytes(destination);
	const std::error_code failure = std::make_error_code(std::errc::io_error);
	syncToDiskHook() = [folder, failure](const fs::path& path, bool directory) {
		const bool failing = folder ? directory && path.filename().u8string().rfind("scene.staging-", 0) == 0
									: path.filename() == "services.json";
		return failing ? failure : std::error_code();
	};
	SceneModel changed = authoredScene();
	changed.description = "Changed";
	SceneSaveResult saved;
	{
		const auto unhook = qScopeGuard([] { syncToDiskHook() = nullptr; });
		saved = saveScene(changed, destination.string());
	}
	const std::string name = folder ? "scene" : "services.json";
	const std::string expected = "Cannot flush " + name + " to disk: " + failure.message();
	const bool reported = std::any_of(saved.diagnostics.begin(), saved.diagnostics.end(),
		[&name, &expected](const SceneDiagnostic& diagnostic) {
			return diagnostic.severity == SceneSeverity::Error && diagnostic.code == "scene.save.write"
				&& diagnostic.file == name && diagnostic.message == expected;
		});
	printErrors(saved.diagnostics, "failed flush");
	// The save fails with the file and the reason.
	QVERIFY(!saved.success());
	QVERIFY(reported);
	// The previous case keeps every byte, and no staging or backup folder is left.
	QVERIFY(readDirectoryBytes(destination) == before);
	QVERIFY(readBytes(destination / "notes" / "operator.txt") == "keep\n");
	QVERIFY((entryNames(temp.path) == std::set<std::string>{"scene"}));
}

// When the parent folder cannot be flushed after the rename into place, the new case is in place and the previous case
// stays in its backup, which a warning names.
void TestSceneWriter::keepsBackupWhenParentFlushFails() {
	TempDir temp;
	const fs::path destination = temp.path / "scene";
	QVERIFY2(saveCaseWithOtherFiles(destination), "the case with other files is saved");
	const Files before = readDirectoryBytes(destination);
	const fs::path parent = temp.path.lexically_normal();
	const std::error_code failure = std::make_error_code(std::errc::io_error);
	syncToDiskHook() = [parent, failure](const fs::path& path, bool directory) {
		return directory && path.lexically_normal() == parent ? failure : std::error_code();
	};
	SceneModel changed = authoredScene();
	changed.description = "Changed";
	SceneSaveResult saved;
	{
		const auto unhook = qScopeGuard([] { syncToDiskHook() = nullptr; });
		saved = saveScene(changed, destination.string());
	}
	printErrors(saved.diagnostics, "parent flush");
	fs::path backup;
	for (const auto& diagnostic : saved.diagnostics) {
		if (diagnostic.severity == SceneSeverity::Warning && diagnostic.code == "scene.save.cleanup"
			&& diagnostic.message
				== "Cannot flush " + destination.parent_path().u8string() + " to disk, so the previous case stays in "
					+ diagnostic.file + ": " + failure.message())
			backup = fs::u8path(diagnostic.file);
	}
	// The save succeeds with a warning that names the backup.
	QVERIFY(saved.success());
	QVERIFY(!backup.empty());
	QVERIFY(backup.parent_path().lexically_normal() == parent);
	QVERIFY(backup.filename().u8string().rfind("scene.backup-", 0) == 0);
	// The backup holds the previous case and the destination the new one.
	QVERIFY(readDirectoryBytes(backup) == before);
	QVERIFY(readBytes(backup / "notes" / "operator.txt") == "keep\n");
	QVERIFY(readBytes(destination / "scene.json") != before.at("scene.json"));
	QVERIFY(readBytes(destination / "notes" / "operator.txt") == "keep\n");
}

// A read-only file of the case that is not a scene file goes into the new case, and the save succeeds. Windows cannot
// flush such a file, so it leaves it as it is.
void TestSceneWriter::savesReadOnlyOtherFile() {
	TempDir temp;
	const fs::path destination = temp.path / "scene";
	QVERIFY2(saveCaseWithOtherFiles(destination), "the case with other files is saved");
	const fs::path marker = destination / "marker.txt";
	fs::permissions(marker, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
		fs::perm_options::remove);
	const auto writable = qScopeGuard([&marker] {
		std::error_code ec;
		fs::permissions(marker, fs::perms::owner_write, fs::perm_options::add, ec);
	});
	const SceneSaveResult saved = saveScene(authoredScene(), destination.string());
	printErrors(saved.diagnostics, "read-only file save");
	QVERIFY(saved.success());
	QVERIFY(readBytes(marker) == "marker\n");
}

// A scenario save flushes its temporary file to disk before it renames it over the old file, and the folder after it.
void TestSceneWriter::flushesScenarioBeforeReplacing() {
	TempDir temp;
	const fs::path scenarioPath = temp.path / "scenario.json";
	put(scenarioPath, "old scenario\n");
	struct Flush {
		fs::path path;
		bool directory = false;
		std::string flushed;  // The bytes of the flushed file.
		std::string scenario; // The bytes of the scenario file at that moment.
	};
	std::vector<Flush> flushes;
	syncToDiskHook() = [&flushes, &scenarioPath](const fs::path& path, bool directory) {
		flushes.push_back({path.lexically_normal(), directory, directory ? std::string() : readBytes(path),
			readBytes(scenarioPath)});
		return std::error_code();
	};
	SceneSaveResult saved;
	{
		const auto unhook = qScopeGuard([] { syncToDiskHook() = nullptr; });
		saved = saveScenarioJson(authoredScene().scenarios[0], scenarioPath.string());
	}
	printErrors(saved.diagnostics, "flushed scenario");
	QVERIFY(saved.success());
	const std::string written = readBytes(scenarioPath);
	QVERIFY(written != "old scenario\n");
	QCOMPARE(flushes.size(), std::size_t(2));
	// First the temporary file beside the old one: it holds the new bytes, and the old file is unchanged.
	QVERIFY(!flushes[0].directory);
	QVERIFY(flushes[0].path.parent_path() == temp.path.lexically_normal());
	QVERIFY(flushes[0].path.filename().u8string().rfind("scenario.json.tmp-", 0) == 0);
	QVERIFY(flushes[0].flushed == written);
	QVERIFY(flushes[0].scenario == "old scenario\n");
	// Then the folder, once the new file is in place.
	QVERIFY(flushes[1].directory && flushes[1].path == temp.path.lexically_normal());
	QVERIFY(flushes[1].scenario == written);
	QVERIFY((entryNames(temp.path) == std::set<std::string>{"scenario.json"}));
}

// A temporary scenario file that cannot be flushed to disk fails the save with the reason before the rename: the old
// file keeps its bytes and the temporary file is removed.
void TestSceneWriter::failedScenarioFlushKeepsFile() {
	TempDir temp;
	const fs::path scenarioPath = temp.path / "scenario.json";
	put(scenarioPath, "old scenario\n");
	const std::error_code failure = std::make_error_code(std::errc::io_error);
	syncToDiskHook() = [failure](const fs::path&, bool directory) { return directory ? std::error_code() : failure; };
	SceneSaveResult saved;
	{
		const auto unhook = qScopeGuard([] { syncToDiskHook() = nullptr; });
		saved = saveScenarioJson(authoredScene().scenarios[0], scenarioPath.string());
	}
	const std::string expected = "Cannot flush scenario.json to disk: " + failure.message();
	const bool reported = std::any_of(saved.diagnostics.begin(), saved.diagnostics.end(),
		[&expected](const SceneDiagnostic& diagnostic) {
			return diagnostic.severity == SceneSeverity::Error && diagnostic.code == "scene.save.write"
				&& diagnostic.file == "scenario.json" && diagnostic.message == expected;
		});
	// The save fails with the file and the reason.
	QVERIFY(!saved.success());
	QVERIFY(reported);
	// The old file keeps every byte, and no temporary file is left.
	QVERIFY(readBytes(scenarioPath) == "old scenario\n");
	QVERIFY((entryNames(temp.path) == std::set<std::string>{"scenario.json"}));
}

// When the folder cannot be flushed after the rename, the new scenario file is in place and a warning gives the reason.
void TestSceneWriter::warnsWhenScenarioFolderFlushFails() {
	TempDir temp;
	const fs::path scenarioPath = temp.path / "scenario.json";
	put(scenarioPath, "old scenario\n");
	const std::error_code failure = std::make_error_code(std::errc::io_error);
	syncToDiskHook() = [failure](const fs::path&, bool directory) { return directory ? failure : std::error_code(); };
	SceneSaveResult saved;
	{
		const auto unhook = qScopeGuard([] { syncToDiskHook() = nullptr; });
		saved = saveScenarioJson(authoredScene().scenarios[0], scenarioPath.string());
	}
	printErrors(saved.diagnostics, "scenario folder flush");
	const fs::path folder = temp.path.lexically_normal();
	const bool warned = std::any_of(saved.diagnostics.begin(), saved.diagnostics.end(),
		[&folder, failure](const SceneDiagnostic& diagnostic) {
			return diagnostic.severity == SceneSeverity::Warning && diagnostic.code == "scene.save.cleanup"
				&& fs::u8path(diagnostic.file).lexically_normal() == folder
				&& diagnostic.message == "Cannot flush " + diagnostic.file + " to disk: " + failure.message();
		});
	// The save succeeds with the warning, and the file holds the new scenario.
	QVERIFY(saved.success());
	QVERIFY(warned);
	QCOMPARE(loadScenarioJson(scenarioPath.string()).scenario.id, authoredScene().scenarios[0].id);
	QVERIFY((entryNames(temp.path) == std::set<std::string>{"scenario.json"}));
}

void TestSceneWriter::flushesFileAndFolderToDisk_data() {
	QTest::addColumn<QString>("kind");
	QTest::newRow("file") << QStringLiteral("file");
	QTest::newRow("folder") << QStringLiteral("folder");
#ifdef __APPLE__
	// devfs refuses F_FULLFSYNC with ENOTSUP, as some other file systems do.
	QTest::newRow("folder whose file system refuses F_FULLFSYNC") << QStringLiteral("devfs");
#endif
}

// Without the hook a file and a folder are flushed through the system. On macOS that is F_FULLFSYNC, which also has the
// drive write its cache to permanent storage, or fsync on a file system that refuses F_FULLFSYNC.
void TestSceneWriter::flushesFileAndFolderToDisk() {
	QFETCH(QString, kind);
	TempDir temp;
	const fs::path file = temp.path / "scene.json";
	put(file, "{}\n");
	fs::path path("/dev");
	if (kind == "file")
		path = file;
	else if (kind == "folder")
		path = temp.path;
	const std::error_code ec = syncToDisk(path, kind != "file");
	QVERIFY2(!ec, ec.message().c_str());
}

void TestSceneWriter::roundTripsTrackClosureWithoutSchemaBump() {
	TempDir temp;
	SceneModel source = completeScene();
	SceneIncident bySections;
	bySections.id = "closure-sections";
	bySections.type = IncidentType::TrackClosure;
	bySections.sections = {"block-1", "block-2"};
	bySections.startSeconds = 120.0;
	bySections.endSeconds = 600.0;
	bySections.hasEndSeconds = true;
	SceneIncident byNodes;
	byNodes.id = "closure-nodes";
	byNodes.type = IncidentType::TrackClosure;
	byNodes.fromNodeId = "node-1";
	byNodes.toNodeId = "node-2";
	byNodes.startSeconds = 300.0;
	byNodes.endSeconds = 900.0;
	byNodes.hasEndSeconds = true;
	source.scenarios[0].incidents.push_back(bySections);
	source.scenarios[0].incidents.push_back(byNodes);

	const fs::path dest = temp.path / "closure-roundtrip";
	const SceneSaveResult saved = saveScene(source, dest.string());
	printErrors(saved.diagnostics, "track closure save");
	QVERIFY(saved.success());

	json sceneJson;
	{
		std::ifstream input(dest / "scene.json");
		input >> sceneJson;
	}
	QCOMPARE(sceneJson["schema_version"].get<int>(), 1);

	json scenariosJson;
	{
		std::ifstream input(dest / "scenarios.json");
		input >> scenariosJson;
	}
	const json& incidentsJson = scenariosJson["scenarios"][0]["incidents"];
	const json& writtenSections = incidentsJson[incidentsJson.size() - 2];
	const json& writtenNodes = incidentsJson[incidentsJson.size() - 1];
	QCOMPARE(writtenSections["type"].get<std::string>(), std::string("track_closure"));
	QVERIFY(!writtenSections.contains("target"));
	QVERIFY(writtenSections["sections"] == json::array({"block-1", "block-2"}));
	QVERIFY(!writtenSections.contains("from_node"));
	QCOMPARE(writtenNodes["type"].get<std::string>(), std::string("track_closure"));
	QVERIFY(!writtenNodes.contains("target"));
	QCOMPARE(writtenNodes["from_node"].get<std::string>(), std::string("node-1"));
	QCOMPARE(writtenNodes["to_node"].get<std::string>(), std::string("node-2"));

	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(dest, reloaded));
	const auto& reloadedIncidents = reloaded.scenarios[0].incidents;
	QCOMPARE(reloadedIncidents.size(), source.scenarios[0].incidents.size());
	const SceneIncident& rSec = reloadedIncidents[reloadedIncidents.size() - 2];
	const SceneIncident& rNode = reloadedIncidents[reloadedIncidents.size() - 1];
	QCOMPARE(rSec.type, IncidentType::TrackClosure);
	QCOMPARE(rSec.sections, std::vector<std::string>({"block-1", "block-2"}));
	QCOMPARE(rSec.startSeconds, 120.0);
	QCOMPARE(rSec.endSeconds, 600.0);
	QCOMPARE(rNode.type, IncidentType::TrackClosure);
	QCOMPARE(rNode.fromNodeId, std::string("node-1"));
	QCOMPARE(rNode.toNodeId, std::string("node-2"));
	QCOMPARE(rNode.startSeconds, 300.0);
	QCOMPARE(rNode.endSeconds, 900.0);
}

// A speed restriction is written with its type, track, period and max_speed_kmh, and without a target, and loads back the same.
void TestSceneWriter::roundTripsSpeedRestriction() {
	TempDir temp;
	SceneModel source = completeScene();
	SceneIncident restriction;
	restriction.id = "slow-nodes";
	restriction.type = IncidentType::SpeedRestriction;
	restriction.fromNodeId = "node-1";
	restriction.toNodeId = "node-2";
	restriction.startSeconds = 300.0;
	restriction.endSeconds = 900.0;
	restriction.hasEndSeconds = true;
	restriction.maxSpeedKmh = 42.5;
	source.scenarios[0].incidents.push_back(restriction);

	const fs::path dest = temp.path / "restriction-roundtrip";
	const SceneSaveResult saved = saveScene(source, dest.string());
	printErrors(saved.diagnostics, "speed restriction save");
	QVERIFY(saved.success());
	json scenariosJson;
	{
		std::ifstream input(dest / "scenarios.json");
		input >> scenariosJson;
	}
	const json& written = scenariosJson["scenarios"][0]["incidents"].back();
	QVERIFY((written
		== json{{"id", "slow-nodes"}, {"type", "speed_restriction"}, {"start_seconds", 300.0}, {"end_seconds", 900.0},
			{"max_speed_kmh", 42.5}, {"from_node", "node-1"}, {"to_node", "node-2"}}));
	QVERIFY(!scenariosJson["scenarios"][0]["incidents"][0].contains("max_speed_kmh"));

	SceneModel reloaded;
	QVERIFY(loadHasNoErrors(dest, reloaded));
	const SceneIncident& loaded = reloaded.scenarios[0].incidents.back();
	QCOMPARE(loaded.type, IncidentType::SpeedRestriction);
	QCOMPARE(loaded.fromNodeId, std::string("node-1"));
	QCOMPARE(loaded.toNodeId, std::string("node-2"));
	QVERIFY(loaded.target.empty());
	QCOMPARE(loaded.startSeconds, 300.0);
	QCOMPARE(loaded.endSeconds, 900.0);
	QVERIFY(loaded.maxSpeedKmh.has_value());
	QCOMPARE(*loaded.maxSpeedKmh, 42.5);
	QVERIFY(!reloaded.scenarios[0].incidents[0].maxSpeedKmh.has_value());
}

void TestSceneWriter::standbyServicesRoundTrip() {
	TempDir temp;
	SceneModel source = authoredScene();
	QVERIFY(saveScene(source, temp.path.string()).success());
	const auto original = readDirectoryBytes(temp.path);
	QVERIFY(!readJsonFile(temp.path / "services.json")["services"][0].contains("standby"));
	SceneModel loaded;
	QVERIFY(loadHasNoErrors(temp.path, loaded));
	QVERIFY(!loaded.services[0].standby);
	QVERIFY(saveScene(loaded, temp.path.string()).success());
	QVERIFY(readDirectoryBytes(temp.path) == original);

	source.services[0].standby = true;
	QVERIFY(saveScene(source, temp.path.string()).success());
	QVERIFY(readJsonFile(temp.path / "services.json")["services"][0]["standby"] == true);
	QVERIFY(readJsonFile(temp.path / "scene.json")["schema_version"] == 3);
	QVERIFY(loadHasNoErrors(temp.path, loaded));
	QVERIFY(loaded.services[0].standby);
	source.services[0].standby = false;
	QVERIFY(saveScene(source, temp.path.string()).success());
	QVERIFY(readDirectoryBytes(temp.path) == original);
	json services = readJsonFile(temp.path / "services.json");
	services["services"][0]["standby"] = "true";
	std::ofstream(temp.path / "services.json") << services.dump();
	const auto invalid = loadScene(temp.path.string());
	QVERIFY(std::any_of(invalid.diagnostics.begin(), invalid.diagnostics.end(), [](const SceneDiagnostic& diagnostic) {
		return diagnostic.code == "scene.field.missing" && diagnostic.path == "services[0].standby";
	}));
}

// A service names its timetable variant and services.json lists the variants. Both read back and save to the same bytes, and
// they raise the schema. A case without them writes neither key, so that its files are those of the same case before. A name
// may be empty, and a variant without replaces is written without the key. A value of the wrong type is reported.
void TestSceneWriter::timetableVariantsRoundTrip() {
	TempDir temp;
	SceneModel source = authoredScene();
	const fs::path plain = temp.path / "plain";
	QVERIFY2(saveScene(source, plain.string()).success(), "the case without variants saves");
	const json plainServices = readJsonFile(plain / "services.json");
	QVERIFY2(!plainServices.contains("timetables"), "a case without variants has no timetables key");
	QVERIFY2(!plainServices["services"][0].contains("timetable"), "a regular service has no timetable key");

	SceneService closureService = source.services[0];
	closureService.id = "service-1-closure";
	closureService.timetable = "closure";
	source.services.push_back(closureService);
	source.timetables = {{"closure", "Closure of station 2", {"service-1"}}, {"all", "", {}}};
	const fs::path first = temp.path / "first";
	QVERIFY2(saveScene(source, first.string()).success(), "the case with variants saves");
	QVERIFY(readJsonFile(first / "scene.json")["schema_version"] == kTimetableVariantsSceneSchemaVersion);
	const json services = readJsonFile(first / "services.json");
	QVERIFY2(!services["services"][0].contains("timetable"), "a regular service has no timetable key");
	QVERIFY(services["services"][1]["timetable"] == "closure");
	const json closure = {{"id", "closure"}, {"name", "Closure of station 2"}, {"replaces", json::array({"service-1"})}};
	const json all = {{"id", "all"}, {"name", ""}};
	QVERIFY2(services["timetables"] == json::array({closure, all}), services["timetables"].dump().c_str());

	SceneModel loaded;
	QVERIFY(loadHasNoErrors(first, loaded));
	QCOMPARE(loaded.schemaVersion, kTimetableVariantsSceneSchemaVersion);
	QVERIFY(loaded.services[0].timetable.empty());
	QCOMPARE(loaded.services[1].timetable, std::string("closure"));
	QCOMPARE(loaded.timetables.size(), std::size_t(2));
	QCOMPARE(loaded.timetables[0].id, std::string("closure"));
	QCOMPARE(loaded.timetables[0].name, std::string("Closure of station 2"));
	QCOMPARE(loaded.timetables[0].replaces, std::vector<std::string>({"service-1"}));
	QCOMPARE(loaded.timetables[1].id, std::string("all"));
	QVERIFY(loaded.timetables[1].name.empty());
	QVERIFY(loaded.timetables[1].replaces.empty());
	// The loaded data counts the variants under the timetable.
	const auto timetableRows = [](const SceneModel& scene) {
		const std::vector<SceneLoadedData> summary = buildLoadedDataSummary(scene, scene.sourceFiles, {});
		const auto timetable = std::find_if(summary.begin(), summary.end(), [](const SceneLoadedData& row) { return row.category == "timetable"; });
		std::vector<std::pair<std::string, int>> rows;
		if (timetable != summary.end())
			for (const SceneLoadedData& row : timetable->children)
				rows.emplace_back(row.category, row.parsedCount);
		return rows;
	};
	const std::vector<std::pair<std::string, int>> withVariants = timetableRows(loaded);
	QVERIFY(std::find(withVariants.begin(), withVariants.end(), std::make_pair(std::string("timetables"), 2)) != withVariants.end());
	const fs::path second = temp.path / "second";
	QVERIFY2(saveScene(loaded, second.string()).success(), "the loaded case saves again");
	QVERIFY2(sameDirectoryBytes(first, second, "timetable variants"), "the second save equals the first byte for byte");

	loaded.services.pop_back();
	loaded.timetables.clear();
	const fs::path without = temp.path / "without";
	QVERIFY2(saveScene(loaded, without.string()).success(), "the case saves without the variants");
	QVERIFY2(readDirectoryBytes(without) == readDirectoryBytes(plain), "without the variants the case is written as before");
	const std::vector<std::pair<std::string, int>> withoutVariants = timetableRows(loaded);
	QVERIFY2(std::none_of(withoutVariants.begin(), withoutVariants.end(), [](const auto& row) { return row.first == "timetables"; }),
		"a case without variants has no row for them");

	json broken = services;
	broken["services"][1]["timetable"] = 3;
	broken["timetables"][0]["replaces"] = json::array({"service-1", 2});
	broken["timetables"][1] = "all";
	std::ofstream(first / "services.json") << broken.dump();
	const SceneLoadResult invalid = loadScene(first.string());
	for (const char* const path : {"services[1].timetable", "timetables[0].replaces[1]", "timetables[1]"})
		QVERIFY2(std::any_of(invalid.diagnostics.begin(), invalid.diagnostics.end(),
					 [path](const SceneDiagnostic& diagnostic) {
						 return diagnostic.severity == SceneSeverity::Error && diagnostic.path == path;
					 }),
			path);
}

// A scenario lists its timetable switches under timetable_switches, which raise the schema to 4. The switches read back and save
// to the same bytes. A scenario without them has no key, so that the case is written as before. A wrong value is reported.
void TestSceneWriter::timetableSwitchesRoundTrip() {
	TempDir temp;
	SceneModel source = authoredScene();
	const fs::path plain = temp.path / "plain";
	QVERIFY2(saveScene(source, plain.string()).success(), "the case without switches saves");
	QVERIFY2(!readJsonFile(plain / "scenarios.json")["scenarios"][0].contains("timetable_switches"), "a scenario without switches has no key");

	source.timetables = {{"closure", "Closure", {"service-1"}}};
	SceneModel switched = source;
	switched.scenarios[0].timetableSwitches = {{"morning", "closure", 600.0, 1800.0}, {"evening", "closure", 3600.0, 5400.5}};
	const fs::path first = temp.path / "first";
	QVERIFY2(saveScene(switched, first.string()).success(), "the case with switches saves");
	QVERIFY(readJsonFile(first / "scene.json")["schema_version"] == kTimetableVariantsSceneSchemaVersion);
	const json scenarios = readJsonFile(first / "scenarios.json");
	const json morning = {{"id", "morning"}, {"timetable", "closure"}, {"start_seconds", 600.0}, {"end_seconds", 1800.0}};
	const json evening = {{"id", "evening"}, {"timetable", "closure"}, {"start_seconds", 3600.0}, {"end_seconds", 5400.5}};
	QVERIFY2(scenarios["scenarios"][0]["timetable_switches"] == json::array({morning, evening}),
		scenarios["scenarios"][0]["timetable_switches"].dump().c_str());

	SceneModel loaded;
	QVERIFY(loadHasNoErrors(first, loaded));
	const std::vector<SceneTimetableSwitch>& read = loaded.scenarios[0].timetableSwitches;
	QCOMPARE(read.size(), std::size_t(2));
	QCOMPARE(read[0].id, std::string("morning"));
	QCOMPARE(read[0].timetable, std::string("closure"));
	QCOMPARE(read[0].startSeconds, 600.0);
	QCOMPARE(read[0].endSeconds, 1800.0);
	QCOMPARE(read[1].endSeconds, 5400.5);
	const fs::path second = temp.path / "second";
	QVERIFY2(saveScene(loaded, second.string()).success(), "the loaded case saves again");
	QVERIFY2(sameDirectoryBytes(first, second, "timetable switches"), "the second save equals the first byte for byte");

	json broken = scenarios;
	broken["scenarios"][0]["timetable_switches"][0]["start_seconds"] = "soon";
	broken["scenarios"][0]["timetable_switches"][1] = "evening";
	std::ofstream(first / "scenarios.json") << broken.dump();
	const SceneLoadResult invalid = loadScene(first.string());
	for (const char* const path : {"scenarios[0].timetable_switches[0].start_seconds", "scenarios[0].timetable_switches[1]"})
		QVERIFY2(std::any_of(invalid.diagnostics.begin(), invalid.diagnostics.end(),
					 [path](const SceneDiagnostic& diagnostic) {
						 return diagnostic.severity == SceneSeverity::Error && diagnostic.path == path;
					 }),
			path);
}

// A scenario writes its signalling level and its kind of safety margin only when it has them, in the case and in the file of one
// scenario. They read back and save to the same bytes, and a wrong value is reported.
void TestSceneWriter::scenarioSignallingRoundTrips() {
	TempDir temp;
	SceneModel source = authoredScene();
	const fs::path plain = temp.path / "plain";
	QVERIFY2(saveScene(source, plain.string()).success(), "the case without the keys saves");
	const json plainScenario = readJsonFile(plain / "scenarios.json")["scenarios"][0];
	for (const char* const key : {"signalling_level", "safety_margin_kind"})
		QVERIFY2(!plainScenario.contains(key), key);

	source.scenarios[0].signallingLevel = 0;
	source.scenarios[0].safetyMarginKind = "fixed";
	const fs::path first = temp.path / "first";
	QVERIFY2(saveScene(source, first.string()).success(), "the case with the keys saves");
	QVERIFY(readJsonFile(first / "scene.json")["schema_version"] == kCurrentSceneSchemaVersion);
	json scenarios = readJsonFile(first / "scenarios.json");
	QVERIFY(scenarios["scenarios"][0]["signalling_level"] == 0);
	QVERIFY(scenarios["scenarios"][0]["safety_margin_kind"] == "fixed");
	SceneModel loaded;
	QVERIFY(loadHasNoErrors(first, loaded));
	QVERIFY(loaded.scenarios[0].signallingLevel == 0);
	QCOMPARE(loaded.scenarios[0].safetyMarginKind, std::string("fixed"));
	const fs::path second = temp.path / "second";
	QVERIFY2(saveScene(loaded, second.string()).success(), "the loaded case saves again");
	QVERIFY2(sameDirectoryBytes(first, second, "scenario signalling"), "the second save equals the first byte for byte");

	const fs::path file = temp.path / "scenario.json";
	QVERIFY2(saveScenarioJson(source.scenarios[0], file.string()).success(), "the scenario saves to a file");
	const ScenarioLoadResult one = loadScenarioJson(file.string());
	QVERIFY(one.success());
	QVERIFY(one.scenario.signallingLevel == 0);
	QCOMPARE(one.scenario.safetyMarginKind, std::string("fixed"));

	scenarios["scenarios"][0]["signalling_level"] = "3";
	scenarios["scenarios"][0]["safety_margin_kind"] = 2;
	std::ofstream(first / "scenarios.json") << scenarios.dump();
	const SceneLoadResult invalid = loadScene(first.string());
	for (const char* const path : {"scenarios[0].signalling_level", "scenarios[0].safety_margin_kind"})
		QVERIFY2(std::any_of(invalid.diagnostics.begin(), invalid.diagnostics.end(),
					 [path](const SceneDiagnostic& diagnostic) {
						 return diagnostic.severity == SceneSeverity::Error && diagnostic.path == path;
					 }),
			path);
}

void TestSceneWriter::timetableTransitionsRoundTrip() {
	TempDir temp;
	SceneModel source = authoredScene();
	source.timetables = {{"closure", "Closure", {"service-1"}}};
	SceneTimetableSwitch timetableSwitch{"morning", "closure", 600.0, 1800.0};
	timetableSwitch.announceSeconds = 300.5;
	timetableSwitch.transitions = {{"service-1", 1, "next", "", 1}, {"service-1", 2, "station-2", "variant-1", 3}};
	SceneTimetableSwitch evening{"evening", "closure", 3600.0, 5400.0};
	// An announcement at the start is the default, which the writer leaves out.
	evening.announceSeconds = 3600.0;
	source.scenarios[0].timetableSwitches = {timetableSwitch, evening};
	const fs::path first = temp.path / "first";
	QVERIFY2(saveScene(source, first.string()).success(), "the case with transitions saves");
	const json switches = readJsonFile(first / "scenarios.json")["scenarios"][0]["timetable_switches"];
	const json expected = json::array({{{"service", "service-1"}, {"occurrence", 1}, {"end_at_station", "next"}},
		{{"service", "service-1"}, {"occurrence", 2}, {"end_at_station", "station-2"},
			{"continue_as", {{"service", "variant-1"}, {"occurrence", 3}}}}});
	QVERIFY2(switches[0]["transitions"] == expected, switches.dump().c_str());
	QVERIFY2(!switches[1].contains("transitions"), "a switch without transition rules has no key");
	QCOMPARE(switches[0]["announce_seconds"].get<double>(), 300.5);
	QVERIFY2(!switches[1].contains("announce_seconds"), "an announcement at the start is left out");

	SceneModel loaded;
	QVERIFY(loadHasNoErrors(first, loaded));
	const std::vector<SceneTimetableTransition>& read = loaded.scenarios[0].timetableSwitches[0].transitions;
	QCOMPARE(read.size(), std::size_t(2));
	QCOMPARE(read[0].endAtStation, std::string("next"));
	QVERIFY(read[0].continueAsServiceId.empty());
	QCOMPARE(read[1].occurrence, 2);
	QCOMPARE(read[1].endAtStation, std::string("station-2"));
	QCOMPARE(read[1].continueAsServiceId, std::string("variant-1"));
	QCOMPARE(read[1].continueAsOccurrence, 3);
	QVERIFY(loaded.scenarios[0].timetableSwitches[1].transitions.empty());
	QCOMPARE(loaded.scenarios[0].timetableSwitches[0].announceSeconds, std::optional<double>(300.5));
	QVERIFY(!loaded.scenarios[0].timetableSwitches[1].announceSeconds);
	const fs::path second = temp.path / "second";
	QVERIFY2(saveScene(loaded, second.string()).success(), "the loaded case saves again");
	QVERIFY2(sameDirectoryBytes(first, second, "timetable transitions"), "the second save equals the first byte for byte");

	json broken = readJsonFile(first / "scenarios.json");
	broken["scenarios"][0]["timetable_switches"][0]["transitions"][0] = "F1";
	broken["scenarios"][0]["timetable_switches"][0]["transitions"][1]["continue_as"] = "variant-1";
	std::ofstream(first / "scenarios.json") << broken.dump();
	const SceneLoadResult invalid = loadScene(first.string());
	for (const char* const path : {"scenarios[0].timetable_switches[0].transitions[0]",
			 "scenarios[0].timetable_switches[0].transitions[1].continue_as"})
		QVERIFY2(std::any_of(invalid.diagnostics.begin(), invalid.diagnostics.end(),
					 [path](const SceneDiagnostic& diagnostic) {
						 return diagnostic.severity == SceneSeverity::Error && diagnostic.path == path;
					 }),
			path);
}

QTEST_APPLESS_MAIN(TestSceneWriter)
#include "test_scenewriter.moc"
