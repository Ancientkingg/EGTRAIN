#include "tests/e2e/MainWindowTestAccess.h"

#include "app/DispatchController.h"
#include "simulation/GuiSimulationSnapshot.h"
#include "app/MainWindowSupport.h"
#include "app/ReplayCoverage.h"
#include "diagrams/AreaCapacityWindow.h"
#include "diagrams/BlockingTimeData.h"
#include "diagrams/CapacityAnalysis.h"
#include "diagrams/CapacityScope.h"
#include "diagrams/DelayAnalysisWindow.h"
#include "diagrams/DiagramWindow.h"
#include "diagrams/RouteDiagramCoordinates.h"
#include "diagrams/RouteDiagramData.h"
#include "diagrams/RouteReferenceChoice.h"
#include "diagrams/RunCsv.h"
#include "diagrams/RunResults.h"
#include "diagrams/SeparationChart.h"
#include "diagrams/SeriesMeta.h"
#include "diagrams/TrainColors.h"
#include "diagrams/TrainKeyList.h"
#include "editors/CaseSettingsPanel.h"
#include "editors/PassengerPanel.h"
#include "editors/ScenarioPanel.h"
#include "editors/TimetableStopsPanel.h"
#include "editors/TrainUnitSourceLinker.h"
#include "graphics/FollowCamera.h"
#include "graphics/NetworkScene.h"
#include "graphics/NetworkView.h"
#include "graphics/VisualPolish.h"
#include "graphics/items/SignalItem.h"
#include "graphics/items/StationOverlayItem.h"
#include "graphics/items/TrackLineItem.h"
#include "graphics/items/TrainBadgeItem.h"
#include "graphics/items/TrainBodyItem.h"
#include "graphics/items/TrainItemGroup.h"
#include "scene/SceneModel.h"
#include "ui_MainWindow.h"
#include "simulation/SimulationRun.h"
#include "simulation/SimulationWorker.h"
#include "util/PlaybackProfiler.h"
#include "util/TimeFormat.h"
#include "widgets/ConsoleWidget.h"
#include "widgets/ElidedLabel.h"
#include "widgets/InfoDockWidget.h"
#include "widgets/NetworkLegendWidget.h"
#include "tests/support/StderrCapture.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QColor>
#include <QCoreApplication>
#include <QDockWidget>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsItem>
#include <QHash>
#include <QHeaderView>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineF>
#include <QLineEdit>
#include <QList>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QMetaType>
#include <QMouseEvent>
#include <QObject>
#include <QPen>
#include <QPixmap>
#include <QPoint>
#include <QPointF>
#include <QPolygonF>
#include <QPointer>
#include <QPushButton>
#include <QRectF>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSize>
#include <QSlider>
#include <QStatusBar>
#include <QString>
#include <QStringList>
#include <QTabBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QTimer>
#include <QVariant>
#include <QVector>
#include <QWheelEvent>
#include <QtCharts/QAreaSeries>
#include <QtCharts/QCategoryAxis>
#include <QtCharts/QChartView>
#include <QtCharts/QLineSeries>
#include <QtCharts/QValueAxis>
#include <QtCharts/QXYSeries>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

// The seconds that the checks of the replay move on from a time to reach a time at which a train that is due has a place.
constexpr int kReplayStepSeconds = 5;

// Whether the marker of the first live snapshot of an autostarted run has been printed.
bool autostartProgressReported = false;
// Whether the view was at Fit, and the scene point in its middle, at the last live snapshot before a train was drawn,
// and whether the check of the first train at Fit has been made.
bool atFitBeforeFirstTrain = false;
QPointF centreBeforeFirstTrain;
bool firstTrainAtFitChecked = false;
// Whether the case was edited while the run went on, which the check of a discarded run needs after the window has cleared it.
bool sceneEditedDuringRun = false;
// How many runs the operational completion check has seen, and the frame on which the first one ended.
int operationalCompletions = 0;
std::shared_ptr<const GuiSimulationSnapshot> operationalFirstFrame;
// The result window and the traction curve that the first completion opens, which stay open through the rerun.
QList<QPointer<QWidget>> operationalCaseWindows;
// Whether a message box opened while the window refused a delay baseline in a run without a user.
bool baselineBoxShown = false;

// True when every head shows what the snapshot holds for it: the display code
// and failed flag of its state, or unavailable when the snapshot has none, and
// when the canvas hides exactly the ones that show nothing at their level.
bool signalHeadsShow(const QList<SignalItem*>& heads, const GuiSimulationSnapshot& snapshot) {
	std::map<std::pair<std::string, bool>, const GuiSignalState*> states;
	for (const GuiSignalState& state : snapshot.signalStates)
		states[{state.sectionId, state.reversedDirection}] = &state;
	for (const SignalItem* head : heads) {
		const auto found = states.find({head->sectionAheadId, head->reversedDirection});
		const bool known = found != states.end();
		const int code = known ? guiSignalDisplayCode(*found->second) : kGuiSignalUnavailable;
		if (head->aspectCode() != code || head->failed() != (known && found->second->failed)
			|| head->isVisible() != (head->shownMark() != SignalMark::None))
			return false;
	}
	return true;
}

// True when no head shows a failure on a section that the snapshot does not
// report as blocked. anyFailed and anyBlocked say whether either appears.
bool signalFailuresAreBlocked(const QList<SignalItem*>& heads, const GuiSimulationSnapshot& snapshot,
	bool& anyFailed, bool& anyBlocked) {
	std::set<std::string> blocked;
	for (const GuiSectionState& section : snapshot.sectionStates)
		if (section.blocked)
			blocked.insert(section.sectionId);
	anyBlocked = !blocked.empty();
	anyFailed = false;
	bool covered = true;
	for (const SignalItem* head : heads)
		if (head->failed()) {
			anyFailed = true;
			covered = covered && blocked.count(head->sectionAheadId) > 0;
		}
	return covered;
}

// State of the live signal head checks (QEGTRAIN_E2E_SIGNAL_HEADS).
struct SignalHeadsState {
	std::vector<int> pauseSteps; // QEGTRAIN_E2E_PAUSE_STEPS, ascending
	std::size_t nextPause = 0;
	bool pausing = false;
	bool failed = false;
	int renders = 0;
	int failedRenders = 0;
};

SignalHeadsState& signalHeadsState() {
	static SignalHeadsState state = [] {
		SignalHeadsState initial;
		for (const QString& step : qEnvironmentVariable("QEGTRAIN_E2E_PAUSE_STEPS").split(',', Qt::SkipEmptyParts))
			initial.pauseSteps.push_back(step.toInt());
		return initial;
	}();
	return state;
}

std::string exactNumber(double value) {
	char buffer[40];
	std::snprintf(buffer, sizeof buffer, "%.17g", value);
	return buffer;
}

std::string penText(const QPen& pen) {
	return pen.color().name(QColor::HexArgb).toStdString() + " " + exactNumber(pen.widthF()) + " "
		+ std::to_string(static_cast<int>(pen.style()));
}

// The description of a series, one field per line, without the fields that have their default.
std::string metaText(const QAbstractSeries* series) {
	const SeriesMeta meta = seriesMeta(series);
	std::string text;
	const auto add = [&text](const char* name, const QString& value) {
		if (!value.isEmpty()) text += std::string("  ") + name + "=" + value.toStdString() + "\n";
	};
	const auto flag = [&add](const char* name, bool value) { add(name, value ? QStringLiteral("true") : QString()); };
	add("trainId", meta.trainId);
	flag("planned", meta.planned);
	add("layer", meta.layer);
	if (meta.keyKind) text += "  keyKind=" + meta.keyKind->toStdString() + "\n";
	if (meta.keyPen) text += "  keyPen=" + penText(*meta.keyPen) + "\n";
	add("keyMarker", meta.keyMarker);
	flag("keyUpright", meta.keyUpright);
	flag("ownColour", meta.ownColour);
	add("inspectionPoints", meta.inspectionPoints.join('|'));
	add("inspectionTitle", meta.inspectionTitle);
	add("inspectionInterval", meta.inspectionInterval);
	flag("inspectionFilled", meta.inspectionFilled);
	return text;
}

std::string pointsText(const QList<QPointF>& points) {
	std::string text;
	for (const QPointF& point : points)
		text += exactNumber(point.x()) + "," + exactNumber(point.y()) + "\n";
	return text;
}

// The chart of a result window as exact text: its axes, then every series with its name, description, pen and points.
// Two builds of one diagram can be compared byte by byte.
std::string chartDump(const DiagramWindow& window) {
	std::string text = "window " + window.windowTitle().toStdString() + "\n";
	const auto* view = window.findChild<QChartView*>();
	if (!view || !view->chart())
		return text + "no chart\n";
	const QChart* chart = view->chart();
	text += "title " + chart->title().toStdString() + "\n";
	for (const QAbstractAxis* axis : chart->axes()) {
		text += "axis " + std::to_string(static_cast<int>(axis->orientation())) + " " + std::to_string(static_cast<int>(axis->type()))
			+ " " + axis->titleText().toStdString() + (axis->isReverse() ? " reversed" : "");
		if (const auto* value = qobject_cast<const QValueAxis*>(axis))
			text += " " + exactNumber(value->min()) + " " + exactNumber(value->max());
		text += "\n";
	}
	for (const QAbstractSeries* series : chart->series()) {
		text += "series " + std::to_string(static_cast<int>(series->type())) + " " + series->name().toStdString()
			+ (series->isVisible() ? "" : " hidden") + "\n";
		text += metaText(series);
		if (const auto* line = qobject_cast<const QXYSeries*>(series)) {
			text += "  pen " + penText(line->pen()) + "\n" + pointsText(line->points());
		} else if (const auto* area = qobject_cast<const QAreaSeries*>(series)) {
			text += "  pen " + penText(area->pen()) + " fill " + area->brush().color().name(QColor::HexArgb).toStdString() + "\n";
			if (area->upperSeries())
				text += "  upper\n" + pointsText(area->upperSeries()->points());
			if (area->lowerSeries())
				text += "  lower\n" + pointsText(area->lowerSeries()->points());
		}
	}
	return text;
}

bool writeFile(const QString& path, const std::string& content) {
	QFile out(path);
	return out.open(QIODevice::WriteOnly) && out.write(content.data(), static_cast<qint64>(content.size())) == static_cast<qint64>(content.size());
}

// The result window that the main window opened last.
DiagramWindow* newestWindow(const MainWindow& w) {
	const auto windows = w.findChildren<DiagramWindow*>();
	return windows.isEmpty() ? nullptr : windows.last();
}

// An area series does not own its two lines. Without a parent they outlive the chart.
bool areaLinesOwned(const DiagramWindow& window) {
	const auto* view = window.findChild<QChartView*>();
	if (!view || !view->chart())
		return true;
	for (const QAbstractSeries* series : view->chart()->series())
		if (const auto* area = qobject_cast<const QAreaSeries*>(series))
			for (const QLineSeries* line : {area->upperSeries(), area->lowerSeries()})
				if (line && !line->parent()) {
					std::fprintf(stderr, "E2E_AREA_LINES_UNOWNED: %s\n", window.windowTitle().toStdString().c_str());
					return false;
				}
	return true;
}

// The Trains list of a result window knows the service of each train of the run, `services` by train id, and groups more
// than six trains in six services or fewer.
bool trainServicesShown(DiagramWindow* window, const QHash<QString, QString>& services) {
	auto* list = window ? window->findChild<TrainKeyList*>() : nullptr;
	if (!list)
		return false;
	bool ok = true;
	QSet<QString> shared;
	for (const QString& id : list->trainIds()) {
		shared.insert(services.value(id, id));
		if (list->serviceOf(id) != services.value(id, id)) {
			std::fprintf(stderr, "E2E_TRAINS_SERVICE_FAIL %s: the Trains list has service %s for %s\n", qPrintable(window->windowTitle()),
				qPrintable(list->serviceOf(id)), qPrintable(id));
			ok = false;
		}
	}
	if (list->isGrouped() != (list->trainIds().size() > 6 && shared.size() <= 6)) {
		std::fprintf(stderr, "E2E_TRAINS_SERVICE_FAIL %s: %lld trains in %lld services, grouped %d\n", qPrintable(window->windowTitle()),
			static_cast<long long>(list->trainIds().size()), static_cast<long long>(shared.size()), list->isGrouped() ? 1 : 0);
		ok = false;
	}
	return ok;
}

// Writes the dump of the chart of a result window.
bool exportChart(DiagramWindow* window, const QString& dir, const QString& name) {
	if (!window)
		return false;
	QApplication::processEvents();
	return writeFile(dir + "/" + name + "_series.txt", chartDump(*window));
}

// Writes what a result window shows and exports: the dump of its chart and the CSV for all trains, for the first train
// and for none, as the train filter sets them.
bool exportWindow(DiagramWindow* window, const QString& dir, const QString& name,
	const std::function<bool(const QString&, const std::string&)>& dump) {
	auto* list = window ? window->findChild<TrainKeyList*>() : nullptr;
	if (!list)
		return false;
	bool ok = exportChart(window, dir, name);
	ok &= dump(name + "_window_all.csv", window->csvContent());
	const QStringList ids = list->trainIds();
	for (int row = 1; row < ids.size(); ++row)
		list->setTrainVisible(ids[row], false);
	ok &= dump(name + "_window_one.csv", window->csvContent());
	if (!ids.isEmpty())
		list->setTrainVisible(ids.first(), false);
	ok &= dump(name + "_window_none.csv", window->csvContent());
	return ok;
}

// Exports the picture of a result window that the main window opened to `path`, in a folder that does not exist. The
// window has the prompts of the main window, which a scripted run suppresses: the failure is written to stderr as
// QEGTRAIN_DIALOG_SUPPRESSED: and no message box opens. A box that opens is closed and fails the check. Windows has no
// capture of stderr, so there only the box is checked.
bool exportFailureSuppressed(DiagramWindow* window, const QString& path) {
	QPushButton* png = nullptr;
	for (QPushButton* button : window ? window->findChildren<QPushButton*>() : QList<QPushButton*>())
		if (button->text() == QLatin1String("PNG..."))
			png = button;
	if (!png) {
		std::fprintf(stderr, "E2E_SUPPRESSED_EXPORT_FAIL: the window has no PNG... button\n");
		return false;
	}
	QStringList boxes;
	bool answered = false;
	QTimer timer;
	QObject::connect(&timer, &QTimer::timeout, [&boxes, &answered, &path] {
		if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
			boxes << box->text();
			box->accept();
			return;
		}
		for (QWidget* widget : QApplication::topLevelWidgets())
			if (auto* dialog = qobject_cast<QFileDialog*>(widget); dialog && dialog->isVisible()) {
				auto* name = dialog->findChild<QLineEdit*>(QStringLiteral("fileNameEdit"));
				if (answered || !name) {
					dialog->reject();
					continue;
				}
				answered = true;
				// The whole path in the name field, which also takes a folder that does not exist.
				name->setText(path);
				// Through QDialog, as QFileDialog::accept is protected.
				static_cast<QDialog*>(dialog)->accept();
			}
	});
	// The file dialog of Qt on every platform, so that the timer can answer it.
	const bool nativeDialogsOff = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
	const QTemporaryDir folder;
	QString written;
	{
		StderrCapture capture(folder.filePath(QStringLiteral("stderr.txt")));
		timer.start(0);
		png->click();
		timer.stop();
		written = capture.text();
	}
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogsOff);
	// What went to stderr meanwhile stays in the log of the run.
	std::fputs(written.toLocal8Bit().constData(), stderr);
	bool ok = answered && boxes.isEmpty() && !QFileInfo::exists(path);
#if !defined(_WIN32)
	ok = ok && written.contains(QStringLiteral("QEGTRAIN_DIALOG_SUPPRESSED: Export failed: Could not save the image to:\n"));
#endif
	if (ok)
		std::fprintf(stdout, "E2E_SUPPRESSED_EXPORT_OK\n");
	else
		std::fprintf(stderr, "E2E_SUPPRESSED_EXPORT_FAIL: answered %d, boxes [%s]\n", answered ? 1 : 0,
			qPrintable(boxes.join(QStringLiteral(" | "))));
	return ok;
}

} // namespace

