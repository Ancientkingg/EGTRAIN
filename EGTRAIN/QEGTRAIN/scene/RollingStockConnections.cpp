#include "scene/RollingStockConnections.h"

#include <algorithm>

namespace {
const SceneService* serviceById(const SceneModel& scene, const std::string& id) {
	const auto found = std::find_if(scene.services.begin(), scene.services.end(), [&id](const SceneService& service) { return service.id == id; });
	return found == scene.services.end() ? nullptr : &*found;
}
} // namespace

int sceneConnectionTurnaroundSeconds(const SceneModel& scene, const SceneRollingStockConnection& connection) {
	return connection.hasMinTurnaround ? connection.minTurnaroundSeconds : scene.settings.defaultTurnaroundSeconds;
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
				links.push_back({index, occurrence, static_cast<int>(partner), turnaround});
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
