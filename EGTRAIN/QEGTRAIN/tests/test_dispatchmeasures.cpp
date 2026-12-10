// Dispatching measures as the run applies them (simulation/DispatchMeasures.h): which stop a cancellation ends a train at, and
// what the run records.

#include "simulation/DispatchMeasures.h"
#include "simulation/PassengerJourneys.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/SimulationRun.h"

#include <QTest>

#include <cmath>
#include <iterator>
#include <list>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace {

// A train of service s that calls at A, B and C, the stops at the ends of arcs of its route, and has not entered the network.
Train train(int occurrence) {
	Train result;
	result.serviceId = "s";
	result.serviceOccurrence = occurrence;
	result.trainDescription = "s-" + std::to_string(occurrence);
	result.numStations = 3;
	result.Stations.resize(3);
	const char* names[] = {"A", "B", "C"};
	for (int stop = 0; stop < 3; ++stop) {
		Node& node = result.Stations[static_cast<std::size_t>(stop)];
		node.stationName = names[stop];
		node.X = 1.0 + stop;
		node.StepStopped = 0;
		result.stationBlockSection[stop] = stop;
		result.stationArc[stop] = 0;
	}
	result.Start_Node_X = 0.0;
	result.CanEnter = false;
	result.OutOfSimulation = false;
	result.StoppedForServiceStop = false;
	return result;
}

// The train has entered and left its stops before `stop`.
void leftStopsBefore(Train& t, int stop) {
	t.CanEnter = true;
	for (int earlier = 0; earlier < stop; ++earlier)
		t.Stations[static_cast<std::size_t>(earlier)].StepStopped = 10;
}

// A measure of service s from the station, or complete with an empty station.
DispatchMeasure cancel(const std::string& id, const std::string& fromStation, int occurrence = 0, double time = 0.0) {
	DispatchMeasure measure;
	measure.id = id;
	measure.serviceId = "s";
	measure.occurrence = occurrence;
	measure.fromStation = fromStation;
	measure.timeSeconds = time;
	return measure;
}

// A run with the trains of two occurrences of service s.
SimulationRun twoTrains() {
	SimulationRun run;
	run.trains = {train(1), train(2)};
	run.numTrains = 2;
	return run;
}

// Train s-1 of the run stands at B, on platform B.1, from step 100, with its dwell of 30 s over and its planned departure at 140 s,
// so that it leaves at 141 s unless something holds it. Train s-2 runs.
void standAtB(SimulationRun& run) {
	Train& standing = run.trains[0];
	leftStopsBefore(standing, 1);
	standing.StoppedForServiceStop = true;
	standing.CurrentServiceStop = "B";
	Node& node = standing.Stations[1];
	node.stationPlatformId = "B.1";
	node.StepStopped = 41;
	node.StopTime = 30;
	standing.stop = 100;
	standing.ScheduledDepartures[1] = 140;
	run.trains[1].CanEnter = true;
}

// A passenger of journey j who changes at B from train s-2 to train s-1: on board of s-2, or, with `walkingUntil` at 0 or more,
// alighted from it and walking to platform B.1 until that second of the day.
Passenger transferring(const std::string& id, int walkingUntil = -1) {
	Passenger passenger;
	passenger.ID = id;
	passenger.IsIntheNetwork = true;
	passenger.current_JourneyID = "j";
	passenger.current_TripID = walkingUntil < 0 ? "j.1" : "j.2";
	Journey journey;
	journey.ID = "j";
	Trip ride;
	ride.TripID = "j.1";
	ride.Dep_Station_ID = "A";
	ride.Arr_Station_ID = "B";
	ride.TrainServiceDescription = "s-2";
	ride.IsTripStarted = true;
	Trip change;
	change.TripID = "j.2";
	change.Dep_Station_ID = "B";
	change.Dep_Station_Platform_ID = "B.1";
	change.Arr_Station_ID = "C";
	change.TrainServiceDescription = "s-1";
	if (walkingUntil < 0) {
		passenger.CurrentStatus = PassengerStatus::OnBoard;
		passenger.Current_Train_Boarded = "s-2";
		passenger.Current_Arrival_Station = "B";
	} else {
		ride.IsTripCompleted = true;
		change.IsTripStarted = true;
		change.Actual_Departure_Time = walkingUntil;
		passenger.CurrentStatus = PassengerStatus::OnPlatform;
		passenger.Current_WaitingStationID = "B";
		passenger.Current_WaitingStationPlatformID = "B.1";
		passenger.Current_Train_To_Wait = "s-1";
		passenger.Current_Arrival_Station = "C";
	}
	journey.Trips = {ride, change};
	passenger.Journeys = {journey};
	return passenger;
}

// Train s-1 waits at B for train s-2 for up to maxWait seconds: transfer connection t1.
void connectAtB(SimulationRun& run, int maxWait = 60) {
	run.settings.startingSimulationTime = 0;
	run.transferConnections = {{"t1", 1, 0, "B", maxWait}};
}

// Registers the passengers of the run.
void addPassengers(SimulationRun& run, std::list<Passenger> passengers) {
	run.passengers = std::move(passengers);
	run.numPassengers = static_cast<int>(run.passengers.size());
	run.passengerFlow.build(run.passengers);
}

// The feeder, train `feeder` of the run, came to a stand at B in step standStart and has left it, from a platform `platforms`
// numbers away from the one of s-1 there, a walk of 30 s for each.
void feederStoodAtB(SimulationRun& run, int standStart, int platforms, int feeder = 1) {
	Train& train = run.trains[static_cast<std::size_t>(feeder)];
	leftStopsBefore(train, 2);
	train.StationStandStarts[1] = standStart;
	train.stationPlatformNumber[1] = 1;
	run.trains[0].stationPlatformNumber[1] = 1 + platforms;
}

// The feeder, train `feeder` of the run, has not reached B, where it is planned at `arrival`, on a platform `platforms` numbers
// away from the one of s-1 there.
void feederDueAtB(SimulationRun& run, int arrival, int platforms, int feeder = 1) {
	Train& train = run.trains[static_cast<std::size_t>(feeder)];
	leftStopsBefore(train, 1);
	train.ScheduledArrivals[1] = arrival;
	train.stationPlatformNumber[1] = 1;
	run.trains[0].stationPlatformNumber[1] = 1 + platforms;
}

// A connection hold of train s-1 at B for s-2 that takes effect at step 141.
DispatchMeasure holdAtB() {
	DispatchMeasure measure;
	measure.id = "hold-1";
	measure.type = MeasureType::HoldConnection;
	measure.serviceId = "s";
	measure.occurrence = 1;
	measure.fromStation = "B";
	measure.feederTrain = "s-2";
	measure.holdSeconds = 60;
	measure.transferringPassengers = {0};
	measure.timeSeconds = 141;
	measure.source = MeasureSource::Automatic;
	return measure;
}

} // namespace

class TestDispatchMeasures : public QObject {
	Q_OBJECT

private slots:
	void shortTurnRefusals_data();
	/// A short turn that cannot be done changes nothing and says why.
	void shortTurnRefusals();
	/// A short turn ends the run of the train at the station and forms the return train there through a handover.
	void shortTurnFormsTheReturnTrain();
	/// A dormant return stays out until a successful short turn; cancellation keeps it out permanently.
	void standbyFormationAndCancellation();
	/// A short turn with a turnaround of its own uses it, and keeps it when saved.
	void shortTurnTakesItsOwnTurnaround();
	/// The pending handovers that formed the return train and that the train continued in are dissolved.
	void shortTurnReplacesPendingHandovers();
	/// A return train cannot turn back into the train that is to form it.
	void shortTurnRefusesACycle();
	void cancelledReturnDoesNotEnter();
	/// The layout check finds the stop where the train can turn.
	void shortTurnLayoutIsCheckedBeforeTheRun();
	/// A standby return whose short turn a later short turn of the same train replaces is dormant again and does not enter.
	void supersededShortTurnLeavesTheStandbyReturnDormant();
	/// A breakdown that ends the run of the turning train dissolves the short turn, and its standby return is dormant again.
	void breakdownOfTheTurningTrainLeavesTheStandbyReturnDormant();
	/// On a route that calls at the turn station twice, the train ends its run at the call that the short turn checked, not at its
	/// first call there, whether it has entered or not.
	void shortTurnEndsAtTheCheckedCallOfALoop_data();
	void shortTurnEndsAtTheCheckedCallOfALoop();
	void completeCancellationKeepsATrainOut();
	void cancellationFromAStationEndsTheRunThere();
	void completeCancellationEndsARunningTrainAtItsNextStop();
	void stationBehindTheTrainEndsItAtItsNextStop();
	void trainThatLeftOrEndsEarlierKeepsItsEnd();
	void occurrenceNamesOneTrain();
	void dueMeasuresApplyOnceInTheirOrder();
	void queuedMeasuresApplyByHandAtTheNextStep();
	void stopsAheadLeaveOutTheStopsBehind();
	void byHandMeasuresBecomeSceneMeasures();
	void appliedMeasureTextNamesTimeSourceAndEffects();
	void stopThatCannotEndTheRunGivesTheNextStop();
	void onlyEffectsThatChangeATrainCount();
	/// Keeps dwell changes in the run record.
	void recordsDwellControlActions();
	void closedQueueRefusesMeasures();
	void holdKeepsATrainThatStandsAtTheStation();
	/// Without passengers, the train waits until the passengers of the feeder that stood at the station could have walked over.
	void holdWaitsForTheFeederAndTheWalk();
	/// A run without transfer connections holds nothing.
	void holdNeedsATransferConnection();
	void holdNeedsTheWalkToEndWithinTheWait_data();
	/// The passengers of a feeder that is due must be able to walk over before the wait ends.
	void holdNeedsTheWalkToEndWithinTheWait();
	void holdIgnoresAFeederThatDoesNotCome_data();
	/// No hold for a feeder that is not predicted at the station.
	void holdIgnoresAFeederThatDoesNotCome();
	void holdEndsAtTheEndOfTheWait();
	void holdEndsWhenThePassengersHaveBoarded();
	void holdIsListedWithItsFeederAndCounted();
	void holdEndsWhenTheFeederNoLongerCallsThere();
	void holdWaitsOnlyForWalksThatEndInTime();
	void holdOfATrainThatLeavesTheNetworkCountsToThatStep();
	/// Of several connections of one departure, the train holds for the one that ends last within its own wait.
	void holdForTheConnectionThatEndsLast();
	/// A train whose feeder no longer comes holds for another connection of the departure that still needs it.
	void holdMovesToAnotherConnection();
	void transferConnectionMaxWaitFindsThePair();
	void breakdownEndsTheRunInItsFirstStep();
	void breakdownEndsOnlyTheRunsInTheNetworkWhileItLasts();
	void cancellationAndBreakdownEndAtTheEarlierStop();
	/// The transition of a timetable switch ends an old-plan train before a closed section once, in the first step at or after S.
	void switchTransitionAppliesOnce();
	/// A closure that starts after S does not end the run of an old-plan train.
	void switchTransitionIgnoresALaterClosure();
	/// The transition ends a train that calls at a station twice at the call before the closure.
	void switchTransitionEndsAtTheCallBeforeTheClosure();
	/// A train whose route ends where another route leads on into a closed section the same way ends at its last stop.
	void switchTransitionCountsAClosureBeyondTheRouteEnd();
	/// A transition rule ends its train at its station or next stop in place of the default transition.
	void switchTransitionRuleReplacesTheDefault();
	/// A transition rule with a variant train short turns its train into it with the turnaround of the case, and a refused short
	/// turn leaves the train ending at the station.
	void switchTransitionRuleContinuesAsAVariantTrain();
	/// A suspended train is cancelled at the announcement of its switch, before the start, or when it is due to enter if earlier.
	void switchCancelsSuspendedTrainsAtTheAnnouncement();
};