void MainWindowTestAccess::connectRunSignals(MainWindow& w) {
	QObject::connect(w.m_runResultsPanel.get(), &RunResultsDock::refreshed, &w, [&w] { runResultsRefreshed(w); });
	QObject::connect(w.m_runController, &RunController::runSettled, &w, [&w] { runSettled(w); });
#ifdef EGTRAIN_ISOLATED_TELEMETRY_SMOKE
	if (qEnvironmentVariableIsSet("QEGTRAIN_E2E_TELEMETRY_SMOKE"))
		QObject::connect(w.m_runController, &RunController::workerReady, &w, [&w] { telemetryRunStarting(w); });
#endif
}

// Starts the run of the case when the startup has finished (afterStartup) when QEGTRAIN_AUTOSTART is set, unless the playback
// profiler starts it. A run with QEGTRAIN_E2E_PAUSE_STEPS goes at almost full speed.
void MainWindowTestAccess::autostart(MainWindow& w) {
	if (qEnvironmentVariableIsSet("QEGTRAIN_AUTOSTART") && !PlaybackProfiler::enabled()) {
#ifdef EGTRAIN_ISOLATED_TELEMETRY_SMOKE
		if (!qEnvironmentVariableIsSet("QEGTRAIN_E2E_TELEMETRY_SMOKE"))
#endif
			QTimer::singleShot(0, w.m_runController, &RunController::runCurrent);
	}
	// At full speed a short run can end before a pause of the signal head check takes effect.
	if (qEnvironmentVariableIsSet("QEGTRAIN_E2E_PAUSE_STEPS"))
		w.m_speedSlider->setValue(kMaxStepDelayMs - 2);
}

// QEGTRAIN_E2E_OPERATIONAL_DISCARD edits and saves the case while the run goes on, so that its results are discarded. The first live
// snapshot of an autostarted run prints a marker, and QEGTRAIN_E2E_CLOSE_DURING_RUN closes the window then. Until a train
// is drawn, each snapshot keeps the middle of the view and whether it is at Fit for snapshotDrawn.
void MainWindowTestAccess::snapshotDelivered(MainWindow& w) {
	if (!firstTrainAtFitChecked && w.m_presenter->runTrains().isEmpty()) {
		atFitBeforeFirstTrain = w.networkView->atFit();
		centreBeforeFirstTrain = w.networkView->mapToScene(w.networkView->viewport()->rect().center());
	}
	if (qEnvironmentVariableIsSet("QEGTRAIN_E2E_OPERATIONAL_DISCARD")
		&& !w.m_runController->m_sceneChangedDuringRun && caseSettingsPanel(w)->descriptionEdit()) {
		caseSettingsPanel(w)->descriptionEdit()->setText(QStringLiteral("discarded operational run"));
		w.commitCaseSettings();
		sceneEditedDuringRun = w.m_runController->m_sceneChangedDuringRun;
		w.sceneSaved();
	}
	if (!autostartProgressReported && qEnvironmentVariableIsSet("QEGTRAIN_AUTOSTART")) {
		// fprintf so the marker reaches the real stdout; std::cout is captured
		// by the console pane once the window exists
		std::fprintf(stdout, "E2E_GUI_AUTOSTART_RUNNING timestep=%d\n", w.m_snapshot->timestep);
		std::fflush(stdout);
		autostartProgressReported = true;
		if (qEnvironmentVariableIsSet("QEGTRAIN_E2E_CLOSE_DURING_RUN")) {
			// The close request returns with the run still stopping and the window open.
			// The window closes by itself when the worker has finished.
			QTimer::singleShot(0, &w, [&w]() {
				w.close();
				const bool deferred = w.m_runController->m_worker && w.isVisible()
					&& w.statusBar()->currentMessage() == QStringLiteral("Stopping simulation...");
				std::fprintf(stdout, "E2E_CLOSE_DURING_RUN deferred=%d\n", deferred ? 1 : 0);
				std::fflush(stdout);
			});
		}
	}
}

// An autostarted run without a scenario that is at Fit when its first train is drawn keeps the middle of the view where it
// was: the snapshot that draws the first train prints E2E_FIT_FIRST_TRAIN_OK, or prints the distance and exits with 2.
// Then the signal heads are checked.
void MainWindowTestAccess::snapshotDrawn(MainWindow& w) {
	if (!firstTrainAtFitChecked && !w.m_presenter->runTrains().isEmpty()) {
		firstTrainAtFitChecked = true;
		if (atFitBeforeFirstTrain && !scenarioStarted && qEnvironmentVariableIsSet("QEGTRAIN_AUTOSTART")
			&& !PlaybackProfiler::enabled()) {
			const QPointF centre = w.networkView->mapToScene(w.networkView->viewport()->rect().center());
			const qreal moved = QLineF(centreBeforeFirstTrain, centre).length() * qAbs(w.networkView->transform().m11());
			if (moved > 0.5) {
				std::fprintf(stderr, "E2E_FIT_FIRST_TRAIN_FAIL: the first train moved the view at Fit by %.1f px\n", moved);
				QCoreApplication::exit(2);
				return;
			}
			std::fprintf(stdout, "E2E_FIT_FIRST_TRAIN_OK\n");
			std::fflush(stdout);
		}
	}
	checkSignalHeads(w);
}

// Live check of the signal heads (QEGTRAIN_E2E_SIGNAL_HEADS). After every
// render the heads show the snapshot they were drawn from, and a failed head
// stands on a blocked section. At the steps of QEGTRAIN_E2E_PAUSE_STEPS the run
// is paused: the canvas must then stand on the last snapshot that was delivered.
void MainWindowTestAccess::checkSignalHeads(MainWindow& w) {
	static const bool enabled = qEnvironmentVariableIsSet("QEGTRAIN_E2E_SIGNAL_HEADS");
	SignalHeadsState& state = signalHeadsState();
	if (!enabled || state.failed || !w.m_snapshot)
		return;
	const auto fail = [&state](const QString& why) {
		state.failed = true;
		std::fprintf(stderr, "E2E_SIGNAL_HEADS_FAIL: %s\n", qPrintable(why));
		QCoreApplication::exit(2);
	};
	if (!signalHeadsShow(w.m_presenter->runSignals(), *w.m_snapshot))
		return fail(QStringLiteral("heads do not show the snapshot of step %1").arg(w.m_snapshot->timestep));
	bool anyFailed = false;
	bool anyBlocked = false;
	if (!signalFailuresAreBlocked(w.m_presenter->runSignals(), *w.m_snapshot, anyFailed, anyBlocked))
		return fail(QStringLiteral("a failed head stands on a section that is not blocked at step %1").arg(w.m_snapshot->timestep));
	++state.renders;
	state.failedRenders += anyFailed ? 1 : 0;
	if (state.pausing || state.nextPause >= state.pauseSteps.size()
		|| w.m_snapshot->timestep < state.pauseSteps[state.nextPause])
		return;
	state.pausing = true;
	w.ui->actionSimulationPause->trigger();
	QTimer::singleShot(300, &w, [&w, fail]() {
		SignalHeadsState& pause = signalHeadsState();
		const int requested = pause.pauseSteps[pause.nextPause];
		if (!w.m_snapshot || !w.m_lastRenderedSnapshot || w.m_lastRenderedSnapshot != w.m_snapshot
			|| !signalHeadsShow(w.m_presenter->runSignals(), *w.m_snapshot))
			return fail(QStringLiteral("paused after step %1: the canvas shows step %2, the last delivered snapshot is step %3")
					.arg(requested)
					.arg(w.m_lastRenderedSnapshot ? w.m_lastRenderedSnapshot->timestep : -1)
					.arg(w.m_snapshot ? w.m_snapshot->timestep : -1));
		++pause.nextPause;
		pause.pausing = false;
		w.ui->actionSimulationPause->trigger();
	});
}

// An autostarted run prints the size of its Run Results table.
void MainWindowTestAccess::runResultsRefreshed(MainWindow& w) {
	if (qEnvironmentVariableIsSet("QEGTRAIN_AUTOSTART")) {
		std::fprintf(stdout, "\nE2E_GUI_RUN_RESULTS rows=%d trains=%d dock_visible=%d output_dir=%s\n",
			w.m_runResultsPanel->table()->rowCount(), static_cast<int>(w.m_runController->m_completedRun->results.trains.size()),
			w.m_runResultsPanel->dock()->isVisible() ? 1 : 0, initial_variables.OutputMainFolder.c_str());
		std::fflush(stdout);
	}
}

// QEGTRAIN_E2E_ROUTE_DIAGRAM writes the CSV of each route diagram for all trains and for the first one.
void MainWindowTestAccess::routeDiagramBuilt(const std::function<std::string(const QStringList&)>& csv,
	const QStringList& trainIds, bool timetable) {
	if (!qEnvironmentVariableIsSet("QEGTRAIN_E2E_ROUTE_DIAGRAM"))
		return;
	const QString dir = qEnvironmentVariable("QEGTRAIN_E2E_ROUTE_DIAGRAM");
	const QString basename = timetable ? "timetable_graph" : "train_path_graph";
	for (const auto& selection : {std::pair<QString, QStringList>{"all", trainIds},
			 std::pair<QString, QStringList>{"first", QStringList{trainIds.first()}}}) {
		QFile out(dir + "/" + basename + "_" + selection.first + ".csv");
		if (out.open(QIODevice::WriteOnly)) out.write(QByteArray::fromStdString(csv(selection.second)));
	}
}

