#include "app/RunSelection.h"

#include "scene/RuntimeLimits.h"
#include "scene/SceneHistory.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace {

// The most occurrences that a run expands into trains.
constexpr int kMaxOccurrences = RuntimeLimits::kMaxExpandedTrains;

// How many occurrences of the service a run of scenario builds (sceneBuiltOccurrenceCount).
int occurrenceCount(const SceneScenario* scenario, const SceneService& service, double durationSeconds) {
	return sceneBuiltOccurrenceCount(scenario, service, std::max(0, sceneServiceOccurrenceCount(service, durationSeconds)));
}

// The occurrences of the service that a run of scenario builds, in order, at most one more than a run can expand.
std::vector<int> builtOccurrences(const SceneScenario* scenario, const SceneService& service, double durationSeconds) {
	return sceneBuiltOccurrences(scenario, service, std::max(0, sceneServiceOccurrenceCount(service, durationSeconds)),
		kMaxOccurrences + 1);
}

// True when the occurrence enters at or after second 0 and before durationSeconds.
bool inPeriod(const SceneService& service, int occurrence, double durationSeconds) {
	const double entry = sceneServiceScheduledEntry(service, occurrence);
	return std::isfinite(entry) && entry >= 0.0 && entry < durationSeconds;
}

bool hasScenario(const SceneModel& model, const std::string& id) {
	return std::any_of(model.scenarios.begin(), model.scenarios.end(),
		[&id](const SceneScenario& scenario) { return scenario.id == id; });
}

} // namespace

int sceneTotalOccurrences(const SceneModel& model, const SceneScenario* scenario, double durationSeconds) {
	int total = 0;
	for (const SceneService& service : model.services) {
		const int count = occurrenceCount(scenario, service, durationSeconds);
		if (count > std::numeric_limits<int>::max() - total)
			return std::numeric_limits<int>::max();
		total += count;
	}
	return total;
}

int sceneInPeriodOccurrences(const SceneModel& model, const SceneScenario* scenario, double durationSeconds) {
	long long total = 0;
	for (const SceneService& service : model.services) {
		if (!sceneServiceIsVariant(service)) {
			total += sceneServiceInWindowCount(service, durationSeconds);
		} else {
			// The few occurrences that the windows of the switches hold.
			const std::vector<int> built = builtOccurrences(scenario, service, durationSeconds);
			total += std::count_if(built.begin(), built.end(), [&](int occurrence) { return inPeriod(service, occurrence, durationSeconds); });
		}
		if (total >= std::numeric_limits<int>::max())
			return std::numeric_limits<int>::max();
	}
	return static_cast<int>(total);
}

SceneScenario* RunSelection::selectedScenario(SceneModel& model) const {
	for (SceneScenario& scenario : model.scenarios) {
		if (scenario.id == m_scenarioId)
			return &scenario;
	}
	return defaultScenario(model);
}

const SceneScenario* RunSelection::selectedScenario(const SceneModel& model) const {
	for (const SceneScenario& scenario : model.scenarios) {
		if (scenario.id == m_scenarioId)
			return &scenario;
	}
	return defaultScenario(model);
}

void RunSelection::scenarioRenamed(const std::string& oldId, const std::string& newId) {
	m_scenarioId = newId;
	m_modifiedScenarioIds.erase(oldId);
}

void RunSelection::scenarioDeleted(const std::string& deletedId, const std::string& nextId) {
	m_modifiedScenarioIds.erase(deletedId);
	m_scenarioId = nextId;
}

void RunSelection::setExcluded(const SceneServiceOccurrence& occurrence, bool excluded) {
	if (excluded)
		m_excluded.insert(occurrence);
	else
		m_excluded.erase(occurrence);
}

void RunSelection::excludeAll(const SceneModel& model, double durationSeconds) {
	m_excluded.clear();
	const SceneScenario* scenario = selectedScenario(model);
	for (const SceneService& service : model.services)
		for (const int occurrence : builtOccurrences(scenario, service, durationSeconds)) {
			SceneServiceOccurrence value;
			value.serviceId = service.id;
			value.occurrence = occurrence;
			m_excluded.insert(value);
		}
}

