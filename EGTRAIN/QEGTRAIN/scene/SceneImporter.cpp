#include "scene/SceneImporter.h"
#include "scene/SceneFieldReader.h"
#include "scene/SceneFields.h"
#include "scene/SceneModel.h"
#include "scene/SceneValidator.h"
#include "scene/SceneWriter.h"
#include "scene/SectionReference.h"
#include "scene/StagedDirectory.h"
#include "scene/Utf8Path.h"
#include <filesystem>
#include <locale>
#include <sstream>
#include <unordered_set>
#include <unordered_map>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <map>
#include <regex>
#include <set>
#include <utility>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// A legacy case that gets something its files do not hold.
struct KnownCase {
	std::vector<std::string> folders; // the names of the case folder that select it, in lower case
	std::vector<std::string> names;	  // the scene names that select it, in lower case
	std::string folderPrefix;		  // a case folder whose name starts with this selects it too; empty for none
	std::string baseTime;			  // empty for none
	double durationSeconds = 0.0;
	bool doubleSwitches = false; // the tracks of four nodes are double switches
	bool paimpolArcFix = false;	 // arc 108 of track B4 continues the chain of nodes
};

} // namespace

// The known cases. A folder or a scene name selects a row, so a case keeps what it gets under another name and in another
// folder, which the roundtrip of a committed case needs: an export has no double switches, and only the name brings them
// back. The original compiled the base time and the duration of a case into InitialParameters, so the legacy folder does
// not hold them, and an export writes them to EGTRAINInitialParameters.json, which wins over this table. The rename of
// Tregonnau Squiffiec in passengerStationIdFor and the Guingamp and Paimpol rollout stations in importRollouts are not
// here, because they apply to every case.
static const KnownCase kKnownCases[] = {
	// The first case of InitialParameters.
	{{"input_egtrain_netherlands"}, {"netherlands"}, "", "06:28:20", 8000.0, false, false},
	// Its source arc 108 restarts the linear B4 chain at node 1.
	{{"input_egtrain_paimpol"}, {"paimpol"}, "", "07:10:40", 9000.0, false, true},
	// The Paimpol timetable with alternative journeys, on the same base time. Only its folder gets the arc fix, by the
	// next row.
	{{"input_egtrain_paimpol - alternativejourneys"}, {"paimpol alternative journeys"}, "", "07:10:40", 9000.0, false, false},
	// Any folder named for the Paimpol network can hold that arc. Only the two folders above have a base time.
	{{}, {}, "input_egtrain_paimpol", "", 0.0, false, true},
	// The original also read this case as Input/Input_EGTRAIN_Banedanmark, and drew every track of four nodes of it as a
	// double switch, which the legacy files cannot hold.
	{{"input_egtrain_copenhagen", "input_egtrain_banedanmark"}, {"copenhagen", "banedanmark"}, "", "06:28:20", 8000.0, true, false},
	// The Milano-Brescia line case of InitialParameters.
	{{"input_egtrain_milano_brescia"}, {"brescia", "milano_brescia"}, "", "06:28:20", 4000.0, false, false},
	// The Assignment corridor Gvc-Gdg-Ut case of InitialParameters.
	{{"input_egtrain_assignment"}, {"assignment"}, "", "07:00:00", 10000.0, false, false},
};

bool SceneImportResult::success() const {
	return wroteScene && !hasErrors(diagnostics);
}

bool ScenePassengerImportResult::success() const {
	return !hasErrors(diagnostics);
}

// Case-insensitive path resolution helper
static fs::path resolvePath(const fs::path& base, const std::string& relPath) {
	fs::path current = base;
	std::string relStr = relPath;
	std::replace(relStr.begin(), relStr.end(), '\\', '/');

	size_t pos = 0;
	while (pos < relStr.length()) {
		if (relStr[pos] == '/') {
			pos++;
			continue;
		}
		size_t nextPos = relStr.find('/', pos);
		std::string component = (nextPos == std::string::npos) ? relStr.substr(pos) : relStr.substr(pos, nextPos - pos);
		pos = nextPos;

		if (component == ".")
			continue;
		if (component == "..") {
			current = current.parent_path();
			continue;
		}

		std::error_code ec;
		fs::path next = current / pathFromUtf8(component);
		if (fs::exists(next, ec)) {
			current = next;
			continue;
		}

		bool found = false;
		if (fs::is_directory(current, ec)) {
			std::string lowerComp = component;
			std::transform(lowerComp.begin(), lowerComp.end(), lowerComp.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			for (const auto& entry : fs::directory_iterator(current, ec)) {
				std::string name = entry.path().filename().u8string();
				std::string lowerName = name;
				std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				if (lowerName == lowerComp) {
					current = entry.path();
					found = true;
					break;
				}
			}
		}
		if (!found) {
			fs::path unresolved = current / pathFromUtf8(component);
			if (nextPos != std::string::npos) {
				size_t restPos = nextPos;
				while (restPos < relStr.length()) {
					while (restPos < relStr.length() && relStr[restPos] == '/')
						++restPos;
					if (restPos >= relStr.length())
						break;
					size_t restEnd = relStr.find('/', restPos);
					unresolved /= pathFromUtf8(relStr.substr(restPos,
						restEnd == std::string::npos ? std::string::npos : restEnd - restPos));
					restPos = restEnd;
				}
			}
			return unresolved; // preserve the source-relative path for missing references
		}
	}
	return current;
}

static std::vector<std::string> readTokens(const std::string& line) {
	std::vector<std::string> tokens;
	std::stringstream ss(line);
	std::string token;
	while (ss >> token) {
		tokens.push_back(token);
	}
	return tokens;
}

// Converts UTF-16 to UTF-8. An unpaired surrogate fails the conversion.
static bool utf16ToUtf8(const std::u16string& in, std::string& out) {
	out.clear();
	for (std::size_t i = 0; i < in.size(); ++i) {
		char32_t c = in[i];
		if (c >= 0xd800 && c <= 0xdbff) {
			if (i + 1 >= in.size() || in[i + 1] < 0xdc00 || in[i + 1] > 0xdfff)
				return false;
			c = 0x10000 + ((c - 0xd800) << 10) + (in[i + 1] - 0xdc00);
			++i;
		} else if (c >= 0xdc00 && c <= 0xdfff) {
			return false;
		}
		if (c < 0x80) {
			out.push_back(static_cast<char>(c));
		} else if (c < 0x800) {
			out.push_back(static_cast<char>(0xc0 | (c >> 6)));
			out.push_back(static_cast<char>(0x80 | (c & 0x3f)));
		} else if (c < 0x10000) {
			out.push_back(static_cast<char>(0xe0 | (c >> 12)));
			out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3f)));
			out.push_back(static_cast<char>(0x80 | (c & 0x3f)));
		} else {
			out.push_back(static_cast<char>(0xf0 | (c >> 18)));
			out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3f)));
			out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3f)));
			out.push_back(static_cast<char>(0x80 | (c & 0x3f)));
		}
	}
	return true;
}

// Reads a file as UTF-8. A file that starts with the UTF-16 LE byte order mark is converted; an odd byte count or an
// unpaired surrogate fails the read and leaves content empty. A leading UTF-8 byte order mark is dropped.
static bool readFile(const fs::path& path, std::string& content) {
	if (!readFileBytes(path, content))
		return false;
	if (content.size() >= 2
		&& static_cast<unsigned char>(content[0]) == 0xff
		&& static_cast<unsigned char>(content[1]) == 0xfe) {
		if (content.size() % 2 != 0) {
			content.clear();
			return false;
		}
		std::u16string utf16;
		utf16.reserve(content.size() / 2);
		for (std::size_t i = 2; i + 1 < content.size(); i += 2) {
			utf16.push_back(static_cast<char16_t>(static_cast<unsigned char>(content[i])
				| (static_cast<unsigned int>(static_cast<unsigned char>(content[i + 1])) << 8)));
		}
		if (!utf16ToUtf8(utf16, content)) {
			content.clear();
			return false;
		}
	}
	if (content.compare(0, 3, "\xEF\xBB\xBF") == 0)
		content.erase(0, 3);
	return true;
}

// True for the ASCII white space that std::isspace finds in every locale. std::isspace is undefined for a negative
// char, and in a UTF-8 locale on macOS it counts byte 0xA0, which ends many UTF-8 characters, as a space.
static bool isAsciiSpace(char c) {
	return c == ' ' || (c >= '\t' && c <= '\r');
}

static std::string trimRight(const std::string& s) {
	std::string res = s;
	while (!res.empty() && isAsciiSpace(res.back())) {
		res.pop_back();
	}
	return res;
}

static std::string trim(const std::string& s) {
	size_t start = 0;
	while (start < s.length() && isAsciiSpace(s[start]))
		start++;
	std::string res = s.substr(start);
	return trimRight(res);
}

struct ReportBuilder {
	std::vector<SceneImportReportRow> rows;

	SceneImportReportRow& row(const std::string& category, const std::string& sourceFile) {
		for (auto& value : rows)
			if (value.category == category && value.sourceFile == sourceFile)
				return value;
		SceneImportReportRow value;
		value.category = category;
		value.sourceFile = sourceFile;
		rows.push_back(value);
		return rows.back();
	}

	void source(const std::string& category, const std::string& sourceFile) {
		++row(category, sourceFile).sourceCount;
	}
	void converted(const std::string& category, const std::string& sourceFile) {
		++row(category, sourceFile).convertedCount;
	}
	void skipped(const std::string& category, const std::string& sourceFile) {
		++row(category, sourceFile).skippedCount;
	}
	void unresolved(const std::string& category, const std::string& sourceFile) {
		++row(category, sourceFile).unresolvedReferences;
	}
	void append(const ReportBuilder& other) {
		for (const auto& source : other.rows) {
			SceneImportReportRow& target = row(source.category, source.sourceFile);
			target.sourceCount += source.sourceCount;
			target.convertedCount += source.convertedCount;
			target.skippedCount += source.skippedCount;
			target.unresolvedReferences += source.unresolvedReferences;
		}
	}
};

static std::string lowerCopy(std::string value) {
	std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return value;
}

static fs::path findChild(const fs::path& parent, const std::string& wanted) {
	std::error_code ec;
	fs::path exact = parent / pathFromUtf8(wanted);
	if (fs::exists(exact, ec))
		return exact;
	if (!fs::is_directory(parent, ec))
		return {};
	const std::string lowerWanted = lowerCopy(wanted);
	for (const auto& entry : fs::directory_iterator(parent, ec)) {
		if (lowerCopy(entry.path().filename().u8string()) == lowerWanted)
			return entry.path();
	}
	return {};
}

static std::vector<std::string> splitTab(const std::string& line) {
	std::vector<std::string> values;
	std::stringstream stream(line);
	std::string value;
	while (std::getline(stream, value, '\t'))
		values.push_back(trim(value));
	return values;
}

static std::vector<std::string> splitCsvNaive(const std::string& line) {
	std::vector<std::string> values;
	std::stringstream stream(line);
	std::string value;
	while (std::getline(stream, value, ','))
		values.push_back(trim(value));
	return values;
}

// Reads a whole token as a finite number. std::stod also reads "nan" and "inf", which a scene file cannot hold, so they
// are refused like any other malformed number.
static bool parseDoubleToken(const std::string& token, double& value) {
	try {
		std::size_t used = 0;
		value = std::stod(token, &used);
		return used == token.size() && std::isfinite(value);
	} catch (...) {
		return false;
	}
}

static bool validLivePhysical(const SceneTrainPhysical& physical) {
	for (const SceneTrainPhysicalField& field : kSceneTrainPhysicalFields) {
		if (!std::isfinite(physical.*field.member))
			return false;
	}
	return physical.mass_of_traction_unit_kg >= 0.0
		&& physical.mass_of_a_wagon_kg >= 0.0
		&& physical.number_of_wagons >= 0.0
		&& physical.max_speed_ms > 0.0
		&& physical.max_deceleration_ms2 > 0.0
		&& physical.frontal_area_m2 >= 0.0
		&& physical.jerk_ms3 >= 0.0
		&& physical.length_m >= 0.0
		&& std::isfinite(physical.mass_of_traction_unit_kg
			+ physical.mass_of_a_wagon_kg * physical.number_of_wagons)
		&& physical.mass_of_traction_unit_kg
			+ physical.mass_of_a_wagon_kg * physical.number_of_wagons
		> 0.0;
}

SceneTrainPhysicalSourceResult parseTrainPhysicalSourceFile(const std::string& path) {
	SceneTrainPhysicalSourceResult result;
	std::string content;
	if (!readFile(pathFromUtf8(path), content)) {
		result.error = "The parameter file could not be read";
		return result;
	}
	const std::vector<std::string> tokens = readTokens(content);
	if (tokens.size() != kSceneTrainPhysicalFields.size()) {
		result.error = "The parameter file must hold exactly 9 values";
		return result;
	}
	for (std::size_t index = 0; index < tokens.size(); ++index) {
		double& value = result.physical.*kSceneTrainPhysicalFields[index].member;
		if (!parseDoubleToken(tokens[index], value)) {
			result.error = "The parameter file has a value that is not a number";
			return result;
		}
	}
	if (!validLivePhysical(result.physical))
		result.error = "The parameter file has values outside the allowed ranges";
	return result;
}

SceneTrainTractionSourceResult parseTrainTractionSourceFile(const std::string& path) {
	SceneTrainTractionSourceResult result;
	std::string content;
	if (!readFile(pathFromUtf8(path), content)) {
		result.error = "The traction file could not be read";
		return result;
	}
	std::stringstream input(content);
	std::string line;
	int rowNumber = 0;
	while (std::getline(input, line)) {
		if (trim(line).empty())
			continue;
		++rowNumber;
		const std::vector<std::string> tokens = readTokens(line);
		if (tokens.size() != 5) {
			result.error = "Traction row " + std::to_string(rowNumber)
				+ " must contain exactly five values";
			return result;
		}
		std::array<double, 5> row{};
		for (std::size_t index = 0; index < row.size(); ++index) {
			if (!parseDoubleToken(tokens[index], row[index])) {
				result.error = "Traction row " + std::to_string(rowNumber)
					+ " has a value that is not a number";
				return result;
			}
		}
		if (!(row[0] < row[1])) {
			result.error = "Traction row " + std::to_string(rowNumber)
				+ ": lower speed must be below upper speed";
			return result;
		}
		if (!result.tractionCurve.empty()) {
			const auto& previous = result.tractionCurve.back();
			if (row[0] < previous[0]) {
				result.error = "Traction rows are not in ascending speed order";
				return result;
			}
			if (row[0] < previous[1]) {
				result.error = "Traction intervals overlap";
				return result;
			}
		}
		result.tractionCurve.push_back(row);
		if (result.tractionCurve.size() > 20) {
			result.error = "The traction file has more than 20 rows";
			return result;
		}
	}
	if (result.tractionCurve.empty())
		result.error = "The traction file has no rows";
	return result;
}

