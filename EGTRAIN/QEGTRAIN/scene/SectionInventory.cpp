#include "scene/SectionInventory.h"
#include "scene/SectionReference.h"
#include "scene/SignallingLevel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

constexpr double kCoordinateTolerance = 1e-8;

struct TrackChain {
	std::vector<const SceneNode*> nodes;
	std::vector<const SceneArc*> arcs;
};

TrackChain chainForTrack(const SceneModel& scene, const SceneTrack& track,
	const std::unordered_map<std::string, const SceneNode*>& nodesById) {
	TrackChain result;
	for (const auto& node : scene.nodes)
		if (node.trackId == track.id)
			result.nodes.push_back(&node);
	for (const auto& arc : scene.arcs)
		if (arc.trackId == track.id)
			result.arcs.push_back(&arc);
	if (result.nodes.empty() || result.arcs.empty())
		return {};

	std::unordered_map<std::string, std::vector<const SceneArc*>> outgoing;
	std::unordered_map<std::string, int> incoming;
	for (const auto* node : result.nodes)
		incoming[node->id] = 0;
	for (const auto* arc : result.arcs) {
		outgoing[arc->fromNodeId].push_back(arc);
		++incoming[arc->toNodeId];
	}
	const SceneNode* start = nullptr;
	for (const auto* node : result.nodes)
		if (incoming[node->id] == 0) {
			if (start != nullptr)
				return {};
			start = node;
		}
	if (start == nullptr)
		return {};

	std::vector<const SceneNode*> nodes;
	std::vector<const SceneArc*> arcs;
	std::unordered_map<std::string, bool> visitedNodes;
	std::unordered_map<std::string, bool> visitedArcs;
	for (const SceneNode* current = start; current != nullptr;) {
		if (visitedNodes[current->id])
			return {};
		visitedNodes[current->id] = true;
		nodes.push_back(current);
		const auto next = outgoing.find(current->id);
		if (next == outgoing.end() || next->second.empty())
			break;
		if (next->second.size() != 1 || visitedArcs[next->second.front()->id])
			return {};
		const SceneArc* arc = next->second.front();
		const auto from = nodesById.find(arc->fromNodeId);
		const auto to = nodesById.find(arc->toNodeId);
		if (from == nodesById.end() || to == nodesById.end())
			return {};
		visitedArcs[arc->id] = true;
		arcs.push_back(arc);
		current = to->second;
	}
	if (nodes.size() != result.nodes.size() || arcs.size() != result.arcs.size())
		return {};
	result.nodes = std::move(nodes);
	result.arcs = std::move(arcs);
	return result;
}

std::string nodeAt(const TrackChain& chain, double coordinate) {
	for (const SceneNode* node : chain.nodes)
		if (std::fabs(node->xKm - coordinate) <= kCoordinateTolerance)
			return node->id;
	return {};
}

std::string sectionStartTrack(const SceneSectionDescriptor& section) {
	return section.firstTrackId;
}

std::string sectionEndTrack(const SceneSectionDescriptor& section) {
	return section.secondTrackId.empty() ? section.firstTrackId : section.secondTrackId;
}

std::string sectionBoundaryNode(const SceneSectionDescriptor& section, bool forward, bool exit) {
	return exit == forward ? section.endNodeId : section.startNodeId;
}

bool sectionBoundaryJoins(const SceneModel& scene, const SceneSectionDescriptor& left,
	const SceneSectionDescriptor& right, bool forward) {
	const double leftCoordinate = forward ? left.endKm : left.startKm;
	const double rightCoordinate = forward ? right.startKm : right.endKm;
	const std::string leftTrack = forward ? sectionEndTrack(left) : sectionStartTrack(left);
	const std::string rightTrack = forward ? sectionStartTrack(right) : sectionEndTrack(right);
	if (leftTrack == rightTrack && std::fabs(leftCoordinate - rightCoordinate) <= kCoordinateTolerance)
		return true;
	const std::string leftNode = sectionBoundaryNode(left, forward, true);
	const std::string rightNode = sectionBoundaryNode(right, forward, false);
	if (leftTrack == rightTrack || leftNode.empty() || rightNode.empty())
		return false;
	for (const auto& connection : scene.connections) {
		if (connection.id == left.sourceConnectionId || connection.id == right.sourceConnectionId)
			continue;
		if ((connection.fromNodeId == leftNode && connection.toNodeId == rightNode)
			|| (connection.toNodeId == leftNode && connection.fromNodeId == rightNode))
			return true;
	}
	return false;
}

bool sectionBoundaryIsRegionJump(const SceneSectionDescriptor& left,
	const SceneSectionDescriptor& right, bool forward) {
	const double leftCoordinate = forward ? left.endKm : left.startKm;
	const double rightCoordinate = forward ? right.startKm : right.endKm;
	const std::string leftTrack = forward ? sectionEndTrack(left) : sectionStartTrack(left);
	const std::string rightTrack = forward ? sectionStartTrack(right) : sectionEndTrack(right);
	return leftTrack != rightTrack
		&& std::fabs(leftCoordinate - rightCoordinate) > kCoordinateTolerance;
}

std::vector<std::string> nativeSectionTokens(const std::string& sectionId) {
	std::vector<std::string> tokens;
	std::istringstream line(sectionId);
	std::string token;
	while (std::getline(line, token, '@'))
		if (!token.empty())
			tokens.push_back(token);
	return tokens;
}

std::vector<std::string> filterSectionNodes(const SceneSectionDescriptor& section,
	const std::unordered_map<std::string, const SceneNode*>& nodesById,
	double startKm, double endKm) {
	std::vector<std::string> result;
	for (const std::string& nodeId : section.nodeIds) {
		const auto node = nodesById.find(nodeId);
		if (node == nodesById.end())
			continue;
		if (node->second->xKm >= startKm - kCoordinateTolerance
			&& node->second->xKm <= endKm + kCoordinateTolerance)
			result.push_back(nodeId);
	}
	return result;
}

void addCandidatePlatform(std::vector<std::string>& platforms, const std::string& platformId) {
	if (std::find(platforms.begin(), platforms.end(), platformId) == platforms.end())
		platforms.push_back(platformId);
}

