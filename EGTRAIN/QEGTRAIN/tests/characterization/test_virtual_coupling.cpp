// Virtual coupling (signalling level 4) on the line fixture.
//
//   test_virtual_coupling --fixture DIR [--trace] [--trace-level N [--leader KMH] [--stop-at-b] [--both-stop-at-b] [--split]
//                         [--coupling-distance M] [--coupling-services A,B]]
//
// A slow leader runs ahead of a faster follower on the one route of the fixture, without stops. At level 4 the follower has to
// catch up, couple, follow the leader at a bounded gap and never come closer to its tail than the safety margin. At level 3 the
// same scenario is the control: fixed blocks never put a train in following mode. The checks cover the cruise of the leader, up to
// the step in which it starts to brake for the end of the route. With --trace the run prints one line per step of the follower;
// --trace-level N prints it for level N, and --leader sets the speed limit of the leader in km/h. --stop-at-b makes the leader stop
// at B, --both-stop-at-b makes the follower stop there too, and --split puts the follower on a route that leaves the route of the
// leader at B. --coupling-distance M sets virtual_coupling_distance_m and --coupling-services A,B sets virtual_coupling_services of
// the traced run. --gradient G KM gives B0 a fall at G (rise per length) up to KM and a rise at G after it, and --follower-limit KMH
// limits the speed of the follower.

#include "app/DispatchController.h"
#include "scene/SceneModel.h"
#include "simulation/InitialParameters.h"
#include "simulation/Infrastructure.h"
#include "simulation/RollingStock.h"
#include "simulation/Signalling.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"
#include "VirtualCouplingInvariants.h"
#ifdef signals
#undef signals
#endif

#include <QCoreApplication>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kFixtureLengthKm = 16.0;
// The speed limits of the leader in km/h. The follower runs at the 36.1 m/s of the train unit. A leader at 43.2 km/h (12 m/s) is
// slow enough for the follower to couple while both cruise; the follower couples while both run at 72 km/h (20 m/s) as well.
constexpr double kSlowLeaderKmh = 43.2;
constexpr double kFastLeaderKmh = 72.0;
// The leader has started to brake for the end of the route when its speed is under this share of its cruising speed.
constexpr double kLeaderBrakingShare = 0.999;
// A leader at 108 km/h (30 m/s) leads a follower that has matched its speed by about the 30 m of the default coupling distance, so
// the follower does not couple while both run; a coupling distance of 60 m lets it couple (docs/guides/signalling-levels.md).
constexpr double kWindowLeaderKmh = 108.0;
constexpr double kWideCouplingDistance = 60.0;
// The follower keeps its braking distance to the point where the leader would stop, so it closes the last metres to a leader at
// 108 km/h slowly and couples about a minute before the leader brakes for the end of the route.
constexpr int kWideSettledSteps = 50;
// A coupled follower may differ in speed from the leader by this much, for the few steps after the reported authority jumps to the
// start of the next section.
constexpr double kFollowingSpeedTolerance = 5.0;
// Speed difference of a follower that has cruised behind the leader for a long time. A follower that brakes and accelerates
// around the leader's speed stays within this.
constexpr double kSettledSpeedTolerance = 1.5;
constexpr int kSettledSteps = 100;
// The gap between the tail of the leader and the head of the follower stays under this while they cruise.
constexpr double kMaximumCruiseGap = 150.0;

struct Step {
	double leaderPosition = 0.0;
	double leaderSpeed = 0.0;
	double position = 0.0;
	double speed = 0.0;
	bool following = false;
	bool coupling = false;
	bool unintentional = false;
	std::string leading;
};

struct Outcome {
	std::vector<std::string> problems;
	std::vector<Step> steps; // Indexed by step; only steps in which both trains run are meaningful.
	int bothFirst = 0;
	int bothLast = -1;
	double leaderLength = 0.0;
	double leaderCruise = 0.0; // Highest speed of the leader.
	int cruiseLast = -1;	   // Last step before the leader brakes for the end of the route.
	// The settings of the run: the speed difference and the distance to the authority within which a train couples, and the
	// distance of the authority that a leader reports behind its tail (m).
	double couplingSpeedDifference = 0.0;
	double couplingDistance = 0.0;
	double authorityMargin = 0.0;
	// The safety margin of the run and the braking decelerations of the leader and the follower (m/s2).
	SafetyMarginRule safetyMargin;
	double leaderDeceleration = 0.0;
	double followerDeceleration = 0.0;
	// With the dynamic margin, the parts of the margin that applied in every step in which both trains run (Train::safetyMarginParts).
	std::vector<SafetyMarginParts> dynamicMargins;
	int couplings = 0; // The number of virtual coupling notices that say that the follower coupled.
	// The positions and speeds of the leader and the follower in every step, as the run left them.
	std::vector<double> leaderPositions;
	std::vector<double> leaderSpeeds;
	std::vector<double> positions;
	std::vector<double> speeds;
};

// What differs between the scenarios besides the level and the speed of the leader.
struct Variant {
	bool leaderStopsAtB = false;   // The leader keeps its stop at B, 8 km from the start.
	bool followerStopsAtB = false; // The follower keeps its stop at B too; otherwise it never stops there.
	bool split = false;			   // The follower runs on a route that leaves the route of the leader at B.
	double leaderLengthM = 0.0;	   // When above 0, the length of the leader in m; the unit of the fixture otherwise.
	// virtual_coupling_distance_m and virtual_coupling_services of the scene.
	double couplingDistanceM = kDefaultVirtualCouplingDistanceM;
	std::vector<std::string> couplingServices;
	double couplingSpeedToleranceMs = kDefaultVirtualCouplingSpeedToleranceMs; ///< virtual_coupling_speed_tolerance_ms of the scene.
	// safety_margin_kind, safety_margin_time_gap_seconds and safety_margin_delay_seconds of the scene.
	std::string safetyMarginKind = kDefaultSafetyMarginKind;
	double timeGapSeconds = kDefaultSafetyMarginTimeGapSeconds;
	double delaySeconds = kDefaultSafetyMarginDelaySeconds;
	// safety_margin_communication_delay_seconds, safety_margin_control_delay_seconds, safety_margin_odometer_error_m and
	// safety_margin_odometer_error_share of the scene.
	double communicationDelaySeconds = kDefaultSafetyMarginCommunicationDelaySeconds;
	double controlDelaySeconds = kDefaultSafetyMarginControlDelaySeconds;
	double odometerErrorM = kDefaultSafetyMarginOdometerErrorM;
	double odometerErrorShare = kDefaultSafetyMarginOdometerErrorShare;
	double emergencyDecelerationMs2 = 0.0;	  // When above 0, the emergency deceleration of both trains; the default otherwise.
	double followerControlDelaySeconds = 0.0; // When above 0, the control delay of the follower; that of the scene otherwise.
	double followerDecelerationMs2 = 0.0;	  // When above 0, the braking deceleration of the follower; that of the unit otherwise.
	// A breakdown holds the leader to kSlowedLeaderKmh from kSlowedFromSeconds to kSlowedToSeconds, so that it slows down and
	// speeds up again with the follower coupled.
	bool leaderSlowed = false;
	// When at or above 0, a breakdown stops the leader from leaderHeldFromSeconds to leaderHeldToSeconds.
	double leaderHeldFromSeconds = -1.0;
	double leaderHeldToSeconds = -1.0;
	double followerLimitKmh = 0.0; // When above 0, the follower runs at no more than this speed in km/h.
	// When not 0, B0 falls at this gradient (rise per length) up to gradientBreakKm and rises at it after that point, which has to
	// be a node of B0.
	double gradient = 0.0;
	double gradientBreakKm = 4.0;
	std::function<void(SceneModel&)> change; // Further changes, made last. The level of the run is that of the whole line before them.
};

// The breakdown of Variant::leaderSlowed, as in the characterization case vc-breakdown-slow-level-4.
constexpr double kSlowedLeaderKmh = 40.0;
constexpr double kSlowedFromSeconds = 420.0;
constexpr double kSlowedToSeconds = 600.0;

// Position of B and of the split in m: the end of the last section that the two routes share.
constexpr double kSplitPosition = 8000.0;

// Adds the track B1 that runs next to B0 from B to the end of the line, and the route routeSplit that follows B0 up to B and then B1.
void addSplitRoute(SceneModel& scene) {
	scene.tracks.push_back({"B1"});
	for (int index = 1; index <= 5; ++index) {
		const std::string node = "B1.node." + std::to_string(index);
		scene.nodes.push_back({node, "B1", kSplitPosition / 1000.0 + 2.0 * (index - 1), 1.0});
		if (index < 5) {
			SceneArc arc;
			arc.id = "B1.arc.10" + std::to_string(index - 1);
			arc.trackId = "B1";
			arc.fromNodeId = node;
			arc.toNodeId = "B1.node." + std::to_string(index + 1);
			arc.curvatureRadiusM = 10000.0;
			arc.speedLimitMs = 36.111111111111;
			scene.arcs.push_back(arc);
			scene.blocks.push_back({std::to_string(index - 1) + "-B1", "B1", 2.0});
		}
	}
	scene.connections.push_back({"connection.split", "B0.node.5", "B1.node.1", false, 0.0});
	SceneRoute route;
	route.id = "routeSplit";
	route.blocks = {"0-B0", "1-B0", "2-B0", "3-B0", "0-B1", "1-B1", "2-B1", "3-B1"};
	scene.routes.push_back(route);
}

// Lays B0 again with blocks that end at blockEnds (km), and a node at each end and at B. The routes over the whole line get all blocks,
// and routeAB those up to B.
void layBlocks(SceneModel& scene, const std::vector<double>& blockEnds) {
	const SceneArc pattern = scene.arcs.front();
	std::vector<double> places = blockEnds;
	places.insert(places.end(), {0.0, kSplitPosition / 1000.0});
	std::sort(places.begin(), places.end());
	places.erase(std::unique(places.begin(), places.end()), places.end());
	scene.nodes.clear();
	scene.arcs.clear();
	scene.blocks.clear();
	std::vector<std::string> blocks;
	std::vector<std::string> blocksToB;
	for (std::size_t index = 0; index < places.size(); ++index) {
		scene.nodes.push_back({"B0.node." + std::to_string(index + 1), "B0", places[index], 0.0});
		for (SceneStation& station : scene.stations)
			if (station.positionKm == places[index])
				station.platforms.front().nodeIds = {scene.nodes.back().id};
		if (index == 0)
			continue;
		SceneArc arc = pattern;
		arc.id = "B0.arc." + std::to_string(99 + index);
		arc.fromNodeId = scene.nodes[index - 1].id;
		arc.toNodeId = scene.nodes[index].id;
		scene.arcs.push_back(arc);
	}
	double start = 0.0;
	for (const double end : blockEnds) {
		blocks.push_back(std::to_string(blocks.size()) + "-B0");
		scene.blocks.push_back({blocks.back(), "B0", end - start});
		if (start < kSplitPosition / 1000.0)
			blocksToB.push_back(blocks.back());
		start = end;
	}
	for (SceneRoute& route : scene.routes) {
		route.blocks = route.id == "routeAB" ? blocksToB : blocks;
		if (route.id == "route1")
			std::reverse(route.blocks.begin(), route.blocks.end());
	}
}

// Gives the line another level from atKm on.
void changeLevelAt(SceneModel& scene, double atKm, int level) {
	SceneSignallingArea beyond = scene.signallingAreas.front();
	scene.signallingAreas.front().endKm = atKm;
	beyond.id = "area.beyond";
	beyond.startKm = atKm;
	beyond.level = level;
	scene.signallingAreas.push_back(beyond);
}

