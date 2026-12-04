// What the Passenger Monitor reads (simulation/PassengerMonitor.h): a passenger of a run and of a finished run, the search by ID,
// name, station, train and state with its limit, the expected arrival, the CSV of the history, and the snapshot of several watched
// passengers.

#include "app/DispatchController.h"
#include "simulation/GuiSimulationSnapshot.h"
#include "simulation/PassengerMonitor.h"
#include "simulation/Passengers.h"
#include "simulation/SimulationRun.h"

#include <QTest>

#include <climits>
#include <string>

namespace {

// A passenger at this place in the list with one journey from `origin` to `destination`.
Passenger passengerFor(const std::string& id, std::uint32_t place, const std::string& origin, const std::string& destination) {
	Passenger passenger;
	passenger.ID = id;
	passenger.ListIndex = place;
	Journey journey;
	journey.ID = id + ".1";
	journey.Dep_Station_ID = origin;
	journey.Arr_Station_ID = destination;
	journey.Activity = PassengerActivity::Work;
	passenger.Journeys = {journey};
	passenger.current_JourneyID = journey.ID;
	return passenger;
}

// A leg of a plan on train `train` from place `board` to place `alight`, with its planned and predicted times.
PassengerLegRecord leg(int train, int board, int alight, int departure, int arrival, int predictedArrival) {
	PassengerLegRecord record;
	record.train = train;
	record.board = board;
	record.alight = alight;
	record.plannedDeparture = record.predictedDeparture = departure;
	record.plannedArrival = arrival;
	record.predictedArrival = predictedArrival;
	return record;
}

// Names for amy, bob and cat without the letters that the searches of the tests look for, so that only the searches by name find
// a passenger by its name.
void nameSamplePassengers(PassengerNames& names) {
	names.give("amy", "Eve Lord");
	names.give("bob", "Joe Kirk");
	names.give("cat", "Ines Holt");
}

// A finished run of three passengers on trains T1 and T2 between A, B and C:
// amy waits at A for T1 from 08:00; bob boarded T2 at B at 08:05 after T1 refused him; cat arrived at C at 08:10.
CompletedPassengerHistory sampleCompletedRun() {
	CompletedPassengerHistory completed;
	completed.passengerIds = {"amy", "bob", "cat"};
	nameSamplePassengers(completed.passengerNames);
	completed.trainNames = {"T1", "T2"};
	completed.names = {"A", "B", "C", "work"};
	completed.journeys = {{0, 2, 3}, {1, 2, 3}, {0, 2, -1}};
	completed.firstJourney = {0, 1, 2, 3};
	PassengerHistory& history = completed.history;
	history.start(3, true);
	const int a = history.placeIndex("A", "A.platform.1");
	const int b = history.placeIndex("B", "B.platform.2");
	const int c = history.placeIndex("C", "C.platform.1");
	const Passenger amy = passengerFor("amy", 0, "A", "C");
	const Passenger bob = passengerFor("bob", 1, "B", "C");
	const Passenger cat = passengerFor("cat", 2, "A", "C");
	history.record(amy, PassengerEventKind::Entered, PassengerEventReason::None, 28800, "A", "A.platform.1", -1);
	history.record(amy, PassengerEventKind::Planned, PassengerEventReason::FirstPlan, 28800, "A", "A.platform.1", -1, {leg(0, a, c, 29000, 29600, 29600)});
	history.record(amy, PassengerEventKind::Waiting, PassengerEventReason::None, 28800, "None", "None", 0);
	history.record(bob, PassengerEventKind::Entered, PassengerEventReason::None, 28900, "B", "B.platform.2", -1);
	history.record(bob, PassengerEventKind::Planned, PassengerEventReason::FirstPlan, 28900, "B", "B.platform.2", -1, {leg(0, b, c, 29100, 29500, 29500)});
	history.record(bob, PassengerEventKind::Waiting, PassengerEventReason::None, 28900, "None", "None", 0);
	history.record(bob, PassengerEventKind::Refused, PassengerEventReason::TrainFull, 29100, "B", "B.platform.2", 0);
	history.record(bob, PassengerEventKind::Replanned, PassengerEventReason::TrainFull, 29100, "B", "B.platform.2", -1, {leg(1, b, c, 29300, 29700, 29720)});
	history.record(bob, PassengerEventKind::Waiting, PassengerEventReason::None, 29100, "None", "None", 1);
	history.record(bob, PassengerEventKind::Boarded, PassengerEventReason::None, 29100 + 200, "B", "B.platform.2", 1);
	history.record(cat, PassengerEventKind::Entered, PassengerEventReason::None, 28000, "A", "A.platform.1", -1);
	history.record(cat, PassengerEventKind::Planned, PassengerEventReason::FirstPlan, 28000, "A", "A.platform.1", -1, {leg(0, a, c, 28200, 29400, 29400)});
	history.record(cat, PassengerEventKind::Boarded, PassengerEventReason::None, 28200, "A", "A.platform.1", 0);
	history.record(cat, PassengerEventKind::Arrived, PassengerEventReason::None, 29400, "C", "C.platform.1", 0);
	completed.index();
	return completed;
}

std::vector<std::string> idsOf(const PassengerSearchResult& result) {
	std::vector<std::string> ids;
	for (const PassengerMatch& match : result.matches)
		ids.push_back(match.id);
	return ids;
}

} // namespace

