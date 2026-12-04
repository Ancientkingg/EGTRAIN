// The handover of a train between services that a rolling stock connection links, on a copy of Scenes/Paimpol: on time, after
// a late arrival, when a measure cancels one of the two services, when the arriving train breaks down, and when a short turn at a
// crossing station hands the train over there. The step-by-step occupancy of the platform during the turnaround is checked by the
// characterization cases turnaround-* and by the short turn.

#include "app/DispatchController.h"
#include "diagrams/PassengerComparison.h"
#include "scene/SceneModel.h"
#include "scene/SceneValidator.h"
#include "simulation/InitialParameters.h"
#include "simulation/PassengerJourneys.h"
#include "simulation/PassengerResults.h"
#include "simulation/PassengerHistory.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/SimulationRun.h"
#include "support/PassengerStep.h"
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
#include <iterator>
#include <limits>
#include <memory>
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
	/// Closed standby stops cannot be planned; formation opens every intermediate boarding stop.
	void standbyStopsOpenOnlyAfterFormation();

	void handsOverOnTimeOnPaimpol();
	void lateArrivalDelaysTheNextService();
	void cancelledServiceDissolvesTheHandover();
	void lateArrivalAfterTheNextEntryStillHandsOver();
	void breakdownAtTheStopHoldsOrDissolvesTheHandover();
	void bystanderInTheZoneKeepsTheTakeoverOut();
	void shortTurnAtCrossingStationKeepsTheTrainAndReplansPassengers_data();
	void shortTurnAtCrossingStationKeepsTheTrainAndReplansPassengers();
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
	// Nor does a train of the other direction on, or committed to, the way out of the zone toward the route of the successor.
	run.infra.singleTrackReservations[0].clear();
	run.infra.singleTrackWayOutTrains.assign(run.infra.singleTrackLimits.size() * run.infra.routes.size(), {});
	std::vector<int>& wayOut = run.infra.singleTrackWayOutTrains[static_cast<std::size_t>(successor.indexOfRoute)];
	wayOut.push_back(predecessor);
	QVERIFY(singleTrackHeldOnlyByPredecessors(run, successor, 0, 1));
	wayOut.push_back(bystander);
	QVERIFY(!singleTrackHeldOnlyByPredecessors(run, successor, 0, 1));
}

void TestRollingStockHandover::standbyStopsOpenOnlyAfterFormation() {
	SimulationRun run;
	run.settings.startingSimulationTime = 0;
	run.settings.passengerNoRouteWaitSeconds = 3600;
	Train returning = trainCalling("TS-1", {"B", "P", "A"});
	returning.standby = true;
	returning.ScheduledDepartures[0] = 1000;
	returning.ScheduledArrivals[1] = 1100;
	returning.ScheduledDepartures[1] = 1130;
	returning.ScheduledArrivals[2] = 1300;
	run.trains = {returning};
	run.numTrains = 1;
	const auto plan = [&](const std::string& origin, int time) {
		Journey journey;
		journey.ID = "journey";
		journey.Dep_Station_ID = origin;
		journey.Arr_Station_ID = "A";
		journey.Mode = JourneyMode::Live;
		journey.IsJourneyStarted = true;
		Passenger passenger;
		passenger.ID = "traveller";
		passenger.current_JourneyID = journey.ID;
		passenger.IsIntheNetwork = true;
		passenger.Journeys = {journey};
		run.passengerJourneys.beginPhase();
		run.passengerJourneys.startJourney(run, passenger, time);
		return passenger;
	};
	for (const char* const station : {"B", "P"}) {
		const Passenger passenger = plan(station, 100);
		QVERIFY(passenger.Journeys.front().Trips.empty());
		QVERIFY(passenger.Journeys.front().waitsWithoutService());
		QCOMPARE(passenger.Current_WaitingStationPlatformID, std::string(kNoneId));
	}
	// Formation changes visibility in the existing router, before the handover lets the train enter.
	run.trains[0].formedIn = 0;
	run.handovers.emplace_back();
	for (const char* const station : {"B", "P"}) {
		const Passenger passenger = plan(station, 101);
		QCOMPARE(passenger.Journeys.front().Trips.size(), std::size_t{1});
		QCOMPARE(passenger.Journeys.front().Trips.front().TrainServiceDescription, std::string("TS-1"));
	}
}

