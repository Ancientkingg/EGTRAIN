#include "scene/TrackPreview.h"

#include "scene/SectionInventory.h"
#include "scene/SceneModel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

constexpr double kVirtualSwitchSpanKm = 0.030;
constexpr double kVirtualSwitchToleranceKm = 0.0001;
constexpr double kGeographicTrackSeparation = 0.0006;
// Measured historical projection-time width was 100 in all three reference cases.
// This fixed convention is independent of the current widget and Fit transform.
constexpr double kHistoricalDegreeUnits = 800000.0 * 100.0 / 360.0;
constexpr double kPi = 3.14159265358979323846;

bool mapPreviewX(double rawX, const std::vector<std::pair<double, double>>& anchors,
	double& displayX) {
	if (anchors.size() < 2)
		return false;

	const auto right = std::upper_bound(anchors.begin(), anchors.end(), rawX,
		[](double value, const auto& anchor) { return value < anchor.first; });
	const auto left = right == anchors.begin() ? anchors.begin()
											   : (right == anchors.end() ? right - 2 : right - 1);
	const auto next = right == anchors.begin() ? right + 1
											   : (right == anchors.end() ? right - 1 : right);
	const double span = next->first - left->first;
	if (!(span > 0.0))
		return false;
	displayX = left->second + (rawX - left->first) * (next->second - left->second) / span;
	return std::isfinite(displayX);
}

// The anchors that the station views of the region give: the chainage of each station on the tracks of the region with
// its longitude (x) and its projected latitude (y), sorted and with one anchor for each chainage. False when a station
// view of the region has no usable position, or when two of them put different places at one chainage.
bool regionAnchors(const SceneModel& scene, int region, std::vector<std::pair<double, double>>& uniqueXAnchors,
	std::vector<std::pair<double, double>>& uniqueYAnchors) {
	std::vector<std::pair<double, double>> xAnchors;
	std::vector<std::pair<double, double>> yAnchors;
	bool valid = true;
	for (const auto& station : scene.stationViews) {
		for (const auto& stationRegion : station.regions) {
			if (stationRegion.first != region)
				continue;
			if (!std::isfinite(station.latitude) || station.latitude <= -90.0
				|| station.latitude >= 90.0 || !std::isfinite(station.longitude)
				|| !std::isfinite(stationRegion.second)) {
				valid = false;
				break;
			}
			const double displayY = -std::log(std::tan(kPi / 4.0
										+ station.latitude * kPi / 360.0))
				* 180.0 / kPi;
			if (!std::isfinite(displayY)) {
				valid = false;
				break;
			}
			xAnchors.emplace_back(stationRegion.second, station.longitude);
			yAnchors.emplace_back(stationRegion.second, displayY);
		}
		if (!valid)
			break;
	}
	std::sort(xAnchors.begin(), xAnchors.end());
	std::sort(yAnchors.begin(), yAnchors.end());
	for (const auto& anchor : xAnchors) {
		if (!uniqueXAnchors.empty() && anchor.first == uniqueXAnchors.back().first) {
			if (anchor.second != uniqueXAnchors.back().second)
				valid = false;
			continue;
		}
		uniqueXAnchors.push_back(anchor);
	}
	for (const auto& anchor : yAnchors) {
		if (!uniqueYAnchors.empty() && anchor.first == uniqueYAnchors.back().first) {
			if (anchor.second != uniqueYAnchors.back().second)
				valid = false;
			continue;
		}
		uniqueYAnchors.push_back(anchor);
	}
	return valid;
}

