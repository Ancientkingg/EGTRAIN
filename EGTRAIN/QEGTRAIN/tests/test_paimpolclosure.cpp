// The committed case Scenes/Paimpol_closure, which docs/architecture/timetable-transitions.md describes under "Paimpol example".
// Its scenario regular is the baseline. In its scenario closure a track closure between Pontrieaux and Lancerf and a timetable
// switch replace the hourly trains by shuttles on both sides from 08:10 to 11:00. Both scenarios run in this process, and
// analyseTransitions computes the phases of the switch against the regular run. The test checks the structure of the run: the
// trains that the switch suspended and cut short, the two transitions into the shuttles, the shuttles and their rolling stock
// connections, S, T_in and E, and that the timetable does not recover before the run ends. Passenger figures depend on the
// routing of the passengers, so it checks them only as relations. It prints the figures of the phases.

#include "app/DispatchController.h"
#include "diagrams/CompletedRunData.h"
#include "diagrams/DelayAnalysis.h"
#include "diagrams/TransitionPhases.h"
#include "scene/SceneModel.h"
#include "simulation/InitialParameters.h"
#include "simulation/SimulationRun.h"
#ifdef signals
#undef signals
#endif

#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kStart = 4200.0;			 // S, 08:10, and the start of the track closure
constexpr double kEnd = 14400.0;			 // E, 11:00, and the end of the track closure
constexpr double kBaseTimeSeconds = 25200.0; // 07:00:00
constexpr double kOnTimeSeconds = 90.0;		 // The regular run and the shuttles arrive at most this late.
const char* const kPhaseNames[] = {"Before", "Transition in", "Disruption", "Recovery", "After"};

// A finished run of a scenario of the case as the Delay analysis window reads it, and the diagnostics of its preparation.
struct ScenarioRun {
	DelayRunSnapshot snapshot;
	std::vector<SceneDiagnostic> diagnostics;
};

// Prepares the scenario of scene, runs it to its end with its output in a folder of its own and captures it as
// RunController::completedDelaySnapshot does. The diagnostics hold the errors that stopped it, if any.
ScenarioRun runScenario(const SceneModel& scene, const std::string& scenarioId) {
	ScenarioRun result;
	QTemporaryDir output;
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.exportDetailedTrajectories = false;
	initial_variables.OutputMainFolder = output.path().toStdString();
	initial_variables.InputMainFolder.clear();
	std::ostringstream sink;
	std::streambuf* const saved = std::cout.rdbuf(sink.rdbuf());
	result.diagnostics = simulation.prepareScene(scene, scenarioId);
	if (!hasErrors(result.diagnostics)) {
		simulation.setSnapshotsEnabled(false);
		simulation.runSimulation();
	}
	std::cout.rdbuf(saved);
	if (hasErrors(result.diagnostics))
		return result;
	RunProvenance provenance;
	provenance.caseName = scene.name;
	provenance.appliedScenario = scenarioId;
	const CompletedRunData run = captureCompletedRun(simulation.run(), &scene, initial_variables.startingSimulationTime, provenance);
	DelayRunSnapshot& snapshot = result.snapshot;
	snapshot.caseRevision = "1";
	snapshot.scenarioId = scenarioId;
	snapshot.baseTimeSeconds = kBaseTimeSeconds;
	snapshot.durationSeconds = run.settings.horizonSteps;
	snapshot.timestep = run.settings.timestepSeconds;
	const auto scenario = std::find_if(scene.scenarios.begin(), scene.scenarios.end(),
		[&scenarioId](const SceneScenario& candidate) { return candidate.id == scenarioId; });
	snapshot.hasIncidents = scenario != scene.scenarios.end() && !scenario->incidents.empty();
	snapshot.hasEntranceDelays = scenario != scene.scenarios.end() && !scenario->entranceDelays.empty();
	snapshot.hasMeasures = run.measuresChangedATrain;
	snapshot.provenance = run.provenance;
	snapshot.run = run.results;
	snapshot.timetable = run.timetable;
	snapshot.hasPassengers = run.settings.hasPassengers;
	snapshot.passengerSummary = run.passengerSummary;
	snapshot.originDestinations = run.originDestinations;
	snapshot.timetableSwitches = run.timetableSwitches;
	snapshot.passengerJourneys = run.passengerJourneys;
	return result;
}

