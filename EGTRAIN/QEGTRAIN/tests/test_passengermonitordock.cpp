// The Passenger Monitor dock (app/PassengerMonitorDock.h): what it shows of a passenger of a finished run, its pins and their
// limit, the passengers that it watches, and its search.

#include "app/PassengerMonitorDock.h"
#include "simulation/Passengers.h"

#include <QCheckBox>
#include <QDockWidget>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTest>
#include <QTreeWidget>

#include <climits>

namespace {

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

// A finished run with one passenger, bob, who was refused by T1 at B, planned again on T2 and boarded it.
CompletedPassengerHistory finishedRun() {
	CompletedPassengerHistory completed;
	completed.passengerIds = {"bob"};
	completed.passengerNames.give("bob", "Marie Le Goff");
	completed.trainNames = {"T1", "T2"};
	completed.names = {"B", "C", "work"};
	completed.journeys = {{0, 1, 2}};
	completed.firstJourney = {0, 1};
	PassengerHistory& history = completed.history;
	history.start(1, true);
	const int b = history.placeIndex("B", "B.platform.2");
	const int c = history.placeIndex("C", "C.platform.1");
	Passenger bob;
	bob.ID = "bob";
	Journey journey;
	journey.ID = "bob.1";
	bob.Journeys = {journey};
	bob.current_JourneyID = journey.ID;
	history.record(bob, PassengerEventKind::Entered, PassengerEventReason::None, 28900, "B", "B.platform.2", -1);
	history.record(bob, PassengerEventKind::Planned, PassengerEventReason::FirstPlan, 28900, "B", "B.platform.2", -1, {leg(0, b, c, 29100, 29500, 29500)});
	history.record(bob, PassengerEventKind::Waiting, PassengerEventReason::None, 28900, "None", "None", 0);
	history.record(bob, PassengerEventKind::Refused, PassengerEventReason::TrainFull, 29100, "B", "B.platform.2", 0);
	history.record(bob, PassengerEventKind::Replanned, PassengerEventReason::TrainFull, 29100, "B", "B.platform.2", -1, {leg(1, b, c, 29300, 29700, 29720)});
	history.record(bob, PassengerEventKind::Waiting, PassengerEventReason::None, 29100, "None", "None", 1);
	history.record(bob, PassengerEventKind::Boarded, PassengerEventReason::None, 29300, "B", "B.platform.2", 1);
	completed.index();
	return completed;
}

// A finished run with two passengers whose events read the same, p1 planned on T1 and p2 on T2, both on time.
CompletedPassengerHistory twinsRun() {
	CompletedPassengerHistory completed;
	completed.passengerIds = {"p1", "p2"};
	completed.trainNames = {"T1", "T2"};
	completed.names = {"B", "C", "work"};
	completed.journeys = {{0, 1, 2}, {0, 1, 2}};
	completed.firstJourney = {0, 1, 2};
	PassengerHistory& history = completed.history;
	history.start(2, true);
	const int b = history.placeIndex("B", "B.platform.2");
	const int c = history.placeIndex("C", "C.platform.1");
	for (int at = 0; at < 2; ++at) {
		Passenger passenger;
		passenger.ID = completed.passengerIds[static_cast<std::size_t>(at)];
		passenger.ListIndex = at;
		Journey journey;
		journey.ID = passenger.ID + ".1";
		passenger.Journeys = {journey};
		passenger.current_JourneyID = journey.ID;
		history.record(passenger, PassengerEventKind::Entered, PassengerEventReason::None, 28900, "B", "B.platform.2", -1);
		history.record(passenger, PassengerEventKind::Planned, PassengerEventReason::FirstPlan, 28900, "B", "B.platform.2", -1, {leg(at, b, c, 29100, 29500, 29500)});
	}
	completed.index();
	return completed;
}

} // namespace

class TestPassengerMonitorDock : public QObject {
	Q_OBJECT

private slots:
	void showsAPassengerOfAFinishedRun();
	void pinsUpToTheLimit();
	void searchShowsOnlyTheLatestResult();
	void historyBelongsToThePassengerShown();
	void clickOnAMatchShowsItAgain();
};

