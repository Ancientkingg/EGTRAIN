// Splits and joins of trains at a station (rolling stock connections with parts) on the line fixture: the handovers that the
// builder makes of them and its checks, and runs in which every step is checked: no two trains overlap or share a fixed-block
// section, at levels 3 and 4 no train comes inside the safety margin of the train ahead, but for the trains of a split or join
// at their station (characterization/VirtualCouplingInvariants.h, splitjoin::sharedSectionProblem).

#include "app/DispatchController.h"
#include "characterization/SplitJoinScene.h"
#include "characterization/VirtualCouplingInvariants.h"
#include "simulation/InitialParameters.h"
#include "util/TimeFormat.h"
#include "scene/SceneModel.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/Signalling.h"
#include "simulation/SimulationRun.h"
#ifdef signals
#undef signals
#endif

#include <QDirIterator>
#include <QFile>
#include <QObject>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

// The line fixture with only the services of splitjoin::addSplitJoin(variant), at signalling level.
SceneModel splitJoinScene(const std::string& variant, int level) {
	SceneLoadResult loaded = loadScene(EGTRAIN_LINE_FIXTURE);
	SceneSignallingArea area;
	area.id = "area.all";
	area.startKm = 0.0;
	area.endKm = 16.0;
	area.level = level;
	loaded.scene.signallingAreas = {area};
	loaded.scene.services.clear();
	loaded.scene.scenarios.resize(1);
	splitjoin::addSplitJoin(loaded.scene, variant);
	return loaded.scene;
}

// The diagnostics of building the run of scene, infrastructure first.
std::vector<SceneDiagnostic> build(const SceneModel& scene) {
	std::ostringstream sink;
	std::streambuf* const saved = std::cout.rdbuf(sink.rdbuf());
	std::vector<SceneDiagnostic> diagnostics = buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
	if (std::none_of(diagnostics.begin(), diagnostics.end(), [](const SceneDiagnostic& diagnostic) { return diagnostic.severity == SceneSeverity::Error; }))
		diagnostics = buildOperationsFromScene(defaultRun(), scene, "baseline");
	std::cout.rdbuf(saved);
	return diagnostics;
}

bool hasError(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code) {
	return std::any_of(diagnostics.begin(), diagnostics.end(), [&code](const SceneDiagnostic& diagnostic) {
		return diagnostic.code == code && diagnostic.severity == SceneSeverity::Error;
	});
}

// The service with id in scene.
SceneService& serviceOf(SceneModel& scene, const std::string& id) {
	return *std::find_if(scene.services.begin(), scene.services.end(), [&id](const SceneService& service) { return service.id == id; });
}

// Adds a unit of lengthMetres and the route of the fixture from 6 km on, and lets the trains of the split or join at B that do not
// arrive there run on that route with the unit as their front unit. The route then does not reach far enough back for a rear part
// of a split, or for the joined train, to stand there.
void shortenRoutes(SceneModel& scene, double lengthMetres, const std::vector<std::string>& leaving) {
	SceneTrainUnit unit = scene.trainUnits.front();
	unit.id = "Long";
	unit.physical.length_m = lengthMetres;
	scene.trainUnits.push_back(unit);
	scene.compositions.push_back({"Long_x1", {"Long"}});
	scene.compositions.push_back({"Long_SLT", {"Long", "SLT_Sprinter"}});
	SceneRoute route;
	route.id = "routeFrom6";
	route.blocks = {"3-B0", "4-B0", "5-B0", "6-B0", "7-B0"};
	scene.routes.push_back(route);
	for (const std::string& id : leaving)
		serviceOf(scene, id).route = route.id;
}

// What a checked run (runChecked) found.
struct CheckedRun {
	std::string errors;										   ///< The errors of preparing the run; empty when it ran.
	std::vector<std::string> problems;						   ///< The broken invariants, at most one line for each kind and train or pair.
	QStringList handoverRows;								   ///< The lines of RollingStockHandovers.txt, header first.
	std::map<std::string, std::vector<std::string>> holdTexts; ///< Each different hold text of each train, in the order they appeared.
};

