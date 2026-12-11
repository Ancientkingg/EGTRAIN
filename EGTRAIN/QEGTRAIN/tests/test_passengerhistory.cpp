// The passenger history (simulation/PassengerHistory.h): what it records, how the events of one passenger are found, the history of
// a completed run, and the words that the file and the windows give an event. The events that a run records are checked on the
// passenger cases of the characterization test (characterization_passenger_events).

#include "simulation/PassengerHistory.h"
#include "simulation/PassengerResults.h"
#include "simulation/SimulationRun.h"
#include "support/PassengerStep.h"

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <climits>

namespace {

// A passenger at this place in the list with two journeys, on the second.
Passenger passengerOnSecondJourney(const std::string& id, std::uint32_t place) {
	Passenger passenger;
	passenger.ID = id;
	passenger.ListIndex = place;
	Journey first;
	first.ID = id + ".1";
	Journey second;
	second.ID = id + ".2";
	passenger.Journeys = {first, second};
	passenger.current_JourneyID = second.ID;
	return passenger;
}

} // namespace

class TestPassengerHistory : public QObject {
	Q_OBJECT

private slots:
	void recordsNothingUntilStarted();
	void findsTheEventsOfOnePassengerUpToATime();
	void keepsPlacesAndLegsOnce();
	void completedHistoryFindsPassengersById();
	void noteFollowsTheJourney();
	void describesEventsAndLegs();
	void writesTheEventsFileOnlyWhenOn();
};

// A history that was cleared, or started off, records nothing; started on, it records.
void TestPassengerHistory::recordsNothingUntilStarted() {
	const Passenger passenger = passengerOnSecondJourney("p", 0);
	PassengerHistory history;
	history.record(passenger, PassengerEventKind::Entered, PassengerEventReason::None, 100, "A", "1", -1);
	QVERIFY(history.events().empty());
	history.start(1, false);
	history.record(passenger, PassengerEventKind::Entered, PassengerEventReason::None, 100, "A", "1", -1);
	QVERIFY(!history.enabled());
	QVERIFY(history.events().empty());
	history.start(1, true);
	history.record(passenger, PassengerEventKind::Entered, PassengerEventReason::None, 100, "A", "1", -1);
	QCOMPARE(history.events().size(), std::size_t(1));
	QCOMPARE(history.events().front().journey, std::uint16_t(1));
	history.clear();
	QVERIFY(!history.enabled());
	QVERIFY(history.events().empty());
}

// The events of a passenger come in the order they happened, without those of other passengers and up to the time asked for.
void TestPassengerHistory::findsTheEventsOfOnePassengerUpToATime() {
	const Passenger first = passengerOnSecondJourney("p", 0);
	const Passenger second = passengerOnSecondJourney("q", 1);
	PassengerHistory history;
	history.start(2, true);
	history.record(first, PassengerEventKind::Entered, PassengerEventReason::None, 100, "A", "1", -1);
	history.record(second, PassengerEventKind::Entered, PassengerEventReason::None, 110, "B", "1", -1);
	history.record(first, PassengerEventKind::Boarded, PassengerEventReason::None, 200, "A", "1", 3);
	history.record(second, PassengerEventKind::Refused, PassengerEventReason::TrainFull, 210, "B", "1", 3);
	history.record(first, PassengerEventKind::Arrived, PassengerEventReason::None, 300, "C", "1", 3);

	const std::vector<PassengerEvent> all = history.eventsOf(0, INT_MAX);
	QCOMPARE(all.size(), std::size_t(3));
	QCOMPARE(all[0].kind, PassengerEventKind::Entered);
	QCOMPARE(all[1].kind, PassengerEventKind::Boarded);
	QCOMPARE(all[1].train, 3);
	QCOMPARE(all[2].kind, PassengerEventKind::Arrived);
	const std::vector<PassengerEvent> early = history.eventsOf(0, 250);
	QCOMPARE(early.size(), std::size_t(2));
	QCOMPARE(early.back().time, 200);
	const std::vector<PassengerEvent> other = history.eventsOf(1, INT_MAX);
	QCOMPARE(other.size(), std::size_t(2));
	QCOMPARE(other.back().reason, PassengerEventReason::TrainFull);
	QVERIFY(history.eventsOf(5, INT_MAX).empty());
}

// A station and platform that come back use one place, and the legs of a plan go to the pool that the event names.
void TestPassengerHistory::keepsPlacesAndLegsOnce() {
	const Passenger passenger = passengerOnSecondJourney("p", 0);
	PassengerHistory history;
	history.start(1, true);
	const int a = history.placeIndex("A", "A.1");
	QCOMPARE(history.placeIndex("A", "A.1"), a);
	QVERIFY(history.placeIndex("A", "A.2") != a);
	PassengerLegRecord leg;
	leg.train = 0;
	leg.board = a;
	leg.alight = history.placeIndex("B", "B.1");
	history.record(passenger, PassengerEventKind::Planned, PassengerEventReason::FirstPlan, 100, "A", "A.1", -1, {leg, leg});
	history.record(passenger, PassengerEventKind::Waiting, PassengerEventReason::None, 100, "None", "None", 0);
	QCOMPARE(history.placeCount(), std::size_t(3));
	QCOMPARE(history.events()[0].place, a);
	QCOMPARE(history.events()[0].legCount, std::uint8_t(2));
	QCOMPARE(history.legs().size(), std::size_t(2));
	QCOMPARE(history.events()[1].place, -1);
	QCOMPARE(history.events()[1].legCount, std::uint8_t(0));
	QVERIFY(history.bytes() >= history.events().size() * sizeof(PassengerEvent));
}