void TestDispatchMeasures::completeCancellationKeepsATrainOut() {
	SimulationRun run = twoTrains();
	DispatchMeasure measure = cancel("m", "", 1);
	measure.source = MeasureSource::ByHand;
	const AppliedMeasure applied = applyMeasure(run, measure, 30);
	QVERIFY(run.trains[0].OutOfSimulation);
	QCOMPARE(run.trains[0].runEndStop, -1);
	QVERIFY(!run.trains[1].OutOfSimulation);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QCOMPARE(applied.step, 30);
	QVERIFY(applied.measure.source == MeasureSource::ByHand);
	QCOMPARE(applied.effects.size(), std::size_t{1});
	QCOMPARE(applied.effects[0].trainDescription, std::string("s-1"));
	QVERIFY(applied.effects[0].outcome == MeasureOutcome::NotEntered);
	QCOMPARE(measureEffectText(applied.effects[0]), std::string("does not enter"));
}

void TestDispatchMeasures::cancellationFromAStationEndsTheRunThere() {
	SimulationRun run = twoTrains();
	const AppliedMeasure applied = applyMeasure(run, cancel("m", "B", 1), 0);
	QVERIFY(!run.trains[0].OutOfSimulation);
	QCOMPARE(run.trains[0].runEndStop, 1);
	QVERIFY(applied.effects[0].outcome == MeasureOutcome::EndsAtStop);
	QCOMPARE(measureEffectText(applied.effects[0]), std::string("ends at B"));
	// From its first stop a train that has not entered does not enter.
	QVERIFY(applyMeasure(run, cancel("first", "A", 2), 0).effects[0].outcome == MeasureOutcome::NotEntered);
	QVERIFY(run.trains[1].OutOfSimulation);
}

void TestDispatchMeasures::completeCancellationEndsARunningTrainAtItsNextStop() {
	SimulationRun run = twoTrains();
	leftStopsBefore(run.trains[0], 1);
	const AppliedMeasure applied = applyMeasure(run, cancel("m", "", 1), 100);
	QCOMPARE(run.trains[0].runEndStop, 1);
	QVERIFY(applied.effects[0].outcome == MeasureOutcome::EndsAtNextStop);
	QCOMPARE(measureEffectText(applied.effects[0]), std::string("ends at its next stop, B"));
	// A train that stands at a stop ends there.
	run.trains[1].CanEnter = true;
	run.trains[1].Stations[0].StepStopped = 1;
	run.trains[1].StoppedForServiceStop = true;
	applyMeasure(run, cancel("standing", "", 2), 100);
	QCOMPARE(run.trains[1].runEndStop, 0);
}

void TestDispatchMeasures::stationBehindTheTrainEndsItAtItsNextStop() {
	SimulationRun run = twoTrains();
	leftStopsBefore(run.trains[0], 2);
	const AppliedMeasure applied = applyMeasure(run, cancel("m", "B", 1), 400);
	QCOMPARE(run.trains[0].runEndStop, 2);
	QVERIFY(applied.effects[0].outcome == MeasureOutcome::StationBehind);
	QCOMPARE(measureEffectText(applied.effects[0]), std::string("has passed the station and ends at its next stop, C"));
}

void TestDispatchMeasures::trainThatLeftOrEndsEarlierKeepsItsEnd() {
	SimulationRun run = twoTrains();
	run.trains[0].CanEnter = true;
	run.trains[0].OutOfSimulation = true;
	QVERIFY(applyMeasure(run, cancel("left", "B", 1), 900).effects[0].outcome == MeasureOutcome::AlreadyLeft);
	QCOMPARE(run.trains[0].runEndStop, -1);
	applyMeasure(run, cancel("first", "B", 2), 0);
	const AppliedMeasure later = applyMeasure(run, cancel("second", "C", 2), 10);
	QCOMPARE(run.trains[1].runEndStop, 1);
	QVERIFY(later.effects[0].outcome == MeasureOutcome::AlreadyEndsEarlier);
	QCOMPARE(measureEffectText(later.effects[0]), std::string("already ends at B"));
}

void TestDispatchMeasures::occurrenceNamesOneTrain() {
	SimulationRun run = twoTrains();
	const AppliedMeasure every = applyMeasure(run, cancel("every", "C"), 0);
	QCOMPARE(every.effects.size(), std::size_t{2});
	QCOMPARE(run.trains[0].runEndStop, 2);
	QCOMPARE(run.trains[1].runEndStop, 2);
	DispatchMeasure other = cancel("other", "");
	other.serviceId = "t";
	QVERIFY(applyMeasure(run, other, 0).effects.empty());
	QCOMPARE(run.appliedMeasures.size(), std::size_t{2});
}

void TestDispatchMeasures::dueMeasuresApplyOnceInTheirOrder() {
	SimulationRun run = twoTrains();
	run.measures = {cancel("early", "C", 1, 5.0), cancel("late", "B", 2, 20.0)};
	applyDueMeasures(run, 4);
	QVERIFY(run.appliedMeasures.empty());
	applyDueMeasures(run, 5);
	applyDueMeasures(run, 6);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QCOMPARE(run.appliedMeasures[0].measure.id, std::string("early"));
	QCOMPARE(run.appliedMeasures[0].step, 5);
	applyDueMeasures(run, 30);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{2});
	QCOMPARE(run.appliedMeasures[1].step, 30);
	QCOMPARE(run.nextMeasure, std::size_t{2});
}

void TestDispatchMeasures::queuedMeasuresApplyByHandAtTheNextStep() {
	SimulationRun run = twoTrains();
	MeasureQueue queue;
	queue.open();
	// The window submits from its own thread.
	std::thread window([&queue] {
		queue.submit(cancel("first", "B", 1, 5.0));
		queue.submit(cancel("second", "", 2, 5.0));
	});
	window.join();
	applyQueuedMeasures(run, queue, 42);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{2});
	QCOMPARE(run.appliedMeasures[0].measure.id, std::string("first"));
	QCOMPARE(run.appliedMeasures[1].measure.id, std::string("second"));
	for (const AppliedMeasure& applied : run.appliedMeasures) {
		QCOMPARE(applied.step, 42);
		QCOMPARE_EQ(applied.measure.timeSeconds, 42.0);
		QVERIFY(applied.measure.source == MeasureSource::ByHand);
	}
	QCOMPARE(run.trains[0].runEndStop, 1);
	QVERIFY(run.trains[1].OutOfSimulation);
	// The queue is empty afterwards, so the next step applies nothing again.
	applyQueuedMeasures(run, queue, 43);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{2});
	QVERIFY(queue.take().empty());
}

void TestDispatchMeasures::stopsAheadLeaveOutTheStopsBehind() {
	SimulationRun run = twoTrains();
	// The run gives the last stop the position of its station when it starts, so the copy made before the run does the same.
	run.trains[0].Stations[2].X = 0.0;
	run.infra.stations.resize(2);
	run.infra.stations[0].stationName = "B";
	run.infra.stations[0].X = 2.0;
	run.infra.stations[1].stationName = "C";
	run.infra.stations[1].X = 3.0;
	const std::vector<RunStop> stops = runStops(run, run.trains[0]);
	QCOMPARE(stops.size(), std::size_t{3});
	QCOMPARE_EQ(stops[2].routeMetres, 3000.0);
	// Before it enters every stop is ahead; the stops lie at 1000, 2000 and 3000 m.
	QCOMPARE(stopsAhead(stops, -9999.0), std::vector<std::string>({"A", "B", "C"}));
	QCOMPARE(stopsAhead(stops, 1500.0), std::vector<std::string>({"B", "C"}));
	// A train that stands at B, a little short of it, can still end there.
	QCOMPARE(stopsAhead(stops, 2000.5), std::vector<std::string>({"B", "C"}));
	QCOMPARE(stopsAhead(stops, 3200.0), std::vector<std::string>());
}

