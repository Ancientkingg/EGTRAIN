// Tests of the protocol of the MCP server (app/mcp/McpServer.h): the versions with and without a handshake, the errors, the check
// of the arguments of a tool and the calls that are answered later. The tools are made up; no process, stream or case.

#include "app/mcp/McpServer.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTest>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using nlohmann::json;

const char* const kEchoSchema = R"({"type": "object", "additionalProperties": false, "required": ["text"], "properties": {
	"text": {"type": "string"},
	"count": {"type": "integer", "minimum": 1, "maximum": 5, "default": 2},
	"ratio": {"type": "number", "minimum": 0},
	"level": {"type": "string", "enum": ["low", "high"]},
	"loud": {"type": "boolean"},
	"changes": {"type": "array", "items": {"type": "object", "required": ["path"], "properties": {"path": {"type": "string"}, "value": {}}}}}})";

QString shown(const json& value) {
	return QString::fromStdString(value.dump());
}

// The params of a request of version 2026-07-28.
json modern(json params = json::object()) {
	params["_meta"] = {{"io.modelcontextprotocol/protocolVersion", "2026-07-28"}, {"io.modelcontextprotocol/clientCapabilities", json::object()}};
	return params;
}

// A server with a few tools, and what it sends.
struct Session {
	std::vector<json> sent;
	bool oneLineEach = true;
	std::vector<McpReply> waiting; // the calls of the tool wait
	McpServer server;

	Session() : server("1.2.3", "Call echo.", tools(), [this](const std::string& line) { keep(line); }) {}

	void keep(const std::string& line) {
		oneLineEach = oneLineEach && line.find('\n') == std::string::npos;
		sent.push_back(json::parse(line));
	}

	std::vector<McpTool> tools() {
		const json noArguments = json::parse(R"({"type": "object", "properties": {}})");
		return {
			{"echo", "Answers with its arguments.", json::parse(kEchoSchema), [](const json& arguments, const McpReply& reply) { reply(arguments); }},
			{"wait", "Answers when the test does.", noArguments, [this](const json&, const McpReply& reply) { waiting.push_back(reply); }, false},
			{"refuse", "Fails in a way that the caller can solve.", noArguments,
				[](const json&, const McpReply&) { throw McpToolError("Choose another one.", {{"known", json::array({"a", "b"})}}); }, false, true},
			{"break", "Fails in another way.", noArguments, [](const json&, const McpReply&) { throw std::runtime_error("out of order"); }},
		};
	}

	// Sends a line and returns the message that the server sends for it, or null when it is not exactly one.
	json send(const std::string& line) {
		sent.clear();
		server.receive(line);
		return sent.size() == 1 ? sent.front() : json();
	}

	json request(const char* method, const json& params = json::object(), const json& id = 1) {
		return send(json({{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}}).dump());
	}

	void notify(const char* method, const json& params = json::object()) {
		server.receive(json({{"jsonrpc", "2.0"}, {"method", method}, {"params", params}}).dump());
	}

	json initialize(const char* version = "2025-11-25") {
		return request("initialize", {{"protocolVersion", version}, {"capabilities", json::object()}, {"clientInfo", {{"name", "test"}, {"version", "1"}}}});
	}

	json call(const char* tool, const json& arguments = json::object(), const json& id = 1) {
		return request("tools/call", {{"name", tool}, {"arguments", arguments}}, id);
	}
};
} // namespace

class TestMcpServer : public QObject {
	Q_OBJECT

private slots:
	void agreesOnVersion_data();
	void agreesOnVersion();
	void servesHandshakeClient();
	void servesClientWithoutHandshake();
	void refusesRequestWithoutVersion_data();
	void refusesRequestWithoutVersion();
	void protocolErrors_data();
	void protocolErrors();
	void limitsLevels();
	void readsLongListQuickly();
	void repliesOnlyToRequests();
	void checksArguments_data();
	void checksArguments();
	void fillsInDefaults();
	void reportsToolErrors();
	void answersWaitingCallsInAnyOrder();
	void forgetsCancelledCall();
	void sendsOneLinePerMessage();
};

void TestMcpServer::agreesOnVersion_data() {
	QTest::addColumn<QString>("asked");
	QTest::addColumn<QString>("answered");
	QTest::newRow("newest") << "2025-11-25" << "2025-11-25";
	QTest::newRow("middle") << "2025-06-18" << "2025-06-18";
	QTest::newRow("oldest") << "2024-11-05" << "2024-11-05";
	QTest::newRow("with lists of messages") << "2025-03-26" << "2025-11-25";
	QTest::newRow("without a handshake") << "2026-07-28" << "2025-11-25";
	QTest::newRow("unknown") << "2099-01-01" << "2025-11-25";
}