// The diagnostics of the rolling stock connections and of the short turns of the transitions: the platform, footprint and layout
// checks, of which none may appear.
std::string handoverDiagnostics(const std::vector<SceneDiagnostic>& diagnostics) {
	std::string text;
	for (const SceneDiagnostic& diagnostic : diagnostics)
		if (diagnostic.code.rfind("scene.native.connection.", 0) == 0 || diagnostic.code.rfind("scene.measure.short_turn.", 0) == 0)
			text += toDisplayText(diagnostic) + "\n";
	return text;
}

// The result of the train of the run, or null.
const TrainRunResult* trainOf(const DelayRunSnapshot& snapshot, const std::string& trainId) {
	const auto found = std::find_if(snapshot.run.trains.begin(), snapshot.run.trains.end(),
		[&trainId](const TrainRunResult& train) { return train.trainId == trainId; });
	return found == snapshot.run.trains.end() ? nullptr : &*found;
}

// The last call of the train in the timetable of the run at which it arrived, or null.
const TimetableResultRow* lastCallOf(const DelayRunSnapshot& snapshot, const std::string& trainId) {
	const TimetableResultRow* last = nullptr;
	for (const TimetableResultRow& row : snapshot.timetable)
		if (row.trainId == trainId && row.simulatedArrivalSeconds.available)
			last = &row;
	return last;
}

// Each train of the run that a transition or a rolling stock connection formed, with the train whose unit formed it, in order.
std::vector<std::pair<std::string, std::string>> formedTrains(const DelayRunSnapshot& snapshot) {
	std::vector<std::pair<std::string, std::string>> formed;
	for (const TrainRunResult& train : snapshot.run.trains)
		if (!train.formedFromTrainId.empty())
			formed.emplace_back(train.trainId, train.formedFromTrainId);
	std::sort(formed.begin(), formed.end());
	return formed;
}

std::vector<std::string> sorted(std::vector<std::string> values) {
	std::sort(values.begin(), values.end());
	return values;
}

// A value in whole seconds, or "-".
std::string text(const RunResultValue& value) {
	return value.available ? std::to_string(static_cast<long long>(value.value)) : std::string("-");
}

// Prints the times of the switch and the figures of its phases, so that a run of the test gives the numbers of the note.
void printPhases(const TransitionAnalysis& analysis) {
	std::printf("S %.0f s, T_in %.0f s, E %.0f s, R %s\n", analysis.startSeconds, analysis.transitionEndSeconds, analysis.endSeconds,
		text(analysis.recoveryEndSeconds).c_str());
	for (const TransitionPhaseResult& phase : analysis.phases) {
		const TransitionFigures& figures = phase.figures;
		const std::string within = figures.atMostPercent.size() > 2 ? text(figures.atMostPercent[2]) : std::string("-");
		std::printf("%s %s-%s: trains %d run %d suspended %d cut short %d formed %d; arrivals %d mean %s max %s within 180 s %s%%; "
					"additional %s; journeys %d completed %d no route %d replanned %d mean delay %s hours lost %.1f\n",
			kPhaseNames[static_cast<int>(phase.phase)], text(phase.fromSeconds).c_str(), text(phase.toSeconds).c_str(), figures.trains,
			figures.trainsRun, figures.suspended, figures.cutShort, figures.formed, figures.arrivals, text(figures.meanDelaySeconds).c_str(),
			text(figures.maximumDelaySeconds).c_str(), within.c_str(), text(figures.meanAdditionalSeconds).c_str(), figures.journeys,
			figures.completedJourneys, figures.noRouteJourneys, figures.replannedJourneys, text(figures.meanJourneyDelaySeconds).c_str(),
			figures.passengerHoursLost);
	}
	std::fflush(stdout);
}

} // namespace

/// Runs the two scenarios of Scenes/Paimpol_closure once and checks the regular run, the switch and the transition phases.
class TestPaimpolClosure : public QObject {
	Q_OBJECT

private slots:
	/// Loads the case and runs its scenarios regular and closure.
	void initTestCase();
	/// The regular run has the twelve hourly trains, close to their plan.
	void regularRunsOnTime();
	/// The closure run suspends and cuts short the hourly trains of the window and runs the shuttles with every unit accounted for.
	void closureSwitchesTheTimetable();
	/// The phases of the switch against the regular run.
	void transitionFigures();

private:
	SceneModel m_scene;	   ///< The case as it loads
	ScenarioRun m_regular; ///< The run of the scenario regular, the baseline
	ScenarioRun m_closure; ///< The run of the scenario closure
};

