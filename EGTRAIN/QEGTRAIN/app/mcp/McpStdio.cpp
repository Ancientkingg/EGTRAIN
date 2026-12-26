// Before Qt, whose keyword signals hides a member of SceneModel.
#include "app/mcp/McpCases.h"

#include "app/DialogFolders.h"
#include "app/mcp/McpRuns.h"
#include "app/mcp/McpServer.h"
#include "app/mcp/McpStdio.h"
#include "app/mcp/McpTools.h"
#include "scene/Utf8Path.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QMetaObject>
#include <QThread>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {
// How long the server goes on for its client at the end: for the calls that came before the end of the input, and then for the
// answers that the client has not read yet. A client may kill a server that takes longer than half a second.
constexpr std::chrono::milliseconds kLastMoment(200);

#ifdef _WIN32
int readSome(char* buffer, std::size_t size) {
	return _read(_fileno(stdin), buffer, static_cast<unsigned int>(size));
}

int writeSome(int stream, const char* text, std::size_t size) {
	return _write(stream, text, static_cast<unsigned int>(size));
}

// Windows has no signals that ask a program to stop. A client closes standard input there.
void installStopSignals() {}

bool waitForInput() {
	return true;
}
#else
// A signal writes a byte here, and waitForInput() waits for it together with the input.
int stopPipe[2] = {-1, -1};

ssize_t readSome(char* buffer, std::size_t size) {
	return read(STDIN_FILENO, buffer, size);
}

ssize_t writeSome(int stream, const char* text, std::size_t size) {
	return write(stream, text, size);
}

void askToStop(int) {
	const int before = errno;
	const ssize_t ignored = write(stopPipe[1], "", 1);
	static_cast<void>(ignored);
	errno = before;
}

void installStopSignals() {
	if (pipe(stopPipe) == 0) {
		for (const int end : stopPipe)
			fcntl(end, F_SETFD, FD_CLOEXEC);
		struct sigaction action = {};
		action.sa_handler = askToStop;
		sigaction(SIGINT, &action, nullptr);
		sigaction(SIGTERM, &action, nullptr);
	}
	// A client that ends without reading the last answers must not end the server before it has stopped its runs.
	signal(SIGPIPE, SIG_IGN);
}

// Waits until standard input has something to read or has ended. Returns false when a signal asks the server to stop.
bool waitForInput() {
	pollfd waiting[] = {{STDIN_FILENO, POLLIN, 0}, {stopPipe[0], POLLIN, 0}};
	while (poll(waiting, 2, -1) < 0 && errno == EINTR) {
	}
	return waiting[1].revents == 0;
}
#endif

// Reads standard input and gives each line to take. Returns true when the input has ended, and false when a signal asks the server
// to stop before that.
bool readLines(const std::function<void(std::string)>& take) {
	std::string text;
	char buffer[16384];
	bool ended = false;
	while (waitForInput()) {
		const auto count = readSome(buffer, sizeof(buffer));
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0) {
			ended = true;
			break;
		}
		std::size_t start = 0;
		std::size_t end = text.size(); // what was there before has no end of a line
		text.append(buffer, static_cast<std::size_t>(count));
		while ((end = text.find('\n', end)) != std::string::npos) {
			take(text.substr(start, end - start));
			start = ++end;
		}
		text.erase(0, start);
	}
	if (!text.empty())
		take(std::move(text));
	return ended;
}

// Writes a line of the protocol, which can take until the client reads it. When nobody can read it any more, the input is about to
// end, which ends the server.
void writeLine(int stream, const std::string& line) {
	const std::string text = line + "\n";
	std::size_t written = 0;
	while (written < text.size()) {
		const auto count = writeSome(stream, text.data() + written, text.size() - written);
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			return;
		written += static_cast<std::size_t>(count);
	}
}
} // namespace

int takeMcpStream() {
#ifdef _WIN32
	// A program with a window has these streams only when its caller redirects them.
	const int input = _fileno(stdin);
	const int output = _fileno(stdout);
	const int stream = input < 0 || output < 0 ? -1 : _dup(output);
	if (stream < 0)
		return -1;
	// Without this the runs inherit the stream and keep it open.
	SetHandleInformation(reinterpret_cast<HANDLE>(_get_osfhandle(stream)), HANDLE_FLAG_INHERIT, 0);
	_setmode(input, _O_BINARY);
	_setmode(stream, _O_BINARY);
	const int errors = _fileno(stderr);
	if (errors >= 0) {
		_dup2(errors, output);
	} else if (const int nothing = _open("NUL", _O_WRONLY); nothing >= 0) {
		_dup2(nothing, output);
		_close(nothing);
	}
#else
	const int stream = fcntl(STDIN_FILENO, F_GETFD) < 0 ? -1 : fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
	if (stream < 0)
		return -1;
	// Without standard error, the null device takes its number, which is the lowest free one.
	if (dup2(STDERR_FILENO, STDOUT_FILENO) < 0 && open("/dev/null", O_WRONLY) == STDERR_FILENO)
		dup2(STDERR_FILENO, STDOUT_FILENO);
#endif
	return stream;
}

std::string serveMcp(int stream, const std::string& folder) {
	std::error_code ec;
	const fs::path work = fs::absolute(pathFromUtf8(folder), ec);
	for (const char* const name : {"cases", "runs"}) {
		fs::create_directories(work / name, ec);
		if (ec)
			return "Cannot make the folder " + (work / name).u8string() + ": " + ec.message();
	}
	installStopSignals();

	const QString bundled = dialog_folders::installedScenesFolder(QCoreApplication::applicationDirPath());
	const McpCases cases(work / "cases", pathFromUtf8(bundled.toStdString()));
	McpRuns runs(work / "runs", QCoreApplication::applicationFilePath());

	// The answers are written on a thread of their own, so that a client that does not read them holds up neither the runs nor the end
	// of the server.
	auto* const writerThread = new QThread;
	auto* const writer = new QObject;
	writer->moveToThread(writerThread);
	writerThread->start();
	McpServer server(QCoreApplication::applicationVersion().toStdString(), mcpInstructions(), mcpTools(cases, runs), [writer, stream](const std::string& line) {
		QMetaObject::invokeMethod(writer, [stream, line] { writeLine(stream, line); }, Qt::QueuedConnection);
	});

	// The reader hands its lines to this thread, whose event loop handles them between the signals of the runs, and ends the loop
	// after the last one. From the deadline on, the loop leaves the lines that still wait.
	std::atomic<Clock::time_point> deadline(Clock::time_point::max());
	std::thread reader([&runs, &server, &deadline] {
		const bool ended = readLines([&runs, &server, &deadline](const std::string& line) {
			const auto handle = [&server, &deadline, line] {
				if (Clock::now() < deadline.load())
					server.receive(line);
			};
			QMetaObject::invokeMethod(&runs, handle, Qt::QueuedConnection);
		});
		deadline = ended ? Clock::now() + kLastMoment : Clock::time_point::min();
		QMetaObject::invokeMethod(&runs, &QCoreApplication::quit, Qt::QueuedConnection);
	});
	QCoreApplication::exec();
	reader.join();
	runs.endAll();

	QMetaObject::invokeMethod(writer, [writerThread] { writerThread->quit(); }, Qt::QueuedConnection);
	// A thread that still waits for the client ends with the process, and needs its objects until then.
	if (writerThread->wait(QDeadlineTimer(kLastMoment))) {
		delete writer;
		delete writerThread;
	}
	return {};
}