// QEGTRAIN_E2E_ROUTE_DIAGRAM saves the route diagrams as pictures and QEGTRAIN_E2E_EXPORT_DIR writes every CSV export of the
// run. Both end the run and the process.
bool MainWindowTestAccess::runFinished(MainWindow& w) {
	if (qEnvironmentVariableIsSet("QEGTRAIN_E2E_ROUTE_DIAGRAM")) {
		bool ok = w.m_runController->resultsAvailable() && !w.m_runController->m_completedRun->trains.empty();
		if (ok) {
			const int reference = w.m_runController->m_completedRun->trains.front().routeIndex;
			w.buildRouteDiagram(w.m_runController->m_completedRun, false, reference);
			w.buildRouteDiagram(w.m_runController->m_completedRun, true, reference);
			QApplication::processEvents();
			const auto windows = w.findChildren<DiagramWindow*>();
			ok = windows.size() == 2;
			// The distance axis spans the reference route exactly, and the header names the route after the run.
			const auto diagram = routeDiagramData(*w.m_runController->m_completedRun, false, reference);
			ok &= diagram.has_value();
			const double origin = diagram ? diagram->referencePath.nodes.front().positionKm : 0.0;
			const double end = diagram ? diagram->referencePath.nodes.back().positionKm : 0.0;
			const double low = std::min(origin, end), high = std::max(low + 0.02, std::max(origin, end));
			const QString route = QStringLiteral(" \u00b7 ") + QString::fromStdString(diagram ? diagram->referencePath.id : std::string());
			const QHash<QString, QString> services = trainServicesForRun(w.m_runController->m_completedRun->results);
			for (DiagramWindow* window : windows) {
				ok &= trainServicesShown(window, services);
				auto* view = window->findChild<QChartView*>();
				const auto axes = view ? view->chart()->axes(Qt::Vertical) : QList<QAbstractAxis*>();
				auto* clock = axes.isEmpty() ? nullptr : qobject_cast<QCategoryAxis*>(axes.first());
				// The run start has a tick of its own, which reads HH:MM on a whole minute of an axis in minutes.
				const QString start = QString::fromStdString(formatSimTime(0, w.m_runController->m_startOffsetSeconds));
				bool startTick = false;
				for (const QString& label : clock ? clock->categoriesLabels() : QStringList())
					startTick = startTick || (clock->endValue(label) == 0 && (label == start || label == start.left(5)));
				ok &= clock && clock->isReverse() && clock->min() == 0 && clock->titleText() == QStringLiteral("Time (hh:mm)") && startTick;
				ok &= view && !view->chart()->axes(Qt::Horizontal).isEmpty();
				const QValueAxis* distance = nullptr;
				for (QAbstractAxis* axis : view ? view->chart()->axes(Qt::Horizontal) : QList<QAbstractAxis*>())
					if (axis->alignment() == Qt::AlignBottom) distance = qobject_cast<QValueAxis*>(axis);
				ok &= distance && distance->titleText() == QStringLiteral("Distance (km)") && distance->min() == low && distance->max() == high;
				// The station names above the plot say what that axis is, so it has no title.
				for (QAbstractAxis* axis : view ? view->chart()->axes(Qt::Horizontal) : QList<QAbstractAxis*>())
					if (axis->alignment() == Qt::AlignTop && !axis->titleText().isEmpty()) {
						std::fprintf(stderr, "E2E_ROUTE_DIAGRAM_STATION_TITLE %s\n", axis->titleText().toStdString().c_str());
						ok = false;
					}
				const auto* context = window->findChild<QLabel*>(QStringLiteral("diagramContext"));
				ok &= context && (context->text().endsWith(route) || context->text().endsWith(route + QStringLiteral(", right to left")));
				if (!ok)
					std::fprintf(stderr, "E2E_ROUTE_DIAGRAM_AXES %s: %s %s %g to %g, route %g to %g, context %s\n",
						window->windowTitle().toStdString().c_str(), clock ? clock->titleText().toStdString().c_str() : "no clock",
						distance ? distance->titleText().toStdString().c_str() : "no distance axis", distance ? distance->min() : 0.0,
						distance ? distance->max() : 0.0, low, high, context ? context->text().toStdString().c_str() : "none");
				if (view) {
					for (auto* abstractSeries : view->chart()->series()) {
						auto* line = qobject_cast<QLineSeries*>(abstractSeries);
						if (line && ((window->windowTitle().startsWith("Timetable") && !line->name().contains("dwell")) || line->count() == 1))
							ok &= line->pointsVisible();
					}
					// A line is planned as its data says, not by the name of its train. The timetable graph of a case with
					// planned times has planned lines; a case without any, such as Netherlands, has none.
					const bool timetable = window->windowTitle().startsWith("Timetable");
					const auto shown = routeDiagramData(*w.m_runController->m_completedRun, timetable, reference);
					long long plannedLines = 0, plannedSeries = 0;
					for (const QAbstractSeries* series : view->chart()->series())
						plannedLines += seriesMeta(series).planned ? 1 : 0;
					for (const RouteDiagramSeries& series : shown ? shown->series : std::vector<RouteDiagramSeries>())
						plannedSeries += series.planned ? 1 : 0;
					const auto& sceneServices = w.m_document->model().services;
					const bool plannedTimes = std::any_of(sceneServices.begin(), sceneServices.end(), [](const SceneService& service) {
						return std::any_of(service.stops.begin(), service.stops.end(),
							[](const SceneStop& stop) { return stop.hasPlannedArrival || stop.hasPlannedDeparture; });
					});
					if (plannedLines != plannedSeries || (timetable && plannedTimes && plannedSeries == 0)) {
						std::fprintf(stderr, "E2E_ROUTE_DIAGRAM_PLANNED %s: %lld planned lines for %lld planned series\n",
							window->windowTitle().toStdString().c_str(), plannedLines, plannedSeries);
						ok = false;
					}
					const QString file = qEnvironmentVariable("QEGTRAIN_E2E_ROUTE_DIAGRAM") + "/"
						+ (window->windowTitle().startsWith("Timetable") ? "timetable_graph" : "train_path_graph") + ".png";
					ok &= view->grab().save(file);
				}
			}
			// Each route that trains run on is the reference once: the dump of the chart and the CSV for all trains.
			const QString dir = qEnvironmentVariable("QEGTRAIN_E2E_ROUTE_DIAGRAM");
			for (const auto& used : usedRouteReferencesFrom(*w.m_runController->m_completedRun)) {
				for (const bool timetable : {false, true}) {
					w.buildRouteDiagram(w.m_runController->m_completedRun, timetable, used.first);
					DiagramWindow* window = newestWindow(w);
					const QString name = QString("%1_route%2").arg(timetable ? "timetable_graph" : "train_path_graph").arg(used.first);
					ok &= exportChart(window, dir, name);
					ok &= window && writeFile(dir + "/" + name + ".csv", window->csvContent());
					if (window)
						window->close();
				}
			}
			const QVector<RouteReferenceChoice> choices =
				buildRouteReferenceChoices(w.m_document->mutableModel(), usedRouteReferencesFrom(*w.m_runController->m_completedRun));
			for (const RouteReferenceChoice& choice : choices)
				std::fprintf(stdout, "E2E_ROUTE_CHOICE %s\n", choice.label.toStdString().c_str());
			RouteReferenceDialog chooser(choices, "train paths", &w);
			ok &= !choices.isEmpty() && chooser.grab().save(qEnvironmentVariable("QEGTRAIN_E2E_ROUTE_DIAGRAM") + "/route_reference_chooser.png");
		}
		std::fprintf(ok ? stdout : stderr, ok ? "E2E_ROUTE_DIAGRAM_OK\n" : "E2E_ROUTE_DIAGRAM_FAIL\n");
		std::fflush(ok ? stdout : stderr);
		w.m_runController->clearSimulationWorker(false);
		QCoreApplication::exit(ok ? 0 : 2);
		return true;
	}
	// verification hook: write every CSV export from the completed run, then exit
	if (qEnvironmentVariableIsSet("QEGTRAIN_E2E_EXPORT_DIR")) {
		const QString dir = qEnvironmentVariable("QEGTRAIN_E2E_EXPORT_DIR");
		// Skip an export with no rows, matching the interactive "nothing to export".
		const auto dump = [&dir, &w](const QString& file, const std::string& content) {
			if (content.empty())
				return true;
			const QString path = dir + "/" + file;
			if (writeRunArtifactWithProvenance(path.toStdString(), "csv", content, w.m_runController->m_completedRun->provenance)
					.empty())
				return true;
			std::fprintf(stderr, "E2E_PROVENANCE_EXPORT_WARNING: %s\n", path.toStdString().c_str());
			return false;
		};
		bool ok = w.m_runController->resultsAvailable();
		if (ok) {
			const QStringList ids = trainIdsFrom(*w.m_runController->m_completedRun);
			const QHash<QString, QString> services = trainServicesForRun(w.m_runController->m_completedRun->results);
			ok &= dump("trajectory.csv", trajectoryCsvFrom(*w.m_runController->m_completedRun, ids));
			ok &= dump("timetable.csv", timetableCsvFrom(*w.m_runController->m_completedRun, ids));
			w.showBlockingTimeDiagram();
			const auto windows = w.findChildren<DiagramWindow*>();
			auto* blocking = windows.isEmpty() ? nullptr : windows.last();
			auto* list = blocking ? blocking->findChild<TrainKeyList*>() : nullptr;
			// A scene with no routed train has no blocking-time window and nothing to export. blocking_time.csv is what
			// the CSV... button of the window writes while it shows every train.
			const auto diagram = blockingTimeDiagramData(*w.m_runController->m_completedRun,
				defaultBlockingTimeScopeFrom(*w.m_runController->m_completedRun));
			if (diagram)
				ok &= blocking && list && !blocking->csvContent().empty();
			ok &= dump("blocking_time.csv", blocking && list ? blocking->csvContent() : std::string());
			if (blocking && list) {
				ok &= trainServicesShown(blocking, services);
				ok &= areaLinesOwned(*blocking);
				ok &= exportChart(blocking, dir, "blocking_time");
				ok &= blocking->grab().save(dir + "/blocking_time_window_all.png");
				ok &= dump("blocking_time_window_all.csv", blocking->csvContent());
				const QStringList blockingIds = list->trainIds();
				for (int row = 1; row < blockingIds.size(); ++row) list->setTrainVisible(blockingIds[row], false);
				ok &= dump("blocking_time_window_one.csv", blocking->csvContent());
				if (!blockingIds.isEmpty()) list->setTrainVisible(blockingIds.first(), false);
				ok &= dump("blocking_time_window_none.csv", blocking->csvContent());
				QApplication::processEvents();
				ok &= blocking->grab().save(dir + "/blocking_time_window_none.png");
				const auto* view = blocking->findChild<QChartView*>();
				const QObject* strip = view ? view->chart()->findChild<QObject*>("blockSectionOverlay") : nullptr;
				ok &= strip != nullptr;
				// The position axis spans the sections of the scope exactly and reads round positions.
				const auto range = diagram ? blockSectionAxisRange(diagram->extents, diagram->referencePath) : std::make_pair(0.0, 0.0);
				const auto horizontal = view ? view->chart()->axes(Qt::Horizontal) : QList<QAbstractAxis*>();
				const auto* position = horizontal.isEmpty() ? nullptr : qobject_cast<QCategoryAxis*>(horizontal.first());
				// The strip marks the sections that hold a station of the reference route.
				const int stations = strip ? strip->property("stationSections").toInt() : 0;
				const bool positionOk = position && position->titleText() == QStringLiteral("Position (km)") && position->count() >= 2
					&& position->min() == range.first && position->max() == range.second && stations > 0;
				ok &= positionOk;
				std::fprintf(positionOk ? stdout : stderr,
					"E2E_BLOCKING_AXIS %s %g to %g, sections %g to %g, %d labels, strip %d cells, %d station sections\n",
					position ? position->titleText().toStdString().c_str() : "no position axis", position ? position->min() : 0.0,
					position ? position->max() : 0.0, range.first, range.second, position ? position->count() : 0,
					strip ? strip->property("sectionCount").toInt() : 0, stations);
				ok &= list->visibleTrainIds().isEmpty();
				for (const QString& id : list->trainIds()) ok &= !id.startsWith("Key:");
				blocking->close();
			}
			w.showDelayDiagram();
			DiagramWindow* delay = newestWindow(w);
			ok &= trainServicesShown(delay, services);
			// An export of a result window that fails does not stop the run with a message box.
			ok &= exportFailureSuppressed(delay, dir + "/missing/delay_diagram.png");
			ok &= exportWindow(delay, dir, "delay_diagram", dump);
			if (delay)
				delay->close();
			// The Calls tab of the delay analysis. A run with no timetable row has nothing to export.
			DelayAnalysisWindow* analysis = w.m_runController->openDelayAnalysis();
			ok &= analysis != nullptr;
			if (analysis) {
				if (!w.m_runController->m_completedRun->timetable.empty())
					ok &= analysis->exportCsvTo(dir + "/delay_analysis.csv");
				analysis->close();
			}
			// The four per-train diagrams share one export, so the CSV of the first stands for all.
			const char* const perTrainNames[] = {"speed_distance", "speed_time", "time_distance", "effort_distance"};
			for (int mode = 0; mode < 4; ++mode) {
				w.buildPerTrainDiagram(mode);
				DiagramWindow* perTrain = newestWindow(w);
				ok &= trainServicesShown(perTrain, services);
				ok &= mode == 0 ? exportWindow(perTrain, dir, perTrainNames[mode], dump)
								: exportChart(perTrain, dir, perTrainNames[mode]);
				if (perTrain)
					perTrain->close();
			}
			// Train separation opens in a run with a train that followed another one at level 3 or 4. In any other run it opens no
			// window, and the status bar says why.
			const CompletedRunData& completed = *w.m_runController->m_completedRun;
			const DiagramWindow* const newestBefore = newestWindow(w);
			w.m_resultViews->showTrainSeparationDiagram();
			DiagramWindow* const separation = newestWindow(w);
			if (separationTrains(completed).empty()) {
				ok &= separation == newestBefore
					&& w.statusBar()->currentMessage()
						== (completed.settings.movingBlock ? QStringLiteral("No train followed another train at ETCS Level 3 or virtual coupling in this run")
														   : QStringLiteral("This case has no section at ETCS Level 3 or virtual coupling"));
			} else {
				auto* parts = separation ? separation->findChild<QCheckBox*>("separationParts") : nullptr;
				ok &= separation != newestBefore && parts != nullptr && trainServicesShown(separation, services);
				ok &= exportWindow(separation, dir, "train_separation", dump);
				if (parts) {
					parts->click();
					ok &= areaLinesOwned(*separation);
					separation->close();
				}
			}
			ok &= dump("run_summary.csv", buildRunSummaryCsv(w.m_runController->m_completedRun->results));
			const std::string capacityCsv = capacityCsvFrom(*w.m_runController->m_completedRun, firstCapacityScopeWithPairFrom(*w.m_runController->m_completedRun));
			if (capacityCsv.empty()) {
				std::fprintf(stdout, "E2E_CAPACITY_EXPORT_UNAVAILABLE\n");
			} else {
				ok &= dump("capacity_analysis.csv", capacityCsv);
			}
			// The options of the area window with all its defaults: the first route, its whole block range and every train.
			const AreaCapacityScope areaScope = AreaCapacityScopeDialog(*w.m_runController->m_completedRun).scope();
			const std::string areaCsv = areaCapacityCsv(analyzeAreaCapacity(areaCapacityInputFrom(*w.m_runController->m_completedRun, areaScope)),
				areaCapacityLabel(*w.m_runController->m_completedRun, areaScope));
			if (areaCsv.empty()) {
				std::fprintf(stdout, "E2E_AREA_CAPACITY_EXPORT_UNAVAILABLE\n");
			} else {
				ok &= dump("area_capacity.csv", areaCsv);
			}
		}
		std::fprintf(ok ? stdout : stderr, ok ? "E2E_CSV_EXPORT_OK\n" : "E2E_CSV_EXPORT_FAIL\n");
		std::fflush(stdout);
		std::fflush(stderr);
		w.m_runController->clearSimulationWorker(false);
		w.refreshInfrastructurePanel();
		w.refreshIncidentPanel();
		trainUnitSourceLinker(w)->processChanges();
		QCoreApplication::exit(ok ? 0 : 2);
		return true;
	}
	return false;
}

// The checks that follow the end of a run: the signal heads against the replay (QEGTRAIN_E2E_SIGNAL_HEADS), the legend and the
// editors after a discarded run (QEGTRAIN_E2E_OPERATIONAL_DISCARD), the replay row of a whole run
// (QEGTRAIN_E2E_REPLAY_WHOLE_RUN) and the completion with its rerun (QEGTRAIN_E2E_OPERATIONAL_COMPLETION).
void MainWindowTestAccess::runSettled(MainWindow& w) {
	if (w.m_runController->resultsAvailable() && !w.m_completedReplay.empty() && qEnvironmentVariableIsSet("QEGTRAIN_E2E_SIGNAL_HEADS"))
		QTimer::singleShot(0, &w, [&w] { runReplaySignals(w); });

	if (qEnvironmentVariableIsSet("QEGTRAIN_E2E_OPERATIONAL_DISCARD")) {
		const QStringList labels = w.m_networkLegendWidget ? w.m_networkLegendWidget->entryLabels() : QStringList();
		const bool preview = sceneEditedDuringRun && w.m_runController->state() == RunController::RunState::Failed
			&& w.m_completedReplay.empty() && !w.m_replayBar->isVisible()
			&& w.m_showingTrackPreview && !w.m_runController->m_worker && !w.m_runController->resultsAvailable()
			&& labels.contains(QStringLiteral("Local track"))
			&& labels.contains(QStringLiteral("Track 200+ km/h"))
			&& !labels.contains(QStringLiteral("Permissive signalling"))
			&& !labels.contains(QStringLiteral("Occupied section"));
		// The edit and the save showed these editors during the run, when they could not be used.
		bool editable = timetableStopsPanel(w)->addButton()->isEnabled();
		for (const char* const name :
			{"addServiceButton", "serviceConnectionAddButton", "transferConnectionAddButton", "passengerAddButton", "demandAddButton"}) {
			const auto* button = w.findChild<QPushButton*>(QLatin1String(name));
			editable = editable && button && button->isEnabled();
		}
		if (preview && editable)
			std::fprintf(stdout, "E2E_OPERATIONAL_DISCARD_OK\n");
		else
			std::fprintf(stderr, "E2E_OPERATIONAL_DISCARD_FAIL: %s\n", preview ? "editors" : "preview legend");
		std::fflush(stdout);
		QCoreApplication::exit(preview && editable ? 0 : 2);
		return;
	}

	if (qEnvironmentVariableIsSet("QEGTRAIN_E2E_REPLAY_WHOLE_RUN")) {
		// A scene run to its end is replayed from 0 s however large it is.
		QString problem = QStringLiteral("the run left no replay");
		const bool whole = !w.m_completedReplay.empty() && w.m_replayBar->isVisible() && checkReplayWholeRun(w, w.m_completedReplay.lastTime() / 2, problem);
		if (whole)
			std::fprintf(stdout, "E2E_REPLAY_WHOLE_RUN_OK seconds=%d last=%d bytes=%zu shared=%zu budget=%zu intervals=%zu\n",
				w.m_completedReplay.lastTime() - w.m_completedReplay.firstTime() + 1, w.m_completedReplay.lastTime(), w.m_completedReplay.payloadBytes(),
				w.m_completedReplay.sharedBytes(), w.m_completedReplay.budgetBytes(), w.m_completedReplay.intervalCount());
		else
			std::fprintf(stderr, "E2E_REPLAY_WHOLE_RUN_FAIL: %s\n", qPrintable(problem));
		std::fflush(whole ? stdout : stderr);
		QCoreApplication::exit(whole ? 0 : 2);
		return;
	}

	if (qEnvironmentVariableIsSet("QEGTRAIN_E2E_OPERATIONAL_COMPLETION"))
		checkOperationalCompletion(w);
}

