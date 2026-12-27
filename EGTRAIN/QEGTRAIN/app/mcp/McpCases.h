#ifndef MCPCASES_H
#define MCPCASES_H

#include "scene/SceneDiagnostic.h"
#include "scene/SceneModel.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

/// \file
/// The cases that the tools of `QEGTRAIN --mcp` list, read, check and copy. No Qt.

/// A page of list as a result holds it: under key the items from offset, at most limit of them and at most kMcpPageCharacters characters,
/// and beside them offset, the number of all items as total, and next_offset, the start of the next page or null at the end.
nlohmann::json pageOf(const std::string& key, const nlohmann::json& list, std::size_t offset, std::size_t limit);

/// The diagnostics as a result holds them: the number of errors and warnings, whether a case with them can run, and each
/// diagnostic, the errors first.
nlohmann::json diagnosticsResult(const std::vector<SceneDiagnostic>& diagnostics);

/// A case and what was found in it.
struct McpCase {
	std::filesystem::path path;				  ///< Its folder or .egscene file.
	SceneModel scene;						  ///< The case; partial when it does not load.
	std::vector<SceneDiagnostic> diagnostics; ///< The diagnostics of the loader and, after them, of the checks before a run.
};

/// The bundled cases and the copies in the work folder. A case is given by the name of its folder, where a copy wins over a bundled
/// case, or by an absolute path to a case folder or .egscene file. The functions throw McpToolError for what the caller can solve,
/// such as an unknown case or a case that does not load, whose diagnostics are then in the result.
class McpCases {
public:
	/// copies is the folder in which copy() makes the copies. bundled holds the bundled cases and is empty when there are none.
	McpCases(std::filesystem::path copies, std::filesystem::path bundled);

	/// The copies and the bundled cases with the name, description, base time and duration in their scene.json. No other file is
	/// read, so a case that does not load is listed as well.
	nlohmann::json list() const;
	/// What the case holds: its settings, the number of items in each file, the signalling levels, stations, services and
	/// scenarios, and the number of errors and warnings.
	nlohmann::json describe(const std::string& name) const;
	/// The part of a file of the case that pointer names, as copy() changes it (see there). A list comes in pages of at most
	/// limit items from offset, and a value that is too large for a page as an outline of its parts.
	nlohmann::json read(const std::string& name, const std::string& file, const std::string& pointer, std::size_t offset,
		std::size_t limit) const;
	/// The diagnostics of the case, also of one that does not load. scenario is the id of a scenario to look for, or empty.
	nlohmann::json validate(const std::string& name, const std::string& scenario) const;
	/// Writes a copy of the case, named copyName, in the folder of the copies. changes is a list of objects with a `file`, a
	/// `path` and a `value`, or `remove` instead of the value. They apply in order to the files of the case as saveScene writes
	/// them. The path is a JSON Pointer; a step into a list is the id of an item, or else its position, or "-" for a new item at the end.
	/// The copy is put in place only when it loads. One that loads but cannot run is kept, and the result says so.
	nlohmann::json copy(const std::string& name, const std::string& copyName, const nlohmann::json& changes) const;
	/// The case for a run of scenario, empty for the default one, that takes duration seconds or as long as the case says. Throws
	/// with the diagnostics when the case cannot run.
	McpCase runnable(const std::string& name, const std::string& scenario, std::optional<double> duration) const;

private:
	/// The folder or .egscene file of the case with this name or path.
	std::filesystem::path find(const std::string& name) const;
	/// Loads the case. A case that does not load has an error in its diagnostics.
	McpCase load(const std::string& name) const;
	/// Loads the case, and throws with the diagnostics when it does not load.
	McpCase open(const std::string& name) const;

	std::filesystem::path m_copies;
	std::filesystem::path m_bundled;
};

#endif // MCPCASES_H
