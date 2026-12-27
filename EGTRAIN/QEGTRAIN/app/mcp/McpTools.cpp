// Before Qt, whose keyword signals hides a member of SceneModel.
#include "app/mcp/McpCases.h"

#include "app/mcp/McpResults.h"
#include "app/mcp/McpRuns.h"
#include "app/mcp/McpTools.h"
#include "scene/Utf8Path.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <optional>
#include <utility>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
// The longest wait of a call, in seconds.
constexpr int kMostWaitSeconds = 600;
// The number of lines or items in a page that names no limit.
constexpr int kUsualPageItems = 100;

// --- The schemas of the arguments ---

json textArgument(const char* description) {
	return {{"type", "string"}, {"description", description}};
}

json choiceArgument(const std::vector<std::string>& choices, const char* description) {
	return {{"type", "string"}, {"enum", choices}, {"description", description}};
}

json wholeArgument(long long least, long long most, const char* description) {
	return {{"type", "integer"}, {"minimum", least}, {"maximum", most}, {"description", description}};
}

json decimalArgument(const char* description) {
	return {{"type", "number"}, {"minimum", 0}, {"description", description}};
}

json withDefault(json argument, const json& value) {
	argument["default"] = value;
	return argument;
}

json argumentsOf(json properties, const std::vector<std::string>& required = {}) {
	json schema = {{"type", "object"}, {"properties", std::move(properties)}, {"additionalProperties", false}};
	if (!required.empty())
		schema["required"] = required;
	return schema;
}

json caseArgument() {
	return textArgument("Name of a case that list_cases gives, or the absolute path of a case folder or .egscene file.");
}

json runArgument() {
	return textArgument("Name of a run, such as run-1.");
}

json waitArgument() {
	return withDefault(wholeArgument(0, kMostWaitSeconds, "The answer comes when the run has ended, or after this many seconds when it goes on."), 0);
}

json fileArgument() {
	std::vector<std::string> names;
	for (const SceneFile& file : kSceneFiles)
		if (file.write != SceneFileWrite::Never)
			names.emplace_back(file.name);
	return choiceArgument(names, "A file of the case.");
}

json offsetArgument(const char* description) {
	return withDefault(wholeArgument(0, INT_MAX, description), 0);
}

json limitArgument(const char* description) {
	return withDefault(wholeArgument(1, static_cast<long long>(kMcpPageItems), description), kUsualPageItems);
}

json readCaseArguments() {
	json properties;
	properties["case"] = caseArgument();
	properties["file"] = fileArgument();
	properties["path"] = withDefault(textArgument("JSON Pointer to a part of the file, such as /services or /services/IC-1/stops. A step into a list is the id of an "
												  "item or, when no item has that id, its position from 0. An empty text is the whole file."),
		"");
	properties["offset"] = offsetArgument("Position from 0 of the first item, for a list.");
	properties["limit"] = limitArgument("The most items, for a list.");
	return argumentsOf(properties, {"case", "file"});
}

json copyCaseArguments() {
	json change;
	change["file"] = fileArgument();
	change["path"] = textArgument("JSON Pointer to a value in the file, such as /services/IC-1/stops/2/planned_departure_seconds. A step into a list is the id of an item, "
								  "its position from 0 when no item has that id, or - for a new item at the end.");
	change["value"] = {{"description", "The new value, any JSON."}};
	change["remove"] = {{"type", "boolean"}, {"description", "true, instead of value, takes the item or key away."}};
	json properties;
	properties["case"] = caseArgument();
	properties["name"] = textArgument("Name of the copy: at most 64 letters without accents, digits, spaces, -, _ and .");
	properties["changes"] = {{"type", "array"}, {"items", argumentsOf(change, {"file", "path"})}, {"default", json::array()},
		{"description", "The changes, which are made in this order."}};
	return argumentsOf(properties, {"case", "name"});
}

json runCaseArguments() {
	json properties;
	properties["case"] = caseArgument();
	properties["scenario"] = textArgument("Id of a scenario of the case. Without it the default scenario runs.");
	properties["duration_seconds"] = wholeArgument(1, INT_MAX, "Length of the run.");
	properties["buffer_time_seconds"] = decimalArgument("Buffer time in the blocking times.");
	properties["recovery_time_percent"] = decimalArgument("Recovery time in the blocking times.");
	properties["seed"] = wholeArgument(1, INT_MAX - 1, "Seed of the random draws. Runs of a case with the same seed give the same results.");
	properties["signalling_level_override"] = choiceArgument({"3to4", "4to3"}, "3to4 runs every area with signalling level 3 at level 4, and 4to3 every area with level 4 at level 3.");
	properties["passenger_history"] = choiceArgument({"on", "off"}, "Whether the run records what each passenger does, in PassengerStatus/PassengerEvents.txt.");
	properties["detailed_trajectories"] = {{"type", "boolean"}, {"description", "true also writes the files with the trajectory of each train."}};
	properties["wait_seconds"] = waitArgument();
	return argumentsOf(properties, {"case"});
}