// A kilometre with three decimals and a full stop, whatever the locale.
std::string labelKm(double km) {
	std::ostringstream text;
	text.imbue(std::locale::classic());
	text << std::fixed << std::setprecision(3) << km;
	return text.str();
}

// "<track> <from> to <to>", or "<track> <from>" when both ends read the same.
std::string labelPiece(const std::string& trackId, double fromKm, double toKm) {
	const std::string from = labelKm(fromKm);
	const std::string to = labelKm(toKm);
	return trackId + " " + from + (from == to ? std::string() : " to " + to);
}

// The references that SceneSectionInventory::resolve() matches to this section: its runtime id, its block id
// and the block id that nativeRuntimeBlockId() wraps into its runtime id.
std::vector<std::string> sectionReferences(const SceneSectionDescriptor& section) {
	std::vector<std::string> references = {section.id};
	if (!section.sourceBlockId.empty())
		references.push_back(section.sourceBlockId);
	const std::string& id = section.id;
	if (id.size() > 2 && id.front() == '@' && id.back() == '@' && id[1] != '@' && id.find('/') == std::string::npos)
		references.push_back(id.substr(1, id.size() - 2));
	return references;
}

} // namespace

std::string formatSceneSectionCoordinate(double coordinate) {
	const int length = std::snprintf(nullptr, 0, "%f", coordinate);
	if (length <= 0)
		return {};
	std::string result(static_cast<std::size_t>(length) + 1, '\0');
	std::snprintf(result.data(), result.size(), "%f", coordinate);
	result.resize(static_cast<std::size_t>(length));
	return result;
}

std::string sceneSectionLabel(const SceneSectionDescriptor& section) {
	if (!section.connectionDerived)
		return section.firstTrackId + " " + labelKm(section.startKm) + " to " + labelKm(section.endKm) + " km";
	return labelPiece(section.firstTrackId, section.startKm, section.firstConnectionKm) + ", "
		+ labelPiece(section.secondTrackId, section.secondConnectionKm, section.endKm) + " km";
}

std::string SceneSectionLabels::label(const std::string& reference) const {
	const auto found = byReference.find(reference);
	return found == byReference.end() ? reference : found->second;
}

std::string SceneSectionLabels::labelWithId(const std::string& reference) const {
	std::string text = label(reference);
	const std::string suffix = " (" + reference + ")";
	// A label that two sections share already ends with the id.
	if (text == reference || (text.size() > suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0))
		return text;
	return text + suffix;
}

SceneSectionLabels sceneSectionLabels(const SceneSectionInventory& inventory) {
	constexpr std::size_t kSeveral = std::numeric_limits<std::size_t>::max();
	std::vector<std::string> texts;
	texts.reserve(inventory.sections.size());
	std::unordered_map<std::string, int> textCounts;
	// The section that each reference names, or kSeveral when it names more than one.
	std::unordered_map<std::string, std::size_t> named;
	for (std::size_t index = 0; index < inventory.sections.size(); ++index) {
		texts.push_back(sceneSectionLabel(inventory.sections[index]));
		++textCounts[texts.back()];
		for (const std::string& reference : sectionReferences(inventory.sections[index])) {
			const auto inserted = named.emplace(reference, index);
			if (!inserted.second && inserted.first->second != index)
				inserted.first->second = kSeveral;
		}
	}
	SceneSectionLabels labels;
	for (const auto& [reference, index] : named) {
		if (index == kSeveral)
			continue;
		const std::string& text = texts[index];
		labels.byReference.emplace(reference,
			textCounts[text] > 1 ? text + " (" + inventory.sections[index].id + ")" : text);
	}
	return labels;
}

SceneSectionList::SceneSectionList(std::vector<SceneSectionDescriptor> sections) : m_sections(std::move(sections)) {
	for (std::size_t index = 0; index < m_sections.size(); ++index) {
		m_byId[m_sections[index].id].push_back(index);
		m_bySourceBlock[m_sections[index].sourceBlockId].push_back(index);
	}
}

const std::vector<std::size_t>* SceneSectionList::withId(const std::string& id) const {
	const auto found = m_byId.find(id);
	return found == m_byId.end() ? nullptr : &found->second;
}

const std::vector<std::size_t>* SceneSectionList::withSourceBlock(const std::string& blockId) const {
	const auto found = m_bySourceBlock.find(blockId);
	return found == m_bySourceBlock.end() ? nullptr : &found->second;
}

namespace {

constexpr std::size_t kNoSection = std::numeric_limits<std::size_t>::max();
constexpr std::size_t kSeveralSections = kNoSection - 1;

// The position of the one section that the lists name, kNoSection when they name none and kSeveralSections when they name
// more than one. A list may be null.
std::size_t onlySection(std::initializer_list<const std::vector<std::size_t>*> lists) {
	std::size_t found = kNoSection;
	for (const std::vector<std::size_t>* list : lists) {
		if (list == nullptr)
			continue;
		for (const std::size_t position : *list) {
			if (found == kNoSection)
				found = position;
			else if (position != found)
				return kSeveralSections;
		}
	}
	return found;
}

// The position of the one section that matches the reference as a runtime id or, for a reference without '/', as a base-block
// alias: its source block id, or the id that nativeRuntimeBlockId() makes of the reference. kNoSection when none matches and
// kSeveralSections when more than one does.
std::size_t matchingSection(const SceneSectionList& sections, const std::string& reference) {
	if (reference.find('/') != std::string::npos)
		return onlySection({sections.withId(reference)});
	return onlySection({sections.withId(reference), sections.withSourceBlock(reference),
		sections.withId(nativeRuntimeBlockId(reference))});
}

} // namespace

const SceneSectionDescriptor* SceneSectionInventory::exact(const std::string& runtimeId) const {
	const std::vector<std::size_t>* positions = sections.withId(runtimeId);
	return positions != nullptr && positions->size() == 1 ? &sections[positions->front()] : nullptr;
}

bool SceneSectionInventory::ambiguous(const std::string& reference) const {
	return matchingSection(sections, reference) == kSeveralSections;
}

