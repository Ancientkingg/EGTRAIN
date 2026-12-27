#include "app/MainWindow.h"
#include "app/CannotOpenMessage.h"
#include "app/CrashNote.h"
#include "app/DispatchController.h"
#include "app/FollowAvailability.h"
#include "app/GuiReplayHistory.h"
#include "simulation/GuiSimulationSnapshot.h"
#include "app/MainWindowSupport.h"
#include "app/MainWindowTestHooks.h"
#include "app/RunSelection.h"
#include "app/OpenRequestRelay.h"
#include "app/ReleaseNotesText.h"
#include "app/ReplayCoverage.h"
#include "app/ResultViews.h"
#include "app/RunResultsDock.h"
#include "app/RuntimeGeometryFromRun.h"
#include "app/SceneOpenRequest.h"
#include "app/SceneSavePolicy.h"
#include "app/UpdateTelemetryController.h"
#include "ui_MainWindow.h"
#include <QTableWidget>
#include <QHeaderView>
#include <QAccessible>
#include <QApplication>
#include <QBrush>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QCursor>
#include <QDesktopServices>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFont>
#include <QGraphicsEffect>
#include <QGraphicsEllipseItem>
#include <QGraphicsItemGroup>
#include <QGraphicsScene>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QImage>
#include <QIntValidator>
#include <QLineEdit>
#include <QList>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSet>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QTextOption>
#include <QTime>
#include <QTimer>
#include <QToolBar>
#include <QTransform>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <QtCharts/QChartView>
#include <qmath.h>
#include <iostream>
#include <list>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include "util/TimeFormat.h"
#include "util/SpeedFormat.h"
#include "widgets/ConsoleWidget.h"
#include "widgets/ChoiceComboBox.h"
#include "widgets/ColorChoiceButton.h"
#include "widgets/ManualWindow.h"
#include "diagrams/ResultFrame.h"
#include "widgets/DialogLayout.h"
#include "widgets/EditorLayout.h"
#include "widgets/UserPrompts.h"
#include "widgets/AboutDialog.h"
#include "widgets/CancelServiceDialog.h"
#include "widgets/ShortTurnDialog.h"
#include "widgets/CaseChooserDialog.h"
#include "widgets/ElidedLabel.h"
#include "widgets/FindDialog.h"
#include "widgets/InfoDockWidget.h"
#include "widgets/NetworkLegendWidget.h"
#include "widgets/SettingsDialog.h"
#include "widgets/TimeProgressBar.h"
#include "graphics/FollowCamera.h"
#include "graphics/NetworkImage.h"
#include "graphics/NetworkPresenter.h"
#include "graphics/NetworkScene.h"
#include "graphics/NetworkView.h"
#include "graphics/items/ConnectionItem.h"
#include "graphics/items/IconItem.h"
#include "graphics/items/NodeItem.h"
#include "graphics/items/PassengerItem.h"
#include "graphics/items/SignalItem.h"
#include "graphics/items/StationNodeItem.h"
#include "graphics/items/StationOverlayItem.h"
#include "graphics/items/TrackLineItem.h"
#include "graphics/items/TrainBadgeItem.h"
#include "graphics/items/TrainBodyItem.h"
#include "graphics/items/TrainItemGroup.h"
#include "simulation/Infrastructure.h"
#include "simulation/Signalling.h"
#include "simulation/SimulationWorker.h"
#include <QScrollBar>
#include "diagrams/DiagramWindow.h"
#include "simulation/SimulationRun.h"
#include "diagrams/RunResults.h"
#include "diagrams/SeriesMeta.h"
#include "util/PlaybackProfiler.h"
#include "diagrams/TractionCurve.h"
#include "editors/CaseSettingsPanel.h"
#include "editors/CompositionPanel.h"
#include "editors/DwellModelPanel.h"
#include "editors/EntranceDelayPanel.h"
#include "editors/MeasurePanel.h"
#include "editors/IncidentPanel.h"
#include "editors/InfrastructurePanel.h"
#include "editors/NetworkSignallingPanel.h"
#include "editors/PassengerDemandPanel.h"
#include "editors/PassengerPanel.h"
#include "editors/PassengerSettingsPanel.h"
#include "editors/RouteChoicePanel.h"
#include "editors/ScenarioPanel.h"
#include "editors/SceneDocument.h"
#include "editors/SceneEditorPanel.h"
#include "editors/ServiceConnectionPanel.h"
#include "editors/ServiceConnectionSettingsPanel.h"
#include "editors/ServicePanel.h"
#include "editors/TimetableGenerationPanel.h"
#include "editors/TimetableStopsPanel.h"
#include "editors/TimetableSwitchPanel.h"
#include "editors/TimetableVariantPanel.h"
#include "editors/TrafficManagementPanel.h"
#include "editors/TransferConnectionPanel.h"
#include "editors/TrainUnitPanel.h"
#include "editors/TrainUnitSourceLinker.h"
#include "editors/ValidationPanel.h"
#include "editors/VirtualCouplingPanel.h"
#include "graphics/SignalGeometry.h"
#include "graphics/AnnotationPlacement.h"
#include "graphics/VisualPolish.h"
#include "recovery/RecoveryController.h"
#include "recovery/RecoveryPrompt.h"
#include "scene/SceneBundle.h"
#include "scene/SceneCompatibility.h"
#include "scene/SceneMigration.h"
#include "scene/SceneWriter.h"
#include "scene/SceneExporter.h"
#include "scene/SceneHistory.h"
#include "scene/SceneImporter.h"
#include "scene/SceneReferences.h"
#include "scene/SceneValidator.h"
#include "scene/SectionInventory.h"
#include "scene/StopInsertion.h"
#include "scene/TrackPreview.h"
#include "simulation/Passengers.h"
#include "telemetry/TelemetryConsent.h"
#include "telemetry/TelemetrySender.h"
#include "update/UpdateNotices.h"
#include "update/UpdateSettings.h"
#include <QtCharts/QLineSeries>
#include <QtCharts/QValueAxis>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <cfloat>
#include <cmath>
#include <QThread>
#include <QCloseEvent>
#include <QGraphicsSceneHoverEvent>
#include <QMouseEvent>
#include <QDialog>
#include <QComboBox>
#include <QFormLayout>
#include <QPlainTextEdit>
#include <QVBoxLayout>
#include <QLabel>
#include <QRadioButton>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QStandardPaths>
#include <QSignalBlocker>
#include <QShortcut>
#include <QScopedValueRollback>
#include <QSettings>
#include <QIcon>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QTemporaryDir>
#include <QToolButton>
#include <QStyleOptionMenuItem>
#include <QStyleOptionSlider>
#include <QStylePainter>
#include <QStyleHints>
#include <QUrl>
#include <QTreeWidgetItemIterator>
#include <QStringList>
#include <QTabBar>
#include <QTabWidget>
#include <QRegularExpression>
#include <cstdio>
#include <algorithm>
#include <limits>
#include <map>
#include <functional>
#include <initializer_list>
#include <memory>


namespace {
class ReplaySlider : public QSlider {
public:
	explicit ReplaySlider(QWidget* parent) : QSlider(Qt::Horizontal, parent) {}
protected:
	void mousePressEvent(QMouseEvent* event) override {
		if (event->button() == Qt::LeftButton) {
			QStyleOptionSlider option;
			initStyleOption(&option);
			const QRect groove = style()->subControlRect(QStyle::CC_Slider, &option,
				QStyle::SC_SliderGroove, this);
			const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option,
				QStyle::SC_SliderHandle, this);
			if (!handle.contains(event->pos())) {
				const int span = groove.width() - handle.width();
				const int position = event->pos().x() - groove.x() - handle.width() / 2;
				setValue(QStyle::sliderValueFromPosition(minimum(), maximum(), position, span,
					invertedAppearance()));
				event->accept();
				return;
			}
		}
		QSlider::mousePressEvent(event);
	}
};

// Shows the Play button of the replay row as Pause while the replay plays: the icon, the tooltip and the name.
void showReplayPlaying(QPushButton* button, bool playing) {
	button->setIcon(QIcon(playing ? QStringLiteral(":/icons/pause.svg") : QStringLiteral(":/icons/run.svg")));
	button->setToolTip(playing ? QStringLiteral("Pause the replay") : QStringLiteral("Play the replay"));
	button->setAccessibleName(playing ? QStringLiteral("Pause") : QStringLiteral("Play"));
}

// A closed combo box that ends a text wider than its field with an ellipsis. The list shows the whole text.
class ElidedComboBox : public QComboBox {
public:
	explicit ElidedComboBox(QWidget* parent) : QComboBox(parent) {}
	// As in ChoiceComboBox: the list was made before the field had focus, so it is brought up to date with the padding of
	// the focused field first; else it opens too short and scrolls. The field is as narrow as the toolbar needs, so the
	// list is then made as wide as its longest entry, which shows the state and the scheduled time after a long name. A
	// style that draws the list as a menu, as macOS and Fusion do, puts each entry after room for a check mark and an
	// icon, so there an entry needs the width of a menu item with its text, measured as the delegate of the list does.
	void showPopup() override {
		QAbstractItemView* list = view();
		QEvent styleChange(QEvent::StyleChange);
		QCoreApplication::sendEvent(list->window(), &styleChange);
		QStyleOptionComboBox field;
		initStyleOption(&field);
		const bool menu = style()->styleHint(QStyle::SH_ComboBox_Popup, &field, this);
		const QFontMetrics metrics = list->fontMetrics();
		int widest = list->sizeHintForColumn(0);
		for (int row = 0; row < count(); ++row) {
			QSize entry(metrics.horizontalAdvance(itemText(row)), metrics.height());
			if (menu) {
				QStyleOptionMenuItem item;
				item.initFrom(list);
				item.font = list->font();
				item.menuItemType = QStyleOptionMenuItem::Normal;
				item.checkType = QStyleOptionMenuItem::NonExclusive;
				item.maxIconWidth = iconSize().width() + 4;
				item.text = itemText(row);
				entry = style()->sizeFromContents(QStyle::CT_MenuItem, &item, entry, this);
			}
			widest = qMax(widest, entry.width());
		}
		list->setMinimumWidth(qMax(width(), widest + 2 * list->frameWidth() + list->verticalScrollBar()->sizeHint().width()));
		QComboBox::showPopup();
	}
protected:
	void paintEvent(QPaintEvent*) override {
		QStylePainter painter(this);
		painter.setPen(palette().color(QPalette::Text));
		QStyleOptionComboBox option;
		initStyleOption(&option);
		painter.drawComplexControl(QStyle::CC_ComboBox, option);
		const QRect field = style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, this);
		option.currentText = fontMetrics().elidedText(option.currentText, Qt::ElideRight, field.width());
		painter.drawControl(QStyle::CE_ComboBoxLabel, option);
	}
};

// A status bar that ends a message wider than the room left of its permanent fields with an ellipsis. QStatusBar
// draws the message from x 6 to 2 px left of the first visible field and cuts it off there; this draws it again elided.
class ElidingStatusBar : public QStatusBar {
public:
	explicit ElidingStatusBar(QWidget* parent) : QStatusBar(parent) {}
protected:
	void paintEvent(QPaintEvent* event) override {
		QStatusBar::paintEvent(event);
		const QString message = currentMessage();
		int right = width() - 12;
		for (QWidget* field : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
			if (field->isVisible())
				right = qMin(right, field->x() - 2);
		const QRect room(6, 0, right - 6, height());
		const QString shown = fontMetrics().elidedText(message, Qt::ElideRight, room.width());
		if (shown == message)
			return;
		QPainter painter(this);
		painter.setClipRect(room);
		QStyleOption option;
		option.initFrom(this);
		style()->drawPrimitive(QStyle::PE_PanelStatusBar, &option, &painter, this);
		painter.setPen(palette().windowText().color());
		painter.drawText(room, Qt::AlignLeading | Qt::AlignVCenter | Qt::TextSingleLine, shown);
	}
};

#ifdef signals
#define EGTRAIN_RESTORE_STARTUP_SIGNALS
#undef signals
#endif
StartupIdentity startupIdentity(const QString& path, const SceneModel& model,
	const std::string& inputSnapshot = {}) {
	return {QFileInfo(path).absoluteFilePath(), model.schemaVersion, model.name, model.baseTime,
		model.defaultScenarioId, model.settings,
		{model.sourceFiles.size(), model.importReport.size(),
			model.tracks.size(), model.trackViews.size(), model.nodes.size(), model.arcs.size(),
			model.blocks.size(), model.connections.size(), model.stations.size(),
			model.stationViews.size(), model.signals.size(), model.signallingAreas.size(),
			model.routes.size(), model.blockDependencies.size(), model.singleTrackRestrictions.size(),
			model.stationBoundaries.size(), model.trainUnits.size(), model.compositions.size(),
			model.services.size(), model.scenarios.size(), model.passengers.size()},
		inputSnapshot, true};
}
#ifdef EGTRAIN_RESTORE_STARTUP_SIGNALS
#define signals Q_SIGNALS
#undef EGTRAIN_RESTORE_STARTUP_SIGNALS
#endif

// The window draws a snapshot of a run at most once in this many milliseconds.
constexpr int kRenderIntervalMs = 33;

bool inputTractionHasNegativeEffort(const SceneTrainUnit& unit) {
	return std::any_of(unit.tractionCurve.begin(), unit.tractionCurve.end(), [](const auto& row) {
		if (row[1] < row[0])
			return false;
		const auto effort = [&row](double speed) { return row[2] + row[3] * speed + row[4] * speed * speed; };
		const double minimumAt = row[4] > 0.0 ? std::clamp(-row[3] / (2.0 * row[4]), row[0], row[1]) : row[0];
		return effort(minimumAt) < 0.0 || effort(row[1]) < 0.0;
	});
}

QString inputTractionContext(const SceneTrainUnit& unit, const QString& displayId = QString()) {
	QString context = displayId.isNull() ? QString::fromStdString(unit.id) : displayId;
	if (!unit.sourceTractionFile.empty())
		context += QString(", from %1").arg(QString::fromStdString(unit.sourceTractionFile));
	return context;
}

QString inputTractionWarning(const SceneTrainUnit& unit) {
	return inputTractionHasNegativeEffort(unit)
		? QStringLiteral("Part of the curve is below 0 kN and is not shown.")
		: QString();
}

QChart* buildInputTractionChart(const SceneTrainUnit& unit) {
	const auto samples = sampleTractionCurve(unit.tractionCurve);
	QChart* chart = new QChart();
	QLineSeries* series = new QLineSeries();
	series->setName(QString::fromStdString(unit.id));
	SeriesMeta meta;
	meta.trainId = QString::fromStdString(unit.id);
	describeSeries(series, meta);
	for (const auto& point : samples)
		series->append(point.first * 3.6, point.second / 1000.0);
	series->setPointsVisible(samples.size() == 1);
	chart->addSeries(series);
	chart->createDefaultAxes();
	if (!chart->axes(Qt::Horizontal).isEmpty())
		chart->axes(Qt::Horizontal).first()->setTitleText("Speed (km/h)");
	if (auto* effortAxis = qobject_cast<QValueAxis*>(chart->axes(Qt::Vertical).value(0))) {
		effortAxis->setTitleText("Tractive effort (kN)");
		effortAxis->setRange(0.0, std::max(1.0, effortAxis->max()));
	}
	return chart;
}

bool e2eDialogsSuppressed() {
	return startupTimingEnabled()
		|| PlaybackProfiler::enabled()
		|| mainWindowTestHooks().dialogsSuppressed;
}

// The folder that the environment variable names, else the subfolder name of the folder of a test run with settings of
// its own or of AppLocalDataLocation, or an empty string when this run keeps none. A run that has no user to answer a
// question keeps files only in the folder that the variable names, and a test run keeps them next to its settings, so
// that neither meets the files of a user.
QString runDataFolder(const char* variable, const char* name) {
	const QString named = qEnvironmentVariable(variable);
	if (!named.isEmpty())
		return QDir(named).absolutePath();
	const QString platform = QGuiApplication::platformName();
	if (e2eDialogsSuppressed() || platform == QLatin1String("offscreen") || platform == QLatin1String("minimal"))
		return {};
	const QString testFolder = mainWindowTestHooks().runDataFolder;
	if (!testFolder.isEmpty())
		return QDir(testFolder).filePath(QLatin1String(name));
	const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
	return data.isEmpty() ? QString() : QDir(data).filePath(QLatin1String(name));
}

// The folder for recovery copies, or an empty string when this run keeps none.
QString recoveryRoot() {
	return runDataFolder("QEGTRAIN_RECOVERY_DIR", "Recovery");
}

// The scene at path as the source of a recovery copy: a bundle file, or a folder that is judged by its scene.json.
RecoverySource recoverySourceOf(const QString& path, bool isBundle) {
	RecoverySource source;
	source.kind = isBundle ? RecoverySourceKind::Bundle : RecoverySourceKind::Directory;
	source.path = QFileInfo(path).absoluteFilePath();
	const QFileInfo file(isBundle ? source.path : QDir(source.path).filePath(QStringLiteral("scene.json")));
	if (file.isFile()) {
		source.sizeBytes = file.size();
		source.modified = file.lastModified().toUTC();
	}
	return source;
}

void showBlockingError(QWidget* parent, const QString& title, const QString& message, bool warningIcon = false) {
	UserPrompts(e2eDialogsSuppressed).showError(parent, title, message, warningIcon);
}

double computeHorizon(const SceneModel& scene) {
	double maxSeconds = 0.0;
	for (const auto& service : scene.services) {
		if (service.entryTimeSeconds > maxSeconds)
			maxSeconds = service.entryTimeSeconds;
		for (const auto& stop : service.stops) {
			if (stop.hasPlannedArrival && stop.plannedArrivalSeconds > maxSeconds)
				maxSeconds = stop.plannedArrivalSeconds;
			if (stop.hasPlannedDeparture && stop.plannedDepartureSeconds > maxSeconds)
				maxSeconds = stop.plannedDepartureSeconds;
		}
	}
	double horizon = maxSeconds + 600.0;
	return horizon < 600.0 ? 600.0 : horizon;
}

// The text of a tooltip followed by the shortcut of the action as the platform writes it, with the Command key on macOS.
QString withShortcut(const QString& text, const QAction* action) {
	return QStringLiteral("%1 (%2)").arg(text, action->shortcut().toString(QKeySequence::NativeText));
}

} // namespace

QString crashNoteFolder() {
	return runDataFolder("QEGTRAIN_CRASH_DIR", "Crashes");
}

void setStartupTimingPreloadIdentity(const QString& path, const SceneLoadResult& loaded) {
	if (startupTimingEnabled())
		setStartupTimingPreloadIdentity(startupIdentity(path, loaded.scene, loaded.inputSnapshot));
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent),
										  ui(std::make_unique<Ui::MainWindow>()) {
	ui->setupUi(this);
	setStatusBar(new ElidingStatusBar(this));
	setProperty("manualSection", QStringLiteral("main-window"));
	m_userPrompts = std::make_unique<UserPrompts>(e2eDialogsSuppressed);
	m_history = std::make_unique<SceneHistory>();
	m_document = new SceneDocument(this);
	m_session = new SceneSession(this, m_document, *this);
	m_runController = new RunController(this, m_document, m_session, m_runSelection, *this);
	connectSceneSession();
	connectRunController();
	startRecovery();
	connect(m_document, &SceneDocument::aboutToEdit, this, &MainWindow::keepSessionStateInHistory);
	connect(m_document, &SceneDocument::changed, this, &MainWindow::sceneDocumentChanged);
	setupEditMenu();
	m_updateTelemetry = std::make_unique<UpdateTelemetryController>(
		this, [this] { return m_session->maybeSaveScene(); },
		[this] {
			if (m_recovery)
				m_recovery->shutdown();
		});
	m_updateTelemetry->setupUpdateActions(ui->menuHelp);
	setupHelpMenu();
	setupSettingsAction();

	EG_LOG(AppRun, Info) << "\n...PREPARING GUI...\n\n";

	setupCentralWidget();
	setupReplayBar();

	// set layout in QWidget
	centralWidget->setLayout(mainLayout);

	// set as central layout of the main window
	setCentralWidget(centralWidget);

	// hide progress bar
	progressBar->hide();

	setupSpeedSlider();
	setupNetworkScene();

	// setup info dock widget
	m_inspector = new InspectorPanel(this, scene.data(), *m_presenter, *this);
	setupRunResultsDock();
	setupPassengerMonitor();

	connectNetworkView();
	connectUiActions();
	setupFileMenu();
	connectSceneToInspector();

	// connect signals from EGTRAIN simulation
	connect(&simulation, &DispatchController::snapshotAvailable, this, &MainWindow::waitForUpdates,
		Qt::QueuedConnection);

	connectSimulationControls();
	setupWindowIcon();
	setupToolBar();
	setupLayersDock();
	applyStationMarkStyle(QSettings());
	setupFollowControls();
	setupToolBarActions();
	setupToolBarButtons();
	setupOutputFolderAction();
	setupLogPane();
	setupValidationDocks();
	setupAdvancedDetailsAction();
	m_editorDocks.build(m_document, m_userPrompts.get(), m_runSelection, m_session);
	connectIncidentTargetPick();
	setupStatusBarFields();
	connectViewActions();
	setupDiagramsMenu();

	// --- Status bar ---
	statusBar()->showMessage("Ready");

	refreshIncidentPanel();
	refreshInfrastructurePanel();
	// Dock/editor construction above can rebuild the top-level focus chain;
	// restore the command-bar sequence after every child widget exists.
	setCommandBarTabOrder();
}

void MainWindow::setupHelpMenu() {
	if (ui->menuHelp) {
		// The help key works in every window of the application and opens the section of the widget that has the focus.
		// F1 also works on macOS, where the system takes Cmd+? to search the Help menu.
		auto* manual = new QAction(QStringLiteral("EGTRAIN Manual"), this);
		manual->setObjectName(QStringLiteral("actionManual"));
		QList<QKeySequence> helpKeys = QKeySequence::keyBindings(QKeySequence::HelpContents);
		if (!helpKeys.contains(QKeySequence(Qt::Key_F1)))
			helpKeys << QKeySequence(Qt::Key_F1);
		manual->setShortcuts(helpKeys);
		manual->setShortcutContext(Qt::ApplicationShortcut);
		connect(manual, &QAction::triggered, this, [this] {
			const QWidget* focus = QApplication::focusWidget() ? QApplication::focusWidget() : QApplication::activeWindow();
			if (focus && qobject_cast<const ManualWindow*>(focus->window()))
				return; // keeps the page that is being read
			ManualWindow::open(this, ManualWindow::sectionOf(focus ? focus : this));
		});
		ui->menuHelp->insertAction(ui->actionAbout, manual);
		auto* privacy = ui->menuHelp->addAction(QStringLiteral("Privacy && diagnostics..."));
		privacy->setObjectName(QStringLiteral("actionPrivacyDiagnostics"));
		connect(privacy, &QAction::triggered, this, [this] { m_updateTelemetry->showPrivacySettings(false); });
	}
}

void MainWindow::setupSettingsAction() {
	// On macOS the role puts the entry in the application menu, under the name that Qt gives it.
	auto* settingsAction = new QAction(QStringLiteral("Settings..."), this);
	settingsAction->setObjectName(QStringLiteral("actionSettings"));
	settingsAction->setMenuRole(QAction::PreferencesRole);
	settingsAction->setShortcut(QKeySequence::Preferences);
	ui->menuEdit->addSeparator();
	ui->menuEdit->addAction(settingsAction);
	connect(settingsAction, &QAction::triggered, this, [this] {
		QSettings settings;
		TelemetryConsent localConsent(settings, applicationTelemetryContext());
		// The sender closes at once when the consent it follows is revoked.
		TelemetryConsent* senderConsent = m_updateTelemetry->consent();
		SettingsDialog dialog(settings, senderConsent ? *senderConsent : localConsent, this);
		// The command line can start with a passenger display other than the saved one; OK keeps it unless the saved
		// value changes.
		const bool passengersBefore = savedShowPassengers();
		if (dialog.exec() != QDialog::Accepted)
			return;
		// The menu entries take the saved values; their own handlers apply them to the window. A case without passengers
		// keeps the switch off and the choice for the next case.
		if (savedShowPassengers() != passengersBefore) {
			m_passengerChoice = savedShowPassengers();
			if (m_showPassengersAction->isEnabled())
				m_showPassengersAction->setChecked(m_passengerChoice);
		}
		m_advancedDetailsAction->setChecked(settings.value(kAdvancedDetailsKey, false).toBool());
		applyStationMarkStyle(settings);
		updateViewportOverlays();
		if (auto* updateChecks = findChild<QAction*>(QStringLiteral("actionAutomaticallyCheckForUpdates"))) {
			const QSignalBlocker blocker(updateChecks);
			updateChecks->setChecked(readUpdateCheckState(settings) == UpdateCheckState::Enabled);
		}
		if (m_updateTelemetry->sender())
			m_updateTelemetry->sender()->requestConsentRefresh();
		m_session->rebuildRecentScenesMenu();
		updateSceneActions();
	});
}

void MainWindow::applyStationMarkStyle(const QSettings& settings) {
	const StationMarkStyle style = readStationMarkStyle(settings);
	scene->setStationMarkStyle(style);
	m_networkLegendWidget->setStationMarkStyle(style);
}

void MainWindow::setupCentralWidget() {
	// define central widget
	centralWidget = new QWidget();

	// set network view
	networkView = new NetworkView(centralWidget);
	networkView->setObjectName("networkView");
	m_followCamera = new FollowCamera(networkView, networkView);
	// QGraphicsView accepts drops by default. Disable that path so drops over
	// the viewport route to MainWindow without changing its pan interaction.
	networkView->setAcceptDrops(false);
	networkView->viewport()->setAcceptDrops(false);
	setAcceptDrops(true);

	// set progress bar
	progressBar = new TimeProgressBar(centralWidget);

	// set main layout
	mainLayout = new QVBoxLayout();
	mainLayout->addWidget(networkView);
	mainLayout->addWidget(progressBar);
}