// The dock opens on a passenger and shows what the window gives of it: the journey, where it is, the expected arrival, the plan
// and the history with the legs of each plan.
void TestPassengerMonitorDock::showsAPassengerOfAFinishedRun() {
	QMainWindow window;
	PassengerMonitorDock monitor(&window);
	QVERIFY(monitor.dock()->isHidden());
	QSignalSpy watched(&monitor, &PassengerMonitorDock::watchedChanged);
	monitor.showPassenger("bob", true);
	QVERIFY(!monitor.dock()->isHidden());
	QCOMPARE(watched.count(), 1);
	QCOMPARE(monitor.watchedPassengers(), (std::vector<std::string>{"bob"}));
	QCOMPARE(monitor.whereLabel()->text(), QStringLiteral("Waiting for the run to show the passenger"));
	QCOMPARE(monitor.titleLabel()->text(), QStringLiteral("Passenger bob"));
	QVERIFY(!monitor.exportButton()->isEnabled());

	// Once the run shows the passenger, the title names it with its ID, as names are not unique.
	monitor.setPassengers({monitoredPassenger(finishedRun(), "bob", INT_MAX)}, QStringLiteral("Replay at 08:30:00"));
	QCOMPARE(monitor.titleLabel()->text(), QStringLiteral("Passenger Marie Le Goff (bob)"));
	QCOMPARE(monitor.journeyLabel()->text(), QStringLiteral("B to C, work"));
	QCOMPARE(monitor.whereLabel()->text(), QStringLiteral("On board T2"));
	QCOMPARE(monitor.trainLabel()->text(), QStringLiteral("Rides T2"));
	QCOMPARE(monitor.enteredLabel()->text(), QStringLiteral("08:01:40"));
	QCOMPARE(monitor.arrivalLabel()->text(), QStringLiteral("Planned 08:11:40, predicted 08:15:20 (+3:40)"));
	QCOMPARE(monitor.statusLabel()->text(), QStringLiteral("Replay at 08:30:00"));
	QCOMPARE(monitor.planTable()->rowCount(), 1);
	QCOMPARE(monitor.planTable()->item(0, 0)->text(), QStringLiteral("T2"));
	QTreeWidget* history = monitor.historyTree();
	QCOMPARE(history->topLevelItemCount(), 7);
	QCOMPARE(history->topLevelItem(0)->text(0), QStringLiteral("08:01:40"));
	QCOMPARE(history->topLevelItem(0)->text(1), QStringLiteral("Entered at B"));
	QTreeWidgetItem* replanned = history->topLevelItem(4);
	QCOMPARE(replanned->childCount(), 2);
	QVERIFY2(replanned->child(0)->text(1).startsWith(QStringLiteral("T2: B to C, 08:08:20")), qPrintable(replanned->child(0)->text(1)));
	QCOMPARE(replanned->child(1)->text(1), QStringLiteral("Before this plan:"));
	QVERIFY(replanned->child(1)->child(0)->text(1).startsWith(QStringLiteral("T1: B to C")));
	QVERIFY2(replanned->isExpanded(), "the plan of the moment is open");
	QCOMPARE(history->topLevelItem(1)->childCount(), 1);
	QVERIFY(!history->topLevelItem(1)->isExpanded());
	QCOMPARE(monitor.planTable()->item(0, 4)->text(), QStringLiteral("08:15:00 (+0:20)"));
	QVERIFY(monitor.exportButton()->isEnabled());
	QVERIFY(monitor.followCheck()->isEnabled());
	// A pinned passenger shows how late it is expected, in the sign style of the arrival.
	QVERIFY(monitor.pin("bob"));
	QCOMPARE(monitor.pinnedTable()->horizontalHeaderItem(2)->text(), QStringLiteral("Late by"));
	QCOMPARE(monitor.pinnedTable()->item(0, 2)->text(), QStringLiteral("+3:40"));
	QCOMPARE(monitor.pinnedTable()->item(0, 0)->text(), QStringLiteral("Marie Le Goff (bob)"));

	monitor.clear();
	QVERIFY(monitor.shownPassenger().empty());
	QVERIFY(monitor.watchedPassengers().empty());
	QCOMPARE(watched.count(), 3);
	// nothing of the passenger stays in the tables
	QCOMPARE(monitor.planTable()->rowCount(), 0);
	QCOMPARE(monitor.historyTree()->topLevelItemCount(), 0);
	QCOMPARE(monitor.pinnedTable()->rowCount(), 0);
}

