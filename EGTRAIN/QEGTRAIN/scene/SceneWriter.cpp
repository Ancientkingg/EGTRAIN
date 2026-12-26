#include "scene/SceneWriter.h"
#include "scene/SceneFieldReader.h"
#include "scene/SceneFields.h"
#include "scene/StagedDirectory.h"
#include "scene/Utf8Path.h"

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

using json = nlohmann::json;
namespace fs = std::filesystem;

bool SceneSaveResult::success() const {
	return wroteAll && !hasErrors(diagnostics);
}

bool ScenarioLoadResult::success() const {
	return !hasErrors(diagnostics);
}

static void addWriteError(SceneSaveResult& result, const std::string& file,
	const std::string& message) {
	SceneDiagnostic diagnostic;
	diagnostic.severity = SceneSeverity::Error;
	diagnostic.code = "scene.save.write";
	diagnostic.file = file;
	diagnostic.message = message;
	result.diagnostics.push_back(diagnostic);
}

static void addCleanupWarning(SceneSaveResult& result, const fs::path& path,
	const std::string& message) {
	SceneDiagnostic diagnostic;
	diagnostic.severity = SceneSeverity::Warning;
	diagnostic.code = "scene.save.cleanup";
	diagnostic.file = path.u8string();
	diagnostic.message = message;
	result.diagnostics.push_back(std::move(diagnostic));
}

static bool inspectDestination(const fs::path& destination, bool& exists,
	SceneSaveResult& result) {
	std::error_code ec;
	const auto status = fs::symlink_status(destination, ec);
	if (ec && ec != std::errc::no_such_file_or_directory) {
		addWriteError(result, destination.u8string(), "Cannot inspect case destination: " + ec.message());
		return false;
	}
	exists = !ec && status.type() != fs::file_type::not_found;
	if (exists && status.type() != fs::file_type::directory) {
		addWriteError(result, destination.u8string(),
			"Case destination must be a folder, not a link");
		return false;
	}
	return true;
}

static bool serializeJson(SceneSaveResult& result, const std::string& filename,
	const json& value, std::string& bytes) {
	try {
		bytes = value.dump(4) + "\n";
	} catch (const json::exception& error) {
		addWriteError(result, filename, "Cannot serialize " + filename + ": " + error.what());
		return false;
	}
	return true;
}

static bool writeBytes(SceneSaveResult& result, const std::string& filename, const fs::path& path,
	const std::string& bytes) {
	std::ofstream output(path, std::ios::binary);
	if (!output) {
		addWriteError(result, filename, "Cannot open " + filename + " for writing");
		return false;
	}
	output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
	output.close();
	if (!output) {
		addWriteError(result, filename, "Cannot write " + filename);
		return false;
	}
	return true;
}

// Closing a std::ofstream only hands its bytes to the system, and the standard library has no flush to disk, so this calls
// the system. On Windows a directory is not flushed; publishStagedDirectory and the bundle code write their renames
// through instead.
std::error_code syncToDisk(const fs::path& path, bool directory) {
	if (const auto& hook = syncToDiskHook())
		return hook(path, directory);
#ifdef _WIN32
	if (directory)
		return std::error_code();
	const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) {
		const DWORD error = GetLastError();
		// The flush needs write access, which a file with the read-only attribute refuses; such a file is left as it is.
		const DWORD attributes = GetFileAttributesW(path.c_str());
		if (error == ERROR_ACCESS_DENIED && attributes != INVALID_FILE_ATTRIBUTES
			&& (attributes & FILE_ATTRIBUTE_READONLY) != 0)
			return std::error_code();
		return std::error_code(static_cast<int>(error), std::system_category());
	}
	std::error_code ec;
	if (FlushFileBuffers(file) == 0)
		ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
	CloseHandle(file);
	return ec;
#else
	int descriptor = -1;
	do {
		descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
	} while (descriptor < 0 && errno == EINTR);
	// A folder the user may write but not read cannot be opened to flush it, and nothing more can be done there.
	if (descriptor < 0)
		return directory && errno == EACCES ? std::error_code() : std::error_code(errno, std::generic_category());
	int synced = -1;
#ifdef __APPLE__
	// On macOS fsync only hands the data to the drive, which can keep it in its cache and lose it in a power cut.
	// F_FULLFSYNC also has the drive write its cache to permanent storage. When it fails, as on a file system that cannot
	// do that, fsync is the best that is left.
	do {
		synced = ::fcntl(descriptor, F_FULLFSYNC);
	} while (synced == -1 && errno == EINTR);
#endif
	if (synced == -1) {
		do {
			synced = ::fsync(descriptor);
		} while (synced == -1 && errno == EINTR);
	}
	const int error = synced == -1 ? errno : 0;
	::close(descriptor);
	// A file system that cannot flush a directory says so with EINVAL or EBADF, and nothing more can be done there.
	if (error == 0 || (directory && (error == EINVAL || error == EBADF)))
		return std::error_code();
	return std::error_code(error, std::generic_category());
#endif
}

std::error_code syncDirectoryTree(const fs::path& directory, fs::path& failed) {
	std::vector<fs::path> folders{directory};
	std::error_code ec;
	for (fs::recursive_directory_iterator entry(directory, ec), end; !ec && entry != end; entry.increment(ec)) {
		const fs::file_status status = entry->symlink_status(ec);
		if (ec)
			break;
		if (fs::is_directory(status)) {
			folders.push_back(entry->path());
		} else if (fs::is_regular_file(status)) {
			ec = syncToDisk(entry->path(), false);
			if (ec) {
				failed = entry->path();
				return ec;
			}
		}
	}
	if (ec) {
		failed = directory;
		return ec;
	}
	for (auto folder = folders.rbegin(); folder != folders.rend(); ++folder) {
		ec = syncToDisk(*folder, true);
		if (ec) {
			failed = *folder;
			return ec;
		}
	}
	return ec;
}

