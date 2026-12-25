#include "scene/SceneValidator.h"
#include "scene/RollingStockConnections.h"
#include "scene/RuntimeLimits.h"
#include "scene/SceneFields.h"
#include "scene/SectionInventory.h"
#include "scene/SectionReference.h"
#include "scene/SignallingLevel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

struct DiagnosticBuilder {
	std::vector<SceneDiagnostic>& diagnostics;

	void add(SceneSeverity severity, const std::string& code, const std::string& message,
		const std::string& file, const std::string& itemType = "",
		const std::string& itemId = "", const std::string& path = "",
		const std::string& relatedId = "", const std::string& suggestedFix = "") {
		SceneDiagnostic diagnostic;
		diagnostic.severity = severity;
		diagnostic.code = code;
		diagnostic.message = message;
		diagnostic.file = file;
		diagnostic.itemType = itemType;
		diagnostic.itemId = itemId;
		diagnostic.path = path;
		diagnostic.relatedId = relatedId;
		diagnostic.suggestedFix = suggestedFix;
		diagnostics.push_back(diagnostic);
	}

	void error(const std::string& code, const std::string& message, const std::string& file,
		const std::string& itemType = "", const std::string& itemId = "",
		const std::string& path = "", const std::string& relatedId = "",
		const std::string& suggestedFix = "") {
		add(SceneSeverity::Error, code, message, file, itemType, itemId, path, relatedId, suggestedFix);
	}

	void warning(const std::string& code, const std::string& message, const std::string& file,
		const std::string& itemType = "", const std::string& itemId = "",
		const std::string& path = "", const std::string& relatedId = "",
		const std::string& suggestedFix = "") {
		add(SceneSeverity::Warning, code, message, file, itemType, itemId, path, relatedId, suggestedFix);
	}

	// The error for a reference of `entry`, such as "Service s1", that names nothing in the case. An empty reference has
	// not been chosen yet, as for the composition of a new service, so the message says that the entry has no `what` and
	// the fix says to choose it; the legacy export refuses a case by that fix and the empty related id
	// (isUnchosenReference in SceneExporter.cpp). Any other reference gets `message` and `suggestedFix`, with the
	// reference as the related id.
	void unresolved(const std::string& reference, const std::string& entry, const std::string& what,
		const std::string& message, const std::string& file, const std::string& itemType, const std::string& itemId,
		const std::string& path, const std::string& suggestedFix = "") {
		if (reference.empty())
			error("scene.ref.unresolved", entry + " has no " + what, file, itemType, itemId, path, "", "Choose the " + what);
		else
			error("scene.ref.unresolved", message, file, itemType, itemId, path, reference, suggestedFix);
	}
};

// The block ids of the parts of a route token. A part that names no block gives an empty id, which no block has.
std::vector<std::string> routeComponents(const std::string& token) {
	std::vector<std::string> components;
	for (const std::string& part : sectionReferenceParts(token)) {
		if (part.empty())
			continue;
		const std::optional<SectionReferencePart> parsed = parseSectionReferencePart(part);
		components.push_back(parsed ? parsed->blockId : std::string());
	}
	return components;
}

using RuntimeLimits::kNativeCoordinateTolerance;
using RuntimeLimits::kNativeMaxDependencies;
using RuntimeLimits::kNativeMaxNodeConnections;
using RuntimeLimits::kNativeMaxRouteBlocks;
using RuntimeLimits::kNativeMaxSectionArcs;

bool hasId(const std::unordered_set<std::string>& ids, const std::string& id) {
	return !id.empty() && ids.find(id) != ids.end();
}

template <typename T>
bool idsAreUnique(const std::vector<T>& items) {
	std::unordered_set<std::string> ids;
	for (const auto& item : items) {
		if (item.id.empty() || !ids.insert(item.id).second)
			return false;
	}
	return true;
}

// The text with its first letter in upper case.
std::string capitalized(std::string text) {
	if (!text.empty() && text[0] >= 'a' && text[0] <= 'z')
		text[0] = static_cast<char>(text[0] - 'a' + 'A');
	return text;
}

// The result files are tab separated, one row to a line, and write the IDs of stations, platforms, trains and passengers
// as they are, so an ID with a tab or a line break would break the columns or rows of a file.
void rejectFieldSeparators(DiagnosticBuilder& diagnostics, const std::string& id, const std::string& file, const std::string& type,
	const std::string& path) {
	if (id.find_first_of("\t\r\n") == std::string::npos)
		return;
	diagnostics.error("scene.id.separator", capitalized(type) + " ID must not hold a tab or a line break", file, type, id, path, "",
		"Remove the tab or line break from the ID");
}

// Reports a kind of safety margin that kSafetyMarginKindNames does not have.
void checkSafetyMarginKind(DiagnosticBuilder& diagnostics, const std::string& kind, const std::string& file, const std::string& type,
	const std::string& id, const std::string& path) {
	if (safetyMarginKindName(kind))
		return;
	std::string kinds; // "fixed", "time_gap" or "relative_braking"
	for (const SafetyMarginKindName& name : kSafetyMarginKindNames) {
		if (!kinds.empty())
			kinds += &name == &kSafetyMarginKindNames.back() ? " or " : ", ";
		kinds += "\"" + std::string(name.key) + "\"";
	}
	diagnostics.error("scene.safety_margin.kind.invalid", "The safety margin kind must be " + kinds, file, type, id, path, "", "Use " + kinds);
}

// `type` is the item type of the diagnostics; `noun` names the item in the messages when it differs from the type.
// `inResults` is false for an item whose ID no result file holds, which may then hold a tab.
template <typename T>
void collectIds(const std::vector<T>& items, const std::string& file, const std::string& type,
	const std::string& category, DiagnosticBuilder& diagnostics,
	std::unordered_set<std::string>& ids, const std::string& noun = "", bool inResults = true) {
	const std::string name = noun.empty() ? type : noun;
	for (std::size_t index = 0; index < items.size(); ++index) {
		const std::string& id = items[index].id;
		const std::string path = category + "[" + std::to_string(index) + "].id";
		if (id.empty()) {
			diagnostics.error("scene.id.empty", capitalized(name) + " ID must not be empty", file, type, id, path,
				"");
			continue;
		}
		if (inResults)
			rejectFieldSeparators(diagnostics, id, file, type, path);
		if (!ids.insert(id).second) {
			diagnostics.error("scene.id.duplicate", "Duplicate " + name + " ID", file, type, id,
				path, id, "Give each " + name + " a unique ID");
		}
	}
}

constexpr std::size_t kNamedItems = 5;

// The first few values, followed by the number left out.
std::string namedItems(const std::vector<std::string>& values) {
	std::string text;
	for (std::size_t index = 0; index < std::min(values.size(), kNamedItems); ++index)
		text += (index == 0 ? "" : ", ") + values[index];
	if (values.size() > kNamedItems)
		text += " and " + std::to_string(values.size() - kNamedItems) + " more";
	return text;
}

std::string coordinateText(double coordinate) {
	return formatSceneSectionCoordinate(coordinate);
}

// A section reference in a message: the reference, then its label in parentheses when it names a section. The
// parentheses keep the comma of a switch section label apart from the commas of a list.
std::string sectionText(const SceneSectionLabels& labels, const std::string& reference) {
	const std::string label = labels.label(reference);
	return label == reference ? reference : reference + " (" + label + ")";
}

// The name of a signalling area in a message; an area without an ID is named by its place in the file.
std::string areaName(const SceneModel& scene, std::size_t index) {
	const std::string& id = scene.signallingAreas[index].id;
	return id.empty() ? "signalling_areas[" + std::to_string(index) + "]" : id;
}

// Whether the analysis of the signalling areas takes the area into account.
bool isUsableSignallingArea(const SceneSignallingArea& area) {
	return std::isfinite(area.startKm) && std::isfinite(area.endKm) && area.startKm < area.endKm
		&& isValidSignallingLevel(area.level);
}

// The extent of the blocks of one track, or of the whole network when the track ID is empty.
std::string blockExtentText(const SceneSectionInventory& inventory, const std::string& trackId) {
	const SceneBlockExtent extent = sceneBlockExtent(inventory, trackId);
	const std::string subject = trackId.empty() ? "the network" : "track " + trackId;
	if (!extent.found)
		return subject + " has no blocks";
	return "blocks of " + subject + " cover " + coordinateText(extent.startKm) + " to " + coordinateText(extent.endKm) + " km";
}

// The signalling areas on the two sides of a stretch of one track: the usable area of that track that ends
// last at or before the end of the stretch, and the one that starts first at or after its start. Empty when
// there is none.
std::string neighbouringAreasText(const SceneModel& scene, const std::string& trackId, double startKm, double endKm) {
	constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
	std::size_t before = kNone;
	std::size_t after = kNone;
	for (std::size_t index = 0; index < scene.signallingAreas.size(); ++index) {
		const SceneSignallingArea& area = scene.signallingAreas[index];
		if (!isUsableSignallingArea(area) || (!area.trackId.empty() && area.trackId != trackId))
			continue;
		if (area.endKm <= endKm + kNativeCoordinateTolerance
			&& (before == kNone || area.endKm > scene.signallingAreas[before].endKm))
			before = index;
		if (area.startKm >= startKm - kNativeCoordinateTolerance
			&& (after == kNone || area.startKm < scene.signallingAreas[after].startKm))
			after = index;
	}
	if (before == kNone && after == kNone)
		return "";
	if (before == after)
		return "area " + areaName(scene, before) + " lies inside it";
	if (before == kNone)
		return "before area " + areaName(scene, after);
	if (after == kNone)
		return "after area " + areaName(scene, before);
	return "between area " + areaName(scene, before) + " and area " + areaName(scene, after);
}

// The stretches of each track that the uncovered sections make up, with the areas next to each stretch.
std::vector<std::string> uncoveredStretches(const SceneModel& scene,
	const std::vector<const SceneSectionDescriptor*>& uncovered, const std::vector<std::string>& trackIds) {
	std::vector<std::string> stretches;
	for (const std::string& trackId : trackIds) {
		std::vector<const SceneSectionDescriptor*> onTrack;
		for (const SceneSectionDescriptor* section : uncovered) {
			if (section->firstTrackId == trackId || section->secondTrackId == trackId)
				onTrack.push_back(section);
		}
		std::sort(onTrack.begin(), onTrack.end(), [](const SceneSectionDescriptor* left, const SceneSectionDescriptor* right) {
			return left->startKm < right->startKm;
		});
		for (std::size_t index = 0; index < onTrack.size();) {
			const double start = onTrack[index]->startKm;
			double end = onTrack[index]->endKm;
			for (++index; index < onTrack.size() && onTrack[index]->startKm <= end + kNativeCoordinateTolerance; ++index)
				end = std::max(end, onTrack[index]->endKm);
			const std::string neighbours = neighbouringAreasText(scene, trackId, start, end);
			stretches.push_back(trackId + " " + coordinateText(start) + " to " + coordinateText(end) + " km"
				+ (neighbours.empty() ? "" : " (" + neighbours + ")"));
		}
	}
	return stretches;
}

// Runtime sections on a route that no signalling area covers keep the unset
// signalling level, so trains there run without signalling.
void reportUncoveredRouteSections(const SceneModel& scene, const SceneSectionInventory& inventory,
	const SceneSectionLabels& labels, const SceneSignallingAnalysis& signalling, DiagnosticBuilder& diagnostics) {
	std::unordered_set<std::string> seenSectionIds;
	std::vector<const SceneSectionDescriptor*> uncovered;
	std::size_t routeSectionCount = 0;
	for (const SceneRoute& route : scene.routes) {
		for (const std::string& token : route.blocks) {
			const SceneSectionDescriptor* section = inventory.resolve(token);
			if (section == nullptr || !seenSectionIds.insert(section->id).second)
				continue;
			++routeSectionCount;
			const SceneSectionSignalling* sectionSignalling = signalling.section(section->id);
			if (sectionSignalling == nullptr || sectionSignalling->level == kSignallingLevelUnset)
				uncovered.push_back(section);
		}
	}
	if (uncovered.empty())
		return;

	std::vector<std::string> trackIds;
	double minimumStart = uncovered.front()->startKm;
	double maximumEnd = uncovered.front()->endKm;
	for (const SceneSectionDescriptor* section : uncovered) {
		minimumStart = std::min(minimumStart, section->startKm);
		maximumEnd = std::max(maximumEnd, section->endKm);
		for (const std::string* trackId : {&section->firstTrackId, &section->secondTrackId}) {
			if (!trackId->empty() && std::find(trackIds.begin(), trackIds.end(), *trackId) == trackIds.end())
				trackIds.push_back(*trackId);
		}
	}
	std::vector<std::string> sectionIds;
	for (const SceneSectionDescriptor* section : uncovered)
		sectionIds.push_back(sectionText(labels, section->id));
	std::string message = scene.signallingAreas.empty() ? "No signalling area is defined. " : "";
	message += std::to_string(uncovered.size()) + " of " + std::to_string(routeSectionCount)
		+ (uncovered.size() == 1 ? " route sections has no signalling system and runs without signalling: "
								 : " route sections have no signalling system and run without signalling: ")
		+ namedItems(sectionIds);
	if (!trackIds.empty())
		message += (trackIds.size() == 1 ? " (track " : " (tracks ") + namedItems(trackIds) + ")";
	std::string fix = "In Infrastructure > Signalling areas add a network-wide area covering "
		+ coordinateText(minimumStart) + " to " + coordinateText(maximumEnd)
		+ " km, or a track-scoped area for each track listed";
	// Without any area every stretch is uncovered and the range above says it all.
	if (!scene.signallingAreas.empty()) {
		const std::vector<std::string> stretches = uncoveredStretches(scene, uncovered, trackIds);
		if (!stretches.empty())
			fix += ". Without a signalling system: " + namedItems(stretches);
	}
	diagnostics.warning("scene.signalling.level.missing", message, "signalling.json", "scene", scene.name,
		"signalling_areas", uncovered.front()->id, fix);
}

// One error per pair of areas that give sections of one scope different levels.
void reportSignallingAreaConflicts(const SceneModel& scene, const SceneSectionInventory& inventory,
	const SceneSectionLabels& labels, const SceneSignallingAnalysis& signalling, DiagnosticBuilder& diagnostics) {
	struct PairConflict {
		std::size_t firstArea;
		std::size_t area;
		std::size_t sectionCount = 0;
		std::string firstSectionId;
		double startKm = 0.0;
		double endKm = 0.0;
	};
	std::vector<PairConflict> pairs;
	std::unordered_set<std::string> seenSectionIds;
	for (const SceneSectionDescriptor& descriptor : inventory.sections) {
		const SceneSectionSignalling* section = signalling.section(descriptor.id);
		if (section == nullptr || !seenSectionIds.insert(descriptor.id).second)
			continue;
		for (const SceneSignallingAreaConflict& conflict : section->conflicts) {
			auto pair = std::find_if(pairs.begin(), pairs.end(), [&](const PairConflict& candidate) {
				return candidate.firstArea == conflict.firstArea && candidate.area == conflict.area;
			});
			if (pair == pairs.end()) {
				pairs.push_back({conflict.firstArea, conflict.area, 0, descriptor.id, descriptor.startKm, descriptor.endKm});
				pair = std::prev(pairs.end());
			}
			++pair->sectionCount;
			pair->startKm = std::min(pair->startKm, descriptor.startKm);
			pair->endKm = std::max(pair->endKm, descriptor.endKm);
		}
	}
	for (const PairConflict& pair : pairs) {
		const SceneSignallingArea& first = scene.signallingAreas[pair.firstArea];
		const SceneSignallingArea& second = scene.signallingAreas[pair.area];
		std::string message = "Signalling area " + areaName(scene, pair.firstArea) + " ("
			+ signallingLevelName(first.level) + ") and signalling area " + areaName(scene, pair.area) + " ("
			+ signallingLevelName(second.level) + ") assign different levels to ";
		message += pair.sectionCount == 1 ? "1 section: " : std::to_string(pair.sectionCount) + " sections, the first being ";
		message += sectionText(labels, pair.firstSectionId) + ", between " + coordinateText(pair.startKm) + " and "
			+ coordinateText(pair.endKm) + " km";
		diagnostics.error("scene.signalling_area.conflict", message, "signalling.json", "signalling_area",
			second.id, "signalling_areas[" + std::to_string(pair.area) + "]", first.id,
			"Give the two areas the same level, or change their ranges or tracks so that they share no complete section");
	}
}

// Warnings for usable areas that cut through route sections at an edge or contain no section at all.
void reportSignallingAreaShapes(const SceneModel& scene, const SceneSectionInventory& inventory,
	const SceneSectionLabels& labels, const SceneSignallingAnalysis& signalling, DiagnosticBuilder& diagnostics) {
	for (std::size_t index = 0; index < scene.signallingAreas.size(); ++index) {
		const SceneSignallingArea& area = scene.signallingAreas[index];
		const bool knownTrack = area.trackId.empty()
			|| std::any_of(scene.tracks.begin(), scene.tracks.end(), [&](const SceneTrack& track) { return track.id == area.trackId; });
		if (!isUsableSignallingArea(area) || !knownTrack)
			continue;
		const std::string path = "signalling_areas[" + std::to_string(index) + "]";
		const SceneAreaSignalling& result = signalling.areas[index];
		for (const bool atStart : {true, false}) {
			std::vector<std::string> splitIds;
			for (const std::string& id : atStart ? result.sectionsSplitByStart : result.sectionsSplitByEnd) {
				const SceneSectionSignalling* section = signalling.section(id);
				if (section != nullptr && section->onRoute)
					splitIds.push_back(id);
			}
			const SceneSectionDescriptor* split = splitIds.empty() ? nullptr : inventory.exact(splitIds.front());
			if (split == nullptr)
				continue;
			const std::string edge = atStart ? "start" : "end";
			std::string message = "The " + edge + " of signalling area " + areaName(scene, index) + " ("
				+ coordinateText(atStart ? area.startKm : area.endKm) + " km) lies inside route section "
				+ sectionText(labels, split->id) + ", so the section is not part of the area";
			if (splitIds.size() > 1) {
				std::vector<std::string> others;
				for (auto other = std::next(splitIds.begin()); other != splitIds.end(); ++other)
					others.push_back(sectionText(labels, *other));
				message += ". " + namedItems(others) + (others.size() == 1 ? " is" : " are") + " cut the same way";
			}
			diagnostics.warning("scene.signalling_area.splits_section", message, "signalling.json",
				"signalling_area", area.id, path + (atStart ? ".start_km" : ".end_km"), split->id,
				"Move the " + edge + " of the area to " + coordinateText(split->startKm) + " or "
					+ coordinateText(split->endKm) + " km, the edges of the section");
		}
		if (result.sectionCount == 0)
			diagnostics.warning("scene.signalling_area.empty",
				"Signalling area " + areaName(scene, index) + " (" + coordinateText(area.startKm) + " to "
					+ coordinateText(area.endKm) + " km) contains no complete section ("
					+ blockExtentText(inventory, area.trackId) + ")",
				"signalling.json", "signalling_area", area.id, path, area.trackId,
				"Make the area cover at least one complete block section, or delete it");
	}
}

// A single-track restriction closes its sections to trains of the opposite direction through the signal aspects of
// fixed-block signalling and through an end of authority at levels 3 and 4, so it needs a signalling level where it
// lies.
void reportInactiveSingleTrackRestrictions(const SceneModel& scene, const SceneSectionInventory& inventory,
	const SceneSectionLabels& labels, const SceneSignallingAnalysis& signalling, DiagnosticBuilder& diagnostics) {
	for (std::size_t index = 0; index < scene.singleTrackRestrictions.size(); ++index) {
		const SceneSingleTrackRestriction& restriction = scene.singleTrackRestrictions[index];
		const std::array<std::pair<const char*, const std::string*>, 4> roles = {{
			{"start", &restriction.startBlock},
			{"end", &restriction.endBlock},
			{"protected start", &restriction.protectedStartBlock},
			{"protected end", &restriction.protectedEndBlock},
		}};
		std::string reasons, blocks, firstReason;
		for (const auto& role : roles) {
			blocks += (blocks.empty() ? "" : ", ") + std::string(role.first) + " " + sectionText(labels, *role.second);
			const SceneSectionDescriptor* section = inventory.resolve(*role.second);
			if (section == nullptr)
				continue;
			const SceneSectionSignalling* sectionSignalling = signalling.section(section->id);
			if (sectionSignalling != nullptr && sectionSignalling->level != kSignallingLevelUnset)
				continue;
			reasons += (reasons.empty() ? "" : ", ") + std::string(role.first) + " " + sectionText(labels, *role.second);
			if (firstReason.empty())
				firstReason = *role.second;
		}
		if (reasons.empty())
			continue;
		diagnostics.warning("scene.single_track.no_effect",
			"Single-track restriction " + std::to_string(index) + " (" + blocks
				+ ") has no effect, because these sections have no signalling system: " + reasons,
			"signalling.json", "single_track_restriction", restriction.startBlock,
			"single_track_restrictions[" + std::to_string(index) + "]", firstReason,
			"In Infrastructure > Signalling areas give these sections a signalling system");
	}
}

// Arcs that the native builder places in the sections of a route: a block
// section takes the arcs of its track that overlap it, a connection section
// the arcs of its first track up to the first switch node and the arcs of its
// second track after the second one.
std::vector<const SceneArc*> routeSectionArcs(const std::vector<const SceneSectionDescriptor*>& sections,
	const std::unordered_map<std::string, std::vector<const SceneArc*>>& arcsByTrack,
	const std::unordered_map<std::string, double>& nodeX) {
	std::vector<const SceneArc*> result;
	std::unordered_set<const SceneArc*> seen;
	auto addArcs = [&](const std::string& trackId, auto&& selects) {
		const auto track = arcsByTrack.find(trackId);
		if (track == arcsByTrack.end())
			return;
		for (const SceneArc* arc : track->second) {
			const auto from = nodeX.find(arc->fromNodeId);
			const auto to = nodeX.find(arc->toNodeId);
			if (from != nodeX.end() && to != nodeX.end() && selects(from->second, to->second)
				&& seen.insert(arc).second)
				result.push_back(arc);
		}
	};
	for (const SceneSectionDescriptor* section : sections) {
		if (section->connectionDerived) {
			addArcs(section->firstTrackId, [&](double, double to) {
				return to > section->startKm + kNativeCoordinateTolerance
					&& to <= section->firstConnectionKm + kNativeCoordinateTolerance;
			});
			addArcs(section->secondTrackId, [&](double from, double to) {
				return to > section->secondConnectionKm + kNativeCoordinateTolerance
					&& from < section->endKm - kNativeCoordinateTolerance;
			});
		} else {
			addArcs(section->firstTrackId, [&](double from, double to) {
				return to > section->startKm + kNativeCoordinateTolerance
					&& from < section->endKm - kNativeCoordinateTolerance;
			});
		}
	}
	return result;
}

std::string gradientText(double value) {
	std::ostringstream text;
	text << std::setprecision(4) << value;
	return text.str();
}

std::string valueText(double value) {
	std::ostringstream text;
	text << std::setprecision(10) << value;
	return text.str();
}

// Warns when a number of a train unit lies outside the range that a rail vehicle can have. `path` is the path of the
// number.
void warnImplausibleTrainValue(DiagnosticBuilder& diagnostics, const SceneTrainUnit& unit, const char* name, double value,
	const SceneValueRange& range, const std::string& path) {
	if (value >= range.plausibleMin && value <= range.plausibleMax)
		return;
	diagnostics.warning("scene.train.value.implausible",
		std::string(name) + " is " + valueText(value) + ", outside the plausible range " + valueText(range.plausibleMin)
			+ " to " + valueText(range.plausibleMax),
		"rolling_stock.json", "train_unit", unit.id, path, "", "Check the value and its unit");
}

