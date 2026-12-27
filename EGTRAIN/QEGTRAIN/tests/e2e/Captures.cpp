#include "tests/e2e/MainWindowTestAccess.h"
#include "tests/e2e/StopCells.h"

#include "simulation/GuiSimulationSnapshot.h"
#include "app/MainWindowSupport.h"
#include "app/MainWindowTestHooks.h"
#include "app/PassengerMonitorDock.h"
#include "diagrams/DelayAnalysisWindow.h"
#include "diagrams/DiagramWindow.h"
#include "diagrams/TrainKeyList.h"
#include "editors/CaseSettingsPanel.h"
#include "editors/CompositionPanel.h"
#include "editors/DwellModelPanel.h"
#include "editors/IncidentPanel.h"
#include "editors/InfrastructurePanel.h"
#include "editors/ScenarioPanel.h"
#include "editors/ServiceConnectionPanel.h"
#include "editors/ServicePanel.h"
#include "editors/TimetableStopsPanel.h"
#include "editors/TimetableSwitchPanel.h"
#include "editors/TimetableVariantPanel.h"
#include "editors/TrainUnitPanel.h"
#include "editors/TransferConnectionPanel.h"
#include "graphics/NetworkPresenter.h"
#include "graphics/NetworkScene.h"
#include "graphics/NetworkView.h"
#include "graphics/items/NetworkMarkItem.h"
#include "graphics/items/PlatformItem.h"
#include "graphics/items/StationOverlayItem.h"
#include "graphics/items/TrackOverlayItem.h"
#include "graphics/items/TrainBodyItem.h"
#include "graphics/items/TrainItemGroup.h"
#include "simulation/SimulationWorker.h"
#include "widgets/CaseChooserDialog.h"
#include "ui_MainWindow.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGroupBox>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QModelIndex>
#include <QGraphicsSceneContextMenuEvent>
#include <QImage>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLineEdit>
#include <QList>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMetaObject>
#include <QPainter>
#include <QPixmap>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QRectF>
#include <QRgb>
#include <QScrollArea>
#include <QScrollBar>
#include <QSize>
#include <QSplitter>
#include <QString>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <vector>

namespace {

// The size of a picture of a window. Dialogs keep the size they open with.
const QSize kWindowSize(1200, 750);
// The step at which the picture of a run in progress is taken, and the zoom of the view that follows a train.
constexpr int kProgressStep = 2450;
constexpr double kFollowZoom = 25.0;
// The step at which the run of Milano_Brescia is paused for the picture of the README, 06:45:40 with the base time 06:28:20,
// and the zoom of the view, which 13 clicks on Zoom In give from Fit. The view is centred this many pixels below the marker
// of Treviglio Ovest, where the tracks of the line are.
constexpr int kReadmeStep = 1040;
const double kReadmeZoom = std::pow(1.15, 13);
constexpr double kReadmeBelow = 90.0;
// The trains that Speed / distance shows. With all of them the lines overlap so much that the order in which they are
// drawn, which changes from run to run, changes a tenth of the picture.
constexpr int kShownTrains = 6;
// The headway that gives the express of Paimpol its second run, and the zoom of the view on the arc whose speed limit
// the how-to lowers.
constexpr double kSecondRunHeadway = 3600.0;
constexpr double kArcZoom = 20.0;
// The second of the replay of Paimpol that the picture of the passengers shows, 07:36:40 with the base time 07:10:40, and
// the zoom of the view on Guingamp, where 269 people wait then. The all-stops train reaches the station at 07:36:56.
constexpr int kPassengerReplaySecond = 1560;
constexpr double kPassengerZoom = 50.0;
constexpr double kPassengerBarsMargin = 12.0;
// The second of the replay of Paimpol whose context menu of a train the how-to shows, 08:11:20, while
// Guin-Paim-ALL-STOPS-1-1 stands at Pontrieaux_Halte (it arrives at 3623 s and leaves at 3693 s).
constexpr int kReplayMenuSecond = 3640;
// The second of the replay of Paimpol that the picture of the Passenger Monitor shows, 08:20:40, the width of the dock, and
// the zoom of the view at which the passengers of a platform show as figures in the narrower view.
constexpr int kMonitorReplaySecond = 4200;
constexpr int kMonitorDockWidth = 430;
constexpr double kMonitorZoom = 100.0;
// The track works of the pictures of scenarios.md: three sections of B0 next to Guingamp, closed or restricted to
// kRestrictionKmh from 08:30:00 to 09:30:00 (4760 s to 8360 s of the run, which starts at 07:10:40). The pictures show the
// replay at kTrackWorksSecond, 08:56:00, zoomed in on the stretch, where Guin-Paim-ALL-STOPS-3-1, which leaves Guingamp at
// 6289 s, then runs at 40 km/h under the restriction. With the closure that train does not run.
const std::array<const char*, 3> kTrackWorksSections = {"B0 0.230 to 0.310 km", "B0 0.310 to 0.610 km", "B0 0.610 to 0.910 km"};
constexpr double kTrackWorksStart = 4760.0;
constexpr double kTrackWorksEnd = 8360.0;
constexpr double kRestrictionKmh = 40.0;
constexpr int kTrackWorksSecond = 6320;
constexpr double kTrackWorksZoom = 30.0;
// The second of the replay of Waterloo_Surbiton that shows two signalling levels at the same place, 07:41:25, and the zoom
// of the view. S1-BR455 stands at Clapham Junction from 2466 s to 2496 s. At Level 3 the train behind it stands there from
// 2476 s as well, with the other two close behind, and at Level 2 it arrives at 2497 s. The view is centred before the
// station, at this share of the way back to Waterloo, so that it holds all four trains.
constexpr int kLevelsReplaySecond = 2485;
constexpr double kLevelsZoom = 17.0;
constexpr double kLevelsBack = 0.05;
// The pause between two steps, and between two looks at a step that waits.
constexpr int kStepPauseMs = 300;
constexpr int kPollMs = 50;
// The longest the captures may take before the run fails.
constexpr int kTimeoutMs = 280000;
// A picture that differs from its reference in more than this share of its pixels is reported. Colour channels that
// differ by no more than kShadeTolerance count as the same.
constexpr double kChangedShare = 0.02;
constexpr int kShadeTolerance = 32;

// The steps of the capture run. A step returns true when it is done, and false when it waits and has to be called again.
struct CaptureRun {
	std::vector<std::function<bool()>> steps;
	std::size_t next = 0;
	bool finished = false;
	QString folder;
	QJsonArray manifest;
};

CaptureRun captureRun;

// Ends the run with the reason. It returns false, for a step that returns its result.
bool failCaptures(const QString& reason) {
	if (captureRun.finished)
		return false;
	captureRun.finished = true;
	std::fprintf(stderr, "E2E_CAPTURE_FAIL: %s\n", reason.toUtf8().constData());
	std::fflush(stderr);
	QCoreApplication::exit(2);
	return false;
}

// Lets layouts and queued paints catch up with what a step changed.
void settle() {
	for (int round = 0; round < 3; ++round) {
		QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
		QApplication::processEvents();
	}
}

// Saves a picture under its name in the capture folder and lists it in the manifest.
bool saveCapture(const QPixmap& picture, const QString& name, const QString& caseName, const QString& state) {
	if (picture.devicePixelRatio() != 1.0)
		return failCaptures(QStringLiteral("%1 has a device pixel ratio of %2").arg(name).arg(picture.devicePixelRatio()));
	if (!picture.save(QDir(captureRun.folder).filePath(name)))
		return failCaptures(QStringLiteral("cannot save ") + name);
	captureRun.manifest.append(QJsonObject{{"file", name}, {"case", caseName}, {"state", state}, {"width", picture.width()},
		{"height", picture.height()}, {"version", QCoreApplication::applicationVersion()}});
	std::fprintf(stdout, "E2E_CAPTURE_SAVED %s\n", name.toUtf8().constData());
	std::fflush(stdout);
	return true;
}

// The picture of a window with an open menu drawn on it at this place of the window. The menu itself stands elsewhere,
// because it keeps to the offscreen screen, which is smaller than the window.
QPixmap withMenu(QWidget& window, QMenu& menu, const QPoint& at) {
	QPixmap picture = window.grab();
	QPainter painter(&picture);
	painter.drawPixmap(at, menu.grab());
	return picture;
}

// The share of the pixels that differ between two pictures. A pixel is the same when the reference has a pixel of nearly
// its colour at its place or next to it: from run to run, a chart or a table can come out one pixel apart and draw its
// lines a shade lighter or darker. Pictures of different sizes differ everywhere.
double changedShare(const QImage& taken, const QImage& reference) {
	if (taken.size() != reference.size() || taken.isNull())
		return 1.0;
	const QImage a = taken.convertToFormat(QImage::Format_RGB32);
	const QImage b = reference.convertToFormat(QImage::Format_RGB32);
	const auto similar = [](QRgb p, QRgb q) {
		return std::abs(qRed(p) - qRed(q)) <= kShadeTolerance && std::abs(qGreen(p) - qGreen(q)) <= kShadeTolerance
			&& std::abs(qBlue(p) - qBlue(q)) <= kShadeTolerance;
	};
	const auto sameNearby = [&a, &b, similar](int x, int y) {
		for (int dy = -1; dy <= 1; ++dy)
			for (int dx = -1; dx <= 1; ++dx)
				if (b.valid(x + dx, y + dy) && similar(a.pixel(x, y), b.pixel(x + dx, y + dy)))
					return true;
		return false;
	};
	long long changed = 0;
	for (int y = 0; y < a.height(); ++y)
		for (int x = 0; x < a.width(); ++x)
			changed += sameNearby(x, y) ? 0 : 1;
	return static_cast<double>(changed) / (static_cast<double>(a.width()) * a.height());
}

// Compares the pictures with the ones that the manifest in the reference folder lists, other than those taken by hand. It
// prints a line for each picture that is missing, has another size than the manifest says, or differs in too many pixels.
bool compareWithReference(const QString& reference) {
	QFile file(QDir(reference).filePath(QStringLiteral("captures.json")));
	if (!file.open(QIODevice::ReadOnly))
		return failCaptures(QStringLiteral("cannot read ") + file.fileName());
	const QJsonArray entries = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("captures")).toArray();
	for (const QJsonValue& value : entries) {
		const QJsonObject entry = value.toObject();
		if (entry.contains(QStringLiteral("manual")))
			continue;
		const QString name = entry.value(QStringLiteral("file")).toString();
		const QImage taken(QDir(captureRun.folder).filePath(name));
		const QSize listed(entry.value(QStringLiteral("width")).toInt(), entry.value(QStringLiteral("height")).toInt());
		if (taken.isNull()) {
			std::fprintf(stdout, "E2E_CAPTURE_MISSING %s was not taken\n", name.toUtf8().constData());
		} else if (taken.size() != listed) {
			std::fprintf(stdout, "E2E_CAPTURE_SIZE %s is %dx%d px, captures.json says %dx%d\n", name.toUtf8().constData(),
				taken.width(), taken.height(), listed.width(), listed.height());
		} else {
			const double share = changedShare(taken, QImage(QDir(reference).filePath(name)));
			if (share > kChangedShare)
				std::fprintf(stdout, "E2E_CAPTURE_CHANGED %s differs in %.1f%% of its pixels\n", name.toUtf8().constData(),
					share * 100.0);
		}
	}
	std::fflush(stdout);
	return true;
}

