#pragma once

// The services of a split and of a join at station B on the line fixture (tests/fixtures/scenes/line), for the split-* and join-*
// characterization cases and for test_splitjoin.
//
// Split: SA runs from A to B on routeAB with two units (SLT_Sprinter_x2) and arrives at about 331 s. There it splits into SB, which
// leaves B for C on route0 at 700 s with the front unit, and SC, which is planned to leave at 705 s with the rear unit, starts 70 m
// behind SB and waits until SB has cleared it.
// Join: JB runs from A to B on routeAB and arrives at about 331 s; JC follows from A at 420 s, closes up behind JB and calls there.
// They join as JD, with both units, which leaves B for C at 1500 s. "late" stops SA from 200 s to 500 s, or JC from 500 s to 1100 s,
// on the way to B by a breakdown in the first scenario, so that the parts of the split, or JD, leave late. Every train starts at
// its first stop.

#include "scene/SceneModel.h"
#include "scene/SignallingLevel.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/Signalling.h"
#include "simulation/SimulationRun.h"

#include <algorithm>
#include <cstddef>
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
		scene.services.push_back(service("SA", "routeAB", "SLT_Sprinter_x2", -1.0, {stop("A", -1, 120, 0), stop("B", 340, -1, 30)}));
		scene.services.push_back(service("SB", "route0", "SLT_Sprinter", -1.0, {stop("B", -1, 700, 30), stop("C", 1100, -1, 0)}));
		scene.services.push_back(service("SC", "route0", "SLT_Sprinter", -1.0, {stop("B", -1, 705, 30), stop("C", 1300, -1, 0)}));
		scene.rollingStockConnections.push_back(connection("split-b-1", "SA", "SB", 1));
		scene.rollingStockConnections.push_back(connection("split-b-2", "SA", "SC", 2));
	} else {
		scene.services.push_back(service("JB", "routeAB", "SLT_Sprinter", -1.0, {stop("A", -1, 120, 0), stop("B", 340, -1, 30)}));
		scene.services.push_back(service("JC", "routeAB", "SLT_Sprinter", -1.0, {stop("A", -1, 420, 0), stop("B", 1080, -1, 30)}));
		scene.services.push_back(service("JD", "route0", "SLT_Sprinter_x2", -1.0, {stop("B", -1, 1500, 30), stop("C", 1900, -1, 0)}));
		scene.rollingStockConnections.push_back(connection("join-b-1", "JB", "JD", 1));
		scene.rollingStockConnections.push_back(connection("join-b-2", "JC", "JD", 2));
	}
	if (late && !scene.scenarios.empty()) {
		const bool split = variant[0] == 's';
		SceneIncident breakdown{"late-1", IncidentType::TrainBreakdown, split ? "SA" : "JC", split ? 200.0 : 500.0, split ? 500.0 : 1100.0};
		breakdown.hasEndSeconds = true;
		scene.scenarios.front().incidents.push_back(breakdown);
	}
}

/// True when train may share a fixed-block section with the train with index other: it is a rear part of a split that has not left
/// its first stop yet and other a part ahead of it, or other is one of the trains that it joins on a clear join approach.
inline bool mayShareSection(const Train& train, int other) {
	return (train.isPartAhead(other) && train.StationDepartures[train.runStartStop] < 0) || train.joinsOnto(other);
}