const SceneSectionDescriptor* SceneSectionInventory::resolve(const std::string& reference) const {
	if (reference.empty())
		return nullptr;
	const std::size_t position = matchingSection(sections, reference);
	return position < sections.size() ? &sections[position] : nullptr;
}

// The validator refuses a signal failure whose target is both the id of a signal and a reference to a section.
std::string sceneSignalFailureTarget(const SceneModel& scene, const SceneSectionInventory& inventory,
	const std::string& sectionReference) {
	const SceneSectionDescriptor* section = inventory.resolve(sectionReference);
	if (!section)
		return {};
	const SceneSignal* protecting = nullptr;
	int protectingCount = 0;
	for (const SceneSignal& signal : scene.signals) {
		if (!signal.protectedSection.empty() && inventory.resolve(signal.protectedSection) == section) {
			protecting = &signal;
			++protectingCount;
		}
	}
	if (protectingCount == 1 && !protecting->id.empty() && !inventory.resolve(protecting->id))
		return protecting->id;
	const std::string& block = section->sourceBlockId;
	const bool signalId = std::any_of(scene.signals.begin(), scene.signals.end(),
		[&block](const SceneSignal& signal) { return signal.id == block; });
	return block.empty() || signalId || inventory.resolve(block) != section ? std::string() : block;
}

const SceneSectionDescriptor* sceneSignalFailureSection(const SceneModel& scene, const SceneSectionInventory& inventory,
	const std::string& target) {
	const SceneSectionDescriptor* direct = inventory.resolve(target);
	const auto signal = std::find_if(scene.signals.begin(), scene.signals.end(),
		[&target](const SceneSignal& candidate) { return candidate.id == target; });
	if (signal == scene.signals.end())
		return direct;
	return direct == nullptr ? inventory.resolve(signal->protectedSection) : nullptr;
}

SceneSectionTransition classifySceneSectionTransition(const SceneModel& scene,
	const SceneSectionDescriptor& left, const SceneSectionDescriptor& right) {
	SceneSectionTransition transition;
	transition.joinsForward = sectionBoundaryJoins(scene, left, right, true);
	transition.joinsReverse = sectionBoundaryJoins(scene, left, right, false);
	if (left.connectionDerived && right.connectionDerived) {
		const bool switchForward = left.secondBlockId == right.firstBlockId
			&& left.secondTrackId == right.firstTrackId
			&& left.secondConnectionKm <= right.firstConnectionKm + kCoordinateTolerance;
		const bool switchReverse = left.firstBlockId == right.secondBlockId
			&& left.firstTrackId == right.secondTrackId
			&& right.secondConnectionKm <= left.firstConnectionKm + kCoordinateTolerance;
		transition.joinsForward = transition.joinsForward || switchForward;
		transition.joinsReverse = transition.joinsReverse || switchReverse;
	}
	const auto rightUsesBlock = [&right](const std::string& id) {
		return !id.empty() && (right.sourceBlockId == id || right.firstBlockId == id || right.secondBlockId == id);
	};
	const bool sharesSourceBlock = rightUsesBlock(left.sourceBlockId)
		|| rightUsesBlock(left.firstBlockId) || rightUsesBlock(left.secondBlockId);
	transition.regionJump = !sharesSourceBlock && !transition.joinsForward && !transition.joinsReverse
		&& (sectionBoundaryIsRegionJump(left, right, true)
			|| sectionBoundaryIsRegionJump(left, right, false));
	return transition;
}

SceneTrackChain sceneTrackChain(const SceneModel& scene, const std::string& trackId) {
	std::unordered_map<std::string, const SceneNode*> nodesById;
	for (const auto& node : scene.nodes)
		nodesById.emplace(node.id, &node);
	const auto track = std::find_if(scene.tracks.begin(), scene.tracks.end(),
		[&trackId](const SceneTrack& candidate) { return candidate.id == trackId; });
	if (track == scene.tracks.end())
		return {};
	TrackChain chain = chainForTrack(scene, *track, nodesById);
	return {std::move(chain.nodes), std::move(chain.arcs)};
}