void finishCaptures() {
	QFile file(QDir(captureRun.folder).filePath(QStringLiteral("captures.json")));
	if (!file.open(QIODevice::WriteOnly)
		|| file.write(QJsonDocument(QJsonObject{{"captures", captureRun.manifest}}).toJson()) < 0) {
		failCaptures(QStringLiteral("cannot write ") + file.fileName());
		return;
	}
	file.close();
	const QString reference = qEnvironmentVariable("QEGTRAIN_E2E_CAPTURE_COMPARE");
	if (!reference.isEmpty() && !compareWithReference(reference))
		return;
	captureRun.finished = true;
	std::fprintf(stdout, "E2E_CAPTURES_OK %d\n", static_cast<int>(captureRun.manifest.size()));
	std::fflush(stdout);
	QCoreApplication::exit(0);
}

void advanceCaptures(QWidget& window) {
	if (captureRun.finished)
		return;
	if (captureRun.next == captureRun.steps.size()) {
		finishCaptures();
		return;
	}
	const bool done = captureRun.steps[captureRun.next]();
	if (done)
		++captureRun.next;
	QTimer::singleShot(done ? kStepPauseMs : kPollMs, &window, [&window] { advanceCaptures(window); });
}

// Calls act with the dialog that find returns once it shows, from the event loop of the dialog. act has to close it. The
// timer stops once act has run, so a timer that still runs after the call that opens the dialog means it did not open.
QPointer<QTimer> whenShown(QWidget& window, const std::function<QDialog*()>& find, const std::function<void(QDialog&)>& act) {
	auto* poll = new QTimer(&window);
	QObject::connect(poll, &QTimer::timeout, &window, [poll, find, act] {
		QDialog* dialog = find();
		if (!dialog || !dialog->isVisible())
			return;
		poll->stop();
		settle();
		act(*dialog);
	});
	poll->start(25);
	return poll;
}

bool dialogOpened(QPointer<QTimer> poll, const QString& what) {
	const bool shown = poll && !poll->isActive();
	delete poll.data();
	if (!shown)
		failCaptures(what + QStringLiteral(" did not open"));
	return shown;
}

// Selects the tab with this text in each tab widget below root that has one.
void showTab(QWidget* root, const QString& text) {
	for (QTabWidget* tabs : root->findChildren<QTabWidget*>())
		for (int index = 0; index < tabs->count(); ++index)
			if (tabs->tabText(index) == text)
				tabs->setCurrentIndex(index);
	settle();
}

bool editLine(QLineEdit* edit, const QString& value) {
	if (!edit)
		return false;
	edit->setFocus(Qt::OtherFocusReason);
	edit->setText(value);
	QMetaObject::invokeMethod(edit, "editingFinished", Qt::DirectConnection);
	edit->clearFocus();
	settle();
	return edit->text() == value;
}

bool editNumber(QDoubleSpinBox* edit, double value) {
	if (!edit)
		return false;
	edit->setValue(value);
	QMetaObject::invokeMethod(edit, "editingFinished", Qt::DirectConnection);
	settle();
	return edit->value() == value;
}

// Chooses the item whose data is this text, or else the first whose text starts with it.
bool chooseText(QComboBox* combo, const QString& text) {
	int index = combo ? combo->findData(text) : -1;
	if (index < 0 && combo)
		index = combo->findText(text, Qt::MatchStartsWith);
	if (index < 0)
		return false;
	combo->setCurrentIndex(index);
	settle();
	return true;
}

// Scrolls the nearest scroll area around the widget until it shows the widget, as Tab does when it reaches it.
void scrollIntoView(QWidget* widget) {
	for (QWidget* parent = widget->parentWidget(); parent; parent = parent->parentWidget())
		if (auto* area = qobject_cast<QScrollArea*>(parent)) {
			area->ensureWidgetVisible(widget);
			break;
		}
	settle();
}

// Widens a dock, as a drag of its edge does, until its content fits without a horizontal scroll bar.
void widenToContent(QMainWindow& window, QDockWidget* dock) {
	settle();
	const auto* area = qobject_cast<QScrollArea*>(dock->widget());
	const int missing = area ? area->horizontalScrollBar()->maximum() : 0;
	if (missing > 0)
		window.resizeDocks({dock}, {dock->width() + missing}, Qt::Horizontal);
	settle();
}

int rowWithText(const QTableWidget* table, int column, const QString& text) {
	for (int row = 0; row < table->rowCount(); ++row)
		if (table->item(row, column) && table->item(row, column)->text() == text)
			return row;
	return -1;
}

} // namespace

