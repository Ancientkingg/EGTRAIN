// Splits and joins of trains at a station (rolling stock connections with parts) on the line fixture: the handovers that the
// builder makes of them and its checks, and runs in which every step is checked: no two trains overlap or share a fixed-block
// section, at levels 3 and 4 no train comes inside the safety margin of the train ahead, but for the trains of a split or join
// at their station (characterization/VirtualCouplingInvariants.h, splitjoin::sharedSectionProblem, splitjoin::overlapProblem).

#include "app/DispatchController.h"
#include "characterization/SplitJoinScene.h"
#include "characterization/VirtualCouplingInvariants.h"
#include "simulation/InitialParameters.h"
#include "simulation/PassengerJourneys.h"
#include "util/TimeFormat.h"
#include "scene/SceneModel.h"
#include "scene/SceneValidator.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/Signalling.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"
#ifdef signals
#undef signals
#endif

#include <QDirIterator>
#include <QFile>
#include <QObject>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <iostream>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

// The line fixture with only the services of splitjoin::addSplitJoin(variant), at signalling level.
SceneModel splitJoinScene(const std::string& variant, int level) {
	SceneLoadResult loaded = loadScene(EGTRAIN_LINE_FIXTURE);
	SceneSignallingArea area;
	area.id = "area.all";
	area.startKm = 0.0;
	area.endKm = 16.0;
	area.level = level;
	loaded.scene.signallingAreas = {area};
	loaded.scene.services.clear();
	loaded.scene.scenarios.resize(1);
	splitjoin::addSplitJoin(loaded.scene, variant);
	return loaded.scene;
}

// Adds to the scenario of scene a measure that cancels service completely at seconds.
void cancel(SceneModel& scene, const std::string& service, double seconds) {
	SceneMeasure measure;
	measure.id = "cancel-" + service;
	measure.type = MeasureType::CancelService;
	measure.serviceId = service;
	measure.timeSeconds = seconds;
	scene.scenarios.front().measures.push_back(measure);
}

// True when every train of the run that was not cancelled has arrived at its last stop and left the network.
std::string unfinishedTrains(const std::vector<std::string>& cancelled) {
	std::string unfinished;
	for (const Train& train : simulation.run().trains)
		if (std::find(cancelled.begin(), cancelled.end(), train.serviceId) == cancelled.end()
			&& (!train.OutOfSimulation || train.StationArrivals[static_cast<std::size_t>(train.runEndStop >= 0 ? train.runEndStop : train.numStations - 1)] < 0.0))
			unfinished += train.trainDescription + " ";
	return unfinished;
}

// Adds to the scenario of scene a measure that short turns service at B at seconds, where it continues as returning.
void shortTurnAtB(SceneModel& scene, const std::string& service, const std::string& returning, double seconds) {
	SceneMeasure measure;
	measure.id = "turn-" + service;
	measure.type = MeasureType::ShortTurn;
	measure.serviceId = service;
	measure.timeSeconds = seconds;
	measure.fromStationId = "B";
	measure.hasOccurrence = true;
	measure.returnServiceId = returning;
	scene.scenarios.front().measures.push_back(measure);
}

// Adds a route from B to A, routeBA.
void addRouteBA(SceneModel& scene) {
	SceneRoute back;
	back.id = "routeBA";
	back.blocks = {"4-B0", "3-B0", "2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(back);
}

// The diagnostics of building the run of scene, infrastructure first.
std::vector<SceneDiagnostic> build(const SceneModel& scene) {
	std::ostringstream sink;
	std::streambuf* const saved = std::cout.rdbuf(sink.rdbuf());
	std::vector<SceneDiagnostic> diagnostics = buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
	if (std::none_of(diagnostics.begin(), diagnostics.end(), [](const SceneDiagnostic& diagnostic) { return diagnostic.severity == SceneSeverity::Error; }))
		diagnostics = buildOperationsFromScene(defaultRun(), scene, "baseline");
	std::cout.rdbuf(saved);
	return diagnostics;
}

bool hasError(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code) {
	return std::any_of(diagnostics.begin(), diagnostics.end(), [&code](const SceneDiagnostic& diagnostic) {
		return diagnostic.code == code && diagnostic.severity == SceneSeverity::Error;
	});
}

// The service with id in scene. The id is a C string so that a call with a literal does not return a reference next to a
// temporary string.
SceneService& serviceOf(SceneModel& scene, const char* id) {
	return *std::find_if(scene.services.begin(), scene.services.end(), [id](const SceneService& service) { return service.id == id; });
}

/// A split or join reversing at B, with a stub 20 m beyond its platform and three different units, front first in each service.
SceneModel reversingScene(const std::string& variant, int level) {
	SceneModel scene = splitJoinScene(variant, level);
	scene.nodes.resize(6);
	scene.nodes.back().xKm = 8.02;
	scene.arcs.resize(5);
	scene.blocks.resize(5);
	scene.blocks.back().lengthKm = 0.02;
	scene.stations.pop_back();
	scene.signals.clear();
	scene.signallingAreas.front().endKm = 8.02;
	const SceneRoute arriving = scene.routes.back();
	scene.routes = {arriving};
	addRouteBA(scene);
	for (const auto& [id, length] : std::vector<std::pair<std::string, double>>{{"Unit70", 70.0}, {"Unit90", 90.0}, {"Unit110", 110.0}}) {
		SceneTrainUnit unit = scene.trainUnits.front();
		unit.id = id;
		unit.physical.length_m = length;
		scene.trainUnits.push_back(unit);
	}
	scene.compositions.push_back({"PairArrival", {"Unit70", "Unit90"}});
	scene.compositions.push_back({"PairReturning", {"Unit90", "Unit70"}});
	scene.compositions.push_back({"Single", {"Unit110"}});
	scene.compositions.push_back({"WholeArrival", {"Unit70", "Unit90", "Unit110"}});
	scene.compositions.push_back({"WholeReturning", {"Unit110", "Unit90", "Unit70"}});
	if (variant == "split") {
		serviceOf(scene, "SA").composition = "WholeArrival";
		serviceOf(scene, "SB").composition = "PairReturning";
		serviceOf(scene, "SC").composition = "Single";
		for (const char* const id : {"SB", "SC"}) {
			SceneService& part = serviceOf(scene, id);
			part.route = "routeBA";
			part.stops.back() = splitjoin::stop("A", 1300, -1, 0);
		}
	} else {
		serviceOf(scene, "JB").composition = "PairArrival";
		serviceOf(scene, "JC").composition = "Single";
		SceneService& joined = serviceOf(scene, "JD");
		joined.composition = "WholeReturning";
		joined.route = "routeBA";
		joined.stops = {splitjoin::stop("B", -1, 700, 30), splitjoin::stop("A", 1900, -1, 0)};
		// Join parts count from the departure head, so the last arriving train is part 1.
		scene.rollingStockConnections[0].part = 2;
		scene.rollingStockConnections[1].part = 1;
	}
	return scene;
}

// Adds a unit of lengthMetres and the route of the fixture from 6 km on, and lets the trains of the split or join at B that do not
// arrive there run on that route with the unit as their front unit. The route then does not reach far enough back for a rear part
// of a split, or for the joined train, to stand there.
void shortenRoutes(SceneModel& scene, double lengthMetres, const std::vector<std::string>& leaving) {
	SceneTrainUnit unit = scene.trainUnits.front();
	unit.id = "Long";
	unit.physical.length_m = lengthMetres;
	scene.trainUnits.push_back(unit);
	scene.compositions.push_back({"Long_x1", {"Long"}});
	scene.compositions.push_back({"Long_SLT", {"Long", "SLT_Sprinter"}});
	SceneRoute route;
	route.id = "routeFrom6";
	route.blocks = {"3-B0", "4-B0", "5-B0", "6-B0", "7-B0"};
	scene.routes.push_back(route);
	for (const std::string& id : leaving)
		serviceOf(scene, id.c_str()).route = route.id;
}

/// Adds the node id to track at km, in the middle of the arc there.
void addNode(SceneModel& scene, const std::string& track, const std::string& id, double km) {
	const auto nodeOf = [&scene](const std::string& node) {
		return *std::find_if(scene.nodes.begin(), scene.nodes.end(), [&node](const SceneNode& candidate) { return candidate.id == node; });
	};
	const auto under = std::find_if(scene.arcs.begin(), scene.arcs.end(),
		[&](const SceneArc& arc) { return arc.trackId == track && nodeOf(arc.fromNodeId).xKm < km && nodeOf(arc.toNodeId).xKm > km; });
	const double y = nodeOf(under->fromNodeId).yKm;
	SceneArc rest = *under;
	rest.id += "." + id;
	rest.fromNodeId = id;
	under->toNodeId = id;
	scene.arcs.push_back(rest);
	scene.nodes.push_back({id, track, km, y});
}

/// addNode for the main track.
void addNodeOnMainTrack(SceneModel& scene, const std::string& id, double km) {
	addNode(scene, "B0", id, km);
}

/// Lets block 3 of the main track run from fromKm to toKm, where the track has nodes, and its neighbours up to it. Removes the signals.
void moveBlock3(SceneModel& scene, double fromKm, double toKm) {
	scene.signals.clear();
	for (const auto& [id, lengthKm] : std::vector<std::pair<const char*, double>>{{"2-B0", fromKm - 4.0}, {"3-B0", toKm - fromKm}, {"4-B0", 10.0 - toKm}})
		std::find_if(scene.blocks.begin(), scene.blocks.end(), [name = id](const SceneBlock& block) { return block.id == name; })->lengthKm = lengthKm;
}

/// Limits the arcs of track between fromKm and toKm to limitMs.
void limitSpeed(SceneModel& scene, const std::string& track, double fromKm, double toKm, double limitMs) {
	const auto within = [&](const std::string& id) {
		const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(), [&id](const SceneNode& candidate) { return candidate.id == id; });
		return node->xKm > fromKm - 0.0001 && node->xKm < toKm + 0.0001;
	};
	for (SceneArc& arc : scene.arcs)
		if (arc.trackId == track && within(arc.fromNodeId) && within(arc.toNodeId))
			arc.speedLimitMs = limitMs;
}

/// Adds track id at y with the nodes id.node.1 and up at positions (km) and the blocks 0-id and up of the lengths blocks (km).
void addTrack(SceneModel& scene, const std::string& id, double y, const std::vector<double>& positions, const std::vector<double>& blocks) {
	scene.tracks.push_back({id});
	for (std::size_t index = 0; index < positions.size(); ++index) {
		scene.nodes.push_back({id + ".node." + std::to_string(index + 1), id, positions[index], y});
		if (index == 0)
			continue;
		SceneArc arc;
		arc.id = id + ".arc." + std::to_string(index);
		arc.trackId = id;
		arc.fromNodeId = id + ".node." + std::to_string(index);
		arc.toNodeId = id + ".node." + std::to_string(index + 1);
		arc.curvatureRadiusM = 10000.0;
		arc.speedLimitMs = 36.111111111111;
		scene.arcs.push_back(arc);
	}
	for (std::size_t index = 0; index < blocks.size(); ++index)
		scene.blocks.push_back({std::to_string(index) + "-" + id, id, blocks[index]});
}

/// Adds station id at km, whose platform is at node.
void addStation(SceneModel& scene, const std::string& id, const std::string& node, double km) {
	SceneStation station;
	station.id = station.name = id;
	station.hasPosition = true;
	station.positionKm = km;
	station.platforms = {{id + ".platform.1", {node}}};
	scene.stations.push_back(station);
}

/// The ID of the block of a route that runs from block first over the switch at firstKm to block second, which it enters at secondKm.
std::string overSwitch(const std::string& first, double firstKm, const std::string& second, double secondKm) {
	return "@" + first + "@-" + std::to_string(firstKm) + "/@" + second + "@-" + std::to_string(secondKm);
}

/// Adds B1 meeting B0 at switchKm beyond B toward C, its connecting endpoint at branchKm, station D at 16 km, and routes from C
/// and D to B. The default switch is 20 m before B for a train from C toward A.
void addMergeBeforeB(SceneModel& scene, double switchKm = 8.02, double branchKm = 8.07) {
	const std::string switchNode = "B0.node.switch";
	addNodeOnMainTrack(scene, switchNode, switchKm);
	addTrack(scene, "B1", 1.0, {switchKm, branchKm, 12.0, 16.0}, {12.0 - switchKm, 4.0});
	scene.connections.push_back({"connection.merge", switchNode, "B1.node.2", true, 36.111111111111});
	addStation(scene, "D", "B1.node.4", 16.0);
	SceneRoute fromC;
	fromC.id = "routeCB";
	fromC.blocks = {"7-B0", "6-B0", "5-B0", "4-B0"};
	SceneRoute merge;
	merge.id = "routeMergeB";
	merge.blocks = {"1-B1", overSwitch("4-B0", switchKm, "0-B1", branchKm)};
	scene.routes.push_back(fromC);
	scene.routes.push_back(merge);
}

/// A 270 m train arriving from C splits at B and returns toward D over the branch beyond switchKm.
SceneModel reversingSplitAcrossSwitch(double switchKm, int level = 0) {
	SceneModel scene = splitJoinScene("split", level);
	shortenRoutes(scene, 200.0, {});
	addMergeBeforeB(scene, switchKm, switchKm + 0.05);
	SceneService& arriving = serviceOf(scene, "SA");
	arriving.route = "routeCB";
	arriving.composition = "Long_SLT";
	arriving.stops = {splitjoin::stop("C", -1, 120, 0), splitjoin::stop("B", 340, -1, 30)};
	serviceOf(scene, "SB").composition = "Long_x1";
	SceneRoute& returning = scene.routes.back();
	std::reverse(returning.blocks.begin(), returning.blocks.end());
	returning.blocks.insert(returning.blocks.begin(), "3-B0");
	for (const char* const id : {"SB", "SC"}) {
		SceneService& part = serviceOf(scene, id);
		part.route = returning.id;
		part.stops.back() = splitjoin::stop("D", 1300, -1, 0);
	}
	return scene;
}

/// Moves the platform of B to km on the main track, to a new node there.
void movePlatformB(SceneModel& scene, double km) {
	const std::string platformNode = "B0.node.platform";
	addNodeOnMainTrack(scene, platformNode, km);
	SceneStation& station = *std::find_if(scene.stations.begin(), scene.stations.end(), [](const SceneStation& candidate) { return candidate.id == "B"; });
	station.positionKm = km;
	station.platforms.front().nodeIds = {platformNode};
}

/// Adds the route id, which runs the route of backwards.
void addReversedRoute(SceneModel& scene, const std::string& id, const std::string& of) {
	SceneRoute back = *std::find_if(scene.routes.begin(), scene.routes.end(), [&of](const SceneRoute& route) { return route.id == of; });
	back.id = id;
	std::reverse(back.blocks.begin(), back.blocks.end());
	scene.routes.push_back(back);
}

/// Lets SA of the split run on to B on route0 as one unit, where it continues as SB alone.
void continueAsOneTrain(SceneModel& scene) {
	scene.services.erase(std::remove_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "SC"; }),
		scene.services.end());
	serviceOf(scene, "SA").route = "route0";
	serviceOf(scene, "SA").composition = "SLT_Sprinter";
	scene.rollingStockConnections = {{"continue-b", "SA", "SB", "B"}};
}

/// Adds track B1, routeBD, which leaves the main track beyond B over a switch at switchKm to B1 and D, and T, which runs on B1 from W, past
/// that switch, to D and leaves W at departure.
void addTrainBeside(SceneModel& scene, double switchKm, double departure) {
	addNodeOnMainTrack(scene, "B0.node.switch", switchKm);
	addTrack(scene, "B1", 1.0, {0.0, switchKm + 0.05, 12.0, 16.0}, {4.0, 8.0, 4.0});
	scene.connections.push_back({"connection.merge", "B0.node.switch", "B1.node.2", true, 36.111111111111});
	addStation(scene, "W", "B1.node.1", 0.0);
	addStation(scene, "D", "B1.node.4", 16.0);
	SceneRoute over;
	over.id = "routeBD";
	over.blocks = {"3-B0", overSwitch("4-B0", switchKm, "1-B1", switchKm + 0.05), "2-B1"};
	SceneRoute beside;
	beside.id = "routeWD";
	beside.blocks = {"0-B1", "1-B1", "2-B1"};
	scene.routes.push_back(over);
	scene.routes.push_back(beside);
	scene.services.push_back(splitjoin::service("T", beside.id, "SLT_Sprinter", -1.0,
		{splitjoin::stop("W", -1, departure, 0), splitjoin::stop("D", departure + 700.0, -1, 0)}));
}

/// SA, a train of 200 m, comes from A on route0 to B, here at 8.5 km, where it continues as SB, which leaves on routeBD over a switch at
/// 8.7 km. T runs beside it and leaves W at departure.
SceneModel continueBesideTrain(int level, double departure) {
	SceneModel scene = splitJoinScene("split", level);
	shortenRoutes(scene, 200.0, {});
	addTrainBeside(scene, 8.70, departure);
	movePlatformB(scene, 8.50);
	continueAsOneTrain(scene);
	scene.rollingStockConnections.front().hasMinTurnaround = true;
	scene.rollingStockConnections.front().minTurnaroundSeconds = 30;
	serviceOf(scene, "SA").composition = "Long_x1";
	SceneService& leaving = serviceOf(scene, "SB");
	leaving.route = "routeBD";
	leaving.composition = "Long_x1";
	leaving.stops = {splitjoin::stop("B", -1, 420, 30), splitjoin::stop("D", 1300, -1, 0)};
	return scene;
}

/// The scene of variant with two switches: track B1 comes from W and joins the main track at 6.45 km in 3-B0, the block from 6 to 8 km,
/// and B2 leaves it for E at outKm, in 3-B0 or 4-B0. B is on the main track at platformKm. Adds the routes routeWC, routeAE and, when B2
/// leaves beyond the other switch, routeWE, and the train T on route, which leaves W, or A on routeAE, at departure.
SceneModel twoSwitchScene(const std::string& variant, int level, double outKm, double platformKm, const std::string& route, double departure) {
	SceneModel scene = splitJoinScene(variant, level);
	addNodeOnMainTrack(scene, "B0.node.in", 6.45);
	addNodeOnMainTrack(scene, "B0.node.out", outKm);
	addTrack(scene, "B1", 1.0, {0.0, 6.40, 8.0}, {4.0, 4.0});
	addTrack(scene, "B2", -1.0, {6.0, outKm + 0.05, 10.0, 16.0}, {4.0, 6.0});
	scene.connections.push_back({"connection.in", "B1.node.2", "B0.node.in", true, 36.111111111111});
	scene.connections.push_back({"connection.out", "B0.node.out", "B2.node.2", true, 36.111111111111});
	addStation(scene, "W", "B1.node.1", 0.0);
	addStation(scene, "E", "B2.node.4", 16.0);
	movePlatformB(scene, platformKm);
	const std::string in = overSwitch("1-B1", 6.40, "3-B0", 6.45);
	const std::string out = overSwitch(outKm < 8.0 ? "3-B0" : "4-B0", outKm, "0-B2", outKm + 0.05);
	std::pair<const char*, std::vector<std::string>> routes[] = {{"routeWC", {"0-B1", in, "4-B0", "5-B0", "6-B0", "7-B0"}},
		{"routeWE", {"0-B1", in, out, "1-B2"}}, {"routeAE", {"0-B0", "1-B0", "2-B0", out, "1-B2"}}};
	if (outKm >= 8.0)
		routes[2].second.insert(routes[2].second.begin() + 3, "3-B0");
	for (const auto& [id, blocks] : routes) {
		if (std::string(id) == "routeWE" && outKm < 6.45)
			continue;
		SceneRoute added;
		added.id = id;
		added.blocks = blocks;
		scene.routes.push_back(added);
	}
	scene.services.push_back(splitjoin::service("T", route, "SLT_Sprinter", -1.0,
		{splitjoin::stop(route == "routeAE" ? "A" : "W", -1, departure, 0), splitjoin::stop(route == "routeWC" ? "C" : "E", 2300, -1, 0)}));
	return scene;
}

/// The tracks of twoSwitchScene without its services, with station S on B1 at 6.36 km, 40 m before the switch to the main track, and
/// station R on the main track at mainKm, which can be that of the switch, 6.45.
SceneModel stationsBeforeSwitchScene(int level, double mainKm) {
	SceneModel scene = twoSwitchScene("split", level, 7.50, 7.00, "routeWE", 120);
	scene.services.clear();
	scene.rollingStockConnections.clear();
	const bool atSwitch = mainKm == 6.45;
	if (!atSwitch)
		addNodeOnMainTrack(scene, "B0.node.stop", mainKm);
	addNode(scene, "B1", "B1.node.stop", 6.36);
	addStation(scene, "R", atSwitch ? "B0.node.in" : "B0.node.stop", mainKm);
	addStation(scene, "S", "B1.node.stop", 6.36);
	return scene;
}

/// Lets route id of scene leave the main track at fromKm, in 4-B0, for a new track, which comes back at toKm, in 5-B0.
void addLoop(SceneModel& scene, const std::string& id, const std::string& track, double y, double fromKm, double toKm) {
	addTrack(scene, track, y, {8.0, fromKm + 0.05, toKm - 0.05, 12.0}, {4.0});
	addNodeOnMainTrack(scene, track + ".from", fromKm);
	addNodeOnMainTrack(scene, track + ".to", toKm);
	scene.connections.push_back({track + ".leave", track + ".from", track + ".node.2", true, 36.111111111111});
	scene.connections.push_back({track + ".return", track + ".node.3", track + ".to", true, 36.111111111111});
	SceneRoute& route = *std::find_if(scene.routes.begin(), scene.routes.end(), [&id](const SceneRoute& candidate) { return candidate.id == id; });
	std::replace(route.blocks.begin(), route.blocks.end(), std::string("4-B0"), overSwitch("4-B0", fromKm, "0-" + track, fromKm + 0.05));
	std::replace(route.blocks.begin(), route.blocks.end(), std::string("5-B0"), overSwitch("0-" + track, toKm - 0.05, "5-B0", toKm));
}

/// T comes from W, calls at P, 40 m before the switch to the main track, until departure, and runs on to C through the loop B3, from fromKm
/// to toKm. Adds routeCA on the main track.
SceneModel loopScene(int level, double fromKm, double toKm, double departure) {
	SceneModel scene = twoSwitchScene("split", level, 7.50, 7.00, "routeWC", 60);
	scene.rollingStockConnections.clear();
	scene.services.erase(scene.services.begin(), scene.services.end() - 1);
	addReversedRoute(scene, "routeCA", "route0");
	addLoop(scene, "routeWC", "B3", 2.0, fromKm, toKm);
	addNode(scene, "B1", "B1.node.stop", 6.36);
	addStation(scene, "P", "B1.node.stop", 6.36);
	std::vector<SceneStop>& stops = scene.services.front().stops;
	stops.insert(stops.begin() + 1, splitjoin::stop("P", 260, departure, 30));
	return scene;
}

/// scene with signalling level after from km on.
SceneModel changeLevelAt(SceneModel scene, double km, int after) {
	SceneSignallingArea beyond = scene.signallingAreas.front();
	scene.signallingAreas.front().endKm = beyond.startKm = km;
	beyond.id = "area.beyond";
	beyond.level = after;
	scene.signallingAreas.push_back(beyond);
	return scene;
}

/// The join of JB and JC, which come from A, at B at platformKm, and two side tracks that a train goes between over one node of the main
/// track, at crossKm: routeXE runs from X on B3 to E on B2, routeEX the other way. The switches lie 10 m from that node, station R 40 m
/// before the one on B3 and station S 40 m beyond the one on B2.
SceneModel crossingScene(int level, double platformKm, double crossKm) {
	SceneModel scene = splitJoinScene("join", level);
	scene.settings.durationSeconds = 5500.0;
	movePlatformB(scene, platformKm);
	addNodeOnMainTrack(scene, "B0.node.cross", crossKm);
	addTrack(scene, "B2", -1.0, {6.0, crossKm + 0.01, crossKm + 0.05, 10.0, 16.0}, {4.0, 6.0});
	addTrack(scene, "B3", 2.0, {2.0, crossKm - 0.05, crossKm - 0.01, 8.0}, {4.0, 2.0});
	scene.connections.push_back({"connection.to", "B3.node.3", "B0.node.cross", true, 36.111111111111});
	scene.connections.push_back({"connection.from", "B0.node.cross", "B2.node.2", true, 36.111111111111});
	addStation(scene, "X", "B3.node.1", 2.0);
	addStation(scene, "R", "B3.node.2", crossKm - 0.05);
	addStation(scene, "S", "B2.node.3", crossKm + 0.05);
	addStation(scene, "E", "B2.node.5", 16.0);
	SceneRoute across, back;
	across.id = "routeXE";
	across.blocks = {"0-B3", overSwitch("1-B3", crossKm - 0.01, "3-B0", crossKm), overSwitch("3-B0", crossKm, "0-B2", crossKm + 0.01), "1-B2"};
	back.id = "routeEX";
	back.blocks.assign(across.blocks.rbegin(), across.blocks.rend());
	scene.routes.push_back(across);
	scene.routes.push_back(back);
	serviceOf(scene, "JB").route = serviceOf(scene, "JC").route = "route0";
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("A", -1, 700, 0);
	return scene;
}

/// Three parallel tracks and two connections between them that never touch: routeAD runs from A on B0 over the switch at 6.40 km to B2 at
/// 6.45 km and on to D, routeEW from E on B3 over the switch at 6.48 km to B2 at mergeKm, before 6.45 km, and on to W. Station S lies on
/// B0 at stationKm, station R on B3 at 6.52 km.
SceneModel ladderScene(int level, double mergeKm, double stationKm) {
	SceneModel scene = splitJoinScene("split", level);
	scene.rollingStockConnections.clear();
	scene.services.clear();
	addNodeOnMainTrack(scene, "B0.node.stop", stationKm);
	addNodeOnMainTrack(scene, "B0.node.switch", 6.40);
	addTrack(scene, "B2", 1.0, {0.0, mergeKm, 6.45, 8.0, 16.0}, {4.0, 4.0, 8.0});
	addTrack(scene, "B3", 2.0, {6.0, 6.48, 6.52, 10.0, 16.0}, {4.0, 6.0});
	scene.connections.push_back({"connection.p", "B0.node.switch", "B2.node.3", true, 36.111111111111});
	scene.connections.push_back({"connection.v", "B2.node.2", "B3.node.2", true, 36.111111111111});
	addStation(scene, "S", "B0.node.stop", stationKm);
	addStation(scene, "R", "B3.node.3", 6.52);
	addStation(scene, "W", "B2.node.1", 0.0);
	addStation(scene, "D", "B2.node.5", 16.0);
	addStation(scene, "E", "B3.node.5", 16.0);
	SceneRoute away, back;
	away.id = "routeAD";
	away.blocks = {"0-B0", "1-B0", "2-B0", overSwitch("3-B0", 6.40, "1-B2", 6.45), "2-B2"};
	back.id = "routeEW";
	back.blocks = {"1-B3", overSwitch("1-B2", mergeKm, "0-B3", 6.48), "0-B2"};
	scene.routes.push_back(away);
	scene.routes.push_back(back);
	return scene;
}

/// SA comes from A on route0 and splits at B, here at 8.5 km before a switch at 8.7 km. SB, its front unit of 200 m, leaves over the
/// switch to D and stands on the switch section; SC stands behind it on 4-B0 and leaves straight on to C.
SceneModel splitOverSwitchScene(int level) {
	SceneModel scene = splitJoinScene("split", level);
	shortenRoutes(scene, 200.0, {});
	addMergeBeforeB(scene, 8.70, 8.75);
	movePlatformB(scene, 8.50);
	SceneRoute& diverging = scene.routes.back();
	std::reverse(diverging.blocks.begin(), diverging.blocks.end());
	diverging.blocks.insert(diverging.blocks.begin(), "3-B0");
	SceneService& arriving = serviceOf(scene, "SA");
	arriving.route = "route0";
	arriving.composition = "Long_SLT";
	SceneService& front = serviceOf(scene, "SB");
	front.route = diverging.id;
	front.composition = "Long_x1";
	front.stops.back() = splitjoin::stop("D", 1300, -1, 0);
	return scene;
}

/// The Netherlands case with one run of each of the given services, at signalling level.
SceneModel netherlandsScene(int level, const std::vector<std::string>& services) {
	SceneModel scene = loadScene(EGTRAIN_SCENES_DIR "/Netherlands").scene;
	scene.settings.durationSeconds = 1800.0;
	scene.scenarios.front().signallingLevel = level;
	std::vector<SceneService> kept;
	for (const std::string& id : services) {
		kept.push_back(serviceOf(scene, id.c_str()));
		kept.back().hasRepeat = kept.back().hasRepeatCount = false;
	}
	scene.services = kept;
	return scene;
}