SceneSectionInventory buildSceneSectionInventory(const SceneModel& scene) {
	std::vector<SceneSectionDescriptor> sections;
	std::unordered_map<std::string, const SceneNode*> nodesById;
	for (const auto& node : scene.nodes)
		nodesById.emplace(node.id, &node);
	std::vector<const SceneTrack*> orderedTracks;
	orderedTracks.reserve(scene.tracks.size());
	for (const auto& track : scene.tracks)
		orderedTracks.push_back(&track);
	std::sort(orderedTracks.begin(), orderedTracks.end(), [](const SceneTrack* left, const SceneTrack* right) { return left->id < right->id; });
	std::unordered_map<std::string, TrackChain> chains;
	for (const SceneTrack* track : orderedTracks)
		chains.emplace(track->id, chainForTrack(scene, *track, nodesById));

	struct BlockPlan {
		const SceneBlock* source = nullptr;
		const TrackChain* chain = nullptr;
		double startKm = 0.0;
		double endKm = 0.0;
		bool layoutOverflow = false;
		bool trackCoverageGap = false;
		bool clippedToTrackEnd = false;
	};
	std::vector<BlockPlan> plans;
	for (const SceneTrack* track : orderedTracks) {
		const auto chainIt = chains.find(track->id);
		if (chainIt == chains.end() || chainIt->second.nodes.empty())
			continue;
		std::vector<const SceneBlock*> blocks;
		for (const auto& block : scene.blocks)
			if (block.trackId == track->id)
				blocks.push_back(&block);
		if (blocks.empty())
			continue;
		double cursor = chainIt->second.nodes.front()->xKm;
		const double trackEnd = chainIt->second.nodes.back()->xKm;
		for (const SceneBlock* block : blocks) {
			double end = cursor + block->lengthKm;
			const bool overshootsTrack = end > trackEnd + kCoordinateTolerance;
			const bool clippedToTrackEnd = overshootsTrack && block == blocks.back()
				&& cursor < trackEnd - kCoordinateTolerance;
			if (clippedToTrackEnd)
				end = trackEnd;
			plans.push_back({block, &chainIt->second, cursor, std::min(end, trackEnd)});
			cursor += block->lengthKm;
			if (overshootsTrack && !clippedToTrackEnd)
				plans.back().layoutOverflow = true;
			plans.back().clippedToTrackEnd = clippedToTrackEnd;
		}
		if (cursor < trackEnd - kCoordinateTolerance && !plans.empty()
			&& plans.back().chain == &chainIt->second) {
			plans.back().endKm = trackEnd;
			plans.back().trackCoverageGap = true;
		}
	}

	for (const BlockPlan& plan : plans) {
		SceneSectionDescriptor section;
		section.id = nativeRuntimeBlockId(plan.source->id);
		section.sourceBlockId = plan.source->id;
		section.firstTrackId = plan.source->trackId;
		section.startKm = plan.startKm;
		section.endKm = plan.endKm;
		section.layoutOverflow = plan.layoutOverflow;
		section.trackCoverageGap = plan.trackCoverageGap;
		section.clippedToTrackEnd = plan.clippedToTrackEnd;
		section.startNodeId = nodeAt(*plan.chain, plan.startKm);
		section.endNodeId = nodeAt(*plan.chain, plan.endKm);
		for (const SceneNode* node : plan.chain->nodes)
			if (node->xKm >= plan.startKm - kCoordinateTolerance
				&& node->xKm <= plan.endKm + kCoordinateTolerance)
				section.nodeIds.push_back(node->id);
		for (const SceneArc* arc : plan.chain->arcs)
			if (arc->toNodeId.empty() == false && arc->fromNodeId.empty() == false
				&& nodesById.count(arc->fromNodeId) != 0 && nodesById.count(arc->toNodeId) != 0
				&& nodesById.at(arc->toNodeId)->xKm > plan.startKm + kCoordinateTolerance
				&& nodesById.at(arc->fromNodeId)->xKm < plan.endKm - kCoordinateTolerance)
				++section.arcCount;
		sections.push_back(std::move(section));
	}

	for (const auto& connection : scene.connections) {
		const auto from = nodesById.find(connection.fromNodeId);
		const auto to = nodesById.find(connection.toNodeId);
		if (from == nodesById.end() || to == nodesById.end())
			continue;
		const SceneNode* first = from->second;
		const SceneNode* second = to->second;
		if (first->xKm > second->xKm)
			std::swap(first, second);
		if (first->xKm >= second->xKm)
			continue;
		const std::string firstX = formatSceneSectionCoordinate(first->xKm);
		const std::string secondX = formatSceneSectionCoordinate(second->xKm);
		for (const BlockPlan& firstPlan : plans) {
			if (firstPlan.source->trackId != first->trackId
				|| first->xKm < firstPlan.startKm - kCoordinateTolerance
				|| first->xKm > firstPlan.endKm + kCoordinateTolerance)
				continue;
			for (const BlockPlan& secondPlan : plans) {
				if (secondPlan.source->trackId != second->trackId
					|| second->xKm < secondPlan.startKm - kCoordinateTolerance
					|| second->xKm > secondPlan.endKm + kCoordinateTolerance)
					continue;
				SceneSectionDescriptor section;
				section.id = nativeRuntimeBlockId(firstPlan.source->id) + "-" + firstX + "/"
					+ nativeRuntimeBlockId(secondPlan.source->id) + "-" + secondX;
				section.sourceConnectionId = connection.id;
				section.firstBlockId = firstPlan.source->id;
				section.secondBlockId = secondPlan.source->id;
				section.firstTrackId = firstPlan.source->trackId;
				section.secondTrackId = secondPlan.source->trackId;
				section.startKm = firstPlan.startKm;
				section.endKm = secondPlan.endKm;
				section.firstConnectionKm = first->xKm;
				section.secondConnectionKm = second->xKm;
				section.startNodeId = nodeAt(*firstPlan.chain, firstPlan.startKm);
				section.endNodeId = nodeAt(*secondPlan.chain, secondPlan.endKm);
				for (const SceneNode* node : firstPlan.chain->nodes)
					if (node->xKm <= first->xKm + kCoordinateTolerance
						&& node->xKm >= firstPlan.startKm - kCoordinateTolerance)
						section.nodeIds.push_back(node->id);
				section.nodeIds.push_back(second->id);
				for (const SceneNode* node : secondPlan.chain->nodes)
					if (node->xKm > second->xKm + kCoordinateTolerance
						&& node->xKm <= secondPlan.endKm + kCoordinateTolerance)
						section.nodeIds.push_back(node->id);
				section.connectionDerived = true;
				section.arcCount = 1;
				for (const SceneArc* arc : firstPlan.chain->arcs) {
					const double begin = std::max(firstPlan.startKm, nodesById.at(arc->fromNodeId)->xKm);
					const double end = std::min(firstPlan.endKm, nodesById.at(arc->toNodeId)->xKm);
					if (end > begin + kCoordinateTolerance
						&& end <= first->xKm + kCoordinateTolerance)
						++section.arcCount;
				}
				for (const SceneArc* arc : secondPlan.chain->arcs) {
					const double begin = std::max(secondPlan.startKm, nodesById.at(arc->fromNodeId)->xKm);
					const double end = std::min(secondPlan.endKm, nodesById.at(arc->toNodeId)->xKm);
					if (end > begin + kCoordinateTolerance
						&& end > second->xKm + kCoordinateTolerance)
						++section.arcCount;
				}
				sections.push_back(std::move(section));
			}
		}
	}
	return {SceneSectionList(std::move(sections))};
}

SceneBlockExtent sceneBlockExtent(const SceneSectionInventory& inventory, const std::string& trackId) {
	SceneBlockExtent extent;
	for (const SceneSectionDescriptor& section : inventory.sections) {
		if (section.connectionDerived || (!trackId.empty() && section.firstTrackId != trackId))
			continue;
		extent.startKm = extent.found ? std::min(extent.startKm, section.startKm) : section.startKm;
		extent.endKm = extent.found ? std::max(extent.endKm, section.endKm) : section.endKm;
		extent.found = true;
	}
	return extent;
}

