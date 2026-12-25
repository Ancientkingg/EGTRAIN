// The mass of the passengers on board in the mass of a train.
//
// The values of a train with passengers are compared with formulas worked out by hand. The runs use the fixtures of
// tests/fixtures/scenes with a station P, where a hundred passengers board. They have no mass in one run and 200 kg each in the
// other, 20 t on a train of 151 t. The stops take as long in both, so that only the mass differs.

#include "characterization/SplitJoinScene.h"
#include "characterization/VirtualCouplingInvariants.h"
#include "scene/SceneModel.h"
#include "simulation/Infrastructure.h"
#include "simulation/InitialParameters.h"
#include "simulation/Passengers.h"
#include "simulation/RollingStock.h"
#include "simulation/Signalling.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"

#include <QObject>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kBaseTime = 7 * 3600.0; // of the fixtures
constexpr int kRiders = 100;
constexpr double kRiderKg = 200.0;
constexpr double kUnitDeceleration = 0.75; // of the unit of the fixtures, in m/s2

// The places of the stops after A in the timetables of T1, F1 and F2.
constexpr int kStopP = 1;
constexpr int kStopB = 2;
constexpr int kStopC = 3;

class CoutSilencer {
public:
	CoutSilencer() : m_saved(std::cout.rdbuf(m_sink.rdbuf())) {}
	~CoutSilencer() { std::cout.rdbuf(m_saved); }

private:
	std::ostringstream m_sink;
	std::streambuf* m_saved;
};

// The stop at P, before the stop at B.
SceneStop stopAtP(double arrival) {
	return {"P", "P.platform.1", true, true, arrival, arrival + 60, 60};
}

// A fixture in one signalling area of the level, with station P on this node, where T1, F1 and F2 call after A.
SceneModel sceneAtLevel(const std::string& fixture, int level, const std::string& nodeOfP, double kmOfP) {
	SceneModel scene = loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/" + fixture).scene;
	SceneSignallingArea area;
	area.id = "area.all";
	area.startKm = 0.0;
	area.endKm = 16.0;
	area.level = level;
	scene.signallingAreas = {area};
	SceneStation station;
	station.id = station.name = "P";
	station.hasPosition = true;
	station.positionKm = kmOfP;
	station.platforms = {{"P.platform.1", {nodeOfP}}};
	scene.stations.push_back(station);
	for (SceneService& service : scene.services)
		if (service.id == "T1" || service.id == "F1" || service.id == "F2")
			service.stops.insert(service.stops.begin() + kStopP, stopAtP(service.entryTimeSeconds + 240));
	return scene;
}

// The line from A at 0 km over P at 4 km and B at 8 km to C at 16 km, without switches.
SceneModel lineAtLevel(int level) {
	return sceneAtLevel("line", level, "B0.node.3", 4.0);
}

// Gives the scene kRiders passengers from P to the station, who come to P in this second of the run. They ride the service, or
// plan their journey themselves when it is empty.
void addRiders(SceneModel& scene, const std::string& service, const std::string& to, int second = 0) {
	for (int index = 0; index < kRiders; ++index) {
		const std::string id = service + "." + std::to_string(index);
		ScenePassengerJourney journey;
		journey.id = id + ".1";
		journey.originStationId = "P";
		journey.destinationStationId = to;
		journey.plannedDepartureStartSeconds = journey.plannedDepartureEndSeconds = kBaseTime + second;
		journey.plannedArrivalStartSeconds = journey.plannedArrivalEndSeconds = kBaseTime + 1400;
		if (!service.empty())
			journey.legs.push_back({id + ".leg", "P", to, service, 1});
		scene.passengers.push_back({id, {journey}});
	}
}

// The first occurrence of each service in a run of its own, stepped to the end of the case. prepare changes the run before the
// first step, and afterStep sees it after each step. Empty when the run cannot be built.
std::unique_ptr<SimulationRun> steppedRun(const SceneModel& scene, const std::vector<std::string>& services,
	const std::function<void(SimulationRun&)>& prepare = {}, const std::function<void(const SimulationRun&, int)>& afterStep = {}) {
	const CoutSilencer silencer;
	SceneRunSelection selection;
	for (const std::string& service : services)
		selection.insert({service, 1});
	auto run = std::make_unique<SimulationRun>();
	if (hasErrors(buildInfrastructureAndSignallingFromScene(*run, scene)) || hasErrors(buildOperationsFromScene(*run, scene, "baseline", selection)))
		return nullptr;
	run->settings = initial_variables;
	if (prepare)
		prepare(*run);
	TrainMovementOrder order(*run);
	for (int t = 0; t < static_cast<int>(scene.settings.durationSeconds); ++t) {
		runSimulationStep(*run, t, order);
		if (afterStep)
			afterStep(*run, t);
	}
	return run;
}

