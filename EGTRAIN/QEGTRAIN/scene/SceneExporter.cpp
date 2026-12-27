#include "scene/SceneExporter.h"
#include "scene/SceneBundle.h"
#include "scene/SceneImporter.h"
#include "scene/SceneModel.h"
#include "scene/SceneValidator.h"
#include "scene/SceneWriter.h"
#include "scene/StagedDirectory.h"
#include "scene/Utf8Path.h"
#include <nlohmann/json.hpp>
#include "scene/SectionInventory.h"
#include "scene/SectionReference.h"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <set>
#include <cmath>
#include <regex>
#include <limits>
#include <cctype>

namespace fs = std::filesystem;

bool SceneExportResult::success() const {
	return wroteAll && !hasErrors(diagnostics);
}

static std::string lowerCopy(std::string value) {
	std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return std::tolower(c); });
	return value;
}

// The importer reads every file of Routes whose name without the extension is "route" and a number, in any case.
static bool isLegacyRouteFile(const fs::path& path) {
	const std::string stem = lowerCopy(path.stem().u8string());
	return stem.size() > 5 && stem.compare(0, 5, "route") == 0
		&& std::all_of(stem.begin() + 5, stem.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

static bool isLegacyTrackFolderName(const std::string& name) {
	return name.size() > 1 && name[0] == 'b'
		&& std::all_of(name.begin() + 1, name.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

/// What the importer accepts as an input of a legacy case.
enum class LegacyInputKind {
	Entry,	///< Any entry, which the importer opens by its name.
	File,	///< A regular file in a folder that the importer lists.
	Folder, ///< A track folder.
	/// The area sidecar, which the publish removes first even when the export writes it again, so that an old sidecar
	/// never decides the areas of new track files.
	Sidecar
};

/// An input of the importer. The folder and the name are in lower case, because the importer finds them in any letter
/// case.
struct LegacyInput {
	LegacyInputKind kind;					  ///< What the importer accepts.
	const char* folder;						  ///< The folder that holds it, relative to the case folder.
	bool (*matches)(const std::string& name); ///< True for the lower-case name of an input.
};

// Everything that importLegacyScene reads. The case folder holds the track folders, Stations.txt and the passenger
// files when TrackLines or Passengers does not. A track folder holds NodiCumPari.txt, ArchiCumPari.txt and
// BlockCumPari.txt. The train data and timetable files are read only through the paths in the train files that
// trainNames.txt lists, and an export writes every file that its train files name, so they are not here.
static const LegacyInput kLegacyInputs[] = {
	{LegacyInputKind::Sidecar, "tracklines", [](const std::string& name) { return name == "egtrainsignallingareas.json"; }},
	{LegacyInputKind::Entry, "",
		[](const std::string& name) {
			return name == "egtraininitialparameters.json" || name == "trainnames.txt" || name == "incidents.txt"
				|| name == "stations.txt";
		}},
	{LegacyInputKind::File, "",
		[](const std::string& name) { return name == "das_frenchcasestudy.csv" || name == "routechoicefc_eq1.csv"; }},
	{LegacyInputKind::Folder, "", isLegacyTrackFolderName},
	{LegacyInputKind::Folder, "tracklines", isLegacyTrackFolderName},
	{LegacyInputKind::Entry, "tracklines",
		[](const std::string& name) {
			return name == "connections.txt" || name == "stations.txt" || name == "areascasestudy.txt";
		}},
	{LegacyInputKind::Entry, "gui",
		[](const std::string& name) {
			return name == "casestudytrackdata.txt" || name == "unusedtracks.txt" || name == "stationscoord.txt"
				|| name == "casestudyroutecorridors.txt" || name == "singletracklimits.txt"
				|| name == "stationboundarysections.txt";
		}},
	{LegacyInputKind::File, "trains",
		[](const std::string& name) { return name != "trainnames.txt" && fs::path(name).extension() == ".txt"; }},
	{LegacyInputKind::File, "routes", [](const std::string& name) { return isLegacyRouteFile(fs::path(name)); }},
	{LegacyInputKind::Entry, "routestowrite", [](const std::string& name) { return name == "routestojoin.txt"; }},
	{LegacyInputKind::File, "passengers",
		[](const std::string& name) { return name == "das_frenchcasestudy.csv" || name == "routechoicefc_eq1.csv"; }},
	{LegacyInputKind::File, "timetable/scenarios_entrance_delays",
		[](const std::string& name) { return std::regex_match(name, std::regex("rollout_[0-9]+\\.txt")); }},
};

/// An export is written to staging and moved to destination when it is complete. Whether a file still has to be written
/// is decided from staging alone, so the export carries its own copy of every file that it writes and the publish
/// replaces the file of the same name in destination.
struct ExportFolders {
	fs::path staging;					///< The folder the export writes.
	fs::path destination;				///< The folder the export is published to.
	std::vector<fs::path> stale;		///< Files of destination that the publish removes.
	std::vector<fs::path> staleFolders; ///< Folders of destination that the publish removes with their contents.

	/// The file at relative in staging, else an empty path. Sets ec when the filesystem cannot tell.
	fs::path existing(const fs::path& relative, std::error_code& ec) const {
		ec.clear();
		const fs::path staged = staging / relative;
		const bool found = fs::exists(staged, ec);
		return found && !ec ? staged : fs::path();
	}

	/// True when existing finds a file at relative.
	bool exists(const fs::path& relative) const {
		std::error_code ec;
		return !existing(relative, ec).empty();
	}
};

// Lists the inputs of the importer that destination holds and that staging does not: the files in stale and the track
// folders in staleFolders. A folder in the place of an input file counts as not written, because a staged file cannot be
// moved over it, and the area sidecar always counts as not written. The publish removes them before it moves the staged
// files in, so the published folder holds no input of an earlier export that this export does not write. Everything
// else in destination stays, also the files in a track folder that the export writes again. Returns false with ec set
// when destination cannot be read.
static bool collectOldInputs(ExportFolders& folders, std::error_code& ec) {
	const auto inLowerCase = [](const fs::directory_entry& entry) { return lowerCopy(entry.path().filename().u8string()); };
	for (const LegacyInput& input : kLegacyInputs) {
		std::vector<fs::path> parents{folders.destination};
		for (const fs::path& component : fs::path(input.folder)) {
			std::vector<fs::path> children;
			for (const fs::path& parent : parents) {
				for (fs::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec)) {
					std::error_code typeEc;
					if (inLowerCase(*it) == component.u8string() && it->is_directory(typeEc))
						children.push_back(it->path());
				}
				if (ec)
					return false;
			}
			parents = std::move(children);
		}
		for (const fs::path& parent : parents) {
			for (fs::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec)) {
				if (!input.matches(inLowerCase(*it)))
					continue;
				std::error_code typeEc;
				const bool folder = it->is_directory(typeEc);
				if ((input.kind == LegacyInputKind::Folder && !folder)
					|| (input.kind == LegacyInputKind::File && !it->is_regular_file(typeEc)))
					continue;
				const bool written = input.kind != LegacyInputKind::Sidecar
					&& fs::exists(folders.staging / it->path().lexically_relative(folders.destination), ec)
					&& folder == (input.kind == LegacyInputKind::Folder);
				if (ec)
					return false;
				if (!written)
					(input.kind == LegacyInputKind::Folder ? folders.staleFolders : folders.stale).push_back(it->path());
			}
			if (ec)
				return false;
		}
	}
	return true;
}

static bool reconstructibleTrackNumber(const std::string& name, int& number) {
	try {
		number = std::stoi(name.substr(1));
		return name.substr(1) == std::to_string(number);
	} catch (const std::exception&) {
		return false;
	}
}

static std::string sanitizeFilename(const std::string& name) {
	std::string res;
	for (char c : name) {
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-') {
			res += c;
		} else {
			res += '_';
		}
	}
	return res;
}

static std::string formatNumber(double val) {
	if (std::floor(val) == val) {
		return std::to_string(static_cast<long long>(val));
	}
	std::ostringstream oss;
	oss.precision(17);
	oss << val;
	return oss.str();
}

static std::unordered_map<std::string, std::string> buildLegacyTrackIds(const SceneModel& scene) {
	std::unordered_set<std::string> used;
	for (const auto& track : scene.tracks) {
		if (track.id.size() > 1 && track.id.front() == 'B'
			&& std::all_of(track.id.begin() + 1, track.id.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
			used.insert(track.id);
	}

	std::unordered_map<std::string, std::string> ids;
	std::size_t fallback = 0;
	for (const auto& track : scene.tracks) {
		std::string id = track.id;
		if (id.size() < 2 || id.front() != 'B'
			|| !std::all_of(id.begin() + 1, id.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
			do id = "B" + std::to_string(fallback++);
			while (used.count(id) != 0);
			used.insert(id);
		}
		ids.emplace(track.id, id);
	}
	return ids;
}

static std::unordered_map<std::string, std::string> buildLegacyBlockIds(const SceneModel& scene,
	const std::unordered_map<std::string, std::string>& trackIds) {
	std::unordered_map<std::string, std::string> ids;
	for (const auto& track : scene.tracks) {
		std::size_t index = 0;
		for (const auto& block : scene.blocks) {
			if (block.trackId == track.id)
				ids.emplace(block.id, std::to_string(index++) + "-" + trackIds.at(track.id));
		}
	}
	return ids;
}

static std::string mapLegacyBlockReference(const std::string& reference,
	const std::unordered_map<std::string, std::string>& blockIds) {
	const auto direct = blockIds.find(reference);
	if (direct != blockIds.end())
		return direct->second;

	std::string mapped;
	std::size_t begin = 0;
	while (begin <= reference.size()) {
		const std::size_t slash = reference.find('/', begin);
		std::string part = reference.substr(begin,
			slash == std::string::npos ? std::string::npos : slash - begin);
		std::size_t idBegin = 0;
		std::size_t idEnd = part.find('@');
		if (!part.empty() && part.front() == '@') {
			idBegin = 1;
			idEnd = part.find('@', 1);
		}
		if (idEnd == std::string::npos)
			idEnd = part.size();
		const auto found = blockIds.find(part.substr(idBegin, idEnd - idBegin));
		if (found != blockIds.end())
			part.replace(idBegin, idEnd - idBegin, found->second);
		if (!mapped.empty())
			mapped += '/';
		mapped += part;
		if (slash == std::string::npos)
			break;
		begin = slash + 1;
	}
	return mapped;
}

// Writes the areas of the scene as the default scenario runs it: with the level of that scenario when it sets one. TXT remains
// compatibility output. Only the versioned sidecar preserves the ids, the order and the bounds of the areas exactly.
static void synthesizeSignallingAreas(const SceneModel& scene, const std::unordered_map<std::string, std::string>& legacyTrackIds,
	const std::string& outDir, SceneExportResult& result) {
	const fs::path trackRoot = pathFromUtf8(outDir) / "TrackLines";
	const fs::path areasFile = trackRoot / "AreasCaseStudy.txt";
	const fs::path sidecar = trackRoot / "EGTRAINSignallingAreas.json";
	const auto writeError = [&](const fs::path& path) {
		SceneDiagnostic diagnostic;
		diagnostic.severity = SceneSeverity::Error;
		diagnostic.code = "scene.export.write";
		diagnostic.message = "Failed to write signalling area assignment";
		diagnostic.file = path.u8string();
		result.diagnostics.push_back(diagnostic);
		result.wroteAll = false;
	};
	nlohmann::json areas = nlohmann::json::array();
	std::ostringstream rows;
	for (const auto& area : scene.signallingAreas) {
		SceneSignallingArea sidecarArea = area;
		std::string trackColumn;
		if (!area.trackId.empty()) {
			sidecarArea.trackId = legacyTrackIds.at(area.trackId);
			trackColumn = "\t" + sidecarArea.trackId.substr(1);
		}
		areas.push_back(encodeSignallingArea(sidecarArea));
		std::string id = area.id;
		std::replace_if(id.begin(), id.end(), [](unsigned char c) { return std::isspace(c) != 0; }, '_');
		rows << id << "\t" << formatNumber(area.startKm) << "\t" << formatNumber(area.endKm) << "\t" << area.level << trackColumn << "\n";
	}
	if (areas.empty()) {
		std::error_code ec;
		fs::remove(areasFile, ec);
		if (ec) {
			writeError(areasFile);
			return;
		}
	} else {
		std::ofstream out(areasFile);
		out << rows.str();
		out.close();
		if (!out) {
			writeError(areasFile);
			return;
		}
	}

	// Do not expose partly written metadata as an authoritative assignment.
	StagedDirectory staging;
	std::error_code ec = createStagedDirectory(trackRoot, ".signalling-areas-", false, staging);
	if (ec) {
		writeError(sidecar);
		return;
	}
	const fs::path temporary = staging.path / sidecar.filename();
	std::ofstream out(temporary);
	out << nlohmann::json({{"format_version", 1}, {"signalling_areas", areas}}).dump(4) << "\n";
	out.close();
	if (out) fs::rename(temporary, sidecar, ec);
	if (!out || ec) writeError(sidecar);
}

// The legacy format has no file for the base time and the simulation settings, so they go in a sidecar with the keys of scene.json.
static void writeInitialParameters(const SceneModel& scene, const std::string& outDir, SceneExportResult& result) {
	SceneModel imported;
	imported.baseTime = scene.baseTime;
	imported.settings = scene.settings;
	// The ids of an import are the labels of the stations and the operating codes of the services, numbered where an earlier service has
	// the same code, so the lists in the settings hold those. A service that the export leaves out keeps its id, for validation to name.
	std::unordered_map<std::string, std::string> stationNames, serviceNames;
	for (const SceneStation& station : scene.stations)
		stationNames.emplace(station.id, sceneStationLabel(station));
	std::unordered_set<std::string> usedNames;
	for (const SceneService& service : scene.services) {
		if (service.standby || sceneServiceIsVariant(service))
			continue;
		const std::string code = service.operatingCode.empty() ? service.id : service.operatingCode;
		std::string name = code;
		for (int suffix = 2; !usedNames.insert(name).second; ++suffix)
			name = code + "_" + std::to_string(suffix);
		serviceNames.emplace(service.id, name);
	}
	const auto rename = [](std::vector<std::string>& ids, const std::unordered_map<std::string, std::string>& names) {
		for (std::string& id : ids)
			if (const auto name = names.find(id); name != names.end())
				id = name->second;
	};
	rename(imported.settings.dwellControlStations, stationNames);
	rename(imported.settings.dwellControlServices, serviceNames);
	rename(imported.settings.virtualCouplingServices, serviceNames);

	const nlohmann::json metadata = encodeSceneMetadata(imported);
	nlohmann::json parameters = {{"format_version", 1}};
	for (const char* key : {"base_time", "simulation_settings"})
		if (metadata.contains(key))
			parameters[key] = metadata[key];

	const fs::path file = pathFromUtf8(outDir) / "EGTRAINInitialParameters.json";
	bool written = true;
	if (parameters.size() == 1) {
		std::error_code ec;
		fs::remove(file, ec);
		written = !ec;
	} else {
		std::ofstream out(file);
		out << parameters.dump(4) << "\n";
		out.close();
		written = static_cast<bool>(out);
	}
	if (!written) {
		SceneDiagnostic diagnostic;
		diagnostic.severity = SceneSeverity::Error;
		diagnostic.code = "scene.export.write";
		diagnostic.message = "Failed to write EGTRAINInitialParameters.json";
		diagnostic.file = file.u8string();
		result.diagnostics.push_back(diagnostic);
		result.wroteAll = false;
	}
}

// The positions (km) of station in Stations.txt, from low to high: those of the nodes of its platforms, or its own when it has none.
static std::vector<double> legacyStationPositions(const SceneModel& scene, const SceneStation& station) {
	std::set<double> positions;
	for (const ScenePlatform& platform : station.platforms)
		for (const SceneNode& node : scene.nodes)
			if (std::find(platform.nodeIds.begin(), platform.nodeIds.end(), node.id) != platform.nodeIds.end())
				positions.insert(node.xKm);
	if (positions.empty() && station.hasPosition && std::isfinite(station.positionKm))
		positions.insert(station.positionKm);
	return {positions.begin(), positions.end()};
}

// The scene with its stations as an import makes them from Stations.txt: a platform for each node at a position of the station, whatever
// the track of the node.
static SceneModel withImportedStations(SceneModel scene) {
	for (SceneStation& station : scene.stations) {
		const std::vector<double> positions = legacyStationPositions(scene, station);
		station.platforms.clear();
		for (const SceneNode& node : scene.nodes)
			if (std::binary_search(positions.begin(), positions.end(), node.xKm)) {
				ScenePlatform platform;
				platform.id = node.id;
				platform.nodeIds = {node.id};
				station.platforms.push_back(std::move(platform));
			}
	}
	return scene;
}

static void synthesizeCanonicalInfrastructure(const SceneModel& scene, const ExportFolders& folders,
	const std::unordered_map<std::string, std::string>& outputTracks, SceneExportResult& result) {
	auto addDiag = [&](SceneSeverity sev, const std::string& code, const std::string& msg, const std::string& file = "") {
		SceneDiagnostic d;
		d.severity = sev;
		d.code = code;
		d.message = msg;
		d.file = file;
		result.diagnostics.push_back(d);
	};

	struct LegacyNode {
		std::string track;
		std::string id;
		double x = 0.0;
		double y = 0.0;
	};

	std::unordered_map<std::string, LegacyNode> nodes;
	const fs::path tracklinesDir = folders.staging / "TrackLines";

	auto numericSuffix = [](const std::string& value, const std::string& marker, const std::string& fallback) {
		const std::size_t pos = value.rfind(marker);
		if (pos == std::string::npos || pos + marker.size() == value.size())
			return fallback;
		std::string suffix = value.substr(pos + marker.size());
		if (std::all_of(suffix.begin(), suffix.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
			return suffix;
		return fallback;
	};

	for (const SceneTrack& track : scene.tracks) {
		const std::string& outputTrack = outputTracks.at(track.id);

		std::unordered_set<std::string> usedNodeIds;
		std::size_t nodeIndex = 0;
		for (const auto& node : scene.nodes) {
			if (node.trackId != track.id)
				continue;
			std::string legacyId = numericSuffix(node.id, ".node.", std::to_string(nodeIndex));
			while (!usedNodeIds.insert(legacyId).second)
				legacyId = std::to_string(++nodeIndex);
			nodes[node.id] = {outputTrack, legacyId, node.xKm, node.yKm};
			++nodeIndex;
		}

		const fs::path trackDir = tracklinesDir / outputTrack;
		std::error_code ec;
		fs::create_directories(trackDir, ec);
		if (ec) {
			addDiag(SceneSeverity::Error, "scene.export.write", "Cannot create the track folder: " + ec.message(),
				trackDir.u8string());
			result.wroteAll = false;
			continue;
		}

		auto writeIfMissing = [&](const char* name, const auto& writer) {
			if (folders.exists(fs::path("TrackLines") / outputTrack / name))
				return;
			const fs::path path = trackDir / name;
			std::ofstream out(path);
			if (!out) {
				addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write the legacy file", path.u8string());
				result.wroteAll = false;
				return;
			}
			writer(out);
		};

		writeIfMissing("NodiCumPari.txt", [&](std::ofstream& out) {
			for (const auto& node : scene.nodes) {
				if (node.trackId != track.id)
					continue;
				const auto found = nodes.find(node.id);
				if (found != nodes.end())
					out << found->second.id << "\t" << formatNumber(found->second.x) << "\t"
						<< formatNumber(found->second.y) << "\n";
			}
		});

		writeIfMissing("ArchiCumPari.txt", [&](std::ofstream& out) {
			std::size_t arcIndex = 0;
			for (const auto& arc : scene.arcs) {
				if (arc.trackId != track.id)
					continue;
				const auto from = nodes.find(arc.fromNodeId);
				const auto to = nodes.find(arc.toNodeId);
				if (from == nodes.end() || to == nodes.end()) {
					addDiag(SceneSeverity::Warning, "scene.export.ref", "Arc refers to an unknown node", arc.id);
					++arcIndex;
					continue;
				}
				out << numericSuffix(arc.id, ".arc.", std::to_string(arcIndex)) << "\t"
					<< from->second.id << "\t" << to->second.id << "\t"
					<< formatNumber(arc.curvatureRadiusM) << "\t" << formatNumber(arc.gradientPercent) << "\t"
					<< formatNumber(arc.speedLimitMs) << "\n";
				++arcIndex;
			}
		});

		writeIfMissing("BlockCumPari.txt", [&](std::ofstream& out) {
			std::size_t blockIndex = 0;
			for (const auto& block : scene.blocks) {
				if (block.trackId != track.id)
					continue;
				out << blockIndex++ << "\t" << formatNumber(block.lengthKm) << "\n";
			}
		});
	}

	auto trackNumber = [](const std::string& track) {
		if (track.size() > 1 && track.front() == 'B'
			&& std::all_of(track.begin() + 1, track.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
			return track.substr(1);
		return track;
	};

	std::error_code ec;
	fs::create_directories(tracklinesDir, ec);
	if (ec) {
		addDiag(SceneSeverity::Error, "scene.export.write", "Failed to create TrackLines directory: " + ec.message(),
			tracklinesDir.u8string());
		result.wroteAll = false;
		return;
	}

	if (!scene.tracks.empty()) {
		const fs::path connectionsFile = tracklinesDir / "Connections.txt";
		if (!folders.exists(fs::path("TrackLines") / "Connections.txt")) {
			std::ofstream out(connectionsFile);
			if (!out) {
				addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write TrackLines/Connections.txt");
				result.wroteAll = false;
			} else {
				for (const auto& connection : scene.connections) {
					const auto from = nodes.find(connection.fromNodeId);
					const auto to = nodes.find(connection.toNodeId);
					if (from == nodes.end() || to == nodes.end()) {
						addDiag(SceneSeverity::Warning, "scene.export.ref", "Connection refers to an unknown node", connection.id);
						continue;
					}
					out << trackNumber(from->second.track) << "\t" << formatNumber(from->second.x) << "\t"
						<< trackNumber(to->second.track) << "\t" << formatNumber(to->second.x);
					if (connection.hasSpeedLimit)
						out << "\t" << formatNumber(connection.speedLimitMs);
					out << "\n";
				}
			}
		}
	}

	if (!scene.stations.empty()) {
		const fs::path stationsFile = tracklinesDir / "Stations.txt";
		if (!folders.exists(fs::path("TrackLines") / "Stations.txt")) {
			std::ofstream out(stationsFile);
			if (!out) {
				addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write TrackLines/Stations.txt");
				result.wroteAll = false;
			} else {
				std::vector<std::pair<double, std::string>> rows;
				for (const auto& station : scene.stations)
					for (const double position : legacyStationPositions(scene, station))
						rows.emplace_back(position, sceneStationLabel(station));
				std::sort(rows.begin(), rows.end());
				for (const auto& [position, name] : rows)
					out << formatNumber(position) << "\t" << name << "\n";
			}
		}
	}
}

static std::string legacyBoundaryToken(const std::string& token) {
	if (token.empty() || (token.front() == '@' && token.back() == '@') || isSwitchTransitionReference(token))
		return token;
	return "@" + token + "@";
}

static bool passengerWindowToken(double start, double end, std::string& token) {
	if (!std::isfinite(start) || !std::isfinite(end) || start < 0.0 || end < start)
		return false;
	const double hourValue = std::floor(start / 3600.0);
	if (hourValue > static_cast<double>(std::numeric_limits<long long>::max()))
		return false;
	const long long hour = static_cast<long long>(hourValue);
	const double hourStart = static_cast<double>(hour) * 3600.0;
	if (start == hourStart && end == start) {
		token = std::to_string(hour);
		return true;
	}
	if (start == hourStart && end == start + 1799.0) {
		token = formatNumber(static_cast<double>(hour) + 0.25);
		return true;
	}
	if (start == hourStart + 1800.0 && end == start + 1799.0) {
		token = formatNumber(static_cast<double>(hour) + 0.75);
		return true;
	}
	return false;
}

static void synthesizeCanonicalCompatibility(const SceneModel& scene, const ExportFolders& folders,
	const std::unordered_map<std::string, int>& routeIndices,
	const std::unordered_map<std::string, std::string>& blockIds, SceneExportResult& result) {
	auto addError = [&](const std::string& code, const std::string& message, const std::string& file = "") {
		SceneDiagnostic d;
		d.severity = SceneSeverity::Error;
		d.code = code;
		d.message = message;
		d.file = file;
		result.diagnostics.push_back(d);
		result.wroteAll = false;
	};
	const auto addUnsupported = [&](const std::string& message, const std::string& file = "") {
		addError("scene.export.unsupported", message, file);
	};
	const auto addWriteError = [&](const std::string& message, const std::string& file = "") {
		addError("scene.export.write", message, file);
	};

	auto writeIfMissing = [&](const fs::path& relative, const auto& writer, bool needed) {
		if (!needed)
			return;
		std::error_code ec;
		if (!folders.existing(relative, ec).empty())
			return;
		if (ec) {
			addWriteError("Cannot check legacy file: " + ec.message(), (folders.destination / relative).u8string());
			return;
		}
		const fs::path path = folders.staging / relative;
		fs::create_directories(path.parent_path(), ec);
		if (ec) {
			addWriteError("Cannot create legacy folder: " + ec.message(), path.parent_path().u8string());
			return;
		}
		std::ofstream out(path);
		if (!out) {
			addWriteError("Cannot write legacy file", path.u8string());
			return;
		}
		writer(out);
	};

	std::vector<std::pair<int, std::string>> corridorRows;
	for (const auto& route : scene.routes) {
		if (!route.hasCorridor)
			continue;
		const auto routeIt = routeIndices.find(route.id);
		if (routeIt == routeIndices.end()) {
			addUnsupported("Route corridor refers to an unexported route: " + route.id, "signalling.json");
			continue;
		}
		if (route.corridor.find_first_of("\r\n\t") != std::string::npos) {
			addUnsupported("Route corridor contains a line or tab delimiter: " + route.id, "signalling.json");
			continue;
		}
		corridorRows.emplace_back(routeIt->second, route.corridor);
	}
	writeIfMissing(fs::path("GUI") / "caseStudyRouteCorridors.txt", [&](std::ofstream& out) {
				for (const auto& row : corridorRows)
					out << row.first << "\t" << row.second << "\n"; }, !corridorRows.empty());

	writeIfMissing(fs::path("GUI") / "singleTrackLimits.txt", [&](std::ofstream& out) {
				for (const auto& restriction : scene.singleTrackRestrictions) {
					out << legacyBoundaryToken(mapLegacyBlockReference(restriction.startBlock, blockIds)) << "\t"
						<< legacyBoundaryToken(mapLegacyBlockReference(restriction.endBlock, blockIds)) << "\t"
						<< mapLegacyBlockReference(restriction.protectedStartBlock, blockIds) << "\t"
						<< mapLegacyBlockReference(restriction.protectedEndBlock, blockIds) << "\n";
				} }, !scene.singleTrackRestrictions.empty());

	writeIfMissing(fs::path("GUI") / "stationBoundarySections.txt", [&](std::ofstream& out) {
				for (const auto& boundary : scene.stationBoundaries) {
					out << legacyBoundaryToken(mapLegacyBlockReference(boundary.entranceBlock, blockIds)) << "\t";
					if (boundary.hasExitBlock)
						out << legacyBoundaryToken(mapLegacyBlockReference(boundary.exitBlock, blockIds));
					out << "\t" << (boundary.direction ? 1 : 0) << "\n";
				} }, !scene.stationBoundaries.empty());

	if (std::any_of(scene.trainUnits.begin(), scene.trainUnits.end(),
			[](const SceneTrainUnit& unit) { return unit.hasPassengerCapacity; })) {
		SceneDiagnostic d;
		d.severity = SceneSeverity::Warning;
		d.code = "scene.export.compatibility";
		d.message = "The legacy input has no passenger capacity for a rolling stock unit, so it was not exported";
		d.file = "rolling_stock.json";
		result.diagnostics.push_back(d);
	}
	if (std::any_of(scene.trainUnits.begin(), scene.trainUnits.end(), [](const SceneTrainUnit& unit) {
			return unit.physical.emergency_deceleration_ms2 || unit.physical.control_delay_seconds;
		})) {
		SceneDiagnostic d;
		d.severity = SceneSeverity::Warning;
		d.code = "scene.export.compatibility";
		d.message = "The legacy input has no emergency deceleration and no control delay for a rolling stock unit, so they were not exported";
		d.file = "rolling_stock.json";
		result.diagnostics.push_back(d);
	}
	if (!scene.passengerDemand.empty()) {
		SceneDiagnostic d;
		d.severity = SceneSeverity::Warning;
		d.code = "scene.export.compatibility";
		d.message = "The legacy input has no passenger demand slices, so they were not exported";
		d.file = "passengers.json";
		result.diagnostics.push_back(d);
	}
	const SceneSimulationSettings& settings = scene.settings;
	if (settings.passengerDwellCoefficients || settings.passengerPlatformCrowdingThreshold
		|| settings.passengerOnboardCrowdingThreshold || settings.passengerCarBoardingThreshold
		|| settings.passengerMaxTransfers != kDefaultPassengerMaxTransfers
		|| settings.passengerWalkingSecondsPerPlatform != kDefaultPassengerWalkingSeconds
		|| settings.passengerLateThresholdSeconds != kDefaultPassengerLateThresholdSeconds
		|| settings.passengerNoRouteWaitSeconds != kDefaultPassengerNoRouteWaitSeconds
		|| settings.passengerMassKg != kDefaultPassengerMassKg || settings.passengerBrakesAdaptToLoad
		|| settings.passengerDemandArrivals != kDefaultPassengerDemandArrivals
		|| settings.passengerPlatformCapacityLimit
		|| settings.passengerHistory != kDefaultPassengerHistory
		|| settings.passengerInVehicleWeight != kDefaultPassengerInVehicleWeight || settings.passengerWaitingWeight != kDefaultPassengerWaitingWeight
		|| settings.passengerWalkingWeight != kDefaultPassengerWalkingWeight
		|| settings.passengerTransferPenaltySeconds != kDefaultPassengerTransferPenaltySeconds
		|| settings.passengerCrowdingWeight != kDefaultPassengerCrowdingWeight
		|| settings.virtualCouplingDistanceM != kDefaultVirtualCouplingDistanceM
		|| settings.virtualCouplingSpeedToleranceMs != kDefaultVirtualCouplingSpeedToleranceMs
		|| settings.endOfAuthorityMarginM != kDefaultEndOfAuthorityMarginM || !settings.virtualCouplingServices.empty()
		|| settings.safetyMarginKind != kDefaultSafetyMarginKind
		|| settings.safetyMarginTimeGapSeconds != kDefaultSafetyMarginTimeGapSeconds
		|| settings.safetyMarginDelaySeconds != kDefaultSafetyMarginDelaySeconds
		|| settings.safetyMarginCommunicationDelaySeconds != kDefaultSafetyMarginCommunicationDelaySeconds
		|| settings.safetyMarginControlDelaySeconds != kDefaultSafetyMarginControlDelaySeconds
		|| settings.safetyMarginOdometerErrorM != kDefaultSafetyMarginOdometerErrorM
		|| settings.safetyMarginOdometerErrorShare != kDefaultSafetyMarginOdometerErrorShare
		|| settings.safetyMarginGnssErrorM != kDefaultSafetyMarginGnssErrorM
		|| settings.dwellControl
		|| settings.dwellControlMinSeconds != kDefaultDwellControlMinSeconds
		|| settings.dwellControlMaxHoldSeconds != kDefaultDwellControlMaxHoldSeconds
		|| settings.dwellControlHeadwayFraction != kDefaultDwellControlHeadwayFraction
		|| settings.dwellControlLateThresholdSeconds != kDefaultDwellControlLateThresholdSeconds
		|| !settings.dwellControlServices.empty() || !settings.dwellControlStations.empty()) {
		SceneDiagnostic d;
		d.severity = SceneSeverity::Warning;
		d.code = "scene.export.compatibility";
		d.message = "The original program ignores the passenger transfer limit, walking time, late threshold, wait with no train, mass on board, demand arrivals, platform capacity limit, passenger history, route choice, dwell model and dwell control settings, "
					"the virtual coupling settings, the margin of the ends of authority and the safety margin in EGTRAINInitialParameters.json and uses its "
					"built-in values; an import reads them back";
		d.file = "scene.json";
		result.diagnostics.push_back(d);
	}
	if (scene.passengers.empty())
		return;
	const fs::path dasPath = fs::path("Passengers") / "DAS_FrenchCaseStudy.csv";
	const fs::path routeChoicePath = fs::path("Passengers") / "RouteChoiceFC_EQ1.csv";
	std::error_code dasEc, routeChoiceEc;
	const bool hasDas = !folders.existing(dasPath, dasEc).empty();
	const bool hasRouteChoice = !folders.existing(routeChoicePath, routeChoiceEc).empty();
	if (dasEc || routeChoiceEc) {
		addWriteError("Cannot check the legacy passenger files",
			(folders.destination / (dasEc ? dasPath : routeChoicePath)).u8string());
		return;
	}
	if (hasDas && hasRouteChoice)
		return;
	if (hasDas != hasRouteChoice) {
		addUnsupported("The export folder holds only one of the two legacy passenger files; this one is missing",
			(folders.destination / (hasDas ? routeChoicePath : dasPath)).u8string());
		return;
	}

	std::unordered_set<std::string> passengerIds;
	std::map<std::pair<std::string, std::string>, std::pair<int, bool>> journeyGroups;
	std::unordered_map<std::string, const SceneService*> servicesById;
	std::unordered_map<std::string, int> operatingCodeCounts;
	for (const auto& service : scene.services) {
		servicesById.emplace(service.id, &service);
		const std::string code = service.operatingCode.empty() ? service.id : service.operatingCode;
		++operatingCodeCounts[code];
	}

	struct DasRow {
		std::vector<std::string> fields;
	};
	struct RouteChoiceRow {
		std::string person;
		std::string destination;
		std::vector<std::string> transfers;
		std::vector<std::string> services;
	};
	std::vector<DasRow> dasRows;
	std::vector<RouteChoiceRow> routeChoiceRows;
	std::size_t maxLegs = 0;
	bool valid = true;
	std::size_t tripNo = 1;
	for (const auto& passenger : scene.passengers) {
		if (passenger.id.empty() || passenger.id.find_first_of(",\r\n") != std::string::npos) {
			addUnsupported("Passenger id cannot be represented in legacy CSV", "passengers.json");
			valid = false;
		}
		if (!passengerIds.insert(passenger.id).second) {
			addUnsupported("Duplicate passenger id cannot be represented in legacy CSV: " + passenger.id, "passengers.json");
			valid = false;
		}
		if (passenger.journeys.empty()) {
			addUnsupported("Passenger has no journeys and cannot be represented in legacy CSV: " + passenger.id, "passengers.json");
			valid = false;
		}
		std::unordered_set<std::string> journeyIds;
		for (const auto& journey : passenger.journeys) {
			const std::string prefix = passenger.id + ":";
			std::string suffix = journey.id.rfind(prefix, 0) == 0 ? journey.id.substr(prefix.size()) : journey.id;
			if (suffix.empty() || suffix.find_first_of(",\r\n") != std::string::npos) {
				addUnsupported("Passenger journey id cannot be represented in legacy CSV: " + journey.id, "passengers.json");
				valid = false;
			}
			if (!journeyIds.insert(journey.id).second) {
				addUnsupported("Duplicate passenger journey id cannot be represented in legacy CSV: " + journey.id, "passengers.json");
				valid = false;
			}

			const std::string origin = sceneStationLabel(scene, journey.originStationId);
			const std::string destination = sceneStationLabel(scene, journey.destinationStationId);
			if (journey.activity.find_first_of(",\r\n") != std::string::npos
				|| origin.find_first_of(",\r\n") != std::string::npos
				|| destination.find_first_of(",\r\n") != std::string::npos) {
				addUnsupported("Passenger CSV field contains a comma or newline: " + journey.id, "passengers.json");
				valid = false;
			}
			std::string arrivalToken;
			std::string departureToken;
			if (!passengerWindowToken(journey.plannedArrivalStartSeconds, journey.plannedArrivalEndSeconds, arrivalToken)) {
				addUnsupported("Journey " + journey.id + ": the arrival window is not an exact hour or a half-hour slot, so the legacy DAS file cannot hold it", "passengers.json");
				valid = false;
			}
			if (!passengerWindowToken(journey.plannedDepartureStartSeconds, journey.plannedDepartureEndSeconds, departureToken)) {
				addUnsupported("Journey " + journey.id + ": the departure window is not an exact hour or a half-hour slot, so the legacy DAS file cannot hold it", "passengers.json");
				valid = false;
			}
			dasRows.push_back({{std::to_string(tripNo++), passenger.id, "1", journey.activity, suffix, journey.activity,
				destination, "", "PT", "TRUE", arrivalToken, "", origin, "", departureToken, "1"}});

			const auto groupKey = std::make_pair(passenger.id, destination);
			auto& group = journeyGroups[groupKey];
			++group.first;
			group.second = group.second || !journey.legs.empty();
			if (journey.legs.empty())
				continue;
			if (journey.legs.size() > maxLegs)
				maxLegs = journey.legs.size();

			RouteChoiceRow routeRow{passenger.id, destination, {}, {}};
			for (std::size_t i = 0; i < journey.legs.size(); ++i) {
				const auto& leg = journey.legs[i];
				if (i > 0 && leg.originStationId != journey.legs[i - 1].destinationStationId) {
					addUnsupported("Passenger legs are not contiguous: " + journey.id, "passengers.json");
					valid = false;
				}
				const std::string legOrigin = sceneStationLabel(scene, leg.originStationId);
				const std::string legDestination = sceneStationLabel(scene, leg.destinationStationId);
				if (legOrigin.find_first_of(",\r\n") != std::string::npos
					|| legDestination.find_first_of(",\r\n") != std::string::npos) {
					addUnsupported("Passenger CSV field contains a comma or newline: " + journey.id, "passengers.json");
					valid = false;
				}
				const auto serviceIt = servicesById.find(leg.serviceId);
				if (serviceIt == servicesById.end()) {
					addUnsupported("Passenger leg references unknown service: " + leg.serviceId, "passengers.json");
					valid = false;
					continue;
				}
				const std::string code = serviceIt->second->operatingCode.empty() ? serviceIt->second->id : serviceIt->second->operatingCode;
				if (code.find_first_of(",\r\n") != std::string::npos || operatingCodeCounts[code] != 1 || leg.occurrence < 1) {
					addUnsupported("Passenger leg on service " + leg.serviceId + ": the operating code must be unique and hold no comma, and the occurrence must be 1 or more", "passengers.json");
					valid = false;
				}
				if (i + 1 < journey.legs.size())
					routeRow.transfers.push_back(legDestination);
				routeRow.services.push_back(code + "-" + std::to_string(leg.occurrence));
			}
			routeChoiceRows.push_back(std::move(routeRow));
		}
	}
	for (const auto& [key, group] : journeyGroups) {
		if (group.first > 1 && group.second) {
			addUnsupported("Passenger " + key.first + " has several journeys to one destination, and the legacy files cannot tell their legs apart", "passengers.json");
			valid = false;
		}
	}
	if (!valid)
		return;
	const std::size_t maxTransfers = maxLegs == 0 ? 0 : maxLegs - 1;

	writeIfMissing(dasPath, [&](std::ofstream& out) {
		out << "trip_id,person_id,tour_no,tour_type,journey_no,activity,stop_location,stop_zone,stop_mode,primary_stop,arrival_time,departure_time,prev_stop_location,prev_stop_zone,prev_stop_departure_time,pid\n";
		for (const auto& row : dasRows) {
			for (std::size_t i = 0; i < row.fields.size(); ++i)
				out << (i == 0 ? "" : ",") << row.fields[i];
			out << "\n";
		} }, true);
	writeIfMissing(routeChoicePath, [&](std::ofstream& out) {
		out << "person_id,destination,nb_transfers";
		for (std::size_t i = 0; i < maxTransfers; ++i)
			out << ",Transfer_N" << (i + 1);
		for (std::size_t i = 0; i < maxLegs; ++i)
			out << ",r_service_lines_id" << (i + 1);
		out << "\n";
		for (const auto& row : routeChoiceRows) {
			out << row.person << "," << row.destination << "," << row.transfers.size();
			for (std::size_t i = 0; i < maxTransfers; ++i)
				out << "," << (i < row.transfers.size() ? row.transfers[i] : "Null");
			for (std::size_t i = 0; i < maxLegs; ++i)
				out << "," << (i < row.services.size() ? row.services[i] : "Null");
			out << "\n";
		} }, true);
}

// The GUI text files hold every field of views.json except a tab, line break or comma inside a name and the double
// switch drawing of a track.
static void writeViewLayout(const SceneModel& scene, const std::unordered_map<std::string, std::string>& legacyTrackIds,
	const std::string& outDir, SceneExportResult& result) {
	auto addDiag = [&](SceneSeverity sev, const std::string& code, const std::string& msg, const std::string& file = "") {
		SceneDiagnostic d;
		d.severity = sev;
		d.code = code;
		d.message = msg;
		d.file = file;
		result.diagnostics.push_back(d);
	};

	std::ostringstream stations, tracks, hidden;
	for (const auto& view : scene.stationViews) {
		const std::string name = sceneStationLabel(scene, view.stationId);
		if (name.find_first_of("\t\r\n") != std::string::npos) {
			addDiag(SceneSeverity::Warning, "scene.export.compatibility",
				"Station " + view.stationId + " has a tab or line break in its name, so its layout was not exported", "views.json");
			continue;
		}
		std::string ids, positions, corridors;
		for (const auto& [id, positionKm] : view.regions) {
			ids += (ids.empty() ? "" : ",") + std::to_string(id);
			positions += (positions.empty() ? "" : ",") + formatNumber(positionKm);
		}
		for (const auto& corridor : view.corridors) {
			if (corridor.empty() || corridor.find_first_of(",\t\r\n") != std::string::npos) {
				addDiag(SceneSeverity::Warning, "scene.export.compatibility",
					"A corridor of station " + view.stationId + " is empty or has a comma, tab or line break, so it was not exported", "views.json");
				continue;
			}
			corridors += (corridors.empty() ? "" : ",") + corridor;
		}
		stations << name << "\t" << formatNumber(view.latitude) << "\t" << formatNumber(view.longitude) << "\t" << ids << "\t" << positions;
		if (!corridors.empty())
			stations << "\t" << corridors;
		stations << "\n";
	}
	int doubleSwitches = 0;
	for (const auto& view : scene.trackViews) {
		const std::string number = legacyTrackIds.at(view.trackId).substr(1);
		tracks << number << "\t" << view.level << "\t" << view.region << "\n";
		if (!view.visible)
			hidden << number << "\n";
		if (view.doubleSwitch)
			++doubleSwitches;
	}
	if (doubleSwitches > 0)
		addDiag(SceneSeverity::Warning, "scene.export.compatibility",
			"GUI/caseStudyTrackData.txt cannot hold the double switch drawing of " + std::to_string(doubleSwitches)
				+ (doubleSwitches == 1 ? " track" : " tracks") + ", so it was not exported",
			"views.json");

	const fs::path gui = pathFromUtf8(outDir) / "GUI";
	std::error_code ec;
	fs::create_directories(gui, ec);
	const auto write = [&](const char* name, const std::ostringstream& text) {
		std::ofstream out(gui / name);
		out << text.str();
		out.close();
		if (!out) {
			addDiag(SceneSeverity::Error, "scene.export.write", std::string("Failed to write GUI/") + name);
			result.wroteAll = false;
		}
	};
	write("StationsCoord.txt", stations);
	write("caseStudyTrackData.txt", tracks);
	if (!hidden.str().empty())
		write("unusedTracks.txt", hidden);
}

static void synthesizeGuiLayout(const SceneModel& scene, const std::unordered_map<std::string, std::string>& legacyTrackIds,
	const ExportFolders& folders, SceneExportResult& result) {
	auto addDiag = [&](SceneSeverity sev, const std::string& code, const std::string& msg, const std::string& file = "") {
		SceneDiagnostic d;
		d.severity = sev;
		d.code = code;
		d.message = msg;
		d.file = file;
		result.diagnostics.push_back(d);
	};

	// the two files describe one layout; a half-generated pair would assign
	// regions that contradict the provided coordinates, so skip on either
	fs::path providedSc = folders.staging / "GUI" / "StationsCoord.txt";
	fs::path providedTd = folders.staging / "GUI" / "caseStudyTrackData.txt";
	if (folders.exists(fs::path("GUI") / "StationsCoord.txt") || folders.exists(fs::path("GUI") / "caseStudyTrackData.txt")) {
		addDiag(SceneSeverity::Info, "scene.export.info", "The GUI layout of the case is used");
		return;
	}
	if (!scene.stationViews.empty() || !scene.trackViews.empty()) {
		writeViewLayout(scene, legacyTrackIds, folders.staging.u8string(), result);
		return;
	}

	std::error_code stationsEc;
	std::ifstream sf(folders.existing(fs::path("TrackLines") / "Stations.txt", stationsEc));
	if (!sf) {
		addDiag(SceneSeverity::Info, "scene.export.info", "No stations, so no GUI layout was generated");
		return;
	}

	struct StationEntry {
		double origX = 0;
		std::string name;
		std::vector<int> regions;
		std::vector<double> regionXs;
		double canonical = 0.0;
	};

	std::vector<StationEntry> stations;
	std::string line;
	while (std::getline(sf, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		if (line.empty()) continue;

		size_t tab = line.find('\t');
		if (tab != std::string::npos) {
			StationEntry se;
			se.origX = std::atof(line.substr(0, tab).c_str());
			se.name = line.substr(tab + 1);
			stations.push_back(se);
		}
	}

	if (stations.empty()) {
		addDiag(SceneSeverity::Info, "scene.export.info", "No stations, so no GUI layout was generated");
		return;
	}

	std::map<int, std::vector<double>> tracklineNodes;
	const fs::path tracklinesDir = folders.staging / "TrackLines";
	std::error_code dirEc;
	if (fs::is_directory(tracklinesDir, dirEc)) {
		std::error_code ec;
		for (const auto& entry : fs::directory_iterator(tracklinesDir, ec)) {
			std::error_code dec;
			if (entry.is_directory(dec) && !dec) {
				std::string dirname = entry.path().filename().u8string();
				if (dirname.size() > 1 && dirname[0] == 'B') {
					int n = -1;
					std::string num = dirname.substr(1);
					if (num.size() <= 6 && std::all_of(num.begin(), num.end(), [](char value) {
							return std::isdigit(static_cast<unsigned char>(value));
						}))
						n = std::stoi(num);
					if (n >= 0) {
						std::error_code nodiEc;
						std::ifstream nf(folders.existing(fs::path("TrackLines") / entry.path().filename() / "NodiCumPari.txt", nodiEc));
						if (nf) {
							std::string nline;
							while (std::getline(nf, nline)) {
								size_t tab1 = nline.find('\t');
								if (tab1 != std::string::npos) {
									size_t tab2 = nline.find('\t', tab1 + 1);
									if (tab2 != std::string::npos) {
										double x = std::atof(nline.substr(tab1 + 1, tab2 - tab1 - 1).c_str());
										tracklineNodes[n].push_back(x);
									}
								}
							}
						}
					}
				}
			}
		}
	}

	if (tracklineNodes.empty()) {
		addDiag(SceneSeverity::Info, "scene.export.info", "No track nodes, so no GUI layout was generated");
		return;
	}

	for (auto& se : stations) {
		for (const auto& [n, nodes] : tracklineNodes) {
			for (double nx : nodes) {
				if (nx == se.origX) { // exact equality
					se.regions.push_back(n);
					se.regionXs.push_back(se.origX);
					break;
				}
			}
		}
		if (se.regions.empty()) {
			addDiag(SceneSeverity::Warning, "scene.export.adjusted", "Station position matches no node of any track", se.name);
		}
	}

	int minR = -1;
	std::vector<int> sortedTracklines;
	for (const auto& [n, nodes] : tracklineNodes) {
		sortedTracklines.push_back(n);
	}
	std::sort(sortedTracklines.begin(), sortedTracklines.end());

	for (int n : sortedTracklines) {
		bool hasBound = false;
		for (const auto& se : stations) {
			if (std::find(se.regions.begin(), se.regions.end(), n) != se.regions.end()) {
				hasBound = true;
				break;
			}
		}
		if (hasBound) {
			minR = n;
			break;
		}
	}

	double minX_R = std::numeric_limits<double>::infinity();
	if (minR != -1) {
		for (const auto& se : stations) {
			if (std::find(se.regions.begin(), se.regions.end(), minR) != se.regions.end()) {
				if (se.origX < minX_R) minX_R = se.origX;
			}
		}
	}

	// anchor the reference-trackline entries first; the cross-reference pass
	// below must only read canonical values that are already final
	for (auto& se : stations) {
		if (minR != -1 && std::find(se.regions.begin(), se.regions.end(), minR) != se.regions.end()) {
			se.canonical = se.origX - minX_R;
		}
	}

	for (auto& se : stations) {
		if (minR != -1 && std::find(se.regions.begin(), se.regions.end(), minR) != se.regions.end()) {
			continue;
		} else if (!se.regions.empty()) {
			bool foundMatch = false;
			if (minR != -1) {
				for (const auto& other : stations) {
					if (other.name == se.name && std::find(other.regions.begin(), other.regions.end(), minR) != other.regions.end()) {
						se.canonical = other.canonical;
						foundMatch = true;
						break;
					}
				}
			}
			if (!foundMatch) {
				int ownMinR = se.regions.front();
				for (int r : se.regions) {
					if (r < ownMinR) ownMinR = r;
				}

				double minX_ownR = std::numeric_limits<double>::infinity();
				for (const auto& other : stations) {
					if (std::find(other.regions.begin(), other.regions.end(), ownMinR) != other.regions.end()) {
						if (other.origX < minX_ownR) minX_ownR = other.origX;
					}
				}
				se.canonical = se.origX - minX_ownR;
				addDiag(SceneSeverity::Info, "scene.export.info", "Station is not on the reference track, so its layout position is measured on its own track", se.name);
			}
		} else {
			se.canonical = 0;
		}
	}

	std::error_code ec;
	fs::create_directories(folders.staging / "GUI", ec);

	std::ofstream sc(providedSc);
	if (sc) {
		for (const auto& se : stations) {
			sc << se.name << "\t1\t" << formatNumber(se.canonical / 100.0) << "\t";
			for (size_t i = 0; i < se.regions.size(); ++i) {
				sc << se.regions[i] << (i + 1 == se.regions.size() ? "" : ",");
			}
			sc << "\t";
			for (size_t i = 0; i < se.regionXs.size(); ++i) {
				sc << formatNumber(se.regionXs[i]) << (i + 1 == se.regionXs.size() ? "" : ",");
			}
			sc << "\n";
		}
	}

	std::ofstream td(providedTd);
	if (td) {
		for (const auto& [n, nodes] : tracklineNodes) {
			td << n << "\t" << n << "\t" << n << "\n";
		}
	}
}

// A reference that an editor leaves empty until it is chosen, such as the target of a new incident or the sections of a
// new single-track restriction. Validation reports it as an unresolved reference without a related id and with the fix
// "Choose the <what>" (DiagnosticBuilder::unresolved in SceneValidator.cpp). The legacy files have no way to leave such a
// reference out, so the export refuses the case. An empty item of a list, such as a route block, has another fix or none,
// so it does not stop the export.
static bool isUnchosenReference(const SceneDiagnostic& diagnostic) {
	return diagnostic.severity == SceneSeverity::Error && diagnostic.code == "scene.ref.unresolved"
		&& diagnostic.relatedId.empty() && diagnostic.suggestedFix.rfind("Choose the ", 0) == 0;
}

// Publishes a complete export. Every staged file and folder is flushed to disk first, so nothing in the destination is
// removed or replaced before what takes its place is on disk. A destination that does not exist becomes the staged
// folder, and publishStagedDirectory flushes its parent folder. Otherwise the stale files and folders are removed, every
// staged file is moved over the file of the same name, so the other files that the export did not write stay, and then
// the destination and every folder in it that gained or lost an entry are flushed. When a move fails, the destination
// keeps the files moved before it. A flush that fails once the export is in place gives a warning.
static bool publishExport(StagedDirectory& staging, const ExportFolders& folders, bool destinationExists,
	SceneExportResult& result) {
	const auto fail = [&](const std::string& message, const fs::path& file, const std::error_code& ec) {
		SceneDiagnostic d;
		d.severity = SceneSeverity::Error;
		d.code = "scene.export.write";
		d.message = message + ": " + ec.message();
		d.file = file.u8string();
		result.diagnostics.push_back(d);
		return false;
	};
	const auto warnUnflushed = [&](const fs::path& folder, const std::error_code& ec) {
		SceneDiagnostic d;
		d.severity = SceneSeverity::Warning;
		d.code = "scene.export.write";
		d.message = "Cannot flush " + folder.u8string() + " to disk: " + ec.message();
		d.file = folder.u8string();
		result.diagnostics.push_back(d);
	};
	fs::path unsynced;
	std::error_code ec = syncDirectoryTree(staging.path, unsynced);
	if (ec) {
		const fs::path relative = unsynced.lexically_relative(staging.path);
		const bool whole = relative == fs::path(".");
		return fail("Cannot flush " + (whole ? folders.destination.filename() : relative).u8string() + " to disk",
			whole ? folders.destination : folders.destination / relative, ec);
	}
	if (!destinationExists) {
		const StagedPublishResult published = publishStagedDirectory(staging, folders.destination, fs::path());
		if (published.step != StagedPublishStep::Published)
			return fail("Cannot move the export into place", folders.destination, published.error);
		if (published.syncError)
			warnUnflushed(folders.destination.parent_path().empty() ? fs::path(".") : folders.destination.parent_path(),
				published.syncError);
		return true;
	}
	std::set<fs::path> changed{folders.destination};
	for (const fs::path& file : folders.stale) {
		fs::remove(file, ec);
		if (ec)
			return fail("Cannot remove the old export file", file, ec);
		changed.insert(file.parent_path());
	}
	for (const fs::path& folder : folders.staleFolders) {
		fs::remove_all(folder, ec);
		if (ec)
			return fail("Cannot remove the old export folder", folder, ec);
		changed.insert(folder.parent_path());
	}
	std::vector<fs::path> entries;
	for (fs::recursive_directory_iterator it(staging.path, ec), end; !ec && it != end; it.increment(ec))
		entries.push_back(it->path());
	if (ec)
		return fail("Cannot read the staged export", folders.destination, ec);
	for (const fs::path& entry : entries) {
		const fs::path target = folders.destination / entry.lexically_relative(staging.path);
		if (fs::is_directory(entry, ec))
			fs::create_directories(target, ec);
		else if (!ec)
			fs::rename(entry, target, ec);
		if (ec)
			return fail("Cannot move the exported file into place", target, ec);
		changed.insert(target.parent_path());
	}
	// Each folder after the folders inside it. Windows flushes no folder.
	for (auto folder = changed.rbegin(); folder != changed.rend(); ++folder) {
		ec = syncToDisk(*folder, true);
		if (ec)
			warnUnflushed(*folder, ec);
	}
	return true;
}

SceneExportResult exportLegacyScene(const std::string& sceneDir, const std::string& outDir) {
	SceneExportResult result;

	auto addDiag = [&](SceneSeverity sev, const std::string& code, const std::string& msg, const std::string& file = "") {
		SceneDiagnostic d;
		d.severity = sev;
		d.code = code;
		d.message = msg;
		d.file = file;
		result.diagnostics.push_back(d);
	};

	const fs::path sceneRoot = pathFromUtf8(sceneDir);
	const fs::path outputDir = pathFromUtf8(outDir);
	const fs::path legacyDir = sceneRoot / "legacy";
	const fs::path sourcePath = comparablePath(sceneRoot), passthroughPath = comparablePath(legacyDir);
	const auto overlapsSource = [&](const fs::path& path) {
		const auto resolved = comparablePath(path);
		return containsPath(sourcePath, resolved) || containsPath(resolved, sourcePath)
			|| containsPath(passthroughPath, resolved) || containsPath(resolved, passthroughPath);
	};
	if (overlapsSource(outputDir)) {
		addDiag(SceneSeverity::Error, "scene.export.path", "The export folder must not be inside the case folder or contain it", outDir);
		return result;
	}
	// A separate destination can still contain a symlink into an original tree.
	// Check before cleanup can follow a recognised TrackLines alias into source files.
	std::error_code pathEc;
	if (fs::exists(outputDir, pathEc)) {
		fs::recursive_directory_iterator entries(outputDir, pathEc), end;
		while (!pathEc && entries != end) {
			if (overlapsSource(entries->path())) {
				addDiag(SceneSeverity::Error, "scene.export.path", "The export folder contains a link into the case folder", entries->path().u8string());
				return result;
			}
			entries.increment(pathEc);
		}
	}
	if (pathEc) {
		addDiag(SceneSeverity::Error, "scene.export.path", "Cannot inspect export destination: " + pathEc.message(), outDir);
		return result;
	}

	const SceneLoadResult loadRes = loadScenePath(sceneDir);
	if (hasErrors(loadRes.diagnostics)) {
		result.diagnostics = loadRes.diagnostics;
		return result;
	}
	// Also include load warnings
	for (const auto& d : loadRes.diagnostics) {
		if (d.severity != SceneSeverity::Error) {
			result.diagnostics.push_back(d);
		}
	}

	// The legacy files describe one run, that of the default scenario, so they get its signalling level and kind of safety margin.
	const std::optional<SceneModel> scenarioScene = sceneAsRunByScenario(loadRes.scene, defaultScenario(loadRes.scene));
	const SceneModel& scene = scenarioScene ? *scenarioScene : loadRes.scene;
	const SceneSectionInventory sectionInventory = buildSceneSectionInventory(scene);
	const auto legacyTrackIds = buildLegacyTrackIds(scene);
	const auto legacyBlockIds = buildLegacyBlockIds(scene, legacyTrackIds);

	// The export is staged next to the destination and published when it is complete. The publish removes the inputs of
	// the importer that the destination holds from an earlier export and this export does not write (collectOldInputs).
	// Never copy a sidecar from legacy passthrough.
	ExportFolders folders;
	folders.destination = outputDir.has_filename() ? outputDir : outputDir.parent_path();
	std::error_code cleanupEc;
	const bool destinationExists = fs::exists(folders.destination, cleanupEc);
	if (cleanupEc) {
		addDiag(SceneSeverity::Error, "scene.export.path", "Cannot inspect export destination: " + cleanupEc.message(), outDir);
		return result;
	}
	// Validate the signalling areas, which the export keeps in a sidecar, and the references that are not chosen yet, but
	// not unrelated legacy export limitations.
	for (const auto& diagnostic : validateRunnableScene(scene)) {
		if ((diagnostic.file == "signalling.json" && diagnostic.path.rfind("signalling_areas", 0) == 0)
			|| isUnchosenReference(diagnostic))
			result.diagnostics.push_back(diagnostic);
	}
	if (hasErrors(result.diagnostics)) return result;

	// Every marked conversion reconstructs numeric track IDs, including unscoped tracks.
	std::unordered_set<int> reconstructedTracks;
	const auto admitTrack = [&](const std::string& name, const std::string& file) {
		int number = 0;
		if (!reconstructibleTrackNumber(name, number) || !reconstructedTracks.insert(number).second) {
			addDiag(SceneSeverity::Error, "scene.export.ref", "Track numbers must be unique whole numbers: " + name, file);
			return false;
		}
		return true;
	};
	for (const auto& track : scene.tracks)
		if (!admitTrack(legacyTrackIds.at(track.id), track.id)) return result;

	// Use the importer's discovery rule again on actual retained/generated output. A track folder that the destination
	// keeps and the export also writes is admitted once.
	const auto admitOutputTracks = [&] {
		reconstructedTracks.clear();
		std::error_code scanEc;
		const auto scan = [&](const fs::path& relative) {
			for (const fs::path& root : {folders.destination / relative, folders.staging / relative}) {
				const bool staged = root == folders.staging / relative;
				fs::directory_iterator entries(root, scanEc), end;
				if (!staged && scanEc == std::errc::no_such_file_or_directory)
					scanEc.clear();
				while (!scanEc && entries != end) {
					const std::string name = entries->path().filename().u8string();
					const fs::path kept = folders.destination / relative / entries->path().filename();
					std::error_code keptEc;
					if (!(staged && fs::exists(kept, keptEc)) && entries->is_directory(scanEc) && name.size() > 1
						&& (name[0] == 'B' || name[0] == 'b')
						&& std::all_of(name.begin() + 1, name.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
						if (!admitTrack(name, kept.u8string())) return false;
					if (!scanEc) entries.increment(scanEc);
				}
				if (scanEc) return false;
			}
			return true;
		};
		if (!scan("TrackLines")) {
			if (scanEc) addDiag(SceneSeverity::Error, "scene.export.ref", "Cannot inspect exported track directories: " + scanEc.message(), outDir);
			return false;
		}
		if (reconstructedTracks.empty() && !scan(fs::path())) {
			if (scanEc) addDiag(SceneSeverity::Error, "scene.export.ref", "Cannot inspect exported track directories: " + scanEc.message(), outDir);
			return false;
		}
		return true;
	};

	std::error_code ec;
	const fs::path parent = folders.destination.parent_path();
	if (!parent.empty())
		fs::create_directories(parent, ec);
	StagedDirectory staging;
	if (!ec)
		ec = createStagedDirectory(parent.empty() ? fs::path(".") : parent,
			"." + folders.destination.filename().u8string() + ".export-", false, staging);
	if (ec) {
		addDiag(SceneSeverity::Error, "scene.export.write", "Cannot create the export folder", outDir);
		return result;
	}
	folders.staging = staging.path;
	const fs::path& writeDir = staging.path;

	result.wroteAll = true;

	for (const char* sub : {"Trains", "TimeTable", "TrainData", "Routes"}) {
		fs::create_directories(writeDir / sub, ec);
		if (ec) {
			addDiag(SceneSeverity::Error, "scene.export.write", std::string("Could not create ") + sub + ": " + ec.message());
			result.wroteAll = false;
			return result;
		}
	}

	// Build route indices. All ids matching route<N> reuse N (round-trip
	// fidelity); all non-conforming ids get sequential indices; a mix would
	// silently rename some routes on re-import, so it is rejected.
	std::unordered_map<std::string, int> routeIndices;
	size_t conforming = 0;
	for (const auto& r : scene.routes) {
		if (r.id.length() > 5 && r.id.substr(0, 5) == "route") {
			std::string numStr = r.id.substr(5);
			if (!numStr.empty() && numStr.length() <= 9 && std::all_of(numStr.begin(), numStr.end(), [](char value) {
					return std::isdigit(static_cast<unsigned char>(value));
				})) {
				routeIndices[r.id] = std::stoi(numStr);
				++conforming;
			}
		}
	}
	if (conforming != scene.routes.size()) {
		if (conforming > 0) {
			addDiag(SceneSeverity::Error, "scene.export.unsupported",
				"Route IDs must all follow the route<N> pattern, or none of them", "signalling.json");
			return result;
		}
		routeIndices.clear();
		int k = 0;
		for (const auto& r : scene.routes) {
			routeIndices[r.id] = k++;
		}
	}

	// Write Routes
	for (const auto& r : scene.routes) {
		int idx = routeIndices[r.id];
		std::string fname = "Route" + std::to_string(idx) + ".txt";
		std::ofstream rf(writeDir / "Routes" / fname);
		if (!rf) {
			addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write route file", fname);
			result.wroteAll = false;
			continue;
		}
		for (const auto& b : r.blocks) {
			const std::string mapped = mapLegacyBlockReference(b, legacyBlockIds);
			if (isSwitchTransitionReference(b)) {
				rf << mapped << "\n";
			} else {
				rf << "@" << mapped << "@\n";
			}
		}
	}

	// Process Services
	const SceneModel imported = withImportedStations(scene);
	std::vector<std::string> trainFiles;
	for (const auto& svc : scene.services) {
		if (svc.standby) {
			addDiag(SceneSeverity::Warning, "scene.export.compatibility",
				"Service " + svc.id + " was skipped: standby services have no legacy form", svc.id);
			continue;
		}
		// The legacy files would run it with the regular timetable all day, also when a timetable switch of the scenario builds it
		// in a window.
		if (sceneServiceIsVariant(svc)) {
			addDiag(SceneSeverity::Warning, "scene.export.compatibility",
				"Service " + svc.id + " was skipped: services of a timetable variant have no legacy form", svc.id);
			continue;
		}
		std::string sId = svc.id;
		std::string sFile = sanitizeFilename(sId);
		if (sFile.empty()) {
			addDiag(SceneSeverity::Error, "scene.export.unsupported", "Service has no ID", sId);
			result.wroteAll = false;
			continue;
		}
		std::string fname = sFile + ".txt";
		int rename = 2;
		while (std::find(trainFiles.begin(), trainFiles.end(), fname) != trainFiles.end()) {
			fname = sFile + "_" + std::to_string(rename++) + ".txt";
		}
		if (fname != sFile + ".txt") {
			addDiag(SceneSeverity::Warning, "scene.export.adjusted",
				"Another service has the same file name, so this one is written as " + fname, svc.id);
		}
		trainFiles.push_back(fname);

		const double entryTime = sceneServiceScheduledEntry(svc);
		if (!svc.hasEntryTime && !svc.stops.empty() && svc.stops.front().hasPlannedDeparture)
			addDiag(SceneSeverity::Warning, "scene.export.compatibility",
				"Trains/" + fname + " cannot start a train at its first stop, so the train of service " + svc.id
					+ " enters at the start of its route at the planned departure of that stop, " + formatNumber(entryTime) + " s",
				svc.id);
		const double headway = svc.hasRepeat ? svc.headwaySeconds : kLegacyNoRepeatHeadwaySeconds;

		auto rIt = routeIndices.find(svc.route);
		if (rIt == routeIndices.end()) {
			addDiag(SceneSeverity::Error, "scene.export.ref", "Service references unknown route " + svc.route, svc.id);
			result.wroteAll = false;
			trainFiles.pop_back();
			continue;
		}
		int rIndex = rIt->second;

		SceneCompositionRuntime composition;
		std::string compositionDiagnostic;
		if (!buildSceneComposition(scene, svc.composition, composition, compositionDiagnostic)) {
			addDiag(SceneSeverity::Error, "scene.export.ref", compositionDiagnostic, svc.id);
			result.wroteAll = false;
			trainFiles.pop_back();
			continue;
		}

		std::string dataPathRel;
		std::string tracPathRel;
		const SceneTrainPhysical& combinedPhysical = composition.physical;
		const std::vector<std::array<double, 5>>& combinedTraction = composition.tractionCurve;

		if (composition.units.size() == 1) {
			const SceneTrainUnit* u = composition.units[0];
			dataPathRel = u->sourceDataFile;
			if (dataPathRel.empty()) {
				dataPathRel = "TrainData/" + u->id + ".txt";
			} else {
				// Keep the basename and put in TrainData/
				dataPathRel = "TrainData/" + pathFromUtf8(dataPathRel).filename().u8string();
			}
			tracPathRel = u->sourceTractionFile;
			if (tracPathRel.empty()) {
				tracPathRel = "TrainData/T_" + u->id + ".txt";
			} else {
				tracPathRel = "TrainData/" + pathFromUtf8(tracPathRel).filename().u8string();
			}
		} else {
			dataPathRel = "TrainData/" + sanitizeFilename(svc.composition) + ".txt";
			tracPathRel = "TrainData/T_" + sanitizeFilename(svc.composition) + ".txt";
		}

		std::string ttPathRel = "TimeTable/" + fname;

		// The timetable names only the station of a stop, so an import finds the platform only where the route reaches a single one.
		const auto route = std::find_if(scene.routes.begin(), scene.routes.end(), [&svc](const SceneRoute& r) { return r.id == svc.route; });
		SceneService named = svc;
		for (SceneStop& stop : named.stops)
			stop.platformId.clear();
		const std::vector<SceneStopResolution> stops =
			resolveSceneServiceStops(imported, named, buildSceneRouteTraversal(imported, *route, sectionInventory));
		const auto lost = std::find_if(stops.begin(), stops.end(),
			[](const SceneStopResolution& stop) { return stop.status == SceneStopResolutionStatus::AmbiguousPlatform; });
		if (lost != stops.end())
			addDiag(SceneSeverity::Warning, "scene.export.compatibility",
				"Service " + svc.id + " loses its platform at " + svc.stops[static_cast<std::size_t>(lost - stops.begin())].stationId
					+ ", where an import finds more than one on its route: the legacy timetable names only the station",
				svc.id);

		// Write unit files if not written
		std::ofstream df(writeDir / pathFromUtf8(dataPathRel));
		if (df) {
			df << formatNumber(combinedPhysical.mass_of_traction_unit_kg) << "\t"
			   << formatNumber(combinedPhysical.mass_of_a_wagon_kg) << "\t"
			   << formatNumber(combinedPhysical.number_of_wagons) << "\t"
			   << formatNumber(combinedPhysical.max_speed_ms) << "\t"
			   << formatNumber(combinedPhysical.max_deceleration_ms2) << "\t"
			   << formatNumber(combinedPhysical.frontal_area_m2) << "\t"
			   << formatNumber(combinedPhysical.resistance_coefficient) << "\t"
			   << formatNumber(combinedPhysical.jerk_ms3) << "\t"
			   << formatNumber(combinedPhysical.length_m) << "\n";
		} else {
			addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write train data file", dataPathRel);
			result.wroteAll = false;
		}

		std::ofstream tf(writeDir / pathFromUtf8(tracPathRel));
		if (tf) {
			for (const auto& row : combinedTraction) {
				tf << formatNumber(row[0]) << "\t"
				   << formatNumber(row[1]) << "\t"
				   << formatNumber(row[2]) << "\t"
				   << formatNumber(row[3]) << "\t"
				   << formatNumber(row[4]) << "\n";
			}
		} else {
			addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write traction data file", tracPathRel);
			result.wroteAll = false;
		}

		std::ofstream ttf(writeDir / pathFromUtf8(ttPathRel));
		if (ttf) {
			for (const auto& stop : svc.stops) {
				// As in Stations.txt. A row ends its words at a space, and an import reads "_" as one.
				std::string name = sceneStationLabel(scene, stop.stationId);
				std::replace_if(name.begin(), name.end(), [](unsigned char c) { return std::isspace(c) != 0; }, '_');
				std::string arr = stop.hasPlannedArrival ? formatNumber(stop.plannedArrivalSeconds) : "-1";
				std::string dep = stop.hasPlannedDeparture ? formatNumber(stop.plannedDepartureSeconds) : "-1";
				// The original program has no minimum dwell of a station, so the stop carries it.
				const auto station = std::find_if(scene.stations.begin(), scene.stations.end(),
					[&stop](const SceneStation& candidate) { return candidate.id == stop.stationId; });
				const double dwell = station == scene.stations.end() ? stop.dwellSeconds : sceneStopDwellSeconds(*station, svc.id, stop);
				ttf << name << "\t" << formatNumber(dwell) << "\t" << arr << "\t" << dep << "\n";
			}
		} else {
			addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write timetable file", ttPathRel);
			result.wroteAll = false;
		}

		std::ofstream trf(writeDir / "Trains" / fname);
		if (trf) {
			trf << (svc.operatingCode.empty() ? svc.id : svc.operatingCode) << "\n"
				<< formatNumber(entryTime) << "\n"
				<< formatNumber(headway) << "\n"
				<< rIndex << "\n"
				<< "/" << dataPathRel << "\n"
				<< "/" << tracPathRel << "\n"
				<< "/" << ttPathRel << "\n";
		} else {
			addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write Trains file", fname);
			result.wroteAll = false;
		}
	}

	// The stream closes at the end of the block: Windows cannot move a staged file that is still open.
	{
		std::ofstream tnf(writeDir / "trainNames.txt");
		if (tnf) {
			for (const auto& tf : trainFiles) {
				tnf << tf << "\n";
			}
		} else {
			addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write trainNames.txt");
			result.wroteAll = false;
		}
	}

	// The legacy files have no dispatching measures, so the run of an export does without them. Nor do they switch timetables: the
	// export runs the regular timetable all day.
	if (const SceneScenario* scenario = defaultScenario(scene)) {
		for (const SceneMeasure& measure : scenario->measures)
			addDiag(SceneSeverity::Warning, "scene.export.compatibility",
				"Measure " + measure.id + " was skipped: the legacy files cannot cancel a service during a run", measure.id);
		for (const SceneTimetableSwitch& timetableSwitch : scenario->timetableSwitches)
			addDiag(SceneSeverity::Warning, "scene.export.compatibility",
				"Timetable switch " + timetableSwitch.id + " was skipped: the legacy files have one timetable", timetableSwitch.id);
	}

	// Nor do they link services, so each train of an export runs alone and holds for no other.
	for (const SceneRollingStockConnection& connection : scene.rollingStockConnections)
		addDiag(SceneSeverity::Warning, "scene.export.compatibility",
			"Rolling stock connection " + connection.id + " was skipped: the legacy files cannot run one train as two services",
			connection.id);
	for (const SceneTransferConnection& connection : scene.transferConnections)
		addDiag(SceneSeverity::Warning, "scene.export.compatibility",
			"Transfer connection " + connection.id + " was skipped: the legacy files cannot hold a train for another", connection.id);

	// Nor do they hold timetable variants, whose services are left out above.
	for (const SceneTimetableVariant& variant : scene.timetables)
		addDiag(SceneSeverity::Warning, "scene.export.compatibility",
			"Timetable variant " + variant.id + " was skipped: the legacy files have one timetable", variant.id);

	const auto& incidents = defaultScenarioIncidents(scene);
	if (!incidents.empty()) {
		std::unordered_set<std::string> routeBlockTokens;
		for (const auto& r : scene.routes) {
			for (const auto& b : r.blocks) {
				routeBlockTokens.insert(b);
			}
		}
		// The services of a timetable variant are not exported, so a breakdown of one matches no service, also when a regular
		// service has its operating code.
		std::unordered_map<std::string, std::string> serviceOperatingCodes;
		for (const auto& svc : scene.services) {
			if (!sceneServiceIsVariant(svc))
				serviceOperatingCodes[svc.id] = svc.operatingCode.empty() ? svc.id : svc.operatingCode;
		}

		std::ofstream inf(writeDir / "Incidents.txt");
		if (inf) {
			for (const auto& inc : incidents) {
				if (inc.type == IncidentType::SpeedRestriction) {
					addDiag(SceneSeverity::Warning, "scene.export.compatibility",
						"Speed restriction " + inc.id + " was skipped because legacy files have no temporary speed restriction", inc.id);
					continue;
				}
				if (inc.type == IncidentType::TrackClosure) {
					const SceneTrackClosureResolution resolution = resolveTrackClosureSections(scene, sectionInventory, inc);
					if (resolution.status != SceneTrackClosureStatus::Resolved) {
						addDiag(SceneSeverity::Warning, "scene.export.compatibility",
							"Track closure " + inc.id + " was skipped: its closed sections could not be resolved for legacy Incidents.txt",
							inc.id);
						continue;
					}
					int exportedCount = 0;
					int skippedCompound = 0;
					for (const std::string& sectionId : resolution.sectionIds) {
						std::string legacyTarget = sectionId;
						const bool wrappedReference = legacyTarget.size() > 2
							&& legacyTarget.front() == '@' && legacyTarget.back() == '@';
						const std::string unwrapped = wrappedReference
							? legacyTarget.substr(1, legacyTarget.size() - 2)
							: std::string();
						bool exactBaseBlock = legacyBlockIds.find(legacyTarget) != legacyBlockIds.end();
						if (!exactBaseBlock && wrappedReference
							&& legacyBlockIds.find(unwrapped) != legacyBlockIds.end()) {
							legacyTarget = unwrapped;
							exactBaseBlock = true;
						}
						if (!exactBaseBlock && legacyTarget.find('/') != std::string::npos) {
							++skippedCompound;
							continue;
						}
						if (!exactBaseBlock && wrappedReference)
							legacyTarget = unwrapped;
						legacyTarget = mapLegacyBlockReference(legacyTarget, legacyBlockIds);
						inf << "signal_failure\t" << legacyTarget << "\t" << formatNumber(inc.startSeconds) << "\t"
							<< formatNumber(inc.endSeconds) << "\n";
						++exportedCount;
					}
					if (exportedCount > 0) {
						std::string note = "Track closure " + inc.id + " was exported as "
							+ std::to_string(exportedCount)
							+ (exportedCount == 1 ? " signal_failure row" : " signal_failure rows")
							+ " in Incidents.txt";
						if (skippedCompound > 0)
							note += " (" + std::to_string(skippedCompound)
								+ (skippedCompound == 1 ? " compound section skipped)" : " compound sections skipped)");
						addDiag(SceneSeverity::Warning, "scene.export.compatibility", note, inc.id);
					} else {
						addDiag(SceneSeverity::Warning, "scene.export.compatibility",
							"Track closure " + inc.id + " was skipped because legacy Incidents.txt cannot target compound sections",
							inc.id);
					}
					continue;
				}
				if (inc.type == IncidentType::TrainBreakdown
					&& (inc.hasOccurrence || inc.occurrence != 1
						|| inc.hasReducedSpeed || inc.reducedSpeedKmh != 0.0
						|| inc.terminateAtDestination || !inc.endAtStation.empty()
						|| (!inc.hasEndSeconds && inc.endSeconds == 0.0))) {
					addDiag(SceneSeverity::Warning, "scene.export.compatibility",
						"Breakdown " + inc.id + " was skipped: Incidents.txt cannot hold a single-occurrence target, a reduced speed, Terminate at destination, an end of the run at a station or a missing end time",
						inc.id);
					continue;
				}
				std::string target = inc.target;
				if (inc.type == IncidentType::SignalFailure) {
					const auto signal = std::find_if(scene.signals.begin(), scene.signals.end(),
						[&inc](const SceneSignal& candidate) { return candidate.id == inc.target; });
					if (signal != scene.signals.end() && sectionInventory.resolve(inc.target) != nullptr) {
						addDiag(SceneSeverity::Error, "scene.ref.ambiguous",
							"Signal failure target matches both a signal and a section", inc.id);
						continue;
					}
					if (signal != scene.signals.end() && !signal->protectedSection.empty())
						target = signal->protectedSection;
					const bool wrappedReference = target.size() > 2
						&& target.front() == '@' && target.back() == '@';
					const std::string unwrapped = wrappedReference
						? target.substr(1, target.size() - 2)
						: std::string();
					bool exactBaseBlock = legacyBlockIds.find(target) != legacyBlockIds.end();
					if (!exactBaseBlock && wrappedReference) {
						if (legacyBlockIds.find(unwrapped) != legacyBlockIds.end()) {
							target = unwrapped;
							exactBaseBlock = true;
						}
					}
					if (!exactBaseBlock && target.find('/') != std::string::npos) {
						addDiag(SceneSeverity::Warning, "scene.export.compatibility",
							"Signal failure " + inc.id + " was skipped because legacy incidents cannot target compound sections",
							inc.id);
						continue;
					}
					if (!exactBaseBlock && wrappedReference)
						target = unwrapped;
					const bool routeContainsTarget = routeBlockTokens.find(target) != routeBlockTokens.end()
						|| routeBlockTokens.find("@" + target + "@") != routeBlockTokens.end();
					if (!routeContainsTarget)
						addDiag(SceneSeverity::Warning, "scene.export.adjusted",
							"Signal failure target " + target + " matches no route block so the failure will have no effect", inc.id);
					target = mapLegacyBlockReference(target, legacyBlockIds);
				} else if (inc.type == IncidentType::TrainBreakdown) {
					const auto service = serviceOperatingCodes.find(inc.target);
					if (service == serviceOperatingCodes.end()) {
						addDiag(SceneSeverity::Warning, "scene.export.adjusted",
							"Service id " + inc.target + " matches no service so the breakdown will have no effect", inc.id);
					} else {
						target = service->second;
					}
				}
				inf << incidentTypeName(inc.type) << "\t" << target << "\t" << formatNumber(inc.startSeconds) << "\t" << formatNumber(inc.endSeconds) << "\n";
			}
		} else {
			addDiag(SceneSeverity::Error, "scene.export.write", "Failed to write Incidents.txt");
			result.wroteAll = false;
		}
	}

	// Manual recursive walk copying legacy/
	if (!fs::exists(legacyDir) || !fs::is_directory(legacyDir)) {
		addDiag(SceneSeverity::Info, "scene.export.info", "The legacy files were generated from the case, because it holds no original legacy files");
	} else {
		auto copyLegacyFile = [&](const fs::path& srcPath) {
			std::string relStr = srcPath.lexically_relative(legacyDir).u8string();
			std::replace(relStr.begin(), relStr.end(), '\\', '/');

			// Apply casing fixes on top-level folder names
			size_t slashPos = relStr.find('/');
			if (slashPos != std::string::npos) {
				std::string top = relStr.substr(0, slashPos);
				const std::string topLower = lowerCopy(top);
				if (topLower == "tracklines")
					top = "TrackLines";
				else if (topLower == "timetable")
					top = "TimeTable";
				relStr = top + relStr.substr(slashPos);
			} else {
				const std::string topLower = lowerCopy(relStr);
				if (topLower == "tracklines")
					relStr = "TrackLines";
				else if (topLower == "timetable")
					relStr = "TimeTable";
			}

			if (lowerCopy(relStr) == "tracklines/egtrainsignallingareas.json" || lowerCopy(relStr) == "egtraininitialparameters.json"
				|| (scene.signallingAreas.empty() && lowerCopy(relStr) == "tracklines/areascasestudy.txt")) return;

			const fs::path relative = pathFromUtf8(relStr);
			const fs::path dstPath = writeDir / relative;
			std::error_code cpec;
			if (folders.existing(relative, cpec).empty()) {
				fs::create_directories(dstPath.parent_path(), cpec);
				fs::copy_file(srcPath, dstPath, fs::copy_options::overwrite_existing, cpec);
				if (cpec) {
					addDiag(SceneSeverity::Error, "scene.export.write", "Failed to copy legacy file " + relStr + ": " + cpec.message());
					result.wroteAll = false;
				}
			}
		};

		fs::recursive_directory_iterator it(legacyDir, ec), endIt;
		while (!ec && it != endIt) {
			if (it->is_regular_file(ec) && !ec) {
				copyLegacyFile(it->path());
			}
			it.increment(ec);
		}
		if (ec) {
			addDiag(SceneSeverity::Error, "scene.export.write", "Failed while walking legacy data: " + ec.message());
			result.wroteAll = false;
		}
	}

	synthesizeCanonicalInfrastructure(scene, folders, legacyTrackIds, result);
	synthesizeCanonicalCompatibility(scene, folders, routeIndices, legacyBlockIds, result);

	const std::string stagedDir = writeDir.u8string();
	if (result.success()) {
		synthesizeGuiLayout(scene, legacyTrackIds, folders, result);
		writeInitialParameters(scene, stagedDir, result);
		if (result.success() && admitOutputTracks()) synthesizeSignallingAreas(scene, legacyTrackIds, stagedDir, result);
	}

	// A diagnostic names a file where the export publishes it, not where it was staged.
	for (SceneDiagnostic& diagnostic : result.diagnostics)
		if (diagnostic.file.compare(0, stagedDir.size(), stagedDir) == 0)
			diagnostic.file = folders.destination.u8string() + diagnostic.file.substr(stagedDir.size());
	if (result.success() && destinationExists && !collectOldInputs(folders, cleanupEc))
		addDiag(SceneSeverity::Error, "scene.export.path", "Cannot inspect export destination: " + cleanupEc.message(), outDir);
	if (result.success() && !publishExport(staging, folders, destinationExists, result))
		result.wroteAll = false;
	return result;
}
