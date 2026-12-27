// The separations and safety margins of the trains that follow each other at levels 3 and 4 (simulation/TrainSeparation.h).
//
// The separations are worked out here for trains whose positions are set by hand on the routes of the fixtures line and crossovers.
// Convoys on the line fixture then run at both levels with every kind of margin: a train records the margin that it kept in the step,
// and its separation is the difference of the two trajectories.

#include "app/DispatchController.h"
#include "scene/SceneModel.h"
#include "simulation/InitialParameters.h"
#include "simulation/RollingStock.h"
#include "simulation/Signalling.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"
#include "simulation/TrainSeparation.h"
#include "support/ConvoyScene.h"
#include "util/TrajectoryUtil.h"
#ifdef signals
#undef signals
#endif

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

// Keeps what the simulation prints out of the test output.
class CoutSilencer {
public:
	CoutSilencer() : m_saved(std::cout.rdbuf(m_sink.rdbuf())) {}
	~CoutSilencer() { std::cout.rdbuf(m_saved); }
	CoutSilencer(const CoutSilencer&) = delete;
	CoutSilencer& operator=(const CoutSilencer&) = delete;

private:
	std::ostringstream m_sink;
	std::streambuf* m_saved;
};

// Every train that is set by hand runs at this speed (m/s) and has this length (m) and this many steps.
constexpr double kSpeedMs = 10.0;
constexpr double kLengthM = 100.0;
constexpr int kSteps = 10;

// A run with the infrastructure of scene and without trains; null when it does not build.
std::unique_ptr<SimulationRun> runWithoutTrains(const SceneModel& scene) {
	const CoutSilencer silencer;
	auto run = std::make_unique<SimulationRun>();
	return hasErrors(buildInfrastructureAndSignallingFromScene(*run, scene)) ? nullptr : std::move(run);
}

// Adds a train to run that has its front frontM metres along the route with the ID route in step 0.
void addTrain(SimulationRun& run, const std::string& name, const std::string& route, double frontM) {
	Train train;
	train.trainDescription = name;
	train.operatingCode = "code " + name;
	train.serviceId = "service " + name;
	train.serviceOccurrence = 2;
	train.train_length = kLengthM;
	const std::vector<Route>& routes = run.infra.routes;
	train.indexOfRoute = static_cast<int>(
		std::find_if(routes.begin(), routes.end(), [&](const Route& candidate) { return candidate.ID == route; }) - routes.begin());
	train.earliestActiveTrajectoryIndex = 0;
	train.End_Time = kSteps - 1;
	for (int step = 0; step < kSteps; ++step)
		train.instant_spatial_position.push_back(frontM + kSpeedMs * step);
	run.trains.push_back(train);
}

// Records in the first train of run that the train with index trainAhead was ahead of it from step first to step last.
void recordAhead(SimulationRun& run, int trainAhead, int first = 0, int last = kSteps - 1) {
	for (int step = first; step <= last; ++step) {
		SeparationSample sample;
		sample.step = step;
		sample.trainAhead = trainAhead;
		sample.signallingLevel = 3;
		run.trains.front().separationSamples.push_back(sample);
	}
}

// Every sample of the first train of run has the separation expected (m).
void compareSeparations(const SimulationRun& run, double expected) {
	const std::vector<SeparationSample> samples = trainSeparations(run, run.trains.front());
	QCOMPARE(samples.size(), run.trains.front().separationSamples.size());
	for (const SeparationSample& sample : samples)
		QVERIFY2(std::abs(sample.separationM - expected) < 0.01,
			("step " + std::to_string(sample.step) + ": " + std::to_string(sample.separationM) + " m instead of " + std::to_string(expected)).c_str());
}

// Adds a route over blocks to scene.
void addRoute(SceneModel& scene, const std::string& id, const std::vector<std::string>& blocks) {
	SceneRoute route;
	route.id = id;
	route.blocks = blocks;
	scene.routes.push_back(route);
}

// The scene of a fixture; one with errors has no routes.
SceneModel fixtureScene(const char* name) {
	const SceneLoadResult loaded = loadScene(std::string(EGTRAIN_TEST_SOURCE_DIR) + "/fixtures/scenes/" + name);
	return hasErrors(loaded.diagnostics) ? SceneModel{} : loaded.scene;
}