void TestMcpServer::agreesOnVersion() {
	QFETCH(QString, asked);
	QFETCH(QString, answered);
	Session session;
	const json reply = session.initialize(asked.toUtf8().constData());
	QCOMPARE(shown(reply.at("result").at("protocolVersion")), QString("\"" + answered + "\""));
}

void TestMcpServer::servesHandshakeClient() {
	Session session;
	const json welcome = session.initialize();
	QCOMPARE(shown(welcome), shown({{"jsonrpc", "2.0"}, {"id", 1}, {"result", {{"protocolVersion", "2025-11-25"}, {"capabilities", {{"tools", json::object()}}}, {"serverInfo", {{"name", "egtrain"}, {"version", "1.2.3"}}}, {"instructions", "Call echo."}}}}));
	session.notify("notifications/initialized");
	QCOMPARE(shown(session.request("ping").at("result")), QString("{}"));

	const json list = session.request("tools/list").at("result");
	QCOMPARE(list.size(), std::size_t(1)); // only tools
	QCOMPARE(list.at("tools").size(), std::size_t(4));
	const json& echo = list.at("tools")[0];
	QCOMPARE(shown(echo.at("name")), QString("\"echo\""));
	QCOMPARE(shown(echo.at("inputSchema")), shown(json::parse(kEchoSchema)));
	QCOMPARE(shown(echo.at("annotations")), QString(R"({"destructiveHint":false,"openWorldHint":false,"readOnlyHint":true})"));
	QCOMPARE(shown(list.at("tools")[2].at("annotations")), QString(R"({"destructiveHint":true,"openWorldHint":false,"readOnlyHint":false})"));

	const json result = session.call("echo", {{"text", "a"}, {"count", 1}}).at("result");
	QCOMPARE(shown(result), shown({{"content", json::array({{{"type", "text"}, {"text", R"({"count":1,"text":"a"})"}}})}, {"structuredContent", {{"count", 1}, {"text", "a"}}}, {"isError", false}}));
}

void TestMcpServer::servesClientWithoutHandshake() {
	Session session;
	const json discovered = session.request("server/discover", modern()).at("result");
	QCOMPARE(shown(discovered.at("supportedVersions")), QString(R"(["2026-07-28"])"));
	QCOMPARE(shown(discovered.at("capabilities")), QString(R"({"tools":{}})"));
	QCOMPARE(shown(discovered.at("instructions")), QString("\"Call echo.\""));

	const json list = session.request("tools/list", modern()).at("result");
	QCOMPARE(list.at("tools").size(), std::size_t(4));
	for (const json& result : {discovered, list}) {
		QVERIFY(result.at("ttlMs").is_number_integer());
		QCOMPARE(shown(result.at("cacheScope")), QString("\"public\""));
	}

	const json called = session.request("tools/call", modern({{"name", "echo"}, {"arguments", {{"text", "a"}, {"count", 1}}}})).at("result");
	QCOMPARE(shown(called.at("structuredContent")), QString(R"({"count":1,"text":"a"})"));
	QVERIFY(!called.contains("ttlMs"));
	for (const json& result : {discovered, list, called}) {
		QCOMPARE(shown(result.at("resultType")), QString("\"complete\""));
		QCOMPARE(shown(result.at("_meta").at("io.modelcontextprotocol/serverInfo")), QString(R"({"name":"egtrain","version":"1.2.3"})"));
	}

	// One process serves both kinds of client, also in turn.
	session.initialize();
	QVERIFY(!session.request("tools/list").at("result").contains("resultType"));
	QVERIFY(session.request("tools/list", modern()).at("result").contains("resultType"));
}

