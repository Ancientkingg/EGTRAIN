// Before Qt, whose keyword signals hides a member of SceneModel.
#include "scene/SceneModel.h"

#include "app/mcp/McpResults.h"
#include "app/mcp/McpRuns.h"
#include "scene/StagedDirectory.h"
#include "scene/Utf8Path.h"

#include <QDateTime>
#include <QLockFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
// The most runs that go on at once. A computer with fewer processor cores takes one for each.
constexpr int kMostRuns = 4;
// The most messages in a record. log.txt has all of them.
constexpr std::size_t kMostMessages = 20;
// What a run prints before the number of simulated seconds, once in 100 steps.
constexpr char kProgress[] = "Time of simulation is ";
// How far run.json can be behind what a run that goes on has printed.
constexpr std::chrono::seconds kRecordDelay(1);

QString qtPath(const fs::path& path) {
	return QString::fromStdString(path.u8string());
}

std::string timeNow() {
	return QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
}

// The environment of the runs, without the folder for their output.
QProcessEnvironment runEnvironment() {
	QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
	environment.insert(QStringLiteral("QEGTRAIN_DISABLE_UPDATES"), QStringLiteral("1"));
	// A rule for the log could hide the progress, and a log file would be shared by all runs.
	environment.remove(QStringLiteral("EGTRAIN_LOG"));
	environment.remove(QStringLiteral("EGTRAIN_LOG_FILE"));
	return environment;
}

// The number in the name of a run, or 0 for a text that is no such name.
int runNumber(const std::string& name) {
	if (name.compare(0, 4, "run-") != 0)
		return 0;
	int number = 0;
	std::from_chars(name.data() + 4, name.data() + name.size(), number);
	return number > 0 && name == "run-" + std::to_string(number) ? number : 0;
}

// The numbers of the runs in folder, the newest first.
std::vector<int> runNumbers(const fs::path& folder) {
	std::vector<int> numbers;
	std::error_code ec;
	for (fs::directory_iterator entry(folder, ec), end; !ec && entry != end; entry.increment(ec))
		if (const int number = runNumber(entry->path().filename().u8string()))
			numbers.push_back(number);
	std::sort(numbers.begin(), numbers.end(), std::greater<>());
	return numbers;
}

// Calls action until it returns true, for a fifth of a second at most. On Windows run.json cannot be replaced while a virus scanner or
// another server has it open, nor read at the moment in which it is replaced.
void tryUntilDone(const std::function<bool()>& action) {
	for (int tries = 0; tries < 20 && !action(); ++tries)
		QThread::msleep(10);
}

// Replaces run.json at once, so that a reader never finds half of it. Returns false when it cannot be written.
bool writeRecord(const fs::path& folder, const json& record) {
	const std::string text = record.dump(4, ' ', false, json::error_handler_t::replace) + "\n";
	QSaveFile file(qtPath(folder / "run.json"));
	return file.open(QIODevice::WriteOnly) && file.write(text.data(), static_cast<qint64>(text.size())) == static_cast<qint64>(text.size())
		&& file.commit();
}

// The lock of a run, which the server that started it holds while it goes on. A lock whose server is gone is free.
std::unique_ptr<QLockFile> lockOf(const fs::path& folder) {
	auto lock = std::make_unique<QLockFile>(qtPath(folder / "run.lock"));
	lock->setStaleLockTime(0);
	return lock;
}

// The run.json in folder.
json readRecord(const fs::path& folder) {
	std::string text;
	tryUntilDone([&folder, &text] { return readFileBytes(folder / "run.json", text); });
	json record = json::parse(text, nullptr, false);
	if (!record.is_object() || !record.value("state", json()).is_string() || !record.value("output", json()).is_string())
		throw McpToolError("The file " + (folder / "run.json").u8string() + " is damaged.");
	return record;
}

