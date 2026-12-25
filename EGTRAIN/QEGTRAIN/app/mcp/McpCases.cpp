#include "app/mcp/McpCases.h"

#include "app/mcp/McpResults.h"
#include "app/mcp/McpServer.h"
#include "scene/SceneBundle.h"
#include "scene/SceneCompatibility.h"
#include "scene/SceneValidator.h"
#include "scene/SceneWriter.h"
#include "scene/SignallingLevelNames.h"
#include "scene/StagedDirectory.h"
#include "scene/Utf8Path.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <utility>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
// The most names of what a list or an object holds in the message about a step that it does not have.
constexpr std::size_t kMostNames = 20;
// The most characters of a text in the outline of a value that is too large for a page.
constexpr std::size_t kMostTextCharacters = 200;
// The most characters in the name of a copy.
constexpr std::size_t kMostNameCharacters = 64;

// The folders in folder that hold a case, by name. A name with a leading dot is a copy in the making.
std::map<std::string, fs::path> caseFolders(const fs::path& folder) {
	std::map<std::string, fs::path> cases;
	std::error_code ec;
	for (fs::directory_iterator entry(folder, ec), end; !ec && entry != end; entry.increment(ec)) {
		const std::string name = entry->path().filename().u8string();
		std::error_code missing;
		if (name.front() != '.' && fs::is_regular_file(entry->path() / "scene.json", missing))
			cases[name] = entry->path();
	}
	return cases;
}

// The entry of a case in the list, from its scene.json.
json listEntry(const std::string& name, const fs::path& folder, const char* kind) {
	json entry = {{"case", name}, {"kind", kind}};
	std::string text;
	readFileBytes(folder / "scene.json", text);
	const json metadata = json::parse(text, nullptr, false);
	if (!metadata.is_object()) {
		entry["problem"] = "scene.json cannot be read. validate_case says why.";
		return entry;
	}
	for (const char* const key : {"name", "description", "base_time"})
		entry[key] = metadata.value(key, json());
	const auto settings = metadata.find("simulation_settings");
	entry["duration_seconds"] = settings != metadata.end() && settings->is_object() ? settings->value("duration_seconds", json()) : json();
	return entry;
}

// What value is, for a client that can read it on its own: "a list of 3 items". A short text or a number is itself.
json outlineOf(const json& value) {
	if (value.is_array())
		return "a list of " + std::to_string(value.size()) + " items";
	if (value.is_object())
		return "an object with " + std::to_string(value.size()) + " members";
	return value.is_string() && value.get_ref<const std::string&>().size() > kMostTextCharacters ? json("a long text") : value;
}

// The number of characters of value as JSON. The text of a diagnostic can hold bytes of a damaged file that are not UTF-8.
std::size_t charactersOf(const json& value) {
	return value.dump(-1, ' ', false, json::error_handler_t::replace).size();
}

// Value itself, or when that is too large for a page, an object that says what its parts are.
json fitting(const json& value) {
	if (!value.is_structured() || charactersOf(value) <= kMcpPageCharacters)
		return value;
	json parts = json::object();
	for (const auto& part : value.items())
		parts[part.key()] = outlineOf(part.value());
	return {{"too_large", true}, {"parts", std::move(parts)}};
}

// Puts list under key in result, or its first items when it does not fit in a page. The number of the others is under the same key with
// _left_out after it.
void addList(json& result, const std::string& key, const json& list) {
	json page = pageOf(key, list, 0, kMcpPageItems);
	result[key + "_left_out"] = list.size() - page[key].size();
	result[key] = std::move(page[key]);
}

// The steps of a JSON Pointer.
std::vector<std::string> stepsOf(const std::string& pointer) {
	std::vector<std::string> steps;
	try {
		for (json::json_pointer rest(pointer); !rest.empty(); rest.pop_back())
			steps.push_back(rest.back());
	} catch (const json::exception&) {
		throw McpToolError("\"" + pointer + "\" is not a JSON Pointer. Write a / before each step, as in /services/0/stops, and ~1 for a / and ~0 for a ~ in a step.");
	}
	std::reverse(steps.begin(), steps.end());
	return steps;
}