// Runs scene with scenario to its end, checking the invariants in every step.
CheckedRun runChecked(const SceneModel& scene, const std::string& scenario = "baseline") {
	CheckedRun result;
	QTemporaryDir output;
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.exportDetailedTrajectories = false;
	initial_variables.OutputMainFolder = output.path().toStdString();
	initial_variables.InputMainFolder.clear();
	std::ostringstream sink;
	std::streambuf* const saved = std::cout.rdbuf(sink.rdbuf());
	for (const SceneDiagnostic& diagnostic : simulation.prepareScene(scene, scenario))
		if (diagnostic.severity == SceneSeverity::Error)
			result.errors += toDisplayText(diagnostic) + "\n";
	if (result.errors.empty()) {
		VirtualCouplingInvariants invariants;
		std::string shared;
		simulation.setSnapshotsEnabled(true);
		const auto connection = QObject::connect(&simulation, &DispatchController::snapshotAvailable, [&] {
			const auto snapshot = simulation.takeSimulationSnapshot();
			if (!snapshot)
				return;
			invariants.check(simulation.run(), snapshot->timestep);
			for (const Train& train : simulation.run().trains) {
				const std::string text = rollingStockHoldText(simulation.run(), train, snapshot->timestep);
				std::vector<std::string>& texts = result.holdTexts[train.trainDescription];
				if (!text.empty() && (texts.empty() || texts.back() != text))
					texts.push_back(text);
			}
			if (shared.empty())
				shared = splitjoin::sharedSectionProblem(simulation.run(), snapshot->timestep);
		});
		simulation.runSimulation();
		QObject::disconnect(connection);
		invariants.finish(simulation.run());
		result.problems = invariants.problems();
		if (!shared.empty())
			result.problems.push_back("shared section: " + shared);
		QDirIterator files(output.path(), {"RollingStockHandovers.txt"}, QDir::Files, QDirIterator::Subdirectories);
		if (files.hasNext()) {
			QFile file(files.next());
			if (file.open(QIODevice::ReadOnly))
				result.handoverRows = QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts);
		}
	}
	std::cout.rdbuf(saved);
	return result;
}

// The train of the run of service id.
const Train& trainOf(const std::string& id) {
	const SimulationRun& run = simulation.run();
	const auto found = std::find_if(run.trains.begin(), run.trains.end(), [&id](const Train& train) { return train.serviceId == id; });
	if (found == run.trains.end())
		qFatal("no train of service %s", id.c_str());
	return *found;
}

// The index of the train of service id in the run.
int indexOf(const std::string& id) {
	return static_cast<int>(&trainOf(id) - simulation.run().trains.data());
}

// The first step in which train has left stop s (Train::StationDepartures holds the step after it); -1 before.
int departureStep(const Train& train, int s) {
	return train.StationDepartures[s] >= 0 ? static_cast<int>(std::lround(train.StationDepartures[s] / timestep)) : -1;
}

// The problems of a checked run as one text, for QVERIFY2.
std::string problemsText(const CheckedRun& run) {
	std::string text = run.errors;
	for (const std::string& problem : run.problems)
		text += problem + "\n";
	return text;
}

} // namespace

class TestSplitJoin : public QObject {
	Q_OBJECT

private slots:
	/// A split or join whose trains do not all run in the same direction is refused.
	void refusesTrainsOfDifferentDirections();
	/// A rear part of a split, or a joined train, whose route does not reach far enough back for it to stand at the station is
	/// refused.
	void refusesTrainsThatCannotStandAtTheStation();
	/// The builder does not run joins yet.
	void refusesJoins();
	/// SA splits into SB and SC at B: SB stands where SA stood with its head, SC right behind it, and together they cover the
	/// sections of SA, which stay occupied. Both are ready the split time after the arrival of SA, and SC leaves only once SB has
	/// cleared it: its tail has left the section of the head of SC at level 0, or is more than the safety margin ahead at level 4.
	void splitsAtTheStation_data();
	void splitsAtTheStation();
	/// A late SA delays both parts, each by what its slack does not take up.
	void lateArrivalDelaysEveryPart();
};

void TestSplitJoin::refusesTrainsOfDifferentDirections() {
	SceneModel scene = splitJoinScene("split", 0);
	SceneRoute back;
	back.id = "routeBA";
	back.blocks = {"4-B0", "3-B0", "2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(back);
	SceneService& rear = serviceOf(scene, "SC");
	rear.route = back.id;
	rear.stops.back() = splitjoin::stop("A", 1300, -1, 0);
	QVERIFY(hasError(build(scene), "scene.native.connection.direction"));
}

void TestSplitJoin::refusesTrainsThatCannotStandAtTheStation() {
	// The route of SB and SC starts at 6000 m, and SC stands behind SB: with a front unit of 1990 m its tail is at 5940 m.
	const auto split = [](double frontMetres) {
		SceneModel scene = splitJoinScene("split", 0);
		shortenRoutes(scene, frontMetres, {"SB", "SC"});
		serviceOf(scene, "SA").composition = "Long_SLT";
		serviceOf(scene, "SB").composition = "Long_x1";
		return scene;
	};
	QVERIFY(hasError(build(split(1990.0)), "scene.native.connection.start"));
	QVERIFY(!hasError(build(split(1900.0)), "scene.native.connection.start"));
	// JD, as long as both units, does not fit on the route either.
	SceneModel join = splitJoinScene("join", 0);
	shortenRoutes(join, 1990.0, {"JD"});
	serviceOf(join, "JB").composition = "Long_x1";
	serviceOf(join, "JD").composition = "Long_SLT";
	QVERIFY(hasError(build(join), "scene.native.connection.start"));
}

void TestSplitJoin::refusesJoins() {
	QVERIFY(hasError(build(splitJoinScene("join", 4)), "scene.native.connection.split_join"));
	QVERIFY(!hasError(build(splitJoinScene("split", 0)), "scene.native.connection.split_join"));
}

void TestSplitJoin::splitsAtTheStation_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 2, 4, 5})
		QTest::addRow("level %d", level) << level;
}