// Runs the leader F1 (limited to leaderLimitKmh) and the follower F2 at one level; the trains have no stop at B unless variant says so.
Outcome runScenario(const std::string& fixture, int level, double leaderLimitKmh, const Variant& variant = {}) {
	Outcome outcome;
	SceneLoadResult loaded = loadScene(fixture);
	if (hasErrors(loaded.diagnostics)) {
		for (const SceneDiagnostic& diagnostic : loaded.diagnostics)
			outcome.problems.push_back(toDisplayText(diagnostic));
		return outcome;
	}
	if (variant.emergencyDecelerationMs2 > 0.0)
		loaded.scene.trainUnits.front().physical.emergency_deceleration_ms2 = variant.emergencyDecelerationMs2;
	const bool ownFollowerUnit = variant.followerDecelerationMs2 > 0.0 || variant.followerControlDelaySeconds > 0.0;
	if (ownFollowerUnit) {
		SceneTrainUnit unit = loaded.scene.trainUnits.front();
		unit.id = "followerUnit";
		if (variant.followerDecelerationMs2 > 0.0) {
			unit.physical.max_deceleration_ms2 = variant.followerDecelerationMs2;
			if (variant.emergencyDecelerationMs2 > 0.0)
				unit.physical.emergency_deceleration_ms2 = std::max(variant.emergencyDecelerationMs2, variant.followerDecelerationMs2);
		}
		if (variant.followerControlDelaySeconds > 0.0)
			unit.physical.control_delay_seconds = variant.followerControlDelaySeconds;
		loaded.scene.trainUnits.push_back(unit);
		loaded.scene.compositions.push_back({"followerComposition", {"followerUnit"}});
	}
	if (variant.leaderLengthM > 0.0) {
		SceneTrainUnit shortUnit = loaded.scene.trainUnits.front();
		shortUnit.id = "shortUnit";
		shortUnit.physical.length_m = variant.leaderLengthM;
		loaded.scene.trainUnits.push_back(shortUnit);
		loaded.scene.compositions.push_back({"shortComposition", {"shortUnit"}});
	}
	for (SceneService& service : loaded.scene.services) {
		if (service.id != "F1" && service.id != "F2")
			continue;
		if (variant.leaderLengthM > 0.0 && service.id == "F1")
			service.composition = "shortComposition";
		if (ownFollowerUnit && service.id == "F2")
			service.composition = "followerComposition";
		const bool keepB = service.id == "F1" ? variant.leaderStopsAtB : variant.followerStopsAtB;
		const bool dropC = variant.split && service.id == "F2";
		service.stops.erase(std::remove_if(service.stops.begin(), service.stops.end(), [&](const SceneStop& stop) {
			return (stop.stationId == "B" && !keepB) || (stop.stationId == "C" && dropC);
		}),
			service.stops.end());
		if (variant.split && service.id == "F2")
			service.route = "routeSplit";
		// Ample time, so that the timetable never makes a train wait.
		for (SceneStop& stop : service.stops)
			if (stop.hasPlannedArrival && stop.stationId != "B")
				stop.plannedArrivalSeconds += 600.0;
		if (service.id == "F1") {
			service.hasMaximumSpeed = true;
			service.maximumSpeedKmh = leaderLimitKmh;
		}
		if (service.id == "F2" && variant.followerLimitKmh > 0.0) {
			service.hasMaximumSpeed = true;
			service.maximumSpeedKmh = variant.followerLimitKmh;
		}
	}
	if (variant.split)
		addSplitRoute(loaded.scene);
	if (variant.gradient != 0.0)
		for (SceneArc& arc : loaded.scene.arcs) {
			const auto from = std::find_if(loaded.scene.nodes.begin(), loaded.scene.nodes.end(), [&](const SceneNode& node) {
				return node.id == arc.fromNodeId;
			});
			if (arc.trackId == "B0" && from != loaded.scene.nodes.end())
				arc.gradientPercent = from->xKm < variant.gradientBreakKm ? -variant.gradient : variant.gradient;
		}
	loaded.scene.settings.virtualCouplingDistanceM = variant.couplingDistanceM;
	loaded.scene.settings.virtualCouplingServices = variant.couplingServices;
	loaded.scene.settings.virtualCouplingSpeedToleranceMs = variant.couplingSpeedToleranceMs;
	loaded.scene.settings.safetyMarginKind = variant.safetyMarginKind;
	loaded.scene.settings.safetyMarginTimeGapSeconds = variant.timeGapSeconds;
	loaded.scene.settings.safetyMarginDelaySeconds = variant.delaySeconds;
	loaded.scene.settings.safetyMarginCommunicationDelaySeconds = variant.communicationDelaySeconds;
	loaded.scene.settings.safetyMarginControlDelaySeconds = variant.controlDelaySeconds;
	loaded.scene.settings.safetyMarginOdometerErrorM = variant.odometerErrorM;
	loaded.scene.settings.safetyMarginOdometerErrorShare = variant.odometerErrorShare;
	if (variant.leaderSlowed) {
		SceneIncident slow{"slow-f1", IncidentType::TrainBreakdown, "F1", kSlowedFromSeconds, kSlowedToSeconds};
		slow.hasReducedSpeed = true;
		slow.reducedSpeedKmh = kSlowedLeaderKmh;
		loaded.scene.scenarios[0].incidents.push_back(slow);
	}
	if (variant.leaderHeldFromSeconds >= 0.0)
		loaded.scene.scenarios[0].incidents.push_back(
			{"hold-f1", IncidentType::TrainBreakdown, "F1", variant.leaderHeldFromSeconds, variant.leaderHeldToSeconds});
	SceneSignallingArea area;
	area.id = "area.all";
	area.startKm = 0.0;
	area.endKm = kFixtureLengthKm;
	area.level = level;
	loaded.scene.signallingAreas = {area};
	if (variant.change)
		variant.change(loaded.scene);
	SceneRunSelection selection;
	selection.insert({"F1", 1});
	selection.insert({"F2", 1});

	QTemporaryDir outputDir;
	if (!outputDir.isValid()) {
		outcome.problems.push_back("cannot create a temporary output directory");
		return outcome;
	}
	initial_variables.GUI = 0;
	initial_variables.OutputMainFolder = outputDir.path().toStdString();
	initial_variables.InputMainFolder.clear();

	std::ostringstream sink;
	std::streambuf* saved = std::cout.rdbuf(sink.rdbuf());
	const std::vector<SceneDiagnostic> diagnostics = simulation.prepareScene(loaded.scene, "baseline", selection);
	if (hasErrors(diagnostics)) {
		std::cout.rdbuf(saved);
		for (const SceneDiagnostic& diagnostic : diagnostics)
			outcome.problems.push_back(toDisplayText(diagnostic));
		return outcome;
	}
	outcome.steps.resize(static_cast<std::size_t>(initial_variables.times));
	simulation.setSnapshotsEnabled(true);
	VirtualCouplingInvariants invariants;
	const auto connection = QObject::connect(&simulation, &DispatchController::snapshotAvailable, [&] {
		const auto snapshot = simulation.takeSimulationSnapshot();
		if (!snapshot)
			return;
		const int step = snapshot->timestep;
		invariants.check(simulation.run(), step);
		if (simulation.run().numTrains != 2)
			return;
		const Train& leader = simulation.run().trains[0];
		const Train& follower = simulation.run().trains[1];
		Step& recorded = outcome.steps[static_cast<std::size_t>(step)];
		recorded.leaderPosition = leader.instant_spatial_position[step];
		recorded.leaderSpeed = leader.instant_train_speed[step];
		recorded.position = follower.instant_spatial_position[step];
		recorded.speed = follower.instant_train_speed[step];
		recorded.following = follower.IsTrainInFollowingMode;
		recorded.coupling = follower.IsTrainCoupling;
		recorded.unintentional = follower.IsInUnintentionalDecoupling;
		recorded.leading = follower.LeadingTrainInFollowingMode;
	});
	if (timestep == 1.0)
		simulation.runSimulation();
	QObject::disconnect(connection);
	std::cout.rdbuf(saved);
	invariants.finish(simulation.run());
	for (const std::string& problem : invariants.problems())
		outcome.problems.push_back("invariant: " + problem);
	if (timestep != 1.0) {
		outcome.problems.push_back("the test indexes trajectories by whole seconds; timestep is " + std::to_string(timestep));
		return outcome;
	}
	if (simulation.run().numTrains != 2) {
		outcome.problems.push_back("expected 2 trains, got " + std::to_string(simulation.run().numTrains));
		return outcome;
	}
	const Train& leader = simulation.run().trains[0];
	const Train& follower = simulation.run().trains[1];
	if (leader.trainDescription != "F1-1" || follower.trainDescription != "F2-1") {
		outcome.problems.push_back("the trains of the run are " + leader.trainDescription + " and " + follower.trainDescription);
		return outcome;
	}
	outcome.leaderLength = leader.train_length;
	outcome.couplingSpeedDifference = simulation.run().settings.virtualCouplingSpeedToleranceMs;
	outcome.couplingDistance = simulation.run().settings.virtualCouplingDistanceM;
	outcome.authorityMargin = simulation.run().settings.endOfAuthorityMarginM;
	outcome.safetyMargin = simulation.run().settings.safetyMargin;
	outcome.leaderDeceleration = leader.max_train_decelaration;
	outcome.followerDeceleration = follower.max_train_decelaration;
	outcome.leaderPositions = leader.instant_spatial_position;
	outcome.leaderSpeeds = leader.instant_train_speed;
	outcome.positions = follower.instant_spatial_position;
	outcome.speeds = follower.instant_train_speed;
	const auto lastStep = [](const Train& train) {
		const int available = static_cast<int>(std::min(train.instant_spatial_position.size(), train.instant_train_speed.size()));
		return std::min(train.End_Time, available - 1);
	};
	const auto firstStep = [](const Train& train) {
		return std::max(static_cast<int>(train.departure_time), train.earliestActiveTrajectoryIndex);
	};
	outcome.bothFirst = std::max(firstStep(leader), firstStep(follower));
	outcome.bothLast = std::min(lastStep(leader), lastStep(follower));
	for (int t = outcome.bothFirst; t <= outcome.bothLast; ++t)
		outcome.leaderCruise = std::max(outcome.leaderCruise, outcome.steps[static_cast<std::size_t>(t)].leaderSpeed);
	if (outcome.safetyMargin.kind == SafetyMarginKind::Dynamic) {
		outcome.dynamicMargins.resize(outcome.steps.size());
		for (int t = outcome.bothFirst; t <= outcome.bothLast; ++t)
			outcome.dynamicMargins[static_cast<std::size_t>(t)] = follower.safetyMarginParts(leader, t, level);
	}
	const std::vector<std::string>& notices = simulation.run().vcMsgText;
	outcome.couplings = static_cast<int>(std::count(notices.begin(), notices.end(), "Virtually coupled"));
	outcome.cruiseLast = outcome.bothFirst;
	for (int t = outcome.bothFirst; t <= outcome.bothLast; ++t) {
		if (outcome.steps[static_cast<std::size_t>(t)].leaderSpeed < kLeaderBrakingShare * outcome.leaderCruise && t > outcome.bothFirst + 1
			&& outcome.steps[static_cast<std::size_t>(t - 1)].leaderSpeed >= kLeaderBrakingShare * outcome.leaderCruise)
			break;
		outcome.cruiseLast = t;
	}
	return outcome;
}

double gapAt(const Outcome& outcome, int t) {
	const Step& step = outcome.steps[static_cast<std::size_t>(t)];
	return step.leaderPosition - outcome.leaderLength - step.position;
}

// True when the follower is closer to the tail of the leader than the safety margin in step t. The braking curve of the follower
// ends 0.002 m before its target, so a follower that stops at the authority keeps the margin.
bool insideMargin(const Outcome& outcome, int t) {
	return gapAt(outcome, t) < outcome.authorityMargin;
}

// The safety margin that the formula of the run gives for the speeds of the follower and the leader in step t.
double formulaMargin(const Outcome& outcome, int t) {
	if (!outcome.dynamicMargins.empty())
		return outcome.dynamicMargins[static_cast<std::size_t>(t)].totalM();
	const Step& step = outcome.steps[static_cast<std::size_t>(t)];
	return outcome.safetyMargin.marginM(outcome.authorityMargin, step.speed, outcome.followerDeceleration, step.leaderSpeed,
		outcome.leaderDeceleration);
}

void printTrace(const Outcome& outcome) {
	for (int t = outcome.bothFirst; t <= outcome.bothLast; ++t) {
		const Step& step = outcome.steps[static_cast<std::size_t>(t)];
		std::cout << "t=" << t << " gap=" << gapAt(outcome, t) << " margin=" << formulaMargin(outcome, t) << " x=" << step.position
				  << " xLeader=" << step.leaderPosition << " v=" << step.speed
				  << " vLeader=" << step.leaderSpeed
				  << " follow=" << step.following << " couple=" << step.coupling
				  << " unintentional=" << step.unintentional << " leading=" << step.leading << "\n";
	}
}

std::string number(double value) {
	std::ostringstream out;
	out.setf(std::ios::fixed);
	out.precision(3);
	out << value;
	return out.str();
}

// Steps from which the leader has cruised at its speed, and in which the follower runs behind it: the follower is up to speed.
int firstCruiseStep(const Outcome& outcome) {
	int t = outcome.bothFirst;
	while (t <= outcome.cruiseLast && outcome.steps[static_cast<std::size_t>(t)].leaderSpeed < kLeaderBrakingShare * outcome.leaderCruise)
		++t;
	return t;
}

// The first step in which the follower and the leader are both in the network and the leader cruises, to the last cruising step.
void checkMargin(const std::string& assertion, const Outcome& outcome, std::vector<std::string>& failures) {
	for (int t = firstCruiseStep(outcome); t <= outcome.cruiseLast; ++t)
		if (insideMargin(outcome, t)) {
			failures.push_back(assertion + ": the follower comes within the safety margin of the leader at step " + std::to_string(t) + ", gap " + number(gapAt(outcome, t)) + " m");
			return;
		}
}

// The follower keeps the safety margin behind the leader in every step in which both run.
void checkMarginUntilEnd(const std::string& assertion, const Outcome& outcome, std::vector<std::string>& failures) {
	for (int t = firstCruiseStep(outcome); t <= outcome.bothLast; ++t)
		if (insideMargin(outcome, t)) {
			failures.push_back(assertion + ": the follower comes within the safety margin of the leader at step " + std::to_string(t) + ", gap " + number(gapAt(outcome, t)) + " m");
			return;
		}
}