static bool parseIntegerToken(const std::string& token, int& value) {
	try {
		std::size_t used = 0;
		value = std::stoi(token, &used);
		return used == token.size();
	} catch (...) {
		return false;
	}
}

// Removes the '@' around a single block id. Any other token stays as it is, among them one that joins parts with '/'.
static std::string stripOuterAt(const std::string& token) {
	if (token.size() >= 2 && token.front() == '@' && token.back() == '@' && token.find('/') == std::string::npos)
		return token.substr(1, token.size() - 2);
	return token;
}

static std::string normaliseStationName(std::string value) {
	value = lowerCopy(value);
	for (char& character : value) {
		if (character == ' ' || character == '-') character = '_';
	}
	return value;
}

static std::string normaliseServiceSeparators(std::string value) {
	std::replace(value.begin(), value.end(), '_', '-');
	return value;
}

// What the case folder and the scene name select: the row of the case, without its folders and names, or an empty row
// for neither. A folder of one case under the name of another takes the base time and the duration of the earlier row
// that has a base time, and the fixes of both rows.
static KnownCase knownCaseFor(const std::string& sceneName, const fs::path& legacyPath) {
	const std::string name = lowerCopy(sceneName);
	const std::string folder = lowerCopy(legacyPath.filename().u8string());
	const auto listed = [](const std::vector<std::string>& values, const std::string& value) {
		return std::find(values.begin(), values.end(), value) != values.end();
	};
	KnownCase found;
	for (const KnownCase& row : kKnownCases) {
		const bool byPrefix = !row.folderPrefix.empty() && folder.rfind(row.folderPrefix, 0) == 0;
		if (!byPrefix && !listed(row.folders, folder) && !listed(row.names, name)) continue;
		if (found.baseTime.empty()) {
			found.baseTime = row.baseTime;
			found.durationSeconds = row.durationSeconds;
		}
		found.doubleSwitches = found.doubleSwitches || row.doubleSwitches;
		found.paimpolArcFix = found.paimpolArcFix || row.paimpolArcFix;
	}
	return found;
}

static bool passengerTimeWindow(const std::string& token, std::pair<double, double>& result) {
	double value = 0.0;
	if (!parseDoubleToken(token, value) || value < 0.0)
		return false;
	const double hour = std::floor(value);
	const double fraction = value - hour;
	if (std::fabs(fraction - 0.25) < 1e-9)
		result = {hour * 3600.0, hour * 3600.0 + 1799.0};
	else if (std::fabs(fraction - 0.75) < 1e-9)
		result = {hour * 3600.0 + 1800.0, hour * 3600.0 + 3599.0};
	else
		result = {hour * 3600.0, hour * 3600.0};
	return std::isfinite(result.first) && std::isfinite(result.second);
}

struct LegacyPassengerStationReference {
	std::string id;
	std::string name;
};

struct LegacyPassengerSources {
	fs::path directory;
	fs::path das;
	fs::path routeChoice;
	bool hasDas = false;
	bool hasRouteChoice = false;
	bool hasPair = false;
};

struct LegacyPassengerParseResult {
	std::vector<ScenePassenger> passengers;
	LegacyPassengerSources sources;
	ReportBuilder report;
	std::vector<ScenePassengerImportRow> rows;
	std::vector<SceneDiagnostic> diagnostics;
};

static LegacyPassengerSources locateLegacyPassengerSources(const fs::path& root) {
	LegacyPassengerSources result;
	// A file or folder that cannot be checked counts as absent.
	std::error_code ec;
	result.directory = findChild(root, "Passengers");
	if (result.directory.empty() || !fs::is_directory(result.directory, ec))
		result.directory = root;

	result.das = result.directory / "DAS_FrenchCaseStudy.csv";
	result.routeChoice = result.directory / "RouteChoiceFC_EQ1.csv";
	result.hasDas = fs::is_regular_file(result.das, ec);
	result.hasRouteChoice = fs::is_regular_file(result.routeChoice, ec);
	result.hasPair = result.hasDas && result.hasRouteChoice;
	return result;
}

static std::string passengerStationIdFor(const std::vector<LegacyPassengerStationReference>& stations,
	const std::string& raw, bool& ambiguous) {
	ambiguous = false;
	std::size_t exactIdCount = 0;
	std::string exactId;
	for (const LegacyPassengerStationReference& station : stations) {
		if (station.id == raw) {
			++exactIdCount;
			exactId = station.id;
		}
	}
	if (exactIdCount == 1)
		return exactId;
	if (exactIdCount > 1) {
		ambiguous = true;
		return raw;
	}
	if (raw == "Tregonnau Squiffiec") {
		for (const LegacyPassengerStationReference& station : stations)
			if (station.id == "Tregonneau_Squiffiec")
				return station.id;
	}
	const std::string normalized = normaliseStationName(raw);
	std::vector<std::string> matches;
	for (const LegacyPassengerStationReference& station : stations) {
		const bool exactMatch = station.id == raw || (!station.name.empty() && station.name == raw);
		const bool idMatch = !station.id.empty() && normaliseStationName(station.id) == normalized;
		const bool nameMatch = !station.name.empty() && normaliseStationName(station.name) == normalized;
		if ((exactMatch || idMatch || nameMatch)
			&& std::find(matches.begin(), matches.end(), station.id) == matches.end())
			matches.push_back(station.id);
	}
	if (matches.size() == 1)
		return matches.front();
	if (matches.size() > 1)
		ambiguous = true;
	return raw;
}

static LegacyPassengerParseResult parseLegacyPassengers(const fs::path& legacyRootOrPassengerDir,
	const std::vector<LegacyPassengerStationReference>& stations,
	const std::vector<SceneService>& services) {
	LegacyPassengerParseResult result;
	result.sources = locateLegacyPassengerSources(legacyRootOrPassengerDir);
	const std::string dasSource = result.sources.das.u8string();
	const std::string routeChoiceSource = result.sources.routeChoice.u8string();
	const auto record = [&](const fs::path& source, int row, const std::string& passengerId,
							bool accepted, bool unresolved, const std::string& context) {
		ScenePassengerImportRow value;
		value.sourceFile = source.u8string();
		value.row = row;
		value.passengerId = passengerId;
		value.accepted = accepted;
		value.unresolvedReferences = unresolved;
		value.context = context;
		result.rows.push_back(std::move(value));
	};
	const auto addDiag = [&](SceneSeverity severity, const std::string& code,
							 const std::string& message, const fs::path& source, int row,
							 const std::string& category = {}, bool unresolved = false) {
		SceneDiagnostic diagnostic;
		diagnostic.severity = severity;
		diagnostic.code = code;
		diagnostic.message = message;
		diagnostic.file = source.u8string();
		const std::string diagnosticCategory = category.empty()
			? (source == result.sources.das					 ? "passengers.das"
					  : source == result.sources.routeChoice ? "passengers.route_choice"
															 : std::string())
			: category;
		diagnostic.itemType = diagnosticCategory;
		diagnostic.path = row > 0 && !diagnosticCategory.empty()
			? diagnosticCategory + ".rows[" + std::to_string(row) + "]"
			: std::string();
		result.diagnostics.push_back(std::move(diagnostic));
		if (unresolved && !category.empty())
			result.report.unresolved(category, source.u8string());
	};
	const auto knownStation = [&stations](const std::string& id) {
		return std::any_of(stations.begin(), stations.end(), [&id](const LegacyPassengerStationReference& station) {
			return station.id == id;
		});
	};

	if (!result.sources.hasPair) {
		if (result.sources.hasDas)
			result.report.skipped("passengers.das", dasSource);
		if (result.sources.hasRouteChoice)
			result.report.skipped("passengers.route_choice", routeChoiceSource);
		if (result.sources.hasDas || result.sources.hasRouteChoice) {
			addDiag(SceneSeverity::Warning, "scene.import.passengers",
				"Passenger import needs both DAS_FrenchCaseStudy.csv and RouteChoiceFC_EQ1.csv",
				result.sources.directory, 0, "passengers", true);
		}
		return result;
	}

	std::unordered_map<std::string, std::size_t> passengerIndex;
	std::unordered_map<std::string, std::vector<std::pair<std::size_t, std::size_t>>> journeysByPersonDestination;
	std::string content;
	if (!readFile(result.sources.das, content)) {
		addDiag(SceneSeverity::Error, "scene.import.read", "Cannot read passenger DAS file",
			result.sources.das, 0, "passengers.das");
		return result;
	}
	std::stringstream input(content);
	std::string line;
	bool header = true;
	int rowNo = 0;
	while (std::getline(input, line)) {
		if (header) {
			header = false;
			continue;
		}
		if (trim(line).empty())
			continue;
		++rowNo;
		result.report.source("passengers.das", dasSource);
		const auto fields = splitCsvNaive(line);
		if (fields.size() <= 14) {
			result.report.skipped("passengers.das", dasSource);
			record(result.sources.das, rowNo, {}, false, false, "Malformed passenger DAS row");
			addDiag(SceneSeverity::Warning, "scene.import.parse",
				"Malformed passenger DAS row " + std::to_string(rowNo), result.sources.das,
				rowNo);
			continue;
		}
		const std::string& personId = fields[1];
		if (personId.empty()) {
			result.report.skipped("passengers.das", dasSource);
			record(result.sources.das, rowNo, {}, false, true, "Passenger row has no person id");
			addDiag(SceneSeverity::Warning, "scene.import.ref", "Passenger row has no person id",
				result.sources.das, rowNo, "passengers.das", true);
			continue;
		}
		std::pair<double, double> departure;
		std::pair<double, double> arrival;
		if (!passengerTimeWindow(fields[14], departure) || !passengerTimeWindow(fields[10], arrival)) {
			result.report.skipped("passengers.das", dasSource);
			record(result.sources.das, rowNo, personId, false, false,
				"Invalid passenger DAS arrival/departure time");
			addDiag(SceneSeverity::Warning, "scene.import.parse",
				"Invalid passenger DAS arrival/departure time for passenger " + personId,
				result.sources.das, rowNo);
			continue;
		}
		std::size_t pIndex = 0;
		const auto foundPassenger = passengerIndex.find(personId);
		if (foundPassenger == passengerIndex.end()) {
			pIndex = result.passengers.size();
			passengerIndex[personId] = pIndex;
			ScenePassenger added;
			added.id = personId;
			result.passengers.push_back(std::move(added));
		} else {
			pIndex = foundPassenger->second;
		}
		ScenePassenger& passenger = result.passengers[pIndex];
		std::string journeyId = personId + ":" + (fields[4].empty() ? std::to_string(rowNo) : fields[4]);
		const std::string originalJourneyId = journeyId;
		for (int suffix = 2;; ++suffix) {
			bool duplicate = false;
			for (const ScenePassengerJourney& existing : passenger.journeys)
				if (existing.id == journeyId)
					duplicate = true;
			if (!duplicate)
				break;
			journeyId = originalJourneyId + "_" + std::to_string(suffix);
		}
		bool ambiguousOrigin = false, ambiguousDestination = false;
		const std::string origin = passengerStationIdFor(stations, fields[12], ambiguousOrigin);
		const std::string destination = passengerStationIdFor(stations, fields[6], ambiguousDestination);
		const bool unresolved = ambiguousOrigin || ambiguousDestination
			|| !knownStation(origin) || !knownStation(destination);
		const std::string context = unresolved
			? "Accepted with unresolved station reference"
			: "Accepted";
		if (unresolved)
			addDiag(SceneSeverity::Warning, "scene.import.ref",
				"Passenger journey has an unresolved station reference", result.sources.das,
				rowNo, "passengers.das", true);
		ScenePassengerJourney journey;
		journey.id = journeyId;
		journey.activity = fields[5];
		journey.originStationId = origin;
		journey.destinationStationId = destination;
		journey.plannedDepartureStartSeconds = departure.first;
		journey.plannedDepartureEndSeconds = departure.second;
		journey.plannedArrivalStartSeconds = arrival.first;
		journey.plannedArrivalEndSeconds = arrival.second;
		const std::size_t jIndex = passenger.journeys.size();
		passenger.journeys.push_back(std::move(journey));
		journeysByPersonDestination[personId + "\n" + destination].push_back({pIndex, jIndex});
		result.report.converted("passengers.das", dasSource);
		record(result.sources.das, rowNo, personId, true, unresolved, context);
	}

	if (!readFile(result.sources.routeChoice, content)) {
		addDiag(SceneSeverity::Error, "scene.import.read", "Cannot read passenger route-choice file",
			result.sources.routeChoice, 0, "passengers.route_choice");
		return result;
	}
	std::stringstream routeInput(content);
	std::string routeLine;
	std::vector<std::string> headers;
	std::vector<std::size_t> transferColumns;
	std::vector<std::size_t> serviceColumns;
	bool routeHeader = true;
	int routeRow = 0;
	while (std::getline(routeInput, routeLine)) {
		if (routeHeader) {
			routeHeader = false;
			headers = splitCsvNaive(routeLine);
			for (std::size_t i = 0; i < headers.size(); ++i) {
				const std::string lower = lowerCopy(headers[i]);
				if (lower.rfind("transfer_n", 0) == 0)
					transferColumns.push_back(i);
				if (lower.rfind("r_service_lines_id", 0) == 0)
					serviceColumns.push_back(i);
			}
			continue;
		}
		if (trim(routeLine).empty())
			continue;
		++routeRow;
		result.report.source("passengers.route_choice", routeChoiceSource);
		const auto fields = splitCsvNaive(routeLine);
		if (fields.size() < headers.size()) {
			result.report.skipped("passengers.route_choice", routeChoiceSource);
			record(result.sources.routeChoice, routeRow, {}, false, false, "Malformed passenger route-choice row");
			addDiag(SceneSeverity::Warning, "scene.import.parse",
				"Malformed passenger route-choice row " + std::to_string(routeRow),
				result.sources.routeChoice, routeRow);
			continue;
		}
		auto column = [&](std::initializer_list<const char*> wanted) -> std::size_t {
			for (std::size_t i = 0; i < headers.size(); ++i) {
				const std::string header = lowerCopy(headers[i]);
				for (const char* value : wanted)
					if (header == value)
						return i;
			}
			return headers.size();
		};
		const std::size_t personColumn = column({"person_id", "person"});
		const std::size_t destinationColumn = column({"destination"});
		const std::size_t transferCountColumn = column({"nb_transfers"});
		int transferCount = 0;
		if (personColumn == headers.size() || destinationColumn == headers.size()
			|| transferCountColumn == headers.size()
			|| !parseIntegerToken(fields[transferCountColumn], transferCount) || transferCount < 0) {
			result.report.skipped("passengers.route_choice", routeChoiceSource);
			record(result.sources.routeChoice, routeRow,
				personColumn < fields.size() ? fields[personColumn] : std::string(), false, true,
				"Passenger route-choice header or transfer count is invalid");
			addDiag(SceneSeverity::Warning, "scene.import.parse",
				"Passenger route-choice header or transfer count is invalid",
				result.sources.routeChoice, routeRow, "passengers.route_choice", true);
			continue;
		}
		const std::string& personId = fields[personColumn];
		bool destinationAmbiguous = false;
		const std::string destination = passengerStationIdFor(stations, fields[destinationColumn], destinationAmbiguous);
		const auto journeyIt = journeysByPersonDestination.find(personId + "\n" + destination);
		if (destinationAmbiguous || journeyIt == journeysByPersonDestination.end() || journeyIt->second.size() != 1) {
			result.report.skipped("passengers.route_choice", routeChoiceSource);
			record(result.sources.routeChoice, routeRow, personId, false, true,
				"Passenger route-choice journey reference is missing or ambiguous");
			addDiag(SceneSeverity::Warning, "scene.import.ref",
				"Passenger route-choice journey reference is missing or ambiguous",
				result.sources.routeChoice, routeRow, "passengers.route_choice", true);
			continue;
		}
		const auto target = journeyIt->second.front();
		ScenePassengerJourney& targetJourney = result.passengers[target.first].journeys[target.second];
		std::vector<std::string> transferStations;
		for (int i = 0; i < transferCount; ++i) {
			if (static_cast<std::size_t>(i) >= transferColumns.size())
				break;
			transferStations.push_back(fields[transferColumns[static_cast<std::size_t>(i)]]);
		}
		if (static_cast<int>(transferStations.size()) != transferCount
			|| static_cast<std::size_t>(transferCount + 1) > serviceColumns.size()) {
			result.report.skipped("passengers.route_choice", routeChoiceSource);
			record(result.sources.routeChoice, routeRow, personId, false, true,
				"Passenger route-choice leg columns are incomplete");
			addDiag(SceneSeverity::Warning, "scene.import.ref",
				"Passenger route-choice leg columns are incomplete", result.sources.routeChoice,
				routeRow, "passengers.route_choice", true);
			continue;
		}
		std::vector<std::string> legServices;
		for (int i = 0; i <= transferCount; ++i)
			legServices.push_back(fields[serviceColumns[static_cast<std::size_t>(i)]]);
		std::vector<std::string> legStations;
		legStations.push_back(targetJourney.originStationId);
		bool transferUnresolved = false;
		for (const auto& transfer : transferStations) {
			bool ambiguous = false;
			const std::string station = passengerStationIdFor(stations, transfer, ambiguous);
			legStations.push_back(station);
			transferUnresolved = transferUnresolved || ambiguous || !knownStation(station);
		}
		legStations.push_back(targetJourney.destinationStationId);
		if (transferUnresolved)
			addDiag(SceneSeverity::Warning, "scene.import.ref",
				"Passenger route-choice transfer station is unresolved or ambiguous", result.sources.routeChoice,
				routeRow, "passengers.route_choice", true);
		bool unresolved = transferUnresolved;
		std::vector<ScenePassengerLeg> resolvedLegs;
		const auto resolveServiceToken = [&services](const std::string& token,
											 std::string& serviceId, int& occurrence) {
			const std::size_t separator = token.rfind('-');
			if (separator == std::string::npos || separator == 0 || separator + 1 >= token.size()
				|| !parseIntegerToken(token.substr(separator + 1), occurrence) || occurrence < 1)
				return false;
			const std::string base = normaliseServiceSeparators(token.substr(0, separator));
			std::vector<const SceneService*> matches;
			for (const auto& service : services) {
				if (normaliseServiceSeparators(service.id) == base)
					matches.push_back(&service);
			}
			if (matches.empty()) {
				for (const auto& service : services)
					if (!service.operatingCode.empty()
						&& normaliseServiceSeparators(service.operatingCode) == base)
						matches.push_back(&service);
			}
			if (matches.size() != 1)
				return false;
			serviceId = matches.front()->id;
			return true;
		};
		for (std::size_t i = 0; i < legServices.size(); ++i) {
			const std::string& token = legServices[i];
			std::string serviceId;
			int occurrence = 1;
			bool legOriginAmbiguous = false, legDestinationAmbiguous = false;
			if (i >= legStations.size() - 1)
				break;
			const std::string origin = passengerStationIdFor(stations, legStations[i], legOriginAmbiguous);
			const std::string destinationStation = passengerStationIdFor(stations, legStations[i + 1], legDestinationAmbiguous);
			const bool serviceResolved = resolveServiceToken(token, serviceId, occurrence);
			const auto serviceIt = std::find_if(services.begin(), services.end(), [&serviceId](const SceneService& service) {
				return service.id == serviceId;
			});
			const bool stationsResolved = !legOriginAmbiguous && !legDestinationAmbiguous
				&& knownStation(origin) && knownStation(destinationStation);
			bool legResolved = serviceResolved && stationsResolved;
			ScenePassengerLeg leg;
			if (!serviceResolved || !stationsResolved) {
				unresolved = true;
				addDiag(SceneSeverity::Warning, "scene.import.ref",
					"Passenger route-choice service or station reference is unresolved",
					result.sources.routeChoice, routeRow, "passengers.route_choice", true);
			} else {
				leg.originStationId = origin;
				leg.destinationStationId = destinationStation;
				leg.serviceId = serviceId;
				SceneServiceStopPair stopPair;
				if (serviceIt == services.end() || !resolveScenePassengerLegStops(*serviceIt, leg, stopPair)) {
					legResolved = false;
					unresolved = true;
					addDiag(SceneSeverity::Warning, "scene.import.ref",
						"Passenger route-choice stations are missing or out of service stop order",
						result.sources.routeChoice, routeRow, "passengers.route_choice", true);
				}
			}
			if (legResolved) {
				leg.id = targetJourney.id + ".leg." + std::to_string(i + 1);
				leg.occurrence = occurrence;
				resolvedLegs.push_back(std::move(leg));
			}
		}
		if (!unresolved)
			for (ScenePassengerLeg& resolved : resolvedLegs)
				targetJourney.legs.push_back(std::move(resolved));
		result.report.converted("passengers.route_choice", routeChoiceSource);
		record(result.sources.routeChoice, routeRow, personId, true, unresolved,
			unresolved ? "Accepted with unresolved service or station reference" : "Accepted");
	}
	return result;
}

