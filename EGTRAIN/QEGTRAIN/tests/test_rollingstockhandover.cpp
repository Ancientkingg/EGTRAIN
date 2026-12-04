// The handover of a train between services that a rolling stock connection links, on a copy of Scenes/Paimpol: on time, after
// a late arrival, when a measure cancels one of the two services, and when the arriving train breaks down. The step-by-step
// occupancy of the platform during the turnaround is checked by the characterization cases turnaround-*.

#include "app/DispatchController.h"
#include "scene/SceneModel.h"
#include "simulation/InitialParameters.h"
#include "simulation/PassengerJourneys.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/SimulationRun.h"
#ifdef signals
#undef signals
#endif

#include <QCoreApplication>
#include <QDirIterator>
#include <QFile>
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

constexpr const char* kPaimpolArrival = "Guin-Paim-ALL-STOPS-1";   // arrives at Paimpol at 4870
constexpr const char* kPaimpolDeparture = "Paim-Guin-ALL-STOPS-4"; // leaves Paimpol at 5367
constexpr const char* kGuingampArrival = "Paim-Guin-EXPRESS-2";	   // arrives at Guingamp at 3097
constexpr const char* kGuingampDeparture = "Guin-Paim-EXPRESS-3";  // leaves Guingamp at 3700
constexpr double kLateSeconds = 900.0;							   // the entrance delay of the late scenarios

// Scenes/Paimpol with the two clean pairs of services connected at their common station with the default turnaround of 420 s.
// Its scenario late delays the departure of kGuingampArrival from Paimpol by kLateSeconds, and latePaimpol that of
// kPaimpolArrival from Guingamp, so that it arrives at Paimpol after kPaimpolDeparture is due to enter; cancelArrival and
// cancelDeparture cancel kGuingampArrival or kGuingampDeparture completely.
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
	SceneScenario latePaimpol;
	latePaimpol.id = latePaimpol.name = "latePaimpol";
	latePaimpol.entranceDelays = {{kPaimpolArrival, 1, "Guingamp", kLateSeconds}};
	scene.scenarios.push_back(latePaimpol);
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
	const auto train = std::find_if(run.trains.begin(), run.trains.end(), [serviceId](const Train& candidate) { return candidate.serviceId == serviceId; });
	if (train == run.trains.end())
		qFatal("no train of service %s", std::string(serviceId).c_str());
	return *train;
}