void TestRollingStockHandover::shortTurnAtCrossingStationKeepsTheTrainAndReplansPassengers_data() {
	QTest::addColumn<bool>("returnStartsAtTurn");
	QTest::addColumn<bool>("byHand");
	QTest::addColumn<bool>("againstBaseline");
	QTest::addColumn<bool>("standby");
	QTest::newRow("return calls before the station") << false << false << false << false;
	QTest::newRow("return starts at the station") << true << false << false << false;
	QTest::newRow("taken by hand") << false << true << false << false;
	QTest::newRow("against the baseline") << false << false << true << false;
	QTest::newRow("standby return") << true << false << false << true;
	QTest::newRow("standby return by hand") << true << true << false << true;
}

void TestRollingStockHandover::shortTurnAtCrossingStationKeepsTheTrainAndReplansPassengers() {
	QFETCH(bool, returnStartsAtTurn);
	QFETCH(bool, byHand);
	QFETCH(bool, againstBaseline);
	QFETCH(bool, standby);
	SceneModel scene = std::move(loadScene(EGTRAIN_SCENES_DIR "/Paimpol").scene);
	const std::string turn = "Tregonneau_Squiffiec";
	// Keep the real crossing routes and timetables, with three deterministic passengers in place of random demand.
	scene.services.erase(std::remove_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) {
		return service.id != kPaimpolArrival && service.id != kPaimpolDeparture;
	}),
		scene.services.end());
	if (returnStartsAtTurn) {
		SceneService& returning = *std::find_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) {
			return service.id == kPaimpolDeparture;
		});
		const auto first = std::find_if(returning.stops.begin(), returning.stops.end(), [&](const SceneStop& stop) { return stop.stationId == turn; });
		returning.stops.erase(returning.stops.begin(), first);
		returning.hasEntryTime = false;
		returning.standby = standby;
	}
	scene.passengers.clear();
	scene.passengerDemand.clear();
	const auto passenger = [](const std::string& id, const std::string& from, const std::string& to, const std::string& service, double entry) {
		ScenePassengerJourney journey;
		journey.id = id + ".journey";
		journey.originStationId = from;
		journey.destinationStationId = to;
		constexpr double base = 7 * 3600 + 10 * 60 + 40;
		journey.plannedDepartureStartSeconds = journey.plannedDepartureEndSeconds = base + entry;
		journey.plannedArrivalStartSeconds = journey.plannedArrivalEndSeconds = base + 8500.0;
		// Without a service the passenger plans the journey when entering, with the routes of the run.
		if (!service.empty())
			journey.legs = {{id + ".leg", from, to, service, 1}};
		return ScenePassenger{id, {journey}};
	};
	scene.passengers = {passenger("onboard", "Guingamp", "Paimpol", kPaimpolArrival, 1600.0),
		passenger("suffix", "Pontrieaux", "Paimpol", kPaimpolArrival, 1800.0),
		// A train that starts at its first stop takes passengers there only when another train forms it (haltsAtStop), so the
		// passenger at the station comes after the short turn, within the hour that a passenger waits.
		passenger(returnStartsAtTurn ? "at_turn" : "prefix", returnStartsAtTurn ? turn : "Paimpol", "Guingamp", standby ? "" : kPaimpolDeparture,
			returnStartsAtTurn && !standby ? 5000.0 : 1800.0),
		// After the short turn: one who plans at the station must find the return, and one with a plan for a stop that the return no
		// longer calls at learns that it was cancelled there.
		returnStartsAtTurn ? passenger("at_turn_planned", turn, "Guingamp", "", 5000.0)
						   : passenger("late_prefix", "Paimpol", "Guingamp", kPaimpolDeparture, 2500.0)};
	SceneMeasure measure;
	measure.id = "short-turn-crossing";
	measure.type = MeasureType::ShortTurn;
	measure.serviceId = kPaimpolArrival;
	measure.hasOccurrence = true;
	measure.timeSeconds = 2000.0;
	measure.fromStationId = turn;
	measure.returnServiceId = kPaimpolDeparture;
	measure.hasTurnaroundSeconds = true;
	measure.turnaroundSeconds = 420;
	SceneScenario scenario;
	scenario.id = scenario.name = "short-turn";
	if (!byHand)
		scenario.measures = {measure};
	scene.scenarios.push_back(scenario);

	QTemporaryDir output;
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.exportDetailedTrajectories = false;
	initial_variables.OutputMainFolder = output.path().toStdString();
	initial_variables.InputMainFolder.clear();
	// The same case without the short turn, for the comparison of the passengers with a baseline.
	DelayRunSnapshot baseline;
	if (againstBaseline) {
		SceneScenario plain;
		plain.id = plain.name = "plain";
		scene.scenarios.push_back(plain);
		for (const SceneDiagnostic& diagnostic : simulation.prepareScene(scene, plain.id))
			QVERIFY2(diagnostic.severity != SceneSeverity::Error, toDisplayText(diagnostic).c_str());
		simulation.runSimulation();
		baseline.hasPassengers = true;
		baseline.passengerSummary = summarisePassengerRun(simulation.run());
		baseline.originDestinations = summariseOriginDestinations(simulation.run().passengers);
	}
	for (const SceneDiagnostic& diagnostic : simulation.prepareScene(scene, scenario.id))
		QVERIFY2(diagnostic.severity != SceneSeverity::Error, toDisplayText(diagnostic).c_str());
	const SimulationRun& prepared = simulation.run();
	if (returnStartsAtTurn)
		QVERIFY(!haltsAtStop(trainOf(prepared, kPaimpolDeparture), 0));
	const auto indexOf = [&prepared](std::string_view serviceId) {
		const auto found = std::find_if(prepared.trains.begin(), prepared.trains.end(),
			[serviceId](const Train& train) { return train.serviceId == serviceId; });
		return static_cast<int>(std::distance(prepared.trains.begin(), found));
	};
	const int arrivingIndex = indexOf(kPaimpolArrival);
	const int returningIndex = indexOf(kPaimpolDeparture);
	// The window offers the short turn at the crossing station while the station is ahead.
	const std::vector<ShortTurnOption> options = simulation.trainShortTurns(arrivingIndex, -9999.0);
	const auto option = std::find_if(options.begin(), options.end(),
		[&](const ShortTurnOption& candidate) { return candidate.station == turn && candidate.returnTrain == returningIndex; });
	QVERIFY(option != options.end());
	QVERIFY(simulation.trainShortTurns(arrivingIndex, 1e9).empty());
	DispatchMeasure handMeasure;
	handMeasure.id = "by_hand_1";
	handMeasure.type = MeasureType::ShortTurn;
	handMeasure.serviceId = kPaimpolArrival;
	handMeasure.occurrence = 1;
	handMeasure.fromStation = option->station;
	handMeasure.returnServiceId = kPaimpolDeparture;
	handMeasure.turnaroundSeconds = measure.turnaroundSeconds;
	int step = -1;
	int occupiedSteps = 0;
	std::string gap;
	QObject observer;
	simulation.setSnapshotsEnabled(true);
	QObject::connect(&simulation, &DispatchController::snapshotAvailable, &observer, [&] {
		const std::shared_ptr<const GuiSimulationSnapshot> snapshot = simulation.takeSimulationSnapshot();
		if (!snapshot)
			return;
		step = snapshot->timestep;
		if (standby && step == 1900) {
			const Train& dormant = trainOf(simulation.run(), kPaimpolDeparture);
			QVERIFY(dormant.dormant());
			QVERIFY(!dormant.CanEnter);
			const auto& travellers = simulation.run().passengers;
			const auto waiting = std::find_if(travellers.begin(), travellers.end(), [](const Passenger& traveller) { return traveller.ID == "at_turn"; });
			QVERIFY(waiting != travellers.end());
			QCOMPARE(waiting->Current_Train_To_Wait, std::string(kNoneId));
		}
		if (byHand && step == static_cast<int>(measure.timeSeconds) - 1)
			QVERIFY(simulation.submitMeasure(handMeasure));
		const SimulationRun& run = simulation.run();
		if (run.handovers.empty())
			return;
		const RollingStockHandover& handover = run.handovers.front();
		const Train& arriving = trainOf(run, kPaimpolArrival);
		const Train& returning = trainOf(run, kPaimpolDeparture);
		const int stop = handover.predecessorStops.front();
		if (arriving.Stations[stop].StepStopped == 0 || returning.StationDepartures[returning.runStartStop] >= 0.0)
			return;
		++occupiedSteps;
		const bool arrivingStands = !arriving.OutOfSimulation && arriving.StoppedForServiceStop;
		const bool returningStands = returning.CanEnter && !returning.OutOfSimulation;
		if (arrivingStands == returningStands)
			gap = "the platform has either zero or two trains at step " + std::to_string(step);
		const Train& standing = arrivingStands ? arriving : returning;
		const Route& route = run.infra.routes[standing.indexOfRoute];
		for (const std::string& id : routeSectionsUnder(route, standing.instant_spatial_position[step], standing.train_length))
			for (const Section& section : route.sequence_of_block_sections)
				if (section.ID == id && section.code != 0)
					gap = "the platform section " + id + " was released at step " + std::to_string(step); }, Qt::DirectConnection);
	simulation.runSimulation();
	QVERIFY2(gap.empty(), gap.c_str());
	QVERIFY2(occupiedSteps >= measure.turnaroundSeconds,
		(std::to_string(occupiedSteps) + " steps of " + std::to_string(step) + ", arrival " + std::to_string(simulation.run().handovers.front().arrivalSeconds)
			+ ", departure " + std::to_string(trainOf(simulation.run(), kPaimpolDeparture).StationDepartures[trainOf(simulation.run(), kPaimpolDeparture).runStartStop]))
			.c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY2(handover.state == RollingStockHandover::State::Done, handover.reason.c_str());
	const Train& arriving = trainOf(run, kPaimpolArrival);
	const Train& returning = trainOf(run, kPaimpolDeparture);
	QCOMPARE(returning.formedFrom, arriving.trainDescription);
	QCOMPARE(returning.runStartStop, returnStartsAtTurn ? 0 : 7);
	QVERIFY(haltsAtStop(returning, returning.runStartStop));
	QCOMPARE(returning.departureNotBefore, handover.arrivalSeconds + measure.turnaroundSeconds);
	QVERIFY(returning.StationDepartures[returning.runStartStop] >= returning.departureNotBefore);
	QVERIFY(returning.StationArrivals[returning.numStations - 1] > 0.0);
	for (int stop = 0; stop < returning.runStartStop; ++stop) {
		QVERIFY(returning.StationArrivals[stop] < 0.0);
		QVERIFY(returning.StationDepartures[stop] < 0.0);
	}
	QVERIFY(arriving.StationArrivals[arriving.numStations - 1] < 0.0);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QVERIFY(run.appliedMeasures[0].measure.source == (byHand ? MeasureSource::ByHand : MeasureSource::Scenario));
	QCOMPARE(run.appliedMeasures[0].step, static_cast<int>(measure.timeSeconds));
	QVERIFY(run.appliedMeasures[0].effects.at(0).outcome == MeasureOutcome::ShortTurned);
	if (byHand) {
		const std::vector<SceneMeasure> saved = byHandSceneMeasures(scene, run.appliedMeasures);
		QCOMPARE(saved.size(), std::size_t{1});
		QCOMPARE(saved[0].fromStationId, turn);
		QCOMPARE(saved[0].returnServiceId, std::string(kPaimpolDeparture));
		QCOMPARE(saved[0].timeSeconds, measure.timeSeconds);
		scene.scenarios.back().measures = saved;
		QVERIFY(!hasErrors(validateScene(scene)));
	}

	QCOMPARE(run.passengers.size(), std::size_t{4});
	for (const Passenger& traveller : run.passengers) {
		const auto events = run.passengerHistory.eventsOf(traveller.ListIndex, std::numeric_limits<int>::max());
		std::string history = traveller.ID + ":";
		for (const PassengerEvent& event : events)
			history += std::string(" ") + passengerEventKindName(event.kind) + "/" + passengerEventReasonName(event.reason) + "@"
				+ run.passengerHistory.place(event.place).station + "/" + std::to_string(event.time);
		const auto has = [&](PassengerEventKind kind, PassengerEventReason reason) {
			return std::any_of(events.begin(), events.end(), [&](const PassengerEvent& event) { return event.kind == kind && event.reason == reason; });
		};
		if (traveller.ID == "at_turn" || traveller.ID == "at_turn_planned") {
			QVERIFY2(has(PassengerEventKind::Boarded, PassengerEventReason::None), history.c_str());
			continue;
		}
		// With the two trains of the case only, a passenger who plans again finds no route and waits; that is the new plan.
		const auto replansAt = [&](PassengerEventKind kind) {
			const auto cut = std::find_if(events.begin(), events.end(), [&](const PassengerEvent& event) {
				return event.kind == kind && event.reason == PassengerEventReason::TrainCancelled;
			});
			return cut != events.end() && std::next(cut) != events.end()
				&& run.passengerHistory.place(std::next(cut)->place).station == run.passengerHistory.place(cut->place).station
				&& (std::next(cut)->kind == PassengerEventKind::Replanned || std::next(cut)->reason == PassengerEventReason::NoRoute);
		};
		if (traveller.ID == "onboard") {
			QVERIFY2(replansAt(PassengerEventKind::SetDown), history.c_str());
			QVERIFY2(history.find("set_down/train_cancelled@" + turn) != std::string::npos, history.c_str());
		} else if (traveller.ID == "late_prefix") {
			QVERIFY2(has(PassengerEventKind::Missed, PassengerEventReason::TrainCancelled), history.c_str());
			QVERIFY2(!has(PassengerEventKind::Missed, PassengerEventReason::NoLongerCalls), history.c_str());
		} else {
			QVERIFY2(replansAt(PassengerEventKind::Missed), history.c_str());
			QVERIFY(!has(PassengerEventKind::Boarded, PassengerEventReason::None));
		}
	}
	if (!againstBaseline)
		return;
	// The comparison with the baseline shows the journeys to Paimpol that the short turn cut and the return that no longer calls there.
	DelayRunSnapshot turned;
	turned.hasPassengers = true;
	turned.passengerSummary = summarisePassengerRun(simulation.run());
	turned.originDestinations = summariseOriginDestinations(simulation.run().passengers);
	const PassengerBaselineComparison comparison = comparePassengersAgainstBaseline(baseline, turned);
	QVERIFY(comparison.scenario.completedJourneys < comparison.baseline.completedJourneys);
	const auto changed = [&comparison](const char* origin, const char* destination) {
		return std::any_of(comparison.changedPairs.begin(), comparison.changedPairs.end(), [&](const OriginDestinationChange& pair) {
			return pair.origin == origin && pair.destination == destination && pair.scenarioNotReached > pair.baselineNotReached;
		});
	};
	QVERIFY(changed("Guingamp", "Paimpol"));
	QVERIFY(changed("Paimpol", "Guingamp"));
}

QTEST_GUILESS_MAIN(TestRollingStockHandover)
#include "test_rollingstockhandover.moc"
