#include "scene/RollingStockConnections.h"

#include <algorithm>
#include <map>
#include <utility>

namespace {
/// Finds a service without retaining a reference to a temporary.
const SceneService* serviceById(const SceneModel& scene, const std::string& id) {
	const auto found = std::find_if(scene.services.begin(), scene.services.end(), [&id](const SceneService& service) { return service.id == id; });
	return found == scene.services.end() ? nullptr : &*found;
}
} // namespace

int sceneConnectionTurnaroundSeconds(const SceneModel& scene, const SceneRollingStockConnection& connection,
	SceneRollingStockComponent::Kind kind) {
	if (connection.hasMinTurnaround)
		return connection.minTurnaroundSeconds;
	if (kind == SceneRollingStockComponent::Kind::Split)
		return scene.settings.defaultSplitSeconds;
	if (kind == SceneRollingStockComponent::Kind::Join)
		return scene.settings.defaultJoinSeconds;
	return scene.settings.defaultTurnaroundSeconds;
}

std::vector<SceneRollingStockLink> sceneRollingStockLinks(const SceneModel& scene, double durationSeconds) {
	std::vector<SceneRollingStockLink> links;
	for (std::size_t index = 0; index < scene.rollingStockConnections.size(); ++index) {
		const SceneRollingStockConnection& connection = scene.rollingStockConnections[index];
		const SceneService* from = serviceById(scene, connection.fromServiceId);
		const SceneService* to = serviceById(scene, connection.toServiceId);
		if (from == nullptr || to == nullptr)
			continue;
		const int fromCount = sceneServiceOccurrenceCount(*from, durationSeconds);
		const int toCount = sceneServiceOccurrenceCount(*to, durationSeconds);
		const int turnaround = sceneConnectionTurnaroundSeconds(scene, connection);
		const auto add = [&](int occurrence) {
			const long long partner = static_cast<long long>(occurrence) + connection.occurrenceOffset;
			if (occurrence >= 1 && occurrence <= fromCount && partner >= 1 && partner <= toCount)
				links.push_back({index, occurrence, static_cast<int>(partner), turnaround, connection.hasPart ? connection.part : 0});
		};
		if (connection.occurrences.empty()) {
			for (int occurrence = 1; occurrence <= fromCount; ++occurrence)
				add(occurrence);
		} else {
			for (const int occurrence : connection.occurrences)
				add(occurrence);
		}
	}
	return links;
}

std::vector<SceneRollingStockComponent> sceneRollingStockComponents(const SceneModel& scene,
	const std::vector<SceneRollingStockLink>& links) {
	// An occurrence's arrival end and departure start are different nodes, so chains stay separate.
	using Endpoint = std::pair<SceneServiceOccurrence, bool>;
	std::map<Endpoint, std::size_t> nodes;
	std::vector<std::size_t> parents;
	const auto node = [&](const Endpoint& endpoint) {
		const auto inserted = nodes.emplace(endpoint, parents.size());
		if (inserted.second)
			parents.push_back(parents.size());
		return inserted.first->second;
	};
	const auto root = [&](std::size_t index) {
		while (parents[index] != index) {
			parents[index] = parents[parents[index]];
			index = parents[index];
		}
		return index;
	};
	std::vector<std::size_t> fromNodes;
	for (const SceneRollingStockLink& link : links) {
		const auto& connection = scene.rollingStockConnections[link.connection];
		const std::size_t from = node({{connection.fromServiceId, link.fromOccurrence}, false});
		const std::size_t to = node({{connection.toServiceId, link.toOccurrence}, true});
		parents[root(to)] = root(from);
		fromNodes.push_back(from);
	}
	std::vector<SceneRollingStockComponent> components;
	std::map<std::size_t, std::size_t> byRoot;
	for (std::size_t index = 0; index < links.size(); ++index) {
		const auto inserted = byRoot.emplace(root(fromNodes[index]), components.size());
		if (inserted.second)
			components.emplace_back();
		components[inserted.first->second].links.push_back(index);
	}
	for (auto& component : components) {
		auto ordered = component.links;
		std::stable_sort(ordered.begin(), ordered.end(), [&](std::size_t a, std::size_t b) { return links[a].part < links[b].part; });
		for (const std::size_t index : ordered) {
			const auto& link = links[index];
			const auto& connection = scene.rollingStockConnections[link.connection];
			const SceneServiceOccurrence from{connection.fromServiceId, link.fromOccurrence};
			const SceneServiceOccurrence to{connection.toServiceId, link.toOccurrence};
			if (std::find(component.arriving.begin(), component.arriving.end(), from) == component.arriving.end())
				component.arriving.push_back(from);
			if (std::find(component.leaving.begin(), component.leaving.end(), to) == component.leaving.end())
				component.leaving.push_back(to);
		}
		using Kind = SceneRollingStockComponent::Kind;
		component.kind = component.arriving.size() > 1 ? (component.leaving.size() > 1 ? Kind::Invalid : Kind::Join)
			: component.leaving.size() > 1			   ? Kind::Split
													   : Kind::Turnaround;
		for (const std::size_t index : component.links)
			component.seconds = std::max(component.seconds,
				sceneConnectionTurnaroundSeconds(scene, scene.rollingStockConnections[links[index].connection], component.kind));
	}
	return components;
}