void addTrackLine(const SceneModel& scene, const SceneTrack& source,
	const std::unordered_map<std::string, const SceneNode*>& nodesById,
	TrackPreviewResult& result) {
	std::vector<const SceneNode*> nodes;
	for (const auto& node : scene.nodes)
		if (node.trackId == source.id)
			nodes.push_back(&node);

	std::unordered_map<std::string, std::vector<const SceneArc*>> outgoing;
	std::unordered_map<std::string, int> incoming;
	std::size_t arcCount = 0;
	for (const SceneNode* node : nodes)
		incoming[node->id] = 0;
	for (const auto& arc : scene.arcs) {
		if (arc.trackId != source.id)
			continue;
		++arcCount;
		outgoing[arc.fromNodeId].push_back(&arc);
		++incoming[arc.toNodeId];
	}

	std::vector<const SceneNode*> orderedNodes;
	std::vector<const SceneNode*> starts;
	for (const SceneNode* node : nodes)
		if (incoming[node->id] == 0)
			starts.push_back(node);
	if (starts.size() == 1) {
		const SceneNode* current = starts.front();
		std::unordered_set<std::string> visited;
		while (current && visited.insert(current->id).second) {
			orderedNodes.push_back(current);
			const auto next = outgoing.find(current->id);
			if (next == outgoing.end() || next->second.size() != 1)
				break;
			const auto target = nodesById.find(next->second.front()->toNodeId);
			current = target == nodesById.end() ? nullptr : target->second;
		}
	}
	if (orderedNodes.size() != nodes.size() || orderedNodes.size() != arcCount + 1) {
		std::sort(nodes.begin(), nodes.end(), [](const SceneNode* left, const SceneNode* right) {
			if (left->xKm != right->xKm)
				return left->xKm < right->xKm;
			return left->id < right->id;
		});
		orderedNodes = std::move(nodes);
	}
	if (orderedNodes.size() < 2)
		return;

	TrackPreviewLine line;
	line.id = source.id;
	line.points.reserve(orderedNodes.size());
	for (const SceneNode* node : orderedNodes)
		line.points.push_back({node->xKm, node->yKm, node->id, node->xKm});
	result.lines.push_back(std::move(line));
}

bool legacyDoubleSwitchTrack(const SceneModel& scene, const std::string& trackId,
	double& firstX, double& lastX) {
	std::size_t arcCount = 0;
	bool hasNode = false;
	firstX = std::numeric_limits<double>::infinity();
	lastX = -std::numeric_limits<double>::infinity();
	for (const auto& arc : scene.arcs)
		if (arc.trackId == trackId)
			++arcCount;
	for (const auto& node : scene.nodes) {
		if (node.trackId != trackId)
			continue;
		hasNode = true;
		firstX = std::min(firstX, node.xKm);
		lastX = std::max(lastX, node.xKm);
	}
	return arcCount == 3 && hasNode
		&& std::fabs(lastX - firstX - kVirtualSwitchSpanKm) < kVirtualSwitchToleranceKm;
}

// The lowest and the highest chainage of the part of the line that is drawn: the whole line, and a double switch
// without its first and last arc. False when no part of the line is drawn.
bool drawnChainages(const TrackPreviewLine& line, double& low, double& high) {
	const std::size_t skip = line.doubleSwitch ? 1 : 0;
	const std::size_t fewest = line.doubleSwitch ? 4 : 1;
	if (line.points.size() < fewest)
		return false;
	const auto [lowest, highest] = std::minmax_element(line.points.begin() + skip, line.points.end() - skip,
		[](const TrackPreviewPoint& left, const TrackPreviewPoint& right) { return left.rawX < right.rawX; });
	low = lowest->rawX;
	high = highest->rawX;
	return true;
}