// A run of scene that is ready for its first step; null when it does not build.
std::unique_ptr<SimulationRun> preparedRun(const SceneModel& scene) {
	std::unique_ptr<SimulationRun> run = runWithoutTrains(scene);
	const CoutSilencer silencer;
	if (!run || hasErrors(buildOperationsFromScene(*run, scene, "baseline")))
		return nullptr;
	run->settings = initial_variables;
	return run;
}

// Runs the first steps steps of run.
void runSteps(SimulationRun& run, int steps) {
	const CoutSilencer silencer;
	TrainMovementOrder order(run);
	for (int step = 0; step < steps; ++step)
		runSimulationStep(run, step, order);
}

// Runs the stages after the steps of run, which write its files below folder.
void writeFiles(SimulationRun& run, const std::filesystem::path& folder) {
	const CoutSilencer silencer;
	std::filesystem::create_directories(folder / "TrainTrajectories");
	std::filesystem::create_directories(folder / "PassengerStatus");
	run.settings.OutputMainFolder = folder.string();
	runSimulationPostprocessing(run, [] { return false; });
}

// The lines of the file at path; empty when it does not exist.
std::vector<std::string> linesOf(const std::filesystem::path& path) {
	std::ifstream file(path, std::ios::binary);
	std::vector<std::string> lines;
	for (std::string line; std::getline(file, line);)
		lines.push_back(line);
	return lines;
}

// True when train is on the track at the end of step.
bool inNetwork(const Train& train, int step) {
	return step >= 0 && train.earliestActiveTrajectoryIndex >= 0
		&& isValidTrajectorySample(step, train.earliestActiveTrajectoryIndex, train.End_Time, static_cast<int>(train.instant_spatial_position.size()),
			train.instant_spatial_position[static_cast<std::size_t>(step)]);
}

} // namespace

class TestTrainSeparation : public QObject {
	Q_OBJECT

private slots:
	void initTestCase();
	void overASectionBorder();
	void onAReversedRoute();
	void overASwitchIntoAnotherRoute();
	void overASwitchFromAnotherRoute();
	void acrossAJumpInTheCoordinates();
	void afterAChangeOfTheTrainAheadAndAGap();
	void whileTheTrainAheadEntersAndLeaves();
	void writesARowForEachStep();
	void recordsTheMarginThatTheTrainKept_data();
	void recordsTheMarginThatTheTrainKept();
	void whenATrainComesBetweenAPair();
	void takesTheNearerRearEnd_data();
	void takesTheNearerRearEnd();
	void writesNoFileWithoutATrainAhead_data();
	void writesNoFileWithoutATrainAhead();
	void aStoppedRunWritesItsSteps();
	void aRunReplacesTheFileOfTheLast();

private:
	SceneModel m_line;		 // The fixture line: a track of 16 km in blocks of 2 km, with a route in each direction.
	SceneModel m_crossovers; // The fixture crossovers, where route0 leaves the track T0 over a switch at 2.1 km.
};

void TestTrainSeparation::initTestCase() {
	m_line = fixtureScene("line");
	m_crossovers = fixtureScene("crossovers");
	QVERIFY(!m_line.routes.empty());
	QVERIFY(!m_crossovers.routes.empty());
	addRoute(m_line, "fromB", {"4-B0", "5-B0", "6-B0", "7-B0"});
	addRoute(m_line, "reversedFromB", {"3-B0", "2-B0", "1-B0", "0-B0"});
	addRoute(m_crossovers, "straight", {"0-T0", "1-T0", "2-T0", "3-T0", "4-T0", "5-T0", "6-T0", "7-T0", "8-T0"});
	addRoute(m_crossovers, "track4", {"0-T4", "1-T4", "2-T4"});
	addRoute(m_crossovers, "track0Back", {"8-T0", "7-T0", "6-T0"});
}

// Both trains cross a border between two blocks in step 5.
void TestTrainSeparation::overASectionBorder() {
	const std::unique_ptr<SimulationRun> run = runWithoutTrains(m_line);
	QVERIFY(run != nullptr);
	addTrain(*run, "follower", "route0", 1950);
	addTrain(*run, "leader", "route0", 4050);
	recordAhead(*run, 1);
	compareSeparations(*run, 2000);
}