// The history of a completed run finds a passenger by ID and names its trains and stations.
void TestPassengerHistory::completedHistoryFindsPassengersById() {
	CompletedPassengerHistory completed;
	completed.history.start(3, true);
	completed.passengerIds = {"zed", "amy", "bob"};
	completed.trainNames = {"T1", "T2"};
	const Passenger bob = passengerOnSecondJourney("bob", 2);
	PassengerLegRecord leg;
	leg.train = 1;
	leg.board = completed.history.placeIndex("A", "A.1");
	leg.alight = completed.history.placeIndex("B", "B.1");
	leg.plannedDeparture = leg.predictedDeparture = 3600;
	leg.plannedArrival = leg.predictedArrival = 3900;
	completed.history.record(bob, PassengerEventKind::Planned, PassengerEventReason::FirstPlan, 3500, "A", "A.1", -1, {leg});
	completed.history.record(bob, PassengerEventKind::Waiting, PassengerEventReason::None, 3500, "A", "A.1", 1);
	completed.index();

	const std::vector<PassengerEventView> events = completed.eventsOf("bob", INT_MAX);
	QCOMPARE(events.size(), std::size_t(2));
	QCOMPARE(events[0].station, std::string("A"));
	QCOMPARE(events[0].platform, std::string("A.1"));
	QCOMPARE(events[0].journey, 1);
	QCOMPARE(events[0].legs.size(), std::size_t(1));
	QCOMPARE(events[0].legs[0].train, std::string("T2"));
	QCOMPARE(events[0].legs[0].to, std::string("B"));
	QCOMPARE(events[1].train, std::string("T2"));
	QVERIFY(completed.eventsOf("amy", INT_MAX).empty());
	QVERIFY(completed.eventsOf("nobody", INT_MAX).empty());
	QCOMPARE(completed.eventsOf("bob", 3499).size(), std::size_t(0));
}

// The note of a journey follows the train that the passenger waits for or rides, where the plan leaves it, and the latest event.
void TestPassengerHistory::noteFollowsTheJourney() {
	PassengerEventView planned;
	planned.time = 100;
	planned.kind = PassengerEventKind::Planned;
	planned.reason = PassengerEventReason::FirstPlan;
	planned.station = "A";
	planned.legs = {{"T1", "A", "B", 200, 300, 200, 300}, {"T2", "B", "C", 400, 500, 400, 500}};
	PassengerEventView waiting;
	waiting.time = 100;
	waiting.kind = PassengerEventKind::Waiting;
	waiting.station = "A";
	waiting.train = "T1";
	PassengerJourneyNote note = passengerJourneyNote({planned, waiting});
	QCOMPARE(note.nextTrain, std::string("T1"));
	QCOMPARE(note.nextDestination, std::string("B"));
	QCOMPARE(note.lastEvent, std::string("00:01:40 Waiting for T1 at A"));
	// A wait at the entrance of a full platform keeps the train that the passenger waits for.
	PassengerEventView held = waiting;
	held.kind = PassengerEventKind::Held;
	held.train.clear();
	PassengerEventView admitted = held;
	admitted.time = 150;
	admitted.kind = PassengerEventKind::Admitted;
	QCOMPARE(passengerJourneyNote({planned, waiting, held}).lastEvent, std::string("00:01:40 Kept off the full platform at A"));
	note = passengerJourneyNote({planned, waiting, held, admitted});
	QCOMPARE(note.nextTrain, std::string("T1"));
	QCOMPARE(note.nextDestination, std::string("B"));
	QCOMPARE(note.lastEvent, std::string("00:02:30 Let onto the platform at A"));

	PassengerEventView changed = waiting;
	changed.time = 300;
	changed.kind = PassengerEventKind::Changed;
	changed.station = "B";
	PassengerEventView next = waiting;
	next.time = 300;
	next.station = "B";
	next.train = "T2";
	note = passengerJourneyNote({planned, waiting, changed, next});
	QCOMPARE(note.nextTrain, std::string("T2"));
	QCOMPARE(note.nextDestination, std::string("C"));

	PassengerEventView arrived = changed;
	arrived.time = 500;
	arrived.kind = PassengerEventKind::Arrived;
	arrived.station = "C";
	arrived.train = "T2";
	note = passengerJourneyNote({planned, waiting, changed, next, arrived});
	QVERIFY(note.nextTrain.empty());
	QVERIFY(note.nextDestination.empty());
	QCOMPARE(note.lastEvent, std::string("00:08:20 Arrived T2 at C"));
	QCOMPARE(passengerJourneyNote({}).lastEvent, std::string());

	// A passenger with no train to the destination waits for none, and its next train is unknown until it plans again.
	PassengerEventView noRoute = waiting;
	noRoute.time = 600;
	noRoute.reason = PassengerEventReason::NoRoute;
	noRoute.train.clear();
	note = passengerJourneyNote({planned, waiting, noRoute});
	QVERIFY(note.nextTrain.empty());
	QCOMPARE(note.lastEvent, std::string("00:10:00 Waiting at A (no route)"));
}