// The number after the last '#' of a passenger ID when it is a whole number as std::to_string writes it, else -1. The
// digits of `suffix` are the text after the '#'.
long long generatedNumber(std::string_view suffix) {
	if (suffix.empty() || suffix.size() > 9 || (suffix.size() > 1 && suffix.front() == '0'))
		return -1;
	long long number = 0;
	for (const char character : suffix) {
		if (character < '0' || character > '9')
			return -1;
		number = number * 10 + (character - '0');
	}
	return number;
}

// Checks the demand slices of passengers.json: unique ids, a period inside the day that ends after it starts, no two
// slices that overlap, known and different stations, one cell per pair, a positive count, a total that staging can hold,
// and passenger IDs that staging makes only once. A valid period that does not lie inside the run is a warning.
// `effectiveDurationSeconds` is the length of the run.
void validatePassengerDemand(const SceneModel& scene, const std::unordered_set<std::string>& stationIds,
	double effectiveDurationSeconds, DiagnosticBuilder& diagnostics) {
	constexpr double kDaySeconds = 24.0 * 3600.0;
	// The run lasts from the base time for the duration; without both, a slice has no run to lie in.
	const std::optional<int> runStart = sceneBaseTimeSeconds(scene.baseTime);
	const bool hasRun = runStart && std::isfinite(effectiveDurationSeconds) && effectiveDurationSeconds > 0.0;
	std::unordered_set<std::string> sliceIds;
	std::vector<std::size_t> validPeriods;
	// The cell that makes each ID prefix <slice>:<origin>><destination># of staging, and the count of that cell.
	struct GeneratedCell {
		const ScenePassengerDemandSlice* slice;
		const ScenePassengerDemandCell* cell;
	};
	std::unordered_map<std::string, GeneratedCell> generated;
	long long total = 0;
	for (std::size_t sliceIndex = 0; sliceIndex < scene.passengerDemand.size(); ++sliceIndex) {
		const ScenePassengerDemandSlice& slice = scene.passengerDemand[sliceIndex];
		const std::string slicePath = "demand[" + std::to_string(sliceIndex) + "]";
		if (!sliceIds.insert(slice.id).second)
			diagnostics.error("scene.id.duplicate", "Duplicate demand slice ID", "passengers.json", "demand_slice",
				slice.id, slicePath + ".id", slice.id);
		if (!std::isfinite(slice.startSeconds) || !std::isfinite(slice.endSeconds) || slice.startSeconds < 0.0
			|| slice.endSeconds > kDaySeconds || slice.endSeconds <= slice.startSeconds) {
			diagnostics.error("scene.demand.period",
				"Demand slice must start at 0 or later, end by 24:00:00 and end after it starts", "passengers.json",
				"demand_slice", slice.id, slicePath + ".start_seconds");
		} else {
			validPeriods.push_back(sliceIndex);
			if (hasRun && (slice.startSeconds < *runStart || slice.endSeconds > *runStart + effectiveDurationSeconds))
				diagnostics.warning("scene.demand.period.outside_run",
					"Demand slice " + slice.id
						+ " is not inside the run: its passengers before the base time all appear at the start, and those after the end of the run never appear",
					"passengers.json", "demand_slice", slice.id, slicePath + ".start_seconds", "",
					"Move the slice inside the run, or change the base time or the duration");
		}
		std::set<std::pair<std::string_view, std::string_view>> pairs;
		for (std::size_t cellIndex = 0; cellIndex < slice.cells.size(); ++cellIndex) {
			const ScenePassengerDemandCell& cell = slice.cells[cellIndex];
			// The strings are only needed for a diagnostic.
			const auto cellPath = [&] { return slicePath + ".cells[" + std::to_string(cellIndex) + "]"; };
			const auto entry = [&] { return "Demand slice " + slice.id; };
			bool valid = true;
			if (!hasId(stationIds, cell.originStationId)) {
				valid = false;
				diagnostics.unresolved(cell.originStationId, entry(), "origin station",
					"Demand cell refers to unknown origin station", "passengers.json", "demand_slice", slice.id,
					cellPath() + ".origin");
			}
			if (!hasId(stationIds, cell.destinationStationId)) {
				valid = false;
				diagnostics.unresolved(cell.destinationStationId, entry(), "destination station",
					"Demand cell refers to unknown destination station", "passengers.json", "demand_slice", slice.id,
					cellPath() + ".destination");
			}
			if (!cell.originStationId.empty() && cell.originStationId == cell.destinationStationId) {
				valid = false;
				diagnostics.error("scene.demand.same_station", "Demand cell has the same origin and destination",
					"passengers.json", "demand_slice", slice.id, cellPath() + ".destination", cell.destinationStationId);
			}
			if (!pairs.emplace(cell.originStationId, cell.destinationStationId).second)
				diagnostics.error("scene.demand.duplicate_cell",
					"Demand slice has two cells for " + cell.originStationId + " to " + cell.destinationStationId,
					"passengers.json", "demand_slice", slice.id, cellPath(), "", "Merge the two cells into one");
			if (cell.count < 1) {
				valid = false;
				diagnostics.error("scene.demand.count", "Demand cell count must be 1 or more", "passengers.json",
					"demand_slice", slice.id, cellPath() + ".count");
			} else
				total += cell.count;
			if (!valid)
				continue;
			const auto made = generated.emplace(
				slice.id + ":" + cell.originStationId + ">" + cell.destinationStationId + "#", GeneratedCell{&slice, &cell});
			if (made.second)
				continue;
			// The same slice and stations twice have their own error.
			const GeneratedCell& first = made.first->second;
			if (first.slice->id != slice.id || first.cell->originStationId != cell.originStationId
				|| first.cell->destinationStationId != cell.destinationStationId)
				diagnostics.error("scene.demand.id.conflict",
					"Demand slices " + first.slice->id + " and " + slice.id + " make passengers with the same ID",
					"passengers.json", "demand_slice", slice.id, cellPath(), first.slice->id,
					"Rename a slice or a station so that <slice>:<origin>><destination> differs");
		}
	}
	// A passenger of the scene whose ID is one that a cell makes.
	for (std::size_t passengerIndex = 0; passengerIndex < scene.passengers.size() && !generated.empty(); ++passengerIndex) {
		const std::string& id = scene.passengers[passengerIndex].id;
		const std::size_t hash = id.rfind('#');
		if (hash == std::string::npos)
			continue;
		const auto cell = generated.find(id.substr(0, hash + 1));
		if (cell == generated.end())
			continue;
		const long long number = generatedNumber(std::string_view(id).substr(hash + 1));
		if (number >= 0 && number < cell->second.cell->count)
			diagnostics.error("scene.demand.id.conflict",
				"Passenger ID " + id + " is also the ID of a passenger that demand slice " + cell->second.slice->id + " makes",
				"passengers.json", "passenger", id, "passengers[" + std::to_string(passengerIndex) + "].id",
				cell->second.slice->id, "Rename the passenger");
	}
	std::sort(validPeriods.begin(), validPeriods.end(), [&scene](std::size_t a, std::size_t b) {
		return scene.passengerDemand[a].startSeconds < scene.passengerDemand[b].startSeconds;
	});
	for (std::size_t i = 1; i < validPeriods.size(); ++i) {
		const ScenePassengerDemandSlice& earlier = scene.passengerDemand[validPeriods[i - 1]];
		const ScenePassengerDemandSlice& later = scene.passengerDemand[validPeriods[i]];
		if (later.startSeconds < earlier.endSeconds)
			diagnostics.error("scene.demand.overlap", "Demand slices " + earlier.id + " and " + later.id + " overlap",
				"passengers.json", "demand_slice", later.id, "demand[" + std::to_string(validPeriods[i]) + "].start_seconds",
				earlier.id, "Let each slice start at or after the end of the one before");
	}
	if (total > kMaxScenePassengerDemand)
		diagnostics.error("scene.demand.total",
			"Demand slices hold " + std::to_string(total) + " passengers, more than the limit of "
				+ std::to_string(kMaxScenePassengerDemand),
			"passengers.json", "demand_slice", "", "demand");
}

// Warns about the origin-destination pairs of the demand, the demand cells and the journeys without legs, that no service connects
// with at most simulation_settings.passenger_max_transfers transfers. The check is static: a service takes a passenger from a station
// where it calls to every later station where it calls, whatever its times and occurrences. The message names the first
// kNamedPairs pairs in the order in which they first appear and gives the count of all of them.
void reportUnconnectedDemand(const SceneModel& scene, DiagnosticBuilder& diagnostics) {
	constexpr std::size_t kNamedPairs = 10;
	std::vector<std::pair<std::string_view, std::string_view>> pairs;
	std::set<std::pair<std::string_view, std::string_view>> seen;
	const auto addPair = [&](const std::string& origin, const std::string& destination) {
		if (!origin.empty() && !destination.empty() && origin != destination && seen.emplace(origin, destination).second)
			pairs.emplace_back(origin, destination);
	};
	for (const ScenePassenger& passenger : scene.passengers)
		for (const ScenePassengerJourney& journey : passenger.journeys)
			if (journey.legs.empty())
				addPair(journey.originStationId, journey.destinationStationId);
	for (const ScenePassengerDemandSlice& slice : scene.passengerDemand)
		for (const ScenePassengerDemandCell& cell : slice.cells)
			addPair(cell.originStationId, cell.destinationStationId);
	if (pairs.empty())
		return;
	// The calls of each station: the service and the index of the stop. The services of a timetable variant run only in the window of
	// a switch, so they do not count.
	std::unordered_map<std::string_view, std::vector<std::pair<std::size_t, std::size_t>>> calls;
	for (std::size_t service = 0; service < scene.services.size(); ++service)
		if (!sceneServiceIsVariant(scene.services[service]))
			for (std::size_t stop = 0; stop < scene.services[service].stops.size(); ++stop)
				calls[scene.services[service].stops[stop].stationId].emplace_back(service, stop);
	const int rides = std::clamp(scene.settings.passengerMaxTransfers, 0, kMaxPassengerMaxTransfers) + 1;
	// The stations that each origin reaches, found once per origin, ride by ride.
	std::unordered_map<std::string_view, std::unordered_set<std::string_view>> reachedFrom;
	const auto reached = [&](std::string_view origin) -> const std::unordered_set<std::string_view>& {
		const auto known = reachedFrom.find(origin);
		if (known != reachedFrom.end())
			return known->second;
		std::unordered_set<std::string_view>& stations = reachedFrom[origin];
		stations.insert(origin);
		std::vector<std::string_view> frontier{origin};
		for (int ride = 0; ride < rides && !frontier.empty(); ++ride) {
			std::vector<std::string_view> next;
			for (const std::string_view station : frontier) {
				const auto here = calls.find(station);
				if (here == calls.end())
					continue;
				for (const auto& [service, stop] : here->second) {
					const std::vector<SceneStop>& stops = scene.services[service].stops;
					for (std::size_t later = stop + 1; later < stops.size(); ++later)
						if (stations.insert(stops[later].stationId).second)
							next.push_back(stops[later].stationId);
				}
			}
			frontier = std::move(next);
		}
		return stations;
	};
	std::vector<std::string> unconnected;
	std::size_t count = 0;
	for (const auto& [origin, destination] : pairs) {
		if (reached(origin).count(destination) > 0)
			continue;
		if (++count <= kNamedPairs)
			unconnected.push_back(std::string(origin) + " to " + std::string(destination));
	}
	if (count == 0)
		return;
	std::string message = std::to_string(count) + (count == 1 ? " origin-destination pair" : " origin-destination pairs")
		+ " of the demand " + (count == 1 ? "has" : "have") + " no service that connects " + (count == 1 ? "it" : "them")
		+ " within " + std::to_string(rides - 1) + (rides == 2 ? " transfer: " : " transfers: ");
	for (std::size_t i = 0; i < unconnected.size(); ++i)
		message += (i == 0 ? "" : ", ") + unconnected[i];
	if (count > unconnected.size())
		message += " and " + std::to_string(count - unconnected.size()) + " more";
	diagnostics.warning("scene.passenger.demand.unconnected", message, "passengers.json", "scene", scene.name, "", "",
		"Its passengers wait with no train and leave after simulation_settings.passenger_no_route_wait_seconds; add a service "
		"or raise passenger_max_transfers to connect them");
}

// Warns once per route and composition that a service uses when an arc of the
// route is steeper than the composition can brake on as a descent or start on
// as an ascent. The limits ignore all resistances except the gradient.
void reportSteepRouteGradients(const SceneModel& scene, const SceneSectionInventory& inventory,
	DiagnosticBuilder& diagnostics) {
	std::unordered_map<std::string, double> nodeX;
	for (const SceneNode& node : scene.nodes)
		nodeX.emplace(node.id, node.xKm);
	std::unordered_map<std::string, std::vector<const SceneArc*>> arcsByTrack;
	for (const SceneArc& arc : scene.arcs)
		arcsByTrack[arc.trackId].push_back(&arc);

	struct RouteArcs {
		bool usable = false;
		int direction = 0;
		std::vector<const SceneArc*> arcs;
	};
	struct CompositionLimits {
		bool usable = false;
		double brakingGradient = 0.0;
		double standstillEffortN = 0.0;
		double weightN = 0.0;
	};
	struct RouteUse {
		const SceneRoute* route = nullptr;
		std::string compositionId;
		double bestPerformancePercent = 0.0;
	};
	std::unordered_map<std::string, RouteArcs> routeArcs;
	std::unordered_map<std::string, CompositionLimits> compositionLimits;
	std::vector<RouteUse> uses;
	std::unordered_map<std::string, std::size_t> useIndex;

	for (const SceneService& service : scene.services) {
		if (!std::isfinite(service.performancePercent) || service.performancePercent < 1.0
			|| service.performancePercent > 100.0)
			continue;
		const auto route = std::find_if(scene.routes.begin(), scene.routes.end(),
			[&service](const SceneRoute& candidate) { return candidate.id == service.route; });
		if (route == scene.routes.end())
			continue;

		const auto cached = routeArcs.emplace(route->id, RouteArcs());
		RouteArcs& arcs = cached.first->second;
		if (cached.second) {
			std::vector<const SceneSectionDescriptor*> sections;
			for (const std::string& token : route->blocks) {
				const SceneSectionDescriptor* section = inventory.resolve(token);
				if (section == nullptr) {
					sections.clear();
					break;
				}
				sections.push_back(section);
			}
			if (!sections.empty()) {
				arcs.usable = true;
				arcs.direction = sceneRouteDirection(scene, sections);
				arcs.arcs = routeSectionArcs(sections, arcsByTrack, nodeX);
			}
		}
		if (!arcs.usable)
			continue;

		auto limits = compositionLimits.find(service.composition);
		if (limits == compositionLimits.end()) {
			CompositionLimits computed;
			SceneCompositionRuntime composition;
			std::string compositionDiagnostic;
			if (buildSceneComposition(scene, service.composition, composition, compositionDiagnostic)) {
				const SceneTrainPhysical& physical = composition.physical;
				const double massKg = physical.mass_of_traction_unit_kg
					+ physical.mass_of_a_wagon_kg * physical.number_of_wagons;
				if (std::isfinite(massKg) && massKg > 0.0 && std::isfinite(physical.max_deceleration_ms2)
					&& physical.max_deceleration_ms2 > 0.0) {
					computed.usable = true;
					computed.brakingGradient = sceneTrainMassFactor(physical) * physical.max_deceleration_ms2
						/ kSceneGravityMs2;
					computed.weightN = kSceneGravityMs2 * massKg;
					// Same evaluation as the runtime tractive effort at 0 m/s.
					for (const auto& band : composition.tractionCurve)
						if (0.0 >= band[0] && 0.0 < band[1])
							computed.standstillEffortN = band[2];
				}
			}
			limits = compositionLimits.emplace(service.composition, computed).first;
		}
		if (!limits->second.usable)
			continue;

		const std::string key = route->id + "\n" + service.composition;
		const auto use = useIndex.emplace(key, uses.size());
		if (use.second)
			uses.push_back({&*route, service.composition, service.performancePercent});
		else
			uses[use.first->second].bestPerformancePercent = std::max(
				uses[use.first->second].bestPerformancePercent, service.performancePercent);
	}

	for (const RouteUse& use : uses) {
		const RouteArcs& arcs = routeArcs.at(use.route->id);
		const CompositionLimits& limits = compositionLimits.at(use.compositionId);
		const double effortN = limits.standstillEffortN * use.bestPerformancePercent / 100.0;
		const double startingGradient = effortN / limits.weightN;
		const double smallerLimit = std::min(limits.brakingGradient, startingGradient);

		std::vector<const SceneArc*> steep;
		for (const SceneArc* arc : arcs.arcs) {
			const double gradient = arcs.direction < 0 ? -arc->gradientPercent : arc->gradientPercent;
			const bool affected = arcs.direction == 0
				? std::fabs(gradient) > smallerLimit
				: (gradient < 0.0 ? -gradient > limits.brakingGradient : gradient > startingGradient);
			if (affected)
				steep.push_back(arc);
		}
		if (steep.empty())
			continue;
		std::stable_sort(steep.begin(), steep.end(), [](const SceneArc* left, const SceneArc* right) {
			return std::fabs(left->gradientPercent) > std::fabs(right->gradientPercent);
		});

		std::vector<std::string> names;
		for (const SceneArc* arc : steep)
			names.push_back(arc->id + " (" + gradientText(arc->gradientPercent) + ")");
		std::string message = "Route " + use.route->id + " with composition " + use.compositionId + ": "
			+ std::to_string(steep.size()) + " of " + std::to_string(arcs.arcs.size())
			+ (steep.size() == 1 ? " arcs is" : " arcs are")
			+ " too steep for the train to brake on as a descent (limit " + gradientText(limits.brakingGradient)
			+ ") or to start on as an ascent (limit " + gradientText(startingGradient)
			+ "). Steepest first: " + namedItems(names);
		if (arcs.direction == 0)
			message += " The route direction is unknown, so each gradient is checked against the smaller limit.";
		diagnostics.warning("scene.route.gradient.steep", message, "infrastructure.json", "route",
			use.route->id, "arcs[].gradient_percent", use.compositionId,
			"Check the gradients of the named arcs: 0.01 is a 1 percent slope");
	}
}

// "S-3": the train of occurrence 3 of service S.
std::string occurrenceText(const std::string& serviceId, int occurrence) {
	return serviceId + "-" + std::to_string(occurrence);
}

// The planned time of an event of a stop of service in occurrence: the time of the first occurrence plus a headway for each
// earlier one.
double occurrencePlannedTime(const SceneService& service, double seconds, int occurrence) {
	return service.hasRepeat ? seconds + (occurrence - 1) * service.headwaySeconds : seconds;
}

// The first stop of the service at the station that its train arrives at, any but its first stop, with `arriving`, or else that it
// leaves, any but its last stop; null when there is none.
const SceneStop* firstCallAt(const SceneService& service, const std::string& stationId, bool arriving) {
	const std::size_t count = service.stops.size();
	const std::size_t end = arriving || count == 0 ? count : count - 1;
	for (std::size_t stop = arriving ? 1 : 0; stop < end; ++stop)
		if (service.stops[stop].stationId == stationId)
			return &service.stops[stop];
	return nullptr;
}

/// Checks the transfer connections: their ids, services, station, max wait and occurrences, and warns when the feeder has no
/// planned arrival there or is not planned there before the connecting train leaves.
void validateTransferConnections(const SceneModel& scene, const std::unordered_map<std::string, const SceneService*>& services,
	const std::unordered_map<std::string, int>& occurrenceCounts, const std::unordered_set<std::string>& stationIds,
	DiagnosticBuilder& diagnostics) {
	const std::string file = "services.json";
	const std::string type = "transfer_connection";
	std::unordered_set<std::string> ids;
	collectIds(scene.transferConnections, file, type, "transfer_connections", diagnostics, ids, "transfer connection");
	const auto serviceOf = [&services](const std::string& id) {
		const auto found = services.find(id);
		return found == services.end() ? nullptr : found->second;
	};
	const auto countOf = [&occurrenceCounts](const std::string& id) {
		const auto found = occurrenceCounts.find(id);
		return found == occurrenceCounts.end() ? 0 : found->second;
	};
	for (std::size_t index = 0; index < scene.transferConnections.size(); ++index) {
		const SceneTransferConnection& connection = scene.transferConnections[index];
		const std::string path = "transfer_connections[" + std::to_string(index) + "]";
		const std::string entry = "Transfer connection " + connection.id;
		const SceneService* from = serviceOf(connection.fromServiceId);
		const SceneService* to = serviceOf(connection.toServiceId);
		if (from == nullptr)
			diagnostics.unresolved(connection.fromServiceId, entry, "feeder service", "Transfer connection refers to unknown service",
				file, type, connection.id, path + ".from_service");
		if (to == nullptr)
			diagnostics.unresolved(connection.toServiceId, entry, "connecting service", "Transfer connection refers to unknown service",
				file, type, connection.id, path + ".to_service");
		for (const auto& [service, key] : {std::pair(from, ".from_service"), std::pair(to, ".to_service")})
			if (service != nullptr && service->standby)
				diagnostics.error("scene.transfer.standby", "A transfer connection cannot use standby service " + service->id, file,
					type, connection.id, path + key, service->id);
		if (connection.fromServiceId == connection.toServiceId && connection.occurrenceOffset == 0)
			diagnostics.error("scene.transfer.same_train", "A train cannot wait for itself", file, type, connection.id,
				path + ".from_service", connection.fromServiceId, "Choose another feeder service or an occurrence offset");
		const SceneStop* feederCall = nullptr;
		const SceneStop* connectingCall = nullptr;
		if (!hasId(stationIds, connection.stationId)) {
			diagnostics.unresolved(connection.stationId, entry, "station", "Transfer connection refers to unknown station", file, type,
				connection.id, path + ".station");
		} else {
			feederCall = from == nullptr ? nullptr : firstCallAt(*from, connection.stationId, true);
			connectingCall = to == nullptr ? nullptr : firstCallAt(*to, connection.stationId, false);
			if (from != nullptr && feederCall == nullptr)
				diagnostics.error("scene.transfer.station", "Service " + from->id + " does not arrive at the station", file, type,
					connection.id, path + ".station", connection.stationId, "Choose a station where " + from->id + " calls after its first stop");
			else if (feederCall != nullptr && !feederCall->hasPlannedArrival)
				diagnostics.warning("scene.transfer.arrival",
					"Service " + from->id + " has no planned arrival at the station, so no train waits for it before it arrives", file,
					type, connection.id, path + ".station", connection.stationId, "Give the stop of " + from->id + " a planned arrival");
			if (to != nullptr && connectingCall == nullptr)
				diagnostics.error("scene.transfer.station", "Service " + to->id + " does not leave from the station", file, type,
					connection.id, path + ".station", connection.stationId, "Choose a station that " + to->id + " leaves from");
		}
		if (connection.hasMaxWait && (connection.maxWaitSeconds < 0 || connection.maxWaitSeconds > kMaxConnectionHoldMaxSeconds))
			diagnostics.error("scene.transfer.max_wait", "The max wait must be from 0 to 3600 s", file, type, connection.id,
				path + ".max_wait_seconds", "", "Use a whole number of seconds from 0 to 3600");
		for (std::size_t item = 0; item < connection.occurrences.size(); ++item) {
			const int occurrence = connection.occurrences[item];
			const std::string itemPath = path + ".occurrences[" + std::to_string(item) + "]";
			const long long partner = static_cast<long long>(occurrence) + connection.occurrenceOffset;
			if (occurrence <= 0)
				diagnostics.error("scene.occurrence.invalid", "Transfer connection occurrence must be positive", file, type, connection.id,
					itemPath);
			else if (to != nullptr && occurrence > countOf(to->id))
				diagnostics.error("scene.occurrence.invalid", "Transfer connection refers to an occurrence that the connecting service does not have",
					file, type, connection.id, itemPath, occurrenceText(to->id, occurrence), "Choose an occurrence of " + to->id);
			else if (from != nullptr && (partner < 1 || partner > countOf(from->id)))
				diagnostics.error("scene.occurrence.invalid", "The occurrence that it waits for is not an occurrence of the feeder service",
					file, type, connection.id, itemPath, from->id + "-" + std::to_string(partner), "Choose another occurrence or offset");
		}
		if (feederCall == nullptr || connectingCall == nullptr || !feederCall->hasPlannedArrival || !connectingCall->hasPlannedDeparture)
			continue;
		std::vector<int> waiting = connection.occurrences;
		if (waiting.empty())
			for (int occurrence = 1; occurrence <= countOf(to->id); ++occurrence)
				waiting.push_back(occurrence);
		for (const int occurrence : waiting) {
			const long long partner = static_cast<long long>(occurrence) + connection.occurrenceOffset;
			if (occurrence < 1 || partner < 1 || partner > countOf(from->id))
				continue;
			const double arrives = occurrencePlannedTime(*from, feederCall->plannedArrivalSeconds, static_cast<int>(partner));
			const double leaves = occurrencePlannedTime(*to, connectingCall->plannedDepartureSeconds, occurrence);
			if (arrives < leaves)
				continue;
			diagnostics.warning("scene.transfer.order",
				"Train " + occurrenceText(from->id, static_cast<int>(partner)) + " is planned at the station after train "
					+ occurrenceText(to->id, occurrence) + " leaves, so that train always waits for it",
				file, type, connection.id, path + ".station", connection.stationId, "Check the occurrences, the offset and the timetable");
			break;
		}
	}
}