// Route route1 counts from the end of the line at 16 km and reversedFromB from 8 km, so 6950 m on the one is the place 9050 m of the
// line, and the rear at 950 m on the other is the place 7050 m.
void TestTrainSeparation::onAReversedRoute() {
	const std::unique_ptr<SimulationRun> run = runWithoutTrains(m_line);
	QVERIFY(run != nullptr);
	addTrain(*run, "follower", "route1", 6950);
	addTrain(*run, "leader", "reversedFromB", 1050);
	recordAhead(*run, 1);
	compareSeparations(*run, 2000);
}

// The rear of the train ahead runs over the switch at 2100 m in step 5, on the route that turns off there and on the one that does not.
void TestTrainSeparation::overASwitchIntoAnotherRoute() {
	for (const auto& [own, other] : {std::pair{"straight", "route0"}, std::pair{"route0", "straight"}}) {
		const std::unique_ptr<SimulationRun> run = runWithoutTrains(m_crossovers);
		QVERIFY(run != nullptr);
		addTrain(*run, "follower", own, 1500);
		addTrain(*run, "leader", other, 2150);
		recordAhead(*run, 1);
		compareSeparations(*run, 550);
	}
}

// The track T4 begins before the switch at 2250 m where route0 comes onto it, and T0 begins, for a train that runs back on it, before
// the switch at 2100 m where route1 does. The rear of the train ahead is at the switch or runs over it.
void TestTrainSeparation::overASwitchFromAnotherRoute() {
	struct Pair {
		const char* own;
		double ownM;
		const char* other;
		double otherM;
		double separationM;
	};
	// Route route1 counts from the end of T4 at 5 km and track0Back from the end of T0 at 2.25 km.
	for (const Pair& pair : {Pair{"track4", 2050, "route0", 2350, 200}, Pair{"route0", 2150, "track4", 2350, 100}, Pair{"track0Back", 20, "route1", 2990, 120}}) {
		const std::unique_ptr<SimulationRun> run = runWithoutTrains(m_crossovers);
		QVERIFY(run != nullptr);
		addTrain(*run, "follower", pair.own, pair.ownM);
		addTrain(*run, "leader", pair.other, pair.otherM);
		recordAhead(*run, 1);
		compareSeparations(*run, pair.separationM);
	}
}

// The positions of one route jump by 5 km between the fourth and the fifth block, as they do between two regions of a line.
void TestTrainSeparation::acrossAJumpInTheCoordinates() {
	for (const bool followerJumps : {false, true}) {
		const std::unique_ptr<SimulationRun> run = runWithoutTrains(m_line);
		QVERIFY(run != nullptr);
		Route jump = run->infra.routes.front();
		jump.ID = "jump";
		for (std::size_t index = 4; index < jump.sequence_of_block_sections.size(); ++index) {
			jump.sequence_of_block_sections[index].start_node.X += 5;
			jump.sequence_of_block_sections[index].end_node.X += 5;
		}
		run->infra.routes.push_back(jump);
		addTrain(*run, "follower", followerJumps ? "jump" : "route0", followerJumps ? 14000 : 9000);
		addTrain(*run, "leader", followerJumps ? "route0" : "jump", followerJumps ? 10150 : 15150);
		recordAhead(*run, 1);
		compareSeparations(*run, 1050);

		if (followerJumps)
			continue;
		// The rear of the train ahead passes the jump in step 5.
		run->trains.clear();
		addTrain(*run, "follower", "route0", 7000);
		addTrain(*run, "leader", "jump", 8050);
		for (std::size_t step = 5; step < kSteps; ++step)
			run->trains.back().instant_spatial_position[step] += 5000;
		recordAhead(*run, 1);
		compareSeparations(*run, 950);
	}
}

// Behind one train in the steps 0 to 2, behind none in 3 and 4, and behind another one from 5 on.
void TestTrainSeparation::afterAChangeOfTheTrainAheadAndAGap() {
	const std::unique_ptr<SimulationRun> run = runWithoutTrains(m_line);
	QVERIFY(run != nullptr);
	addTrain(*run, "follower", "route0", 1000);
	addTrain(*run, "near", "route0", 1600);
	addTrain(*run, "far", "route0", 7600);
	recordAhead(*run, 1, 0, 2);
	recordAhead(*run, 2, 5, 9);
	const std::vector<SeparationSample> samples = trainSeparations(*run, run->trains.front());
	QCOMPARE(samples.size(), std::size_t(8));
	for (const SeparationSample& sample : samples) {
		QCOMPARE(sample.trainAhead, sample.step < 3 ? 1 : 2);
		QCOMPARE(sample.separationM, sample.step < 3 ? 500.0F : 6500.0F);
	}
}

