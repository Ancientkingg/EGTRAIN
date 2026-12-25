// The committed case Scenes/Waterloo_Surbiton, which docs/guides/waterloo-surbiton-case.md describes. Its scenarios run the same
// eight trains, in two convoys of four, at ETCS Level 2, at ETCS Level 3 and with virtual coupling with a dynamic and with a
// constant safety margin. Every scenario runs in this process. The test checks what the case is made to show: in this order of the
// scenarios the trains follow each other more closely, and from Level 3 on every train keeps the margin behind the train ahead and
// two trains stand at one station, one behind the other. Its bounds leave room for small changes of the running behaviour. It
// prints the figures of the guide.

#include "app/DispatchController.h"
#include "diagrams/CompletedRunData.h"
#include "scene/SceneModel.h"
#include "simulation/InitialParameters.h"
#include "simulation/SimulationRun.h"
#ifdef signals
#undef signals
#endif

#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kMarginMetres = 50.0;		// The constant safety margin of the case, the default
constexpr double kJunctionMetres = 18160.0; // Berrylands Junction, up to which both routes use one track
constexpr int kSteadySecond = 1108;			// The convoy without stops runs at one speed, between Raynes Park and the junction

constexpr std::size_t kTrains = 4;
using Convoy = std::array<const char*, kTrains>;
constexpr Convoy kThroughConvoy = {"F1-BR455", "F2-BR450", "F3-BR220", "F4-BR450"};
constexpr Convoy kStoppingConvoy = {"S1-BR455", "S2-BR450", "S3-BR220", "S4-BR450"};

// A finished run of a scenario, the length of each train in metres by its service, and the diagnostics of the preparation.
struct ScenarioRun {
	CompletedRunData data;
	std::map<std::string, double> lengths;
	std::vector<SceneDiagnostic> diagnostics;
};

// Prepares the scenario of scene and runs it to its end with its output in a folder of its own.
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
	for (const Train& train : simulation.run().trains)
		result.lengths[train.serviceId] = train.train_length;
	result.data = captureCompletedRun(simulation.run(), &scene, 0, RunProvenance());
	return result;
}

// The train of a service, each of which runs once.
const CompletedTrain& trainOf(const ScenarioRun& run, const char* serviceId) {
	return *std::find_if(run.data.trains.begin(), run.data.trains.end(),
		[serviceId](const CompletedTrain& train) { return train.serviceId == serviceId; });
}

// The position of the head on the route in metres at a second of the run, or empty when the train is not on the line.
std::optional<double> headAt(const CompletedTrain& train, int second) {
	const std::optional<double> position = train.trajectory.at(train.trajectory.position, second);
	return position && *position > 0.0 ? position : std::nullopt;
}

// The first second at which the head has reached a place of the route.
int passes(const CompletedTrain& train, double metres) {
	const std::vector<double>& position = train.trajectory.position;
	return train.trajectory.firstSample
		+ static_cast<int>(std::find_if(position.begin(), position.end(), [metres](double head) { return head >= metres; }) - position.begin());
}

// The timetable result of a train at a station.
const TimetableResultRow& callOf(const ScenarioRun& run, const char* serviceId, const char* station) {
	return *std::find_if(run.data.timetable.begin(), run.data.timetable.end(),
		[serviceId, station](const TimetableResultRow& row) { return row.serviceId == serviceId && row.stationId == station; });
}

// The distance in metres from the head of the first train of the convoy without stops to the head of its last one.
double convoyLength(const ScenarioRun& run) {
	return headAt(trainOf(run, kThroughConvoy.front()), kSteadySecond).value_or(0.0)
		- headAt(trainOf(run, kThroughConvoy.back()), kSteadySecond).value_or(0.0);
}

// The seconds between the first and the last arrival of a convoy at Surbiton.
double arrivalSpread(const ScenarioRun& run, const Convoy& convoy) {
	std::vector<double> arrivals;
	for (const char* service : convoy)
		arrivals.push_back(callOf(run, service, "Surbiton").simulatedArrivalSeconds.value);
	const auto [first, last] = std::minmax_element(arrivals.begin(), arrivals.end());
	return *last - *first;
}

} // namespace

