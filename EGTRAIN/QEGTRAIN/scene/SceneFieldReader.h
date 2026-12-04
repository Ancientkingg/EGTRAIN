#pragma once

#include "scene/SceneDiagnostic.h"
#include "scene/SceneModel.h"

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The codes and message wording of the errors that a SceneFieldReader reports. In the section messages % stands for the
// key. The scene files and the standalone scenario file each have their own set.
struct SceneFieldCodes {
	const char* itemInvalid;		  // code: an item is not an object
	const char* itemMessage;		  // message for an item that a field is read from
	const char* sectionObjectMessage; // message for an item that a section is read from
	const char* fieldMissing;		  // code: a required key is absent
	const char* fieldInvalid;		  // code: a key has the wrong type or a value that is not allowed
	const char* sectionInvalid;		  // code: a section is absent or is not an array
	const char* sectionMissingMessage;
	const char* sectionMistypedMessage;
};

inline constexpr SceneFieldCodes kSceneFileFieldCodes{
	"scene.item.invalid",
	"Array item must be an object",
	"Expected an object",
	"scene.field.missing",
	"scene.field.missing",
	"scene.section.missing",
	"Missing % section",
	"Mistyped % section",
};

inline constexpr SceneFieldCodes kScenarioFileFieldCodes{
	"scene.scenario.item.invalid",
	"Scenario field must be an object",
	"Scenario field must be an object",
	"scene.scenario.field.missing",
	"scene.scenario.field.type",
	"scene.scenario.section.type",
	"% must be an array",
	"% must be an array",
};

// Reads typed fields from the JSON of one scene file and appends an error to the sink for every field that is absent or
// invalid. Each reader returns whether it stored a value; an optional field that is absent is not an error. The file name
// and the sink must outlive the reader.
class SceneFieldReader {
public:
	/// Whether stringField takes an empty string as the value of a required key. An optional key may always be empty.
	enum class Empty {
		Invalid, ///< An empty string is invalid, as for an id.
		Allowed, ///< An empty string is a value, as for a display name or a reference that is not chosen yet.
	};

	SceneFieldReader(std::string_view file, const SceneFieldCodes& codes, std::vector<SceneDiagnostic>& sink)
		: file_(file), codes_(codes), sink_(sink) {}

	// Reports item and returns false when it is not an object. arraySection and the field readers (except boolField) do
	// this themselves for the object that they read from, once per call; call it to report an item once, with its own
	// message, before its fields are read.
	bool objectItem(const nlohmann::json& item, const std::string& path, const char* message) const;
	bool arraySection(const nlohmann::json& object, const char* key, const std::string& path, bool required) const;
	bool stringField(const nlohmann::json& object, const char* key, const std::string& path, std::string& output,
		bool required = true, Empty empty = Empty::Invalid) const;
	bool numberField(const nlohmann::json& object, const char* key, const std::string& path, double& output,
		bool required = true) const;
	// A value that does not fit an int is invalid.
	bool integerField(const nlohmann::json& object, const char* key, const std::string& path, int& output,
		bool required = true) const;
	// Always optional. Reports nothing for an absent key or for an item that is not an object.
	bool boolField(const nlohmann::json& object, const char* key, const std::string& path, bool& output) const;
	// Reports a problem with its own code, for a check that is not about the type of one field. It is an error unless
	// severity says otherwise.
	void report(const char* code, const std::string& message, const std::string& path,
		SceneSeverity severity = SceneSeverity::Error, const std::string& suggestedFix = {}) const;
	/// Reports a field with an invalid type or disallowed value using the reader's invalid-field code.
	void reportInvalidField(const std::string& message, const std::string& path) const;

private:
	std::string_view file_;
	const SceneFieldCodes& codes_;
	std::vector<SceneDiagnostic>& sink_;
};

// Reads an incident or an entrance delay of a scenario. The reader reports each field that is absent or invalid, in the
// order of the file schema, and the result keeps the defaults of the fields that it could not read. An incident type that
// is not known is reported as scene.incident.type and gives no incident.
std::optional<SceneIncident> decodeIncident(const SceneFieldReader& reader, const nlohmann::json& value, const std::string& path);
SceneEntranceDelay decodeEntranceDelay(const SceneFieldReader& reader, const nlohmann::json& value, const std::string& path);
// Reads a dispatching measure of a scenario, reporting fields as decodeIncident does. A measure type that this version does
// not know is reported as scene.measure.type and gives no measure.
std::optional<SceneMeasure> decodeMeasure(const SceneFieldReader& reader, const nlohmann::json& value, const std::string& path);

// Reads the scenario file: one scenario object. A name that the file does not allow is an error. The reader must belong to
// that file and use kScenarioFileFieldCodes.
SceneScenario decodeScenarioFile(const SceneFieldReader& reader, const nlohmann::json& root);

// Reads a signalling area. The reader reports each field that is absent or invalid, in the order of the file schema.
SceneSignallingArea decodeSignallingArea(const SceneFieldReader& reader, const nlohmann::json& value, const std::string& path);

// Whether an input file must not carry this key because it names a simulation result.
bool isSimulationResultField(const std::string& name);

/// Reads the optional simulation_settings object of root into settings, every key that it may hold. scene.json and the
/// EGTRAINInitialParameters.json of a legacy export both use it. The validator checks the values.
void decodeSimulationSettings(const SceneFieldReader& reader, const nlohmann::json& root, SceneSimulationSettings& settings);

// The decoders of the scene files, one for each file. SceneWriter.cpp has an encoder for each file that it writes.
// loadScene calls them in the order of this list. Each reads the root object of its file into scene, and its reader must
// belong to that file and use kSceneFileFieldCodes. The reader reports each field that is absent or invalid, in the
// order of the file.

/// Reads scene.json: the schema version, the name, the description, the base time, the units, the simulation settings and
/// the import report.
void decodeSceneMetadata(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
/// Reads infrastructure.json: the tracks, nodes, arcs, blocks and connections.
void decodeInfrastructure(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
/// Reads stations.json: the stations and their platforms.
void decodeStations(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
/// Reads views.json. A display row that is invalid, or that names a track or a station that scene does not have, is
/// skipped with a warning, so the tracks and the stations must be read first.
void decodeViews(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
/// Reads signalling.json: the signals, signalling areas, routes, block dependencies, single-track restrictions and station
/// boundaries.
void decodeSignalling(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
/// Reads rolling_stock.json: the train units and the compositions.
void decodeRollingStock(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
/// Reads services.json: the services and the optional rolling stock connections. A simulation result in a stop is an error.
void decodeServices(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
/// Reads scenarios.json: the default scenario id and the scenarios.
void decodeScenarios(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
/// Reads incidents.json, the historical incidents file of a case without scenarios.json, into the default scenario of
/// scene.
void decodeHistoricalIncidents(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
/// Reads passengers.json: the passengers and the optional demand slices. A journey needs both planned windows, a leg
/// without an occurrence has occurrence 1, and a simulation result in the input is an error.
void decodePassengers(const SceneFieldReader& reader, const nlohmann::json& root, SceneModel& scene);