// The follower of the fixed block control never follows.
void checkBlockLevel(const std::string& fixture, int level, std::vector<std::string>& failures) {
	const std::string assertion = "level " + std::to_string(level);
	const Outcome outcome = runScenario(fixture, level, kSlowLeaderKmh);
	for (const std::string& problem : outcome.problems)
		failures.push_back(assertion + ": " + problem);
	if (!outcome.problems.empty())
		return;
	if (outcome.cruiseLast <= firstCruiseStep(outcome)) {
		failures.push_back(assertion + ": the leader never cruises with the follower in the network");
		return;
	}
	checkMargin(assertion, outcome, failures);
	for (int t = outcome.bothFirst; t <= outcome.bothLast; ++t) {
		const Step& step = outcome.steps[static_cast<std::size_t>(t)];
		if (step.following || step.coupling || step.unintentional || step.leading != "None") {
			failures.push_back(assertion + ": the follower is in virtual coupling state at step " + std::to_string(t));
			break;
		}
	}
}

// A follower that is faster than its leader catches up, couples, follows it at a bounded gap and couples again after an
// unintentional decoupling, without ever coming closer to its tail than the safety margin.
void checkCoupling(const std::string& fixture, bool trace, std::vector<std::string>& failures) {
	const std::string assertion = "level 4, leader at " + number(kSlowLeaderKmh) + " km/h";
	const Outcome outcome = runScenario(fixture, 4, kSlowLeaderKmh);
	for (const std::string& problem : outcome.problems)
		failures.push_back(assertion + ": " + problem);
	if (!outcome.problems.empty())
		return;
	if (trace)
		printTrace(outcome);
	const int from = firstCruiseStep(outcome);
	if (outcome.cruiseLast <= from) {
		failures.push_back(assertion + ": the leader never cruises with the follower in the network");
		return;
	}
	checkMargin(assertion, outcome, failures);

	int firstFollowing = -1;
	int followingSteps = 0;
	int firstUnintentional = -1;
	int recoupled = -1;
	bool leaderNamed = true;
	double largestSpeedDifference = 0.0;
	double smallestGap = 1e9;
	double largestGap = 0.0;
	for (int t = from; t <= outcome.cruiseLast; ++t) {
		const Step& step = outcome.steps[static_cast<std::size_t>(t)];
		if (!step.following)
			continue;
		if (firstFollowing < 0)
			firstFollowing = t;
		++followingSteps;
		leaderNamed = leaderNamed && step.leading == "F1-1";
		if (step.unintentional && firstUnintentional < 0)
			firstUnintentional = t;
		if (!step.unintentional && firstUnintentional >= 0 && recoupled < 0)
			recoupled = t;
		largestSpeedDifference = std::max(largestSpeedDifference, std::fabs(step.speed - step.leaderSpeed));
		smallestGap = std::min(smallestGap, gapAt(outcome, t));
		largestGap = std::max(largestGap, gapAt(outcome, t));
	}
	if (firstFollowing < 0) {
		failures.push_back(assertion + ": the follower never enters following mode");
		return;
	}
	if (!leaderNamed)
		failures.push_back(assertion + ": LeadingTrainInFollowingMode is not the leader F1-1 while following");
	if (followingSteps < kSettledSteps)
		failures.push_back(assertion + ": the follower is in following mode in only " + std::to_string(followingSteps) + " steps");
	if (largestSpeedDifference > kFollowingSpeedTolerance)
		failures.push_back(assertion + ": the follower differs " + number(largestSpeedDifference) + " m/s from the leader while following");
	if (smallestGap < outcome.authorityMargin || largestGap > kMaximumCruiseGap)
		failures.push_back(assertion + ": the gap while following ranges from " + number(smallestGap) + " m to " + number(largestGap) + " m");
	// The follower is faster than the leader before it couples, and it couples at nearly the speed of the leader.
	const Step& coupled = outcome.steps[static_cast<std::size_t>(firstFollowing)];
	if (std::fabs(coupled.speed - coupled.leaderSpeed) > outcome.couplingSpeedDifference + 1e-6)
		failures.push_back(assertion + ": the follower couples at step " + std::to_string(firstFollowing) + " with a speed difference of "
			+ number(std::fabs(coupled.speed - coupled.leaderSpeed)) + " m/s");
	if (outcome.steps[static_cast<std::size_t>(from)].speed > outcome.steps[static_cast<std::size_t>(from)].leaderSpeed
		&& firstFollowing <= from)
		failures.push_back(assertion + ": the follower is faster than the leader in the first cruising step and already follows");
	// The follower holds the gap: it stays coupled for the whole cruise and, with the reported authority the margin behind the
	// tail, within the coupling distance of the authority.
	int uncoupled = -1;
	for (int t = firstFollowing; t <= outcome.cruiseLast; ++t)
		if (!outcome.steps[static_cast<std::size_t>(t)].following) {
			uncoupled = t;
			break;
		}
	if (uncoupled >= 0)
		failures.push_back(assertion + ": the follower leaves following mode at step " + std::to_string(uncoupled));
	if (largestGap > outcome.couplingDistance + outcome.authorityMargin)
		failures.push_back(assertion + ": the gap while following reaches " + number(largestGap) + " m, more than "
			+ number(outcome.couplingDistance + outcome.authorityMargin) + " m");
	// Late in the cruise the follower is settled behind the leader.
	double settledDifference = 0.0;
	for (int t = std::max(from, outcome.cruiseLast - kSettledSteps); t <= outcome.cruiseLast; ++t)
		settledDifference = std::max(settledDifference, std::fabs(outcome.steps[static_cast<std::size_t>(t)].speed - outcome.steps[static_cast<std::size_t>(t)].leaderSpeed));
	if (settledDifference > kSettledSpeedTolerance)
		failures.push_back(assertion + ": the speed of the follower still differs " + number(settledDifference) + " m/s from the leader at the end of the cruise");
	std::cout << "level 4, leader at " << number(kSlowLeaderKmh) << " km/h: coupled at step " << firstFollowing << ", " << followingSteps
			  << " steps in following mode, first unintentional decoupling at step " << firstUnintentional
			  << ", speed difference up to " << number(largestSpeedDifference) << " m/s, gap " << number(smallestGap) << " to " << number(largestGap) << " m\n";
}

// A leader at the given speed: the follower catches up and couples while both run, holds the speed of the leader, and does not run
// through it. It is coupled and settled in the last settledSteps steps of the cruise.
void checkCouplesWhileRunning(const std::string& fixture, double leaderKmh, std::vector<std::string>& failures, const Variant& variant = {},
	const std::string& what = "", int settledSteps = kSettledSteps) {
	const std::string assertion = "level 4, leader at " + number(leaderKmh) + " km/h" + what;
	const Outcome outcome = runScenario(fixture, 4, leaderKmh, variant);
	for (const std::string& problem : outcome.problems)
		failures.push_back(assertion + ": " + problem);
	if (!outcome.problems.empty())
		return;
	const int from = firstCruiseStep(outcome);
	if (outcome.cruiseLast <= from + settledSteps) {
		failures.push_back(assertion + ": the leader cruises with the follower in the network for too few steps");
		return;
	}
	checkMargin(assertion, outcome, failures);
	int firstFollowing = -1;
	for (int t = from; t <= outcome.cruiseLast && firstFollowing < 0; ++t)
		if (outcome.steps[static_cast<std::size_t>(t)].following)
			firstFollowing = t;
	if (firstFollowing < 0)
		failures.push_back(assertion + ": the follower does not couple while the leader cruises");
	else if (std::fabs(outcome.steps[static_cast<std::size_t>(firstFollowing)].speed - outcome.steps[static_cast<std::size_t>(firstFollowing)].leaderSpeed)
		> outcome.couplingSpeedDifference + 1e-6)
		failures.push_back(assertion + ": the follower couples with a speed difference of "
			+ number(std::fabs(outcome.steps[static_cast<std::size_t>(firstFollowing)].speed - outcome.steps[static_cast<std::size_t>(firstFollowing)].leaderSpeed)) + " m/s");
	// The follower reached the speed of the leader before the end of the cruise and stays behind it.
	double settledDifference = 0.0;
	double smallestGap = 1e9;
	double largestGap = 0.0;
	for (int t = outcome.cruiseLast - settledSteps; t <= outcome.cruiseLast; ++t) {
		const Step& step = outcome.steps[static_cast<std::size_t>(t)];
		settledDifference = std::max(settledDifference, std::fabs(step.speed - step.leaderSpeed));
		smallestGap = std::min(smallestGap, gapAt(outcome, t));
		largestGap = std::max(largestGap, gapAt(outcome, t));
		if (!step.following) {
			failures.push_back(assertion + ": the follower is not coupled at step " + std::to_string(t) + " of the end of the cruise");
			break;
		}
	}
	if (settledDifference > kSettledSpeedTolerance)
		failures.push_back(assertion + ": the speed of the follower still differs " + number(settledDifference) + " m/s from the leader at the end of the cruise");
	if (smallestGap < outcome.authorityMargin || largestGap > kMaximumCruiseGap)
		failures.push_back(assertion + ": the gap at the end of the cruise ranges from " + number(smallestGap) + " m to " + number(largestGap) + " m");
	std::cout << assertion << ": coupled at step " << firstFollowing << ", speed difference " << number(settledDifference) << " m/s, gap "
			  << number(smallestGap) << " to " << number(largestGap) << " m at the end of the cruise\n";
}

// The follower keeps the safety margin behind the leader in every step in which both run, up to the last stop of the leader at the
// end of the route.
void checkMarginToLastStop(const std::string& fixture, double leaderKmh, const Variant& variant, const std::string& what, std::vector<std::string>& failures) {
	const std::string assertion = "level 4, leader at " + number(leaderKmh) + " km/h" + what;
	const Outcome outcome = runScenario(fixture, 4, leaderKmh, variant);
	for (const std::string& problem : outcome.problems)
		failures.push_back(assertion + ": " + problem);
	if (!outcome.problems.empty())
		return;
	double smallestGap = 1e9;
	int smallestStep = outcome.bothFirst;
	int following = 0;
	for (int t = firstCruiseStep(outcome); t <= outcome.bothLast; ++t) {
		if (gapAt(outcome, t) < smallestGap) {
			smallestGap = gapAt(outcome, t);
			smallestStep = t;
		}
		following += outcome.steps[static_cast<std::size_t>(t)].following ? 1 : 0;
	}
	if (smallestGap < outcome.authorityMargin)
		failures.push_back(assertion + ": the follower comes within the safety margin of the leader at step " + std::to_string(smallestStep) + ", gap " + number(smallestGap) + " m");
	if (following == 0)
		failures.push_back(assertion + ": the follower never couples");
	// The leader that stops at B brakes for it from speed while the follower is coupled.
	double gapBeforeB = 1e9;
	for (int t = firstCruiseStep(outcome); t <= outcome.bothLast && variant.leaderStopsAtB; ++t)
		if (outcome.steps[static_cast<std::size_t>(t)].leaderPosition < kSplitPosition + 100.0)
			gapBeforeB = std::min(gapBeforeB, gapAt(outcome, t));
	std::cout << assertion << ": smallest gap " << number(smallestGap) << " m at step " << smallestStep << ", " << following << " steps coupled";
	if (variant.leaderStopsAtB)
		std::cout << ", smallest gap while the leader stops at B " << number(gapBeforeB) << " m";
	std::cout << "\n";
}

// The follower runs on a route that leaves the route of the leader at B. It keeps its gap while the tail of the leader is before the
// split, leaves following mode when the tail has cleared it, and then drives on without braking for the leader.
void checkSplitRoutes(const std::string& fixture, const char* kind, std::vector<std::string>& failures) {
	const std::string assertion = std::string("level 4, ") + kind + " margin, routes that split at B";
	Variant variant;
	variant.safetyMarginKind = kind;
	variant.split = true;
	const Outcome outcome = runScenario(fixture, 4, kSlowLeaderKmh + 10.8, variant);
	for (const std::string& problem : outcome.problems)
		failures.push_back(assertion + ": " + problem);
	if (!outcome.problems.empty())
		return;
	int coupled = -1;
	int uncoupled = -1;
	int atSplit = -1;
	for (int t = firstCruiseStep(outcome); t <= outcome.bothLast; ++t) {
		const Step& step = outcome.steps[static_cast<std::size_t>(t)];
		if (atSplit < 0 && step.position >= kSplitPosition)
			atSplit = t;
		if (coupled < 0 && step.following)
			coupled = t;
		else if (coupled >= 0 && uncoupled < 0 && !step.following)
			uncoupled = t;
		if (atSplit < 0 && insideMargin(outcome, t)) {
			failures.push_back(assertion + ": the follower comes within the safety margin of the leader at step " + std::to_string(t) + ", gap " + number(gapAt(outcome, t)) + " m");
			break;
		}
	}
	if (coupled < 0 || atSplit < 0) {
		failures.push_back(assertion + ": the follower does not couple before the split");
		return;
	}
	if (uncoupled < 0) {
		failures.push_back(assertion + ": the follower is in following mode for the whole run");
		return;
	}
	// It leaves following mode when the tail of the leader has cleared the split, allowing for the report delay of one step, and not before.
	const Step& left = outcome.steps[static_cast<std::size_t>(uncoupled)];
	const double tail = left.leaderPosition - outcome.leaderLength;
	if (tail < kSplitPosition - left.leaderSpeed)
		failures.push_back(assertion + ": the follower leaves following mode while the tail of the leader is at " + number(tail) + " m, before the split at "
			+ number(kSplitPosition) + " m");
	// And not long after: once the tail of the leader has cleared the split, the leader holds nothing on the route of the follower.
	constexpr int kReportSteps = 3;
	int cleared = -1;
	for (int t = firstCruiseStep(outcome); t <= outcome.bothLast && cleared < 0; ++t)
		if (outcome.steps[static_cast<std::size_t>(t)].leaderPosition - outcome.leaderLength > kSplitPosition)
			cleared = t;
	if (cleared < 0 || uncoupled > cleared + kReportSteps)
		failures.push_back(assertion + ": the follower is still in following mode at step " + std::to_string(uncoupled - 1) + ", and the tail of the leader cleared the split at step "
			+ std::to_string(cleared));
	// After the split the leader is no reason to stop: the follower keeps the speed it had and then runs faster than the leader.
	double lowestSpeed = 1e9;
	double highestSpeed = 0.0;
	const double leaderSpeed = outcome.steps[static_cast<std::size_t>(uncoupled)].leaderSpeed;
	for (int t = uncoupled; t <= outcome.bothLast; ++t) {
		lowestSpeed = std::min(lowestSpeed, outcome.steps[static_cast<std::size_t>(t)].speed);
		highestSpeed = std::max(highestSpeed, outcome.steps[static_cast<std::size_t>(t)].speed);
	}
	if (lowestSpeed < leaderSpeed - 1.0)
		failures.push_back(assertion + ": the follower slows to " + number(lowestSpeed) + " m/s after the split, under the " + number(leaderSpeed) + " m/s of the leader");
	if (highestSpeed < leaderSpeed + kFollowingSpeedTolerance)
		failures.push_back(assertion + ": the follower does not run on faster than the leader after the split; its highest speed is " + number(highestSpeed) + " m/s");
	std::cout << assertion << ": coupled at step " << coupled << ", leaves following mode at step " << uncoupled << " at "
			  << number(outcome.steps[static_cast<std::size_t>(uncoupled)].position) << " m, speed " << number(lowestSpeed) << " to " << number(highestSpeed) << " m/s afterwards\n";
}