void TestDispatchMeasures::byHandMeasuresBecomeSceneMeasures() {
	SceneModel scene;
	// Two stations have the label B; the service calls at the second, so a saved measure names that one.
	SceneStation elsewhere;
	elsewhere.id = "st_b_elsewhere";
	elsewhere.name = "B";
	SceneStation station;
	station.id = "st_b";
	station.name = "B";
	scene.stations = {elsewhere, station};
	SceneService service;
	service.id = "s";
	SceneStop stopAtB;
	stopAtB.stationId = "st_b";
	service.stops = {stopAtB};
	scene.services = {service};
	SceneScenario scenario;
	scenario.id = "base";
	SceneMeasure existing;
	existing.id = "by_hand";
	scenario.measures = {existing};
	scene.scenarios = {scenario};

	std::vector<AppliedMeasure> applied(3);
	applied[0].measure = cancel("scenario", "B", 1);
	applied[0].step = 10;
	applied[1].measure = cancel("by_hand_1", "B", 2);
	applied[1].measure.source = MeasureSource::ByHand;
	applied[1].step = 300;
	applied[2].measure = cancel("by_hand_2", "", 0);
	applied[2].measure.source = MeasureSource::ByHand;
	applied[2].step = 420;

	const std::vector<SceneMeasure> measures = byHandSceneMeasures(scene, applied);
	QCOMPARE(measures.size(), std::size_t{2});
	// The ids are new in the scene and differ from each other.
	QCOMPARE(measures[0].id, std::string("by_hand_2"));
	QCOMPARE(measures[1].id, std::string("by_hand_3"));
	QCOMPARE(measures[0].serviceId, std::string("s"));
	QVERIFY(measures[0].hasOccurrence);
	QCOMPARE(measures[0].occurrence, 2);
	QCOMPARE_EQ(measures[0].timeSeconds, 300.0);
	// The run names the station by its name, the scene by its id.
	QCOMPARE(measures[0].fromStationId, std::string("st_b"));
	QVERIFY(!measures[1].hasOccurrence);
	QCOMPARE(measures[1].occurrence, 1);
	QCOMPARE(measures[1].fromStationId, std::string());
	QCOMPARE_EQ(measures[1].timeSeconds, 420.0);
}

void TestDispatchMeasures::appliedMeasureTextNamesTimeSourceAndEffects() {
	SimulationRun run = twoTrains();
	leftStopsBefore(run.trains[1], 1);
	DispatchMeasure measure = cancel("cancel_s", "B");
	measure.source = MeasureSource::ByHand;
	const AppliedMeasure applied = applyMeasure(run, measure, 600);
	QCOMPARE(appliedMeasureText(applied, 8 * 3600), std::string("08:10:00 cancel_s (by hand): s-1 ends at B; s-2 ends at B"));
	AppliedMeasure none;
	none.measure = cancel("gone", "");
	none.measure.serviceId = "x";
	QCOMPARE(appliedMeasureText(none, 0), std::string("00:00:00 gone (scenario): no train of service x in the run"));
	// A timetable switch names itself as the source of its cancellations.
	AppliedMeasure switched = applied;
	switched.measure.id = "closure";
	switched.measure.source = MeasureSource::TimetableSwitch;
	QCOMPARE(appliedMeasureText(switched, 8 * 3600), std::string("08:10:00 closure (timetable switch): s-1 ends at B; s-2 ends at B"));
}

void TestDispatchMeasures::stopThatCannotEndTheRunGivesTheNextStop() {
	SimulationRun run = twoTrains();
	// B is not at the end of an arc of the route, so the train cannot end its run there.
	run.trains[0].stationArc[1] = -1;
	const AppliedMeasure applied = applyMeasure(run, cancel("m", "B", 1), 0);
	QVERIFY(applied.effects[0].outcome == MeasureOutcome::CannotEndThere);
	QCOMPARE(run.trains[0].runEndStop, 2);
	QCOMPARE(measureEffectText(applied.effects[0]), std::string("cannot end its run at the station and ends at its next stop, C"));
	QVERIFY(measureChangedTrain(applied.effects[0]));
}

void TestDispatchMeasures::onlyEffectsThatChangeATrainCount() {
	MeasureEffect effect;
	for (const MeasureOutcome changed : {MeasureOutcome::NotEntered, MeasureOutcome::EndsAtStop, MeasureOutcome::EndsAtNextStop,
			 MeasureOutcome::StationBehind, MeasureOutcome::CannotEndThere, MeasureOutcome::DwellShortened, MeasureOutcome::DwellExtended}) {
		effect.outcome = changed;
		QVERIFY(measureChangedTrain(effect));
	}
	for (const MeasureOutcome unchanged : {MeasureOutcome::NoStopLeft, MeasureOutcome::AlreadyLeft, MeasureOutcome::AlreadyEndsEarlier}) {
		effect.outcome = unchanged;
		QVERIFY(!measureChangedTrain(effect));
	}
}

void TestDispatchMeasures::recordsDwellControlActions() {
	SimulationRun run = twoTrains();
	const AppliedMeasure shortened = recordDwellControlMeasure(run, run.trains[0], 1, 600, -25.0);
	QVERIFY(shortened.measure.source == MeasureSource::DwellControl);
	QCOMPARE(shortened.effects.size(), std::size_t{1});
	QVERIFY(shortened.effects[0].outcome == MeasureOutcome::DwellShortened);
	QCOMPARE(appliedMeasureText(shortened, 8 * 3600),
		std::string("08:10:00 dwell-control (dwell control): s-1 dwell shortened by 25 s at B"));

	const AppliedMeasure extended = recordDwellControlMeasure(run, run.trains[1], 1, 720, 40.0);
	QVERIFY(extended.effects[0].outcome == MeasureOutcome::DwellExtended);
	QCOMPARE(appliedMeasureText(extended, 8 * 3600),
		std::string("08:12:00 dwell-control (dwell control): s-2 dwell extended by 40 s at B"));

	// Dwell control records are automatic and never exported as by-hand scenario measures.
	SceneModel scene;
	QVERIFY(byHandSceneMeasures(scene, run.appliedMeasures).empty());
}

void TestDispatchMeasures::closedQueueRefusesMeasures() {
	MeasureQueue queue;
	// A queue that no run opened takes nothing.
	QVERIFY(!queue.submit(cancel("early", "")));
	queue.open();
	QVERIFY(queue.submit(cancel("first", "")));
	// The last step takes what is queued and closes the queue.
	SimulationRun run = twoTrains();
	applyQueuedMeasures(run, queue, 599, true);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QVERIFY(!queue.submit(cancel("late", "")));
	QVERIFY(queue.take().empty());
	// The next run opens it again, empty.
	queue.open();
	QVERIFY(queue.take().empty());
}

// A hold keeps a train that stands at its station there and counts as its dwell; a train elsewhere is not held.
void TestDispatchMeasures::holdKeepsATrainThatStandsAtTheStation() {
	SimulationRun run = twoTrains();
	standAtB(run);
	QVERIFY(!run.trains[0].dwellsAtServiceStop(140));
	const AppliedMeasure applied = applyMeasure(run, holdAtB(), 141);
	QVERIFY(applied.effects[0].outcome == MeasureOutcome::Held);
	QCOMPARE(run.trains[0].connectionHold, 0);
	QCOMPARE(run.trains[0].connectionHeldStop, 1);
	QVERIFY(run.trains[0].dwellsAtServiceStop(140));
	QCOMPARE(measureEffectText(applied.effects[0]), std::string("waits at B"));
	QVERIFY(measureChangedTrain(applied.effects[0]));
	DispatchMeasure elsewhere = holdAtB();
	elsewhere.occurrence = 2;
	const AppliedMeasure missed = applyMeasure(run, elsewhere, 141);
	QVERIFY(missed.effects[0].outcome == MeasureOutcome::NotStanding);
	QCOMPARE(run.trains[1].connectionHold, -1);
	QCOMPARE(measureEffectText(missed.effects[0]), std::string("did not stand at B"));
	QVERIFY(!measureChangedTrain(missed.effects[0]));
}

// Train s-2 came to a stand at B in step 130, one platform away from s-1, so its passengers are ready to board at 160. Train s-1
// could leave at 141 and waits until then.
void TestDispatchMeasures::holdWaitsForTheFeederAndTheWalk() {
	SimulationRun run = twoTrains();
	standAtB(run);
	connectAtB(run);
	feederStoodAtB(run, 130, 1);
	holdConnections(run, 140);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	const AppliedMeasure& applied = run.appliedMeasures[0];
	QVERIFY(applied.measure.type == MeasureType::HoldConnection);
	QVERIFY(applied.measure.source == MeasureSource::Automatic);
	QCOMPARE(applied.measure.id, std::string("t1"));
	QCOMPARE(applied.measure.feederTrain, std::string("s-2"));
	QCOMPARE(applied.measure.fromStation, std::string("B"));
	QCOMPARE(applied.measure.holdSeconds, 60);
	QCOMPARE(applied.step, 141);
	QVERIFY(applied.measure.transferringPassengers.empty());
	QCOMPARE(connectionHoldText(applied), std::string("Holding for s-2"));
	holdConnections(run, 159);
	QCOMPARE(run.trains[0].connectionHold, 0);
	holdConnections(run, 160);
	QCOMPARE(run.trains[0].connectionHold, -1);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QCOMPARE(appliedMeasureText(run.appliedMeasures[0], 0),
		std::string("00:02:21 t1 (automatic): s-1 holds the connection from s-2: waited at B for 20 s, 0 boarded"));
}

void TestDispatchMeasures::holdNeedsATransferConnection() {
	SimulationRun run = twoTrains();
	standAtB(run);
	feederStoodAtB(run, 130, 1);
	holdConnections(run, 140);
	QVERIFY(run.appliedMeasures.empty());
	QCOMPARE(run.trains[0].connectionHold, -1);
}

void TestDispatchMeasures::holdNeedsTheWalkToEndWithinTheWait_data() {
	QTest::addColumn<int>("arrival");
	QTest::addColumn<bool>("held");
	QTest::newRow("ready before the end of the wait") << 200 << true;
	QTest::newRow("ready at the end of the wait") << 201 << false;
}

// Train s-1 could leave at 141 and waits for up to 150 s, to 291. The feeder is due at B three platforms away, 90 s of walking.
void TestDispatchMeasures::holdNeedsTheWalkToEndWithinTheWait() {
	QFETCH(int, arrival);
	QFETCH(bool, held);
	SimulationRun run = twoTrains();
	standAtB(run);
	connectAtB(run, 150);
	feederDueAtB(run, arrival, 3);
	holdConnections(run, 140);
	QCOMPARE(run.appliedMeasures.size(), held ? std::size_t{1} : std::size_t{0});
}