void MainWindow::setupReplayBar() {
	m_replayBar = new QWidget(centralWidget);
	m_replayBar->setObjectName("completedReplayBar");
	auto* replayLayout = new QVBoxLayout(m_replayBar);
	replayLayout->setContentsMargins(4, 2, 4, 2);
	auto* replayControls = new QHBoxLayout();
	// Start, Play and End show icons of one size, so End and the slider do not move when Play turns into Pause.
	m_replayStartButton = new QPushButton(QIcon(":/icons/skip-start.svg"), QString(), m_replayBar);
	m_replayStartButton->setAccessibleName("Start");
	m_replayPlayButton = new QPushButton(m_replayBar);
	showReplayPlaying(m_replayPlayButton, false);
	auto* replayEnd = new QPushButton(QIcon(":/icons/skip-end.svg"), QString(), m_replayBar);
	replayEnd->setObjectName("replayEndButton");
	replayEnd->setAccessibleName("End");
	replayEnd->setToolTip("Go to the end of the run");
	m_replaySlider = new ReplaySlider(m_replayBar);
	m_replaySlider->setObjectName("completedReplaySlider");
	m_replaySlider->setAccessibleName("Replay time");
	m_replaySlider->setFocusPolicy(Qt::StrongFocus);
	m_replaySlider->setMinimumWidth(fontMetrics().horizontalAdvance(QStringLiteral("000000000000")));
	// The selected time sits beside the slider on one line as a clock time. It keeps the width of its longest text, so
	// the slider does not change its width while the user seeks.
	m_replayLabel = new QLabel(m_replayBar);
	m_replayLabel->setMinimumWidth(
		qMax(fontMetrics().horizontalAdvance(QStringLiteral("No replay")), fontMetrics().horizontalAdvance(QStringLiteral("00:00:00"))));
	// The coverage has a row of its own and is the same for every selected time.
	m_replayCoverageLabel = new QLabel(m_replayBar);
	m_replayCoverageLabel->setWordWrap(true);
	m_replayCoverageLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	replayControls->addWidget(m_replayStartButton);
	replayControls->addWidget(m_replayPlayButton);
	replayControls->addWidget(replayEnd);
	replayControls->addWidget(m_replaySlider, 1);
	replayControls->addWidget(m_replayLabel);
	// How many simulated seconds Play shows per second of real time. The choice stays for the session and is not saved.
	m_replaySpeedCombo = new QComboBox(m_replayBar);
	m_replaySpeedCombo->setObjectName("completedReplaySpeed");
	m_replaySpeedCombo->setAccessibleName("Replay speed");
	m_replaySpeedCombo->setToolTip("Sets how many simulated seconds play per second.");
	for (const int speed : kReplaySpeeds)
		m_replaySpeedCombo->addItem(QStringLiteral("%1x").arg(speed), speed);
	m_replaySpeedCombo->setCurrentIndex(m_replaySpeedCombo->findData(kDefaultReplaySpeed));
	FocusWheel::guard(m_replaySpeedCombo);
	replayControls->addWidget(m_replaySpeedCombo);
	setTabOrder(m_replaySlider, m_replaySpeedCombo);
	replayLayout->addLayout(replayControls);
	replayLayout->addWidget(m_replayCoverageLabel);
	mainLayout->addWidget(m_replayBar);
	m_replayBar->hide();
	m_replayTimer = new QTimer(this);
	m_replayTimer->setInterval(replayPlaybackStep(kDefaultReplaySpeed).intervalMs);
	connect(m_replaySpeedCombo, &QComboBox::currentIndexChanged, this,
		[this]() { m_replayTimer->setInterval(replayPlaybackStep(m_replaySpeedCombo->currentData().toInt()).intervalMs); });
	connect(m_replaySlider, &QSlider::valueChanged, this, &MainWindow::seekReplay);
	connect(m_replayStartButton, &QPushButton::clicked, this, [this]() { seekReplay(m_completedReplay.firstTime()); });
	connect(replayEnd, &QPushButton::clicked, this, [this]() { seekReplay(m_completedReplay.lastTime()); });
	connect(m_replayPlayButton, &QPushButton::clicked, this, [this]() {
		if (m_replayTimer->isActive()) m_replayTimer->stop();
		else if (!m_completedReplay.empty()) {
			if (m_replayRequestedTime >= m_completedReplay.lastTime()) seekReplay(m_completedReplay.firstTime());
			m_replayTimer->start();
		}
		showReplayPlaying(m_replayPlayButton, m_replayTimer->isActive());
	});
	connect(m_replayTimer, &QTimer::timeout, this, [this]() {
		// A step moves on by the seconds of the speed, with the trains gliding over the interval to the next step.
		const ReplayPlaybackStep step = replayPlaybackStep(m_replaySpeedCombo->currentData().toInt());
		showReplaySecond(qMin(m_replayRequestedTime + step.seconds, m_completedReplay.lastTime()), step.intervalMs);
		if (m_replayRequestedTime >= m_completedReplay.lastTime()) {
			m_replayTimer->stop();
			showReplayPlaying(m_replayPlayButton, false);
		}
	});
}

void MainWindow::setupSpeedSlider() {
	// setup speed slider (will be added to toolbar)
	m_speedSlider = new QSlider(Qt::Horizontal);
	m_speedSlider->setRange(0, kMaxStepDelayMs);
	m_speedSlider->setValue(kMaxStepDelayMs);
	m_speedSlider->setMaximumWidth(108);
	m_speedSlider->setToolTip("Simulation speed");
	m_speedSlider->setObjectName("speedSlider");
	m_speedLabel = new QLabel(simulationSpeedLabel(stepDelayForSlider(m_speedSlider->value())), this);
	m_speedLabel->setObjectName("speedModeLabel");
}

void MainWindow::setupNetworkScene() {
	// create container of items to show on display area
	scene = new NetworkScene(networkView);
	m_presenter = std::make_unique<NetworkPresenter>(scene.data(), networkView);
	m_presenter->setGeometrySource(makeRuntimeGeometryFromRun(simulation));
	m_presenter->setPassengerJourneyLookup([this](const std::string& id) { return passengerJourney(id); },
		[this] {
			m_calloutPassenger.clear();
			updateWatchedPassengers();
		});
	m_presenter->setFrameHost(this);
	networkView->setScene(scene);
}

void MainWindow::connectNetworkView() {
	connect(networkView, &NetworkView::viewportChanged, this, [this]() {
		// The camera changes the position of the view and never its scale, so the overlays and the zoom
		// label stay as they are. The station of the followed train is refreshed with the frame.
		if (m_followCamera->movingView())
			return;
		updateViewportOverlays();
		updateZoomStatus();
	});
	connect(networkView, &NetworkView::interactionFinished,
		this, &MainWindow::updateViewportOverlays);
	connect(networkView, &NetworkView::timingPaintCompleted,
		this, &MainWindow::handleStartupTimingPaint);
	connect(networkView, &NetworkView::playbackProfileBegan, this, [this]() {
		QTimer::singleShot(PlaybackProfiler::instance().durationMs(), this, [this]() {
			const int currentTimestep = m_snapshot ? m_snapshot->timestep : -1;
			if (PlaybackProfiler::instance().freeze(currentTimestep))
				m_runController->requestStop();
		});
	});
	networkView->setMouseTracking(true);
}

void MainWindow::connectUiActions() {
	// connect elements from UI
	connect(ui->actionAbout, &QAction::triggered, this, &MainWindow::handleHelpAbout);
	connect(ui->actionSimulationStart, &QAction::triggered, m_runController, &RunController::runCurrent);
	connect(ui->actionSimulationStop, &QAction::triggered, this, [this]() {
		if (m_runController->requestStop()) {
			// Stop is a lifecycle boundary for transient playback overlays. The
			// worker may still publish one queued snapshot while it exits; the
			// delivery guard below drops it instead of repainting these states.
			clearTrackStates();
			m_followCamera->stop();
		}
	});
}

void MainWindow::setupFileMenu() {
	connect(ui->actionLoad_Network, &QAction::triggered, m_session, &SceneSession::actionLoad_Network);
	connect(ui->actionImport_Railml, &QAction::triggered, m_session, &SceneSession::actionImport_Railml);

	m_newSceneAction = new QAction("New Case...", this);
	m_newSceneAction->setObjectName("actionNewCaseStudy");
	m_newSceneAction->setShortcut(QKeySequence::New);
	// Open Case... shows the chooser, which lists the bundled and recent cases and offers a case file, a case folder, a
	// new case and a legacy import. The toolbar button Open Case shows the same action.
	m_openCaseAction = new QAction("Open Case...", this);
	m_openCaseAction->setObjectName("actionOpenCase");
	m_openCaseAction->setShortcut(QKeySequence::Open);
	m_openCaseAction->setToolTip(withShortcut("Open a case", m_openCaseAction));
	m_openCaseAction->setProperty("chooserEntryPoint", "showStartupChooser");
	m_saveSceneAction = new QAction("Save", this);
	m_saveSceneAction->setObjectName("actionSaveScene");
	m_saveSceneAction->setShortcut(QKeySequence::Save);
	m_saveSceneAsAction = new QAction("Save As...", this);
	m_saveSceneAsAction->setObjectName("actionSaveSceneAs");
	connect(m_newSceneAction, &QAction::triggered, m_session, &SceneSession::newScene);
	connect(m_openCaseAction, &QAction::triggered, this, &MainWindow::showStartupChooser);
	connect(m_saveSceneAction, &QAction::triggered, m_session, &SceneSession::saveScene);
	connect(m_saveSceneAsAction, &QAction::triggered, m_session, &SceneSession::saveSceneAs);
	m_exportNetworkImageAction = new QAction("Export Network Image...", this);
	m_exportNetworkImageAction->setObjectName("actionExportNetworkImage");
	connect(m_exportNetworkImageAction, &QAction::triggered, this, &MainWindow::exportNetworkImage);
	// Opening, saving, importing and quitting, each between separators.
	QAction* importAction = ui->actionLoad_Network;
	ui->menuFile->insertAction(importAction, m_newSceneAction);
	ui->menuFile->insertAction(importAction, m_openCaseAction);
	ui->menuFile->insertMenu(importAction, m_session->recentScenesMenu());
	ui->menuFile->insertSeparator(importAction);
	ui->menuFile->insertAction(importAction, m_saveSceneAction);
	ui->menuFile->insertAction(importAction, m_saveSceneAsAction);
	ui->menuFile->insertAction(importAction, m_exportNetworkImageAction);
	ui->menuFile->insertSeparator(importAction);
	m_session->rebuildRecentScenesMenu();
	updateSceneActions();
}

void MainWindow::connectSceneToInspector() {
	// connect scene signals
	connect(scene, &NetworkScene::MousePressedOnPreview, m_inspector, &InspectorPanel::displayPreviewInfo);
	// The Infrastructure panel selects the row of the item after the inspector has shown it.
	connect(scene, &NetworkScene::MousePressedOnPreview, this, [this](QGraphicsItem* item) { selectInfrastructureRow(item, false); });
	connect(scene, &NetworkScene::MousePressedOnNode, m_inspector, &InspectorPanel::displayNodeInfo);
	connect(scene, &NetworkScene::MousePressedOnStationNode, m_inspector, &InspectorPanel::displayStationNodeInfo);
	connect(scene, &NetworkScene::MousePressedOnArc, m_inspector, &InspectorPanel::displayArcInfo);
	connect(scene, &NetworkScene::MousePressedOnConnection, m_inspector, &InspectorPanel::displayConnectionInfo);
	connect(scene, &NetworkScene::MousePressedOnSignal, m_inspector, &InspectorPanel::displaySignallingInfo);
	connect(scene, &NetworkScene::MousePressedOnTrain, m_inspector, &InspectorPanel::displayTrainInfo);
	connect(scene, &NetworkScene::MousePressedOnPassenger, m_inspector, &InspectorPanel::displayPassengerInfo);
	// A click on the mark, a platform bar or the count of a station opens its card; a click on empty canvas closes the cards.
	connect(scene, &NetworkScene::MousePressedOnStation, this,
		[this](const QString& station) { m_presenter->openStationCallout(station, m_snapshot.get()); });
	connect(scene, &NetworkScene::DisableHighlight, this, [this] { m_presenter->closeStationCallouts(); });
	connect(scene, &NetworkScene::ContextMenuRequested, this, &MainWindow::showSceneContextMenu);
	// Mac keyboards have no Menu key, so Shift+F10 asks for the menu of the selected item there and everywhere.
	for (const QKeySequence& keys : {QKeySequence(Qt::SHIFT | Qt::Key_F10), QKeySequence(Qt::Key_Menu)}) {
		auto* menuKey = new QShortcut(keys, networkView);
		menuKey->setContext(Qt::WidgetWithChildrenShortcut);
		connect(menuKey, &QShortcut::activated, scene, [this]() { scene->requestKeyboardContextMenu(networkView->viewport()); });
	}
	connect(scene, &NetworkScene::DisableHighlight, m_inspector, &InspectorPanel::handleDisableHighlight);
}

void MainWindow::connectSimulationControls() {
	// simulation control connections
	connect(ui->actionSimulationPause, &QAction::triggered, this, [this]() {
		if (!m_runController->running()) {
			ui->actionSimulationPause->setChecked(false);
			return;
		}
		const bool paused = m_runController->togglePause();
		ui->actionSimulationPause->setText(paused ? "Resume" : "Pause");
		statusBar()->showMessage(paused ? QStringLiteral("Paused") : QStringLiteral("Running"));
	});
	connect(m_speedSlider, &QSlider::valueChanged, this, [this](int value) {
		const int delayMs = stepDelayForSlider(value);
		updateSpeedModeDisplay(delayMs);
		m_runController->setDelayMs(delayMs);
	});
}

void MainWindow::setupWindowIcon() {
	// set application item
	QIcon window_icon;
	window_icon.addFile(":/app/egtrain-16.png", QSize(16, 16));
	window_icon.addFile(":/app/egtrain-32.png", QSize(32, 32));
	window_icon.addFile(":/app/egtrain-48.png", QSize(48, 48));
	window_icon.addFile(":/app/egtrain-64.png", QSize(64, 64));
	window_icon.addFile(":/app/egtrain-128.png", QSize(128, 128));
	window_icon.addFile(":/app/egtrain-256.png", QSize(256, 256));
	window_icon.addFile(":/app/egtrain-512.png", QSize(512, 512));
	window_icon.addFile(":/app/egtrain-1024.png", QSize(1024, 1024));
	setWindowIcon(window_icon);
}

void MainWindow::setupToolBar() {
	// --- Build toolbar ---
	m_toolBar = ui->mainToolBar;
	m_toolBar->clear();
	m_toolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	m_toolBar->setIconSize(QSize(16, 16));
	m_toolBar->setFocusPolicy(Qt::NoFocus);
	ui->actionSimulationStart->setText("Run");
	ui->actionSimulationStart->setObjectName("actionRun");
	ui->actionSimulationStart->setIcon(QIcon(":/icons/run.svg"));
	ui->actionSimulationStart->setProperty("iconResource", ":/icons/run.svg");
	ui->actionSimulationPause->setObjectName("actionPause");
	ui->actionSimulationPause->setIcon(QIcon(":/icons/pause.svg"));
	ui->actionSimulationPause->setProperty("iconResource", ":/icons/pause.svg");
	ui->actionSimulationStop->setObjectName("actionStop");
	ui->actionSimulationStop->setIcon(QIcon(":/icons/stop.svg"));
	ui->actionSimulationStop->setProperty("iconResource", ":/icons/stop.svg");
	ui->actionSimulationPause->setEnabled(false);
	ui->actionSimulationStop->setEnabled(false);
	ui->actionSimulationStart->setToolTip(withShortcut("Run simulation", ui->actionSimulationStart));
	ui->actionSimulationPause->setToolTip(withShortcut("Pause or resume simulation", ui->actionSimulationPause));
	ui->actionSimulationStop->setToolTip(withShortcut("Stop simulation", ui->actionSimulationStop));
}

void MainWindow::setupLayersDock() {
	// Keep the scenario state and the four useful display layers in the primary
	// left rail.
	m_caseLayersDock = new QDockWidget("Case and Layers", this);
	m_caseLayersDock->setObjectName("caseLayersDock");
	m_caseLayersDock->setAllowedAreas(Qt::LeftDockWidgetArea);
	QWidget* caseLayersWidget = new QWidget(m_caseLayersDock);
	QVBoxLayout* caseLayersLayout = new QVBoxLayout(caseLayersWidget);
	m_caseNameLabel = EditorLayout::wrappedLabel(QString(), caseLayersWidget);
	m_caseNameLabel->setObjectName("caseNameLabel");
	caseLayersLayout->addWidget(m_caseNameLabel);
	m_caseReadinessLabel = EditorLayout::wrappedLabel(QString(), caseLayersWidget);
	m_caseReadinessLabel->setObjectName("caseReadinessLabel");
	caseLayersLayout->addWidget(m_caseReadinessLabel);
	QLabel* layersTitle = new QLabel("Layers", caseLayersWidget);
	layersTitle->setObjectName("layersTitleLabel");
	caseLayersLayout->addWidget(layersTitle);
	m_stationLayerCheck = new QCheckBox("Stations and platforms", caseLayersWidget);
	m_stationLayerCheck->setObjectName("layerStationsPlatforms");
	m_stationLayerCheck->setChecked(true);
	m_stationNamesCheck = new QCheckBox("Station names", caseLayersWidget);
	m_stationNamesCheck->setObjectName("layerStationNames");
	m_stationNamesCheck->setProperty("secondaryLayerToggle", true);
	m_stationNamesCheck->setChecked(true);
	m_trainLayerCheck = new QCheckBox("Trains", caseLayersWidget);
	m_trainLayerCheck->setObjectName("layerTrains");
	m_trainLayerCheck->setChecked(true);
	m_trainSpeedLabelsCheck = new QCheckBox("Train speed labels", caseLayersWidget);
	m_trainSpeedLabelsCheck->setObjectName("layerTrainSpeedLabels");
	m_trainSpeedLabelsCheck->setProperty("secondaryLayerToggle", true);
	m_trainSpeedLabelsCheck->setChecked(true);
	m_trainSpeedLabelsCheck->setToolTip("Shown when zoomed in, and for the selected or followed train");
	m_signalLayerCheck = new QCheckBox("Signals", caseLayersWidget);
	m_signalLayerCheck->setObjectName("layerSignals");
	m_signalLayerCheck->setChecked(true);
	m_passengerLayerCheck = new QCheckBox("Passengers", caseLayersWidget);
	m_passengerLayerCheck->setObjectName("layerPassengers");
	// View > Passengers is the same switch as the check box: each follows the other.
	m_showPassengersAction = new QAction("Passengers", this);
	m_showPassengersAction->setObjectName("actionShowPassengers");
	m_showPassengersAction->setCheckable(true);
	m_passengerChoice = m_runController->nextRunShowsPassengers();
	m_passengerLayerCheck->setChecked(m_passengerChoice);
	m_showPassengersAction->setChecked(m_passengerChoice);
	m_presenter->setPassengerLayerVisible(m_passengerChoice);
	connect(m_passengerLayerCheck, &QCheckBox::toggled, m_showPassengersAction, &QAction::setChecked);
	connect(m_showPassengersAction, &QAction::toggled, m_passengerLayerCheck, &QCheckBox::setChecked);
	// The secondary layers stand 16 pixels in under their parent layer. The indent is in the layout: macOS draws the box
	// of a check box at its left edge, so a margin from the style sheet moves the click rect off the box.
	const auto addIndented = [caseLayersLayout](QWidget* widget) {
		auto* indent = new QVBoxLayout;
		indent->setContentsMargins(16, 0, 0, 0);
		indent->addWidget(widget);
		caseLayersLayout->addLayout(indent);
	};
	caseLayersLayout->addWidget(m_stationLayerCheck);
	addIndented(m_stationNamesCheck);
	caseLayersLayout->addWidget(m_trainLayerCheck);
	addIndented(m_trainSpeedLabelsCheck);
	caseLayersLayout->addWidget(m_signalLayerCheck);
	caseLayersLayout->addWidget(m_passengerLayerCheck);
	m_networkLegendWidget = new NetworkLegendWidget(caseLayersWidget);
	caseLayersLayout->addWidget(m_networkLegendWidget);
	caseLayersLayout->addStretch();
	auto* caseLayersScroll = new EditorLayout::VerticalScrollArea(m_caseLayersDock);
	caseLayersScroll->setObjectName("caseLayersScroll");
	// Tab reaches the check boxes and the map key inside, and the area scrolls to show them (see the focusChanged connection).
	caseLayersScroll->setFocusPolicy(Qt::NoFocus);
	caseLayersScroll->setWidget(caseLayersWidget);
	m_caseLayersDock->setWidget(caseLayersScroll);
	// The dock scroll areas take no focus themselves, so they scroll a field into view when Tab reaches it.
	connect(qApp, &QApplication::focusChanged, this, [](QWidget*, QWidget* now) {
		for (QWidget* widget = now ? now->parentWidget() : nullptr; widget; widget = widget->parentWidget())
			if (auto* area = qobject_cast<QScrollArea*>(widget)) {
				area->ensureWidgetVisible(now);
				return;
			}
	});
	addDockWidget(Qt::LeftDockWidgetArea, m_caseLayersDock);
	if (ui->menuView) {
		// zoom actions above, panel toggles below
		ui->menuView->addSeparator();
		ui->menuView->addAction(m_caseLayersDock->toggleViewAction());
		ui->menuView->setToolTipsVisible(true);
		ui->menuView->addAction(m_showPassengersAction);
		m_showMapKeyAction = ui->menuView->addAction("Map Key");
		m_showMapKeyAction->setObjectName("actionShowMapKey");
		connect(m_showMapKeyAction, &QAction::triggered, this, [this]() {
			m_caseLayersDock->show();
			m_caseLayersDock->raise();
			m_networkLegendWidget->setExpanded(true);
		});
		// Without a menu entry a closed Run Results dock stayed unreachable
		// until the next run finished.
		if (m_runResultsPanel)
			addViewDockAction(m_runResultsPanel->dock());
		if (m_passengerMonitor)
			addViewDockAction(m_passengerMonitor->dock());
	}
	// A secondary layer shows only with its parent layer, so its box is disabled while the parent is off and keeps its
	// tick for when the parent comes back on.
	connect(m_stationLayerCheck, &QCheckBox::toggled, m_stationNamesCheck, &QWidget::setEnabled);
	connect(m_trainLayerCheck, &QCheckBox::toggled, m_trainSpeedLabelsCheck, &QWidget::setEnabled);
	connect(m_stationLayerCheck, &QCheckBox::toggled, this, [this](bool checked) {
		m_presenter->setStationLayerVisible(checked);
		// updateViewportOverlays owns station name visibility and that of the platform bars, which show in the near look
		updateViewportOverlays();
	});
	connect(m_stationNamesCheck, &QCheckBox::toggled, this, [this](bool checked) {
		m_presenter->setStationNamesVisible(checked);
		updateViewportOverlays();
	});
	connect(m_trainLayerCheck, &QCheckBox::toggled, this, [this](bool checked) {
		m_presenter->setTrainLayerVisible(checked, [this](const TrainItemGroup& train) {
			return m_replayActive ? replayTrainHasPosition(train.index) : !train.outOfSimulation;
		});
		updateViewportOverlays();
		cutToFollowedTrain(updateFollowAvailability());
	});
	connect(m_trainSpeedLabelsCheck, &QCheckBox::toggled, this, [this](bool checked) {
		m_presenter->setTrainSpeedLabelsVisible(checked);
	});
	connect(m_signalLayerCheck, &QCheckBox::toggled, this, [this](bool checked) {
		m_presenter->setSignalLayerVisible(checked);
		updateViewportOverlays();
	});
	connect(m_passengerLayerCheck, &QCheckBox::toggled, this, [this](bool checked) {
		m_passengerChoice = checked;
		QSettings().setValue(kShowPassengersKey, checked);
		applyPassengerLayer(checked);
		// A run keeps the passengers of the platforms only when it starts with them on.
		if (checked && (m_showingTrackPreview || !passengerGui()))
			statusBar()->showMessage("Passengers show from the next run", 8000);
	});
	updateCaseLayersPanel();
}

void MainWindow::setupFollowControls() {
	m_followTrainCombo = new ElidedComboBox(this);
	m_followTrainCombo->setObjectName("followTrainCombo");
	m_followTrainCombo->setMinimumWidth(180);
	m_followTrainCombo->setMaximumWidth(200);
	m_followTrainCombo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
	m_followTrainCombo->setFocusPolicy(Qt::StrongFocus);
	m_followAction = new QAction("Follow", this);
	m_followAction->setObjectName("actionFollow");
	m_followAction->setCheckable(true);
	m_followAction->setIcon(QIcon(":/icons/follow.svg"));
	// One clause in the status bar names the state of the selected train; its tooltip says whether it is followed and why not.
	m_followStatusLabel = new ElidedLabel(this);
	m_followStatusLabel->setObjectName("followStatusLabel");
	m_followStatusLabel->setAccessibleName("Follow status");
	m_followStatusLabel->setMaximumWidth(kFollowStatusMaxWidth);
	statusBar()->addPermanentWidget(m_followStatusLabel);
	connect(m_followTrainCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
		if (m_updatingFollowCombo || index < 0)
			return;
		if (m_followAction && m_followAction->isChecked())
			setFollowTrain(m_followTrainCombo->itemData(index).toInt());
		else
			updateFollowAvailability();
	});
	connect(m_followAction, &QAction::toggled, this, [this](bool checked) {
		if (!checked) {
			setFollowTrain(-1);
			return;
		}
		if (m_followTrainCombo && m_followTrainCombo->currentIndex() >= 0)
			setFollowTrain(m_followTrainCombo->currentData().toInt());
		else
			setFollowTrain(-1);
	});
	refreshFollowTrainChoices();
}

void MainWindow::setupToolBarActions() {
	ui->actionZoomIn->setObjectName("actionZoomIn");
	ui->actionZoomIn->setIcon(QIcon(":/icons/zoom-in.svg"));
	ui->actionZoomIn->setToolTip(withShortcut("Zoom in", ui->actionZoomIn));
	ui->actionZoomOut->setObjectName("actionZoomOut");
	ui->actionZoomOut->setIcon(QIcon(":/icons/zoom-out.svg"));
	ui->actionZoomOut->setToolTip(withShortcut("Zoom out", ui->actionZoomOut));
	ui->actionFitView->setObjectName("actionFit");
	ui->actionFitView->setText("Fit");
	ui->actionFitView->setIcon(QIcon());
}