// Writes into a scene directory that is private to the save, so truncating is safe.
static bool writeJsonFile(SceneSaveResult& result, const fs::path& scenePath,
	const std::string& filename, const json& value) {
	std::string bytes;
	if (!serializeJson(result, filename, value, bytes))
		return false;
	result.writeAttempted = true;
	return writeBytes(result, filename, scenePath / filename, bytes);
}

// Writes a file that may already exist: the old content stays until the new content is complete and on disk.
static bool writeJsonFileReplacing(SceneSaveResult& result, const fs::path& path,
	const json& value) {
	const std::string filename = path.filename().u8string();
	std::string bytes;
	if (!serializeJson(result, filename, value, bytes))
		return false;
	fs::path target = path;
	std::error_code ec;
	if (fs::is_symlink(path, ec)) {
		target = fs::canonical(path, ec);
		if (ec) {
			addWriteError(result, filename, "Cannot resolve " + filename + ": " + ec.message());
			return false;
		}
	}
	// A rename replaces a file that cannot be opened for writing, so that is refused first.
	ec.clear();
	if (fs::is_regular_file(target, ec) && !std::ofstream(target, std::ios::binary | std::ios::app)) {
		addWriteError(result, filename, "Cannot open " + filename + " for writing");
		return false;
	}
	fs::path temporary;
	if (uniqueSiblingPath(target.parent_path(), target.filename().u8string() + ".tmp-", temporary)) {
		addWriteError(result, filename, "Cannot create a temporary file for " + filename);
		return false;
	}
	result.writeAttempted = true;
	bool published = false;
	if (writeBytes(result, filename, temporary, bytes)) {
		ec.clear();
		const fs::file_status existing = fs::status(target, ec);
		if (!ec && fs::is_regular_file(existing))
			fs::permissions(temporary, existing.permissions(), fs::perm_options::replace, ec);
		ec = syncToDisk(temporary, false);
		if (ec) {
			addWriteError(result, filename, "Cannot flush " + filename + " to disk: " + ec.message());
		} else {
			fs::rename(temporary, target, ec);
			if (ec)
				addWriteError(result, filename, "Cannot replace " + filename + ": " + ec.message());
			else
				published = true;
		}
	}
	if (!published) {
		ec.clear();
		fs::remove(temporary, ec);
		return false;
	}
	// The parent folder holds the new name. Windows flushes no folder, and std::filesystem::rename does not write the
	// rename through. The file is in place already, so a failure here is only a warning.
	const fs::path parent = target.parent_path().empty() ? fs::path(".") : target.parent_path();
	ec = syncToDisk(parent, true);
	if (ec)
		addCleanupWarning(result, parent, "Cannot flush " + parent.u8string() + " to disk: " + ec.message());
	return true;
}