// Moves the lines that no view places, already in normalized units, to the placed network: onto the node of a
// connection to a placed line, or else below the network. placed marks the lines of the network.
void placeUnplacedLines(TrackPreviewResult& preview, std::vector<bool> placed) {
	const auto lineIndex = [&preview](const std::string& trackId) {
		for (std::size_t index = 0; index < preview.lines.size(); ++index)
			if (preview.lines[index].id == trackId)
				return index;
		return preview.lines.size();
	};
	const auto translate = [](TrackPreviewLine& line, double dx, double dy) {
		for (auto& point : line.points) {
			point.x += dx;
			point.y += dy;
		}
	};
	double minX = std::numeric_limits<double>::infinity();
	double maxY = -std::numeric_limits<double>::infinity();
	double minY = std::numeric_limits<double>::infinity();
	for (std::size_t index = 0; index < preview.lines.size(); ++index) {
		if (!placed[index])
			continue;
		for (const auto& point : preview.lines[index].points) {
			minX = std::min(minX, point.x);
			minY = std::min(minY, point.y + preview.lines[index].displayOffset);
			maxY = std::max(maxY, point.y + preview.lines[index].displayOffset);
		}
	}
	for (bool progress = true; progress;) {
		progress = false;
		for (const auto& connection : preview.connections) {
			const std::size_t first = lineIndex(connection.firstTrackId);
			const std::size_t second = lineIndex(connection.secondTrackId);
			if (first == preview.lines.size() || second == preview.lines.size() || placed[first] == placed[second])
				continue;
			const std::size_t fixed = placed[first] ? first : second;
			const std::size_t moving = placed[first] ? second : first;
			const std::string& fixedNode = placed[first] ? connection.firstNodeId : connection.secondNodeId;
			const std::string& movingNode = placed[first] ? connection.secondNodeId : connection.firstNodeId;
			TrackPreviewPoint target;
			TrackPreviewPoint source;
			if (!trackPreviewPointAtNode(preview.lines[fixed], fixedNode, target)
				|| !trackPreviewPointAtNode(preview.lines[moving], movingNode, source))
				continue;
			translate(preview.lines[moving], target.x - source.x,
				target.y + preview.lines[fixed].displayOffset - source.y);
			placed[moving] = true;
			progress = true;
		}
	}
	if (!std::isfinite(minX))
		return;
	const double gap = std::max(maxY - minY, 1.0) * 0.05;
	double top = maxY + gap;
	for (std::size_t index = 0; index < preview.lines.size(); ++index) {
		if (placed[index])
			continue;
		TrackPreviewLine& line = preview.lines[index];
		double lineMinX = std::numeric_limits<double>::infinity();
		double lineMinY = std::numeric_limits<double>::infinity();
		double lineMaxY = -std::numeric_limits<double>::infinity();
		for (const auto& point : line.points) {
			lineMinX = std::min(lineMinX, point.x);
			lineMinY = std::min(lineMinY, point.y);
			lineMaxY = std::max(lineMaxY, point.y);
		}
		if (!std::isfinite(lineMinX) || !std::isfinite(lineMinY) || !std::isfinite(lineMaxY))
			continue;
		translate(line, minX - lineMinX, top - lineMinY);
		top += lineMaxY - lineMinY + gap;
	}
}

} // namespace

bool regionCanPlaceTracks(const SceneModel& scene, int region) {
	std::vector<std::pair<double, double>> xAnchors;
	std::vector<std::pair<double, double>> yAnchors;
	return regionAnchors(scene, region, xAnchors, yAnchors) && xAnchors.size() >= 2 && yAnchors.size() >= 2;
}