/// JB and JC arrive from C and join at B as JD, which returns toward D over the branch beyond switchKm.
SceneModel reversingJoinAcrossSwitch(double switchKm, int level = 0) {
	SceneModel scene = splitJoinScene("join", level);
	addMergeBeforeB(scene, switchKm, switchKm + 0.05);
	SceneRoute& returning = scene.routes.back();
	std::reverse(returning.blocks.begin(), returning.blocks.end());
	returning.blocks.insert(returning.blocks.begin(), "3-B0");
	for (const auto& [id, departure] : std::vector<std::pair<const char*, double>>{{"JB", 120.0}, {"JC", 420.0}}) {
		SceneService& arriving = serviceOf(scene, id);
		arriving.route = "routeCB";
		arriving.stops.front() = splitjoin::stop("C", -1, departure, 0);
	}
	SceneService& joined = serviceOf(scene, "JD");
	joined.route = returning.id;
	joined.stops.back() = splitjoin::stop("D", 1900, -1, 0);
	// Join parts count from the departure head, so the last arriving train is part 1.
	scene.rollingStockConnections[0].part = 2;
	scene.rollingStockConnections[1].part = 1;
	return scene;
}

// What a checked run (runChecked) found.
struct CheckedRun {
	std::string errors;										   ///< The errors of preparing the run; empty when it ran.
	std::vector<std::string> problems;						   ///< The broken invariants, at most one line for each kind and train or pair.
	std::string overlap;									   ///< The first of them that has two trains at one place (splitjoin::overlapProblem).
	QStringList handoverRows;								   ///< The lines of RollingStockHandovers.txt, header first.
	std::map<std::string, std::vector<std::string>> holdTexts; ///< Each different hold text of each train, in the order they appeared.
};

// Runs scene with scenario to its end, checking the invariants in every step, and calls each, when given, after every step.
CheckedRun runChecked(const SceneModel& scene, const std::string& scenario = "baseline", const std::function<void(int)>& each = {}) {
	CheckedRun result;
	QTemporaryDir output;
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.exportDetailedTrajectories = false;
	initial_variables.OutputMainFolder = output.path().toStdString();
	initial_variables.InputMainFolder.clear();
	std::ostringstream sink;
	std::streambuf* const saved = std::cout.rdbuf(sink.rdbuf());
	for (const SceneDiagnostic& diagnostic : simulation.prepareScene(scene, scenario))
		if (diagnostic.severity == SceneSeverity::Error)
			result.errors += toDisplayText(diagnostic) + "\n";
	if (result.errors.empty()) {
		VirtualCouplingInvariants invariants;
		std::string shared;
		simulation.setSnapshotsEnabled(true);
		const auto connection = QObject::connect(&simulation, &DispatchController::snapshotAvailable, [&] {
			const auto snapshot = simulation.takeSimulationSnapshot();
			if (!snapshot)
				return;
			invariants.check(simulation.run(), snapshot->timestep);
			if (each)
				each(snapshot->timestep);
			for (const Train& train : simulation.run().trains) {
				const std::string text = rollingStockHoldText(simulation.run(), train, snapshot->timestep);
				std::vector<std::string>& texts = result.holdTexts[train.trainDescription];
				if (!text.empty() && (texts.empty() || texts.back() != text))
					texts.push_back(text);
			}
			if (shared.empty())
				shared = splitjoin::sharedSectionProblem(simulation.run(), snapshot->timestep);
			if (result.overlap.empty())
				result.overlap = splitjoin::overlapProblem(simulation.run(), snapshot->timestep);
		});
		simulation.runSimulation();
		QObject::disconnect(connection);
		invariants.finish(simulation.run());
		result.problems = invariants.problems();
		if (!shared.empty())
			result.problems.push_back("shared section: " + shared);
		if (!result.overlap.empty())
			result.problems.push_back("overlap: " + result.overlap);
		QDirIterator files(output.path(), {"RollingStockHandovers.txt"}, QDir::Files, QDirIterator::Subdirectories);
		if (files.hasNext()) {
			QFile file(files.next());
			if (file.open(QIODevice::ReadOnly))
				result.handoverRows = QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts);
		}
	}
	std::cout.rdbuf(saved);
	return result;
}

// The index of the train of service id in the run; -1 when there is none.
int indexOf(const char* id) {
	const SimulationRun& run = simulation.run();
	for (std::size_t index = 0; index < run.trains.size(); ++index)
		if (run.trains[index].serviceId == id)
			return static_cast<int>(index);
	return -1;
}

// The train of the run of service id, as a C string for the reason of serviceOf.
const Train& trainOf(const char* id) {
	const int index = indexOf(id);
	if (index < 0)
		qFatal("no train of service %s", id);
	return simulation.run().trains[static_cast<std::size_t>(std::max(index, 0))];
}

// The first step in which train has left stop s (Train::StationDepartures holds the step after it); -1 before.
int departureStep(const Train& train, int s) {
	return train.StationDepartures[s] >= 0 ? static_cast<int>(std::lround(train.StationDepartures[s] / timestep)) : -1;
}

// The problems of a checked run as one text, for QVERIFY2.
std::string problemsText(const CheckedRun& run) {
	std::string text = run.errors;
	for (const std::string& problem : run.problems)
		text += problem + "\n";
	return text;
}

// How close a train has to come to a stop to stand at it (kAtPointM of the simulation).
constexpr double kAtStopM = 4.0;

} // namespace

class TestSplitJoin : public QObject {
	Q_OBJECT

private slots:
	/// Reversal maps a shared physical section across route coordinate origins and refuses absent or geographically cut sections.
	void mapsReversedPositionsAcrossRegionJumps();
	/// A split with mixed departure directions, or a join with mixed arrival directions, is refused.
	void refusesTrainsOfDifferentDirections();
	/// Reversing a multiple-unit part requires its units in the opposite order in the other service.
	void refusesUnreversedPartComposition_data();
	/// Both split and join validation reject the original unit order within a returning part.
	void refusesUnreversedPartComposition();
	/// A rear part of a split, or a joined train, whose route does not reach far enough back for it to stand at the station is
	/// refused.
	void refusesTrainsThatCannotStandAtTheStation();
	/// A reversing split may stand on common arcs inside different section wrappers, but cannot stand across a divergent switch.
	void checksReversingPartsAcrossSwitchSections();
	/// Runs a reversing split at a platform with different first node visits in the two directions.
	void reversesAtAPlatformWithMultipleNodes_data();
	/// The resolved platform visit controls the stop cache and the physical placement of each returning part.
	void reversesAtAPlatformWithMultipleNodes();
	/// Runs a reversing split across a switch section while another train occupies the other branch of the switch.
	void switchBranchTrainHoldsReversingHandover_data();
	/// Connected-section takeover waits until the bystander clears the other branch of the switch section.
	void switchBranchTrainHoldsReversingHandover();
	/// Runs a reversing split whose leaving parts take different routes that share a switch section.
	void reversingSplitAcrossDivergingRoutes_data();
	/// The rear-part gate holds the diverging rear part until the straight front part clears the shared block.
	void reversingSplitAcrossDivergingRoutes();
	/// Runs a split in one direction whose parts leave on diverging routes over a switch section.
	void splitLeavesOverASwitchSection_data();
	/// SB takes over the switch section over the block of SC, and SC leaves only once SB has left every section that conflicts with
	/// the section of its head.
	void splitLeavesOverASwitchSection();
	/// Runs a reversing split into three parts.
	void splitsIntoThreePartsAndReverses_data();
	/// The arriving rear part leads, each further part stands right behind the part ahead of it and leaves after it.
	void splitsIntoThreePartsAndReverses();
	/// Runs a reversing join whose closing train stands further back than planned.
	void dissolvesAReversingJoinThatCannotStand_data();
	/// A joined train that cannot stand where the arriving trains actually stand dissolves the join, and every train runs on its own.
	void dissolvesAReversingJoinThatCannotStand();
	/// SA splits into SB and SC at B: SB stands where SA stood with its head, SC right behind it, and together they cover the
	/// sections of SA, which stay occupied. Both are ready the split time after the arrival of SA, and SC leaves only once SB has
	/// cleared it: its tail has left the section of the head of SC at level 0, or is more than the safety margin ahead at level 4.
	/// So it goes with an SB shorter than that margin.
	void splitsAtTheStation_data();
	void splitsAtTheStation();
	/// Runs the reversing split with fixed and moving blocks.
	void splitsAndReversesAtTheTerminus_data();
	/// The arriving rear part leads on departure, both parts retain their physical positions, and the rear waits for clearance.
	void splitsAndReversesAtTheTerminus();
	/// A late SA delays both parts, each by what its slack does not take up.
	void lateArrivalDelaysEveryPart();
	/// JB stands at B; JC closes up to it past the zero aspect of the section of JB, no faster than kJoinApproachSpeedMs from the
	/// call-on point (at levels 3 and 4 from the safety margin before its stand), and stops kJoinGapM behind it without ever
	/// touching it. Once JC has dwelt there, JD is formed and leaves the join time after JC arrived at the earliest.
	void joinsAtTheStation_data();
	void joinsAtTheStation();
	/// JC starts or calls at 6 km, at the red signal of the section where JB stands. JB waits for JC, so JC enters there and leaves all
	/// the same, and joins JB.
	void joinsFromTheSectionBehind_data();
	void joinsFromTheSectionBehind();
	/// Runs the reversing join with fixed and moving blocks.
	void joinsAndReversesAtTheTerminus_data();
	/// The last arriver leads the joined train from its actual tail, after all predecessors finish dwelling, without join gaps.
	void joinsAndReversesAtTheTerminus();
	/// JC closes up to JB across a border between levels at 6 km, the start of the section of JB: a section end of level 3 or 4
	/// before a fixed-block section that only JB occupies does not hold JC (isClosedBorder), nor does a red signal before a
	/// section of level 3 or 4. JC stands kJoinGapM behind JB and JD leaves on time. Held at the border, a breakdown stops JB on
	/// its section from 330 s to 800 s, so that JC first stops at the border while the section is occupied, and closes up from
	/// there once JB stands at B.
	void joinsAcrossALevelBorder_data();
	void joinsAcrossALevelBorder();
	/// A late JC makes JD late by the delay that the slack of JD does not take up.
	void lateTrainDelaysTheJoinedTrain();
	/// While the join is pending, a passenger's view of JD has it leave the join time after the latest predicted arrival of JB and
	/// JC, not of JB alone.
	void joinedTrainIsPredictedFromTheLatestTrain();
	/// A third train that stands between JC and JB, here broken down until after the run, keeps the join approach of JC closed: JC stops
	/// behind it as behind any train.
	void thirdTrainKeepsTheApproachClosed_data();
	void thirdTrainKeepsTheApproachClosed();
	/// So does a third train that waits behind JB on the main track where JC comes to it over a switch.
	void thirdTrainBeyondASwitchKeepsTheApproachClosed_data();
	void thirdTrainBeyondASwitchKeepsTheApproachClosed();
	/// JB and JC come over a switch to B at levels 3 and 4. U comes the other way in the same block section and calls before its own switch
	/// until the joined train has passed. It cannot come past JB, so it does not keep JC from closing up.
	void trainBeforeThePartnerLetsTheJoinComplete_data();
	void trainBeforeThePartnerLetsTheJoinComplete();
	/// A signal failure on the section of JB keeps JC out of it until the failure ends, even on its join approach, at every level.
	void signalFailureHoldsTheApproach_data();
	void signalFailureHoldsTheApproach();
	/// A cancellation of any train of the join dissolves it: the other trains run on their own and nobody stands for ever. A
	/// train that has entered ends its run at its next stop, so it is cancelled before it enters. JC keeps its short call behind
	/// JB; past the call-on point it finishes its approach while JB is there.
	void dissolvedJoinLetsEveryTrainRunAlone_data();
	void dissolvedJoinLetsEveryTrainRunAlone();
	/// SA, with three units, splits into SB, SC and SD. SC is cancelled after the split, and a breakdown holds SB at B until
	/// 1000 s: SD, which stood behind SC, still waits until SB has cleared it, and never comes closer to SB than the rules allow.
	void removedMiddlePartKeepsTheRearPartBack_data();
	void removedMiddlePartKeepsTheRearPartBack();
	/// With a limit of 10 km/h on the section of JB, JC enters that section no faster than the limit on its join approach.
	void joinApproachKeepsTheTrackLimit_data();
	void joinApproachKeepsTheTrackLimit();
	/// JB, JC and JE join as JD: JC closes up behind JB, and JE, which is on its way while JC is still running, behind JC.
	void joinsThreeTrains_data();
	void joinsThreeTrains();
	/// JC and JE come to JB from both tracks before a switch at the same time. The first one to be committed closes up to JB, and the
	/// other one waits for it and closes up to that one.
	void joinsThreeTrainsOverASwitch_data();
	void joinsThreeTrainsOverASwitch();
	/// In a single-track zone over the sections of JB and JC, a train T of the same direction that follows JC and reserves the
	/// zone does not keep the join approach of JC closed: JC joins JB, and T runs on to C after JD.
	void followerReservationLeavesTheApproachOpen_data();
	void followerReservationLeavesTheApproachOpen();
	/// At levels 3 and 4 a faster train T catches up with JC and follows it on one section before JC is committed to its join approach,
	/// while JB stands at B or is still on its way there. T does not keep the approach closed: JC joins JB, and T runs on to C after JD.
	void closeFollowerLeavesTheApproachOpen_data();
	void closeFollowerLeavesTheApproachOpen();
	/// JB continues as JD at B, in the same direction, after a dwell of 700 s, while T, which follows JB, waits at the signal of the
	/// section of JB: JD enters through the handover, since T cannot pass the signal of the section that JB keeps occupied, and T
	/// follows JD to C.
	void followerAtTheSignalLetsTheHandoverEnter();
	/// At levels 3 and 4 T waits behind JB, or behind JC, with its tail just past the start of the section of JB, where it is then
	/// reported. JD enters all the same, and T follows it to C.
	void followerAtTheSectionStartLetsTheHandoverEnter_data();
	void followerAtTheSectionStartLetsTheHandoverEnter();
	/// JB and JC arrive at B behind a switch at levels 3 and 4 and join as JD, while T follows them over that switch: from the other
	/// track, or on the same one and still on the switch where it waits. T neither keeps the approach of JC closed nor JD out, also
	/// where the section of the switch ends between two nodes.
	void followerOverASwitchLetsTheJoinComplete_data();
	void followerOverASwitchLetsTheJoinComplete();
	/// So they do when T turns off to another track at a switch between the place where it waits and the platform.
	void followerThatTurnsOffLetsTheJoinComplete_data();
	void followerThatTurnsOffLetsTheJoinComplete();
	/// Two switches lie in one block before or behind B, so that two different sections of the routes run over the same track. T, which
	/// waits behind SA or JC on the one, or behind another train that does, lets SB, which starts on the other, or JD enter and stays
	/// behind it. Once SB has left, no section stays occupied: a T that comes later runs on to C.
	void followerOverTwoSwitchesLetsTheHandoverEnter_data();
	void followerOverTwoSwitchesLetsTheHandoverEnter();
	/// P stands at B, and T comes over the other of two switches in the block of B, at levels 3 and 4: T stops behind P, or before the
	/// switch that P stands on, and runs on when P has left.
	void trainOnAnotherSwitchSectionIsSeen_data();
	void trainOnAnotherSwitchSectionIsSeen();
	/// Two joins beside each other: JB and JC come over the one switch in the block to B, KB and KC over the other to P. Neither join
	/// keeps the approach of the other closed.
	void joinsBesideEachOtherComplete_data();
	void joinsBesideEachOtherComplete();
	/// T breaks down behind JB, on its way over the other switch in the block of B. JC, which comes after it, does not close up to JB
	/// until T has gone.
	void trainOnAnotherSwitchSectionKeepsTheApproachClosed_data();
	void trainOnAnotherSwitchSectionKeepsTheApproachClosed();
	/// T1 and T2 wait on the two tracks before the switch that P stands on, at levels 3 and 4. When P leaves, they pass one after the
	/// other: only one of them locks the switch.
	void trainsBeforeASwitchPassOneAfterTheOther_data();
	void trainsBeforeASwitchPassOneAfterTheOther();
	/// T crosses the main track at one node, on its way from one side track to another, and stands with its tail still before that node.
	/// JC, which comes after it, does not close up to JB until T has gone.
	void trainAcrossTheApproachKeepsItClosed_data();
	void trainAcrossTheApproachKeepsItClosed();
	/// T is to cross the main track at one node, over which JC closes up to JB, and stops before that node for the join or at a station.
	/// It does not keep the join from completing, nor the joined train from starting, and crosses in its turn.
	void trainBeforeTheCrossingLetsTheJoinComplete_data();
	void trainBeforeTheCrossingLetsTheJoinComplete();
	/// T calls at a station just before its switch to the main track, at levels 3 and 4. U, which runs on the main track and leaves it at
	/// another switch of that block, passes T meanwhile, and T follows.
	void trainPassesOneThatStandsBeforeItsSwitch_data();
	void trainPassesOneThatStandsBeforeItsSwitch();
	/// T and U stand before their switches in one block at levels 3 and 4 and leave at about the same time. The first that moves keeps the
	/// other off the common track, also when U stands on the main track and T joins it just ahead of U.
	void trainsThatStartBeforeTheirSwitchesPassOneAfterTheOther_data();
	void trainsThatStartBeforeTheirSwitchesPassOneAfterTheOther();
	/// T calls at a station just before its switch to the main track at levels 3 and 4, and U comes to that switch on the main track. U
	/// goes first, whichever of the two reports first: a train that stands does not keep a switch from one that runs.
	void trainAtAStationLeavesTheSwitchToOneThatRuns_data();
	void trainAtAStationLeavesTheSwitchToOneThatRuns();
	/// As before, but U calls at a station on the main track, 5 m before the switch, with its tail ahead of the head of T. That tail lies
	/// on the other track, as does the switch in the same block that U holds when it comes from a third track and stands just past it: T
	/// comes up to its station and goes when it is due to leave, and does not wait for U.
	void trainDoesNotWaitForOneBesideItsWay_data();
	void trainDoesNotWaitForOneBesideItsWay();
	/// U runs past the switch of T just ahead of T. At level 3 T brakes for the front end of U as soon as that is reported on the block, and
	/// at level 4 it keeps its margin of 200 m behind U from the moment that the rear end of U is past the merge, although the end of
	/// authority behind U still lies before it.
	void trainThatPassesTheMergeIsAhead_data();
	void trainThatPassesTheMergeIsAhead();
	/// T calls at a station 40 m before its switch to the main track at levels 3 and 4, and U comes the other way on the main track. T is
	/// inside the margin before that track when it is due to leave, or right at it: it waits where it stands, and U runs on past the switch,
	/// also when it stands on the main track already and waits for T.
	void trainBeforeItsSwitchWaitsForOneThatComesTheOtherWay_data();
	void trainBeforeItsSwitchWaitsForOneThatComesTheOtherWay();
	/// As before, but U and V follow each other on the main track, and V is the first in the list of services: T waits for both, and both
	/// run past.
	void trainBeforeItsSwitchLetsTwoThatComeTheOtherWayPass_data();
	void trainBeforeItsSwitchLetsTwoThatComeTheOtherWayPass();
	/// T runs over 270 m of the main track between two switches at levels 3 and 4, and waits before them for U. V, which follows U, is still
	/// in the next block section, where T does not see it: V keeps its distance to T, which leaves as soon as U has passed.
	void nextTrainThatComesTheOtherWayKeepsItsDistance_data();
	void nextTrainThatComesTheOtherWayKeepsItsDistance();
	/// U comes the other way and calls at a station on the main track 10 m past the switch by which T joins it at levels 3 and 4. T leaves
	/// the main track again over a switch behind the head of U: it waits before both switches until U has gone.
	void trainWaitsForOneThatStandsJustPastTheMerge_data();
	void trainWaitsForOneThatStandsJustPastTheMerge();
	/// U calls at a station with its rear end on a switch at levels 3 and 4. T, which leaves the main track there, comes back to it ahead of U
	/// and leaves it over the next switch, as U does, waits behind U.
	void trainWaitsForOneOnTheTrackThatItComesBackTo_data();
	void trainWaitsForOneOnTheTrackThatItComesBackTo();
	/// SA splits at B, less than the margin before a switch at levels 3 and 4. SB, its front part, has to wait for a train beyond the switch.
	/// SC, which stands behind it and goes straight on, does not keep the switch from SB meanwhile, also when a block section begins right
	/// behind the rear end of SB.
	void rearPartLeavesTheSwitchToTheFrontPart_data();
	void rearPartLeavesTheSwitchToTheFrontPart();
	/// T is due to leave a station 2 m before a single-track zone while U comes through that zone, at levels 3 and 4: T stands where it is
	/// until the zone is free.
	void closedZoneHoldsATrainThatStandsBeforeIt_data();
	void closedZoneHoldsATrainThatStandsBeforeIt();
	/// T, a train of 600 m, runs onto the main track over a switch in a block section of 300 m, at levels 3 and 4. U calls at a station just
	/// before that switch on the main track and is due to leave while T covers the whole section: it waits until T has passed. So does U
	/// when it comes over the switch while T stands on the main track.
	void longTrainKeepsTheSwitchUnderIt_data();
	void longTrainKeepsTheSwitchUnderIt();
	/// SPR_1 and SPR_4 of the Netherlands case come together before Hilversum, one right after the other. The kilometres of the route of
	/// SPR_1 jump on the way and those of SPR_4 do not. At levels 3 and 4 each sees the ends that the other reports and the switches that
	/// it locks.
	void trainsKeepApartWhereOneRouteHasAKilometreJump_data();
	void trainsKeepApartWhereOneRouteHasAKilometreJump();
	/// T, a train of 700 m, comes over track J, whose kilometres jump to those of B1, and stands at B over two switches, at levels 3 and 4:
	/// the one from B1 to the main track, and the one to B2 where the block section with the first ends. U needs one of the two and waits
	/// until T has gone. V, which follows T, enters in time.
	void trainLocksTheSwitchesUnderItAfterAKilometreJump_data();
	void trainLocksTheSwitchesUnderItAfterAKilometreJump();
	/// A signal failure on a section after that jump, which only routes with the jump come to over the section before it, holds SPR_1 until
	/// it ends, at a fixed-block and a moving-block level.
	void signalFailureAfterAKilometreJumpHoldsTheTrain_data();
	void signalFailureAfterAKilometreJumpHoldsTheTrain();
	/// T and U come slowly to their switches in one block at about the same time at levels 3 and 4, and each stops for the other. Then
	/// only one of them locks the switch, and goes first.
	void trainsThatReachASwitchTogetherGoOneAfterTheOther_data();
	void trainsThatReachASwitchTogetherGoOneAfterTheOther();
	/// F follows U closely past the switch before which T waits at level 3. F locks the switch while it still sees the lock of U there, as
	/// it can no longer stop, and T goes only after F.
	void trainThatFollowsCloselyKeepsTheSwitch_data();
	void trainThatFollowsCloselyKeepsTheSwitch();
	/// P stands before its switch from the main track to track B2 at levels 3 and 4. V comes from the other side to B2 over a switch at the
	/// same kilometres and runs away from P there: V does not wait for P, as their ways never meet.
	void trainsWhoseWaysNeverMeetDoNotWait_data();
	void trainsWhoseWaysNeverMeetDoNotWait();
	/// P and V stand before their switches to track B2, which lie 1 m apart, and are due to leave at the same time at levels 3 and 4. One of
	/// them goes first, so that they do not both start and then hold each other on the switches.
	void trainsThatLeaveBesideNeighbouringSwitchesGoOneAfterTheOther_data();
	void trainsThatLeaveBesideNeighbouringSwitchesGoOneAfterTheOther();
	/// Three trains follow each other at level 4 over two switches of one block, the first at 28 m/s: the others couple and keep its speed.
	void convoyStaysCoupledOverTwoSwitches();
	/// SB, which takes over from SA at B and turns back over a switch, does not enter in front of T, which comes from C on the main
	/// track, when T can no longer stop. While T calls at a station behind it, SB enters.
	void trainOnTheMainTrackKeepsTheTurningSuccessorOut_data();
	void trainOnTheMainTrackKeepsTheTurningSuccessorOut();
	/// T stands at a station on B1, 40 m before the switch to the main track, until 1000 s, at levels 3 and 4. SA turns at B and comes back
	/// past it as SB before that, also when the route of SA ends right beyond B.
	void trainInALoopLetsTheTurningSuccessorPass_data();
	void trainInALoopLetsTheTurningSuccessorPass();
	/// T calls 33 m before the section of SB and leaves the main track 95 m before B, where SB takes over from SA to run back, at levels 3 and
	/// 4. Neither would see the front end of the other before both run on the main track, so SB does not enter before T has gone.
	void turningSuccessorDoesNotMeetATrainThatTurnsOffCloseBy_data();
	void turningSuccessorDoesNotMeetATrainThatTurnsOffCloseBy();
	/// SB takes over from SA at B and turns back, while T comes up behind SA and leaves the main track at a switch between them, at levels 3
	/// and 4. SB enters once T has passed that switch, also when T calls at a station before it: if SB went first, neither could leave.
	void trainThatTurnsOffGoesBeforeTheTurningSuccessor_data();
	void trainThatTurnsOffGoesBeforeTheTurningSuccessor();
	/// SB, which takes over from SA at B and leaves over a switch, waits for T, which runs toward that switch on the other track and does
	/// not wait for SA: SB enters once T has passed, and the two never share a place.
	void trainTowardTheSwitchKeepsTheSuccessorOut_data();
	void trainTowardTheSwitchKeepsTheSuccessorOut();
	/// O runs toward A, where JC, which is to join JB, or a train T of no join is due to start on the same track: it starts once O has
	/// left the network, and nobody stands for ever.
	void opposingTrainKeepsTheStartingTrainOut_data();
	void opposingTrainKeepsTheStartingTrainOut();
	/// T calls at a station 40 m before its switch to the main track at levels 3 and 4, and V, which takes over from no train, is due to
	/// start there toward it: V starts once T has passed.
	void trainBeforeItsSwitchKeepsTheStartingTrainOut_data();
	void trainBeforeItsSwitchKeepsTheStartingTrainOut();
	/// T comes over a switch at levels 3 and 4 to R, right beyond it on the main track. U, which is due to start at R with its own tail
	/// before the switch, stays out while T stands there with its tail over the switch, and once T can no longer stop before it, also
	/// when R lies at the switch. A train that runs on the main track at level 0 stops before T as well.
	void trainOverTheSwitchKeepsOthersFromItsTrack_data();
	void trainOverTheSwitchKeepsOthersFromItsTrack();
	/// T has come over the switch and stands at Q, 51 m ahead of the head of U beyond the next block border, or on the track beside U.
	/// U, whose head is at R, right beyond the switch, starts on time.
	void trainClearOfTheStartingTrainLetsItIn_data();
	void trainClearOfTheStartingTrainLetsItIn();
	void trainAtTheSwitchLetsTheTrainsOfAJoinStartOverIt_data();
	void trainAtTheSwitchLetsTheTrainsOfAJoinStartOverIt();
	void trainAheadHoldsTheSwitchUnderAStartingTrain_data();
	void trainAheadHoldsTheSwitchUnderAStartingTrain();
	void joiningTrainStartsInTheBlockOfItsPartner_data();
	void joiningTrainStartsInTheBlockOfItsPartner();
	/// T is on the track where JC is due to start, with neither end in the block section of JC, or on a crossing right ahead of it: JC
	/// starts when T has left.
	void joiningTrainWaitsForTheTrackUnderIt_data();
	void joiningTrainWaitsForTheTrackUnderIt();
	/// JB stands at B. JC starts on time before a train that stands behind it, and waits for one that stands between the two in its section.
	void joiningTrainStartsBeforeATrainBehindIt_data();
	void joiningTrainStartsBeforeATrainBehindIt();
	/// U waits on its branch beyond JB until the joined train has left, and T stands behind JC: JC starts on time, although U still has
	/// to run over that track, also in the block section where the two tracks meet. It also does when U waits on the main track in that
	/// section and the joined train goes back to A.
	void joiningTrainStartsWhileATrainWaitsBeyondJB_data();
	void joiningTrainStartsWhileATrainWaitsBeyondJB();
	/// JB waits on the main track before the switch when JC is due on the branch, and T, which calls beyond the switch, still has to run
	/// over that branch, also as another train after that call: JC starts once it has passed. The two would else stand face to face for
	/// good.
	void joiningTrainWaitsForAnOpposingTrain_data();
	void joiningTrainWaitsForAnOpposingTrain();
	/// T runs up behind JB, but turns at R, before the join, and comes back as T2 over the branch on which JC is due: JC starts once T2
	/// has passed.
	void joiningTrainWaitsForATrainThatTurnsBeforeTheJoin_data();
	void joiningTrainWaitsForATrainThatTurnsBeforeTheJoin();
	/// T comes back much later as T2 over the track where JC starts. JC starts on time all the same when JB is ahead: T2 gets no further
	/// than JB, and T stays behind JC when it runs up behind JB. T, or X, would else stand between JB and JC for good.
	void joiningTrainStartsBeforeATrainThatComesBack_data();
	void joiningTrainStartsBeforeATrainThatComesBack();
	/// The trains of a join, or one that splits or runs on as SB, come to B over a switch and leave on the main track, while T waits for
	/// them before the next switch in that block section: the trains after the handover enter and leave, and T runs on. JC closes up to JB
	/// before T moves, also when its own route leads on over the place of T.
	void successorEntersWhileATrainWaitsAtTheSwitch_data();
	void successorEntersWhileATrainWaitsAtTheSwitch();
	/// SA stands at B beside a passing loop, T waits behind it over the switch of the loop, and V waits in the loop for T: SB, which takes
	/// over from SA, enters and leaves, and T and V run on.
	void successorEntersWhileATrainWaitsInTheLoop_data();
	void successorEntersWhileATrainWaitsInTheLoop();
	/// JC is due right before the switch while JB runs up to it on the main track and can no longer stop there: JC starts behind JB, also
	/// when JA already stands at B for the same join.
	void joiningTrainLetsItsPartnerOverTheSwitchFirst_data();
	void joiningTrainLetsItsPartnerOverTheSwitchFirst();
	/// JB stands right beyond the crossing on which JC is due to start, and T waits before that crossing for JB: JC starts on time,
	/// because T cannot move before the join, also when it later comes back over the crossing as T2.
	void joiningTrainStartsWhileATrainWaitsAtTheCrossing_data();
	void joiningTrainStartsWhileATrainWaitsAtTheCrossing();
	/// JB has not reached B yet when JC is due: it runs ahead in the block where JC starts and JD goes back over that track, or it stands
	/// at S before the switch where the track of JC joins. JC starts on time.
	void joiningTrainStartsWhileItsPartnerIsUnderWay_data();
	void joiningTrainStartsWhileItsPartnerIsUnderWay();
	/// T stands beside the way of JC to JB, and leaves later over a switch right behind the head of JC: JC starts on time.
	void joiningTrainStartsBesideAStandingTrain_data();
	void joiningTrainStartsBesideAStandingTrain();
	/// JC is due while T, or its partner JB, runs up behind it, and starts once that one has passed: before JB is there T would stand
	/// between them for good, and at level 1 it could no longer stop.
	void joiningTrainLetsATrainBehindItPassFirst_data();
	void joiningTrainLetsATrainBehindItPassFirst();
	void trainStaysOffTheTrackBehindAJoin_data();
	void trainStaysOffTheTrackBehindAJoin();
	void trainStartsBehindAnotherBelowKilometreZero_data();
	void trainStartsBehindAnotherBelowKilometreZero();
	void trainWaitsAtTheStartOfItsRoute_data();
	void trainWaitsAtTheStartOfItsRoute();
	void splitStartsWhileATrainWaitsBehindIt_data();
	void splitStartsWhileATrainWaitsBehindIt();
	void trainAheadOfTheQueueLeavesTheLoop_data();
	void trainAheadOfTheQueueLeavesTheLoop();
	/// V waits for U with its rear end over the switch at which T waits: T stays, although the three wait in a circle.
	void trainWaitsForTheRearEndOverTheSwitch_data();
	void trainWaitsForTheRearEndOverTheSwitch();
	/// V, then U come from C toward T, which waits at P for U. T leaves as soon as U is in the loop, so V, which still runs, stops there
	/// for it.
	void trainThatRunsLeavesTheLoopOnlyWhenItIsFree_data();
	void trainThatRunsLeavesTheLoopOnlyWhenItIsFree();
	/// T1 comes from D and stands at B with its tail over the switch. T2 comes from C, stops at the switch, and runs on when T1 has left.
	void trainStopsAtAnOccupiedSwitch_data();
	void trainStopsAtAnOccupiedSwitch();
	/// JB ends its run at B when JD is cancelled, in the step in which X is due to start there, while JC stands behind JB in the same
	/// section: X waits until JC has left it.
	void trainThatLeavesKeepsTheSectionOfAnotherOccupied_data();
	void trainThatLeavesKeepsTheSectionOfAnotherOccupied();
	/// The arriving trains of a join that do not share the track over the length of the joined train before the station, or whose
	/// route does not reach back that far, are refused.
	void refusesJoinsWithoutCommonTrack();
	/// The arriving trains of a join on reversed routes that stand on two tracks of one platform are refused, also where the arcs
	/// of the two tracks lie at the same distances from the station.
	void refusesReversedJoinsOnDifferentTracks();
	/// Cancellations, breakdowns and short turns of a train of a split or join: one that breaks the split or join dissolves it as
	/// a whole, and every train then runs on its own, held only by other trains, with no overlap and nobody standing for ever. A
	/// plain breakdown of a train that stands for the split or join only delays it.
	void measuresKeepEveryTrainSafe_data();
	void measuresKeepEveryTrainSafe();
	/// JC calls at Q on its way to B. Once JB stands at B and JC has its short call behind it, a short turn of X at Q into JC
	/// makes JC start at Q: it gets its short call again and stops kJoinGapM behind JB, at a fixed-block and a moving-block level.
	void shortTurnIntoAJoinKeepsItsStand_data();
	void shortTurnIntoAJoinKeepsItsStand();
	/// While SC, the rear part of a split, cannot enter, SB, which could, stays out as well: the handover leaves the occupied
	/// sections, the entry, CanEnter and counter2 of SB as they were, and SA keeps standing at B. Once SC can enter, both enter.
	void splitEntersAllPartsOrNone();
};