const Train& trainOf(const SimulationRun& run, const char* service) {
	return *std::find_if(run.trains.begin(), run.trains.end(), [service](const Train& train) { return train.serviceId == service; });
}

// Gives the train of the service the mass of kRiders passengers from the start of the run, whoever is on board.
void loadFromTheStart(SimulationRun& run, const std::string& service) {
	Train& train = *std::find_if(run.trains.begin(), run.trains.end(), [&service](const Train& candidate) { return candidate.serviceId == service; });
	run.settings.passengerMassKg = kRiderKg;
	train.setPassengerMass(kRiders);
	run.settings.passengerMassKg = 0.0;
}

// The seconds from the departure from P until the train runs at 30 m/s.
int accelerationSeconds(const Train& train) {
	const int departure = static_cast<int>(train.StationDepartures[kStopP]);
	int step = departure;
	while (step < train.End_Time && train.instant_train_speed[step] < 30.0)
		++step;
	return step - departure;
}

// The metres from the place where the train starts to brake for the stop until it stands there.
double brakingDistance(const Train& train, int stop) {
	int step = static_cast<int>(train.StationStandStarts[stop]);
	const double stand = train.instant_spatial_position[step];
	while (step > 0 && train.instant_train_speed[step - 1] == 0.0)
		--step;
	while (step > 0 && train.instant_train_speed[step - 1] > train.instant_train_speed[step])
		--step;
	return stand - train.instant_spatial_position[step];
}

} // namespace

class TestPassengerMass : public QObject {
	Q_OBJECT

private slots:
	void valuesOfTrainFollowItsPassengers_data();
	void valuesOfTrainFollowItsPassengers();
	void changeOfPassengersDropsBrakingResults();
	void fullTrainAcceleratesSlowerAndBrakesLonger_data();
	void fullTrainAcceleratesSlowerAndBrakesLonger();
	void loadedTrainRunsAsTrainOfThatMass_data();
	void loadedTrainRunsAsTrainOfThatMass();
	void fullTrainKeepsClearOfTrainThatEmptied_data();
	void fullTrainKeepsClearOfTrainThatEmptied();
	void approachTimesTakeLoadOfTheirMoment_data();
	void approachTimesTakeLoadOfTheirMoment();
	void everyTrainCarriesItsPassengers_data();
	void everyTrainCarriesItsPassengers();
};

void TestPassengerMass::valuesOfTrainFollowItsPassengers_data() {
	QTest::addColumn<double>("wagons");
	QTest::addColumn<double>("kilograms");
	QTest::addColumn<bool>("brakesAdapt");
	QTest::newRow("no wagons") << 0.0 << 75.0 << false;
	QTest::newRow("two wagons") << 2.0 << 75.0 << false;
	QTest::newRow("no wagons, brakes adapt") << 0.0 << 75.0 << true;
	QTest::newRow("two wagons, brakes adapt") << 2.0 << 75.0 << true;
	QTest::newRow("no mass") << 2.0 << 0.0 << false;
}