TrackPreviewResult loadTrackPreview(const SceneModel& scene) {
	TrackPreviewResult result;
	std::unordered_map<std::string, const SceneNode*> nodesById;
	for (const auto& node : scene.nodes)
		if (!node.id.empty())
			nodesById.emplace(node.id, &node);

	for (const auto& track : scene.tracks) {
		const auto view = std::find_if(scene.trackViews.begin(), scene.trackViews.end(),
			[&track](const SceneTrackView& candidate) { return candidate.trackId == track.id; });
		if (view == scene.trackViews.end() || view->visible)
			addTrackLine(scene, track, nodesById, result);
	}

	if (result.lines.size() > 1) {
		double minX = std::numeric_limits<double>::infinity();
		double maxX = -std::numeric_limits<double>::infinity();
		double minY = std::numeric_limits<double>::infinity();
		double maxY = -std::numeric_limits<double>::infinity();
		for (const auto& line : result.lines) {
			for (const auto& point : line.points) {
				minX = std::min(minX, point.x);
				maxX = std::max(maxX, point.x);
				minY = std::min(minY, point.y);
				maxY = std::max(maxY, point.y);
			}
		}
		if (std::isfinite(minX) && std::fabs(maxY - minY) <= 1e-9) {
			const double step = (maxX - minX) * 0.2
				/ static_cast<double>(result.lines.size() - 1);
			const double middle = static_cast<double>(result.lines.size() - 1) / 2.0;
			for (std::size_t index = 0; index < result.lines.size(); ++index)
				result.lines[index].displayOffset = (static_cast<double>(index) - middle) * step;
		}
	}
	for (auto& line : result.lines) {
		const auto view = std::find_if(scene.trackViews.begin(), scene.trackViews.end(),
			[&line](const SceneTrackView& candidate) { return candidate.trackId == line.id; });
		if (view != scene.trackViews.end()) {
			line.doubleSwitch = view->doubleSwitch;
			// The y of the scene runs downwards, so a higher level is drawn above the level before it.
			line.levelSpacing = 0.015;
			line.displayOffset = -static_cast<double>(view->level) * line.levelSpacing;

			std::vector<std::pair<double, double>> uniqueXAnchors;
			std::vector<std::pair<double, double>> uniqueYAnchors;
			bool valid = regionAnchors(scene, view->region, uniqueXAnchors, uniqueYAnchors);
			const bool schematicLayout = valid && uniqueYAnchors.size() >= 2
				&& std::all_of(uniqueYAnchors.begin() + 1, uniqueYAnchors.end(),
					[&uniqueYAnchors](const auto& anchor) {
						return std::fabs(anchor.second - uniqueYAnchors.front().second) <= 1e-9;
					});
			if (schematicLayout && uniqueXAnchors.size() >= 2) {
				std::vector<double> displayXs;
				displayXs.reserve(line.points.size());
				for (const auto& point : line.points) {
					double displayX = 0.0;
					if (!std::isfinite(point.rawX)
						|| !mapPreviewX(point.rawX, uniqueXAnchors, displayX)) {
						valid = false;
						break;
					}
					displayXs.push_back(displayX);
				}
				if (valid) {
					for (std::size_t index = 0; index < line.points.size(); ++index)
						line.points[index].x = displayXs[index];
					line.authoredStationProjection = true;
					const double levelScale = 8.0
						* std::fabs((uniqueXAnchors.back().second - uniqueXAnchors.front().second)
							/ (uniqueXAnchors.back().first - uniqueXAnchors.front().first));
					line.displayOffset *= levelScale;
					line.levelSpacing *= levelScale;
				}
				continue;
			}
			if (valid && uniqueXAnchors.size() >= 2 && uniqueYAnchors.size() >= 2) {
				const double separation = static_cast<double>(view->level)
					* kGeographicTrackSeparation;
				for (std::size_t index = 0; index < uniqueXAnchors.size(); ++index) {
					const std::size_t previous = index == 0 ? 0 : index - 1;
					const std::size_t next = index + 1 == uniqueXAnchors.size() ? index : index + 1;
					const double dx = uniqueXAnchors[next].second - uniqueXAnchors[previous].second;
					const double dy = uniqueYAnchors[next].second - uniqueYAnchors[previous].second;
					const double length = std::hypot(dx, dy);
					if (!(length > 0.0)) {
						valid = false;
						break;
					}
					uniqueXAnchors[index].second += dy / length * separation;
					uniqueYAnchors[index].second -= dx / length * separation;
				}
				if (!valid)
					continue;
				std::vector<std::pair<double, double>> displayPoints;
				displayPoints.reserve(line.points.size());
				for (auto& point : line.points) {
					double displayX = 0.0;
					double displayY = 0.0;
					if (!std::isfinite(point.rawX)
						|| !mapPreviewX(point.rawX, uniqueXAnchors, displayX)
						|| !mapPreviewX(point.rawX, uniqueYAnchors, displayY)) {
						valid = false;
						break;
					}
					displayPoints.emplace_back(displayX, displayY);
				}
				if (valid) {
					line.displayOffset = 0.0;
					line.levelSpacing = 0.0;
					line.authoredStationProjection = true;
					for (std::size_t index = 0; index < line.points.size(); ++index) {
						line.points[index].x = displayPoints[index].first;
						line.points[index].y = displayPoints[index].second;
					}
				}
			}
		}
	}

	const auto visibleTrack = [&result](const std::string& id) {
		return std::any_of(result.lines.begin(), result.lines.end(),
			[&id](const TrackPreviewLine& line) { return line.id == id; });
	};
	for (const auto& connection : scene.connections) {
		const auto first = nodesById.find(connection.fromNodeId);
		const auto second = nodesById.find(connection.toNodeId);
		if (first == nodesById.end() || second == nodesById.end())
			continue;
		if (!visibleTrack(first->second->trackId) || !visibleTrack(second->second->trackId))
			continue;
		TrackPreviewConnection preview;
		preview.id = connection.id;
		preview.firstTrackId = first->second->trackId;
		preview.firstNodeId = first->second->id;
		preview.secondTrackId = second->second->trackId;
		preview.secondNodeId = second->second->id;
		result.connections.push_back(std::move(preview));
	}

	for (const auto& station : scene.stations) {
		const std::string name = sceneStationLabel(station);
		const SceneNode* anchor = nullptr;
		for (const auto& platform : station.platforms) {
			for (const auto& nodeId : platform.nodeIds) {
				const auto node = nodesById.find(nodeId);
				if (node == nodesById.end())
					continue;
				if (anchor == nullptr && visibleTrack(node->second->trackId))
					anchor = node->second;
			}
		}
		if (anchor != nullptr)
			result.stations.push_back({name, anchor->id, anchor->xKm, true, station.id});
		else if (station.hasPosition && std::isfinite(station.positionKm)) {
			result.stations.push_back({name, {}, station.positionKm, false, station.id});
		}
	}

	const SceneSectionInventory sectionInventory = buildSceneSectionInventory(scene);
	const SceneSectionLabels sectionLabels = sceneSectionLabels(sectionInventory);
	const SceneSignallingAnalysis signalling = analyzeSignallingAreas(scene, sectionInventory);
	std::unordered_map<const SceneSectionDescriptor*, std::string> authoredIds;
	for (const SceneSignal& authored : scene.signals)
		if (const SceneSectionDescriptor* section = sectionInventory.resolve(authored.protectedSection)) {
			std::string& ids = authoredIds[section];
			ids += (ids.empty() ? "" : ", ") + authored.id;
		}
	// Adds the signal that protects section at the border where next starts.
	const auto addSignal = [&](const SceneSectionDescriptor& next, const SceneSectionDescriptor& section, bool reversed) {
		std::string label = sectionLabels.label(section.id);
		const auto ids = authoredIds.find(&section);
		std::string name = ids == authoredIds.end() ? label : ids->second + " (" + label + ")";
		// The analysis has an entry for every section of the inventory.
		result.previewSignals.push_back({next.firstTrackId, section.id, next.startNodeId, next.startKm, std::move(label),
			std::move(name), reversed, signalling.section(section.id)->level});
	};
	// The section before the current one on each track, which the reversed signal at the border protects.
	std::unordered_map<std::string, const SceneSectionDescriptor*> previousSections;
	std::unordered_map<std::string, std::pair<double, double>> virtualSwitches;
	for (const auto& section : sectionInventory.sections) {
		if (section.connectionDerived || section.firstTrackId.empty()
			|| !visibleTrack(section.firstTrackId))
			continue;
		const SceneSectionDescriptor* previous = std::exchange(previousSections[section.firstTrackId], &section);
		if (previous == nullptr)
			continue; // The first base section has no runtime signal.

		double firstX = 0.0;
		double lastX = 0.0;
		const auto virtualSwitch = virtualSwitches.emplace(section.firstTrackId,
			std::make_pair(firstX, lastX));
		if (virtualSwitch.second
			&& !legacyDoubleSwitchTrack(scene, section.firstTrackId, firstX, lastX))
			virtualSwitches.erase(virtualSwitch.first);
		else if (virtualSwitch.second)
			virtualSwitch.first->second = {firstX, lastX};

		if (virtualSwitches.count(section.firstTrackId) != 0
			&& std::fabs(section.startKm
				   - (virtualSwitches.at(section.firstTrackId).first
						 + virtualSwitches.at(section.firstTrackId).second)
					   / 2.0)
				< kVirtualSwitchToleranceKm)
			continue;
		addSignal(section, *previous, true);
		addSignal(section, section, false);
	}

	return result;
}