void MainWindow::setupToolBarButtons() {
	const auto addToolbarButton = [this](QAction* action, const char* objectName, Qt::ToolButtonStyle style) {
		m_toolBar->addAction(action);
		if (auto* button = qobject_cast<QToolButton*>(m_toolBar->widgetForAction(action))) {
			button->setObjectName(objectName);
			button->setToolButtonStyle(style);
			// The button shows the text of the action without the ... of its menu entry. Its name and description follow the
			// text and the tooltip of the action, so the Pause button is named Resume while a run is paused.
			const auto describe = [button, action]() {
				button->setAccessibleName(action->iconText());
				button->setAccessibleDescription(action->toolTip());
			};
			describe();
			connect(action, &QAction::changed, button, describe);
			button->setFocusPolicy(Qt::StrongFocus);
			button->setAutoRaise(true);
			button->setFixedHeight(32);
			// Accessibility can toggle the button without activating its action.
			// Reconcile after a normal click finishes so it cannot toggle twice.
			connect(button, &QToolButton::toggled, button, [button]() {
				QAction* defaultAction = button->defaultAction();
				if (defaultAction && defaultAction->isCheckable()
						&& defaultAction->isChecked() != button->isChecked())
					defaultAction->setChecked(button->isChecked()); }, Qt::QueuedConnection);
			const QString name = QString::fromLatin1(objectName);
			if (name == "actionZoomInButton" || name == "actionZoomOutButton")
				button->setFixedWidth(34);
		}
	};
	const auto addToolbarGroupSeparator = [this](const char* objectName) {
		QAction* separator = m_toolBar->addSeparator();
		if (QWidget* widget = m_toolBar->widgetForAction(separator))
			widget->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
		separator->setObjectName(objectName);
		separator->setProperty("toolbarGroupBoundary", true);
		return separator;
	};

	m_openCaseAction->setProperty("toolbarGroup", "Case");
	addToolbarButton(m_openCaseAction, "openCaseButton", Qt::ToolButtonTextOnly);
	addToolbarGroupSeparator("separatorCasePlayback");
	ui->actionSimulationStart->setProperty("toolbarGroup", "Playback");
	ui->actionSimulationPause->setProperty("toolbarGroup", "Playback");
	ui->actionSimulationStop->setProperty("toolbarGroup", "Playback");
	addToolbarButton(ui->actionSimulationStart, "actionRunButton", Qt::ToolButtonTextBesideIcon);
	addToolbarButton(ui->actionSimulationPause, "actionPauseButton", Qt::ToolButtonTextBesideIcon);
	// The button reads Pause or Resume. Its width fits the longer text, so the toolbar does not move when the text changes.
	if (auto* pauseToolButton = qobject_cast<QToolButton*>(m_toolBar->widgetForAction(ui->actionSimulationPause))) {
		const QString shownText = ui->actionSimulationPause->text();
		int widestText = 0;
		for (const char* candidate : {"Pause", "Resume"}) {
			ui->actionSimulationPause->setText(QString::fromLatin1(candidate));
			widestText = qMax(widestText, pauseToolButton->sizeHint().width());
		}
		ui->actionSimulationPause->setText(shownText);
		pauseToolButton->setFixedWidth(widestText);
	}
	addToolbarButton(ui->actionSimulationStop, "actionStopButton", Qt::ToolButtonTextBesideIcon);
	m_speedSlider->setFixedWidth(80);
	m_speedSlider->setFixedHeight(32);
	m_speedSlider->setProperty("toolbarGroup", "Playback");
	m_speedSlider->setAccessibleName("Simulation speed");
	m_speedSlider->setAccessibleDescription("Simulation speed, faster to the right");
	m_speedSlider->setFocusPolicy(Qt::StrongFocus);
	m_toolBar->addWidget(m_speedSlider);
	// The readout fits its widest text, so the toolbar does not move while the slider is dragged.
	m_speedLabel->ensurePolished();
	m_speedLabel->setFixedWidth(qMax(m_speedLabel->fontMetrics().horizontalAdvance("Fastest"),
		m_speedLabel->fontMetrics().horizontalAdvance("1000x")));
	m_speedLabel->setProperty("toolbarGroup", "Playback");
	m_toolBar->addWidget(m_speedLabel);
	addToolbarGroupSeparator("separatorPlaybackView");
	m_followAction->setProperty("toolbarGroup", "View");
	ui->actionZoomIn->setProperty("toolbarGroup", "View");
	ui->actionZoomOut->setProperty("toolbarGroup", "View");
	ui->actionFitView->setProperty("toolbarGroup", "View");
	addToolbarButton(m_followAction, "actionFollowButton", Qt::ToolButtonTextBesideIcon);
	m_followTrainCombo->setFixedWidth(180);
	m_followTrainCombo->setFixedHeight(32);
	m_followTrainCombo->setAccessibleName("Train to follow");
	m_toolBar->addWidget(m_followTrainCombo);
	m_followTrainCombo->setFocusPolicy(Qt::StrongFocus);
	addToolbarButton(ui->actionZoomIn, "actionZoomInButton", Qt::ToolButtonIconOnly);
	addToolbarButton(ui->actionZoomOut, "actionZoomOutButton", Qt::ToolButtonIconOnly);
	addToolbarButton(ui->actionFitView, "actionFitButton", Qt::ToolButtonTextOnly);
	setCommandBarTabOrder();
	QTimer::singleShot(0, this, &MainWindow::setCommandBarTabOrder);
	// The toolbar button exists now, so it can take its description.
	updateFollowAvailability();
}

void MainWindow::setCommandBarTabOrder() {
	QWidget* openCaseButton = m_toolBar->widgetForAction(m_openCaseAction);
	QWidget* runButton = m_toolBar->widgetForAction(ui->actionSimulationStart);
	QWidget* pauseButton = m_toolBar->widgetForAction(ui->actionSimulationPause);
	QWidget* stopButton = m_toolBar->widgetForAction(ui->actionSimulationStop);
	QWidget* followButton = m_toolBar->widgetForAction(m_followAction);
	QWidget* zoomInButton = m_toolBar->widgetForAction(ui->actionZoomIn);
	QWidget* zoomOutButton = m_toolBar->widgetForAction(ui->actionZoomOut);
	QWidget* fitButton = m_toolBar->widgetForAction(ui->actionFitView);
	const QList<QWidget*> commandButtons{
		openCaseButton, runButton, pauseButton, stopButton, followButton, zoomInButton, zoomOutButton, fitButton};
	for (QWidget* widget : commandButtons) {
		if (widget)
			widget->setFocusPolicy(Qt::StrongFocus);
	}
	if (m_speedSlider)
		m_speedSlider->setFocusPolicy(Qt::StrongFocus);
	if (m_followTrainCombo)
		m_followTrainCombo->setFocusPolicy(Qt::StrongFocus);
	QWidget::setTabOrder(openCaseButton, runButton);
	QWidget::setTabOrder(runButton, pauseButton);
	QWidget::setTabOrder(pauseButton, stopButton);
	QWidget::setTabOrder(stopButton, m_speedSlider);
	QWidget::setTabOrder(m_speedSlider, followButton);
	QWidget::setTabOrder(followButton, m_followTrainCombo);
	QWidget::setTabOrder(m_followTrainCombo, zoomInButton);
	QWidget::setTabOrder(zoomInButton, zoomOutButton);
	QWidget::setTabOrder(zoomOutButton, fitButton);
}

void MainWindow::setupOutputFolderAction() {
	// The two entries for the folder of the next runs, below the run commands of the Simulation menu.
	m_outputFolderAction = new QAction("Set Output Folder...", this);
	m_outputFolderAction->setObjectName("actionSetOutputFolder");
	connect(m_outputFolderAction, &QAction::triggered, m_runController, &RunController::chooseOutputFolder);
	ui->menuSimulation->addSeparator();
	ui->menuSimulation->addAction(m_outputFolderAction);
	ui->menuSimulation->addAction("Open Output Folder", m_runController, &RunController::openOutputFolder)->setObjectName("actionOpenOutputFolder");
}

void MainWindow::setupLogPane() {
	// in-app logging pane (ConsoleWidget installs its own streambuf on construction)
	m_logPane = new ConsoleWidget(this);
	addDockWidget(Qt::BottomDockWidgetArea, m_logPane);
	m_logPane->hide();
	if (ui->menuView)
		addViewDockAction(m_logPane)->setShortcut(QKeySequence("Ctrl+Shift+L"));
}

void MainWindow::setupValidationDocks() {
	// scene validation panel: dockable table of SceneDiagnostic entries, empty until a scene loads
	m_validation = new ValidationPanel(this);
	m_validation->setDocument(m_document);
	m_validation->setDiagnostics(m_session->mutableDiagnostics());
	m_validation->setAdvancedDetails([this] { return advancedDetailsEnabled(); });
	m_validation->setDurationOverride([this] {
		return m_runController->durationOverride();
	});
	m_validation->setLoadedDataContext([this] {
		ValidationPanel::LoadedDataContext context;
		context.sceneDir = m_session->sceneDir();
		context.sceneIsBundle = m_session->sceneIsBundle();
		context.bundleVersion = m_session->sceneBundleVersion();
		context.runtimeStatus = m_runController->runtimeStatus();
		context.runtimeDiagnostics = m_runController->runtimeDiagnostics();
		context.appliedScenarioId = m_runSelection.appliedScenarioId();
		context.resultsAvailable = m_runController->resultsAvailable();
		return context;
	});
	connect(m_validation, &ValidationPanel::statusChanged, this, &MainWindow::updateCaseLayersPanel);
	connect(m_validation, &ValidationPanel::refreshed, this, [this] {
		m_editorDocks.scenarioPanel()->refresh();
		m_editorDocks.passengerPanel()->refresh();
		m_editorDocks.demandPanel()->refresh();
		updateSceneActions();
	});
	connect(m_validation, &ValidationPanel::targetActivated, this, &MainWindow::openLoadedDataTarget);
	connect(m_validation, &ValidationPanel::itemActivated, this, &MainWindow::openDiagnosticItem);
	m_validationDock = new QDockWidget("Case Validation", this);
	m_validationDock->setObjectName("sceneValidationDock");
	m_validationDock->setWidget(m_validation->table());
	addDockWidget(Qt::BottomDockWidgetArea, m_validationDock);
	m_validationDock->hide();
	tabifyDockWidget(m_logPane, m_validationDock);
	if (ui->menuView)
		addViewDockAction(m_validationDock)->setShortcut(QKeySequence("Ctrl+Shift+V"));

	m_loadedDataDock = new QDockWidget("Loaded Data", this);
	m_loadedDataDock->setObjectName("loadedDataDock");
	m_loadedDataDock->setWidget(m_validation->tree());
	addDockWidget(Qt::BottomDockWidgetArea, m_loadedDataDock);
	m_loadedDataDock->hide();
	tabifyDockWidget(m_validationDock, m_loadedDataDock);
	tabifyDockWidget(m_loadedDataDock, m_runResultsPanel->dock());
	if (ui->menuView)
		addViewDockAction(m_loadedDataDock);
}

void MainWindow::setupAdvancedDetailsAction() {
	m_advancedDetailsAction = new QAction(QStringLiteral("Advanced Details"), this);
	m_advancedDetailsAction->setObjectName(QStringLiteral("actionAdvancedDetails"));
	m_advancedDetailsAction->setCheckable(true);
	m_advancedDetailsAction->setToolTip(QStringLiteral("Show Loaded Data, validation details and warnings"));
	QSettings detailsSettings;
	m_advancedDetailsAction->setChecked(detailsSettings.value(kAdvancedDetailsKey, false).toBool());
	if (ui->menuView) {
		ui->menuView->addSeparator();
		ui->menuView->addAction(m_advancedDetailsAction);
	}
	connect(m_advancedDetailsAction, &QAction::toggled, this, [this](bool enabled) {
		QSettings settings;
		settings.setValue(kAdvancedDetailsKey, enabled);
		settings.sync();
		if (m_loadedDataDock) {
			m_loadedDataDock->setVisible(enabled);
			if (enabled)
				m_loadedDataDock->raise();
		}
		if (!enabled && m_validationDock)
			m_validationDock->hide();
		m_validation->updateStatus();
		m_editorDocks.scenarioPanel()->updatePresentation();
		refreshRunResultsSummary();
		updateDiagramActions();
	});
}

void MainWindow::connectIncidentTargetPick() {
	// The button of the inspector adds an incident for the signal or the train that it shows.
	connect(m_inspector, &InspectorPanel::incidentRequested, this, [this] {
		QString selected;
		addIncidentFromView(selectedIncidentTarget(selected));
	});
	// The button of the inspector that cancels the train that it shows during a run.
	connect(m_inspector, &InspectorPanel::cancelServiceRequested, this, [this] { cancelServiceFromView(m_inspector->selectedTrainIndex()); });
	// The target of an incident can come from the selection on the network view. Add Incident takes it, and the pick button
	// of the panel waits for the next item that a click or Edit > Find... selects there.
	m_editorDocks.incidentPanel()->setDefaultTarget([this] {
		QString selected;
		const IncidentTarget target = selectedIncidentTarget(selected);
		// The edit that adds the incident can draw the preview again, which clears the status bar, so the message follows.
		if (!selected.isEmpty() && !m_editorDocks.incidentPanel()->offersTarget(target)) {
			const QString message = selected == "item"
				? QString("The new incident has no target: select a signal or a train first")
				: QString("The new incident has no target: the selected %1 cannot be its target").arg(selected);
			QTimer::singleShot(0, this, [this, message] { statusBar()->showMessage(message, 8000); });
		}
		return target;
	});
	connect(m_editorDocks.incidentPanel(), &IncidentPanel::targetPickToggled, this, &MainWindow::setIncidentTargetPick);
	// The inspector, whose slots were connected first, has taken the new selection when these run.
	const auto pickTarget = [this] { pickIncidentTarget(); };
	connect(scene, &NetworkScene::MousePressedOnPreview, this, pickTarget);
	connect(scene, &NetworkScene::MousePressedOnNode, this, pickTarget);
	connect(scene, &NetworkScene::MousePressedOnStationNode, this, pickTarget);
	connect(scene, &NetworkScene::MousePressedOnArc, this, pickTarget);
	connect(scene, &NetworkScene::MousePressedOnConnection, this, pickTarget);
	connect(scene, &NetworkScene::MousePressedOnSignal, this, pickTarget);
	connect(scene, &NetworkScene::MousePressedOnTrain, this, pickTarget);
	connect(scene, &NetworkScene::MousePressedOnPassenger, this, pickTarget);
	// The end of a drag gives the view its hand cursor again.
	connect(networkView, &NetworkView::interactionFinished, this, [this] {
		if (m_editorDocks.incidentPanel()->isPickingTarget())
			networkView->viewport()->setCursor(Qt::CrossCursor);
	});
}

void MainWindow::setupStatusBarFields() {
	// permanent status-bar field for the scene validation summary, so it does
	// not clobber transient load/save messages
	statusBar()->addPermanentWidget(m_validation->statusLabel());
	m_zoomStatusLabel = new QLabel(this);
	m_zoomStatusLabel->setObjectName("zoomStatusLabel");
	statusBar()->addPermanentWidget(m_zoomStatusLabel);
	updateZoomStatus();
}

void MainWindow::connectViewActions() {
	// Connect zoom actions
	connect(ui->actionZoomIn, &QAction::triggered, this, &MainWindow::zoomIn);
	connect(ui->actionZoomOut, &QAction::triggered, this, &MainWindow::zoomOut);
	connect(ui->actionFitView, &QAction::triggered, this, &MainWindow::fitToView);
	ui->actionFitView->setToolTip(withShortcut("Fit the network to the window", ui->actionFitView));
	// Quit closes the window, so it asks about unsaved changes and stops a running simulation
	// like the close button does. The application exits when its last window has closed.
	connect(ui->actionQuit, &QAction::triggered, this, &QWidget::close);
}

void MainWindow::setupDiagramsMenu() {
	// Diagrams menu
	m_diagramsMenu = menuBar()->addMenu("&Diagrams");
	// An entry that asks for more input in a dialog ends in an ellipsis.
	for (const ResultViewEntry& view : kResultViewEntries) {
		if (view.startsGroup)
			m_diagramsMenu->addSeparator();
		QAction* action = m_diagramsMenu->addAction(view.asksForInput ? QString(view.name) + "..." : QString(view.name));
		connect(action, &QAction::triggered, m_resultViews, view.open);
	}
	updateDiagramActions();
}

MainWindow::~MainWindow() {
	// A window destroyed while shown, at the end of a scripted run, would hide its docks in ~QWidget, after the members
	// of MainWindow are gone, and the visibilityChanged slots of the docks read them. A window that the user closed is
	// hidden already.
	hide();
	m_updateTelemetry->stopTelemetry();
	m_runController->clearSimulationWorker(true);
	if (const auto windowDestroyed = mainWindowTestHooks().windowDestroyed)
		windowDestroyed();
}

void MainWindow::closeEvent(QCloseEvent* event) {
	const bool confirmed = m_closeConfirmed;
	m_closeConfirmed = false;
	if (!confirmed && !m_session->maybeSaveScene()) {
		event->ignore();
		return;
	}
	// A running simulation is stopped first. The window closes when its worker has finished.
	if (m_runController->deferUntilRunStopped([this] { m_closeConfirmed = true; close(); })) {
		event->ignore();
		return;
	}
	m_runController->clearSimulationWorker(true);
	// The window closes now, so nothing is left to recover: the user saved the scene or discarded it.
	if (m_recovery)
		m_recovery->shutdown();
	QMainWindow::closeEvent(event);
}

void MainWindow::childEvent(QChildEvent* event) {
	QMainWindow::childEvent(event);
	if (auto* tabBar = qobject_cast<QTabBar*>(event->child()); tabBar && event->polished()) {
		tabBar->setFocusPolicy(Qt::NoFocus);
		// The names of tabbed docks end in an ellipsis when the bar is narrow, down to the minimum width that egtrain.qss gives
		// a tab, and the bar scrolls when the tabs still do not fit. The tooltip of a tab, set by Qt, gives the whole name.
		tabBar->setElideMode(Qt::ElideRight);
		tabBar->setUsesScrollButtons(true);
		for (QToolButton* scrollButton : tabBar->findChildren<QToolButton*>())
			scrollButton->setFocusPolicy(Qt::NoFocus);
	}
}

// Qt moves the docks behind the front tab of a group out of the window but leaves them shown, so Tab would reach their fields
// out of sight. The scroll buttons of the tab bars in the docks are passed over too: the arrow keys choose a tab of a focused
// tab bar. The search for the next field is that of QWidget::focusNextPrevChild(). A floating dock has a Tab order of its own.
bool MainWindow::focusNextPrevChild(bool next) {
	const int focusFlag = QGuiApplication::styleHints()->tabFocusBehavior() == Qt::TabFocusAllControls ? Qt::TabFocus : Qt::StrongFocus;
	QWidget* const current = focusWidget() ? focusWidget() : this;
	for (QWidget* widget = next ? current->nextInFocusChain() : current->previousInFocusChain(); widget && widget != current;
		widget = next ? widget->nextInFocusChain() : widget->previousInFocusChain()) {
		QWidget* proxy = widget->focusProxy();
		while (proxy && proxy->focusProxy())
			proxy = proxy->focusProxy();
		const QWidget* taker = proxy ? proxy : widget;
		const QDockWidget* dock = nullptr;
		for (const QWidget* ancestor = widget; ancestor && !dock; ancestor = ancestor->parentWidget())
			dock = qobject_cast<const QDockWidget*>(ancestor);
		if ((taker->focusPolicy() & focusFlag) == focusFlag && taker->isEnabled() && widget->isEnabled() && widget->isVisibleTo(this)
			&& proxy != current && !(proxy && (next ? proxy->isAncestorOf(widget) : widget->isAncestorOf(proxy)))
			&& !(dock && !dock->isFloating() && !rect().intersects(dock->geometry()))
			&& !(qobject_cast<const QToolButton*>(widget) && qobject_cast<const QTabBar*>(widget->parentWidget()))) {
			widget->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
			return true;
		}
	}
	return false;
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
	m_session->dragEnter(event);
}
void MainWindow::dropEvent(QDropEvent* event) {
	m_session->drop(event);
}
telemetry::OperationObservation MainWindow::captureTelemetryOperation() const noexcept {
	return m_updateTelemetry->captureOperation();
}

void MainWindow::registerEditorDock(QDockWidget* dock) {
	m_editorActions.insert(dock, telemetry::registerEditor(dock, editorsMenu(), [this] { return captureTelemetryOperation(); }));
	// The dock also takes Undo and Redo, so that they work while it floats as a window of its own.
	dock->addAction(m_undoAction);
	dock->addAction(m_redoAction);
}

QAction* MainWindow::addViewDockAction(QDockWidget* dock) {
	// An empty capture submits no telemetry.
	QAction* action = telemetry::registerEditor(dock, ui->menuView, {});
	m_viewDockActions.insert(dock, action);
	return action;
}

QMenu* MainWindow::createPopupMenu() {
	QMenu* menu = QMainWindow::createPopupMenu();
	if (!menu) return nullptr;
	// The menu of a dock title has the entries of the Editors and View menus instead of the built-in actions of the docks.
	for (const QHash<QDockWidget*, QAction*>* actions : {&m_editorActions, &m_viewDockActions})
		for (auto it = actions->cbegin(); it != actions->cend(); ++it) {
			QAction* original = it.key()->toggleViewAction();
			if (!menu->actions().contains(original)) continue;
			menu->insertAction(original, it.value());
			menu->removeAction(original);
		}
	return menu;
}

void MainWindow::revealEditorDock(QDockWidget* dock) {
	revealEditorDock(dock, captureTelemetryOperation());
}

void MainWindow::revealEditorDock(QDockWidget* dock, const telemetry::OperationObservation& operation) {
	if (dock == m_editorDocks.caseSettingsDock() || dock == m_editorDocks.infrastructureDock()
		|| dock == m_editorDocks.trainUnitDock() || dock == m_editorDocks.compositionDock()
		|| dock == m_editorDocks.signallingDock() || dock == m_editorDocks.serviceDock() || dock == m_editorDocks.timetableGenerationDock()
		|| dock == m_editorDocks.trafficManagementDock() || dock == m_editorDocks.incidentDock()
		|| dock == m_editorDocks.passengerDock())
		telemetry::revealEditor(dock, operation);
	else if (dock) {
		dock->show();
		dock->raise();
	}
}

bool MainWindow::openSceneDirectory(const QString& dir) {
	return m_session->openSceneDirectory(dir);
}

std::string MainWindow::selectScenario(const std::string& id) {
	const std::vector<SceneScenario>& scenarios = m_document->model().scenarios;
	const auto found = std::find_if(scenarios.begin(), scenarios.end(), [&id](const SceneScenario& scenario) { return scenario.id == id; });
	if (found != scenarios.end())
		m_editorDocks.scenarioPanel()->selectScenario(static_cast<int>(found - scenarios.begin()));
	return sceneMissingScenarioMessage(m_document->model(), id);
}

bool MainWindow::dialogsSuppressed() const {
	return e2eDialogsSuppressed();
}

void MainWindow::commitPendingEdits() {
	commitPendingEditorValues();
}

bool MainWindow::afterRunStopped(std::function<void()> action) {
	return m_runController->deferUntilRunStopped(std::move(action));
}