void TestSplitJoin::mapsReversedPositionsAcrossRegionJumps() {
	Route arriving;
	Section section;
	section.ID = "b";
	section.start_node.X = 1.0;
	section.end_node.X = 3.0;
	section.GeoXBegNode = 1000000.0;
	section.GeoXEndNode = 1002000.0;
	arriving.N_Block_Sections = 1;
	arriving.sequence_of_block_sections = {section};
	Route returning;
	returning.reversed_direction = true;
	returning.OriginalRefReversedRoute = 1002000.0;
	section.start_node.X = 0.0;
	section.end_node.X = 2.0;
	section.GeoXBegNode = 1002000.0;
	section.GeoXEndNode = 1000000.0;
	returning.N_Block_Sections = 1;
	returning.sequence_of_block_sections = {section};
	const auto reversed = placeOnRoute(arriving, returning, 1900.0);
	QVERIFY(reversed.has_value());
	QCOMPARE(*reversed, 1100.0);
	const auto forward = placeOnRoute(returning, arriving, 1100.0);
	QVERIFY(forward.has_value());
	QCOMPARE(*forward, 1900.0);
	returning.sequence_of_block_sections.front().ID = "other";
	QVERIFY(!placeOnRoute(arriving, returning, 1900.0));
	returning.sequence_of_block_sections.front().ID = "b";
	returning.sequence_of_block_sections.front().end_node.X = 1.0;
	returning.sequence_of_block_sections.front().GeoXEndNode = 1001000.0;
	QVERIFY(!placeOnRoute(arriving, returning, 1900.0));
}