void TestPaimpolClosure::initTestCase() {
	const SceneLoadResult loaded = loadScene(EGTRAIN_SCENES_DIR "/Paimpol_closure");
	QVERIFY2(!hasErrors(loaded.diagnostics), "Paimpol_closure loads without errors");
	m_scene = loaded.scene;
	m_regular = runScenario(m_scene, "regular");
	QVERIFY2(!hasErrors(m_regular.diagnostics), "the regular scenario prepares without errors");
	m_closure = runScenario(m_scene, "closure");
	QVERIFY2(!hasErrors(m_closure.diagnostics), "the closure scenario prepares without errors");
}

void TestPaimpolClosure::regularRunsOnTime() {
	QVERIFY2(handoverDiagnostics(m_regular.diagnostics).empty(), handoverDiagnostics(m_regular.diagnostics).c_str());
	const DelayRunSnapshot& regular = m_regular.snapshot;
	// Set delay baseline accepts the run: no incident, entrance delay or measure.
	QVERIFY(!regular.hasIncidents);
	QVERIFY(!regular.hasEntranceDelays);
	QVERIFY(!regular.hasMeasures);
	QVERIFY(regular.timetableSwitches.empty());
	QVERIFY(regular.run.lockups.empty());
	// Six trains each way and no shuttle.
	QCOMPARE(regular.run.trains.size(), std::size_t(12));
	for (const TrainRunResult& train : regular.run.trains)
		QVERIFY2(train.serviceId == "R-GP" || train.serviceId == "R-PG", train.trainId.c_str());
	// The regular timetable is stable: every arrival is at most kOnTimeSeconds late, also in the last hour.
	int arrivals = 0;
	for (const DelayEvent& event : buildDelayEvents(regular.timetable, regular.run)) {
		if (event.kind != DelayEventKind::Arrival || !event.delaySeconds.available)
			continue;
		++arrivals;
		QVERIFY2(event.delaySeconds.value <= kOnTimeSeconds, (event.trainId + " at " + event.stationId).c_str());
	}
	QVERIFY(arrivals > 100);
}

void TestPaimpolClosure::closureSwitchesTheTimetable() {
	QVERIFY2(handoverDiagnostics(m_closure.diagnostics).empty(), handoverDiagnostics(m_closure.diagnostics).c_str());
	const DelayRunSnapshot& closure = m_closure.snapshot;
	QVERIFY(closure.run.lockups.empty());
	QCOMPARE(closure.timetableSwitches.size(), std::size_t(1));
	const TimetableSwitchResult& timetableSwitch = closure.timetableSwitches.front();
	QCOMPARE(timetableSwitch.startSeconds, kStart);
	QCOMPARE(timetableSwitch.endSeconds, kEnd);
	// The hourly trains that would leave in the window are suspended, and the two on the line at 08:10 end at the closure.
	QCOMPARE(sorted(timetableSwitch.suspendedTrainIds), std::vector<std::string>({"R-GP-3", "R-GP-4", "R-PG-3", "R-PG-4"}));
	QCOMPARE(sorted(timetableSwitch.cutShortTrainIds), std::vector<std::string>({"R-GP-2", "R-PG-2"}));
	for (const std::string& suspended : timetableSwitch.suspendedTrainIds) {
		const TrainRunResult* train = trainOf(closure, suspended);
		QVERIFY2(train != nullptr && train->cancelledBeforeEntry, suspended.c_str());
	}
	for (const auto& [trainId, station] : std::vector<std::pair<std::string, std::string>>({{"R-GP-2", "Pontrieaux"}, {"R-PG-2", "Lancerf"}})) {
		const TimetableResultRow* last = lastCallOf(closure, trainId);
		QVERIFY2(last != nullptr && last->stationId == station, trainId.c_str());
	}
	// The two transitions and the six connections form every shuttle and, at the end, R-PG 11:05 from the unit of a shuttle.
	const std::vector<std::pair<std::string, std::string>> formed = {{"E-LP-1", "R-PG-2"}, {"E-LP-2", "E-PL-1"}, {"E-LP-3", "E-PL-2"},
		{"E-PL-1", "E-LP-1"}, {"E-PL-2", "E-LP-2"}, {"R-PG-5", "E-LP-3"}, {"W-GP-1", "R-PG-1"}, {"W-GP-2", "W-PG-1"},
		{"W-PG-1", "R-GP-2"}, {"W-PG-2", "W-GP-1"}, {"W-PG-3", "W-GP-2"}};
	QCOMPARE(formedTrains(closure), formed);
	// The ten shuttles reach their last stop on time: the closure does not hold them.
	const std::vector<std::pair<std::string, std::string>> lastStops = {
		{"W-PG", "Guingamp"}, {"W-GP", "Pontrieaux"}, {"E-LP", "Paimpol"}, {"E-PL", "Lancerf"}};
	int shuttles = 0;
	for (const TrainRunResult& train : closure.run.trains) {
		const auto stop = std::find_if(lastStops.begin(), lastStops.end(),
			[&train](const std::pair<std::string, std::string>& candidate) { return candidate.first == train.serviceId; });
		if (stop == lastStops.end())
			continue;
		++shuttles;
		const TimetableResultRow* last = lastCallOf(closure, train.trainId);
		QVERIFY2(last != nullptr && last->stationId == stop->second, train.trainId.c_str());
		QVERIFY2(last->arrivalDelaySeconds.available && last->arrivalDelaySeconds.value <= kOnTimeSeconds, train.trainId.c_str());
	}
	QCOMPARE(shuttles, 10);
}