/// Checks connection fields, ordered component parts and compositions, planned ordering and cycles between occurrences.
void validateRollingStockConnections(const SceneModel& scene, const std::unordered_map<std::string, const SceneService*>& services,
	const std::unordered_map<std::string, int>& occurrenceCounts, const std::unordered_set<std::string>& stationIds,
	const SceneSectionInventory& sectionInventory, double durationSeconds, DiagnosticBuilder& diagnostics) {
	const std::string file = "services.json";
	const std::string type = "rolling_stock_connection";
	std::unordered_set<std::string> ids;
	collectIds(scene.rollingStockConnections, file, type, "rolling_stock_connections", diagnostics, ids, "connection");
	const auto serviceOf = [&services](const std::string& id) {
		const auto found = services.find(id);
		return found == services.end() ? nullptr : found->second;
	};
	const auto countOf = [&occurrenceCounts](const std::string& id) {
		const auto found = occurrenceCounts.find(id);
		return found == occurrenceCounts.end() ? 0 : found->second;
	};
	std::set<std::size_t> multiConnections;
	const auto links = sceneRollingStockLinks(scene, durationSeconds);
	const auto components = sceneRollingStockComponents(scene, links);
	std::unordered_map<std::string, int> directions;
	const auto directionOf = [&](const SceneServiceOccurrence& occurrence) {
		const std::string& routeId = serviceOf(occurrence.serviceId)->route;
		const auto cached = directions.find(routeId);
		if (cached != directions.end())
			return cached->second;
		const auto route = std::find_if(scene.routes.begin(), scene.routes.end(), [&](const SceneRoute& candidate) { return candidate.id == routeId; });
		const int direction = route == scene.routes.end() ? 0 : (route->reversed ? -1 : buildSceneRouteTraversal(scene, *route, sectionInventory).direction);
		directions.emplace(routeId, direction);
		return direction;
	};
	for (const auto& component : components)
		if (component.kind != SceneRollingStockComponent::Kind::Turnaround)
			for (const std::size_t index : component.links)
				multiConnections.insert(links[index].connection);
	for (std::size_t index = 0; index < scene.rollingStockConnections.size(); ++index) {
		const SceneRollingStockConnection& connection = scene.rollingStockConnections[index];
		const std::string path = "rolling_stock_connections[" + std::to_string(index) + "]";
		const std::string entry = "Connection " + connection.id;
		const SceneService* from = serviceOf(connection.fromServiceId);
		const SceneService* to = serviceOf(connection.toServiceId);
		if (from == nullptr)
			diagnostics.unresolved(connection.fromServiceId, entry, "service that arrives", "Connection refers to unknown service", file,
				type, connection.id, path + ".from_service");
		if (to == nullptr)
			diagnostics.unresolved(connection.toServiceId, entry, "service that leaves", "Connection refers to unknown service", file, type,
				connection.id, path + ".to_service");
		if (from != nullptr && from->standby)
			diagnostics.error("scene.connection.standby", "A rolling stock connection cannot use standby service " + from->id,
				file, type, connection.id, path + ".from_service", from->id);
		if (to != nullptr && to->standby)
			diagnostics.error("scene.connection.standby", "A rolling stock connection cannot use standby service " + to->id,
				file, type, connection.id, path + ".to_service", to->id);
		if (!hasId(stationIds, connection.stationId)) {
			diagnostics.unresolved(connection.stationId, entry, "station", "Connection refers to unknown station", file, type,
				connection.id, path + ".station");
		} else {
			if (from != nullptr && (from->stops.empty() || from->stops.back().stationId != connection.stationId))
				diagnostics.error("scene.connection.station", "The station is not the last stop of service " + from->id, file, type,
					connection.id, path + ".station", connection.stationId, "Choose the last stop of " + from->id);
			if (to != nullptr && (to->stops.empty() || to->stops.front().stationId != connection.stationId))
				diagnostics.error("scene.connection.station", "The station is not the first stop of service " + to->id, file, type,
					connection.id, path + ".station", connection.stationId, "Choose the first stop of " + to->id);
		}
		if (multiConnections.count(index) == 0 && from != nullptr && to != nullptr && from->composition != to->composition)
			diagnostics.error("scene.connection.composition", "The two services have different compositions, but one train runs both",
				file, type, connection.id, path + ".to_service", to->composition, "Give both services the same composition");
		if (from != nullptr && from == to && connection.occurrenceOffset == 0)
			diagnostics.error("scene.connection.self", "A train cannot continue as itself", file, type, connection.id,
				path + ".occurrence_offset", "", "Give an occurrence offset, or choose another service");
		if (connection.hasMinTurnaround && (connection.minTurnaroundSeconds < 0 || connection.minTurnaroundSeconds > kMaxTurnaroundSeconds))
			diagnostics.error("scene.connection.turnaround", "The minimum turnaround must be from 0 to 86400 s", file, type, connection.id,
				path + ".min_turnaround_seconds", "", "Use a whole number of seconds from 0 to 86400");
		if (connection.hasPart && connection.part < 1)
			diagnostics.error("scene.connection.part", "Part must be positive, counted from 1 at the front", file, type,
				connection.id, path + ".part");
		for (std::size_t item = 0; item < connection.occurrences.size(); ++item) {
			const int occurrence = connection.occurrences[item];
			const std::string itemPath = path + ".occurrences[" + std::to_string(item) + "]";
			const long long partner = static_cast<long long>(occurrence) + connection.occurrenceOffset;
			if (occurrence <= 0)
				diagnostics.error("scene.occurrence.invalid", "Connection occurrence must be positive", file, type, connection.id, itemPath);
			else if (from != nullptr && occurrence > countOf(from->id))
				diagnostics.error("scene.occurrence.invalid", "Connection refers to an occurrence that the arriving service does not have",
					file, type, connection.id, itemPath, occurrenceText(from->id, occurrence), "Choose an occurrence of " + from->id);
			else if (to != nullptr && (partner < 1 || partner > countOf(to->id)))
				diagnostics.error("scene.occurrence.invalid", "The occurrence that it continues as is not an occurrence of the leaving service",
					file, type, connection.id, itemPath, to->id + "-" + std::to_string(partner), "Choose another occurrence or offset");
		}
		if (to != nullptr && to->hasEntryTime)
			diagnostics.warning("scene.connection.entry_time",
				"The leaving service has an entry time, which its connected trains ignore: they start at its first stop", file, type,
				connection.id, path + ".to_service", to->id, "Remove the entry time of " + to->id);
	}

	std::map<SceneServiceOccurrence, std::vector<SceneServiceOccurrence>> successors;
	std::set<std::size_t> shortWarned;
	std::set<std::size_t> orderWarned;
	std::set<std::size_t> compositionChecked;
	for (const auto& component : components) {
		using Kind = SceneRollingStockComponent::Kind;
		const bool split = component.kind == Kind::Split;
		const bool join = component.kind == Kind::Join;
		const bool anyPart = std::any_of(component.links.begin(), component.links.end(), [&](std::size_t index) {
			return scene.rollingStockConnections[links[index].connection].hasPart;
		});
		bool validParts = true;
		std::map<int, std::size_t> parts;
		std::set<SceneServiceOccurrence> continued;
		std::set<SceneServiceOccurrence> formed;
		if (component.kind == Kind::Invalid) {
			std::string trains;
			for (const auto& occurrence : component.arriving)
				trains += (trains.empty() ? "" : ", ") + occurrenceText(occurrence.serviceId, occurrence.occurrence);
			const auto& first = scene.rollingStockConnections[links[component.links.front()].connection];
			diagnostics.error("scene.connection.shape", "Trains " + trains + " join and split again at " + first.stationId + "; make it one join and one split at different stations, or one of them", file, type, "", "rolling_stock_connections");
		}
		for (const std::size_t index : component.links) {
			const auto& link = links[index];
			const auto& connection = scene.rollingStockConnections[link.connection];
			const std::string path = "rolling_stock_connections[" + std::to_string(link.connection) + "]";
			const SceneServiceOccurrence from{connection.fromServiceId, link.fromOccurrence};
			const SceneServiceOccurrence to{connection.toServiceId, link.toOccurrence};
			const std::string fromTrain = occurrenceText(from.serviceId, from.occurrence);
			const std::string toTrain = occurrenceText(to.serviceId, to.occurrence);
			successors[from].push_back(to);
			if (component.kind == Kind::Turnaround && multiConnections.count(link.connection) != 0
				&& compositionChecked.insert(link.connection).second && serviceOf(from.serviceId)->composition != serviceOf(to.serviceId)->composition)
				diagnostics.error("scene.connection.composition", "The two services have different compositions, but one train runs both",
					file, type, connection.id, path + ".to_service", serviceOf(to.serviceId)->composition, "Give both services the same composition");

			if (!anyPart) {
				if (!continued.insert(from).second)
					diagnostics.error("scene.connection.successor", "The train " + fromTrain + " continues as more than one train", file, type,
						connection.id, path, fromTrain, std::string("Name the occurrences of the connections so that each train continues once") + (split ? ", or give each connection a part to split the train" : ""));
				if (!formed.insert(to).second)
					diagnostics.error("scene.connection.predecessor", "The train " + toTrain + " is formed from more than one train", file, type,
						connection.id, path, toTrain, std::string("Name the occurrences of the connections so that each train is formed once") + (join ? ", or give each connection a part to join the trains" : ""));
			} else if ((!split && !join) || !connection.hasPart || connection.part < 1
				|| connection.part > static_cast<int>(split ? component.leaving.size() : component.arriving.size())) {
				validParts = false;
				if (!connection.hasPart || connection.part >= 1)
					diagnostics.error("scene.connection.part", "Give every connection of a split or join a consecutive part from 1 at the front; a turnaround has no part",
						file, type, connection.id, path + ".part");
			} else if (!parts.emplace(connection.part, index).second) {
				validParts = false;
				const auto& otherLink = links[parts.at(connection.part)];
				const auto& other = scene.rollingStockConnections[otherLink.connection];
				diagnostics.error("scene.connection.part", "Train " + (split ? fromTrain : toTrain) + (split ? " is split twice at once: " : " is joined twice at once: ") + occurrenceText(split ? other.toServiceId : other.fromServiceId, split ? otherLink.toOccurrence : otherLink.fromOccurrence) + " and " + (split ? toTrain : fromTrain) + " both take part " + std::to_string(connection.part), file, type, connection.id, path + ".part");
			}
			const SceneService& arriving = *serviceOf(connection.fromServiceId);
			const SceneService& leaving = *serviceOf(connection.toServiceId);
			if (shortWarned.count(link.connection) != 0 || arriving.stops.empty() || leaving.stops.empty()
				|| !arriving.stops.back().hasPlannedArrival || !leaving.stops.front().hasPlannedDeparture)
				continue;
			const double ready = occurrencePlannedTime(arriving, arriving.stops.back().plannedArrivalSeconds, link.fromOccurrence)
				+ component.seconds;
			if (occurrencePlannedTime(leaving, leaving.stops.front().plannedDepartureSeconds, link.toOccurrence) < ready) {
				shortWarned.insert(link.connection);
				const std::string message =
					"The train " + toTrain + " is planned to leave before the turnaround after the arrival of " + fromTrain + " is over";
				diagnostics.warning("scene.connection.turnaround.short", message + ", so it leaves late", file, type, connection.id,
					path + ".min_turnaround_seconds", toTrain, "Plan the departure later or shorten the turnaround");
			}
		}
		if ((!split && !join) || !anyPart || !validParts)
			continue;
		const auto& whole = split ? component.arriving.front() : component.leaving.front();
		const auto unitsOf = [&](const SceneServiceOccurrence& occurrence) -> const std::vector<std::string>* {
			const std::string& id = serviceOf(occurrence.serviceId)->composition;
			const auto found = std::find_if(scene.compositions.begin(), scene.compositions.end(), [&](const SceneComposition& composition) {
				return composition.id == id;
			});
			return found == scene.compositions.end() ? nullptr : &found->units;
		};
		const auto* wholeUnits = unitsOf(whole);
		std::vector<std::string> units;
		std::vector<std::string> trains;
		std::size_t mismatch = parts.rbegin()->second;
		bool mismatchFound = false;
		bool known = wholeUnits != nullptr;
		bool uniformDirection = true;
		int partDirection = 0;
		for (const auto& entry : parts) {
			const auto& link = links[entry.second];
			const auto& connection = scene.rollingStockConnections[link.connection];
			const SceneServiceOccurrence part{split ? connection.toServiceId : connection.fromServiceId,
				split ? link.toOccurrence : link.fromOccurrence};
			trains.push_back(occurrenceText(part.serviceId, part.occurrence));
			const auto* partUnits = unitsOf(part);
			const int direction = directionOf(part);
			if (partDirection == 0)
				partDirection = direction;
			else if (direction != 0 && direction != partDirection)
				uniformDirection = false;
			const bool reversedPart = direction * directionOf(whole) < 0;
			if (partUnits == nullptr)
				known = false;
			else {
				for (std::size_t unitIndex = 0; unitIndex < partUnits->size(); ++unitIndex) {
					const std::string& unit = (*partUnits)[reversedPart ? partUnits->size() - 1 - unitIndex : unitIndex];
					if (!mismatchFound && wholeUnits != nullptr && (units.size() >= wholeUnits->size() || unit != (*wholeUnits)[units.size()])) {
						mismatch = entry.second;
						mismatchFound = true;
					}
					units.push_back(unit);
				}
			}
		}
		if (uniformDirection) {
			const bool reverseOrder = partDirection * directionOf(whole) < 0;
			std::vector<std::size_t> physicalOrder;
			physicalOrder.reserve(parts.size());
			for (const auto& entry : parts)
				physicalOrder.push_back(entry.second);
			if (reverseOrder)
				std::reverse(physicalOrder.begin(), physicalOrder.end());
			std::optional<double> latestPlanned;
			for (const std::size_t linkIndex : physicalOrder) {
				const auto& link = links[linkIndex];
				const auto& connection = scene.rollingStockConnections[link.connection];
				const SceneServiceOccurrence part{split ? connection.toServiceId : connection.fromServiceId,
					split ? link.toOccurrence : link.fromOccurrence};
				const auto& service = *serviceOf(part.serviceId);
				if (service.stops.empty())
					continue;
				const auto& stop = split ? service.stops.front() : service.stops.back();
				if (split ? !stop.hasPlannedDeparture : !stop.hasPlannedArrival)
					continue;
				const double planned = occurrencePlannedTime(service, split ? stop.plannedDepartureSeconds : stop.plannedArrivalSeconds, part.occurrence);
				if (latestPlanned && planned < *latestPlanned && orderWarned.insert(link.connection).second)
					diagnostics.warning(split ? "scene.connection.split_order" : "scene.connection.join_order",
						split ? "A rear part is planned to leave before a part ahead of it" : "A rear part is planned to arrive before a part ahead of it",
						file, type, connection.id, "rolling_stock_connections[" + std::to_string(link.connection) + "].part");
				latestPlanned = latestPlanned ? std::max(*latestPlanned, planned) : planned;
			}
		}
		if (known && units != *wholeUnits) {
			const auto list = [](const std::vector<std::string>& values) {
				std::string text;
				for (const auto& value : values)
					text += (text.empty() ? "" : ", ") + value;
				return text;
			};
			const auto& link = links[mismatch];
			const auto& connection = scene.rollingStockConnections[link.connection];
			diagnostics.error("scene.connection.composition", "The units of " + list(trains) + ", front first, are [" + list(units) + "]; " + occurrenceText(whole.serviceId, whole.occurrence) + " has [" + list(*wholeUnits) + "]",
				file, type, connection.id, "rolling_stock_connections[" + std::to_string(link.connection) + "]" + (split ? ".to_service" : ".from_service"));
		}
	}
	// Depth-first traversal keeps each branch of a split in the cycle check.
	std::map<SceneServiceOccurrence, int> state;
	for (const auto& start : successors) {
		if (state[start.first] != 0)
			continue;
		std::vector<std::pair<SceneServiceOccurrence, std::size_t>> stack{{start.first, 0}};
		state[start.first] = 1;
		while (!stack.empty()) {
			auto& current = stack.back();
			const auto next = successors.find(current.first);
			if (next == successors.end() || current.second == next->second.size()) {
				state[current.first] = 2;
				stack.pop_back();
				continue;
			}
			const auto target = next->second[current.second++];
			if (state[target] == 1) {
				const std::string train = occurrenceText(target.serviceId, target.occurrence);
				diagnostics.error("scene.connection.cycle", "The train " + train + " is formed from itself through a chain of connections", file,
					type, "", "rolling_stock_connections", train, "Remove a connection of the chain");
			} else if (state[target] == 0) {
				state[target] = 1;
				stack.emplace_back(target, 0);
			}
		}
	}
}

// The return of the short turn measure at path, a measure of the train of arriving (null when unknown): an occurrence of a known
// service with the composition of arriving, another train, that leaves from the station where the train turns, and a turnaround
// within range.
void validateShortTurn(const SceneMeasure& measure, const std::string& path, const SceneService* arriving,
	const std::unordered_map<std::string, const SceneService*>& services, const std::unordered_map<std::string, int>& occurrenceCounts,
	DiagnosticBuilder& diagnostics) {
	const std::string file = "scenarios.json";
	const auto found = services.find(measure.returnServiceId);
	const SceneService* returning = found == services.end() ? nullptr : found->second;
	if (returning == nullptr)
		diagnostics.unresolved(measure.returnServiceId, "Measure " + measure.id, "return service", "Measure refers to unknown return service",
			file, "measure", measure.id, path + ".return_service");
	if (measure.returnOccurrence <= 0)
		diagnostics.error("scene.occurrence.invalid", "Measure return occurrence must be positive", file, "measure", measure.id,
			path + ".return_occurrence");
	else if (returning != nullptr && measure.returnOccurrence > occurrenceCounts.at(returning->id))
		diagnostics.error("scene.occurrence.invalid", "Measure refers to an occurrence that the return service does not have", file,
			"measure", measure.id, path + ".return_occurrence", returning->id + "-" + std::to_string(measure.returnOccurrence),
			"Choose an occurrence of the return service");
	if (measure.hasTurnaroundSeconds && (measure.turnaroundSeconds < 0 || measure.turnaroundSeconds > kMaxTurnaroundSeconds))
		diagnostics.error("scene.measure.short_turn.turnaround", "The turnaround must be from 0 to 86400 s", file, "measure", measure.id,
			path + ".turnaround_seconds", "", "Use a whole number of seconds from 0 to 86400");
	if (returning == nullptr)
		return;
	const auto call = std::find_if(returning->stops.begin(), returning->stops.end(),
		[&measure](const SceneStop& stop) { return stop.stationId == measure.fromStationId; });
	if (!measure.fromStationId.empty() && (call == returning->stops.end() || call + 1 == returning->stops.end()))
		diagnostics.error("scene.measure.short_turn.return_station", "The return service does not leave from the station where the train turns",
			file, "measure", measure.id, path + ".return_service", returning->id, "Choose a return service that calls there and runs on");
	if (returning->standby && !returning->stops.empty() && !measure.fromStationId.empty()
		&& returning->stops.front().stationId != measure.fromStationId)
		diagnostics.error("scene.measure.short_turn.return_start",
			"The standby train " + returning->id + " starts at " + returning->stops.front().stationId + ", not at "
				+ measure.fromStationId + " where the train turns",
			file, "measure", measure.id, path + ".station", returning->id);
	if (arriving == nullptr)
		return;
	if (arriving == returning && measure.occurrence == measure.returnOccurrence)
		diagnostics.error("scene.measure.short_turn.self", "A train cannot continue as itself", file, "measure", measure.id,
			path + ".return_occurrence", "", "Choose another occurrence or service");
	if (arriving->composition != returning->composition)
		diagnostics.error("scene.measure.short_turn.composition", "The two services have different compositions, but one train runs both",
			file, "measure", measure.id, path + ".return_service", returning->composition, "Choose a return service with the same composition");
}

