// The handover of a train between services that a rolling stock connection links, on a copy of Scenes/Paimpol: on time, after
// a late arrival, and when a measure cancels one of the two services. The step-by-step occupancy of the platform during the
// turnaround is checked by the characterization cases turnaround-*.

#include "app/DispatchController.h"
#include "scene/SceneModel.h"
#include "simulation/InitialParameters.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/SimulationRun.h"
#ifdef signals
#undef signals
#endif

#include <QCoreApplication>
#include <QObject>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr const char* kPaimpolArrival = "Guin-Paim-ALL-STOPS-1";	 // arrives at Paimpol at 4870
constexpr const char* kPaimpolDeparture = "Paim-Guin-ALL-STOPS-4";	 // leaves Paimpol at 5367
constexpr const char* kGuingampArrival = "Paim-Guin-EXPRESS-2";		 // arrives at Guingamp at 3097
constexpr const char* kGuingampDeparture = "Guin-Paim-EXPRESS-3";	 // leaves Guingamp at 3700
constexpr double kLateSeconds = 900.0;								 // the entrance delay of the late scenario

// Scenes/Paimpol with the two clean pairs of services connected at their common station with the default turnaround of 420 s.
// Its scenario late delays the departure of kGuingampArrival from Paimpol by kLateSeconds; cancelArrival and cancelDeparture
// cancel kGuingampArrival or kGuingampDeparture completely.
SceneModel connectedPaimpol() {
	SceneLoadResult loaded = loadScene(EGTRAIN_SCENES_DIR "/Paimpol");
	SceneModel scene = std::move(loaded.scene);
	scene.rollingStockConnections = {{"turn-paimpol", kPaimpolArrival, kPaimpolDeparture, "Paimpol"},
		{"turn-guingamp", kGuingampArrival, kGuingampDeparture, "Guingamp"}};
	SceneScenario late;
	late.id = "late";
	late.name = "Late";
	late.entranceDelays = {{kGuingampArrival, 1, "Paimpol", kLateSeconds}};
	scene.scenarios.push_back(late);
	for (const char* service : {kGuingampArrival, kGuingampDeparture}) {
		SceneScenario cancel;
		cancel.id = std::string(service) == kGuingampArrival ? "cancelArrival" : "cancelDeparture";
		cancel.name = cancel.id;
		SceneMeasure measure;
		measure.id = "cancel-" + cancel.id;
		measure.serviceId = service;
		cancel.measures = {measure};
		scene.scenarios.push_back(cancel);
	}
	return scene;
}

// Prepares scene with scenario and runs it to its end, with the output in a folder of its own. The errors of the preparation,
// empty when it ran.
std::string runToEnd(const SceneModel& scene, const std::string& scenario, const QTemporaryDir& output) {
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.exportDetailedTrajectories = false;
	initial_variables.OutputMainFolder = output.path().toStdString();
	initial_variables.InputMainFolder.clear();
	std::ostringstream sink;
	std::streambuf* const saved = std::cout.rdbuf(sink.rdbuf());
	std::string errors;
	for (const SceneDiagnostic& diagnostic : simulation.prepareScene(scene, scenario))
		if (diagnostic.severity == SceneSeverity::Error)
			errors += toDisplayText(diagnostic) + "\n";
	if (errors.empty()) {
		simulation.setSnapshotsEnabled(false);
		simulation.runSimulation();
	}
	std::cout.rdbuf(saved);
	return errors;
}

// The train of the run whose service is serviceId.
const Train& trainOf(const SimulationRun& run, std::string_view serviceId) {
	for (const Train& train : run.trains)
		if (train.serviceId == serviceId)
			return train;
	qFatal("no train of service %s", std::string(serviceId).c_str());
}

// The handover of the run from the train of serviceId.
const RollingStockHandover& handoverFrom(const SimulationRun& run, std::string_view serviceId) {
	for (const RollingStockHandover& handover : run.handovers)
		if (run.trains[static_cast<std::size_t>(handover.predecessors.front())].serviceId == serviceId)
			return handover;
	qFatal("no handover from %s", std::string(serviceId).c_str());
}

// How late the predecessor of handover arrived at its stop, in seconds.
double incomingDelay(const SimulationRun& run, const RollingStockHandover& handover) {
	const Train& predecessor = run.trains[static_cast<std::size_t>(handover.predecessors.front())];
	return handover.arrivalSeconds - predecessor.ScheduledArrivals[handover.predecessorStops.front()];
}

// The planned time between the arrival of the predecessor of handover and the departure of its successor beyond the turnaround.
double turnaroundSlack(const SimulationRun& run, const RollingStockHandover& handover) {
	const Train& predecessor = run.trains[static_cast<std::size_t>(handover.predecessors.front())];
	const Train& successor = run.trains[static_cast<std::size_t>(handover.successors.front())];
	return successor.ScheduledDepartures[0] - predecessor.ScheduledArrivals[handover.predecessorStops.front()] - handover.minTurnaroundSeconds;
}

// The delay of the departure of train from its first stop, in seconds.
double firstDepartureDelay(const Train& train) {
	return train.StationDepartures[0] - train.ScheduledDepartures[0];
}

} // namespace

class TestRollingStockHandover : public QObject {
	Q_OBJECT

private slots:
	void handsOverOnTimeOnPaimpol();
	void lateArrivalDelaysTheNextService();
	void cancelledServiceDissolvesTheHandover();
};