void TestDispatchMeasures::holdIgnoresAFeederThatDoesNotCome_data() {
	QTest::addColumn<QString>("feeder");
	QTest::addColumn<bool>("held");
	QTest::newRow("due") << "due" << true;
	QTest::newRow("ends its run at the station") << "ends there" << true;
	QTest::newRow("ends its run before the station") << "ends before" << false;
	QTest::newRow("cancelled before it entered") << "not entered" << false;
	QTest::newRow("no planned arrival there") << "no arrival" << false;
	QTest::newRow("stands there since its early arrival") << "stands early" << false;
	QTest::newRow("came to a stand there in this step") << "stands now" << true;
}

// A feeder that is due at B at 190 holds s-1, also when its run ends at B, where its passengers alight. A feeder whose run ends
// before B, that does not enter or that has no planned arrival at B is not predicted there and holds nothing. A feeder that
// arrived early, at 100, and stands at B until its planned departure at 200 has brought its passengers, although it is predicted
// there at its planned arrival; one that came to a stand in this step holds s-1 for the step in which they alight.
void TestDispatchMeasures::holdIgnoresAFeederThatDoesNotCome() {
	QFETCH(QString, feeder);
	QFETCH(bool, held);
	SimulationRun run = twoTrains();
	standAtB(run);
	connectAtB(run);
	feederDueAtB(run, 190, 0);
	Train& train = run.trains[1];
	if (feeder == "ends there")
		train.runEndStop = 1;
	else if (feeder == "ends before")
		train.runEndStop = 0;
	else if (feeder == "not entered") {
		train.CanEnter = false;
		train.OutOfSimulation = true;
	} else if (feeder == "no arrival") {
		train.ScheduledArrivals[1] = -1;
	} else if (feeder.startsWith("stands")) {
		train.StoppedForServiceStop = true;
		train.CurrentServiceStop = "B";
		train.Stations[1].StepStopped = 41;
		train.ScheduledDepartures[1] = 200;
		train.StationArrivals[1] = train.StationStandStarts[1] = feeder == "stands early" ? 100 : 140;
	}
	holdConnections(run, 140);
	QCOMPARE(run.appliedMeasures.size(), held ? std::size_t{1} : std::size_t{0});
}

// A feeder that does not arrive keeps the train until the end of its wait, 60 s after it could leave, and not longer.
void TestDispatchMeasures::holdEndsAtTheEndOfTheWait() {
	SimulationRun run = twoTrains();
	standAtB(run);
	connectAtB(run);
	feederDueAtB(run, 190, 0);
	holdConnections(run, 140);
	holdConnections(run, 199);
	QCOMPARE(run.trains[0].connectionHold, 0);
	QCOMPARE(run.appliedMeasures[0].effects[0].heldSeconds, -1);
	holdConnections(run, 200);
	QCOMPARE(run.trains[0].connectionHold, -1);
	QCOMPARE(run.appliedMeasures[0].effects[0].heldSeconds, 60);
	QCOMPARE(run.appliedMeasures[0].effects[0].boardedPassengers, 0);
	QVERIFY(!run.trains[0].dwellsAtServiceStop(200));
	// The wait is over, so the train does not hold again while it stands there.
	holdConnections(run, 201);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
}

// The passengers of the feeder are ready at 160, but the walker that the hold names walks until 170: the hold ends after that
// passenger has boarded, and counts the passenger.
void TestDispatchMeasures::holdEndsWhenThePassengersHaveBoarded() {
	SimulationRun run = twoTrains();
	standAtB(run);
	connectAtB(run);
	feederStoodAtB(run, 130, 1);
	addPassengers(run, {transferring("walker", 170)});
	holdConnections(run, 140);
	QCOMPARE(run.appliedMeasures[0].measure.transferringPassengers, std::vector<int>{0});
	QCOMPARE(connectionHoldText(run.appliedMeasures[0]), std::string("Holding for s-2 (1 transferring passenger)"));
	holdConnections(run, 165);
	QCOMPARE(run.trains[0].connectionHold, 0);
	// The passenger boards s-1 at 170 s.
	Passenger& walker = run.passengers.front();
	walker.CurrentStatus = PassengerStatus::OnBoard;
	walker.Current_Train_Boarded = "s-1";
	walker.Current_WaitingStationID = walker.Current_WaitingStationPlatformID = walker.Current_Train_To_Wait = kNoneId;
	walker.Journeys.front().Trips.back().Actual_Boarding_Time = 170;
	run.passengerFlow.build(run.passengers);
	holdConnections(run, 170);
	QCOMPARE(run.trains[0].connectionHold, -1);
	QCOMPARE(run.appliedMeasures[0].effects[0].heldSeconds, 30);
	QCOMPARE(run.appliedMeasures[0].effects[0].boardedPassengers, 1);
	QCOMPARE(measureEffectText(run.appliedMeasures[0].effects[0]), std::string("waited at B for 30 s, 1 boarded"));
}

// The results list a hold with its feeder, and count the departures held and the passengers who made them.
void TestDispatchMeasures::holdIsListedWithItsFeederAndCounted() {
	SimulationRun run = twoTrains();
	standAtB(run);
	AppliedMeasure applied = applyMeasure(run, holdAtB(), 141);
	applied.measure.transferringPassengers = {0, 1};
	applied.effects[0].heldSeconds = 84;
	applied.effects[0].boardedPassengers = 2;
	QCOMPARE(appliedMeasureText(applied, 8 * 3600),
		std::string("08:02:21 hold-1 (automatic): s-1 holds the connection from s-2 (2 transferring passengers): waited at B for 84 s, 2 boarded"));
	AppliedMeasure cancelled = applyMeasure(run, cancel("m", "C", 2), 150);
	// A hold of s-1 at B again, after a measure on another train, counts with the first; one at C counts on its own.
	AppliedMeasure elsewhere = applied;
	elsewhere.measure.fromStation = "C";
	const ConnectionHoldCount count = countConnectionHolds({applied, cancelled, applied, elsewhere});
	QCOMPARE(count.held, 2);
	QCOMPARE(count.passengers, 6);
}

// A measure that ends the run of the feeder before the station ends the hold: it no longer comes there.
void TestDispatchMeasures::holdEndsWhenTheFeederNoLongerCallsThere() {
	SimulationRun run = twoTrains();
	standAtB(run);
	connectAtB(run);
	feederDueAtB(run, 190, 0);
	holdConnections(run, 140);
	holdConnections(run, 150);
	QCOMPARE(run.trains[0].connectionHold, 0);
	run.trains[1].runEndStop = 0;
	holdConnections(run, 160);
	QCOMPARE(run.trains[0].connectionHold, -1);
	QCOMPARE(run.appliedMeasures[0].effects[0].heldSeconds, 20);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
}

// The wait of 60 s from step 141 names a walker from the feeder whose walk ends before 201, and keeps the train for that walk after
// the passengers of the feeder are ready at 160; it does not name one whose walk ends later.
void TestDispatchMeasures::holdWaitsOnlyForWalksThatEndInTime() {
	for (int walkingUntil : {200, 201}) {
		SimulationRun run = twoTrains();
		standAtB(run);
		connectAtB(run);
		feederStoodAtB(run, 130, 1);
		addPassengers(run, {transferring("walker", walkingUntil)});
		holdConnections(run, 140);
		QCOMPARE(run.appliedMeasures[0].measure.transferringPassengers.size(), walkingUntil == 200 ? std::size_t{1} : std::size_t{0});
		holdConnections(run, 165);
		QCOMPARE(run.trains[0].connectionHold, walkingUntil == 200 ? 0 : -1);
	}
}

// A held train that leaves the network at the held stop in step 160 (a measure ended its run there) stood held from step 141 to
// step 159.
void TestDispatchMeasures::holdOfATrainThatLeavesTheNetworkCountsToThatStep() {
	SimulationRun run = twoTrains();
	standAtB(run);
	connectAtB(run);
	feederStoodAtB(run, 130, 2);
	holdConnections(run, 140);
	holdConnections(run, 150);
	QCOMPARE(run.trains[0].connectionHold, 0);
	run.trains[0].OutOfSimulation = true;
	holdConnections(run, 160);
	QCOMPARE(run.trains[0].connectionHold, -1);
	QCOMPARE(run.appliedMeasures[0].effects[0].heldSeconds, 19);
}

namespace {
// The trains s-1, s-2 and s-3. Train s-1 stands at B, due to leave at 141.
SimulationRun threeTrainsAtB() {
	SimulationRun run;
	run.trains = {train(1), train(2), train(3)};
	run.numTrains = 3;
	standAtB(run);
	run.trains[2].CanEnter = true;
	run.settings.startingSimulationTime = 0;
	return run;
}
} // namespace

// The passengers of s-2 are ready at 160, those of s-3, due at 150 one platform away, at 180: the train holds for s-3. A
// connection whose own wait of 30 s ends before 180, and one at another station, do not count.
void TestDispatchMeasures::holdForTheConnectionThatEndsLast() {
	SimulationRun run = threeTrainsAtB();
	feederStoodAtB(run, 130, 1, 1);
	feederDueAtB(run, 150, 1, 2);
	run.transferConnections = {{"short", 2, 0, "B", 30}, {"early", 1, 0, "B", 60}, {"late", 2, 0, "B", 60}, {"elsewhere", 2, 0, "C", 600}};
	holdConnections(run, 140);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QCOMPARE(run.appliedMeasures[0].measure.id, std::string("late"));
	QCOMPARE(run.appliedMeasures[0].measure.feederTrain, std::string("s-3"));
	// Of two connections that end at the same time, the first in the list holds.
	SimulationRun tie = threeTrainsAtB();
	feederStoodAtB(tie, 150, 0, 1);
	feederStoodAtB(tie, 150, 0, 2);
	tie.transferConnections = {{"first", 1, 0, "B", 60}, {"second", 2, 0, "B", 60}};
	holdConnections(tie, 140);
	QCOMPARE(tie.appliedMeasures.size(), std::size_t{1});
	QCOMPARE(tie.appliedMeasures[0].measure.id, std::string("first"));
}