// A traction unit of 80 t and wagons of 40 t each: the passengers count with the wagons, or with the traction unit without them,
// and not in the rotating parts. The brake force stays that of the empty train, or the deceleration does when the brakes adapt.
void TestPassengerMass::valuesOfTrainFollowItsPassengers() {
	QFETCH(double, wagons);
	QFETCH(double, kilograms);
	QFETCH(bool, brakesAdapt);
	SimulationRun run;
	run.settings.passengerMassKg = kilograms;
	run.settings.passengerBrakesAdaptToLoad = brakesAdapt;
	const double wagonMass = wagons * 40000.0, emptyMass = 80000.0 + wagonMass;
	const double emptyInertia = 1.09 * 80000.0 + 1.06 * wagonMass;
	Train train;
	train.run_ = &run;
	train.number_of_wagons = wagons;
	train.emptyTrain = {80000.0, wagonMass, emptyInertia / emptyMass, 0.9};

	const auto isEmpty = [&] {
		return train.mass_of_traction_unit == 80000.0 && train.massPerWagonAxle == wagonMass && train.total_train_mass == emptyMass
			&& train.massFactor == emptyInertia / emptyMass && train.max_train_decelaration == 0.9;
	};
	train.setPassengerMass(0);
	QVERIFY(isEmpty());
	for (const int passengers : {200, 350, 1}) {
		const double load = passengers * kilograms;
		train.setPassengerMass(passengers);
		QCOMPARE(train.mass_of_traction_unit, wagons > 0 ? 80000.0 : 80000.0 + load);
		QCOMPARE(train.massPerWagonAxle, wagons > 0 ? wagonMass + load : 0.0);
		QCOMPARE(train.total_train_mass, emptyMass + load);
		QCOMPARE(train.total_train_mass * train.massFactor, emptyInertia + load);
		QCOMPARE(train.max_train_decelaration, brakesAdapt ? 0.9 : 0.9 * emptyInertia / (emptyInertia + load));
	}
	train.setPassengerMass(0);
	QVERIFY2(isEmpty(), "the train is as before when all have alighted");
}

// The braking results that a train kept, also for the train behind, and its braking plan end with a change of its passengers. The
// train knows afterwards with how many passengers it moved in each step. Without a change, or a mass, all stays as it is.
void TestPassengerMass::changeOfPassengersDropsBrakingResults() {
	SimulationRun run;
	run.settings.passengerMassKg = kRiderKg;
	Train train;
	train.run_ = &run;
	train.emptyTrain = {151000.0, 0.0, 1.09, kUnitDeceleration};
	train.setPassengerMass(0);
	const TrainStepCache::BrakingQuery start{nullptr, 0, 30.0, 0.0, 5000.0, 0.0};
	const TrainStepCache::BrakingPredictionQuery prediction{nullptr, 0, 4000.0, 30.0, 0.0};
	const auto keepResults = [&](int step) {
		train.stepCache.beginStep(step);
		train.stepCache.storeBrakingStart(start, 4300.0);
		train.stepCache.storeBrakingPrediction(prediction, true, 4600.0);
		train.counter = 1;
	};
	const auto resultsKept = [&] {
		double found = 0.0;
		bool complete = false;
		return int(train.stepCache.findBrakingStart(start, found)) + int(train.stepCache.findBrakingPrediction(prediction, complete, found))
			+ train.counter;
	};

	keepResults(100);
	train.updatePassengerMass(100);
	QCOMPARE(resultsKept(), 3);
	train.Current_OnBoard_Passengers = kRiders;
	train.updatePassengerMass(100);
	QCOMPARE(resultsKept(), 0);
	QCOMPARE(train.total_train_mass, 171000.0);
	keepResults(101);
	train.updatePassengerMass(101);
	QCOMPARE(resultsKept(), 3);
	// The results of step 101 still count in step 102.
	train.stepCache.beginStep(102);
	train.Current_OnBoard_Passengers = 0;
	train.updatePassengerMass(102);
	QCOMPARE(resultsKept(), 0);
	QCOMPARE(train.total_train_mass, 151000.0);

	// The passengers of a step board and alight after its movement.
	const std::pair<int, double> massOfStep[] = {
		{0, 151000.0}, {100, 151000.0}, {101, 171000.0}, {102, 171000.0}, {103, 151000.0}, {500, 151000.0}};
	for (const auto& [step, mass] : massOfStep) {
		train.recallPassengerMass(step);
		QCOMPARE(train.total_train_mass, mass);
	}

	run.settings.passengerMassKg = 0.0;
	train.passengerLoads.clear();
	keepResults(200);
	train.Current_OnBoard_Passengers = kRiders;
	train.updatePassengerMass(200);
	QCOMPARE(resultsKept(), 3);
	QVERIFY(train.passengerLoads.empty());
}

void TestPassengerMass::fullTrainAcceleratesSlowerAndBrakesLonger_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("gradient");
	for (const int level : {0, 2, 3, 4}) {
		QTest::addRow("level %d", level) << level << 0.0;
		QTest::addRow("level %d, descent to B", level) << level << -0.04;
	}
}