// Checks the window after a completed run: the table of results, the cleanup of the canvas, the replay row, the frames of the
// replay against the graphics, Follow in the replay, the inspected train, station and signal, and the passenger layer. The
// first completion reruns the case. The second changes the scenario and then opens the case again, each of which must leave
// no graphics of the run.
void MainWindowTestAccess::checkOperationalCompletion(MainWindow& w) {
	// The time headers keep their names. The energy headers are short with the full name as their tooltip.
	const QStringList headers{"Start time (hh:mm:ss)", "End time (hh:mm:ss)", "Travel time (h:mm:ss)", "Energy (kWh)", "Energy with regen (kWh)",
		"Substation (kWh)", "Substation with regen (kWh)"};
	const QStringList energyNames{"Energy consumed (kWh)", "Energy consumed with regenerative braking (kWh)", "Substation request (kWh)",
		"Substation request with regenerative braking (kWh)"};
	for (int i = 0; i < headers.size(); ++i) {
		const auto* header = w.m_runResultsPanel->table() ? w.m_runResultsPanel->table()->horizontalHeaderItem(4 + i) : nullptr;
		if (!header || header->text() != headers[i] || (i >= 3 && header->toolTip() != energyNames[i - 3])) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: run results header %d\n", 4 + i);
			QCoreApplication::exit(2);
			return;
		}
	}
	// Names are left-aligned, numbers and times right-aligned.
	for (int row = 0; row < w.m_runResultsPanel->table()->rowCount(); ++row) {
		for (int column = 0; column < w.m_runResultsPanel->table()->columnCount(); ++column) {
			const QTableWidgetItem* item = w.m_runResultsPanel->table()->item(row, column);
			if (!item || bool(item->textAlignment() & Qt::AlignRight) != (column >= 2)) {
				std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: run results alignment in row %d, column %d\n", row, column);
				QCoreApplication::exit(2);
				return;
			}
		}
	}
	const bool clean = w.m_runController->state() == RunController::RunState::Completed && w.m_snapshot
		&& (operationalCompletions == 0
			|| w.m_snapshot != operationalFirstFrame)
		&& std::all_of(PresenterAccess::allArcs(*w.m_presenter).cbegin(), PresenterAccess::allArcs(*w.m_presenter).cend(), [](const TrackLineItem* track) {
			   return !track || track->operationalState() == TrackOperationalState::Free;
		   });
	if (!clean || ++operationalCompletions > 2) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: final frame or overlay cleanup\n");
		QCoreApplication::exit(2);
		return;
	}
	// The captured run holds the results, so the trains no longer keep their samples of every step.
	const auto& trains = simulation.run().trains;
	if (!w.m_runController->hasRunResults() || trains.empty()
		|| std::any_of(trains.begin(), trains.end(), [](const Train& train) { return train.trajectorySize() > 0 || !train.separationSamples.empty(); })) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: the trains keep their samples after the run\n");
		QCoreApplication::exit(2);
		return;
	}
	// The trains recorded separations only when one of them followed another one at level 3 or 4.
	if (!separationTrains(*w.m_runController->m_completedRun).empty())
		std::fprintf(stdout, "E2E_SEPARATIONS_RELEASED_OK\n");
	// Completion must not activate historical overlays before an explicit seek.
	const bool replayAvailable = !w.m_completedReplay.empty() && w.m_replayBar->isVisible()
		&& !w.m_replayActive && w.m_completedReplay.lastTime() >= w.m_completedReplay.firstTime();
	if (!replayAvailable) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: replay unavailable or automatically activated\n");
		QCoreApplication::exit(2);
		return;
	}
	const int first = w.m_completedReplay.firstTime();
	const int last = w.m_completedReplay.lastTime();
	const int middle = first + (last - first) / 2;
	const RunResults completedResults = w.m_runController->m_completedRun->results;
	const auto completedTimetable = w.m_runController->m_completedRun->timetable;
	QString rowProblem;
	if (!checkReplayRow(w, middle, rowProblem)) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: replay row, %s\n", qPrintable(rowProblem));
		QCoreApplication::exit(2);
		return;
	}
	QString playProblem;
	if (!checkReplayPlay(w, middle, playProblem)) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: replay play, %s\n", qPrintable(playProblem));
		QCoreApplication::exit(2);
		return;
	}
	w.m_replaySlider->setValue(middle);
	const auto expected = w.m_completedReplay.at(middle);
	const auto analyticsUnchanged = [&w, &completedResults, &completedTimetable]() {
		const auto sameValues = [](std::initializer_list<std::pair<RunResultValue, RunResultValue>> values) {
			return std::all_of(values.begin(), values.end(), [](const auto& pair) {
				return pair.first.available == pair.second.available
					&& pair.first.value == pair.second.value;
			});
		};
		if (!w.m_runController->m_completedRun)
			return false;
		const auto& now = w.m_runController->m_completedRun->results;
		if (now.trains.size() != completedResults.trains.size()
			|| w.m_runController->m_completedRun->timetable.size() != completedTimetable.size()
			|| !sameValues({{now.networkStartSeconds, completedResults.networkStartSeconds},
				{now.networkEndSeconds, completedResults.networkEndSeconds},
				{now.networkTravelSeconds, completedResults.networkTravelSeconds},
				{now.energyConsumedKWh, completedResults.energyConsumedKWh},
				{now.energyWithRegenKWh, completedResults.energyWithRegenKWh},
				{now.substationKWh, completedResults.substationKWh},
				{now.substationWithRegenKWh, completedResults.substationWithRegenKWh}})) return false;
		for (std::size_t i = 0; i < now.trains.size(); ++i) {
			const auto& a = now.trains[i];
			const auto& b = completedResults.trains[i];
			if (a.trainId != b.trainId || a.operatingCode != b.operatingCode
				|| a.serviceId != b.serviceId || a.occurrence != b.occurrence
				|| a.performancePercent != b.performancePercent
				|| a.hasConfiguredMaximumSpeed != b.hasConfiguredMaximumSpeed
				|| a.configuredMaximumSpeedKmh != b.configuredMaximumSpeedKmh
				|| a.compositionMaximumSpeedMs != b.compositionMaximumSpeedMs
				|| a.appliedMaximumSpeedMs != b.appliedMaximumSpeedMs
				|| a.appliedMaximumSpeedKmh != b.appliedMaximumSpeedKmh
				|| a.directIncidentIds != b.directIncidentIds
				|| a.destinationTerminationRequested != b.destinationTerminationRequested
				|| a.destinationTerminated != b.destinationTerminated
				|| !sameValues({{a.startSeconds, b.startSeconds}, {a.endSeconds, b.endSeconds},
					{a.travelSeconds, b.travelSeconds}, {a.energyConsumedKWh, b.energyConsumedKWh},
					{a.energyWithRegenKWh, b.energyWithRegenKWh},
					{a.substationKWh, b.substationKWh},
					{a.substationWithRegenKWh, b.substationWithRegenKWh},
					{a.firstDirectIncidentTime, b.firstDirectIncidentTime},
					{a.firstDirectIncidentLocation, b.firstDirectIncidentLocation}})) return false;
		}
		for (std::size_t i = 0; i < completedTimetable.size(); ++i) {
			const auto& a = w.m_runController->m_completedRun->timetable[i];
			const auto& b = completedTimetable[i];
			if (a.trainId != b.trainId || a.operatingCode != b.operatingCode
				|| a.serviceId != b.serviceId || a.occurrence != b.occurrence
				|| a.stationId != b.stationId || a.journeyIndex != b.journeyIndex
				|| a.callIndex != b.callIndex
				|| !sameValues({{a.plannedArrivalSeconds, b.plannedArrivalSeconds},
					{a.plannedDepartureSeconds, b.plannedDepartureSeconds},
					{a.simulatedArrivalSeconds, b.simulatedArrivalSeconds},
					{a.simulatedDepartureSeconds, b.simulatedDepartureSeconds},
					{a.arrivalDelaySeconds, b.arrivalDelaySeconds},
					{a.departureDelaySeconds, b.departureDelaySeconds}})) return false;
		}
		return true;
	};
	const auto coherent = [&w, &analyticsUnchanged](const std::shared_ptr<const GuiSimulationSnapshot>& frame) {
		if (!analyticsUnchanged()) return false;
		if (w.m_snapshot != frame) return false;
		for (const auto& state : frame->trains) {
			TrainItemGroup* item = w.resolveTrainItem(state.index);
			TrainBadgeItem* badge = PresenterAccess::trainBadges(*w.m_presenter).value(state.index, nullptr);
			if (!guiReplayTrainHasPosition(state, frame->timestep)) {
				if ((item && item->isVisible()) || (badge && badge->isVisible())) return false;
				continue;
			}
			if (!item || !item->trainPolygonItemList) return false;
			bool drawable = false;
			for (int wagon = 0; wagon <= state.wagonCount; ++wagon) {
				QPolygonF expectedPolygon;
				w.m_presenter->getTrainPolygon(&expectedPolygon, wagon, state);
				if (wagon >= item->trainPolygonItemList->size()
					|| item->trainPolygonItemList->at(wagon)->polygon() != expectedPolygon)
					return false;
				drawable |= !expectedPolygon.isEmpty();
			}
			if (drawable && (!item->isVisible() || !badge || !badge->isVisible())) return false;
		}
		for (const auto& signal : frame->signalStates) {
			auto it = PresenterAccess::signalsByAheadId(*w.m_presenter).find(signal.sectionId);
			if (it == PresenterAccess::signalsByAheadId(*w.m_presenter).end()) continue;
			for (const auto* item : it->second)
				if (item && item->reversedDirection == signal.reversedDirection
					&& (item->aspectCode() != guiSignalDisplayCode(signal)
						|| item->failed() != signal.failed)) return false;
		}
		for (const auto& section : frame->sectionStates) {
			auto it = PresenterAccess::tracksBySectionId(*w.m_presenter).find(section.sectionId);
			if (it == PresenterAccess::tracksBySectionId(*w.m_presenter).end()) continue;
			for (auto* track : it->second)
				if (track && section.blocked && track->operationalState() != TrackOperationalState::Blocked)
					return false;
		}
		return !w.m_presenter->trainsMoving();
	};
	if (!coherent(expected)) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: middle replay incoherent\n");
		QCoreApplication::exit(2);
		return;
	}
	// The details of a track follow the replay.
	w.seekReplay(last);
	const auto tracks = PresenterAccess::allArcs(*w.m_presenter);
	const auto occupied = std::find_if(tracks.cbegin(), tracks.cend(),
		[](const TrackLineItem* track) { return track && track->operationalState() == TrackOperationalState::Occupied; });
	if (occupied != tracks.cend())
		w.m_inspector->displayArcInfo(*occupied);
	const QString stateAtEnd = w.m_inspector->m_arcOperationalStateText->text();
	w.seekReplay(first);
	const QString stateAtStart = w.m_inspector->m_arcOperationalStateText->text();
	w.m_inspector->handleCloseInfoDockWidget();
	w.seekReplay(middle);
	if (stateAtEnd != "Occupied" || stateAtStart == stateAtEnd) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: the details of a track keep their state in the replay (end=%s start=%s)\n",
			qPrintable(stateAtEnd), qPrintable(stateAtStart));
		QCoreApplication::exit(2);
		return;
	}
	// Complete the newly shown replay/results layout before pointer input.
	QApplication::processEvents();
	w.m_replaySlider->setFocus();
	QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
	QApplication::sendEvent(w.m_replaySlider, &right);
	const bool keyboardSeek = w.m_replayRequestedTime == middle + 1;
	QWheelEvent wheel(QPointF(w.m_replaySlider->rect().center()),
		QPointF(w.m_replaySlider->mapToGlobal(w.m_replaySlider->rect().center())),
		QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
	QApplication::sendEvent(w.m_replaySlider, &wheel);
	const bool wheelSeek = w.m_replayRequestedTime != middle + 1;
	w.seekReplay(first);
	const QPoint replayClick(w.m_replaySlider->width() - 8, w.m_replaySlider->height() / 2);
	QMouseEvent click(QEvent::MouseButtonPress, replayClick, w.m_replaySlider->mapToGlobal(replayClick),
		Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
	QApplication::sendEvent(w.m_replaySlider, &click);
	const bool mouseSeek = w.m_replayRequestedTime > first;
	QMouseEvent release(QEvent::MouseButtonRelease, replayClick, w.m_replaySlider->mapToGlobal(replayClick),
		Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
	QApplication::sendEvent(w.m_replaySlider, &release);
	w.seekReplay(first);
	if (!keyboardSeek || !wheelSeek || !mouseSeek
		|| !coherent(w.m_completedReplay.at(first))) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: beginning replay incoherent (key=%d wheel=%d mouse=%d frame=%d slider=%dx%d visible=%d enabled=%d)\n",
			keyboardSeek, wheelSeek, mouseSeek, coherent(w.m_completedReplay.at(first)),
			w.m_replaySlider->width(), w.m_replaySlider->height(),
			w.m_replaySlider->isVisible(), w.m_replaySlider->isEnabled());
		QCoreApplication::exit(2);
		return;
	}
	const auto firstFrame = w.m_completedReplay.at(first);
	const auto future = std::find_if(firstFrame->trains.cbegin(), firstFrame->trains.cend(),
		[first, last](const GuiTrainState& state) {
			return state.departureTime > first && state.departureTime < last;
		});
	if (future == firstFrame->trains.cend()) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: no future departure fixture\n");
		QCoreApplication::exit(2);
		return;
	}
	{
		// Follow a train through its whole run in the replay: before it enters, while it runs and after
		// it has left. The train list keeps the identity of the chosen train, the sentence follows the
		// displayed time, and the view moves to the train only while it runs.
		const auto stateIn = [](const std::shared_ptr<const GuiSimulationSnapshot>& frame, int index) -> const GuiTrainState* {
			const auto found = std::find_if(frame->trains.cbegin(), frame->trains.cend(),
				[index](const GuiTrainState& state) { return state.index == index; });
			return found == frame->trains.cend() ? nullptr : &*found;
		};
		const GuiTrainState* followedState = nullptr;
		QPointF followedCentre;
		for (const GuiTrainState& candidate : firstFrame->trains) {
			if (candidate.departureTime <= first || candidate.departureTime >= last)
				continue;
			const auto running = w.m_completedReplay.at(candidate.departureTime + kReplayStepSeconds);
			const GuiTrainState* during = stateIn(running, candidate.index);
			QPolygonF body;
			if (during)
				w.m_presenter->getTrainPolygon(&body, 0, *during);
			if (during && guiReplayTrainHasPosition(*during, running->timestep) && !body.isEmpty()) {
				followedState = &candidate;
				followedCentre = body.boundingRect().center();
				break;
			}
		}
		if (!followedState) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: no train that enters within the replay\n");
			QCoreApplication::exit(2);
			return;
		}
		const int followedIndex = followedState->index;
		const int enterTime = followedState->departureTime;
		const int followedRow = w.m_followTrainCombo->findData(followedIndex);
		const QString name = w.m_followTrainCombo->itemData(followedRow, kFollowNameRole).toString();
		const QString scheduled = QString::fromStdString(formatSimTime(enterTime, w.m_runController->m_startOffsetSeconds));
		const QString notEntered = name + " is scheduled to enter at " + scheduled + ". ";
		const auto viewCentre = [&w]() { return w.networkView->mapToScene(w.networkView->viewport()->rect().center()); };
		const auto pixelsBetween = [&w](const QPointF& from, const QPointF& to) {
			return QLineF(w.networkView->mapFromScene(from), w.networkView->mapFromScene(to)).length();
		};
		// The view is centred on the train as far as the scene allows.
		const auto viewOnTrain = [&w, &viewCentre, &pixelsBetween](int index) {
			TrainItemGroup* item = w.resolveTrainItem(index);
			if (!item)
				return false;
			const QPointF actual = viewCentre();
			w.networkView->centerOn(item->sceneBoundingRect().center());
			return pixelsBetween(actual, viewCentre()) <= 2.0;
		};
		// The corner of the scene that is farthest from the train, where the user can leave the view.
		const auto cornerAwayFromTrain = [&w, followedCentre]() {
			const QRectF bounds = w.networkView->sceneRect();
			const QPointF corners[] = {bounds.topLeft(), bounds.topRight(), bounds.bottomLeft(), bounds.bottomRight()};
			return *std::max_element(std::begin(corners), std::end(corners), [followedCentre](const QPointF& a, const QPointF& b) {
				return QLineF(a, followedCentre).length() < QLineF(b, followedCentre).length();
			});
		};
		const auto stillFollowing = [&w, followedIndex]() {
			return w.m_followAction->isChecked() && w.m_followTrainIndex == followedIndex
				&& w.m_followTrainCombo->currentData().toInt() == followedIndex;
		};
		// The status bar shows one clause; its tooltip holds the whole explanation.
		const auto sentence = [&w]() { return w.m_followStatusLabel->toolTip(); };
		const auto fail = [](const char* what) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: historical Follow, %s\n", what);
			QCoreApplication::exit(2);
		};

		// Before the entry: the view stays where it is, also when the time moves on. The item of the train
		// is hidden but still holds the geometry of its run, so a view that moved to it would show where the
		// train was and not where it is.
		w.seekReplay(enterTime + kReplayStepSeconds);
		w.seekReplay(first);
		w.networkView->fitToTopology();
		w.networkView->zoomBy(8.0);
		w.networkView->centerOn(cornerAwayFromTrain());
		const QPointF cameraBefore = viewCentre();
		const TrainItemGroup* staleItem = w.resolveTrainItem(followedIndex);
		if (!staleItem || staleItem->isVisible() || !w.trainHasGeometry(followedIndex)
			|| pixelsBetween(cameraBefore, staleItem->sceneBoundingRect().center()) <= 20.0)
			return fail("before the entry, the train has no hidden item with the geometry of its run away from the view");
		w.setFollowTrain(followedIndex);
		const bool waiting = stillFollowing() && w.m_followStatusLabel->text() == name + " enters at " + scheduled
			&& w.m_followTrainCombo->itemText(followedRow) == name + " (scheduled " + scheduled + ")"
			&& std::none_of(w.m_presenter->stationOverlays().cbegin(), w.m_presenter->stationOverlays().cend(),
				[](const StationOverlayItem* overlay) { return overlay && overlay->isFollowed(); });
		w.seekReplay(enterTime - 1);
		if (!waiting || !stillFollowing() || sentence() != notEntered + "Follow starts when it enters."
			|| pixelsBetween(cameraBefore, viewCentre()) > 0.5)
			return fail("before the entry");
		std::fprintf(stdout, "E2E_FOLLOW_REPLAY_BEFORE_OK\n");
		std::fflush(stdout);

		// While the train runs: the view moves to it.
		w.seekReplay(enterTime + kReplayStepSeconds);
		TrainItemGroup* followed = w.resolveTrainItem(followedIndex);
		if (!followed || !followed->isVisible() || !stillFollowing() || sentence() != name + " is running. The view follows it."
			|| w.m_followTrainCombo->itemText(followedRow) != name + " (running)" || pixelsBetween(cameraBefore, viewCentre()) <= 20.0
			|| !viewOnTrain(followedIndex))
			return fail("while the train runs");
		// Seeking within the run changes no state, so it leaves the list alone.
		const FollowListUnderFrames listUnderFrames = showFramesOverMarkedList(w.m_followTrainCombo, [&w, enterTime]() {
			w.seekReplay(enterTime + 2 * kReplayStepSeconds);
			w.seekReplay(enterTime + kReplayStepSeconds);
		});
		w.setStartOffset(w.m_runController->m_startOffsetSeconds); // writes every row again
		if (listUnderFrames.changes != 0 || !listUnderFrames.rowsKept)
			return fail("while the train runs, the list was written without a change of state");
		std::fprintf(stdout, "E2E_FOLLOW_REPLAY_DURING_OK\n");
		std::fflush(stdout);

		// A seek and a step of the playback cut to the train: the view is on the train at once and no catch-up
		// runs, also when the user has panned the view away from the train.
		panViewAway(w.networkView);
		const QPointF cameraPanned = viewCentre();
		w.seekReplay(enterTime + 2 * kReplayStepSeconds);
		const bool seekCut = !w.m_followCamera->running() && pixelsBetween(cameraPanned, viewCentre()) > 20.0 && viewOnTrain(followedIndex);
		panViewAway(w.networkView);
		const QPointF cameraPannedAgain = viewCentre();
		w.m_replayTimer->start();
		const bool stepDelivered = QMetaObject::invokeMethod(w.m_replayTimer, "timeout");
		w.m_replayTimer->stop();
		const bool stepCut = stepDelivered && !w.m_followCamera->running() && pixelsBetween(cameraPannedAgain, viewCentre()) > 20.0
			&& viewOnTrain(followedIndex);
		if (!seekCut || !stepCut)
			return fail("a seek or a step of the playback did not cut to the train");
		// While the replay plays, the train glides to its next place and the view stays on it at every motion step. The
		// step runs on a clock of the check, so that half of its glide can be reached.
		w.seekReplay(enterTime + 2 * kReplayStepSeconds);
		const auto stepClock = std::make_shared<qint64>(1000);
		w.m_presenter->setClock([stepClock]() { return *stepClock; });
		panViewAway(w.networkView);
		w.m_replayTimer->start();
		const bool glideDelivered = QMetaObject::invokeMethod(w.m_replayTimer, "timeout");
		w.m_replayTimer->stop();
		const bool stepGlides = glideDelivered && w.m_presenter->trainMoving(followedIndex);
		*stepClock += replayPlaybackStep(kDefaultReplaySpeed).intervalMs / 2;
		w.m_presenter->stepTrains();
		const TrainItemGroup* glidingItem = w.resolveTrainItem(followedIndex);
		const bool glideFollowed = glidingItem && !w.m_followCamera->running()
			&& pixelsBetween(viewCentre(), glidingItem->sceneBoundingRect().center()) <= 2.0;
		w.m_presenter->setClock({});
		if (!stepGlides || !glideFollowed)
			return fail("the view did not stay on the train as it glides during the playback");
		std::fprintf(stdout, "E2E_FOLLOW_CAMERA_REPLAY_OK\n");
		std::fflush(stdout);

		// The Trains layer off: the sentence and the list say so, the station emphasis goes, and the view stays
		// where the user put it, also when the time moves on. On again: the view returns to the train.
		const auto stationEmphasised = [&w]() {
			return std::any_of(w.m_presenter->stationOverlays().cbegin(), w.m_presenter->stationOverlays().cend(),
				[](const StationOverlayItem* overlay) { return overlay && overlay->isFollowed(); });
		};
		const bool emphasisBefore = stationEmphasised();
		w.m_trainLayerCheck->setChecked(false);
		const bool emphasisGone = emphasisBefore && !stationEmphasised();
		w.networkView->centerOn(cornerAwayFromTrain());
		const QPointF cameraHidden = viewCentre();
		w.seekReplay(enterTime + 2 * kReplayStepSeconds);
		const bool hiddenShown = stillFollowing()
			&& sentence() == name + " is running, but the Trains layer is switched off, so the view does not follow it."
			&& w.m_followTrainCombo->itemText(followedRow) == name + " (hidden)" && pixelsBetween(cameraHidden, viewCentre()) <= 0.5
			&& emphasisGone && !stationEmphasised();
		w.m_trainLayerCheck->setChecked(true);
		if (!hiddenShown || !stillFollowing() || sentence() != name + " is running. The view follows it." || !stationEmphasised()
			|| !viewOnTrain(followedIndex))
			return fail("with the Trains layer off");
		w.seekReplay(enterTime + kReplayStepSeconds);
		std::fprintf(stdout, "E2E_FOLLOW_REPLAY_LAYER_OK\n");
		std::fflush(stdout);

		// With Follow on, the arrow keys of the list move Follow to the train they choose.
		w.m_followTrainCombo->setFocus();
		const int otherRow = followedRow + 1 < w.m_followTrainCombo->count() ? followedRow + 1 : followedRow - 1;
		QKeyEvent step(QEvent::KeyPress, otherRow > followedRow ? Qt::Key_Down : Qt::Key_Up, Qt::NoModifier);
		QApplication::sendEvent(w.m_followTrainCombo, &step);
		const bool retargeted = w.m_followTrainCombo->currentIndex() == otherRow && w.m_followAction->isChecked()
			&& w.m_followTrainIndex == w.m_followTrainCombo->itemData(otherRow).toInt()
			&& sentence().startsWith(w.m_followTrainCombo->itemData(otherRow, kFollowNameRole).toString() + " ");
		w.m_followTrainCombo->setCurrentIndex(followedRow);
		if (!retargeted || !stillFollowing() || sentence() != name + " is running. The view follows it." || !viewOnTrain(followedIndex))
			return fail("with the keyboard while following");
		std::fprintf(stdout, "E2E_FOLLOW_SELECT_ON_OK\n");
		std::fflush(stdout);

		// After the train has left: Follow stays on, the view stays where the user put it,
		// and going back to the run continues the following. No train of this run leaves within
		// its time, so the frame in which the train has left is a copy of the frame it runs in.
		auto leftFrame = std::make_shared<GuiSimulationSnapshot>(*w.m_snapshot);
		for (GuiTrainState& state : leftFrame->trains)
			if (state.index == followedIndex)
				state.outOfSimulation = true;
		w.networkView->centerOn(cornerAwayFromTrain());
		const QPointF cameraAway = viewCentre();
		w.m_snapshot = leftFrame;
		w.renderSnapshot(true);
		if (!stillFollowing()
			|| sentence() != name + " has left the network at this time. Follow stays on and continues when you go back in the replay."
			|| w.m_followTrainCombo->itemText(followedRow) != name + " (finished)" || !w.m_followAction->isEnabled()
			|| pixelsBetween(cameraAway, viewCentre()) > 0.5)
			return fail("after the train has left");
		// The camera has forgotten the train, so no later zoom or Fit can move the view to it.
		if (w.m_followCamera->hasTarget() || w.m_followCamera->running())
			return fail("after the train has left, the camera still holds the train");
		w.seekReplay(enterTime + kReplayStepSeconds);
		if (!stillFollowing() || sentence() != name + " is running. The view follows it." || !viewOnTrain(followedIndex))
			return fail("after going back");
		std::fprintf(stdout, "E2E_FOLLOW_REPLAY_AFTER_OK\n");
		std::fflush(stdout);
		w.setFollowTrain(-1);
		if (w.m_followAction->isChecked() || sentence() != name + " is running.")
			return fail("after switching off");

		// With Follow off, the arrow keys of the train list change the sentence and keep the identity.
		w.seekReplay(first);
		w.m_followTrainCombo->setCurrentIndex(0);
		w.m_followTrainCombo->setFocus();
		QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
		QApplication::sendEvent(w.m_followTrainCombo, &down);
		const QString nextName = w.m_followTrainCombo->itemData(1, kFollowNameRole).toString();
		if (w.m_followTrainCombo->currentIndex() != 1 || w.m_followTrainCombo->currentData().toInt() != 1 || w.m_followTrainIndex != -1
			|| !sentence().startsWith(nextName + " ") || w.m_followAction->isChecked())
			return fail("with the keyboard");
		std::fprintf(stdout, "E2E_FOLLOW_SELECT_OK\n");
		std::fflush(stdout);
		// The layer check below needs the item and the badge of the future train, which exist once it has run.
		w.seekReplay(future->departureTime + kReplayStepSeconds);
	}
	w.seekReplay(future->departureTime - 1);
	w.m_trainLayerCheck->setChecked(false);
	w.m_trainLayerCheck->setChecked(true);
	if (auto* item = w.resolveTrainItem(future->index); !item || item->isVisible()
		|| !PresenterAccess::trainBadges(*w.m_presenter).value(future->index)
		|| PresenterAccess::trainBadges(*w.m_presenter).value(future->index)->isVisible()) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: layer restored future train or lost fixture\n");
		QCoreApplication::exit(2);
		return;
	}
	std::shared_ptr<const GuiSimulationSnapshot> activeFrame;
	int activeIndex = -1;
	for (int time = first; time <= last && activeIndex < 0; time += kReplayStepSeconds) {
		const auto frame = w.m_completedReplay.at(time);
		for (const auto& train : frame->trains) {
			if (!guiReplayTrainHasPosition(train, frame->timestep)) continue;
			QPolygonF polygon;
			w.m_presenter->getTrainPolygon(&polygon, 0, train);
			if (polygon.isEmpty()) continue;
			activeFrame = frame;
			activeIndex = train.index;
			break;
		}
	}
	if (!activeFrame) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: no drawable active train fixture\n");
		QCoreApplication::exit(2);
		return;
	}
	w.seekReplay(activeFrame->timestep);
	if (!w.resolveTrainItem(activeIndex) || !w.resolveTrainItem(activeIndex)->isVisible()
		|| !coherent(activeFrame)) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: active train missing\n");
		QCoreApplication::exit(2);
		return;
	}
	// Simulate a later exit without changing immutable history, then seek back.
	auto exitedFrame = std::make_shared<GuiSimulationSnapshot>(*activeFrame);
	for (auto& state : exitedFrame->trains)
		if (state.index == activeIndex)
			state.outOfSimulation = true;
	w.m_snapshot = exitedFrame;
	w.renderSnapshot(true);
	const bool hiddenAtExit = !w.resolveTrainItem(activeIndex)->isVisible();
	w.seekReplay(activeFrame->timestep);
	if (!hiddenAtExit || !w.resolveTrainItem(activeIndex)
		|| !w.resolveTrainItem(activeIndex)->isVisible() || !coherent(activeFrame)) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: exited train did not return at sampled geometry\n");
		QCoreApplication::exit(2);
		return;
	}
	TrainBodyItem* bodySelection = w.resolveTrainBodyItem(activeIndex);
	if (!bodySelection) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: no train inspector fixture\n");
		QCoreApplication::exit(2);
		return;
	}
	w.m_inspector->displayTrainDetails(bodySelection, false);
	w.seekReplay(last);
	w.seekReplay(activeFrame->timestep);
	if (w.m_inspector->selectedTrainIndex() != activeIndex || !w.m_inspector->m_trainInfoWidget->isVisible()
		|| !w.resolveTrainItem(activeIndex)->graphicsEffect()) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: train inspection lost\n");
		QCoreApplication::exit(2);
		return;
	}
	if (initial_variables.PAX_GUI) {
		if (w.m_presenter->selectedTrain() != w.resolveTrainItem(activeIndex) || !PresenterAccess::trainPaxInfoItem(*w.m_presenter)
			|| !PresenterAccess::trainPaxInfoItem(*w.m_presenter)->isVisible()) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: no passenger inspection fixture\n");
			QCoreApplication::exit(2);
			return;
		}
		w.m_inspector->handleCloseInfoDockWidget();
		w.seekReplay(activeFrame->timestep + kReplayStepSeconds);
		if (w.m_presenter->selectedTrain() || PresenterAccess::trainPaxInfoItem(*w.m_presenter)) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: closed passenger inspection returned\n");
			QCoreApplication::exit(2);
			return;
		}
		w.seekReplay(future->departureTime + kReplayStepSeconds);
		TrainBodyItem* futureBody = w.resolveTrainBodyItem(future->index);
		if (!futureBody) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: future passenger train missing\n");
			QCoreApplication::exit(2);
			return;
		}
		w.m_inspector->displayTrainDetails(futureBody, false);
		TrainItemGroup* futureTarget = w.resolveTrainItem(future->index);
		w.seekReplay(future->departureTime - 1);
		if (w.m_presenter->selectedTrain() != futureTarget || PresenterAccess::trainPaxInfoItem(*w.m_presenter)) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: temporary absence lost target\n");
			QCoreApplication::exit(2);
			return;
		}
		w.seekReplay(future->departureTime + kReplayStepSeconds);
		if (w.m_presenter->selectedTrain() != futureTarget || !PresenterAccess::trainPaxInfoItem(*w.m_presenter) || !PresenterAccess::trainPaxInfoItem(*w.m_presenter)->isVisible()) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: passenger inspection did not return\n");
			QCoreApplication::exit(2);
			return;
		}
		w.m_passengerLayerCheck->setChecked(false);
		w.seekReplay(future->departureTime - 1);
		w.seekReplay(future->departureTime + kReplayStepSeconds);
		if (w.m_presenter->selectedTrain() != futureTarget || PresenterAccess::trainPaxInfoItem(*w.m_presenter)) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: disabled passenger layer repainted overlay\n");
			QCoreApplication::exit(2);
			return;
		}
		w.m_passengerLayerCheck->setChecked(true);
	}
	w.seekReplay(middle);
	if (!coherent(expected)) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: end-to-middle replay or analytics incoherent\n");
		QCoreApplication::exit(2);
		return;
	}
	StationOverlayItem* stationSelection = nullptr;
	for (auto* overlay : w.m_presenter->stationOverlays())
		if (overlay && overlay->hasSourceIdentity()
			&& w.resolveStationNodeItem(overlay->sourceNodeId(), overlay->sourceTrack())) {
			stationSelection = overlay;
			break;
		}
	if (!stationSelection) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: no station selection fixture\n");
		QCoreApplication::exit(2);
		return;
	}
	w.m_inspector->displayStationNodeInfo(w.resolveStationNodeItem(
		stationSelection->sourceNodeId(), stationSelection->sourceTrack()));
	w.seekReplay(first);
	if (!stationSelection->isSelected() || !w.m_inspector->m_hasSelectedStationIdentity
		|| !w.m_inspector->dock()->isVisible()
		|| (initial_variables.PAX_GUI && (w.m_presenter->selectedTrain() || PresenterAccess::trainPaxInfoItem(*w.m_presenter)))) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: station selection lost\n");
		QCoreApplication::exit(2);
		return;
	}
	SignalItem* signalSelection = nullptr;
	for (auto* decoration : PresenterAccess::signalDecorations(*w.m_presenter))
		if (auto* signal = qgraphicsitem_cast<SignalItem*>(decoration);
			signal && signal->isVisible() && signal->groupedSignalCount() == 0) {
			signalSelection = signal;
			break;
		}
	// A run at level 3 or 4 shows no signals, so it has none to inspect.
	const NetworkPresenter::SignalMarks marks = w.m_presenter->signalMarks();
	if (!signalSelection && (marks.heads || marks.markerBoards)) {
		std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: no individual signal inspection fixture\n");
		QCoreApplication::exit(2);
		return;
	}
	if (signalSelection) {
		w.m_inspector->displaySignallingInfo(signalSelection);
		w.seekReplay(middle);
		w.m_replayTimer->start();
		const bool timerDelivered = QMetaObject::invokeMethod(w.m_replayTimer, "timeout");
		w.m_replayTimer->stop();
		const QString inspectedAspect = signalAspectLabel(signalSelection);
		if (!timerDelivered || w.m_presenter->inspectedSignal() != signalSelection
			|| !w.m_inspector->m_signallingInfoWidget->isVisible() || !signalSelection->graphicsEffect()
			|| (initial_variables.PAX_GUI && (w.m_presenter->selectedTrain() || PresenterAccess::trainPaxInfoItem(*w.m_presenter)))
			|| w.m_inspector->m_signallingGroupDetails->toPlainText().isEmpty()
			|| w.m_inspector->m_signallingAspectText->text() != inspectedAspect
			|| !coherent(w.m_completedReplay.at(w.m_replayRequestedTime))) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: signal inspection lost on seek/play (timer=%d selected=%d visible=%d effect=%d details=%d coherent=%d)\n",
				timerDelivered, w.m_presenter->inspectedSignal() == signalSelection, w.m_inspector->m_signallingInfoWidget->isVisible(),
				signalSelection->graphicsEffect() != nullptr, !w.m_inspector->m_signallingGroupDetails->toPlainText().isEmpty(),
				coherent(w.m_completedReplay.at(w.m_replayRequestedTime)));
			QCoreApplication::exit(2);
			return;
		}
		w.m_inspector->m_signallingGroupDetails->selectAll();
		const QString selectedDetails = w.m_inspector->m_signallingGroupDetails->textCursor().selectedText();
		const int detailScroll = w.m_inspector->m_signallingGroupDetails->verticalScrollBar()->value();
		w.updateSignalCues();
		if (w.m_inspector->m_signallingGroupDetails->textCursor().selectedText() != selectedDetails
			|| w.m_inspector->m_signallingGroupDetails->verticalScrollBar()->value() != detailScroll) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: unchanged signal refresh resets inspection selection\n");
			QCoreApplication::exit(2);
			return;
		}
	}
	const auto selectedFrame = w.m_snapshot;
	QMetaObject::invokeMethod(&w, "waitForUpdates", Qt::QueuedConnection);
	QTimer::singleShot(0, &w, [&w, selectedFrame]() {
		if (w.m_snapshot != selectedFrame || simulation.takeSimulationSnapshot()) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: late notification\n");
			QCoreApplication::exit(2);
			return;
		}
		if (operationalCompletions == 1) {
			operationalFirstFrame = selectedFrame;
			w.m_resultViews->showSpeedDistanceDiagram();
			const auto& units = w.m_document->model().trainUnits;
			const auto unit = std::find_if(units.begin(), units.end(), [](const SceneTrainUnit& each) { return !each.tractionCurve.empty(); });
			if (unit != units.end())
				w.plotTrainUnitTraction(*unit);
			for (DiagramWindow* window : w.findChildren<DiagramWindow*>())
				if (window->isVisible())
					operationalCaseWindows.append(window);
			// The checks of the next completion use the keyboard focus of the main window.
			w.activateWindow();
			QApplication::processEvents();
			if (operationalCaseWindows.size() != 2) {
				std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: %lld windows for a chart and a traction curve\n",
					static_cast<long long>(operationalCaseWindows.size()));
				QCoreApplication::exit(2);
				return;
			}
			w.m_replayTimer->start();
			const std::weak_ptr<const GuiReplayTrains> replayTrains = w.m_completedReplay.trains();
			w.m_runController->runCurrent();
			if (!w.m_runController->m_worker || w.m_replayTimer->isActive() || !w.m_completedReplay.empty() || !replayTrains.expired()) {
				std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: rerun retained replay\n");
				QCoreApplication::exit(2);
			}
			return;
		}
		const QString scenePath = qEnvironmentVariable("QEGTRAIN_E2E_OPERATIONAL_COMPLETION");
		for (const QPointer<QWidget>& window : operationalCaseWindows)
			if (!window || !window->isVisible()) {
				std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: the rerun closed a result window\n");
				QCoreApplication::exit(2);
				return;
			}
		if (w.m_document->mutableModel().scenarios.empty()) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: no scenario fixture\n");
			QCoreApplication::exit(2);
			return;
		}
		auto alternate = w.m_document->mutableModel().scenarios.front();
		alternate.id = "__replay_e2e_alternate__";
		w.m_document->mutableModel().scenarios.push_back(alternate);
		w.setFollowTrain(w.m_followTrainCombo->itemData(0).toInt());
		if (w.m_followTrainIndex != w.m_followTrainCombo->itemData(0).toInt()) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: Follow in the replay before the scenario changes\n");
			QCoreApplication::exit(2);
			return;
		}
		w.m_replayTimer->start();
		scenarioPanel(w)->selectScenario(static_cast<int>(w.m_document->mutableModel().scenarios.size()) - 1);
		if (w.m_replayTimer->isActive() || !w.m_completedReplay.empty() || w.m_snapshot
			|| !w.m_showingTrackPreview || !w.m_presenter->runTrains().isEmpty() || !PresenterAccess::activeTrackItems(*w.m_presenter).empty()
			|| w.m_followTrainIndex >= 0 || w.m_followCamera->hasTarget() || w.m_followCamera->running() || w.m_replayBar->isVisible()) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: scenario retained historical graphics\n");
			QCoreApplication::exit(2);
			return;
		}
		// The trains of the run are gone, so Follow is off and says that the case has to run.
		const QString runFirst = QStringLiteral("Run the case first, then you can follow a train.");
		if (w.m_followTrainCombo->count() != 1 || w.m_followTrainCombo->currentData().toInt() != -1
			|| w.m_followTrainCombo->currentText() != "Run the case first" || w.m_followAction->isEnabled()
			|| w.m_followAction->isChecked() || w.m_followStatusLabel->toolTip() != runFirst || w.m_followAction->toolTip() != runFirst) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: Follow after the scenario changed\n");
			QCoreApplication::exit(2);
			return;
		}
		std::fprintf(stdout, "E2E_FOLLOW_RESET_OK\n");
		std::fflush(stdout);
		QMetaObject::invokeMethod(&w, "waitForUpdates", Qt::QueuedConnection);
		w.m_replayTimer->start();
		if (!w.openSceneDirectory(scenePath) || w.m_snapshot || w.m_runController->m_worker || !PresenterAccess::allArcs(*w.m_presenter).isEmpty()
			|| w.m_replayTimer->isActive() || !w.m_completedReplay.empty()) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: case teardown\n");
			QCoreApplication::exit(2);
			return;
		}
		// The windows showed the case that was replaced.
		for (const QPointer<QWidget>& window : operationalCaseWindows)
			if (window && window->isVisible()) {
				std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: %s is still open after the case was opened again\n",
					qPrintable(window->windowTitle()));
				QCoreApplication::exit(2);
				return;
			}
		// Without a completed run the baseline is refused, and with nobody to answer, the message goes to standard error.
		QTimer::singleShot(0, &w, [] {
			if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
				baselineBoxShown = true;
				box->accept();
			}
		});
		w.m_runController->setDelayBaseline();
		if (baselineBoxShown) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: a refused delay baseline opened a message box\n");
			QCoreApplication::exit(2);
			return;
		}
		// A case edit after a run clears the delay baseline. The status bar and the Run Results dock say so, and the dock keeps
		// saying so for the new results of the edited case.
		w.m_runController->m_state = RunController::RunState::Completed;
		w.m_runController->m_delayBaseline = DelayRunSnapshot();
		w.statusBar()->showMessage(QStringLiteral("Simulation complete"));
		caseSettingsPanel(w)->descriptionEdit()->setText(QStringLiteral("edited after a run"));
		w.commitCaseSettings();
		const QString baselineMessage = w.statusBar()->currentMessage();
		const QString baselineNote = w.m_runController->delayBaselineState(true).feedback;
		if (w.m_runController->m_delayBaseline || !baselineMessage.contains(QStringLiteral("delay baseline cleared"))
			|| baselineNote != QStringLiteral("Baseline cleared: the case changed")) {
			std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: after an edit the status bar says '%s' and the baseline note '%s'\n",
				qPrintable(baselineMessage), qPrintable(baselineNote));
			QCoreApplication::exit(2);
			return;
		}
		QTimer::singleShot(0, &w, [&w]() {
			if (w.m_snapshot || simulation.takeSimulationSnapshot()) {
				std::fprintf(stderr, "E2E_OPERATIONAL_COMPLETION_FAIL: stale case notification\n");
				QCoreApplication::exit(2);
				return;
			}
			std::fprintf(stdout, "E2E_OPERATIONAL_COMPLETION_OK\n");
			std::fflush(stdout);
			QCoreApplication::exit(0);
		});
	});
}