// The train holds for s-3, whose passengers are ready at 180. A measure then ends the run of s-3 before B, and the train holds for
// s-2, whose passengers are ready at 160, from the next step on.
void TestDispatchMeasures::holdMovesToAnotherConnection() {
	SimulationRun run = threeTrainsAtB();
	feederStoodAtB(run, 130, 1, 1);
	feederDueAtB(run, 150, 1, 2);
	run.transferConnections = {{"early", 1, 0, "B", 60}, {"late", 2, 0, "B", 60}};
	holdConnections(run, 140);
	QCOMPARE(run.appliedMeasures[0].measure.id, std::string("late"));
	run.trains[2].runEndStop = 0;
	holdConnections(run, 150);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{2});
	QCOMPARE(run.appliedMeasures[0].effects[0].heldSeconds, 10);
	QCOMPARE(run.appliedMeasures[1].measure.id, std::string("early"));
	QCOMPARE(run.appliedMeasures[1].step, 151);
	QCOMPARE(run.appliedMeasures[1].measure.holdSeconds, 50);
	QCOMPARE(run.trains[0].connectionHold, 1);
}

void TestDispatchMeasures::transferConnectionMaxWaitFindsThePair() {
	SimulationRun run = threeTrainsAtB();
	run.transferConnections = {{"a", 1, 0, "B", 60}, {"b", 2, 0, "B", 90}, {"c", 0, 2, "C", 30}};
	QCOMPARE(transferConnectionMaxWait(run, 1, 0, "B"), 60);
	QCOMPARE(transferConnectionMaxWait(run, 2, 0, "B"), 90);
	QCOMPARE(transferConnectionMaxWait(run, 0, 2, "C"), 30);
	QCOMPARE(transferConnectionMaxWait(run, 0, 1, "B"), -1);
	QCOMPARE(transferConnectionMaxWait(run, 1, 0, "C"), -1);
}

namespace {
// A breakdown of service s from 100 s to 400 s that ends the run of the train at the station, or at its next one when it is empty.
SimulationIncident runEndBreakdown(const std::string& id, const std::string& station) {
	SimulationIncident incident;
	incident.id = id;
	incident.type = IncidentType::TrainBreakdown;
	incident.target = "s";
	incident.startSeconds = 99.5;
	incident.endSeconds = 400.0;
	incident.hasEndSeconds = true;
	incident.endsRun = true;
	incident.endStation = station;
	return incident;
}
} // namespace

void TestDispatchMeasures::breakdownEndsTheRunInItsFirstStep() {
	SimulationRun run = twoTrains();
	leftStopsBefore(run.trains[0], 0);
	leftStopsBefore(run.trains[1], 1);
	SimulationIncident named = runEndBreakdown("to-c", "C");
	named.hasOccurrence = true;
	named.occurrence = 1;
	SimulationIncident next = runEndBreakdown("next", "");
	next.hasOccurrence = true;
	next.occurrence = 2;
	next.hasEndSeconds = false;
	next.endSeconds = 0.0;
	// A breakdown that holds the train is not one of them.
	SimulationIncident hold = named;
	hold.id = "hold";
	hold.endsRun = false;
	run.incidents = {named, next, hold};
	applyBreakdownRunEnds(run, 99);
	QCOMPARE(run.trains[0].runEndStop, -1);
	applyBreakdownRunEnds(run, 100);
	QCOMPARE(run.trains[0].runEndStop, 2);
	QCOMPARE(run.trains[0].runEndStandUntil, 400.0);
	QCOMPARE(run.trains[0].directIncidentIds, std::vector<std::string>{"to-c"});
	QCOMPARE(run.trains[0].firstDirectIncidentTime, 100.0);
	// Without an end the train that runs stays at its next stop to the end of the run.
	QCOMPARE(run.trains[1].runEndStop, 1);
	QVERIFY(std::isinf(run.trains[1].runEndStandUntil));
	// A breakdown ends the run of a train once.
	run.trains[0].runEndStop = -1;
	applyBreakdownRunEnds(run, 101);
	QCOMPARE(run.trains[0].runEndStop, -1);
	QVERIFY(!Incident_Holds_Train(run, "s-2", 200));
	QVERIFY(Incident_Holds_Train(run, "s-1", 200));
}

void TestDispatchMeasures::breakdownEndsOnlyTheRunsInTheNetworkWhileItLasts() {
	SimulationRun run;
	run.trains = {train(1), train(2), train(3), train(4), train(5)};
	run.numTrains = 5;
	// Every occurrence of s: 1 runs when it begins, 2 enters while it lasts, 3 enters in its last step, 4 just after it and
	// 5 has left before it.
	run.incidents = {runEndBreakdown("all", "")};
	leftStopsBefore(run.trains[0], 1);
	leftStopsBefore(run.trains[4], 3);
	run.trains[4].OutOfSimulation = true;
	applyBreakdownRunEnds(run, 100);
	QCOMPARE(run.trains[0].runEndStop, 1);
	QCOMPARE(run.trains[0].runEndStandUntil, 400.0);
	// A train that has not entered yet keeps its run and enters.
	QCOMPARE(run.trains[1].runEndStop, -1);
	QVERIFY(!run.trains[1].OutOfSimulation);
	QCOMPARE(run.trains[4].runEndStop, -1);
	// One that enters while the breakdown lasts ends its run at its next stop from the step after it entered.
	leftStopsBefore(run.trains[1], 0);
	applyBreakdownRunEnds(run, 250);
	QCOMPARE(run.trains[1].runEndStop, 0);
	QCOMPARE(run.trains[1].runEndStandUntil, 400.0);
	// One that enters in the last step of the breakdown too.
	applyBreakdownRunEnds(run, 399);
	leftStopsBefore(run.trains[2], 0);
	applyBreakdownRunEnds(run, 400);
	QCOMPARE(run.trains[2].runEndStop, 0);
	// One that enters after the breakdown runs its whole route.
	leftStopsBefore(run.trains[3], 0);
	applyBreakdownRunEnds(run, 401);
	applyBreakdownRunEnds(run, 900);
	QCOMPARE(run.trains[3].runEndStop, -1);
	QCOMPARE(run.trains[3].runEndStandUntil, 0.0);
	QVERIFY(run.trains[3].directIncidentIds.empty());
}

void TestDispatchMeasures::cancellationAndBreakdownEndAtTheEarlierStop() {
	// The cancellation first: the breakdown keeps its stop and makes the train stand there.
	SimulationRun run = twoTrains();
	leftStopsBefore(run.trains[0], 1);
	leftStopsBefore(run.trains[1], 1);
	run.incidents = {runEndBreakdown("to-c", "C")};
	applyMeasure(run, cancel("from-b", "B", 1), 50);
	applyBreakdownRunEnds(run, 100);
	QCOMPARE(run.trains[0].runEndStop, 1);
	QCOMPARE(run.trains[0].runEndStandUntil, 400.0);
	// The breakdown first: the cancellation moves the end to its earlier stop, where the train stands until the breakdown ends.
	QCOMPARE(run.trains[1].runEndStop, 2);
	applyMeasure(run, cancel("from-b", "B", 2), 150);
	QCOMPARE(run.trains[1].runEndStop, 1);
	QCOMPARE(run.trains[1].runEndStandUntil, 400.0);
}

void TestDispatchMeasures::shortTurnRefusals_data() {
	QTest::addColumn<QString>("condition");
	QTest::addColumn<QString>("code");
	QTest::newRow("same train") << "self" << "self";
	QTest::newRow("other composition") << "composition" << "composition";
	QTest::newRow("no call at the station") << "no call" << "station";
	QTest::newRow("station not on the route") << "not endable" << "station";
	QTest::newRow("return does not call there") << "no return call" << "return_station";
	QTest::newRow("return ends there") << "return ends" << "return_station";
	QTest::newRow("other platform") << "other platform" << "platform";
	QTest::newRow("platform too short") << "short platform" << "platform";
	QTest::newRow("same direction") << "same direction" << "turn";
	QTest::newRow("train passed the station") << "passed" << "passed";
	QTest::newRow("train ends before the station") << "ends before" << "passed";
	QTest::newRow("return entered") << "return entered" << "return_entered";
	QTest::newRow("return cancelled") << "return cancelled" << "return_entered";
}

namespace {
// Train s-1 runs A, B, C on route 0 and train r-1, of the same composition, runs C, B, A on route 1 the other way. Both call at
// platform B.1, 200 m long, which can hold the 100 m train.
void prepareShortTurn(SimulationRun& run) {
	run.trains = {train(1), train(1)};
	run.numTrains = 2;
	run.infra.routes.resize(2);
	const char* returnStops[] = {"C", "B", "A"};
	for (int index = 0; index < 2; ++index) {
		Train& service = run.trains[static_cast<std::size_t>(index)];
		service.run_ = &run;
		service.indexOfRoute = index;
		service.train_length = 100.0;
		service.compositionId = "unit";
		for (int stop = 0; stop < 3; ++stop) {
			Node& node = service.Stations[static_cast<std::size_t>(stop)];
			if (index == 1)
				node.stationName = returnStops[stop];
			node.stationPlatformId = node.stationName + ".1";
			service.ScheduledArrivals[stop] = 300.0 + 100.0 * stop;
			service.ScheduledDepartures[stop] = 330.0 + 100.0 * stop;
			node.dwellTime = 30.0;
		}
		service.ScheduledDepartures[2] = -1.0;
		service.instant_spatial_position.assign(500, 0.0);
		Route& route = run.infra.routes[static_cast<std::size_t>(index)];
		route.reversed_direction = index != 0;
		route.x_of_start_node = 0.0;
		route.N_Block_Sections = 3;
		route.sequence_of_block_sections.resize(3);
		for (int section = 0; section < 3; ++section) {
			route.sequence_of_block_sections[static_cast<std::size_t>(section)].start_node.X = section + 0.5;
			route.sequence_of_block_sections[static_cast<std::size_t>(section)].end_node.X = section + 1.5;
		}
	}
	run.trains[1].serviceId = "r";
	run.trains[1].trainDescription = "r-1";
	for (const char* const station : {"A", "B", "C"}) {
		StationPlatform platform;
		platform.StationID = station;
		platform.ID = std::string(station) + ".1";
		platform.length = 200.0;
		run.platforms.push_back(platform);
	}
}

// A short turn of train s-1 at B into train r-1, applied at step 100.
DispatchMeasure turnAtB() {
	DispatchMeasure measure = cancel("turn", "B", 1, 100.0);
	measure.type = MeasureType::ShortTurn;
	measure.returnServiceId = "r";
	measure.returnOccurrence = 1;
	return measure;
}

// Gives train r-1 of prepareShortTurn a timetable of its own that begins at B, as a standby service has.
void beginTimetableAtB(Train& returning) {
	returning.Stations.erase(returning.Stations.begin());
	--returning.numStations;
	for (int stop = 0; stop < returning.numStations; ++stop) {
		returning.ScheduledArrivals[stop] = returning.ScheduledArrivals[stop + 1];
		returning.ScheduledDepartures[stop] = returning.ScheduledDepartures[stop + 1];
		returning.stationBlockSection[stop] = returning.stationBlockSection[stop + 1];
		returning.stationArc[stop] = returning.stationArc[stop + 1];
	}
}
} // namespace

