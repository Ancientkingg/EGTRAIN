#ifndef MCPSERVER_H
#define MCPSERVER_H

#include <nlohmann/json.hpp>

#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

/// \file
/// The Model Context Protocol of `QEGTRAIN --mcp`: a line of text in, lines of text out and a table of tools. Each line is one
/// JSON-RPC 2.0 message. The code knows nothing about cases and runs and touches no stream, thread or process. No Qt.
///
/// The protocol has two kinds of client, and one server serves both. A client of version 2026-07-28 names the version and its
/// capabilities in each request. An older one first agrees on a version with `initialize`. Of the features that a server can have,
/// this one has the tools only.

/// Answers the call of a tool with the object that the client gets. A tool can keep it and answer later, while the server handles
/// other messages. The first answer counts; an answer to a call that the client cancelled goes nowhere. Not to be used after the
/// server is gone.
using McpReply = std::function<void(const nlohmann::json& result)>;

/// A problem that the caller of a tool can solve, such as an unknown case. A tool throws it, and the client gets a result with
/// `isError` that holds the message, which has to say what to do.
class McpToolError : public std::runtime_error {
public:
	/// details is an object with keys that the result holds beside `message`, such as the diagnostics of a case.
	explicit McpToolError(const std::string& message, nlohmann::json details = nlohmann::json::object());
	/// The object that the client gets.
	const nlohmann::json& result() const { return m_result; }

private:
	nlohmann::json m_result;
};

/// A tool that a client can call.
struct McpTool {
	std::string name;		 ///< The name by which a client calls it.
	std::string description; ///< What it does and when to use it, for the client.
	/// The JSON Schema of the arguments: an object with `properties` and, when an argument has to be given, `required`. The server
	/// checks each call against it and fills in the defaults. It knows the keywords type, description, default, enum, minimum,
	/// maximum, items, properties and required, and refuses a name that is not in properties. An integer has both limits.
	nlohmann::json inputSchema;
	/// Handles a call whose arguments fit the schema. It answers reply, at once or later, or throws McpToolError.
	std::function<void(const nlohmann::json& arguments, const McpReply& reply)> call;
	bool readOnly = true;	  ///< The hint of the protocol that the tool changes nothing.
	bool destructive = false; ///< The hint of the protocol that the tool takes something away.
};

/// Handles the messages of one client.
class McpServer {
public:
	/// version is the version of the application and instructions the text that tells a client how to use the tools. send gets each
	/// message for the client as one line, without its end.
	McpServer(const std::string& version, std::string instructions, std::vector<McpTool> tools,
		std::function<void(const std::string& line)> send);

	/// Handles one line from the client and sends the reply, unless a tool answers later or the line needs none.
	void receive(const std::string& line);

private:
	/// A call that waits for its answer.
	struct OpenCall {
		nlohmann::json id;	 ///< The id of the request.
		bool modern = false; ///< True for a request of version 2026-07-28.
	};

	/// Sends the result of a request. A request of version 2026-07-28 also gets the keys that this version adds to each result.
	void sendResult(const nlohmann::json& id, bool modern, nlohmann::json result) const;
	/// Drops the open calls with this id, so that their answers go nowhere.
	void forgetCalls(const nlohmann::json& id);
	/// Handles a message with an id. Throws the error of the protocol when there is one.
	void handleRequest(const nlohmann::json& id, const std::string& method, const nlohmann::json& params);
	/// The result of `initialize` for the version that the client asks for.
	nlohmann::json initializeResult(const nlohmann::json& params) const;
	/// The result of `tools/list`.
	nlohmann::json toolList(const nlohmann::json& params) const;
	/// Handles `tools/call`.
	void callTool(const nlohmann::json& id, bool modern, const nlohmann::json& params);
	/// Sends the result of an open call, once.
	void answer(unsigned long long call, const nlohmann::json& content, bool isError);

	nlohmann::json m_serverInfo;
	std::string m_instructions;
	std::vector<McpTool> m_tools;
	std::function<void(const std::string& line)> m_send;
	bool m_initialized = false;							// the client sent initialize, so requests without version are of an older one
	unsigned long long m_lastCall = 0;					// number of the last call
	std::map<unsigned long long, OpenCall> m_openCalls; // by number
};

#endif // MCPSERVER_H