void TestSplitJoin::refusesTrainsOfDifferentDirections() {
	SceneModel scene = splitJoinScene("split", 0);
	SceneRoute back;
	back.id = "routeBA";
	back.blocks = {"4-B0", "3-B0", "2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(back);
	SceneService& rear = serviceOf(scene, "SC");
	rear.route = back.id;
	rear.stops.back() = splitjoin::stop("A", 1300, -1, 0);
	QVERIFY(hasError(build(scene), "scene.native.connection.direction"));
	SceneModel join = splitJoinScene("join", 0);
	SceneService& closing = serviceOf(join, "JC");
	closing.route = "route1";
	closing.stops.front() = splitjoin::stop("C", -1, 420, 0);
	QVERIFY(hasError(build(join), "scene.native.connection.direction"));
}

void TestSplitJoin::refusesUnreversedPartComposition_data() {
	QTest::addColumn<QString>("variant");
	QTest::newRow("split") << QStringLiteral("split");
	QTest::newRow("join") << QStringLiteral("join");
}

void TestSplitJoin::refusesUnreversedPartComposition() {
	QFETCH(QString, variant);
	SceneModel scene = reversingScene(variant.toStdString(), 0);
	QVERIFY(!hasError(validateScene(scene), "scene.connection.composition"));
	if (variant == "split")
		serviceOf(scene, "SB").composition = "PairArrival";
	else {
		scene.compositions.push_back({"UnreversedPair", {"Unit110", "Unit70", "Unit90"}});
		serviceOf(scene, "JD").composition = "UnreversedPair";
	}
	QVERIFY(hasError(validateScene(scene), "scene.connection.composition"));
}

void TestSplitJoin::refusesTrainsThatCannotStandAtTheStation() {
	// The route of SB and SC starts at 6000 m, and SC stands behind SB: with a front unit of 1990 m its tail is at 5940 m.
	const auto split = [](double frontMetres) {
		SceneModel scene = splitJoinScene("split", 0);
		shortenRoutes(scene, frontMetres, {"SB", "SC"});
		serviceOf(scene, "SA").composition = "Long_SLT";
		serviceOf(scene, "SB").composition = "Long_x1";
		return scene;
	};
	QVERIFY(hasError(build(split(1990.0)), "scene.native.connection.start"));
	QVERIFY(!hasError(build(split(1900.0)), "scene.native.connection.start"));
	// JD, as long as both units, does not fit on the route either.
	SceneModel join = splitJoinScene("join", 0);
	shortenRoutes(join, 1990.0, {"JD"});
	serviceOf(join, "JB").composition = "Long_x1";
	serviceOf(join, "JD").composition = "Long_SLT";
	QVERIFY(hasError(build(join), "scene.native.connection.start"));
}

void TestSplitJoin::checksReversingPartsAcrossSwitchSections() {
	const auto valid = build(reversingSplitAcrossSwitch(8.30));
	std::string errors;
	for (const SceneDiagnostic& diagnostic : valid)
		if (diagnostic.severity == SceneSeverity::Error)
			errors += toDisplayText(diagnostic) + "\n";
	QVERIFY2(errors.empty(), errors.c_str());
	QVERIFY(hasError(build(reversingSplitAcrossSwitch(8.10)), "scene.native.connection.start"));
}

void TestSplitJoin::reversesAtAPlatformWithMultipleNodes_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::reversesAtAPlatformWithMultipleNodes() {
	QFETCH(int, level);
	SceneModel scene = reversingSplitAcrossSwitch(8.70, level);
	const std::string extraNode = "B0.node.platform.extra";
	scene.nodes.push_back({extraNode, "B0", 8.20, 0.0});
	for (SceneArc& arc : scene.arcs)
		if (arc.fromNodeId == "B0.node.5" && arc.toNodeId == "B0.node.switch") {
			SceneArc rest = arc;
			rest.id += ".platform";
			rest.fromNodeId = extraNode;
			arc.toNodeId = extraNode;
			scene.arcs.push_back(rest);
			break;
		}
	for (SceneStation& station : scene.stations)
		if (station.id == "B")
			station.platforms.front().nodeIds.push_back(extraNode);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	QCOMPARE(handover.successors, (std::vector<int>{indexOf("SC"), indexOf("SB")}));
	const Train& arriving = trainOf("SA");
	const Train& front = trainOf("SC");
	const Train& rear = trainOf("SB");
	const Route& incoming = run.infra.routes[static_cast<std::size_t>(arriving.indexOfRoute)];
	QVERIFY(incoming.reversed_direction);
	QVERIFY(!run.infra.routes[static_cast<std::size_t>(front.indexOfRoute)].reversed_direction);
	QCOMPARE(incoming.OriginalRefReversedRoute - arriving.Stations[1].X * 1000, 8200.0);
	QCOMPARE(front.Stations[0].X * 1000, 8000.0);
	QCOMPARE(front.stopNodeMetres(0), front.Stations[0].X * 1000);
	QCOMPARE(rear.stopNodeMetres(0), rear.Stations[0].X * 1000);
	const int t = handover.step;
	QVERIFY(t > 0);
	const auto at = static_cast<std::size_t>(t);
	const double arrivalHead = incoming.OriginalRefReversedRoute - arriving.instant_spatial_position[at - 1];
	QVERIFY(std::abs(front.instant_spatial_position[at] - (arrivalHead + arriving.train_length)) < 1e-6);
	QVERIFY(std::abs(rear.instant_spatial_position[at] - (front.instant_spatial_position[at] - front.train_length)) < 1e-6);
	QVERIFY(std::abs(rear.instant_spatial_position[at] - rear.train_length - arrivalHead) < 1e-6);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::switchBranchTrainHoldsReversingHandover_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::switchBranchTrainHoldsReversingHandover() {
	QFETCH(int, level);
	SceneModel scene = reversingSplitAcrossSwitch(8.70, level);
	SceneStation branchStop;
	branchStop.id = branchStop.name = "E";
	branchStop.hasPosition = true;
	branchStop.positionKm = 12.0;
	branchStop.platforms = {{"E.platform.1", {"B1.node.3"}}};
	scene.stations.push_back(branchStop);
	SceneRoute routeB1;
	routeB1.id = "routeB1";
	routeB1.blocks = {"0-B1", "1-B1"};
	scene.routes.push_back(routeB1);
	scene.services.push_back(splitjoin::service("T", "routeB1", "SLT_Sprinter", 300.0,
		{splitjoin::stop("E", 450, 600, 30), splitjoin::stop("D", 800, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	// T occupies 0-B1, the other leg of the switch section that SC and SB stand on, until after 600 s.
	const Train& branchTrain = trainOf("T");
	QVERIFY(branchTrain.StationDepartures[0] >= 600.0);
	QVERIFY(handover.step > static_cast<int>(branchTrain.StationDepartures[0] / timestep));
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::reversingSplitAcrossDivergingRoutes_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::reversingSplitAcrossDivergingRoutes() {
	QFETCH(int, level);
	SceneModel scene = reversingSplitAcrossSwitch(8.70, level);
	// SC leaves straight on route0 (4-B0), while SB diverges over the switch section to D.
	SceneService& frontService = serviceOf(scene, "SC");
	frontService.route = "route0";
	frontService.stops.back() = splitjoin::stop("C", 1300, -1, 0);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	QCOMPARE(handover.successors, (std::vector<int>{indexOf("SC"), indexOf("SB")}));
	const Train& front = trainOf("SC");
	const Train& rear = trainOf("SB");
	QCOMPARE(rear.partAhead, indexOf("SC"));
	// SB is planned to leave at 700 s, ahead of SC at 705 s, but must wait for SC to clear 4-B0 or the margin.
	const int rearLeaves = departureStep(rear, 0);
	const int frontLeaves = departureStep(front, 0);
	QVERIFY(rearLeaves > frontLeaves);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::splitLeavesOverASwitchSection_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::splitLeavesOverASwitchSection() {
	QFETCH(int, level);
	const CheckedRun checked = runChecked(splitOverSwitchScene(level));
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	QCOMPARE(handover.successors, (std::vector<int>{indexOf("SB"), indexOf("SC")}));
	const Train& front = trainOf("SB");
	const Train& rear = trainOf("SC");
	QCOMPARE(rear.partAhead, indexOf("SB"));
	const Route& frontRoute = run.infra.routes[static_cast<std::size_t>(front.indexOfRoute)];
	const Route& rearRoute = run.infra.routes[static_cast<std::size_t>(rear.indexOfRoute)];
	const auto at = static_cast<std::size_t>(handover.step);
	// SB stands on the switch section and SC on 4-B0, two sections of one stretch of track.
	const std::vector<std::string> frontUnder = routeSectionsUnder(frontRoute, front.instant_spatial_position[at], front.train_length);
	const std::vector<std::string> rearUnder = routeSectionsUnder(rearRoute, rear.instant_spatial_position[at], rear.train_length);
	QCOMPARE(frontUnder.size(), std::size_t{1});
	QCOMPARE(rearUnder.size(), std::size_t{1});
	QVERIFY(frontUnder.front() != rearUnder.front());
	const Section& rearHead = rearRoute.sequence_of_block_sections[static_cast<std::size_t>(rear.entrySection)];
	QCOMPARE(rearHead.ID, rearUnder.front());
	const std::vector<std::string> conflicts = conflictingSectionIds(run, rearHead);
	QVERIFY(std::find(conflicts.begin(), conflicts.end(), frontUnder.front()) != conflicts.end());
	const int leaves = departureStep(rear, 0);
	QVERIFY(leaves > departureStep(front, 0));
	if (isMovingBlockLevel(level))
		return;
	// At a fixed-block level SC leaves in the first step after the one in which no section under SB conflicts with its head section.
	const auto inTheWay = [&](int step) {
		const std::vector<std::string> under =
			routeSectionsUnder(frontRoute, front.instant_spatial_position[static_cast<std::size_t>(step)], front.train_length);
		return std::any_of(under.begin(), under.end(),
			[&conflicts](const std::string& id) { return std::find(conflicts.begin(), conflicts.end(), id) != conflicts.end(); });
	};
	QVERIFY(inTheWay(leaves - 2));
	QVERIFY(!inTheWay(leaves - 1));
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::splitsIntoThreePartsAndReverses_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::splitsIntoThreePartsAndReverses() {
	QFETCH(int, level);
	SceneModel scene = reversingScene("split", level);
	scene.compositions.push_back({"Single70", {"Unit70"}});
	scene.compositions.push_back({"Single90", {"Unit90"}});
	serviceOf(scene, "SB").composition = "Single70";
	serviceOf(scene, "SC").composition = "Single90";
	SceneService rear = serviceOf(scene, "SC");
	rear.id = rear.operatingCode = "SD";
	rear.composition = "Single";
	rear.stops = {splitjoin::stop("B", -1, 710, 30), splitjoin::stop("A", 1500, -1, 0)};
	scene.services.push_back(rear);
	scene.rollingStockConnections.push_back(splitjoin::connection("split-b-3", "SA", "SD", 3));
	QVERIFY(!hasError(validateScene(scene), "scene.connection.composition"));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	QCOMPARE(handover.successors, (std::vector<int>{indexOf("SD"), indexOf("SC"), indexOf("SB")}));
	QCOMPARE(trainOf("SD").partAhead, -1);
	QCOMPARE(trainOf("SC").partAhead, indexOf("SD"));
	QCOMPARE(trainOf("SB").partAhead, indexOf("SC"));
	const Train& arriving = trainOf("SA");
	const auto at = static_cast<std::size_t>(handover.step);
	const Route& returning = run.infra.routes[static_cast<std::size_t>(trainOf("SD").indexOfRoute)];
	// The parts cover the body of SA from its tail to its head, without gaps.
	double head = returning.OriginalRefReversedRoute - (arriving.instant_spatial_position[at - 1] - arriving.train_length);
	for (const char* const id : {"SD", "SC", "SB"}) {
		const Train& part = trainOf(id);
		QVERIFY2(std::abs(part.instant_spatial_position[at] - head) < 1e-6, id);
		head -= part.train_length;
	}
	QVERIFY(std::abs(returning.OriginalRefReversedRoute - head - arriving.instant_spatial_position[at - 1]) < 1e-6);
	QVERIFY(departureStep(trainOf("SD"), 0) < departureStep(trainOf("SC"), 0));
	QVERIFY(departureStep(trainOf("SC"), 0) < departureStep(trainOf("SB"), 0));
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::dissolvesAReversingJoinThatCannotStand_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::dissolvesAReversingJoinThatCannotStand() {
	QFETCH(int, level);
	// JC is planned with its tail at 8142 m, 1.5 m before the switch to D, where the builder lets JD stand.
	const SceneModel scene = reversingJoinAcrossSwitch(8.1435, level);
	QVERIFY(!hasError(build(scene), "scene.native.connection.start"));
	// Held 3 m short of its stand when the join is due, as a train within kAtStopM of its stop can be, JC has its tail beyond the
	// switch.
	const CheckedRun checked = runChecked(scene, "baseline", [](int step) {
		SimulationRun& run = simulation.mutableRun();
		Train& closing = run.trains[static_cast<std::size_t>(indexOf("JC"))];
		const int stop = closing.runEndStop;
		if (closing.StoppedForServiceStop && closing.serviceStopOf(closing.CurrentServiceStop) == stop && isPendingHandover(run, closing.continuesIn)
			&& step - closing.stop >= closing.Stations[static_cast<std::size_t>(stop)].StopTime)
			closing.instant_spatial_position[static_cast<std::size_t>(step)] -= kAtStopM - 1.0;
	});
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const RollingStockHandover& handover = simulation.run().handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Dissolved);
	QCOMPARE(handover.reason, std::string("train JC-1 does not stand on the route of train JD-1"));
	QCOMPARE(checked.handoverRows.size(), 2);
	QVERIFY(checked.handoverRows[1].endsWith("\tdissolved: train JC-1 does not stand on the route of train JD-1"));
	// JB and JC end their runs at B, and JD starts there on its own.
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QVERIFY(trainOf("JD").StationArrivals[1] >= 0.0);
}

void TestSplitJoin::splitsAtTheStation_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("frontMetres");
	QTest::addColumn<bool>("mayCouple");
	for (const int level : {0, 2, 3, 4, 5})
		QTest::addRow("level %d", level) << level << 70.0 << true;
	for (const int level : {3, 4})
		QTest::addRow("level %d, short front part", level) << level << 40.0 << true;
	QTest::newRow("level 4, short front part that may not couple") << 4 << 40.0 << false;
}

void TestSplitJoin::splitsAtTheStation() {
	QFETCH(int, level);
	QFETCH(double, frontMetres);
	QFETCH(bool, mayCouple);
	SceneModel scene = splitJoinScene("split", level);
	if (!mayCouple)
		scene.settings.virtualCouplingServices = {"SA"};
	SceneTrainUnit unit = scene.trainUnits.front();
	unit.id = "Front";
	unit.physical.length_m = frontMetres;
	scene.trainUnits.push_back(unit);
	scene.compositions.push_back({"Front", {"Front"}});
	scene.compositions.push_back({"Both", {"Front", "SLT_Sprinter"}});
	serviceOf(scene, "SA").composition = "Both";
	serviceOf(scene, "SB").composition = "Front";
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	QCOMPARE(handover.successors, (std::vector<int>{indexOf("SB"), indexOf("SC")}));
	const Train& arriving = trainOf("SA");
	const Train& front = trainOf("SB");
	const Train& rear = trainOf("SC");
	QCOMPARE(rear.partAhead, indexOf("SB"));
	QCOMPARE(front.partAhead, -1);
	QCOMPARE(rear.shortCallStop, 0);
	QCOMPARE(rear.shortCallMetres, frontMetres);
	QCOMPARE(front.shortCallStop, -1);
	// The parts stand where SA stood, one behind the other, on the sections that it held, and in the step of the handover.
	const int t = handover.step;
	const auto at = static_cast<std::size_t>(t);
	QCOMPARE(arriving.End_Time, t - 1);
	QCOMPARE(front.instant_spatial_position[at], arriving.instant_spatial_position[at - 1]);
	QVERIFY(std::abs(rear.instant_spatial_position[at] - (front.instant_spatial_position[at] - front.train_length)) < 1e-6);
	QCOMPARE(arriving.train_length, front.train_length + rear.train_length);
	for (const Train* part : {&front, &rear}) {
		QCOMPARE(part->departureNotBefore, handover.arrivalSeconds + kDefaultSplitSeconds);
		QVERIFY(part->StationArrivals[part->numStations - 1] >= 0.0);
		QVERIFY(part->OutOfSimulation);
	}
	// SC leaves after its plan, in the first step after the one in which SB no longer stands in its way.
	const int leaves = departureStep(rear, 0);
	QVERIFY(leaves > rear.ScheduledDepartures[0] + 1);
	const auto inTheWay = [&](int step) {
		const double frontTail = front.instant_spatial_position[static_cast<std::size_t>(step)] - front.train_length;
		const double rearHead = rear.instant_spatial_position[static_cast<std::size_t>(step)];
		return isMovingBlockLevel(level) ? frontTail - rearHead <= run.settings.endOfAuthorityMarginM : frontTail < 8000.0;
	};
	QVERIFY(inTheWay(leaves - 2));
	QVERIFY(!inTheWay(leaves - 1));
	// While SA stands for the split it says so; the parts wait for the split, and SC then for SB.
	QCOMPARE(checked.holdTexts.at("SA-1"), (std::vector<std::string>{"Splits into SB-1, SC-1"}));
	QVERIFY(checked.holdTexts.at("SB-1").empty());
	QCOMPARE(checked.holdTexts.at("SC-1"), (std::vector<std::string>{"Waits for SB-1 to clear"}));
	// One row per part.
	QCOMPARE(checked.handoverRows.size(), 3);
	QVERIFY(checked.handoverRows[1].startsWith("SA-1\tSB-1\tB\t"));
	QVERIFY(checked.handoverRows[2].startsWith("SA-1\tSC-1\tB\t"));
	QVERIFY(checked.handoverRows[2].endsWith("\tdone"));
}

void TestSplitJoin::splitsAndReversesAtTheTerminus_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::splitsAndReversesAtTheTerminus() {
	QFETCH(int, level);
	const SceneModel scene = reversingScene("split", level);
	QVERIFY(!hasError(validateScene(scene), "scene.connection.composition"));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	QCOMPARE(handover.successors, (std::vector<int>{indexOf("SC"), indexOf("SB")}));
	const Train& arriving = trainOf("SA");
	const Train& front = trainOf("SC");
	const Train& rear = trainOf("SB");
	const Route& returning = run.infra.routes[static_cast<std::size_t>(front.indexOfRoute)];
	QVERIFY(returning.reversed_direction);
	QCOMPARE(returning.OriginalRefReversedRoute, 8020.0);
	QCOMPARE(front.train_length, 110.0);
	QCOMPARE(rear.train_length, 160.0);
	QCOMPARE(arriving.train_length, front.train_length + rear.train_length);
	QCOMPARE(front.partAhead, -1);
	QCOMPARE(rear.partAhead, indexOf("SC"));
	const int t = handover.step;
	QVERIFY(t > 0);
	const auto at = static_cast<std::size_t>(t);
	QCOMPARE(arriving.End_Time, t - 1);
	const double arrivalHead = arriving.instant_spatial_position[at - 1];
	// The departure head is the arrival tail; the two parts still occupy the arrival train's whole body, without a gap.
	QVERIFY(std::abs(returning.OriginalRefReversedRoute - front.instant_spatial_position[at] - (arrivalHead - arriving.train_length)) < 1e-6);
	QVERIFY(std::abs(rear.instant_spatial_position[at] - (front.instant_spatial_position[at] - front.train_length)) < 1e-6);
	QVERIFY(std::abs(returning.OriginalRefReversedRoute - (rear.instant_spatial_position[at] - rear.train_length) - arrivalHead) < 1e-6);
	for (const Train* part : {&front, &rear}) {
		QCOMPARE(part->earliestActiveTrajectoryIndex, t);
		QCOMPARE(part->departureNotBefore, handover.arrivalSeconds + kDefaultSplitSeconds);
		QVERIFY(firstDepartureSeconds(*part) >= part->departureNotBefore);
		QVERIFY(part->StationArrivals[part->numStations - 1] >= 0.0);
		QVERIFY(part->OutOfSimulation);
	}
	// SB is due first but must wait for SC, which was the rear part on arrival.
	const int leaves = departureStep(rear, 0);
	QVERIFY(leaves > rear.ScheduledDepartures[0] + 1);
	const double sectionEnd = returning.sequence_of_block_sections[static_cast<std::size_t>(rear.entrySection)].end_node.X * 1000;
	const auto inTheWay = [&](int step) {
		const double frontTail = front.instant_spatial_position[static_cast<std::size_t>(step)] - front.train_length;
		const double rearHead = rear.instant_spatial_position[static_cast<std::size_t>(step)];
		return isMovingBlockLevel(level) ? frontTail - rearHead <= run.settings.endOfAuthorityMarginM : frontTail < sectionEnd;
	};
	QVERIFY(inTheWay(leaves - 2));
	QVERIFY(!inTheWay(leaves - 1));
	QVERIFY(std::find(checked.holdTexts.at("SB-1").begin(), checked.holdTexts.at("SB-1").end(), "Waits for SC-1 to clear")
		!= checked.holdTexts.at("SB-1").end());
}

void TestSplitJoin::lateArrivalDelaysEveryPart() {
	const CheckedRun checked = runChecked(splitJoinScene("split-late", 0));
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	for (std::size_t k = 0; k < 2; ++k) {
		const Train& part = run.trains[static_cast<std::size_t>(handover.successors[k])];
		const double ready = handover.arrivalSeconds + kDefaultSplitSeconds;
		QCOMPARE(part.departureNotBefore, ready);
		QVERIFY(firstDepartureSeconds(part) >= ready);
		QCOMPARE(handoverPassedOnDelay(run, handover, k),
			std::min(std::max(0.0, ready - part.ScheduledDepartures[0]), firstDepartureSeconds(part) - part.ScheduledDepartures[0]));
	}
	QVERIFY(handoverPassedOnDelay(run, handover, 0) > 0.0);
	const std::string ready = formatClockSeconds(std::llround(run.settings.startingSimulationTime + handover.arrivalSeconds + kDefaultSplitSeconds));
	QCOMPARE(checked.holdTexts.at("SB-1"), (std::vector<std::string>{"Split from SA-1, ready at " + ready}));
	QCOMPARE(checked.holdTexts.at("SC-1").front(), "Split from SA-1, ready at " + ready);
}

void TestSplitJoin::joinsAtTheStation_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 1, 2, 3, 4, 5})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::joinsAtTheStation() {
	QFETCH(int, level);
	const CheckedRun checked = runChecked(splitJoinScene("join", level));
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	const Train& first = trainOf("JB");
	const Train& closing = trainOf("JC");
	const Train& joined = trainOf("JD");
	QCOMPARE(closing.joinPartner, indexOf("JB"));
	QCOMPARE(first.joinPartner, -1);
	QCOMPARE(closing.shortCallStop, 1);
	// JC stood behind JB with a gap of kJoinGapM, never less, and ran no faster than the approach speed from the call-on point.
	const int t = handover.step;
	const double firstTail = first.instant_spatial_position[static_cast<std::size_t>(t - 1)] - first.train_length;
	double smallestGap = std::numeric_limits<double>::infinity();
	double fastest = 0.0;
	// JC waits at A, where JB stood too, until it leaves there.
	for (auto step = static_cast<int>(closing.ScheduledDepartures[0]) + 1; step < t; ++step) {
		const auto at = static_cast<std::size_t>(step);
		smallestGap = std::min(smallestGap, first.instant_spatial_position[at] - first.train_length - closing.instant_spatial_position[at]);
		if (closing.instant_spatial_position[at] >= closing.joinCapFromMetres)
			fastest = std::max(fastest, closing.instant_train_speed[at]);
	}
	const double stood = firstTail - closing.instant_spatial_position[static_cast<std::size_t>(t - 1)];
	QVERIFY2(stood >= kJoinGapM && stood < kJoinGapM + kAtStopM, std::to_string(stood).c_str());
	QVERIFY2(smallestGap >= kJoinGapM - 1e-6, std::to_string(smallestGap).c_str());
	QVERIFY2(fastest <= kJoinApproachSpeedMs + 1e-9 && fastest > 0.0, std::to_string(fastest).c_str());
	QVERIFY(closing.joinCapFromMetres < closing.joinStandMetres);
	// JD stands where JB stood with its head, over both, and leaves on time: the join time after JC arrived is before its plan.
	QCOMPARE(joined.instant_spatial_position[static_cast<std::size_t>(t)], first.instant_spatial_position[static_cast<std::size_t>(t - 1)]);
	QCOMPARE(joined.train_length, first.train_length + closing.train_length);
	QCOMPARE(handover.arrivalSeconds, closing.StationArrivals[1]);
	QCOMPARE(joined.departureNotBefore, handover.arrivalSeconds + kDefaultJoinSeconds);
	QCOMPARE(firstDepartureSeconds(joined), joined.ScheduledDepartures[0]);
	QVERIFY(joined.StationArrivals[joined.numStations - 1] >= 0.0);
	QCOMPARE(checked.holdTexts.at("JB-1"), (std::vector<std::string>{"Waits to join JC-1 as JD-1"}));
	QCOMPARE(checked.holdTexts.at("JC-1"), (std::vector<std::string>{"Joining JB-1", "Waits to join JB-1 as JD-1"}));
	QVERIFY(checked.holdTexts.at("JD-1").empty());
	QCOMPARE(checked.handoverRows.size(), 2);
	QVERIFY(checked.handoverRows[1].startsWith("JB-1, JC-1\tJD-1\tB\t"));
}

void TestSplitJoin::joinsFromTheSectionBehind_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("starts");
	for (const int level : {0, 1, 2, 3, 4, 5}) {
		QTest::addRow("level %d, starts there", level) << level << true;
		QTest::addRow("level %d, calls there", level) << level << false;
	}
}

void TestSplitJoin::joinsFromTheSectionBehind() {
	QFETCH(int, level);
	QFETCH(bool, starts);
	SceneModel scene = splitJoinScene("join", level);
	SceneStation behind;
	behind.id = behind.name = "Q";
	behind.platforms = {{"Q.platform.1", {"B0.node.4"}}};
	scene.stations.push_back(behind);
	std::vector<SceneStop>& stops = serviceOf(scene, "JC").stops;
	if (starts)
		stops.front() = splitjoin::stop("Q", -1, 420, 0);
	else
		stops.insert(stops.begin() + 1, splitjoin::stop("Q", -1, 700, 30));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	QCOMPARE(firstDepartureSeconds(trainOf("JD")), trainOf("JD").ScheduledDepartures[0]);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::joinsAndReversesAtTheTerminus_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::joinsAndReversesAtTheTerminus() {
	QFETCH(int, level);
	SceneModel scene = reversingScene("join", level);
	// The first train has a longer dwell than the last arriver, so every predecessor's readiness matters.
	serviceOf(scene, "JB").stops.back().dwellSeconds = 1000.0;
	QVERIFY(!hasError(validateScene(scene), "scene.connection.composition"));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	QCOMPARE(handover.predecessors, (std::vector<int>{indexOf("JB"), indexOf("JC")}));
	const Train& first = trainOf("JB");
	const Train& closing = trainOf("JC");
	const Train& joined = trainOf("JD");
	const Route& returning = run.infra.routes[static_cast<std::size_t>(joined.indexOfRoute)];
	QVERIFY(returning.reversed_direction);
	QCOMPARE(returning.OriginalRefReversedRoute, 8020.0);
	QCOMPARE(first.train_length, 160.0);
	QCOMPARE(closing.train_length, 110.0);
	QCOMPARE(closing.joinPartner, indexOf("JB"));
	QCOMPARE(first.joinPartner, -1);
	QVERIFY(first.StationArrivals[1] < closing.StationArrivals[1]);
	const int t = handover.step;
	QVERIFY(t > 0);
	const auto at = static_cast<std::size_t>(t);
	const double firstTail = first.instant_spatial_position[at - 1] - first.train_length;
	const double closingHead = closing.instant_spatial_position[at - 1];
	const double stood = firstTail - closingHead;
	QVERIFY2(stood >= kJoinGapM && stood < kJoinGapM + kAtStopM, std::to_string(stood).c_str());
	double smallestGap = std::numeric_limits<double>::infinity();
	for (int step = static_cast<int>(closing.ScheduledDepartures[0]) + 1; step < t; ++step) {
		const auto sample = static_cast<std::size_t>(step);
		smallestGap = std::min(smallestGap, first.instant_spatial_position[sample] - first.train_length - closing.instant_spatial_position[sample]);
	}
	QVERIFY2(smallestGap >= kJoinGapM - 1e-6, std::to_string(smallestGap).c_str());
	// The last arrival's actual tail becomes the departure head, and the coupled length excludes the approach gap.
	QVERIFY(std::abs(returning.OriginalRefReversedRoute - joined.instant_spatial_position[at] - (closingHead - closing.train_length)) < 1e-6);
	QCOMPARE(joined.train_length, first.train_length + closing.train_length);
	QCOMPARE(joined.earliestActiveTrajectoryIndex, t);
	QCOMPARE(first.End_Time, t - 1);
	QCOMPARE(closing.End_Time, t - 1);
	QCOMPARE(handover.arrivalSeconds, closing.StationArrivals[1]);
	QCOMPARE(joined.departureNotBefore, handover.arrivalSeconds + kDefaultJoinSeconds);
	QVERIFY(first.StationArrivals[1] + 1000.0 > closing.StationArrivals[1] + kDefaultJoinSeconds);
	for (const Train* predecessor : {&first, &closing}) {
		const double ready = predecessor->StationArrivals[1] + predecessor->Stations[1].StopTime;
		QVERIFY(t * timestep >= ready);
		QVERIFY(firstDepartureSeconds(joined) >= ready);
	}
	QVERIFY(firstDepartureSeconds(joined) >= joined.departureNotBefore);
	QVERIFY(firstDepartureSeconds(joined) > joined.ScheduledDepartures[0]);
	QVERIFY(joined.StationArrivals[joined.numStations - 1] >= 0.0);
	QVERIFY(joined.OutOfSimulation);
}

void TestSplitJoin::joinsAcrossALevelBorder_data() {
	QTest::addColumn<int>("before");
	QTest::addColumn<int>("after");
	QTest::addColumn<bool>("heldAtBorder");
	for (const auto& [before, after] : std::vector<std::pair<int, int>>{{4, 0}, {3, 0}, {4, 2}, {0, 4}}) {
		QTest::addRow("level %d to %d", before, after) << before << after << false;
		QTest::addRow("level %d to %d, held at the border", before, after) << before << after << true;
	}
}

void TestSplitJoin::joinsAcrossALevelBorder() {
	QFETCH(int, before);
	QFETCH(int, after);
	QFETCH(bool, heldAtBorder);
	SceneModel scene = splitJoinScene("join", before);
	if (heldAtBorder) {
		SceneIncident breakdown{"held-1", IncidentType::TrainBreakdown, "JB", 330.0, 800.0};
		breakdown.hasEndSeconds = true;
		scene.scenarios.front().incidents.push_back(breakdown);
	}
	const CheckedRun checked = runChecked(changeLevelAt(scene, 6.0, after));
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	const Train& first = trainOf("JB");
	const Train& closing = trainOf("JC");
	const int t = handover.step;
	const double stood = first.instant_spatial_position[static_cast<std::size_t>(t - 1)] - first.train_length
		- closing.instant_spatial_position[static_cast<std::size_t>(t - 1)];
	QVERIFY2(stood >= kJoinGapM && stood < kJoinGapM + kAtStopM, std::to_string(stood).c_str());
	if (heldAtBorder) {
		constexpr double kBorderMetres = 6000.0;
		bool stoodAtBorder = false;
		for (std::size_t at = static_cast<std::size_t>(closing.ScheduledDepartures[0]) + 1; at < static_cast<std::size_t>(t); ++at)
			stoodAtBorder = stoodAtBorder
				|| (closing.instant_train_speed[at] == 0.0 && closing.instant_spatial_position[at] <= kBorderMetres
					&& kBorderMetres - closing.instant_spatial_position[at] < kAtStopM);
		QVERIFY(stoodAtBorder);
	}
	const Train& joined = trainOf("JD");
	if (!heldAtBorder)
		QCOMPARE(firstDepartureSeconds(joined), joined.ScheduledDepartures[0]);
	QVERIFY(joined.StationArrivals[joined.numStations - 1] >= 0.0);
}

void TestSplitJoin::lateTrainDelaysTheJoinedTrain() {
	const CheckedRun checked = runChecked(splitJoinScene("join-late", 0));
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	const Train& joined = trainOf("JD");
	const double ready = handover.arrivalSeconds + kDefaultJoinSeconds;
	QCOMPARE(joined.departureNotBefore, ready);
	QVERIFY(ready > joined.ScheduledDepartures[0]);
	QVERIFY(firstDepartureSeconds(joined) >= ready);
	QCOMPARE(handoverPassedOnDelay(run, handover), ready - joined.ScheduledDepartures[0]);
	const std::string readyText = formatClockSeconds(std::llround(run.settings.startingSimulationTime + ready));
	QCOMPARE(checked.holdTexts.at("JD-1"), (std::vector<std::string>{"Joined from JB-1, JC-1, ready at " + readyText}));
}

void TestSplitJoin::joinedTrainIsPredictedFromTheLatestTrain() {
	// JC breaks down from 500 s to 1100 s and is still on its way to B at 1300 s, after its planned arrival at 1080 s.
	double predicted = -1.0;
	const CheckedRun checked = runChecked(splitJoinScene("join-late", 0), "baseline", [&predicted](int step) {
		if (step == 1300)
			predicted = liveTrainProgress(simulation.run(), trainOf("JD"), 0, step).delay;
	});
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const Train& closing = trainOf("JC");
	QVERIFY(closing.StationArrivals[1] > 1300.0);
	// JC is at least 1300 - 1080 s late, so JD at least that plus the join time after 1080 s minus its plan of 1500 s.
	QVERIFY2(predicted >= 1300.0 + kDefaultJoinSeconds - 1500.0, std::to_string(predicted).c_str());
}

void TestSplitJoin::thirdTrainKeepsTheApproachClosed_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::thirdTrainKeepsTheApproachClosed() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	scene.services.push_back(splitjoin::service("T", "routeAB", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 300, 0), splitjoin::stop("B", 600, -1, 30)}));
	SceneIncident stuck{"stuck", IncidentType::TrainBreakdown, "T", 550.0, 5000.0};
	stuck.hasEndSeconds = true;
	scene.scenarios.front().incidents.push_back(stuck);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const Train& third = trainOf("T");
	const Train& closing = trainOf("JC");
	QCOMPARE(closing.joinPartner, indexOf("JB"));
	QVERIFY(!closing.joinApproachClear);
	const std::size_t last = closing.instant_spatial_position.size() - 1;
	QVERIFY(closing.CanEnter && closing.instant_spatial_position[last] > 1000.0);
	QCOMPARE(closing.instant_train_speed[last], 0.0);
	QVERIFY(closing.instant_spatial_position[last] < third.instant_spatial_position[last] - third.train_length);
	QVERIFY(checked.holdTexts.at("JC-1").empty());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Pending);
}

void TestSplitJoin::thirdTrainBeyondASwitchKeepsTheApproachClosed_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 1, 2, 3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::thirdTrainBeyondASwitchKeepsTheApproachClosed() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	addMergeBeforeB(scene, 9.0, 9.05);
	// B is on 3-B0, and the switch on 4-B0, where T waits.
	scene.blocks[3].lengthKm = 2.3;
	scene.blocks[4].lengthKm = 1.7;
	for (const char* const id : {"routeCB", "routeMergeB"})
		std::find_if(scene.routes.begin(), scene.routes.end(), [id](const SceneRoute& route) { return route.id == id; })->blocks.push_back("3-B0");
	addRouteBA(scene);
	SceneRoute through;
	through.id = "routeCA";
	through.blocks = {"7-B0", "6-B0", "5-B0", "4-B0", "3-B0", "2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(through);
	serviceOf(scene, "JB").route = "routeCB";
	serviceOf(scene, "JB").stops.front() = splitjoin::stop("C", -1, 120, 0);
	serviceOf(scene, "JC").route = "routeMergeB";
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("D", -1, 420, 0);
	serviceOf(scene, "JD").route = "routeBA";
	serviceOf(scene, "JD").stops.back() = splitjoin::stop("A", 1900, -1, 0);
	scene.services.push_back(
		splitjoin::service("T", "routeCA", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, 240, 0), splitjoin::stop("A", 2300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const Train& third = trainOf("T");
	const Train& closing = trainOf("JC");
	QCOMPARE(closing.joinPartner, indexOf("JB"));
	QVERIFY(!closing.joinApproachClear);
	const std::size_t last = closing.instant_spatial_position.size() - 1;
	QCOMPARE_GT(closing.instant_spatial_position[last], 3000.0);
	QCOMPARE(closing.instant_train_speed[last], 0.0);
	QCOMPARE_LT(closing.instant_spatial_position[last], third.instant_spatial_position[last] - third.train_length);
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Pending);
}

void TestSplitJoin::trainBeforeThePartnerLetsTheJoinComplete_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("nextBlock");
	QTest::addColumn<double>("startKm"); // of JC, 0 when it comes from W
	for (const int level : {3, 4}) {
		QTest::addRow("level %d", level) << level << false << 0.0;
		QTest::addRow("level %d, JC starts in the block of JB", level) << level << false << 6.66;
		QTest::addRow("level %d, less than the margin before a switch in the next block", level) << level << true << 0.0;
	}
}

void TestSplitJoin::trainBeforeThePartnerLetsTheJoinComplete() {
	QFETCH(int, level);
	QFETCH(bool, nextBlock);
	QFETCH(double, startKm);
	SceneModel scene = twoSwitchScene("join", level, nextBlock ? 8.10 : 7.50, nextBlock ? 7.90 : 6.80, "routeWC", 0);
	scene.services.pop_back();
	for (const char* const id : {"JB", "JC", "JD"})
		serviceOf(scene, id).route = "routeWC";
	serviceOf(scene, "JB").stops.front() = splitjoin::stop("W", -1, 120, 0);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("W", -1, nextBlock ? 700 : 260, 0);
	if (startKm > 0) {
		addNodeOnMainTrack(scene, "B0.node.p", startKm);
		addStation(scene, "P", "B0.node.p", startKm);
		serviceOf(scene, "JC").stops.front() = splitjoin::stop("P", -1, 700, 0);
	}
	addReversedRoute(scene, "routeEA", "routeAE");
	const double stopKm = nextBlock ? 8.18 : 7.65;
	addNode(scene, "B2", "B2.node.stop", stopKm);
	addStation(scene, "S", "B2.node.stop", stopKm);
	scene.services.push_back(splitjoin::service("U", "routeEA", "SLT_Sprinter", -1.0,
		{splitjoin::stop("E", -1, 60, 0), splitjoin::stop("S", 400, 1200, 30), splitjoin::stop("A", 2300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
}

void TestSplitJoin::signalFailureHoldsTheApproach_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 2, 3, 4, 5})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::signalFailureHoldsTheApproach() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	scene.signals.push_back({"sig.join", "3-B0"});
	SceneIncident failure{"failure", IncidentType::SignalFailure, "sig.join", 450.0, 1200.0};
	failure.hasEndSeconds = true;
	scene.scenarios.front().incidents.push_back(failure);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const Train& closing = trainOf("JC");
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	// JC stood before the section of JB until the failure ended.
	for (int step = 450; step < 1200; ++step)
		QVERIFY(closing.instant_spatial_position[static_cast<std::size_t>(step)] < 6000.0);
	QVERIFY(closing.StationArrivals[1] > 1200.0);
}

void TestSplitJoin::dissolvedJoinLetsEveryTrainRunAlone_data() {
	QTest::addColumn<QString>("cancelled");
	QTest::addColumn<double>("seconds");
	QTest::addColumn<int>("level");
	QTest::addRow("JC before it enters, level 0") << "JC" << 400.0 << 0;
	QTest::addRow("JC before it enters, level 4") << "JC" << 400.0 << 4;
	QTest::addRow("JB before it enters, level 0") << "JB" << 100.0 << 0;
	QTest::addRow("JD before the approach, level 0") << "JD" << 500.0 << 0;
	QTest::addRow("JD before the approach, level 4") << "JD" << 500.0 << 4;
	QTest::addRow("JD past the call-on point, level 0") << "JD" << 760.0 << 0;
	QTest::addRow("JD past the call-on point, level 4") << "JD" << 690.0 << 4;
}

void TestSplitJoin::dissolvedJoinLetsEveryTrainRunAlone() {
	QFETCH(QString, cancelled);
	QFETCH(double, seconds);
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	cancel(scene, cancelled.toStdString(), seconds);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Dissolved);
	const std::string unfinished = unfinishedTrains({cancelled.toStdString()});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	const Train& closing = trainOf("JC");
	if (cancelled == "JD") {
		// JC called short of the node, behind where JB stood.
		QVERIFY(closing.shortCallStop == 1);
		QVERIFY(closing.instant_spatial_position[static_cast<std::size_t>(closing.End_Time)] < 8000.0 - trainOf("JB").train_length);
	}
	if (cancelled != "JD")
		QVERIFY(trainOf("JD").StationArrivals[1] >= 0.0);
}

void TestSplitJoin::measuresKeepEveryTrainSafe_data() {
	QTest::addColumn<QString>("variant");
	QTest::addColumn<QString>("what");
	QTest::addColumn<QString>("cancelled");
	QTest::addColumn<bool>("dissolved");
	QTest::addRow("split, SA breaks down and ends its run at B") << "split" << "breakdown-end" << "" << true;
	QTest::addRow("split, SA breaks down at B") << "split" << "breakdown-at-B" << "" << false;
	QTest::addRow("split, SA cancelled") << "split" << "cancel" << "SA" << true;
	QTest::addRow("split, SB cancelled") << "split" << "cancel" << "SB" << true;
	QTest::addRow("split, SC cancelled") << "split" << "cancel" << "SC" << true;
	QTest::addRow("split, SA short turned at B") << "split" << "turn-arriving" << "" << true;
	QTest::addRow("split, a train short turned into SC") << "split" << "turn-into" << "" << true;
	QTest::addRow("join, JB breaks down and ends its run at B") << "join" << "breakdown-end" << "" << true;
	QTest::addRow("join, JB breaks down at B") << "join" << "breakdown-at-B" << "" << false;
	QTest::addRow("join, a train short turned into JD") << "join" << "turn-into" << "" << true;
}

void TestSplitJoin::measuresKeepEveryTrainSafe() {
	QFETCH(QString, variant);
	QFETCH(QString, what);
	QFETCH(QString, cancelled);
	QFETCH(bool, dissolved);
	const bool split = variant == "split";
	SceneModel scene = splitJoinScene(variant.toStdString(), 0);
	const std::string arriving = split ? "SA" : "JB";
	std::vector<std::string> gone;
	if (what == "breakdown-end" || what == "breakdown-at-B") {
		// SA or JB arrives at B at about 390 s and dwells there for 30 s.
		const bool ends = what == "breakdown-end";
		SceneIncident breakdown{"breakdown", IncidentType::TrainBreakdown, arriving, ends ? 300.0 : 400.0, ends ? 600.0 : 900.0};
		breakdown.hasEndSeconds = true;
		if (ends)
			breakdown.endAtStation = "B";
		scene.scenarios.front().incidents.push_back(breakdown);
	} else if (what == "cancel") {
		cancel(scene, cancelled.toStdString(), 30.0);
		gone.push_back(cancelled.toStdString());
	} else if (what == "turn-arriving") {
		addRouteBA(scene);
		scene.services.push_back(splitjoin::service("R", "routeBA", "SLT_Sprinter_x2", -1.0, {splitjoin::stop("B", -1, 800, 30), splitjoin::stop("A", 1100, -1, 0)}));
		shortTurnAtB(scene, "SA", "R", 200.0);
	} else {
		// X comes from C on route1 with the composition of the train that it forms at B.
		const std::string formed = split ? "SC" : "JD";
		const std::string composition = split ? "SLT_Sprinter" : "SLT_Sprinter_x2";
		scene.services.push_back(splitjoin::service("X", "route1", composition, -1.0,
			{splitjoin::stop("C", -1, 100, 0), splitjoin::stop("B", 400, -1, 30), splitjoin::stop("A", 700, -1, 0)}));
		shortTurnAtB(scene, "X", formed, 200.0);
	}
	// A train of two units turns at B only at a platform that holds it.
	for (SceneStation& station : scene.stations)
		if (station.id == "B")
			for (ScenePlatform& platform : station.platforms) {
				platform.hasLength = true;
				platform.lengthM = 200.0;
			}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const RollingStockHandover& handover = simulation.run().handovers.front();
	QCOMPARE(handover.state == RollingStockHandover::State::Dissolved, dissolved);
	QVERIFY(dissolved || handover.state == RollingStockHandover::State::Done);
	if (what == "breakdown-at-B")
		QVERIFY(handover.step >= 900);
	// A short turn forms its return by a handover of its own, after the one of the split or join.
	if (what.startsWith("turn")) {
		QCOMPARE(simulation.run().handovers.size(), std::size_t{2});
		QVERIFY(simulation.run().handovers.back().state == RollingStockHandover::State::Done);
	}
	const std::string unfinished = unfinishedTrains(gone);
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::removedMiddlePartKeepsTheRearPartBack_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::removedMiddlePartKeepsTheRearPartBack() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("split", level);
	scene.compositions.push_back({"SLT_Sprinter_x3", {"SLT_Sprinter", "SLT_Sprinter", "SLT_Sprinter"}});
	serviceOf(scene, "SA").composition = "SLT_Sprinter_x3";
	scene.services.push_back(
		splitjoin::service("SD", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("B", -1, 710, 30), splitjoin::stop("C", 1500, -1, 0)}));
	scene.rollingStockConnections.push_back(splitjoin::connection("split-b-3", "SA", "SD", 3));
	cancel(scene, "SC", 450.0);
	SceneIncident held{"held", IncidentType::TrainBreakdown, "SB", 430.0, 1000.0};
	held.hasEndSeconds = true;
	scene.scenarios.front().incidents.push_back(held);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	const Train& front = trainOf("SB");
	const Train& middle = trainOf("SC");
	const Train& rear = trainOf("SD");
	QCOMPARE(rear.partAhead, indexOf("SC"));
	// SC left the network at B before SD was due. At level 0 SD, on the section of SB, leaves only after SB; at level 4 it may leave
	// and close up to the safety margin behind SB, which the checks of every step cover.
	QVERIFY(middle.OutOfSimulation && middle.StationDepartures[0] < 0.0);
	if (level == 0)
		QVERIFY2(departureStep(rear, 0) > departureStep(front, 0),
			(std::to_string(departureStep(rear, 0)) + " " + std::to_string(departureStep(front, 0))).c_str());
	QVERIFY(front.StationArrivals[1] >= 0.0 && rear.StationArrivals[1] >= 0.0);
}

void TestSplitJoin::joinApproachKeepsTheTrackLimit_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 2, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::joinApproachKeepsTheTrackLimit() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	constexpr double kLimitMs = 10.0 / 3.6;
	for (SceneArc& arc : scene.arcs)
		if (arc.fromNodeId == "B0.node.4")
			arc.speedLimitMs = kLimitMs;
	// JB needs about 720 s for the section, so JC leaves A only once JB stands at B, and approaches the section at line speed.
	scene.settings.durationSeconds = 3000.0;
	serviceOf(scene, "JC").stops = {splitjoin::stop("A", -1, 1100, 0), splitjoin::stop("B", 1700, -1, 30)};
	serviceOf(scene, "JD").stops = {splitjoin::stop("B", -1, 2300, 30), splitjoin::stop("C", 2700, -1, 0)};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	const Train& closing = trainOf("JC");
	double fastest = 0.0;
	for (std::size_t at = 0; at < closing.instant_spatial_position.size() && at < closing.instant_train_speed.size(); ++at)
		if (closing.instant_spatial_position[at] >= 6000.0 && closing.instant_spatial_position[at] < 8000.0)
			fastest = std::max(fastest, closing.instant_train_speed[at]);
	QVERIFY2(fastest > 0.0 && fastest <= kLimitMs + 1e-6, std::to_string(fastest).c_str());
}

void TestSplitJoin::joinsThreeTrains_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("margin");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level << QStringLiteral("fixed");
	// The dynamic margin to JB, which stands ahead of JC, reaches back past the place of JE.
	for (const int level : {3, 4})
		QTest::addRow("level %d, dynamic margin", level) << level << QStringLiteral("dynamic");
}

void TestSplitJoin::joinsThreeTrains() {
	QFETCH(int, level);
	QFETCH(QString, margin);
	SceneModel scene = splitJoinScene("join", level);
	scene.settings.safetyMarginKind = margin.toStdString();
	scene.settings.durationSeconds = 3000.0;
	scene.compositions.push_back({"SLT_Sprinter_x3", {"SLT_Sprinter", "SLT_Sprinter", "SLT_Sprinter"}});
	SceneService& joined = serviceOf(scene, "JD");
	joined.composition = "SLT_Sprinter_x3";
	joined.stops = {splitjoin::stop("B", -1, 2000, 30), splitjoin::stop("C", 2400, -1, 0)};
	scene.services.push_back(
		splitjoin::service("JE", "routeAB", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 700, 0), splitjoin::stop("B", 1300, -1, 30)}));
	scene.rollingStockConnections.push_back(splitjoin::connection("join-b-3", "JE", "JD", 3));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const RollingStockHandover& handover = simulation.run().handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	const Train& middle = trainOf("JC");
	const Train& last = trainOf("JE");
	QCOMPARE(middle.joinPartner, indexOf("JB"));
	QCOMPARE(last.joinPartner, indexOf("JC"));
	const auto before = static_cast<std::size_t>(handover.step - 1);
	const double stood = middle.instant_spatial_position[before] - middle.train_length - last.instant_spatial_position[before];
	QVERIFY2(stood >= kJoinGapM && stood < kJoinGapM + kAtStopM, std::to_string(stood).c_str());
	QVERIFY(trainOf("JD").StationArrivals[1] >= 0.0);
}

void TestSplitJoin::joinsThreeTrainsOverASwitch_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 1, 2})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::joinsThreeTrainsOverASwitch() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	addMergeBeforeB(scene, 9.0, 9.05);
	addRouteBA(scene);
	scene.compositions.push_back({"SLT_Sprinter_x3", {"SLT_Sprinter", "SLT_Sprinter", "SLT_Sprinter"}});
	scene.services.push_back(
		splitjoin::service("JE", "routeMergeB", "SLT_Sprinter", -1.0, {splitjoin::stop("D", -1, 420, 0), splitjoin::stop("B", 1300, -1, 30)}));
	for (const auto& [id, departure] : std::vector<std::pair<const char*, double>>{{"JB", 120.0}, {"JC", 340.0}}) {
		SceneService& arriving = serviceOf(scene, id);
		arriving.route = "routeCB";
		arriving.stops.front() = splitjoin::stop("C", -1, departure, 0);
	}
	SceneService& joined = serviceOf(scene, "JD");
	joined.route = "routeBA";
	joined.composition = "SLT_Sprinter_x3";
	joined.stops = {splitjoin::stop("B", -1, 2000, 30), splitjoin::stop("A", 2400, -1, 0)};
	scene.rollingStockConnections.push_back(splitjoin::connection("join-b-3", "JE", "JD", 3));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QCOMPARE(trainOf("JC").joinPartner, indexOf("JB"));
	QCOMPARE(trainOf("JE").joinPartner, indexOf("JC"));
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::followerReservationLeavesTheApproachOpen_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::followerReservationLeavesTheApproachOpen() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	scene.singleTrackRestrictions = {{"1-B0", "3-B0", "0-B0", "4-B0"}};
	scene.services.push_back(
		splitjoin::service("T", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 480, 0), splitjoin::stop("C", 1900, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::closeFollowerLeavesTheApproachOpen_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("closingDeparture");
	QTest::addColumn<double>("firstLimitKmh");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, JB stands", level) << level << 240.0 << 0.0;
		QTest::addRow("level %d, JB runs", level) << level << 180.0 << 40.0;
	}
}