json readResultArguments() {
	json properties;
	properties["run"] = runArgument();
	properties["file"] = textArgument("A file in the list, such as TrainTrajectories/Events.csv or log.txt.");
	properties["offset"] = offsetArgument("Number from 0 of the first line, or of the first file when file is left out.");
	properties["limit"] = limitArgument("The most lines, or files when file is left out.");
	return argumentsOf(properties, {"run"});
}

// --- The tools ---

// The function of a tool that answers at once with the result of function.
template <typename Function>
std::function<void(const json&, const McpReply&)> answering(Function function) {
	return [function](const json& arguments, const McpReply& reply) { reply(function(arguments)); };
}

std::string textOf(const json& arguments, const char* name) {
	return arguments.value(name, std::string());
}

std::size_t countOf(const json& arguments, const char* name) {
	return arguments.at(name).get<std::size_t>();
}

// An argument of run_case and the option of the command line that it becomes.
struct RunOption {
	const char* argument;
	const char* option;
};
constexpr RunOption kRunOptions[] = {
	{"scenario", "--scenario"},
	{"duration_seconds", "-h"},
	{"buffer_time_seconds", "-b"},
	{"recovery_time_percent", "-c"},
	{"seed", "--seed"},
	{"signalling_level_override", "--signalling-level-override"},
	{"passenger_history", "--passenger-history"},
	{"detailed_trajectories", "--detailed-trajectories"},
};

// Starts a run of the case that arguments name and returns its name.
std::string startRun(const McpCases& cases, McpRuns& runs, const json& arguments) {
	const std::string name = textOf(arguments, "case");
	const std::string scenario = textOf(arguments, "scenario");
	std::optional<double> duration;
	if (arguments.contains("duration_seconds"))
		duration = arguments.at("duration_seconds").get<double>();
	McpCase chosen = cases.runnable(name, scenario, duration);

	const std::string path = chosen.path.u8string();
	QStringList options = {QStringLiteral("--scene"), QString::fromStdString(path), QStringLiteral("-g"), QStringLiteral("0")};
	json given = json::object();
	for (const RunOption& option : kRunOptions) {
		const json value = arguments.value(option.argument, json());
		if (value.is_null() || value == "" || value == false)
			continue;
		given[option.argument] = value;
		options << QString::fromLatin1(option.option);
		if (!value.is_boolean())
			options << QString::fromStdString(value.is_string() ? value.get<std::string>() : value.dump());
	}
	const SceneScenario* const usual = defaultScenario(std::as_const(chosen.scene));
	// A run takes steps of a second from 0 to its duration.
	const double horizon = std::ceil(duration.value_or(chosen.scene.settings.durationSeconds));
	json details = {{"case", name}, {"case_path", path}, {"scenario", scenario.empty() && usual != nullptr ? usual->id : scenario},
		{"options", std::move(given)}, {"base_time", chosen.scene.baseTime}, {"horizon_seconds", static_cast<int>(std::min<double>(horizon, INT_MAX))}};
	return runs.start(options, std::move(details), std::move(chosen.scene));
}

// A page of the list of files of a run, or with the argument file a page of one of them.
json readResult(const McpRuns& runs, const json& arguments) {
	const std::string run = textOf(arguments, "run");
	const std::string output = runs.record(run).at("output").get<std::string>();
	const std::map<std::string, fs::path> files = runFiles(runs.folderOf(run), pathFromUtf8(output));
	const std::string name = textOf(arguments, "file");
	const std::size_t offset = countOf(arguments, "offset");
	const std::size_t limit = countOf(arguments, "limit");
	json result = {{"run", run}};
	if (name.empty()) {
		json list = json::array();
		for (const auto& file : files) {
			std::error_code ec;
			list.push_back({{"file", file.first}, {"size_bytes", fs::file_size(file.second, ec)}});
		}
		result.update(pageOf("files", list, offset, limit));
		result["output"] = output;
		return result;
	}
	const auto file = files.find(name);
	if (file == files.end())
		throw McpToolError(run + " has no file \"" + name + "\". read_result without file gives the names.");
	result.update(readLines(file->second, offset, limit));
	result["file"] = name;
	result["path"] = file->second.u8string();
	return result;
}

json compareRuns(const McpRuns& runs, const json& arguments) {
	const json base = runs.record(textOf(arguments, "base"));
	const json other = runs.record(textOf(arguments, "other"));
	json result;
	const std::pair<const char*, const json*> sides[] = {{"base", &base}, {"other", &other}};
	for (const auto& side : sides) {
		const json& record = *side.second;
		if (record.at("state") != "completed")
			throw McpToolError("The state of " + record.at("run").get<std::string>() + " is " + record.at("state").get<std::string>() + ". Only completed runs can be compared.");
		for (const char* const key : {"run", "case", "scenario", "options", "base_time"})
			result[side.first][key] = record.at(key);
	}
	result.update(compareTrains(pathFromUtf8(base.at("output").get<std::string>()), pathFromUtf8(other.at("output").get<std::string>())));
	result["summary"] = compareSummaries(base.at("summary"), other.at("summary"));
	return result;
}
} // namespace