void RunSelection::pruneExcluded(const SceneModel& model, double durationSeconds) {
	for (auto it = m_excluded.begin(); it != m_excluded.end();) {
		const auto service = std::find_if(model.services.begin(), model.services.end(),
			[&](const SceneService& candidate) { return candidate.id == it->serviceId; });
		// The exclusions of occurrences that the selected scenario does not build stay, so that they apply again when it builds them.
		if (service == model.services.end() || it->occurrence < 1
			|| it->occurrence > std::max(0, sceneServiceOccurrenceCount(*service, durationSeconds)))
			it = m_excluded.erase(it);
		else
			++it;
	}
}

void RunSelection::serviceRenamed(const std::string& oldId, const std::string& newId) {
	if (oldId == newId)
		return;
	SceneRunSelection migrated;
	for (const SceneServiceOccurrence& value : m_excluded) {
		SceneServiceOccurrence replacement = value;
		if (replacement.serviceId == oldId)
			replacement.serviceId = newId;
		migrated.insert(replacement);
	}
	m_excluded.swap(migrated);
}

void RunSelection::historyRestored(const SceneModel& previous, const SceneHistoryEntry& entry, double durationSeconds) {
	const SceneModel& restored = *entry.scene;
	m_modifiedScenarioIds = entry.modifiedScenarioIds;

	const std::string& kept = entry.selectedScenarioId;
	if (hasScenario(restored, kept) && (!hasScenario(previous, kept) || !hasScenario(restored, m_scenarioId))) {
		m_scenarioId = kept;
	} else if (!hasScenario(restored, m_scenarioId)) {
		const SceneScenario* fallback = defaultScenario(restored);
		m_scenarioId = fallback ? fallback->id : std::string();
	}

	std::set<std::string> previousServices;
	for (const SceneService& service : previous.services)
		previousServices.insert(service.id);
	std::set<std::string> returning;
	for (const SceneService& service : restored.services) {
		if (previousServices.count(service.id) == 0)
			returning.insert(service.id);
	}
	SceneRunSelection excluded;
	for (const SceneServiceOccurrence& value : m_excluded) {
		if (returning.count(value.serviceId) == 0)
			excluded.insert(value);
	}
	for (const SceneServiceOccurrence& value : entry.excludedOccurrences) {
		if (returning.count(value.serviceId) > 0)
			excluded.insert(value);
	}
	m_excluded.swap(excluded);
	pruneExcluded(restored, durationSeconds);
}

SceneRunSelection RunSelection::selectedOccurrences(const SceneModel& model, double durationSeconds) const {
	SceneRunSelection selection;
	if (m_excluded.empty())
		return selection;
	const SceneScenario* scenario = selectedScenario(model);
	if (sceneTotalOccurrences(model, scenario, durationSeconds) > kMaxOccurrences)
		return selection;
	for (const SceneService& service : model.services)
		for (const int occurrence : builtOccurrences(scenario, service, durationSeconds)) {
			SceneServiceOccurrence value;
			value.serviceId = service.id;
			value.occurrence = occurrence;
			if (!isExcluded(value))
				selection.insert(value);
		}
	return selection;
}

int RunSelection::selectedCount(const SceneModel& model, double durationSeconds) const {
	const SceneScenario* scenario = selectedScenario(model);
	int excluded = 0;
	for (const SceneServiceOccurrence& value : m_excluded) {
		const auto service = std::find_if(model.services.begin(), model.services.end(),
			[&](const SceneService& candidate) { return candidate.id == value.serviceId; });
		if (service != model.services.end() && value.occurrence >= 1
			&& value.occurrence <= std::max(0, sceneServiceOccurrenceCount(*service, durationSeconds))
			&& sceneOccurrenceBuilt(model, scenario, *service, value.occurrence))
			++excluded;
	}
	return std::max(0, sceneTotalOccurrences(model, scenario, durationSeconds) - excluded);
}

int RunSelection::selectedInPeriodCount(const SceneModel& model, double durationSeconds) const {
	const SceneScenario* scenario = selectedScenario(model);
	const int configured = sceneTotalOccurrences(model, scenario, durationSeconds);
	if (m_excluded.empty() || configured > kMaxOccurrences)
		return sceneInPeriodOccurrences(model, scenario, durationSeconds);
	int selected = 0;
	for (const SceneService& service : model.services)
		for (const int occurrence : builtOccurrences(scenario, service, durationSeconds))
			if (!isExcluded({service.id, occurrence}) && inPeriod(service, occurrence, durationSeconds))
				++selected;
	return selected;
}