// The train ahead enters at the start of its route, 8 km along the route of the follower, and reports the start of its route until its
// rear has passed it, in step 6. It leaves the network after step 7 and has no position then.
void TestTrainSeparation::whileTheTrainAheadEntersAndLeaves() {
	const std::unique_ptr<SimulationRun> run = runWithoutTrains(m_line);
	QVERIFY(run != nullptr);
	addTrain(*run, "follower", "route0", 6000);
	addTrain(*run, "leader", "fromB", 8040);
	run->trains[1].End_Time = 7;
	run->trains[1].instant_spatial_position[8] = run->trains[1].instant_spatial_position[9] = -9999;
	recordAhead(*run, 1);
	const std::vector<SeparationSample> samples = trainSeparations(*run, run->trains.front());
	QCOMPARE(samples.size(), std::size_t(kSteps));
	for (const SeparationSample& sample : samples) {
		const double follower = 6000 + kSpeedMs * sample.step;
		if (sample.step <= 7)
			QCOMPARE(sample.separationM, static_cast<float>(std::max(8000.0, 7940 + kSpeedMs * sample.step) - follower));
		else
			QVERIFY(std::isnan(sample.separationM));
	}
}

// The parts of the margin add up to its column, and a separation that is not known leaves its field empty.
void TestTrainSeparation::writesARowForEachStep() {
	const std::unique_ptr<SimulationRun> run = runWithoutTrains(m_line);
	QVERIFY(run != nullptr);
	addTrain(*run, "follower", "route0", 1000);
	addTrain(*run, "leader, long", "route0", 1600.25);
	recordAhead(*run, 1, 3, 4);
	run->trains[1].End_Time = 3;
	SeparationSample& first = run->trains.front().separationSamples.front();
	first.constantM = 50;
	first.positionErrorM = 10.5F;
	first.communicationDelayM = 2;
	first.controlDelayM = 1.25F;
	first.brakingM = 30;
	first.speedDependentM = 0.1F;
	QTemporaryDir folder;
	printTrainSeparations(*run, folder.path().toStdString());
	const std::vector<std::string> lines = linesOf(folder.filePath("TrainSeparation.csv").toStdString());
	QCOMPARE(lines.size(), std::size_t(3));
	QCOMPARE(lines[0],
		std::string("Train,Operating code,Service ID,Occurrence,Time[s],Position[m],Signalling level,Train ahead,Separation[m],Margin[m],"
					"Constant part[m],Position error part[m],Communication delay part[m],Control delay part[m],Braking part[m],Speed-dependent part[m]"));
	QCOMPARE(lines[1], std::string("follower,code follower,service follower,2,3,1030,3,\"leader, long\",500.25,93.85,50,10.5,2,1.25,30,0.1"));
	QCOMPARE(lines[2], std::string("follower,code follower,service follower,2,4,1040,3,\"leader, long\",,0,0,0,0,0,0,0"));

	// A folder in the place of the file fails the run, as with the other files.
	QTemporaryDir blocked;
	QVERIFY(QDir().mkpath(blocked.filePath("TrainSeparation.csv")));
	QVERIFY_THROWS_EXCEPTION(std::runtime_error, printTrainSeparations(*run, blocked.path().toStdString()));
}

void TestTrainSeparation::recordsTheMarginThatTheTrainKept_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("kind");
	QTest::addColumn<QString>("service");
	for (const int level : {3, 4})
		for (const char* const kind : {"fixed", "time_gap", "relative_braking", "dynamic"})
			QTest::addRow("level %d, %s", level, kind) << level << QString::fromLatin1(kind) << QStringLiteral("F1");
	QTest::newRow("level 4, dynamic, reversed route") << 4 << QStringLiteral("dynamic") << QStringLiteral("R1");
}