void TestRollingStockHandover::handsOverOnTimeOnPaimpol() {
	QTemporaryDir output;
	const std::string errors = runToEnd(connectedPaimpol(), "baseline", output);
	QVERIFY2(errors.empty(), errors.c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{2});
	for (const RollingStockHandover& handover : run.handovers) {
		QVERIFY(handover.state == RollingStockHandover::State::Done);
		const Train& successor = run.trains[static_cast<std::size_t>(handover.successors.front())];
		QVERIFY(!successor.formedFrom.empty());
		// The train is ready after the turnaround and leaves at the later of that and its planned departure.
		QCOMPARE(successor.departureNotBefore, handover.arrivalSeconds + kDefaultTurnaroundSeconds);
		QVERIFY2(successor.StationDepartures[0] >= successor.departureNotBefore, successor.trainDescription.c_str());
		QVERIFY2(successor.StationDepartures[0] >= successor.ScheduledDepartures[0], successor.trainDescription.c_str());
		// It passes on the delay that the train brought in less the slack of the turnaround.
		QCOMPARE(handoverPassedOnDelay(run, handover), std::max(0.0, incomingDelay(run, handover) - turnaroundSlack(run, handover)));
		QVERIFY(firstDepartureDelay(successor) >= handoverPassedOnDelay(run, handover));
	}
	// The express reaches Guingamp within the slack of 183 s, and the next express leaves on time. The stopping train reaches Paimpol
	// later than its slack of 77 s even in the baseline, and the train that it forms leaves late.
	QCOMPARE(handoverPassedOnDelay(run, handoverFrom(run, kGuingampArrival)), 0.0);
	QVERIFY(handoverPassedOnDelay(run, handoverFrom(run, kPaimpolArrival)) > 0.0);
	// The trains run on as their next services: the express to Paimpol, the stopping train beyond its next station before the run
	// ends at 9000 s.
	const Train& express = trainOf(run, kGuingampDeparture);
	QVERIFY(express.StationArrivals[express.numStations - 1] > 0.0);
	QVERIFY(trainOf(run, kPaimpolDeparture).StationArrivals[1] > 0.0);
}

void TestRollingStockHandover::lateArrivalDelaysTheNextService() {
	QTemporaryDir baselineOutput;
	const std::string baselineErrors = runToEnd(connectedPaimpol(), "baseline", baselineOutput);
	QVERIFY2(baselineErrors.empty(), baselineErrors.c_str());
	const double onTimeDelay = firstDepartureDelay(trainOf(simulation.run(), kGuingampDeparture));

	QTemporaryDir output;
	const std::string errors = runToEnd(connectedPaimpol(), "late", output);
	QVERIFY2(errors.empty(), errors.c_str());
	const SimulationRun& run = simulation.run();
	const RollingStockHandover& handover = handoverFrom(run, kGuingampArrival);
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	const Train& successor = trainOf(run, kGuingampDeparture);
	// The late arrival passes on what the slack between the arrival and the planned departure does not take up.
	const double incoming = incomingDelay(run, handover);
	QVERIFY2(incoming > turnaroundSlack(run, handover), std::to_string(incoming).c_str());
	QCOMPARE(handoverPassedOnDelay(run, handover), incoming - turnaroundSlack(run, handover));
	QVERIFY(firstDepartureDelay(successor) >= handoverPassedOnDelay(run, handover));
	QVERIFY(firstDepartureDelay(successor) > onTimeDelay);
}

void TestRollingStockHandover::cancelledServiceDissolvesTheHandover() {
	{
		QTemporaryDir output;
		const std::string errors = runToEnd(connectedPaimpol(), "cancelArrival", output);
		QVERIFY2(errors.empty(), errors.c_str());
		const SimulationRun& run = simulation.run();
		const RollingStockHandover& handover = handoverFrom(run, kGuingampArrival);
		QVERIFY(handover.state == RollingStockHandover::State::Dissolved);
		QVERIFY2(handover.reason.find("does not run") != std::string::npos, handover.reason.c_str());
		// The next service enters on its own at its entry time and keeps its timetable.
		const Train& successor = trainOf(run, kGuingampDeparture);
		QVERIFY(successor.formedFrom.empty());
		QCOMPARE(successor.departureNotBefore, -1.0);
		QVERIFY(successor.StationDepartures[0] >= successor.ScheduledDepartures[0]);
		QVERIFY(firstDepartureDelay(successor) < 60.0);
	}
	{
		QTemporaryDir output;
		const std::string errors = runToEnd(connectedPaimpol(), "cancelDeparture", output);
		QVERIFY2(errors.empty(), errors.c_str());
		const SimulationRun& run = simulation.run();
		const RollingStockHandover& handover = handoverFrom(run, kGuingampArrival);
		QVERIFY(handover.state == RollingStockHandover::State::Dissolved);
		// The arriving train ends its run at its last stop as without the connection.
		const Train& predecessor = trainOf(run, kGuingampArrival);
		QVERIFY(predecessor.OutOfSimulation);
		QVERIFY(predecessor.StationArrivals[predecessor.numStations - 1] > 0.0);
	}
}

QTEST_GUILESS_MAIN(TestRollingStockHandover)
#include "test_rollingstockhandover.moc"