// T1 with its passengers from P to C. The two kilometres before B are level, or fall by 4 %, on which the brakes hold the full train.
void TestPassengerMass::fullTrainAcceleratesSlowerAndBrakesLonger() {
	QFETCH(int, level);
	QFETCH(double, gradient);
	SceneModel scene = lineAtLevel(level);
	scene.arcs[3].gradientPercent = gradient;
	addRiders(scene, "T1", "C");
	std::vector<std::unique_ptr<SimulationRun>> runs;
	const std::pair<double, bool> massSettings[] = {{0.0, false}, {kRiderKg, true}, {kRiderKg, false}};
	const std::pair<int, double> positionOfStop[] = {{kStopP, 4000.0}, {kStopB, 8000.0}, {kStopC, 16000.0}};
	for (const auto& [kilograms, brakesAdapt] : massSettings) {
		scene.settings.passengerMassKg = kilograms;
		scene.settings.passengerBrakesAdaptToLoad = brakesAdapt;
		runs.push_back(steppedRun(scene, {"T1"}));
		QVERIFY(runs.back() != nullptr);
		const Train& train = trainOf(*runs.back(), "T1");
		QCOMPARE(train.peakOnBoardPassengers, kRiders);
		QCOMPARE_EQ(train.StationDepartures[kStopP], trainOf(*runs.front(), "T1").StationDepartures[kStopP]);
		for (const auto& [stop, position] : positionOfStop) {
			const int stand = static_cast<int>(train.StationStandStarts[stop]);
			QCOMPARE_GT(stand, 0);
			QVERIFY(std::fabs(train.instant_spatial_position[stand] - position) < 0.01);
		}
	}
	const Train& empty = trainOf(*runs[0], "T1");
	const Train& adapted = trainOf(*runs[1], "T1");
	const Train& full = trainOf(*runs[2], "T1");
	QCOMPARE_GT(accelerationSeconds(full), accelerationSeconds(empty));
	QCOMPARE(accelerationSeconds(adapted), accelerationSeconds(full));
	QCOMPARE_GT(brakingDistance(full, kStopB), brakingDistance(empty, kStopB) + 50.0);
	QCOMPARE_GT(brakingDistance(full, kStopB), brakingDistance(adapted, kStopB) + 50.0);
	QCOMPARE_GT(full.StationStandStarts[kStopB], adapted.StationStandStarts[kStopB]);
	QCOMPARE_GT(adapted.StationStandStarts[kStopB], empty.StationStandStarts[kStopB]);
	QCOMPARE_GT(full.instant_train_energy_consumption[full.End_Time], empty.instant_train_energy_consumption[empty.End_Time]);
}

void TestPassengerMass::loadedTrainRunsAsTrainOfThatMass_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("deceleration");
	QTest::addColumn<double>("gradient");
	QTest::addColumn<bool>("stopsAtB");
	for (const int level : {0, 2, 3, 4}) {
		QTest::addRow("level %d", level) << level << kUnitDeceleration << 0.0 << true;
		QTest::addRow("level %d, descent to B", level) << level << kUnitDeceleration << -0.04 << true;
		QTest::addRow("level %d, descent too steep with the load", level) << level << 0.3 << -0.035 << false;
	}
}

// From P on, T1 runs in every step as a train that had the mass of the passengers, with its lower deceleration, from the start of
// the run. That holds also on a descent where the brakes hold the empty train but not the full one, which passes B.
void TestPassengerMass::loadedTrainRunsAsTrainOfThatMass() {
	QFETCH(int, level);
	QFETCH(double, deceleration);
	QFETCH(double, gradient);
	QFETCH(bool, stopsAtB);
	SceneModel scene = lineAtLevel(level);
	scene.arcs[3].gradientPercent = gradient;
	for (SceneTrainUnit& unit : scene.trainUnits)
		unit.physical.max_deceleration_ms2 = deceleration;
	addRiders(scene, "T1", "C");
	scene.settings.passengerMassKg = kRiderKg;
	const std::unique_ptr<SimulationRun> loadedRun = steppedRun(scene, {"T1"});
	scene.settings.passengerMassKg = 0.0;
	const std::unique_ptr<SimulationRun> emptyRun = steppedRun(scene, {"T1"});
	const std::unique_ptr<SimulationRun> heavyRun = steppedRun(scene, {"T1"}, [](SimulationRun& run) { loadFromTheStart(run, "T1"); });
	QVERIFY(loadedRun && emptyRun && heavyRun);
	const Train& loaded = trainOf(*loadedRun, "T1");
	const Train& heavy = trainOf(*heavyRun, "T1");
	QVERIFY(trainOf(*emptyRun, "T1").StationStandStarts[kStopB] > 0);
	QCOMPARE(loaded.StationStandStarts[kStopB] > 0, stopsAtB);
	QVERIFY(loaded.StationStandStarts[kStopC] > 0);

	const int departure = static_cast<int>(loaded.StationDepartures[kStopP]);
	QCOMPARE_EQ(heavy.StationDepartures[kStopP], loaded.StationDepartures[kStopP]);
	QCOMPARE(heavy.End_Time, loaded.End_Time);
	for (int step = departure; step <= loaded.End_Time; ++step) {
		QCOMPARE_EQ(loaded.instant_spatial_position[step], heavy.instant_spatial_position[step]);
		QCOMPARE_EQ(loaded.instant_train_speed[step], heavy.instant_train_speed[step]);
		QCOMPARE_EQ(loaded.instant_train_power_consumption[step], heavy.instant_train_power_consumption[step]);
	}
}