// Checks the replay row of a run that was kept whole, as the completion wrote it: the slider covers
// 0 s to the last time, which is the end of the run, the row has no second line, the texts follow a selected
// frame, Start goes to 0 s and the row keeps its size while the selection moves.
bool MainWindowTestAccess::checkReplayWholeRun(MainWindow& w, int middle, QString& failure) {
	const int last = w.m_completedReplay.lastTime();
	const auto fail = [&failure](const QString& why) {
		failure = why;
		return false;
	};
	// Nothing of the run is missing, so the line under the controls is empty and hidden.
	const QString whole;
	// The label names the selected time as the clock time of the progress bar.
	const auto clock = [&w](int time) { return QString::fromStdString(formatSimTime(time, w.m_runController->m_startOffsetSeconds)); };
	if (w.m_completedReplay.firstTime() != 0 || w.m_completedReplay.truncated() || !replaySliderCovers(w, 0, last))
		return fail(QStringLiteral("the slider of a whole run does not cover 0 to %1 s").arg(last));
	const auto finalFrame = w.m_completedReplay.at(last);
	if (!finalFrame || finalFrame->timestep != last || finalFrame->totalTimesteps - 1 != last)
		return fail(QStringLiteral("the last kept frame, at %1 s, is not the last timestep of a run of %2 timesteps")
				.arg(last)
				.arg(finalFrame ? finalFrame->totalTimesteps : 0));
	if (w.m_replayLabel->text() != QStringLiteral("Replay") || w.m_replayCoverageLabel->text() != whole
		|| !w.m_replayCoverageLabel->isHidden() || w.m_replayStartButton->toolTip() != QStringLiteral("Go to the start of the run"))
		return fail(QStringLiteral("the row of a whole run says '%1' and '%2' with the tooltip '%3'")
				.arg(w.m_replayLabel->text(), w.m_replayCoverageLabel->text(), w.m_replayStartButton->toolTip()));
	w.m_replaySlider->setValue(middle);
	const auto shown = w.m_completedReplay.at(middle);
	if (w.m_replayLabel->text() != clock(shown->timestep) || w.m_replayCoverageLabel->text() != whole)
		return fail(QStringLiteral("a whole run says '%1' and '%2' for the frame at %3 s")
				.arg(w.m_replayLabel->text(), w.m_replayCoverageLabel->text())
				.arg(shown->timestep));
	// At Fit the first visible train is at least the minimum size on screen, in the first frame that shows a train.
	const auto firstVisible = [&w] {
		return std::find_if(w.m_presenter->runTrains().cbegin(), w.m_presenter->runTrains().cend(),
			[](const TrainItemGroup* item) { return item && item->isVisible() && item->trainPolygonItemList; });
	};
	for (int time = 0; time <= last && firstVisible() == w.m_presenter->runTrains().cend(); time += kReplayStepSeconds)
		w.seekReplay(time);
	w.fitView();
	const QString sceneName = QString::fromStdString(w.m_document->model().name);
	const auto train = firstVisible();
	if (train == w.m_presenter->runTrains().cend())
		return fail(QStringLiteral("%1: no train is visible at Fit in any frame").arg(sceneName));
	for (const TrainBodyItem* body : *(*train)->trainPolygonItemList) {
		if (!body || body->polygon().isEmpty())
			continue;
		const QRectF pixels = w.networkView->viewportTransform().mapRect(body->mapRectToScene(body->shape().boundingRect()));
		if (qMin(pixels.width(), pixels.height()) < TrainBodyItem::MinPixels - 0.5)
			return fail(QStringLiteral("%1: a train body is %2 x %3 logical pixels at Fit, less than %4")
					.arg(sceneName)
					.arg(pixels.width())
					.arg(pixels.height())
					.arg(TrainBodyItem::MinPixels));
	}
	w.m_replayStartButton->click();
	if (w.m_replayRequestedTime != 0 || !w.m_snapshot || w.m_snapshot->timestep != 0 || w.m_replaySlider->value() != 0
		|| w.m_replayLabel->text() != clock(0) || w.m_replayCoverageLabel->text() != whole)
		return fail(QStringLiteral("Start of a whole run did not go to 0 s, the row says '%1' and '%2'")
				.arg(w.m_replayLabel->text(), w.m_replayCoverageLabel->text()));
	const QSize size = replayRowSizeAt(w, 0);
	const QSize sizeInMiddle = replayRowSizeAt(w, middle);
	const QSize sizeAtEnd = replayRowSizeAt(w, last);
	if (sizeInMiddle != size || sizeAtEnd != size)
		return fail(QStringLiteral("the row of a whole run is %1 x %2 at 0 s, %3 x %4 at %5 s and %6 x %7 at %8 s (slider width x row height)")
				.arg(size.width())
				.arg(size.height())
				.arg(sizeInMiddle.width())
				.arg(sizeInMiddle.height())
				.arg(middle)
				.arg(sizeAtEnd.width())
				.arg(sizeAtEnd.height())
				.arg(last));
	std::fprintf(stdout, "E2E_REPLAY_ROW_WHOLE_OK label=\"%s\" slider_width=%d row_height=%d\n", qPrintable(whole), size.width(), size.height());
	std::fflush(stdout);
	return true;
}