// The record in folder of a run that this server did not start or that has ended. A run whose server ended first is interrupted.
json storedRecord(const fs::path& folder) {
	json record = readRecord(folder);
	if (record.at("state") != "running")
		return record;
	const std::unique_ptr<QLockFile> lock = lockOf(folder);
	if (!lock->tryLock())
		return record;
	// The other server writes the end of the run before it gives the lock free.
	record = readRecord(folder);
	if (record.at("state") == "running") {
		record["state"] = "interrupted";
		writeRecord(folder, record);
	}
	return record;
}

// The record of the run in folder as a client gets it: with the whole path of its output.
json shownRecord(const fs::path& folder, json record) {
	record["output"] = (folder / pathFromUtf8(record.at("output").get<std::string>())).u8string();
	return record;
}

// Takes the complete lines out of text, without the empty ones. A carriage return ends a line too, as the progress starts with one.
std::vector<std::string> takeLines(std::string& text) {
	std::vector<std::string> lines;
	std::size_t start = 0;
	for (std::size_t end = text.find_first_of("\r\n"); end != std::string::npos; end = text.find_first_of("\r\n", start)) {
		if (end > start)
			lines.push_back(text.substr(start, end - start));
		start = end + 1;
	}
	text.erase(0, start);
	return lines;
}
} // namespace

/// A run that goes on: its process, its files and what it has printed. The McpRuns that started it owns it.
struct McpRuns::Running : public QObject {
	json record;							///< What run.json holds. updateRecord() puts the progress and the messages in it.
	SceneModel scene;						///< The case of the run, for the summary.
	fs::path folder;						///< The folder of the run, such as runs/run-1.
	std::unique_ptr<QLockFile> lock;		///< run.lock, held until run.json says how the run ended.
	std::ofstream log;						///< log.txt.
	QProcess process;						///< The application that simulates the case.
	QTimer recordTimer;						///< Writes run.json, so that another server on the folder can follow the run.
	std::string output;						///< The last line of standard output, until its end.
	std::string errors;						///< The last line of standard error, until its end.
	int simulated = 0;						///< The time that the run has reached, in seconds after its start.
	std::vector<std::string> warnings;		///< The first warnings on standard error, at most kMostMessages.
	std::vector<std::string> otherMessages; ///< The same for its other lines, such as why the run failed, and for the lock-ups on standard output.
	std::size_t messageCount = 0;			///< The number of all lines that addMessage() got.
	std::string endedAs;					///< The state of the run after the server killed its process, empty until then.
	std::vector<McpReply> waiting;			///< The calls that get the record at the end. Some have an answer by then.

	/// Takes the simulated time from a line of standard output, when it has one.
	void readProgress(const std::string& line) {
		const std::size_t found = line.find(kProgress);
		if (found != std::string::npos)
			simulated = std::max(simulated, std::atoi(line.c_str() + found + sizeof(kProgress) - 1));
	}

	/// Counts a message of the run and keeps it when there is room for it.
	void addMessage(const std::string& line) {
		++messageCount;
		std::vector<std::string>& messages = line.rfind("warning ", 0) == 0 ? warnings : otherMessages;
		if (messages.size() < kMostMessages)
			messages.push_back(line);
	}

	/// Brings the record up to date with what the run printed, and returns it as a client gets it.
	json updateRecord() {
		std::vector<std::string> messages = otherMessages;
		messages.insert(messages.end(), warnings.begin(), warnings.end());
		messages.resize(std::min(messages.size(), kMostMessages));
		record["simulated_seconds"] = simulated;
		record["messages"] = messages;
		record["messages_left_out"] = messageCount - messages.size();
		return shownRecord(folder, record);
	}
};

McpRuns::McpRuns(fs::path folder, QString program)
	: m_folder(std::move(folder)), m_program(std::move(program)), m_environment(runEnvironment()) {}

McpRuns::~McpRuns() {
	endAll();
}