// The transition rules of timetableSwitch, which is at path. Each names a train that is on the network or due at the start of the
// switch, an occurrence of a regular service that the variant replaces whose first planned departure is before the start, and no
// train twice. It ends at a stop of the service after its first, or at next. With continue_as it continues as an occurrence that the
// switch builds of a service of the variant whose first stop is that station, and no other transition continues as it.
void validateTimetableTransitions(const SceneModel& scene, const SceneTimetableSwitch& timetableSwitch, const std::string& path,
	const std::unordered_map<std::string, const SceneService*>& services, const std::unordered_map<std::string, int>& occurrenceCounts,
	const std::unordered_set<std::string>& stationIds, DiagnosticBuilder& diagnostics) {
	const std::string file = "scenarios.json";
	const std::string& id = timetableSwitch.id;
	std::set<std::pair<std::string, int>> trains;
	std::set<std::pair<std::string, int>> continued;
	for (std::size_t index = 0; index < timetableSwitch.transitions.size(); ++index) {
		const SceneTimetableTransition& transition = timetableSwitch.transitions[index];
		const std::string itemPath = path + ".transitions[" + std::to_string(index) + "]";
		const std::string entry = "Transition of timetable switch " + id;
		const auto reject = [&](const std::string& message, const std::string& field, const std::string& related, const std::string& fix) {
			diagnostics.error("scene.timetable.transition", message, file, "timetable_switch", id, itemPath + field, related, fix);
		};
		const auto found = services.find(transition.serviceId);
		const SceneService* service = found == services.end() ? nullptr : found->second;
		const std::string train = transition.serviceId + "-" + std::to_string(transition.occurrence);
		if (service == nullptr)
			diagnostics.unresolved(transition.serviceId, entry, "service", "Transition refers to unknown service", file, "timetable_switch",
				id, itemPath + ".service");
		else if (!sceneSwitchReplacesService(scene, timetableSwitch, *service))
			reject("Service " + service->id + " is not a regular service that timetable variant " + timetableSwitch.timetable + " replaces",
				".service", service->id, "Choose a service that the variant replaces");
		else if (transition.occurrence <= 0 || transition.occurrence > occurrenceCounts.at(service->id))
			reject("Transition refers to an occurrence that the service does not have", ".occurrence", train, "Choose an occurrence of the service");
		else if (!(sceneServiceFirstDeparture(*service, transition.occurrence) < timetableSwitch.startSeconds))
			reject("Train " + train + " does not leave before the switch starts, so the switch suspends it", ".occurrence", train,
				"Choose a train that leaves before the start of the switch");
		else if (!trains.emplace(service->id, transition.occurrence).second)
			reject("Train " + train + " has more than one transition", "", train, "Remove the other transition of the train");
		const bool next = transition.endAtStation == kEndAtNextStation;
		if (!next && !hasId(stationIds, transition.endAtStation))
			diagnostics.unresolved(transition.endAtStation, entry, "station", "Transition refers to unknown station", file, "timetable_switch",
				id, itemPath + ".end_at_station", "Choose a station or next");
		else if (!next && service != nullptr
			&& (service->stops.empty()
				|| std::none_of(service->stops.begin() + 1, service->stops.end(),
					[&transition](const SceneStop& stop) { return stop.stationId == transition.endAtStation; })))
			reject("Station " + transition.endAtStation + " is not a stop of service " + service->id + " after its first", ".end_at_station",
				transition.endAtStation, "Choose a later stop of the service, or next");
		if (transition.continueAsServiceId.empty())
			continue;
		const auto foundVariant = services.find(transition.continueAsServiceId);
		const SceneService* variant = foundVariant == services.end() ? nullptr : foundVariant->second;
		const std::string variantTrain = transition.continueAsServiceId + "-" + std::to_string(transition.continueAsOccurrence);
		if (variant == nullptr) {
			diagnostics.unresolved(transition.continueAsServiceId, entry, "service", "Transition continues as unknown service", file,
				"timetable_switch", id, itemPath + ".continue_as.service");
			continue;
		}
		if (variant->timetable != timetableSwitch.timetable)
			reject("Service " + variant->id + " is not a service of timetable variant " + timetableSwitch.timetable, ".continue_as.service",
				variant->id, "Choose a service of the variant");
		else if (next)
			reject("A train that continues as another one needs the station where it ends, not next", ".end_at_station", train,
				"Choose the first stop of the service that it continues as");
		else if (variant->stops.empty() || variant->stops.front().stationId != transition.endAtStation)
			reject("Service " + variant->id + " does not start at " + transition.endAtStation, ".continue_as.service", variant->id,
				"Choose a service whose first stop is the station where the train ends");
		if (transition.continueAsOccurrence <= 0 || transition.continueAsOccurrence > occurrenceCounts.at(variant->id))
			reject("Transition continues as an occurrence that the service does not have", ".continue_as.occurrence", variantTrain,
				"Choose an occurrence of the service");
		else if (const double departure = sceneServiceFirstDeparture(*variant, transition.continueAsOccurrence);
			!(departure >= timetableSwitch.startSeconds && departure < timetableSwitch.endSeconds))
			reject("The switch does not run train " + variantTrain + ": its first planned departure is not in the window",
				".continue_as.occurrence", variantTrain, "Choose an occurrence that leaves from the start to the end of the switch");
		else if (!continued.emplace(variant->id, transition.continueAsOccurrence).second)
			reject("Another train already continues as train " + variantTrain, ".continue_as.occurrence", variantTrain,
				"Choose another occurrence");
	}
}