// Every train of a convoy of three records a sample in each step in which the train before it is on the track, with the margin for its
// speed at the end of the step behind a leader as it was one step before. The first train breaks down on the way, and the others stop
// behind it within 0.1 m of the margin that they recorded. Later the third breaks down and stands while the others run on.
void TestTrainSeparation::recordsTheMarginThatTheTrainKept() {
	QFETCH(int, level);
	QFETCH(QString, kind);
	QFETCH(QString, service);
	SceneModel scene = convoyScene(m_line, service.toStdString(), 3, level, kind.toStdString());
	// The second train brakes less hard than the first.
	SceneTrainUnit weak = scene.trainUnits.front();
	weak.id = "weak";
	weak.physical.max_deceleration_ms2 = 0.5;
	scene.trainUnits.push_back(weak);
	scene.compositions.push_back({"weak", {"weak"}});
	scene.services[1].composition = "weak";
	const SceneIncident first{"first", IncidentType::TrainBreakdown, "C1", 400.0, 700.0};
	const SceneIncident third{"third", IncidentType::TrainBreakdown, "C3", 900.0, 960.0};
	scene.scenarios.front().incidents = {first, third};
	const std::unique_ptr<SimulationRun> run = preparedRun(scene);
	QVERIFY(run != nullptr);
	QCOMPARE(run->numTrains, 3);
	const SafetyMarginRule& rule = run->settings.safetyMargin;
	const double minimum = run->settings.endOfAuthorityMarginM;

	const CoutSilencer silencer;
	TrainMovementOrder order(*run);
	const Train& held = run->trains.back();
	for (int step = 0; step < static_cast<int>(run->settings.times); ++step) {
		const double received = held.Last_Received_MA.RelativePosEoA;
		const double coupling = held.Predicted_MA_To_CoupleAt.RelativePosEoA;
		runSimulationStep(*run, step, order);
		// Where the breakdown holds it, the third train keeps the authorities that it received.
		if (step >= third.startSeconds && step < third.endSeconds && held.instant_train_speed[static_cast<std::size_t>(step - 1)] == 0) {
			QCOMPARE(held.Last_Received_MA.RelativePosEoA, received);
			QCOMPARE(held.Predicted_MA_To_CoupleAt.RelativePosEoA, coupling);
		}
		for (int index = 1; index < run->numTrains; ++index) {
			const Train& follower = run->trains[static_cast<std::size_t>(index)];
			const Train& leader = run->trains[static_cast<std::size_t>(index - 1)];
			const std::string what = follower.trainDescription + " in step " + std::to_string(step);
			const bool recorded = !follower.separationSamples.empty() && follower.separationSamples.back().step == step;
			QVERIFY2(recorded == (inNetwork(follower, step) && inNetwork(leader, step - 1)), what.c_str());
			if (!recorded)
				continue;
			const SeparationSample& sample = follower.separationSamples.back();
			QCOMPARE(sample.trainAhead, index - 1);
			QCOMPARE(sample.signallingLevel, level);
			QCOMPARE(sample.constantM, static_cast<float>(minimum));
			double margin = follower.safetyMarginParts(leader, step, level).totalM();
			if (rule.kind != SafetyMarginKind::Dynamic) {
				const double speed = follower.instant_train_speed[static_cast<std::size_t>(step)];
				const double leaderSpeed = leader.instant_train_speed[static_cast<std::size_t>(step - 1)];
				const bool coupled = follower.IsTrainInFollowingMode && !follower.IsInUnintentionalDecoupling;
				margin = rule.brakingMarginM(minimum, std::min(speed, leaderSpeed), follower.max_train_decelaration, leaderSpeed, leader.max_train_decelaration)
					+ rule.speedMarginM(coupled ? std::max(speed, leaderSpeed) : speed);
			}
			QVERIFY2(std::abs(sample.marginM() - margin) < 0.001, what.c_str());
		}
	}

	for (int index = 1; index < run->numTrains; ++index) {
		const Train& follower = run->trains[static_cast<std::size_t>(index)];
		const Train& leader = run->trains[static_cast<std::size_t>(index - 1)];
		const std::vector<SeparationSample> samples = trainSeparations(*run, follower);
		QCOMPARE_GT(samples.size(), std::size_t(400));
		float standing = std::numeric_limits<float>::infinity(); // The least separation beyond the margin of the standing train.
		bool braking = false;
		for (const SeparationSample& sample : samples) {
			const std::string what = follower.trainDescription + " in step " + std::to_string(sample.step);
			const auto step = static_cast<std::size_t>(sample.step);
			if (!inNetwork(leader, sample.step)) {
				QVERIFY2(std::isnan(sample.separationM), what.c_str());
				continue;
			}
			const double separation = std::max(0.0, leader.instant_spatial_position[step] - leader.train_length) - follower.instant_spatial_position[step];
			QVERIFY2(std::abs(sample.separationM - separation) < 0.01, what.c_str());
			// The last step before a stop can end at the stopping point with a little speed left.
			const double speed = follower.instant_train_speed[step];
			QVERIFY2(sample.separationM > sample.marginM() - speed * timestep - 0.01, what.c_str());
			if (speed < 0.001)
				standing = std::min(standing, sample.separationM - sample.marginM());
			braking = braking || sample.brakingM > 0;
		}
		QCOMPARE_LT(standing, 0.1F);
		// The braking part of the relative braking margin is there behind a train that brakes harder. The dynamic margin has one at
		// level 4 only, since a train at level 3 keeps its whole braking distance beside the margin.
		QCOMPARE(braking, kind == QStringLiteral("dynamic") ? level == 4 : index == 1 && kind == QStringLiteral("relative_braking"));
	}
}

