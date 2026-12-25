#ifndef MCPRUNS_H
#define MCPRUNS_H

#include "app/mcp/McpServer.h"

#include <nlohmann/json.hpp>

#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <filesystem>
#include <map>
#include <string>

struct SceneModel;

/// \file
/// The runs of `QEGTRAIN --mcp`: child processes of the application that simulate a case without a window, so that a run that fails
/// does not take the server along. Uses Qt Core and the event loop of the thread that owns the object.

/// The runs in the work folder of a server. Each has a folder, run-1, run-2 and so on, with
///   - run.json, its record: the case, the options, the start and end time, the state, the exit code, the messages and the summary,
///   - log.txt, the lines that the run printed,
///   - Output/<case>, the files that it wrote.
///
/// The state in a record is running, completed, failed, stopped (by stop()) or interrupted (its server ended before it did). The
/// records stay readable when the server is started again. Two servers can use one folder: each run has a lock file while it goes on,
/// and only the server that started it can stop it or wait for it. The other one reads its progress from run.json, which is a second
/// behind at most. The functions throw McpToolError for what the caller can solve.
class McpRuns : public QObject {
public:
	/// folder is the folder that holds the folders of the runs, and program the application.
	McpRuns(std::filesystem::path folder, QString program);
	/// Ends the runs that go on, as endAll() does.
	~McpRuns() override;

	/// Starts a run of scene, a case that can run, and returns its name. arguments are the options of the command line. details is
	/// what the record says of the case and the options, with the length of the run in `horizon_seconds`.
	std::string start(const QStringList& arguments, nlohmann::json details, SceneModel scene);
	/// The record of the run with this name.
	nlohmann::json record(const std::string& run) const;
	/// Answers reply with the record of the run when it has ended, or after this many seconds when it goes on.
	void answerAtEnd(const std::string& run, int seconds, const McpReply& reply);
	/// Stops the run and answers reply with its record. A run that has ended keeps its state.
	void stop(const std::string& run, const McpReply& reply);
	/// The records of the runs without their messages and summary, the newest first.
	nlohmann::json list() const;
	/// The folder of the run with this name.
	std::filesystem::path folderOf(const std::string& run) const;
	/// Ends the runs that go on, which get the state interrupted. The calls that wait for them get no answer.
	void endAll();

private:
	/// A run that goes on.
	struct Running;

	/// Reads what the run printed since the last time.
	static void readOutput(Running& running);
	/// Completes the record of a run that has ended, answers the calls that wait for it and forgets it.
	void finish(Running& running);

	std::filesystem::path m_folder;
	QString m_program;
	QProcessEnvironment m_environment;		   // of the runs; read once, because on macOS each reading leaves memory behind
	std::map<std::string, Running*> m_running; // by name; children of this object
};

#endif // MCPRUNS_H