bool trackPreviewPointAtNode(const TrackPreviewLine& line, const std::string& nodeId,
	TrackPreviewPoint& point) {
	for (const auto& candidate : line.points) {
		if (candidate.nodeId == nodeId) {
			point = candidate;
			return true;
		}
	}
	return false;
}

bool trackPreviewPointAtX(const TrackPreviewLine& line, double rawX,
	TrackPreviewPoint& point) {
	if (line.points.empty() || !std::isfinite(rawX))
		return false;

	for (std::size_t index = 1; index < line.points.size(); ++index) {
		const auto& first = line.points[index - 1];
		const auto& second = line.points[index];
		if (rawX < std::min(first.rawX, second.rawX)
			|| rawX > std::max(first.rawX, second.rawX))
			continue;
		const double span = second.rawX - first.rawX;
		const double ratio = span == 0.0 ? 0.0 : (rawX - first.rawX) / span;
		point = first;
		point.nodeId.clear();
		point.rawX = rawX;
		point.x = first.x + ratio * (second.x - first.x);
		point.y = first.y + ratio * (second.y - first.y);
		return std::isfinite(point.x) && std::isfinite(point.y);
	}

	const auto closest = std::min_element(line.points.begin(), line.points.end(),
		[rawX](const auto& left, const auto& right) {
			return std::abs(left.rawX - rawX) < std::abs(right.rawX - rawX);
		});
	point = *closest;
	return std::isfinite(point.x) && std::isfinite(point.y);
}