// Takes the pictures of docs/images into the folder that QEGTRAIN_E2E_CAPTURES names, with captures.json, which lists for
// each its case, its state, its size and the version of the program. The run starts with Netherlands loaded, opens
// Paimpol from Open a Case, runs it, edits it as the tutorial on modifying a case does, then opens and runs Milano_Brescia,
// builds the case of the tutorial on the smallest scene, opens, runs and edits Paimpol again as the recipes of the how-to
// page do, and opens it a third time to run the track works of the scenarios page. Then it opens Paimpol_closure and runs its
// regular timetable and its timetable switch, and last Waterloo_Surbiton, which it runs at three signalling levels. Nothing is
// saved to a case. With QEGTRAIN_E2E_CAPTURE_COMPARE it compares the pictures with the ones of that folder afterwards. The run
// prints E2E_CAPTURES_OK and exits with 0, or prints E2E_CAPTURE_FAIL with the reason and exits with 2.
void MainWindowTestAccess::runCaptures(MainWindow& w) {
	captureRun.folder = qEnvironmentVariable("QEGTRAIN_E2E_CAPTURES");
	if (!QDir().mkpath(captureRun.folder)) {
		failCaptures(QStringLiteral("cannot make the folder of QEGTRAIN_E2E_CAPTURES"));
		return;
	}
	QTimer::singleShot(kTimeoutMs, &w, [] {
		failCaptures(QStringLiteral("timed out at step %1").arg(captureRun.next));
	});
	const QString scenes = QFileInfo(w.m_session->m_sceneDir).absolutePath();

	const auto windowShot = [&w]() {
		w.resize(kWindowSize);
		settle();
		return w.grab();
	};
	// Shows these docks and Case and Layers, and hides the others.
	const auto showOnly = [&w](const QList<QDockWidget*>& docks) {
		for (QDockWidget* dock : w.findChildren<QDockWidget*>())
			if (dock->parentWidget() == &w)
				dock->setVisible(dock == w.m_caseLayersDock || docks.contains(dock));
		for (QDockWidget* dock : docks)
			dock->raise();
		settle();
	};
	const auto caseIs = [&w](const char* name) {
		return w.m_document->isLoaded() && w.m_document->model().name == name;
	};
	const auto runEnded = [&w]() { return !w.m_runController->running() && w.m_runController->resultsAvailable(); };
	// Widens the Scenarios dock, as a drag of its edge does, until its tab bar shows every tab.
	const auto showScenarioTabs = [&w] {
		settle();
		const auto* tabs = incidentDock(w)->findChild<QTabWidget*>(QStringLiteral("scenarioEditorTabs"));
		const int missing = tabs ? tabs->tabBar()->sizeHint().width() - tabs->tabBar()->width() : 0;
		if (missing > 0)
			w.resizeDocks({incidentDock(w)}, {incidentDock(w)->width() + missing}, Qt::Horizontal);
		settle();
	};
	// Follows the first train in the list of Follow whose name holds this text, and zooms in on it.
	const auto followTrain = [&w](const QString& text) {
		const int item = w.m_followTrainCombo->findText(text, Qt::MatchContains);
		if (item < 0)
			return false;
		const int train = w.m_followTrainCombo->itemData(item).toInt();
		w.setFollowTrain(train);
		w.networkView->zoomBy(kFollowZoom / w.networkView->zoomRatio());
		if (const TrainItemGroup* group = w.resolveTrainItem(train))
			w.networkView->centerOn(group->sceneBoundingRect().center());
		settle();
		return w.m_followAction->isChecked();
	};
	// True once the run on screen waits before this step, so that a pause holds it after that step. The nearer the step, the
	// longer the run waits before each one.
	const auto runWaitsBefore = [&w](int step) {
		SimulationWorker* worker = w.m_runController->worker();
		if (!worker || !w.m_snapshot)
			return false;
		const int left = step - w.m_snapshot->timestep;
		worker->setDelayMs(1000 / std::clamp(left, 2, 1000));
		return left <= 1;
	};
	const auto runStandsAt = [&w](int step) { return w.m_snapshot && w.m_snapshot->timestep >= step; };
	// Where the view draws the station with this name.
	const auto stationPlace = [&w](const QString& station) {
		for (const StationOverlayItem* overlay : w.m_presenter->stationOverlays())
			if (overlay->displayName() == station)
				return overlay->scenePos();
		return QPointF();
	};
	// Selects a row of the table of an infrastructure panel as a click does, so that Delete is enabled and the row has the
	// colour of a focused table, with no editor open on one of its cells. Clearing the current cell first closes an editor
	// that an earlier edit left open.
	const auto selectRow = [](InfrastructurePanel* panel, int row) {
		QTableWidget* table = panel->table();
		const QAbstractItemView::EditTriggers triggers = table->editTriggers();
		table->setEditTriggers(QAbstractItemView::NoEditTriggers);
		table->setCurrentIndex(QModelIndex());
		table->selectionModel()->setCurrentIndex(table->model()->index(row, 0),
			QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
		table->setFocus(Qt::MouseFocusReason);
		table->setEditTriggers(triggers);
		settle();
		return panel->deleteButton()->isEnabled();
	};
	const auto facet = [&w](const char* name) {
		const int index = infrastructurePanel(w)->facetCombo()->findData(QString::fromLatin1(name));
		infrastructurePanel(w)->facetCombo()->setCurrentIndex(index);
		settle();
		return index >= 0;
	};
	const auto addRows = [&w, facet](const char* name, int count) {
		if (!facet(name))
			return false;
		for (int row = 0; row < count; ++row) {
			infrastructurePanel(w)->addButton()->click();
			settle();
		}
		return true;
	};
	const auto setCell = [&w](int row, int column, const QString& value) {
		QTableWidgetItem* item = infrastructurePanel(w)->table()->item(row, column);
		if (!item)
			return false;
		infrastructurePanel(w)->table()->setCurrentCell(row, column);
		item->setText(value);
		settle();
		return true;
	};
	// Adds a stop with Add Stop, with a planned arrival or departure when the time is not negative.
	const auto addStop = [&w](const char* station, const char* platform, int arrival, int departure) {
		SceneStop stop;
		stop.stationId = station;
		stop.platformId = platform;
		stop.hasPlannedArrival = arrival >= 0;
		stop.plannedArrivalSeconds = arrival;
		stop.hasPlannedDeparture = departure >= 0;
		stop.plannedDepartureSeconds = departure;
		const bool added = StopCells::add(*timetableStopsPanel(w), *timetableStopsPanel(w)->addButton(), stop) >= 0;
		settle();
		return added;
	};

	auto& steps = captureRun.steps;

	// Getting started: Open a Case over Netherlands, with Paimpol selected, and then the main window with Paimpol.
	steps.push_back([&w] {
		w.resize(kWindowSize);
		const QPointer<QTimer> poll = whenShown(
			w, [&w] { return w.findChild<QDialog*>(QStringLiteral("caseChooserDialog")); },
			[](QDialog& dialog) {
				auto& chooser = static_cast<CaseChooserDialog&>(dialog);
				const QList<QListWidgetItem*> rows = chooser.list()->findItems(QStringLiteral("Paimpol"), Qt::MatchExactly);
				if (rows.isEmpty()) {
					failCaptures(QStringLiteral("Open a Case lists no Paimpol"));
					dialog.reject();
					return;
				}
				chooser.list()->setCurrentItem(rows.first());
				settle();
				if (saveCapture(dialog.grab(), QStringLiteral("getting-started-open-a-case.png"), QStringLiteral("Netherlands"),
						QStringLiteral("Open a Case over the loaded case, with Paimpol selected")))
					chooser.openButton()->click();
				else
					dialog.reject();
			});
		w.showStartupChooser();
		return dialogOpened(poll, QStringLiteral("Open a Case"));
	});
	steps.push_back([caseIs] { return caseIs("Paimpol"); });
	steps.push_back([&w, windowShot] {
		w.fitView();
		return saveCapture(windowShot(), QStringLiteral("getting-started-main-window.png"), QStringLiteral("Paimpol"),
			QStringLiteral("loaded and not run, whole network in view"));
	});

	// The dialog Run simulation, and the run, which is paused for a moment at kProgressStep with Follow on the express.
	steps.push_back([&w] {
		mainWindowTestHooks().askRunReview = true;
		const QPointer<QTimer> poll = whenShown(
			w, [&w] { return w.findChild<QDialog*>(QStringLiteral("runReviewDialog")); },
			[](QDialog& dialog) {
				if (saveCapture(dialog.grab(), QStringLiteral("getting-started-run-simulation.png"), QStringLiteral("Paimpol"),
						QStringLiteral("Run simulation of baseline, Run details closed")))
					dialog.findChild<QPushButton*>(QStringLiteral("runReviewRunButton"))->click();
				else
					dialog.reject();
			});
		w.m_runController->runCurrent();
		mainWindowTestHooks().askRunReview = false;
		return dialogOpened(poll, QStringLiteral("Run simulation"));
	});
	steps.push_back([&w, followTrain, runWaitsBefore] {
		const bool waits = runWaitsBefore(kProgressStep);
		if (w.m_snapshot && !w.m_followAction->isChecked())
			followTrain(QStringLiteral("EXPRESS"));
		if (!waits)
			return false;
		w.m_runController->worker()->requestPause();
		return true;
	});
	steps.push_back([runStandsAt] { return runStandsAt(kProgressStep); });
	steps.push_back([] { return true; }); // the follow camera comes to rest
	steps.push_back([&w, windowShot] {
		SimulationWorker* worker = w.m_runController->worker();
		if (!worker)
			return failCaptures(QStringLiteral("the run of Paimpol ended before it was paused"));
		const bool saved = saveCapture(windowShot(), QStringLiteral("getting-started-run-in-progress.png"), QStringLiteral("Paimpol"),
			QStringLiteral("run of baseline held at step %1, Follow on the express").arg(kProgressStep));
		worker->setDelayMs(0);
		worker->requestResume();
		return saved;
	});
	steps.push_back(runEnded);

	// The results: the menu Open result view of Run Results, and the context menu of a train in the replay at
	// kReplayMenuSecond.
	steps.push_back([&w, showOnly] {
		QDockWidget* results = w.m_runResultsPanel->dock();
		showOnly({results});
		// The dock grows until it shows all its parts, the passenger summary and the buttons under it among them, with one
		// row of the table.
		if (const auto* scroll = qobject_cast<const QScrollArea*>(results->widget())) {
			const int missing = scroll->widget()->minimumSizeHint().height() - scroll->viewport()->height();
			if (missing > 0)
				w.resizeDocks({results}, {results->height() + missing}, Qt::Vertical);
			settle();
		}
		w.fitView();
		auto* button = w.findChild<QToolButton*>(QStringLiteral("runResultsViewsButton"));
		if (!button || !button->menu())
			return failCaptures(QStringLiteral("Run Results has no Open result view"));
		button->menu()->popup(button->mapToGlobal(QPoint(0, button->height())));
		settle();
		// The menu opens above the button, as it does when there is no room below.
		const QPoint above = button->mapTo(&w, QPoint(0, -button->menu()->height()));
		const bool saved = saveCapture(withMenu(w, *button->menu(), above), QStringLiteral("getting-started-run-results.png"), QStringLiteral("Paimpol"),
			QStringLiteral("completed run of baseline, Open result view menu open"));
		button->menu()->close();
		return saved;
	});
	steps.push_back([&w, followTrain] {
		w.m_replaySlider->setValue(kReplayMenuSecond);
		settle();
		return followTrain(QStringLiteral("ALL-STOPS-1-1")) || failCaptures(QStringLiteral("Follow does not offer the stopping train"));
	});
	steps.push_back([&w] {
		const TrainBodyItem* body = nullptr;
		for (const TrainItemGroup* train : w.m_presenter->runTrains())
			if (train && train->isVisible() && train->trainPolygonItemList
				&& QString::fromStdString(train->trainDescription).contains(QStringLiteral("ALL-STOPS-1-1")))
				for (const TrainBodyItem* candidate : *train->trainPolygonItemList)
					if (!body && candidate->isVisible())
						body = candidate;
		if (!body)
			return failCaptures(QStringLiteral("the stopping train of Paimpol is not drawn at %1 s of the replay").arg(kReplayMenuSecond));
		const QPointF center = body->sceneBoundingRect().center();
		QGraphicsSceneContextMenuEvent event(QEvent::GraphicsSceneContextMenu);
		event.setReason(QGraphicsSceneContextMenuEvent::Mouse);
		event.setScenePos(center);
		// The menu opens a little below and right of the train, so that the train stays in view.
		const QPoint below = w.networkView->mapFromScene(center) + QPoint(12, 12);
		event.setScreenPos(w.networkView->viewport()->mapToGlobal(below));
		event.setWidget(w.networkView->viewport());
		w.scene->contextMenuEvent(&event);
		settle();
		if (!w.m_sceneContextMenu)
			return failCaptures(QStringLiteral("the stopping train has no context menu"));
		const bool saved = saveCapture(withMenu(w, *w.m_sceneContextMenu, w.networkView->viewport()->mapTo(&w, below)),
			QStringLiteral("how-to-replay-menu.png"), QStringLiteral("Paimpol"),
			QStringLiteral("replay at %1 s, Follow on Guin-Paim-ALL-STOPS-1-1 standing at Pontrieaux_Halte, its context menu open").arg(kReplayMenuSecond));
		w.m_sceneContextMenu->close();
		return saved;
	});

	// The passengers: Paimpol runs again with the Passengers layer on, and the replay at kPassengerReplaySecond shows the
	// platforms of Guingamp as gauges with the card of the station open. The layer goes off again, as the other pictures
	// show it.
	steps.push_back([&w] {
		w.m_passengerLayerCheck->setChecked(true);
		w.m_followAction->setChecked(false);
		w.m_runController->runCurrent();
		return true;
	});
	steps.push_back(runEnded);
	steps.push_back([&w, showOnly] {
		// Run Results opens when the run ends.
		showOnly({});
		w.fitView();
		w.m_replaySlider->setValue(kPassengerReplaySecond);
		settle();
		// The platform bars of Guingamp, which stand on its tracks; the mark of the station stands above them.
		QRectF bars;
		for (QGraphicsItem* item : w.scene->items())
			if (const auto* platform = dynamic_cast<const PlatformItem*>(item))
				if (platform->stationId == "Guingamp")
					bars = bars.united(platform->sceneBoundingRect());
		if (bars.isNull())
			return failCaptures(QStringLiteral("the view of Paimpol has no platform of Guingamp"));
		w.networkView->zoomBy(kPassengerZoom / w.networkView->zoomRatio());
		// The bars go in the lower part of the view, so that the card of the station has room above them.
		w.networkView->centerOnExactly(QPointF(bars.center().x(), bars.top() - kPassengerBarsMargin / std::abs(w.networkView->transform().m11())));
		settle();
		w.m_presenter->openStationCallout(QStringLiteral("Guingamp"), w.m_snapshot.get());
		settle();
		return w.m_presenter->stationCallout(QStringLiteral("Guingamp")) != nullptr
			|| failCaptures(QStringLiteral("the card of Guingamp did not open at second %1 of the replay").arg(kPassengerReplaySecond));
	});
	steps.push_back([&w, windowShot] {
		const bool saved = saveCapture(windowShot(), QStringLiteral("how-to-passengers.png"), QStringLiteral("Paimpol"),
			QStringLiteral("replay at 07:36:40 with Passengers on, zoomed in on Guingamp, its station card open"));
		w.m_presenter->closeStationCallouts();
		w.fitView();
		settle();
		return saved;
	});
	// Follow a passenger: the Passenger Monitor in the replay at kMonitorReplaySecond, with the first passenger that the
	// search for left behind finds and its History.
	steps.push_back([&w, showOnly, windowShot] {
		PassengerMonitorDock* monitor = w.m_passengerMonitor;
		w.m_replaySlider->setValue(kMonitorReplaySecond);
		showOnly({monitor->dock()});
		w.resizeDocks({monitor->dock()}, {kMonitorDockWidth}, Qt::Horizontal);
		w.fitView();
		settle();
		monitor->searchEdit()->setText(QStringLiteral("left behind"));
		QMetaObject::invokeMethod(monitor->searchEdit(), "returnPressed", Qt::DirectConnection);
		settle();
		if (monitor->matchesTable()->rowCount() == 0)
			return failCaptures(QStringLiteral("the Passenger Monitor finds nobody left behind at second %1 of the replay").arg(kMonitorReplaySecond));
		monitor->matchesTable()->selectRow(0);
		settle();
		showTab(monitor->dock(), QStringLiteral("History"));
		// Follow keeps the view on the ring of the passenger once the view is zoomed in from Fit.
		w.networkView->zoomBy(kMonitorZoom / w.networkView->zoomRatio());
		monitor->followCheck()->setChecked(true);
		settle();
		if (!monitor->following())
			return failCaptures(QStringLiteral("the Passenger Monitor does not follow the passenger"));
		return true;
	});
	steps.push_back([&w, windowShot] {
		PassengerMonitorDock* monitor = w.m_passengerMonitor;
		const bool saved = saveCapture(windowShot(), QStringLiteral("how-to-passenger-monitor.png"), QStringLiteral("Paimpol"),
			QStringLiteral("replay at 08:20:40 with Passengers on, Passenger Monitor 430 px wide on the first passenger found for "
						   "left behind, its History open, Follow on"));
		monitor->followCheck()->setChecked(false);
		monitor->dock()->hide();
		w.m_passengerLayerCheck->setChecked(false);
		w.fitView();
		settle();
		return saved;
	});

	// Modify a case: the case gets the name of the copy, then the minimum dwell of the express at Pontrieaux in its open cell,
	// which becomes 180 s, and the warning that this gives in Case Validation.
	steps.push_back([&w] {
		if (!editLine(caseSettingsPanel(w)->nameEdit(), QStringLiteral("Paimpol practice")))
			return failCaptures(QStringLiteral("the case could not be named Paimpol practice"));
		w.revealEditorDock(serviceDock(w));
		const QList<QListWidgetItem*> services = servicePanel(w)->listWidget()->findItems(QStringLiteral("Guin-Paim-EXPRESS-1"), Qt::MatchExactly);
		if (services.isEmpty())
			return failCaptures(QStringLiteral("Services lists no Guin-Paim-EXPRESS-1"));
		servicePanel(w)->listWidget()->setCurrentItem(services.first());
		showTab(serviceDock(w), QStringLiteral("Timetable"));
		TimetableStopsPanel* stops = timetableStopsPanel(w);
		const int row = rowWithText(stops->table(), StopCells::Station, QStringLiteral("Pontrieaux"));
		if (row < 0)
			return failCaptures(QStringLiteral("the express has no stop Pontrieaux"));
		if (!StopCells::open(*stops, row, StopCells::Dwell))
			return failCaptures(QStringLiteral("the minimum dwell at Pontrieaux did not open"));
		settle();
		return saveCapture(stops->grab(), QStringLiteral("tutorial-modify-edit-timetable-stop.png"), QStringLiteral("Paimpol"),
				   QStringLiteral("the timetable of Guin-Paim-EXPRESS-1 as committed, the cell of the minimum dwell at Pontrieaux open"))
			&& (StopCells::enter(*stops, row, StopCells::Dwell, QStringLiteral("180"))
				|| failCaptures(QStringLiteral("the minimum dwell at Pontrieaux did not become 180 s")));
	});
	steps.push_back([&w, showOnly, windowShot] {
		showOnly({w.m_validationDock});
		return saveCapture(windowShot(), QStringLiteral("how-to-scene-validation.png"), QStringLiteral("Paimpol"),
			QStringLiteral("Case Validation after the dwell at Pontrieaux became 180 s"));
	});

	// Modify a case: the scenario Express breakdown with its incident, after a run of baseline that is the delay baseline.
	steps.push_back([&w, showOnly] {
		showOnly({incidentDock(w), w.m_runResultsPanel->dock()});
		w.revealEditorDock(incidentDock(w));
		scenarioPanel(w)->listWidget()->setCurrentRow(0);
		scenarioPanel(w)->duplicateButton()->click();
		settle();
		bool ok = editLine(scenarioPanel(w)->nameEdit(), QStringLiteral("Express breakdown"));
		showTab(incidentDock(w), QStringLiteral("Incidents"));
		incidentPanel(w)->addButton()->click();
		settle();
		ok = ok && chooseText(incidentPanel(w)->typeCombo(), QStringLiteral("Train breakdown"))
			&& chooseText(incidentPanel(w)->targetCombo(), QStringLiteral("Guin-Paim-EXPRESS-1-1 (route route6, +10 s)"))
			&& editNumber(incidentPanel(w)->startSecondsEdit(), 900);
		incidentPanel(w)->hasEndSecondsCheck()->setChecked(true);
		ok = ok && editNumber(incidentPanel(w)->endSecondsEdit(), 1200);
		if (!ok)
			return failCaptures(QStringLiteral("the incident of Express breakdown could not be entered"));
		// The tutorial saves the case here. Saving is not needed for the pictures, and the case on disk stays as it is.
		w.m_runSelection.clearModifiedScenarios();
		w.m_document->markSaved();
		scenarioPanel(w)->listWidget()->setCurrentRow(0);
		settle();
		w.m_runController->runCurrent();
		return true;
	});
	steps.push_back(runEnded);
	steps.push_back([&w, showOnly, showScenarioTabs, windowShot] {
		w.m_runController->setDelayBaseline();
		scenarioPanel(w)->listWidget()->setCurrentRow(1);
		showOnly({incidentDock(w), w.m_runResultsPanel->dock()});
		showTab(incidentDock(w), QStringLiteral("Scenario"));
		showScenarioTabs();
		return saveCapture(windowShot(), QStringLiteral("tutorial-modify-incident-baseline.png"), QStringLiteral("Paimpol"),
			QStringLiteral("Express breakdown selected after a run of baseline set the delay baseline"));
	});

	// The README: a run of Milano_Brescia paused at kReadmeStep with the speed at 100x, and its Speed / distance window after
	// the run.
	steps.push_back([&w, scenes] {
		w.m_document->markSaved();
		return w.openSceneDirectory(QDir(scenes).filePath(QStringLiteral("Milano_Brescia"))) || failCaptures(QStringLiteral("cannot open Milano_Brescia"));
	});
	steps.push_back([caseIs] { return caseIs("Milano_Brescia"); });
	steps.push_back([&w, showOnly] {
		showOnly({});
		// At full speed the run could pass the step before the first look at it.
		w.m_speedSlider->setValue(kMaxStepDelayMs - 2);
		w.m_runController->runCurrent();
		return true;
	});
	steps.push_back([&w, runWaitsBefore] {
		if (!runWaitsBefore(kReadmeStep))
			return false;
		w.ui->actionSimulationPause->trigger();
		return true;
	});
	steps.push_back([runStandsAt] { return runStandsAt(kReadmeStep); });
	steps.push_back([&w, windowShot, stationPlace] {
		w.m_speedSlider->setValue(kMaxStepDelayMs - 10);
		w.networkView->zoomBy(kReadmeZoom / w.networkView->zoomRatio());
		w.networkView->centerOn(stationPlace(QStringLiteral("Treviglio Ovest")) + QPointF(0.0, kReadmeBelow / w.networkView->transform().m22()));
		const bool saved = saveCapture(windowShot(), QStringLiteral("readme-main-window.png"), QStringLiteral("Milano_Brescia"),
			QStringLiteral("run of baseline paused at 06:45:40 with the speed at 100x, zoomed in on Treviglio Ovest"));
		w.m_speedSlider->setValue(kMaxStepDelayMs);
		w.ui->actionSimulationPause->trigger();
		return saved;
	});
	steps.push_back(runEnded);
	steps.push_back([&w] {
		w.buildPerTrainDiagram(0);
		const QList<DiagramWindow*> diagrams = w.findChildren<DiagramWindow*>();
		if (diagrams.isEmpty())
			return failCaptures(QStringLiteral("Speed / distance did not open"));
		// The window would keep to the offscreen screen, which is 800 by 600 pixels.
		DiagramWindow* diagram = diagrams.last();
		auto* trains = diagram->findChild<TrainKeyList*>();
		if (!trains)
			return failCaptures(QStringLiteral("Speed / distance has no list of trains"));
		const QStringList ids = trains->trainIds();
		for (int row = kShownTrains; row < ids.size(); ++row)
			trains->setTrainVisible(ids[row], false);
		diagram->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
		diagram->resize(kWindowSize);
		settle();
		const bool saved = saveCapture(diagram->grab(), QStringLiteral("case-studies-speed-distance.png"), QStringLiteral("Milano_Brescia"),
			QStringLiteral("Speed / distance of the first six trains after a run of baseline"));
		diagram->close();
		return saved;
	});

	// The smallest scene: a new case, built as the tutorial builds it.
	steps.push_back([&w] {
		w.m_document->markSaved();
		w.m_newSceneAction->trigger();
		return true;
	});
	steps.push_back([&w, showOnly, windowShot, addRows, selectRow] {
		const bool built = editLine(caseSettingsPanel(w)->nameEdit(), QStringLiteral("Minimal line")) && addRows("tracks", 1) && addRows("nodes", 3);
		showOnly({infrastructureDock(w)});
		return built && selectRow(infrastructurePanel(w), 2)
			? saveCapture(windowShot(), QStringLiteral("tutorial-minimal-nodes.png"), QStringLiteral("Minimal line"),
				  QStringLiteral("new case with one track and three nodes, Infrastructure on Nodes"))
			: failCaptures(QStringLiteral("the track and nodes of Minimal line could not be added and selected"));
	});
	steps.push_back([&w, windowShot, facet, addRows, setCell, selectRow] {
		bool built = addRows("arcs", 2) && facet("blocks");
		const int track = infrastructurePanel(w)->blockTrackFilterCombo()->findData(QStringLiteral("track"));
		infrastructurePanel(w)->blockTrackFilterCombo()->setCurrentIndex(track);
		built = built && track >= 0 && addRows("blocks", 2) && addRows("stations", 2) && addRows("platforms", 2)
			&& setCell(1, 0, QStringLiteral("station_2")) && setCell(0, 3, QStringLiteral("node")) && setCell(1, 3, QStringLiteral("node_3"));
		if (!built || !selectRow(infrastructurePanel(w), 1))
			return failCaptures(QStringLiteral("the arcs, blocks, stations and platforms of Minimal line could not be added and selected"));
		// Width (m), the last column, is beyond the width of the dock. The dock is widened, as a drag of its edge does, until
		// the table shows every column, and gets its width back after the picture.
		QDockWidget* dock = infrastructureDock(w);
		const QHeaderView* columns = infrastructurePanel(w)->table()->horizontalHeader();
		const int width = dock->width();
		w.resizeDocks({dock}, {width + std::max(0, columns->length() - columns->width())}, Qt::Horizontal);
		settle();
		const bool saved = saveCapture(windowShot(), QStringLiteral("tutorial-minimal-platforms.png"), QStringLiteral("Minimal line"),
			QStringLiteral("two stations with a platform at each end node, Infrastructure on Platforms"));
		w.resizeDocks({dock}, {width}, Qt::Horizontal);
		settle();
		return saved;
	});
	// The signalling area and the route are added on their tabs of the Signalling dock.
	steps.push_back([&w] {
		const auto addRow = [&w](InfrastructurePanel* panel) {
			w.revealEditorDock(w.m_editorDocks.frontInfrastructurePanel(panel));
			panel->addButton()->click();
			settle();
		};
		addRow(signallingAreasPanel(w));
		auto* system = qobject_cast<QComboBox*>(signallingAreasPanel(w)->table()->cellWidget(0, 3));
		bool built = system && chooseText(system, QStringLiteral("0 ATB fixed block"));
		addRow(routesPanel(w));
		for (const QString& section : {QStringLiteral("track 0.000 to 1.000 km"), QStringLiteral("track 1.000 to 2.000 km")}) {
			built = built && chooseText(routesPanel(w)->routeSectionCatalogCombo(), section);
			routesPanel(w)->addRouteSectionButton()->click();
			settle();
		}
		return built || failCaptures(QStringLiteral("the signalling and route of Minimal line could not be added"));
	});
	// The placeholder unit SLT_Sprinter of Assignment_Gvc_Gdg_Ut, as the tutorial copies it.
	steps.push_back([&w] {
		w.revealEditorDock(trainUnitDock(w));
		trainUnitPanel(w)->addButton()->click();
		settle();
		const std::array<double, 9> physical = {151000, 0, 0, 36.111111111111, 0.75, 1.45, 0.004, 0.75, 70};
		for (std::size_t field = 0; field < trainUnitPanel(w)->physicalEdits().size(); ++field)
			trainUnitPanel(w)->physicalEdits()[field]->setValue(physical[field]);
		const std::array<std::array<double, 5>, 2> traction = {
			{{0, 8.611111111111, 209000, 0, 0}, {8.611111111111, 36.111111111111, 324607.2915, -17671.4923, 292.9005}}};
		for (int row = 0; row < 2; ++row) {
			trainUnitPanel(w)->addTractionRowButton()->click();
			settle();
			for (int column = 0; column < 5; ++column) {
				QTableWidgetItem* tractionCell = trainUnitPanel(w)->tractionTable()->item(row, column);
				if (!tractionCell)
					return failCaptures(QStringLiteral("the traction table of new_train_unit has no row %1").arg(row + 1));
				tractionCell->setData(Qt::EditRole, traction[static_cast<std::size_t>(row)][static_cast<std::size_t>(column)]);
			}
		}
		settle();
		w.revealEditorDock(compositionDock(w));
		compositionPanel(w)->addButton()->click();
		settle();
		const QPointer<QTimer> poll = whenShown(
			w, [] { return qobject_cast<QDialog*>(QApplication::activeModalWidget()); },
			[](QDialog& dialog) {
				auto* input = qobject_cast<QInputDialog*>(&dialog);
				if (!input) {
					dialog.reject();
					return;
				}
				input->setTextValue(QStringLiteral("new_train_unit"));
				dialog.accept();
			});
		compositionPanel(w)->addUnitButton()->click();
		return dialogOpened(poll, QStringLiteral("Add Rolling Stock Unit"));
	});
	steps.push_back([&w, showOnly, windowShot, addStop] {
		w.revealEditorDock(serviceDock(w));
		servicePanel(w)->addButton()->click();
		settle();
		if (!chooseText(servicePanel(w)->compositionCombo(), QStringLiteral("new_composition"))
			|| !chooseText(servicePanel(w)->routeCombo(), QStringLiteral("route")))
			return failCaptures(QStringLiteral("new_service cannot take new_composition and route"));
		showTab(serviceDock(w), QStringLiteral("Timetable"));
		if (!addStop("station", "platform", -1, 120) || !addStop("station_2", "platform_2", 250, -1))
			return failCaptures(QStringLiteral("the stops of new_service could not be added"));
		showOnly({trainUnitDock(w), compositionDock(w), serviceDock(w)});
		w.resizeDocks({serviceDock(w)}, {760}, Qt::Horizontal);
		// The table keeps the focus after the last cell, which draws a ring around that cell.
		if (QWidget* focused = QApplication::focusWidget())
			focused->clearFocus();
		return saveCapture(windowShot(), QStringLiteral("tutorial-minimal-service.png"), QStringLiteral("Minimal line"),
			QStringLiteral("the finished case, Services on its tab Services, on the timetable of new_service"));
	});

	// How-to: the recipes, on Paimpol as it is committed. A run of baseline gives Train paths, and then the express gets a
	// second run, a new service is added, an arc gets a lower speed limit and a copy of baseline gets an incident.
	steps.push_back([&w, scenes] {
		w.m_document->markSaved();
		return w.openSceneDirectory(QDir(scenes).filePath(QStringLiteral("Paimpol"))) || failCaptures(QStringLiteral("cannot open Paimpol again"));
	});
	steps.push_back([caseIs] { return caseIs("Paimpol"); });
	steps.push_back([&w, showOnly] {
		showOnly({});
		w.m_runController->runCurrent();
		return true;
	});
	steps.push_back(runEnded);
	steps.push_back([&w] {
		// A scripted run suppresses the dialog Reference route, so the chart follows the first route of the run.
		w.m_resultViews->displayTrainPathDiagrams();
		const QList<DiagramWindow*> diagrams = w.findChildren<DiagramWindow*>();
		if (diagrams.isEmpty())
			return failCaptures(QStringLiteral("Train paths did not open"));
		DiagramWindow* diagram = diagrams.last();
		diagram->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
		diagram->resize(kWindowSize);
		settle();
		// A train name can be wider than the panel, which then cuts it short. The panel is widened, as a drag of the
		// splitter does, until the list of trains shows the whole names.
		auto* splitter = diagram->findChild<QSplitter*>(QStringLiteral("resultSplitter"));
		auto* trains = diagram->findChild<TrainKeyList*>();
		if (!splitter || splitter->count() != 2 || !trains)
			return failCaptures(QStringLiteral("Train paths has no panel with a list of trains"));
		const QTreeWidget* names = trains->tree();
		// QTreeView keeps its override protected; the one of QAbstractItemView is public.
		const int wider = std::max(0, static_cast<const QAbstractItemView*>(names)->sizeHintForColumn(0) - names->columnWidth(0));
		const QList<int> sizes = splitter->sizes();
		splitter->setSizes({sizes[0] - wider, sizes[1] + wider});
		settle();
		bool saved = saveCapture(diagram->grab(), QStringLiteral("how-to-train-paths.png"), QStringLiteral("Paimpol"),
			QStringLiteral("Train paths after a run of baseline, on the first route of the run"));
		// The same chart in the display mode Passenger load.
		auto* load = diagram->findChild<QRadioButton*>(QStringLiteral("diagramMode_load"));
		if (saved && (!load || !load->isEnabled()))
			saved = failCaptures(QStringLiteral("Train paths offers no Passenger load"));
		if (saved) {
			load->setChecked(true);
			settle();
			saved = saveCapture(diagram->grab(), QStringLiteral("diagram-train-paths-passenger-load.png"), QStringLiteral("Paimpol"),
				QStringLiteral("Train paths after a run of baseline, on the first route of the run, Display on Passenger load"));
		}
		diagram->close();
		return saved;
	});
	steps.push_back([&w, showOnly, windowShot] {
		w.revealEditorDock(serviceDock(w));
		const QList<QListWidgetItem*> services = servicePanel(w)->listWidget()->findItems(QStringLiteral("Guin-Paim-EXPRESS-1"), Qt::MatchExactly);
		if (services.isEmpty())
			return failCaptures(QStringLiteral("Services lists no Guin-Paim-EXPRESS-1"));
		servicePanel(w)->listWidget()->setCurrentItem(services.first());
		showTab(serviceDock(w), QStringLiteral("Service"));
		servicePanel(w)->hasRepeatCountCheck()->setChecked(true);
		settle();
		const bool repeated = editNumber(servicePanel(w)->headwaySecondsEdit(), kSecondRunHeadway)
			&& editLine(servicePanel(w)->repeatCountEdit(), QStringLiteral("2"));
		showTab(serviceDock(w), QStringLiteral("Run occurrences"));
		showOnly({serviceDock(w)});
		w.resizeDocks({serviceDock(w)}, {760}, Qt::Horizontal);
		// The seven other services run once and the express twice.
		return repeated && servicePanel(w)->occurrenceTable()->rowCount() == 9
			? saveCapture(windowShot(), QStringLiteral("how-to-add-a-train.png"), QStringLiteral("Paimpol"),
				  QStringLiteral("the express repeated after 3600 s for 2 runs, Services on its tab Services, on Run occurrences"))
			: failCaptures(QStringLiteral("the express could not be given a second run"));
	});
	steps.push_back([&w, showOnly, windowShot, addStop] {
		servicePanel(w)->addButton()->click();
		settle();
		if (!chooseText(servicePanel(w)->compositionCombo(), QStringLiteral("Draisy"))
			|| !chooseText(servicePanel(w)->routeCombo(), QStringLiteral("route6")))
			return failCaptures(QStringLiteral("new_service cannot take Draisy and route6"));
		showTab(serviceDock(w), QStringLiteral("Timetable"));
		if (!addStop("Guingamp", "Guingamp.platform.1", -1, 5000)
			|| !addStop("Paimpol", "Paimpol.platform.1", 7599, -1))
			return failCaptures(QStringLiteral("the stops of new_service could not be added"));
		showTab(serviceDock(w), QStringLiteral("Service"));
		showOnly({serviceDock(w)});
		w.resizeDocks({serviceDock(w)}, {760}, Qt::Horizontal);
		return saveCapture(windowShot(), QStringLiteral("how-to-add-a-service.png"), QStringLiteral("Paimpol"),
			QStringLiteral("new_service on route6 with stops at Guingamp and Paimpol, Services on its tab Services, on Service with Standby unticked"));
	});
	steps.push_back([&w, facet] {
		w.revealEditorDock(infrastructureDock(w));
		if (!facet("arcs"))
			return failCaptures(QStringLiteral("Infrastructure has no arcs"));
		// The clear button of the field fades in during the pause before the next step.
		infrastructurePanel(w)->filterEdit()->setText(QStringLiteral("B0.arc.226"));
		return true;
	});
	steps.push_back([&w, showOnly, windowShot, setCell, selectRow] {
		const int row = rowWithText(infrastructurePanel(w)->table(), 0, QStringLiteral("B0.arc.226"));
		const bool edited = row >= 0 && setCell(row, 6, QStringLiteral("8.333333333")) && selectRow(infrastructurePanel(w), row);
		showOnly({infrastructureDock(w)});
		w.resizeDocks({infrastructureDock(w)}, {760}, Qt::Horizontal);
		w.resize(kWindowSize);
		settle();
		// Speed limit (m/s) is the last column, beyond the width of the dock.
		infrastructurePanel(w)->table()->scrollTo(infrastructurePanel(w)->table()->model()->index(row, 6));
		const NetworkMarkItem* mark = w.m_presenter->selectionMark();
		if (!edited || !mark)
			return failCaptures(QStringLiteral("the speed limit of B0.arc.226 could not be changed and marked"));
		w.networkView->zoomBy(kArcZoom / w.networkView->zoomRatio());
		w.networkView->centerOn(mark->sceneBoundingRect().center());
		return saveCapture(windowShot(), QStringLiteral("how-to-change-infrastructure.png"), QStringLiteral("Paimpol"),
			QStringLiteral("Infrastructure on Arcs filtered to B0.arc.226, its speed limit 8.333333333 m/s, marked on the view"));
	});
	steps.push_back([&w, showOnly, showScenarioTabs, windowShot] {
		// No row of Infrastructure is selected, so the view marks no arc, and the whole line is in view again for the picture
		// of the incident.
		infrastructurePanel(w)->table()->setCurrentCell(-1, -1);
		w.networkView->fitToTopology();
		w.revealEditorDock(incidentDock(w));
		scenarioPanel(w)->listWidget()->setCurrentRow(0);
		scenarioPanel(w)->duplicateButton()->click();
		settle();
		bool ok = editLine(scenarioPanel(w)->nameEdit(), QStringLiteral("Express breakdown"));
		showTab(incidentDock(w), QStringLiteral("Incidents"));
		incidentPanel(w)->addButton()->click();
		settle();
		ok = ok && chooseText(incidentPanel(w)->typeCombo(), QStringLiteral("Train breakdown"))
			&& chooseText(incidentPanel(w)->targetCombo(), QStringLiteral("Guin-Paim-EXPRESS-1-1 (route route6, +10 s)"))
			&& editNumber(incidentPanel(w)->startSecondsEdit(), 900);
		incidentPanel(w)->hasEndSecondsCheck()->setChecked(true);
		ok = ok && editNumber(incidentPanel(w)->endSecondsEdit(), 1200);
		showOnly({incidentDock(w)});
		w.resizeDocks({incidentDock(w)}, {480}, Qt::Horizontal);
		showScenarioTabs();
		// The form scrolls when it is taller than the dock. It is scrolled to show Terminate at destination.
		scrollIntoView(incidentPanel(w)->terminateAtDestinationCheck());
		if (w.m_presenter->selectionMark())
			return failCaptures(QStringLiteral("the view still marks a row of Infrastructure"));
		return ok ? saveCapture(windowShot(), QStringLiteral("how-to-add-an-incident.png"), QStringLiteral("Paimpol"),
						QStringLiteral("a train breakdown of the express from 900 s to 1200 s in Express breakdown, Scenarios on Incidents"))
				  : failCaptures(QStringLiteral("the incident of Express breakdown could not be entered"));
	});

	// Editing a case: the tab Dwell Time Model of Passengers with the default coefficients, and a rolling stock connection on
	// the tab Rolling stock connections of Services, by which the train of the first express continues as Paim-Guin-EXPRESS-4
	// at Paimpol.
	steps.push_back([&w, showOnly, windowShot] {
		w.revealEditorDock(passengerDock(w));
		showTab(passengerDock(w), QStringLiteral("Dwell Time Model"));
		showOnly({passengerDock(w)});
		w.resizeDocks({passengerDock(w)}, {760}, Qt::Horizontal);
		settle();
		auto* dwellModel = dwellModelPanel(w)->findChild<QGroupBox*>(QStringLiteral("dwellModelGroup"));
		if (!dwellModel)
			return failCaptures(QStringLiteral("Passengers has no group Dwell time model"));
		scrollIntoView(dwellModel);
		return saveCapture(windowShot(), QStringLiteral("editing-a-case-dwell-model.png"), QStringLiteral("Paimpol"),
			QStringLiteral("Passengers on Dwell Time Model, with the default coefficients and thresholds"));
	});
	steps.push_back([&w, showOnly, windowShot] {
		ServiceConnectionPanel* connections = w.m_editorDocks.serviceConnectionPanel();
		w.revealEditorDock(serviceDock(w));
		showTab(serviceDock(w), QStringLiteral("Rolling stock connections"));
		connections->addButton()->click();
		settle();
		const bool connected = chooseText(connections->fromServiceCombo(), QStringLiteral("Guin-Paim-EXPRESS-1"))
			&& chooseText(connections->toServiceCombo(), QStringLiteral("Paim-Guin-EXPRESS-4")) && connections->listWidget()->count() == 1;
		showOnly({serviceDock(w)});
		w.resizeDocks({serviceDock(w)}, {760}, Qt::Horizontal);
		return connected ? saveCapture(windowShot(), QStringLiteral("editing-a-case-connections.png"), QStringLiteral("Paimpol"),
							   QStringLiteral("Services on Rolling stock connections, Guin-Paim-EXPRESS-1 continuing as Paim-Guin-EXPRESS-4 at Paimpol"))
						 : failCaptures(QStringLiteral("the rolling stock connection of the express could not be added"));
	});
	// A transfer connection on the tab Transfer connections of Services, by which the stopping train Guin-Paim-ALL-STOPS-1 waits
	// at Pontrieaux for the express, whose passengers change there for the stations beyond.
	steps.push_back([&w, showOnly, windowShot] {
		TransferConnectionPanel* transfers = transferConnectionPanel(w);
		showTab(serviceDock(w), QStringLiteral("Transfer connections"));
		transfers->addButton()->click();
		settle();
		const bool connected = chooseText(transfers->fromServiceCombo(), QStringLiteral("Guin-Paim-EXPRESS-1"))
			&& chooseText(transfers->toServiceCombo(), QStringLiteral("Guin-Paim-ALL-STOPS-1"))
			&& chooseText(transfers->stationCombo(), QStringLiteral("Pontrieaux")) && transfers->listWidget()->count() == 1;
		showOnly({serviceDock(w)});
		w.resizeDocks({serviceDock(w)}, {760}, Qt::Horizontal);
		return connected ? saveCapture(windowShot(), QStringLiteral("editing-a-case-transfer-connections.png"), QStringLiteral("Paimpol"),
							   QStringLiteral("Services on Transfer connections, Guin-Paim-ALL-STOPS-1 waiting for Guin-Paim-EXPRESS-1 at Pontrieaux"))
						 : failCaptures(QStringLiteral("the transfer connection at Pontrieaux could not be added"));
	});
	// The Signalling dock on its tab Signalling System, and on its tab Routes with route14, from the loop at Tregonneau_Squiffiec
	// back to Guingamp, selected and marked on the view. The dock is narrower there, so that the view shows more of the line.
	steps.push_back([&w, showOnly, windowShot] {
		w.revealEditorDock(w.m_editorDocks.frontInfrastructurePanel(signallingAreasPanel(w)));
		showOnly({signallingDock(w)});
		w.resizeDocks({signallingDock(w)}, {760}, Qt::Horizontal);
		w.fitView();
		return saveCapture(windowShot(), QStringLiteral("editing-a-case-signalling.png"), QStringLiteral("Paimpol"),
			QStringLiteral("Signalling on Signalling System, one area for the whole network at 0 ATB fixed block"));
	});
	steps.push_back([&w, showOnly, windowShot, selectRow] {
		w.revealEditorDock(w.m_editorDocks.frontInfrastructurePanel(routesPanel(w)));
		showOnly({signallingDock(w)});
		w.resizeDocks({signallingDock(w)}, {560}, Qt::Horizontal);
		widenToContent(w, signallingDock(w));
		const int row = rowWithText(routesPanel(w)->table(), 0, QStringLiteral("route14"));
		const NetworkMarkItem* mark = row >= 0 && selectRow(routesPanel(w), row) ? w.m_presenter->selectionMark() : nullptr;
		if (!mark)
			return failCaptures(QStringLiteral("route14 could not be selected and marked"));
		// The route covers a quarter of the line, so the view zooms in from Fit until the mark fills most of its width.
		w.fitView();
		const QRectF marked = mark->sceneBoundingRect();
		w.networkView->zoomBy(0.8 * w.networkView->viewport()->width() / w.networkView->mapFromScene(marked).boundingRect().width());
		w.networkView->centerOn(marked.center());
		const bool saved = saveCapture(windowShot(), QStringLiteral("editing-a-case-routes.png"), QStringLiteral("Paimpol"),
			QStringLiteral("Signalling on Routes, route14 from Tregonneau_Squiffiec to Guingamp selected and marked on the view"));
		routesPanel(w)->table()->setCurrentCell(-1, -1);
		settle();
		return saved;
	});

	// Scenarios: Paimpol as it is committed, with a copy of baseline whose incident closes three sections of B0 and then
	// restricts their speed. Each is run, and the replay shows the stretch during the works with the map key.
	steps.push_back([&w, scenes] {
		w.m_document->markSaved();
		return w.openSceneDirectory(QDir(scenes).filePath(QStringLiteral("Paimpol"))) || failCaptures(QStringLiteral("cannot open Paimpol a third time"));
	});
	steps.push_back([&w, caseIs] { return caseIs("Paimpol") && scenarioPanel(w)->listWidget()->count() == 1; });
	steps.push_back([&w, showOnly] {
		showOnly({incidentDock(w)});
		w.revealEditorDock(incidentDock(w));
		scenarioPanel(w)->listWidget()->setCurrentRow(0);
		scenarioPanel(w)->duplicateButton()->click();
		settle();
		bool ok = editLine(scenarioPanel(w)->nameEdit(), QStringLiteral("Track works"));
		showTab(incidentDock(w), QStringLiteral("Incidents"));
		incidentPanel(w)->addButton()->click();
		settle();
		ok = ok && chooseText(incidentPanel(w)->typeCombo(), QStringLiteral("Track closure"));
		for (const char* section : kTrackWorksSections) {
			ok = ok && chooseText(incidentPanel(w)->closureSectionAddCombo(), QString::fromLatin1(section));
			incidentPanel(w)->addClosureSectionButton()->click();
			settle();
		}
		ok = ok && incidentPanel(w)->closureSectionsList()->count() == static_cast<int>(kTrackWorksSections.size())
			&& editNumber(incidentPanel(w)->startSecondsEdit(), kTrackWorksStart);
		incidentPanel(w)->hasEndSecondsCheck()->setChecked(true);
		ok = ok && editNumber(incidentPanel(w)->endSecondsEdit(), kTrackWorksEnd);
		if (!ok)
			return failCaptures(QStringLiteral("the track closure of Track works could not be entered"));
		w.m_runController->runCurrent();
		return true;
	});
	// The replay at kTrackWorksSecond, zoomed in on the stretch of the incident, with Case and Layers alone beside it.
	const auto trackWorksShot = [&w, showOnly, windowShot](TrackOverlayStyle style, const QString& name, const QString& state) {
		showOnly({});
		w.fitView();
		w.m_replaySlider->setValue(kTrackWorksSecond);
		settle();
		QRectF stretch;
		for (const TrackOverlayItem* band : w.m_presenter->trackOverlays(style))
			stretch = stretch.united(band->sceneBoundingRect());
		if (stretch.isNull())
			return failCaptures(name + QStringLiteral(" has no track works on the view"));
		w.networkView->zoomBy(kTrackWorksZoom / w.networkView->zoomRatio());
		w.networkView->centerOn(stretch.center());
		return saveCapture(windowShot(), name, QStringLiteral("Paimpol"), state);
	};
	steps.push_back(runEnded);
	steps.push_back([trackWorksShot] {
		return trackWorksShot(TrackOverlayStyle::TrackClosure, QStringLiteral("scenarios-track-closure.png"),
			QStringLiteral("replay of Track works at 08:56:00, three sections of B0 closed from 08:30:00 to 09:30:00, map key open"));
	});
	steps.push_back([&w, showOnly] {
		showOnly({incidentDock(w)});
		w.revealEditorDock(incidentDock(w));
		showTab(incidentDock(w), QStringLiteral("Incidents"));
		incidentPanel(w)->listWidget()->setCurrentRow(0);
		settle();
		const bool ok = chooseText(incidentPanel(w)->typeCombo(), QStringLiteral("Speed restriction"))
			&& incidentPanel(w)->closureSectionsList()->count() == static_cast<int>(kTrackWorksSections.size())
			&& editNumber(incidentPanel(w)->reducedSpeedKmhEdit(), kRestrictionKmh);
		if (!ok)
			return failCaptures(QStringLiteral("the track closure of Track works could not be made a speed restriction"));
		w.m_runController->runCurrent();
		return true;
	});
	steps.push_back(runEnded);
	steps.push_back([&w, trackWorksShot] {
		const bool saved = trackWorksShot(TrackOverlayStyle::SpeedRestriction, QStringLiteral("scenarios-speed-restriction.png"),
			QStringLiteral("replay of Track works at 08:56:00, three sections of B0 restricted to 40 km/h from 08:30:00 to 09:30:00, "
						   "map key open"));
		w.m_document->markSaved();
		return saved;
	});

	// Timetable switches: Paimpol_closure, whose scenario closure switches to the variant closure-pontrieaux-lancerf from 08:10
	// to 11:00. The variant, the switch, and the tab Transition of Delay analysis after a run of regular that is the delay
	// baseline and a run of closure.
	steps.push_back([&w, scenes] {
		return w.openSceneDirectory(QDir(scenes).filePath(QStringLiteral("Paimpol_closure"))) || failCaptures(QStringLiteral("cannot open Paimpol_closure"));
	});
	steps.push_back([&w, caseIs] { return caseIs("Paimpol_closure") && scenarioPanel(w)->listWidget()->count() == 2; });
	steps.push_back([&w, showOnly, windowShot] {
		QTableWidget* variants = w.m_editorDocks.timetableVariantPanel()->variantTable();
		w.revealEditorDock(serviceDock(w));
		showTab(serviceDock(w), QStringLiteral("Timetable variants"));
		showOnly({serviceDock(w)});
		w.resizeDocks({serviceDock(w)}, {760}, Qt::Horizontal);
		if (variants->rowCount() != 1)
			return failCaptures(QStringLiteral("Paimpol_closure does not have one timetable variant"));
		variants->selectRow(0);
		// The id and the name are wider than their columns, which are widened as a double-click on their edges does.
		variants->resizeColumnToContents(0);
		variants->resizeColumnToContents(1);
		settle();
		return saveCapture(windowShot(), QStringLiteral("editing-a-case-timetable-variants.png"), QStringLiteral("Paimpol_closure"),
			QStringLiteral("Services on Timetable variants, closure-pontrieaux-lancerf selected with the services it replaces"));
	});
	steps.push_back([&w, showOnly, windowShot] {
		TimetableSwitchPanel* switches = timetableSwitchPanel(w);
		w.revealEditorDock(incidentDock(w));
		scenarioPanel(w)->listWidget()->setCurrentRow(1);
		showTab(incidentDock(w), QStringLiteral("Timetable switches"));
		switches->listWidget()->setCurrentRow(0);
		switches->transitionList()->setCurrentRow(0);
		showOnly({incidentDock(w)});
		w.resizeDocks({incidentDock(w)}, {760}, Qt::Horizontal);
		// The tab scrolls on its own. It is scrolled to its top, so that the picture starts with the list of switches.
		scrollIntoView(switches->listWidget());
		return switches->selectedSwitch() && switches->transitionList()->count() == 2
			? saveCapture(windowShot(), QStringLiteral("scenarios-timetable-switches.png"), QStringLiteral("Paimpol_closure"),
				  QStringLiteral("Scenarios on Timetable switches of closure, its switch selected with its first transition"))
			: failCaptures(QStringLiteral("the timetable switch of closure is not shown with its two transitions"));
	});
	steps.push_back([&w, showOnly] {
		showOnly({});
		scenarioPanel(w)->listWidget()->setCurrentRow(0);
		settle();
		w.m_runController->runCurrent();
		return true;
	});
	steps.push_back(runEnded);
	steps.push_back([&w] {
		w.m_runController->setDelayBaseline();
		scenarioPanel(w)->listWidget()->setCurrentRow(1);
		settle();
		w.m_runController->runCurrent();
		return true;
	});
	steps.push_back(runEnded);
	steps.push_back([&w] {
		w.m_resultViews->showDelayComparison();
		DelayAnalysisWindow* analysis = nullptr;
		for (QDialog* dialog : w.findChildren<QDialog*>())
			if (auto* window = dynamic_cast<DelayAnalysisWindow*>(dialog); window && window->isVisible())
				analysis = window;
		if (!analysis)
			return failCaptures(QStringLiteral("Delay analysis did not open"));
		// The window would keep to the offscreen screen, which is 800 by 600 pixels.
		analysis->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
		analysis->resize(kWindowSize);
		showTab(analysis, QStringLiteral("Transition"));
		const auto* views = analysis->findChild<QTabWidget*>(QStringLiteral("delayTransitionViews"));
		const bool shown = views && views->isVisible() && views->tabText(views->currentIndex()) == QStringLiteral("Phases");
		const bool saved = shown ? saveCapture(analysis->grab(), QStringLiteral("delay-analysis-transition.png"), QStringLiteral("Paimpol_closure"),
									   QStringLiteral("Delay analysis of a run of closure against the baseline regular, on Transition, view Phases"))
								 : failCaptures(QStringLiteral("Delay analysis has no tab Transition with the view Phases"));
		analysis->close();
		w.m_document->markSaved();
		return saved;
	});

	// Signalling levels: Waterloo_Surbiton, whose scenarios differ only in their signalling. The section Signalling of the
	// scenario with the dynamic margin, the replay at kLevelsReplaySecond of ETCS Level 2 and of ETCS Level 3, and Train
	// separation after a run with the dynamic margin.
	steps.push_back([&w, scenes] {
		return w.openSceneDirectory(QDir(scenes).filePath(QStringLiteral("Waterloo_Surbiton"))) || failCaptures(QStringLiteral("cannot open Waterloo_Surbiton"));
	});
	steps.push_back([&w, caseIs] { return caseIs("Waterloo_Surbiton") && scenarioPanel(w)->listWidget()->count() == 4; });
	const auto selectScenario = [&w](const QString& name) {
		const QList<QListWidgetItem*> scenarios = scenarioPanel(w)->listWidget()->findItems(name, Qt::MatchStartsWith);
		if (scenarios.isEmpty())
			return failCaptures(QStringLiteral("Waterloo_Surbiton has no scenario ") + name);
		scenarioPanel(w)->listWidget()->setCurrentItem(scenarios.first());
		settle();
		return true;
	};
	const auto runScenario = [&w, showOnly, selectScenario](const QString& name) {
		showOnly({});
		if (!selectScenario(name))
			return false;
		w.m_runController->runCurrent();
		return true;
	};
	steps.push_back([&w, showOnly, showScenarioTabs, selectScenario, windowShot] {
		w.revealEditorDock(incidentDock(w));
		showOnly({incidentDock(w)});
		w.resizeDocks({incidentDock(w)}, {480}, Qt::Horizontal);
		showTab(incidentDock(w), QStringLiteral("Scenario"));
		showScenarioTabs();
		w.fitView();
		return selectScenario(QStringLiteral("Virtual coupling, dynamic margin"))
			&& saveCapture(windowShot(), QStringLiteral("scenarios-signalling.png"), QStringLiteral("Waterloo_Surbiton"),
				QStringLiteral("Scenarios on Scenario, Virtual coupling, dynamic margin with its signalling level and safety margin"));
	});
	// The replay at kLevelsReplaySecond, zoomed in on Clapham Junction, with Case and Layers alone beside it.
	const auto levelShot = [&w, showOnly, stationPlace, windowShot](const QString& name, const QString& state) {
		showOnly({});
		w.fitView();
		w.m_replaySlider->setValue(kLevelsReplaySecond);
		settle();
		w.m_followTrainCombo->setCurrentIndex(w.m_followTrainCombo->findText(QStringLiteral("S1-BR455"), Qt::MatchContains));
		const QPointF clapham = stationPlace(QStringLiteral("Clapham Junction")), waterloo = stationPlace(QStringLiteral("Waterloo"));
		if (clapham == waterloo)
			return failCaptures(QStringLiteral("the view has no Waterloo and Clapham Junction for ") + name);
		w.networkView->zoomBy(kLevelsZoom / w.networkView->zoomRatio());
		w.networkView->centerOn(clapham + kLevelsBack * (waterloo - clapham));
		return saveCapture(windowShot(), name, QStringLiteral("Waterloo_Surbiton"), state);
	};
	steps.push_back([runScenario] { return runScenario(QStringLiteral("ETCS Level 2")); });
	steps.push_back(runEnded);
	steps.push_back([levelShot] {
		return levelShot(QStringLiteral("signalling-levels-level-2.png"),
			QStringLiteral("replay of ETCS Level 2 at 07:41:25, zoomed in on Clapham Junction"));
	});
	steps.push_back([runScenario] { return runScenario(QStringLiteral("ETCS Level 3")); });
	steps.push_back(runEnded);
	steps.push_back([levelShot] {
		return levelShot(QStringLiteral("signalling-levels-level-3.png"),
			QStringLiteral("replay of ETCS Level 3, moving block at 07:41:25, zoomed in on Clapham Junction"));
	});
	steps.push_back([runScenario] { return runScenario(QStringLiteral("Virtual coupling, dynamic margin")); });
	steps.push_back(runEnded);
	steps.push_back([&w] {
		w.m_resultViews->showTrainSeparationDiagram();
		const QList<DiagramWindow*> diagrams = w.findChildren<DiagramWindow*>();
		if (diagrams.isEmpty())
			return failCaptures(QStringLiteral("Train separation did not open"));
		DiagramWindow* diagram = diagrams.last();
		diagram->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
		diagram->resize(kWindowSize);
		auto* parts = diagram->findChild<QCheckBox*>(QStringLiteral("separationParts"));
		if (!parts || !chooseText(diagram->findChild<QComboBox*>(QStringLiteral("separationTrain")), QStringLiteral("F2-BR450")))
			return failCaptures(QStringLiteral("Train separation does not offer F2-BR450 and the parts of the margin"));
		parts->setChecked(true);
		settle();
		const bool saved = saveCapture(diagram->grab(), QStringLiteral("train-separation.png"), QStringLiteral("Waterloo_Surbiton"),
			QStringLiteral("Train separation of F2-BR450 after a run of Virtual coupling, dynamic margin, with Parts of the margin"));
		diagram->close();
		w.m_document->markSaved();
		return saved;
	});

	advanceCaptures(w);
}