bool MainWindowTestAccess::replaySliderCovers(const MainWindow& w, int from, int to) {
	return w.m_replaySlider->minimum() == from && w.m_replaySlider->maximum() == to && w.m_replaySlider->value() == to && w.m_replaySlider->isEnabled()
		&& w.m_replayPlayButton->isEnabled();
}

// Selects the frame at the time and returns the width of the slider and the height of the row once
// the layout has settled. Neither changes with the selected time.
QSize MainWindowTestAccess::replayRowSizeAt(MainWindow& w, int time) {
	w.seekReplay(time);
	QApplication::processEvents();
	QApplication::processEvents();
	return QSize(w.m_replaySlider->width(), w.m_replayBar->height());
}

// Checks the playback of the replay on a clock of the check: a train that runs glides over one step of Play, is drawn
// between its two places half way and on the second at the end of the step, a seek during Play places every train at once
// and stops every glide, and the speed sets the interval and the seconds of a step. The window shows the frame at the
// middle again at the end, with Play stopped, the real clock and the default speed.
bool MainWindowTestAccess::checkReplayPlay(MainWindow& w, int middle, QString& failure) {
	const int first = w.m_completedReplay.firstTime();
	const int last = w.m_completedReplay.lastTime();
	const auto fail = [&failure](const QString& why) {
		failure = why;
		return false;
	};
	w.fitView();
	// Where the head of the first body of the train is drawn; nothing while that body has no shape.
	const auto head = [&w](int train) -> std::optional<QPointF> {
		const TrainItemGroup* item = w.resolveTrainItem(train);
		if (!item || !item->isVisible() || !item->trainPolygonItemList || item->trainPolygonItemList->isEmpty())
			return std::nullopt;
		const TrainBodyItem* body = item->trainPolygonItemList->first();
		if (!body || body->polygon().isEmpty())
			return std::nullopt;
		return body->mapToScene(body->polygon().first());
	};
	const auto distance = [](const QPointF& from, const QPointF& to) { return QLineF(from, to).length(); };
	// A train that runs forward on the same route at t0 and at t0 + 1, drawn in both with a head, and drawn somewhere else
	// at t0 + 50, which is where a seek during Play has to put it.
	struct Candidate {
		int train = -1;
		int time = -1;
		int farTime = -1;
		QPointF a, b, c;
	} found;
	for (int offset = 0; offset < last - first && found.train < 0; ++offset) {
		const int t0 = first + (middle - first + offset) % (last - first);
		const auto now = w.m_completedReplay.at(t0);
		const auto next = w.m_completedReplay.at(t0 + 1);
		if (!now || !next)
			continue;
		for (const GuiTrainState& state : now->trains) {
			const auto later = std::find_if(next->trains.cbegin(), next->trains.cend(),
				[&state](const GuiTrainState& each) { return each.index == state.index; });
			if (later == next->trains.cend() || state.outOfSimulation || later->outOfSimulation || !guiReplayTrainHasPosition(state, t0)
				|| !guiReplayTrainHasPosition(*later, t0 + 1) || state.routeIndex != later->routeIndex
				|| state.reversedDirection != later->reversedDirection || state.wagonCount != later->wagonCount
				|| later->routeAxisPosition <= state.routeAxisPosition + 1.0)
				continue;
			const int farTime = qMin(t0 + 50, last);
			w.seekReplay(t0);
			const auto a = head(state.index);
			w.seekReplay(t0 + 1);
			const auto b = head(state.index);
			w.seekReplay(farTime);
			const auto c = head(state.index);
			if (a && b && c && distance(*a, *b) > 1e-6 && distance(*b, *c) > 1e-6) {
				found = {state.index, t0, farTime, *a, *b, *c};
				break;
			}
		}
	}
	if (found.train < 0)
		return fail(QStringLiteral("no train runs between two seconds with a drawn head"));
	QComboBox* speedBox = w.m_replaySpeedCombo;
	const auto chooseSpeed = [speedBox](int speed) { speedBox->setCurrentIndex(speedBox->findData(speed)); };
	if (!speedBox->isEnabled() || speedBox->currentData().toInt() != kDefaultReplaySpeed || speedBox->count() != static_cast<int>(std::size(kReplaySpeeds))
		|| speedBox->accessibleName() != QStringLiteral("Replay speed") || speedBox->objectName() != QStringLiteral("completedReplaySpeed")
		|| speedBox->itemText(0) != QStringLiteral("1x") || speedBox->itemText(speedBox->count() - 1) != QStringLiteral("60x"))
		return fail(QStringLiteral("the speed box shows '%1' with %2 choices").arg(speedBox->currentText()).arg(speedBox->count()));
	const auto clock = std::make_shared<qint64>(1000);
	w.m_presenter->setClock([clock]() { return *clock; });
	const auto restore = [&w, chooseSpeed, middle]() {
		w.m_presenter->setClock({});
		chooseSpeed(kDefaultReplaySpeed);
		w.seekReplay(middle);
	};
	// Runs the steps of the trains for ms milliseconds of the clock of the check.
	const auto advance = [&w, clock](int ms) {
		*clock += ms;
		w.m_presenter->stepTrains();
	};
	chooseSpeed(10);
	const int interval = replayPlaybackStep(10).intervalMs;
	if (w.m_replayTimer->interval() != interval)
		return fail(QStringLiteral("the timer runs every %1 ms at 10x").arg(w.m_replayTimer->interval()));
	// One step of Play from t0: the requested time moves on and the train glides.
	w.seekReplay(found.time);
	w.m_replayPlayButton->click();
	const bool stepDelivered = QMetaObject::invokeMethod(w.m_replayTimer, "timeout");
	const bool gliding = stepDelivered && w.m_replayRequestedTime == found.time + 1 && w.m_presenter->trainMoving(found.train);
	if (!gliding) {
		const QString why = QStringLiteral("a step of Play did not start a glide (delivered %1, requested %2, expected %3, moving %4)")
								.arg(stepDelivered)
								.arg(w.m_replayRequestedTime)
								.arg(found.time + 1)
								.arg(w.m_presenter->trainMoving(found.train));
		w.m_replayPlayButton->click();
		restore();
		return fail(why);
	}
	// Half way through the interval the head is drawn between its two places, and at its end on the second one.
	advance(interval / 2);
	const auto half = head(found.train);
	const bool between = half && distance(found.a, *half) > 1e-6 && distance(*half, found.b) > 1e-6
		&& distance(found.a, *half) < distance(found.a, found.b) && distance(*half, found.b) < distance(found.a, found.b);
	advance(interval / 2);
	const auto end = head(found.train);
	const bool arrived = end && distance(*end, found.b) < 1e-6;
	if (!between || !arrived) {
		w.m_replayPlayButton->click();
		restore();
		return fail(QStringLiteral("the train did not glide between its two places (half way %1, at the end %2)")
				.arg(between ? QStringLiteral("between") : QStringLiteral("not between"), arrived ? QStringLiteral("on the place") : QStringLiteral("off the place")));
	}
	// A seek during Play stops every glide and puts the train at its place at once. The next step starts a new glide.
	w.m_replayTimer->stop();
	w.m_replayPlayButton->click();
	w.seekReplay(found.time);
	QMetaObject::invokeMethod(w.m_replayTimer, "timeout");
	advance(interval / 4);
	w.m_replaySlider->setValue(found.farTime);
	const auto seekedTo = head(found.train);
	const bool placed = w.m_replayTimer->isActive() && !w.m_presenter->trainsMoving() && seekedTo && distance(*seekedTo, found.c) < 1e-6
		&& w.m_replayRequestedTime == found.farTime;
	advance(interval);
	const auto stays = head(found.train);
	w.m_replayPlayButton->click();
	if (!placed || !stays || distance(*stays, found.c) > 1e-6) {
		restore();
		return fail(QStringLiteral("a seek during Play did not place the train at its place at once (placed %1)").arg(placed));
	}
	// At 60x a step comes every 100 ms and moves on by 6 seconds.
	chooseSpeed(60);
	const ReplayPlaybackStep fast = replayPlaybackStep(60);
	// Far enough from the end that the step is not cut short.
	w.seekReplay(qMin(found.time, last - fast.seconds - 1));
	w.m_replayPlayButton->click();
	const int started = w.m_replayRequestedTime;
	const bool fastDelivered = QMetaObject::invokeMethod(w.m_replayTimer, "timeout");
	const int fastInterval = w.m_replayTimer->interval();
	const int fastRequested = w.m_replayRequestedTime;
	const bool fastStep = w.m_replayTimer->interval() == 100 && fast.intervalMs == 100 && fastDelivered && w.m_replayRequestedTime == started + 6;
	// A change of the speed while Play runs changes the interval.
	chooseSpeed(2);
	const bool changedWhilePlaying = w.m_replayTimer->isActive() && w.m_replayTimer->interval() == replayPlaybackStep(2).intervalMs;
	w.m_replayPlayButton->click();
	restore();
	if (!fastStep || !changedWhilePlaying || w.m_replayTimer->isActive())
		return fail(QStringLiteral("at 60x the timer runs every %1 ms and a step moved the replay from %2 to %3 s").arg(fastInterval).arg(started).arg(fastRequested));
	std::fprintf(stdout, "E2E_REPLAY_PLAY_OK train=%d from=%d seek=%d\n", found.train, found.time, found.farTime);
	std::fflush(stdout);
	return true;
}