// The position of the item of list with the id step, or else of the item at the position step. The size of list for none. An id can
// be a number, such as that of a region in views.json.
std::size_t positionOf(const json& list, const std::string& step) {
	const auto named = std::find_if(list.begin(), list.end(), [&step](const json& item) {
		const auto id = item.find("id");
		return id != item.end() && (id->is_string() ? *id == json(step) : id->dump() == step);
	});
	if (named != list.end())
		return static_cast<std::size_t>(std::distance(list.begin(), named));
	const bool position = !step.empty() && step.size() <= 9 && step.find_first_not_of("0123456789") == std::string::npos;
	return position ? std::min<std::size_t>(std::stoul(step), list.size()) : list.size();
}

// The error for a step that value, at place in file, does not have. It names what is there.
McpToolError missingStep(const std::string& file, const std::string& place, const std::string& step, const json& value) {
	std::vector<std::string> names;
	if (value.is_object()) {
		for (const auto& member : value.items())
			names.push_back(member.key());
	} else if (value.is_array()) {
		for (const json& item : value)
			if (item.is_object() && item.contains("id"))
				names.push_back(item.at("id").dump());
	}
	std::string there = value.is_object() ? "an object" : value.is_array() ? "a list of " + std::to_string(value.size()) + " items"
																		   : "the value " + value.dump().substr(0, kMostNameCharacters);
	for (std::size_t i = 0; i < std::min(names.size(), kMostNames); ++i)
		there += (i == 0 ? " with " : ", ") + names[i];
	if (names.size() > kMostNames)
		there += " and " + std::to_string(names.size() - kMostNames) + " more";
	return McpToolError(file + " has no \"" + step + "\" in \"" + place + "\". There is " + there + ".");
}

// The part of document, the content of file, to which the first count steps lead.
json& partOf(json& document, const std::vector<std::string>& steps, std::size_t count, const std::string& file) {
	json* part = &document;
	std::string place;
	for (std::size_t i = 0; i < count; ++i) {
		const std::string& step = steps[i];
		if (part->is_array()) {
			const std::size_t position = positionOf(*part, step);
			if (position == part->size())
				throw missingStep(file, place, step, *part);
			part = &(*part)[position];
		} else {
			const auto member = part->find(step);
			if (member == part->end())
				throw missingStep(file, place, step, *part);
			part = &*member;
		}
		place += "/" + step;
	}
	return *part;
}

// Applies one change of copy_case to document, the content of the file that the change names.
void applyChange(json& document, const json& change) {
	const std::string file = change.at("file").get<std::string>();
	const std::vector<std::string> steps = stepsOf(change.at("path").get<std::string>());
	const bool removes = change.value("remove", false);
	if (removes == change.contains("value"))
		throw McpToolError("Give either a value or \"remove\": true.");
	if (steps.empty()) {
		if (removes)
			throw McpToolError("A file cannot be removed. Give a path in it.");
		document = change.at("value");
		return;
	}
	const std::string& last = steps.back();
	json& parent = partOf(document, steps, steps.size() - 1, file);
	if (parent.is_array() && last == "-" && !removes) {
		parent.push_back(change.at("value"));
		return;
	}
	if (parent.is_object() && !removes) {
		parent[last] = change.at("value");
		return;
	}
	// Every other change needs the item or member to be there.
	json& part = partOf(document, steps, steps.size(), file);
	if (!removes)
		part = change.at("value");
	else if (parent.is_array())
		parent.erase(positionOf(parent, last));
	else
		parent.erase(last);
}

// Throws when name cannot be the name of a copy.
void checkCopyName(const std::string& name) {
	const bool allowed = !name.empty() && name.size() <= kMostNameCharacters && name.front() != '.'
		&& name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_.") == std::string::npos;
	// The output folder of a run follows the name, and Windows does not take each name.
	if (!allowed || sceneOutputDirectoryComponent(name) != name)
		throw McpToolError("\"" + name + "\" cannot be the name of a copy. Use at most " + std::to_string(kMostNameCharacters)
			+ " letters without accents, digits, spaces, -, _ and ., without a dot at the start, a dot or space at the end, or a device name of Windows such as CON.");
}