// Pins come after the passenger shown in the passengers that the dock watches, each once, and stop at the limit.
void TestPassengerMonitorDock::pinsUpToTheLimit() {
	QMainWindow window;
	PassengerMonitorDock monitor(&window);
	monitor.showPassenger("p0", false);
	QVERIFY(monitor.dock()->isHidden());
	QVERIFY(monitor.pin("p0"));
	for (std::size_t at = 1; at < PassengerMonitorDock::kPinLimit; ++at)
		QVERIFY(monitor.pin("p" + std::to_string(at)));
	QVERIFY(!monitor.pin("one too many"));
	QCOMPARE(monitor.pinnedPassengers().size(), PassengerMonitorDock::kPinLimit);
	monitor.showPassenger("p9", false);
	QCOMPARE(monitor.watchedPassengers().size(), PassengerMonitorDock::kWatchLimit);
	QCOMPARE(monitor.watchedPassengers().front(), std::string("p9"));
	QVERIFY(!monitor.pinButton()->isEnabled());
	QCOMPARE(monitor.pinnedTable()->rowCount(), static_cast<int>(PassengerMonitorDock::kPinLimit));
	monitor.unpin("p0");
	QVERIFY(monitor.pinButton()->isEnabled());
	QCOMPARE(monitor.pinnedTable()->rowCount(), static_cast<int>(PassengerMonitorDock::kPinLimit) - 1);
	// A click on a pinned passenger shows it.
	monitor.pinnedTable()->selectRow(0);
	QCOMPARE(monitor.shownPassenger(), std::string("p1"));
	QCOMPARE(monitor.pinButton()->text(), QStringLiteral("Unpin"));
}

// Find asks for a search, the dock shows the result of its latest request only, and says how many it leaves out.
void TestPassengerMonitorDock::searchShowsOnlyTheLatestResult() {
	QMainWindow window;
	PassengerMonitorDock monitor(&window);
	QSignalSpy requests(&monitor, &PassengerMonitorDock::searchRequested);
	monitor.searchEdit()->setText(QStringLiteral("  left behind "));
	QTest::keyClick(monitor.searchEdit(), Qt::Key_Return);
	QCOMPARE(requests.count(), 1);
	const PassengerQuery query = requests.at(0).at(0).value<PassengerQuery>();
	QCOMPARE(query.text, std::string("left behind"));
	const int first = requests.at(0).at(1).toInt();

	PassengerSearchResult result;
	result.request = first;
	result.total = 250;
	for (int at = 0; at < 200; ++at) {
		PassengerMatch match;
		match.id = "p" + std::to_string(at);
		match.name = "Ann de Wit";
		match.where = PassengerWhere::Waiting;
		match.station = "A";
		match.origin = "A";
		match.destination = "B";
		result.matches.push_back(match);
	}
	monitor.showSearchResult(result);
	QCOMPARE(monitor.matchesTable()->rowCount(), 200);
	QVERIFY(monitor.matchesLabel()->text().endsWith(QStringLiteral("the first 200 of 250 passengers")));
	QCOMPARE(monitor.matchesTable()->item(0, 0)->text(), QStringLiteral("Ann de Wit (p0)"));
	QCOMPARE(monitor.matchesTable()->item(0, 1)->text(), QStringLiteral("Waiting at A"));

	PassengerQuery station;
	station.kind = PassengerQuery::Kind::Station;
	station.text = "A";
	monitor.listPassengers(station, QStringLiteral("Waiting at A"));
	monitor.showSearchResult(result);
	QCOMPARE(monitor.matchesLabel()->text(), QStringLiteral("Waiting at A: searching"));
	result.request = requests.at(1).at(1).toInt();
	result.matches.resize(1);
	result.total = 1;
	monitor.showSearchResult(result);
	QCOMPARE(monitor.matchesLabel()->text(), QStringLiteral("Waiting at A: 1 passenger"));
	monitor.matchesTable()->selectRow(0);
	QCOMPARE(monitor.shownPassenger(), std::string("p0"));
}