void TestMcpServer::refusesRequestWithoutVersion_data() {
	QTest::addColumn<QByteArray>("method");
	QTest::addColumn<QByteArray>("meta");
	QTest::addColumn<int>("code");
	const QByteArray version = R"("io.modelcontextprotocol/protocolVersion": "2026-07-28")";
	const QByteArray capabilities = R"("io.modelcontextprotocol/clientCapabilities": {})";
	QTest::newRow("no _meta") << QByteArray("tools/list") << QByteArray("null") << -32602;
	QTest::newRow("no version") << QByteArray("tools/list") << QByteArray("{" + capabilities + "}") << -32602;
	QTest::newRow("no capabilities") << QByteArray("tools/list") << QByteArray("{" + version + "}") << -32602;
	QTest::newRow("another version") << QByteArray("tools/list") << QByteArray(R"({"io.modelcontextprotocol/protocolVersion": "2027-01-01", )" + capabilities + "}") << -32022;
	QTest::newRow("a method that the version does not have") << QByteArray("ping") << QByteArray("{" + version + ", " + capabilities + "}") << -32601;
}

void TestMcpServer::refusesRequestWithoutVersion() {
	QFETCH(QByteArray, method);
	QFETCH(QByteArray, meta);
	QFETCH(int, code);
	Session session;
	const json reply = session.request(method.constData(), {{"_meta", json::parse(meta.toStdString())}});
	QCOMPARE(reply.at("error").at("code").get<int>(), code);
	if (code == -32022)
		QCOMPARE(shown(reply.at("error").at("data")), QString(R"({"requested":"2027-01-01","supported":["2026-07-28"]})"));
}

void TestMcpServer::protocolErrors_data() {
	QTest::addColumn<QByteArray>("line");
	QTest::addColumn<int>("code");
	QTest::addColumn<QString>("id");
	QTest::newRow("broken JSON") << QByteArray(R"({"jsonrpc": "2.0", "id": 1,)") << -32700 << "null";
	QTest::newRow("not UTF-8") << QByteArray("{\"jsonrpc\": \"2.0\", \"id\": 1, \"method\": \"\xff\"}") << -32700 << "null";
	QTest::newRow("a list of messages") << QByteArray(R"([{"jsonrpc": "2.0", "id": 1, "method": "ping"}])") << -32600 << "null";
	QTest::newRow("a list in a list, 100000 times") << R"({"jsonrpc": "2.0", "id": 1, "method": "ping", "params": )" + QByteArray(100000, '[') + QByteArray(100000, ']') + "}" << -32600 << "null";
	QTest::newRow("no jsonrpc") << QByteArray(R"({"id": 1, "method": "ping"})") << -32600 << "1";
	QTest::newRow("no method") << QByteArray(R"({"jsonrpc": "2.0", "id": "a"})") << -32600 << "\"a\"";
	QTest::newRow("an id that is a list") << QByteArray(R"({"jsonrpc": "2.0", "id": [1], "method": "ping"})") << -32600 << "null";
	QTest::newRow("params that are a list") << QByteArray(R"({"jsonrpc": "2.0", "id": 1, "method": "tools/list", "params": [1]})") << -32602 << "1";
	QTest::newRow("unknown method") << QByteArray(R"({"jsonrpc": "2.0", "id": "a", "method": "resources/list"})") << -32601 << "\"a\"";
	QTest::newRow("discovery after a handshake") << QByteArray(R"({"jsonrpc": "2.0", "id": 1, "method": "server/discover"})") << -32601 << "1";
	QTest::newRow("a page that does not exist") << QByteArray(R"({"jsonrpc": "2.0", "id": 1, "method": "tools/list", "params": {"cursor": "2"}})") << -32602 << "1";
	QTest::newRow("a call without a name") << QByteArray(R"({"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {}})") << -32602 << "1";
	QTest::newRow("unknown tool") << QByteArray(R"({"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": "shout"}})") << -32602 << "1";
	QTest::newRow("arguments that are a list") << QByteArray(R"({"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": "echo", "arguments": ["a"]}})") << -32602 << "1";
	QTest::newRow("a tool that breaks") << QByteArray(R"({"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": "break"}})") << -32603 << "1";
}

void TestMcpServer::protocolErrors() {
	QFETCH(QByteArray, line);
	QFETCH(int, code);
	QFETCH(QString, id);
	Session session;
	session.initialize();
	const json reply = session.send(line.toStdString());
	QCOMPARE(reply.at("error").at("code").get<int>(), code);
	QCOMPARE(shown(reply.at("id")), id);
	QVERIFY(!reply.at("error").at("message").get<std::string>().empty());
	// The server goes on.
	QCOMPARE(shown(session.request("ping", json::object(), "next")), QString(R"({"id":"next","jsonrpc":"2.0","result":{}})"));
}