bool sceneSectionsOverlap(const std::string& leftId, double leftStart, double leftEnd,
	const std::string& rightId, double rightStart, double rightEnd) {
	if (!((rightStart >= leftStart && rightStart < leftEnd)
			|| (leftStart >= rightStart && leftStart < rightEnd)))
		return false;
	const auto leftTokens = nativeSectionTokens(leftId);
	const auto rightTokens = nativeSectionTokens(rightId);
	return std::any_of(leftTokens.begin(), leftTokens.end(), [&rightTokens](const std::string& token) {
		return std::find(rightTokens.begin(), rightTokens.end(), token) != rightTokens.end();
	});
}

int sceneRouteDirection(const SceneModel& scene,
	const std::vector<const SceneSectionDescriptor*>& sections) {
	if (sections.empty())
		return 0;
	if (sections.size() == 1)
		return 1;
	const bool hasLegacyImport = std::any_of(scene.importReport.begin(), scene.importReport.end(),
		[](const SceneImportReportRow& row) { return row.category == "legacy_root"; });
	bool forward = false;
	bool reverse = false;
	int preferredDirection = 0;
	for (std::size_t index = 1; index < sections.size(); ++index) {
		const SceneSectionTransition transition = classifySceneSectionTransition(scene,
			*sections[index - 1], *sections[index]);
		forward = forward || transition.joinsForward;
		reverse = reverse || transition.joinsReverse;
		if (forward && reverse)
			return 0;
		if (transition.joinsForward || transition.joinsReverse)
			continue;
		if (transition.regionJump && hasLegacyImport) {
			if (preferredDirection == 0 && forward != reverse)
				preferredDirection = forward ? 1 : -1;
			forward = false;
			reverse = false;
			continue;
		}
		return 0;
	}
	if (preferredDirection != 0)
		return preferredDirection;
	if (forward != reverse)
		return forward ? 1 : -1;
	return sections.front()->startKm < sections.back()->startKm ? 1 : -1;
}

SceneRouteTraversal buildSceneRouteTraversal(const SceneModel& scene, const SceneRoute& route) {
	return buildSceneRouteTraversal(scene, route, buildSceneSectionInventory(scene));
}

SceneRouteTraversal buildSceneRouteTraversal(const SceneModel& scene, const SceneRoute& route,
	const SceneSectionInventory& inventory) {
	SceneRouteTraversal traversal;
	std::vector<const SceneSectionDescriptor*> sections;
	sections.reserve(route.blocks.size());
	for (const std::string& reference : route.blocks) {
		const SceneSectionDescriptor* section = inventory.resolve(reference);
		if (section == nullptr)
			return traversal;
		sections.push_back(section);
	}
	traversal.direction = sceneRouteDirection(scene, sections);
	if (sections.empty() || traversal.direction == 0)
		return traversal;

	std::unordered_map<std::string, const SceneNode*> nodesById;
	for (const auto& node : scene.nodes)
		nodesById.emplace(node.id, &node);
	std::vector<double> starts;
	std::vector<double> ends;
	starts.reserve(sections.size());
	ends.reserve(sections.size());
	for (const SceneSectionDescriptor* section : sections) {
		starts.push_back(section->startKm);
		ends.push_back(section->endKm);
	}
	for (std::size_t index = 1; index < sections.size(); ++index) {
		if (!sections[index - 1]->connectionDerived || !sections[index]->connectionDerived
			|| !sceneSectionsOverlap(sections[index - 1]->id, starts[index - 1], ends[index - 1],
				sections[index]->id, starts[index], ends[index]))
			continue;
		double cuttingPosition = 0.0;
		if (traversal.direction > 0) {
			cuttingPosition = (sections[index]->firstConnectionKm
								  - sections[index - 1]->secondConnectionKm)
					/ 2.0
				+ sections[index - 1]->secondConnectionKm;
			if (cuttingPosition > starts[index - 1] && cuttingPosition < ends[index - 1])
				ends[index - 1] = cuttingPosition;
			if (cuttingPosition > starts[index] && cuttingPosition < ends[index])
				starts[index] = cuttingPosition;
		} else {
			cuttingPosition = (sections[index - 1]->firstConnectionKm
								  - sections[index]->secondConnectionKm)
					/ 2.0
				+ sections[index]->secondConnectionKm;
			if (cuttingPosition > starts[index - 1] && cuttingPosition < ends[index - 1])
				starts[index - 1] = cuttingPosition;
			if (cuttingPosition > starts[index] && cuttingPosition < ends[index])
				ends[index] = cuttingPosition;
		}
	}

	std::unordered_map<std::string, std::vector<std::pair<std::string, std::string>>> platformBindings;
	for (const auto& station : scene.stations)
		for (const auto& platform : station.platforms)
			for (const std::string& nodeId : platform.nodeIds)
				platformBindings[nodeId].emplace_back(station.id, platform.id);
	std::unordered_map<std::string, std::vector<std::string>> positionedStations;
	for (const auto& station : scene.stations) {
		if (!station.hasPosition || !station.platforms.empty())
			continue;
		for (const auto& node : scene.nodes)
			if (std::fabs(node.xKm - station.positionKm) <= kCoordinateTolerance)
				positionedStations[node.id].push_back(station.id);
	}

	std::string previousRawNodeId;
	for (std::size_t sectionIndex = 0; sectionIndex < sections.size(); ++sectionIndex) {
		std::vector<std::string> nodeIds = filterSectionNodes(*sections[sectionIndex], nodesById,
			starts[sectionIndex], ends[sectionIndex]);
		if (traversal.direction < 0)
			std::reverse(nodeIds.begin(), nodeIds.end());
		for (const std::string& nodeId : nodeIds) {
			const bool adjacentRawBoundary = !previousRawNodeId.empty() && previousRawNodeId == nodeId;
			if (adjacentRawBoundary)
				continue;
			std::vector<std::pair<std::string, std::string>> bindings;
			const auto platformIt = platformBindings.find(nodeId);
			if (platformIt != platformBindings.end())
				bindings = platformIt->second;
			const auto positionIt = positionedStations.find(nodeId);
			if (bindings.empty() && positionIt != positionedStations.end())
				for (const std::string& stationId : positionIt->second)
					bindings.emplace_back(stationId, std::string());
			if (bindings.empty()) {
				previousRawNodeId = nodeId;
				continue;
			}
			for (const auto& binding : bindings) {
				traversal.visits.push_back({sections[sectionIndex]->id, nodeId,
					binding.first, binding.second, sectionIndex});
			}
			previousRawNodeId = nodeId;
		}
	}
	traversal.resolved = true;
	return traversal;
}