void TestSplitJoin::closeFollowerLeavesTheApproachOpen() {
	QFETCH(int, level);
	QFETCH(double, closingDeparture);
	QFETCH(double, firstLimitKmh);
	SceneModel scene = splitJoinScene("join", level);
	const auto limit = [&scene](const char* id, double kmh) {
		SceneService& service = serviceOf(scene, id);
		service.hasMaximumSpeed = kmh > 0.0;
		service.maximumSpeedKmh = kmh;
	};
	limit("JB", firstLimitKmh);
	limit("JC", 80.0);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("A", -1, closingDeparture, 0);
	scene.services.push_back(splitjoin::service("T", "route0", "SLT_Sprinter", -1.0,
		{splitjoin::stop("A", -1, closingDeparture + 60.0, 0), splitjoin::stop("C", 1900, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const RollingStockHandover& handover = simulation.run().handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	const Train& first = trainOf("JB");
	const auto before = static_cast<std::size_t>(handover.step - 1);
	const double stood = first.instant_spatial_position[before] - first.train_length - trainOf("JC").instant_spatial_position[before];
	QVERIFY2(stood >= kJoinGapM && stood < kJoinGapM + kAtStopM, std::to_string(stood).c_str());
	QVERIFY(trainOf("JD").StationArrivals[1] >= 0.0);
	QVERIFY(trainOf("T").StationArrivals[1] > trainOf("JD").StationArrivals[1]);
}

void TestSplitJoin::followerAtTheSignalLetsTheHandoverEnter() {
	SceneModel scene = splitJoinScene("join", 0);
	scene.services.erase(std::remove_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "JC"; }),
		scene.services.end());
	scene.rollingStockConnections = {{"continue-b", "JB", "JD", "B"}};
	serviceOf(scene, "JD").composition = "SLT_Sprinter";
	serviceOf(scene, "JB").stops.back().dwellSeconds = 700;
	scene.services.push_back(
		splitjoin::service("T", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 480, 0), splitjoin::stop("C", 1900, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const Train& follower = trainOf("T");
	const RollingStockHandover& handover = simulation.run().handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	// T stood at the signal at 6 km when the handover was done.
	const auto before = static_cast<std::size_t>(handover.step - 1);
	QVERIFY2(follower.instant_train_speed[before] == 0.0 && 6000.0 - follower.instant_spatial_position[before] < kAtStopM,
		std::to_string(follower.instant_spatial_position[before]).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::followerAtTheSectionStartLetsTheHandoverEnter_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("join");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, JB continues", level) << level << false;
		QTest::addRow("level %d, JB and JC join", level) << level << true;
	}
}

void TestSplitJoin::followerAtTheSectionStartLetsTheHandoverEnter() {
	QFETCH(int, level);
	QFETCH(bool, join);
	SceneModel scene = splitJoinScene("join", level);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("A", -1, 240, 0);
	if (!join) {
		scene.services.erase(std::remove_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "JC"; }),
			scene.services.end());
		scene.rollingStockConnections = {{"continue-b", "JB", "JD", "B"}};
		serviceOf(scene, "JD").composition = "SLT_Sprinter";
	}
	// T waits with its head 50 m behind the last train, and its tail about 20 m past the start of the section that ends at B.
	serviceOf(scene, join ? "JC" : "JB").stops.back().dwellSeconds = 400;
	const double sectionKm = join ? 0.28 : 0.21;
	scene.blocks[2].lengthKm = 4.0 - sectionKm;
	scene.blocks[3].lengthKm = sectionKm;
	scene.services.push_back(
		splitjoin::service("T", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 360, 0), splitjoin::stop("C", 1900, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const RollingStockHandover& handover = simulation.run().handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::followerOverASwitchLetsTheJoinComplete_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("switchKm");
	QTest::addColumn<QString>("from");
	QTest::addColumn<double>("sectionEndKm");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, from the other track", level) << level << 8.5 << "C" << 8.0;
		QTest::addRow("level %d, waits on the switch", level) << level << 8.2 << "D" << 8.0;
		QTest::addRow("level %d, waits before the switch", level) << level << 8.06 << "D" << 8.0;
	}
	QTest::addRow("from the other track, section ends between two nodes") << 3 << 8.5 << "C" << 7.9;
	QTest::addRow("waits on the switch, section ends between two nodes") << 3 << 8.2 << "D" << 7.9;
}

void TestSplitJoin::followerOverASwitchLetsTheJoinComplete() {
	QFETCH(int, level);
	QFETCH(double, switchKm);
	QFETCH(QString, from);
	QFETCH(double, sectionEndKm);
	SceneModel scene = splitJoinScene("join", level);
	addMergeBeforeB(scene, switchKm, switchKm + 0.05);
	scene.blocks[3].lengthKm = sectionEndKm - 6.0;
	scene.blocks[4].lengthKm = 10.0 - sectionEndKm;
	SceneRoute through = scene.routes.back();
	through.id = "routeDA";
	through.blocks.insert(through.blocks.end(), {"3-B0", "2-B0", "1-B0", "0-B0"});
	scene.routes.push_back(through);
	addRouteBA(scene);
	for (const auto& [id, departure] : std::vector<std::pair<const char*, double>>{{"JB", 120.0}, {"JC", 420.0}}) {
		SceneService& arriving = serviceOf(scene, id);
		arriving.route = from == "C" ? "routeCB" : "routeMergeB";
		arriving.stops.front() = splitjoin::stop(from.toStdString(), -1, departure, 0);
	}
	serviceOf(scene, "JD").route = "routeBA";
	serviceOf(scene, "JD").stops.back() = splitjoin::stop("A", 1900, -1, 0);
	scene.services.push_back(
		splitjoin::service("T", through.id, "SLT_Sprinter", -1.0, {splitjoin::stop("D", -1, 450, 0), splitjoin::stop("A", 2300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::followerThatTurnsOffLetsTheJoinComplete_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::followerThatTurnsOffLetsTheJoinComplete() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	addMergeBeforeB(scene, 8.35, 8.40);
	movePlatformB(scene, 8.50);
	// 4-B0 starts 2 km before the platform, so that T comes on its section while JC can still stop.
	scene.blocks[3].lengthKm = 0.5;
	scene.blocks[4].lengthKm = 3.5;
	SceneRoute turnsOff = scene.routes.back();
	turnsOff.id = "routeAD";
	std::reverse(turnsOff.blocks.begin(), turnsOff.blocks.end());
	turnsOff.blocks.insert(turnsOff.blocks.begin(), {"0-B0", "1-B0", "2-B0", "3-B0"});
	scene.routes.push_back(turnsOff);
	for (const char* const id : {"JB", "JC", "JD"})
		serviceOf(scene, id).route = "route0";
	scene.services.push_back(
		splitjoin::service("T", turnsOff.id, "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 435, 0), splitjoin::stop("D", 2300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::followerOverTwoSwitchesLetsTheHandoverEnter_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("join");
	QTest::addColumn<double>("platformKm");
	QTest::addColumn<QString>("route");
	QTest::addColumn<double>("departure");
	QTest::addColumn<int>("followers");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, SA continues, T turns off as well", level) << level << false << 7.00 << "routeWE" << 330.0 << 1;
		QTest::addRow("level %d, SA continues, T runs straight on", level) << level << false << 7.00 << "routeWC" << 330.0 << 1;
		// The rear of SA lies before the first switch, where T waits, and T2 behind T.
		QTest::addRow("level %d, SA stands on the switch, T waits before it", level) << level << false << 6.50 << "routeWE" << 400.0 << 1;
		QTest::addRow("level %d, SA stands on the switch, two trains wait before it", level) << level << false << 6.50 << "routeWE" << 400.0 << 2;
		QTest::addRow("level %d, JB and JC join, T turns off", level) << level << true << 6.80 << "routeWE" << 290.0 << 1;
		QTest::addRow("level %d, JC waits before the switch, T on the other track", level) << level << true << 6.55 << "routeWC" << 440.0 << 1;
	}
	for (const int level : {0, 1, 2})
		QTest::addRow("level %d, T comes later", level) << level << false << 7.00 << "routeWC" << 1700.0 << 1;
}

void TestSplitJoin::followerOverTwoSwitchesLetsTheHandoverEnter() {
	QFETCH(int, level);
	QFETCH(bool, join);
	QFETCH(double, platformKm);
	QFETCH(QString, route);
	QFETCH(double, departure);
	QFETCH(int, followers);
	SceneModel scene = twoSwitchScene(join ? "join" : "split", level, platformKm == 6.80 ? 6.60 : 7.50, platformKm, route.toStdString(), departure);
	if (followers == 2) {
		scene.services.push_back(splitjoin::service("T2", route.toStdString(), "SLT_Sprinter", -1.0,
			{splitjoin::stop("W", -1, departure + 60.0, 0), splitjoin::stop("E", 2400, -1, 0)}));
	}
	if (join) {
		serviceOf(scene, "JB").route = serviceOf(scene, "JC").route = "route0";
		serviceOf(scene, "JC").stops.front() = splitjoin::stop("A", -1, departure - 30.0, 0);
	} else {
		continueAsOneTrain(scene);
		serviceOf(scene, "SA").stops.back().dwellSeconds = 600;
		serviceOf(scene, "SB").route = "routeAE";
		serviceOf(scene, "SB").stops = {splitjoin::stop("B", -1, 1500, 30), splitjoin::stop("E", 1900, -1, 0)};
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainOnAnotherSwitchSectionIsSeen_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("platformKm");
	QTest::addColumn<QString>("standing");
	QTest::addColumn<QString>("following");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, P beyond the switch of T", level) << level << 7.00 << "routeAE" << "routeWC";
		QTest::addRow("level %d, P on the switch of T", level) << level << 6.50 << "routeAE" << "routeWC";
		QTest::addRow("level %d, P on its own switch", level) << level << 6.50 << "routeWC" << "routeAE";
		QTest::addRow("level %d, P on the second switch from another track", level) << level << 6.95 << "routeWC" << "routeVC";
	}
}

void TestSplitJoin::trainOnAnotherSwitchSectionIsSeen() {
	QFETCH(int, level);
	QFETCH(double, platformKm);
	QFETCH(QString, standing);
	QFETCH(QString, following);
	SceneModel scene = twoSwitchScene("split", level, 7.50, platformKm, following.toStdString(), 300);
	scene.rollingStockConnections.clear();
	scene.services = {scene.services.back(),
		splitjoin::service("P", standing.toStdString(), "SLT_Sprinter", -1.0,
			{splitjoin::stop(standing == "routeAE" ? "A" : "W", -1, 100, 0), splitjoin::stop("B", 340, 1000, 30),
				splitjoin::stop(standing == "routeAE" ? "E" : "C", 1900, -1, 0)})};
	if (following == "routeVC") {
		addNodeOnMainTrack(scene, "B0.node.second", 6.90);
		addTrack(scene, "B3", 2.0, {0.0, 6.85, 8.0}, {4.0, 4.0});
		scene.connections.push_back({"connection.second", "B3.node.2", "B0.node.second", true, 36.111111111111});
		addStation(scene, "V", "B3.node.1", 0.0);
		SceneRoute second;
		second.id = "routeVC";
		second.blocks = {"0-B3", overSwitch("1-B3", 6.85, "3-B0", 6.90), "4-B0", "5-B0", "6-B0", "7-B0"};
		scene.routes.push_back(second);
		serviceOf(scene, "T").stops = {splitjoin::stop("V", -1, 300, 0), splitjoin::stop("C", 2300, -1, 0)};
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY(departureStep(trainOf("P"), 1) >= 1000);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainsBeforeASwitchPassOneAfterTheOther_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainsBeforeASwitchPassOneAfterTheOther() {
	QFETCH(int, level);
	SceneModel scene = twoSwitchScene("split", level, 7.50, 6.53, "routeWC", 0);
	scene.rollingStockConnections.clear();
	scene.services = {splitjoin::service("P", "routeWC", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("W", -1, 100, 0), splitjoin::stop("B", 340, 1000, 30), splitjoin::stop("C", 1900, -1, 0)}),
		splitjoin::service("T1", "routeAE", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 300, 0), splitjoin::stop("E", 2000, -1, 0)}),
		splitjoin::service("T2", "routeWC", "SLT_Sprinter", -1.0, {splitjoin::stop("W", -1, 300, 0), splitjoin::stop("C", 2000, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::joinsBesideEachOtherComplete_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 1, 2, 3, 4, 5})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::joinsBesideEachOtherComplete() {
	QFETCH(int, level);
	SceneModel scene = twoSwitchScene("join", level, 6.20, 7.50, "routeWC", 0);
	scene.settings.durationSeconds = 2700.0;
	scene.services.pop_back();
	addStation(scene, "P", "B2.node.3", 10.0);
	for (const auto& [id, departure] : std::vector<std::pair<const char*, double>>{{"JB", 200.0}, {"JC", 500.0}}) {
		serviceOf(scene, id).route = "routeWC";
		serviceOf(scene, id).stops.front() = splitjoin::stop("W", -1, departure, 0);
	}
	scene.services.push_back(
		splitjoin::service("KB", "routeAE", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 20, 0), splitjoin::stop("P", 400, -1, 30)}));
	scene.services.push_back(
		splitjoin::service("KC", "routeAE", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 700, 0), splitjoin::stop("P", 1100, -1, 30)}));
	scene.services.push_back(
		splitjoin::service("KD", "routeAE", "SLT_Sprinter_x2", -1.0, {splitjoin::stop("P", -1, 1600, 30), splitjoin::stop("E", 1900, -1, 0)}));
	for (const auto& [id, part] : std::vector<std::pair<const char*, int>>{{"KB", 1}, {"KC", 2}}) {
		scene.rollingStockConnections.push_back(splitjoin::connection(std::string("join-") + id, id, "KD", part));
		scene.rollingStockConnections.back().stationId = "P";
	}
	// The two switch sections lie over one block, but the tracks of the joins do not meet: only the places of the trains count.
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	for (const RollingStockHandover& handover : simulation.run().handovers)
		QVERIFY(handover.state == RollingStockHandover::State::Done);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainOnAnotherSwitchSectionKeepsTheApproachClosed_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 3, 5})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainOnAnotherSwitchSectionKeepsTheApproachClosed() {
	QFETCH(int, level);
	SceneModel scene = twoSwitchScene("join", level, 7.00, 7.50, "routeAE", 480);
	scene.settings.durationSeconds = 3600.0;
	for (const auto& [id, departure] : std::vector<std::pair<const char*, double>>{{"JB", 120.0}, {"JC", 700.0}}) {
		serviceOf(scene, id).route = "routeWC";
		serviceOf(scene, id).stops.front() = splitjoin::stop("W", -1, departure, 0);
	}
	SceneIncident breakdown{"held", IncidentType::TrainBreakdown, "T", 680, 2000};
	breakdown.hasEndSeconds = true;
	scene.scenarios.front().incidents.push_back(breakdown);
	// T enters the block of B while JB stands there, which the signals of a fixed-block level do not prevent on another switch section:
	// only the places of the trains count.
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	QVERIFY(simulation.run().handovers.front().step > 2000);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainAcrossTheApproachKeepsItClosed_data() {
	QTest::addColumn<int>("before");
	QTest::addColumn<int>("level");
	for (const int level : {0, 1, 2, 3, 5})
		QTest::addRow("level %d", level) << level << level;
	// JC sees T at the switches only where both run at level 3 or 4, not from an area of such a level before the crossing.
	for (const int before : {3, 4})
		QTest::addRow("level %d to 0", before) << before << 0;
}

void TestSplitJoin::trainAcrossTheApproachKeepsItClosed() {
	QFETCH(int, before);
	QFETCH(int, level);
	SceneModel scene = changeLevelAt(crossingScene(before, 8.50, 7.00), 6.0, level);
	scene.services.push_back(splitjoin::service("T", "routeXE", "SLT_Sprinter", -1.0,
		{splitjoin::stop("X", -1, 480, 0), splitjoin::stop("S", 680, 3000, 30), splitjoin::stop("E", 3800, -1, 0)}));
	// Once the tail of T has passed the node, JC closes up, while T still runs on the switch section: only the places of the trains count.
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	QVERIFY(simulation.run().handovers.front().step > departureStep(trainOf("T"), 1));
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainBeforeTheCrossingLetsTheJoinComplete_data() {
	QTest::addColumn<int>("before");
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("platformKm");
	QTest::addColumn<double>("crossKm");
	QTest::addColumn<bool>("back");
	QTest::addColumn<int>("entry");
	QTest::addColumn<int>("departure");
	for (const int level : {0, 1, 2})
		QTest::addRow("level %d, T stops at the signal", level) << level << level << 8.50 << 7.95 << false << 755 << 0;
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T leaves R", level) << level << level << 7.50 << 7.35 << false << 480 << 1200;
		QTest::addRow("level %d, T leaves S as JC starts", level) << level << level << 7.50 << 7.33 << true << 300 << 1200;
		QTest::addRow("level %d, T leaves S before JC comes", level) << level << level << 7.50 << 7.40 << true << 300 << 900;
		// Once JB has passed, T waits for the rear of JB, JB for JC and JC for T.
		QTest::addRow("level %d, T stands at S before JB comes", level) << level << level << 7.50 << 7.40 << true << 50 << 1000;
		// The place of JB lies less than the margin beyond the crossing, and JC comes before T has left S.
		QTest::addRow("level %d, T comes to S after JB", level) << level << level << 7.80 << 7.725 << true << 44 << 347;
		// T does not occupy the main track, so the signal at 6 km lets JB in.
		QTest::addRow("level 0 to %d, T stands at S before JB comes", level) << 0 << level << 7.50 << 7.40 << true << 50 << 1000;
	}
}

void TestSplitJoin::trainBeforeTheCrossingLetsTheJoinComplete() {
	QFETCH(int, before);
	QFETCH(int, level);
	QFETCH(double, platformKm);
	QFETCH(double, crossKm);
	QFETCH(bool, back);
	QFETCH(int, entry);
	QFETCH(int, departure);
	SceneModel scene = changeLevelAt(crossingScene(before, platformKm, crossKm), 6.0, level);
	std::vector<SceneStop> calls{splitjoin::stop(back ? "E" : "X", -1, entry, 0), splitjoin::stop(back ? "X" : "E", 2300, -1, 0)};
	if (departure > 0)
		calls.insert(calls.begin() + 1, splitjoin::stop(back ? "S" : "R", entry + 300, departure, 30));
	scene.services.push_back(splitjoin::service("T", back ? "routeEX" : "routeXE", "SLT_Sprinter", -1.0, calls));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	QVERIFY(simulation.run().lockups.empty());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	// JB stands on the main track beside the way of T to its station, further from the node than the margin: it does not hold T.
	if (departure == 1200)
		QCOMPARE_LT(trainOf("T").StationArrivals[1], 900.0);
}

void TestSplitJoin::trainPassesOneThatStandsBeforeItsSwitch_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainPassesOneThatStandsBeforeItsSwitch() {
	QFETCH(int, level);
	SceneModel scene = stationsBeforeSwitchScene(level, 6.38);
	scene.services = {splitjoin::service("T", "routeWE", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("W", -1, 120, 0), splitjoin::stop("S", 320, 1000, 30), splitjoin::stop("E", 2300, -1, 0)}),
		splitjoin::service("U", "routeAE", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 300, 0), splitjoin::stop("E", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QVERIFY(trainOf("U").End_Time < departureStep(trainOf("T"), 1));
	// U does not even brake for T.
	const int passed = trainOf("U").End_Time;
	scene.services.erase(scene.services.begin());
	QVERIFY(runChecked(scene).errors.empty());
	QCOMPARE(passed, trainOf("U").End_Time);
}

void TestSplitJoin::trainsThatStartBeforeTheirSwitchesPassOneAfterTheOther_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("route");
	QTest::addColumn<int>("departure");
	for (const int level : {3, 4})
		for (const char* const route : {"routeAE", "route0"})
			for (const int departure : {997, 999, 1000, 1001, 1003})
				QTest::addRow("level %d, U on %s leaves at %d s", level, route, departure) << level << route << departure;
}

void TestSplitJoin::trainsThatStartBeforeTheirSwitchesPassOneAfterTheOther() {
	QFETCH(int, level);
	QFETCH(QString, route);
	QFETCH(int, departure);
	SceneModel scene = stationsBeforeSwitchScene(level, 6.38);
	scene.services = {splitjoin::service("T", "routeWE", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("W", -1, 120, 0), splitjoin::stop("S", 320, 1000, 30), splitjoin::stop("E", 2300, -1, 0)}),
		splitjoin::service("U", route.toStdString(), "SLT_Sprinter", -1.0,
			{splitjoin::stop("A", -1, 120, 0), splitjoin::stop("R", 320, departure, 30),
				splitjoin::stop(route == "route0" ? "C" : "E", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainAtAStationLeavesTheSwitchToOneThatRuns_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("branchFirst");
	for (const int level : {3, 4})
		for (const bool branchFirst : {false, true})
			QTest::addRow("level %d, %s reports first", level, branchFirst ? "T" : "U") << level << branchFirst;
}

void TestSplitJoin::trainAtAStationLeavesTheSwitchToOneThatRuns() {
	QFETCH(int, level);
	QFETCH(bool, branchFirst);
	SceneModel scene = stationsBeforeSwitchScene(level, 6.38);
	scene.services = {splitjoin::service("U", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 300, 0), splitjoin::stop("C", 2300, -1, 0)}),
		splitjoin::service("T", "routeWE", "SLT_Sprinter", -1.0,
			{splitjoin::stop("W", -1, 120, 0), splitjoin::stop("S", 320, 1000, 30), splitjoin::stop("E", 2300, -1, 0)})};
	if (branchFirst)
		std::swap(scene.services.front(), scene.services.back());
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QVERIFY(trainOf("U").End_Time < departureStep(trainOf("T"), 1));
}

void TestSplitJoin::trainDoesNotWaitForOneBesideItsWay_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("margin");
	QTest::addColumn<bool>("thirdTrack");
	for (const int level : {3, 4}) {
		for (const char* const margin : {"fixed", "dynamic"})
			QTest::addRow("level %d, %s margin", level, margin) << level << margin << false;
		QTest::addRow("level %d, U from a third track", level) << level << "fixed" << true;
	}
}

void TestSplitJoin::trainDoesNotWaitForOneBesideItsWay() {
	QFETCH(int, level);
	QFETCH(QString, margin);
	QFETCH(bool, thirdTrack);
	SceneModel scene = stationsBeforeSwitchScene(level, thirdTrack ? 6.36 : 6.445);
	scene.settings.safetyMarginKind = margin.toStdString();
	const int entry = thirdTrack ? 700 : 120; // T comes after U has reached R, or before
	scene.services = {splitjoin::service("T", "routeWE", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("W", -1, entry, 0), splitjoin::stop("S", entry + 200, 1000, 30), splitjoin::stop("E", 2300, -1, 0)}),
		splitjoin::service("U", "route0", "SLT_Sprinter", -1.0,
			{splitjoin::stop("A", -1, 300, 0), splitjoin::stop("R", 500, 1500, 30), splitjoin::stop("C", 2300, -1, 0)})};
	if (thirdTrack) {
		addNodeOnMainTrack(scene, "B0.node.third", 6.25);
		addTrack(scene, "B3", 2.0, {0.0, 6.20, 8.0}, {4.0, 4.0});
		scene.connections.push_back({"connection.third", "B3.node.2", "B0.node.third", true, 36.111111111111});
		addStation(scene, "V", "B3.node.1", 0.0);
		SceneRoute from;
		from.id = "routeVC";
		from.blocks = {"0-B3", overSwitch("1-B3", 6.20, "3-B0", 6.25), "4-B0", "5-B0", "6-B0", "7-B0"};
		scene.routes.push_back(from);
		serviceOf(scene, "U").route = from.id;
		serviceOf(scene, "U").stops.front() = splitjoin::stop("V", -1, 300, 0);
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("T").End_Time, 1500.0);
}

void TestSplitJoin::trainThatPassesTheMergeIsAhead_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("route");
	QTest::addColumn<int>("entry");
	QTest::addColumn<double>("margin");
	QTest::addRow("level 3, front end of U") << 3 << "route0" << 119 << 50.0;
	QTest::addRow("level 4, rear end of U") << 4 << "routeAE" << 117 << 200.0;
}

void TestSplitJoin::trainThatPassesTheMergeIsAhead() {
	QFETCH(int, level);
	QFETCH(QString, route);
	QFETCH(int, entry);
	QFETCH(double, margin);
	SceneModel scene = stationsBeforeSwitchScene(level, 6.38);
	scene.settings.endOfAuthorityMarginM = margin;
	scene.services = {splitjoin::service("U", route.toStdString(), "SLT_Sprinter", -1.0,
						  {splitjoin::stop("A", -1, entry, 0), splitjoin::stop(route == "route0" ? "C" : "E", 2300, -1, 0)}),
		splitjoin::service("T", "routeWE", "SLT_Sprinter", -1.0, {splitjoin::stop("W", -1, 120, 0), splitjoin::stop("E", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
}

void TestSplitJoin::trainBeforeItsSwitchWaitsForOneThatComesTheOtherWay_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<int>("departure");
	QTest::addColumn<double>("margin");
	QTest::addColumn<double>("stationKm");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, U leaves R with T", level) << level << 700 << 50.0 << 6.46;
		QTest::addRow("level %d, U leaves R at the switch with T", level) << level << 700 << 50.0 << 6.45;
		QTest::addRow("level %d, U leaves R before T", level) << level << 690 << 50.0 << 6.46;
		QTest::addRow("level %d, U does not call", level) << level << 0 << 50.0 << 6.46;
		QTest::addRow("level %d, U stands on the main track", level) << level << 0 << 90.0 << 6.46;
	}
}

void TestSplitJoin::trainBeforeItsSwitchWaitsForOneThatComesTheOtherWay() {
	QFETCH(int, level);
	QFETCH(int, departure);
	QFETCH(double, margin);
	QFETCH(double, stationKm);
	SceneModel scene = stationsBeforeSwitchScene(level, stationKm);
	scene.settings.endOfAuthorityMarginM = margin;
	addReversedRoute(scene, "routeCA", "route0");
	scene.services = {splitjoin::service("T", "routeWC", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("W", -1, 60, 0), splitjoin::stop("S", 260, 700, 30), splitjoin::stop("C", 2300, -1, 0)}),
		splitjoin::service("U", "routeCA", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, 250, 0), splitjoin::stop("A", 2300, -1, 0)})};
	if (departure > 0)
		scene.services.back().stops.insert(scene.services.back().stops.begin() + 1, splitjoin::stop("R", 550, departure, 30));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("U").End_Time, trainOf("T").End_Time);
	// U goes on only when T stands.
	const std::vector<double>& speed = trainOf("U").instant_train_speed;
	std::size_t step = 701;
	while (step + 1 < speed.size() && speed[step] <= speed[step - 1])
		++step;
	QCOMPARE(trainOf("T").instant_train_speed[step - 1], 0.0);
}

void TestSplitJoin::trainBeforeItsSwitchLetsTwoThatComeTheOtherWayPass_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainBeforeItsSwitchLetsTwoThatComeTheOtherWayPass() {
	QFETCH(int, level);
	SceneModel scene = stationsBeforeSwitchScene(level, 6.46);
	addReversedRoute(scene, "routeCA", "route0");
	const auto opposing = [](const char* id, int departure) {
		return splitjoin::service(id, "routeCA", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, departure, 0), splitjoin::stop("A", 2300, -1, 0)});
	};
	scene.services = {opposing("V", 400), opposing("U", 350),
		splitjoin::service("T", "routeWC", "SLT_Sprinter", -1.0,
			{splitjoin::stop("W", -1, 60, 0), splitjoin::stop("S", 260, 600, 30), splitjoin::stop("C", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("V").End_Time, trainOf("T").End_Time);
}

void TestSplitJoin::nextTrainThatComesTheOtherWayKeepsItsDistance_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<int>("departure");
	QTest::addRow("level 3") << 3 << 320;
	QTest::addRow("level 4") << 4 << 326;
}

void TestSplitJoin::nextTrainThatComesTheOtherWayKeepsItsDistance() {
	QFETCH(int, level);
	QFETCH(int, departure);
	SceneModel scene = twoSwitchScene("split", level, 6.72, 7.00, "routeWE", 60);
	// The block section border lies 80 m beyond the second switch.
	scene.blocks[3].lengthKm = 0.8;
	scene.blocks[4].lengthKm = 3.2;
	scene.signals.clear();
	scene.rollingStockConnections.clear();
	scene.services.erase(scene.services.begin(), scene.services.end() - 1);
	addReversedRoute(scene, "routeCA", "route0");
	addNode(scene, "B1", "B1.node.stop", 6.32);
	addStation(scene, "S", "B1.node.stop", 6.32);
	std::vector<SceneStop>& stops = scene.services.front().stops;
	stops.insert(stops.begin() + 1, splitjoin::stop("S", 260, 574, 30));
	for (const auto& [id, leaves] : {std::pair("U", 300), std::pair("V", departure)})
		scene.services.push_back(
			splitjoin::service(id, "routeCA", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, leaves, 0), splitjoin::stop("A", 1400, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainWaitsForOneThatStandsJustPastTheMerge_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainWaitsForOneThatStandsJustPastTheMerge() {
	QFETCH(int, level);
	SceneModel scene = twoSwitchScene("split", level, 6.50, 7.00, "routeWE", 450);
	scene.rollingStockConnections.clear();
	scene.services.erase(scene.services.begin(), scene.services.end() - 1);
	addNodeOnMainTrack(scene, "B0.node.stop", 6.46);
	addNodeOnMainTrack(scene, "B0.node.end", 6.52);
	moveBlock3(scene, 6.00, 6.52);
	addStation(scene, "R", "B0.node.stop", 6.46);
	addReversedRoute(scene, "routeCA", "route0");
	scene.services.push_back(splitjoin::service("U", "routeCA", "SLT_Sprinter", -1.0,
		{splitjoin::stop("C", -1, 1, 0), splitjoin::stop("R", 400, 900, 30), splitjoin::stop("A", 2300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainWaitsForOneOnTheTrackThatItComesBackTo_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainWaitsForOneOnTheTrackThatItComesBackTo() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("split", level);
	scene.rollingStockConnections.clear();
	for (const auto& [id, km] : std::vector<std::pair<const char*, double>>{{"B0.node.off", 6.10}, {"B0.node.stop", 6.12}, {"B0.node.back", 6.35}, {"B0.node.last", 6.70}})
		addNodeOnMainTrack(scene, id, km);
	addTrack(scene, "B1", 1.0, {6.0, 6.15, 6.30, 6.75, 8.0, 16.0}, {2.0, 8.0});
	scene.connections.push_back({"connection.off", "B0.node.off", "B1.node.2", true, 36.111111111111});
	scene.connections.push_back({"connection.back", "B1.node.3", "B0.node.back", true, 36.111111111111});
	scene.connections.push_back({"connection.last", "B0.node.last", "B1.node.4", true, 36.111111111111});
	addStation(scene, "S", "B0.node.stop", 6.12);
	addStation(scene, "D", "B1.node.6", 16.0);
	const std::string last = overSwitch("3-B0", 6.70, "0-B1", 6.75);
	SceneRoute straight, around;
	straight.id = "routeAD";
	straight.blocks = {"0-B0", "1-B0", "2-B0", last, "1-B1"};
	around.id = "routeAround";
	around.blocks = {"0-B0", "1-B0", "2-B0", overSwitch("3-B0", 6.10, "0-B1", 6.15), overSwitch("0-B1", 6.30, "3-B0", 6.35), last, "1-B1"};
	scene.routes.push_back(straight);
	scene.routes.push_back(around);
	scene.services = {splitjoin::service("U", straight.id, "SLT_Sprinter", -1.0,
						  {splitjoin::stop("A", -1, 60, 0), splitjoin::stop("S", 300, 900, 30), splitjoin::stop("D", 2300, -1, 0)}),
		splitjoin::service("T", around.id, "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 300, 0), splitjoin::stop("D", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::rearPartLeavesTheSwitchToTheFrontPart_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("border");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d", level) << level << false;
		QTest::addRow("level %d, border behind SB", level) << level << true;
	}
}

void TestSplitJoin::rearPartLeavesTheSwitchToTheFrontPart() {
	QFETCH(int, level);
	QFETCH(bool, border);
	SceneModel scene = splitJoinScene("split", level);
	scene.settings.endOfAuthorityMarginM = 100.0;
	addTrainBeside(scene, 8.005, 100);
	if (border) { // 3-B0 ends at 7.91 km, 11 m behind the rear end of SB, and 3a-B0 is the rest of it
		scene.signals.clear();
		SceneBlock rest = scene.blocks[3];
		rest.id = "3a-B0";
		rest.lengthKm = 0.09;
		scene.blocks[3].lengthKm -= rest.lengthKm;
		scene.blocks.insert(scene.blocks.begin() + 4, rest);
		for (SceneRoute& route : scene.routes)
			if (const auto at = std::find(route.blocks.begin(), route.blocks.end(), "3-B0"); at != route.blocks.end())
				route.blocks.insert(route.id == "route1" ? at : at + 1, rest.id); // route1 runs from C to A
	}
	movePlatformB(scene, 7.99);
	serviceOf(scene, "SA").route = "route0";
	serviceOf(scene, "SB").route = "routeBD";
	serviceOf(scene, "SB").stops.back() = splitjoin::stop("D", 1300, -1, 0);
	std::swap(serviceOf(scene, "SB"), serviceOf(scene, "SC")); // SC reports first
	SceneIncident breakdown{"held", IncidentType::TrainBreakdown, "T", 331, 900};
	breakdown.hasEndSeconds = true;
	scene.scenarios.front().incidents.push_back(breakdown);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	QCOMPARE(trainOf("SB").instant_train_speed[900], 0.0);
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::closedZoneHoldsATrainThatStandsBeforeIt_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::closedZoneHoldsATrainThatStandsBeforeIt() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("split", level);
	scene.rollingStockConnections.clear();
	addNodeOnMainTrack(scene, "B0.node.in", 6.45);
	addTrack(scene, "B1", 1.0, {0.0, 6.358, 6.36, 6.40, 8.0}, {4.0, 2.36, 1.64});
	scene.connections.push_back({"connection.in", "B1.node.4", "B0.node.in", true, 36.111111111111});
	addStation(scene, "S", "B1.node.2", 6.358);
	SceneRoute in;
	in.id = "routeWC";
	in.blocks = {"0-B1", "1-B1", overSwitch("2-B1", 6.40, "3-B0", 6.45), "4-B0", "5-B0", "6-B0", "7-B0"};
	scene.routes.push_back(in);
	addReversedRoute(scene, "routeCA", "route0");
	scene.singleTrackRestrictions = {{"4-B0", "5-B0", "3-B0", "6-B0"}};
	scene.services = {splitjoin::service("U", "routeCA", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, 140, 0), splitjoin::stop("A", 1040, -1, 0)}),
		splitjoin::service("T", in.id, "SLT_Sprinter", -1.0, {splitjoin::stop("S", -1, 400, 0), splitjoin::stop("C", 1300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	// When T comes into the zone, at 6.36 km, U has left block 3, the last of it, which ends 10 km from the start of its route.
	const std::vector<double>& place = trainOf("T").instant_spatial_position;
	std::size_t step = 401;
	while (step + 1 < place.size() && place[step] <= 6360.0)
		++step;
	QCOMPARE_GE(trainOf("U").instant_spatial_position[step - 1] - trainOf("U").train_length, 10000.0);
}

void TestSplitJoin::longTrainKeepsTheSwitchUnderIt_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("merges");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T comes over the switch", level) << level << true;
		QTest::addRow("level %d, T comes on the main track", level) << level << false;
	}
}

void TestSplitJoin::longTrainKeepsTheSwitchUnderIt() {
	QFETCH(int, level);
	QFETCH(bool, merges);
	SceneModel scene = splitJoinScene("split", level);
	scene.rollingStockConnections.clear();
	for (const auto& [id, km] : std::vector<std::pair<const char*, double>>{
			 {"B0.node.start", 6.30}, {"B0.node.stop", 6.44}, {"B0.node.in", 6.45}, {"B0.node.end", 6.60}, {"B0.node.beyond", 6.75}})
		addNodeOnMainTrack(scene, id, km);
	moveBlock3(scene, 6.30, 6.60);
	addTrack(scene, "B1", 1.0, {0.0, 6.30, 6.40, 6.60}, {6.30, 0.30});
	scene.connections.push_back({"connection.in", "B1.node.3", "B0.node.in", true, 36.111111111111});
	addStation(scene, "W", "B1.node.1", 0.0);
	addStation(scene, "R", "B0.node.stop", 6.44);
	addStation(scene, "P", "B0.node.beyond", 6.75);
	shortenRoutes(scene, 600.0, {});
	limitSpeed(scene, "B0", 6.30, 10.0, 20.0);
	limitSpeed(scene, "B1", 0.0, 6.60, 20.0);
	SceneRoute merge;
	merge.id = "routeWC";
	merge.blocks = {"0-B1", overSwitch("1-B1", 6.40, "3-B0", 6.45), "4-B0", "5-B0", "6-B0", "7-B0"};
	scene.routes.push_back(merge);
	scene.services = {splitjoin::service("U", "route0", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("A", -1, 1, 0), splitjoin::stop("R", 300, 616, 30), splitjoin::stop("C", 2300, -1, 0)}),
		splitjoin::service("T", merge.id, "Long_x1", -1.0, {splitjoin::stop("W", -1, 280, 0), splitjoin::stop("C", 2300, -1, 0)})};
	if (!merges)
		scene.services = {splitjoin::service("T", "route0", "Long_x1", -1.0,
							  {splitjoin::stop("A", -1, 1, 0), splitjoin::stop("P", 400, 900, 30), splitjoin::stop("C", 2300, -1, 0)}),
			splitjoin::service("U", merge.id, "SLT_Sprinter", -1.0, {splitjoin::stop("W", -1, 300, 0), splitjoin::stop("C", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainsKeepApartWhereOneRouteHasAKilometreJump_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("later");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, SPR_4 first", level) << level << 500.0;
		QTest::addRow("level %d, SPR_1 first", level) << level << 566.0;
	}
}

void TestSplitJoin::trainsKeepApartWhereOneRouteHasAKilometreJump() {
	QFETCH(int, level);
	QFETCH(double, later);
	SceneModel scene = netherlandsScene(level, {"SPR_1", "SPR_4"});
	serviceOf(scene, "SPR_4").entryTimeSeconds += later;
	const CheckedRun checked = runChecked(scene, scene.scenarios.front().id);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainLocksTheSwitchesUnderItAfterAKilometreJump_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("startKm");
	QTest::addColumn<QString>("route");
	for (const int level : {3, 4}) {
		// The switches lie at lower kilometres than the start of the route of T.
		QTest::addRow("level %d, U on the main track", level) << level << 20.0 << "route0";
		// The place of the second switch is off by a rounding on the route of T.
		QTest::addRow("level %d, U from B2", level) << level << 1.077 << "routeEA";
	}
}

void TestSplitJoin::trainLocksTheSwitchesUnderItAfterAKilometreJump() {
	QFETCH(int, level);
	QFETCH(double, startKm);
	QFETCH(QString, route);
	SceneModel scene = twoSwitchScene("split", level, 7.021, 7.081, "routeWC", 60);
	scene.rollingStockConnections.clear();
	scene.signals.clear();
	scene.signallingAreas.front().endKm = 30.0;
	scene.importReport.push_back({"legacy_root", ""}); // Only the routes of an import may jump.
	for (const auto& [id, lengthKm] : std::vector<std::pair<const char*, double>>{{"3-B0", 1.021}, {"4-B0", 2.979}})
		std::find_if(scene.blocks.begin(), scene.blocks.end(), [name = id](const SceneBlock& block) { return block.id == name; })->lengthKm = lengthKm;
	addTrack(scene, "J", 1.0, {startKm, startKm + 6.0}, {2.0, 2.0, 2.0});
	addStation(scene, "Y", "J.node.1", startKm);
	SceneRoute jump, back;
	jump.id = "routeYC";
	jump.blocks = {"0-J", "1-J", "2-J", overSwitch("1-B1", 6.40, "3-B0", 6.45), "4-B0", "5-B0", "6-B0", "7-B0"};
	back.id = "routeEA";
	back.blocks = {"1-B2", overSwitch("3-B0", 7.021, "0-B2", 7.071), "2-B0", "1-B0", "0-B0"};
	scene.routes.insert(scene.routes.end(), {jump, back});
	shortenRoutes(scene, 700.0, {});
	const bool fromEast = route == "routeEA";
	scene.services = {splitjoin::service("T", jump.id, "Long_x1", -1.0,
						  {splitjoin::stop("Y", -1, 60, 0), splitjoin::stop("B", 500, 1000, 30), splitjoin::stop("C", 2300, -1, 0)}),
		splitjoin::service("U", route.toStdString(), "SLT_Sprinter", -1.0,
			{splitjoin::stop(fromEast ? "E" : "A", -1, 300, 0), splitjoin::stop(fromEast ? "A" : "C", 2300, -1, 0)}),
		splitjoin::service("V", jump.id, "SLT_Sprinter", -1.0, {splitjoin::stop("Y", -1, 700, 0), splitjoin::stop("C", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE(trainOf("V").RunStartTime + 1, 700); // the first step in which V moves
}

void TestSplitJoin::signalFailureAfterAKilometreJumpHoldsTheTrain_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 3})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::signalFailureAfterAKilometreJumpHoldsTheTrain() {
	QFETCH(int, level);
	SceneModel scene = netherlandsScene(level, {"SPR_1"});
	SceneIncident failure{"failure", IncidentType::SignalFailure, overSwitch("2-B62", 30.616, "0-B66", 30.621), 900.0, 1400.0};
	failure.hasEndSeconds = true;
	scene.scenarios.front().incidents = {failure};
	const CheckedRun checked = runChecked(scene, scene.scenarios.front().id);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_GT(trainOf("SPR_1").End_Time, 1400.0);
}

void TestSplitJoin::trainsThatReachASwitchTogetherGoOneAfterTheOther_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("branchFirst");
	QTest::addColumn<QString>("route");
	QTest::addColumn<double>("speed");
	QTest::addColumn<int>("entry");
	for (const int level : {3, 4})
		for (const bool branchFirst : {false, true}) {
			const char* const first = branchFirst ? "T" : "U";
			for (const int entry : {110, 114, 117, 120})
				QTest::addRow("level %d, %s reports first, U enters at %d s", level, first, entry) << level << branchFirst << "route0" << 5.0 << entry;
			// U then stops with its rear end beside the head of T.
			QTest::addRow("level %d, %s reports first, 1.5 m/s", level, first) << level << branchFirst << "route0" << 1.5 << 84;
			// T sees the lock of U in time only when U sets it with its front end.
			QTest::addRow("level %d, %s reports first, U on routeAE", level, first) << level << branchFirst << "routeAE" << 10.0 << 116;
		}
}

void TestSplitJoin::trainsThatReachASwitchTogetherGoOneAfterTheOther() {
	QFETCH(int, level);
	QFETCH(bool, branchFirst);
	QFETCH(QString, route);
	QFETCH(double, speed);
	QFETCH(int, entry);
	SceneModel scene = stationsBeforeSwitchScene(level, 6.38);
	addNode(scene, "B0", "B0.node.slow", 6.10);
	addNode(scene, "B1", "B1.node.slow", 6.10);
	limitSpeed(scene, "B0", 6.10, 6.45, speed);
	limitSpeed(scene, "B1", 6.10, 6.40, speed);
	scene.services = {splitjoin::service("U", route.toStdString(), "SLT_Sprinter", -1.0,
						  {splitjoin::stop("A", -1, entry, 0), splitjoin::stop(route == "route0" ? "C" : "E", 2300, -1, 0)}),
		splitjoin::service("T", "routeWE", "SLT_Sprinter", -1.0, {splitjoin::stop("W", -1, 120, 0), splitjoin::stop("E", 2300, -1, 0)})};
	if (branchFirst)
		std::swap(scene.services.front(), scene.services.back());
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainThatFollowsCloselyKeepsTheSwitch_data() {
	QTest::addColumn<bool>("followerFirst");
	for (const bool followerFirst : {false, true})
		QTest::addRow("%s reports first", followerFirst ? "F" : "U") << followerFirst;
}

void TestSplitJoin::trainThatFollowsCloselyKeepsTheSwitch() {
	QFETCH(bool, followerFirst);
	SceneModel scene = stationsBeforeSwitchScene(3, 6.20);
	limitSpeed(scene, "B0", 6.0, 7.50, 8.0);
	scene.services = {splitjoin::service("U", "route0", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("A", -1, 120, 0), splitjoin::stop("R", 320, 500, 30), splitjoin::stop("C", 2300, -1, 0)}),
		splitjoin::service("F", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 160, 0), splitjoin::stop("C", 2340, -1, 0)}),
		splitjoin::service("T", "routeWC", "SLT_Sprinter", -1.0,
			{splitjoin::stop("W", -1, 60, 0), splitjoin::stop("S", 260, 530, 30), splitjoin::stop("C", 2300, -1, 0)})};
	if (followerFirst)
		std::swap(scene.services[0], scene.services[1]);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QVERIFY(trainOf("F").End_Time < trainOf("T").End_Time);
}

void TestSplitJoin::trainsWhoseWaysNeverMeetDoNotWait_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainsWhoseWaysNeverMeetDoNotWait() {
	QFETCH(int, level);
	SceneModel scene = ladderScene(level, 6.43, 6.37);
	scene.services = {splitjoin::service("P", "routeAD", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("A", -1, 120, 0), splitjoin::stop("S", 320, 1000, 30), splitjoin::stop("D", 2300, -1, 0)}),
		splitjoin::service("V", "routeEW", "SLT_Sprinter", -1.0, {splitjoin::stop("E", -1, 300, 0), splitjoin::stop("W", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QVERIFY(trainOf("V").End_Time < departureStep(trainOf("P"), 1));
}

void TestSplitJoin::trainsThatLeaveBesideNeighbouringSwitchesGoOneAfterTheOther_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainsThatLeaveBesideNeighbouringSwitchesGoOneAfterTheOther() {
	QFETCH(int, level);
	SceneModel scene = ladderScene(level, 6.449, 6.36);
	scene.services = {splitjoin::service("P", "routeAD", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("A", -1, 120, 0), splitjoin::stop("S", 320, 700, 30), splitjoin::stop("D", 2300, -1, 0)}),
		splitjoin::service("V", "routeEW", "SLT_Sprinter", -1.0,
			{splitjoin::stop("E", -1, 300, 0), splitjoin::stop("R", 500, 700, 30), splitjoin::stop("W", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::convoyStaysCoupledOverTwoSwitches() {
	SceneModel scene = twoSwitchScene("split", 4, 7.50, 7.00, "routeWE", 0);
	scene.rollingStockConnections.clear();
	scene.services.clear();
	SceneTrainUnit slow = scene.trainUnits.front();
	slow.id = "Slow";
	slow.physical.max_speed_ms = 28.0;
	scene.trainUnits.push_back(slow);
	scene.compositions.push_back({"Slow_x1", {"Slow"}});
	for (const int number : {1, 2, 3})
		scene.services.push_back(splitjoin::service("V" + std::to_string(number), "routeWE", number == 1 ? "Slow_x1" : "SLT_Sprinter", -1.0,
			{splitjoin::stop("W", -1, 80.0 + 20.0 * number, 0), splitjoin::stop("E", 1600.0 + 20.0 * number, -1, 0)}));
	double slowest = slow.physical.max_speed_ms;
	const CheckedRun checked = runChecked(scene, "baseline", [&slowest](int step) {
		for (const Train& train : simulation.run().trains)
			if (train.CanEnter && !train.OutOfSimulation && train.instant_spatial_position[static_cast<std::size_t>(step)] > 4000.0
				&& train.instant_spatial_position[static_cast<std::size_t>(step)] < 10000.0)
				slowest = std::min(slowest, train.instant_train_speed[static_cast<std::size_t>(step)]);
	});
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QVERIFY2(slowest > 27.9, std::to_string(slowest).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainOnTheMainTrackKeepsTheTurningSuccessorOut_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("calls");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T can no longer stop", level) << level << false;
		QTest::addRow("level %d, T calls behind SB", level) << level << true;
	}
}

void TestSplitJoin::trainOnTheMainTrackKeepsTheTurningSuccessorOut() {
	QFETCH(int, level);
	QFETCH(bool, calls);
	SceneModel scene = twoSwitchScene("split", level, 7.90, 7.50, "routeWC", 0);
	addReversedRoute(scene, "routeCA", "route0");
	addReversedRoute(scene, "routeCW", "routeWC");
	continueAsOneTrain(scene);
	serviceOf(scene, "SB").route = "routeCW";
	serviceOf(scene, "SB").stops = {splitjoin::stop("B", -1, 1500, 30), splitjoin::stop("W", 1900, -1, 0)};
	serviceOf(scene, "T").route = "routeCA";
	serviceOf(scene, "T").stops = {splitjoin::stop("C", -1, 150, 0), splitjoin::stop("A", 2300, -1, 0)};
	if (calls) {
		addStation(scene, "P", "B0.node.out", 7.90);
		std::vector<SceneStop>& stops = serviceOf(scene, "T").stops;
		stops.insert(stops.begin() + 1, splitjoin::stop("P", 420, 1000, 30));
		serviceOf(scene, "SA").stops.back().dwellSeconds = 200;
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	if (calls) {
		const std::string unfinished = unfinishedTrains({});
		QVERIFY2(unfinished.empty(), unfinished.c_str());
	}
}

void TestSplitJoin::trainInALoopLetsTheTurningSuccessorPass_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("routeEnds");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d", level) << level << false;
		QTest::addRow("level %d, the route of SA ends", level) << level << true;
	}
}

void TestSplitJoin::trainInALoopLetsTheTurningSuccessorPass() {
	QFETCH(int, level);
	QFETCH(bool, routeEnds); // at 8.0 km, less than the margin beyond B
	SceneModel scene = twoSwitchScene("split", level, 7.90, routeEnds ? 7.96 : 7.50, "routeWC", 225);
	addReversedRoute(scene, "routeCA", "route0");
	continueAsOneTrain(scene);
	if (routeEnds)
		serviceOf(scene, "SA").route = "routeAB";
	serviceOf(scene, "SB").route = "routeCA";
	serviceOf(scene, "SB").stops = {splitjoin::stop("B", -1, 500, 30), splitjoin::stop("A", 1200, -1, 0)};
	addNode(scene, "B1", "B1.node.stop", 6.36);
	addStation(scene, "P", "B1.node.stop", 6.36);
	std::vector<SceneStop>& stops = serviceOf(scene, "T").stops;
	stops.insert(stops.begin() + 1, splitjoin::stop("P", 450, 1000, 30));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("SB").earliestActiveTrajectoryIndex, 500);
	QCOMPARE_GE(departureStep(trainOf("T"), 1), 1000);
}

void TestSplitJoin::turningSuccessorDoesNotMeetATrainThatTurnsOffCloseBy_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::turningSuccessorDoesNotMeetATrainThatTurnsOffCloseBy() {
	QFETCH(int, level);
	SceneModel scene = twoSwitchScene("split", level, 7.105, 7.20, "routeAE", 225);
	addReversedRoute(scene, "routeCW", "routeWC");
	continueAsOneTrain(scene);
	serviceOf(scene, "SB").route = "routeCW";
	serviceOf(scene, "SB").stops = {splitjoin::stop("B", -1, 1072, 30), splitjoin::stop("W", 1800, -1, 0)};
	addNodeOnMainTrack(scene, "B0.node.stop", 5.967);
	addStation(scene, "P", "B0.node.stop", 5.967);
	std::vector<SceneStop>& stops = serviceOf(scene, "T").stops;
	stops.insert(stops.begin() + 1, splitjoin::stop("P", 455, 1032, 30));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), checked.overlap.c_str());
}

void TestSplitJoin::trainThatTurnsOffGoesBeforeTheTurningSuccessor_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("callKm");
	QTest::addColumn<int>("departure");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T calls before the switch", level) << level << 7.00 << 1000;
		QTest::addRow("level %d, T does not call", level) << level << 0.0 << 0;
		// T stands 22 m before the section of SB for its dwell time, not because of SA.
		QTest::addRow("level %d, T calls before the section of SB", level) << level << 5.978 << 800;
	}
}

void TestSplitJoin::trainThatTurnsOffGoesBeforeTheTurningSuccessor() {
	QFETCH(int, level);
	QFETCH(double, callKm);
	QFETCH(int, departure);
	SceneModel scene = twoSwitchScene("split", level, 7.30, 7.50, "routeAE", 225);
	addReversedRoute(scene, "routeCA", "route0");
	continueAsOneTrain(scene);
	serviceOf(scene, "SB").route = "routeCA";
	serviceOf(scene, "SB").stops = {splitjoin::stop("B", -1, 800, 30), splitjoin::stop("A", 1500, -1, 0)};
	if (callKm > 0) {
		addNodeOnMainTrack(scene, "B0.node.stop", callKm);
		addStation(scene, "P", "B0.node.stop", callKm);
		std::vector<SceneStop>& stops = serviceOf(scene, "T").stops;
		stops.insert(stops.begin() + 1, splitjoin::stop("P", 500, departure, 30));
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_GT(trainOf("T").instant_spatial_position[static_cast<std::size_t>(trainOf("SB").earliestActiveTrajectoryIndex)], 7300.0);
}

void TestSplitJoin::trainTowardTheSwitchKeepsTheSuccessorOut_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("departure");
	for (const int level : {0, 1, 2, 5}) {
		QTest::addRow("level %d, T leaves W at 230 s", level) << level << 230.0;
		QTest::addRow("level %d, T leaves W at 240 s", level) << level << 240.0;
	}
	for (const int level : {3, 4})
		QTest::addRow("level %d, T leaves W at 223 s", level) << level << 223.0;
}

void TestSplitJoin::trainTowardTheSwitchKeepsTheSuccessorOut() {
	QFETCH(int, level);
	QFETCH(double, departure);
	const CheckedRun checked = runChecked(continueBesideTrain(level, departure));
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::opposingTrainKeepsTheStartingTrainOut_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("join");
	QTest::addColumn<double>("departure");
	for (const int level : {0, 1, 2, 5}) {
		QTest::addRow("level %d, JC, O leaves at 340 s", level) << level << true << 340.0;
		QTest::addRow("level %d, JC, O leaves at 380 s", level) << level << true << 380.0;
	}
	QTest::addRow("level 5, T, O leaves at 380 s") << 5 << false << 380.0;
}

void TestSplitJoin::opposingTrainKeepsTheStartingTrainOut() {
	QFETCH(int, level);
	QFETCH(bool, join);
	QFETCH(double, departure);
	SceneModel scene = splitJoinScene("join", level);
	addStation(scene, "S", "B0.node.3", 4.0);
	SceneRoute back;
	back.id = "routeSA";
	back.blocks = {"1-B0", "0-B0"};
	scene.routes.push_back(back);
	if (!join) {
		scene.rollingStockConnections.clear();
		scene.services.resize(1);
		scene.services.push_back(
			splitjoin::service("T", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 420, 0), splitjoin::stop("C", 1400, -1, 0)}));
	}
	scene.services.push_back(splitjoin::service("O", back.id, "SLT_Sprinter", -1.0,
		{splitjoin::stop("S", -1, departure, 30), splitjoin::stop("A", departure + 200.0, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	QCOMPARE_GT(static_cast<double>(trainOf(join ? "JC" : "T").earliestActiveTrajectoryIndex), trainOf("O").End_Time);
	QVERIFY(simulation.run().lockups.empty());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainBeforeItsSwitchKeepsTheStartingTrainOut_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainBeforeItsSwitchKeepsTheStartingTrainOut() {
	QFETCH(int, level);
	SceneModel scene = stationsBeforeSwitchScene(level, 6.46);
	addStation(scene, "M", "B0.node.5", 8.0);
	SceneRoute back;
	back.id = "routeMA";
	back.blocks = {"3-B0", "2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(back);
	scene.services = {splitjoin::service("T", "routeWC", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("W", -1, 60, 0), splitjoin::stop("S", 260, 1000, 30), splitjoin::stop("C", 2300, -1, 0)}),
		splitjoin::service("V", back.id, "SLT_Sprinter", -1.0, {splitjoin::stop("M", -1, 500, 0), splitjoin::stop("A", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_GT(trainOf("V").earliestActiveTrajectoryIndex, 1000);
}

void TestSplitJoin::trainOverTheSwitchKeepsOthersFromItsTrack_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("reversed");
	QTest::addColumn<bool>("calls");
	QTest::addColumn<bool>("starts");
	QTest::addColumn<double>("beyond"); // metres from the switch to R
	for (const int level : {3, 4})
		for (const bool reversed : {false, true}) {
			const char* const direction = reversed ? "against" : "with";
			QTest::addRow("level %d, %s the kilometres, U starts beside T", level, direction) << level << reversed << true << true << 10.0;
			QTest::addRow("level %d, %s the kilometres, U starts before T", level, direction) << level << reversed << false << true << 10.0;
			QTest::addRow("level %d, %s the kilometres, U starts at the switch", level, direction) << level << reversed << false << true << 0.0;
			QTest::addRow("level %d, %s the kilometres, U comes at level 0", level, direction) << level << reversed << true << false << 10.0;
		}
}

void TestSplitJoin::trainOverTheSwitchKeepsOthersFromItsTrack() {
	QFETCH(int, level);
	QFETCH(bool, reversed);
	QFETCH(bool, calls);
	QFETCH(bool, starts);
	QFETCH(double, beyond);
	SceneModel scene = twoSwitchScene("split", level, 7.50, 7.00, "routeWE", 120);
	scene.services.clear();
	scene.rollingStockConnections.clear();
	addReversedRoute(scene, "routeCA", "route0");
	addReversedRoute(scene, "routeEA", "routeAE");
	const double platformKm = reversed ? 7.50 - beyond / 1000 : 6.45 + beyond / 1000;
	std::string platform = reversed ? "B0.node.out" : "B0.node.in";
	if (beyond > 0) {
		platform = "B0.node.r";
		addNodeOnMainTrack(scene, platform, platformKm);
	}
	addStation(scene, "R", platform, platformKm);
	if (!starts) {
		SceneSignallingArea side = scene.signallingAreas.front();
		side.id = "area.side";
		side.trackId = reversed ? "B2" : "B1";
		scene.signallingAreas.front().level = 0;
		scene.signallingAreas.push_back(side);
	}
	const char* const first = reversed ? "C" : "A";
	const char* const last = reversed ? "A" : "C";
	std::vector<SceneStop> stops{splitjoin::stop(reversed ? "E" : "W", -1, 60, 0), splitjoin::stop(last, 2300, -1, 0)};
	if (calls)
		stops.insert(stops.begin() + 1, splitjoin::stop("R", 260, 1000, 30));
	const double passes = reversed ? 320 : 263; // when T reaches the switch without a call
	scene.services = {splitjoin::service("T", reversed ? "routeEA" : "routeWC", "SLT_Sprinter", -1.0, stops),
		splitjoin::service("U", reversed ? "routeCA" : "route0", "SLT_Sprinter", -1.0,
			{splitjoin::stop(starts ? "R" : first, -1, calls ? 400 : passes - 5, 0), splitjoin::stop(last, 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainClearOfTheStartingTrainLetsItIn_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("route"); // of U
	QTest::addColumn<double>("switchKm");
	QTest::addColumn<double>("startKm");
	QTest::addColumn<double>("callKm");
	QTest::addColumn<double>("marginM");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, beyond the next border", level) << level << "routeCA" << 6.05 << 6.04 << 5.92 << 50.0;
		QTest::addRow("level %d, beyond the next border, far from the switch", level) << level << "routeCA" << 6.50 << 6.01 << 5.92 << 100.0;
		QTest::addRow("level %d, on the track beside it", level) << level << "route0" << 6.44 << 6.50 << 6.565 << 50.0;
		QTest::addRow("level %d, on the track beside it, over the switch that U came over", level) << level << "routeWC" << 6.50 << 6.515 << 6.63 << 120.0;
	}
}

void TestSplitJoin::trainClearOfTheStartingTrainLetsItIn() {
	QFETCH(int, level);
	QFETCH(QString, route);
	QFETCH(double, switchKm);
	QFETCH(double, startKm);
	QFETCH(double, callKm);
	QFETCH(double, marginM);
	SceneModel scene = twoSwitchScene("split", level, switchKm, 7.00, "routeAE", 120);
	scene.services.clear();
	scene.rollingStockConnections.clear();
	scene.settings.endOfAuthorityMarginM = marginM;
	addReversedRoute(scene, "routeCA", "route0");
	addReversedRoute(scene, "routeEA", "routeAE");
	const bool turnsOff = callKm > startKm; // T, over the switch that U stands over; else both come from there
	addNodeOnMainTrack(scene, "B0.node.r", startKm);
	addNode(scene, turnsOff ? "B2" : "B0", "node.q", callKm);
	addStation(scene, "R", "B0.node.r", startKm);
	addStation(scene, "Q", "node.q", callKm);
	const char* const from = turnsOff ? "A" : "E";
	scene.services = {splitjoin::service("T", turnsOff ? "routeAE" : "routeEA", "SLT_Sprinter", -1.0,
						  {splitjoin::stop(from, -1, 60, 0), splitjoin::stop("Q", 500, 1000, 30), splitjoin::stop(turnsOff ? "E" : "A", 2300, -1, 0)}),
		splitjoin::service("U", route.toStdString().c_str(), "SLT_Sprinter", -1.0,
			{splitjoin::stop("R", -1, 700, 0), splitjoin::stop(turnsOff ? "C" : "A", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("U").earliestActiveTrajectoryIndex, 710);
}

void TestSplitJoin::trainAtTheSwitchLetsTheTrainsOfAJoinStartOverIt_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("closes");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, the joined train", level) << level << false;
		QTest::addRow("level %d, the train that closes up", level) << level << true;
	}
}

void TestSplitJoin::trainAtTheSwitchLetsTheTrainsOfAJoinStartOverIt() {
	QFETCH(int, level);
	QFETCH(bool, closes); // JC starts over the switch, and the rear end of JB, 70 m from its head, is the margin beyond it
	SceneModel scene = twoSwitchScene("join", level, 7.50, closes ? 6.5699 : 6.50, "routeWC", 0);
	scene.services.pop_back();
	for (const char* const id : {"JB", "JC", "JD"})
		serviceOf(scene, id).route = "routeWC";
	serviceOf(scene, "JB").stops.front() = splitjoin::stop("W", -1, 60, 0);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("W", -1, 700, 0);
	if (closes) {
		addNodeOnMainTrack(scene, "B0.node.s", 6.49);
		addStation(scene, "S", "B0.node.s", 6.49);
		serviceOf(scene, "JC").stops.front() = splitjoin::stop("S", -1, 700, 0);
	}
	scene.services.push_back(splitjoin::service("T", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 200, 0), splitjoin::stop("C", 2300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QVERIFY(simulation.run().handovers.front().state == RollingStockHandover::State::Done);
	QCOMPARE_GT(trainOf("T").instant_spatial_position[690], 6449);
	QCOMPARE_LT(trainOf("T").instant_spatial_position[690], 6450);
}

void TestSplitJoin::trainAheadHoldsTheSwitchUnderAStartingTrain_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("startKm");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, beyond the switch", level) << level << 6.47;
		QTest::addRow("level %d, beyond the next border", level) << level << 6.50;
		QTest::addRow("level %d, at the switch", level) << level << 6.45;
	}
}

// U starts over the switch at 6.45 km in the block that ends at 6.48 km, or in the next one, which ends at 6.52 km. The rear end of T, at
// 6.53 km, is less than the margin beyond the switch. Only right before the switch does U see the end there.
void TestSplitJoin::trainAheadHoldsTheSwitchUnderAStartingTrain() {
	QFETCH(int, level);
	QFETCH(double, startKm);
	SceneModel scene = twoSwitchScene("split", level, 7.50, 6.60, "routeAE", 120);
	scene.settings.endOfAuthorityMarginM = 100;
	scene.rollingStockConnections.clear();
	scene.routes.erase(std::remove_if(scene.routes.begin(), scene.routes.end(), [](const SceneRoute& route) { return route.id == "routeWE" || route.id == "routeAE"; }),
		scene.routes.end());
	scene.signals.clear();
	for (const double border : {6.48, 6.52})
		addNodeOnMainTrack(scene, "B0.node." + std::to_string(border), border);
	scene.blocks[3].lengthKm = 0.48;
	scene.blocks[4].lengthKm = 0.04;
	scene.blocks[5].lengthKm = 5.48;
	const bool atSwitch = startKm == 6.45;
	if (!atSwitch)
		addNodeOnMainTrack(scene, "B0.node.s", startKm);
	addStation(scene, "S", atSwitch ? "B0.node.in" : "B0.node.s", startKm);
	scene.services = {splitjoin::service("T", "route0", "SLT_Sprinter", -1.0,
						  {splitjoin::stop("A", -1, 120, 0), splitjoin::stop("B", 400, 1000, 30), splitjoin::stop("C", 2300, -1, 0)}),
		splitjoin::service("U", "routeWC", "SLT_Sprinter", -1.0, {splitjoin::stop("S", -1, 700, 0), splitjoin::stop("C", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE(trainOf("U").earliestActiveTrajectoryIndex > 1000, !atSwitch);
}

void TestSplitJoin::joiningTrainStartsInTheBlockOfItsPartner_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("partner"); // the route of JB, which on routeWC stands over the switch until 1000 s
	QTest::addColumn<QString>("route");
	QTest::addColumn<double>("platformKm");
	QTest::addColumn<double>("startKm");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, behind it", level) << level << "route0" << "route0" << 7.20 << 6.90;
		QTest::addRow("level %d, right behind it", level) << level << "route0" << "route0" << 7.20 << 7.13;
		QTest::addRow("level %d, one metre behind it", level) << level << "route0" << "route0" << 7.20 << 7.129;
		QTest::addRow("level %d, over the switch that it holds", level) << level << "route0" << "routeWC" << 6.60 << 6.455;
		QTest::addRow("level %d, right at the switch that it holds", level) << level << "route0" << "routeWC" << 6.60 << 6.45;
		QTest::addRow("level %d, ahead of it", level) << level << "routeWC" << "route0" << 7.20 << 7.16;
	}
}

void TestSplitJoin::joiningTrainStartsInTheBlockOfItsPartner() {
	QFETCH(int, level);
	QFETCH(QString, partner);
	QFETCH(QString, route);
	QFETCH(double, platformKm);
	QFETCH(double, startKm);
	SceneModel scene = twoSwitchScene("join", level, 7.50, platformKm, "routeWC", 0);
	scene.services.pop_back();
	scene.settings.endOfAuthorityMarginM = 100;
	const bool atSwitch = startKm == 6.45;
	if (!atSwitch)
		addNodeOnMainTrack(scene, "B0.node.s", startKm);
	addStation(scene, "S", atSwitch ? "B0.node.in" : "B0.node.s", startKm);
	SceneService& joining = serviceOf(scene, "JC");
	joining.route = route.toStdString();
	joining.stops.front() = splitjoin::stop("S", -1, 600, 0);
	SceneService& standing = serviceOf(scene, "JB");
	standing.route = partner.toStdString();
	standing.stops.front() = splitjoin::stop(partner == "routeWC" ? "W" : "A", -1, 60, 0);
	if (partner == "routeWC") {
		addNodeOnMainTrack(scene, "B0.node.m", 6.46);
		addStation(scene, "M", "B0.node.m", 6.46);
		standing.stops.insert(standing.stops.begin() + 1, splitjoin::stop("M", 300, 1000, 30));
		standing.stops.back().plannedArrivalSeconds = 1100;
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("JC").earliestActiveTrajectoryIndex, 605);
}

void TestSplitJoin::joiningTrainWaitsForTheTrackUnderIt_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("crosses");
	QTest::addColumn<double>("startKm");
	QTest::addColumn<double>("departure");	 // of T
	QTest::addColumn<double>("standsUntil"); // 0 when T runs through
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T comes the other way", level) << level << false << 6.075 << 60.0 << 1000.0;
		QTest::addRow("level %d, T crosses", level) << level << true << 6.50 << 200.0 << 1000.0;
		QTest::addRow("level %d, T runs over the crossing", level) << level << true << 6.50 << 450.0 << 0.0;
		QTest::addRow("level %d, T crosses right ahead of it", level) << level << true << 6.45 << 200.0 << 1000.0;
	}
}

void TestSplitJoin::joiningTrainWaitsForTheTrackUnderIt() {
	QFETCH(int, level);
	QFETCH(bool, crosses);
	QFETCH(double, startKm);
	QFETCH(double, departure);
	QFETCH(double, standsUntil);
	SceneModel scene = crosses ? crossingScene(level, 8.50, 6.45) : twoSwitchScene("join", level, 6.05, 8.50, "routeAE", 0);
	const bool atCrossing = startKm == 6.45;
	if (!atCrossing)
		addNodeOnMainTrack(scene, "B0.node.q", startKm);
	addStation(scene, "Q", atCrossing ? "B0.node.cross" : "B0.node.q", startKm);
	if (!crosses) {
		scene.services.pop_back();
		addReversedRoute(scene, "routeEA", "routeAE");
		addNodeOnMainTrack(scene, "B0.node.s", 5.995);
		addStation(scene, "S", "B0.node.s", 5.995);
	}
	serviceOf(scene, "JB").route = serviceOf(scene, "JC").route = "route0";
	serviceOf(scene, "JB").stops.front() = splitjoin::stop("A", -1, 60, 0);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, 600, 0);
	std::vector<SceneStop> stops{splitjoin::stop(crosses ? "X" : "E", -1, departure, 0), splitjoin::stop(crosses ? "E" : "A", 2300, -1, 0)};
	if (standsUntil > 0)
		stops.insert(stops.begin() + 1, splitjoin::stop("S", 500, standsUntil, 30));
	scene.services.push_back(splitjoin::service("T", crosses ? "routeXE" : "routeEA", "SLT_Sprinter", -1.0, stops));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_GT(trainOf("JC").earliestActiveTrajectoryIndex, std::max(600.0, standsUntil));
}

void TestSplitJoin::joiningTrainStartsBeforeATrainBehindIt_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("branch"); // JC and T come from the branch
	QTest::addColumn<double>("callKm");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T stands behind it on the branch", level) << level << true << 3.90;
		QTest::addRow("level %d, T stands between it and JB", level) << level << false << 4.30;
	}
}

// JC is due at 4.03 km, over the block border at 4 km. T calls on that track until 1000 s and leaves the main track before the platform.
void TestSplitJoin::joiningTrainStartsBeforeATrainBehindIt() {
	QFETCH(int, level);
	QFETCH(bool, branch);
	QFETCH(double, callKm);
	SceneModel scene = twoSwitchScene("join", level, 7.50, 8.50, branch ? "routeWE" : "routeAE", 200);
	const char* const track = branch ? "B1" : "B0";
	addNode(scene, track, "node.q", 4.03);
	addStation(scene, "Q", "node.q", 4.03);
	addNode(scene, track, "node.s", callKm);
	addStation(scene, "S", "node.s", callKm);
	std::vector<SceneStop>& stops = serviceOf(scene, "T").stops;
	stops.insert(stops.begin() + 1, splitjoin::stop("S", 500, 1000, 30));
	serviceOf(scene, "JB").route = "route0";
	serviceOf(scene, "JC").route = branch ? "routeWC" : "route0";
	serviceOf(scene, "JB").stops.front() = splitjoin::stop("A", -1, 60, 0);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, 600, 0);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	const int start = trainOf("JC").earliestActiveTrajectoryIndex;
	QVERIFY2(callKm > 4.03 ? start > 1000 : start < 610, std::to_string(start).c_str());
}

void TestSplitJoin::joiningTrainStartsWhileATrainWaitsBeyondJB_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("startKm");
	QTest::addColumn<bool>("onMainTrack"); // U calls at R, beyond JB
	for (const int level : {3, 4}) {
		QTest::addRow("level %d", level) << level << 4.03 << false;
		QTest::addRow("level %d, JC starts in the block of JB", level) << level << 7.06 << false;
		QTest::addRow("level %d, JC and U are in the block of JB", level) << level << 7.06 << true;
	}
}

void TestSplitJoin::joiningTrainStartsWhileATrainWaitsBeyondJB() {
	QFETCH(int, level);
	QFETCH(double, startKm);
	QFETCH(bool, onMainTrack);
	SceneModel scene = twoSwitchScene("join", level, 7.50, 7.20, "routeAE", 0);
	scene.services.pop_back();
	addReversedRoute(scene, "routeEA", "routeAE");
	addNodeOnMainTrack(scene, "B0.node.q", startKm);
	addStation(scene, "Q", "B0.node.q", startKm);
	addNodeOnMainTrack(scene, "B0.node.s", 3.90);
	addStation(scene, "S", "B0.node.s", 3.90);
	serviceOf(scene, "JB").route = serviceOf(scene, "JC").route = "route0";
	serviceOf(scene, "JB").stops.front() = splitjoin::stop("A", -1, 60, 0);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, 600, 0);
	std::vector<SceneStop> stops{splitjoin::stop(onMainTrack ? "C" : "E", -1, onMainTrack ? 60 : 300, 0), splitjoin::stop("A", 2300, -1, 0)};
	if (onMainTrack) {
		addReversedRoute(scene, "routeCA", "route0");
		serviceOf(scene, "JD").route = "routeCA";
		serviceOf(scene, "JD").stops.back() = splitjoin::stop("A", 2300, -1, 0);
		addNodeOnMainTrack(scene, "B0.node.r", 7.35);
		addStation(scene, "R", "B0.node.r", 7.35);
		stops.insert(stops.begin() + 1, splitjoin::stop("R", 400, 500, 30));
	} else {
		scene.services.push_back(splitjoin::service("T", "route0", "SLT_Sprinter", -1.0,
			{splitjoin::stop("A", -1, 200, 0), splitjoin::stop("S", 500, 1000, 30), splitjoin::stop("C", 2300, -1, 0)}));
	}
	scene.services.push_back(splitjoin::service("U", onMainTrack ? "routeCA" : "routeEA", "SLT_Sprinter", -1.0, stops));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("JC").earliestActiveTrajectoryIndex, 610);
}

void TestSplitJoin::joiningTrainWaitsForAnOpposingTrain_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("continues");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d", level) << level << false;
		QTest::addRow("level %d, T goes on as T2", level) << level << true;
	}
}

void TestSplitJoin::joiningTrainWaitsForAnOpposingTrain() {
	QFETCH(int, level);
	QFETCH(bool, continues);
	SceneModel scene = twoSwitchScene("join", level, 7.50, 8.50, "routeWE", 0);
	scene.services.pop_back();
	addReversedRoute(scene, "routeCW", "routeWC");
	addNode(scene, "B1", "B1.node.q", 5.90);
	addStation(scene, "Q", "B1.node.q", 5.90);
	addNodeOnMainTrack(scene, "B0.node.s", 8.20);
	addStation(scene, "S", "B0.node.s", 8.20);
	serviceOf(scene, "JB").route = "route0";
	serviceOf(scene, "JC").route = "routeWC";
	serviceOf(scene, "JB").stops.front() = splitjoin::stop("A", -1, 60, 0);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, 600, 0);
	scene.services.push_back(splitjoin::service("T", "routeCW", "SLT_Sprinter", -1.0,
		{splitjoin::stop("C", -1, 60, 0), splitjoin::stop("S", 400, 1000, 30), splitjoin::stop("W", 2300, -1, 0)}));
	if (continues) {
		scene.services.push_back(splitjoin::service("T2", "routeCW", "SLT_Sprinter", -1.0, {splitjoin::stop("S", -1, 1000, 0), splitjoin::stop("W", 2300, -1, 0)}));
		serviceOf(scene, "T").stops.back() = splitjoin::stop("S", 400, -1, 300);
		serviceOf(scene, "T").stops.erase(serviceOf(scene, "T").stops.begin() + 1);
		scene.rollingStockConnections.push_back({"continue-s", "T", "T2", "S"});
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_GT(trainOf("JC").earliestActiveTrajectoryIndex, 1000);
}

void TestSplitJoin::joiningTrainWaitsForATrainThatTurnsBeforeTheJoin_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::joiningTrainWaitsForATrainThatTurnsBeforeTheJoin() {
	QFETCH(int, level);
	SceneModel scene = twoSwitchScene("join", level, 7.50, 8.50, "routeWC", 0);
	scene.services.pop_back();
	addReversedRoute(scene, "routeCW", "routeWC");
	addNode(scene, "B1", "B1.node.q", 5.90);
	addStation(scene, "Q", "B1.node.q", 5.90);
	addNodeOnMainTrack(scene, "B0.node.r", 6.60);
	addStation(scene, "R", "B0.node.r", 6.60);
	addNodeOnMainTrack(scene, "B0.node.s", 6.90);
	addStation(scene, "S", "B0.node.s", 6.90);
	serviceOf(scene, "JB").route = "route0";
	serviceOf(scene, "JC").route = "routeWC";
	serviceOf(scene, "JB").stops = {splitjoin::stop("A", -1, 60, 0), splitjoin::stop("S", 400, 1200, 30), splitjoin::stop("B", 1300, -1, 30)};
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, 460, 0);
	scene.services.push_back(
		splitjoin::service("T", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 260, 0), splitjoin::stop("R", 500, -1, 60)}));
	scene.services.push_back(
		splitjoin::service("T2", "routeCW", "SLT_Sprinter", -1.0, {splitjoin::stop("R", -1, 800, 30), splitjoin::stop("W", 2300, -1, 0)}));
	scene.rollingStockConnections.push_back({"turn-r", "T", "T2", "R"});
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_GT(trainOf("JC").earliestActiveTrajectoryIndex, 800);
}

void TestSplitJoin::joiningTrainStartsBeforeATrainThatComesBack_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("turned");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T runs up behind JB", level) << level << false;
		QTest::addRow("level %d, T has turned and X runs behind JB", level) << level << true;
	}
}

void TestSplitJoin::joiningTrainStartsBeforeATrainThatComesBack() {
	QFETCH(int, level);
	QFETCH(bool, turned);
	SceneModel scene = twoSwitchScene("join", level, 9.00, 8.50, "routeAE", turned ? 60 : 305);
	addReversedRoute(scene, "routeEA", "routeAE");
	const double startKm = turned ? 6.50 : 7.40;
	addNodeOnMainTrack(scene, "B0.node.q", startKm);
	addStation(scene, "Q", "B0.node.q", startKm);
	addNodeOnMainTrack(scene, "B0.node.s", 6.90);
	addStation(scene, "S", "B0.node.s", 6.90);
	addNode(scene, "B2", "B2.node.f", 14.00);
	addStation(scene, "F", "B2.node.f", 14.00);
	serviceOf(scene, "T").stops.back() = splitjoin::stop("F", 1200, -1, 30);
	serviceOf(scene, "JB").route = "route0";
	serviceOf(scene, "JC").route = "route0";
	const int due = turned ? 600 : 500;
	serviceOf(scene, "JB").stops = {splitjoin::stop("A", -1, turned ? 200 : 300, 0), splitjoin::stop("B", 1100, -1, 30)};
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, due, 0);
	serviceOf(scene, "JD").stops.front() = splitjoin::stop("B", -1, 1150, 30);
	scene.services.push_back(
		splitjoin::service("T2", "routeEA", "SLT_Sprinter", -1.0, {splitjoin::stop("F", -1, 1700, 0), splitjoin::stop("A", 2300, -1, 0)}));
	scene.rollingStockConnections.push_back({"turn-f", "T", "T2", "F"});
	if (turned) {
		serviceOf(scene, "JB").stops.insert(serviceOf(scene, "JB").stops.begin() + 1, splitjoin::stop("S", 450, 900, 30));
		scene.services.push_back(
			splitjoin::service("X", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 500, 0), splitjoin::stop("C", 1500, -1, 0)}));
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("JC").earliestActiveTrajectoryIndex, due + 5);
}

void TestSplitJoin::successorEntersWhileATrainWaitsAtTheSwitch_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("handover");
	QTest::addColumn<QString>("route"); // of JC
	for (const int level : {3, 4}) {
		for (const char* const handover : {"join", "split", "continue"})
			QTest::addRow("level %d, %s", level, handover) << level << handover << "routeWC";
		QTest::addRow("level %d, join, JC has a route to E", level) << level << "join" << "routeWE";
	}
}

void TestSplitJoin::successorEntersWhileATrainWaitsAtTheSwitch() {
	QFETCH(int, level);
	QFETCH(QString, handover);
	QFETCH(QString, route);
	const bool join = handover == "join";
	SceneModel scene = twoSwitchScene(join ? "join" : "split", level, 7.50, 7.00, "routeAE", 0);
	scene.services.pop_back();
	addReversedRoute(scene, "routeEA", "routeAE");
	if (handover == "continue")
		continueAsOneTrain(scene);
	if (join) {
		serviceOf(scene, "JB").route = "routeWC";
		serviceOf(scene, "JC").route = route.toStdString();
		serviceOf(scene, "JB").stops.front() = splitjoin::stop("W", -1, 60, 0);
		serviceOf(scene, "JC").stops.front() = splitjoin::stop("W", -1, 400, 0);
		serviceOf(scene, "JD").route = "route0";
	} else {
		serviceOf(scene, "SA").route = "routeWC";
		serviceOf(scene, "SA").stops.front() = splitjoin::stop("W", -1, 200, 0);
	}
	scene.services.push_back(
		splitjoin::service("T", "routeEA", "SLT_Sprinter", -1.0, {splitjoin::stop("E", -1, 200, 0), splitjoin::stop("A", 2500, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::successorEntersWhileATrainWaitsInTheLoop_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::successorEntersWhileATrainWaitsInTheLoop() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("split", level);
	continueAsOneTrain(scene);
	movePlatformB(scene, 9.95);
	addReversedRoute(scene, "routeCA", "route0");
	addReversedRoute(scene, "routeAC", "routeCA");
	addLoop(scene, "routeAC", "B3", 2.0, 9.80, 10.21);
	addReversedRoute(scene, "routeCB3", "routeAC");
	serviceOf(scene, "SA").stops.back() = splitjoin::stop("B", 400, -1, 900);
	serviceOf(scene, "SB").stops = {splitjoin::stop("B", -1, 1300, 30), splitjoin::stop("C", 1800, -1, 0)};
	scene.services.push_back(splitjoin::service("T", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 400, 0), splitjoin::stop("C", 2300, -1, 0)}));
	scene.services.push_back(splitjoin::service("V", "routeCB3", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, 700, 0), splitjoin::stop("A", 2300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::joiningTrainLetsItsPartnerOverTheSwitchFirst_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("third");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d", level) << level << false;
		QTest::addRow("level %d, JA stands at B", level) << level << true;
	}
}

void TestSplitJoin::joiningTrainLetsItsPartnerOverTheSwitchFirst() {
	QFETCH(int, level);
	QFETCH(bool, third);
	SceneModel scene = twoSwitchScene("join", level, 7.50, 8.50, "routeAE", 0);
	scene.services.pop_back();
	addNode(scene, "B1", "B1.node.q", 6.39);
	addStation(scene, "Q", "B1.node.q", 6.39);
	serviceOf(scene, "JB").route = "route0";
	serviceOf(scene, "JC").route = "routeWC";
	serviceOf(scene, "JB").stops = {splitjoin::stop("A", -1, 405, 0), splitjoin::stop("B", 700, -1, 30)};
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, 600, 0);
	if (third) {
		scene.compositions.push_back({"SLT_Sprinter_x3", {"SLT_Sprinter", "SLT_Sprinter", "SLT_Sprinter"}});
		serviceOf(scene, "JD").composition = "SLT_Sprinter_x3";
		scene.services.push_back(
			splitjoin::service("JA", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, 60, 0), splitjoin::stop("B", 500, -1, 30)}));
		scene.rollingStockConnections.push_back(splitjoin::connection("join-b-3", "JA", "JD", 3));
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	const Train& joining = trainOf("JC");
	QCOMPARE_LT(joining.earliestActiveTrajectoryIndex, 660);
	QCOMPARE_GT(trainOf("JB").instant_spatial_position[static_cast<std::size_t>(joining.earliestActiveTrajectoryIndex)], 6450);
}

void TestSplitJoin::joiningTrainStartsWhileATrainWaitsAtTheCrossing_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("comesBack");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T comes from E", level) << level << false;
		QTest::addRow("level %d, T comes from X and goes on as T2", level) << level << true;
	}
}

void TestSplitJoin::joiningTrainStartsWhileATrainWaitsAtTheCrossing() {
	QFETCH(int, level);
	QFETCH(bool, comesBack);
	SceneModel scene = crossingScene(level, 6.55, 6.45);
	addNodeOnMainTrack(scene, "B0.node.q", 6.455);
	addStation(scene, "Q", "B0.node.q", 6.455);
	serviceOf(scene, "JB").stops.front() = splitjoin::stop("A", -1, 60, 0);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, 900, 0);
	addStation(scene, "F", "B2.node.4", 10.0);
	std::vector<SceneStop> stops{splitjoin::stop("E", -1, 300, 0), splitjoin::stop("X", 2500, -1, 0)};
	if (comesBack) {
		stops = {splitjoin::stop("X", -1, 300, 0), splitjoin::stop("F", 1500, -1, 30)};
		scene.services.push_back(splitjoin::service("T2", "routeEX", "SLT_Sprinter", -1.0, {splitjoin::stop("F", -1, 2000, 0), splitjoin::stop("X", 3500, -1, 0)}));
		scene.rollingStockConnections.push_back({"turn-f", "T", "T2", "F"});
	}
	scene.services.push_back(splitjoin::service("T", comesBack ? "routeXE" : "routeEX", "SLT_Sprinter", -1.0, stops));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("JC").earliestActiveTrajectoryIndex, 905);
}