// Checks the replay row of the finished run: the row of the whole run, and the row for a history
// that dropped its first part and for one that kept no second. Those histories are built here, the
// first from the seconds of the run with a budget that is a byte short of all of them, and go through the
// code that fills the row after a run. The history of the run is put back, and the window shows
// the frame at the middle again. It also checks the width of Play, the Tab order and the focus frames after a run, and that
// a second result window does not open on top of the first.
bool MainWindowTestAccess::checkReplayRow(MainWindow& w, int middle, QString& failure) {
	if (!checkReplayWholeRun(w, middle, failure))
		return false;
	const int first = w.m_completedReplay.firstTime();
	const int last = w.m_completedReplay.lastTime();
	const auto fail = [&failure](const QString& why) {
		failure = why;
		return false;
	};

	// Start, Play and End show an icon and have a tooltip and a name. While the replay plays, Play shows another icon,
	// tooltip and the name Pause, and keeps its width, so End does not move.
	auto* endButton = w.m_replayBar->findChild<QPushButton*>("replayEndButton");
	const auto iconOf = [](const QPushButton* button) { return button->icon().pixmap(16, 16).toImage(); };
	const auto shows = [&iconOf](const QPushButton* button, const char* name) {
		return button && !iconOf(button).isNull() && !button->toolTip().isEmpty() && button->accessibleName() == QLatin1String(name);
	};
	const bool named = shows(w.m_replayStartButton, "Start") && shows(w.m_replayPlayButton, "Play") && shows(endButton, "End");
	const QImage playIcon = iconOf(w.m_replayPlayButton);
	const QString playTip = w.m_replayPlayButton->toolTip();
	const int endX = endButton ? endButton->x() : -1;
	w.m_replayPlayButton->click();
	QApplication::processEvents();
	QApplication::processEvents();
	const bool paused = shows(w.m_replayPlayButton, "Pause") && iconOf(w.m_replayPlayButton) != playIcon && w.m_replayPlayButton->toolTip() != playTip;
	const bool endKept = endButton && endButton->x() == endX;
	w.m_replayPlayButton->click();
	QApplication::processEvents();
	if (!named || !paused || !shows(w.m_replayPlayButton, "Play") || iconOf(w.m_replayPlayButton) != playIcon)
		return fail(QStringLiteral("Start, Play and End do not show an icon, a tooltip and their name, or Play does not turn into Pause and back"));
	if (!endKept)
		return fail(QStringLiteral("End moved when Play turned into Pause"));
	// Opened in a maximised window on a 1024 by 768 screen, Run Results shows the header and a row of its table without
	// scrolling. In a window of 819 by 614 pixels (1024 by 768 at 125 percent) it takes at most half of the height that it
	// shares with the network view, and the window can be lower than a screen of 683 by 464 pixels (1024 by 768 at 150 percent)
	// less its frame.
	const QSize sizeBefore = w.size();
	const auto openResults = [&w](int width, int height) {
		w.m_runResultsPanel->dock()->hide();
		w.resize(width, height);
		QApplication::processEvents();
		w.m_runResultsPanel->refresh();
		QApplication::processEvents();
	};
	openResults(1024, 690);
	const auto* resultsScroll = qobject_cast<QScrollArea*>(w.m_runResultsPanel->dock()->widget());
	const int rowBottom = resultsScroll
		? w.m_runResultsPanel->table()->mapTo(resultsScroll->viewport(), QPoint(0, w.m_runResultsPanel->table()->viewport()->y() + w.m_runResultsPanel->table()->rowHeight(0))).y()
		: -1;
	const int shownHeight = resultsScroll ? resultsScroll->viewport()->height() : -1;
	// A dock on the right, such as the inspector after the signal checks, keeps the window wider than 819 pixels.
	QList<QDockWidget*> rightDocks;
	for (QDockWidget* dock : w.findChildren<QDockWidget*>())
		if (dock->isVisible() && !dock->isFloating() && w.dockWidgetArea(dock) == Qt::RightDockWidgetArea) {
			rightDocks << dock;
			dock->hide();
		}
	QApplication::processEvents();
	openResults(819, 614);
	const QSize smallSize = w.size();
	const int resultsHeight = w.m_runResultsPanel->dock()->height();
	const int canvasHeight = w.networkView->height();
	const int minimumHeight = w.minimumSizeHint().height();
	const auto* delayCaption = w.findChild<QLabel*>("delayComparisonCaption");
	const bool tableApart = delayCaption && delayCaption->y() > w.m_runResultsPanel->table()->geometry().bottom();
	for (QDockWidget* dock : rightDocks)
		dock->show();
	std::fprintf(stdout, "E2E_RUN_RESULTS_SMALL_WINDOW size=%dx%d results=%d canvas=%d minimum_height=%d row_bottom_1024=%d shown_1024=%d\n",
		smallSize.width(), smallSize.height(), resultsHeight, canvasHeight, minimumHeight, rowBottom, shownHeight);
	w.resize(sizeBefore);
	QApplication::processEvents();
	if (rowBottom < 0 || rowBottom > shownHeight)
		return fail(QStringLiteral("the first row of Run Results ends at %1 px in a dock that shows %2 px at 1024 x 690").arg(rowBottom).arg(shownHeight));
	if (!tableApart)
		return fail(QStringLiteral("the delay comparison covers the table of Run Results at 819 x 614"));
	if (smallSize != QSize(819, 614) || resultsHeight > canvasHeight + 2)
		return fail(QStringLiteral("Run Results is %1 px high below a network view of %2 px at %3 x %4")
				.arg(resultsHeight)
				.arg(canvasHeight)
				.arg(smallSize.width())
				.arg(smallSize.height()));
	if (minimumHeight > 400)
		return fail(QStringLiteral("the window after a run needs %1 px of height").arg(minimumHeight));
	// Tab goes Start, Play, End and the slider, reaches the buttons above the table of Run Results before the table, leaves the
	// table for the buttons after it and comes back to Start through the layer check boxes. No stop is a dock tab bar or the
	// scroll area of a dock, which show no focus. The table shows the focus with its frame, the network view with a 2 px frame.
	w.m_replayStartButton->setFocus(Qt::TabFocusReason);
	QApplication::processEvents();
	QList<QWidget*> order;
	QString tableEdge;
	QString canvasEdge;
	QWidget* focused = QApplication::focusWidget();
	while (focused && order.size() < 60 && !order.contains(focused)) {
		order << focused;
		if (focused == w.m_runResultsPanel->table() || focused == w.networkView) {
			const QImage shown = focused->grab().toImage();
			QString& edge = focused == w.networkView ? canvasEdge : tableEdge;
			edge = shown.pixelColor(0, shown.height() / 2).name() + shown.pixelColor(1, shown.height() / 2).name();
		}
		QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
		QApplication::sendEvent(focused, &tab);
		QApplication::processEvents();
		focused = QApplication::focusWidget();
	}
	const QList<QWidget*> replayRow{w.m_replayStartButton, w.m_replayPlayButton, endButton, w.m_replaySlider, w.m_replaySpeedCombo};
	const QList<QWidget*> results{w.findChild<QWidget*>("runResultsViewsButton"), w.findChild<QWidget*>("resultView_ExportCSV"),
		w.findChild<QWidget*>("resultView_ExportPNG"), w.m_runResultsPanel->table()};
	const int views = order.indexOf(results.first());
	QStringList names;
	for (QWidget* widget : order)
		names << QStringLiteral("%1(%2)").arg(widget->metaObject()->className(), widget->objectName());
	if (focused != w.m_replayStartButton || order.mid(0, replayRow.size()) != replayRow || views < 0
		|| order.mid(views, results.size()) != results || !order.contains(w.m_signalLayerCheck)
		|| std::any_of(order.cbegin(), order.cend(), [](QWidget* widget) { return qobject_cast<QTabBar*>(widget) || qobject_cast<QScrollArea*>(widget); }))
		return fail(QStringLiteral("the Tab order after a run is %1").arg(names.join(QStringLiteral(", "))));
	if (!tableEdge.startsWith(QLatin1String("#315a70")) || canvasEdge != QLatin1String("#8fbcd4#8fbcd4"))
		return fail(QStringLiteral("the focus frame of the Run Results table is %1 and that of the network view %2").arg(tableEdge, canvasEdge));
	// A second result window does not open on top of the first, which is still open.
	w.buildPerTrainDiagram(0);
	DiagramWindow* speedWindow = newestWindow(w);
	w.showDelayDiagram();
	DiagramWindow* delayWindow = newestWindow(w);
	QApplication::processEvents();
	const bool cascaded = speedWindow && delayWindow && speedWindow != delayWindow && speedWindow->pos() != delayWindow->pos();
	for (DiagramWindow* resultWindow : {delayWindow, speedWindow})
		if (resultWindow)
			resultWindow->close();
	// The offscreen platform activates no other window when the active one closes.
	w.activateWindow();
	QApplication::processEvents();
	if (!cascaded)
		return fail(QStringLiteral("a second result window opens at the place of the first"));

	// The same run with its first part dropped.
	// Every second of the run goes into a history that holds all of it and into one whose budget is a byte short of that,
	// which has to drop its first interval. Neither has a train source while it records, so the payload of the first is
	// the recorded part.
	constexpr int keyframeSeconds = 60;
	GuiReplayHistory everything(GuiReplayHistory::payloadLimit, keyframeSeconds);
	for (int time = first; time <= last; ++time)
		everything.record(w.m_completedReplay.at(time));
	GuiReplayHistory kept(everything.payloadBytes() - 1, keyframeSeconds);
	for (int time = first; time <= last; ++time)
		kept.record(w.m_completedReplay.at(time));
	if (everything.truncated() || !kept.truncated() || kept.intervalCount() < 2 || kept.firstTime() <= first || kept.lastTime() != last)
		return fail(QStringLiteral("a history with a budget a byte short did not drop only its first part"));

	GuiReplayHistory run = std::move(w.m_completedReplay);
	kept.setTrains(run.trains());
	w.m_completedReplay = std::move(kept);
	w.showReplayBar();
	const auto droppedRow = [&w, last]() -> QString {
		const int from = w.m_completedReplay.firstTime();
		// The second text and the tooltip of Start for a start clock.
		const auto words = [from](long long offset) {
			const QString start = QString::fromStdString(formatSimTime(from, offset));
			const QString sentence = QStringLiteral("Replay starts at %1. Earlier times did not fit in memory.").arg(start);
			return std::make_pair(sentence, QStringLiteral("Go to the start of the replay (%1)").arg(start));
		};
		const auto [dropped, tip] = words(w.m_runController->m_startOffsetSeconds);
		const auto clock = [&w](int time) { return QString::fromStdString(formatSimTime(time, w.m_runController->m_startOffsetSeconds)); };
		if (!replaySliderCovers(w, from, last))
			return QStringLiteral("the slider does not cover %1 to %2 s").arg(from).arg(last);
		if (w.m_replayLabel->text() != QStringLiteral("Replay") || w.m_replayCoverageLabel->text() != dropped
			|| w.m_replayCoverageLabel->isHidden())
			return QStringLiteral("the row says '%1' and '%2'").arg(w.m_replayLabel->text(), w.m_replayCoverageLabel->text());
		if (w.m_replayStartButton->toolTip() != tip)
			return QStringLiteral("Start says '%1'").arg(w.m_replayStartButton->toolTip());
		const QString row = w.m_replayCoverageLabel->text();
		w.m_replayStartButton->click();
		if (w.m_replayRequestedTime != from || !w.m_snapshot || w.m_snapshot->timestep != from || w.m_replaySlider->value() != from
			|| w.m_replayLabel->text() != clock(from) || w.m_replayCoverageLabel->text() != dropped)
			return QStringLiteral("Start did not go to %1 s, the row says '%2' and '%3'").arg(from).arg(w.m_replayLabel->text(), w.m_replayCoverageLabel->text());
		w.seekReplay(0);
		if (w.m_replayRequestedTime != from || w.m_snapshot->timestep != from)
			return QStringLiteral("a time before the kept interval did not select %1 s").arg(from);
		w.m_replaySlider->setValue(last);
		if (w.m_replayRequestedTime != last || w.m_snapshot->timestep != last || w.m_replayLabel->text() != clock(last)
			|| w.m_replayCoverageLabel->text() != dropped)
			return QStringLiteral("the end of the slider did not select %1 s, the row says '%2' and '%3'")
				.arg(last)
				.arg(w.m_replayLabel->text(), w.m_replayCoverageLabel->text());
		// The long sentence has the width of the row to itself, and the row keeps its size while the selection moves.
		const QSize size = replayRowSizeAt(w, from);
		const QSize sizeAtEnd = replayRowSizeAt(w, last);
		if (sizeAtEnd != size)
			return QStringLiteral("the row with a dropped first part is %1 x %2 at %3 s and %4 x %5 at %6 s (slider width x row height)")
				.arg(size.width())
				.arg(size.height())
				.arg(from)
				.arg(sizeAtEnd.width())
				.arg(sizeAtEnd.height())
				.arg(last);
		w.seekReplay(last);
		// A change of the start time moves the clock in the label, the sentence and the tooltip.
		const long long offsetBefore = w.m_runController->m_startOffsetSeconds;
		w.setStartOffset(offsetBefore + 3600);
		const auto [movedSentence, movedTip] = words(offsetBefore + 3600);
		const bool moved = w.m_replayLabel->text() == clock(last) && w.m_replayCoverageLabel->text() == movedSentence
			&& w.m_replayStartButton->toolTip() == movedTip && movedTip != tip;
		w.setStartOffset(offsetBefore);
		if (!moved || w.m_replayLabel->text() != clock(last) || w.m_replayCoverageLabel->text() != dropped || w.m_replayStartButton->toolTip() != tip)
			return QStringLiteral("a change of the start time did not move the clock in the row");
		std::fprintf(stdout, "E2E_REPLAY_ROW_DROPPED_OK from=%d label=\"%s\" start_tooltip=\"%s\" slider_width=%d row_height=%d\n", from, qPrintable(row),
			qPrintable(tip), size.width(), size.height());
		std::fflush(stdout);
		return QString();
	};
	QString problem = droppedRow();

	// A run of which not one frame fits.
	const auto unavailableRow = [&w]() -> QString {
		GuiReplayHistory refused(1u << 20);
		auto large = std::make_shared<GuiSimulationSnapshot>();
		large->platforms.resize(1);
		large->platforms.front().platformId = std::string(2u << 20, 'x');
		refused.record(large);
		w.m_completedReplay = std::move(refused);
		w.m_replayBar->hide();
		w.showReplayBar();
		const QString expected = QStringLiteral("This run is too large to replay.");
		if (!w.m_completedReplay.oversize() || !w.m_completedReplay.empty() || !w.m_replayBar->isVisible() || w.m_replayLabel->text() != QStringLiteral("No replay")
			|| w.m_replayCoverageLabel->text() != expected || w.m_replaySlider->isEnabled() || w.m_replayPlayButton->isEnabled()
			|| w.m_replayStartButton->toolTip() != QStringLiteral("Go to the start of the run"))
			return QStringLiteral("the row says '%1' and '%2', the slider is %3, Play is %4, Start says '%5'")
				.arg(w.m_replayLabel->text(), w.m_replayCoverageLabel->text(), w.m_replaySlider->isEnabled() ? "enabled" : "disabled",
					w.m_replayPlayButton->isEnabled() ? "enabled" : "disabled", w.m_replayStartButton->toolTip());
		// The slider shows no interval of the run before it.
		if (w.m_replaySlider->minimum() != 0 || w.m_replaySlider->maximum() != 0 || w.m_replaySlider->value() != 0)
			return QStringLiteral("the slider still covers %1 to %2 s with the handle at %3 s")
				.arg(w.m_replaySlider->minimum())
				.arg(w.m_replaySlider->maximum())
				.arg(w.m_replaySlider->value());
		std::fprintf(stdout, "E2E_REPLAY_ROW_UNAVAILABLE_OK label=\"No replay\" coverage=\"%s\"\n", qPrintable(expected));
		std::fflush(stdout);
		return QString();
	};
	if (!problem.isEmpty()) {
		problem = QStringLiteral("history with a dropped first part: ") + problem;
	} else {
		problem = unavailableRow();
		if (!problem.isEmpty())
			problem = QStringLiteral("history that cannot be replayed: ") + problem;
	}

	w.m_completedReplay = std::move(run);
	w.showReplayBar();
	w.seekReplay(middle);
	return problem.isEmpty() ? true : fail(problem);
}