// A leader shorter than the 50 m margin of a front authority runs with the follower coupled close behind it. The follower is
// no leader for it: the leader keeps cruising at its limit until it is near the end of the route, and the follower keeps the safety
// margin behind it.
void checkShortLeaderCruises(const std::string& fixture, std::vector<std::string>& failures) {
	constexpr double kLeaderKmh = 54.0;
	constexpr double kShortLeaderLength = 15.0;
	constexpr double kBrakingForEndOfRoute = 15000.0; // The route is 16 km; the leader brakes for its end after this position.
	const std::string assertion = "level 4, leader of " + number(kShortLeaderLength) + " m at " + number(kLeaderKmh) + " km/h";
	Variant variant;
	variant.leaderLengthM = kShortLeaderLength;
	const Outcome outcome = runScenario(fixture, 4, kLeaderKmh, variant);
	for (const std::string& problem : outcome.problems)
		failures.push_back(assertion + ": " + problem);
	if (!outcome.problems.empty())
		return;
	int slowedAt = -1;
	int following = 0;
	for (int t = firstCruiseStep(outcome); t <= outcome.bothLast; ++t) {
		const Step& step = outcome.steps[static_cast<std::size_t>(t)];
		following += step.following ? 1 : 0;
		if (slowedAt < 0 && step.leaderPosition < kBrakingForEndOfRoute && step.leaderSpeed < kLeaderBrakingShare * outcome.leaderCruise)
			slowedAt = t;
	}
	if (slowedAt >= 0)
		failures.push_back(assertion + ": the leader slows to " + number(outcome.steps[static_cast<std::size_t>(slowedAt)].leaderSpeed) + " m/s at step "
			+ std::to_string(slowedAt) + " although the line ahead of it is free");
	if (following == 0)
		failures.push_back(assertion + ": the follower never couples");
	checkMarginUntilEnd(assertion, outcome, failures);
	std::cout << assertion << ": " << following << " steps coupled, leader slows at step " << slowedAt << "\n";
}

// The first step of the cruise of the leader in which the follower is coupled, or -1.
int firstFollowingInCruise(const Outcome& outcome) {
	for (int t = firstCruiseStep(outcome); t <= outcome.cruiseLast; ++t)
		if (outcome.steps[static_cast<std::size_t>(t)].following)
			return t;
	return -1;
}

// With the default coupling distance a leader at 108 km/h is not coupled to while it cruises; a wider coupling distance lets the
// follower couple while both run.
void checkCouplingDistance(const std::string& fixture, std::vector<std::string>& failures) {
	const std::string assertion = "level 4, leader at " + number(kWindowLeaderKmh) + " km/h";
	const Outcome outcome = runScenario(fixture, 4, kWindowLeaderKmh);
	for (const std::string& problem : outcome.problems)
		failures.push_back(assertion + ": " + problem);
	if (!outcome.problems.empty())
		return;
	if (outcome.cruiseLast <= firstCruiseStep(outcome) + kSettledSteps)
		failures.push_back(assertion + ": the leader cruises with the follower in the network for too few steps");
	const int coupled = firstFollowingInCruise(outcome);
	if (coupled >= 0)
		failures.push_back(assertion + ": the follower couples at step " + std::to_string(coupled) + " while the leader cruises, with a coupling distance of "
			+ number(outcome.couplingDistance) + " m");
	checkMargin(assertion, outcome, failures);
	std::cout << assertion << ": no coupling while the leader cruises with a coupling distance of " << number(outcome.couplingDistance) << " m\n";
	Variant wide;
	wide.couplingDistanceM = kWideCouplingDistance;
	checkCouplesWhileRunning(fixture, kWindowLeaderKmh, failures, wide, ", coupling distance " + number(kWideCouplingDistance) + " m", kWideSettledSteps);
}

// The coupling distance and the speed tolerance at the limits that Case Settings allows. With the widest window the follower couples
// earlier than with the defaults, and with a speed difference within the wide tolerance; with the narrowest it couples later, if at
// all while the leader cruises. In every run the follower keeps the margin behind the leader up to its last stop, and the invariants
// of the run hold.
void checkCouplingLimits(const std::string& fixture, std::vector<std::string>& failures) {
	const Outcome defaults = runScenario(fixture, 4, kFastLeaderKmh);
	Variant widest;
	widest.couplingDistanceM = kMaxVirtualCouplingDistanceM;
	widest.couplingSpeedToleranceMs = kMaxVirtualCouplingSpeedToleranceMs;
	const Outcome wide = runScenario(fixture, 4, kFastLeaderKmh, widest);
	Variant narrowest;
	narrowest.couplingDistanceM = kMinVirtualCouplingDistanceM;
	narrowest.couplingSpeedToleranceMs = kMinVirtualCouplingSpeedToleranceMs;
	const Outcome narrow = runScenario(fixture, 4, kFastLeaderKmh, narrowest);
	const std::string assertion = "level 4, leader at " + number(kFastLeaderKmh) + " km/h, coupling limits";
	for (const Outcome* outcome : {&defaults, &wide, &narrow})
		for (const std::string& problem : outcome->problems)
			failures.push_back(assertion + ": " + problem);
	if (!defaults.problems.empty() || !wide.problems.empty() || !narrow.problems.empty())
		return;
	const auto firstFollowing = [](const Outcome& outcome) {
		for (int t = outcome.bothFirst; t <= outcome.bothLast; ++t)
			if (outcome.steps[static_cast<std::size_t>(t)].following)
				return t;
		return -1;
	};
	const int usual = firstFollowing(defaults);
	const int early = firstFollowing(wide);
	const int late = firstFollowing(narrow);
	if (usual < 0 || early < 0 || early >= usual)
		failures.push_back(assertion + ": with a coupling distance of 500 m and a speed tolerance of 10 m/s the follower couples at step "
			+ std::to_string(early) + ", and with the defaults at step " + std::to_string(usual));
	else if (const Step& step = wide.steps[static_cast<std::size_t>(early)]; std::fabs(step.speed - step.leaderSpeed) > wide.couplingSpeedDifference + 1e-6)
		failures.push_back(assertion + ": the follower couples with a speed difference of " + number(std::fabs(step.speed - step.leaderSpeed)) + " m/s");
	if (late >= 0 && late < usual)
		failures.push_back(assertion + ": with a coupling distance of 1 m and a speed tolerance of 0.01 m/s the follower couples at step "
			+ std::to_string(late) + ", before step " + std::to_string(usual) + " of the defaults");
	for (const Outcome* outcome : {&wide, &narrow})
		checkMarginUntilEnd(assertion, *outcome, failures);
	std::cout << assertion << ": coupled at step " << early << " with the widest window, " << usual << " with the defaults and " << late
			  << " with the narrowest\n";
}

// The step from which the two runs differ in a position or a speed of either train, or -1 when they are the same.
int firstDifference(const Outcome& first, const Outcome& second) {
	const std::vector<double> Outcome::* const series[] = {&Outcome::leaderPositions, &Outcome::leaderSpeeds, &Outcome::positions, &Outcome::speeds};
	int difference = -1;
	for (const auto member : series) {
		const std::vector<double>& a = first.*member;
		const std::vector<double>& b = second.*member;
		const std::size_t length = std::max(a.size(), b.size());
		for (std::size_t t = 0; t < length; ++t)
			if (t >= a.size() || t >= b.size() || a[t] != b[t]) {
				if (difference < 0 || static_cast<int>(t) < difference)
					difference = static_cast<int>(t);
				break;
			}
	}
	return difference;
}

// A follower whose service is not listed in virtual_coupling_services runs at level 4 as at level 3: it never enters a virtual
// coupling state, and both trains run step for step as at level 3. When both services are listed the run is that of the case
// without a list, and the follower couples.
void checkCouplingServices(const std::string& fixture, const char* kind, std::vector<std::string>& failures) {
	Variant noList;
	noList.safetyMarginKind = kind;
	const Outcome blocks = runScenario(fixture, 3, kSlowLeaderKmh, noList);
	Variant leaderOnly = noList;
	leaderOnly.couplingServices = {"F1"};
	const Outcome unlisted = runScenario(fixture, 4, kSlowLeaderKmh, leaderOnly);
	Variant both = noList;
	both.couplingServices = {"F2", "F1"};
	const Outcome listed = runScenario(fixture, 4, kSlowLeaderKmh, both);
	const Outcome everyTrain = runScenario(fixture, 4, kSlowLeaderKmh, noList);
	std::vector<std::string> problems;
	for (const Outcome* outcome : {&blocks, &unlisted, &listed, &everyTrain})
		problems.insert(problems.end(), outcome->problems.begin(), outcome->problems.end());
	const std::string margin = std::string("level 4, ") + kind + " margin, ";
	for (const std::string& problem : problems)
		failures.push_back(margin + "coupling services: " + problem);
	if (!problems.empty())
		return;
	const std::string unlistedAssertion = margin + "only F1 couples";
	for (int t = unlisted.bothFirst; t <= unlisted.bothLast; ++t) {
		const Step& step = unlisted.steps[static_cast<std::size_t>(t)];
		if (step.following || step.coupling || step.unintentional || step.leading != "None") {
			failures.push_back(unlistedAssertion + ": the follower is in virtual coupling state at step " + std::to_string(t));
			break;
		}
	}
	const int asBlocks = firstDifference(unlisted, blocks);
	if (asBlocks >= 0)
		failures.push_back(unlistedAssertion + ": the trains differ from the level 3 run from step " + std::to_string(asBlocks));
	checkMarginUntilEnd(unlistedAssertion, unlisted, failures);
	const std::string listedAssertion = margin + "F1 and F2 couple";
	const int asEveryTrain = firstDifference(listed, everyTrain);
	if (asEveryTrain >= 0)
		failures.push_back(listedAssertion + ": the trains differ from the run without a list from step " + std::to_string(asEveryTrain));
	const int coupled = firstFollowingInCruise(listed);
	if (coupled < 0)
		failures.push_back(listedAssertion + ": the follower never couples while the leader cruises");
	std::cout << unlistedAssertion << ": runs as at level 3; " << listedAssertion << ": coupled at step " << coupled << "\n";
}

// The settled windows of Variant::leaderSlowed: the last 40 s at kSlowedLeaderKmh, and 200 to 320 s after the leader is back at its
// speed, before it brakes for the end of the route.
constexpr int kSlowWindowFrom = static_cast<int>(kSlowedToSeconds) - 40;
constexpr int kSlowWindowTo = static_cast<int>(kSlowedToSeconds);
constexpr int kFastWindowFrom = static_cast<int>(kSlowedToSeconds) + 200;
constexpr int kFastWindowTo = static_cast<int>(kSlowedToSeconds) + 320;
// The steps after the leader speeds up again in which a margin that grows with speed overtakes a coupled follower.
constexpr int kGrowingMarginSteps = 60;
// How far (m) the mean distance beyond the margin may differ from that of the run with the fixed margin in a settled window.
constexpr double kFormulaToleranceM = 5.0;
// How far (m) a follower may be inside a margin that grows with speed: a braking curve ends this far before its target.
constexpr double kEndMarginToleranceM = 0.002;
// While the margin grows, the follower brakes no harder than this share of its service braking deceleration, in every step in which
// the follower of the fixed margin is not decoupling unintentionally.
constexpr double kGentleBrakingShare = 0.75;