// Adds what the checks before a run of scenario find in opened. Throws when the case has no scenario with this id.
void addRunChecks(McpCase& opened, const std::string& scenario = {}, std::optional<double> duration = std::nullopt) {
	const std::string missing = sceneMissingScenarioMessage(opened.scene, scenario);
	if (!missing.empty())
		throw McpToolError(missing);
	const std::vector<SceneDiagnostic> found = validateRunnableScene(opened.scene, {}, duration);
	opened.diagnostics.insert(opened.diagnostics.end(), found.begin(), found.end());
}

// The keys and items of the changed files that the written copy does not have.
json keysNotWritten(const std::map<std::string, json>& files, const std::set<std::string>& changed, const SceneModel& written) {
	json keys = json::array();
	for (const std::string& file : changed)
		for (const json& step : json::diff(files.at(file), encodeSceneFile(file, written)))
			if (step.at("op") == "remove")
				keys.push_back(file + step.at("path").get<std::string>());
	return keys;
}
} // namespace

json pageOf(const std::string& key, const json& list, std::size_t offset, std::size_t limit) {
	json items = json::array();
	std::size_t characters = 0;
	std::size_t next = std::min(offset, list.size());
	for (; next < list.size() && items.size() < limit; ++next) {
		json item = fitting(list[next]);
		characters += charactersOf(item);
		if (!items.empty() && characters > kMcpPageCharacters)
			break;
		items.push_back(std::move(item));
	}
	return {{"offset", offset}, {"total", list.size()}, {key, std::move(items)}, {"next_offset", next < list.size() ? json(next) : json()}};
}

json diagnosticsResult(const std::vector<SceneDiagnostic>& diagnostics) {
	const SceneDiagnosticCounts counts = countDiagnostics(diagnostics);
	json list = json::array();
	for (const SceneSeverity severity : {SceneSeverity::Error, SceneSeverity::Warning, SceneSeverity::Info}) {
		for (const SceneDiagnostic& diagnostic : diagnostics) {
			if (diagnostic.severity != severity)
				continue;
			json entry = {{"severity", severityLabel(severity)}, {"code", diagnostic.code}, {"message", diagnostic.message}};
			const std::pair<const char*, std::string> details[] = {{"file", diagnostic.file}, {"item", itemLabel(diagnostic)}, {"place", diagnostic.path}, {"suggested_fix", diagnostic.suggestedFix}};
			for (const auto& detail : details)
				if (!detail.second.empty())
					entry[detail.first] = detail.second;
			list.push_back(std::move(entry));
		}
	}
	json result = {{"errors", counts.errors}, {"warnings", counts.warnings}, {"can_run", counts.errors == 0}};
	addList(result, "diagnostics", list);
	return result;
}

McpCases::McpCases(fs::path copies, fs::path bundled) : m_copies(std::move(copies)), m_bundled(std::move(bundled)) {}

json McpCases::list() const {
	const std::map<std::string, fs::path> copies = caseFolders(m_copies);
	json cases = json::array();
	for (const auto& bundled : caseFolders(m_bundled))
		if (copies.count(bundled.first) == 0)
			cases.push_back(listEntry(bundled.first, bundled.second, "bundled"));
	for (const auto& copy : copies)
		cases.push_back(listEntry(copy.first, copy.second, "copy"));
	json result = json::object();
	addList(result, "cases", cases);
	return result;
}

fs::path McpCases::find(const std::string& name) const {
	fs::path path = pathFromUtf8(name);
	if (path.is_absolute()) {
		std::error_code ec;
		if (!fs::exists(path, ec))
			throw McpToolError("There is no case at " + name + ".");
		return path;
	}
	for (const fs::path& folder : {m_copies, m_bundled}) {
		const std::map<std::string, fs::path> cases = caseFolders(folder);
		const auto found = cases.find(name);
		if (found != cases.end())
			return found->second;
	}
	throw McpToolError("There is no case \"" + name + "\". Give the name of a case that list_cases gives, or the absolute path of a case folder or .egscene file.");
}