TrackPreviewResult normalizeTrackPreview(const TrackPreviewResult& preview) {
	if (preview.normalized)
		return preview;
	TrackPreviewResult normalized = preview;
	normalized.normalized = true;
	normalized.normalizationScale = 1.0;
	normalized.presentationScale = 1.0;
	bool degreeProjection = !preview.lines.empty();
	double rawChainageSpan = 0.0;
	double minX = std::numeric_limits<double>::infinity();
	double maxX = -std::numeric_limits<double>::infinity();
	double minY = std::numeric_limits<double>::infinity();
	double maxY = -std::numeric_limits<double>::infinity();
	// When some lines are projected from the station views and others have no view, the projected lines alone set
	// the scale and the others are drawn at true length next to them.
	const auto drawn = [](const TrackPreviewLine& line) { return !line.points.empty(); };
	const bool mixed = std::any_of(preview.lines.begin(), preview.lines.end(),
						   [&](const TrackPreviewLine& line) { return drawn(line) && line.authoredStationProjection; })
		&& std::any_of(preview.lines.begin(), preview.lines.end(),
			[&](const TrackPreviewLine& line) { return drawn(line) && !line.authoredStationProjection; });
	for (const auto& line : preview.lines) {
		if (mixed && !line.authoredStationProjection)
			continue;
		if (!line.points.empty() && !line.authoredStationProjection)
			degreeProjection = false;
		if (!std::isfinite(line.displayOffset))
			degreeProjection = false;
		double lineMinRawX = std::numeric_limits<double>::infinity();
		double lineMaxRawX = -std::numeric_limits<double>::infinity();
		for (const auto& point : line.points) {
			if (!std::isfinite(point.rawX) || !std::isfinite(point.x)
				|| !std::isfinite(point.y)) {
				degreeProjection = false;
				continue;
			}
			lineMinRawX = std::min(lineMinRawX, point.rawX);
			lineMaxRawX = std::max(lineMaxRawX, point.rawX);
			minX = std::min(minX, point.x);
			maxX = std::max(maxX, point.x);
			minY = std::min(minY, point.y + line.displayOffset);
			maxY = std::max(maxY, point.y + line.displayOffset);
		}
		if (std::isfinite(lineMinRawX) && std::isfinite(lineMaxRawX))
			rawChainageSpan = std::max(rawChainageSpan, lineMaxRawX - lineMinRawX);
	}
	const double projectedSpan = std::max(maxX - minX, maxY - minY);
	const double scale = rawChainageSpan > 0.0 && projectedSpan > 0.0
		? rawChainageSpan * 1000.0 / projectedSpan
		: 1000.0;
	if (!std::isfinite(scale) || scale <= 0.0)
		return normalized;
	normalized.normalizationScale = scale;
	if (degreeProjection && std::isfinite(projectedSpan) && projectedSpan > 0.0
		&& std::isfinite(rawChainageSpan) && rawChainageSpan > 0.0)
		normalized.presentationScale = scale / kHistoricalDegreeUnits;
	std::vector<bool> placed;
	for (auto& line : normalized.lines) {
		const bool unplaced = mixed && !line.authoredStationProjection;
		placed.push_back(!unplaced);
		// Normalized units are about metres, so the node coordinates in kilometres give the true length.
		const double lineScale = unplaced ? 1000.0 : scale;
		line.displayOffset = unplaced ? 0.0 : line.displayOffset * scale;
		line.levelSpacing = unplaced ? 0.0 : line.levelSpacing * scale;
		if (!std::isfinite(line.displayOffset))
			normalized.presentationScale = 1.0;
		for (auto& point : line.points) {
			point.x *= lineScale;
			point.y *= lineScale;
			if (!std::isfinite(point.x) || !std::isfinite(point.y + line.displayOffset))
				normalized.presentationScale = 1.0;
		}
	}
	if (mixed)
		placeUnplacedLines(normalized, std::move(placed));
	return normalized;
}