class TestPassengerMonitor : public QObject {
	Q_OBJECT

private slots:
	void completedPassengerIsWhereItsEventsLeaveIt();
	void searchOfACompletedRunFindsByIdStationTrainAndState();
	void searchStopsAtTheLimitAndCountsAll();
	void searchOfARunReadsThePassengers();
	void searchFindsPartOfAName();
	void expectedArrivalComparesFirstPlanWithCurrentPlan();
	void durationsHaveTheirSign();
	void historyCsvHasOneRowPerEvent();
	void snapshotHasEachWatchedPassenger();
};

// A passenger of a finished run is where its latest event up to the time leaves it, with the journey, train and plan of then.
void TestPassengerMonitor::completedPassengerIsWhereItsEventsLeaveIt() {
	const CompletedPassengerHistory completed = sampleCompletedRun();
	const MonitoredPassenger bob = monitoredPassenger(completed, "bob", 29200);
	QVERIFY(bob.where == PassengerWhere::Waiting);
	QCOMPARE(bob.station, std::string("B"));
	QCOMPARE(bob.platform, std::string("B.platform.2"));
	QCOMPARE(bob.train, std::string("T2"));
	QCOMPARE(bob.origin, std::string("B"));
	QCOMPARE(bob.destination, std::string("C"));
	QCOMPARE(bob.activity, std::string("work"));
	QCOMPARE(bob.entered, 28900);
	QVERIFY(bob.leftBehind);
	QCOMPARE(bob.firstPlanArrival, 29500);
	QCOMPARE(bob.legs.size(), std::size_t(1));
	QCOMPARE(bob.legs[0].train, std::string("T2"));
	QCOMPARE(bob.events.size(), std::size_t(6));
	QCOMPARE(bob.name, std::string("Joe Kirk"));

	const MonitoredPassenger riding = monitoredPassenger(completed, "bob", INT_MAX);
	QVERIFY(riding.where == PassengerWhere::OnBoard);
	QCOMPARE(riding.train, std::string("T2"));
	const MonitoredPassenger early = monitoredPassenger(completed, "bob", 28000);
	QVERIFY(early.where == PassengerWhere::NotEntered);
	QVERIFY(early.events.empty());
	const MonitoredPassenger cat = monitoredPassenger(completed, "cat", INT_MAX);
	QVERIFY(cat.where == PassengerWhere::Arrived);
	QCOMPARE(cat.station, std::string("C"));
	QCOMPARE(cat.arrived, 29400);
	QVERIFY(cat.activity.empty());
	QVERIFY(monitoredPassenger(completed, "nobody", INT_MAX).where == PassengerWhere::Unknown);
	QVERIFY(monitoredPassenger(completed, "nobody", INT_MAX).name.empty());
}