void TestMcpServer::limitsLevels() {
	Session session;
	session.initialize();
	// The message and its params are the first two levels.
	const auto withLists = [](std::size_t lists) {
		return R"({"jsonrpc": "2.0", "id": 1, "method": "ping", "params": {"text": "\\", "list": )" + std::string(lists, '[') + std::string(lists, ']') + "}}";
	};
	QVERIFY(session.send(withLists(98)).contains("result"));
	QCOMPARE(session.send(withLists(99)).at("error").at("code").get<int>(), -32600);
	// Brackets in a text are no levels, also after a quote in it.
	const std::string text = "\"" + std::string(200, '[');
	QCOMPARE(shown(session.call("echo", {{"text", text}}).at("result").at("structuredContent").at("text")), shown(text));
}

// The time to read a list grows with its length and not with the square of it.
void TestMcpServer::readsLongListQuickly() {
	Session session;
	session.initialize();
	std::string line = R"({"jsonrpc": "2.0", "id": 1, "method": "ping", "params": {"list": [{})";
	for (int i = 1; i < 200000; ++i)
		line += ", {}";
	line += "]}}";
	QElapsedTimer timer;
	timer.start();
	QVERIFY(session.send(line).contains("result"));
	QCOMPARE_LT(timer.elapsed(), qint64(10000));
}

void TestMcpServer::repliesOnlyToRequests() {
	Session session;
	session.initialize();
	session.sent.clear();
	session.notify("notifications/initialized");
	session.notify("notifications/unknown");
	session.notify("tools/call", {{"name", "wait"}, {"arguments", json::object()}});
	session.server.receive(R"({"jsonrpc": "2.0", "id": 7, "result": {}})");
	session.server.receive(R"({"jsonrpc": "2.0", "id": 8, "error": {"code": 1, "message": "no"}})");
	session.server.receive("");
	session.server.receive("\r");
	QCOMPARE(session.sent.size(), std::size_t(0));
	QCOMPARE(session.waiting.size(), std::size_t(0));
}

void TestMcpServer::checksArguments_data() {
	QTest::addColumn<QByteArray>("arguments");
	QTest::addColumn<QString>("problem");
	const QByteArray limits = "count must be a whole number from 1 to 5";
	QTest::newRow("all fit") << QByteArray(R"({"text": "a", "count": 5, "ratio": 0.5, "level": "high", "loud": true, "changes": [{"path": "/a", "value": [1]}]})") << "";
	QTest::newRow("a whole number with a point") << QByteArray(R"({"text": "a", "count": 3.0})") << "";
	QTest::newRow("missing") << QByteArray("{}") << "text is missing";
	QTest::newRow("unknown") << QByteArray(R"({"text": "a", "volume": 1})") << "there is no volume; the names are changes, count, level, loud, ratio, text";
	QTest::newRow("no text") << QByteArray(R"({"text": 1})") << "text must be a text";
	QTest::newRow("too small") << QByteArray(R"({"text": "a", "count": 0})") << limits.constData();
	QTest::newRow("too large") << QByteArray(R"({"text": "a", "count": 1e300})") << limits.constData();
	QTest::newRow("no whole number") << QByteArray(R"({"text": "a", "count": 1.5})") << limits.constData();
	QTest::newRow("a number in a text") << QByteArray(R"({"text": "a", "count": "3"})") << limits.constData();
	QTest::newRow("negative") << QByteArray(R"({"text": "a", "ratio": -0.1})") << "ratio must be a number of 0 or more";
	QTest::newRow("no choice") << QByteArray(R"({"text": "a", "level": "middle"})") << "level must be one of low, high";
	QTest::newRow("no yes or no") << QByteArray(R"({"text": "a", "loud": 1})") << "loud must be true or false";
	QTest::newRow("no list") << QByteArray(R"({"text": "a", "changes": {}})") << "changes must be a list";
	QTest::newRow("no object in a list") << QByteArray(R"({"text": "a", "changes": [1]})") << "changes[0] must be an object";
	QTest::newRow("missing in a list") << QByteArray(R"({"text": "a", "changes": [{"path": "/a"}, {"value": 1}]})") << "changes[1].path is missing";
	QTest::newRow("unknown in a list") << QByteArray(R"({"text": "a", "changes": [{"path": "/a", "from": 1}]})") << "there is no changes[0].from; the names are path, value";
}