/// Runs every scenario of Scenes/Waterloo_Surbiton once and compares how closely the trains follow each other.
class TestWaterlooSurbiton : public QObject {
	Q_OBJECT

private slots:
	/// Loads the case and runs its scenarios.
	void initTestCase();
	/// The scenarios differ only in the signalling level and the kind of margin.
	void scenariosRunTheSameTrains();
	/// Every train makes all its stops, each at the platform of its timetable, and none is locked up.
	void trainsHaltAtTheirPlatforms();
	/// From Level 3 on no head comes nearer than the constant margin to the rear of the train ahead on the same track. At Level 2,
	/// where trains keep whole block sections instead, no head reaches that rear.
	void trainsKeepTheirMargin();
	/// From Level 2 over Level 3 and the dynamic margin to the constant one the convoys get shorter.
	void convoysGetShorter();
	/// From Level 3 on the second train of a pair stands behind the first at each station on the way.
	void twoTrainsStandAtOneStation();

private:
	SceneModel m_scene; ///< The case as it loads
	/// The runs in the order of m_order.
	std::vector<ScenarioRun> m_runs;
	/// The ids of the scenarios, from the longest distance between the trains to the shortest.
	const std::vector<std::string> m_order = {"etcs-level-2", "etcs-level-3", "virtual-coupling-dynamic", "virtual-coupling-constant"};
};

void TestWaterlooSurbiton::initTestCase() {
	const SceneLoadResult loaded = loadScene(EGTRAIN_SCENES_DIR "/Waterloo_Surbiton");
	QVERIFY2(!hasErrors(loaded.diagnostics), "Waterloo_Surbiton loads without errors");
	m_scene = loaded.scene;
	for (const std::string& scenarioId : m_order) {
		m_runs.push_back(runScenario(m_scene, scenarioId));
		QVERIFY2(!hasErrors(m_runs.back().diagnostics), scenarioId.c_str());
		QCOMPARE(m_runs.back().data.trains.size(), 2 * kTrains);
	}
}

void TestWaterlooSurbiton::scenariosRunTheSameTrains() {
	QCOMPARE(m_scene.scenarios.size(), m_order.size());
	for (const SceneScenario& scenario : m_scene.scenarios) {
		QVERIFY(std::find(m_order.begin(), m_order.end(), scenario.id) != m_order.end());
		QVERIFY(scenario.entranceDelays.empty() && scenario.measures.empty() && scenario.timetableSwitches.empty());
		// The first train of each convoy starts slowly.
		QCOMPARE(scenario.incidents.size(), std::size_t(2));
		for (std::size_t index = 0; index < scenario.incidents.size(); ++index) {
			const SceneIncident& incident = scenario.incidents[index];
			const SceneIncident& first = m_scene.scenarios.front().incidents[index];
			QCOMPARE(incident.target, first.target);
			QCOMPARE(incident.startSeconds, first.startSeconds);
			QCOMPARE(incident.endSeconds, first.endSeconds);
			QCOMPARE(incident.reducedSpeedKmh, first.reducedSpeedKmh);
		}
	}
}

void TestWaterlooSurbiton::trainsHaltAtTheirPlatforms() {
	for (std::size_t index = 0; index < m_runs.size(); ++index) {
		QVERIFY2(m_runs[index].data.results.lockups.empty(), m_order[index].c_str());
		for (const CompletedTrain& train : m_runs[index].data.trains)
			for (const CompletedStop& stop : train.stops) {
				const std::string where = m_order[index] + ": " + train.trainId + " at " + stop.station;
				QVERIFY2(stop.stopped, where.c_str());
				const std::optional<double> head = headAt(train, static_cast<int>(stop.standStartSeconds));
				QVERIFY2(head && std::abs(*head - stop.routePositionMeters) < 5.0, where.c_str());
			}
	}
}