// A search of a finished run finds a part of an ID, an origin or a destination, the passengers waiting at a station or on board a
// train, and the passengers in a state, in the order of the passenger list. Without a history it finds nothing and says so.
void TestPassengerMonitor::searchOfACompletedRunFindsByIdStationTrainAndState() {
	const CompletedPassengerHistory completed = sampleCompletedRun();
	const auto find = [&completed](PassengerQuery::Kind kind, const std::string& text, int train = -1) {
		PassengerQuery query;
		query.kind = kind;
		query.text = text;
		query.train = train;
		return findPassengers(completed, query, INT_MAX);
	};
	QCOMPARE(idsOf(find(PassengerQuery::Kind::Text, "B")), (std::vector<std::string>{"bob"}));
	QCOMPARE(idsOf(find(PassengerQuery::Kind::Text, "a")), (std::vector<std::string>{"amy", "cat"}));
	QCOMPARE(idsOf(find(PassengerQuery::Kind::Text, "  Left   Behind ")), (std::vector<std::string>{"bob"}));
	QCOMPARE(idsOf(find(PassengerQuery::Kind::Text, "on board")), (std::vector<std::string>{"bob"}));
	QCOMPARE(idsOf(find(PassengerQuery::Kind::Text, "arrived")), (std::vector<std::string>{"cat"}));
	QCOMPARE(idsOf(find(PassengerQuery::Kind::Text, "waiting")), (std::vector<std::string>{"amy"}));
	QVERIFY(find(PassengerQuery::Kind::Text, "no service").matches.empty());
	QCOMPARE(idsOf(find(PassengerQuery::Kind::Station, "A")), (std::vector<std::string>{"amy"}));
	QVERIFY(find(PassengerQuery::Kind::Station, "C").matches.empty());
	QCOMPARE(idsOf(find(PassengerQuery::Kind::Train, std::string(), 1)), (std::vector<std::string>{"bob"}));
	QVERIFY(find(PassengerQuery::Kind::Train, std::string(), 0).matches.empty());
	const PassengerSearchResult waiting = find(PassengerQuery::Kind::Text, "waiting");
	QCOMPARE(waiting.matches[0].station, std::string("A"));
	QCOMPARE(waiting.matches[0].train, std::string("T1"));
	QCOMPARE(waiting.matches[0].destination, std::string("C"));

	// A train query without a train of the run finds nobody, even a passenger on board whose train the history does not know.
	CompletedPassengerHistory unknownTrain;
	unknownTrain.passengerIds = {"dan"};
	unknownTrain.trainNames = {"T1"};
	unknownTrain.history.start(1, true);
	const Passenger dan = passengerFor("dan", 0, "A", "C");
	unknownTrain.history.record(dan, PassengerEventKind::Entered, PassengerEventReason::None, 28800, "A", "A.platform.1", -1);
	unknownTrain.history.record(dan, PassengerEventKind::Boarded, PassengerEventReason::None, 28900, "A", "A.platform.1", -1);
	unknownTrain.index();
	PassengerQuery noTrain;
	noTrain.kind = PassengerQuery::Kind::Train;
	QCOMPARE(monitoredPassenger(unknownTrain, "dan", INT_MAX).where, PassengerWhere::OnBoard);
	QVERIFY(findPassengers(unknownTrain, noTrain, INT_MAX).matches.empty());
	noTrain.train = 1;
	QVERIFY(findPassengers(unknownTrain, noTrain, INT_MAX).matches.empty());

	CompletedPassengerHistory without;
	without.passengerIds = {"amy"};
	without.index();
	PassengerQuery query;
	query.text = "amy";
	const PassengerSearchResult missing = findPassengers(without, query, INT_MAX);
	QVERIFY(missing.historyMissing);
	QVERIFY(missing.matches.empty());
}