// The second train is coupled to the first when breakdowns stop both. It is still held when the first runs on and the third enters at B,
// between the two. From then on the third is the train ahead of the second: while that still counts as coupled, and also when it runs on
// and has lost its coupling, though the first stays its leader until it leaves the network.
void TestTrainSeparation::whenATrainComesBetweenAPair() {
	SceneModel scene = convoyScene(m_line, "F1", 3, 4, "fixed");
	SceneService& third = scene.services.back();
	third.route = "fromB";
	third.entryTimeSeconds = 700.0;
	SceneStop& start = third.stops.front();
	start.stationId = "B";
	start.platformId = "B.platform.1";
	start.plannedDepartureSeconds = third.entryTimeSeconds;
	scene.scenarios.front().incidents = {
		{"first", IncidentType::TrainBreakdown, "C1", 400.0, 500.0}, {"second", IncidentType::TrainBreakdown, "C2", 450.0, 800.0}};
	const std::unique_ptr<SimulationRun> run = preparedRun(scene);
	QVERIFY(run != nullptr);
	QCOMPARE(run->numTrains, 3);

	const CoutSilencer silencer;
	TrainMovementOrder order(*run);
	const Train& second = run->trains[1];
	// Behind the third with the first still as its leader: while it counts as coupled, and after it lost the coupling.
	bool coupled = false;
	bool lost = false;
	for (int step = 0; step < static_cast<int>(run->settings.times); ++step) {
		runSimulationStep(*run, step, order);
		if (second.separationSamples.empty() || second.separationSamples.back().step != step)
			continue;
		const bool between = inNetwork(run->trains[2], step - 1);
		QCOMPARE(second.separationSamples.back().trainAhead, between ? 2 : 0);
		if (between && second.LeadingTrainInFollowingMode == run->trains[0].trainDescription)
			(second.IsInUnintentionalDecoupling ? lost : coupled) = true;
	}
	QVERIFY(coupled);
	QVERIFY(lost);
}

void TestTrainSeparation::takesTheNearerRearEnd_data() {
	QTest::addColumn<double>("nearHead");
	QTest::addColumn<int>("nearLength");
	QTest::addColumn<QString>("farRoute");
	QTest::addColumn<double>("farHead");
	QTest::addColumn<int>("farLength");
	// The rear ends of two trains at a join are 5 m and 30 m beyond the start of a block, and both report that start.
	QTest::newRow("both report the same position") << 8025.0 << 20 << "route0" << 8050.0 << 20;
	// The rear end of the long train counts at the start of its route at 8 km, though its length reaches 7.8 km.
	QTest::newRow("a long train enters beyond") << 7950.0 << 70 << "fromB" << 8100.0 << 300;
}

