#pragma once

// The services of a split and of a join at station B on the line fixture (tests/fixtures/scenes/line), for the split-* and join-*
// characterization cases and for test_splitjoin.
//
// Split: SA runs from A to B on routeAB with two units (SLT_Sprinter_x2) and arrives at about 331 s. There it splits into SB, which
// leaves B for C on route0 at 700 s with the front unit, and SC, which leaves at 720 s with the rear unit and starts 70 m behind SB.
// Join: JB runs from A to B on routeAB and arrives at about 331 s; JC follows from A at 420 s, closes up behind JB and calls there.
// They join as JD, with both units, which leaves B for C at 1500 s. "late" delays the entry of SA, or of JC, by 300 s.

#include "scene/SceneModel.h"

#include <string>
#include <utility>
#include <vector>

namespace splitjoin {

/// A stop at station of the fixture, at its first platform. A time below 0 is not planned.
inline SceneStop stop(const std::string& station, double arrival, double departure, double dwell) {
	SceneStop call;
	call.stationId = station;
	call.platformId = station + ".platform.1";
	call.hasPlannedArrival = arrival >= 0.0;
	call.plannedArrivalSeconds = arrival >= 0.0 ? arrival : 0.0;
	call.hasPlannedDeparture = departure >= 0.0;
	call.plannedDepartureSeconds = departure >= 0.0 ? departure : 0.0;
	call.dwellSeconds = dwell;
	return call;
}

/// A service of the fixture on route with composition and stops; with entry above or at 0 it enters then, otherwise it starts at
/// its first stop.
inline SceneService service(const std::string& id, const std::string& route, const std::string& composition, double entry,
	std::vector<SceneStop> stops) {
	SceneService made;
	made.id = made.operatingCode = id;
	made.route = route;
	made.composition = composition;
	made.hasEntryTime = entry >= 0.0;
	made.entryTimeSeconds = entry >= 0.0 ? entry : 0.0;
	made.stops = std::move(stops);
	return made;
}

/// A connection of a split or join at B with part.
inline SceneRollingStockConnection connection(const std::string& id, const std::string& from, const std::string& to, int part) {
	SceneRollingStockConnection made{id, from, to, "B"};
	made.hasPart = true;
	made.part = part;
	return made;
}

/// Adds the composition of two units, and the services and connections of variant: "split", "split-late", "join" or
/// "join-late". The run lasts 2400 s.
inline void addSplitJoin(SceneModel& scene, const std::string& variant) {
	scene.settings.durationSeconds = 2400.0;
	scene.compositions.push_back({"SLT_Sprinter_x2", {"SLT_Sprinter", "SLT_Sprinter"}});
	const bool late = variant.size() > 5 && variant.compare(variant.size() - 5, 5, "-late") == 0;
	if (variant.rfind("split", 0) == 0) {
		scene.services.push_back(service("SA", "routeAB", "SLT_Sprinter_x2", 60.0, {stop("A", -1, 120, 0), stop("B", 340, -1, 30)}));
		scene.services.push_back(service("SB", "route0", "SLT_Sprinter", -1.0, {stop("B", -1, 700, 30), stop("C", 1100, -1, 0)}));
		scene.services.push_back(service("SC", "route0", "SLT_Sprinter", -1.0, {stop("B", -1, 720, 30), stop("C", 1300, -1, 0)}));
		scene.rollingStockConnections.push_back(connection("split-b-1", "SA", "SB", 1));
		scene.rollingStockConnections.push_back(connection("split-b-2", "SA", "SC", 2));
	} else {
		scene.services.push_back(service("JB", "routeAB", "SLT_Sprinter", 60.0, {stop("A", -1, 120, 0), stop("B", 340, -1, 30)}));
		scene.services.push_back(service("JC", "routeAB", "SLT_Sprinter", 360.0, {stop("A", -1, 420, 0), stop("B", 1080, -1, 30)}));
		scene.services.push_back(service("JD", "route0", "SLT_Sprinter_x2", -1.0, {stop("B", -1, 1500, 30), stop("C", 1900, -1, 0)}));
		scene.rollingStockConnections.push_back(connection("join-b-1", "JB", "JD", 1));
		scene.rollingStockConnections.push_back(connection("join-b-2", "JC", "JD", 2));
	}
	if (late && !scene.scenarios.empty())
		scene.scenarios.front().entranceDelays.push_back({variant[0] == 's' ? "SA" : "JC", 1, "A", 300.0});
}

} // namespace splitjoin