// A search returns at most the limit, the first passengers of the list, and counts every passenger that matches.
void TestPassengerMonitor::searchStopsAtTheLimitAndCountsAll() {
	CompletedPassengerHistory completed;
	completed.history.start(250, true);
	for (std::uint32_t at = 0; at < 250; ++at) {
		const std::string id = "p" + std::to_string(1000 + at);
		completed.passengerIds.push_back(id);
		completed.history.record(passengerFor(id, at, "A", "B"), PassengerEventKind::Entered, PassengerEventReason::None, 100, "A", "A.1", -1);
	}
	completed.index();
	PassengerQuery query;
	query.text = "waiting";
	const PassengerSearchResult result = findPassengers(completed, query, INT_MAX);
	QCOMPARE(result.total, std::size_t(250));
	QCOMPARE(result.matches.size(), kPassengerSearchLimit);
	QCOMPARE(result.matches.front().id, std::string("p1000"));
	QCOMPARE(result.matches.back().id, std::string("p1199"));
	QCOMPARE(findPassengers(completed, query, INT_MAX, 5).matches.size(), std::size_t(5));
	query.text = "p11";
	QCOMPARE(findPassengers(completed, query, INT_MAX).total, std::size_t(100));
}

// A search of a run reads where each passenger is now, and a passenger of a run shows its state, its journey and the legs that
// the run holds when it keeps no history.
void TestPassengerMonitor::searchOfARunReadsThePassengers() {
	SimulationRun run;
	Train train;
	train.trainDescription = "T1";
	run.trains.push_back(train);
	run.numTrains = 1;
	Passenger waiting = passengerFor("amy", 0, "A", "C");
	waiting.CurrentStatus = PassengerStatus::OnPlatform;
	waiting.Current_WaitingStationID = "A";
	waiting.Current_WaitingStationPlatformID = "A.platform.1";
	waiting.Current_Train_To_Wait = "T1";
	Trip trip;
	trip.TrainServiceDescription = "T1";
	trip.Dep_Station_ID = "A";
	trip.Arr_Station_ID = "C";
	trip.Planned_Departure_Time = 29000;
	trip.Planned_Arrival_Time = 29600;
	waiting.Journeys.front().Trips = {trip};
	waiting.Journeys.front().FirstPlanArrival = 29600;
	Passenger riding = passengerFor("bob", 1, "B", "C");
	riding.CurrentStatus = PassengerStatus::OnBoard;
	riding.current_location_ID = "B";
	riding.Current_Train_Boarded = "T1";
	riding.Journeys.front().RefusedBy.emplace_back("T0", "B");
	Passenger outside = passengerFor("cat", 2, "A", "C");
	run.passengers = {waiting, riding, outside};
	run.numPassengers = 3;
	nameSamplePassengers(run.passengerNames);

	const auto find = [&run](PassengerQuery::Kind kind, const std::string& text, int trainIndex = -1) {
		PassengerQuery query;
		query.kind = kind;
		query.text = text;
		query.train = trainIndex;
		return idsOf(findPassengers(run, query));
	};
	QCOMPARE(find(PassengerQuery::Kind::Station, "A"), (std::vector<std::string>{"amy"}));
	QCOMPARE(find(PassengerQuery::Kind::Train, std::string(), 0), (std::vector<std::string>{"bob"}));
	QVERIFY(find(PassengerQuery::Kind::Train, std::string(), 5).empty());
	QCOMPARE(find(PassengerQuery::Kind::Text, "left behind"), (std::vector<std::string>{"bob"}));
	QCOMPARE(find(PassengerQuery::Kind::Text, "not entered"), (std::vector<std::string>{"cat"}));
	QCOMPARE(find(PassengerQuery::Kind::Text, "AM"), (std::vector<std::string>{"amy"}));

	const MonitoredPassenger amy = monitoredPassenger(run, run.passengers.front(), 28900, {"T1"});
	QCOMPARE(amy.name, std::string("Eve Lord"));
	QVERIFY(amy.where == PassengerWhere::Waiting);
	QCOMPARE(amy.platform, std::string("A.platform.1"));
	QCOMPARE(amy.train, std::string("T1"));
	QCOMPARE(amy.activity, std::string("work"));
	QVERIFY(!amy.historyKept);
	QCOMPARE(amy.firstPlanArrival, 29600);
	QCOMPARE(amy.legs.size(), std::size_t(1));
	QCOMPARE(amy.legs[0].plannedArrival, 29600);
	QCOMPARE(amy.legs[0].predictedArrival, -1);
}