void TestWaterlooSurbiton::trainsKeepTheirMargin() {
	for (std::size_t index = 0; index < m_runs.size(); ++index)
		for (const Convoy& convoy : {kThroughConvoy, kStoppingConvoy})
			for (std::size_t follower = 1; follower < kTrains; ++follower) {
				const CompletedTrain& ahead = trainOf(m_runs[index], convoy[follower - 1]);
				const CompletedTrain& behind = trainOf(m_runs[index], convoy[follower]);
				double nearest = std::numeric_limits<double>::infinity();
				for (int second = 0; second < static_cast<int>(m_runs[index].data.settings.horizonSteps); ++second) {
					const std::optional<double> front = headAt(ahead, second);
					const std::optional<double> head = headAt(behind, second);
					if (front && head && (ahead.routeId == behind.routeId || *front < kJunctionMetres))
						nearest = std::min(nearest, *front - m_runs[index].lengths[ahead.serviceId] - *head);
				}
				QVERIFY2(nearest > (index == 0 ? 0.0 : kMarginMetres - 0.5), (m_order[index] + ": " + behind.trainId + " " + std::to_string(nearest)).c_str());
			}
}

void TestWaterlooSurbiton::convoysGetShorter() {
	std::vector<double> lengths, through, stopping;
	for (std::size_t index = 0; index < m_runs.size(); ++index) {
		const ScenarioRun& run = m_runs[index];
		lengths.push_back(convoyLength(run));
		through.push_back(arrivalSpread(run, kThroughConvoy));
		stopping.push_back(arrivalSpread(run, kStoppingConvoy));
		std::printf("%s: convoy %.0f m, arrivals at Surbiton within %.0f s and %.0f s, headways at the junction", m_order[index].c_str(),
			lengths.back(), through.back(), stopping.back());
		for (std::size_t follower = 1; follower < kTrains; ++follower)
			std::printf(" %d", passes(trainOf(run, kThroughConvoy[follower]), kJunctionMetres) - passes(trainOf(run, kThroughConvoy[follower - 1]), kJunctionMetres));
		std::printf(" s\n");
	}
	std::fflush(stdout);
	// At Level 3 the trains keep their braking distance instead of whole block sections, and with virtual coupling only the
	// margin. The dynamic margin lies between the two. The upper bound tells Level 2 from level 0, at which the convoy is three
	// times as long as at Level 3.
	QVERIFY(lengths[0] > 1.5 * lengths[1]);
	QVERIFY(lengths[0] < 2.5 * lengths[1]);
	QVERIFY(lengths[1] > 1.1 * lengths[2]);
	QVERIFY(lengths[2] > 1.1 * lengths[3]);
	for (const std::vector<double>& spread : {through, stopping}) {
		QVERIFY(spread[0] > spread[1]);
		QVERIFY(spread[1] > spread[3]);
		QVERIFY(spread[2] >= spread[3]);
	}
}

void TestWaterlooSurbiton::twoTrainsStandAtOneStation() {
	for (std::size_t index = 1; index < m_runs.size(); ++index)
		for (const auto& [first, second] : {std::pair(kStoppingConvoy[0], kStoppingConvoy[1]), std::pair(kStoppingConvoy[2], kStoppingConvoy[3])})
			for (const char* station : {"Clapham Junction", "Wimbledon", "Raynes Park"}) {
				const TimetableResultRow& front = callOf(m_runs[index], first, station);
				const TimetableResultRow& rear = callOf(m_runs[index], second, station);
				QVERIFY2(rear.simulatedArrivalSeconds.value < front.simulatedDepartureSeconds.value
						&& front.simulatedArrivalSeconds.value < rear.simulatedDepartureSeconds.value,
					(m_order[index] + ": " + station).c_str());
			}
}

QTEST_GUILESS_MAIN(TestWaterlooSurbiton)
#include "test_waterloosurbiton.moc"