void TestPassengerMass::fullTrainKeepsClearOfTrainThatEmptied_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("margin");
	for (const char* const margin : {"fixed", "relative_braking", "dynamic"}) {
		QTest::addRow("level 3, %s", margin) << 3 << QString(margin);
		QTest::addRow("level 4, %s", margin) << 4 << QString(margin);
	}
}

// F1 takes its passengers from P to B and runs on empty, at 60 km/h for a while, so that F2, with its passengers from P to C, runs
// up to it and brakes behind it. The empty F1 stops shorter than the full F2 does.
void TestPassengerMass::fullTrainKeepsClearOfTrainThatEmptied() {
	QFETCH(int, level);
	QFETCH(QString, margin);
	SceneModel scene = lineAtLevel(level);
	scene.settings.safetyMarginKind = margin.toStdString();
	scene.settings.passengerMassKg = kRiderKg;
	addRiders(scene, "F1", "B");
	addRiders(scene, "F2", "C", 370); // when F1 has left P
	SceneIncident slow{"slow-f1", IncidentType::TrainBreakdown, "F1", 680.0, 900.0};
	slow.hasReducedSpeed = true;
	slow.reducedSpeedKmh = 60.0;
	scene.scenarios.front().incidents = {slow};
	VirtualCouplingInvariants invariants;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {"F1", "F2"}, {}, [&invariants](const SimulationRun& now, int step) {
		invariants.check(now, step);
	});
	QVERIFY(run != nullptr);
	invariants.finish(*run);
	for (const std::string& problem : invariants.problems())
		QFAIL(problem.c_str());
	const Train& leader = trainOf(*run, "F1");
	const Train& follower = trainOf(*run, "F2");
	QCOMPARE(leader.passengerLoads.size(), std::size_t(2));
	QCOMPARE(leader.passengerLoads.back().passengers, 0);
	QCOMPARE(follower.passengerLoads.front().passengers, kRiders);
	QVERIFY(follower.StationStandStarts[kStopC] > leader.StationStandStarts[kStopC]);
	double closest = 8000.0; // the metres between the heads of the trains after B
	for (int step = static_cast<int>(follower.StationDepartures[kStopB]); step <= leader.End_Time; ++step)
		closest = std::min(closest, leader.instant_spatial_position[step] - follower.instant_spatial_position[step]);
	QCOMPARE_LT(closest, 600.0);
}

void TestPassengerMass::approachTimesTakeLoadOfTheirMoment_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("service");
	QTest::newRow("level 2") << 2 << "F1";
	QTest::newRow("level 3") << 3 << "F1";
	QTest::newRow("level 4, train ahead") << 4 << "F1";
	QTest::newRow("level 4, train behind") << 4 << "F2";
}