void TestSplitJoin::joiningTrainStartsWhileItsPartnerIsUnderWay_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("beside");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, JB runs ahead and JD goes back", level) << level << false;
		QTest::addRow("level %d, JB stands before the switch", level) << level << true;
	}
}

void TestSplitJoin::joiningTrainStartsWhileItsPartnerIsUnderWay() {
	QFETCH(int, level);
	QFETCH(bool, beside);
	SceneModel scene = twoSwitchScene("join", level, 7.50, 8.50, "routeAE", 0);
	scene.services.pop_back();
	addNode(scene, "B1", "B1.node.q", 6.39);
	addNodeOnMainTrack(scene, "B0.node.q", 6.30);
	addStation(scene, "Q", beside ? "B1.node.q" : "B0.node.q", beside ? 6.39 : 6.30);
	addNodeOnMainTrack(scene, "B0.node.s", 6.20);
	addStation(scene, "S", "B0.node.s", 6.20);
	const int due = beside ? 600 : 300;
	serviceOf(scene, "JB").route = "route0";
	serviceOf(scene, "JC").route = beside ? "routeWC" : "route0";
	serviceOf(scene, "JB").stops = {splitjoin::stop("A", -1, 60, 0), splitjoin::stop("B", 1200, -1, 30)};
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, due, 0);
	if (beside) {
		serviceOf(scene, "JB").stops.insert(serviceOf(scene, "JB").stops.begin() + 1, splitjoin::stop("S", 300, 900, 30));
	} else {
		addReversedRoute(scene, "routeCA", "route0");
		serviceOf(scene, "JD").route = "routeCA";
		serviceOf(scene, "JD").stops.back() = splitjoin::stop("A", 2600, -1, 0);
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("JC").earliestActiveTrajectoryIndex, due + 5);
}