std::vector<SceneDiagnostic> validateCore(const SceneModel& scene, bool runnable,
	const SceneRunSelection& selectedOccurrences = {},
	std::optional<double> effectiveDurationOverride = std::nullopt) {
	std::vector<SceneDiagnostic> result;
	DiagnosticBuilder diagnostics{result};
	const double effectiveDurationSeconds = effectiveDurationOverride.value_or(
		scene.settings.hasDuration ? scene.settings.durationSeconds : 0.0);

	if (!scene.baseTime.empty()) {
		if (!sceneBaseTimeSeconds(scene.baseTime)) {
			diagnostics.error("scene.basetime.invalid", "Base time must be HH:MM:SS",
				"scene.json", "scene", "", "base_time", "",
				"Write the base time as HH:MM:SS, for example 08:00:00");
		}
	}
	if (scene.settings.hasDuration && (!std::isfinite(scene.settings.durationSeconds) || scene.settings.durationSeconds <= 0.0)) {
		diagnostics.error("scene.duration.invalid", "Duration must be above 0", "scene.json",
			"scene", "", "simulation_settings.duration_seconds", "",
			"Use a duration greater than 0 seconds");
	}
	if (scene.settings.hasBufferTime && scene.settings.bufferTimeSeconds < 0.0) {
		diagnostics.error("scene.buffer.invalid", "Simulation buffer time cannot be negative", "scene.json",
			"scene", "", "simulation_settings.buffer_time_seconds", "",
			"Use a buffer time of 0 or more seconds");
	}
	if (scene.settings.hasRecoveryTime && scene.settings.recoveryTimePercent < 0.0) {
		diagnostics.error("scene.recovery.invalid", "Recovery time cannot be negative", "scene.json",
			"scene", "", "simulation_settings.recovery_time_percent", "",
			"Use a recovery value of 0 or more");
	}
	if (scene.settings.passengerMaxTransfers < 0 || scene.settings.passengerMaxTransfers > kMaxPassengerMaxTransfers) {
		diagnostics.error("scene.passenger.transfers.invalid", "The passenger transfer limit must be from 0 to 10", "scene.json",
			"scene", "", "simulation_settings.passenger_max_transfers", "",
			"Use a whole number from 0 to 10");
	}
	if (scene.settings.passengerWalkingSecondsPerPlatform < 0
		|| scene.settings.passengerWalkingSecondsPerPlatform > kMaxPassengerWalkingSeconds) {
		diagnostics.error("scene.passenger.walking.invalid", "The passenger walking time per platform must be from 0 to 600 s",
			"scene.json", "scene", "", "simulation_settings.passenger_walking_seconds_per_platform", "",
			"Use a whole number of seconds from 0 to 600");
	}
	if (scene.settings.passengerLateThresholdSeconds < 0
		|| scene.settings.passengerLateThresholdSeconds > kMaxPassengerLateThresholdSeconds) {
		diagnostics.error("scene.passenger.late_threshold.invalid", "The passenger late threshold must be from 0 to 3600 s",
			"scene.json", "scene", "", "simulation_settings.passenger_late_threshold_seconds", "",
			"Use a whole number of seconds from 0 to 3600");
	}
	if (scene.settings.connectionHoldMaxSeconds < 0 || scene.settings.connectionHoldMaxSeconds > kMaxConnectionHoldMaxSeconds) {
		diagnostics.error("scene.connection_hold.invalid", "The max transfer connection time must be from 0 to 3600 s", "scene.json",
			"scene", "", "simulation_settings.connection_hold_max_s", "", "Use a whole number of seconds from 0 to 3600");
	}
	if (scene.settings.defaultTurnaroundSeconds < 0 || scene.settings.defaultTurnaroundSeconds > kMaxTurnaroundSeconds) {
		diagnostics.error("scene.turnaround.invalid", "The minimum turnaround must be from 0 to 86400 s", "scene.json", "scene", "",
			"simulation_settings.default_turnaround_seconds", "", "Use a whole number of seconds from 0 to 86400");
	}
	if (scene.settings.defaultSplitSeconds < 0 || scene.settings.defaultSplitSeconds > kMaxTurnaroundSeconds)
		diagnostics.error("scene.split.invalid", "The minimum split time must be from 0 to 86400 s", "scene.json", "scene", "",
			"simulation_settings.default_split_seconds", "", "Use a whole number of seconds from 0 to 86400");
	if (scene.settings.defaultJoinSeconds < 0 || scene.settings.defaultJoinSeconds > kMaxTurnaroundSeconds)
		diagnostics.error("scene.join.invalid", "The minimum join time must be from 0 to 86400 s", "scene.json", "scene", "",
			"simulation_settings.default_join_seconds", "", "Use a whole number of seconds from 0 to 86400");
	if (scene.settings.passengerNoRouteWaitSeconds < 0
		|| scene.settings.passengerNoRouteWaitSeconds > kMaxPassengerNoRouteWaitSeconds) {
		diagnostics.error("scene.passenger.no_route_wait.invalid", "The wait of a passenger with no train must be from 0 to 86400 s",
			"scene.json", "scene", "", "simulation_settings.passenger_no_route_wait_seconds", "",
			"Use a whole number of seconds from 0 to 86400");
	}
	if (scene.settings.passengerDemandArrivals != "even"
		&& scene.settings.passengerDemandArrivals != "random") {
		diagnostics.error("scene.passenger.demand_arrivals.invalid",
			"The demand arrivals setting must be \"even\" or \"random\"", "scene.json",
			"scene", "", "simulation_settings.passenger_demand_arrivals", "",
			"Use \"even\" or \"random\"");
	}
	if (scene.settings.passengerHistory != "on" && scene.settings.passengerHistory != "off") {
		diagnostics.error("scene.passenger.history.invalid", "The passenger history setting must be \"on\" or \"off\"", "scene.json", "scene", "",
			"simulation_settings.passenger_history", "", "Use \"on\" or \"off\"");
	}
	if (scene.settings.passengerDwellCoefficients) {
		const std::vector<double>& coefficients = *scene.settings.passengerDwellCoefficients;
		const bool valid = coefficients.size() == kPassengerDwellCoefficientCount
			&& std::all_of(coefficients.begin(), coefficients.end(),
				[](double value) { return std::isfinite(value) && value >= 0.0 && value <= kMaxPassengerDwellCoefficient; });
		if (!valid) {
			diagnostics.error("scene.passenger.dwell.coefficients.invalid",
				"The passenger dwell coefficients must be 8 numbers from 0 to 1000000", "scene.json",
				"scene", "", "simulation_settings.passenger_dwell_coefficients", "",
				"Give the 8 coefficients beta0 to beta7, each from 0 to 1000000");
		}
	}
	const auto checkThreshold = [&](const std::optional<double>& value, const char* key) {
		if (value && !(std::isfinite(*value) && *value >= 0.0 && *value <= 1.0)) {
			diagnostics.error("scene.passenger.dwell.threshold.invalid", std::string("The value of ") + key + " must be from 0 to 1",
				"scene.json", "scene", "", std::string("simulation_settings.") + key, "",
				"Use an occupancy rate from 0 to 1");
		}
	};
	checkThreshold(scene.settings.passengerPlatformCrowdingThreshold, "passenger_platform_crowding_threshold");
	checkThreshold(scene.settings.passengerOnboardCrowdingThreshold, "passenger_onboard_crowding_threshold");
	if (scene.settings.passengerCarBoardingThreshold && *scene.settings.passengerCarBoardingThreshold < 0) {
		diagnostics.error("scene.passenger.dwell.threshold.invalid", "The value of passenger_car_boarding_threshold cannot be negative",
			"scene.json", "scene", "", "simulation_settings.passenger_car_boarding_threshold", "",
			"Use a whole number of 0 or more");
	}
	// Not a number is outside every range.
	const auto outside = [](double value, double low, double high) { return !(value >= low && value <= high); };
	const auto checkWeight = [&](double value, const char* key) {
		if (outside(value, 0.0, kMaxPassengerTimeWeight)) {
			diagnostics.error("scene.passenger.route_weight.invalid", std::string("The value of ") + key + " must be from 0 to 10",
				"scene.json", "scene", "", std::string("simulation_settings.") + key, "", "Use a weight from 0 to 10");
		}
	};
	if (outside(scene.settings.passengerMassKg, 0.0, kMaxPassengerMassKg)) {
		diagnostics.error("scene.passenger.mass.invalid", "The average passenger mass must be from 0 to 200 kg", "scene.json",
			"scene", "", "simulation_settings.passenger_mass_kg", "", "Use a mass from 0 to 200 kg");
	}
	checkWeight(scene.settings.passengerInVehicleWeight, "passenger_in_vehicle_weight");
	checkWeight(scene.settings.passengerWaitingWeight, "passenger_waiting_weight");
	checkWeight(scene.settings.passengerWalkingWeight, "passenger_walking_weight");
	if (outside(scene.settings.passengerTransferPenaltySeconds, 0.0, kMaxPassengerTransferPenaltySeconds)) {
		diagnostics.error("scene.passenger.transfer_penalty.invalid", "The passenger transfer penalty must be from 0 to 3600 s",
			"scene.json", "scene", "", "simulation_settings.passenger_transfer_penalty_seconds", "",
			"Use a number of seconds from 0 to 3600");
	}
	if (outside(scene.settings.passengerCrowdingWeight, kMinPassengerCrowdingWeight, kMaxPassengerCrowdingWeight)) {
		diagnostics.error("scene.passenger.crowding_weight.invalid", "The passenger crowding weight must be from 1 to 10",
			"scene.json", "scene", "", "simulation_settings.passenger_crowding_weight", "", "Use a factor from 1 to 10");
	}
	if (outside(scene.settings.virtualCouplingDistanceM, kMinVirtualCouplingDistanceM, kMaxVirtualCouplingDistanceM)) {
		diagnostics.error("scene.virtual_coupling.distance.invalid", "The virtual coupling distance must be from 1 to 500 m",
			"scene.json", "scene", "", "simulation_settings.virtual_coupling_distance_m", "",
			"Use a distance from 1 to 500 m");
	}
	if (outside(scene.settings.virtualCouplingSpeedToleranceMs, kMinVirtualCouplingSpeedToleranceMs, kMaxVirtualCouplingSpeedToleranceMs)) {
		diagnostics.error("scene.virtual_coupling.speed_tolerance.invalid",
			"The virtual coupling speed tolerance must be from 0.01 to 10 m/s", "scene.json", "scene", "",
			"simulation_settings.virtual_coupling_speed_tolerance_ms", "", "Use a speed difference from 0.01 to 10 m/s");
	}
	if (outside(scene.settings.endOfAuthorityMarginM, kMinEndOfAuthorityMarginM, kMaxEndOfAuthorityMarginM)) {
		diagnostics.error("scene.authority.margin.invalid", "The margin of the ends of authority must be from 1 to 500 m",
			"scene.json", "scene", "", "simulation_settings.end_of_authority_margin_m", "",
			"Use a margin from 1 to 500 m");
	}
	checkSafetyMarginKind(diagnostics, scene.settings.safetyMarginKind, "scene.json", "scene", "", "simulation_settings.safety_margin_kind");
	if (outside(scene.settings.safetyMarginTimeGapSeconds, 0.0, kMaxSafetyMarginSeconds)) {
		diagnostics.error("scene.safety_margin.time_gap.invalid", "The time gap of the safety margin must be from 0 to 60 s",
			"scene.json", "scene", "", "simulation_settings.safety_margin_time_gap_seconds", "", "Use a time gap from 0 to 60 s");
	}
	if (outside(scene.settings.safetyMarginDelaySeconds, 0.0, kMaxSafetyMarginSeconds)) {
		diagnostics.error("scene.safety_margin.delay.invalid", "The delay of the safety margin must be from 0 to 60 s",
			"scene.json", "scene", "", "simulation_settings.safety_margin_delay_seconds", "", "Use a delay from 0 to 60 s");
	}
	if (outside(scene.settings.safetyMarginCommunicationDelaySeconds, 0.0, kMaxSafetyMarginSeconds)) {
		diagnostics.error("scene.safety_margin.communication_delay.invalid",
			"The communication delay of the safety margin must be from 0 to 60 s", "scene.json", "scene", "",
			"simulation_settings.safety_margin_communication_delay_seconds", "", "Use a delay from 0 to 60 s");
	}
	if (outside(scene.settings.safetyMarginControlDelaySeconds, 0.0, kMaxSafetyMarginSeconds)) {
		diagnostics.error("scene.safety_margin.control_delay.invalid", "The control delay of the safety margin must be from 0 to 60 s",
			"scene.json", "scene", "", "simulation_settings.safety_margin_control_delay_seconds", "", "Use a delay from 0 to 60 s");
	}
	if (outside(scene.settings.safetyMarginOdometerErrorM, 0.0, kMaxSafetyMarginErrorM)) {
		diagnostics.error("scene.safety_margin.odometer_error.invalid", "The odometer error of the safety margin must be from 0 to 100 m",
			"scene.json", "scene", "", "simulation_settings.safety_margin_odometer_error_m", "", "Use an error from 0 to 100 m");
	}
	if (outside(scene.settings.safetyMarginOdometerErrorShare, 0.0, 1.0)) {
		diagnostics.error("scene.safety_margin.odometer_error_share.invalid",
			"The share of the distance in the odometer error of the safety margin must be from 0 to 1", "scene.json", "scene", "",
			"simulation_settings.safety_margin_odometer_error_share", "", "Use a share from 0 to 1");
	}
	if (outside(scene.settings.safetyMarginGnssErrorM, 0.0, kMaxSafetyMarginErrorM)) {
		diagnostics.error("scene.safety_margin.gnss_error.invalid", "The GNSS error of the safety margin must be from 0 to 100 m",
			"scene.json", "scene", "", "simulation_settings.safety_margin_gnss_error_m", "", "Use an error from 0 to 100 m");
	}
	if (outside(scene.settings.dwellControlMinSeconds, kMinDwellControlSeconds, kMaxDwellControlSeconds)) {
		diagnostics.error("scene.dwell_control.min.invalid", "The dwell control minimum dwell must be from 0 to 3600 s",
			"scene.json", "scene", "", "simulation_settings.dwell_control_min_s", "",
			"Use a minimum dwell from 0 to 3600 s");
	}
	if (outside(scene.settings.dwellControlMaxHoldSeconds, kMinDwellControlSeconds, kMaxDwellControlSeconds)) {
		diagnostics.error("scene.dwell_control.max_hold.invalid", "The dwell control maximum hold must be from 0 to 3600 s",
			"scene.json", "scene", "", "simulation_settings.dwell_control_max_hold_s", "",
			"Use a maximum hold from 0 to 3600 s");
	}
	if (outside(scene.settings.dwellControlHeadwayFraction, 0.0, 1.0)) {
		diagnostics.error("scene.dwell_control.headway_fraction.invalid", "The dwell control headway fraction must be from 0 to 1",
			"scene.json", "scene", "", "simulation_settings.dwell_control_headway_fraction", "",
			"Use a fraction from 0 to 1");
	}
	if (outside(scene.settings.dwellControlLateThresholdSeconds, kMinDwellControlSeconds, kMaxDwellControlSeconds)) {
		diagnostics.error("scene.dwell_control.late_threshold.invalid", "The dwell control late threshold must be from 0 to 3600 s",
			"scene.json", "scene", "", "simulation_settings.dwell_control_late_threshold_s", "",
			"Use a late threshold from 0 to 3600 s");
	}

	const auto errorCount = [&result]() {
		return std::count_if(result.begin(), result.end(), [](const SceneDiagnostic& diagnostic) {
			return diagnostic.severity == SceneSeverity::Error;
		});
	};
	const auto errorsBeforeInfrastructure = errorCount();
	std::unordered_set<std::string> trackIds;
	collectIds(scene.tracks, "infrastructure.json", "track", "tracks", diagnostics, trackIds);
	std::unordered_set<std::string> nodeIds;
	collectIds(scene.nodes, "infrastructure.json", "node", "nodes", diagnostics, nodeIds);
	std::unordered_set<std::string> arcIds;
	collectIds(scene.arcs, "infrastructure.json", "arc", "arcs", diagnostics, arcIds);
	std::unordered_set<std::string> blockIds;
	collectIds(scene.blocks, "infrastructure.json", "block", "blocks", diagnostics, blockIds);
	std::unordered_set<std::string> connectionIds;
	collectIds(scene.connections, "infrastructure.json", "connection", "connections", diagnostics,
		connectionIds);
	std::unordered_map<std::string, const SceneNode*> nodesById;
	for (const auto& node : scene.nodes)
		if (!node.id.empty())
			nodesById.emplace(node.id, &node);

	for (std::size_t index = 0; index < scene.nodes.size(); ++index) {
		const SceneNode& node = scene.nodes[index];
		const std::string path = "nodes[" + std::to_string(index) + "]";
		if (!std::isfinite(node.xKm))
			diagnostics.error("scene.node.coordinate.invalid", "Node X must be a number",
				"infrastructure.json", "node", node.id, path + ".x_km");
		if (!std::isfinite(node.yKm))
			diagnostics.error("scene.node.coordinate.invalid", "Node Y must be a number",
				"infrastructure.json", "node", node.id, path + ".y_km");
		if (!hasId(trackIds, node.trackId))
			diagnostics.unresolved(node.trackId, "Node " + node.id, "track", "Node refers to unknown track",
				"infrastructure.json", "node", node.id, path + ".track",
				"Add track " + node.trackId + " or reference an existing track");
	}
	for (std::size_t index = 0; index < scene.arcs.size(); ++index) {
		const SceneArc& arc = scene.arcs[index];
		const std::string path = "arcs[" + std::to_string(index) + "]";
		if (!std::isfinite(arc.curvatureRadiusM) || arc.curvatureRadiusM < 0.0)
			diagnostics.error("scene.arc.curvature.invalid",
				"Arc curvature radius must be 0 or more", "infrastructure.json", "arc", arc.id,
				path + ".curvature_radius_m");
		if (!std::isfinite(arc.gradientPercent))
			diagnostics.error("scene.arc.gradient.invalid", "Arc gradient must be a number",
				"infrastructure.json", "arc", arc.id, path + ".gradient_percent");
		if (!std::isfinite(arc.speedLimitMs) || arc.speedLimitMs <= 0.0)
			diagnostics.error("scene.arc.speed.invalid", "Arc speed limit must be above 0",
				"infrastructure.json", "arc", arc.id, path + ".speed_limit_ms");
		if (!hasId(trackIds, arc.trackId))
			diagnostics.unresolved(arc.trackId, "Arc " + arc.id, "track", "Arc refers to unknown track",
				"infrastructure.json", "arc", arc.id, path + ".track");
		if (!hasId(nodeIds, arc.fromNodeId))
			diagnostics.unresolved(arc.fromNodeId, "Arc " + arc.id, "start node", "Arc refers to unknown start node",
				"infrastructure.json", "arc", arc.id, path + ".from");
		if (!hasId(nodeIds, arc.toNodeId))
			diagnostics.unresolved(arc.toNodeId, "Arc " + arc.id, "end node", "Arc refers to unknown end node",
				"infrastructure.json", "arc", arc.id, path + ".to");
		if (!arc.fromNodeId.empty() && arc.fromNodeId == arc.toNodeId)
			diagnostics.error("scene.topology.loop", "Arc cannot connect a node to itself", "infrastructure.json",
				"arc", arc.id, path + ".to", arc.fromNodeId);
		if (hasId(trackIds, arc.trackId)) {
			const auto from = nodesById.find(arc.fromNodeId);
			if (from != nodesById.end() && from->second->trackId != arc.trackId)
				diagnostics.error("scene.topology.track", "Arc start node belongs to another track",
					"infrastructure.json", "arc", arc.id, path + ".from", from->second->trackId,
					"Move the node to track " + arc.trackId + " or fix the arc track");
			const auto to = nodesById.find(arc.toNodeId);
			if (to != nodesById.end() && to->second->trackId != arc.trackId)
				diagnostics.error("scene.topology.track", "Arc end node belongs to another track",
					"infrastructure.json", "arc", arc.id, path + ".to", to->second->trackId,
					"Move the node to track " + arc.trackId + " or fix the arc track");
		}
	}
	for (std::size_t index = 0; index < scene.blocks.size(); ++index) {
		const SceneBlock& block = scene.blocks[index];
		const std::string path = "blocks[" + std::to_string(index) + "]";
		if (block.id.find('/') != std::string::npos)
			diagnostics.error("scene.id.reserved",
				"Block ID cannot contain '/'",
				"infrastructure.json", "block", block.id, path + ".id", "/",
				"Rename the block without '/' characters");
		if (!std::isfinite(block.lengthKm) || block.lengthKm <= 0.0)
			diagnostics.error("scene.block.length.invalid", "Block length must be above 0",
				"infrastructure.json", "block", block.id, path + ".length_km");
		if (!hasId(trackIds, block.trackId))
			diagnostics.error("scene.ref.unresolved", "Block refers to unknown track", "infrastructure.json",
				"block", block.id, path + ".track", block.trackId);
	}
	for (std::size_t index = 0; index < scene.connections.size(); ++index) {
		const SceneConnection& connection = scene.connections[index];
		const std::string path = "connections[" + std::to_string(index) + "]";
		if (connection.hasSpeedLimit
			&& (!std::isfinite(connection.speedLimitMs) || connection.speedLimitMs <= 0.0))
			diagnostics.error("scene.connection.speed.invalid",
				"Connection speed limit must be above 0",
				"infrastructure.json", "connection", connection.id, path + ".speed_limit_ms");
		if (!hasId(nodeIds, connection.fromNodeId))
			diagnostics.unresolved(connection.fromNodeId, "Connection " + connection.id, "start node",
				"Connection refers to unknown start node", "infrastructure.json", "connection", connection.id,
				path + ".from");
		if (!hasId(nodeIds, connection.toNodeId))
			diagnostics.unresolved(connection.toNodeId, "Connection " + connection.id, "end node",
				"Connection refers to unknown end node", "infrastructure.json", "connection", connection.id,
				path + ".to");
	}

	const bool topologyIdsUnique = idsAreUnique(scene.tracks) && idsAreUnique(scene.nodes)
		&& idsAreUnique(scene.arcs);
	std::unordered_map<std::string, std::string> arcPaths;
	for (std::size_t index = 0; index < scene.arcs.size(); ++index)
		if (!scene.arcs[index].id.empty())
			arcPaths.emplace(scene.arcs[index].id, "arcs[" + std::to_string(index) + "]");
	std::unordered_map<std::string, std::vector<const SceneNode*>> nativeChainNodes;
	for (std::size_t trackIndex = 0; trackIndex < scene.tracks.size(); ++trackIndex) {
		const SceneTrack& track = scene.tracks[trackIndex];
		if (track.id.empty())
			continue;
		const std::string trackPath = "tracks[" + std::to_string(trackIndex) + "]";
		std::vector<const SceneNode*> nodes;
		std::vector<const SceneArc*> arcs;
		std::size_t blockCount = 0;
		for (const auto& node : scene.nodes)
			if (node.trackId == track.id)
				nodes.push_back(&node);
		for (const auto& arc : scene.arcs)
			if (arc.trackId == track.id)
				arcs.push_back(&arc);
		for (const auto& block : scene.blocks)
			if (block.trackId == track.id)
				++blockCount;
		if (nodes.size() < 2)
			diagnostics.error("scene.topology.nodes.missing", "Track must have at least two nodes",
				"infrastructure.json", "track", track.id, trackPath + ".nodes", track.id);
		if (arcs.empty())
			diagnostics.error("scene.topology.arcs.missing", "Track must have at least one arc",
				"infrastructure.json", "track", track.id, trackPath + ".arcs", track.id,
				"Add an arc between the track nodes");
		if (blockCount == 0)
			diagnostics.error("scene.topology.blocks.missing", "Track must have at least one block",
				"infrastructure.json", "track", track.id, trackPath + ".blocks", track.id);
		if (!topologyIdsUnique || nodes.size() < 2 || arcs.empty())
			continue;

		bool chainResolvable = true;
		for (const auto* node : nodes)
			if (!std::isfinite(node->xKm) || !std::isfinite(node->yKm))
				chainResolvable = false;
		for (const auto* arc : arcs) {
			const auto from = nodesById.find(arc->fromNodeId);
			const auto to = nodesById.find(arc->toNodeId);
			if (from == nodesById.end() || to == nodesById.end()
				|| from->second->trackId != track.id || to->second->trackId != track.id)
				chainResolvable = false;
		}
		if (!chainResolvable)
			continue;

		std::unordered_map<std::string, std::vector<const SceneArc*>> outgoing;
		std::unordered_map<std::string, int> incoming;
		for (const auto* node : nodes)
			incoming[node->id] = 0;
		for (const auto* arc : arcs) {
			outgoing[arc->fromNodeId].push_back(arc);
			++incoming[arc->toNodeId];
		}
		std::vector<const SceneNode*> starts;
		bool ambiguous = false;
		for (const auto* node : nodes) {
			if (outgoing[node->id].size() > 1) {
				diagnostics.error("scene.topology.ambiguous",
					"Track has multiple outgoing arcs from a node", "infrastructure.json", "track", track.id,
					trackPath + ".nodes", node->id, "Keep at most one outgoing arc per node");
				ambiguous = true;
			}
			if (incoming[node->id] > 1) {
				diagnostics.error("scene.topology.ambiguous",
					"Track has multiple incoming arcs to a node", "infrastructure.json", "track", track.id,
					trackPath + ".nodes", node->id, "Keep at most one incoming arc per node");
				ambiguous = true;
			}
			if (incoming[node->id] == 0)
				starts.push_back(node);
		}
		if (starts.size() != 1) {
			diagnostics.error("scene.topology.disconnected", "Track must have exactly one first node",
				"infrastructure.json", "track", track.id, trackPath + ".nodes",
				std::to_string(starts.size()),
				"Link each node of the track to the next by one arc, using every node and arc once");
			if (starts.empty() && !ambiguous) {
				const SceneNode* cycleNode = nodes.front();
				std::unordered_set<std::string> cycleNodes;
				while (cycleNode && cycleNodes.insert(cycleNode->id).second) {
					const auto next = outgoing.find(cycleNode->id);
					if (next == outgoing.end() || next->second.empty()) {
						cycleNode = nullptr;
						break;
					}
					cycleNode = nodesById[next->second.front()->toNodeId];
				}
				if (cycleNode)
					diagnostics.error("scene.topology.loop", "Track chain revisits a node", "infrastructure.json",
						"track", track.id, trackPath + ".nodes", cycleNode->id);
			}
			continue;
		}
		if (ambiguous)
			continue;

		std::unordered_set<std::string> visitedNodes;
		std::unordered_set<std::string> visitedArcs;
		std::vector<const SceneNode*> chainNodes;
		std::vector<const SceneArc*> chainArcs;
		const SceneNode* current = starts.front();
		while (current) {
			if (!visitedNodes.insert(current->id).second) {
				diagnostics.error("scene.topology.loop", "Track chain revisits a node", "infrastructure.json",
					"track", track.id, trackPath + ".nodes", current->id);
				break;
			}
			chainNodes.push_back(current);
			const auto next = outgoing.find(current->id);
			if (next == outgoing.end() || next->second.empty())
				break;
			const SceneArc* arc = next->second.front();
			if (!visitedArcs.insert(arc->id).second) {
				diagnostics.error("scene.topology.loop", "Track chain revisits an arc", "infrastructure.json",
					"arc", arc->id, arcPaths[arc->id]);
				break;
			}
			chainArcs.push_back(arc);
			const SceneNode* following = nodesById[arc->toNodeId];
			if (visitedNodes.count(following->id) > 0) {
				diagnostics.error("scene.topology.loop", "Track chain revisits a node", "infrastructure.json",
					"arc", arc->id, arcPaths[arc->id] + ".to", following->id);
				break;
			}
			if (following->xKm + kNativeCoordinateTolerance < current->xKm)
				diagnostics.error("scene.topology.order",
					"X goes down from " + valueText(current->xKm) + " km at node " + current->id + " to "
						+ valueText(following->xKm) + " km at node " + following->id + " on arc " + arc->id
						+ " of track " + track.id,
					"infrastructure.json", "arc", arc->id, arcPaths[arc->id] + ".to", current->id,
					"X (km) is the distance along the track, not a map coordinate. Give the nodes X values that do not go down along the arcs");
			current = following;
		}
		if (visitedArcs.size() != arcs.size() || visitedNodes.size() != nodes.size())
			diagnostics.error("scene.topology.disconnected",
				"Arcs and nodes of the track do not form one line", "infrastructure.json", "track",
				track.id, trackPath + ".arcs", track.id,
				"Link each node of the track to the next by one arc, using every node and arc once");
		else {
			nativeChainNodes.emplace(track.id, std::move(chainNodes));
		}
	}
	const bool infrastructureUsableForRuntimeChecks = !scene.tracks.empty()
		&& errorCount() == errorsBeforeInfrastructure
		&& nativeChainNodes.size() == scene.tracks.size();
	const SceneSectionInventory sectionInventory = buildSceneSectionInventory(scene);
	const SceneSectionLabels sectionLabels = sceneSectionLabels(sectionInventory);
	const bool hasLegacyImport = std::any_of(scene.importReport.begin(), scene.importReport.end(),
		[](const SceneImportReportRow& row) { return row.category == "legacy_root"; });

	std::unordered_set<std::string> stationIds;
	std::unordered_map<std::string, const SceneStation*> stations;
	std::unordered_map<std::string, std::string> platformOwnerByNode;
	for (std::size_t index = 0; index < scene.stations.size(); ++index) {
		const SceneStation& station = scene.stations[index];
		const std::string path = "stations[" + std::to_string(index) + "]";
		if (station.id.empty()) {
			diagnostics.error("scene.id.empty", "Station ID must not be empty", "stations.json", "station",
				station.id, path + ".id", "");
		} else if (!stationIds.insert(station.id).second) {
			diagnostics.error("scene.id.duplicate", "Duplicate station ID", "stations.json", "station",
				station.id, path + ".id", station.id);
		}
		rejectFieldSeparators(diagnostics, station.id, "stations.json", "station", path + ".id");
		if (station.id == kEndAtNextStation)
			diagnostics.error("scene.id.reserved", "Station ID next is reserved", "stations.json", "station", station.id, path + ".id",
				station.id, "Rename the station: next names the next station of a train in a breakdown that ends its run");
		if (!station.id.empty())
			stations[station.id] = &station;
		if (station.hasPosition && !std::isfinite(station.positionKm))
			diagnostics.error("scene.station.position.invalid", "Station position must be a number", "stations.json",
				"station", station.id, path + ".position_km", "", "Enter the position in kilometres");
		if (station.hasMinimumDwell && (station.minimumDwellSeconds < 0 || station.minimumDwellSeconds > kMaxStationMinimumDwellSeconds))
			diagnostics.error("scene.station.minimum_dwell.invalid",
				"Minimum dwell must be from 0 to " + std::to_string(kMaxStationMinimumDwellSeconds) + " s", "stations.json", "station",
				station.id, path + ".minimum_dwell_seconds", "",
				"Use a whole number of seconds from 0 to " + std::to_string(kMaxStationMinimumDwellSeconds));
		if (std::any_of(station.minimumDwellReason.begin(), station.minimumDwellReason.end(),
				[](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; }))
			diagnostics.error("scene.station.minimum_dwell.reason", "Minimum dwell reason must not hold a tab, a line break or another control character",
				"stations.json", "station", station.id, path + ".minimum_dwell_reason", "", "Write the reason on one line");
		if (station.hasArea
			&& !(std::isfinite(station.areaStartKm) && std::isfinite(station.areaEndKm) && station.areaStartKm < station.areaEndKm))
			diagnostics.error("scene.station.area.invalid", "Station area must start before it ends", "stations.json",
				"station", station.id, path + ".area_start_km", "", "Enter the start and the end of the area in kilometres, start first");
		if (!station.hasPosition && station.platforms.empty())
			diagnostics.error("scene.station.anchor.missing", "Station has no position and no platform",
				"stations.json", "station", station.id, path, "", "Set a position or add a bound platform");
		std::unordered_set<std::string> platformIds;
		for (std::size_t platformIndex = 0; platformIndex < station.platforms.size(); ++platformIndex) {
			const ScenePlatform& platform = station.platforms[platformIndex];
			const std::string platformPath = path + ".platforms[" + std::to_string(platformIndex) + "]";
			rejectFieldSeparators(diagnostics, platform.id, "stations.json", "platform", platformPath + ".id");
			if (platform.id.empty())
				diagnostics.error("scene.id.empty", "Platform ID must not be empty", "stations.json", "platform",
					platform.id, platformPath + ".id", "");
			else if (!platformIds.insert(platform.id).second)
				diagnostics.error("scene.id.duplicate", "Duplicate platform ID on station", "stations.json",
					"platform", platform.id, platformPath + ".id", station.id);
			if (platform.hasLength && (!std::isfinite(platform.lengthM) || platform.lengthM <= 0.0))
				diagnostics.error("scene.platform.length.invalid",
					"Platform length must be above 0", "stations.json", "platform",
					platform.id, platformPath + ".length_m", "",
					"Use a platform length greater than 0 metres");
			if (platform.hasWidth && (!std::isfinite(platform.widthM) || platform.widthM <= 0.0))
				diagnostics.error("scene.platform.width.invalid",
					"Platform width must be above 0", "stations.json", "platform",
					platform.id, platformPath + ".width_m", "",
					"Use a platform width greater than 0 metres");
			const double effectiveLength = platform.hasLength ? platform.lengthM : kDefaultPlatformLengthM;
			const double effectiveWidth = platform.hasWidth ? platform.widthM : kDefaultPlatformWidthM;
			const double capacity = scenePlatformCapacity(effectiveLength, effectiveWidth);
			if (std::isfinite(effectiveLength) && effectiveLength > 0.0
				&& std::isfinite(effectiveWidth) && effectiveWidth > 0.0
				&& (!std::isfinite(capacity) || capacity < 1.0
					|| capacity > static_cast<double>(std::numeric_limits<int>::max())))
				diagnostics.error("scene.platform.capacity.invalid",
					"Platform length and width give a passenger capacity below 1 or above 2147483647",
					"stations.json", "platform", platform.id, platformPath);
			if (platform.nodeIds.empty())
				diagnostics.error("scene.platform.nodes.none", "Platform has no bound nodes", "stations.json",
					"platform", platform.id, platformPath + ".nodes", "", "Bind the platform to at least one node");
			for (std::size_t nodeIndex = 0; nodeIndex < platform.nodeIds.size(); ++nodeIndex) {
				const std::string& nodeId = platform.nodeIds[nodeIndex];
				if (!hasId(nodeIds, nodeId)) {
					diagnostics.error("scene.ref.unresolved", "Platform refers to unknown node", "stations.json",
						"platform", platform.id, platformPath + ".nodes[" + std::to_string(nodeIndex) + "]",
						nodeId);
				} else if (!station.id.empty() && !platform.id.empty()) {
					const std::string owner = station.id + "\n" + platform.id;
					const auto inserted = platformOwnerByNode.emplace(nodeId, owner);
					if (!inserted.second && inserted.first->second != owner)
						diagnostics.error("scene.platform.node.conflict",
							"Node is bound to more than one station/platform", "stations.json", "platform",
							platform.id, platformPath + ".nodes[" + std::to_string(nodeIndex) + "]",
							nodeId, "Keep one station/platform assignment for each node");
				}
			}
		}
	}

	std::unordered_set<std::string> signalIds;
	collectIds(scene.signals, "signalling.json", "signal", "signals", diagnostics, signalIds);
	for (std::size_t signalIndex = 0; signalIndex < scene.signals.size(); ++signalIndex) {
		const SceneSignal& signal = scene.signals[signalIndex];
		const std::string bindingPath = "signals[" + std::to_string(signalIndex) + "].protected_section";
		bool targeted = false;
		for (const auto& scenario : scene.scenarios)
			for (const auto& incident : scenario.incidents)
				if (incident.type == IncidentType::SignalFailure && incident.target == signal.id)
					targeted = true;
		if (signal.protectedSection.empty()) {
			if (targeted)
				diagnostics.error("scene.signal.binding.missing",
					"Signal failure targets a signal without a protected section",
					"signalling.json", "signal", signal.id, bindingPath, signal.id,
					"Choose the protected section of the signal");
			else
				diagnostics.warning("scene.signal.binding.missing",
					"Signal has no protected section yet", "signalling.json", "signal", signal.id,
					bindingPath, signal.id,
					"Choose the protected section of the signal");
		} else if (sectionInventory.resolve(signal.protectedSection) == nullptr) {
			diagnostics.error("scene.signal.binding.unresolved",
				"The protected section of the signal does not exist",
				"signalling.json", "signal", signal.id, bindingPath, signal.protectedSection,
				"Choose another protected section");
		}
	}
	std::unordered_set<std::string> signallingAreaIds;
	collectIds(scene.signallingAreas, "signalling.json", "signalling area", "signalling_areas",
		diagnostics, signallingAreaIds, "", false);
	for (std::size_t index = 0; index < scene.signallingAreas.size(); ++index) {
		const SceneSignallingArea& area = scene.signallingAreas[index];
		const std::string path = "signalling_areas[" + std::to_string(index) + "]";
		const std::string name = areaName(scene, index);
		const bool knownTrack = hasId(trackIds, area.trackId);
		if (!std::isfinite(area.startKm) || !std::isfinite(area.endKm)
			|| !(area.startKm < area.endKm))
			diagnostics.error("scene.signalling_area.range",
				"Signalling area " + name + " starts at " + coordinateText(area.startKm) + " km and ends at "
					+ coordinateText(area.endKm) + " km, but its start must be below its end ("
					+ blockExtentText(sectionInventory, knownTrack ? area.trackId : "") + ")",
				"signalling.json", "signalling_area", area.id, path, area.id);
		// An area whose system is not chosen holds kSignallingLevelUnset.
		if (area.level == kSignallingLevelUnset)
			diagnostics.error("scene.signalling_area.level",
				"Signalling area " + name + " has no signalling system",
				"signalling.json", "signalling_area", area.id, path + ".level", area.trackId,
				"Choose a signalling system (level 0 to 5) for the area in Infrastructure > Signalling areas");
		else if (!isValidSignallingLevel(area.level))
			diagnostics.error("scene.signalling_area.level",
				"Signalling area " + name + " has level " + std::to_string(area.level)
					+ ", which is not a signalling system",
				"signalling.json", "signalling_area", area.id, path + ".level", area.trackId,
				"Choose a signalling system (level 0 to 5)");
		if (!area.trackId.empty() && !knownTrack) {
			std::vector<std::string> trackNames;
			for (const SceneTrack& track : scene.tracks)
				trackNames.push_back(track.id);
			diagnostics.error("scene.ref.unresolved",
				"Signalling area " + name + " refers to unknown track " + area.trackId + ". Tracks of the network: "
					+ (trackNames.empty() ? "none" : namedItems(trackNames)) + ". "
					+ capitalized(blockExtentText(sectionInventory, "")),
				"signalling.json", "signalling_area", area.id, path + ".track", area.trackId,
				"Add the track or leave track blank for a network-wide area");
		}
	}
	std::unordered_set<std::string> routeIds;
	collectIds(scene.routes, "signalling.json", "route", "routes", diagnostics, routeIds);
	for (std::size_t index = 0; index < scene.routes.size(); ++index) {
		const SceneRoute& route = scene.routes[index];
		const std::string path = "routes[" + std::to_string(index) + "]";
		if (route.blocks.empty()) {
			diagnostics.error("scene.route.empty", "Route has no sections", "signalling.json", "route", route.id,
				path + ".blocks", "", "Choose its sections from the section catalog");
		}
		std::vector<const SceneSectionDescriptor*> routeSections;
		routeSections.reserve(route.blocks.size());
		for (const auto& token : route.blocks) {
			const SceneSectionDescriptor* section = sectionInventory.resolve(token);
			if (section == nullptr) {
				diagnostics.error("scene.ref.unresolved", "Route refers to an unknown section",
					"signalling.json", "route", route.id, path + ".blocks", token,
					"Choose a block or a switch section from the section catalog");
			} else {
				routeSections.push_back(section);
			}
		}
		if (routeSections.size() == route.blocks.size() && routeSections.size() > 1) {
			bool forward = false;
			bool reverse = false;
			bool directionReported = false;
			std::string firstForwardTransition;
			std::string firstReverseTransition;
			// The same transitions as the message names them, with the label of each section.
			std::string firstForwardText;
			std::string firstReverseText;
			for (std::size_t sectionIndex = 1; sectionIndex < routeSections.size(); ++sectionIndex) {
				const SceneSectionTransition sectionTransition = classifySceneSectionTransition(scene,
					*routeSections[sectionIndex - 1], *routeSections[sectionIndex]);
				const bool joinsForward = sectionTransition.joinsForward;
				const bool joinsReverse = sectionTransition.joinsReverse;
				const std::string transition = route.blocks[sectionIndex - 1] + " -> "
					+ route.blocks[sectionIndex];
				const std::string transitionText = sectionText(sectionLabels, route.blocks[sectionIndex - 1]) + " -> "
					+ sectionText(sectionLabels, route.blocks[sectionIndex]);
				if (joinsForward) {
					forward = true;
					if (firstForwardTransition.empty()) {
						firstForwardTransition = transition;
						firstForwardText = transitionText;
					}
				}
				if (joinsReverse) {
					reverse = true;
					if (firstReverseTransition.empty()) {
						firstReverseTransition = transition;
						firstReverseText = transitionText;
					}
				}
				if (!directionReported && forward && reverse) {
					diagnostics.error("scene.route.direction",
						"Route changes direction between " + firstForwardText + " and " + firstReverseText,
						"signalling.json", "route", route.id, path + ".blocks",
						"forward: " + firstForwardTransition + "; reverse: " + firstReverseTransition,
						"Keep each connected route segment in one forward or one reverse order");
					directionReported = true;
				}
				if (joinsForward || joinsReverse)
					continue;
				if (sectionTransition.regionJump && hasLegacyImport) {
					forward = false;
					reverse = false;
					firstForwardTransition.clear();
					firstReverseTransition.clear();
					firstForwardText.clear();
					firstReverseText.clear();
					diagnostics.warning("scene.route.region_jump",
						"Route jumps between two parts of the network that no connection joins",
						"signalling.json", "route", route.id,
						path + ".blocks[" + std::to_string(sectionIndex) + "]", transition,
						"Add a connection if these sections belong to one network");
					continue;
				}
				diagnostics.error("scene.route.disconnected", "Adjacent route sections are disconnected",
					"signalling.json", "route", route.id,
					path + ".blocks[" + std::to_string(sectionIndex) + "]", transition,
					"Choose sections that join, or add the missing connection");
			}
		}
		// A route marked reversed has to list its sections in reverse order.
		if (route.reversed && routeSections.size() == route.blocks.size()
			&& sceneRouteDirection(scene, routeSections) > 0) {
			diagnostics.error("scene.route.direction",
				"Route " + route.id + " is marked reversed but its sections do not run in reverse order",
				"signalling.json", "route", route.id, path + ".reversed", "",
				"List the sections in reverse order or remove reversed");
		}
		if (!blockIds.empty()) {
			for (std::size_t blockIndex = 0; blockIndex < route.blocks.size(); ++blockIndex) {
				const std::string blockPath = path + ".blocks[" + std::to_string(blockIndex) + "]";
				if (hasId(blockIds, route.blocks[blockIndex]))
					continue;
				for (const auto& component : routeComponents(route.blocks[blockIndex])) {
					if (!hasId(blockIds, component)) {
						diagnostics.error("scene.ref.unresolved", "Route refers to unknown block",
							"signalling.json", "route", route.id, blockPath, component,
							"Add block " + component + " or fix the route");
					}
				}
			}
		}
	}
	auto blockReferenceKnown = [&](const std::string& reference) {
		return sectionInventory.resolve(reference) != nullptr;
	};
	for (std::size_t index = 0; index < scene.blockDependencies.size(); ++index) {
		const SceneBlockDependency& dependency = scene.blockDependencies[index];
		const std::string path = "block_dependencies[" + std::to_string(index) + "]";
		const std::string entry = "Block dependency " + std::to_string(index + 1);
		if (!blockReferenceKnown(dependency.block))
			diagnostics.unresolved(dependency.block, entry, "block", "Block dependency refers to an unknown section",
				"signalling.json", "block_dependency", dependency.block, path + ".block");
		if (!blockReferenceKnown(dependency.dependsOn))
			diagnostics.unresolved(dependency.dependsOn, entry, "section it depends on",
				"Block dependency depends on an unknown section", "signalling.json", "block_dependency", dependency.block,
				path + ".depends_on");
	}
	for (std::size_t index = 0; index < scene.singleTrackRestrictions.size(); ++index) {
		const SceneSingleTrackRestriction& restriction = scene.singleTrackRestrictions[index];
		const std::string path = "single_track_restrictions[" + std::to_string(index) + "]";
		struct Role {
			const char* key;
			const char* what;
			const std::string* block;
		};
		const std::array<Role, 4> roles = {{
			{"start_block", "start section", &restriction.startBlock},
			{"end_block", "end section", &restriction.endBlock},
			{"protected_start_block", "protected start section", &restriction.protectedStartBlock},
			{"protected_end_block", "protected end section", &restriction.protectedEndBlock},
		}};
		for (const Role& role : roles) {
			if (!blockReferenceKnown(*role.block))
				diagnostics.unresolved(*role.block, "Single-track restriction " + std::to_string(index + 1), role.what,
					"Single-track restriction refers to an unknown section", "signalling.json", "single_track_restriction",
					*role.block, path + "." + role.key);
		}
	}
	for (std::size_t index = 0; index < scene.stationBoundaries.size(); ++index) {
		const SceneStationBoundary& boundary = scene.stationBoundaries[index];
		const std::string path = "station_boundaries[" + std::to_string(index) + "]";
		if (!blockReferenceKnown(boundary.entranceBlock))
			diagnostics.unresolved(boundary.entranceBlock, "Station boundary " + std::to_string(index + 1),
				"entrance section", "Station boundary refers to an unknown entrance section", "signalling.json",
				"station_boundary", boundary.entranceBlock, path + ".entrance_block");
		if (boundary.hasExitBlock && !blockReferenceKnown(boundary.exitBlock))
			diagnostics.error("scene.ref.unresolved", "Station boundary refers to an unknown exit section",
				"signalling.json", "station_boundary", boundary.exitBlock,
				path + ".exit_block", boundary.exitBlock);
	}

	std::unordered_set<std::string> trainUnitIds;
	collectIds(scene.trainUnits, "rolling_stock.json", "train unit", "train_units", diagnostics,
		trainUnitIds, "rolling stock unit");
	for (std::size_t index = 0; index < scene.trainUnits.size(); ++index) {
		const SceneTrainUnit& unit = scene.trainUnits[index];
		const std::string path = "train_units[" + std::to_string(index) + "]";
		if (unit.tractionCurve.empty()) {
			diagnostics.error("scene.train.traction.empty", "Rolling stock unit has no traction data",
				"rolling_stock.json", "train_unit", unit.id, path + ".traction_curve", "",
				"Add at least one traction curve row");
		}
		if (unit.hasPassengerCapacity && (unit.passengerCapacity < 0 || unit.passengerCapacity > kMaxPassengerCapacity))
			diagnostics.error("scene.train.capacity",
				"Passenger capacity must be from 0 to " + std::to_string(kMaxPassengerCapacity), "rolling_stock.json",
				"train_unit", unit.id, path + ".passenger_capacity");
		if (runnable && !unit.hasPhysical) {
			diagnostics.error("scene.train.physical.missing", "Rolling stock unit has no physical values",
				"rolling_stock.json", "train_unit", unit.id, path + ".physical", "",
				"Add its physical values or link a parameter file");
		}
		if (unit.hasPhysical) {
			for (const SceneTrainPhysicalField& field : kSceneTrainPhysicalFields)
				warnImplausibleTrainValue(diagnostics, unit, field.key, unit.physical.*field.member, field.range,
					path + ".physical." + field.key);
			if (const std::optional<double>& emergency = unit.physical.emergency_deceleration_ms2) {
				if (!(*emergency >= unit.physical.max_deceleration_ms2))
					diagnostics.error("scene.train.emergency_deceleration",
						"The emergency deceleration of a rolling stock unit cannot be below its maximum deceleration", "rolling_stock.json",
						"train_unit", unit.id, path + ".physical.emergency_deceleration_ms2", "",
						"Use at least the maximum deceleration, or leave it out");
				else
					warnImplausibleTrainValue(diagnostics, unit, "emergency_deceleration_ms2", *emergency, kEmergencyDecelerationRange,
						path + ".physical.emergency_deceleration_ms2");
			}
			const double controlDelay = unit.physical.control_delay_seconds.value_or(0.0);
			if (!(controlDelay >= 0.0 && controlDelay <= kMaxSafetyMarginSeconds))
				diagnostics.error("scene.train.control_delay", "The control delay of a rolling stock unit must be from 0 to 60 s",
					"rolling_stock.json", "train_unit", unit.id, path + ".physical.control_delay_seconds", "", "Use a delay from 0 to 60 s");
		}
		for (std::size_t rowIndex = 0; rowIndex < unit.tractionCurve.size(); ++rowIndex) {
			const auto& row = unit.tractionCurve[rowIndex];
			const std::string rowPath = path + ".traction_curve[" + std::to_string(rowIndex) + "]";
			for (std::size_t column = 0; column < row.size(); ++column)
				warnImplausibleTrainValue(diagnostics, unit, kSceneTractionColumns[column].key, row[column],
					kSceneTractionColumns[column].range, rowPath + "[" + std::to_string(column) + "]");
			if (!(row[0] < row[1])) {
				diagnostics.error("scene.train.traction.interval",
					"Traction curve lower speed must be below upper speed", "rolling_stock.json",
					"train_unit", unit.id, rowPath);
			}
			if (rowIndex > 0) {
				const auto& previous = unit.tractionCurve[rowIndex - 1];
				if (row[0] < previous[0]) {
					diagnostics.error("scene.train.traction.order",
						"Traction curve rows are not in ascending speed order", "rolling_stock.json",
						"train_unit", unit.id, rowPath, "", "Order rows by increasing lower speed");
				} else if (row[0] < previous[1]) {
					diagnostics.error("scene.train.traction.overlap", "Traction curve intervals overlap",
						"rolling_stock.json", "train_unit", unit.id, rowPath, "",
						"Start each row at or above the upper speed of the row before");
				}
			}
		}
	}

	std::unordered_set<std::string> compositionIds;
	collectIds(scene.compositions, "rolling_stock.json", "composition", "compositions", diagnostics,
		compositionIds);
	for (std::size_t index = 0; index < scene.compositions.size(); ++index) {
		const SceneComposition& composition = scene.compositions[index];
		const std::string path = "compositions[" + std::to_string(index) + "]";
		if (composition.units.empty()) {
			diagnostics.error("scene.composition.empty", "Composition has no units", "rolling_stock.json",
				"composition", composition.id, path + ".units", "",
				"Add at least one rolling stock unit");
		}
		for (std::size_t unitIndex = 0; unitIndex < composition.units.size(); ++unitIndex) {
			if (!hasId(trainUnitIds, composition.units[unitIndex]))
				diagnostics.error("scene.ref.unresolved", "Composition refers to unknown rolling stock unit",
					"rolling_stock.json", "composition", composition.id,
					path + ".units[" + std::to_string(unitIndex) + "]", composition.units[unitIndex]);
		}
		// A composition takes the sum of the capacities of its units only when each unit gives one.
		std::size_t withCapacity = 0;
		for (const std::string& unitId : composition.units) {
			const auto unit = std::find_if(scene.trainUnits.begin(), scene.trainUnits.end(),
				[&unitId](const SceneTrainUnit& candidate) { return candidate.id == unitId; });
			if (unit != scene.trainUnits.end() && unit->hasPassengerCapacity)
				++withCapacity;
		}
		if (withCapacity > 0 && withCapacity < composition.units.size())
			diagnostics.warning("scene.composition.capacity.partial",
				"Only some units of the composition have a passenger capacity, so its trains use the default capacity",
				"rolling_stock.json", "composition", composition.id, path + ".units", "",
				"Give every unit of the composition a passenger capacity");
	}

	std::unordered_set<std::string> serviceIds;
	std::unordered_map<std::string, const SceneService*> services;
	std::unordered_map<std::string, int> serviceOccurrences;
	collectIds(scene.services, "services.json", "service", "services", diagnostics, serviceIds);
	std::unordered_set<std::string> timetableIds;
	collectIds(scene.timetables, "services.json", "timetable_variant", "timetables", diagnostics, timetableIds, "timetable variant");
	// A misspelt service would leave its trains, and every train that follows them, uncoupled without a word.
	for (std::size_t index = 0; index < scene.settings.virtualCouplingServices.size(); ++index) {
		const std::string& id = scene.settings.virtualCouplingServices[index];
		if (!hasId(serviceIds, id))
			diagnostics.error("scene.virtual_coupling.service.unknown", "Virtual coupling lists unknown service " + id, "scene.json",
				"scene", "", "simulation_settings.virtual_coupling_services[" + std::to_string(index) + "]", id,
				"Add service " + id + " or remove it from the services that couple");
	}
	// A misspelt service or station would leave its trains or its calls without dwell control, without a word.
	const auto checkDwellControlIds = [&diagnostics](const std::vector<std::string>& ids, const std::unordered_set<std::string>& known,
										  const char* code, const std::string& kind) {
		for (std::size_t index = 0; index < ids.size(); ++index)
			if (!hasId(known, ids[index]))
				diagnostics.error(code, "Dwell control lists unknown " + kind + " " + ids[index], "scene.json", "scene", "",
					"simulation_settings.dwell_control_" + kind + "s[" + std::to_string(index) + "]", ids[index],
					"Add " + kind + " " + ids[index] + " or remove it from the " + kind + "s of dwell control");
	};
	checkDwellControlIds(scene.settings.dwellControlServices, serviceIds, "scene.dwell_control.service.unknown", "service");
	checkDwellControlIds(scene.settings.dwellControlStations, stationIds, "scene.dwell_control.station.unknown", "station");
	// A misspelt exception would give that service the minimum dwell without a word.
	for (std::size_t index = 0; index < scene.stations.size(); ++index) {
		const SceneStation& station = scene.stations[index];
		for (std::size_t item = 0; item < station.minimumDwellExceptServices.size(); ++item) {
			const std::string& id = station.minimumDwellExceptServices[item];
			if (!hasId(serviceIds, id))
				diagnostics.error("scene.station.minimum_dwell.service", "Minimum dwell exception names unknown service " + id,
					"stations.json", "station", station.id,
					"stations[" + std::to_string(index) + "].minimum_dwell_except_services[" + std::to_string(item) + "]", id,
					"Add service " + id + " or remove it from the exceptions");
		}
	}
	for (std::size_t index = 0; index < scene.services.size(); ++index) {
		const SceneService& service = scene.services[index];
		services.emplace(service.id, &service);
		const std::string path = "services[" + service.id + "]";
		if (service.standby && !std::any_of(scene.scenarios.begin(), scene.scenarios.end(), [&service](const SceneScenario& scenario) {
				return std::any_of(scenario.measures.begin(), scenario.measures.end(), [&service](const SceneMeasure& measure) {
					return measure.type == MeasureType::ShortTurn && measure.returnServiceId == service.id;
				});
			}))
			diagnostics.warning("scene.service.standby.unused", "Standby service " + service.id + " never runs: no short turn continues as it",
				"services.json", "service", service.id, path + ".standby");
		if (sceneServiceIsVariant(service) && !hasId(timetableIds, service.timetable))
			diagnostics.unresolved(service.timetable, "Service " + service.id, "timetable variant",
				"Service refers to unknown timetable variant", "services.json", "service", service.id, path + ".timetable",
				"Add timetable variant " + service.timetable + " or put the service in another timetable");
		if (!hasId(compositionIds, service.composition))
			diagnostics.unresolved(service.composition, "Service " + service.id, "composition",
				"Service refers to unknown composition", "services.json", "service", service.id, path + ".composition");
		if (!hasId(routeIds, service.route))
			diagnostics.unresolved(service.route, "Service " + service.id, "route", "Service refers to unknown route",
				"services.json", "service", service.id, path + ".route");
		if (!service.visualizationColor.empty() && !sceneParseVisualizationColor(service.visualizationColor))
			diagnostics.warning("scene.service.color.invalid",
				"Colour must be #RRGGBB. The default colour is used.",
				"services.json", "service", service.id, path + ".visualization_color",
				service.visualizationColor, "Use a colour such as #3C8DD2 or remove the value");
		if (!std::isfinite(service.performancePercent) || service.performancePercent < 1.0
			|| service.performancePercent > 100.0)
			diagnostics.error("scene.performance.invalid", "Performance must be from 1 to 100 percent",
				"services.json", "service", service.id, path + ".performance_percent");
		if (service.hasMaximumSpeed
			&& (!std::isfinite(service.maximumSpeedKmh) || service.maximumSpeedKmh <= 0.0))
			diagnostics.error("scene.speed.invalid", "Maximum speed must be above 0",
				"services.json", "service", service.id, path + ".maximum_speed_kmh", "",
				"Use a positive maximum speed in km/h");
		if (service.hasRepeat && (!std::isfinite(service.headwaySeconds) || service.headwaySeconds <= 0.0))
			diagnostics.error("scene.repeat.invalid", "Repeat interval must be above 0", "services.json", "service",
				service.id, path + ".repeat.headway_seconds", "",
				"Use an interval greater than 0 seconds");
		if (service.hasRepeatCount && !service.hasRepeat)
			diagnostics.error("scene.repeat.count.invalid", "Repeat count needs a repeat interval",
				"services.json", "service", service.id, path + ".repeat.count");
		if (service.hasRepeat && service.hasRepeatCount && service.repeatCount <= 0)
			diagnostics.error("scene.repeat.count.invalid", "Repeat count must be a whole number above 0",
				"services.json", "service", service.id, path + ".repeat.count");
		if (service.hasOperatingCodeStep && !service.hasRepeat)
			diagnostics.error("scene.repeat.step.invalid", "Code step needs a repeat interval",
				"services.json", "service", service.id, path + ".repeat.operating_code_step");
		if (service.hasRepeat && service.hasOperatingCodeStep
			&& sceneServiceOccurrenceOperatingCode(service, 1).empty())
			diagnostics.error("scene.repeat.step.invalid",
				"Code step must not be 0, and the operating code must be a whole number",
				"services.json", "service", service.id, path + ".repeat.operating_code_step");
		const int occurrences = sceneServiceOccurrenceCount(service, effectiveDurationSeconds);
		if (service.hasRepeat && service.hasOperatingCodeStep
			&& !sceneServiceOccurrenceOperatingCode(service, 1).empty()
			&& sceneServiceOccurrenceOperatingCode(service, occurrences).empty())
			diagnostics.error("scene.repeat.step.invalid",
				"Code step makes the operating codes of the later occurrences too large",
				"services.json", "service", service.id, path + ".repeat.operating_code_step", "",
				"Use a smaller operating code, code step or repeat count");
		serviceOccurrences[service.id] = occurrences;
		if (service.hasEntryTime && (!std::isfinite(service.entryTimeSeconds) || service.entryTimeSeconds < 0.0))
			diagnostics.error("scene.time.entry.invalid", "Entry time must be 0 or more",
				"services.json", "service", service.id, path + ".entry_time_seconds");
		// A standby service starts at its first stop whatever its entry time, so the planned times need not follow that.
		bool hasPreviousEvent = !service.standby && service.hasEntryTime && std::isfinite(service.entryTimeSeconds);
		double previousEvent = service.entryTimeSeconds;
		const SceneRoute* serviceRoute = nullptr;
		for (const auto& candidate : scene.routes)
			if (candidate.id == service.route) {
				serviceRoute = &candidate;
				break;
			}
		const SceneRouteTraversal routeTraversal = serviceRoute
			? buildSceneRouteTraversal(scene, *serviceRoute, sectionInventory)
			: SceneRouteTraversal();
		const std::vector<SceneStopResolution> stopResolutions =
			resolveSceneServiceStops(scene, service, routeTraversal);
		for (std::size_t stopIndex = 0; stopIndex < service.stops.size(); ++stopIndex) {
			const SceneStop& stop = service.stops[stopIndex];
			const std::string stopPath = path + ".stops[" + std::to_string(stopIndex) + "]";
			auto station = stations.find(stop.stationId);
			if (station == stations.end()) {
				diagnostics.error("scene.ref.unresolved", "Stop refers to unknown station", "services.json",
					"service", service.id, stopPath + ".station", stop.stationId);
			} else if (!stop.platformId.empty()) {
				const ScenePlatform* selectedPlatform = nullptr;
				for (const auto& platform : station->second->platforms) {
					if (platform.id == stop.platformId) {
						selectedPlatform = &platform;
						break;
					}
				}
				if (selectedPlatform == nullptr) {
					diagnostics.error("scene.ref.platform", "Stop refers to platform not on station",
						"services.json", "service", service.id, stopPath + ".platform", stop.platformId);
				}
			}
			if (stopIndex < stopResolutions.size()) {
				const SceneStopResolution& resolution = stopResolutions[stopIndex];
				switch (resolution.status) {
					case SceneStopResolutionStatus::AmbiguousPlatform:
						diagnostics.error("scene.ref.platform.route",
							"Stop has no platform and the route reaches more than one here",
							"services.json", "service", service.id, stopPath + ".platform", "",
							"Choose one of the reachable platforms: "
								+ (resolution.candidatePlatformIds.empty() ? std::string("(none)")
																		   : resolution.candidatePlatformIds.front()));
						break;
					case SceneStopResolutionStatus::OutOfOrder:
						diagnostics.error("scene.ref.stop.order",
							"The route passes this station before the previous stop",
							"services.json", "service", service.id, stopPath + ".station", stop.stationId,
							"Move the stop or change the route");
						break;
					case SceneStopResolutionStatus::OffRouteContext:
						if (stop.platformId.empty())
							diagnostics.warning("scene.stop.off_route.context",
								"Stop is not on the route, so the train does not stop there",
								"services.json", "service", service.id, stopPath + ".station", stop.stationId,
								"Choose a station on the route");
						else
							diagnostics.error("scene.ref.platform.route",
								"The route does not use this platform after the previous stop",
								"services.json", "service", service.id, stopPath + ".platform", stop.platformId,
								"Choose a platform that the route reaches after the previous stop");
						break;
					case SceneStopResolutionStatus::InvalidPlatform:
						if (!stop.platformId.empty())
							diagnostics.error("scene.ref.platform.route",
								"The route does not use this platform",
								"services.json", "service", service.id, stopPath + ".platform", stop.platformId,
								"Choose one of the reachable platforms");
						break;
					case SceneStopResolutionStatus::UnresolvedRoute:
						if (serviceRoute != nullptr)
							diagnostics.error("scene.ref.stop.route",
								"The route cannot be followed, so the stop cannot be placed",
								"services.json", "service", service.id, stopPath + ".station", stop.stationId,
								"Fix the route first");
						break;
					case SceneStopResolutionStatus::UnknownStation:
					case SceneStopResolutionStatus::Resolved:
						break;
				}
			}
			if (stop.hasPlannedArrival && stop.hasPlannedDeparture
				&& stop.plannedDepartureSeconds < stop.plannedArrivalSeconds) {
				diagnostics.error("scene.time.invalid", "Departure before arrival", "services.json",
					"service", service.id, stopPath + ".planned_departure_seconds");
			}
			const bool context = stopIndex < stopResolutions.size()
				&& stopResolutions[stopIndex].status == SceneStopResolutionStatus::OffRouteContext
				&& stop.platformId.empty();
			const auto checkEvent = [&](bool present, double seconds, const char* field) {
				if (!present) return;
				if (!std::isfinite(seconds) || (!context && seconds < 0.0)) {
					diagnostics.error("scene.time.invalid", "Planned time must be 0 or more",
						"services.json", "service", service.id, stopPath + field);
					return;
				}
				if (context) return;
				if (hasPreviousEvent && seconds < previousEvent)
					diagnostics.error("scene.time.order", "Planned time is before the entry time or an earlier stop",
						"services.json", "service", service.id, stopPath + field, "",
						"Keep the times in route order, at or after the entry time");
				previousEvent = hasPreviousEvent ? std::max(previousEvent, seconds) : seconds;
				hasPreviousEvent = true;
			};
			checkEvent(stop.hasPlannedArrival, stop.plannedArrivalSeconds, ".planned_arrival_seconds");
			checkEvent(stop.hasPlannedDeparture, stop.plannedDepartureSeconds, ".planned_departure_seconds");
			if (!stop.hasPlannedDeparture && stopIndex + 1 < service.stops.size()) {
				diagnostics.warning("scene.time.departure.missing",
					"Intermediate stop has no planned departure", "services.json", "service", service.id,
					stopPath + ".planned_departure_seconds");
			}
			if (!std::isfinite(stop.dwellSeconds) || stop.dwellSeconds < 0.0)
				diagnostics.error("scene.dwell.invalid", "Minimum dwell must be 0 or more", "services.json", "service",
					service.id, stopPath + ".dwell_seconds", "",
					"Use a dwell time of 0 or more seconds");
			if (stop.hasPlannedArrival && stop.hasPlannedDeparture
				&& stop.dwellSeconds > stop.plannedDepartureSeconds - stop.plannedArrivalSeconds) {
				diagnostics.warning("scene.dwell.exceeds_window",
					"Minimum dwell is longer than the time from arrival to departure", "services.json", "service", service.id,
					stopPath + ".dwell_seconds");
			}
			// The planned stop: from the planned arrival to the planned departure, or the dwell of the stop before a planned
			// departure without an arrival. The timetable is input, so a shorter plan is only warned about.
			const int stationMinimum = station == stations.end() ? 0 : sceneStationMinimumDwellSeconds(*station->second, service.id);
			const double plannedStop = stop.hasPlannedArrival ? stop.plannedDepartureSeconds - stop.plannedArrivalSeconds : stop.dwellSeconds;
			if (!context && stop.hasPlannedDeparture && plannedStop < stationMinimum)
				diagnostics.warning("scene.station.minimum_dwell.late",
					"The planned stop is shorter than the minimum dwell of station " + stop.stationId + " ("
						+ std::to_string(stationMinimum) + " s), so the train leaves late there",
					"services.json", "service", service.id, stopPath + ".planned_departure_seconds", stop.stationId,
					"Plan the stop for at least the minimum dwell of the station");
		}
	}

	// A variant replaces services of the regular timetable. Replacing a service of a variant would chain variants, and a misspelt
	// service would keep running beside the variant.
	for (std::size_t index = 0; index < scene.timetables.size(); ++index) {
		const SceneTimetableVariant& variant = scene.timetables[index];
		for (std::size_t item = 0; item < variant.replaces.size(); ++item) {
			const std::string& id = variant.replaces[item];
			const std::string path = "timetables[" + std::to_string(index) + "].replaces[" + std::to_string(item) + "]";
			const auto replaced = services.find(id);
			if (replaced == services.end())
				diagnostics.error("scene.timetable.replaces", "Timetable variant " + variant.id + " replaces unknown service " + id,
					"services.json", "timetable_variant", variant.id, path, id, "Add service " + id + " or remove it from the services that the variant replaces");
			else if (sceneServiceIsVariant(*replaced->second))
				diagnostics.error("scene.timetable.replaces",
					"Timetable variant " + variant.id + " cannot replace service " + id + " of timetable variant " + replaced->second->timetable,
					"services.json", "timetable_variant", variant.id, path, id, "Name only services of the regular timetable");
		}
	}

	validateRollingStockConnections(scene, services, serviceOccurrences, stationIds, sectionInventory, effectiveDurationSeconds, diagnostics);
	validateTransferConnections(scene, services, serviceOccurrences, stationIds, diagnostics);

	std::unordered_set<std::string> scenarioIds;
	std::unordered_set<std::string> incidentIds;
	std::unordered_set<std::string> measureIds;
	std::unordered_set<std::string> timetableSwitchIds;
	for (std::size_t scenarioIndex = 0; scenarioIndex < scene.scenarios.size(); ++scenarioIndex) {
		const SceneScenario& scenario = scene.scenarios[scenarioIndex];
		const std::string scenarioPath = "scenarios[" + std::to_string(scenarioIndex) + "]";
		if (!scenarioIds.insert(scenario.id).second)
			diagnostics.error("scene.id.duplicate", "Duplicate scenario ID", "scenarios.json", "scenario",
				scenario.id, scenarioPath + ".id", scenario.id);
		if (scenario.signallingLevel && !isValidSignallingLevel(*scenario.signallingLevel))
			diagnostics.error("scene.scenario.signalling_level",
				"Scenario " + scenario.id + " has level " + std::to_string(*scenario.signallingLevel) + ", which is not a signalling system",
				"scenarios.json", "scenario", scenario.id, scenarioPath + ".signalling_level", "",
				"Choose a signalling system (level 0 to 5), or leave the level of the signalling areas");
		else if (scenario.signallingLevel && scene.signallingAreas.empty())
			diagnostics.warning("scene.scenario.signalling_level.unused",
				"The signalling level of scenario " + scenario.id + " has no effect: the case has no signalling area", "scenarios.json", "scenario",
				scenario.id, scenarioPath + ".signalling_level", "", "In Signalling > Signalling System choose a system for the network");
		if (!scenario.safetyMarginKind.empty())
			checkSafetyMarginKind(diagnostics, scenario.safetyMarginKind, "scenarios.json", "scenario", scenario.id,
				scenarioPath + ".safety_margin_kind");
		for (std::size_t incidentIndex = 0; incidentIndex < scenario.incidents.size(); ++incidentIndex) {
			const SceneIncident& incident = scenario.incidents[incidentIndex];
			const std::string path = scenarioPath + ".incidents[" + std::to_string(incidentIndex) + "]";
			const bool hasOccurrence = incident.hasOccurrence || incident.occurrence != 1;
			const bool hasReducedSpeed = incident.hasReducedSpeed || incident.reducedSpeedKmh != 0.0;
			const bool hasEnd = incident.hasEndSeconds || incident.endSeconds != 0.0;
			if (incident.type == IncidentType::SpeedRestriction) {
				if (!incident.maxSpeedKmh || !std::isfinite(*incident.maxSpeedKmh) || *incident.maxSpeedKmh <= 0.0)
					diagnostics.error("scene.incident.speed", "A speed restriction needs a maximum speed above 0",
						"scenarios.json", "incident", incident.id, path + ".max_speed_kmh", "", "Give max_speed_kmh in km/h");
			} else if (incident.maxSpeedKmh) {
				diagnostics.error("scene.incident.fields", "Only a speed restriction has a maximum speed",
					"scenarios.json", "incident", incident.id, path + ".max_speed_kmh", "", "Remove max_speed_kmh");
			}
			const bool hasClosureFields = !incident.sections.empty() || !incident.fromNodeId.empty() || !incident.toNodeId.empty();
			if (!incidentIds.insert(incident.id).second)
				diagnostics.error("scene.id.duplicate", "Duplicate incident ID", "scenarios.json", "incident",
					incident.id, path + ".id", incident.id);
			if (incident.type == IncidentType::SignalFailure) {
				const bool signalTarget = hasId(signalIds, incident.target);
				const SceneSectionDescriptor* directSection = sectionInventory.resolve(incident.target);
				if (signalTarget && directSection != nullptr) {
					diagnostics.error("scene.ref.ambiguous",
						"Signal failure target matches both a signal and a section",
						"scenarios.json", "incident", incident.id, path + ".target", incident.target,
						"Rename the signal or the section so that the target names one of them");
				} else if (signalTarget) {
					const auto signal = std::find_if(scene.signals.begin(), scene.signals.end(),
						[&incident](const SceneSignal& candidate) { return candidate.id == incident.target; });
					if (signal == scene.signals.end() || signal->protectedSection.empty()
						|| sectionInventory.resolve(signal->protectedSection) == nullptr)
						diagnostics.error("scene.signal.binding.unresolved",
							"Signal failure needs a signal with a protected section",
							"scenarios.json", "incident", incident.id, path + ".target", incident.target,
							"Choose the protected section of the signal first");
				} else if (directSection == nullptr) {
					diagnostics.unresolved(incident.target, "Incident " + incident.id, "target",
						"Signal failure refers to unknown signal or block", "scenarios.json", "incident", incident.id,
						path + ".target");
				}
				if (hasClosureFields)
					diagnostics.error("scene.incident.fields", "A signal failure cannot have track closure sections or nodes",
						"scenarios.json", "incident", incident.id, path);
			} else if (incident.type == IncidentType::TrainBreakdown) {
				if (!hasId(serviceIds, incident.target))
					diagnostics.unresolved(incident.target, "Incident " + incident.id, "target",
						"Train breakdown refers to unknown service", "scenarios.json", "incident", incident.id,
						path + ".target");
				if (hasOccurrence) {
					if (incident.occurrence <= 0)
						diagnostics.error("scene.occurrence.invalid", "Breakdown occurrence must be positive",
							"scenarios.json", "incident", incident.id, path + ".occurrence");
					else if (hasId(serviceIds, incident.target)
						&& incident.occurrence > serviceOccurrences[incident.target])
						diagnostics.error("scene.occurrence.invalid", "Breakdown refers to an occurrence that the service does not have",
							"scenarios.json", "incident", incident.id, path + ".occurrence",
							incident.target + "-" + std::to_string(incident.occurrence));
				}
				if (hasReducedSpeed
					&& (!std::isfinite(incident.reducedSpeedKmh) || incident.reducedSpeedKmh <= 0.0))
					diagnostics.error("scene.incident.speed", "Reduced speed must be above 0",
						"scenarios.json", "incident", incident.id, path + ".reduced_speed_kmh");
				const bool endsRun = !incident.endAtStation.empty();
				if (!hasReducedSpeed && !hasEnd && !endsRun)
					diagnostics.error("scene.incident.window", "A breakdown without a reduced speed needs an end time",
						"scenarios.json", "incident", incident.id, path + ".end_seconds", "",
						"Give it an end time, a reduced speed or a station where the train ends its run");
				if (endsRun && incident.terminateAtDestination)
					diagnostics.error("scene.incident.fields", "A breakdown cannot end the run of the train both at a station and at its destination",
						"scenarios.json", "incident", incident.id, path + ".end_at_station", incident.endAtStation,
						"Remove end_at_station or terminate_at_destination");
				if (endsRun && incident.endAtStation != kEndAtNextStation) {
					const auto service = services.find(incident.target);
					if (!hasId(stationIds, incident.endAtStation))
						diagnostics.unresolved(incident.endAtStation, "Incident " + incident.id, "end_at_station",
							"Breakdown ends the run at an unknown station", "scenarios.json", "incident", incident.id,
							path + ".end_at_station");
					else if (service != services.end()
						&& std::none_of(service->second->stops.begin(), service->second->stops.end(),
							[&incident](const SceneStop& stop) { return stop.stationId == incident.endAtStation; }))
						diagnostics.error("scene.incident.station", "Breakdown station is not a stop of the service", "scenarios.json",
							"incident", incident.id, path + ".end_at_station", incident.endAtStation,
							"Choose a stop of the service, or next for the next station where the train calls");
				}
				if (hasClosureFields)
					diagnostics.error("scene.incident.fields", "A train breakdown cannot have track closure sections or nodes",
						"scenarios.json", "incident", incident.id, path);
			} else if (isTrackIncident(incident.type)) {
				const bool closure = incident.type == IncidentType::TrackClosure;
				const std::string kind = closure ? "Track closure" : "Speed restriction";
				if (!incident.target.empty() || hasOccurrence || hasReducedSpeed || incident.terminateAtDestination
					|| !incident.endAtStation.empty())
					diagnostics.error("scene.incident.fields",
						"A " + std::string(closure ? "track closure" : "speed restriction") + " cannot have a target, an occurrence, a reduced speed, a stop at the destination or an end of the run of a train",
						"scenarios.json", "incident", incident.id, path);
				const SceneTrackClosureResolution resolution = resolveTrackClosureSections(scene, sectionInventory, incident);
				switch (resolution.status) {
					case SceneTrackClosureStatus::Resolved:
						break;
					case SceneTrackClosureStatus::Empty:
						diagnostics.error("scene.incident.sections.empty",
							kind + " must name at least one section or two nodes",
							"scenarios.json", "incident", incident.id, path + ".sections", "",
							"Add one or more sections, or choose From node and To node");
						break;
					case SceneTrackClosureStatus::MixedScope:
						diagnostics.error("scene.incident.fields",
							kind + " cannot have both sections and nodes",
							"scenarios.json", "incident", incident.id, path, "",
							"Use either sections or from_node and to_node");
						break;
					case SceneTrackClosureStatus::UnknownSection:
						diagnostics.error("scene.ref.unresolved",
							kind + " refers to unknown section",
							"scenarios.json", "incident", incident.id,
							path + ".sections[" + std::to_string(resolution.failedIndex) + "]",
							resolution.failedReference, "Choose an existing section");
						break;
					case SceneTrackClosureStatus::AmbiguousSection:
						diagnostics.error("scene.ref.ambiguous",
							kind + " section reference matches more than one section",
							"scenarios.json", "incident", incident.id,
							path + ".sections[" + std::to_string(resolution.failedIndex) + "]",
							resolution.failedReference, "Use the full runtime section ID");
						break;
					case SceneTrackClosureStatus::UnknownFromNode:
						diagnostics.unresolved(incident.fromNodeId, "Incident " + incident.id, "start node",
							kind + " refers to unknown start node", "scenarios.json", "incident", incident.id,
							path + ".from_node");
						break;
					case SceneTrackClosureStatus::UnknownToNode:
						diagnostics.unresolved(incident.toNodeId, "Incident " + incident.id, "end node",
							kind + " refers to unknown end node", "scenarios.json", "incident", incident.id,
							path + ".to_node");
						break;
					case SceneTrackClosureStatus::SameNode:
						diagnostics.error("scene.incident.path.missing",
							kind + " start and end nodes must differ",
							"scenarios.json", "incident", incident.id, path + ".to_node", incident.toNodeId,
							"Choose two different nodes");
						break;
					case SceneTrackClosureStatus::MissingPath:
						diagnostics.error("scene.incident.path.missing",
							"No directed track path connects the start and end nodes of the " + std::string(closure ? "closure" : "speed restriction"),
							"scenarios.json", "incident", incident.id, path + ".to_node", incident.toNodeId,
							"Choose two nodes along one connected track path, or list the sections directly");
						break;
					case SceneTrackClosureStatus::AmbiguousPath:
						diagnostics.error("scene.incident.path.ambiguous",
							"More than one track path connects the start and end nodes of the " + std::string(closure ? "closure" : "speed restriction"),
							"scenarios.json", "incident", incident.id, path + ".to_node", incident.toNodeId,
							"Choose closer nodes on one track, or list the sections directly");
						break;
					case SceneTrackClosureStatus::NoSectionsOnPath:
						diagnostics.error("scene.incident.sections.empty",
							"The track between the start and end nodes covers no block section",
							"scenarios.json", "incident", incident.id, path + ".to_node", incident.toNodeId,
							"Add blocks covering the track or choose other nodes");
						break;
				}
			}
			if (!std::isfinite(incident.startSeconds) || incident.startSeconds < 0.0)
				diagnostics.error("scene.incident.window", "Incident start must be 0 or more",
					"scenarios.json", "incident", incident.id, path + ".start_seconds");
			if (incident.type == IncidentType::SignalFailure) {
				if (hasOccurrence || hasReducedSpeed || incident.terminateAtDestination || !incident.endAtStation.empty())
					diagnostics.error("scene.incident.fields", "A signal failure cannot have an occurrence, a reduced speed or an end of the run of a train",
						"scenarios.json", "incident", incident.id, path);
				if (!hasEnd || !std::isfinite(incident.endSeconds)
					|| incident.endSeconds <= incident.startSeconds)
					diagnostics.error("scene.incident.window", "Signal failure needs an end after its start",
						"scenarios.json", "incident", incident.id, path + ".end_seconds");
			} else if (isTrackIncident(incident.type)) {
				if (!hasEnd || !std::isfinite(incident.endSeconds)
					|| incident.endSeconds <= incident.startSeconds)
					diagnostics.error("scene.incident.window",
						std::string(incident.type == IncidentType::TrackClosure ? "Track closure" : "Speed restriction") + " needs an end after its start",
						"scenarios.json", "incident", incident.id, path + ".end_seconds");
				if (incident.type == IncidentType::SpeedRestriction && scene.settings.hasDuration && std::isfinite(scene.settings.durationSeconds)
					&& incident.startSeconds >= scene.settings.durationSeconds)
					diagnostics.error("scene.incident.window", "Speed restriction does not start before the end of the run",
						"scenarios.json", "incident", incident.id, path + ".start_seconds", "", "Use a start before the duration of the run");
			} else if (hasEnd && (!std::isfinite(incident.endSeconds) || incident.endSeconds <= incident.startSeconds)) {
				diagnostics.error("scene.incident.window", "Incident end must be after its start",
					"scenarios.json", "incident", incident.id, path + ".end_seconds");
			}
		}
		std::unordered_map<std::string, std::unordered_map<int, double>> entranceDelayValues;
		for (std::size_t delayIndex = 0; delayIndex < scenario.entranceDelays.size(); ++delayIndex) {
			const SceneEntranceDelay& delay = scenario.entranceDelays[delayIndex];
			const std::string path = scenarioPath + ".entrance_delays[" + std::to_string(delayIndex) + "]";
			const std::string entry = "Entrance delay " + std::to_string(delayIndex + 1);
			bool valid = true;
			const auto service = services.find(delay.serviceId);
			if (service == services.end()) {
				diagnostics.unresolved(delay.serviceId, entry, "service", "Entrance delay refers to unknown service",
					"scenarios.json", "entrance_delay", delay.serviceId, path + ".service");
				valid = false;
			}
			if (!hasId(stationIds, delay.stationId)) {
				diagnostics.unresolved(delay.stationId, entry, "station", "Entrance delay refers to unknown station",
					"scenarios.json", "entrance_delay", delay.serviceId, path + ".station");
				valid = false;
			} else if (service != services.end()) {
				const auto stop = std::find_if(service->second->stops.begin(), service->second->stops.end(),
					[&delay](const SceneStop& candidate) { return candidate.stationId == delay.stationId; });
				if (stop == service->second->stops.end()) {
					diagnostics.error("scene.entrance.station",
						"Entrance delay station is not a stop of the service", "scenarios.json",
						"entrance_delay", delay.serviceId, path + ".station", delay.stationId,
						"Choose a stop of the service");
					valid = false;
				} else if (!stop->hasPlannedDeparture) {
					diagnostics.error("scene.entrance.timetable",
						"Entrance delay needs a planned departure at its stop", "scenarios.json",
						"entrance_delay", delay.serviceId, path + ".station", delay.stationId,
						"Choose a stop with a planned departure or add its departure time");
					valid = false;
				}
			}
			if (delay.occurrence <= 0) {
				diagnostics.error("scene.occurrence.invalid", "Entrance delay occurrence must be positive",
					"scenarios.json", "entrance_delay", delay.serviceId, path + ".occurrence");
				valid = false;
			} else if (service != services.end()
				&& delay.occurrence > serviceOccurrences[delay.serviceId]) {
				diagnostics.error("scene.entrance.occurrence.out_of_horizon",
					"Entrance delay refers to an occurrence that the service does not have",
					"scenarios.json", "entrance_delay", delay.serviceId, path + ".occurrence",
					delay.serviceId + "-" + std::to_string(delay.occurrence),
					"Choose an occurrence of the service");
				valid = false;
			}
			if (!std::isfinite(delay.delaySeconds) || delay.delaySeconds < 0.0) {
				diagnostics.error("scene.delay.invalid", "Entrance delay must be 0 or more",
					"scenarios.json", "entrance_delay", delay.serviceId, path + ".delay_seconds", "",
					"Use a delay of 0 or more seconds");
				valid = false;
			}
			if (valid) {
				auto& occurrenceValues = entranceDelayValues[delay.serviceId];
				const auto previous = occurrenceValues.find(delay.occurrence);
				if (previous != occurrenceValues.end() && previous->second != delay.delaySeconds) {
					diagnostics.error("scene.entrance.conflict",
						"Entrance delays of one occurrence differ", "scenarios.json",
						"entrance_delay", delay.serviceId, path + ".delay_seconds",
						delay.serviceId + "-" + std::to_string(delay.occurrence),
						"Give every entrance delay of the occurrence the same value");
				} else {
					occurrenceValues.emplace(delay.occurrence, delay.delaySeconds);
				}
			}
		}
		for (std::size_t measureIndex = 0; measureIndex < scenario.measures.size(); ++measureIndex) {
			const SceneMeasure& measure = scenario.measures[measureIndex];
			const std::string path = scenarioPath + ".measures[" + std::to_string(measureIndex) + "]";
			const std::string entry = "Measure " + measure.id;
			if (!measureIds.insert(measure.id).second)
				diagnostics.error("scene.id.duplicate", "Duplicate measure ID", "scenarios.json", "measure", measure.id,
					path + ".id", measure.id);
			const auto service = services.find(measure.serviceId);
			if (service == services.end())
				diagnostics.unresolved(measure.serviceId, entry, "service", "Measure refers to unknown service", "scenarios.json",
					"measure", measure.id, path + ".service");
			const bool shortTurn = measure.type == MeasureType::ShortTurn;
			if (shortTurn && !measure.hasOccurrence)
				diagnostics.error("scene.occurrence.invalid", "A short turn names one occurrence of the service", "scenarios.json", "measure",
					measure.id, path + ".occurrence", "", "Choose the occurrence of the train that turns");
			if (measure.hasOccurrence || measure.occurrence != 1) {
				if (measure.occurrence <= 0)
					diagnostics.error("scene.occurrence.invalid", "Measure occurrence must be positive", "scenarios.json", "measure",
						measure.id, path + ".occurrence");
				else if (service != services.end() && measure.occurrence > serviceOccurrences[measure.serviceId])
					diagnostics.error("scene.occurrence.invalid", "Measure refers to an occurrence that the service does not have",
						"scenarios.json", "measure", measure.id, path + ".occurrence",
						measure.serviceId + "-" + std::to_string(measure.occurrence), "Choose an occurrence of the service");
			}
			const std::string stationPath = path + (shortTurn ? ".station" : ".from_station");
			if (!measure.fromStationId.empty() || shortTurn) {
				if (!hasId(stationIds, measure.fromStationId)) {
					diagnostics.unresolved(measure.fromStationId, entry, "station", "Measure refers to unknown station",
						"scenarios.json", "measure", measure.id, stationPath);
				} else if (service != services.end()
					&& std::none_of(service->second->stops.begin(), service->second->stops.end(),
						[&measure](const SceneStop& stop) { return stop.stationId == measure.fromStationId; })) {
					diagnostics.error("scene.measure.station", "Measure station is not a stop of the service", "scenarios.json",
						"measure", measure.id, stationPath, measure.fromStationId, "Choose a stop of the service");
				}
			}
			if (shortTurn)
				validateShortTurn(measure, path, service != services.end() ? service->second : nullptr, services, serviceOccurrences, diagnostics);
			if (measure.type == MeasureType::HoldConnection)
				diagnostics.error("scene.measure.type", std::string("A scenario cannot hold the measure type ") + measureTypeName(measure.type),
					"scenarios.json", "measure", measure.id, path + ".type", measureTypeName(measure.type), "Use cancel_service or short_turn");
			if (!std::isfinite(measure.timeSeconds) || measure.timeSeconds < 0.0)
				diagnostics.error("scene.measure.time", "Measure time must be 0 or more", "scenarios.json", "measure", measure.id,
					path + ".time_seconds");
			else if (scene.settings.hasDuration && std::isfinite(scene.settings.durationSeconds)
				&& measure.timeSeconds >= scene.settings.durationSeconds)
				diagnostics.error("scene.measure.time", "Measure time is not before the end of the run", "scenarios.json", "measure",
					measure.id, path + ".time_seconds", "", "Use a time before the duration of the run");
		}
		// The windows of the switches of a scenario may follow each other but not overlap, so that each occurrence runs one timetable.
		std::vector<std::size_t> windows;
		for (std::size_t switchIndex = 0; switchIndex < scenario.timetableSwitches.size(); ++switchIndex) {
			const SceneTimetableSwitch& timetableSwitch = scenario.timetableSwitches[switchIndex];
			const std::string path = scenarioPath + ".timetable_switches[" + std::to_string(switchIndex) + "]";
			if (!timetableSwitchIds.insert(timetableSwitch.id).second)
				diagnostics.error("scene.id.duplicate", "Duplicate timetable switch ID", "scenarios.json", "timetable_switch",
					timetableSwitch.id, path + ".id", timetableSwitch.id);
			if (!hasId(timetableIds, timetableSwitch.timetable))
				diagnostics.unresolved(timetableSwitch.timetable, "Timetable switch " + timetableSwitch.id, "timetable variant",
					"Timetable switch refers to unknown timetable variant", "scenarios.json", "timetable_switch", timetableSwitch.id,
					path + ".timetable", "Choose a timetable variant of the case");
			validateTimetableTransitions(scene, timetableSwitch, path, services, serviceOccurrences, stationIds, diagnostics);
			// Passengers learn of a switch at its start or earlier, not later.
			if (const std::optional<double>& announce = timetableSwitch.announceSeconds;
				announce && (!std::isfinite(*announce) || *announce < 0.0 || *announce > timetableSwitch.startSeconds))
				diagnostics.error("scene.timetable.announce", "Timetable switch must be announced at 0 or more and not after it starts",
					"scenarios.json", "timetable_switch", timetableSwitch.id, path + ".announce_seconds", "",
					"Announce the switch at or before its start");
			if (!std::isfinite(timetableSwitch.startSeconds) || !std::isfinite(timetableSwitch.endSeconds)
				|| timetableSwitch.startSeconds < 0.0)
				diagnostics.error("scene.timetable.window", "Timetable switch times must be 0 or more", "scenarios.json", "timetable_switch",
					timetableSwitch.id, path + ".start_seconds");
			else if (timetableSwitch.endSeconds <= timetableSwitch.startSeconds)
				diagnostics.error("scene.timetable.window", "Timetable switch must end after it starts", "scenarios.json", "timetable_switch",
					timetableSwitch.id, path + ".end_seconds", "", "Use an end after the start");
			else
				windows.push_back(switchIndex);
		}
		std::stable_sort(windows.begin(), windows.end(), [&scenario](std::size_t first, std::size_t second) {
			return scenario.timetableSwitches[first].startSeconds < scenario.timetableSwitches[second].startSeconds;
		});
		for (std::size_t index = 1; index < windows.size(); ++index) {
			const SceneTimetableSwitch& earlier = scenario.timetableSwitches[windows[index - 1]];
			const SceneTimetableSwitch& later = scenario.timetableSwitches[windows[index]];
			if (later.startSeconds < earlier.endSeconds)
				diagnostics.error("scene.timetable.overlap",
					"Timetable switch " + later.id + " starts before timetable switch " + earlier.id + " ends", "scenarios.json",
					"timetable_switch", later.id, scenarioPath + ".timetable_switches[" + std::to_string(windows[index]) + "].start_seconds",
					earlier.id, "Start the switch at or after the end of the other one");
		}
	}
	if (!scene.defaultScenarioId.empty() && !hasId(scenarioIds, scene.defaultScenarioId))
		diagnostics.error("scene.ref.unresolved", "Default scenario refers to unknown scenario",
			"scenarios.json", "scene", "", "default_scenario_id", scene.defaultScenarioId);

	std::unordered_set<std::string> passengerIds;
	std::unordered_set<std::string> journeyIds;
	std::unordered_set<std::string> passengerLegIds;
	for (std::size_t passengerIndex = 0; passengerIndex < scene.passengers.size(); ++passengerIndex) {
		const ScenePassenger& passenger = scene.passengers[passengerIndex];
		const std::string passengerPath = "passengers[" + std::to_string(passengerIndex) + "]";
		rejectFieldSeparators(diagnostics, passenger.id, "passengers.json", "passenger", passengerPath + ".id");
		// The result files write the name in a tab-separated column, as they write the ID.
		if (passenger.name && passenger.name->empty())
			diagnostics.error("scene.passenger.name", "Passenger name must not be empty", "passengers.json", "passenger", passenger.id,
				passengerPath + ".name", "", "Write a name, or remove the name to use a generated one");
		else if (passenger.name && passenger.name->find_first_of("\t\r\n") != std::string::npos)
			diagnostics.error("scene.passenger.name", "Passenger name must not hold a tab or a line break", "passengers.json", "passenger",
				passenger.id, passengerPath + ".name", "", "Remove the tab or line break from the name");
		if (!passengerIds.insert(passenger.id).second)
			diagnostics.error("scene.id.duplicate", "Duplicate passenger ID", "passengers.json", "passenger",
				passenger.id, passengerPath + ".id", passenger.id);
		for (std::size_t journeyIndex = 0; journeyIndex < passenger.journeys.size(); ++journeyIndex) {
			const ScenePassengerJourney& journey = passenger.journeys[journeyIndex];
			const std::string journeyPath = passengerPath + ".journeys[" + std::to_string(journeyIndex) + "]";
			rejectFieldSeparators(diagnostics, journey.id, "passengers.json", "journey", journeyPath + ".id");
			if (!journeyIds.insert(journey.id).second)
				diagnostics.error("scene.id.duplicate", "Duplicate passenger journey ID", "passengers.json",
					"journey", journey.id, journeyPath + ".id", journey.id);
			if (!hasId(stationIds, journey.originStationId))
				diagnostics.unresolved(journey.originStationId, "Journey " + journey.id, "origin station",
					"Journey refers to unknown origin station", "passengers.json", "journey", journey.id,
					journeyPath + ".origin");
			if (!hasId(stationIds, journey.destinationStationId))
				diagnostics.unresolved(journey.destinationStationId, "Journey " + journey.id, "destination station",
					"Journey refers to unknown destination station", "passengers.json", "journey", journey.id,
					journeyPath + ".destination");
			if (!std::isfinite(journey.plannedDepartureStartSeconds)
				|| !std::isfinite(journey.plannedDepartureEndSeconds)
				|| journey.plannedDepartureStartSeconds < 0.0
				|| journey.plannedDepartureEndSeconds < journey.plannedDepartureStartSeconds)
				diagnostics.error("scene.passenger.window", "Planned departure window must start at 0 or later and must not end before it starts",
					"passengers.json",
					"journey", journey.id, journeyPath + ".planned_departure");
			if (!std::isfinite(journey.plannedArrivalStartSeconds)
				|| !std::isfinite(journey.plannedArrivalEndSeconds)
				|| journey.plannedArrivalStartSeconds < 0.0
				|| journey.plannedArrivalEndSeconds < journey.plannedArrivalStartSeconds)
				diagnostics.error("scene.passenger.window", "Planned arrival window must start at 0 or later and must not end before it starts",
					"passengers.json",
					"journey", journey.id, journeyPath + ".planned_arrival");
			else if (std::isfinite(journey.plannedDepartureStartSeconds)
				&& journey.plannedArrivalEndSeconds < journey.plannedDepartureStartSeconds)
				diagnostics.warning("scene.passenger.window.order",
					"Planned arrival window ends before the planned departure window starts", "passengers.json", "journey",
					journey.id, journeyPath + ".planned_arrival");
			// The planned arrival of the previous leg, in seconds after the base time, when its service plans it.
			std::optional<double> previousArrival;
			for (std::size_t legIndex = 0; legIndex < journey.legs.size(); ++legIndex) {
				const ScenePassengerLeg& leg = journey.legs[legIndex];
				// The planned departure and arrival of this leg, when the stops of its service plan them.
				std::optional<double> legDeparture;
				std::optional<double> legArrival;
				const std::string legPath = journeyPath + ".legs[" + std::to_string(legIndex) + "]";
				rejectFieldSeparators(diagnostics, leg.id, "passengers.json", "leg", legPath + ".id");
				if (!passengerLegIds.insert(leg.id).second)
					diagnostics.error("scene.id.duplicate", "Duplicate passenger leg ID", "passengers.json",
						"leg", leg.id, legPath + ".id", leg.id);
				if (!hasId(stationIds, leg.originStationId))
					diagnostics.unresolved(leg.originStationId, "Passenger leg " + leg.id, "origin station",
						"Passenger leg refers to unknown origin station", "passengers.json", "leg", leg.id,
						legPath + ".origin");
				if (!hasId(stationIds, leg.destinationStationId))
					diagnostics.unresolved(leg.destinationStationId, "Passenger leg " + leg.id, "destination station",
						"Passenger leg refers to unknown destination station", "passengers.json", "leg", leg.id,
						legPath + ".destination");
				if (!hasId(serviceIds, leg.serviceId))
					diagnostics.unresolved(leg.serviceId, "Passenger leg " + leg.id, "service",
						"Passenger leg refers to unknown service", "passengers.json", "leg", leg.id, legPath + ".service");
				const auto service = services.find(leg.serviceId);
				if (service != services.end()) {
					if (service->second->standby)
						diagnostics.error("scene.passenger.leg.standby",
							"A passenger leg cannot ride standby service " + leg.serviceId + ": it runs only when a short turn starts it",
							"passengers.json", "leg", leg.id, legPath + ".service", leg.serviceId);
					if (sceneServiceIsVariant(*service->second))
						diagnostics.error("scene.timetable.passenger_leg",
							"A passenger leg cannot ride service " + leg.serviceId + " of timetable variant " + service->second->timetable
								+ ": it runs only while the variant replaces the regular timetable",
							"passengers.json", "leg", leg.id, legPath + ".service", leg.serviceId,
							"Choose a service of the regular timetable");
					const bool hasOriginStop = std::any_of(service->second->stops.begin(), service->second->stops.end(),
						[&leg](const SceneStop& stop) { return stop.stationId == leg.originStationId; });
					const bool hasDestinationStop = std::any_of(service->second->stops.begin(), service->second->stops.end(),
						[&leg](const SceneStop& stop) { return stop.stationId == leg.destinationStationId; });
					if (!hasOriginStop)
						diagnostics.error("scene.passenger.leg.stop",
							"Passenger leg origin is not a stop of its service", "passengers.json",
							"leg", leg.id, legPath + ".origin", leg.serviceId,
							"Choose a stop of the service as the origin");
					if (!hasDestinationStop)
						diagnostics.error("scene.passenger.leg.stop",
							"Passenger leg destination is not a stop of its service", "passengers.json",
							"leg", leg.id, legPath + ".destination", leg.serviceId,
							"Choose a stop of the service as the destination");
					if (hasOriginStop && hasDestinationStop) {
						SceneServiceStopPair stopPair;
						if (!resolveScenePassengerLegStops(*service->second, leg, stopPair)) {
							diagnostics.add(hasLegacyImport ? SceneSeverity::Warning : SceneSeverity::Error,
								"scene.passenger.leg.order",
								"Passenger leg destination must come after its origin in the stops of the service",
								"passengers.json", "leg", leg.id, legPath + ".destination", leg.serviceId,
								"Choose a destination after the origin");
						} else if (leg.occurrence > 0) {
							// A later occurrence runs the same timetable, shifted by its headways.
							const SceneService& legService = *service->second;
							const double shift = sceneServiceScheduledEntry(legService, leg.occurrence) - sceneServiceScheduledEntry(legService, 1);
							const SceneStop& boarding = legService.stops[stopPair.originIndex];
							const SceneStop& alighting = legService.stops[stopPair.destinationIndex];
							if (boarding.hasPlannedDeparture)
								legDeparture = boarding.plannedDepartureSeconds + shift;
							if (alighting.hasPlannedArrival)
								legArrival = alighting.plannedArrivalSeconds + shift;
						}
					}
				}
				if (leg.occurrence <= 0)
					diagnostics.error("scene.occurrence.invalid", "Passenger leg occurrence must be positive",
						"passengers.json", "leg", leg.id, legPath + ".occurrence");
				else if (hasId(serviceIds, leg.serviceId)
					&& leg.occurrence > serviceOccurrences[leg.serviceId])
					diagnostics.warning("scene.passenger.occurrence.out_of_horizon",
						"Passenger leg refers to an occurrence that does not enter within the duration",
						"passengers.json", "leg", leg.id, legPath + ".occurrence",
						leg.serviceId + "-" + std::to_string(leg.occurrence));
				if (legIndex == 0 && leg.originStationId != journey.originStationId)
					diagnostics.error("scene.passenger.continuity", "First passenger leg does not start at journey origin",
						"passengers.json", "journey", journey.id, legPath + ".origin", leg.originStationId);
				if (legIndex > 0 && leg.originStationId != journey.legs[legIndex - 1].destinationStationId)
					diagnostics.error("scene.passenger.continuity", "Passenger legs are not continuous",
						"passengers.json", "journey", journey.id, legPath + ".origin", leg.originStationId);
				if (legIndex > 0 && previousArrival && legDeparture && *legDeparture < *previousArrival)
					diagnostics.warning("scene.passenger.leg.timing", "Passenger leg leaves before the previous leg arrives",
						"passengers.json", "leg", leg.id, legPath + ".occurrence",
						leg.serviceId + "-" + std::to_string(leg.occurrence));
				previousArrival = legArrival;
				if (legIndex + 1 == journey.legs.size()
					&& leg.destinationStationId != journey.destinationStationId)
					diagnostics.error("scene.passenger.continuity",
						"Last passenger leg does not end at journey destination", "passengers.json", "journey",
						journey.id, legPath + ".destination", leg.destinationStationId);
			}
		}
	}

	validatePassengerDemand(scene, stationIds, effectiveDurationSeconds, diagnostics);
	reportUnconnectedDemand(scene, diagnostics);

	if (infrastructureUsableForRuntimeChecks)
		reportSteepRouteGradients(scene, sectionInventory, diagnostics);

	if (runnable) {
		if (!scene.name.empty() && sceneOutputDirectoryComponent(scene.name) != scene.name)
			diagnostics.error("scene.name.path", "Case name cannot be used as a folder name",
				"scene.json", "scene", scene.name, "name", "",
				"Leave out < > : \" / \\ | ? * and control characters, do not end the name with a space or a dot, "
				"and do not use a reserved Windows name such as CON, NUL, COM1 or LPT1, alone or before a dot");
		if (scene.baseTime.empty())
			diagnostics.error("scene.basetime.missing", "Set the base time to run this case", "scene.json",
				"scene", "", "base_time", "", "Set Base time in Case Settings, for example 08:00:00");
		if (!scene.settings.hasDuration || !std::isfinite(scene.settings.durationSeconds)
			|| scene.settings.durationSeconds <= 0.0)
			diagnostics.error("scene.duration.missing", "Set a duration to run this case",
				"scene.json", "scene", "", "simulation_settings.duration_seconds");
		if (scene.tracks.empty())
			diagnostics.error("scene.topology.tracks.none", "Add a track to run this case",
				"infrastructure.json", "track", "", "tracks");
		if (scene.nodes.empty())
			diagnostics.error("scene.topology.nodes.none", "Add a node to run this case",
				"infrastructure.json", "node", "", "nodes");
		if (scene.arcs.empty())
			diagnostics.error("scene.topology.arcs.none", "Add an arc to run this case",
				"infrastructure.json", "arc", "", "arcs");
		if (scene.blocks.empty())
			diagnostics.error("scene.topology.blocks.none", "Add a block to run this case",
				"infrastructure.json", "block", "", "blocks");
		if (scene.stations.empty())
			diagnostics.error("scene.stations.none", "Add a station to run this case", "stations.json",
				"station", "", "stations");
		std::unordered_set<std::string> usedPlatforms;
		for (const auto& service : scene.services) {
			for (const auto& stop : service.stops) {
				if (!stop.platformId.empty())
					usedPlatforms.insert(stop.stationId + "\n" + stop.platformId);
			}
		}
		int boundPlatformCount = 0;
		for (std::size_t stationIndex = 0; stationIndex < scene.stations.size(); ++stationIndex) {
			const SceneStation& station = scene.stations[stationIndex];
			const std::string stationPath = "stations[" + std::to_string(stationIndex) + "]";
			for (const auto& platform : station.platforms) {
				if (!platform.nodeIds.empty())
					++boundPlatformCount;
				if (usedPlatforms.count(station.id + "\n" + platform.id) > 0 && platform.nodeIds.empty())
					diagnostics.error("scene.platform.nodes.none", "Platform has no bound nodes", "stations.json",
						"platform", platform.id, stationPath + ".platforms");
			}
		}
		if (boundPlatformCount == 0)
			diagnostics.error("scene.platforms.none", "Add a platform with nodes to run this case",
				"stations.json", "station", "", "stations[].platforms[].nodes");
		if (scene.routes.empty())
			diagnostics.error("scene.routes.none", "Add a route to run this case", "signalling.json", "route",
				"", "routes");
		if (scene.trainUnits.empty() || scene.compositions.empty())
			diagnostics.error("scene.trains.none", "Add a rolling stock unit and a composition to run this case",
				"rolling_stock.json");
		if (std::all_of(scene.services.begin(), scene.services.end(), sceneServiceIsVariant))
			diagnostics.error("scene.services.none",
				scene.services.empty() ? "Add a service to run this case" : "Add a service of the regular timetable to run this case",
				"services.json");
		if (scene.scenarios.empty())
			diagnostics.error("scene.scenarios.none", "Add a scenario to run this case", "scenarios.json",
				"scenario", "", "scenarios");
		if (scene.defaultScenarioId.empty())
			diagnostics.error("scene.scenario.default.missing", "Choose a default scenario to run this case",
				"scenarios.json", "scene", "", "default_scenario_id");

		auto runtimeCapacity = [&](const std::string& message, const std::string& file,
								   const std::string& itemType, const std::string& itemId, const std::string& path,
								   const std::string& relatedId = "", const std::string& suggestedFix = "") {
			diagnostics.error("scene.capacity.runtime", message, file, itemType, itemId, path,
				relatedId, suggestedFix);
		};
		std::size_t expandedServiceOccurrences = 0;
		const std::size_t maxExpandedTrains = static_cast<std::size_t>(RuntimeLimits::kMaxExpandedTrains);
		for (const SceneService& service : scene.services) {
			const std::string servicePath = "services[" + service.id + "]";
			if (service.stops.size() > static_cast<std::size_t>(RuntimeLimits::kMaxTimetableStops))
				runtimeCapacity("Service has more than " + std::to_string(RuntimeLimits::kMaxTimetableStops) + " stops",
					"services.json", "service", service.id,
					servicePath + ".stops", std::to_string(service.stops.size()),
					"Reduce this service to " + std::to_string(RuntimeLimits::kMaxTimetableStops)
						+ " or fewer stops");
			// The occurrences of a timetable variant that a switch builds depend on the scenario of the run, which the operations
			// builder checks against the same limit.
			if (sceneServiceIsVariant(service))
				continue;
			const int occurrences = sceneServiceOccurrenceCount(service, effectiveDurationSeconds);
			const std::size_t occurrenceCount = selectedOccurrences.empty()
				? static_cast<std::size_t>(occurrences)
				: static_cast<std::size_t>(std::count_if(selectedOccurrences.begin(), selectedOccurrences.end(),
					  [&](const SceneServiceOccurrence& selected) {
						  return selected.serviceId == service.id && selected.occurrence >= 1
							  && selected.occurrence <= occurrences;
					  }));
			if (expandedServiceOccurrences > maxExpandedTrains
				|| occurrenceCount > maxExpandedTrains - expandedServiceOccurrences)
				expandedServiceOccurrences = maxExpandedTrains + 1;
			else
				expandedServiceOccurrences += occurrenceCount;
		}
		if (expandedServiceOccurrences > maxExpandedTrains)
			runtimeCapacity(
				"The run has more than " + std::to_string(RuntimeLimits::kMaxExpandedTrains) + " trains",
				"services.json", "scene", scene.name, "services", "",
				"Lower the repeat counts or select fewer occurrences, to at most "
					+ std::to_string(RuntimeLimits::kMaxExpandedTrains) + " trains");

		if (infrastructureUsableForRuntimeChecks) {

			std::unordered_set<std::string> plannedSectionIds;
			for (const auto& section : sectionInventory.sections) {
				if (!plannedSectionIds.insert(section.id).second) {
					runtimeCapacity("Two sections have the same section ID",
						"infrastructure.json", section.connectionDerived ? "connection" : "block",
						section.connectionDerived ? section.sourceConnectionId : section.sourceBlockId,
						"sections", section.id, "Rename the block or the connection so that each section ID is unique");
					continue;
				}
				if (section.layoutOverflow)
					runtimeCapacity("Block section extends beyond its track", "infrastructure.json",
						"block", section.sourceBlockId, "blocks", section.id,
						"Reduce the block length or split the track layout");
				if (section.clippedToTrackEnd)
					diagnostics.warning("scene.native.block.clipped",
						"Last block runs past the end of its track and is cut at the last node",
						"infrastructure.json", "block", section.sourceBlockId,
						"blocks.length_km", section.firstTrackId);
				if (section.arcCount > kNativeMaxSectionArcs)
					runtimeCapacity("Section has more than " + std::to_string(kNativeMaxSectionArcs) + " arcs", "infrastructure.json",
						section.connectionDerived ? "connection" : "block",
						section.connectionDerived ? section.sourceConnectionId : section.sourceBlockId,
						"sections", std::to_string(kNativeMaxSectionArcs), "Split the section");
			}
			auto plannedRuntimeId = [&](const std::string& reference) {
				const auto* section = sectionInventory.resolve(reference);
				return section == nullptr ? std::string() : section->id;
			};
			const SceneSignallingAnalysis signalling = analyzeSignallingAreas(scene, sectionInventory);
			reportSignallingAreaConflicts(scene, sectionInventory, sectionLabels, signalling, diagnostics);
			reportSignallingAreaShapes(scene, sectionInventory, sectionLabels, signalling, diagnostics);
			reportUncoveredRouteSections(scene, sectionInventory, sectionLabels, signalling, diagnostics);
			reportInactiveSingleTrackRestrictions(scene, sectionInventory, sectionLabels, signalling, diagnostics);

			std::unordered_map<std::string, std::size_t> endpointCounts;
			for (const auto& connection : scene.connections) {
				++endpointCounts[connection.fromNodeId];
				++endpointCounts[connection.toNodeId];
			}
			for (const auto& node : scene.nodes) {
				const std::size_t endpointCount = endpointCounts[node.id];
				if (endpointCount > kNativeMaxNodeConnections)
					runtimeCapacity("Node has more than " + std::to_string(kNativeMaxNodeConnections) + " connections",
						"infrastructure.json", "node", node.id,
						"connections", std::to_string(endpointCount), "Reduce connections at this node");
			}

			for (std::size_t routeIndex = 0; routeIndex < scene.routes.size(); ++routeIndex) {
				const SceneRoute& route = scene.routes[routeIndex];
				if (route.blocks.size() > kNativeMaxRouteBlocks)
					runtimeCapacity("Route has more than " + std::to_string(kNativeMaxRouteBlocks) + " sections",
						"signalling.json", "route", route.id,
						"routes[" + std::to_string(routeIndex) + "].blocks",
						std::to_string(route.blocks.size()), "Shorten the route");
			}

			std::unordered_map<std::string, std::unordered_set<std::string>> dependencyTargets;
			for (const auto& target : plannedSectionIds) {
				if (target.find('/') == std::string::npos)
					continue;
				for (const auto& component : routeComponents(target))
					if (!component.empty())
						dependencyTargets[nativeRuntimeBlockId(component)].insert(target);
			}
			for (const auto& dependency : scene.blockDependencies) {
				const std::string source = plannedRuntimeId(dependency.block);
				const std::string target = plannedRuntimeId(dependency.dependsOn);
				if (!source.empty() && !target.empty())
					dependencyTargets[source].insert(target);
			}
			for (const auto& dependency : dependencyTargets) {
				if (dependency.second.size() > kNativeMaxDependencies)
					runtimeCapacity("Block depends on more than " + std::to_string(kNativeMaxDependencies) + " sections",
						"signalling.json", "block_dependency",
						dependency.first, "block_dependencies", std::to_string(dependency.second.size()),
						"Remove block dependencies of this block");
			}
		}
	}

	return result;
}

} // namespace