void MainWindow::bringToFront() {
	setWindowState((windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
	raise();
	activateWindow();
	if (const auto& hook = mainWindowTestHooks().windowBroughtToFront)
		hook(*this);
}

void MainWindow::offerUpdateCheck() {
	m_updateTelemetry->startUpdateCheck(true);
}

QString MainWindow::recoveredSceneSource() const {
	return m_recoveredSourceHint;
}

SceneLoadResult MainWindow::readScene(const QString& path, bool& identityOk) {
	const qint64 loadStarted = startupTimingEnabled() ? startupTimingNowNanoseconds() : 0;
	SceneLoadResult result = loadScenePath(path.toStdString());
	identityOk = !startupTimingEnabled()
		|| matchesExpectedStartupIdentity(startupIdentity(path, result.scene, result.inputSnapshot), true);
	if (startupTimingEnabled())
		recordStartupTiming(QStringLiteral("canonical_load"), m_startupTrials.iteration(), -1,
			startupTimingNowNanoseconds() - loadStarted, QStringLiteral("scene_open"),
			QStringLiteral("MainWindow::openSceneDirectory"), identityOk);
	return result;
}

void MainWindow::connectSceneSession() {
	connect(m_session, &SceneSession::sceneActionsChanged, this, &MainWindow::updateSceneActions);
	connect(m_session, &SceneSession::sceneWillBeReplaced, this, &MainWindow::sceneWillBeReplaced);
	connect(m_session, &SceneSession::sceneCreated, this, &MainWindow::sceneCreated);
	connect(m_session, &SceneSession::sceneSaved, this, &MainWindow::sceneSaved);
}

void MainWindow::sceneWillBeReplaced() {
	// The result windows and the traction curves show the case that is going.
	m_resultViews->closeAll();
	// The teardown releases Follow.
	m_passengerMonitor->clear();
	teardownGUI();
	simulation.resetState();
	m_runSelection.includeAll();
	m_runController->sceneWillBeReplaced();
}

void MainWindow::resetForNewScene(const QString& baselineNote, bool saved, const RecoverySource& recovery,
	bool resetInfrastructureSelection) {
	m_runController->selectSceneOutputFolder(m_document->model().name);
	m_runController->clearDelayBaseline(baselineNote);
	m_runSelection.selectScenario(m_document->model().defaultScenarioId);
	if (m_runSelection.scenarioId().empty() && !m_document->model().scenarios.empty()) {
		m_runSelection.selectScenario(m_document->model().scenarios.front().id);
		m_document->mutableModel().defaultScenarioId = m_runSelection.scenarioId();
	}
	m_history->reset(m_document->model(), saved);
	recoverySceneReplaced(recovery);
	m_runSelection.clearModifiedScenarios();
	m_editorDocks.passengerPanel()->clearImportResult();
	m_runController->setStartOffsetSeconds(baseTimeToSeconds(m_document->model().baseTime));
	invalidateRunResults();
	m_session->updateSceneWindowTitle();
	updateCaseLayersPanel();
	updateSceneActions();
	refreshIncidentPanel();
	refreshInfrastructurePanel(resetInfrastructureSelection);
	refreshValidationPanel();
	renderTrackPreview(m_document->model());
}

void MainWindow::sceneCreated(const telemetry::OperationObservation& operation) {
	resetForNewScene(QStringLiteral("Baseline cleared: a new case was created"), false, RecoverySource(), false);
	statusBar()->showMessage("New case created");
	telemetry::revealEditor(m_editorDocks.caseSettingsDock(), operation);
	telemetry::revealEditor(m_editorDocks.infrastructureDock(), operation);
}

bool MainWindow::sceneOpened(const SceneSession::OpenedScene& opened) {
	resetForNewScene(QStringLiteral("Baseline cleared: another case was opened"), !opened.recovered,
		opened.recovered ? RecoverySource() : recoverySourceOf(opened.path, opened.bundle), !opened.reloadingSameScene);
	if (!opened.recovered)
		m_session->addRecentScene(opened.path);
	statusBar()->showMessage((opened.reloadingSameScene ? QString("Reloaded %1") : QString("Opened %1"))
			.arg(QString::fromStdString(m_document->model().name)));
	if (startupTimingEnabled()) {
		if (!opened.timingIdentityOk) {
			failStartupTiming(QStringLiteral("scene identity, counts, or canonical input snapshot changed"));
			return false;
		}
		m_startupTrials.rememberScene(opened.path);
		networkView->armTimingPaint(QStringLiteral("preview"), m_startupTrials.iteration());
	}
	if (m_loadedDataDock && advancedDetailsEnabled()) {
		m_loadedDataDock->show();
		m_loadedDataDock->raise();
	}
	return true;
}

void MainWindow::sceneSaved() {
	m_history->markSaved();
	m_document->markSaved();
	recoverySceneSaved();
	m_runSelection.clearModifiedScenarios();
	m_session->updateSceneWindowTitle();
	updateSceneActions();
	refreshValidationPanel();
	m_editorDocks.compositionPanel()->refresh();
	m_editorDocks.trainUnitPanel()->refresh();
	m_editorDocks.servicePanel()->refresh();
	refreshIncidentPanel();
	refreshInfrastructurePanel();
	m_editorDocks.passengerPanel()->refresh();
	// Last, because refreshing the panels redraws the track preview, which clears the status bar.
	statusBar()->showMessage("Case saved");
}

bool MainWindow::telemetryActive() const {
	return m_updateTelemetry->sender() != nullptr;
}

int MainWindow::stepDelayMs() const {
	return stepDelayForSlider(m_speedSlider->value());
}

void MainWindow::validateScene() {
	refreshValidationPanel();
}

void MainWindow::showLoadedData() {
	if (m_loadedDataDock) {
		m_loadedDataDock->show();
		m_loadedDataDock->raise();
	}
}

void MainWindow::showValidation() {
	if (m_validationDock) {
		m_validationDock->show();
		m_validationDock->raise();
	}
}

void MainWindow::connectRunController() {
	connect(m_runController, &RunController::runPreparing, this, &MainWindow::runPreparing);
	connect(m_runController, &RunController::sceneActionsChanged, this, &MainWindow::updateSceneActions);
	connect(m_runController, &RunController::loadedDataChanged, this, [this] { m_validation->refreshLoadedData(); });
	connect(m_runController, &RunController::caseLayersChanged, this, &MainWindow::updateCaseLayersPanel);
	connect(m_runController, &RunController::runStarting, this, &MainWindow::runStarting);
	connect(m_runController, &RunController::runPhaseChanged, this, &MainWindow::runPhaseChanged);
	connect(m_runController, &RunController::runPanelsChanged, this, &MainWindow::runPanelsChanged);
	connect(m_runController, &RunController::playbackEnded, this, &MainWindow::clearTrackStates);
	connect(m_runController, &RunController::resultsKept, this, &MainWindow::refreshRunResults);
	connect(m_runController, &RunController::resultsDiscarded, this, &MainWindow::resultsDiscarded);
	connect(m_runController, &RunController::runProgressEnded, this, [this] { progressBar->hide(); });
	connect(m_runController, &RunController::runEnded, this, &MainWindow::runEnded);
	connect(m_runController, &RunController::delayBaselineChanged, this, &MainWindow::delayBaselineChanged);
}

void MainWindow::runPreparing() {
	statusBar()->showMessage("Preparing the run...");
	if (!startupTimingEnabled())
		QApplication::processEvents();
}

void MainWindow::teardownForRun() {
	const NetworkPresenter::PreviewFit previewFit = m_presenter->previewFit();
	teardownGUI();
	m_presenter->restorePreviewFit(previewFit);
}

std::vector<SceneDiagnostic> MainWindow::timedPreparation(
	const std::function<std::vector<SceneDiagnostic>()>& prepare, bool& identityOk) {
	const bool identityBeforePrepare = !startupTimingEnabled()
		|| startupTimingIdentityMatches(m_session->sceneDir(), m_document->model());
	const qint64 prepareStarted = startupTimingEnabled() ? startupTimingNowNanoseconds() : 0;
	std::vector<SceneDiagnostic> diagnostics = prepare();
	identityOk = identityBeforePrepare
		&& (!startupTimingEnabled() || startupTimingIdentityMatches(m_session->sceneDir(), m_document->model()));
	if (startupTimingEnabled())
		recordStartupTiming(QStringLiteral("native_runtime_construction"), m_startupTrials.iteration(),
			-1, startupTimingNowNanoseconds() - prepareStarted,
			QStringLiteral("simulation.prepareScene"), QStringLiteral("MainWindow::runScene"),
			identityOk);
	return diagnostics;
}

void MainWindow::buildRunCanvas() {
	setupGUI();
	fitView();
	if (PlaybackProfiler::enabled())
		m_playbackProfileViewApplied = false;
}

bool MainWindow::startupTimingHoldsRun(bool identityOk) {
	if (!startupTimingEnabled())
		return false;
	if (!identityOk) {
		failStartupTiming(QStringLiteral("scene identity or counts changed during native preparation"));
		return true;
	}
	networkView->armTimingPaint(QStringLiteral("runtime"), m_startupTrials.iteration());
	statusBar()->showMessage(QString("Prepared case: %1").arg(QString::fromStdString(m_document->model().name)));
	return true;
}

void MainWindow::runStarting() {
	clearReplay();
	// Preparing the run forgot the passengers that the run copies.
	updateWatchedPassengers();
	m_byHandMeasureCount = 0;
	progressBar->show();
}

void MainWindow::runPhaseChanged(RunController::RunPhase phase) {
	switch (phase) {
		case RunController::RunPhase::Idle:
			// Pause and Stop only mean something while a worker exists.
			if (ui->actionSimulationPause) {
				ui->actionSimulationPause->setEnabled(false);
				ui->actionSimulationPause->setText("Pause");
				ui->actionSimulationPause->setChecked(false);
			}
			if (ui->actionSimulationStop)
				ui->actionSimulationStop->setEnabled(false);
			if (m_outputFolderAction)
				m_outputFolderAction->setEnabled(true);
			break;
		case RunController::RunPhase::Running:
			ui->actionSimulationPause->setEnabled(true);
			ui->actionSimulationStop->setEnabled(true);
			// A run keeps the output folder it was prepared with.
			if (m_outputFolderAction)
				m_outputFolderAction->setEnabled(false);
			break;
		case RunController::RunPhase::Stopping:
			ui->actionSimulationPause->setEnabled(false);
			ui->actionSimulationStop->setEnabled(false);
			break;
	}
}

void MainWindow::runPanelsChanged() {
	refreshInfrastructurePanel();
	refreshIncidentPanel();
	updateSceneActions();
	updateInspectorIncidentAction();
}

bool MainWindow::endFollowing() {
	const bool hadFollowTarget = m_followTrainIndex >= 0
		|| (m_followAction && m_followAction->isChecked());
	setFollowTrain(-1);
	return hadFollowTarget;
}

void MainWindow::resultsDiscarded(bool stoppedByUser, bool sceneChangedDuringRun) {
	// The inspector shows values of the run that is gone.
	m_inspector->handleDisableHighlight();
	if (m_runResultsPanel)
		m_runResultsPanel->clear(sceneChangedDuringRun ? QStringLiteral("No results: the case changed during the run")
				: stoppedByUser						   ? QStringLiteral("No results: the run was stopped")
													   : QStringLiteral("No results: the run failed"),
			QStringLiteral("Run Results"));
}

bool MainWindow::runFinished() {
	const auto hook = mainWindowTestHooks().runFinished;
	return hook && hook(*this);
}

void MainWindow::replayReady(GuiReplayHistory history) {
	m_completedReplay = std::move(history);
	if (!m_completedReplay.empty() || m_completedReplay.oversize())
		showReplayBar();
}

void MainWindow::runEnded() {
	// A completed run can be replayed, so a train that has left can be followed in it.
	updateFollowAvailability();
	runPanelsChanged();
	// A save or an edit of the case settings during the run showed these panels while the run kept them from editing.
	for (SceneEditorPanel* panel : std::initializer_list<SceneEditorPanel*>{m_editorDocks.servicePanel(), m_editorDocks.timetableStopsPanel(),
			 m_editorDocks.timetableVariantPanel(), m_editorDocks.serviceConnectionPanel(), m_editorDocks.transferConnectionPanel(),
			 m_editorDocks.passengerPanel(), m_editorDocks.demandPanel()})
		panel->refresh();
	updatePlannedIncidents();
	m_editorDocks.trainUnitSourceLinker()->processChanges();
	// A search that the run did not answer before it ended is done in the completed run.
	if (m_pendingPassengerSearch) {
		const std::pair<PassengerQuery, int> pending = *m_pendingPassengerSearch;
		runPassengerSearch(pending.first, pending.second);
	}
	updatePassengerMonitor();
}

void MainWindow::delayBaselineChanged() {
	refreshRunResults();
	updateDiagramActions();
}

namespace {
// The row of an infrastructure panel that the preview marks.
NetworkPresenter::PreviewOptions infrastructurePreviewOptions(const InfrastructurePanel& panel) {
	NetworkPresenter::PreviewOptions options;
	options.selectedFacet = panel.facetKey().toStdString();
	options.selectedId = panel.selectionId().toStdString();
	options.selectedRouteSection = panel.selectedRouteSection();
	return options;
}
} // namespace

void MainWindow::renderTrackPreview(const SceneModel& sceneModel) {
	m_inspector->clearPreviewInspection();
	m_presenter->resetPreviewFit();
	std::vector<std::pair<InfrastructurePanel*, QString>> infrastructureSelections;
	for (InfrastructurePanel* panel : m_editorDocks.infrastructurePanels())
		infrastructureSelections.emplace_back(panel, panel->selectionId());
	if (m_snapshot || m_presenter->hasContent()) {
		// A dirty edit invalidates run results; clear the runtime-owned item
		// observers before rebuilding the authoring preview so no stale pointers
		// remain after the scene is cleared.
		teardownGUI();
		for (const auto& [panel, selectionId] : infrastructureSelections)
			panel->setSelectionId(selectionId);
	} else {
		m_presenter->clear();
	}
	m_showingTrackPreview = true;
	InfrastructurePanel* markingPanel = m_editorDocks.markingInfrastructurePanel();
	NetworkPresenter::PreviewOptions options = infrastructurePreviewOptions(*markingPanel);
	// Only a preview of the document takes the mark of another row in place, until the document changes.
	if (&sceneModel == &m_document->model())
		options.modelGeneration = m_document->modelGeneration();
	// The signals are those of a run of the selected scenario, which can give the areas another level.
	m_previewSignallingLevel = scenarioSignallingLevel();
	const std::optional<SceneModel> asRun = m_previewSignallingLevel ? sceneAsRunByScenario(sceneModel, selectedScenario()) : std::nullopt;
	const NetworkPresenter::PreviewOutcome outcome = m_presenter->showPreview(asRun ? *asRun : sceneModel, options);
	// The preview marks the selected row, which the line under the table names.
	markingPanel->setMarkShown(true);
	if (!outcome.available) {
		statusBar()->showMessage("This case has no tracks to draw");
		return;
	}
	if (outcome.fitted)
		updateViewportOverlays();
	updatePlannedIncidents();
	// A message about the case before the edit no longer holds.
	statusBar()->clearMessage();
}

void MainWindow::startRecovery() {
	m_recovery.reset();
	const QString root = recoveryRoot();
	if (root.isEmpty())
		return;
	m_recovery = std::make_unique<RecoveryController>(root);
	connect(m_recovery.get(), &RecoveryController::writeFailed, this, [this](const QString& message) {
		if (m_recoveryFailureShown)
			return;
		m_recoveryFailureShown = true;
		const QString text = QStringLiteral("Autosave unavailable: %1. Save the case to keep your edits.").arg(message);
		// The hint of a target pick stays until the pick ends, and the message follows it.
		if (m_editorDocks.incidentPanel()->isPickingTarget())
			m_heldRecoveryFailure = text;
		else
			statusBar()->showMessage(text);
	});
	// A copy that is written again ends the failure, and a later failure is reported again.
	connect(m_recovery.get(), &RecoveryController::written, this, [this] {
		if (!m_recoveryFailureShown)
			return;
		m_recoveryFailureShown = false;
		m_heldRecoveryFailure.clear();
		if (statusBar()->currentMessage().startsWith(QLatin1String("Autosave unavailable")))
			statusBar()->clearMessage();
	});
}

void MainWindow::recoverySceneChanged() {
	if (!m_recovery)
		return;
	if (!m_document->isDirty()) {
		m_recovery->noteClean();
		return;
	}
	RecoverySource source = m_recoverySource;
	source.displayName = QString::fromStdString(m_document->model().name);
	m_recovery->noteEdited(m_history->head(), source, m_document->revision());
}

void MainWindow::recoverySceneSaved() {
	m_recoverySource = recoverySourceOf(m_session->sceneDir(), m_session->sceneIsBundle());
	m_recoveredSourceHint.clear();
	m_heldRecoveryFailure.clear();
	if (m_recovery)
		m_recovery->noteSaved();
}

void MainWindow::recoverySceneReplaced(const RecoverySource& source) {
	m_recoverySource = source;
	m_recoveredSourceHint.clear();
	m_recoveryFailureShown = false;
	m_heldRecoveryFailure.clear();
	if (!m_recovery)
		return;
	m_recovery->noteReplaced();
	// A scene that is new or recovered has no saved state, so a copy of it is due.
	if (m_document->isDirty())
		recoverySceneChanged();
}

bool MainWindow::offerRecovery(const QString& crashNote) {
	RecoveryScan scan = m_recovery ? m_recovery->scan() : RecoveryScan();
	const auto openable = [&scan]() {
		return std::any_of(scan.candidates.begin(), scan.candidates.end(),
			[](const RecoveryCandidate& candidate) { return candidate.state == RecoveryCandidateState::Openable; });
	};
	if (!crashNote.isEmpty()) {
		EG_LOG(AppUi, Warning) << "EGTRAIN closed unexpectedly the last time it ran. Crash note: " << crashNote.toStdString() << '\n';
		// Without a copy to offer, the note has a notice of its own.
		if (!openable()) {
			QMessageBox notice(QMessageBox::Warning, QStringLiteral("EGTRAIN Closed Unexpectedly"),
				QStringLiteral("EGTRAIN closed unexpectedly the last time it ran. A crash note was saved to:\n%1")
					.arg(QDir::toNativeSeparators(crashNote)),
				QMessageBox::Ok, this);
			notice.setObjectName(QStringLiteral("crashNotice"));
			notice.setInformativeText(QStringLiteral("Attach it when you report the problem."));
			notice.setTextInteractionFlags(Qt::TextSelectableByMouse);
			const QPushButton* showNote = notice.addButton(QStringLiteral("Show Crash Note"), QMessageBox::ActionRole);
			notice.exec();
			if (notice.clickedButton() == showNote)
				QDesktopServices::openUrl(QUrl::fromLocalFile(crashNote));
		}
	}
	// A copy that this version cannot open is listed with the others and never offered alone.
	while (openable()) {
		RecoveryPrompt prompt(scan, this, QRect(), crashNote);
		if (const auto& dialogShown = mainWindowTestHooks().dialogShown)
			dialogShown(prompt, "recoveryPrompt");
		prompt.exec();
		const int index = prompt.selectedIndex();
		if (index < 0 || index >= scan.candidates.size())
			return false;
		const RecoveryCandidate candidate = scan.candidates.at(index);
		if (prompt.result() == RecoveryPrompt::Recover)
			return openRecoveredScene(candidate);
		if (prompt.result() != RecoveryPrompt::Discard)
			return false;
		if (!m_recovery->discard(candidate).ok)
			statusBar()->showMessage(QStringLiteral("A recovery copy could not be removed."), 8000);
		scan.candidates.removeAt(index);
		scan.removedOverCap = 0;
	}
	return false;
}

bool MainWindow::openRecoveredScene(const RecoveryCandidate& candidate) {
	// The copy is no file that the user opened, so nothing about it is reported.
	if (!m_session->openSceneDirectory(candidate.bundlePath, telemetry::OperationObservation(), SceneSession::OpenOrigin::Recovered))
		return false;
	// The scene stays unsaved and untitled. Its original is not touched until the user saves over it.
	m_recoverySource = candidate.source;
	m_recoveredSourceHint = candidate.source.path;
	// The copy now belongs to this scene, so that a crash right after the recovery loses nothing.
	if (m_recovery && !m_recovery->adopt(candidate).ok)
		recoverySceneChanged();
	statusBar()->showMessage(QStringLiteral("Recovered %1. It is not saved: choose Save As to keep it.")
			.arg(QString::fromStdString(m_document->model().name)));
	return true;
}

void MainWindow::updateSceneActions() {
	if (m_saveSceneAction)
		m_saveSceneAction->setEnabled(m_document->isLoaded());
	if (m_saveSceneAsAction)
		m_saveSceneAsAction->setEnabled(m_document->isLoaded());
	if (m_exportNetworkImageAction)
		m_exportNetworkImageAction->setEnabled(m_document->isLoaded());
	if (ui->actionSimulationStart) {
		const bool sceneRunnable = m_document->isLoaded() && !m_runController->running() && !hasErrors(m_session->diagnostics());
		ui->actionSimulationStart->setEnabled(sceneRunnable);
	}
	// The editors of what a run uses. Case Settings, Rolling Stock Units and Compositions stay open during a run, and
	// refreshInfrastructurePanel() does the same for Infrastructure and for the infrastructure of Signalling.
	for (QDockWidget* dock : {m_editorDocks.serviceDock(), m_editorDocks.timetableGenerationDock(),
			 m_editorDocks.trafficManagementDock(), m_editorDocks.passengerDock(), m_editorDocks.incidentDock()}) {
		if (dock)
			dock->widget()->setEnabled(m_document->isLoaded() && !m_runController->running());
	}
	updateUndoRedoActions();
	updateDiagramActions();
	if (QMenu* recentScenesMenu = m_session->recentScenesMenu())
		recentScenesMenu->setEnabled(!SceneSession::recentScenes().isEmpty());
}

bool MainWindow::savedShowPassengers() {
	return QSettings().value(kShowPassengersKey, false).toBool();
}

bool MainWindow::advancedDetailsEnabled() const {
	if (m_advancedDetailsAction)
		return m_advancedDetailsAction->isChecked();
	QSettings settings;
	return settings.value(kAdvancedDetailsKey, false).toBool();
}

void MainWindow::refreshValidationPanel() {
	if (m_committingPendingEditorValues)
		return;
	commitPendingEditorValues();
	m_validation->refresh();
}

void MainWindow::commitScenarioAndPassengerEditsAndValidate() {
	if (m_committingPendingEditorValues)
		return;
	// Validation refreshes these two panels, which would write the stored values over their text. Under the guard, the
	// changed() of either panel validates nothing and takes no text of the other panels.
	if (!m_restoringHistory) {
		const QScopedValueRollback<bool> committing(m_committingPendingEditorValues, true);
		m_editorDocks.scenarioPanel()->commitPendingEditors();
		m_editorDocks.passengerPanel()->commitPendingEditors();
	}
	m_validation->refresh();
}

void MainWindow::openLoadedDataTarget(const QString& targetType, QTreeWidgetItem* item) {
	const auto operation = captureTelemetryOperation();
	const QString targetId = item->text(0);
	auto raiseDock = [this, operation](QDockWidget* dock) { revealEditorDock(dock, operation); };
	if (targetType == "network") {
		if (networkView) {
			networkView->setFocus(Qt::OtherFocusReason);
			fitToView();
		}
		return;
	}
	if (targetType == "validation") {
		raiseDock(m_validationDock);
		m_validation->selectDiagnosticOfFile(item->text(1));
		return;
	}
	if (targetType == "train_unit_plot") {
		const QString unitId = item->parent() && item->parent()->parent()
			? item->parent()->parent()->text(0)
			: QString();
		const SceneTrainUnit* unit = sceneTrainUnitById(m_document->model(), unitId.toStdString());
		if (unit && !unit->tractionCurve.empty())
			plotTrainUnitTraction(*unit);
		return;
	}

	openEntityEditor(targetType, targetId, operation);
}

// Opens the editor of a rolling stock unit, a composition, a service or an incident with its row selected. Other kinds do
// nothing.
void MainWindow::openEntityEditor(const QString& targetType, const QString& targetId,
	const telemetry::OperationObservation& operation) {
	auto raiseDock = [this, operation](QDockWidget* dock) { revealEditorDock(dock, operation); };
	if (targetType == "train_unit") {
		if (m_editorDocks.trainUnitPanel()->selectUnit(targetId))
			raiseDock(m_editorDocks.trainUnitDock());
		return;
	}

	QListWidget* targetList = nullptr;
	QDockWidget* targetDock = nullptr;
	if (targetType == "composition") {
		targetList = m_editorDocks.compositionPanel()->listWidget();
		targetDock = m_editorDocks.compositionDock();
	} else if (targetType == "service") {
		targetList = m_editorDocks.servicePanel()->listWidget();
		targetDock = m_editorDocks.serviceDock();
		if (auto* tabs = targetDock->findChild<QTabWidget*>("serviceEditorTabs"))
			tabs->setCurrentWidget(m_editorDocks.servicePanel());
	}
	if (targetList) {
		const QList<QListWidgetItem*> matches = targetList->findItems(targetId, Qt::MatchExactly);
		if (!matches.isEmpty()) {
			targetList->setCurrentItem(matches.front());
			raiseDock(targetDock);
		}
	} else if (targetType == "incident" && m_editorDocks.incidentPanel()->listWidget()) {
		const auto& incidents = selectedScenarioIncidents();
		for (int row = 0; row < static_cast<int>(incidents.size()); ++row) {
			if (QString::fromStdString(incidents[static_cast<std::size_t>(row)].id) == targetId) {
				m_editorDocks.incidentPanel()->listWidget()->setCurrentRow(row);
				if (auto* tabs = m_editorDocks.incidentDock()->findChild<QTabWidget*>("scenarioEditorTabs"))
					tabs->setCurrentWidget(m_editorDocks.incidentPanel());
				raiseDock(m_editorDocks.incidentDock());
				return;
			}
		}
	}
}

// The editor of the item that a row of Case Validation names: the row of an infrastructure item (a track, node, arc,
// block, connection, station or signal) selected in Infrastructure, or of a signalling area or a route on its tab of
// Signalling, which marks it on the network view, or the row of a unit, composition, service or incident, or of a
// passenger, journey or leg on the tab Passengers, or a demand slice on the tab Demand. A kind without an editor row does
// nothing.
void MainWindow::openDiagnosticItem(const QString& itemType, const QString& itemId) {
	if (itemType.isEmpty())
		return;
	for (InfrastructurePanel* panel : m_editorDocks.infrastructurePanels()) {
		if (panel->selectEntity(itemType, itemId)) {
			revealEditorDock(m_editorDocks.frontInfrastructurePanel(panel));
			return;
		}
	}
	// The two passenger editors share a dock: the tab of the editor that has the item comes to the front.
	const auto showPassengerTab = [this](QWidget* tab) {
		if (auto* tabs = m_editorDocks.passengerDock()->findChild<QTabWidget*>("passengerDockTabs"))
			tabs->setCurrentWidget(tab);
		revealEditorDock(m_editorDocks.passengerDock());
	};
	if (PassengerPanel* panel = m_editorDocks.passengerPanel(); panel && panel->selectEntity(itemType, itemId)) {
		showPassengerTab(panel);
		return;
	}
	if (PassengerDemandPanel* panel = m_editorDocks.demandPanel();
		panel && itemType == QLatin1String("demand_slice") && panel->selectSlice(itemId)) {
		showPassengerTab(panel);
		return;
	}
	openEntityEditor(itemType, itemId, captureTelemetryOperation());
}

// The live state of the history keeps the run selection and the links of the rolling stock units that an edit or a step of
// Undo or Redo leaves, so that a step back to the state can restore them.
void MainWindow::keepSessionStateInHistory() {
	m_history->keepRunSelection(m_runSelection.scenarioId(), m_runSelection.excluded());
	m_history->keepTrainUnitSourceLinks(m_editorDocks.trainUnitSourceLinker()->links());
}

void MainWindow::sceneDocumentChanged() {
	m_history->record(m_document->model(), modifiedScenarioIds());
	invalidateAfterSceneChange();
	recoverySceneChanged();
}

void MainWindow::invalidateAfterSceneChange() {
	const bool baselineHeld = m_runController->delayBaseline().has_value();
	if (m_runController->sceneChanged()) {
		m_validation->refreshLoadedData();
		updateDiagramActions();
	} else {
		// The message that the run is complete would outlast its results. Other messages, such as the hint of a pick, stay,
		// unless the preview that replaces the canvas of the run clears them.
		const bool completionShown = m_runController->resultsAvailable()
			&& statusBar()->currentMessage().startsWith(QLatin1String("Simulation complete"));
		invalidateRunResults();
		if (completionShown)
			statusBar()->showMessage(baselineHeld ? QStringLiteral("Run results discarded and delay baseline cleared: the case changed.")
												  : QStringLiteral("Run results discarded: the case changed."),
				8000);
	}
	// The first passenger added, or the last one deleted, switches the passengers on or off before the preview redraws.
	updatePassengerSwitch();
	m_session->updateSceneWindowTitle();
	updateSceneActions();
	// The target of the signal or the train that the inspector shows can be gone.
	updateInspectorIncidentAction();
}

namespace {

// The text of an Undo or Redo action: the verb, and the label of the edit that it would revert or repeat.
QString historyActionText(const QString& verb, const std::string& label) {
	return label.empty() ? verb : QStringLiteral("%1 %2").arg(verb, QString::fromStdString(label));
}

} // namespace

void MainWindow::setupEditMenu() {
	m_undoAction = new QAction(historyActionText(QStringLiteral("Undo"), {}), this);
	m_undoAction->setObjectName(QStringLiteral("actionUndo"));
	m_undoAction->setShortcut(QKeySequence::Undo);
	m_redoAction = new QAction(historyActionText(QStringLiteral("Redo"), {}), this);
	m_redoAction->setObjectName(QStringLiteral("actionRedo"));
	m_redoAction->setShortcuts(QKeySequence::Redo);
	for (QAction* action : {m_undoAction, m_redoAction}) {
		action->setShortcutContext(Qt::WindowShortcut);
		action->setEnabled(false);
		ui->menuEdit->addAction(action);
	}
	connect(m_undoAction, &QAction::triggered, this, &MainWindow::undoScene);
	connect(m_redoAction, &QAction::triggered, this, &MainWindow::redoScene);

	// Find only reads the canvas, so it stays enabled during a run.
	ui->menuEdit->addSeparator();
	m_findAction = new QAction(QStringLiteral("Find..."), this);
	m_findAction->setObjectName(QStringLiteral("actionFind"));
	m_findAction->setShortcut(QKeySequence::Find);
	ui->menuEdit->addAction(m_findAction);
	connect(m_findAction, &QAction::triggered, this, &MainWindow::showFind);
}

void MainWindow::showFind() {
	QStringList labels;
	QStringList keys;
	for (const NetworkPresenter::FindTarget& target : m_presenter->findTargets()) {
		labels.append(target.label);
		keys.append(target.keys);
	}
	if (labels.isEmpty()) {
		statusBar()->showMessage("Nothing to find: open a case first", 5000);
		return;
	}
	if (!m_findDialog) {
		m_findDialog = new FindDialog(this);
		connect(m_findDialog, &FindDialog::chosen, this, &MainWindow::goToFound);
	}
	m_findDialog->setLabels(labels, keys);
	m_findDialog->open();
}

// The items are looked up again, because the scene can change while the dialog is open.
void MainWindow::goToFound(const QString& label) {
	const QList<NetworkPresenter::FindTarget> targets = m_presenter->findTargets();
	const auto found = std::find_if(targets.cbegin(), targets.cend(),
		[&label](const NetworkPresenter::FindTarget& target) { return target.label == label; });
	if (found == targets.cend() || !networkView)
		return;
	// The follow camera would pull the view back to the followed train; a train that is found is followed instead.
	if (!qgraphicsitem_cast<TrainBodyItem*>(found->item))
		setFollowTrain(-1);
	const qreal detail = TrainBadgeItem::detailedZoomThreshold();
	if (networkView->zoomRatio() < detail)
		networkView->zoomBy(detail / networkView->zoomRatio());
	networkView->centerOn(found->center);
	scene->select(found->item);
}

void MainWindow::updateUndoRedoActions() {
	const bool editable = m_document->isLoaded() && !m_runController->running();
	const bool canUndo = editable && m_history->canUndo();
	const bool canRedo = editable && m_history->canRedo();
	m_undoAction->setEnabled(canUndo);
	m_redoAction->setEnabled(canRedo);
	m_undoAction->setText(historyActionText(QStringLiteral("Undo"), canUndo ? m_history->undoLabel() : std::string()));
	m_redoAction->setText(historyActionText(QStringLiteral("Redo"), canRedo ? m_history->redoLabel() : std::string()));
}

std::set<std::string> MainWindow::modifiedScenarioIds() const {
	std::set<std::string> ids;
	for (const SceneScenario& scenario : m_document->model().scenarios) {
		if (m_runSelection.isScenarioModified(scenario.id))
			ids.insert(scenario.id);
	}
	return ids;
}

void MainWindow::undoScene() {
	stepSceneHistory(false);
}

void MainWindow::redoScene() {
	stepSceneHistory(true);
}

void MainWindow::stepSceneHistory(bool redo) {
	if (!m_document->isLoaded() || m_runController->running())
		return;
	// A value that is still being typed becomes the edit that Undo reverts.
	commitPendingEditorValues();
	if (!(redo ? m_history->canRedo() : m_history->canUndo()))
		return;
	const QString label = QString::fromStdString(redo ? m_history->redoLabel() : m_history->undoLabel());
	keepSessionStateInHistory();
	// The preview of the restored scene is drawn again, and the view keeps its zoom and centre, as after an edit.
	drawKeepingView([this, redo] {
		const std::shared_ptr<const SceneModel> previous = m_history->head();
		restoreSceneFromHistory(*previous, *(redo ? m_history->redo() : m_history->undo()));
	});
	statusBar()->showMessage(QString("%1 %2").arg(redo ? "Redid" : "Undid", label), 8000);
}

void MainWindow::restoreSceneFromHistory(const SceneModel& previous, const SceneHistoryEntry& entry) {
	const QScopedValueRollback<bool> restoring(m_restoringHistory, true);
	m_document->restore(*entry.scene, !m_history->isAtSavedPoint());

	// What the window keeps about the scene by id follows the restored scene: the run selection, and the rolling stock
	// links, which stay with a unit that still has its id, go with one that is gone and come back with one that returns.
	m_runSelection.historyRestored(previous, entry, serviceOccurrenceDuration());
	m_editorDocks.trainUnitSourceLinker()->historyRestored(previous, entry);
	setStartOffset(baseTimeToSeconds(m_document->model().baseTime));

	invalidateAfterSceneChange();
	refreshAllEditorPanels();
	updateCaseLayersPanel();
	recoverySceneChanged();
}

// Shows the scene in every editor, in the order in which sceneOpened refreshes them: validation last.
void MainWindow::refreshAllEditorPanels() {
	m_editorDocks.caseSettingsPanel()->refresh();
	m_editorDocks.virtualCouplingPanel()->refresh();
	m_editorDocks.timetableGenerationPanel()->refresh();
	m_editorDocks.trafficManagementPanel()->refresh();
	m_editorDocks.passengerSettingsPanel()->refresh();
	m_editorDocks.dwellModelPanel()->refresh();
	m_editorDocks.routeChoicePanel()->refresh();
	m_editorDocks.trainUnitPanel()->refresh();
	m_editorDocks.compositionPanel()->refresh();
	m_editorDocks.servicePanel()->refresh();
	m_editorDocks.timetableStopsPanel()->refresh();
	m_editorDocks.timetableVariantPanel()->refresh();
	m_editorDocks.serviceConnectionSettingsPanel()->refresh();
	m_editorDocks.serviceConnectionPanel()->refresh();
	m_editorDocks.transferConnectionPanel()->refresh();
	refreshIncidentPanel();
	refreshInfrastructurePanel();
	refreshValidationPanel();
}

void MainWindow::invalidateRunResults() {
	// The replay row and the Run Results dock hide, and Qt would hand their focus to the next widget of the tab chain, such
	// as a layer check box. The network view, which showed the results, takes it.
	if (QWidget* focus = QApplication::focusWidget();
		focus && ((m_replayBar && m_replayBar->isAncestorOf(focus)) || (m_runResultsPanel && m_runResultsPanel->dock()->isAncestorOf(focus))))
		networkView->setFocus(Qt::OtherFocusReason);
	// The canvas of a run that has ended, its last step or a step of its replay, gives way to the track preview, which ends
	// Follow and the map key of the run. A run that goes on or is paused keeps its canvas.
	if (!m_runController->running()) {
		if (!m_showingTrackPreview && m_document->isLoaded() && scene) {
			setFollowTrain(-1);
			m_inspector->handleDisableHighlight();
			renderTrackPreview(m_document->model()); // Teardown clears history and graphics together.
		}
		clearReplay();
		forgetPassengerRun();
	}
	m_runController->discardResults();
	if (m_runResultsPanel)
		m_runResultsPanel->clear(QStringLiteral("No results yet"), QStringLiteral("Run Results"));
	m_validation->refreshLoadedData();
	updateDiagramActions();
	refreshFollowTrainChoices();
}

void MainWindow::commitPendingEditorValues() {
	// The editors hold the scene before a restored one until they are refreshed, and that is not an edit.
	if (m_committingPendingEditorValues || m_restoringHistory)
		return;
	m_committingPendingEditorValues = true;
	// The scenario, incident and entrance delay controls are disabled and cleared during a run, and their panels take
	// nothing then, because the document is not editable.
	for (SceneEditorPanel* panel : m_editorDocks.panels())
		panel->commitPendingEditors();
	m_committingPendingEditorValues = false;
}

void MainWindow::commitPendingCaseSettings() {
	m_editorDocks.caseSettingsPanel()->commitPendingEditors();
}

void MainWindow::commitCaseSettings() {
	m_editorDocks.caseSettingsPanel()->commit();
}

void MainWindow::refreshInfrastructurePanel(bool resetSelection) {
	// The settings of virtual coupling in the Signalling dock stay open during a run, as the case settings do.
	const bool editable = m_document->isLoaded() && !m_runController->running();
	for (QWidget* infrastructure : std::initializer_list<QWidget*>{m_editorDocks.infrastructureDock()->widget(),
			 m_editorDocks.networkSignallingPanel(), m_editorDocks.signallingAreasPanel(), m_editorDocks.routesPanel()})
		infrastructure->setEnabled(editable);
	for (InfrastructurePanel* panel : m_editorDocks.infrastructurePanels())
		panel->refresh(resetSelection);
	m_editorDocks.networkSignallingPanel()->refresh();
}

void MainWindow::infrastructureSelectionChanged() {
	InfrastructurePanel* panel = m_editorDocks.markingInfrastructurePanel();
	// A run and its results mark no row, so the line under the table names none either.
	const bool preview = m_document->isLoaded() && !m_runController->running() && !m_runController->resultsAvailable();
	panel->setMarkShown(preview);
	if (!preview)
		return;
	// Another row of an unchanged document moves only the mark, so the view keeps its zoom and position. After an edit
	// the preview is drawn again.
	NetworkPresenter::PreviewOptions options = infrastructurePreviewOptions(*panel);
	options.modelGeneration = m_document->modelGeneration();
	if (m_showingTrackPreview && !m_snapshot && m_presenter->markPreviewSelection(m_document->model(), options)) {
		updateNetworkLegend();
		return;
	}
	// The row of an item on the canvas keeps the preview: drawing it again would fit the view and empty the Details dock.
	// selectInfrastructureRow draws it again when the model has changed since it was drawn.
	if (m_selectingRowFromCanvas) {
		m_canvasRowUnmarked = true;
		return;
	}
	renderTrackPreview(m_document->model());
}

void MainWindow::updateInfrastructureMark() {
	// A preview that is older than the model is drawn again at the same view.
	drawKeepingView([this] { infrastructureSelectionChanged(); });
}

void MainWindow::infrastructurePanelShown(bool shown) {
	// The mark of the selected row comes back as it was, so the selection and the view stay.
	m_presenter->setSelectionMarkShown(shown);
	// The map key lists the mark of the selected row only while the preview shows it.
	if (m_presenter->previewShown())
		updateNetworkLegend();
}

std::optional<int> MainWindow::scenarioSignallingLevel() const {
	const SceneScenario* scenario = selectedScenario();
	return scenario ? scenario->signallingLevel : std::nullopt;
}

void MainWindow::updatePreviewSignallingLevel() {
	if (m_document->isLoaded() && m_showingTrackPreview && !m_snapshot && m_previewSignallingLevel != scenarioSignallingLevel())
		drawKeepingView([this] { renderTrackPreview(m_document->model()); });
}

void MainWindow::incidentClosureSelectionChanged() {
	updatePlannedIncidents();
}

void MainWindow::incidentDockShown(bool shown) {
	m_incidentDockShown = shown;
	updatePlannedIncidents();
}

// Shows on the track preview the track closure or speed restriction that is selected in the Scenarios dock, and the signals
// that the selected scenario fails where no light signal stands.
void MainWindow::updatePlannedIncidents() {
	if (!m_presenter)
		return;
	const SceneIncident* closure = nullptr;
	if (m_document->isLoaded() && m_showingTrackPreview && !m_snapshot && m_incidentDockShown
		&& m_runController && !m_runController->running() && m_editorDocks.incidentPanel()) {
		const SceneIncident* selected = m_editorDocks.incidentPanel()->selectedIncident();
		if (selected && isTrackIncident(selected->type))
			closure = selected;
	}
	if (closure)
		m_presenter->setSelectedClosureOverlay(m_document->model(), closure);
	else
		m_presenter->clearSelectedClosureOverlay();
	m_presenter->showPlannedSignalFailures(m_document->model(), selectedScenarioIncidents());
	updateNetworkLegend();
}

void MainWindow::selectInfrastructureRow(QGraphicsItem* item, bool reveal) {
	QDockWidget* dock = m_editorDocks.infrastructureDock();
	if (!item || !m_showingTrackPreview || m_snapshot || !dock || !dock->widget()->isEnabled())
		return;
	const QString kind = item->data(PreviewGraphics::Kind).toString();
	const QString id = item->data(PreviewGraphics::Id).toString();
	const QString platform = item->data(PreviewGraphics::PlatformId).toString();
	const QString track = item->data(PreviewGraphics::TrackId).toString();
	const bool reversed = item->data(PreviewGraphics::Reversed).toBool();
	const bool inDetails = m_inspector->previewSelectionKind() == kind && m_inspector->previewSelectionId() == id;
	InfrastructurePanel* panel = m_editorDocks.infrastructurePanel();
	// A cell that is still being edited is taken first, as an edit that draws the preview again; item can be gone after it.
	panel->commitPendingEditors();
	const QScopedValueRollback<bool> fromCanvas(m_selectingRowFromCanvas, true);
	m_canvasRowUnmarked = false;
	if (!panel->selectCanvasItem(kind, id, platform)) {
		// Edit in Infrastructure says when the item has no row, as for an entity that the model no longer has.
		if (reveal)
			statusBar()->showMessage(QStringLiteral("%1 has no row in Infrastructure").arg(id), 8000);
		return;
	}
	if (m_canvasRowUnmarked) {
		// The model has changed since the preview was drawn, as an edit in another dock changes it, and only a new preview
		// marks the row. Drawing it empties the Details dock, which shows the item again.
		drawKeepingView([this] { renderTrackPreview(m_document->model()); });
		if (inDetails)
			m_inspector->displayPreviewInfo(m_inspector->resolvePreviewItem(kind, id, track, reversed, m_document->revision()));
	}
	if (reveal)
		revealEditorDock(dock);
}

void MainWindow::drawKeepingView(const std::function<void()>& draw) {
	// At Fit the view fits the new preview, as after an edit.
	if (networkView->atFit()) {
		draw();
		return;
	}
	const qreal scale = qAbs(networkView->transform().m11());
	const double normalization = m_presenter->trackPreview().normalizationScale;
	const QPointF centre = networkView->mapToScene(networkView->viewport()->rect().center());
	draw();
	// The preview scales its coordinates to the tracks it draws, so after a track is shown or hidden the same place has
	// other coordinates.
	double factor = m_presenter->trackPreview().normalizationScale / normalization;
	if (!std::isfinite(factor) || factor <= 0.0)
		factor = 1.0;
	networkView->zoomBy(scale / factor / qAbs(networkView->transform().m11()));
	networkView->centerOnExactly(centre * factor);
}

void MainWindow::updateTrainUnitSourceStatus() {
	const SceneTrainUnit* unit = m_editorDocks.trainUnitPanel()->selectedUnit();
	const TrainUnitSourceLinker::Link* state = unit ? m_editorDocks.trainUnitSourceLinker()->linkOf(unit->id) : nullptr;
	m_editorDocks.trainUnitPanel()->setSourceState(
		false, state ? state->dataPath : QString(), state ? state->dataStatus : QString());
	m_editorDocks.trainUnitPanel()->setSourceState(
		true, state ? state->tractionPath : QString(), state ? state->tractionStatus : QString());
}

void MainWindow::refreshInputTractionDiagrams(const std::string& unitId) {
	const SceneTrainUnit* unit = sceneTrainUnitById(m_document->model(), unitId);
	for (DiagramWindow* window : findChildren<DiagramWindow*>()) {
		if (!window || window->rollingStockSubject() != QString::fromStdString(unitId)
			|| !window->isVisible())
			continue;
		if (!unit || unit->tractionCurve.empty()) {
			window->close();
			continue;
		}
		window->setPresentation("Traction curve", inputTractionContext(*unit),
			inputTractionWarning(*unit));
		window->setChart(buildInputTractionChart(*unit));
	}
}

void MainWindow::renameTractionDiagrams(const QString& oldId, const QString& newId) {
	for (DiagramWindow* window : findChildren<DiagramWindow*>()) {
		if (window && window->rollingStockSubject() == oldId)
			window->setRollingStockSubject(newId);
	}
	// The series of the chart is named after the unit, so the chart is drawn again.
	refreshInputTractionDiagrams(newId.toStdString());
}

void MainWindow::plotTrainUnitTraction(const SceneTrainUnit& unit) {
	QChart* chart = buildInputTractionChart(unit);

	DiagramWindow* win = new DiagramWindow("Traction curve", this);
	win->setTelemetryCapture([this] { return captureTelemetryOperation(); });
	win->setRollingStockSubject(QString::fromStdString(unit.id));
	win->setChart(chart);
	win->setPresentation("Traction curve", inputTractionContext(unit), inputTractionWarning(unit));
	win->setAttribute(Qt::WA_DeleteOnClose);
	m_resultViews->addCaseWindow(win);
	win->show();
}

double MainWindow::serviceOccurrenceDuration() const {
	if (const std::optional<double> durationOverride = m_runController->durationOverride())
		return *durationOverride;
	return m_document->model().settings.hasDuration
		? m_document->model().settings.durationSeconds
		: computeHorizon(m_document->model());
}

int MainWindow::totalServiceOccurrences() const {
	return m_document->isLoaded() ? sceneTotalOccurrences(m_document->model(), selectedScenario(), serviceOccurrenceDuration()) : 0;
}

const SceneScenario* MainWindow::selectedScenario() const {
	return m_document->isLoaded() ? m_runSelection.selectedScenario(m_document->model()) : nullptr;
}

const std::vector<SceneIncident>& MainWindow::selectedScenarioIncidents() const {
	static const std::vector<SceneIncident> empty;
	const SceneScenario* scenario = selectedScenario();
	return scenario ? scenario->incidents : empty;
}

QString MainWindow::scenarioContext() const {
	if (!m_runSelection.appliedScenarioId().empty())
		return QString::fromStdString(m_runSelection.appliedScenarioId());
	const SceneScenario* scenario = selectedScenario();
	return scenario ? QString::fromStdString(scenario->id) : QStringLiteral("(none)");
}

void MainWindow::refreshIncidentPanel() {
	m_editorDocks.scenarioPanel()->refresh();
	m_editorDocks.incidentPanel()->refresh();
	m_editorDocks.entranceDelayPanel()->refresh();
	m_editorDocks.measurePanel()->refresh();
	m_editorDocks.timetableSwitchPanel()->refresh();
}

namespace {

// The status bar shows this while the target of an incident is picked on the network view.
QString targetPickHint() {
	return QStringLiteral("Click a signal or a train for the incident target. Esc cancels.");
}

// The message of a pick after a click on something that gives no target, which selectedIncidentTarget names. It is no
// wider than the hint.
QString targetPickRetry(const QString& selected) {
	if (selected == QLatin1String("signal") || selected == QLatin1String("train"))
		return QStringLiteral("This %1 gives no target. Click another, or press Esc.").arg(selected);
	return QStringLiteral("Not a signal or a train. Click one, or press Esc.");
}

// The entry of the context menu of a signal or a train (`what`), and the button of the inspector, that adds an incident
// with its target.
QString viewIncidentText(const QString& what) {
	return what == QLatin1String("signal") ? QStringLiteral("Add signal failure") : QStringLiteral("Add train breakdown");
}

// The signal failure of the section that a signal protects, by its runtime or block id, or none with the reason. No
// signal stands at a switch section, so a section without a target is one that the scene does not have, or a block that
// shares its id with a signal.
IncidentTarget signalFailureOf(const SceneModel& model, const std::string& section, QString* why) {
	const std::string target = sceneSignalFailureTarget(model, buildSceneSectionInventory(model), section);
	if (!target.empty())
		return {IncidentType::SignalFailure, QString::fromStdString(target), 0};
	if (why)
		*why = QStringLiteral("No block or signal to fail here");
	return {};
}

} // namespace

IncidentTarget MainWindow::selectedIncidentTarget(QString& selected, QString* why) const {
	selected.clear();
	if (!m_document->isLoaded())
		return {};
	if (m_showingTrackPreview) {
		const QString kind = m_inspector->previewSelectionKind();
		if (!kind.isEmpty())
			selected = kind == "signal" ? "signal" : "item";
		return previewIncidentTarget(kind, m_inspector->previewSelectionId(), why);
	}
	if (const SignalItem* signal = m_presenter->inspectedSignal()) {
		selected = "signal";
		return signalIncidentTarget(*signal, why);
	}
	if (const int index = m_inspector->selectedTrainIndex(); index >= 0) {
		selected = "train";
		return trainIncidentTarget(index, why);
	}
	if (m_presenter->hasHighlight())
		selected = "item";
	return {};
}

IncidentTarget MainWindow::previewIncidentTarget(const QString& kind, const QString& id, QString* why) const {
	if (kind != "signal" || !m_document->isLoaded())
		return {};
	return signalFailureOf(m_document->model(), id.toStdString(), why);
}

IncidentTarget MainWindow::signalIncidentTarget(const SignalItem& signal, QString* why) const {
	if (!m_document->isLoaded())
		return {};
	// The section that the inspector shows as protected: the one ahead, or the one behind at the end of a track.
	return signalFailureOf(m_document->model(), !signal.sectionAheadId.empty() ? signal.sectionAheadId : signal.sectionBehindId, why);
}

IncidentTarget MainWindow::trainIncidentTarget(int trainIndex, QString* why) const {
	const GuiTrainState* train = nullptr;
	if (m_snapshot)
		for (const GuiTrainState& state : m_snapshot->trains)
			if (state.index == trainIndex && !train)
				train = &state;
	if (!train) {
		if (why)
			*why = QStringLiteral("The run has no data on this train");
		return {};
	}
	if (train->serviceId.empty()) {
		if (why)
			*why = QStringLiteral("This train runs no service");
		return {};
	}
	return {IncidentType::TrainBreakdown, QString::fromStdString(train->serviceId), train->occurrence};
}

QString MainWindow::viewIncidentBlocked(const IncidentTarget& target, const QString& what, const QString& why) const {
	if (m_runController->running())
		return QStringLiteral("Not available while the case runs");
	if (!target.type)
		return why;
	if (!m_editorDocks.incidentPanel()->offersTarget(target))
		return QStringLiteral("This %1 cannot be the target of an incident").arg(what);
	return {};
}

void MainWindow::updateInspectorIncidentAction() {
	// The inspector exists before the incident panel.
	if (!m_editorDocks.incidentPanel())
		return;
	QString selected;
	QString why;
	const IncidentTarget target = selectedIncidentTarget(selected, &why);
	if (selected == "signal" || selected == "train")
		m_inspector->showIncidentAction(viewIncidentText(selected), viewIncidentBlocked(target, selected, why));
	else
		m_inspector->showIncidentAction(QString(), QString());
	// A train of a run, not of the preview, can be cancelled while the run goes on.
	const int trainIndex = m_inspector->selectedTrainIndex();
	m_inspector->showCancelServiceAction(selected == "train" && !m_showingTrackPreview && trainIndex >= 0, cancelServiceBlocked(trainIndex));
	m_inspector->showPassengersOnBoardAction(selected == "train" && !m_showingTrackPreview && trainIndex >= 0 && passengerGui());
}

QString MainWindow::cancelServiceBlocked(int trainIndex) const {
	if (m_replayActive)
		return QStringLiteral("Not available in a replay");
	if (!m_runController->running() || m_runController->stopRequested())
		return QStringLiteral("Only while the case runs");
	const GuiTrainState* train = nullptr;
	if (m_snapshot)
		for (const GuiTrainState& state : m_snapshot->trains)
			if (state.index == trainIndex && !train)
				train = &state;
	if (!train)
		return QStringLiteral("The run has no data on this train");
	if (train->serviceId.empty())
		return QStringLiteral("This train runs no service");
	if (train->outOfSimulation)
		return QStringLiteral("This train has left the network");
	return {};
}

void MainWindow::cancelServiceFromView(int trainIndex) {
	if (const QString blocked = cancelServiceBlocked(trainIndex); !blocked.isEmpty()) {
		statusBar()->showMessage(blocked + QLatin1Char('.'), 8000);
		return;
	}
	GuiTrainState train;
	for (const GuiTrainState& state : m_snapshot->trains)
		if (state.index == trainIndex)
			train = state;
	QStringList stops;
	for (const std::string& stop : simulation.trainStopsAhead(trainIndex, train.routeAxisPosition))
		stops << QString::fromStdString(stop);
	const QString name = QString::fromStdString(guiTrainDisplayIdentifier(train));
	CancelServiceDialog dialog(name, stops, this);
	if (dialog.exec() != QDialog::Accepted)
		return;
	// The run can have ended while the dialog was open.
	if (const QString blocked = cancelServiceBlocked(trainIndex); !blocked.isEmpty()) {
		statusBar()->showMessage(QStringLiteral("%1 was not cancelled: %2.").arg(name, blocked.toLower()), 8000);
		return;
	}
	DispatchMeasure measure;
	measure.id = "by_hand_" + std::to_string(++m_byHandMeasureCount);
	measure.serviceId = train.serviceId;
	measure.occurrence = train.occurrence;
	measure.fromStation = dialog.fromStation().toStdString();
	measure.source = MeasureSource::ByHand;
	if (!simulation.submitMeasure(measure)) {
		--m_byHandMeasureCount;
		statusBar()->showMessage(QStringLiteral("%1 was not cancelled: the run has no step left.").arg(name), 8000);
		return;
	}
	statusBar()->showMessage(dialog.fromStation().isEmpty()
			? QStringLiteral("%1 is cancelled from the next step.").arg(name)
			: QStringLiteral("%1 is cancelled from %2 on, from the next step.").arg(name, dialog.fromStation()),
		8000);
}

void MainWindow::shortTurnFromView(int trainIndex) {
	if (const QString blocked = cancelServiceBlocked(trainIndex); !blocked.isEmpty()) {
		statusBar()->showMessage(blocked + QLatin1Char('.'), 8000);
		return;
	}
	const auto stateOf = [this](int index) {
		const auto found = std::find_if(m_snapshot->trains.begin(), m_snapshot->trains.end(),
			[index](const GuiTrainState& candidate) { return candidate.index == index; });
		return found == m_snapshot->trains.end() ? nullptr : &*found;
	};
	const GuiTrainState train = *stateOf(trainIndex);
	// The returns that have not entered by the last snapshot, by station in the order of the stops of the train.
	QStringList stations;
	QList<QStringList> returnNames;
	// Values, not pointers into the snapshot, which the run replaces while the dialog is open.
	std::vector<std::vector<std::pair<std::string, int>>> returns;
	for (const ShortTurnOption& option : simulation.trainShortTurns(trainIndex, train.routeAxisPosition)) {
		const GuiTrainState* returning = stateOf(option.returnTrain);
		if (!returning || returning->entered || returning->outOfSimulation)
			continue;
		const QString station = QString::fromStdString(option.station);
		if (stations.isEmpty() || stations.back() != station) {
			stations << station;
			returnNames.append(QStringList());
			returns.emplace_back();
		}
		const auto& services = m_document->model().services;
		const bool standby = std::any_of(services.begin(), services.end(), [&](const SceneService& service) {
			return service.id == returning->serviceId && service.standby;
		});
		returnNames.back() << QString::fromStdString(guiTrainDisplayIdentifier(*returning)) + (standby ? tr(" (standby)") : QString());
		returns.back().emplace_back(returning->serviceId, returning->occurrence);
	}
	const QString name = QString::fromStdString(guiTrainDisplayIdentifier(train));
	ShortTurnDialog dialog(name, stations, returnNames, m_document->model().settings.defaultTurnaroundSeconds, this);
	if (dialog.exec() != QDialog::Accepted || dialog.returnIndex() < 0)
		return;
	// The run can have ended while the dialog was open. A return train that has entered meanwhile refuses the measure in the run.
	if (const QString blocked = cancelServiceBlocked(trainIndex); !blocked.isEmpty()) {
		statusBar()->showMessage(QStringLiteral("%1 was not turned: %2.").arg(name, blocked.toLower()), 8000);
		return;
	}
	const std::pair<std::string, int>& returning =
		returns[static_cast<std::size_t>(dialog.stationIndex())][static_cast<std::size_t>(dialog.returnIndex())];
	DispatchMeasure measure;
	measure.id = "by_hand_" + std::to_string(++m_byHandMeasureCount);
	measure.type = MeasureType::ShortTurn;
	measure.serviceId = train.serviceId;
	measure.occurrence = train.occurrence;
	measure.fromStation = stations[dialog.stationIndex()].toStdString();
	measure.returnServiceId = returning.first;
	measure.returnOccurrence = returning.second;
	measure.turnaroundSeconds = dialog.turnaroundSeconds();
	measure.source = MeasureSource::ByHand;
	if (!simulation.submitMeasure(measure)) {
		--m_byHandMeasureCount;
		statusBar()->showMessage(QStringLiteral("%1 was not turned: the run has no step left.").arg(name), 8000);
		return;
	}
	statusBar()->showMessage(QStringLiteral("%1 turns at %2 to continue as %3, from the next step.")
								 .arg(name, stations[dialog.stationIndex()], returnNames[dialog.stationIndex()][dialog.returnIndex()]),
		8000);
}

void MainWindow::saveMeasuresToScenario() {
	const std::shared_ptr<const CompletedRunData> run = m_runController->completedRun();
	if (!run || !m_runController->resultsAvailable() || !m_document->isEditable())
		return;
	commitPendingEditorValues();
	// A pending value that was committed can have discarded the results.
	if (!m_runController->resultsAvailable())
		return;
	if (!run->byHandMeasures)
		return;
	const std::vector<SceneMeasure>& measures = *run->byHandMeasures;
	const std::string scenarioId = m_runSelection.appliedScenarioId();
	std::string savedTo;
	const bool saved = m_document->edit(SceneDocument::Scenarios, "Save measures to scenario", [&](SceneModel& model) {
		// The scenario that the run used, else the one that the editors show, which a scene without scenarios gets.
		auto scenario = std::find_if(model.scenarios.begin(), model.scenarios.end(),
			[&scenarioId](const SceneScenario& candidate) { return candidate.id == scenarioId; });
		SceneScenario* target = scenario != model.scenarios.end() ? &*scenario : m_runSelection.selectedScenario(model);
		target->measures.insert(target->measures.end(), measures.begin(), measures.end());
		m_runSelection.markScenarioModified(target->id);
		savedTo = target->id;
	});
	if (!saved)
		return;
	refreshIncidentPanel();
	statusBar()->showMessage(QStringLiteral("Saved %1 to scenario %2. Run results discarded.")
								 .arg(measures.size() == 1 ? QStringLiteral("1 measure") : QStringLiteral("%1 measures").arg(measures.size()),
									 QString::fromStdString(savedTo)),
		8000);
}

void MainWindow::addIncidentFromView(const IncidentTarget& target) {
	// The edit can discard the results of a run and draw the preview again, which deletes the items of the view and closes
	// the menu, so it waits until the menu or the button has been handled.
	QTimer::singleShot(0, this, [this, target] {
		// Read first: a pending value that is committed can discard the results itself.
		const bool discardsResults = m_runController->resultsAvailable();
		commitPendingEditorValues();
		if (!m_editorDocks.incidentPanel()->addIncident(target)) {
			// The target can have gone since the menu or the button was shown.
			const QString blocked = viewIncidentBlocked(target,
				target.type == IncidentType::TrainBreakdown ? QStringLiteral("train") : QStringLiteral("signal"), QString());
			statusBar()->showMessage(blocked.isEmpty() ? QStringLiteral("No incident added.") : blocked + QLatin1Char('.'), 8000);
			return;
		}
		if (auto* tabs = m_editorDocks.incidentDock()->findChild<QTabWidget*>("scenarioEditorTabs"))
			tabs->setCurrentWidget(m_editorDocks.incidentPanel());
		revealEditorDock(m_editorDocks.incidentDock());
		m_editorDocks.incidentPanel()->startSecondsEdit()->setFocus(Qt::OtherFocusReason);
		m_editorDocks.incidentPanel()->startSecondsEdit()->selectAll();
		// As short as the hint of a pick.
		const QString added = target.type == IncidentType::TrainBreakdown
			? QStringLiteral("Added a breakdown of %1 #%2").arg(target.id).arg(target.occurrence)
			: QStringLiteral("Added a signal failure of %1").arg(target.id);
		statusBar()->showMessage(added + (discardsResults ? QStringLiteral(". Run results discarded.") : QStringLiteral(".")), 8000);
	});
}

void MainWindow::setIncidentTargetPick(bool picking) {
	m_editorDocks.endTargetPickShortcut()->setEnabled(picking);
	networkView->viewport()->setCursor(picking ? Qt::CrossCursor : Qt::OpenHandCursor);
	if (picking) {
		statusBar()->showMessage(targetPickHint());
	} else if (!m_heldRecoveryFailure.isEmpty()) {
		statusBar()->showMessage(m_heldRecoveryFailure);
		m_heldRecoveryFailure.clear();
	} else if (const QString shown = statusBar()->currentMessage();
		shown == targetPickHint() || shown.endsWith(QLatin1String(", or press Esc."))) {
		statusBar()->clearMessage();
	}
}

void MainWindow::pickIncidentTarget() {
	if (!m_editorDocks.incidentPanel()->isPickingTarget())
		return;
	QString selected;
	const IncidentTarget target = selectedIncidentTarget(selected);
	// The edit can discard the results of a run and draw the preview again, which deletes the item of the click, so it waits
	// until the click has been handled.
	QTimer::singleShot(0, this, [this, target, selected] {
		if (!m_editorDocks.incidentPanel()->isPickingTarget())
			return;
		if (!m_editorDocks.incidentPanel()->applyTarget(target)) {
			statusBar()->showMessage(targetPickRetry(selected));
			return;
		}
		// The end of the pick shows a held autosave failure over this message.
		statusBar()->showMessage(
			QString("The target of incident %1 is now %2.")
				.arg(m_editorDocks.incidentPanel()->idEdit()->text(), m_editorDocks.incidentPanel()->targetCombo()->currentText()),
			8000);
		m_editorDocks.incidentPanel()->endTargetPick();
	});
}

void MainWindow::updateCaseLayersPanel() {
	if (!m_caseNameLabel)
		return;

	QString caseName = m_document->isLoaded() ? QString::fromStdString(m_document->model().name)
											  : m_runController->settingsCaseName();
	if (caseName.trimmed().isEmpty())
		caseName = QStringLiteral("Untitled case");
	if (m_caseNameLabel)
		m_caseNameLabel->setText(EditorLayout::breakableName(caseName));

	// The line under the name says only what blocks a run.
	QString readiness;
	bool blocked = false;
	if (m_document->isLoaded()) {
		for (const SceneDiagnostic& diagnostic : m_session->diagnostics()) {
			if (diagnostic.severity != SceneSeverity::Error)
				continue;
			readiness = QString::fromStdString(diagnostic.message);
			blocked = true;
			break;
		}
	} else {
		readiness = "No case open";
		blocked = true;
	}
	if (m_caseReadinessLabel) {
		m_caseReadinessLabel->setText(readiness);
		m_caseReadinessLabel->setVisible(!readiness.isEmpty());
		m_caseReadinessLabel->setProperty("blocking", blocked);
		m_caseReadinessLabel->style()->unpolish(m_caseReadinessLabel);
		m_caseReadinessLabel->style()->polish(m_caseReadinessLabel);
	}
	updatePassengerSwitch();
	updateNetworkLegend();
}

void MainWindow::updatePassengerSwitch() {
	const bool hasPassengers = m_document->isLoaded() && m_document->model().hasPassengers();
	const QString passengerTip = hasPassengers ? QString() : QStringLiteral("This case has no passengers");
	m_presenter->setCaseHasPassengers(hasPassengers);
	m_passengerLayerCheck->setEnabled(hasPassengers);
	m_passengerLayerCheck->setToolTip(passengerTip);
	m_showPassengersAction->setEnabled(hasPassengers);
	m_showPassengersAction->setToolTip(passengerTip);
	// The switch shows what is drawn; the toggle handler would store it as the choice of the user.
	const bool shown = hasPassengers && m_passengerChoice;
	if (m_passengerLayerCheck->isChecked() == shown)
		return;
	const QSignalBlocker boxBlocker(m_passengerLayerCheck);
	const QSignalBlocker actionBlocker(m_showPassengersAction);
	m_passengerLayerCheck->setChecked(shown);
	m_showPassengersAction->setChecked(shown);
	applyPassengerLayer(shown);
}

void MainWindow::applyPassengerLayer(bool shown) {
	m_runController->setNextRunShowsPassengers(shown);
	m_presenter->setPassengerLayerVisible(shown);
	updateNetworkLegend();
	if (shown) {
		m_presenter->updateTrainPaxInfo();
		m_presenter->updatePaxIconInfo(m_snapshot.get(),
			m_replayActive ? NetworkPresenter::Playback::Replay : NetworkPresenter::Playback::Live);
	}
}

void MainWindow::updateSpeedModeDisplay(int delayMs) {
	if (m_speedLabel)
		m_speedLabel->setText(simulationSpeedLabel(delayMs));
}

void MainWindow::refreshFollowTrainChoices() {
	if (!m_followTrainCombo)
		return;

	const int previousTrainIndex = m_followTrainIndex;
	m_updatingFollowCombo = true;
	const QSignalBlocker blocker(m_followTrainCombo);
	m_followTrainCombo->clear();
	m_followRowShown.clear();

	// The data of a row is the train index and the name of the train. The text of the row is
	// the name with a state, which updateFollowAvailability writes. A list without trains has
	// one row that says why.
	if (!m_showingTrackPreview && simulation.run().numTrains > 0) {
		for (int train = 0; train < simulation.run().numTrains; ++train) {
			const QString label = QString::fromStdString(followTrainName(simulation.run().trains[train].trainDescription, train));
			m_followTrainCombo->addItem(label, train);
			m_followTrainCombo->setItemData(train, label, kFollowNameRole);
		}
	} else {
		m_followTrainCombo->addItem(QString(), -1);
	}

	const int comboIndex = qMax(0, m_followTrainCombo->findData(previousTrainIndex));
	m_followTrainCombo->setCurrentIndex(comboIndex);

	if (m_followAction && m_followAction->isChecked()) {
		if (m_followTrainCombo->itemData(comboIndex).toInt() == previousTrainIndex) {
			m_followTrainIndex = previousTrainIndex;
		} else {
			setFollowTrain(-1);
			statusBar()->showMessage("Follow off: the train is no longer in the run", 5000);
		}
	} else {
		setFollowTrain(-1);
	}

	m_updatingFollowCombo = false;
	updateViewportOverlays();
	updateFollowAvailability();
}

FollowAvailabilityInput MainWindow::followInput(int row) const {
	FollowAvailabilityInput in;
	in.replay = m_replayActive || !m_completedReplay.empty();
	if (!m_completedReplay.empty())
		in.replayEndTime = m_completedReplay.lastTime();
	in.trainsLayerVisible = m_presenter->trainLayerVisible();
	in.clockOffsetSeconds = m_runController->startOffsetSeconds();
	if (m_snapshot)
		in.timestep = m_snapshot->timestep;
	const int train = m_followTrainCombo && row >= 0 ? m_followTrainCombo->itemData(row).toInt() : -1;
	in.hasRun = train >= 0 && !m_showingTrackPreview && simulation.run().numTrains > 0;
	in.sceneHasServices = in.hasRun || !m_document->model().services.empty();
	if (train < 0)
		return in;
	in.name = m_followTrainCombo->itemData(row, kFollowNameRole).toString().toStdString();
	in.followOn = m_followAction && m_followAction->isChecked() && m_followTrainIndex == train;
	in.drawable = trainHasGeometry(train);
	if (m_snapshot) {
		const auto state = std::find_if(m_snapshot->trains.cbegin(), m_snapshot->trains.cend(),
			[train](const GuiTrainState& candidate) { return candidate.index == train; });
		if (state != m_snapshot->trains.cend())
			in.train = &*state;
	}
	return in;
}

FollowAvailability MainWindow::followAvailabilityOf(int trainIndex) const {
	return followAvailability(followInput(m_followTrainCombo ? m_followTrainCombo->findData(trainIndex) : -1));
}

void MainWindow::setStartOffset(long long seconds) {
	m_runController->setStartOffsetSeconds(seconds);
	// The entries of the trains that have not entered show clock times.
	m_followRowShown.clear();
	updateFollowAvailability();
	// The replay row names the first kept time as a clock time.
	if (m_replayBar && m_replayBar->isVisible() && !m_completedReplay.empty())
		writeReplayText(m_replayActive && m_snapshot ? std::optional<int>(m_snapshot->timestep) : std::nullopt);
}

bool MainWindow::trainHasGeometry(int trainIndex) const {
	const QList<TrainItemGroup*>& trains = m_presenter->runTrains();
	const auto item = std::find_if(trains.cbegin(), trains.cend(),
		[trainIndex](const TrainItemGroup* candidate) { return candidate && candidate->index == trainIndex; });
	if (item == trains.cend() || !(*item)->trainPolygonItemList)
		return false;
	return std::any_of((*item)->trainPolygonItemList->cbegin(), (*item)->trainPolygonItemList->cend(),
		[](const TrainBodyItem* body) { return body && !body->polygon().isEmpty(); });
}

FollowAvailability MainWindow::updateFollowAvailability() {
	FollowAvailability selected;
	if (!m_followTrainCombo)
		return selected;
	const int rows = m_followTrainCombo->count();
	if (m_followRowShown.size() != rows)
		m_followRowShown = QVector<std::optional<std::pair<FollowPhase, bool>>>(rows);
	const int current = m_followTrainCombo->currentIndex();
	for (int row = 0; row < rows; ++row) {
		const FollowAvailabilityInput in = followInput(row);
		const std::pair<FollowPhase, bool> shown(followPhase(in), in.train != nullptr);
		const bool changed = m_followRowShown[row] != shown;
		if (!changed && row != current)
			continue;
		const FollowAvailability availability = followAvailability(in);
		if (row == current)
			selected = availability;
		if (changed) {
			m_followTrainCombo->setItemText(row, QString::fromStdString(availability.entryText));
			m_followRowShown[row] = shown;
		}
	}
	const QString status = QString::fromStdString(selected.statusText);
	const QString clause = QString::fromStdString(selected.statusClause);
	if (m_followStatusLabel && (m_followStatusLabel->text() != clause || m_followStatusLabel->toolTip() != status)) {
		m_followStatusLabel->setText(clause);
		m_followStatusLabel->setToolTip(status);
	}
	if (m_followAction) {
		m_followAction->setEnabled(selected.controlEnabled);
		if (m_followAction->toolTip() != status)
			m_followAction->setToolTip(status);
	}
	if (m_followTrainCombo->toolTip() != status)
		m_followTrainCombo->setToolTip(status);
	QWidget* followButton = m_followAction && m_toolBar ? m_toolBar->widgetForAction(m_followAction) : nullptr;
	for (QWidget* control : {followButton, static_cast<QWidget*>(m_followTrainCombo)}) {
		if (control && control->accessibleDescription() != status)
			control->setAccessibleDescription(status);
	}
	return selected;
}

TrainItemGroup* MainWindow::resolveTrainItem(int trainIndex) const {
	return scene ? m_presenter->trainGroup(trainIndex) : nullptr;
}

bool MainWindow::replayTrainHasPosition(int trainIndex) const {
	if (!m_snapshot) return false;
	const auto state = std::find_if(m_snapshot->trains.cbegin(), m_snapshot->trains.cend(),
		[trainIndex](const GuiTrainState& train) { return train.index == trainIndex; });
	return state != m_snapshot->trains.cend()
		&& guiReplayTrainHasPosition(*state, m_snapshot->timestep);
}

TrainBodyItem* MainWindow::resolveTrainBodyItem(int trainIndex) const {
	if (!scene)
		return nullptr;
	for (auto* item : scene->items()) {
		auto* body = qgraphicsitem_cast<TrainBodyItem*>(item);
		if (!body || body->scene() != scene)
			continue;
		auto* group = qgraphicsitem_cast<TrainItemGroup*>(body->parentItem());
		if (group && group->scene() == scene && group->index == trainIndex)
			return body;
	}
	return nullptr;
}

StationNodeItem* MainWindow::resolveStationNodeItem(double nodeId, int track) const {
	if (!scene)
		return nullptr;
	for (auto* item : scene->items()) {
		auto* station = qgraphicsitem_cast<StationNodeItem*>(item);
		if (station && station->scene() == scene && station->track == track && station->node
			&& station->node->ID == nodeId)
			return station;
	}
	return nullptr;
}

TrackLineItem* MainWindow::resolveArcItem(double arcId, int track) const {
	if (!scene)
		return nullptr;
	for (auto* item : scene->items()) {
		auto* arc = qgraphicsitem_cast<TrackLineItem*>(item);
		if (arc && arc->scene() == scene && arc->track == track && arc->arc && arc->arc->ID == arcId)
			return arc;
	}
	return nullptr;
}

SignalItem* MainWindow::resolveSignalItem(int track, double position, bool reversed) const {
	if (!scene)
		return nullptr;
	for (auto* item : scene->items()) {
		auto* signal = qgraphicsitem_cast<SignalItem*>(item);
		if (signal && signal->scene() == scene && signal->trackID == track && signal->X == position
			&& signal->reversedDirection == reversed)
			return signal;
	}
	return nullptr;
}

PassengerItem* MainWindow::resolvePassengerItem(const std::string& passengerId) const {
	if (!scene)
		return nullptr;
	for (auto* item : scene->items()) {
		auto* passenger = qgraphicsitem_cast<PassengerItem*>(item);
		if (passenger && passenger->scene() == scene && passenger->passengerId == passengerId)
			return passenger;
	}
	return nullptr;
}

void MainWindow::centerSceneItem(QGraphicsItem* item) {
	if (networkView && item && item->scene() == scene)
		networkView->centerOn(item->sceneBoundingRect().center());
}

void MainWindow::cutToFollowedTrain(const FollowAvailability& following) {
	const TrainItemGroup* item = following.canAct ? resolveTrainItem(m_followTrainIndex) : nullptr;
	if (item)
		m_followCamera->follow(m_presenter->trainCenter(m_followTrainIndex), true);
	else
		m_followCamera->stop();
}

void MainWindow::setFollowTrain(int trainIndex) {
	const auto synchronizeButton = [this]() {
		if (m_toolBar && m_followAction) {
			if (auto* button = qobject_cast<QToolButton*>(m_toolBar->widgetForAction(m_followAction))) {
				const QSignalBlocker blocker(button);
				button->setChecked(m_followAction->isChecked());
			}
		}
	};
	if (trainIndex < 0) {
		const bool wasFollowing = m_followTrainIndex >= 0
			|| (m_followAction && m_followAction->isChecked());
		if (m_followAction && m_followAction->isChecked()) {
			const QSignalBlocker blocker(m_followAction);
			m_followAction->setChecked(false);
		}
		m_followTrainIndex = -1;
		m_followCamera->stop();
		synchronizeButton();
		updateViewportOverlays();
		updateFollowAvailability();
		if (wasFollowing)
			statusBar()->showMessage("Follow off", 3000);
		reconcilePassengerFollow();
		return;
	}

	const int comboIndex = m_followTrainCombo ? m_followTrainCombo->findData(trainIndex) : -1;
	if (trainIndex >= simulation.run().numTrains || (m_followTrainCombo && comboIndex < 0)) {
		setFollowTrain(-1);
		statusBar()->showMessage("Follow off: the train is no longer in the run", 5000);
		return;
	}

	const FollowAvailability offer = followAvailability(followInput(comboIndex));
	if (!offer.canArm) {
		setFollowTrain(-1);
		statusBar()->showMessage(QString::fromStdString(offer.statusClause), 5000);
		return;
	}

	if (m_followTrainCombo && comboIndex >= 0) {
		const QSignalBlocker blocker(m_followTrainCombo);
		m_followTrainCombo->setCurrentIndex(comboIndex);
	}
	if (m_followAction && !m_followAction->isChecked()) {
		const QSignalBlocker blocker(m_followAction);
		m_followAction->setChecked(true);
	}
	m_followTrainIndex = trainIndex;
	synchronizeButton();
	updateViewportOverlays();

	const FollowAvailability following = updateFollowAvailability();
	cutToFollowedTrain(following);
	reconcilePassengerFollow();
}

void MainWindow::reconcilePassengerFollow() {
	// A train that the user follows or stops following, while paused or in a replay as well, can end Follow of the passenger.
	if (!m_movingPassengerFollow && m_passengerMonitor && m_passengerMonitor->following())
		followMonitoredPassenger();
}

// The menus are shown with popup() and delete themselves when they close, so this function returns while a menu is open.
// The scripted GUI reads and triggers the open menu through m_sceneContextMenu; exec() on a stack menu would block it.
void MainWindow::showSceneContextMenu(QGraphicsItem* item, const QPointF& /*scenePos*/, const QPoint& screenPos, bool /*keyboard*/) {

	if (m_sceneContextMenu) {
		m_sceneContextMenu->close();
		m_sceneContextMenu.clear();
	}
	// The entry that adds an incident with the target of a signal or a train (`what`), in a group of its own after Show
	// details. A disabled one says why in its tooltip.
	const auto addIncidentEntry = [this](QMenu* menu, const QString& what, const IncidentTarget& target, const QString& why) {
		menu->addSeparator();
		QAction* action = menu->addAction(viewIncidentText(what));
		const QString blocked = viewIncidentBlocked(target, what, why);
		action->setEnabled(blocked.isEmpty());
		action->setToolTip(blocked);
		action->setStatusTip(blocked);
		connect(action, &QAction::triggered, this, [this, target] { addIncidentFromView(target); });
		menu->addSeparator();
	};
	if (item && item->data(PreviewGraphics::Kind).isValid()) {
		const QString kind = item->data(PreviewGraphics::Kind).toString();
		const QString id = item->data(PreviewGraphics::Id).toString();
		const QString track = item->data(PreviewGraphics::TrackId).toString();
		const bool reversed = item->data(PreviewGraphics::Reversed).toBool();
		const quint64 revision = m_document->revision();
		QMenu* menu = new QMenu(this);
		menu->setAttribute(Qt::WA_DeleteOnClose);
		menu->setToolTipsVisible(true);
		// A signal is named by the label of its section, as the inspector names it.
		const TrackPreviewSignal* head = kind == "signal" ? m_presenter->previewSignal(track.toStdString(), id.toStdString(), reversed) : nullptr;
		menu->setTitle("Preview: " + (head ? QString::fromStdString(head->label) : id));
		const auto resolve = [this, kind, id, track, reversed, revision]() {
			return m_inspector->resolvePreviewItem(kind, id, track, reversed, revision);
		};
		connect(menu->addAction("Show details"), &QAction::triggered, this, [this, resolve]() {
			if (auto* current = resolve()) m_inspector->displayPreviewInfo(current);
		});
		if (kind == "signal") {
			QString why;
			const IncidentTarget target = previewIncidentTarget(kind, id, &why);
			addIncidentEntry(menu, "signal", target, why);
		}
		QAction* edit = menu->addAction("Edit in Infrastructure");
		edit->setEnabled(m_editorDocks.infrastructureDock()->widget()->isEnabled());
		connect(edit, &QAction::triggered, this, [this, resolve]() {
			if (auto* current = resolve())
				selectInfrastructureRow(current, true);
		});
		connect(menu->addAction("Center in view"), &QAction::triggered, this, [this, resolve]() {
			if (auto* current = resolve()) centerSceneItem(current);
		});
		connect(menu->addAction("Copy ID"), &QAction::triggered, this, [resolve, id, track, reversed]() {
			if (resolve() && QApplication::clipboard())
				QApplication::clipboard()->setText(track.isEmpty() ? id
																   : QString("track %1; section %2; %3").arg(track, id, reversed ? "reverse" : "forward"));
		});
		m_sceneContextMenu = menu;
		menu->popup(screenPos);
		return;
	}
	if (qgraphicsitem_cast<NodeItem*>(item) || qgraphicsitem_cast<ConnectionItem*>(item))
		return;

	QMenu* menu = new QMenu(this);
	menu->setAttribute(Qt::WA_DeleteOnClose);
	menu->setToolTipsVisible(true);
	auto openMenu = [this, menu, screenPos]() {
		m_sceneContextMenu = menu;
		menu->popup(screenPos);
	};

	if (auto* trainBody = qgraphicsitem_cast<TrainBodyItem*>(item)) {
		auto* group = qgraphicsitem_cast<TrainItemGroup*>(trainBody->parentItem());
		if (!group || group->scene() != scene) {
			delete menu;
			return;
		}
		const int trainIndex = group->index;
		menu->setTitle("Train");
		QAction* details = menu->addAction("Show details");
		details->setIcon(QIcon(classifyTrainType(group->trainType, group->trainDescription).iconResource));
		connect(details, &QAction::triggered, this, [this, trainIndex]() {
			if (auto* body = resolveTrainBodyItem(trainIndex))
				m_inspector->displayTrainDetails(body, false);
		});
		QString why;
		const IncidentTarget target = trainIncidentTarget(trainIndex, &why);
		addIncidentEntry(menu, "train", target, why);
		QAction* cancel = menu->addAction("Cancel service...");
		const QString cancelBlocked = cancelServiceBlocked(trainIndex);
		cancel->setEnabled(cancelBlocked.isEmpty());
		cancel->setToolTip(cancelBlocked);
		cancel->setStatusTip(cancelBlocked);
		// The dialog waits until the menu has been handled.
		connect(cancel, &QAction::triggered, this,
			[this, trainIndex] { QTimer::singleShot(0, this, [this, trainIndex] { cancelServiceFromView(trainIndex); }); });
		QAction* shortTurn = menu->addAction("Short turn at...");
		shortTurn->setEnabled(cancelBlocked.isEmpty());
		shortTurn->setToolTip(cancelBlocked);
		shortTurn->setStatusTip(cancelBlocked);
		connect(shortTurn, &QAction::triggered, this,
			[this, trainIndex] { QTimer::singleShot(0, this, [this, trainIndex] { shortTurnFromView(trainIndex); }); });
		menu->addSeparator();
		QAction* center = menu->addAction("Center in view");
		connect(center, &QAction::triggered, this, [this, trainIndex]() {
			if (auto* current = resolveTrainItem(trainIndex))
				centerSceneItem(current);
		});
		QAction* follow = menu->addAction("Follow train");
		connect(follow, &QAction::triggered, this, [this, trainIndex]() {
			if (resolveTrainItem(trainIndex))
				setFollowTrain(trainIndex);
		});
		// The name that Details and the follow list show.
		const QString trainName = QString::fromStdString(followTrainName(group->trainDescription, trainIndex));
		QAction* copy = menu->addAction("Copy train name");
		connect(copy, &QAction::triggered, this, [this, trainIndex, trainName]() {
			if (resolveTrainItem(trainIndex) && QApplication::clipboard())
				QApplication::clipboard()->setText(trainName);
		});
		openMenu();
		return;
	}

	if (auto* station = qgraphicsitem_cast<StationNodeItem*>(item)) {
		if (!station->node || station->scene() != scene) {
			delete menu;
			return;
		}
		const double nodeId = station->node->ID;
		const QString copyId = station->node->sceneNodeId.empty()
			? QString::number(nodeId, 'g', std::numeric_limits<double>::max_digits10)
			: QString::fromStdString(station->node->sceneNodeId);
		const int track = station->track;
		menu->setTitle("Station");
		QAction* details = menu->addAction("Show details");
		details->setIcon(stationMarkIcon(StationClass::Station, scene->stationMarkStyle()));
		connect(details, &QAction::triggered, this, [this, nodeId, track]() {
			if (auto* current = resolveStationNodeItem(nodeId, track))
				m_inspector->displayStationNodeInfo(current);
		});
		QAction* center = menu->addAction("Center in view");
		connect(center, &QAction::triggered, this, [this, nodeId, track]() {
			if (auto* current = resolveStationNodeItem(nodeId, track))
				centerSceneItem(current);
		});
		QAction* copy = menu->addAction("Copy node ID");
		connect(copy, &QAction::triggered, this, [this, nodeId, track, copyId]() {
			if (resolveStationNodeItem(nodeId, track) && QApplication::clipboard())
				QApplication::clipboard()->setText(copyId);
		});
		openMenu();
		return;
	}

	if (auto* arc = qgraphicsitem_cast<TrackLineItem*>(item)) {
		if (!arc->arc || arc->scene() != scene) {
			delete menu;
			return;
		}
		const double arcId = arc->arc->ID;
		const QString copyId = arc->arc->sceneArcId.empty()
			? QString::number(arcId, 'g', std::numeric_limits<double>::max_digits10)
			: QString::fromStdString(arc->arc->sceneArcId);
		const int track = arc->track;
		menu->setTitle("Track");
		QAction* details = menu->addAction("Show details");
		connect(details, &QAction::triggered, this, [this, arcId, track]() {
			if (auto* current = resolveArcItem(arcId, track))
				m_inspector->displayArcInfo(current);
		});
		QAction* center = menu->addAction("Center in view");
		connect(center, &QAction::triggered, this, [this, arcId, track]() {
			if (auto* current = resolveArcItem(arcId, track))
				centerSceneItem(current);
		});
		QAction* copy = menu->addAction("Copy arc ID");
		connect(copy, &QAction::triggered, this, [this, arcId, track, copyId]() {
			if (resolveArcItem(arcId, track) && QApplication::clipboard())
				QApplication::clipboard()->setText(copyId);
		});
		openMenu();
		return;
	}

	if (auto* signal = qgraphicsitem_cast<SignalItem*>(item)) {
		if (signal->scene() != scene) {
			delete menu;
			return;
		}
		const int track = signal->trackID;
		const double position = signal->X;
		const bool reversed = signal->reversedDirection;
		menu->setTitle(signalName(signal->levelMark()));
		QAction* details = menu->addAction("Show details");
		// A signal that stays selected after its failure can have nothing at its border, and then the entry has no icon.
		if (signal->shownMark() == SignalMark::MarkerBoard)
			details->setIcon(markerBoardIcon());
		else if (signal->shownMark() == SignalMark::Head)
			details->setIcon(QIcon(classifySignalAspect(signal->failed() ? 0 : signal->aspectCode()).iconResource));
		connect(details, &QAction::triggered, this, [this, track, position, reversed]() {
			if (auto* current = resolveSignalItem(track, position, reversed))
				m_inspector->displaySignallingInfo(current);
		});
		QString why;
		const IncidentTarget target = signalIncidentTarget(*signal, &why);
		addIncidentEntry(menu, "signal", target, why);
		QAction* center = menu->addAction("Center in view");
		connect(center, &QAction::triggered, this, [this, track, position, reversed]() {
			if (auto* current = resolveSignalItem(track, position, reversed))
				centerSceneItem(current);
		});
		// The place and facing as the tooltip of the head names them.
		const QString location = QStringLiteral("%1, facing %2")
									 .arg(signal->inspectionIdentity(), reversed ? QStringLiteral("left") : QStringLiteral("right"));
		QAction* copy = menu->addAction("Copy signal location");
		connect(copy, &QAction::triggered, this, [this, track, position, reversed, location]() {
			if (resolveSignalItem(track, position, reversed) && QApplication::clipboard())
				QApplication::clipboard()->setText(location);
		});
		// The section of the head, as Protected section in the inspector shows it, by the id that the run uses.
		const QString section = QString::fromStdString(!signal->sectionAheadId.empty() ? signal->sectionAheadId : signal->sectionBehindId);
		if (!section.isEmpty()) {
			QAction* copySection = menu->addAction("Copy section ID");
			connect(copySection, &QAction::triggered, this, [this, track, position, reversed, section]() {
				if (resolveSignalItem(track, position, reversed) && QApplication::clipboard())
					QApplication::clipboard()->setText(section);
			});
		}
		openMenu();
		return;
	}

	if (auto* passenger = qgraphicsitem_cast<PassengerItem*>(item)) {
		if (passenger->scene() != scene) {
			delete menu;
			return;
		}
		const std::string passengerId = passenger->passengerId;
		menu->setTitle("Passenger");
		QAction* details = menu->addAction("Show details");
		details->setIcon(QIcon(":/icons/passenger.svg"));
		connect(details, &QAction::triggered, this, [this, passengerId]() {
			if (auto* current = resolvePassengerItem(passengerId))
				m_inspector->displayPassengerInfo(current);
		});
		QAction* center = menu->addAction("Center in view");
		connect(center, &QAction::triggered, this, [this, passengerId]() {
			if (auto* current = resolvePassengerItem(passengerId))
				centerSceneItem(current);
		});
		QAction* copy = menu->addAction("Copy passenger ID");
		connect(copy, &QAction::triggered, this, [this, passengerId]() {
			if (resolvePassengerItem(passengerId) && QApplication::clipboard())
				QApplication::clipboard()->setText(QString::fromStdString(passengerId));
		});
		QAction* monitor = menu->addAction("Open in Passenger Monitor");
		connect(monitor, &QAction::triggered, this, [this, passengerId]() { m_passengerMonitor->showPassenger(passengerId, true); });
		openMenu();
		return;
	}

	if (item)
		return;
	menu->setTitle("Network");
	QAction* fit = menu->addAction("Fit whole network");
	connect(fit, &QAction::triggered, this, &MainWindow::fitView);
	QAction* clear = menu->addAction("Clear selection");
	connect(clear, &QAction::triggered, this, [this]() {
		if (scene) {
			scene->clearSelection();
			scene->select(nullptr);
		}
		m_inspector->handleDisableHighlight();
	});
	QAction* stop = menu->addAction("Stop following train");
	stop->setEnabled(m_followTrainIndex >= 0);
	connect(stop, &QAction::triggered, this, [this]() { setFollowTrain(-1); });
	openMenu();
}

void MainWindow::clearReplay() {
	if (m_replayTimer) m_replayTimer->stop();
	if (m_replayPlayButton) showReplayPlaying(m_replayPlayButton, false);
	if (m_replayBar) m_replayBar->hide();
	m_replayActive = false;
	if (m_replaySlider) m_replaySlider->setEnabled(true);
	if (m_replayPlayButton) m_replayPlayButton->setEnabled(true);
	if (m_replaySpeedCombo) m_replaySpeedCombo->setEnabled(true);
	m_completedReplay.clear();
	simulation.resetReplayCandidate();
}

// Writes the texts of the replay row and the tooltip of Start for the history of the run, with the
// time of the displayed frame when there is one. It returns whether the slider and Play can be used.
bool MainWindow::writeReplayText(std::optional<int> shownTime) {
	const ReplayBarText bar = replayBarText(replayCoverageOf(m_completedReplay, m_runController->startOffsetSeconds()), shownTime);
	m_replayLabel->setText(QString::fromStdString(bar.selected));
	m_replayCoverageLabel->setText(QString::fromStdString(bar.coverage));
	// A whole run has no text there, and the row has no second line.
	m_replayCoverageLabel->setVisible(!bar.coverage.empty());
	m_replayStartButton->setToolTip(QString::fromStdString(bar.startTip));
	return bar.usable;
}

// Writes the replay row for the history of the finished run: the interval of the slider, the
// texts, the tooltip of Start and whether the slider and Play can be used. A history without
// frames gives an empty slider.
void MainWindow::showReplayBar() {
	m_replayRequestedTime = m_completedReplay.lastTime();
	{
		const QSignalBlocker blocker(m_replaySlider);
		m_replaySlider->setRange(m_completedReplay.firstTime(), m_completedReplay.lastTime());
		m_replaySlider->setValue(m_replayRequestedTime);
	}
	const bool usable = writeReplayText(std::nullopt);
	m_replaySlider->setEnabled(usable);
	m_replayPlayButton->setEnabled(usable);
	m_replaySpeedCombo->setEnabled(usable);
	m_replayBar->show();
}

// setup GUI
void MainWindow::setupGUI() {
	m_showingTrackPreview = false;

	const bool hasSharedPreview = !m_presenter->trackPreview().lines.empty();
	m_presenter->showRuntime(m_document->model());

	m_presenter->bindStationOverlaySources();
	if (!hasSharedPreview)
		m_presenter->updateStationOverlayDegrees();
	updateViewportOverlays();
	updatePlannedIncidents();

	refreshFollowTrainChoices();
}

bool MainWindow::startupTimingIdentityMatches(const QString& path, const SceneModel& model) const {
	return matchesExpectedStartupIdentity(startupIdentity(path, model));
}

void MainWindow::handleStartupTimingPaint(const QString& kind, int generation,
	qint64 elapsedNanoseconds) {
	if (!startupTimingEnabled() || generation != m_startupTrials.iteration())
		return;
	const bool identityOk = startupTimingIdentityMatches(m_session->sceneDir(), m_document->model());
	recordStartupTiming(kind == QLatin1String("preview")
			? QStringLiteral("first_preview_paint")
			: QStringLiteral("first_runtime_paint"),
		m_startupTrials.iteration(), generation, elapsedNanoseconds, kind,
		QStringLiteral("NetworkView::viewportEvent"), identityOk);
	if (!identityOk) {
		failStartupTiming(QStringLiteral("scene identity or counts changed before first paint"));
		return;
	}
	if (kind == QLatin1String("preview")) {
		QTimer::singleShot(0, m_runController, &RunController::runScene);
		return;
	}
	if (kind != QLatin1String("runtime")) {
		failStartupTiming(QStringLiteral("unexpected paint generation kind"));
		return;
	}
	if (!m_startupTrials.nextIteration()) {
		QCoreApplication::exit(0);
		return;
	}
	QTimer::singleShot(0, this, [this]() {
		if (!openSceneDirectory(m_startupTrials.scenePath()))
			failStartupTiming(QStringLiteral("warm scene reload failed"));
	});
}

// open GUI
void MainWindow::openGUI() {
	// The restored window fits the screen. Eight ninths of it leaves room for the window frame, which is not known yet.
	// resize() keeps the minimum size that the layout set when it last ran, which can be larger than the screen; the
	// layout runs first so that the minimum is that of the current contents.
	layout()->activate();
	resize(size().boundedTo(screen()->availableSize() * 8 / 9));

	// display window maximized
	showMaximized();

	// fit view to window
	fitView();
}

void MainWindow::showEvent(QShowEvent* e) {
	QMainWindow::showEvent(e);
	if (m_promptedLoad)
		return;
	m_promptedLoad = true;
	if (mainWindowTestHooks().suppressStartupPrompts) {
		if (const auto& afterFirstShow = mainWindowTestHooks().afterFirstShow)
			afterFirstShow(*this);
		return;
	}
	// A file that the system opens arrives from the relay that main created, from a second process or,
	// on macOS, as an open event. It takes the steps of Open Case File... in Open a Case. A modal dialog, such as
	// the first-run questions or the question about unsaved changes, holds it back until the dialog has
	// closed.
	auto* relay = findChild<OpenRequestRelay*>(QString(), Qt::FindDirectChildrenOnly);
	if (relay) {
		connect(relay, &OpenRequestRelay::openRequested, this, [this, relay](const QString& request) {
			// A chooser that is open gives way to the request.
			QDialog* chooser = findChild<QDialog*>(QStringLiteral("caseChooserDialog"));
			if (chooser)
				chooser->reject();
			if (chooser || QApplication::activeModalWidget()) {
				relay->postpone(request);
				return;
			}
			bringToFront();
			const SceneOpenChoice choice = classifyOpenPaths({request});
			if (!choice.rejection.isEmpty()) {
				statusBar()->showMessage(
					QStringLiteral("Cannot open %1: %2").arg(QFileInfo(request).fileName(), choice.rejection), 8000);
				return;
			}
			// The request names the case, so a startup chooser that has not opened yet stays closed.
			m_runController->markCaseNamed();
			m_session->requestOpenScene(choice.path);
		});
	}
	// Keep update consent behind the startup chooser. Scripted launches have no
	// chooser, so the same queued callback runs after the initial window shows.
	const auto startup = [this, relay]() {
		const bool recovered = offerRecovery(takeCrashNote(crashNoteFolder()));
		if (!recovered && !m_runController->caseNamedAtStartup() && !(relay && relay->hasPendingRequest()))
			showStartupChooser();
		m_updateTelemetry->showPrivacySettings(true);
		m_updateTelemetry->startTelemetryAfterInitialConsent();
		reportInstallerUpdate(this);
		reportInPlaceUpdate(this);
		m_updateTelemetry->maybePromptForUpdateChecks();
		if (const auto& afterStartup = mainWindowTestHooks().afterStartup)
			afterStartup(*this);
	};
#ifdef Q_OS_MACOS
	// Finder hands over the file that started the program as an open event, and that event reaches
	// the application only after this callback has run. A chooser that is open by then holds it back
	// until the user closes it, so the chooser waits for the event loop to deliver the event first.
	QTimer::singleShot(0, this, [this, relay, startup]() {
		constexpr int kOpenEventWaitMs = 300;
		if (relay && !m_runController->caseNamedAtStartup() && !relay->hasPendingRequest())
			QTimer::singleShot(kOpenEventWaitMs, this, startup);
		else
			startup();
	});
#else
	QTimer::singleShot(0, this, startup);
#endif

	// The playback profiler starts the run itself.
	if (PlaybackProfiler::enabled()) {
		if (PlaybackProfiler::startupTimingConflict()) {
			std::fprintf(stderr, "QEGTRAIN_PLAYBACK_PROFILE {\"type\":\"error\",\"reason\":\"startup_timing_enabled\"}\n");
			QCoreApplication::exit(2);
			return;
		}
		m_speedSlider->setValue(kMaxStepDelayMs
			- qEnvironmentVariableIntValue("QEGTRAIN_PLAYBACK_PROFILE_DELAY_MS"));
		constexpr int kPlaybackProfileStartDelayMs = 1500;
		QTimer::singleShot(kPlaybackProfileStartDelayMs, m_runController, &RunController::runCurrent);
	}
	if (const auto& afterFirstShow = mainWindowTestHooks().afterFirstShow)
		afterFirstShow(*this);
}

// Raw trajectories can survive a scene edit; the state of the run is the
// ownership boundary for result actions.
bool MainWindow::hasRunResults() const {
	return m_runController->hasRunResults();
}

// Enable the diagram entries only while run results exist; a disabled entry
// explains itself instead of answering with a modal error box.
void MainWindow::updateDiagramActions() {
	const bool available = hasRunResults();
	const QString hint = available ? QString() : QString("Run the case first");
	if (m_diagramsMenu) {
		for (QAction* action : m_diagramsMenu->actions()) {
			action->setEnabled(available);
			action->setStatusTip(hint);
			action->setToolTip(hint);
		}
	}
	if (m_runResultsPanel)
		m_runResultsPanel->updateAvailability(available);
}

// Lazily created so the menu only appears once an editor dock registers.
QMenu* MainWindow::editorsMenu() {
	if (!m_editorsMenu) {
		m_editorsMenu = new QMenu("Ed&itors", this);
		menuBar()->insertMenu(ui->menuSimulation->menuAction(), m_editorsMenu);
	}
	return m_editorsMenu;
}

// First-launch case chooser: bundled scenes and recents by name, with the
// generic open and legacy import flows as buttons. Replaces the bare
// "Select Legacy Case Folder" dialog that used to open over the blank canvas.
void MainWindow::showStartupChooser() {
	const QString currentCaseName = m_document->isLoaded()
		? QString::fromStdString(m_document->model().name)
		: QString();

	// Bundled scenes: below the working directory, next to the executable (Windows
	// and Linux builds), in the macOS bundle, or in a Linux install prefix.
	const QString applicationDir = QCoreApplication::applicationDirPath();
	const QStringList sceneRoots = {
		QDir::currentPath() + "/Scenes",
		applicationDir + "/Scenes",
		applicationDir + "/../Resources/Scenes",
		applicationDir + "/../share/EGTRAIN/Scenes"};
	const QStringList recentPaths = SceneSession::recentScenes();
	CaseChooserDialog dialog({currentCaseName, sceneRoots, recentPaths}, this);
	if (const auto& dialogShown = mainWindowTestHooks().dialogShown)
		dialogShown(dialog, "startupChooser");
	dialog.exec();

	const CaseChooserDialog::Outcome outcome = dialog.outcome();
	switch (outcome) {
		case CaseChooserDialog::Outcome::OpenSelected:
			if (!dialog.chosenPath().isEmpty()) m_session->requestOpenScene(dialog.chosenPath());
			break;
		case CaseChooserDialog::Outcome::BrowseFile: m_session->openSceneDialog(); break;
		case CaseChooserDialog::Outcome::BrowseFolder: m_session->openSceneFolderDialog(); break;
		case CaseChooserDialog::Outcome::ImportLegacy: m_session->actionLoad_Network(); break;
		case CaseChooserDialog::Outcome::NewCase: m_session->newScene(); break;
		case CaseChooserDialog::Outcome::Continue:
			if (!currentCaseName.isEmpty())
				statusBar()->showMessage("Ready");
			break;
	}
	if (const auto& dialogClosed = mainWindowTestHooks().dialogClosed)
		dialogClosed(dialog, "startupChooser");
}

void MainWindow::teardownGUI() {
	m_inspector->clearPreviewInspection();
	m_showingTrackPreview = true;
	// Stop any running simulation before clearing scene objects it may reference.
	m_runController->clearSimulationWorker(true);
	clearReplay();
	progressBar->hide();

	forgetPassengerRun();
	// The presenter stops the movement of the trains, deletes all items of the scene and drops the pointers to them.
	m_presenter->clear();
	m_inspector->clearSelectedStation();
	if (m_networkLegendWidget)
		m_networkLegendWidget->setCaseContent(NetworkLegendContent());
	for (InfrastructurePanel* panel : m_editorDocks.infrastructurePanels())
		panel->setSelectionId(QString());

	setFollowTrain(-1);
	m_inspector->clearSelectedTrain();

	m_snapshot.reset();
	refreshFollowTrainChoices();
	m_presenter->resetPreviewFit();

	// clear() keeps the explicitly pinned scene rect, so fitView would keep
	// fitting the previous network's extents; unset it after invalidating the
	// overlay caches because this emits viewportChanged().
	scene->setSceneRect(QRectF());
	if (networkView)
		networkView->fitToTopology();
}

// Creates the result views and the Run Results dock.
void MainWindow::setupRunResultsDock() {
	m_resultViews = new ResultViews(this, m_runController, *this);
	connect(m_resultViews, &ResultViews::trainSelected, this, &MainWindow::focusTrainInScene);
	// The network view marks the stretch of a scope dialog and the blocks that a blocking time window points to.
	connect(m_resultViews, &ResultViews::sectionsMarked, this,
		[this](const QStringList& sectionIds, const QStringList& emphasisIds) { m_presenter->markRunSections(sectionIds, emphasisIds); });
	m_runResultsPanel.reset(new RunResultsDock(this, m_runController, m_resultViews, *this));
	m_runResultsPanel->dock()->setProperty("manualSection", QStringLiteral("run-results"));
	connect(m_runResultsPanel.get(), &RunResultsDock::saveMeasuresRequested, this, &MainWindow::saveMeasuresToScenario);
}

void MainWindow::refreshRunResults() {
	if (m_runResultsPanel)
		m_runResultsPanel->refresh();
}

void MainWindow::refreshRunResultsSummary() {
	if (m_runResultsPanel)
		m_runResultsPanel->refreshSummary();
}

const SceneModel& MainWindow::sceneModel() const {
	return m_document->model();
}

void MainWindow::resultMessage(const QString& text, int milliseconds) {
	statusBar()->showMessage(text, milliseconds);
}

int MainWindow::selectedTrainIndex() const {
	return m_inspector->selectedTrainIndex();
}

void MainWindow::buildRouteDiagram(const std::shared_ptr<const CompletedRunData>& run, bool timetable, int referenceIndex) {
	m_resultViews->buildRouteDiagram(run, timetable, referenceIndex);
}

void MainWindow::buildPerTrainDiagram(int mode) {
	m_resultViews->buildPerTrainDiagram(mode);
}

void MainWindow::showDelayDiagram() {
	m_resultViews->showDelayDiagram();
}

void MainWindow::showBlockingTimeDiagram() {
	m_resultViews->showBlockingTimeDiagram();
}

// help from menu
void MainWindow::handleHelpAbout() {
	if (!m_aboutDialog)
		m_aboutDialog = new AboutDialog(this);
	m_aboutDialog->show();
	m_aboutDialog->raise();
	m_aboutDialog->activateWindow();
}

// the details of a passenger in the snapshot; only the id is known when the snapshot does not list the passenger
GuiPassengerState MainWindow::passengerState(const std::string& id) const {
	return passengerStateIn(m_snapshot.get(), id);
}

std::optional<PassengerJourneyNote> MainWindow::passengerJourney(const std::string& id) {
	if (!m_snapshot)
		return std::nullopt;
	if (!m_runController->running()) {
		const std::shared_ptr<const CompletedRunData>& completed = m_runController->completedRun();
		if (!completed || !completed->passengerHistory.history.enabled())
			return std::nullopt;
		const int clock = m_snapshot->timestep + static_cast<int>(completed->settings.startOffsetSeconds);
		return passengerJourneyNote(completed->passengerHistory.eventsOf(id, clock));
	}
	// The thread of the run owns the history while it runs: the next snapshot brings the events of the passenger, also while the
	// run is paused (DispatchController::republishForWatchedPassengers).
	if (m_calloutPassenger != id) {
		m_calloutPassenger = id;
		updateWatchedPassengers();
	}
	const auto& watched = m_snapshot->watchedPassengers;
	const auto found = std::find_if(watched.begin(), watched.end(), [&id](const MonitoredPassenger& passenger) { return passenger.id == id; });
	if (found == watched.end() || found->events.empty())
		return std::nullopt;
	return passengerJourneyNote(found->events);
}

// Creates the Passenger Monitor dock. It reads nothing itself: the window gives it the passengers from the snapshots of the run
// or from the completed run, and does its searches.
void MainWindow::setupPassengerMonitor() {
	m_passengerMonitor = new PassengerMonitorDock(this);
	m_passengerMonitorTimer = new QTimer(this);
	m_passengerMonitorTimer->setSingleShot(true);
	m_passengerMonitorTimer->setInterval(200);
	connect(m_passengerMonitorTimer, &QTimer::timeout, this, &MainWindow::updatePassengerMonitor);
	m_passengerMonitor->dock()->setProperty("manualSection", QStringLiteral("passenger-monitor"));
	connect(m_passengerMonitor, &PassengerMonitorDock::watchedChanged, this, [this] {
		updateWatchedPassengers();
		updatePassengerMonitor();
	});
	connect(m_passengerMonitor->dock(), &QDockWidget::visibilityChanged, this, [this] {
		updateWatchedPassengers();
		updatePassengerMonitor();
	});
	connect(m_passengerMonitor, &PassengerMonitorDock::searchRequested, this, &MainWindow::runPassengerSearch);
	connect(m_passengerMonitor, &PassengerMonitorDock::followChanged, this, [this](bool on) {
		if (on) {
			// The passenger takes over from a train that the user followed.
			if (m_followTrainIndex >= 0)
				setFollowTrain(-1);
			updateWatchedPassengers();
			followMonitoredPassenger();
		} else {
			releasePassengerFollow();
			updateWatchedPassengers();
		}
	});
	connect(m_passengerMonitor, &PassengerMonitorDock::exportRequested, this, &MainWindow::exportPassengerHistory);
	// The run answers a search on its own thread, between two steps.
	connect(&simulation, &DispatchController::passengerSearchReady, this, [this] {
		std::optional<PassengerSearchResult> result = simulation.takePassengerSearch();
		if (!result)
			return;
		if (m_pendingPassengerSearch && m_pendingPassengerSearch->second == result->request)
			m_pendingPassengerSearch.reset();
		m_passengerMonitor->showSearchResult(*result);
	});
	// A click on a passenger shows it in the open dock; the menu of the passenger also opens the dock.
	connect(scene.data(), &NetworkScene::MousePressedOnPassenger, this, [this](PassengerItem* passenger) {
		if (passenger && m_passengerMonitor->dock()->isVisible())
			m_passengerMonitor->showPassenger(passenger->passengerId, false);
	});
	m_presenter->setStationPassengerList([this](const std::string& station) {
		PassengerQuery query;
		query.kind = PassengerQuery::Kind::Station;
		query.text = station;
		m_passengerMonitor->listPassengers(query, QStringLiteral("Waiting at %1").arg(StationOverlayItem::displayName(QString::fromStdString(station))));
	});
	connect(m_inspector, &InspectorPanel::passengersOnBoardRequested, this, [this] {
		const int train = m_inspector->selectedTrainIndex();
		if (train < 0)
			return;
		QString name = QStringLiteral("the train");
		if (m_snapshot)
			for (const GuiTrainState& state : m_snapshot->trains)
				if (state.index == train)
					name = QString::fromStdString(state.description);
		PassengerQuery query;
		query.kind = PassengerQuery::Kind::Train;
		query.train = train;
		m_passengerMonitor->listPassengers(query, QStringLiteral("On board %1").arg(name));
	});
}

void MainWindow::updateWatchedPassengers() {
	std::vector<std::string> watched;
	if (m_passengerMonitor && (m_passengerMonitor->dock()->isVisible() || m_passengerMonitor->following()))
		watched = m_passengerMonitor->watchedPassengers();
	if (!m_calloutPassenger.empty() && std::find(watched.begin(), watched.end(), m_calloutPassenger) == watched.end())
		watched.push_back(m_calloutPassenger);
	if (watched != simulation.watchedPassengers())
		simulation.watchPassengers(watched);
}

void MainWindow::updatePassengerMonitor() {
	if (!m_passengerMonitor || (!m_passengerMonitor->dock()->isVisible() && !m_passengerMonitor->following()))
		return;
	const std::vector<std::string> ids = m_passengerMonitor->watchedPassengers();
	std::vector<MonitoredPassenger> passengers;
	QString status;
	const int clock = m_snapshot ? m_snapshot->timestep + m_runController->startOffsetSeconds() : -1;
	const QString time = QString::fromStdString(passengerClockText(clock));
	if (!m_snapshot) {
		status = QStringLiteral("Start a run to follow passengers");
	} else if (m_runController->running()) {
		passengers = m_snapshot->watchedPassengers;
		const SimulationWorker* worker = m_runController->worker();
		status = (worker && worker->isPauseRequested() ? QStringLiteral("Paused at %1") : QStringLiteral("Run at %1")).arg(time);
	} else if (const std::shared_ptr<const CompletedRunData>& completed = m_runController->completedRun(); completed) {
		const int completedClock = m_snapshot->timestep + static_cast<int>(completed->settings.startOffsetSeconds);
		for (const std::string& id : ids)
			passengers.push_back(monitoredPassenger(completed->passengerHistory, id, completedClock));
		status = (m_replayActive ? QStringLiteral("Replay at %1") : QStringLiteral("End of the run, %1")).arg(time);
		if (!completed->passengerHistory.history.enabled())
			status += QStringLiteral(": the run kept no passenger history");
	} else {
		status = QStringLiteral("No run results to show");
	}
	m_passengerMonitor->setPassengers(passengers, status);
	followMonitoredPassenger();
}

void MainWindow::runPassengerSearch(const PassengerQuery& query, int request) {
	if (m_runController->running()) {
		m_pendingPassengerSearch = std::make_pair(query, request);
		simulation.requestPassengerSearch(query, request);
		return;
	}
	m_pendingPassengerSearch.reset();
	const std::shared_ptr<const CompletedRunData>& completed = m_runController->completedRun();
	if (!completed || !m_snapshot) {
		m_passengerMonitor->showSearchUnavailable(QStringLiteral("Start a run to find passengers"));
		return;
	}
	const int clock = m_snapshot->timestep + static_cast<int>(completed->settings.startOffsetSeconds);
	PassengerSearchResult result = findPassengers(completed->passengerHistory, query, clock);
	result.request = request;
	m_passengerMonitor->showSearchResult(result);
}

void MainWindow::followMonitoredPassenger() {
	const QScopedValueRollback<bool> moving(m_movingPassengerFollow, true);
	const MonitoredPassenger* passenger = m_passengerMonitor->following() ? m_passengerMonitor->shownData() : nullptr;
	if (m_passengerFollowTrain >= 0 && m_followTrainIndex != m_passengerFollowTrain) {
		// The user stopped following the train that the passenger rides, or followed another one: Follow of the passenger ends
		// with it. A train that the passenger has left releases it without that.
		const bool stillOnBoard = passenger && passenger->where == PassengerWhere::OnBoard;
		m_passengerFollowTrain = -1;
		if (stillOnBoard) {
			m_passengerMonitor->stopFollowing();
			releasePassengerFollow();
			return;
		}
	} else if (passenger && m_passengerFollowTrain < 0 && m_followTrainIndex >= 0) {
		// The user followed a train while the passenger waited.
		m_passengerMonitor->stopFollowing();
		releasePassengerFollow();
		return;
	}
	if (!passenger) {
		releasePassengerFollow();
		return;
	}
	int train = -1;
	if (passenger->where == PassengerWhere::OnBoard && m_snapshot)
		for (const GuiTrainState& state : m_snapshot->trains)
			if (state.description == passenger->train)
				train = state.index;
	if (train >= 0) {
		m_presenter->markPassenger({}, {}, {});
		m_passengerCameraOn = false;
		if (m_passengerFollowTrain != train) {
			m_passengerFollowTrain = train;
			setFollowTrain(train);
			if (m_followTrainIndex != train) {
				m_passengerFollowTrain = -1;
				m_passengerMonitor->stopFollowing();
			}
		}
		return;
	}
	if (m_passengerFollowTrain >= 0) {
		m_passengerFollowTrain = -1;
		setFollowTrain(-1);
	}
	const std::optional<QPointF> center = m_presenter->markPassenger(passenger->id, passenger->station, passenger->platform);
	if (center) {
		m_followCamera->follow(*center, !m_passengerCameraOn);
		m_passengerCameraOn = true;
	} else if (m_passengerCameraOn) {
		m_followCamera->stop();
		m_passengerCameraOn = false;
	}
}

void MainWindow::releasePassengerFollow() {
	const QScopedValueRollback<bool> moving(m_movingPassengerFollow, true);
	if (m_passengerFollowTrain >= 0 && m_followTrainIndex == m_passengerFollowTrain)
		setFollowTrain(-1);
	m_passengerFollowTrain = -1;
	m_presenter->markPassenger({}, {}, {});
	// The camera follows the ring of the passenger, unless the user has just followed a train with it.
	if (m_passengerCameraOn && m_followTrainIndex < 0)
		m_followCamera->stop();
	m_passengerCameraOn = false;
}

void MainWindow::forgetPassengerRun() {
	if (!m_passengerMonitor)
		return;
	m_passengerMonitorTimer->stop();
	m_pendingPassengerSearch.reset();
	releasePassengerFollow();
	m_passengerMonitor->forgetRun();
}

void MainWindow::exportPassengerHistory() {
	const MonitoredPassenger* passenger = m_passengerMonitor->shownData();
	const MonitoredPassenger shown = passenger ? *passenger : MonitoredPassenger();
	const QString name = QString::fromStdString(passengerHistoryFileName(shown.id));
	const auto provider = [shown] { return shown.events.empty() ? std::string() : passengerHistoryCsv(shown); };
	// After a run the file carries the provenance of the run, as the other exports do.
	const std::shared_ptr<const CompletedRunData> run = m_runController->running() ? nullptr : m_runController->completedRun();
	saveCsvInteractive(this, m_resultViews->prompts(), name, captureTelemetryOperation(), provider, [run](const QString& path, const std::string& bytes) {
		return QString::fromStdString(writeRunArtifactWithProvenance(path.toStdString(), "csv", bytes, run ? run->provenance : RunProvenance()));
	});
}

bool MainWindow::showingTrackPreview() const {
	return m_showingTrackPreview;
}

const SceneModel* MainWindow::loadedScene() const {
	return m_document->isLoaded() ? &m_document->model() : nullptr;
}

quint64 MainWindow::loadedSceneRevision() const {
	return m_document->revision();
}

int MainWindow::trackCount() const {
	return simulation.run().infra.numTrackLines;
}

int MainWindow::regionOfTrack(int track) const {
	return makeRuntimeGeometryFromRun(simulation)->regionOfTrack(track);
}

bool MainWindow::passengerGui() const {
	return simulation.run().settings.PAX_GUI;
}

bool MainWindow::replayActive() const {
	return m_replayActive;
}

void MainWindow::closeSceneContextMenu() {
	if (m_sceneContextMenu) {
		m_sceneContextMenu->close();
		m_sceneContextMenu.clear();
	}
}

void MainWindow::inspectionChanged() {
	updateViewportOverlays();
	updateInspectorIncidentAction();
}

void MainWindow::signalInspected() {
	updateSignalCues();
	updateInspectorIncidentAction();
}

void MainWindow::followTrain(int trainIndex) {
	setFollowTrain(trainIndex);
}

// fit view
void MainWindow::fitView() {
	updateNetworkLegend();
	if (networkView) {
		if (const QRectF bounds = m_presenter->previewFit().bounds; !bounds.isEmpty())
			networkView->fitToBounds(bounds);
		else
			networkView->fitToTopology();
		m_followCamera->settle();
	}
	updateViewportOverlays();
	updateZoomStatus();
}

void MainWindow::exportNetworkImage() {
	if (!m_document->isLoaded() || !networkView || !scene)
		return;
	const QRectF bounds = m_presenter->previewFit().bounds;
	const QSize viewSize = networkView->viewport()->size();
	QString name = QString::fromStdString(m_document->model().name).trimmed();
	if (name.isEmpty())
		name = QStringLiteral("network");
	QString fileName = name;
	fileName.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_"));
	const auto bytes = [&](const QString& suffix) -> std::optional<std::string> {
		if (suffix == QLatin1String("svg"))
			return renderNetworkSvg(*scene, bounds, viewSize, name);
		return pngBytes(renderNetworkImage(*scene, bounds, viewSize));
	};
	const QString path = saveImageInteractive(this, *m_userPrompts, "Export Network Image", fileName + "-network.png",
		captureTelemetryOperation(), bytes);
	if (!path.isEmpty())
		statusBar()->showMessage(QStringLiteral("Saved %1").arg(QDir::toNativeSeparators(path)), 8000);
}

// slot to update GUI at each timestep (no longer blocks; simulation runs on worker thread)

void MainWindow::updateTimeline(int timestep, int totalTimesteps) {
	QEGTRAIN_PROFILE_SCOPE("gui/snapshot_delivery/timeline", "gui", "gui/snapshot_delivery");
	if (progressBar)
		progressBar->setProgress(timestep, totalTimesteps, m_runController->startOffsetSeconds());
}

void MainWindow::waitForUpdates() {
	QEGTRAIN_PROFILE_SCOPE("gui/snapshot_delivery", "gui", "");
	// A queued notification can outlive its worker or arrive after Stop. Drain
	// the mailbox, but never apply that late publication to the current scene.
	if (!m_runController->running() || m_runController->state() != RunController::RunState::Running
		|| m_runController->stopRequested()) {
		simulation.takeSimulationSnapshot();
		return;
	}
	const auto snapshot = simulation.takeSimulationSnapshot();
	if (!snapshot)
		return;
	m_snapshot = snapshot;
	PlaybackProfiler::instance().noteDelivery();
	const int timestep = snapshot->timestep;
	if (const auto snapshotDelivered = mainWindowTestHooks().snapshotDelivered)
		snapshotDelivered(*this);
	updateTimeline(timestep, snapshot->totalTimesteps);

	qint64 now = QDateTime::currentMSecsSinceEpoch();
	if (now - m_lastRenderMs >= kRenderIntervalMs || timestep >= snapshot->totalTimesteps - 1) {
		PlaybackProfiler::instance().noteRenderedUpdate();
		renderSnapshot(false);
		m_lastRenderedSnapshot = snapshot;
		m_lastRenderMs = now;
		if (m_trailingRenderTimer)
			m_trailingRenderTimer->stop();
		if (const auto snapshotDrawn = mainWindowTestHooks().snapshotDrawn)
			snapshotDrawn(*this);
	} else {
		// The render limit skipped this snapshot. The worker may pause before it
		// publishes another one, so draw the newest when the limit is over. The last
		// step of a run is always drawn by the branch above.
		if (!m_trailingRenderTimer) {
			m_trailingRenderTimer = new QTimer(this);
			m_trailingRenderTimer->setSingleShot(true);
			connect(m_trailingRenderTimer, &QTimer::timeout, this, [this]() {
				if (!m_snapshot || m_snapshot == m_lastRenderedSnapshot || m_replayActive || !m_runController->running()
					|| m_runController->worker() != m_trailingRenderWorker || m_runController->stopRequested()
					|| m_runController->state() != RunController::RunState::Running)
					return;
				renderSnapshot(false);
				m_lastRenderedSnapshot = m_snapshot;
				m_lastRenderMs = QDateTime::currentMSecsSinceEpoch();
				if (const auto snapshotDrawn = mainWindowTestHooks().snapshotDrawn)
					snapshotDrawn(*this);
			});
		}
		m_trailingRenderWorker = m_runController->worker();
		if (!m_trailingRenderTimer->isActive())
			m_trailingRenderTimer->start(static_cast<int>(kRenderIntervalMs - (now - m_lastRenderMs)));
	}

	if (PlaybackProfiler::enabled() && !m_playbackProfileViewApplied
		&& !PlaybackProfiler::instance().measuring()
		&& !PlaybackProfiler::instance().frozen()) {
		TrainItemGroup* selected = nullptr;
		for (TrainItemGroup* train : m_presenter->runTrains())
			if (train && train->isVisible() && (!selected || train->index < selected->index))
				selected = train;
		if (selected) {
			m_playbackProfileViewApplied = true;
			setFollowTrain(-1);
			networkView->fitToTopology();
			if (qEnvironmentVariable("QEGTRAIN_PLAYBACK_PROFILE_VIEW") == QLatin1String("dense")) {
				networkView->centerOn(selected->sceneBoundingRect().center());
				networkView->zoomBy(3.0);
			}
			PlaybackProfiler::instance().arm(timestep);
			networkView->viewport()->update();
		}
	}
}

void MainWindow::seekReplay(int requestedTime) {
	showReplaySecond(requestedTime, 0);
}

// Shows the second of the replay. With a glide of 0 every train is placed at once, as a seek does; a step of Play passes
// the interval to the next step, over which the trains that run glide to their new places.
void MainWindow::showReplaySecond(int requestedTime, int glideMs) {
	if (m_completedReplay.empty() || m_runController->running()) return;
	m_replayRequestedTime = qBound(m_completedReplay.firstTime(), requestedTime, m_completedReplay.lastTime());
	const auto frame = m_completedReplay.at(m_replayRequestedTime);
	if (!frame) return;
	m_replayActive = true;
	// Passenger journey inspection is not historical. Retain train, station and
	// signal selection; the shared renderer refreshes their frame-derived values.
	m_presenter->removePaxInfoIcon();
	m_presenter->clearSelectedPassengerIcon();
	if (glideMs <= 0) m_presenter->stopTrainAnimations();
	m_snapshot = frame;
	{
		const QSignalBlocker blocker(m_replaySlider);
		m_replaySlider->setValue(m_replayRequestedTime);
	}
	writeReplayText(frame->timestep);
	// Only this render glides, so that no other render inherits the value.
	m_presenter->setReplayGlideMs(glideMs);
	renderSnapshot(true);
	m_presenter->setReplayGlideMs(0);
	TrainItemGroup* selectedTrain = m_presenter->selectedTrain();
	if (selectedTrain && !replayTrainHasPosition(selectedTrain->index))
		m_presenter->removeTrainPaxInfoIcon();
	else if (selectedTrain && !m_presenter->hasTrainPaxInfo() && passengerGui()
		&& m_presenter->passengerLayerVisible())
		m_presenter->paintTrainPassengerInfo(selectedTrain);
	updateViewportOverlays();
}

void MainWindow::renderSnapshot(bool historical) {
	if (!m_snapshot) return;
	m_presenter->apply(*m_snapshot, historical ? NetworkPresenter::Playback::Replay : NetworkPresenter::Playback::Live);
	if ((m_passengerMonitor->dock()->isVisible() || m_passengerMonitor->following()) && !m_passengerMonitorTimer->isActive())
		m_passengerMonitorTimer->start();

	if (const auto frameRendered = mainWindowTestHooks().frameRendered)
		frameRendered(*this, historical);
}

// Throttled delivery can skip the whole visible lifetime of a train.
void MainWindow::trainWillUpdate(int trainIndex) {
	if (m_followTrainIndex != trainIndex)
		return;
	const FollowAvailability following = followAvailabilityOf(trainIndex);
	if (following.switchOff) {
		setFollowTrain(-1);
		statusBar()->showMessage(QString::fromStdString(following.statusClause), 5000);
	}
}

bool MainWindow::trainPlaced(int trainIndex, const QPointF& center) {
	if (m_followTrainIndex != trainIndex)
		return false;
	const FollowAvailability following = followAvailabilityOf(trainIndex);
	if (!following.canAct) {
		m_followCamera->stop();
		return false;
	}
	m_followCamera->follow(center, !following.glide);
	return true;
}

// The view moves with each step of the motion of the followed train, in the same frame as the train.
void MainWindow::trainMoved(int trainIndex, const QPointF& center) {
	if (m_followTrainIndex == trainIndex && m_followCamera->hasTarget())
		m_followCamera->follow(center, false);
}

void MainWindow::trainHidden(int trainIndex) {
	if (m_followTrainIndex == trainIndex)
		m_followCamera->stop();
}

bool MainWindow::trainAdded(int trainIndex, bool firstLiveTrain) {
	TrainItemGroup* newTrain = resolveTrainItem(trainIndex);
	if (firstLiveTrain && newTrain && newTrain->isVisible() && !networkView->atFit())
		centerSceneItem(newTrain);
	if (m_followTrainIndex != trainIndex)
		return false;
	cutToFollowedTrain(followAvailabilityOf(trainIndex));
	return true;
}

// A head keeps its tooltip with its aspect, and its ring follows when the end of a failure hides it, so only the inspector
// needs telling.
void MainWindow::signalsApplied() {
	m_inspector->refreshInspectedSignal();
}

void MainWindow::clearTrackStates() {
	m_presenter->clearOperationalTrackStates();
	m_inspector->refreshInspectedTrack();
}

void MainWindow::trainsApplied(bool anyAdded, bool cameraMoved) {
	m_inspector->refreshTrainHold();
	m_inspector->refreshInspectedTrack();
	if (anyAdded)
		updateNetworkLegend();
	// A move of the camera does not refresh the overlays. A pan changes neither the overlays nor their names, which
	// are placed in the scene and ranked without the position of the view, so they are refreshed only when the
	// station nearest the followed train changes.
	if (cameraMoved && followedStationChanged())
		updateViewportOverlays();
	updateFollowAvailability();
}

void MainWindow::legendChanged() {
	updateNetworkLegend();
}

// The station nearest the followed train as it is drawn now, which updateViewportOverlays() marks as its station, or
// null while no train is followed.
const StationOverlayItem* MainWindow::followedStation() const {
	const TrainItemGroup* train = m_followAction && m_followAction->isChecked() && m_followTrainIndex >= 0
			&& followAvailabilityOf(m_followTrainIndex).canAct
		? resolveTrainItem(m_followTrainIndex)
		: nullptr;
	if (!train)
		return nullptr;
	const QPointF followedCenter = train->sceneBoundingRect().center();
	const StationOverlayItem* nearest = nullptr;
	qreal nearestDistance = std::numeric_limits<qreal>::max();
	for (const StationOverlayItem* overlay : m_presenter->stationOverlays()) {
		if (!overlay)
			continue;
		const QPointF delta = overlay->stableAnchor() - followedCenter;
		const qreal distance = QPointF::dotProduct(delta, delta);
		if (!nearest || distance < nearestDistance
			|| (distance == nearestDistance && overlay->stationName() < nearest->stationName())) {
			nearest = overlay;
			nearestDistance = distance;
		}
	}
	return nearest;
}

// Whether the stations that updateViewportOverlays() marks as the station of the followed train are not the station
// nearest the train as it is drawn now.
bool MainWindow::followedStationChanged() const {
	const StationOverlayItem* nearest = followedStation();
	const QList<StationOverlayItem*>& overlays = m_presenter->stationOverlays();
	return std::any_of(overlays.cbegin(), overlays.cend(),
		[nearest](const StationOverlayItem* overlay) { return overlay && overlay->isFollowed() != (overlay == nearest); });
}

// --- Zoom controls ---
void MainWindow::zoomIn() {
	if (!networkView)
		return;
	// From Fit the view moves to the track nearest the middle of the network; after a pan it keeps its centre.
	const bool fromFit = networkView->zoomRatio() <= 1.0 + 1e-6;
	if (networkView->zoomBy(1.15)) {
		if (const NetworkPresenter::PreviewFit fit = m_presenter->previewFit(); fromFit && !fit.bounds.isEmpty())
			networkView->centerOn(fit.zoomFocus);
		m_followCamera->settle();
	}
}

void MainWindow::zoomOut() {
	if (networkView && networkView->zoomBy(1.0 / 1.15))
		m_followCamera->settle();
}

void MainWindow::fitToView() {
	fitView();
}

// Centre the network view on the train selected in a diagram, when it is present.
void MainWindow::focusTrainInScene(const QString& trainId) {
	const std::string id = trainId.toStdString();
	for (TrainItemGroup* item : m_presenter->runTrains()) {
		if (item && item->trainDescription == id) {
			networkView->centerOn(item->sceneBoundingRect().center());
			statusBar()->showMessage(QString("Selected train %1 in the network view").arg(trainId), 5000);
			return;
		}
	}
	statusBar()->showMessage(
		QString("Train %1 is not shown in the current network view").arg(trainId), 5000);
}

void MainWindow::updateNetworkLegend() {
	if (!m_networkLegendWidget)
		return;
	NetworkLegendContent content;
	// Runtime retains preview fit bounds, and a discarded run may still have
	// Failed status while the authoring preview is displayed.
	const bool preview = m_showingTrackPreview;
	content.hasTracks = simulation.run().infra.numTrackLines > 0 || !m_document->model().tracks.empty();
	content.showOperationalTrackStates = !preview;
	content.hasClosedTrack = m_presenter->hasTrackOverlay(TrackOverlayStyle::TrackClosure);
	content.hasSpeedRestriction = m_presenter->hasTrackOverlay(TrackOverlayStyle::SpeedRestriction);
	content.hasSelectedTrack = preview && m_presenter->previewHasSelectedTrack();
	content.hasSelectedItem = preview && !content.hasSelectedTrack && m_presenter->selectionMark() && m_presenter->selectionMarkShown();
	for (const TrainItemGroup* train : m_presenter->runTrains()) {
		if (train)
			content.trains << NetworkLegendTrain{train->fillColor, train->outlineColor,
				QString::fromStdString(train->serviceId)};
	}
	for (const StationOverlayItem* station : m_presenter->stationOverlays()) {
		if (station)
			content.stationVisuals << station->visual();
	}
	const NetworkPresenter::SignalMarks signalMarks = m_presenter->signalMarks();
	content.hasSignals = signalMarks.heads;
	content.hasMarkerBoards = signalMarks.markerBoards;
	content.hasFailedSignals = signalMarks.failures;
	content.hasPassengers = !preview && passengerGui() && m_presenter->passengerLayerVisible() && m_document->model().hasPassengers();
	m_networkLegendWidget->setCaseContent(content);
}

bool MainWindow::isTrainOverlayPromoted(int trainIndex) const {
	return trainIndex == m_inspector->selectedTrainIndex()
		|| (m_followAction && m_followAction->isChecked() && m_followTrainIndex == trainIndex);
}

void MainWindow::updateViewportOverlays() {
	if (!networkView)
		return;
	m_presenter->updateViewOverlays(
		[this](const StationOverlayItem* overlay) { return m_inspector->selectsStationOverlay(overlay); },
		followedStation());
	updateSignalCues();
	m_presenter->updateTrainBadges();
}

void MainWindow::updateSignalCues() {
	if (!networkView)
		return;
	m_presenter->updateSignalCues();
	m_inspector->refreshInspectedSignal();
}

void MainWindow::updateZoomStatus() {
	if (m_zoomStatusLabel && networkView)
		m_zoomStatusLabel->setText(QStringLiteral("Zoom: %1").arg(networkView->zoomLabel()));
}
