#include "app/mcp/McpServer.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

using nlohmann::json;

namespace {
// The version without a handshake.
constexpr const char* kModernVersion = "2026-07-28";
// The versions that a client agrees on with initialize, the newest first. 2025-03-26 is left out, because its clients may put
// several messages in one line.
constexpr const char* kHandshakeVersions[] = {"2025-11-25", "2025-06-18", "2024-11-05"};

// The keys of _meta in version 2026-07-28.
constexpr const char* kVersionKey = "io.modelcontextprotocol/protocolVersion";
constexpr const char* kCapabilitiesKey = "io.modelcontextprotocol/clientCapabilities";
constexpr const char* kServerInfoKey = "io.modelcontextprotocol/serverInfo";

// How long a client may keep the list of tools and the answer to server/discover, which change only with the application.
constexpr int kKeepListMs = 3600000;

// The most levels of lists and objects in a message, far more than a case has. Each level takes room on the stack when the message is
// copied or written.
constexpr int kMostLevels = 100;

// The error codes of JSON-RPC, and the one of the protocol for a version that the server does not speak.
constexpr int kNotJson = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kUnknownMethod = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kInternalError = -32603;
constexpr int kUnsupportedVersion = -32022;

// A message that gets an error of the protocol instead of a result.
class ProtocolError : public std::runtime_error {
public:
	explicit ProtocolError(int errorCode, const std::string& message, json errorData = nullptr)
		: std::runtime_error(message), code(errorCode), data(std::move(errorData)) {}
	int code;
	json data; // null for none
};

// One line of JSON. The log of a run can hold bytes that are not UTF-8, which become the replacement character.
std::string lineOf(const json& value) {
	return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

// The text under key in object, or null when object is no object or holds no text there.
const std::string* textOf(const json& object, const char* key) {
	const auto member = object.find(key);
	return member == object.end() ? nullptr : member->get_ptr<const std::string*>();
}

// True when line has more than kMostLevels levels of lists and objects. A callback of the parser could count them as well, but then the
// time that it takes grows with the square of the number of objects in a list.
bool isTooDeep(const std::string& line) {
	int level = 0;
	bool inText = false;
	for (std::size_t i = 0; i < line.size() && level <= kMostLevels; ++i) {
		const char c = line[i];
		if (c == '\\')
			++i; // the next character is part of the text
		else if (c == '"')
			inText = !inText;
		else if (!inText && (c == '[' || c == '{'))
			++level;
		else if (!inText && (c == ']' || c == '}'))
			--level;
	}
	return level > kMostLevels;
}

// The name of a member in a message about it: "changes" and "changes[0].path".
std::string memberName(const std::string& parent, const std::string& key) {
	return parent.empty() ? key : parent + "." + key;
}

// "a whole number from 0 to 600" or "a number of 0 or more", after the type and the limits of schema.
std::string numberText(const json& schema) {
	std::string text = schema.at("type") == "integer" ? "a whole number" : "a number";
	if (schema.contains("maximum"))
		text += " from " + schema.at("minimum").dump() + " to " + schema.at("maximum").dump();
	else if (schema.contains("minimum"))
		text += " of " + schema.at("minimum").dump() + " or more";
	return text;
}

// True when value is a number of the type and within the limits of schema. A whole number such as 60.0 becomes an integer.
bool takeNumber(json& value, const json& schema) {
	const bool whole = schema.at("type") == "integer";
	if (!value.is_number())
		return false;
	const double number = value.get<double>();
	if ((schema.contains("minimum") && number < schema.at("minimum").get<double>())
		|| (schema.contains("maximum") && number > schema.at("maximum").get<double>())
		|| (whole && number != std::floor(number)))
		return false;
	if (whole && value.is_number_float())
		value = static_cast<long long>(number);
	return true;
}

std::string argumentProblem(json& value, const json& schema, const std::string& name);

// The same as argumentProblem for an object, whose missing members get their default.
std::string objectProblem(json& object, const json& schema, const std::string& name) {
	const json& properties = schema.at("properties");
	for (const auto& member : object.items()) {
		if (properties.contains(member.key()))
			continue;
		std::string known;
		for (const auto& property : properties.items())
			known += (known.empty() ? "" : ", ") + property.key();
		return "there is no " + memberName(name, member.key()) + (known.empty() ? "; the tool takes no arguments" : "; the names are " + known);
	}
	if (schema.contains("required"))
		for (const json& key : schema.at("required"))
			if (!object.contains(key.get_ref<const std::string&>()))
				return memberName(name, key.get<std::string>()) + " is missing";
	for (const auto& property : properties.items()) {
		const auto member = object.find(property.key());
		if (member != object.end()) {
			std::string problem = argumentProblem(*member, property.value(), memberName(name, property.key()));
			if (!problem.empty())
				return problem;
		} else if (property.value().contains("default")) {
			object[property.key()] = property.value().at("default");
		}
	}
	return {};
}

// What is wrong with value after schema (McpTool::inputSchema), with the name of the argument, or an empty text.
std::string argumentProblem(json& value, const json& schema, const std::string& name) {
	const std::string* type = textOf(schema, "type");
	if (type == nullptr)
		return {};
	if (*type == "object")
		return value.is_object() ? objectProblem(value, schema, name) : name + " must be an object";
	if (*type == "array") {
		if (!value.is_array())
			return name + " must be a list";
		for (std::size_t i = 0; i < value.size(); ++i) {
			std::string problem = argumentProblem(value[i], schema.at("items"), name + "[" + std::to_string(i) + "]");
			if (!problem.empty())
				return problem;
		}
		return {};
	}
	if (*type == "boolean")
		return value.is_boolean() ? std::string() : name + " must be true or false";
	if (*type == "string") {
		if (!value.is_string())
			return name + " must be a text";
		if (!schema.contains("enum"))
			return {};
		std::string choices;
		for (const json& choice : schema.at("enum")) {
			if (choice == value)
				return {};
			choices += (choices.empty() ? "" : ", ") + choice.get<std::string>();
		}
		return name + " must be one of " + choices;
	}
	return takeNumber(value, schema) ? std::string() : name + " must be " + numberText(schema);
}

// Checks the _meta of a request of version 2026-07-28.
void checkMeta(const json& meta) {
	const std::string* version = textOf(meta, kVersionKey);
	const auto capabilities = meta.find(kCapabilitiesKey);
	if (version == nullptr || capabilities == meta.end() || !capabilities->is_object())
		throw ProtocolError(kInvalidParams, std::string("A request needs ") + kVersionKey + ", a text, and " + kCapabilitiesKey + ", an object, in params._meta, unless the client sent initialize first.");
	if (*version != kModernVersion)
		throw ProtocolError(kUnsupportedVersion, "Unsupported protocol version", {{"supported", json::array({kModernVersion})}, {"requested", *version}});
}
} // namespace

McpToolError::McpToolError(const std::string& message, json details) : std::runtime_error(message), m_result(std::move(details)) {
	m_result["message"] = message;
}

McpServer::McpServer(const std::string& version, std::string instructions, std::vector<McpTool> tools,
	std::function<void(const std::string& line)> send)
	: m_serverInfo({{"name", "egtrain"}, {"version", version}}), m_instructions(std::move(instructions)), m_tools(std::move(tools)),
	  m_send(std::move(send)) {}

void McpServer::sendResult(const json& id, bool modern, json result) const {
	if (modern) {
		result["resultType"] = "complete";
		result["_meta"] = {{kServerInfoKey, m_serverInfo}};
	}
	m_send(lineOf({{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}}));
}

void McpServer::receive(const std::string& line) {
	if (line.find_first_not_of(" \t\r") == std::string::npos)
		return;
	json id; // null until the id of the message is known
	try {
		if (isTooDeep(line))
			throw ProtocolError(kInvalidRequest, "A message can have at most " + std::to_string(kMostLevels) + " levels of lists and objects.");
		const json message = json::parse(line, nullptr, false);
		if (message.is_discarded())
			throw ProtocolError(kNotJson, "The message is not JSON in UTF-8.");
		if (!message.is_object())
			throw ProtocolError(kInvalidRequest, "A message must be one JSON object. The server takes no lists of messages.");
		// The server sends no requests, so an answer from the client belongs to nothing.
		if (!message.contains("method") && (message.contains("result") || message.contains("error")))
			return;
		const auto messageId = message.find("id");
		if (messageId != message.end()) {
			if (!messageId->is_string() && !messageId->is_number())
				throw ProtocolError(kInvalidRequest, "The id of a request must be a text or a number.");
			id = *messageId;
		}
		const std::string* version = textOf(message, "jsonrpc");
		const std::string* method = textOf(message, "method");
		if (version == nullptr || *version != "2.0" || method == nullptr)
			throw ProtocolError(kInvalidRequest, "A message needs \"jsonrpc\": \"2.0\" and a method.");
		const auto givenParams = message.find("params");
		const json params = givenParams == message.end() ? json::object() : *givenParams;
		// A message without an id gets no reply. The only one that counts is that the client gave up on a call.
		if (id.is_null()) {
			const auto cancelled = params.find("requestId");
			if (*method == "notifications/cancelled" && cancelled != params.end())
				forgetCalls(*cancelled);
			return;
		}
		if (!params.is_object())
			throw ProtocolError(kInvalidParams, "params must be an object.");
		handleRequest(id, *method, params);
	} catch (const ProtocolError& error) {
		json description = {{"code", error.code}, {"message", error.what()}};
		if (!error.data.is_null())
			description["data"] = error.data;
		m_send(lineOf({{"jsonrpc", "2.0"}, {"id", id}, {"error", std::move(description)}}));
	}
}

void McpServer::forgetCalls(const json& id) {
	for (auto call = m_openCalls.begin(); call != m_openCalls.end();)
		call = call->second.id == id ? m_openCalls.erase(call) : std::next(call);
}

void McpServer::handleRequest(const json& id, const std::string& method, const json& params) {
	if (method == "initialize") {
		const json result = initializeResult(params);
		m_initialized = true;
		sendResult(id, false, result);
		return;
	}
	const auto givenMeta = params.find("_meta");
	const json meta = givenMeta == params.end() ? json::object() : *givenMeta;
	const bool namesVersion = meta.contains(kVersionKey) || meta.contains(kCapabilitiesKey);
	// Version 2026-07-28 has no ping. An older client may send one before initialize.
	if (method == "ping" && !namesVersion) {
		sendResult(id, false, json::object());
		return;
	}
	const bool modern = namesVersion || !m_initialized;
	const bool discovers = method == "server/discover" && modern;
	if (!discovers && method != "tools/list" && method != "tools/call")
		throw ProtocolError(kUnknownMethod, "Unknown method: " + method);
	if (modern)
		checkMeta(meta);
	if (method == "tools/call") {
		callTool(id, modern, params);
		return;
	}
	json result;
	if (discovers)
		result = {{"supportedVersions", json::array({kModernVersion})}, {"capabilities", {{"tools", json::object()}}}, {"instructions", m_instructions}};
	else
		result = toolList(params);
	if (modern) {
		result["ttlMs"] = kKeepListMs;
		result["cacheScope"] = "public";
	}
	sendResult(id, modern, std::move(result));
}

json McpServer::initializeResult(const json& params) const {
	const std::string* requested = textOf(params, "protocolVersion");
	if (requested == nullptr)
		throw ProtocolError(kInvalidParams, "initialize needs protocolVersion, a text.");
	const bool known = std::find(std::begin(kHandshakeVersions), std::end(kHandshakeVersions), *requested) != std::end(kHandshakeVersions);
	return {{"protocolVersion", known ? *requested : kHandshakeVersions[0]}, {"capabilities", {{"tools", json::object()}}},
		{"serverInfo", m_serverInfo}, {"instructions", m_instructions}};
}

json McpServer::toolList(const json& params) const {
	const auto cursor = params.find("cursor");
	if (cursor != params.end() && !cursor->is_null())
		throw ProtocolError(kInvalidParams, "The list of tools has one page, so there is no cursor.");
	json tools = json::array();
	for (const McpTool& tool : m_tools)
		tools.push_back({{"name", tool.name}, {"description", tool.description}, {"inputSchema", tool.inputSchema},
			{"annotations", {{"readOnlyHint", tool.readOnly}, {"destructiveHint", tool.destructive}, {"openWorldHint", false}}}});
	return {{"tools", std::move(tools)}};
}

void McpServer::callTool(const json& id, bool modern, const json& params) {
	const std::string* name = textOf(params, "name");
	if (name == nullptr)
		throw ProtocolError(kInvalidParams, "tools/call needs name, a text.");
	const auto tool = std::find_if(m_tools.begin(), m_tools.end(), [name](const McpTool& known) { return known.name == *name; });
	if (tool == m_tools.end())
		throw ProtocolError(kInvalidParams, "Unknown tool: " + *name);
	const auto given = params.find("arguments");
	json arguments = given == params.end() || given->is_null() ? json::object() : *given;
	if (!arguments.is_object())
		throw ProtocolError(kInvalidParams, "The arguments of a tool must be an object.");

	const unsigned long long call = ++m_lastCall;
	m_openCalls.emplace(call, OpenCall{id, modern});
	try {
		const std::string problem = objectProblem(arguments, tool->inputSchema, {});
		if (!problem.empty())
			throw McpToolError("Invalid arguments for " + *name + ": " + problem + ".");
		tool->call(arguments, [this, call](const json& result) { answer(call, result, false); });
	} catch (const McpToolError& error) {
		answer(call, error.result(), true);
	} catch (const std::exception& error) {
		m_openCalls.erase(call);
		throw ProtocolError(kInternalError, "The tool " + *name + " failed: " + error.what());
	}
}

void McpServer::answer(unsigned long long call, const json& content, bool isError) {
	const auto open = m_openCalls.find(call);
	if (open == m_openCalls.end())
		return;
	const OpenCall answered = std::move(open->second);
	m_openCalls.erase(open);
	sendResult(answered.id, answered.modern,
		{{"content", json::array({{{"type", "text"}, {"text", lineOf(content)}}})}, {"structuredContent", content}, {"isError", isError}});
}