void TestSplitJoin::joiningTrainStartsBesideAStandingTrain_data() {
	QTest::addColumn<int>("level");
	for (const int level : {1, 5})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::joiningTrainStartsBesideAStandingTrain() {
	QFETCH(int, level);
	SceneModel scene = twoSwitchScene("join", level, 7.50, 8.50, "routeWC", 0);
	scene.services.pop_back();
	addNode(scene, "B1", "B1.node.over", 3.87);
	addNodeOnMainTrack(scene, "B0.node.over", 3.92);
	scene.connections.push_back({"connection.over", "B1.node.over", "B0.node.over", true, 36.111111111111});
	SceneRoute over;
	over.id = "routeWOE";
	over.blocks = {overSwitch("0-B1", 3.87, "1-B0", 3.92), "2-B0", overSwitch("3-B0", 7.50, "0-B2", 7.55), "1-B2"};
	scene.routes.push_back(over);
	addReversedRoute(scene, "routeEOW", "routeWOE");
	addNode(scene, "B1", "B1.node.q", 3.90);
	addStation(scene, "Q", "B1.node.q", 3.90);
	addNodeOnMainTrack(scene, "B0.node.s", 6.20);
	addStation(scene, "S", "B0.node.s", 6.20);
	serviceOf(scene, "JB").route = "route0";
	serviceOf(scene, "JC").route = "routeWC";
	serviceOf(scene, "JB").stops.front() = splitjoin::stop("A", -1, 60, 0);
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, 700, 0);
	scene.services.push_back(splitjoin::service("T", "routeEOW", "SLT_Sprinter", -1.0,
		{splitjoin::stop("E", -1, 300, 0), splitjoin::stop("S", 600, 1500, 30), splitjoin::stop("W", 2300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_LT(trainOf("JC").earliestActiveTrajectoryIndex, 710);
}

void TestSplitJoin::joiningTrainLetsATrainBehindItPassFirst_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("startKm");
	QTest::addColumn<bool>("border");	   // level 1 from 6 km on, under JC
	QTest::addColumn<double>("partner");   // the departure of JB
	QTest::addColumn<double>("departure"); // of T, 0 without it
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T comes before JB", level) << level << 7.60 << false << 1000.0 << 389.0;
		QTest::addRow("level %d, T comes before JB to level 1", level) << level << 6.03 << true << 1000.0 << 408.0;
		QTest::addRow("level %d, JB comes to level 1", level) << level << 6.03 << true << 408.0 << 0.0;
	}
}

void TestSplitJoin::joiningTrainLetsATrainBehindItPassFirst() {
	QFETCH(int, level);
	QFETCH(double, startKm);
	QFETCH(bool, border);
	QFETCH(double, partner);
	QFETCH(double, departure);
	SceneModel scene = splitJoinScene("join", level);
	movePlatformB(scene, 8.50);
	addNodeOnMainTrack(scene, "B0.node.q", startKm);
	addStation(scene, "Q", "B0.node.q", startKm);
	serviceOf(scene, "JB").route = serviceOf(scene, "JC").route = "route0";
	serviceOf(scene, "JB").stops = {splitjoin::stop("A", -1, partner, 0), splitjoin::stop("B", 1300, -1, 30)};
	serviceOf(scene, "JC").stops.front() = splitjoin::stop("Q", -1, 600, 0);
	if (departure > 0)
		scene.services.push_back(
			splitjoin::service("T", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("A", -1, departure, 0), splitjoin::stop("C", 1500, -1, 0)}));
	const CheckedRun checked = runChecked(border ? changeLevelAt(scene, 6.0, 1) : scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_GT(trainOf("JC").earliestActiveTrajectoryIndex, 630);
}

void TestSplitJoin::trainStaysOffTheTrackBehindAJoin_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

// JC stands at B, at 6.35 km, with its rear end 30 m beyond the switch at 6.45 km. The head of T is right at the other end of that switch, on
// B1 at 6.40 km, and its rear end on the main track, where JB comes to JC.
void TestSplitJoin::trainStaysOffTheTrackBehindAJoin() {
	QFETCH(int, level);
	SceneModel scene = twoSwitchScene("join", level, 7.50, 6.35, "routeAE", 0);
	scene.services.pop_back();
	addReversedRoute(scene, "routeCA", "route0");
	addReversedRoute(scene, "routeEA", "routeAE");
	addReversedRoute(scene, "routeEW", "routeWE");
	addNodeOnMainTrack(scene, "B0.node.q", 6.50);
	addStation(scene, "Q", "B0.node.q", 6.50);
	addStation(scene, "S", "B1.node.2", 6.40);
	for (const char* const id : {"JB", "JD"})
		serviceOf(scene, id).route = "routeCA";
	serviceOf(scene, "JB").stops = {splitjoin::stop("C", -1, 400, 0), splitjoin::stop("B", 700, -1, 30)};
	serviceOf(scene, "JC").route = "routeEA";
	serviceOf(scene, "JC").stops = {splitjoin::stop("Q", -1, 500, 0), splitjoin::stop("B", 700, -1, 30)};
	serviceOf(scene, "JD").stops.back() = splitjoin::stop("A", 2600, -1, 0);
	scene.services.push_back(splitjoin::service("T", "routeEW", "SLT_Sprinter", -1.0, {splitjoin::stop("S", -1, 601, 0), splitjoin::stop("W", 2600, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_GT(static_cast<double>(trainOf("T").earliestActiveTrajectoryIndex), trainOf("JC").End_Time);
}

void TestSplitJoin::trainStartsBehindAnotherBelowKilometreZero_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 3, 4})
		QTest::addRow("level %d", level) << level;
}

// The track B1 runs from -10 to -2 km. U is due at S while T runs far ahead.
void TestSplitJoin::trainStartsBehindAnotherBelowKilometreZero() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("split", level);
	scene.rollingStockConnections.clear();
	scene.signallingAreas.front().startKm = -10.0;
	addTrack(scene, "B1", 1.0, {-10.0, -7.5, -2.0}, {2.0, 2.0, 2.0, 2.0});
	addStation(scene, "R", "B1.node.1", -10.0);
	addStation(scene, "S", "B1.node.2", -7.5);
	addStation(scene, "E", "B1.node.3", -2.0);
	SceneRoute route;
	route.id = "routeRE";
	route.blocks = {"0-B1", "1-B1", "2-B1", "3-B1"};
	scene.routes.push_back(route);
	scene.services = {splitjoin::service("T", route.id, "SLT_Sprinter", -1.0, {splitjoin::stop("R", -1, 60, 0), splitjoin::stop("E", 1300, -1, 0)}),
		splitjoin::service("U", route.id, "SLT_Sprinter", -1.0, {splitjoin::stop("S", -1, 270, 0), splitjoin::stop("E", 1300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
	QCOMPARE_GT(trainOf("T").End_Time, 300.0);
	QCOMPARE_LT(trainOf("U").earliestActiveTrajectoryIndex, 280);
}

void TestSplitJoin::trainWaitsAtTheStartOfItsRoute_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("stands");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, T stands at the start", level) << level << true;
		QTest::addRow("level %d, T runs through", level) << level << false;
	}
}

// The route of U starts at S, at 6 km. T stands there until 1000 s, and the rear end of U reaches back over it, or T runs through when U is
// due with its head at S.
void TestSplitJoin::trainWaitsAtTheStartOfItsRoute() {
	QFETCH(int, level);
	QFETCH(bool, stands);
	SceneModel scene = twoSwitchScene("split", level, 7.40, 7.00, "routeAE", stands ? 60 : 412);
	scene.rollingStockConnections.clear();
	scene.services.erase(scene.services.begin(), scene.services.end() - 1);
	SceneRoute fromS;
	fromS.id = "routeSC";
	fromS.blocks = {"3-B0", "4-B0", "5-B0", "6-B0", "7-B0"};
	scene.routes.push_back(fromS);
	addStation(scene, "S", "B0.node.4", 6.0);
	if (stands) {
		std::vector<SceneStop>& stops = scene.services.front().stops;
		stops.insert(stops.begin() + 1, splitjoin::stop("S", 400, 1000, 30));
		addNodeOnMainTrack(scene, "B0.node.q", 6.03);
		addStation(scene, "Q", "B0.node.q", 6.03);
	}
	scene.services.push_back(splitjoin::service("U", fromS.id, "SLT_Sprinter", -1.0,
		{splitjoin::stop(stands ? "Q" : "S", -1, stands ? 999 : 600, 0), splitjoin::stop("C", 2300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::splitStartsWhileATrainWaitsBehindIt_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

// SA comes from C and stands at B, on B1 at 6.40 km, with its rear end on the main track. The route of SB comes over the other switch, at
// 6.65 km, so the section of the two switches begins at another place on it than on the route of T.
void TestSplitJoin::splitStartsWhileATrainWaitsBehindIt() {
	QFETCH(int, level);
	SceneModel scene = twoSwitchScene("split", level, 6.65, 6.40, "routeWC", 0);
	std::find_if(scene.stations.begin(), scene.stations.end(), [](const SceneStation& station) { return station.id == "B"; })->platforms.front().nodeIds = {"B1.node.2"};
	addReversedRoute(scene, "routeCW", "routeWC");
	addReversedRoute(scene, "routeEW", "routeWE");
	serviceOf(scene, "SA").route = serviceOf(scene, "SC").route = "routeCW";
	serviceOf(scene, "SB").route = "routeEW";
	serviceOf(scene, "SA").stops.front() = splitjoin::stop("C", -1, 60, 0);
	for (const char* const id : {"SB", "SC"})
		serviceOf(scene, id).stops.back() = splitjoin::stop("W", 1400, -1, 0);
	scene.services.back() = splitjoin::service("T", "routeCW", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, 100, 0), splitjoin::stop("W", 2300, -1, 0)});
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainAheadOfTheQueueLeavesTheLoop_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("departure"); // of U
	QTest::addColumn<bool>("queue");
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, U stands behind it", level) << level << 400.0 << false;
		QTest::addRow("level %d, U comes behind it", level) << level << 750.0 << false;
		QTest::addRow("level %d, X stands behind U", level) << level << 400.0 << true;
	}
}

// The loop B3 that T takes from 9.80 km leads past V, which waits for T, but not past U behind it, for which T waits. When it is longer
// it leads past both, but not past X, which waits behind U for its own loop B4 from 10.05 km.
void TestSplitJoin::trainAheadOfTheQueueLeavesTheLoop() {
	QFETCH(int, level);
	QFETCH(double, departure);
	QFETCH(bool, queue);
	SceneModel scene = loopScene(level, 9.80, queue ? 10.17 : 10.05, 800);
	addNodeOnMainTrack(scene, "B0.node.r", 9.90);
	addStation(scene, "R", "B0.node.r", 9.90);
	scene.services.push_back(splitjoin::service("V", "routeCA", "SLT_Sprinter", -1.0,
		{splitjoin::stop("C", -1, 300, 0), splitjoin::stop("R", 470, 900, 30), splitjoin::stop("A", 1800, -1, 0)}));
	scene.services.push_back(
		splitjoin::service("U", "routeCA", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, departure, 0), splitjoin::stop("A", 2400, -1, 0)}));
	if (queue) {
		addReversedRoute(scene, "routeAC", "routeCA");
		addLoop(scene, "routeAC", "B4", -2.0, 9.70, 10.05);
		addReversedRoute(scene, "routeCB4", "routeAC");
		scene.services.push_back(splitjoin::service("X", "routeCB4", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, 500, 0), splitjoin::stop("A", 2400, -1, 0)}));
	}
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainWaitsForTheRearEndOverTheSwitch_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

// The loop B4, from 9.90 to 10.21 km, is too short for V, which waits there for U: the rear end of U is still over the first switch. U
// waits behind T, and V still stands over the other switch, right ahead of T, which therefore has to stay.
void TestSplitJoin::trainWaitsForTheRearEndOverTheSwitch() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("split", level);
	scene.rollingStockConnections.clear();
	addReversedRoute(scene, "routeCA", "route0");
	addReversedRoute(scene, "routeAC", "routeCA");
	addLoop(scene, "routeAC", "B4", -2.0, 9.90, 10.21);
	addReversedRoute(scene, "routeCB4", "routeAC");
	addNodeOnMainTrack(scene, "B0.node.r", 10.207);
	addStation(scene, "R", "B0.node.r", 10.207);
	scene.compositions.push_back({"SLT_x2", {"SLT_Sprinter", "SLT_Sprinter"}});
	scene.compositions.push_back({"SLT_x4", {"SLT_Sprinter", "SLT_Sprinter", "SLT_Sprinter", "SLT_Sprinter"}});
	scene.services = {splitjoin::service("T", "route0", "SLT_x2", -1.0,
						  {splitjoin::stop("A", -1, 60, 0), splitjoin::stop("R", 500, 1500, 30), splitjoin::stop("C", 2300, -1, 0)}),
		splitjoin::service("U", "route0", "SLT_x2", -1.0, {splitjoin::stop("A", -1, 500, 0), splitjoin::stop("C", 2300, -1, 0)}),
		splitjoin::service("V", "routeCB4", "SLT_x4", -1.0, {splitjoin::stop("C", -1, 300, 0), splitjoin::stop("A", 2300, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.overlap.empty(), problemsText(checked).c_str());
	const Train& train = trainOf("T");
	QCOMPARE_LT(train.instant_spatial_position[2300], train.instant_spatial_position[1490] + 5.0);
}

void TestSplitJoin::trainThatRunsLeavesTheLoopOnlyWhenItIsFree_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("fromKm");
	QTest::addColumn<double>("toKm");
	QTest::addColumn<double>("departure"); // of T from P, when it waits for U
	QTest::addColumn<double>("first");	   // the departure of V
	QTest::addColumn<double>("second");	   // of U
	for (const int level : {3, 4}) {
		QTest::addRow("level %d, a short loop", level) << level << 9.13 << 10.05 << 700.0 << 556.0 << 710.0;
		QTest::addRow("level %d, a long loop", level) << level << 9.20 << 11.90 << 520.0 << 500.0 << 557.0;
	}
}

void TestSplitJoin::trainThatRunsLeavesTheLoopOnlyWhenItIsFree() {
	QFETCH(int, level);
	QFETCH(double, fromKm);
	QFETCH(double, toKm);
	QFETCH(double, departure);
	QFETCH(double, first);
	QFETCH(double, second);
	SceneModel scene = loopScene(level, fromKm, toKm, departure);
	for (const auto& [id, leaves] : std::vector<std::pair<const char*, double>>{{"U", second}, {"V", first}})
		scene.services.insert(scene.services.begin(),
			splitjoin::service(id, "routeCA", "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, leaves, 0), splitjoin::stop("A", 2400, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainStopsAtAnOccupiedSwitch_data() {
	QTest::addColumn<int>("level");
	for (const int level : {3, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainStopsAtAnOccupiedSwitch() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	addMergeBeforeB(scene);
	scene.trainUnits[0].physical.max_deceleration_ms2 = 0.8;
	// Over a top 15 m before the switch no braking plan ends exactly at the switch, and T2 brakes with full force.
	addNodeOnMainTrack(scene, "B0.node.top", 8.035);
	for (SceneArc& arc : scene.arcs)
		if (arc.fromNodeId == "B0.node.switch" && arc.toNodeId == "B0.node.top")
			arc.gradientPercent = 0.03;
		else if (arc.fromNodeId == "B0.node.top")
			arc.gradientPercent = -0.03;
	addRouteBA(scene);
	SceneRoute through = scene.routes.back();
	through.id = "routeCA";
	through.blocks.insert(through.blocks.begin(), {"7-B0", "6-B0", "5-B0"});
	scene.routes.push_back(through);
	scene.rollingStockConnections.clear();
	scene.services = {
		splitjoin::service("T1", "routeMergeB", "SLT_Sprinter", -1.0, {splitjoin::stop("D", -1, 20, 0), splitjoin::stop("B", 500, -1, 700)}),
		splitjoin::service("T2", through.id, "SLT_Sprinter", -1.0, {splitjoin::stop("C", -1, 200, 0), splitjoin::stop("A", 1400, -1, 0)})};
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	// The switch is at 8.02 km, which is 7980 m from the start of the route of T2.
	const double head = trainOf("T2").instant_spatial_position[static_cast<std::size_t>(trainOf("T1").End_Time) - 1];
	QVERIFY2(head > 7979.0 && head <= 7980.0, std::to_string(head).c_str());
	const std::string unfinished = unfinishedTrains({});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::trainThatLeavesKeepsTheSectionOfAnotherOccupied_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 1, 2, 5})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::trainThatLeavesKeepsTheSectionOfAnotherOccupied() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	cancel(scene, "JD", 900);
	scene.services.push_back(
		splitjoin::service("X", "route0", "SLT_Sprinter", -1.0, {splitjoin::stop("B", -1, 900, 30), splitjoin::stop("C", 1300, -1, 0)}));
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	// JB leaves the network first, and X starts behind neither.
	QCOMPARE_GT(trainOf("JC").End_Time, trainOf("JB").End_Time);
	QCOMPARE_GT(static_cast<double>(trainOf("X").earliestActiveTrajectoryIndex), trainOf("JC").End_Time);
	const std::string unfinished = unfinishedTrains({"JD"});
	QVERIFY2(unfinished.empty(), unfinished.c_str());
}

void TestSplitJoin::refusesJoinsWithoutCommonTrack() {
	// JC starts at station Q at 6 km, so its route does not reach back behind JB when JB is 1990 m long.
	const auto shortRoute = [](double frontMetres) {
		SceneModel scene = splitJoinScene("join", 0);
		shortenRoutes(scene, frontMetres, {});
		serviceOf(scene, "JB").composition = "Long_x1";
		serviceOf(scene, "JD").composition = "Long_SLT";
		SceneStation q;
		q.id = q.name = "Q";
		q.hasPosition = true;
		q.positionKm = 6.0;
		q.platforms = {{"Q.platform.1", {"B0.node.4"}}};
		scene.stations.push_back(q);
		SceneRoute fromQ;
		fromQ.id = "routeQB";
		fromQ.blocks = {"3-B0"};
		scene.routes.push_back(fromQ);
		SceneService& closing = serviceOf(scene, "JC");
		closing.route = fromQ.id;
		closing.stops.front() = splitjoin::stop("Q", -1, 420, 0);
		return scene;
	};
	QVERIFY(hasError(build(shortRoute(1990.0)), "scene.native.connection.join_track"));
	QVERIFY(!hasError(build(shortRoute(1800.0)), "scene.native.connection.join_track"));
	// JC comes from a track B1 that meets B0 at a switch 20 m before B: JB stands 70 m long behind the platform on B0, where JC
	// never runs.
	SceneModel merge = splitJoinScene("join", 0);
	addMergeBeforeB(merge);
	for (const char* id : {"JB", "JC", "JD"}) {
		SceneService& service = serviceOf(merge, id);
		service.route = std::string(id) == "JC" ? "routeMergeB" : std::string(id) == "JB" ? "routeCB"
																						  : "route1";
	}
	serviceOf(merge, "JB").stops = {splitjoin::stop("C", -1, 120, 0), splitjoin::stop("B", 340, -1, 30)};
	serviceOf(merge, "JC").stops = {splitjoin::stop("D", -1, 420, 0), splitjoin::stop("B", 1080, -1, 30)};
	serviceOf(merge, "JD").stops = {splitjoin::stop("B", -1, 1500, 30), splitjoin::stop("A", 1900, -1, 0)};
	const std::vector<SceneDiagnostic> diagnostics = build(merge);
	std::string codes;
	for (const SceneDiagnostic& diagnostic : diagnostics)
		if (diagnostic.severity == SceneSeverity::Error)
			codes += diagnostic.code + " ";
	QVERIFY2(hasError(diagnostics, "scene.native.connection.join_track"), codes.c_str());
	QVERIFY(std::any_of(diagnostics.begin(), diagnostics.end(), [](const SceneDiagnostic& diagnostic) {
		return diagnostic.code == "scene.native.connection.join_track" && diagnostic.message.find("same track") != std::string::npos;
	}));
}

void TestSplitJoin::refusesReversedJoinsOnDifferentTracks() {
	// B gets a platform edge on track B2, parallel to B0 from 8 km to 16 km with arcs and blocks at the same places. JB comes from C on
	// B0 and JC from E on B2, both against the direction of their tracks, and JD leaves for A.
	SceneModel scene = splitJoinScene("join", 0);
	scene.tracks.push_back({"B2"});
	for (int index = 0; index < 5; ++index) {
		scene.nodes.push_back({"B2.node." + std::to_string(index + 1), "B2", 8.0 + 2.0 * index, 2.0});
		if (index == 0)
			continue;
		SceneArc arc = scene.arcs.front();
		arc.id = "B2.arc." + std::to_string(index);
		arc.trackId = "B2";
		arc.fromNodeId = "B2.node." + std::to_string(index);
		arc.toNodeId = "B2.node." + std::to_string(index + 1);
		scene.arcs.push_back(arc);
		scene.blocks.push_back({std::to_string(index - 1) + "-B2", "B2", 2.0});
	}
	SceneStation e;
	e.id = e.name = "E";
	e.hasPosition = true;
	e.positionKm = 16.0;
	e.platforms = {{"E.platform.1", {"B2.node.5"}}};
	scene.stations.push_back(e);
	for (SceneStation& station : scene.stations)
		if (station.id == "B")
			station.platforms.front().nodeIds.push_back("B2.node.1");
	SceneRoute fromC;
	fromC.id = "routeCB";
	fromC.blocks = {"7-B0", "6-B0", "5-B0", "4-B0"};
	SceneRoute fromE;
	fromE.id = "routeEB";
	fromE.blocks = {"3-B2", "2-B2", "1-B2", "0-B2"};
	scene.routes.push_back(fromC);
	scene.routes.push_back(fromE);
	SceneService& first = serviceOf(scene, "JB");
	first.route = fromC.id;
	first.stops.front() = splitjoin::stop("C", -1, 120, 0);
	SceneService& closing = serviceOf(scene, "JC");
	closing.route = fromE.id;
	closing.stops.front() = splitjoin::stop("E", -1, 420, 0);
	SceneService& joined = serviceOf(scene, "JD");
	joined.route = "route1";
	joined.stops.back() = splitjoin::stop("A", 1900, -1, 0);
	const std::vector<SceneDiagnostic> diagnostics = build(scene);
	std::string codes;
	for (const SceneDiagnostic& diagnostic : diagnostics)
		if (diagnostic.severity == SceneSeverity::Error)
			codes += diagnostic.code + " ";
	QVERIFY2(std::any_of(diagnostics.begin(), diagnostics.end(),
				 [](const SceneDiagnostic& diagnostic) {
					 return diagnostic.code == "scene.native.connection.join_track" && diagnostic.severity == SceneSeverity::Error
						 && diagnostic.message.find("same track as train JB-1") != std::string::npos;
				 }),
		codes.c_str());
}

void TestSplitJoin::shortTurnIntoAJoinKeepsItsStand_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 4})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::shortTurnIntoAJoinKeepsItsStand() {
	QFETCH(int, level);
	SceneModel scene = splitJoinScene("join", level);
	// Stations Q at 4 km and P at 6 km, with platforms that hold a unit.
	const std::tuple<const char*, const char*, double> added[] = {{"Q", "B0.node.3", 4.0}, {"P", "B0.node.4", 6.0}};
	for (const auto& [id, node, km] : added) {
		SceneStation station;
		station.id = station.name = id;
		station.hasPosition = true;
		station.positionKm = km;
		station.platforms = {{std::string(id) + ".platform.1", {node}}};
		station.platforms.front().hasLength = true;
		station.platforms.front().lengthM = 200.0;
		scene.stations.push_back(station);
	}
	SceneRoute back;
	back.id = "routePA";
	back.blocks = {"2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(back);
	serviceOf(scene, "JC").stops = {splitjoin::stop("A", -1, 500, 0), splitjoin::stop("Q", 600, 700, 30), splitjoin::stop("B", 1080, -1, 30)};
	scene.services.push_back(splitjoin::service("X", "routePA", "SLT_Sprinter", -1.0,
		{splitjoin::stop("P", -1, 450, 0), splitjoin::stop("Q", 520, 560, 30), splitjoin::stop("A", 800, -1, 0)}));
	// At 450 s JB stands at B, from about 393 s, and JC, which has not entered, has its short call behind it.
	SceneMeasure turn;
	turn.id = "turn-X";
	turn.type = MeasureType::ShortTurn;
	turn.serviceId = "X";
	turn.timeSeconds = 450.0;
	turn.fromStationId = "Q";
	turn.hasOccurrence = true;
	turn.returnServiceId = "JC";
	scene.scenarios.front().measures.push_back(turn);
	const CheckedRun checked = runChecked(scene);
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{2});
	const RollingStockHandover& join = run.handovers.front();
	QVERIFY(join.state == RollingStockHandover::State::Done);
	QVERIFY(run.handovers.back().state == RollingStockHandover::State::Done);
	const Train& first = trainOf("JB");
	const Train& closing = trainOf("JC");
	QCOMPARE(trainOf("X").runEndStop, 1);
	QCOMPARE(closing.runStartStop, 1);
	QCOMPARE(closing.joinPartner, indexOf("JB"));
	QCOMPARE(closing.shortCallStop, 2);
	const auto before = static_cast<std::size_t>(join.step - 1);
	const double stood = first.instant_spatial_position[before] - first.train_length - closing.instant_spatial_position[before];
	QVERIFY2(stood >= kJoinGapM && stood < kJoinGapM + kAtStopM, std::to_string(stood).c_str());
}

void TestSplitJoin::splitEntersAllPartsOrNone() {
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.exportDetailedTrajectories = false;
	const SceneModel scene = splitJoinScene("split", 0);
	std::ostringstream sink;
	std::streambuf* const saved = std::cout.rdbuf(sink.rdbuf());
	SimulationRun run;
	const bool built = !hasErrors(buildInfrastructureAndSignallingFromScene(run, scene)) && !hasErrors(buildOperationsFromScene(run, scene, "baseline"));
	std::cout.rdbuf(saved);
	QVERIFY(built);
	run.settings = initial_variables;
	const auto serviceIndex = [&run](const char* id) {
		return static_cast<std::size_t>(
			std::find_if(run.trains.begin(), run.trains.end(), [id](const Train& train) { return train.serviceId == id; }) - run.trains.begin());
	};
	QCOMPARE(run.trains.size(), std::size_t{3});
	const Train& arriving = run.trains[serviceIndex("SA")];
	const Train& front = run.trains[serviceIndex("SB")];
	const std::size_t rearIndex = serviceIndex("SC");
	const Train& rear = run.trains[rearIndex];
	// The single-track rule keeps SC out; without a single-track zone in the fixture nothing else sets or clears it. SA stands at B
	// from about 331 s, ready to split once it has dwelt there.
	run.infra.singleTrackKeptOut.assign(run.trains.size(), 0);
	run.infra.singleTrackKeptOut[rearIndex] = 1;
	TrainMovementOrder order(run);
	std::cout.rdbuf(sink.rdbuf());
	for (int t = 0; t < 600; ++t)
		runSimulationStep(run, t, order);
	std::cout.rdbuf(saved);
	const RollingStockHandover& split = run.handovers.front();
	const std::list<std::string> occupied = run.blocksOccupied;
	const double entry = front.departure_time;
	QCOMPARE_GT(entry, 600.0);
	applyRollingStockHandovers(run, 600);
	QVERIFY(split.state == RollingStockHandover::State::Pending);
	QVERIFY(!front.CanEnter);
	QVERIFY(!rear.CanEnter);
	QCOMPARE(front.counter2, 0);
	QCOMPARE(front.departure_time, entry);
	QVERIFY(run.blocksOccupied == occupied);
	QVERIFY(arriving.CanEnter && !arriving.OutOfSimulation && arriving.StoppedForServiceStop);
	run.infra.singleTrackKeptOut[rearIndex] = 0;
	std::cout.rdbuf(sink.rdbuf());
	applyRollingStockHandovers(run, 600);
	std::cout.rdbuf(saved);
	QVERIFY(split.state == RollingStockHandover::State::Done);
	QCOMPARE(split.step, 600);
	QVERIFY(front.CanEnter && rear.CanEnter);
	QVERIFY(arriving.OutOfSimulation);
}

QTEST_GUILESS_MAIN(TestSplitJoin)
#include "test_splitjoin.moc"