// The train ahead is the one with the nearer rear end, whichever of the two reports first.
void TestTrainSeparation::takesTheNearerRearEnd() {
	QFETCH(double, nearHead);
	QFETCH(int, nearLength);
	QFETCH(QString, farRoute);
	QFETCH(double, farHead);
	QFETCH(int, farLength);
	SceneModel scene = m_line;
	SceneSignallingArea area;
	area.id = "area.line";
	area.endKm = 16.0;
	area.level = 3;
	scene.signallingAreas = {area};
	const std::string farRouteId = farRoute.toStdString();
	for (const int nearer : {1, 2}) {
		const std::unique_ptr<SimulationRun> run = runWithoutTrains(scene);
		QVERIFY(run != nullptr);
		addTrain(*run, "follower", "route0", 7000);
		for (const int index : {1, 2})
			addTrain(*run, index == nearer ? "near" : "far", index == nearer ? "route0" : farRouteId.c_str(), index == nearer ? nearHead : farHead);
		run->numTrains = 3;
		for (Train& train : run->trains) {
			train.run_ = run.get();
			train.train_length = nearLength;
			train.CanEnter = true;
			train.OutOfSimulation = false;
			train.instant_train_speed.assign(kSteps, kSpeedMs);
			train.instant_block_section_occupied.assign(kSteps, 0);
		}
		run->trains[static_cast<std::size_t>(3 - nearer)].train_length = farLength;
		ReportAllTrainPositionsToRBC(*run, 0, run->settings.endOfAuthorityMarginM);
		Train& follower = run->trains.front();
		follower.recordTrainAheadWhileHeld(1);
		QCOMPARE(follower.separationSamples.size(), std::size_t(1));
		QCOMPARE(follower.separationSamples.front().trainAhead, nearer);
	}
}

void TestTrainSeparation::writesNoFileWithoutATrainAhead_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<int>("trains");
	QTest::addColumn<bool>("meetsAnother");
	QTest::newRow("two trains at level 0") << 0 << 2 << false;
	QTest::newRow("one train at level 3") << 3 << 1 << false;
	QTest::newRow("two trains towards each other at level 3") << 3 << 1 << true;
}

void TestTrainSeparation::writesNoFileWithoutATrainAhead() {
	QFETCH(int, level);
	QFETCH(int, trains);
	QFETCH(bool, meetsAnother);
	SceneModel scene = convoyScene(m_line, "F1", trains, level, "dynamic");
	if (meetsAnother) {
		scene.services.push_back(convoyScene(m_line, "R1", 1, level, "dynamic").services.front());
		scene.services.back().id = scene.services.back().operatingCode = "towards";
	}
	const std::unique_ptr<SimulationRun> run = preparedRun(scene);
	QVERIFY(run != nullptr);
	QCOMPARE(run->trains.size(), scene.services.size());
	runSteps(*run, static_cast<int>(run->settings.times));
	for (const Train& train : run->trains)
		QCOMPARE(train.separationSamples.capacity(), std::size_t(0));
	QTemporaryDir folder;
	const std::filesystem::path files = folder.path().toStdString();
	writeFiles(*run, files);
	QVERIFY(std::filesystem::exists(files / "TrainTrajectories" / "Computing_Times.txt"));
	QVERIFY(!std::filesystem::exists(files / "TrainTrajectories" / "TrainSeparation.csv"));
}

// The steps that were not taken leave no rows.
void TestTrainSeparation::aStoppedRunWritesItsSteps() {
	const std::unique_ptr<SimulationRun> run = preparedRun(convoyScene(m_line, "F1", 2, 4, "dynamic"));
	QVERIFY(run != nullptr);
	constexpr int kTaken = 400;
	runSteps(*run, kTaken);
	const std::vector<SeparationSample>& samples = run->trains[1].separationSamples;
	QVERIFY(!samples.empty());
	QCOMPARE(samples.back().step, kTaken - 1);
	QTemporaryDir folder;
	const std::filesystem::path files = folder.path().toStdString();
	writeFiles(*run, files);
	const std::vector<std::string> lines = linesOf(files / "TrainTrajectories" / "TrainSeparation.csv");
	QCOMPARE(lines.size(), samples.size() + 1);
	QVERIFY2(lines.back().find("C2-1,C2,C2,1," + std::to_string(kTaken - 1) + ",") == 0, lines.back().c_str());
}

// A run without a train ahead does not leave the file of an earlier run in its output folder.
void TestTrainSeparation::aRunReplacesTheFileOfTheLast() {
	QTemporaryDir folder;
	const CoutSilencer silencer;
	const std::filesystem::path file = std::filesystem::path(folder.path().toStdString()) / "TrainTrajectories" / "TrainSeparation.csv";
	for (const int level : {4, 0}) {
		initial_variables.OutputMainFolder = folder.path().toStdString();
		QVERIFY(!hasErrors(simulation.prepareScene(convoyScene(m_line, "F1", 2, level, "fixed"))));
		simulation.runSimulation();
		QVERIFY(simulation.lastRunCompleted());
		QCOMPARE(std::filesystem::exists(file), level == 4);
	}
}

QTEST_GUILESS_MAIN(TestTrainSeparation)
#include "test_trainseparation.moc"