namespace {

// The state of one import of a legacy case that several steps share.
struct ImportContext {
	struct NodeRef {
		std::string id;
		double x = 0.0;
	};
	struct Relation {
		std::string serviceId;
		std::string operatingCode;
		std::string compositionId;
		std::string timetablePath;
		double entryTime = 0.0;
		double headway = 0.0;
		bool hasRepeat = false;
		int routeIndex = 0;
	};
	struct UnitRelation {
		std::string id;
		std::string dataPath;
		std::string tractionPath;
	};

	fs::path legacyPath; // the legacy case folder
	std::string sceneName;
	KnownCase knownCase; // what the folder and the name select
	SceneImportResult result;
	ReportBuilder report;
	SceneModel scene; // the scene that the import builds

	std::string baseTime;
	SceneSimulationSettings settings;
	fs::path trackRoot;								 // TrackLines, or the case folder when the track folders are there
	fs::path areaSidecar;							 // TrackLines/EGTRAINSignallingAreas.json; empty when there is none
	fs::path guiDir;								 // empty when there is none
	std::vector<std::pair<int, fs::path>> trackDirs; // by track number
	std::unordered_map<std::string, std::vector<NodeRef>> nodesByTrack;
	std::vector<NodeRef> allNodes;
	std::set<std::string> blockIds;
	std::unordered_map<std::string, int> arcIdentityCounts; // how often each arc id has been read
	std::vector<Relation> relations;
	std::vector<UnitRelation> unitRelations;
	std::unordered_set<std::string> referencedRoutes; // the routes that the trains use
	std::vector<std::pair<int, fs::path>> routeFiles; // by route number
	std::set<std::string> loadedRouteIds;
	std::vector<SceneDiagnostic> areaDiagnostics; // the errors of the areas of the area sidecar
	SceneScenario baseline = makeBaselineScenario();

	void addDiag(SceneSeverity severity, const std::string& code, const std::string& message,
		const std::string& file = "", const std::string& category = "", bool unresolved = false) {
		SceneDiagnostic diagnostic;
		diagnostic.severity = severity;
		diagnostic.code = code;
		diagnostic.message = message;
		diagnostic.file = file;
		result.diagnostics.push_back(diagnostic);
		if (unresolved && !category.empty()) report.unresolved(category, file);
	}
	// Reads a legacy file. A file that cannot be read is reported with severity and counted as skipped, and content
	// stays empty, so the caller parses no rows from it.
	bool readLegacyFile(const fs::path& path, SceneSeverity severity, const std::string& category,
		const std::string& source, std::string& content) {
		if (readFile(path, content))
			return true;
		report.skipped(category, source);
		addDiag(severity, "scene.import.read",
			"Cannot read " + path.filename().u8string() + ": it cannot be opened or is not valid UTF-16",
			path.u8string());
		return false;
	}
};

} // namespace

// True when every part of the reference names a known block, and there is one.
static bool blockReferenceKnown(const std::set<std::string>& blockIds, const std::string& reference) {
	bool named = false;
	for (const std::string& part : sectionReferenceParts(reference)) {
		if (part.empty()) continue;
		const std::optional<SectionReferencePart> parsed = parseSectionReferencePart(part);
		if (!parsed || blockIds.count(parsed->blockId) == 0) return false;
		named = true;
	}
	return named;
}

static std::string stationIdFor(const std::vector<SceneStation>& stations, const std::string& raw, bool& ambiguous) {
	ambiguous = false;
	for (const SceneStation& station : stations)
		if (station.id == raw)
			return raw;
	const std::string normalized = normaliseStationName(raw);
	std::vector<std::size_t> matches;
	for (std::size_t i = 0; i < stations.size(); ++i)
		if (normaliseStationName(stations[i].id) == normalized)
			matches.push_back(i);
	if (matches.size() == 1)
		return stations[matches[0]].id;
	if (matches.size() > 1)
		ambiguous = true;
	return raw;
}

// Reads the base time and the simulation settings.
static void importSettings(ImportContext& context) {
	// An export carries the base time and the settings in a sidecar. Otherwise
	// InitialParameters is compiled into the current runtime, not stored in
	// the legacy case directory. Only the known case/name pairs are safe to
	// convert; unknown cases remain importable without guessed defaults.
	bool knownSettings = false;
	std::string settingsSource = "compiled InitialParameters";
	const fs::path settingsSidecar = findChild(context.legacyPath, "EGTRAINInitialParameters.json");
	if (!settingsSidecar.empty()) {
		std::string content;
		const json sidecar = readFile(settingsSidecar, content) ? json::parse(content, nullptr, false) : json();
		knownSettings = sidecar.is_object() && sidecar.contains("format_version") && sidecar["format_version"] == 1;
		if (knownSettings) {
			std::vector<SceneDiagnostic> problems;
			const SceneFieldReader reader("EGTRAINInitialParameters.json", kSceneFileFieldCodes, problems);
			reader.stringField(sidecar, "base_time", "", context.baseTime, false);
			decodeSimulationSettings(reader, sidecar, context.settings);
			knownSettings = problems.empty();
		}
		if (knownSettings) {
			settingsSource = settingsSidecar.u8string();
		} else {
			context.baseTime.clear();
			context.settings = SceneSimulationSettings();
			context.addDiag(SceneSeverity::Warning, "scene.import.settings", "Malformed or unsupported settings file ignored",
				settingsSidecar.u8string(), "simulation_settings");
		}
	}
	if (!knownSettings) {
		context.baseTime = context.knownCase.baseTime;
		context.settings.durationSeconds = context.knownCase.durationSeconds;
		knownSettings = !context.baseTime.empty();
		context.settings.hasDuration = context.settings.hasBufferTime = context.settings.hasRecoveryTime = knownSettings;
	}
	if (knownSettings) {
		context.report.source("simulation_settings", settingsSource);
		context.report.converted("simulation_settings", settingsSource);
	} else {
		context.report.source("simulation_settings", settingsSource);
		context.report.skipped("simulation_settings", settingsSource);
		context.report.unresolved("simulation_settings", settingsSource);
		context.addDiag(SceneSeverity::Warning, "scene.import.settings",
			"No base time or duration found for " + context.sceneName + ". Set them in Case Settings.",
			context.sceneName, "simulation_settings");
	}
}