std::string McpRuns::start(const QStringList& arguments, json details, SceneModel scene) {
	const int most = std::clamp(QThread::idealThreadCount(), 1, kMostRuns);
	if (static_cast<int>(m_running.size()) >= most) {
		std::string names;
		for (const auto& going : m_running)
			names += (names.empty() ? "" : ", ") + going.first;
		throw McpToolError("No other run can go on beside " + names + ". Wait for one with get_run or stop one with stop_run.");
	}
	const auto cannotWrite = [this]() { return McpToolError("Cannot write in " + m_folder.u8string()); };
	const std::vector<int> numbers = runNumbers(m_folder);
	int number = numbers.empty() ? 1 : numbers.front() + 1;
	std::error_code ec;
	// Another server can take the number at the same time. The one that makes the folder has it.
	for (; !fs::create_directory(m_folder / ("run-" + std::to_string(number)), ec); ++number)
		if (ec)
			throw cannotWrite();
	const std::string name = "run-" + std::to_string(number);

	auto created = std::make_unique<Running>();
	Running* const running = created.get();
	running->folder = m_folder / name;
	running->lock = lockOf(running->folder);
	running->log.open(running->folder / "log.txt", std::ios::binary);
	running->record = std::move(details);
	running->record["run"] = name;
	running->record["state"] = "running";
	running->record["started"] = timeNow();
	running->record["ended"] = nullptr;
	running->record["exit_code"] = nullptr;
	running->record["summary"] = nullptr;
	running->record["output"] = "Output/" + sceneOutputDirectoryComponent(scene.name);
	running->scene = std::move(scene);
	running->updateRecord();
	if (!running->lock->tryLock() || !running->log || !writeRecord(running->folder, running->record))
		throw cannotWrite();

	running->recordTimer.setSingleShot(true);
	running->recordTimer.setInterval(kRecordDelay);
	connect(&running->recordTimer, &QTimer::timeout, this, [running] {
		running->updateRecord();
		writeRecord(running->folder, running->record);
	});

	QProcessEnvironment environment = m_environment;
	environment.insert(QStringLiteral("QEGTRAIN_OUTPUT_DIR"), qtPath(running->folder));
	QProcess& process = running->process;
	process.setProcessEnvironment(environment);
	process.setProgram(m_program);
	process.setArguments(arguments);
	process.setWorkingDirectory(qtPath(running->folder));
	process.setStandardInputFile(QProcess::nullDevice());
#ifndef _WIN32
	// Ctrl+C in a terminal goes to the process group of the server. A run has a group of its own, so that the server ends it.
	process.setChildProcessModifier([] { setpgid(0, 0); });
#endif
	connect(&process, &QProcess::readyReadStandardOutput, this, [running] { readOutput(*running); });
	connect(&process, &QProcess::readyReadStandardError, this, [running] { readOutput(*running); });
	connect(&process, &QProcess::finished, this, [this, running] { finish(*running); });
	connect(&process, &QProcess::errorOccurred, this, [this, running](QProcess::ProcessError error) {
		if (error == QProcess::FailedToStart)
			finish(*running);
	});
	created.release()->setParent(this);
	m_running[name] = running;
	process.start();
	return name;
}

void McpRuns::readOutput(Running& running) {
	running.output += running.process.readAllStandardOutput().toStdString();
	for (const std::string& line : takeLines(running.output)) {
		running.readProgress(line);
		// The end of a run reports the lock-ups on standard output, among the other lines of the simulation.
		if (line.rfind("Lock-up from ", 0) == 0)
			running.addMessage(line);
		running.log << line << '\n';
	}
	// The line of the progress ends only when the next one begins.
	running.readProgress(running.output);
	running.errors += running.process.readAllStandardError().toStdString();
	for (const std::string& line : takeLines(running.errors)) {
		running.addMessage(line);
		running.log << line << '\n';
	}
	running.log.flush();
	if (!running.recordTimer.isActive())
		running.recordTimer.start();
}