// The smallest gap (m) over every step in which both trains run, and the step of it.
std::pair<double, int> smallestGap(const Outcome& outcome) {
	std::pair<double, int> smallest{std::numeric_limits<double>::infinity(), -1};
	for (int t = outcome.bothFirst; t <= outcome.bothLast; ++t)
		if (gapAt(outcome, t) < smallest.first)
			smallest = {gapAt(outcome, t), t};
	return smallest;
}

// The mean distance (m) by which the gap exceeds the margin of the formula in the steps from to to - 1.
double meanExcess(const Outcome& outcome, int from, int to) {
	double sum = 0.0;
	for (int t = from; t < to; ++t)
		sum += gapAt(outcome, t) - formulaMargin(outcome, t);
	return sum / (to - from);
}

// The mean gap (m) in the steps from to to - 1.
double meanGap(const Outcome& outcome, int from, int to) {
	double sum = 0.0;
	for (int t = from; t < to; ++t)
		sum += gapAt(outcome, t);
	return sum / (to - from);
}

// A pair whose leader slows down and speeds up again under a safety margin that grows with speed. In the settled windows at both
// speeds the follower keeps the margin of the formula plus the same distance as with the fixed margin and equal brakes, so the gap
// grows with speed as the formula does. At level 4 the follower is coupled in both windows, and does not brake hard while the margin grows as the
// pair speeds up: it coasts until the gap is as long as the margin.
Outcome checkGrowingMargin(const std::string& fixture, int level, const Variant& variant, std::vector<std::string>& failures) {
	const std::string assertion = "level " + std::to_string(level) + ", " + variant.safetyMarginKind + " margin"
		+ (variant.followerDecelerationMs2 > 0.0 ? ", follower braking at " + number(variant.followerDecelerationMs2) + " m/s2" : "")
		+ (variant.delaySeconds != kDefaultSafetyMarginDelaySeconds ? ", delay " + number(variant.delaySeconds) + " s" : "");
	Variant fixedVariant = variant;
	fixedVariant.safetyMarginKind = kDefaultSafetyMarginKind;
	// With the fixed margin a follower that brakes weaker than its leader keeps the difference of the braking distances as well
	// (checkWeakerFollower), as the relative braking margin does, so the distance beyond the margin is compared with equal brakes.
	fixedVariant.followerDecelerationMs2 = 0.0;
	const Outcome fixed = runScenario(fixture, level, kFastLeaderKmh, fixedVariant);
	const Outcome outcome = runScenario(fixture, level, kFastLeaderKmh, variant);
	for (const std::string& problem : outcome.problems)
		failures.push_back(assertion + ": " + problem);
	for (const std::string& problem : fixed.problems)
		failures.push_back(assertion + ", fixed margin: " + problem);
	if (!outcome.problems.empty() || !fixed.problems.empty())
		return outcome;
	const auto [smallest, smallestStep] = smallestGap(outcome);
	if (smallest < outcome.authorityMargin)
		failures.push_back(assertion + ": the follower comes within the minimum margin of the leader at step " + std::to_string(smallestStep)
			+ ", gap " + number(smallest) + " m");
	if (outcome.bothFirst > kSlowWindowFrom || outcome.bothLast < kFastWindowTo || fixed.bothLast < kFastWindowTo) {
		failures.push_back(assertion + ": the trains do not run together through both settled windows");
		return outcome;
	}
	for (const auto& [from, to] : {std::pair{kSlowWindowFrom, kSlowWindowTo}, std::pair{kFastWindowFrom, kFastWindowTo}}) {
		const double excess = meanExcess(outcome, from, to);
		const double fixedExcess = meanExcess(fixed, from, to);
		std::cout << assertion << ", steps " << from << " to " << to << ": gap " << number(meanGap(outcome, from, to)) << " m, margin "
				  << number(meanGap(outcome, from, to) - excess) << " m; fixed margin gap " << number(meanGap(fixed, from, to)) << " m\n";
		if (std::abs(excess - fixedExcess) > kFormulaToleranceM)
			failures.push_back(assertion + ": in steps " + std::to_string(from) + " to " + std::to_string(to) + " the gap exceeds the margin by "
				+ number(excess) + " m, and by " + number(fixedExcess) + " m with the fixed margin");
	}
	if (meanGap(outcome, kFastWindowFrom, kFastWindowTo) - meanGap(fixed, kFastWindowFrom, kFastWindowTo)
		<= meanGap(outcome, kSlowWindowFrom, kSlowWindowTo) - meanGap(fixed, kSlowWindowFrom, kSlowWindowTo))
		failures.push_back(assertion + ": the gap beyond that of the fixed margin does not grow with speed");
	if (level != 4)
		return outcome;
	for (const int t : {kSlowWindowTo - 1, kFastWindowTo - 1}) {
		const Step& step = outcome.steps[static_cast<std::size_t>(t)];
		if (!step.following || step.unintentional)
			failures.push_back(assertion + ": the follower is not coupled at step " + std::to_string(t));
	}
	const double gentle = kGentleBrakingShare * outcome.followerDeceleration;
	for (int t = kSlowWindowTo; t < kSlowWindowTo + kGrowingMarginSteps; ++t) {
		const double deceleration = outcome.steps[static_cast<std::size_t>(t)].speed - outcome.steps[static_cast<std::size_t>(t + 1)].speed;
		if (!fixed.steps[static_cast<std::size_t>(t)].unintentional && deceleration > gentle) {
			failures.push_back(assertion + ": the follower brakes at " + number(deceleration) + " m/s2 in step " + std::to_string(t)
				+ " while the margin grows");
			break;
		}
	}
	return outcome;
}

// A margin that grows with speed only ever keeps a follower further back than the minimum margin: in every step in which both trains
// run, behind a leader that stops for a breakdown or a dwell, or that brakes hard while the pair speeds up, the follower keeps at
// least the minimum behind the leader's tail. The time gap pairs have equal brakes; with the relative braking margin the follower
// brakes at 0.5 m/s2 behind a leader at 0.75 m/s2.
void checkGrowingMarginKeepsMinimum(const std::string& fixture, std::vector<std::string>& failures) {
	struct Case {
		std::string what;
		int level;
		Variant variant;
	};
	std::vector<Case> cases;
	for (const int level : {3, 4}) {
		for (const char* const kind : {"time_gap", "relative_braking"}) {
			Variant held;
			held.safetyMarginKind = kind;
			held.timeGapSeconds = 3.0;
			held.followerDecelerationMs2 = std::string(kind) == "relative_braking" ? 0.5 : 0.0;
			held.leaderHeldFromSeconds = kSlowedFromSeconds;
			held.leaderHeldToSeconds = kSlowedFromSeconds + 120.0;
			cases.push_back({"leader held by a breakdown", level, held});
			Variant dwell = held;
			dwell.leaderHeldFromSeconds = dwell.leaderHeldToSeconds = -1.0;
			dwell.leaderStopsAtB = true;
			cases.push_back({"leader dwelling at B", level, dwell});
			Variant bothDwell = dwell;
			bothDwell.followerStopsAtB = true;
			cases.push_back({"both dwelling at B", level, bothDwell});
		}
	}
	Variant hardBraking;
	hardBraking.safetyMarginKind = "relative_braking";
	hardBraking.followerDecelerationMs2 = 0.5;
	hardBraking.leaderSlowed = true;
	hardBraking.leaderHeldFromSeconds = kSlowedToSeconds + 10.0;
	hardBraking.leaderHeldToSeconds = kSlowedToSeconds + 100.0;
	cases.push_back({"leader braking hard while the pair speeds up", 4, hardBraking});
	Variant timeGapBraking = hardBraking;
	timeGapBraking.safetyMarginKind = "time_gap";
	timeGapBraking.timeGapSeconds = 3.0;
	timeGapBraking.followerDecelerationMs2 = 0.0;
	cases.push_back({"leader braking hard while the pair speeds up", 4, timeGapBraking});
	// A follower that does not couple runs up to the speed of its leader as the pair speeds up, while the relative braking margin
	// grows with that speed, and the leader then brakes hard: with brakes at 0.5 and at half those of the leader.
	for (const auto& [deceleration, heldFrom] : {std::pair{0.5, 3.0}, std::pair{0.375, 6.0}}) {
		Variant uncoupled = hardBraking;
		uncoupled.couplingDistanceM = kMinVirtualCouplingDistanceM;
		uncoupled.followerDecelerationMs2 = deceleration;
		uncoupled.leaderHeldFromSeconds = kSlowedToSeconds + heldFrom;
		uncoupled.leaderHeldToSeconds = kSlowedToSeconds + heldFrom + 90.0;
		cases.push_back({"uncoupled follower braking at " + number(deceleration) + " m/s2, leader braking hard while the pair speeds up", 4,
			uncoupled});
	}
	for (const Case& item : cases) {
		const std::string assertion = "level " + std::to_string(item.level) + ", " + item.variant.safetyMarginKind + " margin, " + item.what;
		const Outcome outcome = runScenario(fixture, item.level, kFastLeaderKmh, item.variant);
		for (const std::string& problem : outcome.problems)
			failures.push_back(assertion + ": " + problem);
		if (!outcome.problems.empty())
			continue;
		const auto [gap, step] = smallestGap(outcome);
		std::cout << assertion << ": smallest gap " << number(gap) << " m at step " << step << "\n";
		if (gap < outcome.authorityMargin)
			failures.push_back(assertion + ": the follower comes within the minimum margin of the leader at step " + std::to_string(step)
				+ ", gap " + number(gap) + " m");
	}
}

// A leader at 72 km/h stops for a breakdown from 272 s to 332 s where the gradient of B0 changes at 4 km, under the relative braking
// margin with the follower braking at 0.5 m/s2: at level 3 on a line that falls at 3 % to 4 km and rises after it, at level 4 on
// one that rises at 1 % to 4 km and falls after it. The follower brakes in time for the point where the leader stops and keeps at
// least the minimum margin behind its tail, and the invariants hold in every step. Each ran into the leader before (#1579);
// characterization cases vc-downhill-hold-level-3 and -4 cover equal brakes. With equal brakes at level 4, a leader held from 260 s
// on a line that falls at 4 % to 4 km and rises after it stops shorter on the rise than the follower would behind it, and one held
// from 464 s on a line at 2 % stands with its tail just past the start of a section, where it reports its tail (#1581). On split
// routes with equal brakes, B0 falls at 3 % up to B and rises after it while B1 is level: the leader stops with its head on the
// rise, and the follower, coupled behind it and about to turn onto B1, keeps the margin to its tail on the track the two share.
// Where the leader stops past the change of gradient, the follower brakes for an end that no braking plan reaches exactly, because
// the end moves or the run of the plan jumps at the change, and brakes with full force on its braking curve: at levels 3 and 4
// with equal brakes on a line that rises at 3 % to 4 km and falls after it, and under the relative braking margin at level 3 on
// one that rises at 1 % and at level 4 on one that falls at 4 % (#1586). There, with equal brakes, a leader held from 264 s that
// would stop shorter when it braked one step later sets where it would stop before it reaches that step, and a follower braking
// at 0.5 m/s2 behind a leader held from 280 s does not speed up to a state from which its full braking ends beyond its target,
// though that state lies before its braking point.
void checkGradients(const std::string& fixture, std::vector<std::string>& failures) {
	struct Case {
		int level;
		double gradient;
		bool split;
		double heldFrom; ///< Seconds from which the leader is held.
		bool relative;	 ///< The relative braking margin with the follower braking at 0.5 m/s2; otherwise the default margin and equal brakes.
		bool weak = {};	 ///< With the default margin, the follower brakes at 0.5 m/s2.
	};
	for (const Case& item : {Case{3, 0.03, false, 272, true}, Case{4, -0.01, false, 272, true}, Case{4, 0.04, false, 260, false},
			 Case{4, 0.02, false, 464, false}, Case{4, 0.03, true, 452, false}, Case{4, 0.03, true, 456, false},
			 Case{3, -0.03, false, 268, false}, Case{4, -0.03, false, 274, false}, Case{3, -0.01, false, 272, true},
			 Case{4, 0.04, false, 284, true}, Case{4, 0.04, false, 264, false}, Case{4, 0.04, false, 280, false, true}}) {
		Variant variant;
		variant.safetyMarginKind = item.relative ? "relative_braking" : kDefaultSafetyMarginKind;
		variant.followerDecelerationMs2 = item.relative || item.weak ? 0.5 : 0.0;
		variant.gradient = item.gradient;
		variant.split = item.split;
		variant.gradientBreakKm = item.split ? kSplitPosition / 1000 : 4.0;
		variant.leaderHeldFromSeconds = item.heldFrom;
		variant.leaderHeldToSeconds = variant.leaderHeldFromSeconds + 60.0;
		const int level = item.level;
		const std::string assertion = "level " + std::to_string(level) + ", gradient " + number(item.gradient)
			+ (item.split ? ", split routes" : "") + (item.relative ? "" : item.weak ? ", weaker follower"
																					 : ", equal brakes")
			+ ", leader held from "
			+ std::to_string(static_cast<int>(item.heldFrom)) + " s";
		const Outcome outcome = runScenario(fixture, level, kFastLeaderKmh, variant);
		for (const std::string& problem : outcome.problems)
			failures.push_back(assertion + ": " + problem);
		// After a split the gap to the leader means nothing; the invariants check the margin on the track the two share.
		if (!outcome.problems.empty() || item.split)
			continue;
		const auto [gap, step] = smallestGap(outcome);
		std::cout << assertion << ": smallest gap " << number(gap) << " m at step " << step << "\n";
		if (gap < outcome.authorityMargin)
			failures.push_back(assertion + ": the follower comes within the minimum margin of the leader at step " + std::to_string(step)
				+ ", gap " + number(gap) + " m");
	}
	// Coupled behind a leader that brakes and then stands on a line that rises at 1 % to 4 km and falls after it, where the tail of
	// the leader was reported at the start of its section when it started to brake, the follower keeps the minimum margin.
	Variant coupled;
	coupled.gradient = -0.01;
	coupled.leaderHeldFromSeconds = 476.0;
	coupled.leaderHeldToSeconds = 536.0;
	const Outcome outcome = runScenario(fixture, 4, kFastLeaderKmh, coupled);
	const auto [gap, step] = smallestGap(outcome);
	std::cout << "level 4, gradient -0.010, coupled, leader held by a breakdown: smallest gap " << number(gap) << " m at step " << step << "\n";
	for (const std::string& problem : outcome.problems)
		failures.push_back("level 4, gradient -0.010, coupled, leader held by a breakdown: " + problem);
	if (!(gap >= outcome.authorityMargin))
		failures.push_back("level 4, gradient -0.010, coupled, leader held by a breakdown: the follower comes within the minimum margin "
						   "of the leader at step "
			+ std::to_string(step) + ", gap " + number(gap) + " m");
}