void TestSplitJoin::splitsAtTheStation() {
	QFETCH(int, level);
	const CheckedRun checked = runChecked(splitJoinScene("split", level));
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.handovers.size(), std::size_t{1});
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	QCOMPARE(handover.successors, (std::vector<int>{indexOf("SB"), indexOf("SC")}));
	const Train& arriving = trainOf("SA");
	const Train& front = trainOf("SB");
	const Train& rear = trainOf("SC");
	QCOMPARE(rear.partAhead, indexOf("SB"));
	QCOMPARE(front.partAhead, -1);
	QCOMPARE(rear.shortCallStop, 0);
	QCOMPARE(rear.shortCallMetres, 70.0);
	QCOMPARE(front.shortCallStop, -1);
	// The parts stand where SA stood, one behind the other, on the sections that it held, and in the step of the handover.
	const int t = handover.step;
	const auto at = static_cast<std::size_t>(t);
	QCOMPARE(arriving.End_Time, t - 1);
	QCOMPARE(front.instant_spatial_position[at], arriving.instant_spatial_position[at - 1]);
	QVERIFY(std::abs(rear.instant_spatial_position[at] - (front.instant_spatial_position[at] - front.train_length)) < 1e-6);
	QCOMPARE(arriving.train_length, front.train_length + rear.train_length);
	for (const Train* part : {&front, &rear}) {
		QCOMPARE(part->departureNotBefore, handover.arrivalSeconds + kDefaultSplitSeconds);
		QVERIFY(part->StationArrivals[part->numStations - 1] >= 0.0);
		QVERIFY(part->OutOfSimulation);
	}
	// SC leaves after its plan, in the first step after the one in which SB no longer stands in its way.
	const int leaves = departureStep(rear, 0);
	QVERIFY(leaves > rear.ScheduledDepartures[0] + 1);
	const auto inTheWay = [&](int step) {
		const double frontTail = front.instant_spatial_position[static_cast<std::size_t>(step)] - front.train_length;
		const double rearHead = rear.instant_spatial_position[static_cast<std::size_t>(step)];
		return isMovingBlockLevel(level) ? frontTail - rearHead <= run.settings.endOfAuthorityMarginM : frontTail < 8000.0;
	};
	QVERIFY(inTheWay(leaves - 2));
	QVERIFY(!inTheWay(leaves - 1));
	// While SA stands for the split it says so; the parts wait for the split, and SC then for SB.
	QCOMPARE(checked.holdTexts.at("SA-1"), (std::vector<std::string>{"Splits into SB-1, SC-1"}));
	QVERIFY(checked.holdTexts.at("SB-1").empty());
	QCOMPARE(checked.holdTexts.at("SC-1"), (std::vector<std::string>{"Waits for SB-1 to clear"}));
	// One row per part.
	QCOMPARE(checked.handoverRows.size(), 3);
	QVERIFY(checked.handoverRows[1].startsWith("SA-1\tSB-1\tB\t"));
	QVERIFY(checked.handoverRows[2].startsWith("SA-1\tSC-1\tB\t"));
	QVERIFY(checked.handoverRows[2].endsWith("\tdone"));
}

void TestSplitJoin::lateArrivalDelaysEveryPart() {
	const CheckedRun checked = runChecked(splitJoinScene("split-late", 0));
	QVERIFY2(checked.errors.empty() && checked.problems.empty(), problemsText(checked).c_str());
	const SimulationRun& run = simulation.run();
	const RollingStockHandover& handover = run.handovers.front();
	QVERIFY(handover.state == RollingStockHandover::State::Done);
	for (std::size_t k = 0; k < 2; ++k) {
		const Train& part = run.trains[static_cast<std::size_t>(handover.successors[k])];
		const double ready = handover.arrivalSeconds + kDefaultSplitSeconds;
		QCOMPARE(part.departureNotBefore, ready);
		QVERIFY(firstDepartureSeconds(part) >= ready);
		QCOMPARE(handoverPassedOnDelay(run, handover, k),
			std::min(std::max(0.0, ready - part.ScheduledDepartures[0]), firstDepartureSeconds(part) - part.ScheduledDepartures[0]));
	}
	QVERIFY(handoverPassedOnDelay(run, handover, 0) > 0.0);
	const std::string ready = formatClockSeconds(std::llround(run.settings.startingSimulationTime + handover.arrivalSeconds + kDefaultSplitSeconds));
	QCOMPARE(checked.holdTexts.at("SB-1"), (std::vector<std::string>{"Split from SA-1, ready at " + ready}));
	QCOMPARE(checked.holdTexts.at("SC-1").front(), "Split from SA-1, ready at " + ready);
}

QTEST_GUILESS_MAIN(TestSplitJoin)
#include "test_splitjoin.moc"