std::vector<TrackPreviewPoint> trackPreviewSectionCourse(const TrackPreviewResult& preview,
	const SceneSectionDescriptor& section) {
	const auto lineOf = [&preview](const std::string& trackId) -> const TrackPreviewLine* {
		const auto found = std::find_if(preview.lines.begin(), preview.lines.end(),
			[&trackId](const TrackPreviewLine& line) { return line.id == trackId; });
		return found == preview.lines.end() ? nullptr : &*found;
	};
	const TrackPreviewLine* first = lineOf(section.firstTrackId);
	const TrackPreviewLine* last = section.secondTrackId.empty() ? first : lineOf(section.secondTrackId);
	if (!first || !last)
		return {};
	std::vector<TrackPreviewPoint> course;
	// A point on an arc that the preview does not draw, the first or last arc of a double switch, is left out.
	const auto add = [&course](const TrackPreviewLine& line, TrackPreviewPoint point) {
		double low = 0.0;
		double high = 0.0;
		if (line.doubleSwitch && (!drawnChainages(line, low, high) || point.rawX < low || point.rawX > high))
			return;
		point.y += line.displayOffset;
		course.push_back(std::move(point));
	};
	TrackPreviewPoint point;
	if (section.startNodeId.empty()) {
		if (!trackPreviewPointAtX(*first, section.startKm, point))
			return {};
		add(*first, point);
	}
	// The nodes on the first track come first; a switch section goes on with the nodes of its second track.
	const TrackPreviewLine* current = first;
	for (const std::string& nodeId : section.nodeIds) {
		if (!trackPreviewPointAtNode(*current, nodeId, point)) {
			if (current == last || !trackPreviewPointAtNode(*last, nodeId, point))
				return {};
			current = last;
		}
		add(*current, point);
	}
	if (section.endNodeId.empty()) {
		if (!trackPreviewPointAtX(*last, section.endKm, point))
			return {};
		add(*last, point);
	}
	return course;
}

std::vector<TrackPreviewPoint> trackPreviewChainageCourse(const TrackPreviewLine& line, double fromKm, double toKm) {
	double lowest = 0.0;
	double highest = 0.0;
	if (!std::isfinite(fromKm) || !std::isfinite(toKm) || !drawnChainages(line, lowest, highest))
		return {};
	const double low = std::max(std::min(fromKm, toKm), lowest);
	const double high = std::min(std::max(fromKm, toKm), highest);
	if (low > high)
		return {};
	TrackPreviewPoint start;
	TrackPreviewPoint end;
	if (!trackPreviewPointAtX(line, low, start) || !trackPreviewPointAtX(line, high, end))
		return {};
	// The points of the line run up or down in chainage; the ends go before and after the points between them.
	const bool rising = line.points.front().rawX <= line.points.back().rawX;
	std::vector<TrackPreviewPoint> course{rising ? start : end};
	for (const TrackPreviewPoint& point : line.points)
		if (point.rawX > low && point.rawX < high)
			course.push_back(point);
	course.push_back(rising ? end : start);
	for (TrackPreviewPoint& point : course)
		point.y += line.displayOffset;
	return course;
}