// Two passengers whose events read the same each show their own legs, and a run that goes takes its data along and keeps the
// passenger shown.
void TestPassengerMonitorDock::historyBelongsToThePassengerShown() {
	QMainWindow window;
	PassengerMonitorDock monitor(&window);
	const CompletedPassengerHistory completed = twinsRun();
	const auto give = [&monitor, &completed] {
		std::vector<MonitoredPassenger> passengers;
		for (const std::string& id : monitor.watchedPassengers())
			passengers.push_back(monitoredPassenger(completed, id, INT_MAX));
		monitor.setPassengers(passengers, QStringLiteral("Replay at 08:30:00"));
	};
	const auto legOfPlan = [&monitor] { return monitor.historyTree()->topLevelItem(1)->child(0)->text(1); };
	monitor.showPassenger("p1", true);
	give();
	QVERIFY2(legOfPlan().startsWith(QStringLiteral("T1: B to C")), qPrintable(legOfPlan()));
	QCOMPARE(monitor.arrivalLabel()->text(), QStringLiteral("Planned 08:11:40, predicted 08:11:40 (on time)"));
	QVERIFY(monitor.pin("p1"));
	QCOMPARE(monitor.pinnedTable()->item(0, 2)->text(), QStringLiteral("on time"));
	monitor.showPassenger("p2", false);
	give();
	QVERIFY2(legOfPlan().startsWith(QStringLiteral("T2: B to C")), qPrintable(legOfPlan()));
	QCOMPARE(monitor.planTable()->item(0, 0)->text(), QStringLiteral("T2"));

	monitor.followCheck()->setChecked(true);
	monitor.forgetRun();
	QCOMPARE(monitor.shownPassenger(), std::string("p2"));
	QCOMPARE(monitor.pinnedPassengers(), (std::vector<std::string>{"p1"}));
	QVERIFY(!monitor.shownData());
	QVERIFY(!monitor.following());
	QVERIFY(!monitor.exportButton()->isEnabled());
	QCOMPARE(monitor.planTable()->rowCount(), 0);
	QCOMPARE(monitor.historyTree()->topLevelItemCount(), 0);
	QCOMPARE(monitor.pinnedTable()->item(0, 2)->text(), QStringLiteral("-"));
	QVERIFY(monitor.matchesTable()->isHidden());
	give();
	QVERIFY2(legOfPlan().startsWith(QStringLiteral("T2: B to C")), qPrintable(legOfPlan()));
}

// A click on a found passenger shows it, also after another passenger was shown since the row was last clicked.
void TestPassengerMonitorDock::clickOnAMatchShowsItAgain() {
	QMainWindow window;
	PassengerMonitorDock monitor(&window);
	QSignalSpy requests(&monitor, &PassengerMonitorDock::searchRequested);
	monitor.searchEdit()->setText(QStringLiteral("p"));
	QTest::keyClick(monitor.searchEdit(), Qt::Key_Return);
	PassengerSearchResult result;
	result.request = requests.at(0).at(1).toInt();
	for (const char* id : {"p0", "p1"}) {
		PassengerMatch match;
		match.id = id;
		result.matches.push_back(match);
	}
	result.total = 2;
	monitor.showSearchResult(result);
	monitor.matchesTable()->selectRow(0);
	QCOMPARE(monitor.shownPassenger(), std::string("p0"));
	monitor.showPassenger("p9", false);
	QVERIFY(monitor.matchesTable()->selectedItems().isEmpty());
	monitor.matchesTable()->selectRow(0);
	QCOMPARE(monitor.shownPassenger(), std::string("p0"));
	// a passenger shown from elsewhere that the list holds is selected in it
	monitor.showPassenger("p1", false);
	QCOMPARE(monitor.matchesTable()->selectedItems().front()->row(), 1);
}

QTEST_MAIN(TestPassengerMonitorDock)
#include "test_passengermonitordock.moc"
