// Tests of the tools of the MCP server (app/mcp/McpTools.h) on the small cases in tests/fixtures/scenes and on results that the test
// writes. They are called through the protocol, as a client does. No run is started; tools/e2e/mcp_smoke.py does that.

// Before Qt, whose keyword signals hides a member of SceneModel.
#include "app/mcp/McpCases.h"

#include "app/mcp/McpResults.h"
#include "app/mcp/McpRuns.h"
#include "app/mcp/McpTools.h"
#include "scene/SceneModel.h"
#include "scene/Utf8Path.h"

#include <QByteArray>
#include <QDir>
#include <QLockFile>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {
using nlohmann::json;
namespace fs = std::filesystem;

const char* const kScenes = EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes";

const char* const kEventColumns = "event_id,line_id,hourlyrunno,direction,segmentno,station_abbr,farstation_abbr,event_type,time,track\n";
const char* const kStopColumns = "Train\tStation\tPlatform\tArrival\tDeparture\n";
const char* const kEnergyColumns = "TrainID TotEnergyConsumed[KWh] TotEnergyConsumedWithRegen[KWh] TotEnergyRequestAtSubst[KWh] TotEnergyRequestAtSubstWithRegen[KWh]\n";

QString shown(const json& value) {
	return QString::fromStdString(value.dump());
}

void write(const fs::path& path, const std::string& text) {
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << text;
}

// The files below folder with their content.
std::map<std::string, std::string> contentOf(const fs::path& folder) {
	std::map<std::string, std::string> files;
	for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder)) {
		if (!entry.is_regular_file())
			continue;
		std::ifstream file(entry.path(), std::ios::binary);
		files[entry.path().lexically_relative(folder).generic_u8string()] = std::string(std::istreambuf_iterator<char>(file), {});
	}
	return files;
}

// The names in folder.
QStringList namesIn(const fs::path& folder) {
	return QDir(QString::fromStdString(folder.u8string())).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
}

json change(const char* file, const std::string& path, const json& value) {
	return {{"file", file}, {"path", path}, {"value", value}};
}

json removal(const char* file, const std::string& path) {
	return {{"file", file}, {"path", path}, {"remove", true}};
}

// The lines of a train in TimetablePoints.txt, with the names and times of its points as the run writes them.
std::string pointLines(const std::string& service, const char* occurrence, const std::string& stations, const std::string& arrivals, const std::string& departures) {
	return service + "-" + occurrence + " " + service + "\n" + stations + " \n0 \n0 \n" + arrivals + " \n" + departures + " \n";
}

// Seconds from midnight to the start of the runs of caseWithStations.
constexpr int kBaseSeconds = 7 * 3600;

// A stop: the name of the station, the platform and a time (s).
struct Call {
	std::string station;
	std::string platform;
	double seconds;
};

// The rows of a train in StationStops.txt, which stands at each of these stops from that second of the run on.
std::string stopLines(const std::string& train, const std::vector<Call>& calls) {
	std::string lines;
	for (const Call& call : calls)
		lines += train + "\t" + call.station + "\t" + call.platform + "\t" + std::to_string(kBaseSeconds + static_cast<int>(call.seconds)) + "\t-1\n";
	return lines;
}

// A case with stations of these names.
SceneModel caseWithStations(const std::vector<std::string>& names) {
	SceneModel scene;
	scene.baseTime = "07:00:00";
	for (const std::string& name : names) {
		SceneStation& station = scene.stations.emplace_back();
		station.id = "id of " + name;
		station.name = name;
	}
	return scene;
}

// Adds a service that calls at these stops, with the planned arrivals.
SceneService& addService(SceneModel& scene, const std::string& id, const std::vector<Call>& calls) {
	SceneService& service = scene.services.emplace_back();
	service.id = id;
	for (const Call& call : calls) {
		SceneStop& stop = service.stops.emplace_back();
		stop.stationId = "id of " + call.station;
		stop.platformId = call.platform;
		stop.hasPlannedArrival = true;
		stop.plannedArrivalSeconds = call.seconds;
	}
	return service;
}

// A server whose bundled cases are the ones of the tests. The name of the work folder has a space and a letter outside ASCII.
struct Session {
	QTemporaryDir folder{QDir::tempPath() + QStringLiteral("/mcp w\u00e9rk XXXXXX")};
	fs::path work = pathFromUtf8(folder.path().toStdString());
	McpCases cases{work / "cases", pathFromUtf8(kScenes)};
	McpRuns runs{work / "runs", QString()};
	json reply;
	McpServer server{"1", mcpInstructions(), mcpTools(cases, runs), [this](const std::string& line) { reply = json::parse(line); }};