void TestDispatchMeasures::shortTurnRefusals() {
	QFETCH(QString, condition);
	QFETCH(QString, code);
	SimulationRun run;
	prepareShortTurn(run);
	Train& arriving = run.trains[0];
	Train& returning = run.trains[1];
	DispatchMeasure measure = turnAtB();
	if (condition == "self")
		measure.returnServiceId = "s";
	else if (condition == "composition")
		returning.compositionId = "other";
	else if (condition == "no call")
		arriving.Stations[1].stationName = "D";
	else if (condition == "not endable")
		arriving.stationBlockSection[1] = -1;
	else if (condition == "no return call")
		returning.Stations[1].stationName = "D";
	else if (condition == "return ends") {
		returning.Stations[2].stationName = "B";
		returning.Stations[1].stationName = "D";
	} else if (condition == "other platform")
		returning.Stations[1].stationPlatformId = "B.2";
	else if (condition == "short platform")
		std::next(run.platforms.begin())->length = 99.0;
	else if (condition == "same direction")
		run.infra.routes[1].reversed_direction = false;
	else if (condition == "passed")
		leftStopsBefore(arriving, 2);
	else if (condition == "ends before")
		arriving.runEndStop = 0;
	else if (condition == "return entered")
		returning.CanEnter = true;
	else if (condition == "return cancelled")
		returning.OutOfSimulation = true;
	const AppliedMeasure& result = applyMeasure(run, measure, 100);
	QCOMPARE(result.effects.size(), std::size_t{1});
	QVERIFY(result.effects[0].outcome == MeasureOutcome::ShortTurnRefused);
	QCOMPARE(result.effects[0].refusal, "scene.measure.short_turn." + code.toStdString());
	QVERIFY(!measureChangedTrain(result.effects[0]));
	QCOMPARE(arriving.runEndStop, condition == "ends before" ? 0 : -1);
	QCOMPARE(returning.runStartStop, 0);
	QCOMPARE(returning.Start_Node_X, 0.0);
	QVERIFY(run.handovers.empty());
	const std::string text = appliedMeasureText(result, 0);
	QVERIFY2(text.find("s-1 does not turn at B to continue as " + measure.returnServiceId + "-1: ") != std::string::npos, text.c_str());
	QVERIFY2(text.find("(scene.measure.short_turn." + code.toStdString() + ")") != std::string::npos, text.c_str());
}

void TestDispatchMeasures::standbyFormationAndCancellation() {
	SimulationRun run;
	prepareShortTurn(run);
	Train& returning = run.trains[1];
	returning.standby = true;
	QVERIFY(returning.dormant());
	QVERIFY(waitsToBeFormed(run, returning));
	// It is due and the sections of its route are free, but a dormant train does not enter.
	returning.departure_time = 0.0;
	returning.checkEntrance(100, run.infra.routes[1].sequence_of_block_sections.data());
	QVERIFY(!returning.CanEnter);
	DispatchMeasure refused = turnAtB();
	refused.fromStation = "missing";
	QVERIFY(applyMeasure(run, refused, 100).effects[0].outcome == MeasureOutcome::ShortTurnRefused);
	QVERIFY(returning.dormant());
	QVERIFY(run.handovers.empty());
	QCOMPARE(applyMeasure(run, turnAtB(), 100).effects[0].refusal, std::string("scene.measure.short_turn.return_start"));
	QVERIFY(returning.dormant());
	// The standby service has its own timetable beginning at the turn station.
	beginTimetableAtB(returning);
	QVERIFY(applyMeasure(run, turnAtB(), 100).effects[0].outcome == MeasureOutcome::ShortTurned);
	QVERIFY(!returning.dormant());
	QVERIFY(waitsToBeFormed(run, returning));
	QCOMPARE(returning.formedIn, 0);
	QCOMPARE(returning.runStartStop, 0);
	QCOMPARE(returning.departure_time, 400.0);
	QCOMPARE(run.handovers[0].successors, std::vector<int>{1});
	// A standby train runs only as the return of a short turn: without its handover it is dormant again.
	dissolveRollingStockHandover(run, 0, 101, "predecessor ends early");
	QVERIFY(returning.dormant());
	QCOMPARE(returning.formedIn, -1);
	QVERIFY(returning.formedFrom.empty());
	QVERIFY(waitsToBeFormed(run, returning));

	SimulationRun cancelled;
	prepareShortTurn(cancelled);
	cancelled.trains[1].standby = true;
	DispatchMeasure cancellation = cancel("cancel-return", "", 1, 50.0);
	cancellation.serviceId = "r";
	QVERIFY(applyMeasure(cancelled, cancellation, 50).effects[0].outcome == MeasureOutcome::NotEntered);
	QVERIFY(cancelled.trains[1].OutOfSimulation);
	QCOMPARE(applyMeasure(cancelled, turnAtB(), 100).effects[0].refusal, std::string("scene.measure.short_turn.return_entered"));
	QVERIFY(cancelled.trains[1].dormant());
	QVERIFY(cancelled.handovers.empty());

	// A breakdown of the service while the train is dormant does not act on it, and leaves no trace of an incident.
	SimulationRun broken;
	prepareShortTurn(broken);
	Train& dormant = broken.trains[1];
	dormant.standby = true;
	for (std::vector<double>* samples : {&dormant.instant_train_speed, &dormant.instant_train_power_consumption,
			 &dormant.instant_train_tractive_effort, &dormant.instant_train_energy_consumption})
		samples->assign(500, 0.0);
	dormant.instant_block_section_occupied.assign(500, Train::kOutsideRoute);
	SimulationIncident breakdown;
	breakdown.id = "early";
	breakdown.type = IncidentType::TrainBreakdown;
	breakdown.target = "r";
	breakdown.startSeconds = 10.0;
	breakdown.endSeconds = 20.0;
	breakdown.hasEndSeconds = true;
	broken.incidents = {breakdown};
	dormant.trajectoryComputationIncludingMovingBlock(15);
	QVERIFY(dormant.directIncidentIds.empty());
	QVERIFY(!dormant.CanEnter);
}

void TestDispatchMeasures::shortTurnFormsTheReturnTrain() {
	SimulationRun run;
	prepareShortTurn(run);
	run.settings.defaultTurnaroundSeconds = 73;
	const Train& arriving = run.trains[0];
	const Train& returning = run.trains[1];
	// A passage at C recorded while the return waited at the start of its route is no call.
	run.trains[1].StationArrivals[0] = 1.0;
	DispatchMeasure measure = turnAtB();
	measure.source = MeasureSource::ByHand;
	MeasureQueue queue;
	queue.open();
	QVERIFY(queue.submit(measure));
	applyQueuedMeasures(run, queue, 100, false);
	const AppliedMeasure& result = run.appliedMeasures.back();
	QVERIFY(result.effects[0].outcome == MeasureOutcome::ShortTurned);
	QVERIFY(measureChangedTrain(result.effects[0]));
	QCOMPARE(appliedMeasureText(result, 0), std::string("00:01:40 turn (by hand): s-1 ends at B and continues as r-1"));
	// The train ends its run at B, where the return starts: it enters standing at B when a train that starts there would.
	QCOMPARE(arriving.runEndStop, 1);
	QCOMPARE(returning.runStartStop, 1);
	QCOMPARE(returning.Start_Node_X, 2.0 - kStopHoldbackM / 1000);
	QCOMPARE(returning.entrySection, 1);
	QCOMPARE(returning.StationArrivals[0], -1.0);
	QCOMPARE(returning.departure_time, 400.0);
	QCOMPARE(returning.instant_spatial_position[99], returning.Start_Node_X * 1000);
	QCOMPARE(returning.instant_spatial_position[100], 0.0);
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers[0];
	QCOMPARE(handover.predecessors, std::vector<int>{0});
	QCOMPARE(handover.successors, std::vector<int>{1});
	QCOMPARE(handover.predecessorStops, std::vector<int>{1});
	QCOMPARE(handover.minTurnaroundSeconds, 73);
	QCOMPARE(arriving.continuesIn, 0);
	QCOMPARE(returning.formedIn, 0);
	QCOMPARE(returning.formedFrom, std::string("s-1"));
	// The return does not call at C, its stop before B.
	QVERIFY(!haltsAtStop(returning, 0));
	QVERIFY(haltsAtStop(returning, 1));
	QCOMPARE(returning.earliestDepartureAt(1), 430.0);
	// Saved to a scenario it repeats the measure with the turnaround of the case.
	const std::vector<SceneMeasure> saved = byHandSceneMeasures({}, run.appliedMeasures);
	QCOMPARE(saved.size(), std::size_t{1});
	QVERIFY(saved[0].type == MeasureType::ShortTurn);
	QCOMPARE(saved[0].fromStationId, std::string("B"));
	QCOMPARE(saved[0].returnServiceId, std::string("r"));
	QCOMPARE(saved[0].returnOccurrence, 1);
	QVERIFY(!saved[0].hasTurnaroundSeconds);
	// A breakdown of the train before B dissolves the handover: the return enters on its own at B.
	dissolveRollingStockHandover(run, 0, 101, "breakdown");
	QVERIFY(handover.state == RollingStockHandover::State::Dissolved);
	QCOMPARE(returning.runStartStop, 1);
	QCOMPARE(returning.Start_Node_X, 2.0 - kStopHoldbackM / 1000);
}