// A signal at a level without signals shows only while it fails. Selects one at a
// second of its failure and goes on to the last second, when the failure has ended:
// the signal has left the canvas but is still selected, so the entries of its menu
// have to work, and none shows an aspect. Returns the entries that are wrong.
QStringList MainWindowTestAccess::checkMenuAfterFailure(MainWindow& w, SignalItem* signal, int failedTime) {
	w.seekReplay(failedTime);
	w.scene->select(signal);
	w.seekReplay(w.m_completedReplay.lastTime());
	w.m_inspector->dock()->hide();
	w.networkView->zoomBy(8.0);
	w.scene->requestKeyboardContextMenu();
	const QList<QAction*> menu = w.m_sceneContextMenu ? w.m_sceneContextMenu->actions() : QList<QAction*>();
	QStringList wrong;
	for (const QAction* entry : menu)
		if (!entry->icon().isNull())
			wrong << entry->text() + " (icon)";
	const auto trigger = [&menu](const QString& name) {
		for (QAction* entry : menu)
			if (entry->text() == name)
				entry->trigger();
	};
	trigger("Copy signal location");
	if (QApplication::clipboard()->text() != signal->inspectionIdentity() + (signal->reversedDirection ? ", facing left" : ", facing right"))
		wrong << "Copy signal location";
	trigger("Copy section ID");
	if (QApplication::clipboard()->text().toStdString() != signal->sectionAheadId)
		wrong << "Copy section ID";
	trigger("Center in view");
	const QPoint place = w.networkView->mapFromScene(signal->sceneBoundingRect().center());
	if (QLineF(place, w.networkView->viewport()->rect().center()).length() > 2.0)
		wrong << "Center in view";
	trigger("Show details");
	if (!w.m_inspector->dock()->isVisible())
		wrong << "Show details";
	w.closeSceneContextMenu();
	return wrong;
}

// Checks the signal heads against the frames of the replay once the run is
// over: the final live frame, then every replay second backwards and forwards.
// QEGTRAIN_E2E_SIGNAL_HEADS names what the run has to show: "levels" (heads take
// stop, caution and proceed and return to proceed), "failure" (the same, and
// failed heads exactly while a section is blocked), "none" (every head
// unavailable) or "any".
void MainWindowTestAccess::runReplaySignals(MainWindow& w) {
	SignalHeadsState& live = signalHeadsState();
	const QString expected = qEnvironmentVariable("QEGTRAIN_E2E_SIGNAL_HEADS");
	const auto fail = [&live](const QString& why) {
		live.failed = true;
		std::fprintf(stderr, "E2E_SIGNAL_HEADS_FAIL: %s\n", qPrintable(why));
		QCoreApplication::exit(2);
	};
	if (live.failed)
		return;
	if (w.m_completedReplay.empty() || w.m_presenter->runSignals().isEmpty() || !w.m_snapshot)
		return fail(QStringLiteral("no replay or no signal heads"));
	if (live.nextPause < live.pauseSteps.size())
		return fail(QStringLiteral("the run ended before the pause at step %1").arg(live.pauseSteps[live.nextPause]));
	const auto finalFrame = w.m_snapshot;
	if (!signalHeadsShow(w.m_presenter->runSignals(), *finalFrame))
		return fail(QStringLiteral("heads do not show the final live frame"));
	std::set<int> frames;
	std::map<const SignalItem*, bool> restricted;
	SignalItem* shownByFailure = nullptr;
	int shownByFailureTime = 0;
	long stops = 0, cautions = 0, proceeds = 0, unavailable = 0, failedHeads = 0;
	int returned = 0, differFromFinal = 0, failedFrames = 0, blockedFrames = 0, seeks = 0;
	for (const bool backwards : {true, false}) {
		for (int step = 0; step <= w.m_completedReplay.lastTime() - w.m_completedReplay.firstTime(); ++step) {
			const int time = backwards ? w.m_completedReplay.lastTime() - step : w.m_completedReplay.firstTime() + step;
			w.seekReplay(time);
			const auto frame = w.m_completedReplay.at(time);
			bool anyFailed = false;
			bool anyBlocked = false;
			if (!frame || w.m_snapshot != frame || !signalHeadsShow(w.m_presenter->runSignals(), *frame))
				return fail(QStringLiteral("heads do not show the replay frame of second %1").arg(time));
			if (!signalFailuresAreBlocked(w.m_presenter->runSignals(), *frame, anyFailed, anyBlocked))
				return fail(QStringLiteral("a failed head stands on a section that is not blocked in second %1").arg(time));
			++seeks;
			differFromFinal += signalHeadsShow(w.m_presenter->runSignals(), *finalFrame) ? 0 : 1;
			if (!backwards) {
				for (const SignalItem* head : w.m_presenter->runSignals()) {
					const SignalCueKind cue = classifySignalCue(head->aspectCode());
					if (head->failed() || cue == SignalCueKind::Stop || cue == SignalCueKind::Caution)
						restricted[head] = true;
					else if (cue == SignalCueKind::Proceed && restricted[head]) {
						restricted[head] = false;
						++returned;
					}
				}
			} else if (frames.insert(frame->timestep).second) {
				failedFrames += anyFailed ? 1 : 0;
				blockedFrames += anyBlocked ? 1 : 0;
				for (SignalItem* head : w.m_presenter->runSignals()) {
					const SignalCueKind cue = classifySignalCue(head->aspectCode());
					if (head->failed() && head->levelMark() == SignalMark::None) {
						shownByFailure = head;
						shownByFailureTime = time;
					}
					failedHeads += head->failed() ? 1 : 0;
					stops += !head->failed() && cue == SignalCueKind::Stop;
					cautions += !head->failed() && cue == SignalCueKind::Caution;
					proceeds += !head->failed() && cue == SignalCueKind::Proceed;
					unavailable += !head->failed() && cue == SignalCueKind::Neutral;
				}
			}
		}
	}
	const auto boards = std::count_if(w.m_presenter->runSignals().cbegin(), w.m_presenter->runSignals().cend(),
		[](const SignalItem* head) { return head->levelMark() == SignalMark::MarkerBoard; });
	const bool moving = stops > 0 && cautions > 0 && proceeds > 0 && returned > 0 && differFromFinal > 0;
	const bool nothing = stops + cautions + proceeds + failedHeads == 0 && unavailable > 0 && differFromFinal == 0;
	const bool failing = failedFrames > 0 && failedFrames == blockedFrames && failedFrames < static_cast<int>(frames.size());
	QString problem;
	if (expected == QLatin1String("levels") && (!moving || failedHeads != 0))
		problem = QStringLiteral("the heads did not go through stop, caution and proceed and back");
	else if (expected == QLatin1String("failure") && (!moving || !failing || live.failedRenders == 0))
		problem = QStringLiteral("the failed heads do not match the window of the failure");
	else if (expected == QLatin1String("none") && !nothing)
		problem = QStringLiteral("a head shows more than unavailable in a scene without a signalling level");
	const QString summary = QStringLiteral("mode=%1 seeks=%2 frames=%3 stop=%4 caution=%5 proceed=%6 unavailable=%7 failed=%8 returned=%9 "
										   "differFromFinal=%10 failedFrames=%11 blockedFrames=%12 liveRenders=%13 liveFailedRenders=%14 pauses=%15 "
										   "boards=%16")
								.arg(expected)
								.arg(seeks)
								.arg(frames.size())
								.arg(stops)
								.arg(cautions)
								.arg(proceeds)
								.arg(unavailable)
								.arg(failedHeads)
								.arg(returned)
								.arg(differFromFinal)
								.arg(failedFrames)
								.arg(blockedFrames)
								.arg(live.renders)
								.arg(live.failedRenders)
								.arg(live.pauseSteps.size())
								.arg(boards);
	if (!problem.isEmpty())
		return fail(problem + QLatin1Char(' ') + summary);
	if (shownByFailure && !shownByFailure->failed()) {
		const QStringList wrong = checkMenuAfterFailure(w, shownByFailure, shownByFailureTime);
		if (!wrong.isEmpty())
			return fail(QStringLiteral("after its failure the menu of the selected signal is wrong in: %1").arg(wrong.join(QStringLiteral(", "))));
		std::fprintf(stdout, "E2E_SIGNAL_MENU_OK\n");
	}
	std::fprintf(stdout, "E2E_SIGNAL_HEADS_OK %s\n", qPrintable(summary));
	std::fflush(stdout);
	QCoreApplication::exit(0);
}
