#ifndef MCPRESULTS_H
#define MCPRESULTS_H

#include <nlohmann/json.hpp>

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>

struct SceneModel;

/// \file
/// What the tools of `QEGTRAIN --mcp` read from the output folder of a run (docs/guides/run-output.md): its files, the figures of its
/// summary and the differences from another run. The functions throw McpToolError for a file that they cannot read. No Qt.

/// The most lines or items in one page of a result.
constexpr std::size_t kMcpPageItems = 200;
/// The most characters in one page of a result, counted in bytes of UTF-8.
constexpr std::size_t kMcpPageCharacters = 40000;

/// The figures of a completed run of scene whose output is in the folder output: the number of trains, the arrival delays, the
/// energy, the passengers and the number of lock-ups. A figure that the run does not have, such as a delay in a case without planned arrivals, is null.
/// An arrival delay is the simulated minus the planned arrival in seconds, for each stop where the train stood that has both. The station
/// where the route of a train starts has no simulated arrival.
nlohmann::json runSummary(const std::filesystem::path& output, const SceneModel& scene);

/// Each figure of two summaries with its value in both and the difference, other minus base.
nlohmann::json compareSummaries(const nlohmann::json& base, const nlohmann::json& other);

/// The differences between the event times and between the energy of the trains of two runs, given by their output folders: how many
/// were compared and changed, the rows with the largest differences first and how many rows were left out, and the trains that
/// only one of the runs has.
nlohmann::json compareTrains(const std::filesystem::path& base, const std::filesystem::path& other);

/// The files of the run in the folder run whose output is in the folder output, by the name that read_result takes: log.txt, and the
/// others by their path in the output folder. Links are left out, and so is an output folder that leads out of the folder run.
std::map<std::string, std::filesystem::path> runFiles(const std::filesystem::path& run, const std::filesystem::path& output);

/// The lines of the text file at path from offset, counted from 0: at most limit of them and at most kMcpPageCharacters characters.
/// A longer line is cut. next_offset is the start of the next page, or null at the end of the file.
nlohmann::json readLines(const std::filesystem::path& path, std::size_t offset, std::size_t limit);

#endif // MCPRESULTS_H