std::vector<SceneDiagnostic> validateSceneStructure(const std::string& sceneDir) {
	return loadScene(sceneDir).diagnostics;
}

std::vector<SceneDiagnostic> validateScene(const SceneModel& scene) {
	return validateCore(scene, false);
}

std::vector<SceneDiagnostic> validateRunnableScene(const SceneModel& scene,
	const SceneRunSelection& selectedOccurrences, std::optional<double> effectiveDurationOverride) {
	return validateCore(scene, true, selectedOccurrences, effectiveDurationOverride);
}

std::vector<SceneDiagnostic> validateSceneDirectory(const std::string& sceneDir) {
	SceneLoadResult loadResult = loadScene(sceneDir);
	if (hasErrors(loadResult.diagnostics))
		return loadResult.diagnostics;
	std::vector<SceneDiagnostic> diagnostics = loadResult.diagnostics;
	const std::vector<SceneDiagnostic> semantic = validateScene(loadResult.scene);
	diagnostics.insert(diagnostics.end(), semantic.begin(), semantic.end());
	return diagnostics;
}

std::vector<SceneDiagnostic> validateRunnableSceneDirectory(const std::string& sceneDir) {
	SceneLoadResult loadResult = loadScene(sceneDir);
	if (hasErrors(loadResult.diagnostics))
		return loadResult.diagnostics;
	std::vector<SceneDiagnostic> diagnostics = loadResult.diagnostics;
	const std::vector<SceneDiagnostic> runnable = validateRunnableScene(loadResult.scene);
	diagnostics.insert(diagnostics.end(), runnable.begin(), runnable.end());
	return diagnostics;
}