void McpRuns::finish(Running& running) {
	// The last lines can lack an end.
	running.output += running.process.readAllStandardOutput().toStdString() + "\n";
	running.errors += running.process.readAllStandardError().toStdString() + "\n";
	readOutput(running);
	running.recordTimer.stop();

	const QProcess& process = running.process;
	const bool exited = process.error() != QProcess::FailedToStart && process.exitStatus() == QProcess::NormalExit;
	json& record = running.record;
	std::string state = "completed";
	if (!exited || process.exitCode() != 0)
		state = running.endedAs.empty() ? "failed" : running.endedAs;
	if (state == "completed") {
		running.simulated = record.at("horizon_seconds").get<int>();
		try {
			record["summary"] = runSummary(running.folder / pathFromUtf8(record.at("output").get<std::string>()), running.scene);
		} catch (const std::exception& error) {
			running.addMessage(std::string("The run has no summary. ") + error.what());
		}
	} else if (state == "failed") {
		running.addMessage(exited ? "The run ended with exit code " + std::to_string(process.exitCode()) + "."
								  : "The run ended unexpectedly: " + process.errorString().toStdString());
	}
	record["state"] = state;
	record["ended"] = timeNow();
	record["exit_code"] = exited ? json(process.exitCode()) : json();
	const json answer = running.updateRecord();
	running.log.close();
	tryUntilDone([&running] { return writeRecord(running.folder, running.record); });
	running.lock->unlock();

	m_running.erase(record.at("run").get<std::string>());
	for (const McpReply& reply : running.waiting)
		reply(answer);
	// The process is the sender of the signal that is being handled.
	running.deleteLater();
}

fs::path McpRuns::folderOf(const std::string& run) const {
	std::error_code ec;
	if (runNumber(run) == 0 || !fs::is_regular_file(m_folder / run / "run.json", ec))
		throw McpToolError("There is no run \"" + run + "\". list_runs gives the runs.");
	return m_folder / run;
}

json McpRuns::record(const std::string& run) const {
	const auto going = m_running.find(run);
	if (going != m_running.end())
		return going->second->updateRecord();
	const fs::path folder = folderOf(run);
	return shownRecord(folder, storedRecord(folder));
}

void McpRuns::answerAtEnd(const std::string& run, int seconds, const McpReply& reply) {
	const auto going = m_running.find(run);
	if (seconds <= 0 || going == m_running.end()) {
		reply(record(run));
		return;
	}
	Running* const running = going->second;
	running->waiting.push_back(reply);
	QTimer::singleShot(std::chrono::seconds(seconds), running, [running, reply] { reply(running->updateRecord()); });
}

void McpRuns::stop(const std::string& run, const McpReply& reply) {
	const auto going = m_running.find(run);
	if (going == m_running.end()) {
		const json ended = record(run);
		if (ended.at("state") == "running")
			throw McpToolError("Another server started " + run + ", which goes on. Stop it there.");
		reply(ended);
		return;
	}
	going->second->endedAs = "stopped";
	going->second->waiting.push_back(reply);
	going->second->process.kill();
}

json McpRuns::list() const {
	const std::vector<int> numbers = runNumbers(m_folder);
	json runs = json::array();
	for (std::size_t i = 0; i < std::min(numbers.size(), kMcpPageItems); ++i) {
		try {
			json entry = record("run-" + std::to_string(numbers[i]));
			for (const char* const key : {"messages", "messages_left_out", "summary"})
				entry.erase(key);
			runs.push_back(std::move(entry));
		} catch (const McpToolError&) {
			// Another server makes the folder at this moment, or its record is damaged. get_run says so for that run.
			continue;
		}
	}
	return {{"runs", std::move(runs)}, {"runs_left_out", numbers.size() - std::min(numbers.size(), kMcpPageItems)}};
}

void McpRuns::endAll() {
	std::vector<Running*> all;
	for (const auto& going : m_running)
		all.push_back(going.second);
	for (Running* const running : all) {
		running->waiting.clear();
		running->endedAs = "interrupted";
		running->process.kill();
	}
	// Each gives the signal that finish() handles.
	for (Running* const running : all)
		running->process.waitForFinished();
}