McpCase McpCases::load(const std::string& name) const {
	McpCase loaded;
	loaded.path = find(name);
	const std::string path = loaded.path.u8string();
	// The same steps as a start without a window.
	const SceneCompatibilityProbeResult compatibility = probeSceneCompatibility(path);
	if (isRejectedForVersion(compatibility)) {
		loaded.diagnostics = compatibility.diagnostics;
		return loaded;
	}
	SceneLoadResult result = loadScenePath(path);
	loaded.scene = std::move(result.scene);
	loaded.diagnostics = std::move(result.diagnostics);
	return loaded;
}

McpCase McpCases::open(const std::string& name) const {
	McpCase loaded = load(name);
	if (hasErrors(loaded.diagnostics))
		throw McpToolError("The case " + name + " does not load.", diagnosticsResult(loaded.diagnostics));
	return loaded;
}

json McpCases::describe(const std::string& name) const {
	McpCase opened = open(name);
	addRunChecks(opened);
	const SceneModel& scene = opened.scene;
	const json metadata = encodeSceneFile("scene.json", scene);
	json result = {{"case", name}, {"path", opened.path.u8string()}, {"name", scene.name}, {"description", scene.description},
		{"base_time", scene.baseTime}, {"simulation_settings", metadata.value("simulation_settings", json::object())}};

	json files = json::object();
	for (const SceneFile& file : kSceneFiles) {
		const json content = encodeSceneFile(file.name, scene);
		for (const auto& list : content.items())
			if (list.value().is_array())
				files[file.name][list.key()] = list.value().size();
	}
	result["files"] = std::move(files);

	std::map<int, json> areas;
	for (const SceneSignallingArea& area : scene.signallingAreas)
		areas[area.level].push_back(area.id);
	json levels = json::array();
	for (const auto& level : areas)
		levels.push_back({{"level", level.first}, {"name", signallingLevelName(level.first)}, {"areas", level.second}});
	result["signalling_levels"] = std::move(levels);

	json stations = json::array();
	for (const SceneStation& station : scene.stations)
		stations.push_back({{"id", station.id}, {"name", sceneStationLabel(station)}});
	addList(result, "stations", stations);

	json services = json::array();
	for (const SceneService& service : scene.services) {
		json entry = {{"id", service.id}, {"first_departure_seconds", sceneServiceFirstDeparture(service)},
			{"headway_seconds", service.hasRepeat ? json(service.headwaySeconds) : json()},
			{"occurrences", sceneServiceOccurrenceCount(service, scene.settings.durationSeconds)},
			{"first_station", service.stops.empty() ? json() : json(service.stops.front().stationId)},
			{"last_station", service.stops.empty() ? json() : json(service.stops.back().stationId)}};
		if (sceneServiceIsVariant(service))
			entry["timetable"] = service.timetable;
		services.push_back(std::move(entry));
	}
	addList(result, "services", services);

	const SceneScenario* const ranByDefault = defaultScenario(scene);
	json scenarios = json::array();
	for (const SceneScenario& scenario : scene.scenarios) {
		json entry = {{"id", scenario.id}, {"name", scenario.name}, {"default", &scenario == ranByDefault},
			{"incidents", scenario.incidents.size()}, {"entrance_delays", scenario.entranceDelays.size()},
			{"measures", scenario.measures.size()}, {"timetable_switches", scenario.timetableSwitches.size()}};
		if (scenario.signallingLevel)
			entry["signalling_level"] = *scenario.signallingLevel;
		if (!scenario.safetyMarginKind.empty())
			entry["safety_margin_kind"] = scenario.safetyMarginKind;
		scenarios.push_back(std::move(entry));
	}
	addList(result, "scenarios", scenarios);

	const SceneDiagnosticCounts counts = countDiagnostics(opened.diagnostics);
	result["errors"] = counts.errors;
	result["warnings"] = counts.warnings;
	return result;
}