// Finds the track folders and the area sidecar. Track numbers that are not unique whole numbers stop an import
// with an area sidecar, and then it returns false.
static bool findTrackFolders(ImportContext& context) {
	context.trackRoot = findChild(context.legacyPath, "TrackLines");
	if (context.trackRoot.empty()) context.trackRoot = findChild(context.legacyPath, "Tracklines");
	const fs::path sidecarRoot = findChild(context.legacyPath, "TrackLines");
	context.areaSidecar = sidecarRoot.empty() ? fs::path() : findChild(sidecarRoot, "EGTRAINSignallingAreas.json");
	fs::path noncanonicalTrack;
	auto scanTrackDirs = [&](const fs::path& root) {
		std::error_code scanEc;
		if (!fs::is_directory(root, scanEc)) return;
		for (const auto& entry : fs::directory_iterator(root, scanEc)) {
			if (!entry.is_directory(scanEc)) continue;
			const std::string name = entry.path().filename().u8string();
			if (name.size() < 2 || lowerCopy(name.substr(0, 1)) != "b") continue;
			const std::string number = name.substr(1);
			if (number.empty() || !std::all_of(number.begin(), number.end(), [](unsigned char c) { return std::isdigit(c); })) continue;
			int index = 0;
			if (parseIntegerToken(number, index)) {
				context.trackDirs.push_back({index, entry.path()});
				if (number != std::to_string(index)) noncanonicalTrack = entry.path();
			} else noncanonicalTrack = entry.path();
		}
	};
	if (!context.trackRoot.empty()) scanTrackDirs(context.trackRoot);
	if (context.trackDirs.empty()) {
		scanTrackDirs(context.legacyPath);
		if (context.trackRoot.empty()) context.trackRoot = context.legacyPath;
	}
	if (!context.areaSidecar.empty()) {
		std::set<int> reconstructedTracks;
		for (const auto& track : context.trackDirs)
			if (!reconstructedTracks.insert(track.first).second) noncanonicalTrack = track.second;
		if (!noncanonicalTrack.empty()) {
			context.addDiag(SceneSeverity::Error, "scene.import.ref", "Track numbers must be unique whole numbers", noncanonicalTrack.u8string());
			return false;
		}
	}

	std::sort(context.trackDirs.begin(), context.trackDirs.end(), [](const auto& a, const auto& b) {
		if (a.first != b.first) return a.first < b.first;
		return a.second.u8string() < b.second.u8string();
	});
	context.trackDirs.erase(std::unique(context.trackDirs.begin(), context.trackDirs.end(), [](const auto& a, const auto& b) {
		return a.first == b.first && comparablePath(a.second) == comparablePath(b.second);
	}),
		context.trackDirs.end());
	return true;
}