static bool copyExistingSceneContents(const fs::path& source, const fs::path& staging,
	SceneSaveResult& result) {
	std::error_code ec;
	fs::copy(source, staging, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
	if (ec) {
		addWriteError(result, source.u8string(), "Cannot copy the files of the previous case: " + ec.message());
		return false;
	}
	for (const SceneFile& file : kSceneFiles) {
		ec.clear();
		fs::remove_all(staging / file.name, ec);
		if (ec) {
			addWriteError(result, file.name, "Cannot prepare the case files for saving: " + ec.message());
			return false;
		}
	}
	return true;
}

static json writePhysical(const SceneTrainPhysical& physical) {
	json value = json::object();
	for (const SceneTrainPhysicalField& field : kSceneTrainPhysicalFields)
		value[field.key] = physical.*field.member;
	if (physical.emergency_deceleration_ms2)
		value["emergency_deceleration_ms2"] = *physical.emergency_deceleration_ms2;
	if (physical.control_delay_seconds)
		value["control_delay_seconds"] = *physical.control_delay_seconds;
	return value;
}

json encodeSignallingArea(const SceneSignallingArea& area) {
	json value = {
		{"id", area.id},
		{"start_km", area.startKm},
		{"end_km", area.endKm},
		{"level", area.level},
	};
	if (!area.trackId.empty())
		value["track"] = area.trackId;
	return value;
}

json encodeSignalling(const SceneModel& scene) {
	json signalling = {
		{"signals", json::array()},
		{"routes", json::array()},
		{"block_dependencies", json::array()},
		{"single_track_restrictions", json::array()},
		{"station_boundaries", json::array()},
	};
	for (const auto& signal : scene.signals) {
		json value = {{"id", signal.id}};
		if (!signal.protectedSection.empty())
			value["protected_section"] = signal.protectedSection;
		signalling["signals"].push_back(std::move(value));
	}
	if (!scene.signallingAreas.empty()) {
		signalling["signalling_areas"] = json::array();
		for (const auto& area : scene.signallingAreas)
			signalling["signalling_areas"].push_back(encodeSignallingArea(area));
	}
	for (const auto& route : scene.routes) {
		json value = {{"id", route.id}, {"blocks", route.blocks}};
		if (route.hasCorridor || !route.corridor.empty())
			value["corridor"] = route.corridor;
		if (route.reversed)
			value["reversed"] = true;
		signalling["routes"].push_back(value);
	}
	for (const auto& dependency : scene.blockDependencies) {
		signalling["block_dependencies"].push_back({
			{"block", dependency.block},
			{"depends_on", dependency.dependsOn},
		});
	}
	for (const auto& restriction : scene.singleTrackRestrictions) {
		signalling["single_track_restrictions"].push_back({
			{"start_block", restriction.startBlock},
			{"end_block", restriction.endBlock},
			{"protected_start_block", restriction.protectedStartBlock},
			{"protected_end_block", restriction.protectedEndBlock},
		});
	}
	for (const auto& boundary : scene.stationBoundaries) {
		json value = {{"entrance_block", boundary.entranceBlock}, {"direction", boundary.direction}};
		if (boundary.hasExitBlock || !boundary.exitBlock.empty())
			value["exit_block"] = boundary.exitBlock;
		signalling["station_boundaries"].push_back(value);
	}
	return signalling;
}

json encodeRollingStock(const SceneModel& scene) {
	json trainUnits = json::array();
	for (const auto& unit : scene.trainUnits) {
		json value = {{"id", unit.id}};
		if (unit.hasPhysical)
			value["physical"] = writePhysical(unit.physical);
		if (unit.hasPassengerCapacity)
			value["passenger_capacity"] = unit.passengerCapacity;
		if (!unit.tractionCurve.empty()) {
			value["traction_curve"] = json::array();
			for (const auto& row : unit.tractionCurve)
				value["traction_curve"].push_back({row[0], row[1], row[2], row[3], row[4]});
		}
		if (!unit.sourceDataFile.empty() || !unit.sourceTractionFile.empty()) {
			json source = json::object();
			if (!unit.sourceDataFile.empty())
				source["data_file"] = unit.sourceDataFile;
			if (!unit.sourceTractionFile.empty())
				source["traction_file"] = unit.sourceTractionFile;
			value["source"] = source;
		}
		trainUnits.push_back(value);
	}
	json compositions = json::array();
	for (const auto& composition : scene.compositions) {
		compositions.push_back({{"id", composition.id}, {"units", composition.units}});
	}
	return {{"train_units", trainUnits}, {"compositions", compositions}};
}

static json encodeStops(const SceneService& service) {
	json stops = json::array();
	for (const auto& stop : service.stops) {
		json value = {
			{"station", stop.stationId},
			{"dwell_seconds", stop.dwellSeconds},
		};
		if (!stop.platformId.empty())
			value["platform"] = stop.platformId;
		if (stop.hasPlannedArrival)
			value["planned_arrival_seconds"] = stop.plannedArrivalSeconds;
		if (stop.hasPlannedDeparture)
			value["planned_departure_seconds"] = stop.plannedDepartureSeconds;
		stops.push_back(value);
	}
	return stops;
}

json encodeServices(const SceneModel& scene) {
	json services = json::array();
	for (const auto& service : scene.services) {
		json value = {
			{"id", service.id},
			{"composition", service.composition},
			{"route", service.route},
			{"stops", encodeStops(service)},
		};
		if (!service.operatingCode.empty())
			value["operating_code"] = service.operatingCode;
		if (!service.category.empty())
			value["category"] = service.category;
		if (!service.visualizationColor.empty())
			value["visualization_color"] = service.visualizationColor;
		if (service.performancePercent != 100.0)
			value["performance_percent"] = service.performancePercent;
		if (service.hasMaximumSpeed)
			value["maximum_speed_kmh"] = service.maximumSpeedKmh;
		if (service.through)
			value["through"] = true;
		if (service.standby)
			value["standby"] = true;
		if (sceneServiceIsVariant(service))
			value["timetable"] = service.timetable;
		if (service.hasEntryTime)
			value["entry_time_seconds"] = service.entryTimeSeconds;
		if (service.hasRepeat) {
			value["repeat"] = {{"headway_seconds", service.headwaySeconds}};
			if (service.hasRepeatCount)
				value["repeat"]["count"] = service.repeatCount;
			if (service.hasOperatingCodeStep)
				value["repeat"]["operating_code_step"] = service.operatingCodeStep;
		}
		services.push_back(value);
	}
	json file = {{"services", services}};
	// A case without connections keeps the shape that older releases read and write.
	if (!scene.rollingStockConnections.empty()) {
		json connections = json::array();
		for (const SceneRollingStockConnection& connection : scene.rollingStockConnections) {
			json value = {
				{"id", connection.id},
				{"from_service", connection.fromServiceId},
				{"to_service", connection.toServiceId},
				{"station", connection.stationId},
			};
			if (connection.hasPart)
				value["part"] = connection.part;
			if (connection.hasMinTurnaround)
				value["min_turnaround_seconds"] = connection.minTurnaroundSeconds;
			if (!connection.occurrences.empty())
				value["occurrences"] = connection.occurrences;
			if (connection.occurrenceOffset != 0)
				value["occurrence_offset"] = connection.occurrenceOffset;
			connections.push_back(std::move(value));
		}
		file["rolling_stock_connections"] = std::move(connections);
	}
	// Likewise a case without timetable variants.
	if (!scene.timetables.empty()) {
		json timetables = json::array();
		for (const SceneTimetableVariant& variant : scene.timetables) {
			json value = {{"id", variant.id}, {"name", variant.name}};
			if (!variant.replaces.empty())
				value["replaces"] = variant.replaces;
			timetables.push_back(std::move(value));
		}
		file["timetables"] = std::move(timetables);
	}
	// Likewise a case without transfer connections.
	if (!scene.transferConnections.empty()) {
		json connections = json::array();
		for (const SceneTransferConnection& connection : scene.transferConnections) {
			json value = {
				{"id", connection.id},
				{"from_service", connection.fromServiceId},
				{"to_service", connection.toServiceId},
				{"station", connection.stationId},
			};
			if (connection.hasMaxWait)
				value["max_wait_seconds"] = connection.maxWaitSeconds;
			if (!connection.occurrences.empty())
				value["occurrences"] = connection.occurrences;
			if (connection.occurrenceOffset != 0)
				value["occurrence_offset"] = connection.occurrenceOffset;
			connections.push_back(std::move(value));
		}
		file["transfer_connections"] = std::move(connections);
	}
	return file;
}

static json writeScenarioValue(const SceneScenario& scenario) {
	json value = {
		{"id", scenario.id},
		{"name", scenario.name},
		{"incidents", json::array()},
		{"entrance_delays", json::array()},
	};
	if (!scenario.description.empty())
		value["description"] = scenario.description;
	for (const auto& incident : scenario.incidents) {
		const bool hasReducedSpeed = incident.hasReducedSpeed || incident.reducedSpeedKmh != 0.0;
		json incidentValue = {
			{"id", incident.id},
			{"type", incidentTypeName(incident.type)},
			{"start_seconds", incident.startSeconds},
		};
		if (!isTrackIncident(incident.type) || !incident.target.empty())
			incidentValue["target"] = incident.target;
		// Keep the historical five-field shape byte-for-byte in behavior while
		// allowing reduced-speed incidents to run until the destination, and an
		// end of the run at a station to last to the end of the run.
		if ((!hasReducedSpeed && incident.endAtStation.empty()) || incident.hasEndSeconds || incident.endSeconds != 0.0)
			incidentValue["end_seconds"] = incident.endSeconds;
		if (incident.hasOccurrence || incident.occurrence != 1)
			incidentValue["occurrence"] = incident.occurrence;
		if (hasReducedSpeed)
			incidentValue["reduced_speed_kmh"] = incident.reducedSpeedKmh;
		if (incident.maxSpeedKmh)
			incidentValue["max_speed_kmh"] = *incident.maxSpeedKmh;
		if (incident.terminateAtDestination)
			incidentValue["terminate_at_destination"] = true;
		if (!incident.sections.empty())
			incidentValue["sections"] = incident.sections;
		if (!incident.fromNodeId.empty())
			incidentValue["from_node"] = incident.fromNodeId;
		if (!incident.toNodeId.empty())
			incidentValue["to_node"] = incident.toNodeId;
		if (!incident.endAtStation.empty())
			incidentValue["end_at_station"] = incident.endAtStation;
		value["incidents"].push_back(std::move(incidentValue));
	}
	for (const auto& delay : scenario.entranceDelays) {
		value["entrance_delays"].push_back({
			{"service", delay.serviceId},
			{"occurrence", delay.occurrence},
			{"station", delay.stationId},
			{"delay_seconds", delay.delaySeconds},
		});
	}
	// A scenario without measures keeps the shape that older releases read and write.
	if (!scenario.measures.empty()) {
		json measures = json::array();
		for (const SceneMeasure& measure : scenario.measures) {
			json measureValue = {
				{"id", measure.id},
				{"type", measureTypeName(measure.type)},
				{"service", measure.serviceId},
				{"time_seconds", measure.timeSeconds},
			};
			if (measure.type == MeasureType::ShortTurn || measure.hasOccurrence || measure.occurrence != 1)
				measureValue["occurrence"] = measure.occurrence;
			if (measure.type == MeasureType::ShortTurn) {
				measureValue["station"] = measure.fromStationId;
				measureValue["return_service"] = measure.returnServiceId;
				measureValue["return_occurrence"] = measure.returnOccurrence;
				if (measure.hasTurnaroundSeconds)
					measureValue["turnaround_seconds"] = measure.turnaroundSeconds;
			} else if (!measure.fromStationId.empty()) {
				measureValue["from_station"] = measure.fromStationId;
			}
			measures.push_back(std::move(measureValue));
		}
		value["measures"] = std::move(measures);
	}
	// As for measures, a scenario without timetable switches keeps the shape that older releases read.
	if (!scenario.timetableSwitches.empty()) {
		json switches = json::array();
		for (const SceneTimetableSwitch& timetableSwitch : scenario.timetableSwitches) {
			json switchValue = {
				{"id", timetableSwitch.id},
				{"timetable", timetableSwitch.timetable},
				{"start_seconds", timetableSwitch.startSeconds},
				{"end_seconds", timetableSwitch.endSeconds},
			};
			if (timetableSwitch.announceSeconds && *timetableSwitch.announceSeconds != timetableSwitch.startSeconds)
				switchValue["announce_seconds"] = *timetableSwitch.announceSeconds;
			if (!timetableSwitch.transitions.empty()) {
				json transitions = json::array();
				for (const SceneTimetableTransition& transition : timetableSwitch.transitions) {
					json transitionValue = {
						{"service", transition.serviceId},
						{"occurrence", transition.occurrence},
						{"end_at_station", transition.endAtStation},
					};
					if (!transition.continueAsServiceId.empty())
						transitionValue["continue_as"] = {{"service", transition.continueAsServiceId}, {"occurrence", transition.continueAsOccurrence}};
					transitions.push_back(std::move(transitionValue));
				}
				switchValue["transitions"] = std::move(transitions);
			}
			switches.push_back(std::move(switchValue));
		}
		value["timetable_switches"] = std::move(switches);
	}
	if (scenario.signallingLevel)
		value["signalling_level"] = *scenario.signallingLevel;
	if (!scenario.safetyMarginKind.empty())
		value["safety_margin_kind"] = scenario.safetyMarginKind;
	return value;
}

json encodeScenarios(const SceneModel& scene) {
	json scenarios = json::array();
	if (scene.scenarios.empty()) {
		scenarios.push_back(writeScenarioValue(makeBaselineScenario()));
	} else {
		for (const auto& scenario : scene.scenarios)
			scenarios.push_back(writeScenarioValue(scenario));
	}
	std::string defaultId = scene.defaultScenarioId;
	if (defaultId.empty())
		defaultId = scene.scenarios.empty() ? makeBaselineScenario().id : scene.scenarios.front().id;
	return {{"default_scenario_id", defaultId}, {"scenarios", scenarios}};
}

static void addScenarioDiagnostic(ScenarioLoadResult& result, SceneSeverity severity,
	const std::string& code, const std::string& message, const std::string& path = "") {
	SceneDiagnostic diagnostic;
	diagnostic.severity = severity;
	diagnostic.code = code;
	diagnostic.file = "scenario.json";
	diagnostic.message = message;
	diagnostic.path = path;
	result.diagnostics.push_back(std::move(diagnostic));
}

SceneSaveResult saveScenarioJson(const SceneScenario& scenario, const std::string& filePath) {
	SceneSaveResult result;
	result.wroteAll = writeJsonFileReplacing(result, pathFromUtf8(filePath), writeScenarioValue(scenario));
	return result;
}

ScenarioLoadResult loadScenarioJson(const std::string& filePath) {
	ScenarioLoadResult result;
	std::string content;
	if (!readFileBytes(pathFromUtf8(filePath), content)) {
		addScenarioDiagnostic(result, SceneSeverity::Error, "scene.scenario.file.missing",
			"Cannot open scenario JSON");
		return result;
	}

	json value;
	try {
		value = json::parse(content);
	} catch (const json::parse_error& error) {
		SceneDiagnostic diagnostic = jsonParseDiagnostic("scene.scenario.json.parse", pathFromUtf8(filePath).filename().u8string(),
			"scenario.json", content, error);
		result.diagnostics.push_back(std::move(diagnostic));
		return result;
	}
	if (!value.is_object()) {
		addScenarioDiagnostic(result, SceneSeverity::Error, "scene.scenario.root.type",
			"Scenario JSON root must be an object");
		return result;
	}

	const SceneFieldReader reader("scenario.json", kScenarioFileFieldCodes, result.diagnostics);
	result.scenario = decodeScenarioFile(reader, value);
	return result;
}

json encodePassengers(const std::vector<ScenePassenger>& passengers, const std::vector<ScenePassengerDemandSlice>& demand) {
	json values = json::array();
	for (const auto& passenger : passengers) {
		json value = {{"id", passenger.id}, {"journeys", json::array()}};
		if (passenger.name)
			value["name"] = *passenger.name;
		for (const auto& journey : passenger.journeys) {
			json journeyValue = {
				{"id", journey.id},
				{"origin", journey.originStationId},
				{"destination", journey.destinationStationId},
				{"planned_departure", {
										  {"start_seconds", journey.plannedDepartureStartSeconds},
										  {"end_seconds", journey.plannedDepartureEndSeconds},
									  }},
				{"planned_arrival", {
										{"start_seconds", journey.plannedArrivalStartSeconds},
										{"end_seconds", journey.plannedArrivalEndSeconds},
									}},
				{"legs", json::array()},
			};
			if (!journey.activity.empty())
				journeyValue["activity"] = journey.activity;
			for (const auto& leg : journey.legs) {
				journeyValue["legs"].push_back({
					{"id", leg.id},
					{"origin", leg.originStationId},
					{"destination", leg.destinationStationId},
					{"service", leg.serviceId},
					{"occurrence", leg.occurrence},
				});
			}
			value["journeys"].push_back(journeyValue);
		}
		values.push_back(value);
	}
	json root = {{"passengers", values}};
	if (demand.empty())
		return root;
	json slices = json::array();
	for (const ScenePassengerDemandSlice& slice : demand) {
		json cells = json::array();
		for (const ScenePassengerDemandCell& cell : slice.cells)
			cells.push_back({{"origin", cell.originStationId}, {"destination", cell.destinationStationId}, {"count", cell.count}});
		slices.push_back({{"id", slice.id}, {"start_seconds", slice.startSeconds}, {"end_seconds", slice.endSeconds}, {"cells", cells}});
	}
	root["demand"] = slices;
	return root;
}

json encodeInfrastructure(const SceneModel& scene) {
	json infrastructure = {
		{"tracks", json::array()},
		{"nodes", json::array()},
		{"arcs", json::array()},
		{"blocks", json::array()},
		{"connections", json::array()},
	};
	for (const auto& track : scene.tracks)
		infrastructure["tracks"].push_back({{"id", track.id}});
	for (const auto& node : scene.nodes) {
		infrastructure["nodes"].push_back({
			{"id", node.id},
			{"track", node.trackId},
			{"x_km", node.xKm},
			{"y_km", node.yKm},
		});
	}
	for (const auto& arc : scene.arcs) {
		infrastructure["arcs"].push_back({
			{"id", arc.id},
			{"track", arc.trackId},
			{"from", arc.fromNodeId},
			{"to", arc.toNodeId},
			{"curvature_radius_m", arc.curvatureRadiusM},
			{"gradient_percent", arc.gradientPercent},
			{"speed_limit_ms", arc.speedLimitMs},
		});
	}
	for (const auto& block : scene.blocks) {
		infrastructure["blocks"].push_back({
			{"id", block.id},
			{"track", block.trackId},
			{"length_km", block.lengthKm},
		});
	}
	for (const auto& connection : scene.connections) {
		json value = {
			{"id", connection.id},
			{"from", connection.fromNodeId},
			{"to", connection.toNodeId},
		};
		if (connection.hasSpeedLimit)
			value["speed_limit_ms"] = connection.speedLimitMs;
		infrastructure["connections"].push_back(value);
	}
	return infrastructure;
}

json encodeStations(const SceneModel& scene) {
	json stations = json::array();
	for (const auto& station : scene.stations) {
		json value = {{"id", station.id}, {"name", station.name}, {"platforms", json::array()}};
		if (station.hasPosition)
			value["position_km"] = station.positionKm;
		if (station.hasMinimumDwell)
			value["minimum_dwell_seconds"] = station.minimumDwellSeconds;
		if (!station.minimumDwellReason.empty())
			value["minimum_dwell_reason"] = station.minimumDwellReason;
		if (!station.minimumDwellExceptServices.empty())
			value["minimum_dwell_except_services"] = station.minimumDwellExceptServices;
		if (station.hasArea) {
			value["area_start_km"] = station.areaStartKm;
			value["area_end_km"] = station.areaEndKm;
		}
		for (const auto& platform : station.platforms) {
			json platformValue = {{"id", platform.id}, {"nodes", platform.nodeIds}};
			if (platform.hasLength)
				platformValue["length_m"] = platform.lengthM;
			if (platform.hasWidth)
				platformValue["width_m"] = platform.widthM;
			value["platforms"].push_back(std::move(platformValue));
		}
		stations.push_back(value);
	}
	return {{"stations", stations}};
}

json encodeViews(const SceneModel& scene) {
	json tracks = json::array();
	for (const auto& view : scene.trackViews) {
		json value = {{"track", view.trackId}, {"level", view.level}, {"region", view.region}};
		if (!view.visible)
			value["visible"] = false;
		if (view.doubleSwitch)
			value["double_switch"] = true;
		tracks.push_back(std::move(value));
	}

	json stations = json::array();
	for (const auto& view : scene.stationViews) {
		json regions = json::array();
		for (const auto& region : view.regions)
			regions.push_back({{"id", region.first}, {"position_km", region.second}});
		json value = {
			{"station", view.stationId},
			{"latitude", view.latitude},
			{"longitude", view.longitude},
			{"regions", std::move(regions)},
		};
		if (!view.corridors.empty())
			value["corridors"] = view.corridors;
		stations.push_back(std::move(value));
	}
	return {{"tracks", tracks}, {"stations", stations}};
}

json encodeSceneMetadata(const SceneModel& scene) {
	json metadata = {
		{"schema_version", sceneSchemaVersionToWrite(scene)},
		{"name", scene.name},
		{"saved_with_app_version", EGTRAIN_APP_VERSION},
		{"units", {{"distance", "m"}, {"time", "s"}, {"speed", "m/s"}}},
	};
	if (!scene.description.empty())
		metadata["description"] = scene.description;
	if (!scene.baseTime.empty())
		metadata["base_time"] = scene.baseTime;
	json settings = json::object();
	if (scene.settings.hasDuration)
		settings["duration_seconds"] = scene.settings.durationSeconds;
	if (scene.settings.hasBufferTime)
		settings["buffer_time_seconds"] = scene.settings.bufferTimeSeconds;
	if (scene.settings.hasRecoveryTime)
		settings["recovery_time_percent"] = scene.settings.recoveryTimePercent;
	if (scene.settings.passengerMaxTransfers != kDefaultPassengerMaxTransfers)
		settings["passenger_max_transfers"] = scene.settings.passengerMaxTransfers;
	if (scene.settings.passengerWalkingSecondsPerPlatform != kDefaultPassengerWalkingSeconds)
		settings["passenger_walking_seconds_per_platform"] = scene.settings.passengerWalkingSecondsPerPlatform;
	if (scene.settings.passengerLateThresholdSeconds != kDefaultPassengerLateThresholdSeconds)
		settings["passenger_late_threshold_seconds"] = scene.settings.passengerLateThresholdSeconds;
	if (scene.settings.passengerNoRouteWaitSeconds != kDefaultPassengerNoRouteWaitSeconds)
		settings["passenger_no_route_wait_seconds"] = scene.settings.passengerNoRouteWaitSeconds;
	if (scene.settings.passengerMassKg != kDefaultPassengerMassKg)
		settings["passenger_mass_kg"] = scene.settings.passengerMassKg;
	if (scene.settings.passengerBrakesAdaptToLoad)
		settings["passenger_brakes_adapt_to_load"] = true;
	if (scene.settings.passengerDemandArrivals != kDefaultPassengerDemandArrivals)
		settings["passenger_demand_arrivals"] = scene.settings.passengerDemandArrivals;
	if (scene.settings.passengerPlatformCapacityLimit)
		settings["passenger_platform_capacity_limit"] = true;
	if (scene.settings.passengerHistory != kDefaultPassengerHistory)
		settings["passenger_history"] = scene.settings.passengerHistory;
	if (scene.settings.connectionHoldMaxSeconds != kDefaultConnectionHoldMaxSeconds)
		settings["connection_hold_max_s"] = scene.settings.connectionHoldMaxSeconds;
	if (scene.settings.passengerInVehicleWeight != kDefaultPassengerInVehicleWeight)
		settings["passenger_in_vehicle_weight"] = scene.settings.passengerInVehicleWeight;
	if (scene.settings.passengerWaitingWeight != kDefaultPassengerWaitingWeight)
		settings["passenger_waiting_weight"] = scene.settings.passengerWaitingWeight;
	if (scene.settings.passengerWalkingWeight != kDefaultPassengerWalkingWeight)
		settings["passenger_walking_weight"] = scene.settings.passengerWalkingWeight;
	if (scene.settings.passengerTransferPenaltySeconds != kDefaultPassengerTransferPenaltySeconds)
		settings["passenger_transfer_penalty_seconds"] = scene.settings.passengerTransferPenaltySeconds;
	if (scene.settings.passengerCrowdingWeight != kDefaultPassengerCrowdingWeight)
		settings["passenger_crowding_weight"] = scene.settings.passengerCrowdingWeight;
	if (scene.settings.defaultTurnaroundSeconds != kDefaultTurnaroundSeconds)
		settings["default_turnaround_seconds"] = scene.settings.defaultTurnaroundSeconds;
	if (scene.settings.defaultSplitSeconds != kDefaultSplitSeconds)
		settings["default_split_seconds"] = scene.settings.defaultSplitSeconds;
	if (scene.settings.defaultJoinSeconds != kDefaultJoinSeconds)
		settings["default_join_seconds"] = scene.settings.defaultJoinSeconds;
	if (scene.settings.passengerDwellCoefficients)
		settings["passenger_dwell_coefficients"] = *scene.settings.passengerDwellCoefficients;
	if (scene.settings.passengerPlatformCrowdingThreshold)
		settings["passenger_platform_crowding_threshold"] = *scene.settings.passengerPlatformCrowdingThreshold;
	if (scene.settings.passengerOnboardCrowdingThreshold)
		settings["passenger_onboard_crowding_threshold"] = *scene.settings.passengerOnboardCrowdingThreshold;
	if (scene.settings.passengerCarBoardingThreshold)
		settings["passenger_car_boarding_threshold"] = *scene.settings.passengerCarBoardingThreshold;
	if (scene.settings.virtualCouplingDistanceM != kDefaultVirtualCouplingDistanceM)
		settings["virtual_coupling_distance_m"] = scene.settings.virtualCouplingDistanceM;
	if (scene.settings.virtualCouplingSpeedToleranceMs != kDefaultVirtualCouplingSpeedToleranceMs)
		settings["virtual_coupling_speed_tolerance_ms"] = scene.settings.virtualCouplingSpeedToleranceMs;
	if (scene.settings.endOfAuthorityMarginM != kDefaultEndOfAuthorityMarginM)
		settings["end_of_authority_margin_m"] = scene.settings.endOfAuthorityMarginM;
	if (scene.settings.safetyMarginKind != kDefaultSafetyMarginKind)
		settings["safety_margin_kind"] = scene.settings.safetyMarginKind;
	if (scene.settings.safetyMarginTimeGapSeconds != kDefaultSafetyMarginTimeGapSeconds)
		settings["safety_margin_time_gap_seconds"] = scene.settings.safetyMarginTimeGapSeconds;
	if (scene.settings.safetyMarginDelaySeconds != kDefaultSafetyMarginDelaySeconds)
		settings["safety_margin_delay_seconds"] = scene.settings.safetyMarginDelaySeconds;
	if (scene.settings.safetyMarginCommunicationDelaySeconds != kDefaultSafetyMarginCommunicationDelaySeconds)
		settings["safety_margin_communication_delay_seconds"] = scene.settings.safetyMarginCommunicationDelaySeconds;
	if (scene.settings.safetyMarginControlDelaySeconds != kDefaultSafetyMarginControlDelaySeconds)
		settings["safety_margin_control_delay_seconds"] = scene.settings.safetyMarginControlDelaySeconds;
	if (scene.settings.safetyMarginOdometerErrorM != kDefaultSafetyMarginOdometerErrorM)
		settings["safety_margin_odometer_error_m"] = scene.settings.safetyMarginOdometerErrorM;
	if (scene.settings.safetyMarginOdometerErrorShare != kDefaultSafetyMarginOdometerErrorShare)
		settings["safety_margin_odometer_error_share"] = scene.settings.safetyMarginOdometerErrorShare;
	if (scene.settings.safetyMarginGnssErrorM != kDefaultSafetyMarginGnssErrorM)
		settings["safety_margin_gnss_error_m"] = scene.settings.safetyMarginGnssErrorM;
	if (!scene.settings.virtualCouplingServices.empty())
		settings["virtual_coupling_services"] = scene.settings.virtualCouplingServices;
	if (scene.settings.dwellControl)
		settings["dwell_control"] = true;
	if (scene.settings.dwellControlMinSeconds != kDefaultDwellControlMinSeconds)
		settings["dwell_control_min_s"] = scene.settings.dwellControlMinSeconds;
	if (scene.settings.dwellControlMaxHoldSeconds != kDefaultDwellControlMaxHoldSeconds)
		settings["dwell_control_max_hold_s"] = scene.settings.dwellControlMaxHoldSeconds;
	if (scene.settings.dwellControlHeadwayFraction != kDefaultDwellControlHeadwayFraction)
		settings["dwell_control_headway_fraction"] = scene.settings.dwellControlHeadwayFraction;
	if (scene.settings.dwellControlLateThresholdSeconds != kDefaultDwellControlLateThresholdSeconds)
		settings["dwell_control_late_threshold_s"] = scene.settings.dwellControlLateThresholdSeconds;
	if (!scene.settings.dwellControlServices.empty())
		settings["dwell_control_services"] = scene.settings.dwellControlServices;
	if (!scene.settings.dwellControlStations.empty())
		settings["dwell_control_stations"] = scene.settings.dwellControlStations;
	if (!settings.empty())
		metadata["simulation_settings"] = settings;
	if (!scene.importReport.empty()) {
		metadata["import_report"] = json::array();
		for (const auto& row : scene.importReport) {
			metadata["import_report"].push_back({
				{"category", row.category},
				{"source_file", row.sourceFile},
				{"source_count", row.sourceCount},
				{"converted_count", row.convertedCount},
				{"skipped_count", row.skippedCount},
				{"unresolved_references", row.unresolvedReferences},
			});
		}
	}
	return metadata;
}

json encodeSceneFile(const std::string& name, const SceneModel& scene) {
	if (name == "scene.json")
		return encodeSceneMetadata(scene);
	if (name == "infrastructure.json")
		return encodeInfrastructure(scene);
	if (name == "stations.json")
		return encodeStations(scene);
	if (name == "signalling.json")
		return encodeSignalling(scene);
	if (name == "rolling_stock.json")
		return encodeRollingStock(scene);
	if (name == "services.json")
		return encodeServices(scene);
	if (name == "scenarios.json")
		return encodeScenarios(scene);
	if (name == "views.json")
		return encodeViews(scene);
	if (name == "passengers.json")
		return encodePassengers(scene.passengers, scene.passengerDemand);
	return json::object();
}

static SceneSaveResult writeSceneGeneration(const SceneModel& scene, const fs::path& scenePath) {
	SceneSaveResult result;
	bool wroteAll = true;
	for (const SceneFile& file : kSceneFiles)
		if (sceneFileWritten(file, scene))
			wroteAll = writeJsonFile(result, scenePath, file.name, encodeSceneFile(file.name, scene)) && wroteAll;
	result.wroteAll = wroteAll && !hasErrors(result.diagnostics);
	return result;
}

SceneSaveResult writeSceneFiles(const SceneModel& scene, const fs::path& directory) {
	SceneSaveResult result = writeSceneGeneration(scene, directory);
	if (!result.success())
		return result;
	SceneLoadResult loaded = loadScene(directory.u8string());
	result.diagnostics.insert(result.diagnostics.end(), loaded.diagnostics.begin(), loaded.diagnostics.end());
	if (hasErrors(loaded.diagnostics)) {
		result.wroteAll = false;
		return result;
	}
	result.inputSnapshot = std::move(loaded.inputSnapshot);
	return result;
}

StagedPublishResult publishStagedDirectory(StagedDirectory& staged, const fs::path& destination, const fs::path& backup) {
	StagedPublishResult result;
	if (!backup.empty()) {
		fs::rename(destination, backup, result.error);
		if (result.error) {
			result.step = StagedPublishStep::MoveToBackup;
			return result;
		}
	}
#ifdef _WIN32
	// std::filesystem::rename calls MoveFileExW without MOVEFILE_WRITE_THROUGH.
	if (MoveFileExW(staged.path.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH) == 0)
		result.error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
	fs::rename(staged.path, destination, result.error);
#endif
	if (result.error) {
		result.step = StagedPublishStep::Rename;
		if (!backup.empty())
			fs::rename(backup, destination, result.restoreError);
		return result;
	}
	staged.release();
	// The parent folder holds the new name, and the backup goes only once that is on disk.
	result.syncError = syncToDisk(destination.parent_path().empty() ? fs::path(".") : destination.parent_path(), true);
	if (!backup.empty() && !result.syncError)
		fs::remove_all(backup, result.removeBackupError);
	return result;
}

// Writes the scene into a staging directory next to sceneDir, loads it back, flushes it to disk and renames it into
// place. With keepOtherFiles the staging directory is limited to its owner and takes the files of the previous directory
// that are not scene files; without it the previous directory is replaced with everything in it and the new one keeps
// the default mode of a new directory.
static SceneSaveResult writeSceneDirectory(const SceneModel& scene, const std::string& sceneDir,
	bool keepOtherFiles) {
	SceneSaveResult result;
	const fs::path destination = pathFromUtf8(sceneDir);
	const std::string destinationName = destination.filename().u8string();
	if (destination.empty() || destinationName.empty() || destinationName == "."
		|| destinationName == "..") {
		addWriteError(result, sceneDir, "Case destination must have a name");
		return result;
	}

	const fs::path parent = destination.parent_path().empty() ? fs::path(".")
															  : destination.parent_path();
	std::error_code ec;
	result.writeAttempted = true;
	fs::create_directories(parent, ec);
	if (ec) {
		addWriteError(result, parent.u8string(), "Cannot create the parent folder of the case: " + ec.message());
		return result;
	}
	ec.clear();
	const auto parentStatus = fs::symlink_status(parent, ec);
	if (ec || parentStatus.type() != fs::file_type::directory) {
		addWriteError(result, parent.u8string(), "The parent of the case destination must be a folder");
		return result;
	}

	bool hadDestination = false;
	if (!inspectDestination(destination, hadDestination, result))
		return result;

	StagedDirectory staging;
	ec = createStagedDirectory(parent, destinationName + ".staging-", keepOtherFiles, staging);
	if (ec) {
		addWriteError(result, destination.u8string(), "Cannot create a private case staging directory: " + ec.message());
		return result;
	}
	if (keepOtherFiles && hadDestination && !copyExistingSceneContents(destination, staging.path, result))
		return result;
	const bool stagingAttempted = result.writeAttempted;
	result = writeSceneFiles(scene, staging.path);
	result.writeAttempted = result.writeAttempted || stagingAttempted;
	if (!result.success())
		return result;
	// The snapshot is the result only once the case is published.
	std::string stagedSnapshot;
	stagedSnapshot.swap(result.inputSnapshot);
	fs::path unsynced;
	ec = syncDirectoryTree(staging.path, unsynced);
	if (ec) {
		const fs::path inCase = unsynced.lexically_relative(staging.path);
		const std::string name = inCase == fs::path(".") ? destinationName : inCase.u8string();
		addWriteError(result, name, "Cannot flush " + name + " to disk: " + ec.message());
		result.wroteAll = false;
		return result;
	}

	if (!inspectDestination(destination, hadDestination, result)) {
		result.wroteAll = false;
		return result;
	}

	fs::path backup;
	if (hadDestination) {
		ec = uniqueSiblingPath(parent, destinationName + ".backup-", backup);
		if (ec) {
			addWriteError(result, destination.u8string(), "Cannot choose a backup name for the previous case");
			result.wroteAll = false;
			return result;
		}
	}

	const StagedPublishResult published = publishStagedDirectory(staging, destination, backup);
	if (published.step == StagedPublishStep::MoveToBackup) {
		addWriteError(result, destination.u8string(), "Cannot move the previous version of the case aside: " + published.error.message());
		result.wroteAll = false;
		return result;
	}
	if (published.step == StagedPublishStep::Rename) {
		// When the previous case cannot be moved back, it stays under the backup name, which the first error names.
		if (published.restoreError)
			addWriteError(result, backup.u8string(),
				"The previous case is now in " + backup.u8string()
					+ " and cannot be moved back: " + published.restoreError.message());
		addWriteError(result, destination.u8string(), "Cannot put the saved case in place: " + published.error.message());
		result.wroteAll = false;
		return result;
	}
	if (published.syncError)
		addCleanupWarning(result, backup.empty() ? parent : backup,
			"Cannot flush " + parent.u8string() + " to disk"
				+ (backup.empty() ? std::string() : ", so the previous case stays in " + backup.u8string()) + ": "
				+ published.syncError.message());
	if (published.removeBackupError)
		addCleanupWarning(result, backup,
			"Cannot remove the previous case generation: " + published.removeBackupError.message());

	result.wroteAll = !hasErrors(result.diagnostics);
	if (result.wroteAll)
		result.inputSnapshot = stagedSnapshot;
	return result;
}

SceneSaveResult saveScene(const SceneModel& scene, const std::string& sceneDir) {
	return writeSceneDirectory(scene, sceneDir, true);
}

SceneSaveResult replaceSceneDirectory(const SceneModel& scene, const std::string& sceneDir) {
	return writeSceneDirectory(scene, sceneDir, false);
}