	Session() {
		fs::create_directories(work / "cases");
		fs::create_directories(work / "runs");
		server.receive(R"({"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {"protocolVersion": "2025-11-25"}})");
	}

	// Calls a tool and returns its result.
	json call(const char* tool, const json& arguments = json::object()) {
		reply = nullptr;
		server.receive(json({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", arguments}}}}).dump());
		return reply.at("result").at("structuredContent");
	}

	// The message of a call that fails, or an empty text for one that does not.
	QString problem(const char* tool, const json& arguments = json::object()) {
		const json result = call(tool, arguments);
		return reply.at("result").at("isError").get<bool>() ? QString::fromStdString(result.at("message").get<std::string>()) : QString();
	}

	// The value at path in a file of a case.
	json value(const char* name, const char* file, const std::string& path) {
		return call("read_case", {{"case", name}, {"file", file}, {"path", path}}).value("value", json("no value"));
	}

	// Writes the record of a run and returns the folder of its output.
	fs::path addRun(const std::string& run, const char* state = "completed", const char* output = "Output/line") {
		const json record = {{"run", run}, {"case", "line"}, {"scenario", "baseline"}, {"options", json::object()}, {"base_time", "07:00:00"},
			{"state", state}, {"output", output}, {"messages", json::array({"a message"})}, {"messages_left_out", 0}, {"summary", {{"trains", 2}, {"mean_arrival_delay_seconds", nullptr}}}};
		write(work / "runs" / run / "run.json", record.dump());
		return work / "runs" / run / output;
	}
};
} // namespace

class TestMcpTools : public QObject {
	Q_OBJECT

private slots:
	void listsCases();
	void describesCase();
	void readsPartOfCase_data();
	void readsPartOfCase();
	void readsListInPages();
	void outlinesLargeValue();
	void endsLongLists();
	void takesIdBeforePosition();
	void refusesToRead_data();
	void refusesToRead();
	void copiesWithChanges();
	void refusesCopy_data();
	void refusesCopy();
	void keepsCopyThatCannotRun();
	void listsRuns();
	void readsResults();
	void comparesRuns();
	void listsDiagnosticOfDamagedText();
	void summarizesRun();
	void countsCallsFromStartOfRoute();
	void takesArrivalAtPlatformOfStop();
	void takesArrivalWhereTrainIsHandedOver();
	void takesArrivalOfHeldTrain();
	void takesNoArrivalWhereShortTurnFormsTrain();
	void findsStopsOfTrain_data();
	void findsStopsOfTrain();
	void matchesNamesWithSpaceAtEnd_data();
	void matchesNamesWithSpaceAtEnd();
};

void TestMcpTools::listsCases() {
	Session session;
	QCOMPARE(session.problem("copy_case", {{"case", "line"}, {"name", "line"}}), QString());
	write(session.work / "cases" / "broken" / "scene.json", "{");
	write(session.work / "cases" / "no case" / "notes.txt", "");
	QStringList cases;
	const json result = session.call("list_cases");
	for (const json& entry : result.at("cases"))
		cases << shown({entry.at("case"), entry.at("kind"), entry.value("name", json()), entry.value("duration_seconds", json())});
	// The copy wins over the bundled case with its name.
	QCOMPARE(cases, QStringList({R"(["crossovers","bundled","Crossover Chain",1500.0])", R"(["minimal","bundled","Minimal Test Scene",null])", R"(["broken","copy",null,null])", R"(["line","copy","line",1500.0])"}));
	QCOMPARE(shown(session.value("line", "scene.json", "/name")), QString("\"line\""));
	const QString refusal = session.problem("read_case", {{"case", "broken"}, {"file", "scene.json"}});
	QVERIFY2(refusal.startsWith("The case broken does not load."), qPrintable(refusal));
}

void TestMcpTools::describesCase() {
	Session session;
	const json result = session.call("describe_case", {{"case", "line"}});
	QCOMPARE(shown(result.at("name")), QString("\"Characterization Line\""));
	QCOMPARE(shown(result.at("simulation_settings").at("duration_seconds")), QString("1500.0"));
	QCOMPARE(shown(result.at("files").at("services.json")), QString(R"({"services":7})"));
	QCOMPARE(shown(result.at("stations")[1]), QString(R"({"id":"B","name":"B"})"));
	QCOMPARE(shown(result.at("services")[0]),
		QString(R"({"first_departure_seconds":120.0,"first_station":"A","headway_seconds":null,"id":"T1","last_station":"C","occurrences":1})"));
	QCOMPARE(shown(result.at("scenarios")[1]),
		QString(R"({"default":false,"entrance_delays":0,"id":"signal-failure-forward","incidents":1,"measures":0,"name":"Signal failure forward","timetable_switches":0})"));
	QCOMPARE(shown(result.at("scenarios")[0].at("default")), QString("true"));
	QCOMPARE(shown({result.at("errors"), result.at("warnings")}), QString("[0,1]"));
	// A scenario with signalling of its own names it.
	const std::string scenario = "/scenarios/signal-failure-forward/";
	const json changes = json::array({change("scenarios.json", scenario + "signalling_level", 3), change("scenarios.json", scenario + "safety_margin_kind", "dynamic")});
	QCOMPARE(session.problem("copy_case", {{"case", "line"}, {"name", "moving-block"}, {"changes", changes}}), QString());
	const json moving = session.call("describe_case", {{"case", "moving-block"}}).at("scenarios")[1];
	QCOMPARE(shown({moving.at("signalling_level"), moving.at("safety_margin_kind")}), QString(R"([3,"dynamic"])"));
}

void TestMcpTools::readsPartOfCase_data() {
	QTest::addColumn<QByteArray>("path");
	QTest::addColumn<QString>("value");
	QTest::newRow("item by id") << QByteArray("/services/F1/operating_code") << "\"F1\"";
	QTest::newRow("item by position") << QByteArray("/services/1/operating_code") << "\"F1\"";
	QTest::newRow("both") << QByteArray("/services/T1/stops/1") << R"({"dwell_seconds":60.0,"planned_arrival_seconds":600.0,"planned_departure_seconds":660.0,"platform":"B.platform.1","station":"B"})";
}

void TestMcpTools::readsPartOfCase() {
	QFETCH(QByteArray, path);
	QFETCH(QString, value);
	Session session;
	QCOMPARE(shown(session.value("line", "services.json", path.toStdString())), value);
}

void TestMcpTools::readsListInPages() {
	Session session;
	QStringList read;
	json offset = 0;
	while (!offset.is_null() && read.size() < 9) {
		const json page = session.call("read_case", {{"case", "line"}, {"file", "services.json"}, {"path", "/services"}, {"offset", offset}, {"limit", 3}});
		QCOMPARE(shown(page.at("total")), QString("7"));
		for (const json& item : page.at("items"))
			read << QString::fromStdString(item.at("id").get<std::string>());
		offset = page.at("next_offset");
	}
	QCOMPARE(read, QStringList({"T1", "F1", "F2", "L1", "R1", "R2", "S1"}));
	const json after = session.call("read_case", {{"case", "line"}, {"file", "services.json"}, {"path", "/services"}, {"offset", 50}});
	QCOMPARE(shown({after.at("items"), after.at("next_offset")}), QString("[[],null]"));
}

void TestMcpTools::outlinesLargeValue() {
	Session session;
	const std::string description(50000, 'x');
	QCOMPARE(session.problem("copy_case", {{"case", "line"}, {"name", "long"}, {"changes", json::array({change("scene.json", "/description", description)})}}), QString());
	const json outline = session.value("long", "scene.json", "");
	QCOMPARE(shown(outline.at("too_large")), QString("true"));
	QCOMPARE(shown(outline.at("parts").at("description")), QString("\"a long text\""));
	QCOMPARE(shown(outline.at("parts").at("simulation_settings")), QString("\"an object with 3 members\""));
	QCOMPARE(shown(outline.at("parts").at("name")), QString("\"long\""));
	QCOMPARE(session.value("long", "scene.json", "/description").get<std::string>().size(), description.size());
}

void TestMcpTools::endsLongLists() {
	Session session;
	json service = session.value("line", "services.json", "/services/T1");
	std::vector<json> changes;
	for (int i = 8; i <= 210; ++i) {
		service["id"] = "N" + std::to_string(i);
		changes.push_back(change("services.json", "/services/-", service));
	}
	QCOMPARE(session.problem("copy_case", {{"case", "line"}, {"name", "many"}, {"changes", changes}}), QString());
	const json overview = session.call("describe_case", {{"case", "many"}});
	QCOMPARE(shown({overview.at("services").size(), overview.at("services_left_out"), overview.at("stations_left_out")}), QString("[200,10,0]"));

	// A page ends at 40,000 characters as well.
	const json page = session.call("read_case", {{"case", "many"}, {"file", "services.json"}, {"path", "/services"}, {"limit", 200}});
	const std::size_t characters = page.at("items").dump().size();
	QVERIFY2(characters > 39000 && characters < 41000, qPrintable(QString::number(characters)));
	QCOMPARE(shown(page.at("next_offset")), QString::number(page.at("items").size()));
}

void TestMcpTools::takesIdBeforePosition() {
	Session session;
	// The id of a service is digits, and the ids of the regions in views.json are numbers.
	const json view = json::parse(R"({"station": "A", "latitude": 52, "longitude": 5, "corridors": [], "regions": [{"id": 4, "position_km": 1.5}, {"id": 0, "position_km": 2.5}, {"id": 1, "position_km": 3.5}]})");
	const std::vector<json> changes = {change("services.json", "/services/T1/id", "3"), change("views.json", "/stations/-", view)};
	QCOMPARE(session.problem("copy_case", {{"case", "line"}, {"name", "digits"}, {"changes", changes}}), QString());
	QCOMPARE(shown(session.value("digits", "services.json", "/services/3/operating_code")), QString("\"T1\""));
	QStringList places;
	for (const char* const step : {"4", "0", "1", "2"})
		places << shown(session.value("digits", "views.json", std::string("/stations/0/regions/") + step + "/position_km"));
	QCOMPARE(places, QStringList({"1.5", "2.5", "3.5", "3.5"})); // no region has the id 2, so the last step is a position

	QCOMPARE(session.problem("copy_case", {{"case", "digits"}, {"name", "less"}, {"changes", json::array({removal("services.json", "/services/3")})}}), QString());
	QCOMPARE(shown(session.value("less", "services.json", "/services/0/id")), QString("\"F1\""));
	QCOMPARE(shown(session.value("less", "services.json", "/services/L1/id")), QString("\"L1\""));
}

void TestMcpTools::refusesToRead_data() {
	QTest::addColumn<QByteArray>("name");
	QTest::addColumn<QByteArray>("path");
	QTest::addColumn<QString>("problem");
	QTest::newRow("unknown item") << QByteArray("line") << QByteArray("/services/X1/id") << R"(services.json has no "X1" in "/services". There is a list of 7 items with "T1", "F1", "F2", "L1", "R1", "R2", "S1".)";
	QTest::newRow("unknown position") << QByteArray("line") << QByteArray("/services/T1/stops/3") << R"(services.json has no "3" in "/services/T1/stops". There is a list of 3 items.)";
	QTest::newRow("unknown member") << QByteArray("line") << QByteArray("/service") << R"(services.json has no "service" in "". There is an object with services.)";
	QTest::newRow("a step into a text") << QByteArray("line") << QByteArray("/services/T1/id/0") << R"(services.json has no "0" in "/services/T1/id". There is the value "T1".)";
	QTest::newRow("no slash") << QByteArray("line") << QByteArray("services") << "\"services\" is not a JSON Pointer. Write a / before each step, as in /services/0/stops, and ~1 for a / and ~0 for a ~ in a step.";
	const char* const unknownCase = "There is no case \"%1\". Give the name of a case that list_cases gives, or the absolute path of a case folder or .egscene file.";
	QTest::newRow("unknown case") << QByteArray("curve") << QByteArray("") << QString(unknownCase).arg("curve");
	QTest::newRow("a relative path") << QByteArray("../scenes/line") << QByteArray("") << QString(unknownCase).arg("../scenes/line");
}

void TestMcpTools::refusesToRead() {
	QFETCH(QByteArray, name);
	QFETCH(QByteArray, path);
	QFETCH(QString, problem);
	Session session;
	QCOMPARE(session.problem("read_case", {{"case", name.toStdString()}, {"file", "services.json"}, {"path", path.toStdString()}}), problem);
}

void TestMcpTools::copiesWithChanges() {
	Session session;
	const std::map<std::string, std::string> before = contentOf(fs::path(kScenes) / "line");
	json added = session.value("line", "services.json", "/services/S1");
	added["id"] = "N1";
	const std::vector<json> changes = {
		change("services.json", "/services/T1/stops/1/dwell_seconds", 90), // by id and by position
		change("services.json", "/services/L1/id", "L/1"),
		change("services.json", "/services/L~11/operating_code", "after the change before"),
		change("services.json", "/services/L~11/stops/0", {{"station", "A"}, {"platform", "A.platform.1"}, {"planned_departure_seconds", 130}, {"dwell_seconds", 0}}), // a whole item
		change("services.json", "/services/-", added),																												   // a new item at the end
		change("services.json", "/services/N1/stops/0/planned_departure_seconds", 130),
		removal("services.json", "/services/R1"),
		change("scene.json", "/description", "A new key"),
		change("scene.json", "/name", "Another name"),
		removal("services.json", "/services/T1/stops/2/platform"),
		change("services.json", "/services/T1/colour", "red"),
	};
	const json result = session.call("copy_case", {{"case", (fs::path(kScenes) / "line").u8string()}, {"name", "line 2"}, {"changes", changes}});
	QCOMPARE(shown(session.reply.at("result").at("isError")), QString("false"));
	QCOMPARE(shown(result.at("can_run")), QString("true"));
	QCOMPARE(QString::fromStdString(result.at("path").get<std::string>()), QString::fromStdString((session.work / "cases" / "line 2").u8string()));
	QCOMPARE(shown(result.at("not_written")), QString(R"(["services.json/services/0/colour"])"));

	const char* const copy = "line 2";
	QCOMPARE(shown(session.value(copy, "services.json", "/services/T1/stops/1/dwell_seconds")), QString("90.0"));
	QCOMPARE(shown(session.value(copy, "services.json", "/services/T1/stops/2")), QString(R"({"dwell_seconds":0.0,"planned_arrival_seconds":1100.0,"station":"C"})"));
	QCOMPARE(shown(session.value(copy, "services.json", "/services/2/operating_code")), QString("\"F2\""));
	QCOMPARE(shown(session.value(copy, "services.json", "/services/L~11/operating_code")), QString("\"after the change before\""));
	QCOMPARE(shown(session.value(copy, "services.json", "/services/L~11/stops/0")), QString(R"({"dwell_seconds":0.0,"planned_departure_seconds":130.0,"platform":"A.platform.1","station":"A"})"));
	QCOMPARE(shown(session.value(copy, "services.json", "/services/L~11/stops/1/planned_departure_seconds")), QString("660.0"));
	QCOMPARE(shown(session.value(copy, "services.json", "/services/6/stops/0/planned_departure_seconds")), QString("130.0"));
	QVERIFY(session.problem("read_case", {{"case", copy}, {"file", "services.json"}, {"path", "/services/R1"}}).startsWith("services.json has no \"R1\""));
	QCOMPARE(shown(session.value(copy, "scene.json", "/description")), QString("\"A new key\""));
	QCOMPARE(shown(session.value(copy, "scene.json", "/name")), QString("\"line 2\"")); // the output folder follows the name

	QVERIFY2(contentOf(fs::path(kScenes) / "line") == before, "the case itself has changed");
	QCOMPARE(namesIn(session.work / "cases"), QStringList({"line 2"}));
}

void TestMcpTools::refusesCopy_data() {
	QTest::addColumn<QByteArray>("name");
	QTest::addColumn<QByteArray>("changes");
	QTest::addColumn<QString>("problem");
	for (const char* const name : {"a/b", "..\\b", "../b", ".b", "b.", "b ", "", "CON", "nul.txt", "caf\xc3\xa9", "a*"})
		QTest::addRow("name \"%s\"", name) << QByteArray(name) << QByteArray("[]") << QString::fromUtf8("\"%1\" cannot be the name of a copy.").arg(QString::fromUtf8(name));
	QTest::newRow("name of 65 letters") << QByteArray(65, 'x') << QByteArray("[]") << " cannot be the name of a copy.";
	QTest::newRow("name in use") << QByteArray("first") << QByteArray("[]") << "There is a copy \"first\" already.";
	QTest::newRow("unknown step") << QByteArray("b") << QByteArray(R"([{"file": "services.json", "path": "/services/T1/stops/9/dwell_seconds", "value": 1}])")
								  << "Change 1 cannot be applied, so no copy was made. services.json has no \"9\" in \"/services/T1/stops\". There is a list of 3 items.";
	QTest::newRow("removal of what is not there") << QByteArray("b") << QByteArray(R"([{"file": "scene.json", "path": "/name", "value": "b"}, {"file": "scene.json", "path": "/colour", "remove": true}])")
												  << "Change 2 cannot be applied, so no copy was made. scene.json has no \"colour\"";
	QTest::newRow("removal of a new item") << QByteArray("b") << QByteArray(R"([{"file": "services.json", "path": "/services/-", "remove": true}])") << "Change 1 cannot be applied";
	QTest::newRow("removal of a file") << QByteArray("b") << QByteArray(R"([{"file": "views.json", "path": "", "remove": true}])") << "Change 1 cannot be applied, so no copy was made. A file cannot be removed.";
	QTest::newRow("no value") << QByteArray("b") << QByteArray(R"([{"file": "scene.json", "path": "/name"}])") << "Change 1 cannot be applied, so no copy was made. Give either a value or";
	QTest::newRow("a value to remove") << QByteArray("b") << QByteArray(R"([{"file": "scene.json", "path": "/name", "value": "b", "remove": true}])") << "Change 1 cannot be applied, so no copy was made. Give either a value or";
	QTest::newRow("unknown file") << QByteArray("b") << QByteArray(R"([{"file": "../scene.json", "path": "/name", "value": "b"}])") << "Invalid arguments for copy_case: changes[0].file must be one of scene.json, ";
	QTest::newRow("does not load") << QByteArray("b") << QByteArray(R"([{"file": "services.json", "path": "/services/T1/stops/1/dwell_seconds", "value": "long"}])") << "The changed case does not load, so no copy was made.";
}

void TestMcpTools::refusesCopy() {
	QFETCH(QByteArray, name);
	QFETCH(QByteArray, changes);
	QFETCH(QString, problem);
	Session session;
	QCOMPARE(session.problem("copy_case", {{"case", "line"}, {"name", "first"}}), QString());
	const std::map<std::string, std::string> before = contentOf(session.work);
	const QString message = session.problem("copy_case", {{"case", "line"}, {"name", name.toStdString()}, {"changes", json::parse(changes.toStdString())}});
	QVERIFY2(message.contains(problem), qPrintable(message));
	if (problem.contains("does not load"))
		QCOMPARE(shown(session.reply.at("result").at("structuredContent").at("diagnostics")[0].at("place")), QString("\"services[0].stops[1].dwell_seconds\""));
	QVERIFY2(contentOf(session.work) == before, "a refused copy left something");
	QCOMPARE(namesIn(session.work / "cases"), QStringList({"first"}));
}

void TestMcpTools::keepsCopyThatCannotRun() {
	Session session;
	const json result = session.call("copy_case", {{"case", "line"}, {"name", "stuck"}, {"changes", json::array({change("services.json", "/services/T1/composition", "none")})}});
	QCOMPARE(shown({session.reply.at("result").at("isError"), result.at("can_run"), result.at("errors")}), QString("[false,false,1]"));
	QCOMPARE(shown(result.at("diagnostics")[0]),
		QString(R"({"code":"scene.ref.unresolved","file":"services.json","item":"service T1","message":"Service refers to unknown composition","place":"services[T1].composition","severity":"error"})"));
	QCOMPARE(shown(session.call("validate_case", {{"case", "stuck"}}).at("diagnostics")), shown(result.at("diagnostics")));

	QCOMPARE(session.problem("run_case", {{"case", "stuck"}}), QString("The case stuck cannot run. Solve the errors in the diagnostics first."));
	QCOMPARE(shown(session.reply.at("result").at("structuredContent").at("diagnostics")), shown(result.at("diagnostics")));
	for (const char* const tool : {"validate_case", "run_case"})
		QVERIFY(session.problem(tool, {{"case", "line"}, {"scenario", "none"}}).startsWith("The case Characterization Line has no scenario \"none\". It has: baseline, "));
	QCOMPARE(namesIn(session.work / "runs"), QStringList());
}

void TestMcpTools::listsRuns() {
	Session session;
	session.addRun("run-2");
	session.addRun("run-10", "running");
	session.addRun("run-9", "running");
	write(session.work / "runs" / "run-11" / "run.json", "{");
	for (const char* const noRun : {"notes", "run--1", "run-0", "run-02"})
		write(session.work / "runs" / noRun / "run.json", R"({"state": "completed", "output": ""})");
	// Another server still has run-9. The one of run-10 is gone.
	QLockFile lock(QString::fromStdString((session.work / "runs" / "run-9" / "run.lock").u8string()));
	QVERIFY(lock.tryLock());

	QStringList runs;
	const json result = session.call("list_runs");
	for (const json& run : result.at("runs")) {
		QVERIFY(!run.contains("messages"));
		runs << shown({run.at("run"), run.at("state")});
	}
	QCOMPARE(runs, QStringList({R"(["run-10","interrupted"])", R"(["run-9","running"])", R"(["run-2","completed"])"}));
	QVERIFY(contentOf(session.work / "runs" / "run-10").at("run.json").find("interrupted") != std::string::npos);

	QCOMPARE(session.problem("stop_run", {{"run", "run-9"}}), QString("Another server started run-9, which goes on. Stop it there."));
	QCOMPARE(shown(session.call("stop_run", {{"run", "run-2"}}).at("state")), QString("\"completed\""));
	QCOMPARE(shown(session.call("get_run", {{"run", "run-2"}, {"wait_seconds", 600}}).at("messages")), QString(R"(["a message"])"));
	QVERIFY(session.problem("get_run", {{"run", "run-11"}}).endsWith("is damaged."));
	for (const char* const unknown : {"run-3", "run-02", "run--1", "run-0", "run-2/", "../runs/run-2", "notes", "run-", ""})
		QCOMPARE(session.problem("get_run", {{"run", unknown}}), QString("There is no run \"%1\". list_runs gives the runs.").arg(unknown));
}

void TestMcpTools::readsResults() {
	Session session;
	const fs::path output = session.addRun("run-1");
	write(session.work / "runs" / "run-1" / "log.txt", "first\nsecond\n");
	write(output / "a.txt", "one\r\ntwo\n\nfour");
	write(output / "sub" / "b.csv", "x\n");
	write(session.work / "secret" / "s.txt", "secret");
	std::error_code noLinks; // Windows makes them for an administrator only
	fs::create_symlink(session.work / "secret" / "s.txt", output / "link.txt", noLinks);
	fs::create_directory_symlink(session.work / "secret", output / "linked", noLinks);

	const json list = session.call("read_result", {{"run", "run-1"}});
	QCOMPARE(shown(list.at("files")), QString(R"([{"file":"a.txt","size_bytes":14},{"file":"log.txt","size_bytes":13},{"file":"sub/b.csv","size_bytes":2}])"));
	QCOMPARE(shown({list.at("offset"), list.at("total"), list.at("next_offset")}), QString("[0,3,null]"));
	const json firstFiles = session.call("read_result", {{"run", "run-1"}, {"limit", 2}});
	QCOMPARE(shown({firstFiles.at("files").size(), firstFiles.at("total"), firstFiles.at("next_offset")}), QString("[2,3,2]"));
	const json lastFiles = session.call("read_result", {{"run", "run-1"}, {"limit", 2}, {"offset", 2}});
	QCOMPARE(shown({lastFiles.at("files"), lastFiles.at("next_offset")}), QString(R"([[{"file":"sub/b.csv","size_bytes":2}],null])"));
	const json page = session.call("read_result", {{"run", "run-1"}, {"file", "a.txt"}, {"limit", 2}});
	QCOMPARE(shown({page.at("lines"), page.at("next_offset"), page.at("line_cut")}), QString(R"([["one","two"],2,false])"));
	const json rest = session.call("read_result", {{"run", "run-1"}, {"file", "a.txt"}, {"offset", 2}});
	QCOMPARE(shown({rest.at("lines"), rest.at("next_offset")}), QString(R"([["","four"],null])"));

	for (const char* const file : {"run.json", "../../run.json", "../../../../secret/s.txt", "sub/../a.txt", "link.txt", "linked/s.txt", "/etc/hosts", "c.txt"})
		QCOMPARE(session.problem("read_result", {{"run", "run-1"}, {"file", file}}), QString("run-1 has no file \"%1\". read_result without file gives the names.").arg(file));

	// A record that names a folder outside the run.
	session.addRun("run-2", "completed", "../../secret");
	QCOMPARE(shown(session.call("read_result", {{"run", "run-2"}}).at("files")), QString("[]"));

	// A page ends at 40,000 characters, and so does a line, at the start of a character.
	std::string longLine(39999, 'x');
	longLine += "\xc3\xa9";
	write(output / "long.txt", std::string(30000, 'a') + "\n" + std::string(30000, 'b') + "\n" + longLine + "\nend");
	const json first = session.call("read_result", {{"run", "run-1"}, {"file", "long.txt"}});
	QCOMPARE(shown({first.at("lines").size(), first.at("next_offset"), first.at("line_cut")}), QString("[1,1,false]"));
	const json cut = session.call("read_result", {{"run", "run-1"}, {"file", "long.txt"}, {"offset", 2}});
	QCOMPARE(shown({cut.at("lines").size(), cut.at("lines")[0].get<std::string>().size(), cut.at("next_offset"), cut.at("line_cut")}), QString("[1,39999,3,true]"));
}

void TestMcpTools::comparesRuns() {
	Session session;
	const fs::path base = session.addRun("run-1");
	const fs::path other = session.addRun("run-2");
	// A calls twice at S2, B runs only in the first and C only in the second. D stands at its first point at the end of both, so it is
	// not in Events.csv, which leaves out the arrival at the first point.
	write(base / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1,A-1,1,0,1,S1,S2,0-dep,100,\n2,A-1,1,0,1,S2,S1,3-arr,200,\n3,A-1,1,0,1,S2,S2,0-dep,260,\n4,A-1,1,0,1,S2,S2,3-arr,400,\n5,B-1,1,0,1,S1,S2,0-dep,100,\n");
	write(other / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1,A-1,1,0,1,S1,S2,0-dep,100,\n2,A-1,1,0,1,S2,S1,3-arr,150,\n3,A-1,1,0,1,S2,S2,0-dep,260,\n4,A-1,1,0,1,S2,S2,3-arr,430,\n5,C-1,1,0,1,S1,S2,0-dep,100,\n");
	write(base / "TrainTrajectories" / "TimetablePoints.txt", pointLines("A", "1", "S1 S2 S2", "90 200 400", "100 260 401") + pointLines("B", "1", "S1 S2", "-1 -10000", "100 -10000") + pointLines("D", "1", "S1 S2", "1400 -10000", "-10000 -10000"));
	write(other / "TrainTrajectories" / "TimetablePoints.txt", pointLines("A", "1", "S1 S2 S2", "95 150 430", "100 260 431") + pointLines("C", "1", "S1 S2", "-1 -10000", "100 -10000") + pointLines("D", "1", "S1 S2", "1480 -10000", "-10000 -10000"));
	for (const fs::path& output : {base, other})
		write(output / "PassengerStatus" / "StationStops.txt", kStopColumns + stopLines("A-1", {{"S2", "S2.platform.1", 1}}) + stopLines("D-1", {{"S1", "S1.platform.1", 1}}));
	write(base / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + "A-1 10.5 9 12 11\nB-1 5 5 5 5\nD-1 5 5 5 5\n");
	write(other / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + "A-1 8 7 12 11\nC-1 5 5 5 5\nD-1 5 5 5 5\n");

	const json result = session.call("compare_runs", {{"base", "run-1"}, {"other", "run-2"}});
	QCOMPARE(shown(result.at("events")), shown(json::parse(R"({"compared": 6, "changed": 4, "only_in_base": 1, "only_in_other": 1, "rows_left_out": 0, "rows": [
		{"train": "D-1", "station": "S1", "visit": 1, "event": "arrival", "base": 1400.0, "other": 1480.0, "difference": 80.0},
		{"train": "A-1", "station": "S2", "visit": 1, "event": "arrival", "base": 200.0, "other": 150.0, "difference": -50.0},
		{"train": "A-1", "station": "S2", "visit": 2, "event": "arrival", "base": 400.0, "other": 430.0, "difference": 30.0},
		{"train": "A-1", "station": "S1", "visit": 1, "event": "arrival", "base": 90.0, "other": 95.0, "difference": 5.0}]})")));
	QCOMPARE(shown(result.at("energy")), QString(R"({"changed":1,"compared":2,"rows":[{"base":10.5,"difference":-2.5,"other":8.0,"train":"A-1"}],"rows_left_out":0})"));
	QCOMPARE(shown({result.at("trains_only_in_base"), result.at("trains_only_in_other")}), QString(R"([{"count":1,"names":["B-1"]},{"count":1,"names":["C-1"]}])"));
	QCOMPARE(shown(result.at("summary").at("trains")), QString(R"({"base":2,"difference":0.0,"other":2})"));
	QCOMPARE(shown(result.at("summary").at("mean_arrival_delay_seconds")), QString(R"({"base":null,"difference":null,"other":null})"));
	QCOMPARE(shown(result.at("other").at("run")), QString("\"run-2\""));

	session.addRun("run-3", "failed");
	QCOMPARE(session.problem("compare_runs", {{"base", "run-1"}, {"other", "run-3"}}), QString("The state of run-3 is failed. Only completed runs can be compared."));
	session.addRun("run-4");
	QVERIFY(session.problem("compare_runs", {{"base", "run-4"}, {"other", "run-1"}}).startsWith("Cannot read "));

	// The rows with the largest differences are kept.
	std::string many = kEventColumns;
	std::string later = kEventColumns;
	for (int i = 1; i <= 160; ++i) {
		const std::string start = std::to_string(i) + ",A-" + std::to_string(i) + ",1,0,1,S1,S2,0-dep,";
		many += start + "0,\n";
		later += start + std::to_string(i) + ",\n";
	}
	write(base / "TrainTrajectories" / "Events.csv", many);
	write(other / "TrainTrajectories" / "Events.csv", later);
	for (const fs::path& output : {base, other})
		write(output / "TrainTrajectories" / "TimetablePoints.txt", "");
	const json events = session.call("compare_runs", {{"base", "run-1"}, {"other", "run-2"}}).at("events");
	QCOMPARE(shown({events.at("changed"), events.at("rows").size(), events.at("rows_left_out")}), QString("[160,150,10]"));
	QCOMPARE(shown({events.at("rows").front().at("difference"), events.at("rows").back().at("difference")}), QString("[160.0,11.0]"));
}

void TestMcpTools::listsDiagnosticOfDamagedText() {
	// The name of a file in an archive can hold a byte that is not UTF-8.
	SceneDiagnostic diagnostic;
	diagnostic.severity = SceneSeverity::Error;
	diagnostic.file = "notes\xe9.txt";
	const json result = diagnosticsResult({diagnostic});
	QCOMPARE(shown(result.at("errors")), QString("1"));
	QCOMPARE(result.at("diagnostics").size(), std::size_t(1));
}

void TestMcpTools::summarizesRun() {
	Session session;
	const fs::path output = session.work / "output";
	// A service that leaves each 600 s and calls at S 1, S 2 and S 1 again after the start of its route at S 0, where no arrival is
	// simulated. The first train is at its last stop, the second one is still at S 1, and the third one has not entered. The train of the
	// service M starts at S 2, in the middle of the same route. No other file has the name S 9 of the station at the end of the route, so
	// it is not clear how the words in TimetablePoints.txt make the names of the route.
	SceneModel scene = caseWithStations({"S 0", "S 1", "S 2", "S 9"});
	SceneService& service = addService(scene, "IC 1", {{"S 0", "", 0.0}, {"S 1", "", 100.0}, {"S 2", "", 200.0}, {"S 1", "", 300.0}});
	service.hasRepeat = true;
	service.headwaySeconds = 600.0;
	addService(scene, "M", {{"S 2", "", 200.0}, {"S 1", "", 300.0}});
	write(output / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1,IC 1-1,1,0,1,S 1,S 2,0-dep,95,\n2,IC 1-1,1,0,1,S 2,S 1,3-arr,230,\n3,IC 1-1,1,0,1,S 2,S 1,0-dep,240,\n4,IC 1-1,1,0,1,S 1,S 2,3-arr,301,\n5,M-1,1,0,1,S 2,S 1,0-dep,250,\n");
	write(output / "TrainTrajectories" / "TimetablePoints.txt", pointLines("IC 1", "1", "S 1 S 2 S 1 S 9", "90 230 301 -10000", "95 240 -10000 -10000") + pointLines("IC 1", "2", "S 1 S 2 S 1 S 9", "705 -10000 -10000 -10000", "-10000 -10000 -10000 -10000") + pointLines("IC 1", "3", "S 1 S 2 S 1 S 9", "-10000 -10000 -10000 -10000", "-10000 -10000 -10000 -10000") + pointLines("M", "1", "S 1 S 2 S 1 S 9", "-10000 214 -10000 -10000", "-10000 250 -10000 -10000") + pointLines("X", "1", "S 2", "999", "1000"));
	write(output / "PassengerStatus" / "StationStops.txt", kStopColumns + stopLines("IC 1-1", {{"S 1", "1", 91}, {"S 2", "1", 231}, {"S 1", "1", 302}}) + stopLines("IC 1-2", {{"S 1", "1", 706}}) + stopLines("M-1", {{"S 2", "1", 215}}) + stopLines("X-1", {{"S 2", "1", 1000}}));
	write(output / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + "IC 1-1 1 1 1 1\nIC 1-2 1 1 1 1\nIC 1-3 1 1 1 1\nM-1 1 1 1 1\nX-1 1 1 1 1\n");
	write(output / "TotalEnergyConsumption.txt", "a b c d\n3.25 2 4 2.5\n");
	write(output / "PassengerStatus" / "ODSummary.txt", "Origin\tDestination\tJourneys\tCompleted\tNoRoute\tMeanWait\tP95Wait\tMeanTravel\tMeanDelay\tNoRouteWait\tMeanNoRouteWait\n"
														"S1\tS2\t4\t1\t2\t10.000\t10\t100.000\t5.000\t0\t-\nS2\tS1\t3\t3\t0\t20.000\t20\t200.000\t1.000\t0\t-\nS2\tS2\t1\t0\t1\t-\t-\t-\t-\t0\t-\n");
	write(output / "Lockups.txt", "StartTime\tStartStep[s]\tTrains\tWaiting\tHint\n07:53:05\t3185\tIC 1-1, IC 1-2\t-\t-\n08:10:00\t4200\tM-1, X-1\t-\t-\n");
	// Delays of -10, 30 and 1 s for the first train, 5 s for the second one and 14 s for the one of the service M.
	QCOMPARE(shown(runSummary(output, scene)), shown(json::parse(R"({"trains": 5, "arrivals_with_plan": 5, "mean_arrival_delay_seconds": 8.0, "largest_arrival_delay_seconds": 30.0,
		"energy_kwh": 3.25, "energy_with_regeneration_kwh": 2.0, "substation_energy_kwh": 4.0, "substation_energy_with_regeneration_kwh": 2.5,
		"passenger_journeys": 8, "passenger_journeys_completed": 4, "passenger_journeys_without_route": 3,
		"passenger_mean_wait_seconds": 17.5, "passenger_mean_travel_seconds": 175.0, "passenger_mean_delay_seconds": 2.0, "lockups": 2})")));
}

void TestMcpTools::countsCallsFromStartOfRoute() {
	Session session;
	const fs::path whole = session.addRun("run-1");
	const fs::path part = session.addRun("run-2");
	// The route of R goes through E 1, B and E 1 again, and on to F 1, where its train does not come. In the second run the train starts at B,
	// with the same times from there.
	write(whole / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1,R-1,1,0,1,E 1,B,0-dep,110,\n2,R-1,1,0,1,B,E 1,3-arr,200,\n3,R-1,1,0,1,B,E 1,0-dep,220,\n4,R-1,1,0,1,E 1,B,3-arr,330,\n");
	write(part / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1,R-1,1,0,1,B,E 1,0-dep,220,\n2,R-1,1,0,1,E 1,B,3-arr,330,\n");
	write(whole / "TrainTrajectories" / "TimetablePoints.txt", pointLines("R", "1", "E 1 B E 1 F 1", "100 200 330 -10000", "110 220 -10000 -10000"));
	write(part / "TrainTrajectories" / "TimetablePoints.txt", pointLines("R", "1", "E 1 B E 1 F 1", "-10000 -1 330 -10000", "-10000 220 -10000 -10000"));
	for (const fs::path& output : {whole, part}) {
		write(output / "TrainTrajectories" / "Pos&Neg_Stats_Stations.txt", "StName a b c d e f g h i j k\nE 1 0 0 0 0 0 0 0 0 0 1 0\nF 1 0 0 0 0 0 0 0 0 0 0 0\n");
		write(output / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + "R-1 1 1 1 1\n");
		write(output / "TotalEnergyConsumption.txt", "a b c d\n1 1 1 1\n");
	}
	const json events = session.call("compare_runs", {{"base", "run-1"}, {"other", "run-2"}}).at("events");
	QCOMPARE(shown({events.at("compared"), events.at("changed"), events.at("only_in_base"), events.at("only_in_other")}), QString("[2,0,3,0]"));

	// A short turn forms the train at B, so it has no arrival there.
	write(part / "PassengerStatus" / "StationStops.txt", kStopColumns + stopLines("R-1", {{"B", "1", 150}, {"E 1", "1", 331}}));
	SceneModel scene = caseWithStations({"E 1", "B"});
	addService(scene, "R", {{"E 1", "", 0.0}, {"B", "", 100.0}, {"E 1", "", 200.0}});
	const json summary = runSummary(part, scene);
	QCOMPARE(shown({summary.at("arrivals_with_plan"), summary.at("mean_arrival_delay_seconds")}), QString("[1,130.0]"));
}

// The train calls at both platforms of S, of which the second stop does not name its one. It passes a point of T and of U before the one
// where it stands.
void TestMcpTools::takesArrivalAtPlatformOfStop() {
	Session session;
	const fs::path output = session.work / "output";
	write(output / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1,R-1,1,0,1,S,S,0-dep,110,\n2,R-1,1,0,1,S,S,3-arr,200,\n3,R-1,1,0,1,S,T,0-dep,210,\n4,R-1,1,0,1,T,S,2-arrthru,290,\n5,R-1,1,0,1,T,T,1-depthru,290,\n6,R-1,1,0,1,T,T,3-arr,310,\n7,R-1,1,0,1,T,U,0-dep,320,\n8,R-1,1,0,1,U,T,2-arrthru,390,\n9,R-1,1,0,1,U,U,1-depthru,390,\n10,R-1,1,0,1,U,U,3-arr,400,\n");
	write(output / "TrainTrajectories" / "TimetablePoints.txt", pointLines("R", "1", "S S T T U U", "100 200 290 310 390 400", "110 210 290 320 390 -10000"));
	write(output / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + "R-1 1 1 1 1\n");
	write(output / "TotalEnergyConsumption.txt", "a b c d\n1 1 1 1\n");
	write(output / "PassengerStatus" / "StationStops.txt", kStopColumns + stopLines("R-1", {{"S", "1", 101}, {"S", "2", 201}, {"T", "1", 311}, {"U", "2", 401}}));
	SceneModel scene = caseWithStations({"S", "T", "U"});
	addService(scene, "R", {{"S", "1", 90.0}, {"S", "", 180.0}, {"T", "1", 280.0}, {"U", "2", 360.0}});
	// 10 s and 20 s late at S, 30 s at T and 40 s at U
	const json summary = runSummary(output, scene);
	QCOMPARE(shown({summary.at("arrivals_with_plan"), summary.at("mean_arrival_delay_seconds"), summary.at("largest_arrival_delay_seconds")}), QString("[4,25.0,40.0]"));
}

// A train becomes the one of another service at the first of two points of B, and that train passes the second point when it leaves.
void TestMcpTools::takesArrivalWhereTrainIsHandedOver() {
	Session session;
	const fs::path output = session.work / "output";
	write(output / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1,P-1,1,0,1,A,B,0-dep,160,\n2,P-1,1,0,1,B,A,3-arr,377,\n3,Q-1,1,0,1,B,B,0-dep,700,\n4,Q-1,1,0,1,B,B,2-arrthru,720,\n5,Q-1,1,0,1,B,C,1-depthru,720,\n6,Q-1,1,0,1,C,B,3-arr,917,\n");
	write(output / "TrainTrajectories" / "TimetablePoints.txt", pointLines("P", "1", "A B B C", "104 377 -10000 -10000", "160 -10000 -10000 -10000") + pointLines("Q", "1", "A B B C", "-10000 409 720 917", "-10000 700 720 -10000"));
	write(output / "PassengerStatus" / "StationStops.txt", kStopColumns + stopLines("P-1", {{"A", "1", 105}, {"B", "1", 378}}) + stopLines("Q-1", {{"B", "1", 409}, {"C", "1", 918}}));
	write(output / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + "P-1 1 1 1 1\nQ-1 1 1 1 1\n");
	write(output / "TotalEnergyConsumption.txt", "a b c d\n1 1 1 1\n");
	SceneModel scene = caseWithStations({"A", "B", "C"});
	addService(scene, "P", {{"A", "1", 100.0}, {"B", "1", 370.0}});
	addService(scene, "Q", {{"B", "1", 400.0}, {"C", "1", 900.0}});
	// Delays of 4 and 7 s, and of 9 and 17 s
	const json summary = runSummary(output, scene);
	QCOMPARE(shown({summary.at("arrivals_with_plan"), summary.at("mean_arrival_delay_seconds"), summary.at("largest_arrival_delay_seconds")}), QString("[4,9.25,17.0]"));
}

// The train calls at two platforms of S and at C. At the second platform it is held 2 mm before the point from 475 s to 1061 s, so its
// stand begins before its arrival.
void TestMcpTools::takesArrivalOfHeldTrain() {
	Session session;
	const fs::path output = session.work / "output";
	write(output / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1,R-1,1,0,1,S,S,0-dep,370,\n2,R-1,1,0,1,S,S,2-arrthru,1061,\n3,R-1,1,0,1,S,C,1-depthru,1061,\n4,R-1,1,0,1,C,S,3-arr,1334,\n");
	write(output / "TrainTrajectories" / "TimetablePoints.txt", pointLines("R", "1", "S S C", "335 1061 1334", "370 1061 1335"));
	write(output / "PassengerStatus" / "StationStops.txt", kStopColumns + stopLines("R-1", {{"S", "1", 336}, {"S", "2", 476}, {"C", "1", 1335}}));
	write(output / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + "R-1 1 1 1 1\n");
	write(output / "TotalEnergyConsumption.txt", "a b c d\n1 1 1 1\n");
	SceneModel scene = caseWithStations({"S", "C"});
	addService(scene, "R", {{"S", "1", 330.0}, {"S", "2", 480.0}, {"C", "1", 900.0}});
	// Delays of 5, 581 and 434 s
	const json summary = runSummary(output, scene);
	QCOMPARE(shown({summary.at("arrivals_with_plan"), summary.at("mean_arrival_delay_seconds"), summary.at("largest_arrival_delay_seconds")}), QString("[3,340.0,581.0]"));
}

// A short turn forms the train at the first of two points of B. The train passes the second one when it leaves, which is no arrival at its
// stop.
void TestMcpTools::takesNoArrivalWhereShortTurnFormsTrain() {
	Session session;
	const fs::path output = session.work / "output";
	write(output / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1,R-1,1,1,1,B,B,0-dep,700,\n2,R-1,1,1,1,B,B,2-arrthru,752,\n3,R-1,1,1,1,B,A,1-depthru,752,\n4,R-1,1,1,1,A,B,3-arr,973,\n");
	write(output / "TrainTrajectories" / "TimetablePoints.txt", pointLines("R", "1", "B B A", "-1 752 973", "700 752 974"));
	write(output / "PassengerStatus" / "StationStops.txt", kStopColumns + stopLines("R-1", {{"B", "1", 453}, {"A", "1", 974}}));
	write(output / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + "R-1 1 1 1 1\n");
	write(output / "TotalEnergyConsumption.txt", "a b c d\n1 1 1 1\n");
	SceneModel scene = caseWithStations({"A", "B"});
	addService(scene, "R", {{"B", "1", 500.0}, {"A", "1", 1000.0}});
	const json summary = runSummary(output, scene);
	QCOMPARE(shown({summary.at("arrivals_with_plan"), summary.at("mean_arrival_delay_seconds"), summary.at("largest_arrival_delay_seconds")}), QString("[1,-27.0,-27.0]"));
}

void TestMcpTools::findsStopsOfTrain_data() {
	QTest::addColumn<QString>("planned"); // the station and the platform of each stop of the service
	QTest::addColumn<QString>("made");	  // the numbers of those where the train stood
	QTest::newRow("all") << "A1 B1 C1 B1 A1" << "01234";
	QTest::newRow("from the second call at a station on") << "A1 B1 C1 B1 A1" << "34";
	QTest::newRow("up to the first call at a station") << "A1 B1 C1 B1 A1" << "01";
	QTest::newRow("one stop left out") << "A1 B1 C1 D1" << "023";
	QTest::newRow("only at the second platform") << "A1 A2 B1" << "1";
}

// Finds the stop of the service for each stop that its train made. The train arrives 5 s late everywhere.
void TestMcpTools::findsStopsOfTrain() {
	QFETCH(QString, planned);
	QFETCH(QString, made);
	std::vector<Call> calls;
	for (const QString& call : planned.split(' '))
		calls.push_back({call.left(1).toStdString(), call.mid(1).toStdString(), 100.0 * static_cast<double>(calls.size() + 1)});
	SceneModel scene = caseWithStations({"A", "B", "C", "D"});
	addService(scene, "R", calls);

	std::vector<Call> stood;
	std::string stations;
	std::string arrivals;
	std::string departures;
	std::string events = kEventColumns;
	for (const QChar number : made) {
		const Call& call = calls[static_cast<std::size_t>(number.digitValue())];
		const std::string arrival = std::to_string(static_cast<int>(call.seconds) + 5);
		const std::string departure = std::to_string(static_cast<int>(call.seconds) + 50);
		// Events.csv does not have the first arrival.
		if (!stood.empty())
			events += "1,R-1,1,0,1," + call.station + ",E,3-arr," + arrival + ",\n";
		events += "1,R-1,1,0,1," + call.station + ",E,0-dep," + departure + ",\n";
		stations += call.station + " ";
		arrivals += arrival + " ";
		departures += departure + " ";
		stood.push_back({call.station, call.platform, call.seconds + 6});
	}
	Session session;
	const fs::path output = session.work / "output";
	write(output / "TrainTrajectories" / "Events.csv", events);
	write(output / "TrainTrajectories" / "TimetablePoints.txt", pointLines("R", "1", stations, arrivals, departures));
	write(output / "PassengerStatus" / "StationStops.txt", kStopColumns + stopLines("R-1", stood));
	write(output / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + "R-1 1 1 1 1\n");
	write(output / "TotalEnergyConsumption.txt", "a b c d\n1 1 1 1\n");
	const json summary = runSummary(output, scene);
	QCOMPARE(shown({summary.at("arrivals_with_plan"), summary.at("mean_arrival_delay_seconds"), summary.at("largest_arrival_delay_seconds")}), QString("[%1,5.0,5.0]").arg(made.size()));
}

void TestMcpTools::matchesNamesWithSpaceAtEnd_data() {
	QTest::addColumn<QString>("id");
	QTest::addColumn<QString>("name");
	QTest::newRow("before the id of a service") << " a" << "B";
	QTest::newRow("after the id of a service") << "a " << "B";
	QTest::newRow("before the name of a station") << "a" << " B";
	QTest::newRow("after the name of a station") << "a" << "B ";
}

void TestMcpTools::matchesNamesWithSpaceAtEnd() {
	QFETCH(QString, id);
	QFETCH(QString, name);
	Session session;
	const fs::path output = session.work / "output";
	const std::string service = id.toStdString();
	const std::string station = name.toStdString();
	// The first train is 10 s late at B and 30 s late at C. The second one, 600 s after it, is 15 s late at B and still there.
	write(output / "TrainTrajectories" / "Events.csv", std::string(kEventColumns) + "1," + service + "-1,1,0,1," + station + ",C,0-dep,220,\n2," + service + "-1,1,0,1,C," + station + ",3-arr,330,\n");
	write(output / "TrainTrajectories" / "TimetablePoints.txt", pointLines(service, "1", station + " C", "210 330", "220 -10000") + pointLines(service, "2", station + " C", "815 -10000", "-10000 -10000"));
	write(output / "PassengerStatus" / "StationStops.txt", kStopColumns + stopLines(service + "-1", {{station, "1", 211}, {"C", "1", 331}}) + stopLines(service + "-2", {{station, "1", 816}}));
	write(output / "EnergyConsumptionPerTrain.txt", std::string(kEnergyColumns) + service + "-1 1 1 1 1\n" + service + "-2 1 1 1 1\n");
	write(output / "TotalEnergyConsumption.txt", "a b c d\n1 1 1 1\n");
	SceneModel scene = caseWithStations({station, "C"});
	SceneService& planned = addService(scene, service, {{station, "1", 200.0}, {"C", "1", 300.0}});
	planned.hasRepeat = true;
	planned.headwaySeconds = 600.0;
	const json summary = runSummary(output, scene);
	QCOMPARE(shown({summary.at("arrivals_with_plan"), summary.at("mean_arrival_delay_seconds"), summary.at("largest_arrival_delay_seconds")}), QString("[3,18.333,30.0]"));
}

QTEST_GUILESS_MAIN(TestMcpTools)
#include "test_mcptools.moc"