// A search finds a passenger by a part of its name in any case, in a run and in a finished run, and each match carries the name:
// the one that the case gave, else the generated one.
void TestPassengerMonitor::searchFindsPartOfAName() {
	CompletedPassengerHistory completed = sampleCompletedRun();
	completed.passengerNames = PassengerNames(11);
	completed.passengerNames.give("bob", "Marie Le Goff");
	completed.passengerNames.give("cat", "Ines Holt");
	PassengerQuery query;
	query.text = "  le   GOFF";
	const PassengerSearchResult found = findPassengers(completed, query, INT_MAX);
	QCOMPARE(idsOf(found), (std::vector<std::string>{"bob"}));
	QCOMPARE(found.matches[0].name, std::string("Marie Le Goff"));
	query.text = "waiting";
	QCOMPARE(findPassengers(completed, query, INT_MAX).matches[0].name, generatedPassengerName("amy", 11));

	SimulationRun run;
	run.passengers = {passengerFor("amy", 0, "A", "C"), passengerFor("bob", 1, "B", "C")};
	run.numPassengers = 2;
	run.passengerNames.give("amy", "Sofie Lund");
	query.text = "sofie l";
	const PassengerSearchResult live = findPassengers(run, query);
	QCOMPARE(idsOf(live), (std::vector<std::string>{"amy"}));
	QCOMPARE(live.matches[0].name, std::string("Sofie Lund"));
	query.text = generatedPassengerName("bob", kDefaultRandomSeed);
	QCOMPARE(idsOf(findPassengers(run, query)), (std::vector<std::string>{"bob"}));
}

// The expected arrival compares the planned arrival of the first plan with the predicted arrival of the current plan, or with
// the arrival itself once the passenger has arrived; a passenger who gave up has no predicted arrival.
void TestPassengerMonitor::expectedArrivalComparesFirstPlanWithCurrentPlan() {
	const CompletedPassengerHistory completed = sampleCompletedRun();
	const PassengerArrivalForecast bob = passengerArrivalForecast(monitoredPassenger(completed, "bob", INT_MAX));
	QCOMPARE(bob.planned, 29500);
	QCOMPARE(bob.predicted, 29720);
	QVERIFY(!bob.actual);
	QVERIFY(bob.known());
	QCOMPARE(bob.difference(), 220);
	const PassengerArrivalForecast cat = passengerArrivalForecast(monitoredPassenger(completed, "cat", INT_MAX));
	QVERIFY(cat.actual);
	QCOMPARE(cat.difference(), 0);

	MonitoredPassenger gaveUp;
	gaveUp.where = PassengerWhere::GaveUp;
	gaveUp.firstPlanArrival = 1000;
	gaveUp.legs.push_back({"T1", "A", "B", 100, 1000, 100, 1200});
	const PassengerArrivalForecast none = passengerArrivalForecast(gaveUp);
	QCOMPARE(none.predicted, -1);
	QVERIFY(!none.known());
	QCOMPARE(none.difference(), 0);
}

// A duration has its sign, minutes and seconds, and hours from an hour on.
void TestPassengerMonitor::durationsHaveTheirSign() {
	QCOMPARE(signedDurationText(0), std::string("0:00"));
	QCOMPARE(signedDurationText(200), std::string("+3:20"));
	QCOMPARE(signedDurationText(-45), std::string("-0:45"));
	QCOMPARE(signedDurationText(3723), std::string("+1:02:03"));
}