// Reads NodiCumPari.txt of a track.
static void importTrackNodes(ImportContext& context, const std::string& trackId, const fs::path& trackDir) {
	const fs::path nodesPath = findChild(trackDir, "NodiCumPari.txt");
	const std::string nodeSource = (trackDir / "NodiCumPari.txt").lexically_normal().u8string();
	if (!nodesPath.empty()) {
		std::string content;
		context.readLegacyFile(nodesPath, SceneSeverity::Warning, "infrastructure.nodes", nodeSource, content);
		std::stringstream input(content);
		std::string line;
		int rowIndex = 0;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("infrastructure.nodes", nodeSource);
			const auto tokens = readTokens(line);
			if (tokens.size() < 3) {
				context.report.skipped("infrastructure.nodes", nodeSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed node row " + std::to_string(rowIndex), nodesPath.u8string());
				++rowIndex;
				continue;
			}
			double legacyId = 0.0, x = 0.0, y = 0.0;
			if (!parseDoubleToken(tokens[0], legacyId) || !parseDoubleToken(tokens[1], x) || !parseDoubleToken(tokens[2], y)) {
				context.report.skipped("infrastructure.nodes", nodeSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Invalid node row " + std::to_string(rowIndex), nodesPath.u8string());
				++rowIndex;
				continue;
			}
			const std::string nodeId = trackId + ".node." + tokens[0];
			context.scene.nodes.push_back(SceneNode{nodeId, trackId, x, y});
			context.nodesByTrack[trackId].push_back({nodeId, x});
			context.allNodes.push_back({nodeId, x});
			context.report.converted("infrastructure.nodes", nodeSource);
			++rowIndex;
		}
	} else {
		context.report.row("infrastructure.nodes", nodeSource).skippedCount++;
		context.addDiag(SceneSeverity::Warning, "scene.import.missing", "Missing NodiCumPari.txt", nodeSource);
	}
}

// Reads ArchiCumPari.txt of a track.
static void importTrackArcs(ImportContext& context, const std::string& trackId, const fs::path& trackDir) {
	const fs::path arcsPath = findChild(trackDir, "ArchiCumPari.txt");
	const std::string arcSource = (trackDir / "ArchiCumPari.txt").lexically_normal().u8string();
	if (!arcsPath.empty()) {
		std::string content;
		context.readLegacyFile(arcsPath, SceneSeverity::Warning, "infrastructure.arcs", arcSource, content);
		std::stringstream input(content);
		std::string line;
		int rowIndex = 0;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("infrastructure.arcs", arcSource);
			const auto tokens = readTokens(line);
			if (tokens.size() < 6) {
				context.report.skipped("infrastructure.arcs", arcSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed arc row " + std::to_string(rowIndex), arcsPath.u8string());
				++rowIndex;
				continue;
			}
			double legacyId = 0.0, from = 0.0, to = 0.0, radius = 0.0, gradient = 0.0, speed = 0.0;
			if (!parseDoubleToken(tokens[0], legacyId) || !parseDoubleToken(tokens[1], from) || !parseDoubleToken(tokens[2], to)
				|| !parseDoubleToken(tokens[3], radius) || !parseDoubleToken(tokens[4], gradient) || !parseDoubleToken(tokens[5], speed)) {
				context.report.skipped("infrastructure.arcs", arcSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Invalid arc row " + std::to_string(rowIndex), arcsPath.u8string());
				++rowIndex;
				continue;
			}
			std::string fromToken = tokens[1];
			const std::string& toToken = tokens[2];
			if (context.knownCase.paimpolArcFix && trackId == "B4" && tokens[0] == "108"
				&& fromToken == "1" && toToken == "10") {
				// Paimpol's source arc 108 restarts the linear B4 chain at node 1.
				// This exact source correction restores the validated 9 -> 10 link.
				fromToken = "9";
				context.addDiag(SceneSeverity::Warning, "scene.import.adjusted",
					"Adjusted Paimpol B4 arc 108 to continue the ordered node chain",
					arcsPath.u8string());
			}
			const std::string fromId = trackId + ".node." + fromToken;
			const std::string toId = trackId + ".node." + toToken;
			bool fromKnown = false, toKnown = false;
			for (const auto& node : context.nodesByTrack[trackId]) {
				if (node.id == fromId) fromKnown = true;
				if (node.id == toId) toKnown = true;
			}
			const std::string arcBaseId = trackId + ".arc." + tokens[0];
			const int arcOccurrence = context.arcIdentityCounts[arcBaseId]++;
			const std::string arcId = arcOccurrence == 0 ? arcBaseId
														 : arcBaseId + "." + std::to_string(arcOccurrence + 1);
			context.scene.arcs.push_back(SceneArc{arcId, trackId, fromId, toId, radius, gradient, speed});
			context.report.converted("infrastructure.arcs", arcSource);
			if (!fromKnown || !toKnown) {
				context.addDiag(SceneSeverity::Warning, "scene.import.ref", "Arc refers to an unknown node: " + arcId,
					arcsPath.u8string(), "infrastructure.arcs", true);
			}
			++rowIndex;
		}
	} else {
		context.report.row("infrastructure.arcs", arcSource).skippedCount++;
		context.addDiag(SceneSeverity::Warning, "scene.import.missing", "Missing ArchiCumPari.txt", arcSource);
	}
}

// Reads BlockCumPari.txt of a track.
static void importTrackBlocks(ImportContext& context, const std::string& trackId, const fs::path& trackDir) {
	const fs::path blocksPath = findChild(trackDir, "BlockCumPari.txt");
	const std::string blockSource = (trackDir / "BlockCumPari.txt").lexically_normal().u8string();
	if (!blocksPath.empty()) {
		std::string content;
		context.readLegacyFile(blocksPath, SceneSeverity::Warning, "infrastructure.blocks", blockSource, content);
		std::stringstream input(content);
		std::string line;
		int rowIndex = 0;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("infrastructure.blocks", blockSource);
			const auto tokens = readTokens(line);
			double ignoredIdentity = 0.0, length = 0.0;
			if (tokens.size() < 2 || !parseDoubleToken(tokens[0], ignoredIdentity)
				|| !parseDoubleToken(tokens[1], length)) {
				context.report.skipped("infrastructure.blocks", blockSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed block row " + std::to_string(rowIndex), blocksPath.u8string());
				++rowIndex;
				continue;
			}
			if (length < 0.0) {
				length = std::fabs(length);
				context.addDiag(SceneSeverity::Warning, "scene.import.adjusted",
					"Negative block length made positive",
					blocksPath.u8string());
			}
			const std::string blockId = std::to_string(rowIndex) + "-" + trackId;
			context.scene.blocks.push_back(SceneBlock{blockId, trackId, length});
			context.blockIds.insert(blockId);
			context.report.converted("infrastructure.blocks", blockSource);
			++rowIndex;
		}
	} else {
		context.report.row("infrastructure.blocks", blockSource).skippedCount++;
		context.addDiag(SceneSeverity::Warning, "scene.import.missing", "Missing BlockCumPari.txt", blockSource);
	}
}

// Reads the three files of each track.
static void importTracks(ImportContext& context) {
	const std::string trackSource = context.trackRoot.filename().empty() ? context.trackRoot.u8string() : context.trackRoot.filename().u8string();
	context.report.row("infrastructure.tracks", trackSource).sourceCount = static_cast<int>(context.trackDirs.size());
	for (const auto& track : context.trackDirs) {
		const int trackNumber = track.first;
		const std::string trackId = "B" + std::to_string(trackNumber);
		context.scene.tracks.push_back(SceneTrack{trackId});
		context.report.converted("infrastructure.tracks", trackSource);

		importTrackNodes(context, trackId, track.second);
		importTrackArcs(context, trackId, track.second);
		importTrackBlocks(context, trackId, track.second);
	}
}

// Reads Connections.txt.
static void importConnections(ImportContext& context) {
	const fs::path connectionsPath = findChild(context.trackRoot, "Connections.txt");
	const std::string connectionsSource = (context.trackRoot / "Connections.txt").lexically_normal().u8string();
	auto findNodeAt = [&](const std::string& trackId, double x) {
		std::vector<ImportContext::NodeRef> matches;
		for (const auto& node : context.nodesByTrack[trackId])
			if (node.x == x) matches.push_back(node); // runtime uses exact equality
		return matches;
	};
	if (!connectionsPath.empty()) {
		std::string content;
		context.readLegacyFile(connectionsPath, SceneSeverity::Warning, "infrastructure.connections", connectionsSource, content);
		std::stringstream input(content);
		std::string line;
		int rowIndex = 0;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("infrastructure.connections", connectionsSource);
			const auto tokens = readTokens(line);
			if (tokens.size() < 4 || tokens.size() > 5) {
				context.report.skipped("infrastructure.connections", connectionsSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed connection row " + std::to_string(rowIndex), connectionsPath.u8string());
				++rowIndex;
				continue;
			}
			int firstTrack = 0, secondTrack = 0;
			double firstX = 0.0, secondX = 0.0, speed = 0.0;
			const bool valid = parseIntegerToken(tokens[0], firstTrack) && parseDoubleToken(tokens[1], firstX)
				&& parseIntegerToken(tokens[2], secondTrack) && parseDoubleToken(tokens[3], secondX)
				&& (tokens.size() == 4 || parseDoubleToken(tokens[4], speed));
			if (!valid) {
				context.report.skipped("infrastructure.connections", connectionsSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Invalid connection row " + std::to_string(rowIndex), connectionsPath.u8string());
				++rowIndex;
				continue;
			}
			const std::string firstTrackId = "B" + std::to_string(firstTrack);
			const std::string secondTrackId = "B" + std::to_string(secondTrack);
			const auto firstMatches = findNodeAt(firstTrackId, firstX);
			const auto secondMatches = findNodeAt(secondTrackId, secondX);
			if (firstMatches.size() != 1 || secondMatches.size() != 1) {
				context.report.skipped("infrastructure.connections", connectionsSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.coordinate",
					"Connection row " + std::to_string(rowIndex) + " was not imported: its ends match "
						+ std::to_string(firstMatches.size()) + " and " + std::to_string(secondMatches.size())
						+ " nodes, not one each",
					connectionsPath.u8string(),
					"infrastructure.connections", true);
				++rowIndex;
				continue;
			}
			const std::string connectionId = "connection." + std::to_string(rowIndex);
			context.scene.connections.push_back(SceneConnection{connectionId, firstMatches[0].id, secondMatches[0].id, tokens.size() == 5, speed});
			context.report.converted("infrastructure.connections", connectionsSource);
			++rowIndex;
		}
	} else if (!context.trackDirs.empty()) {
		context.report.row("infrastructure.connections", connectionsSource).skippedCount++;
		context.addDiag(SceneSeverity::Warning, "scene.import.missing", "Missing Connections.txt", connectionsSource);
	}
}

// Reads Stations.txt.
static void importStations(ImportContext& context) {
	// Stations are merged by their legacy name. Runtime station assignment uses
	// exact X equality; every exact node match becomes a platform, while zero or
	// multiple matches are reported instead of guessed.
	fs::path stationsPath = findChild(context.trackRoot, "Stations.txt");
	if (stationsPath.empty() && context.trackRoot != context.legacyPath)
		stationsPath = findChild(context.legacyPath, "Stations.txt");
	const std::string stationsSource = stationsPath.empty()
		? (context.trackRoot / "Stations.txt").lexically_normal().u8string()
		: stationsPath.u8string();
	std::unordered_map<std::string, std::size_t> stationIndex;
	if (!stationsPath.empty()) {
		std::string content;
		context.readLegacyFile(stationsPath, SceneSeverity::Error, "stations", stationsSource, content);
		std::stringstream input(content);
		std::string line;
		int rowIndex = 0;
		while (std::getline(input, line)) {
			if (trim(line).empty())
				continue;
			context.report.source("stations", stationsSource);
			std::string positionToken;
			std::string stationName;
			const auto tabTokens = splitTab(line);
			if (tabTokens.size() >= 2) {
				positionToken = tabTokens[0];
				stationName = tabTokens[1];
			} else {
				const auto tokens = readTokens(line);
				if (tokens.size() < 2) {
					context.report.skipped("stations", stationsSource);
					context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed station row " + std::to_string(rowIndex), stationsPath.u8string());
					++rowIndex;
					continue;
				}
				positionToken = tokens[0];
				const std::size_t nameStart = line.find(tokens[1]);
				stationName = nameStart == std::string::npos ? tokens[1] : trim(line.substr(nameStart));
			}
			double position = 0.0;
			if (stationName.empty() || !parseDoubleToken(positionToken, position)) {
				context.report.skipped("stations", stationsSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Invalid station row " + std::to_string(rowIndex), stationsPath.u8string());
				++rowIndex;
				continue;
			}
			std::size_t index = 0;
			const auto found = stationIndex.find(stationName);
			if (found == stationIndex.end()) {
				index = context.scene.stations.size();
				stationIndex[stationName] = index;
				SceneStation station;
				station.id = stationName;
				station.name = stationName;
				station.hasPosition = true;
				station.positionKm = position;
				context.scene.stations.push_back(std::move(station));
			} else {
				index = found->second;
			}
			const auto& matches = context.allNodes;
			int matched = 0;
			for (const auto& node : matches) {
				if (node.x != position)
					continue;
				++matched;
				ScenePlatform platform;
				platform.id = stationName + ".platform." + std::to_string(context.scene.stations[index].platforms.size() + 1);
				platform.nodeIds = {node.id};
				context.scene.stations[index].platforms.push_back(std::move(platform));
			}
			if (matched == 0) {
				context.addDiag(SceneSeverity::Warning, "scene.import.coordinate",
					"Station " + stationName + " at " + positionToken + " has no exact node match",
					stationsPath.u8string(), "stations", true);
			}
			context.report.converted("stations", stationsSource);
			++rowIndex;
		}
	} else {
		context.report.row("stations", stationsSource).skippedCount++;
		context.addDiag(SceneSeverity::Error, "scene.import.missing", "Missing TrackLines/Stations.txt", stationsSource);
	}
}

// Reads the track display rows of GUI/caseStudyTrackData.txt and GUI/unusedTracks.txt.
static void importTrackViews(ImportContext& context) {
	const fs::path trackViewPath = context.guiDir.empty() ? fs::path()
														  : findChild(context.guiDir, "caseStudyTrackData.txt");
	std::unordered_set<std::string> hiddenTrackIds;
	const fs::path hiddenTracksPath = context.guiDir.empty() ? fs::path() : findChild(context.guiDir, "unusedTracks.txt");
	if (!hiddenTracksPath.empty()) {
		std::string content;
		context.readLegacyFile(hiddenTracksPath, SceneSeverity::Warning, "views.tracks", hiddenTracksPath.u8string(), content);
		std::stringstream input(content);
		int trackNumber = 0;
		while (input >> trackNumber)
			hiddenTrackIds.insert("B" + std::to_string(trackNumber));
	}
	const std::string trackViewSource = trackViewPath.empty()
		? (context.legacyPath / "GUI/caseStudyTrackData.txt").u8string()
		: trackViewPath.u8string();
	std::unordered_set<std::string> knownTrackIds;
	for (const auto& track : context.scene.tracks)
		knownTrackIds.insert(track.id);
	std::unordered_set<std::string> importedTrackIds;
	if (!trackViewPath.empty()) {
		std::string content;
		context.readLegacyFile(trackViewPath, SceneSeverity::Warning, "views.tracks", trackViewSource, content);
		std::stringstream input(content);
		std::string line;
		int rowIndex = 0;
		while (std::getline(input, line)) {
			if (trim(line).empty())
				continue;
			context.report.source("views.tracks", trackViewSource);
			const auto fields = splitTab(line);
			int trackNumber = 0;
			int level = 0;
			int region = 0;
			const bool levelValid = fields.size() >= 2
				&& (fields[1].empty() || parseIntegerToken(fields[1], level));
			if (fields.size() < 3 || !parseIntegerToken(fields[0], trackNumber) || !levelValid
				|| !parseIntegerToken(fields[2], region) || region < 0) {
				context.report.skipped("views.tracks", trackViewSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse",
					"Malformed track display row " + std::to_string(rowIndex), trackViewPath.u8string());
				++rowIndex;
				continue;
			}
			const std::string trackId = "B" + std::to_string(trackNumber);
			if (knownTrackIds.count(trackId) == 0 || !importedTrackIds.insert(trackId).second) {
				context.report.skipped("views.tracks", trackViewSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.ref",
					"Track display row refers to an unknown or duplicate track " + trackId,
					trackViewPath.u8string(), "views.tracks", knownTrackIds.count(trackId) == 0);
				++rowIndex;
				continue;
			}
			context.scene.trackViews.push_back(SceneTrackView{trackId, level, region, hiddenTrackIds.count(trackId) == 0});
			context.report.converted("views.tracks", trackViewSource);
			++rowIndex;
		}
	}
	for (const auto& trackId : hiddenTrackIds) {
		if (knownTrackIds.count(trackId) == 0 || !importedTrackIds.insert(trackId).second)
			continue;
		context.scene.trackViews.push_back(SceneTrackView{trackId, 0, 0, false});
		context.report.source("views.tracks", hiddenTracksPath.u8string());
		context.report.converted("views.tracks", hiddenTracksPath.u8string());
	}
	// The original drew every track of four nodes of this case as a double switch.
	if (context.knownCase.doubleSwitches) {
		std::unordered_map<std::string, int> nodeCounts;
		for (const auto& node : context.scene.nodes)
			++nodeCounts[node.trackId];
		for (auto& view : context.scene.trackViews)
			view.doubleSwitch = nodeCounts[view.trackId] == 4;
	}
}

// Reads GUI/StationsCoord.txt.
static void importStationViews(ImportContext& context) {
	const fs::path stationViewPath = context.guiDir.empty() ? fs::path()
															: findChild(context.guiDir, "StationsCoord.txt");
	const std::string stationViewSource = stationViewPath.empty()
		? (context.legacyPath / "GUI/StationsCoord.txt").u8string()
		: stationViewPath.u8string();
	if (!stationViewPath.empty()) {
		std::string content;
		context.readLegacyFile(stationViewPath, SceneSeverity::Warning, "views.stations", stationViewSource, content);
		std::stringstream input(content);
		std::string line;
		int rowIndex = 0;
		std::unordered_set<std::string> importedStationIds;
		auto stationViewIdFor = [&](const std::string& raw,
									const std::vector<std::pair<int, double>>& regions, bool& ambiguous) {
			ambiguous = false;
			std::vector<std::string> exact;
			for (const SceneStation& station : context.scene.stations)
				if (station.id == raw)
					exact.push_back(station.id);
			if (exact.size() == 1)
				return exact.front();
			if (exact.size() > 1) {
				ambiguous = true;
				return std::string();
			}
			const std::string normalized = normaliseStationName(raw);
			std::set<std::string> matches;
			for (const SceneStation& station : context.scene.stations) {
				if (normaliseStationName(station.id) == normalized || normaliseStationName(station.name) == normalized)
					matches.insert(station.id);
			}
			if (matches.size() == 1)
				return *matches.begin();
			if (matches.size() > 1) {
				ambiguous = true;
				return std::string();
			}
			std::set<std::string> positionMatches;
			constexpr double positionToleranceKm = 1e-6;
			for (const SceneStation& station : context.scene.stations) {
				if (!station.hasPosition || !std::isfinite(station.positionKm))
					continue;
				for (const auto& region : regions) {
					if (std::isfinite(region.second)
						&& std::fabs(station.positionKm - region.second) <= positionToleranceKm) {
						positionMatches.insert(station.id);
						break;
					}
				}
			}
			if (positionMatches.size() == 1)
				return *positionMatches.begin();
			ambiguous = positionMatches.size() > 1;
			return std::string();
		};
		while (std::getline(input, line)) {
			if (trim(line).empty())
				continue;
			context.report.source("views.stations", stationViewSource);
			const auto fields = splitTab(line);
			bool valid = fields.size() >= 5 && fields.size() <= 6;
			double latitude = 0.0;
			double longitude = 0.0;
			if (valid && (!parseDoubleToken(fields[1], latitude) || !parseDoubleToken(fields[2], longitude)))
				valid = false;
			const auto regionFields = valid ? splitCsvNaive(fields[3]) : std::vector<std::string>();
			const auto positionFields = valid ? splitCsvNaive(fields[4]) : std::vector<std::string>();
			if (valid && (regionFields.empty() || regionFields.size() != positionFields.size()))
				valid = false;
			std::vector<std::pair<int, double>> regions;
			std::unordered_set<int> regionIds;
			if (valid) {
				for (std::size_t index = 0; index < regionFields.size(); ++index) {
					int region = 0;
					double position = 0.0;
					if (!parseIntegerToken(regionFields[index], region) || region < 0 || !parseDoubleToken(positionFields[index], position) || !regionIds.insert(region).second) {
						valid = false;
						break;
					}
					regions.emplace_back(region, position);
				}
			}
			std::vector<std::string> corridors;
			if (valid && fields.size() == 6) {
				for (const auto& corridor : splitCsvNaive(fields[5]))
					if (!corridor.empty())
						corridors.push_back(corridor);
			}
			const bool parsed = valid;
			bool ambiguous = false;
			const std::string stationId = valid ? stationViewIdFor(fields[0], regions, ambiguous) : std::string();
			if (stationId.empty() || ambiguous || !importedStationIds.insert(stationId).second)
				valid = false;
			if (!valid) {
				context.report.skipped("views.stations", stationViewSource);
				const bool unresolved = parsed && (stationId.empty() || ambiguous);
				const std::string stationLabel = fields.empty() ? "<missing>" : fields[0];
				context.addDiag(SceneSeverity::Warning, unresolved ? "scene.import.ref" : "scene.import.parse",
					unresolved ? "Station display row has an unresolved or ambiguous station " + stationLabel
							   : "Malformed station display row " + std::to_string(rowIndex),
					stationViewPath.u8string(), "views.stations", unresolved);
				++rowIndex;
				continue;
			}
			context.scene.stationViews.push_back(SceneStationView{stationId, latitude, longitude, std::move(regions), std::move(corridors)});
			context.report.converted("views.stations", stationViewSource);
			++rowIndex;
		}
	}
}

// Reads trainNames.txt, or lists the Trains folder, and reads the train files.
static void importTrains(ImportContext& context) {
	// Read the explicit train manifest before routes so services can retain
	// their route references and rolling-stock relationships independently.
	std::set<std::string> unitIds;
	std::set<std::string> serviceIds;
	std::vector<std::string> trainFiles;
	const fs::path trainsDir = findChild(context.legacyPath, "Trains");
	const fs::path manifestPath = findChild(context.legacyPath, "trainNames.txt");
	const std::string manifestSource = manifestPath.empty() ? (context.legacyPath / "trainNames.txt").u8string() : manifestPath.u8string();
	// A manifest that cannot be read is reported and replaced by the Trains directory, as a missing one is.
	std::string manifestContent;
	if (!manifestPath.empty()
		&& context.readLegacyFile(manifestPath, SceneSeverity::Warning, "rolling_stock.manifest", manifestSource, manifestContent)) {
		std::stringstream input(manifestContent);
		std::string line;
		while (std::getline(input, line)) {
			line = trim(line);
			if (line.empty()) continue;
			const std::string lowerLine = lowerCopy(line);
			if (lowerLine.find("txt") != std::string::npos) trainFiles.push_back("Trains/" + line);
		}
		context.report.row("rolling_stock.manifest", manifestSource).sourceCount = static_cast<int>(trainFiles.size());
	} else {
		if (manifestPath.empty())
			context.addDiag(SceneSeverity::Info, "scene.import.info", "trainNames.txt is missing, so every .txt file in the Trains folder was read", manifestSource);
		std::error_code scanEc;
		if (fs::is_directory(trainsDir, scanEc)) {
			for (const auto& entry : fs::directory_iterator(trainsDir, scanEc)) {
				if (!entry.is_regular_file(scanEc)) continue;
				const std::string name = entry.path().filename().u8string();
				if (lowerCopy(entry.path().extension().u8string()) == ".txt" && lowerCopy(name) != "trainnames.txt")
					trainFiles.push_back("Trains/" + name);
			}
		}
		std::sort(trainFiles.begin(), trainFiles.end());
		context.report.row("rolling_stock.manifest", manifestSource).sourceCount = static_cast<int>(trainFiles.size());
	}

	for (const auto& trainFile : trainFiles) {
		const fs::path trainPath = resolvePath(context.legacyPath, trainFile);
		std::string content;
		if (!readFile(trainPath, content)) {
			context.report.skipped("rolling_stock.manifest", manifestSource);
			context.addDiag(SceneSeverity::Error, "scene.import.missing", "Missing train file: " + trainFile, trainPath.u8string());
			continue;
		}
		const auto tokens = readTokens(content);
		if (tokens.size() < 7) {
			context.report.skipped("rolling_stock.manifest", manifestSource);
			context.addDiag(SceneSeverity::Error, "scene.import.parse", "Train file has fewer than 7 values", trainPath.u8string());
			continue;
		}
		double entryTime = 0.0, headway = 0.0;
		int routeIndex = 0;
		if (!parseDoubleToken(tokens[1], entryTime) || !parseDoubleToken(tokens[2], headway) || !parseIntegerToken(tokens[3], routeIndex)) {
			context.report.skipped("rolling_stock.manifest", manifestSource);
			context.addDiag(SceneSeverity::Error, "scene.import.parse", "Train file has a value that is not a number", trainPath.u8string());
			continue;
		}
		std::string serviceId = tokens[0];
		const std::string originalServiceId = serviceId;
		for (int suffix = 2; serviceIds.count(serviceId); ++suffix) serviceId = originalServiceId + "_" + std::to_string(suffix);
		if (serviceId != originalServiceId)
			context.addDiag(SceneSeverity::Warning, "scene.import.adjusted", "Duplicate service name " + originalServiceId + " renamed to " + serviceId, trainPath.u8string());
		serviceIds.insert(serviceId);
		const std::string& dataPath = tokens[4];
		const std::string& tractionPath = tokens[5];
		const fs::path dataFile = pathFromUtf8(dataPath);
		std::string baseId = dataFile.stem().u8string();
		if (baseId.empty()) baseId = "train_unit";
		std::string unitId = baseId;
		for (int suffix = 2; unitIds.count(unitId); ++suffix) unitId = baseId + "_" + std::to_string(suffix);
		const auto existingUnit = std::find_if(context.unitRelations.begin(), context.unitRelations.end(), [&](const ImportContext::UnitRelation& value) {
			return value.dataPath == dataPath && value.tractionPath == tractionPath;
		});
		if (existingUnit != context.unitRelations.end()) unitId = existingUnit->id;
		else {
			unitIds.insert(unitId);
			context.unitRelations.push_back({unitId, dataPath, tractionPath});
		}
		const std::string routeId = "route" + std::to_string(routeIndex);
		context.referencedRoutes.insert(routeId);
		ImportContext::Relation relation;
		relation.serviceId = serviceId;
		relation.operatingCode = originalServiceId;
		relation.compositionId = unitId;
		relation.timetablePath = tokens[6];
		relation.entryTime = entryTime;
		relation.headway = headway;
		relation.hasRepeat = headway < kLegacyNoRepeatHeadwaySeconds;
		relation.routeIndex = routeIndex;
		context.relations.push_back(relation);
		context.report.converted("rolling_stock.manifest", manifestSource);
	}
}

// Reads the route files of the Routes folder.
static void importRoutes(ImportContext& context) {
	// Base routes are numeric and deterministic. Keep basic block IDs without
	// their @ delimiters; retain composite switch tokens exactly as runtime input.
	const fs::path routesDir = findChild(context.legacyPath, "Routes");
	std::error_code routeEc;
	if (!routesDir.empty() && fs::is_directory(routesDir, routeEc)) {
		for (const auto& entry : fs::directory_iterator(routesDir, routeEc)) {
			if (!entry.is_regular_file(routeEc)) continue;
			const std::string stem = entry.path().stem().u8string();
			const std::string lowerStem = lowerCopy(stem);
			if (lowerStem.size() <= 5 || lowerStem.substr(0, 5) != "route") continue;
			const std::string number = stem.substr(5);
			if (number.empty() || !std::all_of(number.begin(), number.end(), [](unsigned char c) { return std::isdigit(c); })) continue;
			int index = 0;
			if (parseIntegerToken(number, index)) context.routeFiles.push_back({index, entry.path()});
		}
	}
	std::sort(context.routeFiles.begin(), context.routeFiles.end(), [](const auto& a, const auto& b) {
		if (a.first != b.first) return a.first < b.first;
		return a.second.u8string() < b.second.u8string();
	});
	for (const auto& routeFile : context.routeFiles) {
		const std::string routeId = "route" + std::to_string(routeFile.first);
		const std::string source = routeFile.second.u8string();
		std::string content;
		if (!readFile(routeFile.second, content)) {
			context.report.skipped("signalling.routes", source);
			context.addDiag(SceneSeverity::Error, "scene.import.ref", "Missing route file: " + source, source);
			continue;
		}
		SceneRoute route;
		route.id = routeId;
		std::stringstream input(content);
		std::string line;
		int rowIndex = 0;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("signalling.routes", source);
			const auto tokens = readTokens(line);
			if (tokens.empty()) {
				context.report.skipped("signalling.routes", source);
				++rowIndex;
				continue;
			}
			const std::string& token = tokens[0];
			const std::string block = stripOuterAt(token);
			// A token that stripOuterAt keeps whole is not one block between '@', so it must be a switch transition.
			if (block == token && !isSwitchTransitionReference(token)) {
				context.report.skipped("signalling.routes", source);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed route block token at row " + std::to_string(rowIndex), source);
			}
			route.blocks.push_back(block);
			context.report.converted("signalling.routes", source);
			++rowIndex;
		}
		context.scene.routes.push_back(std::move(route));
		context.loadedRouteIds.insert(routeId);
	}
	for (const auto& routeId : context.referencedRoutes) {
		if (context.loadedRouteIds.count(routeId)) continue;
		const std::string number = routeId.substr(5);
		const fs::path missing = routesDir.empty() ? context.legacyPath / "Routes" / ("Route" + number + ".txt")
												   : routesDir / ("Route" + number + ".txt");
		context.addDiag(SceneSeverity::Error, "scene.import.ref", "Missing route file: " + missing.u8string(), missing.u8string(), "signalling.routes", true);
	}
}

// Reads GUI/caseStudyRouteCorridors.txt.
static void importRouteCorridors(ImportContext& context) {
	// Route corridor metadata is an active GUI input, unlike generated signal
	// and TDS caches, so retain it directly on the matching route.
	const fs::path corridorPath = context.guiDir.empty() ? fs::path() : findChild(context.guiDir, "caseStudyRouteCorridors.txt");
	const std::string corridorSource = corridorPath.empty() ? (context.legacyPath / "GUI/caseStudyRouteCorridors.txt").u8string() : corridorPath.u8string();
	if (!corridorPath.empty()) {
		std::string content;
		context.readLegacyFile(corridorPath, SceneSeverity::Warning, "signalling.corridors", corridorSource, content);
		std::stringstream input(content);
		std::string line;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("signalling.corridors", corridorSource);
			const auto tokens = splitTab(line);
			int routeIndex = 0;
			if (tokens.size() < 2 || !parseIntegerToken(tokens[0], routeIndex)) {
				context.report.skipped("signalling.corridors", corridorSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed route corridor row", corridorPath.u8string());
				continue;
			}
			const std::string id = "route" + std::to_string(routeIndex);
			bool found = false;
			for (SceneRoute& route : context.scene.routes) {
				if (route.id == id) {
					route.hasCorridor = true;
					route.corridor = tokens[1];
					found = true;
					break;
				}
			}
			if (!found) {
				context.addDiag(SceneSeverity::Warning, "scene.import.ref", "Route corridor refers to unknown route " + id,
					corridorPath.u8string(), "signalling.corridors", true);
			} else context.report.converted("signalling.corridors", corridorSource);
		}
	}
}

// Reads RoutesToWrite/RoutesToJoin.txt.
static void importJoinedRoutes(ImportContext& context) {
	// Materialise joined routes at the append position, following the runtime
	// row order and optional Reverse token.
	int nextJoinedRouteIndex = context.routeFiles.empty() ? 0 : context.routeFiles.back().first + 1;
	const fs::path routesToWrite = findChild(context.legacyPath, "RoutesToWrite");
	const fs::path joinsPath = routesToWrite.empty() ? fs::path() : findChild(routesToWrite, "RoutesToJoin.txt");
	const std::string joinsSource = joinsPath.empty() ? (context.legacyPath / "RoutesToWrite/RoutesToJoin.txt").u8string() : joinsPath.u8string();
	if (!joinsPath.empty()) {
		std::string content;
		context.readLegacyFile(joinsPath, SceneSeverity::Warning, "signalling.joined_routes", joinsSource, content);
		std::stringstream input(content);
		std::string line;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("signalling.joined_routes", joinsSource);
			const auto tokens = readTokens(line);
			std::vector<int> refs;
			bool reversed = false;
			for (const auto& token : tokens) {
				if (lowerCopy(token) == "reverse") {
					reversed = true;
					continue;
				}
				std::string number = token;
				if (number.size() >= 5 && lowerCopy(number.substr(0, 5)) == "route") number = number.substr(5);
				int ref = -1;
				if (!parseIntegerToken(number, ref)) refs.clear();
				else refs.push_back(ref);
				if (refs.empty() && !number.empty() && !parseIntegerToken(number, ref)) break;
			}
			bool valid = !refs.empty();
			std::vector<std::string> joinedBlocks;
			if (valid) {
				for (const int ref : refs) {
					const std::string id = "route" + std::to_string(ref);
					const auto found = std::find_if(context.scene.routes.begin(), context.scene.routes.end(), [&](const SceneRoute& route) { return route.id == id; });
					if (found == context.scene.routes.end()) {
						valid = false;
						context.addDiag(SceneSeverity::Warning, "scene.import.ref", "Joined route refers to unknown route " + id,
							joinsPath.u8string(), "signalling.joined_routes", true);
						break;
					}
					joinedBlocks.insert(joinedBlocks.end(), found->blocks.begin(), found->blocks.end());
				}
			}
			if (!valid) {
				context.report.skipped("signalling.joined_routes", joinsSource);
				if (tokens.empty()) context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed joined route row", joinsPath.u8string());
				continue;
			}
			while (context.loadedRouteIds.count("route" + std::to_string(nextJoinedRouteIndex)))
				++nextJoinedRouteIndex;
			const std::string joinedId = "route" + std::to_string(nextJoinedRouteIndex++);
			SceneRoute joined;
			joined.id = joinedId;
			joined.blocks = std::move(joinedBlocks);
			joined.reversed = reversed;
			context.scene.routes.push_back(std::move(joined));
			context.loadedRouteIds.insert(joinedId);
			context.report.converted("signalling.joined_routes", joinsSource);
		}
	}
}

// Reads GUI/singleTrackLimits.txt.
static void importSingleTrackRestrictions(ImportContext& context) {
	const fs::path singleTrackPath = context.guiDir.empty() ? fs::path() : findChild(context.guiDir, "singleTrackLimits.txt");
	const std::string singleTrackSource = singleTrackPath.empty() ? (context.legacyPath / "GUI/singleTrackLimits.txt").u8string() : singleTrackPath.u8string();
	if (!singleTrackPath.empty()) {
		std::string content;
		context.readLegacyFile(singleTrackPath, SceneSeverity::Warning, "signalling.single_track_restrictions", singleTrackSource,
			content);
		std::stringstream input(content);
		std::string line;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("signalling.single_track_restrictions", singleTrackSource);
			auto tokens = splitTab(line);
			if (tokens.size() < 4) tokens = readTokens(line);
			if (tokens.size() < 4) {
				context.report.skipped("signalling.single_track_restrictions", singleTrackSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed single-track restriction row", singleTrackPath.u8string());
				continue;
			}
			context.scene.singleTrackRestrictions.push_back(SceneSingleTrackRestriction{stripOuterAt(tokens[0]), stripOuterAt(tokens[1]), tokens[2], tokens[3]});
			context.report.converted("signalling.single_track_restrictions", singleTrackSource);
			for (int i = 0; i < 4; ++i) {
				const std::string ref = i < 2 ? stripOuterAt(tokens[i]) : tokens[i];
				if (!ref.empty() && !blockReferenceKnown(context.blockIds, ref)) {
					context.addDiag(SceneSeverity::Warning, "scene.import.ref", "Single-track restriction refers to unknown block " + ref,
						singleTrackPath.u8string(), "signalling.single_track_restrictions", true);
				}
			}
		}
	}
}

// Reads GUI/stationBoundarySections.txt.
static void importStationBoundaries(ImportContext& context) {
	const fs::path boundaryPath = context.guiDir.empty() ? fs::path() : findChild(context.guiDir, "stationBoundarySections.txt");
	const std::string boundarySource = boundaryPath.empty() ? (context.legacyPath / "GUI/stationBoundarySections.txt").u8string() : boundaryPath.u8string();
	if (!boundaryPath.empty()) {
		std::string content;
		context.readLegacyFile(boundaryPath, SceneSeverity::Warning, "signalling.station_boundaries", boundarySource, content);
		std::stringstream input(content);
		std::string line;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("signalling.station_boundaries", boundarySource);
			auto tokens = splitTab(line);
			if (tokens.size() < 3) tokens = readTokens(line);
			if (tokens.size() < 3) {
				context.report.skipped("signalling.station_boundaries", boundarySource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed station-boundary row", boundaryPath.u8string());
				continue;
			}
			int direction = 0;
			if (!parseIntegerToken(tokens[2], direction) || (direction != 0 && direction != 1)) {
				context.report.skipped("signalling.station_boundaries", boundarySource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Invalid station-boundary direction", boundaryPath.u8string(), "signalling.station_boundaries", true);
				continue;
			}
			SceneStationBoundary boundary;
			boundary.entranceBlock = stripOuterAt(tokens[0]);
			boundary.direction = direction != 0;
			if (!tokens[1].empty()) {
				boundary.hasExitBlock = true;
				boundary.exitBlock = stripOuterAt(tokens[1]);
				if (!blockReferenceKnown(context.blockIds, tokens[1])) {
					context.addDiag(SceneSeverity::Warning, "scene.import.ref", "Station boundary refers to unknown exit block " + tokens[1],
						boundaryPath.u8string(), "signalling.station_boundaries", true);
				}
			}
			if (!blockReferenceKnown(context.blockIds, tokens[0])) {
				context.addDiag(SceneSeverity::Warning, "scene.import.ref", "Station boundary refers to unknown entrance block " + tokens[0],
					boundaryPath.u8string(), "signalling.station_boundaries", true);
			}
			context.scene.stationBoundaries.push_back(std::move(boundary));
			context.report.converted("signalling.station_boundaries", boundarySource);
		}
	}
}

// Reads TrackLines/EGTRAINSignallingAreas.json, the area sidecar of an export. A sidecar that cannot be read or that
// names an unknown track stops the import, and then it returns false.
static bool importAreaSidecar(ImportContext& context) {
	// A canonical export sidecar is authoritative. Historical capacity/signalling rows
	// remain ambiguous and are reported only when that metadata is absent.
	if (!context.areaSidecar.empty()) {
		std::string content;
		std::error_code sidecarEc;
		if (!fs::is_regular_file(context.areaSidecar, sidecarEc) || !readFile(context.areaSidecar, content)) {
			context.addDiag(SceneSeverity::Error, "scene.import.areas", "Cannot read the signalling areas file", context.areaSidecar.u8string());
			return false;
		}
		const json sidecar = json::parse(content, nullptr, false);
		if (!sidecar.is_object() || !sidecar.contains("format_version")
			|| !sidecar["format_version"].is_number_integer() || sidecar["format_version"] != 1
			|| !sidecar.contains("signalling_areas")) {
			context.addDiag(SceneSeverity::Error, "scene.import.areas", "The signalling areas file is damaged or from an unsupported version", context.areaSidecar.u8string());
			return false;
		}
		// An area is read as signalling.json holds it. The errors of that read are reported with the checks of the staged scene.
		const SceneFieldReader reader("signalling.json", kSceneFileFieldCodes, context.areaDiagnostics);
		if (reader.arraySection(sidecar, "signalling_areas", "", false)) {
			for (std::size_t index = 0; index < sidecar["signalling_areas"].size(); ++index)
				context.scene.signallingAreas.push_back(decodeSignallingArea(reader, sidecar["signalling_areas"][index],
					"signalling_areas[" + std::to_string(index) + "]"));
		}
		for (SceneSignallingArea& area : context.scene.signallingAreas) {
			if (area.trackId.empty()) continue;
			const auto track = std::find_if(context.trackDirs.begin(), context.trackDirs.end(), [&](const auto& entry) {
				return "B" + entry.second.filename().u8string().substr(1) == area.trackId;
			});
			if (track == context.trackDirs.end()) {
				context.addDiag(SceneSeverity::Error, "scene.import.ref", "The signalling areas file refers to unknown track " + area.trackId, context.areaSidecar.u8string());
				return false;
			}
			area.trackId = "B" + std::to_string(track->first);
		}
		auto& row = context.report.row("signalling.areas", context.areaSidecar.u8string());
		row.sourceCount = static_cast<int>(context.scene.signallingAreas.size());
		row.convertedCount = row.sourceCount;
	}
	return true;
}

// Reports the rows of TrackLines/AreasCaseStudy.txt of a case without an area sidecar.
static void importLegacyAreas(ImportContext& context) {
	// Legacy area rows combined the signalling level with capacity reporting
	// and are not converted. The file is reported so that the user adds the
	// signalling areas in the editor.
	const fs::path areasPath = context.trackRoot.empty() ? fs::path() : findChild(context.trackRoot, "AreasCaseStudy.txt");
	if (context.areaSidecar.empty() && !areasPath.empty()) {
		const std::string areasSource = areasPath.u8string();
		std::string content;
		context.readLegacyFile(areasPath, SceneSeverity::Warning, "signalling.areas", areasSource, content);
		std::stringstream input(content);
		std::string line;
		int rowCount = 0;
		std::string shownRows;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("signalling.areas", areasSource);
			context.report.skipped("signalling.areas", areasSource);
			++rowCount;
			if (rowCount > 5) continue;
			auto tokens = splitTab(line);
			if (tokens.size() < 4) tokens = readTokens(line);
			double startKm = 0.0;
			double endKm = 0.0;
			int level = 0;
			const bool readable = tokens.size() >= 4 && parseDoubleToken(tokens[1], startKm)
				&& parseDoubleToken(tokens[2], endKm) && parseIntegerToken(tokens[3], level);
			if (!shownRows.empty()) shownRows += ", ";
			if (!readable) {
				shownRows += "row " + std::to_string(rowCount) + " is not readable";
				continue;
			}
			shownRows += tokens[0] + " " + tokens[1] + " " + tokens[2] + " " + tokens[3];
			if (tokens.size() >= 5 && !tokens[4].empty()) shownRows += " track line " + tokens[4];
		}
		if (rowCount > 0) {
			std::string message = "TrackLines/AreasCaseStudy.txt holds " + std::to_string(rowCount) + " signalling area "
				+ (rowCount == 1 ? "row" : "rows") + " and none was imported. Rows: " + shownRows;
			if (rowCount > 5) message += ", and " + std::to_string(rowCount - 5) + " more";
			context.addDiag(SceneSeverity::Warning, "scene.import.areas.skipped", message, areasPath.u8string());
			context.result.diagnostics.back().suggestedFix = "Add the signalling areas in Infrastructure > Signalling areas";
		}
	}
}

// Reads TrackLines/Areas.txt, the network areas of the legacy capacity code: name, start km, end km, signalling level and
// an optional track line, which the legacy code adds to the name after "_". An area whose name is the name of a station
// and whose start lies below its end becomes the area of that station; the first such row of a station wins. The other
// rows are reported.
static void importLegacyStationAreas(ImportContext& context) {
	const fs::path areasPath = context.trackRoot.empty() ? fs::path() : findChild(context.trackRoot, "Areas.txt");
	if (areasPath.empty())
		return;
	const std::string areasSource = areasPath.u8string();
	std::string content;
	if (!context.readLegacyFile(areasPath, SceneSeverity::Warning, "station.areas", areasSource, content))
		return;
	std::stringstream input(content);
	std::string line;
	int rowCount = 0;
	std::vector<std::string> notImported;
	while (std::getline(input, line)) {
		if (trim(line).empty()) continue;
		++rowCount;
		context.report.source("station.areas", areasSource);
		auto tokens = splitTab(line);
		if (tokens.size() < 3) tokens = readTokens(line);
		double startKm = 0.0;
		double endKm = 0.0;
		if (tokens.size() < 3 || !parseDoubleToken(tokens[1], startKm) || !parseDoubleToken(tokens[2], endKm)) {
			context.report.skipped("station.areas", areasSource);
			notImported.push_back("row " + std::to_string(rowCount) + " is not readable");
			continue;
		}
		const std::string name = tokens.size() >= 5 && !tokens[4].empty() ? tokens[0] + "_" + tokens[4] : tokens[0];
		const auto station = std::find_if(context.scene.stations.begin(), context.scene.stations.end(),
			[&name](const SceneStation& candidate) { return candidate.name == name; });
		if (!std::isfinite(startKm) || !std::isfinite(endKm) || startKm >= endKm
			|| station == context.scene.stations.end() || station->hasArea) {
			context.report.skipped("station.areas", areasSource);
			notImported.push_back(name);
			continue;
		}
		station->hasArea = true;
		station->areaStartKm = startKm;
		station->areaEndKm = endKm;
		context.report.converted("station.areas", areasSource);
	}
	if (notImported.empty())
		return;
	std::string message = "TrackLines/Areas.txt holds " + std::to_string(notImported.size()) + " of " + std::to_string(rowCount)
		+ " areas that name no station, a station that already has an area, or a range whose start is not below its end, and they were not imported: ";
	for (std::size_t index = 0; index < notImported.size() && index < 5; ++index)
		message += (index > 0 ? ", " : "") + notImported[index];
	if (notImported.size() > 5) message += ", and " + std::to_string(notImported.size() - 5) + " more";
	context.addDiag(SceneSeverity::Warning, "scene.import.station_areas.unmatched", message, areasSource);
	context.result.diagnostics.back().suggestedFix = "Set the area of a station in Infrastructure > Stations";
}

// Reads the timetable file of each train.
static void importTimetables(ImportContext& context) {
	// Timetables preserve arrival and departure presence independently. The
	// legacy -1 marker is omitted from its corresponding canonical field.
	for (const auto& relation : context.relations) {
		const fs::path timetablePath = resolvePath(context.legacyPath, relation.timetablePath);
		const std::string timetableSource = relation.timetablePath;
		std::string content;
		if (!readFile(timetablePath, content)) {
			context.report.skipped("timetable", timetableSource);
			context.addDiag(SceneSeverity::Error, "scene.import.ref", "Missing timetable file: " + relation.timetablePath, timetablePath.u8string());
			continue;
		}
		std::vector<SceneStop> stops;
		std::stringstream input(content);
		std::string line;
		int rowIndex = 0;
		while (std::getline(input, line)) {
			if (trim(line).empty()) continue;
			context.report.source("timetable", timetableSource);
			const auto tokens = readTokens(line);
			if (tokens.size() < 4) {
				context.report.skipped("timetable", timetableSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed timetable row " + std::to_string(rowIndex), timetablePath.u8string());
				++rowIndex;
				continue;
			}
			double dwell = 0.0, arrival = -1.0, departure = -1.0;
			if (!parseDoubleToken(tokens[tokens.size() - 3], dwell)
				|| !parseDoubleToken(tokens[tokens.size() - 2], arrival)
				|| !parseDoubleToken(tokens[tokens.size() - 1], departure)) {
				context.report.skipped("timetable", timetableSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Invalid timetable row " + std::to_string(rowIndex), timetablePath.u8string());
				++rowIndex;
				continue;
			}
			// The station name is the text before the last three tokens, spaces included, as importStations reads a
			// name. Legacy timetables can also write a name of Stations.txt as separate words (the legacy Milano_Brescia
			// case has "Morengo Bariano" for MorengoBariano), so the words joined without spaces are tried when the
			// text names no single station.
			const std::size_t nameStart = line.find(tokens[0]);
			std::size_t nameEnd = nameStart;
			std::string joinedName;
			for (std::size_t i = 0; i + 3 < tokens.size(); ++i) {
				nameEnd = line.find(tokens[i], nameEnd) + tokens[i].size();
				joinedName += tokens[i];
			}
			const std::string stationName = line.substr(nameStart, nameEnd - nameStart);
			const auto resolves = [&](const std::string& name, std::string& id) {
				bool ambiguous = false;
				id = stationIdFor(context.scene.stations, name, ambiguous);
				return !ambiguous && std::any_of(context.scene.stations.begin(), context.scene.stations.end(), [&](const SceneStation& station) { return station.id == id; });
			};
			std::string stationId;
			if (!resolves(stationName, stationId) && !resolves(joinedName, stationId)) {
				stationId = stationName;
				context.addDiag(SceneSeverity::Warning, "scene.import.ref", "Timetable refers to unresolved station " + stationName,
					timetablePath.u8string(), "timetable", true);
			}
			if (arrival != -1.0 && departure != -1.0 && departure < arrival) {
				departure = arrival;
				context.addDiag(SceneSeverity::Warning, "scene.import.adjusted",
					"Departure before arrival at " + stationName + ". The departure is set to the arrival",
					timetablePath.u8string());
			}
			SceneStop stop;
			stop.stationId = stationId;
			stop.dwellSeconds = dwell;
			if (arrival != -1.0) {
				stop.hasPlannedArrival = true;
				stop.plannedArrivalSeconds = arrival;
			}
			if (departure != -1.0) {
				stop.hasPlannedDeparture = true;
				stop.plannedDepartureSeconds = departure;
			}
			stops.push_back(std::move(stop));
			context.report.converted("timetable", timetableSource);
			++rowIndex;
		}
		SceneService service;
		service.id = relation.serviceId;
		service.operatingCode = relation.operatingCode;
		service.composition = relation.compositionId;
		service.route = "route" + std::to_string(relation.routeIndex);
		service.hasEntryTime = true;
		service.entryTimeSeconds = relation.entryTime;
		service.through = stops.empty();
		service.stops = std::move(stops);
		if (relation.hasRepeat) {
			service.hasRepeat = true;
			service.headwaySeconds = relation.headway;
		}
		context.scene.services.push_back(std::move(service));
		context.report.source("services", relation.serviceId);
		context.report.converted("services", relation.serviceId);
	}
}

// Reads the data file and the traction file of each train unit.
static void importTrainUnits(ImportContext& context) {
	// Parse each explicitly referenced parameter/tractive-effort pair exactly
	// once. Pair identity, not filename convention, owns the association.
	for (const auto& relation : context.unitRelations) {
		const fs::path dataPath = resolvePath(context.legacyPath, relation.dataPath);
		const fs::path tractionPath = resolvePath(context.legacyPath, relation.tractionPath);
		const std::string dataSource = relation.dataPath;
		const std::string tractionSource = relation.tractionPath;
		std::string dataContent;
		if (!readFile(dataPath, dataContent)) {
			context.report.skipped("rolling_stock.data", dataSource);
			context.addDiag(SceneSeverity::Error, "scene.import.ref", "Missing train data file: " + relation.dataPath, dataPath.u8string());
			continue;
		}
		const auto dataTokens = readTokens(dataContent);
		if (dataTokens.size() < 9) {
			context.report.skipped("rolling_stock.data", dataSource);
			context.addDiag(SceneSeverity::Error, "scene.import.parse", "Malformed train data file", dataPath.u8string());
			continue;
		}
		SceneTrainUnit unit;
		unit.id = relation.id;
		unit.hasPhysical = true;
		unit.sourceDataFile = relation.dataPath;
		unit.sourceTractionFile = relation.tractionPath;
		bool physicalValid = true;
		for (std::size_t i = 0; i < kSceneTrainPhysicalFields.size(); ++i) {
			double& value = unit.physical.*kSceneTrainPhysicalFields[i].member;
			if (!parseDoubleToken(dataTokens[i], value)) physicalValid = false;
		}
		if (!physicalValid) {
			context.report.skipped("rolling_stock.data", dataSource);
			context.addDiag(SceneSeverity::Error, "scene.import.parse", "Invalid numbers in train data file", dataPath.u8string());
			continue;
		}
		context.report.source("rolling_stock.data", dataSource);
		context.report.converted("rolling_stock.data", dataSource);

		std::string tractionContent;
		if (!readFile(tractionPath, tractionContent)) {
			context.report.skipped("rolling_stock.traction", tractionSource);
			context.addDiag(SceneSeverity::Error, "scene.import.ref", "Missing traction file: " + relation.tractionPath, tractionPath.u8string());
			continue;
		}
		std::vector<std::array<double, 5>> validTractionRows;
		std::size_t retainedStart = 0;
		double previousLowerSpeed = 0.0;
		bool havePreviousLowerSpeed = false;
		bool reportedRestart = false;
		std::stringstream tractionInput(tractionContent);
		std::string line;
		int rowIndex = 0;
		while (std::getline(tractionInput, line)) {
			if (trim(line).empty()) continue;
			context.report.source("rolling_stock.traction", tractionSource);
			const auto tokens = readTokens(line);
			if (tokens.size() < 5) {
				context.report.skipped("rolling_stock.traction", tractionSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed traction row " + std::to_string(rowIndex), tractionPath.u8string());
				++rowIndex;
				continue;
			}
			std::array<double, 5> row{};
			bool valid = true;
			for (std::size_t i = 0; i < row.size(); ++i) {
				if (!parseDoubleToken(tokens[i], row[i])) valid = false;
			}
			if (!valid) {
				context.report.skipped("rolling_stock.traction", tractionSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Invalid traction row " + std::to_string(rowIndex), tractionPath.u8string());
			} else {
				const double lowerSpeed = row[0];
				if (havePreviousLowerSpeed && lowerSpeed <= previousLowerSpeed) {
					retainedStart = validTractionRows.size();
					if (!reportedRestart) {
						context.addDiag(SceneSeverity::Warning, "scene.import.adjusted",
							"Traction speeds start again from a lower speed. Only the last increasing rows are kept",
							tractionPath.u8string());
						reportedRestart = true;
					}
				}
				validTractionRows.push_back(row);
				previousLowerSpeed = lowerSpeed;
				havePreviousLowerSpeed = true;
			}
			++rowIndex;
		}
		for (std::size_t index = 0; index < validTractionRows.size(); ++index) {
			if (index < retainedStart) {
				context.report.skipped("rolling_stock.traction", tractionSource);
				continue;
			}
			unit.tractionCurve.push_back(validTractionRows[index]);
			context.report.converted("rolling_stock.traction", tractionSource);
		}
		if (unit.tractionCurve.empty()) {
			context.addDiag(SceneSeverity::Error, "scene.import.parse", "Train traction file has no valid rows", tractionPath.u8string());
			continue;
		}
		context.scene.trainUnits.push_back(std::move(unit));
		context.scene.compositions.push_back(SceneComposition{relation.id, {relation.id}});
		context.report.source("rolling_stock.compositions", relation.id);
		context.report.converted("rolling_stock.compositions", relation.id);
	}
}

// Reads Incidents.txt into the baseline scenario.
static void importIncidents(ImportContext& context) {
	// Baseline incidents are the only flat legacy scenario input.
	const fs::path incidentsPath = findChild(context.legacyPath, "Incidents.txt");
	const std::string incidentsSource = incidentsPath.empty() ? (context.legacyPath / "Incidents.txt").u8string() : incidentsPath.u8string();
	if (!incidentsPath.empty()) {
		std::string content;
		context.readLegacyFile(incidentsPath, SceneSeverity::Warning, "scenarios.incidents", incidentsSource, content);
		std::stringstream input(content);
		std::string line;
		int lineNo = 0;
		while (std::getline(input, line)) {
			++lineNo;
			if (trim(line).empty()) continue;
			context.report.source("scenarios.incidents", incidentsSource);
			auto tokens = splitTab(line);
			if (tokens.size() < 4) tokens = readTokens(line);
			double start = 0.0, end = 0.0;
			if (tokens.size() < 4 || !parseDoubleToken(tokens[2], start) || !parseDoubleToken(tokens[3], end)) {
				context.report.skipped("scenarios.incidents", incidentsSource);
				context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Malformed incident row " + std::to_string(lineNo), incidentsPath.u8string());
				continue;
			}
			IncidentType type = IncidentType::SignalFailure;
			if (!incidentTypeFromName(tokens[0], type) || isTrackIncident(type)) {
				context.report.skipped("scenarios.incidents", incidentsSource);
				SceneDiagnostic diagnostic;
				diagnostic.code = "scene.incident.type";
				diagnostic.message = "Unknown incident type " + tokens[0] + " in incident row " + std::to_string(lineNo);
				diagnostic.file = incidentsPath.u8string();
				diagnostic.suggestedFix = "Use signal_failure or train_breakdown";
				context.result.diagnostics.push_back(std::move(diagnostic));
				continue;
			}
			std::vector<std::string> targets = {tokens[1]};
			if (type == IncidentType::TrainBreakdown) {
				targets.clear();
				for (const auto& relation : context.relations) {
					if (relation.operatingCode == tokens[1])
						targets.push_back(relation.serviceId);
				}
				if (targets.empty()) {
					targets.push_back(tokens[1]);
					context.addDiag(SceneSeverity::Warning, "scene.import.ref",
						"Train-breakdown incident refers to an unknown service code " + tokens[1],
						incidentsPath.u8string(), "scenarios.incidents", true);
				} else if (targets.size() > 1) {
					context.addDiag(SceneSeverity::Warning, "scene.import.expanded",
						"Train breakdown code " + tokens[1] + " matches "
							+ std::to_string(targets.size())
							+ " services. The breakdown is added to each of them",
						incidentsPath.u8string());
				}
			}
			for (std::size_t targetIndex = 0; targetIndex < targets.size(); ++targetIndex) {
				std::string id = "incident." + std::to_string(lineNo);
				if (targets.size() > 1)
					id += "." + std::to_string(targetIndex + 1);
				SceneIncident incident;
				incident.id = id;
				incident.type = type;
				incident.target = targets[targetIndex];
				incident.startSeconds = start;
				incident.endSeconds = end;
				context.baseline.incidents.push_back(std::move(incident));
			}
			context.report.converted("scenarios.incidents", incidentsSource);
		}
	}
}

// Reads the rollout files of TimeTable/Scenarios_Entrance_Delays, one scenario each.
static void importRollouts(ImportContext& context) {
	// Rollout files contain positional delay vectors; map them in manifest order
	// and retain the same value at the two stations used by the runtime scenario loader.
	const fs::path timetableRoot = findChild(context.legacyPath, "TimeTable");
	const fs::path rolloutDir = timetableRoot.empty() ? fs::path() : findChild(timetableRoot, "Scenarios_Entrance_Delays");
	std::vector<std::pair<int, fs::path>> rolloutFiles;
	std::error_code rolloutEc;
	if (!rolloutDir.empty() && fs::is_directory(rolloutDir, rolloutEc)) {
		const std::regex rolloutPattern("^Rollout_([0-9]+)\\.txt$", std::regex::icase);
		for (const auto& entry : fs::directory_iterator(rolloutDir, rolloutEc)) {
			if (!entry.is_regular_file(rolloutEc)) continue;
			std::smatch match;
			const std::string filename = entry.path().filename().u8string();
			if (!std::regex_match(filename, match, rolloutPattern)) continue;
			int index = 0;
			if (parseIntegerToken(match[1].str(), index)) rolloutFiles.push_back({index, entry.path()});
		}
	}
	std::sort(rolloutFiles.begin(), rolloutFiles.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
	for (const auto& rollout : rolloutFiles) {
		const std::string source = rollout.second.u8string();
		std::string content;
		// A rollout that cannot be read is left out, so that no scenario runs without its delays.
		if (!context.readLegacyFile(rollout.second, SceneSeverity::Warning, "scenarios.rollouts", source, content))
			continue;
		const auto values = readTokens(content);
		const std::string scenarioId = "rollout_" + std::to_string(rollout.first);
		SceneScenario scenario;
		scenario.id = scenarioId;
		scenario.name = "Rollout " + std::to_string(rollout.first);
		scenario.incidents = context.baseline.incidents;
		for (SceneIncident& incident : scenario.incidents)
			incident.id = scenarioId + "." + incident.id;
		std::size_t valueIndex = 0;
		if (!context.settings.hasDuration) {
			const int valuesCount = static_cast<int>(values.size());
			auto& row = context.report.row("scenarios.rollouts", source);
			row.sourceCount += valuesCount;
			row.skippedCount += valuesCount;
			row.unresolvedReferences++;
			context.addDiag(SceneSeverity::Warning, "scene.import.scenario", "Rollout delays were not imported, because the case has no duration", source);
			context.scene.scenarios.push_back(std::move(scenario));
			continue;
		}
		for (const auto& relation : context.relations) {
			// Counted from the relation, because a relation whose timetable is missing has no service.
			SceneService repeat;
			repeat.hasRepeat = relation.hasRepeat;
			repeat.headwaySeconds = relation.headway;
			const int occurrences = sceneServiceOccurrenceCount(repeat, context.settings.durationSeconds);
			for (int occurrence = 1; occurrence <= occurrences; ++occurrence) {
				context.report.source("scenarios.rollouts", source);
				if (valueIndex >= values.size()) {
					context.report.skipped("scenarios.rollouts", source);
					context.addDiag(SceneSeverity::Warning, "scene.import.scenario", "Rollout file has fewer delays than there are occurrences", source, "scenarios.rollouts", true);
					++valueIndex;
					continue;
				}
				double delay = 0.0;
				if (!parseDoubleToken(values[valueIndex], delay)) {
					context.report.skipped("scenarios.rollouts", source);
					context.addDiag(SceneSeverity::Warning, "scene.import.parse", "Rollout delay is not a number", source, "scenarios.rollouts", true);
					++valueIndex;
					continue;
				}
				++valueIndex;
				const auto serviceIt = std::find_if(context.scene.services.begin(), context.scene.services.end(), [&](const SceneService& service) { return service.id == relation.serviceId; });
				bool emitted = false;
				if (serviceIt != context.scene.services.end()) {
					for (const SceneStop& stop : serviceIt->stops) {
						const std::string& station = stop.stationId;
						if (station != "Guingamp" && station != "Paimpol") continue;
						scenario.entranceDelays.push_back(SceneEntranceDelay{relation.serviceId, occurrence, station, delay});
						emitted = true;
					}
				}
				if (emitted) context.report.converted("scenarios.rollouts", source);
				else context.report.skipped("scenarios.rollouts", source);
			}
		}
		if (valueIndex < values.size()) {
			context.report.skipped("scenarios.rollouts", source);
			context.addDiag(SceneSeverity::Warning, "scene.import.scenario", "Rollout file has more delays than there are occurrences", source, "scenarios.rollouts", true);
		}
		context.scene.scenarios.push_back(std::move(scenario));
	}
}

// Reads the passenger files of the Passengers folder.
static void importPassengers(ImportContext& context) {
	// The passenger importer is intentionally gated by the same two exact files
	// used by DispatchController. It keeps deterministic windows, never random
	// draws or generated runtime results.
	std::vector<LegacyPassengerStationReference> passengerStations;
	for (const SceneStation& station : context.scene.stations)
		passengerStations.push_back({station.id, station.name});
	const LegacyPassengerParseResult passengerImport = parseLegacyPassengers(context.legacyPath,
		passengerStations, context.scene.services);
	context.report.append(passengerImport.report);
	context.result.diagnostics.insert(context.result.diagnostics.end(), passengerImport.diagnostics.begin(),
		passengerImport.diagnostics.end());
	context.scene.passengers = passengerImport.passengers;
}

SceneImportResult importLegacyScene(const std::string& legacyDir,
	const std::string& sceneDir, const std::string& sceneName) {
	ImportContext context;
	context.sceneName = sceneName;
	context.legacyPath = pathFromUtf8(legacyDir);
	context.knownCase = knownCaseFor(context.sceneName, context.legacyPath);
	fs::path scenePath = pathFromUtf8(sceneDir);
	const fs::path comparableLegacyPath = comparablePath(context.legacyPath);
	const fs::path comparableScenePath = comparablePath(scenePath);
	if (containsPath(comparableLegacyPath, comparableScenePath)
		|| containsPath(comparableScenePath, comparableLegacyPath)) {
		context.addDiag(SceneSeverity::Error, "scene.import.path",
			"The case destination and the legacy case folder must not be inside one another", scenePath.u8string());
		return std::move(context.result);
	}
	std::error_code legacyError;
	const fs::file_type legacyType = fs::status(context.legacyPath, legacyError).type();
	if (legacyType != fs::file_type::directory) {
		const bool unreadable = legacyError && legacyType != fs::file_type::not_found;
		context.addDiag(SceneSeverity::Error, "scene.import.missing",
			unreadable ? "Cannot read the legacy case folder: " + legacyError.message() : std::string("Legacy case folder is missing or is not a folder"),
			context.legacyPath.u8string());
		return std::move(context.result);
	}

	// Keep the source root visible in the report because source provenance is
	// represented by import_report rather than a SceneModel field.
	context.report.row("legacy_root", legacyDir).sourceCount = 1;
	context.report.converted("legacy_root", legacyDir);

	importSettings(context);
	if (!findTrackFolders(context))
		return std::move(context.result);
	importTracks(context);
	importConnections(context);
	importStations(context);
	context.guiDir = findChild(context.legacyPath, "GUI");
	importTrackViews(context);
	importStationViews(context);
	importTrains(context);
	importRoutes(context);
	importRouteCorridors(context);
	importJoinedRoutes(context);
	importSingleTrackRestrictions(context);
	importStationBoundaries(context);
	if (!importAreaSidecar(context))
		return std::move(context.result);
	importLegacyAreas(context);
	importLegacyStationAreas(context);
	importTimetables(context);
	importTrainUnits(context);
	importIncidents(context);
	importRollouts(context);

	context.scene.defaultScenarioId = context.baseline.id;
	context.scene.scenarios.insert(context.scene.scenarios.begin(), std::move(context.baseline));
	context.report.row("scenarios", "scenarios.json").sourceCount = static_cast<int>(context.scene.scenarios.size());
	context.report.row("scenarios", "scenarios.json").convertedCount = static_cast<int>(context.scene.scenarios.size());
	importPassengers(context);

	context.scene.schemaVersion = kOldestCurrentSceneSchemaVersion;
	context.scene.name = context.sceneName;
	context.scene.baseTime = context.baseTime;
	context.scene.settings = context.settings;
	context.scene.importReport = context.report.rows;

	// No destination is touched while parsing or validation can still fail.
	if (hasErrors(context.result.diagnostics)) return std::move(context.result);
	if (!context.areaSidecar.empty()) {
		// Existing historical imports retain their current policy outside area metadata.
		const auto appendAreaDiagnostics = [&](const std::vector<SceneDiagnostic>& diagnostics) {
			for (auto diagnostic : diagnostics) {
				if (diagnostic.file != "signalling.json" || diagnostic.path.rfind("signalling_areas", 0) != 0) continue;
				diagnostic.file = context.areaSidecar.u8string();
				context.result.diagnostics.push_back(std::move(diagnostic));
			}
		};
		appendAreaDiagnostics(context.areaDiagnostics);
		appendAreaDiagnostics(validateRunnableScene(context.scene));
		if (hasErrors(context.result.diagnostics)) return std::move(context.result);
	}

	// The writer loads the staged files back and publishes them only when they load. The caller loads the published
	// scene and reports its warnings, so of that load only the errors and the rows of the area sidecar are kept here.
	SceneSaveResult saved = replaceSceneDirectory(context.scene, sceneDir);
	for (SceneDiagnostic& diagnostic : saved.diagnostics) {
		const bool areaRow = diagnostic.file == "signalling.json" && diagnostic.path.rfind("signalling_areas", 0) == 0;
		if (areaRow && !context.areaSidecar.empty())
			diagnostic.file = context.areaSidecar.u8string();
		else if (diagnostic.severity != SceneSeverity::Error && diagnostic.code.rfind("scene.save.", 0) != 0)
			continue;
		context.result.diagnostics.push_back(std::move(diagnostic));
	}
	context.result.wroteScene = saved.success();
	return std::move(context.result);
}

ScenePassengerImportResult importLegacyPassengers(const std::string& legacyRootOrPassengerDir,
	const SceneModel& scene) {
	ScenePassengerImportResult result;
	std::vector<LegacyPassengerStationReference> stations;
	for (const auto& station : scene.stations)
		stations.push_back({station.id, station.name});
	const LegacyPassengerParseResult parsed = parseLegacyPassengers(pathFromUtf8(legacyRootOrPassengerDir),
		stations, scene.services);
	result.passengers = parsed.passengers;
	result.rows = parsed.rows;
	result.report = parsed.report.rows;
	result.diagnostics = parsed.diagnostics;
	if (!parsed.sources.hasPair) {
		SceneDiagnostic diagnostic;
		diagnostic.severity = SceneSeverity::Error;
		diagnostic.code = "scene.import.passengers.missing";
		diagnostic.message = "Passenger import needs both DAS_FrenchCaseStudy.csv and RouteChoiceFC_EQ1.csv";
		diagnostic.file = parsed.sources.directory.u8string();
		diagnostic.itemType = "passengers";
		diagnostic.path = "DAS_FrenchCaseStudy.csv,RouteChoiceFC_EQ1.csv";
		diagnostic.suggestedFix = "Put both files in the Passengers folder of the legacy case";
		result.diagnostics.push_back(std::move(diagnostic));
	}
	return result;
}