// A follower that brakes at 0.5 m/s2 behind a leader at 0.75 m/s2, under the fixed margin and the time gap of 1 s, behind the leader
// of checkGrowingMargin, which slows down, speeds up again and brakes for its last stop. The follower predicts where the leader would
// stop with the braking of the leader, so it never comes within the minimum margin, and the invariants hold in every step. At speed
// it keeps a longer gap than a follower with equal brakes.
void checkWeakerFollower(const std::string& fixture, std::vector<std::string>& failures) {
	for (const char* const kind : {"fixed", "time_gap"}) {
		Variant weaker;
		weaker.leaderSlowed = true;
		weaker.safetyMarginKind = kind;
		Variant equal = weaker;
		weaker.followerDecelerationMs2 = 0.5;
		const std::string assertion = std::string("level 4, ") + kind + " margin, follower braking at 0.500 m/s2";
		const Outcome outcome = runScenario(fixture, 4, kFastLeaderKmh, weaker);
		const Outcome reference = runScenario(fixture, 4, kFastLeaderKmh, equal);
		for (const std::string& problem : outcome.problems)
			failures.push_back(assertion + ": " + problem);
		for (const std::string& problem : reference.problems)
			failures.push_back(assertion + ", equal brakes: " + problem);
		if (!outcome.problems.empty() || !reference.problems.empty())
			continue;
		if (const auto [smallest, step] = smallestGap(outcome); smallest < outcome.authorityMargin)
			failures.push_back(assertion + ": the follower comes within the minimum margin of the leader at step " + std::to_string(step) + ", gap "
				+ number(smallest) + " m");
		if (outcome.bothLast < kFastWindowTo
			|| meanGap(outcome, kFastWindowFrom, kFastWindowTo) <= meanGap(reference, kFastWindowFrom, kFastWindowTo))
			failures.push_back(assertion + ": the follower does not keep a longer gap at speed than with equal brakes");
		std::cout << assertion << ": gap " << number(meanGap(outcome, kFastWindowFrom, kFastWindowTo)) << " m at speed, "
				  << number(meanGap(reference, kFastWindowFrom, kFastWindowTo)) << " m with equal brakes; smallest "
				  << number(smallestGap(outcome).first) << " m\n";
	}
	// The same follower with the speed limit of the leader, so that it is never faster than the leader while the leader does not
	// brake: behind the leader at line speed, and after both depart together from a hold of the leader from 420 s to 540 s.
	for (const char* const kind : {"fixed", "time_gap"})
		for (const bool held : {false, true}) {
			Variant weaker;
			weaker.safetyMarginKind = kind;
			weaker.followerDecelerationMs2 = 0.5;
			weaker.followerLimitKmh = kFastLeaderKmh;
			if (held) {
				weaker.leaderHeldFromSeconds = 420.0;
				weaker.leaderHeldToSeconds = 540.0;
			}
			const std::string assertion = std::string("level 4, ") + kind + " margin, follower braking at 0.500 m/s2 with the speed limit of the leader"
				+ (held ? ", after a hold" : "");
			const Outcome outcome = runScenario(fixture, 4, kFastLeaderKmh, weaker);
			for (const std::string& problem : outcome.problems)
				failures.push_back(assertion + ": " + problem);
			if (!outcome.problems.empty())
				continue;
			if (const auto [smallest, step] = smallestGap(outcome); smallest < outcome.authorityMargin)
				failures.push_back(assertion + ": the follower comes within the minimum margin of the leader at step " + std::to_string(step)
					+ ", gap " + number(smallest) + " m");
			std::cout << assertion << ": smallest gap " << number(smallestGap(outcome).first) << " m\n";
		}
}

// The pairs of checkGrowingMargin: a time gap of 3 s at levels 3 and 4, and at level 4 the relative braking margin of a follower that
// brakes at 0.5 m/s2, which keeps a longer gap at speed than a follower with the brake of the leader.
void checkGrowingMargins(const std::string& fixture, std::vector<std::string>& failures) {
	Variant timeGap;
	timeGap.leaderSlowed = true;
	timeGap.safetyMarginKind = "time_gap";
	timeGap.timeGapSeconds = 3.0;
	for (const int level : {3, 4})
		checkGrowingMargin(fixture, level, timeGap, failures);
	Variant equalBrakes;
	equalBrakes.leaderSlowed = true;
	equalBrakes.safetyMarginKind = "relative_braking";
	Variant weakerFollower = equalBrakes;
	weakerFollower.followerDecelerationMs2 = 0.5;
	const Outcome equal = checkGrowingMargin(fixture, 4, equalBrakes, failures);
	const Outcome weaker = checkGrowingMargin(fixture, 4, weakerFollower, failures);
	Variant longerDelay = weakerFollower;
	longerDelay.delaySeconds = 2.0;
	checkGrowingMargin(fixture, 4, longerDelay, failures);
	if (equal.problems.empty() && weaker.problems.empty()
		&& meanGap(weaker, kFastWindowFrom, kFastWindowTo) <= meanGap(equal, kFastWindowFrom, kFastWindowTo))
		failures.push_back("level 4, relative_braking margin: the follower with the weaker brake does not keep a longer gap at speed");
}

/// Checks margins that grow with speed at every step and rejects traction/braking reversals during a level 4 approach or stop.
void checkGrowingMarginApproach(const std::string& fixture, std::vector<std::string>& failures) {
	/// One approach or held-leader regression and its acceleration window.
	struct Case {
		std::string name;	///< Scenario description for failures.
		Variant variant;	///< Changes to the line fixture.
		int checkFrom;		///< First step in the approach or hold window.
		int checkTo;		///< Last step in the approach or hold window.
		int maxSignChanges; ///< One traction-to-braking transition is allowed when coupled.
	};
	auto makeSlowed = [](const std::string& kind, double param, double couplingDistance, double followerDecel = 0.0) {
		Variant v;
		v.leaderSlowed = true;
		v.safetyMarginKind = kind;
		v.timeGapSeconds = param;
		v.delaySeconds = param;
		v.couplingDistanceM = couplingDistance;
		v.followerDecelerationMs2 = followerDecel;
		return v;
	};
	Variant heldUncoupled;
	heldUncoupled.safetyMarginKind = "time_gap";
	heldUncoupled.timeGapSeconds = 3.0;
	heldUncoupled.couplingDistanceM = kMinVirtualCouplingDistanceM;
	heldUncoupled.leaderHeldFromSeconds = kSlowedFromSeconds;
	heldUncoupled.leaderHeldToSeconds = kSlowedFromSeconds + 120.0;
	Variant heldCoupled = heldUncoupled;
	heldCoupled.couplingDistanceM = kDefaultVirtualCouplingDistanceM;

	const std::vector<Case> cases = {
		{"uncoupled time_gap 3 s", makeSlowed("time_gap", 3.0, kMinVirtualCouplingDistanceM), kSlowWindowTo + 1, kFastWindowFrom, 0},
		{"uncoupled time_gap 6 s", makeSlowed("time_gap", 6.0, kMinVirtualCouplingDistanceM), kSlowWindowTo + 1, kFastWindowFrom, 0},
		{"coupled time_gap 3 s", makeSlowed("time_gap", 3.0, kDefaultVirtualCouplingDistanceM), kSlowWindowTo + 1, kFastWindowFrom, 1},
		{"uncoupled relative_braking delay 3 s", makeSlowed("relative_braking", 3.0, kMinVirtualCouplingDistanceM), kSlowWindowTo + 1, kFastWindowFrom, 0},
		{"uncoupled relative_braking delay 3 s, weaker follower", makeSlowed("relative_braking", 3.0, kMinVirtualCouplingDistanceM, 0.5), kSlowWindowTo + 1, kFastWindowFrom, 0},
		{"uncoupled time_gap 20 s", makeSlowed("time_gap", 20.0, kMinVirtualCouplingDistanceM), kSlowWindowTo + 1, kFastWindowFrom, 0},
		{"uncoupled time_gap 3 s, held leader", heldUncoupled, static_cast<int>(kSlowedFromSeconds), static_cast<int>(kSlowedFromSeconds) + 120, 0},
		{"coupled time_gap 3 s, held leader", heldCoupled, static_cast<int>(kSlowedFromSeconds), static_cast<int>(kSlowedFromSeconds) + 120, 0},
	};
	constexpr double kAccelerationEpsilonMs2 = 0.05;
	for (const Case& item : cases) {
		const std::string assertion = "level 4 approach, " + item.name;
		const Outcome outcome = runScenario(fixture, 4, kFastLeaderKmh, item.variant);
		for (const std::string& problem : outcome.problems)
			failures.push_back(assertion + ": " + problem);
		if (!outcome.problems.empty())
			continue;
		double smallestExcess = std::numeric_limits<double>::infinity();
		int smallestExcessStep = -1;
		for (int t = outcome.bothFirst; t <= outcome.bothLast; ++t) {
			const Step& step = outcome.steps[static_cast<std::size_t>(t)];
			const double required = outcome.safetyMargin.brakingMarginM(outcome.authorityMargin,
										std::min(step.speed, step.leaderSpeed), outcome.followerDeceleration, step.leaderSpeed, outcome.leaderDeceleration)
				+ outcome.safetyMargin.speedMarginM(step.speed);
			const double excess = gapAt(outcome, t) - required;
			if (excess < smallestExcess) {
				smallestExcess = excess;
				smallestExcessStep = t;
			}
		}
		if (smallestExcess < -kEndMarginToleranceM)
			failures.push_back(assertion + ": follower entered its safety margin at step " + std::to_string(smallestExcessStep)
				+ " by " + number(-smallestExcess) + " m");
		// Count adjacent acceleration sign changes and brake-to-traction reversals in the catch-up or hold window.
		const int from = std::max(outcome.bothFirst + 2, item.checkFrom);
		const int to = std::min(outcome.bothLast, item.checkTo);
		if (from >= to)
			failures.push_back(assertion + ": missing approach window");
		int signChanges = 0;
		int brakeToTraction = 0;
		for (int t = from; t <= to; ++t) {
			const double prevA = outcome.steps[static_cast<std::size_t>(t - 1)].speed - outcome.steps[static_cast<std::size_t>(t - 2)].speed;
			const double currA = outcome.steps[static_cast<std::size_t>(t)].speed - outcome.steps[static_cast<std::size_t>(t - 1)].speed;
			if (std::fabs(prevA) > kAccelerationEpsilonMs2 && std::fabs(currA) > kAccelerationEpsilonMs2 && prevA * currA < 0.0) {
				++signChanges;
				if (prevA < 0.0 && currA > 0.0)
					++brakeToTraction;
			}
		}
		if (signChanges > item.maxSignChanges || brakeToTraction > 0)
			failures.push_back(assertion + ": " + std::to_string(signChanges) + " acceleration sign changes ("
				+ std::to_string(brakeToTraction) + " brake-to-traction) in steps " + std::to_string(from) + " to " + std::to_string(to));
		std::cout << assertion << ": " << signChanges << " sign changes, smallest margin excess " << number(smallestExcess)
				  << " m at step " << smallestExcessStep << "\n";
	}
}