void TestPaimpolClosure::transitionFigures() {
	const DelayBaselineComparison comparison = compareAgainstBaseline(m_regular.snapshot, m_closure.snapshot);
	QVERIFY(comparison.compatible);
	const std::vector<TransitionAnalysis> analyses = analyseTransitions(m_closure.snapshot, comparison);
	QCOMPARE(analyses.size(), std::size_t(1));
	const TransitionAnalysis& analysis = analyses.front();
	printPhases(analysis);
	for (const ScenarioRun* run : {&m_regular, &m_closure}) {
		const PassengerRunSummary& summary = run->snapshot.passengerSummary;
		std::printf("%s: journeys %d completed %d no route %d in progress %d replanned %d mean delay %.0f s hours lost %.1f\n",
			run->snapshot.scenarioId.c_str(), summary.journeys, summary.completedJourneys, summary.noRouteJourneys,
			summary.inProgressJourneys, summary.replannedJourneys, summary.meanDelaySeconds, summary.passengerHoursLost);
	}
	std::fflush(stdout);
	QCOMPARE(analysis.startSeconds, kStart);
	QCOMPARE(analysis.endSeconds, kEnd);
	// The last train cut short, R-GP 08:03, reaches Pontrieaux at about 08:32 and hands its unit over to W-PG 08:42 two minutes
	// later, some 20 to 30 minutes after S.
	QVERIFY2(analysis.transitionEndSeconds >= kStart + 20 * 60 && analysis.transitionEndSeconds <= kStart + 30 * 60,
		std::to_string(analysis.transitionEndSeconds).c_str());
	// R-GP 11:03 waits at Guingamp for the last west shuttle, and the delay is passed on from crossing to crossing.
	QCOMPARE(analysis.recovery, TransitionRecovery::NotFound);
	QVERIFY(!analysis.recoveryEndSeconds.available);
	QCOMPARE(analysis.phases.size(), std::size_t(5));
	const TransitionFigures& before = analysis.phases[0].figures;
	const TransitionFigures& transitionIn = analysis.phases[1].figures;
	const TransitionFigures& disruption = analysis.phases[2].figures;
	const TransitionFigures& recovery = analysis.phases[3].figures;
	// Before the switch every train runs and arrives close to its plan.
	QCOMPARE(before.trainsRun, before.trains);
	QVERIFY(before.maximumDelaySeconds.available && before.maximumDelaySeconds.value <= kOnTimeSeconds);
	QCOMPARE(transitionIn.cutShort, 2);
	// In the disruption the shuttles run on time, so the trains alone look punctual.
	QVERIFY(disruption.formed >= 8);
	QVERIFY(disruption.maximumDelaySeconds.available && disruption.maximumDelaySeconds.value <= kOnTimeSeconds);
	// The loss shows in the passengers: journeys planned again, more passenger-hours lost and more journeys that have not
	// ended when the run ends.
	QVERIFY(disruption.replannedJourneys > 0);
	const PassengerRunSummary& regular = m_regular.snapshot.passengerSummary;
	const PassengerRunSummary& closure = m_closure.snapshot.passengerSummary;
	QCOMPARE(closure.journeys, regular.journeys);
	QVERIFY(closure.passengerHoursLost > regular.passengerHoursLost);
	QVERIFY(closure.inProgressJourneys > regular.inProgressJourneys);
	// In recovery the regular trains run several minutes later than in the regular run.
	QVERIFY(recovery.meanAdditionalSeconds.available && recovery.meanAdditionalSeconds.value > 180.0);
	QVERIFY(recovery.maximumDelaySeconds.available && recovery.maximumDelaySeconds.value > 300.0);
}

QTEST_GUILESS_MAIN(TestPaimpolClosure)
#include "test_paimpolclosure.moc"
