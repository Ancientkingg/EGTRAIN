#include "tests/e2e/MainWindowTestAccess.h"

#include "editors/IncidentPanel.h"
#include "graphics/NetworkPresenter.h"
#include "graphics/items/TrackOverlayItem.h"
#include "scene/SceneBundle.h"
#include "scene/SceneModel.h"
#include "scene/SectionInventory.h"
#include "simulation/RollingStock.h"
#include "simulation/SimulationWorker.h"
#include "widgets/NetworkLegendWidget.h"
#include <QApplication>
#include <QCoreApplication>
#include <QDockWidget>
#include <QEvent>
#include <QEventLoop>
#include <QListWidget>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr int kPollMs = 100;
// A minute for the run to end on a busy machine.
constexpr int kMaxPolls = 600;
constexpr double kRunSeconds = 300.0;
constexpr double kClosureStart = 100.0;
constexpr double kClosureEnd = 200.0;
const char* const kClosureId = "e2e-closure";

// Lets queued events, the end of a run among them, catch up.
void settleEvents() {
	for (int round = 0; round < 3; ++round) {
		QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
		QApplication::processEvents();
	}
}

} // namespace

// A track closure selected in the Scenarios dock is marked on the track preview with the Closed track row in the map key.
// After a run that ends before the closure starts, the selected closure draws nothing and the key has no Closed track row;
// a replay shows the closure only within its period. It prints E2E_TRACK_CLOSURE_OK and exits with 0, or prints the
// failures and exits with 2.
void MainWindowTestAccess::runTrackClosure(MainWindow& w) {
	if (scenarioStarted)
		return;
	scenarioStarted = true;
	QStringList failures;
	const auto finish = [&failures]() {
		if (failures.isEmpty()) {
			std::fprintf(stdout, "E2E_TRACK_CLOSURE_OK\n");
			std::fflush(stdout);
			QCoreApplication::exit(0);
			return;
		}
		std::fprintf(stderr, "E2E_TRACK_CLOSURE_FAIL: %s\n", failures.join(", ").toUtf8().constData());
		std::fflush(stderr);
		QCoreApplication::exit(2);
	};
	const auto keyHasClosedTrack = [&w]() {
		return w.m_networkLegendWidget && w.m_networkLegendWidget->entryLabels().contains(QStringLiteral("Closed track"));
	};
	const auto closureDrawn = [&w]() {
		return w.m_presenter->selectedClosureOverlay() != nullptr
			|| w.m_presenter->hasTrackOverlay(TrackOverlayStyle::TrackClosure);
	};

	// The case of the window with a closure of its first two block sections in the scenario that runs.
	SceneModel copy = w.m_document->mutableModel();
	const SceneSectionInventory inventory = buildSceneSectionInventory(copy);
	SceneIncident closure;
	closure.id = kClosureId;
	closure.type = IncidentType::TrackClosure;
	for (const SceneSectionDescriptor& section : inventory.sections)
		if (!section.connectionDerived && closure.sections.size() < 2)
			closure.sections.push_back(section.id);
	closure.startSeconds = kClosureStart;
	closure.endSeconds = kClosureEnd;
	closure.hasEndSeconds = true;
	SceneScenario* scenario = nullptr;
	for (SceneScenario& candidate : copy.scenarios)
		if (candidate.id == copy.defaultScenarioId)
			scenario = &candidate;
	if (scenario == nullptr) {
		SceneScenario baseline;
		baseline.id = "e2e-baseline";
		baseline.name = "E2E baseline";
		copy.scenarios.push_back(baseline);
		copy.defaultScenarioId = baseline.id;
		scenario = &copy.scenarios.back();
	}
	scenario->incidents.push_back(closure);
	QTemporaryDir temp;
	const QString path = temp.filePath(QStringLiteral("closure.egscene"));
	if (!temp.isValid() || closure.sections.size() != 2 || !saveSceneBundle(copy, path.toStdString()).success()
		|| !w.openSceneDirectory(path)) {
		failures << QStringLiteral("the case with the closure did not open");
		finish();
		return;
	}

	// The closure selected in the shown Scenarios dock is marked on the track preview.
	w.revealEditorDock(incidentDock(w));
	settleEvents();
	QListWidget* list = incidentPanel(w)->listWidget();
	for (int row = 0; list && row < list->count(); ++row) {
		list->setCurrentRow(row);
		const SceneIncident* selected = incidentPanel(w)->selectedIncident();
		if (selected && selected->id == kClosureId)
			break;
	}
	settleEvents();
	const SceneIncident* selected = incidentPanel(w)->selectedIncident();
	if (!selected || selected->id != kClosureId)
		failures << QStringLiteral("the closure could not be selected");
	else if (w.m_presenter->selectedClosureOverlay() == nullptr || !keyHasClosedTrack())
		failures << QStringLiteral("the selected closure is not marked on the track preview with its map key row");

	// A run that ends before the closure starts, then its replay.
	initial_variables.times = kRunSeconds;
	initial_variables.durationOverride = true;
	w.m_runController->runScene();
	for (int i = 0; i < kMaxPolls && w.m_runController->m_worker; ++i) {
		QEventLoop loop;
		QTimer::singleShot(kPollMs, &loop, &QEventLoop::quit);
		loop.exec();
	}
	initial_variables.durationOverride = false;
	settleEvents();
	if (w.m_runController->m_worker || w.m_completedReplay.empty()) {
		failures << QStringLiteral("the run did not end with a replay");
		finish();
		return;
	}
	if (closureDrawn() || keyHasClosedTrack())
		failures << QStringLiteral("after the run the selected closure is drawn or listed in the map key");
	w.seekReplay(static_cast<int>((kClosureStart + kClosureEnd) / 2));
	settleEvents();
	if (!w.m_presenter->hasTrackOverlay(TrackOverlayStyle::TrackClosure) || !keyHasClosedTrack())
		failures << QStringLiteral("the replay does not show the closure within its period");
	w.seekReplay(static_cast<int>(kClosureStart / 2));
	settleEvents();
	if (closureDrawn() || keyHasClosedTrack())
		failures << QStringLiteral("the replay shows the closure before its period");
	// The case on disk stays as it is.
	w.m_document->setDirty(false);
	finish();
}