json McpCases::read(const std::string& name, const std::string& file, const std::string& pointer, std::size_t offset, std::size_t limit) const {
	const std::vector<std::string> steps = stepsOf(pointer);
	json document = encodeSceneFile(file, open(name).scene);
	const json& part = partOf(document, steps, steps.size(), file);
	json result = json::object();
	if (part.is_array())
		result = pageOf("items", part, offset, limit);
	else
		result["value"] = fitting(part);
	result["case"] = name;
	result["file"] = file;
	result["path"] = pointer;
	return result;
}

json McpCases::validate(const std::string& name, const std::string& scenario) const {
	McpCase loaded = load(name);
	if (!hasErrors(loaded.diagnostics))
		addRunChecks(loaded, scenario);
	json result = diagnosticsResult(loaded.diagnostics);
	result["case"] = name;
	return result;
}

McpCase McpCases::runnable(const std::string& name, const std::string& scenario, std::optional<double> duration) const {
	McpCase opened = open(name);
	addRunChecks(opened, scenario, duration);
	if (hasErrors(opened.diagnostics))
		throw McpToolError("The case " + name + " cannot run. Solve the errors in the diagnostics first.", diagnosticsResult(opened.diagnostics));
	return opened;
}

json McpCases::copy(const std::string& name, const std::string& copyName, const json& changes) const {
	checkCopyName(copyName);
	const fs::path destination = m_copies / pathFromUtf8(copyName);
	std::error_code ec;
	if (fs::exists(fs::symlink_status(destination, ec)))
		throw McpToolError("There is a copy \"" + copyName + "\" already. Choose another name.");

	const SceneModel source = open(name).scene;
	std::map<std::string, json> files;
	for (const SceneFile& file : kSceneFiles)
		if (sceneFileWritten(file, source))
			files[file.name] = encodeSceneFile(file.name, source);
	std::set<std::string> changed;
	for (std::size_t i = 0; i < changes.size(); ++i) {
		const std::string file = changes[i].at("file").get<std::string>();
		if (files.count(file) == 0)
			files[file] = encodeSceneFile(file, source);
		changed.insert(file);
		try {
			applyChange(files[file], changes[i]);
		} catch (const McpToolError& error) {
			throw McpToolError("Change " + std::to_string(i + 1) + " cannot be applied, so no copy was made. " + error.what());
		}
	}
	if (files["scene.json"].is_object())
		files["scene.json"]["name"] = copyName;

	const auto cannotWrite = [this](const std::string& reason) { return McpToolError("Cannot write in " + m_copies.u8string() + ": " + reason); };
	StagedDirectory changedFiles;
	ec = createStagedDirectory(m_copies, ".changed-", true, changedFiles);
	if (ec)
		throw cannotWrite(ec.message());
	for (const auto& file : files) {
		std::ofstream output(changedFiles.path / file.first, std::ios::binary);
		output << file.second.dump();
		if (!output.flush())
			throw cannotWrite(file.first + " is not complete");
	}
	SceneLoadResult loaded = loadScene(changedFiles.path.u8string());
	if (hasErrors(loaded.diagnostics))
		throw McpToolError("The changed case does not load, so no copy was made.", diagnosticsResult(loaded.diagnostics));
	McpCase made = {destination, std::move(loaded.scene), std::move(loaded.diagnostics)};

	// The copy is written from the loaded case, because the version of a case follows from what it uses.
	StagedDirectory staged;
	ec = createStagedDirectory(m_copies, ".copy-", true, staged);
	if (ec)
		throw cannotWrite(ec.message());
	const SceneSaveResult written = writeSceneFiles(made.scene, staged.path);
	if (!written.success())
		throw cannotWrite(written.diagnostics.empty() ? std::string("a file is not complete") : written.diagnostics.front().message);
	const StagedPublishResult published = publishStagedDirectory(staged, destination, {});
	if (published.step != StagedPublishStep::Published)
		throw cannotWrite(published.error.message());

	addRunChecks(made);
	json result = diagnosticsResult(made.diagnostics);
	result["case"] = copyName;
	result["path"] = destination.u8string();
	addList(result, "not_written", keysNotWritten(files, changed, made.scene));
	return result;
}