void TestDispatchMeasures::shortTurnTakesItsOwnTurnaround() {
	SimulationRun run;
	prepareShortTurn(run);
	DispatchMeasure measure = turnAtB();
	measure.turnaroundSeconds = 0;
	measure.source = MeasureSource::ByHand;
	applyMeasure(run, measure, 100);
	QCOMPARE(run.handovers.at(0).minTurnaroundSeconds, 0);
	const std::vector<SceneMeasure> saved = byHandSceneMeasures({}, run.appliedMeasures);
	QVERIFY(saved.at(0).hasTurnaroundSeconds);
	QCOMPARE(saved.at(0).turnaroundSeconds, 0);
}

void TestDispatchMeasures::shortTurnReplacesPendingHandovers() {
	SimulationRun run;
	prepareShortTurn(run);
	// r-1 was to be formed from a third train, and s-1 to continue as it at its last stop.
	run.trains.push_back(train(2));
	run.numTrains = 3;
	for (Train& each : run.trains)
		each.run_ = &run;
	RollingStockHandover formsReturn;
	formsReturn.predecessors = {2};
	formsReturn.successors = {1};
	formsReturn.predecessorStops = {2};
	RollingStockHandover continues;
	continues.predecessors = {0};
	continues.successors = {2};
	continues.predecessorStops = {2};
	run.handovers = {formsReturn, continues};
	run.trains[1].formedIn = 0;
	run.trains[2].continuesIn = 0;
	run.trains[0].continuesIn = 1;
	run.trains[0].runEndStop = 2;
	run.trains[2].formedIn = 1;
	const DispatchMeasure measure = turnAtB();
	const AppliedMeasure& result = applyMeasure(run, measure, 100);
	QVERIFY(result.effects[0].outcome == MeasureOutcome::ShortTurned);
	QCOMPARE(run.handovers.size(), std::size_t{3});
	QVERIFY(run.handovers[0].state == RollingStockHandover::State::Dissolved);
	QVERIFY(run.handovers[1].state == RollingStockHandover::State::Dissolved);
	QCOMPARE(run.trains[0].continuesIn, 2);
	QCOMPARE(run.trains[1].formedIn, 2);
	QCOMPARE(run.trains[0].runEndStop, 1);
}

void TestDispatchMeasures::shortTurnRefusesACycle() {
	SimulationRun run;
	prepareShortTurn(run);
	QVERIFY(applyMeasure(run, turnAtB(), 100).effects[0].outcome == MeasureOutcome::ShortTurned);
	// r-1, formed from s-1, cannot turn at A to continue as s-1, which has to arrive at B first.
	DispatchMeasure back = turnAtB();
	back.id = "back";
	back.serviceId = "r";
	back.fromStation = "A";
	back.returnServiceId = "s";
	const AppliedMeasure& refused = applyMeasure(run, back, 101);
	QVERIFY(refused.effects[0].outcome == MeasureOutcome::ShortTurnRefused);
	QCOMPARE(refused.effects[0].refusal, std::string("scene.measure.short_turn.cycle"));
	QCOMPARE(run.handovers.size(), std::size_t{1});
	QVERIFY(isPendingHandover(run, 0));
}

// The return of a short turn that is cancelled from a stop it no longer calls at, before it enters, does not enter, and its
// handover is dissolved at the next step, so that the train it was to be formed from leaves the network at B.
void TestDispatchMeasures::cancelledReturnDoesNotEnter() {
	SimulationRun run;
	prepareShortTurn(run);
	QVERIFY(applyMeasure(run, turnAtB(), 100).effects[0].outcome == MeasureOutcome::ShortTurned);
	DispatchMeasure cancel;
	cancel.id = "cancel-return";
	cancel.serviceId = "r";
	cancel.occurrence = 1;
	cancel.fromStation = "C";
	const AppliedMeasure& cancelled = applyMeasure(run, cancel, 101);
	QVERIFY(cancelled.effects[0].outcome == MeasureOutcome::NotEntered);
	QVERIFY(run.trains[1].OutOfSimulation);
	applyRollingStockHandovers(run, 102);
	QVERIFY(run.handovers[0].state == RollingStockHandover::State::Dissolved);
	QVERIFY(run.trains[1].formedFrom.empty());
}

void TestDispatchMeasures::shortTurnLayoutIsCheckedBeforeTheRun() {
	SimulationRun run;
	prepareShortTurn(run);
	QCOMPARE(shortTurnLayoutRefusal(run.infra.routes, run.platforms, run.trains[0], 1, run.trains[1]), std::string());
	QCOMPARE(shortTurnLayoutRefusal(run.infra.routes, run.platforms, run.trains[0], 0, run.trains[1]), std::string("scene.measure.short_turn.station"));
	// At C, where r-1 starts, the train can turn too.
	QCOMPARE(shortTurnLayoutRefusal(run.infra.routes, run.platforms, run.trains[0], 2, run.trains[1]), std::string());
	QCOMPARE(shortTurnRefusalText("scene.measure.short_turn.turn"), std::string("no route of the return train turns there"));
	QCOMPARE(shortTurnRefusalText("scene.measure.station"), std::string());
	// The train turns at a call after the stop where it starts: never at A, its first stop, and at A again on a loop.
	QCOMPARE(shortTurnStop(run.trains[0], "B"), 1);
	QCOMPARE(shortTurnStop(run.trains[0], "A"), -1);
	run.trains[0].Stations[2].stationName = "A";
	QCOMPARE(shortTurnStop(run.trains[0], "A"), 2);
}

void TestDispatchMeasures::supersededShortTurnLeavesTheStandbyReturnDormant() {
	SimulationRun run;
	prepareShortTurn(run);
	// r-2, a return of the timetable, leaves B for A as well.
	Train second = run.trains[1];
	second.serviceOccurrence = 2;
	second.trainDescription = "r-2";
	run.trains.push_back(second);
	run.numTrains = 3;
	for (Train& each : run.trains)
		each.run_ = &run;
	Train& standby = run.trains[1];
	standby.standby = true;
	beginTimetableAtB(standby);
	QVERIFY(applyMeasure(run, turnAtB(), 100).effects[0].outcome == MeasureOutcome::ShortTurned);
	QVERIFY(!standby.dormant());
	DispatchMeasure again = turnAtB();
	again.id = "again";
	again.returnOccurrence = 2;
	QVERIFY(applyMeasure(run, again, 101).effects[0].outcome == MeasureOutcome::ShortTurned);
	QVERIFY(run.handovers[0].state == RollingStockHandover::State::Dissolved);
	QCOMPARE(run.trains[2].formedIn, 1);
	QVERIFY(standby.dormant());
	QCOMPARE(standby.formedIn, -1);
	QVERIFY(standby.formedFrom.empty());
	QVERIFY(waitsToBeFormed(run, standby));
	// Due, with the sections of its route free, it does not enter.
	standby.departure_time = 0.0;
	standby.checkEntrance(400, run.infra.routes[1].sequence_of_block_sections.data());
	QVERIFY(!standby.CanEnter);
}

void TestDispatchMeasures::breakdownOfTheTurningTrainLeavesTheStandbyReturnDormant() {
	SimulationRun run;
	prepareShortTurn(run);
	Train& returning = run.trains[1];
	returning.standby = true;
	beginTimetableAtB(returning);
	leftStopsBefore(run.trains[0], 1);
	QVERIFY(applyMeasure(run, turnAtB(), 90).effects[0].outcome == MeasureOutcome::ShortTurned);
	// The breakdown ends the run of s-1 at B, where it stands until 400 s instead of continuing as r-1.
	run.incidents = {runEndBreakdown("breakdown", "")};
	applyBreakdownRunEnds(run, 100);
	QCOMPARE(run.trains[0].runEndStop, 1);
	applyRollingStockHandovers(run, 101);
	QVERIFY(run.handovers[0].state == RollingStockHandover::State::Dissolved);
	QVERIFY2(run.handovers[0].reason.find("broken down") != std::string::npos, run.handovers[0].reason.c_str());
	QVERIFY(returning.dormant());
	QVERIFY(waitsToBeFormed(run, returning));
}

void TestDispatchMeasures::shortTurnEndsAtTheCheckedCallOfALoop_data() {
	QTest::addColumn<bool>("entered");
	QTest::newRow("not entered") << false;
	QTest::newRow("standing at its first stop") << true;
}

void TestDispatchMeasures::shortTurnEndsAtTheCheckedCallOfALoop() {
	QFETCH(bool, entered);
	SimulationRun run;
	prepareShortTurn(run);
	// s-1 runs A, B and A again; r-1 leaves A, where it starts, for B and C.
	Train& arriving = run.trains[0];
	Train& returning = run.trains[1];
	for (const auto& [renamed, stop, station] : {std::make_tuple(&arriving, 2, "A"), std::make_tuple(&returning, 0, "A"), std::make_tuple(&returning, 2, "C")}) {
		Node& node = renamed->Stations[static_cast<std::size_t>(stop)];
		node.stationName = station;
		node.stationPlatformId = node.stationName + ".1";
	}
	if (entered) {
		leftStopsBefore(arriving, 0);
		arriving.StoppedForServiceStop = true;
		arriving.Stations[0].StepStopped = 10;
	}
	DispatchMeasure measure = turnAtB();
	measure.fromStation = "A";
	QCOMPARE(shortTurnStop(arriving, "A"), 2);
	QVERIFY(applyMeasure(run, measure, 100).effects[0].outcome == MeasureOutcome::ShortTurned);
	QVERIFY(!arriving.OutOfSimulation);
	QCOMPARE(arriving.runEndStop, 2);
	QCOMPARE(run.handovers[0].predecessorStops, std::vector<int>{2});
	// The handover stays pending while the train runs on to its second call at A.
	applyRollingStockHandovers(run, 101);
	QVERIFY(isPendingHandover(run, 0));
	QCOMPARE(returning.formedFrom, std::string("s-1"));
}