std::vector<McpTool> mcpTools(const McpCases& cases, McpRuns& runs) {
	return {
		{"list_cases",
			"Lists the cases that the other tools take by name: the bundled ones and the copies in the work folder.",
			argumentsOf(json::object()),
			answering([&cases](const json&) { return cases.list(); })},
		{"describe_case",
			"Gives an overview of a case: its settings, the number of items in each of its files, the signalling levels, stations, services and scenarios, and the number of errors and "
			"warnings.",
			argumentsOf({{"case", caseArgument()}}, {"case"}),
			answering([&cases](const json& arguments) { return cases.describe(textOf(arguments, "case")); })},
		{"read_case",
			"Reads the JSON of one file of a case, or the part of it at path. A list comes in pages: next_offset is the offset of the next page, or null at the end. A value that is too "
			"large comes as an outline of its parts.",
			readCaseArguments(),
			answering([&cases](const json& arguments) {
				return cases.read(textOf(arguments, "case"), textOf(arguments, "file"), textOf(arguments, "path"), countOf(arguments, "offset"), countOf(arguments, "limit"));
			})},
		{"validate_case",
			"Checks whether a case can run and lists its errors and warnings, each with its place and, when there is one, a fix. The errors come first. diagnostics_left_out says how many "
			"do not fit in the list.",
			argumentsOf({{"case", caseArgument()}, {"scenario", textArgument("Id of a scenario that the case has to have.")}}, {"case"}),
			answering([&cases](const json& arguments) { return cases.validate(textOf(arguments, "case"), textOf(arguments, "scenario")); })},
		{"copy_case",
			"Makes a copy of a case in the work folder, with changes to the JSON that read_case shows, and checks it. The case itself stays as it is. No copy is made when a change does not "
			"fit or the changed case does not load. can_run says whether the copy can run. not_written lists the keys of the changed files that the copy does not have: keys that the format "
			"does not know, that hold the default value or that have a newer name.",
			copyCaseArguments(),
			answering([&cases](const json& arguments) { return cases.copy(textOf(arguments, "case"), textOf(arguments, "name"), arguments.at("changes")); }),
			false},
		{"run_case",
			"Starts a run of a case and gives its record with its name. The run goes on after the answer; follow it with get_run. An argument that is left out has the value of the case.",
			runCaseArguments(),
			[&cases, &runs](const json& arguments, const McpReply& reply) { runs.answerAtEnd(startRun(cases, runs, arguments), arguments.at("wait_seconds").get<int>(), reply); },
			false},
		{"get_run",
			"Gives the record of a run: its state (running, completed, failed, stopped or interrupted), the simulated seconds and the horizon, messages with its errors, the warnings about the "
			"case and the lock-ups, its exit code and output folder and, when it has completed, a summary of the trains, arrival delays, energy, passengers and lock-ups. Its log.txt has the other "
			"warnings of the simulation.",
			argumentsOf({{"run", runArgument()}, {"wait_seconds", waitArgument()}}, {"run"}),
			[&runs](const json& arguments, const McpReply& reply) { runs.answerAtEnd(textOf(arguments, "run"), arguments.at("wait_seconds").get<int>(), reply); }},
		{"list_runs",
			"Lists the runs in the work folder with their case, options and state, the newest first.",
			argumentsOf(json::object()),
			answering([&runs](const json&) { return runs.list(); })},
		{"stop_run",
			"Stops a run and gives its record. The files that it wrote until then are not complete.",
			argumentsOf({{"run", runArgument()}}, {"run"}),
			[&runs](const json& arguments, const McpReply& reply) { runs.stop(textOf(arguments, "run"), reply); },
			false, true},
		{"read_result",
			"Lists the files that a run wrote, or with file gives the lines of one of them. Both come in pages: next_offset is the offset of the next page, or null at the end.",
			readResultArguments(),
			answering([&runs](const json& arguments) { return readResult(runs, arguments); })},
		{"compare_runs",
			"Compares two completed runs: the figures of their summaries, the arrival and departure times of each train at the stations, and the energy of each train in kWh. The rows with "
			"the largest differences come first. A difference is other minus base.",
			argumentsOf({{"base", runArgument()}, {"other", runArgument()}}, {"base", "other"}),
			answering([&runs](const json& arguments) { return compareRuns(runs, arguments); })},
	};
}

std::string mcpInstructions() {
	return "EGTRAIN simulates the trains, signals and passengers of a railway case in steps of one second. Start with list_cases and describe_case. To try something, make a changed copy "
		   "with copy_case; read_case shows the JSON that it changes. Run the case and the copy with run_case, wait for each with get_run, and compare the two with compare_runs. "
		   "read_result reads the files that a run wrote. A case is never changed in place.\n"
		   "Times are in seconds after the base time of the case, except in passengers.json and in the files of a run under PassengerStatus, where they count from midnight. The names of "
		   "the keys in a case end in their unit, such as _seconds, _km, _kmh and _ms, which is m/s. Energy is in kWh.\n"
		   "The files of a case are described at https://egtrain.samuelbruin.com/latest/guides/scene-schema.html and the files of a run at "
		   "https://egtrain.samuelbruin.com/latest/guides/run-output.html.";
}