// An event in words has its time, what happened, the train, the station and the reason; legs show predicted times that differ.
void TestPassengerHistory::describesEventsAndLegs() {
	PassengerEventView event;
	event.time = 8 * 3600 + 12 * 60;
	event.kind = PassengerEventKind::Replanned;
	event.reason = PassengerEventReason::TrainFull;
	event.station = "B";
	QCOMPARE(describePassengerEvent(event), std::string("08:12:00 Planned again at B (train full)"));
	QCOMPARE(passengerClockText(-1), std::string("-"));
	QCOMPARE(passengerClockText(90061 - 86400), std::string("01:01:01"));
	QCOMPARE(passengerLegsText({}), std::string("-"));
	QCOMPARE(passengerLegsText({{"T1", "A", "B", 3600, 3900, 3600, 3900}, {"T2", "B", "C", 4000, -1, 4060, -1}}),
		std::string("T1:A>B 01:00:00-01:05:00|T2:B>C 01:06:40-- (01:07:40--)"));
	QCOMPARE(std::string(passengerEventKindName(PassengerEventKind::SetDown)), std::string("set_down"));
	QCOMPARE(std::string(passengerEventKindName(PassengerEventKind::Held)), std::string("held"));
	QCOMPARE(std::string(passengerEventKindName(PassengerEventKind::Admitted)), std::string("admitted"));
	QCOMPARE(std::string(passengerEventReasonName(PassengerEventReason::None)), std::string("-"));
	QCOMPARE(std::string(passengerEventReasonName(PassengerEventReason::TrainCancelled)), std::string("train_cancelled"));
	QCOMPARE(std::string(passengerEventReasonName(PassengerEventReason::TimetableSwitch)), std::string("timetable_switch"));
}

// PassengerEvents.txt has a row for each event, with the passenger, journey, names and legs; with the history off it is not written.
void TestPassengerHistory::writesTheEventsFileOnlyWhenOn() {
	SimulationRun run;
	PassengerStepScope scope(run);
	run.settings.startingSimulationTime = 0;
	Train train = trainCalling("T1", {"A", "B"});
	Passenger passenger = passengerOnSecondJourney("p", 0);
	scope.set({train}, {passenger}, {});
	run.passengerHistory.start(1, true);
	PassengerLegRecord leg;
	leg.train = 0;
	leg.board = run.passengerHistory.placeIndex("A", "A.platform.1");
	leg.alight = run.passengerHistory.placeIndex("B", "B.platform.1");
	leg.plannedDeparture = leg.predictedDeparture = 3600;
	leg.plannedArrival = 3900;
	leg.predictedArrival = 3960;
	run.passengerHistory.record(run.passengers.front(), PassengerEventKind::Planned, PassengerEventReason::FirstPlan, 3500, "A", "None", -1, {leg});
	run.passengerHistory.record(run.passengers.front(), PassengerEventKind::Boarded, PassengerEventReason::None, 3600, "A", "A.platform.1", 0);
	run.passengerNames.give("p", "Marie Le Goff");
	const std::string header = "Time\tPaxID\tJourneyID\tEvent\tReason\tStation\tPlatform\tTrain\tLegs\tArrival\tName\n";
	QCOMPARE(passengerEventsText(run), header + "3500\tp\tp.2\tplanned\tfirst_plan\tA\t-\t-\tT1:A>B 01:00:00-01:05:00 (01:00:00-01:06:00)\t3960\tMarie Le Goff\n" + "3600\tp\tp.2\tboarded\t-\tA\tA.platform.1\tT1\t-\t-\tMarie Le Goff\n");

	QTemporaryDir on;
	QVERIFY(on.isValid());
	printPassengerResultFiles(run, on.path().toStdString());
	QVERIFY(QFileInfo::exists(QDir(on.path()).filePath("PassengerEvents.txt")));
	run.settings.passengerHistory = false;
	QTemporaryDir off;
	QVERIFY(off.isValid());
	printPassengerResultFiles(run, off.path().toStdString());
	QVERIFY(!QFileInfo::exists(QDir(off.path()).filePath("PassengerEvents.txt")));
	QVERIFY(QFileInfo::exists(QDir(off.path()).filePath("PassengerJourneys.txt")));
}

QTEST_GUILESS_MAIN(TestPassengerHistory)
#include "test_passengerhistory.moc"