// A follower that stops at B, behind a leader that stands with the end of the margin on either side of B, by the length of the
// leader. A margin that grows with speed shrinks as the follower slows down, and braking for its end alone is too gentle for the
// stop. The follower stands at B, or at the end of the margin where that comes first, which is where it stands without the stop.
// The position errors of the dynamic margin do not grow with the distance here, because a train just before a signal, as at B, would
// otherwise stand far from it.
void checkGrowingMarginKeepsOwnStop(const std::string& fixture, std::vector<std::string>& failures) {
	for (const auto& [kind, level] : {std::pair{"time_gap", 4}, std::pair{"relative_braking", 4}, std::pair{"dynamic", 3}, std::pair{"dynamic", 4}})
		for (int length = 60; length <= 140; length += 10) {
			Variant variant;
			variant.safetyMarginKind = kind;
			variant.timeGapSeconds = variant.delaySeconds = variant.controlDelaySeconds = 3.0;
			variant.odometerErrorShare = 0.0;
			variant.leaderLengthM = length;
			variant.leaderHeldFromSeconds = 466.0;
			variant.leaderHeldToSeconds = 660.0;
			const std::string assertion = "level " + std::to_string(level) + ", " + kind + " margin, leader of " + std::to_string(length)
				+ " m held near the stop of the follower";
			const Outcome through = runScenario(fixture, level, kFastLeaderKmh, variant);
			variant.followerStopsAtB = true;
			const Outcome stopping = runScenario(fixture, level, kFastLeaderKmh, variant);
			for (const Outcome* const outcome : {&through, &stopping})
				for (const std::string& problem : outcome->problems)
					failures.push_back(assertion + ": " + problem);
			if (!through.problems.empty() || !stopping.problems.empty())
				continue;
			const std::size_t held = static_cast<std::size_t>(variant.leaderHeldToSeconds) - 1;
			const double stand = std::min(through.positions[held], kSplitPosition);
			if (through.speeds[held] > 0 || stopping.speeds[held] > 0 || std::fabs(stopping.positions[held] - stand) > 1.0)
				failures.push_back(assertion + ": the follower stands at " + number(stopping.positions[held]) + " m instead of " + number(stand) + " m");
			std::cout << assertion << ": end of the margin " << number(through.positions[held] - kSplitPosition) << " m past B, head "
					  << number(stopping.positions[held] - kSplitPosition) << " m past B\n";
		}
}

// Under the dynamic margin the follower keeps the margin that applied in the step (formulaMargin) from the first step in which it has
// it, at levels 3 and 4, behind a leader that slows down and speeds up again, is held by a breakdown or dwells at B: never less than
// it by more than what the margin and the gap change in that step. Behind the leader at its speed the follower brakes no harder than
// half its service braking, although the errors of the positions grow in every section and start again at each signal.
void checkDynamicMargin(const std::string& fixture, std::vector<std::string>& failures) {
	struct Case {
		std::string what;
		Variant variant;
	};
	Variant slowed;
	slowed.safetyMarginKind = "dynamic";
	slowed.leaderSlowed = true;
	Variant held;
	held.safetyMarginKind = "dynamic";
	held.leaderHeldFromSeconds = kSlowedFromSeconds;
	held.leaderHeldToSeconds = kSlowedFromSeconds + 120.0;
	Variant dwell;
	dwell.safetyMarginKind = "dynamic";
	dwell.leaderStopsAtB = true;
	Variant bothDwell = dwell;
	bothDwell.followerStopsAtB = true;
	std::vector<Case> cases;
	for (const auto& [what, base] : {std::pair{"leader slowed down", slowed}, std::pair{"leader held by a breakdown", held},
			 std::pair{"leader dwelling at B", dwell}, std::pair{"both dwelling at B", bothDwell}}) {
		cases.push_back({what, base});
		Variant weaker = base;
		weaker.followerDecelerationMs2 = 0.5;
		cases.push_back({std::string(what) + ", follower braking at 0.500 m/s2", weaker});
	}
	for (const auto& [what, base] : {std::pair{"leader slowed down", slowed}, std::pair{"leader held by a breakdown", held}}) {
		Variant lateData = base;
		lateData.communicationDelaySeconds = 4.0;
		cases.push_back({std::string(what) + ", communication delay 4 s", lateData});
		Variant slowControl = lateData;
		slowControl.controlDelaySeconds = 6.0;
		slowControl.followerDecelerationMs2 = 0.5;
		cases.push_back({std::string(what) + ", communication delay 4 s, control delay 6 s, follower braking at 0.500 m/s2", slowControl});
		Variant wideErrors = base;
		wideErrors.odometerErrorShare = 0.2;
		cases.push_back({std::string(what) + ", odometer error of 20 %", wideErrors});
	}
	// The follower slows down to the end of its margin just before the signal at 5.5 km. Its error starts again there, so its stop target
	// jumps over the signal once it is slow enough, and it must not speed up into the margin for that.
	Variant beforeSignal = held;
	beforeSignal.controlDelaySeconds = 6.0;
	beforeSignal.followerDecelerationMs2 = 0.8;
	beforeSignal.leaderHeldFromSeconds = 350.0;
	beforeSignal.leaderHeldToSeconds = 470.0;
	beforeSignal.change = [](SceneModel& scene) { layBlocks(scene, {2.0, 5.5, 10.0, 11.0, 12.0, 13.0, 14.0, 16.0}); };
	cases.push_back({"leader held by a breakdown, follower at a signal at the end of its margin", beforeSignal});
	for (const int level : {3, 4})
		for (const Case& item : cases) {
			const std::string assertion = "level " + std::to_string(level) + ", dynamic margin, " + item.what;
			const Outcome outcome = runScenario(fixture, level, kFastLeaderKmh, item.variant);
			for (const std::string& problem : outcome.problems)
				failures.push_back(assertion + ": " + problem);
			if (!outcome.problems.empty())
				continue;
			bool kept = false;
			double largestLack = -std::numeric_limits<double>::infinity();
			for (int t = outcome.bothFirst; t <= outcome.bothLast; ++t) {
				const double lack = formulaMargin(outcome, t) - gapAt(outcome, t);
				if (kept) {
					largestLack = std::max(largestLack, lack);
					const double change = std::fabs(formulaMargin(outcome, t) - formulaMargin(outcome, t - 1))
						+ std::fabs(gapAt(outcome, t) - gapAt(outcome, t - 1));
					if (lack > change + kEndMarginToleranceM) {
						failures.push_back(assertion + ": the follower is " + number(lack) + " m inside its margin at step " + std::to_string(t));
						break;
					}
				}
				kept = kept || lack <= 0.0;
			}
			if (!kept)
				failures.push_back(assertion + ": the follower never has its margin");
			if (item.variant.leaderSlowed || item.variant.leaderHeldFromSeconds >= 0.0)
				for (int t = kFastWindowFrom; t < kFastWindowTo; ++t) {
					const double deceleration = outcome.steps[static_cast<std::size_t>(t - 1)].speed - outcome.steps[static_cast<std::size_t>(t)].speed;
					if (deceleration > 0.5 * outcome.followerDeceleration) {
						failures.push_back(assertion + ": the follower brakes at " + number(deceleration) + " m/s2 behind the leader at its speed, at step "
							+ std::to_string(t));
						break;
					}
				}
			std::cout << assertion << ": smallest gap beyond the margin " << number(-largestLack) << " m, smallest gap " << number(smallestGap(outcome).first)
					  << " m\n";
		}
}

// The dynamic margin at level 4 when the leader brakes no harder in an emergency than in service, at 0.75 m/s2, and a breakdown stops it
// from 100 km/h; held from 420 s it passes the signal at 6 km while it brakes, and held from 429 s the follower does. The follower
// brakes as hard, or twice as hard. It never comes nearer than the minimum margin plus the errors of the two positions, and it is
// inside the whole margin by no more than it runs in one step: a braking in steps is shorter than v^2 / (2 b) and the parts for the
// delays follow the speeds one step later.
void checkDynamicMarginWhileBothBrake(const std::string& fixture, std::vector<std::string>& failures) {
	constexpr double kLeaderKmh = 100.0;
	constexpr double kHeldSeconds = 120.0;
	for (const double deceleration : {0.0, 1.5})
		for (const int heldFrom : {340, 412, 420, 429}) {
			Variant variant;
			variant.safetyMarginKind = "dynamic";
			variant.emergencyDecelerationMs2 = 0.75;
			variant.followerDecelerationMs2 = deceleration;
			variant.leaderHeldFromSeconds = heldFrom;
			variant.leaderHeldToSeconds = heldFrom + kHeldSeconds;
			const std::string assertion = std::string("level 4, dynamic margin, leader without a harder emergency brake")
				+ (deceleration > 0.0 ? ", follower braking at " + number(deceleration) + " m/s2" : "") + ", held from " + std::to_string(heldFrom) + " s";
			const Outcome outcome = runScenario(fixture, 4, kLeaderKmh, variant);
			for (const std::string& problem : outcome.problems)
				failures.push_back(assertion + ": " + problem);
			if (!outcome.problems.empty())
				continue;
			std::pair<double, int> beyondErrors{std::numeric_limits<double>::infinity(), -1};
			std::pair<double, int> beyondMargin = beyondErrors;
			for (int t = heldFrom; t < variant.leaderHeldToSeconds; ++t) {
				const SafetyMarginParts& parts = outcome.dynamicMargins[static_cast<std::size_t>(t)];
				beyondErrors = std::min(beyondErrors, {gapAt(outcome, t) - parts.constantM - parts.positionM, t});
				beyondMargin = std::min(beyondMargin, {gapAt(outcome, t) - parts.totalM() + outcome.steps[static_cast<std::size_t>(t)].speed, t});
			}
			for (const auto& [beyond, what] : {std::pair{beyondErrors, "the minimum margin plus the errors of the positions"},
					 std::pair{beyondMargin, "the whole margin less one step at its speed"}})
				if (beyond.first < -kEndMarginToleranceM)
					failures.push_back(assertion + ": the follower is " + number(-beyond.first) + " m inside " + what + " at step " + std::to_string(beyond.second));
			std::cout << assertion << ": smallest gap beyond the minimum margin and the errors " << number(beyondErrors.first)
					  << " m, beyond the whole margin less one step at its speed " << number(beyondMargin.first) << " m\n";
		}
}

// The dynamic margin on the gradients of checkGradients, where a leader stops for a breakdown near the change of gradient at 4 km, or
// at B where the routes split. The formula counts with braking on a level track, so a follower that a fall keeps from braking as
// hard as that can come inside it; the invariants check that it then brakes with full force. It keeps the margin of two standing
// trains in every run.
void checkDynamicMarginOnGradients(const std::string& fixture, std::vector<std::string>& failures) {
	double smallest = std::numeric_limits<double>::infinity();
	int runs = 0;
	for (const int level : {3, 4})
		for (const double gradient : {-0.03, -0.01, 0.01, 0.04})
			for (const auto& [heldFrom, deceleration] : {std::pair{260.0, 0.0}, std::pair{274.0, 0.5}, std::pair{284.0, 0.0}, std::pair{456.0, 0.5}}) {
				Variant variant;
				variant.safetyMarginKind = "dynamic";
				variant.followerDecelerationMs2 = deceleration;
				variant.gradient = gradient;
				variant.leaderHeldFromSeconds = heldFrom;
				variant.leaderHeldToSeconds = heldFrom + 60.0;
				variant.split = heldFrom > kSlowedFromSeconds;
				variant.gradientBreakKm = variant.split ? kSplitPosition / 1000 : 4.0;
				const std::string assertion = "level " + std::to_string(level) + ", dynamic margin, gradient " + number(gradient)
					+ (deceleration > 0.0 ? ", weaker follower" : "") + ", leader held from " + std::to_string(static_cast<int>(heldFrom)) + " s";
				const Outcome outcome = runScenario(fixture, level, kFastLeaderKmh, variant);
				++runs;
				for (const std::string& problem : outcome.problems)
					failures.push_back(assertion + ": " + problem);
				if (!outcome.problems.empty() || variant.split)
					continue;
				const auto [gap, step] = smallestGap(outcome);
				const double standing = outcome.authorityMargin + 2 * outcome.safetyMargin.positionErrorM(0.0);
				if (gap < standing)
					failures.push_back(assertion + ": the follower comes within " + number(gap) + " m of the leader at step " + std::to_string(step)
						+ ", inside the margin of two standing trains");
				smallest = std::min(smallest, gap);
			}
	std::cout << "dynamic margin on gradients: " << runs << " runs, smallest gap " << number(smallest) << " m\n";
}