namespace {
// Fills run with route 0 of `sections` sections s0, s1 and so on, each 1 km long, and train s-1, which calls at A, B and C at the
// ends of s0, s1 and s2, at 1, 2 and 3 km, and has not entered. The train is the old-plan train of the timetable switch "switch"
// from 100 s to 200 s, and a track closure closes `closedSection` from closureStart to 300 s.
void prepareSwitch(SimulationRun& run, int sections, const std::string& closedSection, double closureStart) {
	run.trains = {train(1)};
	run.numTrains = 1;
	Train& oldPlan = run.trains.front();
	oldPlan.run_ = &run;
	oldPlan.indexOfRoute = 0;
	run.infra.routes.resize(1);
	Route& route = run.infra.routes.front();
	route.N_Block_Sections = sections;
	route.sequence_of_block_sections.resize(static_cast<std::size_t>(sections));
	for (int index = 0; index < sections; ++index) {
		Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(index)];
		section.ID = "s" + std::to_string(index);
		section.start_node.X = index;
		section.end_node.X = index + 1.0;
		section.arcs_in_signalling_block_section.resize(1);
		section.arcs_in_signalling_block_section.front().endNode.X = index + 1.0;
	}
	SimulationIncident closure;
	closure.type = IncidentType::TrackClosure;
	closure.startSeconds = closureStart;
	closure.endSeconds = 300.0;
	closure.hasEndSeconds = true;
	closure.resolvedSectionIDs = {closedSection};
	run.incidents = {closure};
	RunTimetableSwitch timetableSwitch;
	timetableSwitch.id = "switch";
	timetableSwitch.timetable = "variant";
	timetableSwitch.startSeconds = 100;
	timetableSwitch.endSeconds = 200;
	timetableSwitch.oldPlanTrains = {0};
	run.timetableSwitches = {timetableSwitch};
}
} // namespace

// The closure of s2, from 2 to 3 km, ends the train at B in step 100 and is recorded once, under the switch. Later steps leave the
// train as it is, also once its run end has changed again.
void TestDispatchMeasures::switchTransitionAppliesOnce() {
	SimulationRun run;
	prepareSwitch(run, 4, "s2", 50.0);
	applyTimetableSwitches(run, 99);
	QVERIFY(run.appliedMeasures.empty());
	applyTimetableSwitches(run, 100);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	const AppliedMeasure& applied = run.appliedMeasures.front();
	QCOMPARE(applied.measure.id, std::string("switch"));
	QVERIFY(applied.measure.source == MeasureSource::TimetableSwitch);
	QCOMPARE(applied.measure.fromStation, std::string("B"));
	QCOMPARE(applied.step, 100);
	QVERIFY(applied.effects.front().outcome == MeasureOutcome::EndsAtStop);
	QCOMPARE(run.trains[0].runEndStop, 1);
	QVERIFY(run.timetableSwitches.front().transitionApplied);
	run.trains[0].runEndStop = -1;
	applyTimetableSwitches(run, 101);
	applyTimetableSwitches(run, 150);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QCOMPARE(run.trains[0].runEndStop, -1);
}

void TestDispatchMeasures::switchTransitionIgnoresALaterClosure() {
	SimulationRun run;
	prepareSwitch(run, 4, "s2", 150.0);
	applyTimetableSwitches(run, 100);
	QVERIFY(run.timetableSwitches.front().transitionApplied);
	applyTimetableSwitches(run, 150);
	QVERIFY(run.appliedMeasures.empty());
	QCOMPARE(run.trains[0].runEndStop, -1);
}

// The train calls at B at 1 km, at C and at B again at 3 km; the closure of s3 ends it at the second call at B. By the name of the
// station it would end at the first, where it enters, and not enter at all.
void TestDispatchMeasures::switchTransitionEndsAtTheCallBeforeTheClosure() {
	SimulationRun run;
	prepareSwitch(run, 4, "s3", 50.0);
	run.trains[0].Stations[0].stationName = "B";
	applyTimetableSwitches(run, 100);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QVERIFY(run.appliedMeasures.front().effects.front().outcome == MeasureOutcome::EndsAtStop);
	QCOMPARE(run.trains[0].runEndStop, 2);
	QVERIFY(!run.trains[0].OutOfSimulation);
}

// Route 0 ends with s2 at C, at 3 km, and route 1 leads on from s2 into s3, which is closed: the train ends at C, where it would
// stand in front of the closure. A route that runs over the two the other way does not count.
void TestDispatchMeasures::switchTransitionCountsAClosureBeyondTheRouteEnd() {
	const auto prepare = [](SimulationRun& run, bool sameWay) {
		prepareSwitch(run, 4, "s3", 50.0);
		Route onward = run.infra.routes.front();
		onward.reversed_direction = !sameWay;
		run.infra.routes.front().N_Block_Sections = 3;
		run.infra.routes.front().sequence_of_block_sections.pop_back();
		run.infra.routes.push_back(onward);
	};
	SimulationRun againstTheRoute;
	prepare(againstTheRoute, false);
	applyTimetableSwitches(againstTheRoute, 100);
	QVERIFY(againstTheRoute.appliedMeasures.empty());
	SimulationRun run;
	prepare(run, true);
	applyTimetableSwitches(run, 100);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QCOMPARE(run.appliedMeasures.front().measure.fromStation, std::string("C"));
	QCOMPARE(run.trains[0].runEndStop, 2);
}

// The closure of s2 would end the train at B; its rule ends it at C instead, or with next at its next stop, which for a train that has
// not entered is its first one, so that it does not enter.
void TestDispatchMeasures::switchTransitionRuleReplacesTheDefault() {
	SimulationRun run;
	prepareSwitch(run, 4, "s2", 50.0);
	run.timetableSwitches.front().transitions = {{0, "C", -1}};
	applyTimetableSwitches(run, 100);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	QCOMPARE(run.appliedMeasures.front().measure.fromStation, std::string("C"));
	QVERIFY(run.appliedMeasures.front().measure.source == MeasureSource::TimetableSwitch);
	QVERIFY(run.appliedMeasures.front().effects.front().outcome == MeasureOutcome::EndsAtStop);
	QCOMPARE(run.trains[0].runEndStop, 2);

	SimulationRun next;
	prepareSwitch(next, 4, "s2", 50.0);
	next.timetableSwitches.front().transitions = {{0, "", -1}};
	applyTimetableSwitches(next, 100);
	QCOMPARE(next.appliedMeasures.size(), std::size_t{1});
	QVERIFY(next.appliedMeasures.front().effects.front().outcome == MeasureOutcome::NotEntered);
	QVERIFY(next.trains[0].OutOfSimulation);
}

// Train s-1 of prepareShortTurn ends at B, where its rule lets it continue as the variant train r-1 after the turnaround of the case.
// When r-1 has entered already, the short turn is refused and the rule still ends s-1 at B.
void TestDispatchMeasures::switchTransitionRuleContinuesAsAVariantTrain() {
	const auto prepare = [](SimulationRun& run) {
		prepareShortTurn(run);
		run.settings.defaultTurnaroundSeconds = 73;
		RunTimetableSwitch timetableSwitch;
		timetableSwitch.id = "switch";
		timetableSwitch.startSeconds = 100;
		timetableSwitch.endSeconds = 200;
		timetableSwitch.oldPlanTrains = {0};
		timetableSwitch.variantTrains = {1};
		timetableSwitch.transitions = {{0, "B", 1}};
		run.timetableSwitches = {timetableSwitch};
	};
	SimulationRun run;
	prepare(run);
	applyTimetableSwitches(run, 100);
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	const AppliedMeasure& turned = run.appliedMeasures.front();
	QVERIFY(turned.measure.type == MeasureType::ShortTurn);
	QVERIFY(turned.measure.source == MeasureSource::TimetableSwitch);
	QVERIFY(turned.effects.front().outcome == MeasureOutcome::ShortTurned);
	QCOMPARE(run.trains[0].runEndStop, 1);
	QCOMPARE(run.trains[1].runStartStop, 1);
	QCOMPARE(run.handovers.size(), std::size_t{1});
	QCOMPARE(run.handovers.front().minTurnaroundSeconds, 73);

	SimulationRun refused;
	prepare(refused);
	refused.trains[1].CanEnter = true;
	applyTimetableSwitches(refused, 100);
	QCOMPARE(refused.appliedMeasures.size(), std::size_t{2});
	QCOMPARE(refused.appliedMeasures[0].effects.front().refusal, std::string("scene.measure.short_turn.return_entered"));
	QVERIFY(refused.appliedMeasures[1].measure.type == MeasureType::CancelService);
	QVERIFY(refused.appliedMeasures[1].effects.front().outcome == MeasureOutcome::EndsAtStop);
	QCOMPARE(refused.trains[0].runEndStop, 1);
	QVERIFY(refused.handovers.empty());
}

// The train of prepareSwitch is suspended instead and due to enter at 150 s, after the start at 100 s. Announced at 60 s, it is cancelled
// then; announced at the start, at the start; and announced at 60 s but due to enter at 40 s, at 40 s.
void TestDispatchMeasures::switchCancelsSuspendedTrainsAtTheAnnouncement() {
	const auto cancelledAt = [](double announce, double entry) {
		SimulationRun run;
		prepareSwitch(run, 4, "s2", 250.0);
		RunTimetableSwitch& timetableSwitch = run.timetableSwitches.front();
		timetableSwitch.oldPlanTrains.clear();
		timetableSwitch.suspendedTrains = timetableSwitch.pendingSuspended = {0};
		timetableSwitch.announceSeconds = announce;
		run.trains[0].departure_time = entry;
		for (int t = 0; t < 200; ++t) {
			applyTimetableSwitches(run, t);
			if (!run.appliedMeasures.empty())
				return run.appliedMeasures.front().effects.front().outcome == MeasureOutcome::NotEntered ? t : -t;
		}
		return -1;
	};
	QCOMPARE(cancelledAt(60.0, 150.0), 60);
	QCOMPARE(cancelledAt(100.0, 150.0), 100);
	QCOMPARE(cancelledAt(60.0, 40.0), 40);
}

QTEST_APPLESS_MAIN(TestDispatchMeasures)
#include "test_dispatchmeasures.moc"