// The CSV of the history has a header and a row per event, with the legs of each plan and, for a plan that replaced another, the
// legs before it.
void TestPassengerMonitor::historyCsvHasOneRowPerEvent() {
	const MonitoredPassenger bob = monitoredPassenger(sampleCompletedRun(), "bob", INT_MAX);
	const QStringList lines = QString::fromStdString(passengerHistoryCsv(bob)).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
	QCOMPARE(lines.size(), 1 + static_cast<int>(bob.events.size()));
	QCOMPARE(lines[0].trimmed(), QStringLiteral("passenger,name,time,event,reason,station,platform,train,legs,legs_before"));
	QVERIFY2(lines[1].startsWith(QStringLiteral("bob,Joe Kirk,08:01:40,entered,,B,B.platform.2,,,")), qPrintable(lines[1]));
	QVERIFY2(lines[4].startsWith(QStringLiteral("bob,Joe Kirk,08:05:00,refused,train_full,B,B.platform.2,T1,")), qPrintable(lines[4]));
	QVERIFY2(lines[5].contains(QStringLiteral("T2:B>C 08:08:20-08:15:00 (08:08:20-08:15:20)")), qPrintable(lines[5]));
	QVERIFY2(lines[5].contains(QStringLiteral("T1:B>C 08:05:00-08:11:40")), qPrintable(lines[5]));
	QVERIFY2(lines[2].trimmed().endsWith(QStringLiteral("T1:B>C 08:05:00-08:11:40,")), qPrintable(lines[2]));
	QCOMPARE(legsBefore(bob.events, 1).size(), std::size_t(0));
	QCOMPARE(legsBefore(bob.events, 4).size(), std::size_t(1));
	// The name of the file holds no character that a file system refuses, such as those of the IDs of demand.
	QCOMPARE(passengerHistoryFileName("peak:Guingamp>Paimpol#0"), std::string("passenger_peak_Guingamp_Paimpol#0_history.csv"));
	QCOMPARE(passengerHistoryFileName("a/b\\c*d?e\"f<g|h"), std::string("passenger_a_b_c_d_e_f_g_h_history.csv"));
}

// The snapshot of a step has each watched passenger in the order asked: those of the run as the run has them, with the events of
// the history, and one that the run does not have as Unknown.
void TestPassengerMonitor::snapshotHasEachWatchedPassenger() {
	SimulationRun run;
	Train train;
	train.trainDescription = "T1";
	run.trains.push_back(train);
	run.numTrains = 1;
	Passenger waiting = passengerFor("amy", 0, "A", "C");
	waiting.CurrentStatus = PassengerStatus::OnPlatform;
	waiting.Current_WaitingStationID = "A";
	waiting.Current_Train_To_Wait = "T1";
	Passenger riding = passengerFor("bob", 1, "B", "C");
	riding.CurrentStatus = PassengerStatus::OnBoard;
	riding.Current_Train_Boarded = "T1";
	run.passengers = {waiting, riding};
	run.numPassengers = 2;
	run.passengerIndex.build(run.passengers);
	run.passengerHistory.start(2, true);
	run.passengerHistory.record(riding, PassengerEventKind::Boarded, PassengerEventReason::None, 50, "B", "B.1", 0);

	const GuiSimulationSnapshot snapshot = buildGuiSimulationSnapshot(run, 100, {"bob", "nobody", "amy"});
	QCOMPARE(snapshot.watchedPassengers.size(), std::size_t(3));
	QCOMPARE(snapshot.watchedPassengers[0].id, std::string("bob"));
	QVERIFY(snapshot.watchedPassengers[0].where == PassengerWhere::OnBoard);
	QCOMPARE(snapshot.watchedPassengers[0].events.size(), std::size_t(1));
	QCOMPARE(snapshot.watchedPassengers[0].events[0].train, std::string("T1"));
	QCOMPARE(snapshot.watchedPassengers[1].id, std::string("nobody"));
	QVERIFY(snapshot.watchedPassengers[1].where == PassengerWhere::Unknown);
	QCOMPARE(snapshot.watchedPassengers[2].id, std::string("amy"));
	QVERIFY(snapshot.watchedPassengers[2].where == PassengerWhere::Waiting);
	QVERIFY(buildGuiSimulationSnapshot(run, 100).watchedPassengers.empty());
}

QTEST_GUILESS_MAIN(TestPassengerMonitor)
#include "test_passengermonitor.moc"