SceneRouteStations sceneRouteStations(const SceneModel& scene, const SceneRoute& route,
	const SceneSectionInventory& inventory) {
	const SceneRouteTraversal traversal = buildSceneRouteTraversal(scene, route, inventory);
	SceneRouteStations result;
	result.resolved = traversal.resolved;
	result.direction = traversal.direction;
	std::string previousStation;
	for (const auto& visit : traversal.visits) {
		if (visit.stationId == previousStation)
			continue;
		previousStation = visit.stationId;
		result.stationIds.push_back(visit.stationId);
	}
	return result;
}

std::vector<SceneStopResolution> resolveSceneServiceStops(const SceneModel& scene,
	const SceneService& service, const SceneRouteTraversal& traversal) {
	std::vector<SceneStopResolution> result;
	result.reserve(service.stops.size());
	std::size_t cursor = 0;
	for (const SceneStop& stop : service.stops) {
		SceneStopResolution resolution;
		if (!traversal.resolved) {
			resolution.status = SceneStopResolutionStatus::UnresolvedRoute;
			result.push_back(std::move(resolution));
			continue;
		}
		const bool stationKnown = std::any_of(scene.stations.begin(), scene.stations.end(),
			[&stop](const SceneStation& station) { return station.id == stop.stationId; });
		if (!stationKnown) {
			resolution.status = SceneStopResolutionStatus::UnknownStation;
			result.push_back(std::move(resolution));
			continue;
		}
		std::vector<std::size_t> after;
		std::vector<std::size_t> before;
		for (std::size_t index = 0; index < traversal.visits.size(); ++index) {
			const SceneRouteVisit& visit = traversal.visits[index];
			if (visit.stationId != stop.stationId)
				continue;
			if (index >= cursor)
				after.push_back(index);
			else
				before.push_back(index);
		}
		for (const std::size_t index : after)
			addCandidatePlatform(resolution.candidatePlatformIds,
				traversal.visits[index].platformId);
		if (stop.platformId.empty()) {
			if (resolution.candidatePlatformIds.size() > 1) {
				resolution.status = SceneStopResolutionStatus::AmbiguousPlatform;
			} else if (resolution.candidatePlatformIds.size() == 1) {
				for (const std::size_t index : after) {
					if (traversal.visits[index].platformId != resolution.candidatePlatformIds.front())
						continue;
					resolution.status = SceneStopResolutionStatus::Resolved;
					resolution.visitIndex = index;
					resolution.sectionIndex = traversal.visits[index].sectionIndex;
					resolution.nodeId = traversal.visits[index].nodeId;
					resolution.sectionId = traversal.visits[index].sectionId;
					break;
				}
			} else if (!before.empty()) {
				resolution.status = SceneStopResolutionStatus::OutOfOrder;
			} else {
				resolution.status = SceneStopResolutionStatus::OffRouteContext;
			}
		} else {
			for (const std::size_t index : after) {
				if (traversal.visits[index].platformId != stop.platformId)
					continue;
				resolution.status = SceneStopResolutionStatus::Resolved;
				resolution.visitIndex = index;
				resolution.sectionIndex = traversal.visits[index].sectionIndex;
				resolution.nodeId = traversal.visits[index].nodeId;
				resolution.sectionId = traversal.visits[index].sectionId;
				break;
			}
			if (resolution.status != SceneStopResolutionStatus::Resolved) {
				const bool seenPlatform = std::any_of(traversal.visits.begin(), traversal.visits.end(),
					[&stop](const SceneRouteVisit& visit) {
						return visit.stationId == stop.stationId && visit.platformId == stop.platformId;
					});
				resolution.status = seenPlatform && !before.empty()
					? SceneStopResolutionStatus::OutOfOrder
					: SceneStopResolutionStatus::InvalidPlatform;
			}
		}
		if (resolution.status == SceneStopResolutionStatus::Resolved)
			cursor = resolution.visitIndex + 1;
		result.push_back(std::move(resolution));
	}
	return result;
}

const SceneSectionSignalling* SceneSignallingAnalysis::section(const std::string& sectionId) const {
	const auto found = sectionIndex.find(sectionId);
	return found == sectionIndex.end() ? nullptr : &sections[found->second];
}

SceneSignallingAnalysis analyzeSignallingAreas(const SceneModel& scene, const SceneSectionInventory& inventory) {
	SceneSignallingAnalysis result;
	result.areas.resize(scene.signallingAreas.size());

	std::unordered_set<std::string> routeSectionIds;
	for (const SceneRoute& route : scene.routes) {
		for (const std::string& token : route.blocks) {
			const SceneSectionDescriptor* section = inventory.resolve(token);
			if (section != nullptr)
				routeSectionIds.insert(section->id);
		}
	}

	std::unordered_set<std::string> seenSectionIds;
	for (const SceneSectionDescriptor& section : inventory.sections) {
		if (!seenSectionIds.insert(section.id).second)
			continue;
		SceneSectionSignalling entry;
		entry.sectionId = section.id;
		entry.onRoute = routeSectionIds.count(section.id) != 0;
		for (const bool trackScoped : {false, true}) {
			std::size_t first = SceneSectionSignalling::kNoArea;
			for (std::size_t index = 0; index < scene.signallingAreas.size(); ++index) {
				const SceneSignallingArea& area = scene.signallingAreas[index];
				if (!std::isfinite(area.startKm) || !std::isfinite(area.endKm) || !(area.startKm < area.endKm)
					|| !isValidSignallingLevel(area.level) || area.trackId.empty() == trackScoped)
					continue;
				if (trackScoped && area.trackId != section.firstTrackId && area.trackId != section.secondTrackId)
					continue;
				SceneAreaSignalling& areaResult = result.areas[index];
				if (section.startKm < area.startKm - kCoordinateTolerance
					&& section.endKm > area.startKm + kCoordinateTolerance)
					areaResult.sectionsSplitByStart.push_back(section.id);
				if (section.endKm > area.endKm + kCoordinateTolerance
					&& section.startKm < area.endKm - kCoordinateTolerance)
					areaResult.sectionsSplitByEnd.push_back(section.id);
				if (section.startKm < area.startKm - kCoordinateTolerance
					|| section.endKm > area.endKm + kCoordinateTolerance)
					continue;
				++areaResult.sectionCount;
				if (entry.onRoute)
					++areaResult.routeSectionCount;
				if (first == SceneSectionSignalling::kNoArea)
					first = index;
				else if (scene.signallingAreas[first].level != area.level)
					entry.conflicts.push_back({first, index, trackScoped});
			}
			if (first != SceneSectionSignalling::kNoArea) {
				entry.decidingArea = first;
				entry.level = scene.signallingAreas[first].level;
			}
		}
		result.sectionIndex[entry.sectionId] = result.sections.size();
		result.sections.push_back(std::move(entry));
	}
	return result;
}