// What the parameters of the dynamic margin do behind a leader at a constant speed, with the same error of the positions everywhere.
// A longer control delay of the follower and a longer communication delay add their difference to the headway. Without errors and
// delays and with emergency brakes as strong as the service brakes the follower runs as with the relative braking margin without a
// delay.
void checkDynamicMarginParameters(const std::string& fixture, std::vector<std::string>& failures) {
	const std::string assertion = "level 4, dynamic margin, leader at constant speed";
	const auto run = [&](Variant variant, const char* kind) {
		variant.safetyMarginKind = kind;
		variant.leaderSlowed = true;
		Outcome outcome = runScenario(fixture, 4, kFastLeaderKmh, variant);
		for (const std::string& problem : outcome.problems)
			failures.push_back(assertion + ": " + problem);
		return outcome;
	};
	Variant constantError;
	constantError.odometerErrorShare = 0.0;
	Variant slowControl = constantError;
	slowControl.followerControlDelaySeconds = 6.0;
	Variant lateData = constantError;
	lateData.communicationDelaySeconds = 3.0;
	Variant exact;
	exact.communicationDelaySeconds = exact.controlDelaySeconds = exact.odometerErrorM = exact.odometerErrorShare = 0.0;
	exact.emergencyDecelerationMs2 = 0.75;
	Variant noDelay;
	noDelay.delaySeconds = 0.0;
	const Outcome usual = run(constantError, "dynamic");
	const Outcome control = run(slowControl, "dynamic");
	const Outcome communication = run(lateData, "dynamic");
	const Outcome withoutErrors = run(exact, "dynamic");
	const Outcome relative = run(noDelay, "relative_braking");
	for (const Outcome* const outcome : {&usual, &control, &communication, &withoutErrors, &relative})
		if (!outcome->problems.empty() || outcome->bothLast < kFastWindowTo) {
			failures.push_back(assertion + ": the trains do not run together through the settled window");
			return;
		}
	const auto headway = [&](const Outcome& outcome) { return meanGap(outcome, kFastWindowFrom, kFastWindowTo) / outcome.leaderCruise; };
	constexpr double kHeadwayToleranceSeconds = 0.1;
	const double controlAdds = headway(control) - headway(usual);
	const double communicationAdds = headway(communication) - headway(usual);
	if (std::fabs(controlAdds - 5.0) > kHeadwayToleranceSeconds)
		failures.push_back(assertion + ": a control delay of 6 s instead of 1 s adds " + number(controlAdds) + " s to the headway");
	if (std::fabs(communicationAdds - 2.0) > kHeadwayToleranceSeconds)
		failures.push_back(assertion + ": a communication delay of 3 s instead of 1 s adds " + number(communicationAdds) + " s to the headway");
	constexpr double kSameRunM = 2.0;
	double difference = 0.0;
	for (int t = static_cast<int>(kSlowedFromSeconds); t <= std::min(withoutErrors.bothLast, relative.bothLast); ++t)
		difference = std::max(difference,
			std::fabs(withoutErrors.steps[static_cast<std::size_t>(t)].position - relative.steps[static_cast<std::size_t>(t)].position));
	if (difference > kSameRunM)
		failures.push_back(assertion + ": without errors and delays the follower is up to " + number(difference)
			+ " m away from where it is with the relative braking margin");
	std::cout << assertion << ": control delay 1 to 6 s adds " << number(controlAdds) << " s, communication delay 1 to 3 s adds " << number(communicationAdds)
			  << " s; without errors and delays at most " << number(difference) << " m from the relative braking margin\n";
}

// The leader stands at B with its tail less than the minimum margin past the start of a short block, so the tail is reported at that
// start. Its front, which shows where the tail lies, is not reported: the leader ends its run at B, or its head is 40 m past the border
// of level 0. The follower closes up to its margin and stops there.
void checkTailWithoutFront(const std::string& fixture, std::vector<std::string>& failures) {
	for (const int level : {3, 4})
		for (const char* const kind : {"fixed", "time_gap", "relative_braking", "dynamic"})
			for (const bool endsAtB : {true, false}) {
				Variant variant;
				variant.safetyMarginKind = kind;
				variant.leaderStopsAtB = true;
				variant.change = [endsAtB](SceneModel& scene) {
					layBlocks(scene, {2.0, 4.0, 6.0, endsAtB ? 7.92 : 7.9, endsAtB ? 8.0 : 7.96, 10.0, 12.0, 14.0, 16.0});
					for (SceneService& service : scene.services)
						if (service.id == "F1") {
							service.stops[1].dwellSeconds = 500.0;
							if (endsAtB) {
								service.route = "routeAB";
								service.stops.pop_back();
							}
						}
					if (!endsAtB)
						changeLevelAt(scene, 7.96, 0);
				};
				const std::string assertion = "level " + std::to_string(level) + ", " + kind + " margin, leader standing "
					+ (endsAtB ? "at the end of its route" : "with its head past the border of level 0");
				const Outcome outcome = runScenario(fixture, level, kFastLeaderKmh, variant);
				for (const std::string& problem : outcome.problems)
					failures.push_back(assertion + ": " + problem);
				if (!outcome.problems.empty())
					continue;
				const int standing = smallestGap(outcome).second + 1; // The follower comes nearest in the step before the first in which it stands.
				const double gap = gapAt(outcome, standing);
				const double beyond = gap - formulaMargin(outcome, standing);
				if (beyond < -kEndMarginToleranceM || beyond > 1.0)
					failures.push_back(assertion + ": the follower stands at a gap of " + number(gap) + " m at step " + std::to_string(standing) + ", "
						+ number(beyond) + " m beyond the margin");
				std::cout << assertion << ": the follower stands at a gap of " << number(gap) << " m, " << number(beyond) << " m beyond the margin\n";
			}
}

// Level 3 up to B and level 4 after it. A breakdown lets the leader pass B at 12 km/h, so slowly that the follower is within the
// coupling distance of its reported end while its own head is still at level 3. The follower couples once, when its head is at level 4
// too, and not again in every step before.
void checkCouplingPastBorder(const std::string& fixture, std::vector<std::string>& failures) {
	for (const char* const kind : {"fixed", "time_gap", "relative_braking", "dynamic"}) {
		Variant variant;
		variant.safetyMarginKind = kind;
		variant.change = [](SceneModel& scene) {
			changeLevelAt(scene, kSplitPosition / 1000.0, 4);
			SceneIncident slow{"slow-f1", IncidentType::TrainBreakdown, "F1", 440.0, 640.0};
			slow.hasReducedSpeed = true;
			slow.reducedSpeedKmh = 12.0;
			scene.scenarios[0].incidents.push_back(slow);
		};
		const std::string assertion = std::string("level 3 up to B and level 4 after it, ") + kind + " margin";
		const Outcome outcome = runScenario(fixture, 3, kFastLeaderKmh, variant);
		for (const std::string& problem : outcome.problems)
			failures.push_back(assertion + ": " + problem);
		if (outcome.couplings != 1)
			failures.push_back(assertion + ": the follower couples " + std::to_string(outcome.couplings) + " times");
		std::cout << assertion << ": " << outcome.couplings << " coupling\n";
	}
}

// Blocks of 100 m and a follower that brakes at 0.5 m/s2, whose braking distance from full speed is longer than the eight blocks after
// the one of its head. It stops in time behind a leader that a breakdown holds, with every kind of margin. With the largest errors of
// the positions that a case can have, the dynamic margin alone is longer than four blocks, and the follower keeps it in every step.
void checkShortBlocks(const std::string& fixture, std::vector<std::string>& failures) {
	const std::pair<const char*, double> margins[] = {{"fixed", 0.0}, {"time_gap", 0.0}, {"relative_braking", 0.0}, {"dynamic", 0.0}, {"dynamic", 100.0}};
	for (const int level : {3, 4})
		for (const auto& [kind, errorM] : margins) {
			Variant variant;
			variant.safetyMarginKind = kind;
			const double error = errorM;
			variant.followerDecelerationMs2 = 0.5;
			variant.leaderHeldFromSeconds = 260.0;
			variant.leaderHeldToSeconds = 500.0;
			if (error > 0.0)
				variant.odometerErrorM = error;
			variant.change = [error](SceneModel& scene) {
				scene.settings.safetyMarginGnssErrorM = error;
				std::vector<double> blockEnds;
				for (int block = 1; block <= 160; ++block)
					blockEnds.push_back(block / 10.0);
				layBlocks(scene, blockEnds);
			};
			const std::string assertion = "level " + std::to_string(level) + ", " + kind + " margin, blocks of 100 m"
				+ (error > 0.0 ? ", position errors of " + number(error) + " m" : "");
			const Outcome outcome = runScenario(fixture, level, kWindowLeaderKmh, variant);
			for (const std::string& problem : outcome.problems)
				failures.push_back(assertion + ": " + problem);
			if (!outcome.problems.empty())
				continue;
			const auto [gap, step] = smallestGap(outcome);
			if (gap < outcome.authorityMargin)
				failures.push_back(assertion + ": smallest gap " + number(gap) + " m at step " + std::to_string(step));
			for (int t = outcome.bothFirst; error > 0.0 && t <= outcome.bothLast; ++t)
				if (gapAt(outcome, t) < formulaMargin(outcome, t) - kEndMarginToleranceM) {
					failures.push_back(assertion + ": the follower is " + number(formulaMargin(outcome, t) - gapAt(outcome, t)) + " m inside its margin at step "
						+ std::to_string(t));
					break;
				}
			std::cout << assertion << ": smallest gap " << number(gap) << " m at step " << step << "\n";
		}
}

} // namespace

int main(int argc, char** argv) {
	QCoreApplication application(argc, argv);

	std::string fixture;
	bool trace = false;
	int traceLevel = -1;
	double leaderKmh = kSlowLeaderKmh;
	Variant variant;
	for (int i = 1; i < argc; ++i) {
		const std::string arg = argv[i];
		if (arg == "--fixture" && i + 1 < argc)
			fixture = argv[++i];
		else if (arg == "--leader" && i + 1 < argc)
			leaderKmh = std::atof(argv[++i]);
		else if (arg == "--trace-level" && i + 1 < argc)
			traceLevel = std::atoi(argv[++i]);
		else if (arg == "--stop-at-b")
			variant.leaderStopsAtB = true;
		else if (arg == "--both-stop-at-b")
			variant.leaderStopsAtB = variant.followerStopsAtB = true;
		else if (arg == "--split")
			variant.split = true;
		else if (arg == "--margin" && i + 1 < argc)
			variant.safetyMarginKind = argv[++i];
		else if (arg == "--time-gap" && i + 1 < argc)
			variant.timeGapSeconds = std::atof(argv[++i]);
		else if (arg == "--delay" && i + 1 < argc)
			variant.delaySeconds = std::atof(argv[++i]);
		else if (arg == "--follower-deceleration" && i + 1 < argc)
			variant.followerDecelerationMs2 = std::atof(argv[++i]);
		else if (arg == "--slowed")
			variant.leaderSlowed = true;
		else if (arg == "--gradient" && i + 2 < argc) {
			variant.gradient = std::atof(argv[++i]);
			variant.gradientBreakKm = std::atof(argv[++i]);
		} else if (arg == "--follower-limit" && i + 1 < argc)
			variant.followerLimitKmh = std::atof(argv[++i]);
		else if (arg == "--held" && i + 2 < argc) {
			variant.leaderHeldFromSeconds = std::atof(argv[++i]);
			variant.leaderHeldToSeconds = std::atof(argv[++i]);
		} else if (arg == "--leader-length" && i + 1 < argc)
			variant.leaderLengthM = std::atof(argv[++i]);
		else if (arg == "--coupling-distance" && i + 1 < argc)
			variant.couplingDistanceM = std::atof(argv[++i]);
		else if (arg == "--coupling-services" && i + 1 < argc) {
			std::istringstream services(argv[++i]);
			for (std::string service; std::getline(services, service, ',');)
				variant.couplingServices.push_back(service);
		} else if (arg == "--trace")
			trace = true;
		else {
			std::cerr << "unknown argument '" << arg << "'\n";
			return 2;
		}
	}
	if (fixture.empty()) {
		std::cerr << "usage: test_virtual_coupling --fixture DIR [--trace] [--trace-level N [--leader KMH] [--stop-at-b] [--both-stop-at-b] [--split] "
					 "[--coupling-distance M] [--coupling-services A,B] [--margin KIND] [--time-gap S] [--delay S] [--follower-deceleration MS2] [--slowed] [--held FROM TO] [--follower-limit KMH] [--gradient G KM]]\n";
		return 2;
	}

	if (traceLevel >= 0) {
		const Outcome outcome = runScenario(fixture, traceLevel, leaderKmh, variant);
		printTrace(outcome);
		for (const std::string& problem : outcome.problems)
			std::cout << "problem: " << problem << "\n";
		return 0;
	}
	std::vector<std::string> failures;
	checkCoupling(fixture, trace, failures);
	for (const double kmh : {54.0, kFastLeaderKmh, 90.0})
		checkCouplesWhileRunning(fixture, kmh, failures);
	for (const double kmh : {kSlowLeaderKmh, 54.0, kFastLeaderKmh, 90.0}) {
		checkMarginToLastStop(fixture, kmh, {}, ", to its last stop", failures);
		Variant braking;
		braking.leaderStopsAtB = true;
		checkMarginToLastStop(fixture, kmh, braking, ", stopping at B", failures);
		Variant bothStop;
		bothStop.leaderStopsAtB = bothStop.followerStopsAtB = true;
		checkMarginToLastStop(fixture, kmh, bothStop, ", both stopping at B", failures);
	}
	for (const char* const kind : {"fixed", "dynamic"})
		checkSplitRoutes(fixture, kind, failures);
	checkShortLeaderCruises(fixture, failures);
	checkTailWithoutFront(fixture, failures);
	checkCouplingPastBorder(fixture, failures);
	checkShortBlocks(fixture, failures);
	checkBlockLevel(fixture, 3, failures);
	checkCouplingDistance(fixture, failures);
	checkCouplingLimits(fixture, failures);
	for (const char* const kind : {"fixed", "dynamic"})
		checkCouplingServices(fixture, kind, failures);
	checkGrowingMargins(fixture, failures);
	checkGrowingMarginApproach(fixture, failures);
	checkWeakerFollower(fixture, failures);
	checkGrowingMarginKeepsMinimum(fixture, failures);
	checkGrowingMarginKeepsOwnStop(fixture, failures);
	checkGradients(fixture, failures);
	checkDynamicMargin(fixture, failures);
	checkDynamicMarginWhileBothBrake(fixture, failures);
	checkDynamicMarginOnGradients(fixture, failures);
	checkDynamicMarginParameters(fixture, failures);
	for (const std::string& failure : failures)
		std::cerr << "FAIL virtual coupling " << failure << "\n";
	if (!failures.empty())
		return 1;
	std::cout << "PASS virtual coupling\n";
	return 0;
}