/// The first two trains of run whose bodies are on one section of a fixed-block level at the end of step, or on two that conflict at a
/// switch, which mayShareSection does not allow, as "A-1 and B-1 on 3-B0 at step 400"; empty when there are none.
inline std::string sharedSectionProblem(const SimulationRun& run, int step) {
	std::vector<std::vector<std::string>> under(run.trains.size());
	for (std::size_t index = 0; index < run.trains.size(); ++index) {
		const Train& train = run.trains[index];
		if (!train.CanEnter || train.OutOfSimulation || static_cast<std::size_t>(step) >= train.instant_spatial_position.size())
			continue;
		const Route& route = run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
		for (const std::string& id : routeSectionsUnder(route, train.instant_spatial_position[static_cast<std::size_t>(step)], train.train_length))
			for (int h = 0; h < route.N_Block_Sections; ++h)
				if (route.sequence_of_block_sections[static_cast<std::size_t>(h)].ID == id
					&& isFixedBlockLevel(route.sequence_of_block_sections[static_cast<std::size_t>(h)].SignallingLevel))
					under[index].push_back(id);
	}
	const auto conflict = [&run](const std::string& id, const std::vector<std::string>& others) {
		const auto section = std::find_if(run.infra.sections.begin(), run.infra.sections.end(), [&id](const Section& candidate) { return candidate.ID == id; });
		const std::vector<std::string> conflicts = conflictingSectionIds(run, *section);
		return std::any_of(others.begin(), others.end(), [&](const std::string& other) { return std::find(conflicts.begin(), conflicts.end(), other) != conflicts.end(); });
	};
	for (std::size_t a = 0; a < under.size(); ++a)
		for (std::size_t b = a + 1; b < under.size(); ++b)
			for (const std::string& id : under[a])
				if (!mayShareSection(run.trains[a], static_cast<int>(b)) && !mayShareSection(run.trains[b], static_cast<int>(a)) && conflict(id, under[b]))
					return run.trains[a].trainDescription + " and " + run.trains[b].trainDescription + " on " + id + " at step " + std::to_string(step);
	return {};
}

/// The first two trains of run whose bodies lie on the same track at the end of step, as "A-1 and B-1 on arc.3 at step 400", or across
/// each other at a node, which is named then; empty when there are none.
inline std::string overlapProblem(const SimulationRun& run, int step) {
	/// A part of a scene arc between two places in the scene (m).
	struct Part {
		std::string arc;
		double low = 0, high = 0;
	};
	constexpr double kRoundingM = 0.001;
	std::vector<std::vector<Part>> under(run.trains.size());
	std::vector<std::vector<std::string>> nodesUnder(run.trains.size());
	for (std::size_t index = 0; index < run.trains.size(); ++index) {
		const Train& train = run.trains[index];
		if (!train.CanEnter || train.OutOfSimulation || static_cast<std::size_t>(step) >= train.instant_spatial_position.size())
			continue;
		const double head = train.instant_spatial_position[static_cast<std::size_t>(step)];
		const Route& route = run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
		for (int h = 0; h < route.N_Block_Sections; ++h) {
			const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
			const auto inScene = [&](double metres) {
				const double along = metres - section.start_node.X * 1000;
				return section.GeoXBegNode + (route.reversed_direction ? -along : along);
			};
			for (std::size_t a = 0; a < static_cast<std::size_t>(section.total_arcs); ++a) {
				const Arc& arc = section.arcs_in_signalling_block_section[a];
				const double first = std::max(arc.startNode.X * 1000, head - train.train_length);
				const double last = std::min(arc.endNode.X * 1000, head);
				if (first < last)
					under[index].push_back({arc.sceneArcId.empty() ? section.ID : arc.sceneArcId, std::min(inScene(first), inScene(last)),
						std::max(inScene(first), inScene(last))});
				for (const Node* const node : {&arc.startNode, &arc.endNode})
					if (!node->sceneNodeId.empty() && node->X * 1000 > head - train.train_length + kRoundingM && node->X * 1000 < head - kRoundingM)
						nodesUnder[index].push_back(node->sceneNodeId);
			}
		}
	}
	const auto problem = [&run, step](std::size_t a, std::size_t b, const std::string& place) {
		return run.trains[a].trainDescription + " and " + run.trains[b].trainDescription + " on " + place + " at step " + std::to_string(step);
	};
	for (std::size_t a = 0; a < under.size(); ++a)
		for (std::size_t b = a + 1; b < under.size(); ++b) {
			for (const Part& part : under[a])
				for (const Part& other : under[b])
					if (part.arc == other.arc && part.low < other.high - kRoundingM && other.low < part.high - kRoundingM)
						return problem(a, b, part.arc);
			const auto shared = std::find_first_of(nodesUnder[a].begin(), nodesUnder[a].end(), nodesUnder[b].begin(), nodesUnder[b].end());
			if (shared != nodesUnder[a].end())
				return problem(a, b, *shared);
		}
	return {};
}

} // namespace splitjoin