SceneTrackClosureResolution resolveTrackPathSections(const SceneModel& scene, const SceneSectionInventory& inventory,
	const std::string& fromNodeId, const std::string& toNodeId) {
	SceneTrackClosureResolution result;
	std::unordered_map<std::string, const SceneNode*> nodesById;
	for (const SceneNode& node : scene.nodes)
		if (!node.id.empty())
			nodesById.emplace(node.id, &node);

	if (fromNodeId.empty() || nodesById.count(fromNodeId) == 0) {
		result.status = SceneTrackClosureStatus::UnknownFromNode;
		result.failedReference = fromNodeId;
		return result;
	}
	if (toNodeId.empty() || nodesById.count(toNodeId) == 0) {
		result.status = SceneTrackClosureStatus::UnknownToNode;
		result.failedReference = toNodeId;
		return result;
	}
	if (fromNodeId == toNodeId) {
		result.status = SceneTrackClosureStatus::SameNode;
		result.failedReference = toNodeId;
		return result;
	}

	struct PathEdge {
		bool isConnection = false;
		std::size_t sourceIndex = 0;
		std::string to;
	};
	std::unordered_map<std::string, std::vector<PathEdge>> outgoing;
	for (std::size_t index = 0; index < scene.arcs.size(); ++index) {
		const SceneArc& arc = scene.arcs[index];
		if (arc.fromNodeId != arc.toNodeId && nodesById.count(arc.fromNodeId) != 0 && nodesById.count(arc.toNodeId) != 0)
			outgoing[arc.fromNodeId].push_back({false, index, arc.toNodeId});
	}
	for (std::size_t index = 0; index < scene.connections.size(); ++index) {
		const SceneConnection& connection = scene.connections[index];
		const auto fromIt = nodesById.find(connection.fromNodeId);
		const auto toIt = nodesById.find(connection.toNodeId);
		if (fromIt == nodesById.end() || toIt == nodesById.end())
			continue;
		const SceneNode* low = fromIt->second;
		const SceneNode* high = toIt->second;
		if (low->xKm > high->xKm)
			std::swap(low, high);
		if (low->xKm < high->xKm)
			outgoing[low->id].push_back({true, index, high->id});
	}

	// Counts simple directed paths from start to goal, capped at 2. Valid track chains and xKm-increasing connections form a DAG.
	auto countDirected = [&outgoing](const std::string& start, const std::string& goal,
							 std::unordered_map<std::string, int>& memo) {
		memo.clear();
		auto dfs = [&](auto& self, const std::string& current) -> int {
			if (current == goal)
				return 1;
			const auto found = memo.find(current);
			if (found != memo.end())
				return found->second < 0 ? 0 : found->second;
			memo[current] = -1;
			int ways = 0;
			const auto edgeIt = outgoing.find(current);
			if (edgeIt != outgoing.end()) {
				for (const PathEdge& edge : edgeIt->second) {
					ways += self(self, edge.to);
					if (ways >= 2) {
						ways = 2;
						break;
					}
				}
			}
			memo[current] = ways;
			return ways;
		};
		return dfs(dfs, start);
	};

	std::unordered_map<std::string, int> fwdMemo;
	std::unordered_map<std::string, int> revMemo;
	const int fwdWays = countDirected(fromNodeId, toNodeId, fwdMemo);
	const int revWays = countDirected(toNodeId, fromNodeId, revMemo);
	const int totalWays = std::min(2, fwdWays + revWays);
	if (totalWays == 0) {
		result.status = SceneTrackClosureStatus::MissingPath;
		return result;
	}
	if (totalWays > 1) {
		result.status = SceneTrackClosureStatus::AmbiguousPath;
		return result;
	}

	const bool useForward = fwdWays == 1;
	const std::string& startId = useForward ? fromNodeId : toNodeId;
	const std::string& goalId = useForward ? toNodeId : fromNodeId;
	const std::unordered_map<std::string, int>& activeMemo = useForward ? fwdMemo : revMemo;
	std::vector<PathEdge> pathEdges;
	std::unordered_set<std::string> visited;
	std::string current = startId;
	while (current != goalId && visited.insert(current).second) {
		const auto edgeIt = outgoing.find(current);
		if (edgeIt == outgoing.end())
			break;
		const PathEdge* chosen = nullptr;
		for (const PathEdge& edge : edgeIt->second) {
			const bool reachesGoal = edge.to == goalId
				|| (activeMemo.count(edge.to) != 0 && activeMemo.at(edge.to) == 1);
			if (reachesGoal) {
				chosen = &edge;
				break;
			}
		}
		if (chosen == nullptr)
			break;
		pathEdges.push_back(*chosen);
		current = chosen->to;
	}
	if (current != goalId) {
		result.status = SceneTrackClosureStatus::MissingPath;
		return result;
	}

	auto arcSections = [&](const SceneArc& arc) {
		std::vector<const SceneSectionDescriptor*> matched;
		const SceneNode* fromNode = nodesById.at(arc.fromNodeId);
		const SceneNode* toNode = nodesById.at(arc.toNodeId);
		const double lowKm = std::min(fromNode->xKm, toNode->xKm);
		const double highKm = std::max(fromNode->xKm, toNode->xKm);
		const bool positive = highKm > lowKm + kCoordinateTolerance;
		for (const SceneSectionDescriptor& section : inventory.sections) {
			if (section.connectionDerived || section.firstTrackId != arc.trackId)
				continue;
			const bool covers = positive
				? (section.endKm > lowKm + kCoordinateTolerance && section.startKm < highKm - kCoordinateTolerance)
				: (section.startKm <= lowKm + kCoordinateTolerance && section.endKm >= lowKm - kCoordinateTolerance);
			if (covers)
				matched.push_back(&section);
		}
		return matched;
	};

	std::unordered_set<std::string> added;
	auto appendSection = [&result, &added](const std::string& id) {
		if (!id.empty() && added.insert(id).second)
			result.sectionIds.push_back(id);
	};

	for (std::size_t step = 0; step < pathEdges.size(); ++step) {
		const PathEdge& edge = pathEdges[step];
		if (!edge.isConnection) {
			for (const SceneSectionDescriptor* section : arcSections(scene.arcs[edge.sourceIndex]))
				appendSection(section->id);
			continue;
		}
		const SceneConnection& connection = scene.connections[edge.sourceIndex];
		std::vector<const SceneSectionDescriptor*> candidates;
		for (const SceneSectionDescriptor& section : inventory.sections)
			if (section.connectionDerived && section.sourceConnectionId == connection.id)
				candidates.push_back(&section);
		if (candidates.size() == 1) {
			appendSection(candidates.front()->id);
		} else if (candidates.size() > 1) {
			std::unordered_set<std::string> prevBlocks;
			if (step > 0 && !pathEdges[step - 1].isConnection)
				for (const SceneSectionDescriptor* section : arcSections(scene.arcs[pathEdges[step - 1].sourceIndex]))
					prevBlocks.insert(section->sourceBlockId);
			std::unordered_set<std::string> nextBlocks;
			if (step + 1 < pathEdges.size() && !pathEdges[step + 1].isConnection)
				for (const SceneSectionDescriptor* section : arcSections(scene.arcs[pathEdges[step + 1].sourceIndex]))
					nextBlocks.insert(section->sourceBlockId);
			bool matchedAny = false;
			for (const SceneSectionDescriptor* section : candidates) {
				const bool matchFirst = prevBlocks.empty() || prevBlocks.count(section->firstBlockId) != 0;
				const bool matchSecond = nextBlocks.empty() || nextBlocks.count(section->secondBlockId) != 0;
				if (matchFirst && matchSecond) {
					appendSection(section->id);
					matchedAny = true;
				}
			}
			if (!matchedAny)
				for (const SceneSectionDescriptor* section : candidates)
					appendSection(section->id);
		}
	}

	if (result.sectionIds.empty()) {
		result.status = SceneTrackClosureStatus::NoSectionsOnPath;
		return result;
	}
	result.status = SceneTrackClosureStatus::Resolved;
	return result;
}

