#pragma once

#include "scene/SceneModel.h"

#include <algorithm>
#include <string>
#include <vector>

/// The scene of a convoy on the line fixture (tests/fixtures/scenes/line), which fixture holds: `trains` copies of service, F1 for the
/// forward and R1 for the reversed route, named C1, C2 and so on. Each enters 60 s after the one before it and stops only at the end
/// of the line. The first runs at no more than 72 km/h, so that the others catch up with it. The whole line has signalling level
/// level, and the safety margin is of marginKind.
inline SceneModel convoyScene(SceneModel fixture, const std::string& service, int trains, int level, const std::string& marginKind) {
	const auto model = std::find_if(fixture.services.begin(), fixture.services.end(), [&](const SceneService& candidate) { return candidate.id == service; });
	std::vector<SceneService> convoy;
	for (int index = 0; model != fixture.services.end() && index < trains; ++index) {
		SceneService copy = *model;
		copy.id = copy.operatingCode = "C" + std::to_string(index + 1);
		copy.entryTimeSeconds += 60.0 * index;
		copy.stops.erase(copy.stops.begin() + 1, copy.stops.end() - 1);
		copy.stops.front().plannedDepartureSeconds += 60.0 * index;
		// Ample time, so that the timetable makes no train wait.
		copy.stops.back().plannedArrivalSeconds += 60.0 * index + 600.0;
		if (index == 0) {
			copy.hasMaximumSpeed = true;
			copy.maximumSpeedKmh = 72.0;
		}
		convoy.push_back(copy);
	}
	fixture.services = convoy;
	// The other scenarios name the services that are gone.
	fixture.scenarios.erase(std::remove_if(fixture.scenarios.begin(), fixture.scenarios.end(),
								[&fixture](const SceneScenario& scenario) { return scenario.id != fixture.defaultScenarioId; }),
		fixture.scenarios.end());
	SceneSignallingArea area;
	area.id = "area.line";
	area.startKm = 0.0;
	area.endKm = 16.0;
	area.level = level;
	fixture.signallingAreas = {area};
	fixture.settings.safetyMarginKind = marginKind;
	return fixture;
}