// F1 and F2 run over switches between P and B. The run ends when both are on their way from B to C, the train of the row with its
// passengers on board, or without them when they alighted at B. The blocking times are worked out then, but the approach to all
// that lies up to B is the same, and that of a train with the mass of the passengers from the start.
void TestPassengerMass::approachTimesTakeLoadOfTheirMoment() {
	QFETCH(int, level);
	QFETCH(QString, service);
	SceneModel fixture = sceneAtLevel("crossovers", level, "T0.node.3", 0.5);
	fixture.settings.durationSeconds = 760.0;
	const auto approachTimes = [&fixture, id = service.toStdString()](const std::string& to, double kilograms, bool fromTheStart = false) {
		SceneModel scene = fixture;
		addRiders(scene, id, to, id == "F1" ? 0 : 370); // when F1 has left P
		scene.settings.passengerMassKg = kilograms;
		std::vector<double> times;
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {"F1", "F2"}, [&id, fromTheStart](SimulationRun& prepared) {
			if (fromTheStart)
				loadFromTheStart(prepared, id);
		});
		if (run == nullptr)
			return times;
		const QTemporaryDir output;
		const std::filesystem::path folder = output.path().toStdString();
		std::filesystem::create_directories(folder / "TrainTrajectories");
		std::filesystem::create_directories(folder / "PassengerStatus");
		run->settings.OutputMainFolder = folder.string();
		const CoutSilencer silencer;
		runSimulationPostprocessing(*run, [] { return false; });
		const Train& train = trainOf(*run, id.c_str());
		for (int index = 0; index < train.N_BlockSections; ++index)
			if (train.BlockTime[index].PosStart > 500.0 && train.BlockTime[index].PosStart <= 2400.0)
				times.push_back(train.BlockTime[index].ApproachTime);
		return times;
	};
	const std::vector<double> toB = approachTimes("B", kRiderKg);
	QVERIFY(toB.size() > 5);
	QVERIFY(toB == approachTimes("C", kRiderKg));
	QVERIFY(toB == approachTimes("B", 0.0, true));
	QVERIFY(toB != approachTimes("B", 0.0));
}

void TestPassengerMass::everyTrainCarriesItsPassengers_data() {
	QTest::addColumn<QString>("variant");
	QTest::newRow("split") << "split";
	QTest::newRow("join") << "join";
	QTest::newRow("cancelled from B") << "cancelled";
	QTest::newRow("run ends at B") << "broken down";
}

// Passengers from P to C ride two trains of a split or a join at B, or wait at B when the run of T1 ends there. After every step
// the mass of each train is that of the train and of the passengers on board. Each unit has room for 60.
void TestPassengerMass::everyTrainCarriesItsPassengers() {
	QFETCH(QString, variant);
	SceneModel scene = lineAtLevel(0);
	scene.settings.passengerMassKg = kRiderKg;
	std::vector<std::pair<std::string, int>> mostOnBoard{{"T1", kRiders}};
	if (variant == "split" || variant == "join") {
		splitjoin::addSplitJoin(scene, variant.toStdString());
		for (SceneService& service : scene.services)
			if (service.route == "routeAB")
				service.stops.insert(service.stops.begin() + kStopP, stopAtP(service.stops.front().plannedDepartureSeconds + 120));
		for (SceneTrainUnit& unit : scene.trainUnits) {
			unit.hasPassengerCapacity = true;
			unit.passengerCapacity = 60;
		}
		if (variant == "split")
			mostOnBoard = {{"SA", kRiders}, {"SB", 60}, {"SC", 40}};
		else
			mostOnBoard = {{"JB", 60}, {"JC", 40}, {"JD", kRiders}};
	} else if (variant == "cancelled") {
		scene.scenarios.front().measures.push_back({"cancel-t1", MeasureType::CancelService, "T1", false, 1, 400.0, "B"});
	} else {
		SceneIncident breakdown{"end-t1", IncidentType::TrainBreakdown, "T1", 400.0, 900.0};
		breakdown.endAtStation = kEndAtNextStation;
		scene.scenarios.front().incidents.push_back(breakdown);
	}
	addRiders(scene, "", "C");
	std::vector<std::string> services;
	for (const auto& most : mostOnBoard)
		services.push_back(most.first);
	std::string wrong;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, services, {}, [&wrong](const SimulationRun& now, int step) {
		for (const Train& train : now.trains)
			if (train.total_train_mass
				!= train.emptyTrain.tractionUnitMass + train.emptyTrain.wagonMass + train.Current_OnBoard_Passengers * kRiderKg)
				wrong = train.trainDescription + " at step " + std::to_string(step);
	});
	QVERIFY(run != nullptr);
	QCOMPARE(wrong, std::string());
	for (const auto& [service, passengers] : mostOnBoard) {
		const Train& train = trainOf(*run, service.c_str());
		QCOMPARE(train.peakOnBoardPassengers, passengers);
		QCOMPARE(train.Current_OnBoard_Passengers, 0);
	}
}

QTEST_GUILESS_MAIN(TestPassengerMass)
#include "test_passengermass.moc"