SceneTrackClosureResolution resolveTrackClosureSections(const SceneModel& scene, const SceneSectionInventory& inventory,
	const SceneIncident& incident) {
	SceneTrackClosureResolution result;
	const bool hasSections = !incident.sections.empty();
	const bool hasNodes = !incident.fromNodeId.empty() || !incident.toNodeId.empty();
	if (!hasSections && !hasNodes) {
		result.status = SceneTrackClosureStatus::Empty;
		return result;
	}
	if (hasSections && hasNodes) {
		result.status = SceneTrackClosureStatus::MixedScope;
		return result;
	}
	if (hasNodes)
		return resolveTrackPathSections(scene, inventory, incident.fromNodeId, incident.toNodeId);

	std::unordered_set<std::string> added;
	for (std::size_t index = 0; index < incident.sections.size(); ++index) {
		const std::string& reference = incident.sections[index];
		if (inventory.ambiguous(reference)) {
			result.status = SceneTrackClosureStatus::AmbiguousSection;
			result.failedReference = reference;
			result.failedIndex = index;
			result.sectionIds.clear();
			return result;
		}
		const SceneSectionDescriptor* section = inventory.resolve(reference);
		if (section == nullptr) {
			result.status = SceneTrackClosureStatus::UnknownSection;
			result.failedReference = reference;
			result.failedIndex = index;
			result.sectionIds.clear();
			return result;
		}
		if (added.insert(section->id).second)
			result.sectionIds.push_back(section->id);
	}
	result.status = SceneTrackClosureStatus::Resolved;
	return result;
}

SceneTrackClosureResolution resolveClosedTrackSections(const SceneModel& scene, const SceneSectionInventory& inventory,
	const SceneIncident& incident) {
	SceneTrackClosureResolution result = resolveTrackClosureSections(scene, inventory, incident);
	if (result.status != SceneTrackClosureStatus::Resolved)
		return result;
	std::unordered_set<std::string> closedBlocks;
	std::unordered_set<std::string> added(result.sectionIds.begin(), result.sectionIds.end());
	for (const std::string& id : result.sectionIds) {
		const SceneSectionDescriptor* section = inventory.exact(id);
		if (section != nullptr && !section->connectionDerived)
			closedBlocks.insert(section->sourceBlockId);
	}
	if (closedBlocks.empty())
		return result;
	const auto addSwitch = [&](const SceneSectionDescriptor& section) {
		if (section.connectionDerived && added.insert(section.id).second)
			result.sectionIds.push_back(section.id);
	};
	for (const SceneSectionDescriptor& section : inventory.sections)
		if (section.connectionDerived
			&& (closedBlocks.count(section.firstBlockId) > 0 || closedBlocks.count(section.secondBlockId) > 0))
			addSwitch(section);
	for (const SceneBlockDependency& dependency : scene.blockDependencies) {
		const SceneSectionDescriptor* block = inventory.resolve(dependency.block);
		const SceneSectionDescriptor* dependent = inventory.resolve(dependency.dependsOn);
		if (block != nullptr && dependent != nullptr && !block->connectionDerived
			&& closedBlocks.count(block->sourceBlockId) > 0)
			addSwitch(*dependent);
	}
	return result;
}