void TestMcpServer::checksArguments() {
	QFETCH(QByteArray, arguments);
	QFETCH(QString, problem);
	Session session;
	session.initialize();
	const json result = session.call("echo", json::parse(arguments.toStdString())).at("result");
	QCOMPARE(result.at("isError").get<bool>(), !problem.isEmpty());
	if (!problem.isEmpty())
		QCOMPARE(shown(result.at("structuredContent")), shown({{"message", "Invalid arguments for echo: " + problem.toStdString() + "."}}));
}

void TestMcpServer::fillsInDefaults() {
	Session session;
	session.initialize();
	QCOMPARE(shown(session.call("echo", {{"text", "a"}}).at("result").at("structuredContent")), QString(R"({"count":2,"text":"a"})"));
	// The arguments themselves can be left out as well.
	QCOMPARE(shown(session.request("tools/call", {{"name", "echo"}}).at("result").at("structuredContent")), QString(R"({"message":"Invalid arguments for echo: text is missing."})"));
	QCOMPARE(shown(session.call("wait", {{"text", "a"}}).at("result").at("structuredContent")), QString(R"({"message":"Invalid arguments for wait: there is no text; the tool takes no arguments."})"));
}

void TestMcpServer::reportsToolErrors() {
	Session session;
	session.initialize();
	const json result = session.call("refuse").at("result");
	QCOMPARE(result.at("isError").get<bool>(), true);
	QCOMPARE(shown(result.at("structuredContent")), QString(R"({"known":["a","b"],"message":"Choose another one."})"));
	QCOMPARE(shown(result.at("content")[0].at("text")), shown(result.at("structuredContent").dump()));
}

void TestMcpServer::answersWaitingCallsInAnyOrder() {
	Session session;
	session.initialize();
	QVERIFY(session.call("wait", json::object(), 5).is_null());
	QVERIFY(session.call("wait", json::object(), "six").is_null());
	QCOMPARE(session.waiting.size(), std::size_t(2));
	QCOMPARE(shown(session.call("echo", {{"text", "meanwhile"}}, 7).at("id")), QString("7"));

	session.sent.clear();
	session.waiting[1]({{"n", 2}});
	session.waiting[0]({{"n", 1}});
	session.waiting[0]({{"n", 3}}); // the first answer counts
	QCOMPARE(session.sent.size(), std::size_t(2));
	QCOMPARE(shown(session.sent[0].at("id")), QString("\"six\""));
	QCOMPARE(shown(session.sent[0].at("result").at("structuredContent")), QString(R"({"n":2})"));
	QCOMPARE(shown(session.sent[1].at("id")), QString("5"));
	QCOMPARE(shown(session.sent[1].at("result").at("structuredContent")), QString(R"({"n":1})"));
}

void TestMcpServer::forgetsCancelledCall() {
	Session session;
	session.initialize();
	session.call("wait", json::object(), 5);
	session.call("wait", json::object(), 6);
	session.sent.clear();
	session.notify("notifications/cancelled", {{"requestId", 5}, {"reason", "no longer needed"}});
	session.notify("notifications/cancelled", {{"requestId", "5"}}); // another id, which no call has
	session.waiting[0]({{"n", 1}});
	QCOMPARE(session.sent.size(), std::size_t(0));
	session.waiting[1]({{"n", 2}});
	QCOMPARE(session.sent.size(), std::size_t(1));
	QCOMPARE(shown(session.sent[0].at("id")), QString("6"));
}

void TestMcpServer::sendsOneLinePerMessage() {
	Session session;
	session.initialize();
	std::string longText;
	while (longText.size() < 200000)
		longText += "L\xc3\xadne \"x\"\n";
	const json result = session.call("echo", {{"text", longText}}).at("result");
	QCOMPARE(QString::fromStdString(result.at("structuredContent").at("text").get<std::string>()), QString::fromStdString(longText));
	QCOMPARE(QString::fromStdString(json::parse(result.at("content")[0].at("text").get<std::string>()).at("text").get<std::string>()), QString::fromStdString(longText));

	// The log of a run can hold bytes that are not UTF-8.
	session.call("wait");
	session.sent.clear();
	session.waiting[0]({{"line", "a\xff"
								 "b"}});
	QCOMPARE(QString::fromStdString(session.sent.at(0).at("result").at("structuredContent").at("line").get<std::string>()), QStringLiteral("a\uFFFDb"));
	QVERIFY(session.oneLineEach);
}

QTEST_APPLESS_MAIN(TestMcpServer)
#include "test_mcpserver.moc"