// The handover of the run from the train of serviceId.
const RollingStockHandover& handoverFrom(const SimulationRun& run, std::string_view serviceId) {
	const auto handover = std::find_if(run.handovers.begin(), run.handovers.end(), [&run, serviceId](const RollingStockHandover& candidate) {
		return run.trains[static_cast<std::size_t>(candidate.predecessors.front())].serviceId == serviceId;
	});
	if (handover == run.handovers.end())
		qFatal("no handover from %s", std::string(serviceId).c_str());
	return *handover;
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

// connectedPaimpol() with the scenario breakdown, in which kGuingampArrival breaks down from startSeconds to endSeconds; with
// endAtStation its run ends at that station.
SceneModel withBreakdown(double startSeconds, double endSeconds, const std::string& endAtStation) {
	SceneModel scene = connectedPaimpol();
	SceneScenario breakdown;
	breakdown.id = breakdown.name = "breakdown";
	SceneIncident incident{"breakdown-1", IncidentType::TrainBreakdown, kGuingampArrival, startSeconds, endSeconds};
	incident.hasEndSeconds = true;
	incident.endAtStation = endAtStation;
	breakdown.incidents = {incident};
	scene.scenarios.push_back(breakdown);
	return scene;
}

// The lines of the file RollingStockHandovers.txt that the run wrote somewhere in output; empty when there is none.
QStringList handoverFileLines(const QTemporaryDir& output) {
	QDirIterator files(output.path(), {"RollingStockHandovers.txt"}, QDir::Files, QDirIterator::Subdirectories);
	if (!files.hasNext())
		return {};
	QFile file(files.next());
	if (!file.open(QIODevice::ReadOnly))
		return {};
	return QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts);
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
	void lateArrivalAfterTheNextEntryStillHandsOver();
	void breakdownAtTheStopHoldsOrDissolvesTheHandover();
	void bystanderInTheZoneKeepsTheTakeoverOut();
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
	// Passengers can board the formed train where it stands at its first stop.
	QVERIFY(haltsAtStop(express, 0));
	// The file of the handovers has a row for each, with the departure as the timetable results give it: one step before the
	// step in which the train left.
	const QStringList lines = handoverFileLines(output);
	QCOMPARE(lines.size(), 3);
	QCOMPARE(lines[0], "From\tTo\tStation\tArrival[s]\tHandover[s]\tReady[s]\tDeparture[s]\tPassedOnDelay[s]\tState");
	for (int row = 1; row < lines.size(); ++row) {
		const QStringList fields = lines[row].split('\t');
		QCOMPARE(fields.size(), 9);
		QCOMPARE(fields[8], "done");
		const Train& successor = trainOf(run, fields[1].section('-', 0, -2).toStdString());
		QCOMPARE(fields[6].toDouble(), successor.StationDepartures[0] - timestep);
	}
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

void TestRollingStockHandover::lateArrivalAfterTheNextEntryStillHandsOver() {
	QTemporaryDir output;
	const std::string errors = runToEnd(connectedPaimpol(), "latePaimpol", output);
	QVERIFY2(errors.empty(), errors.c_str());
	const SimulationRun& run = simulation.run();
	const RollingStockHandover& handover = handoverFrom(run, kPaimpolArrival);
	const Train& successor = trainOf(run, kPaimpolDeparture);
	// The next service waits for the train, which arrives after its entry time and its planned departure, instead of keeping it
	// out of the single track to Paimpol.
	QVERIFY2(handover.state == RollingStockHandover::State::Done, handover.reason.c_str());
	QVERIFY(handover.arrivalSeconds > successor.ScheduledDepartures[0]);
	QCOMPARE(successor.departureNotBefore, handover.arrivalSeconds + kDefaultTurnaroundSeconds);
	QVERIFY(successor.StationDepartures[0] >= successor.departureNotBefore);
	QCOMPARE(handoverPassedOnDelay(run, handover), incomingDelay(run, handover) - turnaroundSlack(run, handover));
	QVERIFY(successor.StationArrivals[1] > 0.0);
}

void TestRollingStockHandover::breakdownAtTheStopHoldsOrDissolvesTheHandover() {
	QTemporaryDir baselineOutput;
	const std::string baselineErrors = runToEnd(connectedPaimpol(), "baseline", baselineOutput);
	QVERIFY2(baselineErrors.empty(), baselineErrors.c_str());
	const double arrival = handoverFrom(simulation.run(), kGuingampArrival).arrivalSeconds;
	{
		// A breakdown while the train stands at its last stop holds it there, and the handover waits for its end.
		const double end = arrival + 600.0;
		QTemporaryDir output;
		const std::string errors = runToEnd(withBreakdown(arrival + 5.0, end, ""), "breakdown", output);
		QVERIFY2(errors.empty(), errors.c_str());
		const RollingStockHandover& handover = handoverFrom(simulation.run(), kGuingampArrival);
		QVERIFY2(handover.state == RollingStockHandover::State::Done, handover.reason.c_str());
		QVERIFY2(handover.step * timestep >= end, std::to_string(handover.step).c_str());
	}
	{
		// A breakdown that ends the run at the stop withdraws the train, which does not continue; the next service runs on its own.
		QTemporaryDir output;
		const std::string errors = runToEnd(withBreakdown(arrival - 600.0, arrival + 300.0, "Guingamp"), "breakdown", output);
		QVERIFY2(errors.empty(), errors.c_str());
		const SimulationRun& run = simulation.run();
		const RollingStockHandover& handover = handoverFrom(run, kGuingampArrival);
		QVERIFY(handover.state == RollingStockHandover::State::Dissolved);
		QVERIFY2(handover.reason.find("broken down") != std::string::npos, handover.reason.c_str());
		QVERIFY(trainOf(run, kGuingampDeparture).formedFrom.empty());
	}
}

// The successor takes the place of its predecessor in a single-track zone only while no other train holds or reserves the zone.
void TestRollingStockHandover::bystanderInTheZoneKeepsTheTakeoverOut() {
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	QTemporaryDir output;
	initial_variables.OutputMainFolder = output.path().toStdString();
	for (const SceneDiagnostic& diagnostic : simulation.prepareScene(connectedPaimpol(), "baseline"))
		QVERIFY2(diagnostic.severity != SceneSeverity::Error, toDisplayText(diagnostic).c_str());
	SimulationRun& run = simulation.mutableRun();
	QVERIFY(!run.infra.singleTrackLimits.empty());
	run.infra.singleTrackReservations.assign(run.infra.singleTrackLimits.size(), {});
	const Train& successor = trainOf(run, kPaimpolDeparture);
	const int predecessor = run.handovers[static_cast<std::size_t>(successor.formedIn)].predecessors.front();
	const auto isBystander = [](const Train& train) { return train.serviceId == kGuingampArrival; };
	const int bystander = static_cast<int>(std::find_if(run.trains.begin(), run.trains.end(), isBystander) - run.trains.begin());
	QVERIFY(bystander < static_cast<int>(run.trains.size()));
	QVERIFY(singleTrackHeldOnlyByPredecessors(run, successor, 0, 1));
	run.infra.singleTrackReservations[0].push_back({predecessor, 0, "", 0.0, 0.0, 0.0, {0.0, 1.0}});
	QVERIFY(singleTrackHeldOnlyByPredecessors(run, successor, 0, 1));
	run.infra.singleTrackReservations[0].push_back({bystander, 0, "", 0.0, 0.0, 0.0, {0.0, 1.0}});
	QVERIFY(!singleTrackHeldOnlyByPredecessors(run, successor, 0, 1));
}

QTEST_GUILESS_MAIN(TestRollingStockHandover)
#include "test_rollingstockhandover.moc"
