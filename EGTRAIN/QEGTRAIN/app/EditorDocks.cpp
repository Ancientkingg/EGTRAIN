#include "app/EditorDocks.h"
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
#include "editors/ServiceConnectionPanel.h"
#include "editors/ServiceConnectionSettingsPanel.h"
#include "editors/ServicePanel.h"
#include "editors/TimetableGenerationPanel.h"
#include "editors/TimetableStopsPanel.h"
#include "editors/TimetableSwitchPanel.h"
#include "editors/TimetableVariantPanel.h"
#include "editors/TrafficManagementPanel.h"
#include "editors/TrainUnitPanel.h"
#include "editors/TrainUnitSourceLinker.h"
#include "editors/TransferConnectionPanel.h"
#include "editors/VirtualCouplingPanel.h"
#include "editors/infrastructure/BlockRouteFacets.h"
#include "editors/infrastructure/SignalFacets.h"
#include "editors/infrastructure/StationFacets.h"
#include "editors/infrastructure/TopologyFacets.h"
#include "app/MainWindowSupport.h"
#include "app/MainWindowTestHooks.h"
#include "app/SceneSession.h"
#include "app/UpdateTelemetryController.h"
#include "diagrams/DiagramWindow.h"
#include "scene/SceneReferences.h"
#include "simulation/RollingStock.h"
#include "telemetry/TelemetryOperation.h"
#include "widgets/EditorLayout.h"
#include "widgets/FocusWheel.h"
#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QKeySequence>
#include <QLabel>
#include <QMainWindow>
#include <QScreen>
#include <QShortcut>
#include <QSizePolicy>
#include <QStatusBar>
#include <QStringList>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace {

// A dock floated with its button or a double click opens inside the screen area, as wide and high as its content asks where
// the screen allows. A dock that the mouse drags out keeps the place where the user drops it.
void fitFloatingDock(QDockWidget* dock, bool floating) {
	if (!floating)
		return;
	if (QGuiApplication::mouseButtons() != Qt::NoButton) {
		// A double click floats the dock while the button is still down, and a drag moves the mouse before the button is released.
		auto* release = new QTimer(dock);
		QObject::connect(release, &QTimer::timeout, dock, [dock, release, start = QCursor::pos()]() {
			if (QGuiApplication::mouseButtons() != Qt::NoButton)
				return;
			release->deleteLater();
			if (dock->isFloating() && (QCursor::pos() - start).manhattanLength() < QApplication::startDragDistance())
				fitFloatingDock(dock, true);
		});
		release->start(50);
		return;
	}
	const QRect available = dock->screen()->availableGeometry();
	const QSize frame = dock->frameGeometry().size() - dock->size();
	dock->resize(dock->size().expandedTo(dock->sizeHint()).boundedTo(available.size() - frame));
	const QRect outer = dock->frameGeometry();
	dock->move(std::clamp(outer.left(), available.left(), available.right() - outer.width() + 1),
		std::clamp(outer.top(), available.top(), available.bottom() - outer.height() + 1));
}

/// The tab Signalling System of the Signalling dock. A tab widget is as high as its highest tab, so while the tab Routes is
/// in front this tab asks for no height: the routes then keep the height that they need, with their buttons in view.
class SignallingSystemTab : public QWidget {
public:
	using QWidget::QWidget;

	/// The height of the tab at the given width, or none while another tab is in front.
	int heightForWidth(int width) const override { return isHidden() ? -1 : QWidget::heightForWidth(width); }

	/// The least size of the tab, with no height while another tab is in front.
	QSize minimumSizeHint() const override {
		QSize least = QWidget::minimumSizeHint();
		if (isHidden())
			least.setHeight(0);
		return least;
	}
};

} // namespace

EditorDocks::EditorDocks(QMainWindow* window, Host& host) : m_window(window), m_host(host) {}

void EditorDocks::build(SceneDocument* document, UserPrompts* prompts, RunSelection& runSelection, SceneSession* session) {
	m_document = document;
	m_session = session;
	// The editors on the right keep the full height of the window: Run Results and the other docks below the network end where
	// the editors start, so that a short window still shows several rows of fields.
	m_window->setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
	m_caseSettingsDock = new QDockWidget("Case Settings", m_window);
	m_caseSettingsDock->setObjectName("caseSettingsDock");
	m_caseSettingsDock->setProperty("manualSection", QStringLiteral("case-settings"));
	m_caseSettingsPanel = new CaseSettingsPanel(m_caseSettingsDock);
	m_caseSettingsDock->setWidget(m_caseSettingsPanel);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_caseSettingsDock);
	m_caseSettingsDock->hide();
	m_host.registerEditorDock(m_caseSettingsDock);
	m_caseSettingsPanel->setDocument(m_document);
	const auto overridden = [](bool given, double value) { return given ? std::optional<double>(value) : std::nullopt; };
	m_caseSettingsPanel->setCommandLineOverrides(overridden(initial_variables.durationOverride, initial_variables.times));
	m_caseSettingsDock->setEnabled(false);
	QObject::connect(m_document, &SceneDocument::replaced, m_caseSettingsDock, [this] { m_caseSettingsDock->setEnabled(true); });
	QObject::connect(m_caseSettingsPanel, &CaseSettingsPanel::baseTimeChanged, m_window,
		[this](const QString& baseTime) { m_host.setStartOffset(baseTimeToSeconds(baseTime.toStdString())); });
	QObject::connect(m_caseSettingsPanel, &CaseSettingsPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });

	// An infrastructure panel takes the facets of the kinds that it offers, and the selection of the marking panel is marked
	// on the track preview.
	const auto setUpInfrastructurePanel = [this, prompts](InfrastructurePanel* panel) {
		panel->setPrompts(prompts);
		for (const auto makeFacets : {makeTopologyFacets, makeBlockRouteFacets, makeStationFacets, makeSignalFacets})
			for (std::unique_ptr<InfrastructureFacet>& facet : makeFacets())
				panel->setFacet(std::move(facet));
		panel->setDocument(m_document);
		QObject::connect(panel, &InfrastructurePanel::selectionChanged, m_window, [this, panel] {
			if (panel == m_markingInfrastructurePanel)
				m_host.infrastructureSelectionChanged();
		});
		QObject::connect(panel, &InfrastructurePanel::editedInPlace, m_window, [this] { m_host.updateInfrastructureMark(); });
		QObject::connect(panel, &InfrastructurePanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	};

	// Infrastructure editor: one small facet selector and a table keep all canonical infrastructure fields visible without
	// introducing a second model. The signalling areas and the routes have the Signalling dock.
	m_infrastructureDock = new QDockWidget("Infrastructure", m_window);
	m_infrastructureDock->setObjectName("infrastructureDock");
	m_infrastructureDock->setProperty("manualSection", QStringLiteral("infrastructure-editor"));
	QStringList infrastructureKinds = InfrastructurePanel::facetKeys();
	infrastructureKinds.removeAll(QStringLiteral("signalling_areas"));
	infrastructureKinds.removeAll(QStringLiteral("routes"));
	m_infrastructurePanel = new InfrastructurePanel(infrastructureKinds, m_infrastructureDock);
	m_markingInfrastructurePanel = m_infrastructurePanel;
	m_infrastructureDock->setWidget(m_infrastructurePanel);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_infrastructureDock);
	m_infrastructureDock->hide();
	// Qt sends no visibilityChanged for a dock that is hidden before it was ever shown.
	infrastructurePanelShown(m_infrastructurePanel, false);
	// The editor docks share one group of tabs, so each open editor has the full height of the side instead of a share of it.
	m_window->tabifyDockWidget(m_caseSettingsDock, m_infrastructureDock);
	m_host.registerEditorDock(m_infrastructureDock);
	setUpInfrastructurePanel(m_infrastructurePanel);
	// The signal also comes when the tab of the dock comes to the front of its group or goes behind another one.
	QObject::connect(m_infrastructureDock, &QDockWidget::visibilityChanged, m_window,
		[this](bool visible) { infrastructurePanelShown(m_infrastructurePanel, visible); });

	m_trainUnitDock = new QDockWidget("Rolling Stock Units", m_window);
	m_trainUnitDock->setObjectName("trainUnitDock");
	m_trainUnitPanel = new TrainUnitPanel(m_trainUnitDock);
	m_trainUnitDock->setWidget(m_trainUnitPanel);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_trainUnitDock);
	m_window->tabifyDockWidget(m_infrastructureDock, m_trainUnitDock);
	m_host.registerEditorDock(m_trainUnitDock);
	m_trainUnitPanel->setPrompts(prompts);
	m_trainUnitSourceLinker = new TrainUnitSourceLinker(m_window);
	m_trainUnitSourceLinker->setDialogParent(m_window);
	m_trainUnitSourceLinker->setDocument(m_document);
	m_trainUnitSourceLinker->setResultsShown([this] { return m_host.hasRunResults(); });
	QObject::connect(m_trainUnitSourceLinker, &TrainUnitSourceLinker::statusChanged, m_window,
		[this] { m_host.updateTrainUnitSourceStatus(); });
	// A changed file is taken without a user action, so a field that is being typed in another panel keeps its text, also
	// an open cell of the infrastructure table. The comparison with the file reads only the units.
	QObject::connect(m_trainUnitSourceLinker, &TrainUnitSourceLinker::commitPendingEditsRequested, m_trainUnitPanel,
		&TrainUnitPanel::commitPendingEditors);
	// The question about a changed file takes the focus, which would take the text of the focused field. The window does
	// not validate the edits that its own commit makes, so the scene is validated here when that text changed it.
	QObject::connect(m_trainUnitSourceLinker, &TrainUnitSourceLinker::commitAllPendingEditsRequested, m_window, [this] {
		const quint64 revision = m_document->revision();
		m_host.commitPendingEditorValues();
		if (m_document->revision() != revision)
			m_host.refreshValidationPanel();
	});
	QObject::connect(m_trainUnitSourceLinker, &TrainUnitSourceLinker::statusMessage, m_window,
		[this](const QString& message, int milliseconds) { m_window->statusBar()->showMessage(message, milliseconds); });
	QObject::connect(m_trainUnitSourceLinker, &TrainUnitSourceLinker::linksCleared, m_window, [this] {
		for (DiagramWindow* window : m_window->findChildren<DiagramWindow*>()) {
			if (window && !window->rollingStockSubject().isEmpty())
				window->close();
		}
	});
	QObject::connect(m_trainUnitSourceLinker, &TrainUnitSourceLinker::reloaded, m_window,
		[this](const QStringList& tractionUnitIds) {
			m_trainUnitPanel->refresh();
			m_host.commitScenarioAndPassengerEditsAndValidate();
			for (const QString& unitId : tractionUnitIds)
				m_host.refreshInputTractionDiagrams(unitId.toStdString());
		});
	QObject::connect(m_trainUnitPanel, &TrainUnitPanel::detailsShown, m_window, [this] { m_host.updateTrainUnitSourceStatus(); });
	QObject::connect(m_trainUnitPanel, &TrainUnitPanel::sourceLinkRequested, m_window, [this](bool traction) {
		m_host.commitPendingEditorValues();
		if (const SceneTrainUnit* unit = m_trainUnitPanel->selectedUnit())
			m_trainUnitSourceLinker->link(unit->id, traction);
	});
	QObject::connect(m_trainUnitPanel, &TrainUnitPanel::sourceUnlinkRequested, m_window, [this](bool traction) {
		if (const SceneTrainUnit* unit = m_trainUnitPanel->selectedUnit())
			m_trainUnitSourceLinker->unlink(unit->id, traction);
	});
	QObject::connect(m_trainUnitPanel, &TrainUnitPanel::sourceRetryRequested, m_window, [this](bool traction) {
		if (const SceneTrainUnit* unit = m_trainUnitPanel->selectedUnit())
			m_trainUnitSourceLinker->retry(unit->id, traction);
	});
	QObject::connect(m_trainUnitPanel, &TrainUnitPanel::unitRenamed, m_window,
		[this](const QString& oldId, const QString& newId) {
			m_trainUnitSourceLinker->renameUnit(oldId.toStdString(), newId.toStdString());
			m_host.renameTractionDiagrams(oldId, newId);
		});
	QObject::connect(m_trainUnitPanel, &TrainUnitPanel::unitDeleted, m_window, [this](const QString& id) {
		m_trainUnitSourceLinker->forgetUnit(id.toStdString());
		m_host.refreshInputTractionDiagrams(id.toStdString());
	});
	QObject::connect(m_trainUnitPanel, &TrainUnitPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	const auto plotUnitTraction = [this](const QString& unitId) {
		if (const SceneTrainUnit* unit = sceneTrainUnitById(m_document->model(), unitId.toStdString()))
			m_host.plotTrainUnitTraction(*unit);
	};
	QObject::connect(m_trainUnitPanel, &TrainUnitPanel::tractionPlotRequested, m_window, plotUnitTraction);
	m_trainUnitPanel->setDocument(m_document);

	m_compositionDock = new QDockWidget("Compositions", m_window);
	m_compositionDock->setObjectName("compositionDock");
	m_compositionPanel = new CompositionPanel(m_compositionDock);
	m_compositionDock->setWidget(m_compositionPanel);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_compositionDock);
	m_compositionDock->hide();
	m_window->tabifyDockWidget(m_trainUnitDock, m_compositionDock);
	m_host.registerEditorDock(m_compositionDock);
	m_compositionPanel->setPrompts(prompts);
	m_compositionPanel->setDocument(m_document);
	QObject::connect(m_compositionPanel, &CompositionPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	QObject::connect(m_compositionPanel, &CompositionPanel::tractionPlotRequested, m_window, plotUnitTraction);

	// The signalling of the network. The tab Signalling System has the system of the whole network, the signalling areas
	// and the settings of levels 3 and 4, and the tab Routes the routes. The areas and the routes are kinds of the
	// infrastructure, each listed by an infrastructure panel that offers that kind only.
	m_signallingDock = new QDockWidget("Signalling", m_window);
	m_signallingDock->setObjectName("signallingDock");
	m_signallingDock->setProperty("manualSection", QStringLiteral("signalling-editor"));
	m_signallingTabs = new QTabWidget(m_signallingDock);
	m_signallingTabs->setObjectName("signallingEditorTabs");
	auto* systemTab = new SignallingSystemTab(m_signallingTabs);
	systemTab->setObjectName("signallingSystemTab");
	auto* systemLayout = new QVBoxLayout(systemTab);
	m_networkSignallingPanel = new NetworkSignallingPanel(systemTab);
	systemLayout->addWidget(m_networkSignallingPanel);
	m_signallingAreasPanel = new InfrastructurePanel({QStringLiteral("signalling_areas")}, systemTab);
	m_signallingAreasPanel->setObjectName("signallingAreasPanel");
	systemLayout->addWidget(m_signallingAreasPanel, 1);
	m_virtualCouplingPanel = new VirtualCouplingPanel(systemTab);
	systemLayout->addWidget(m_virtualCouplingPanel);
	m_signallingTabs->addTab(systemTab, "Signalling System");
	m_routesPanel = new InfrastructurePanel({QStringLiteral("routes")}, m_signallingTabs);
	m_routesPanel->setObjectName("routesPanel");
	m_signallingTabs->addTab(m_routesPanel, "Routes");
	m_signallingTabs->setMinimumSize(0, 0);
	m_signallingDock->setWidget(m_signallingTabs);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_signallingDock);
	m_signallingDock->hide();
	m_window->tabifyDockWidget(m_compositionDock, m_signallingDock);
	m_host.registerEditorDock(m_signallingDock);
	m_networkSignallingPanel->setPrompts(prompts);
	m_networkSignallingPanel->setRunSelection(&runSelection);
	m_networkSignallingPanel->setDocument(m_document);
	setUpInfrastructurePanel(m_signallingAreasPanel);
	setUpInfrastructurePanel(m_routesPanel);
	m_virtualCouplingPanel->setDocument(m_document);
	for (SceneEditorPanel* panel : std::initializer_list<SceneEditorPanel*>{m_networkSignallingPanel, m_virtualCouplingPanel})
		QObject::connect(panel, &SceneEditorPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	// The panel of the tab in front of the dock is in view while the dock is.
	QObject::connect(m_signallingDock, &QDockWidget::visibilityChanged, m_window, [this](bool visible) {
		m_signallingDockShown = visible;
		infrastructurePanelShown(currentSignallingPanel(), visible);
	});
	QObject::connect(m_signallingTabs, &QTabWidget::currentChanged, m_window, [this] {
		if (!m_signallingDockShown)
			return;
		InfrastructurePanel* current = currentSignallingPanel();
		infrastructurePanelShown(current, true);
		infrastructurePanelShown(current == m_routesPanel ? m_signallingAreasPanel : m_routesPanel, false);
	});

	// service editor: dockable panel for the service-level fields, with the timetable (stops)
	// of the selected service below them, and a tab with the rolling stock connections between
	// the services under the least connection times of the case. Tabbed alongside Compositions.
	m_serviceDock = new QDockWidget("Services", m_window);
	m_serviceDock->setObjectName("serviceDock");
	m_serviceDock->setProperty("manualSection", QStringLiteral("services-editor"));
	QTabWidget* serviceEditorTabs = new QTabWidget(m_serviceDock);
	serviceEditorTabs->setObjectName("serviceEditorTabs");
	m_servicePanel = new ServicePanel(serviceEditorTabs);

	m_timetableStopsPanel = new TimetableStopsPanel(m_servicePanel);
	m_timetableStopsPanel->setProperty("manualSection", QStringLiteral("timetable-editor"));
	m_servicePanel->setTimetableWidget(m_timetableStopsPanel);
	serviceEditorTabs->addTab(m_servicePanel, "Services");
	// The timetable variants of the case, in a tab of their own after the services.
	m_timetableVariantPanel = new TimetableVariantPanel(serviceEditorTabs);
	serviceEditorTabs->addTab(m_timetableVariantPanel, "Timetable variants");
	m_serviceConnectionPanel = new ServiceConnectionPanel(serviceEditorTabs);
	m_serviceConnectionSettingsPanel = new ServiceConnectionSettingsPanel(m_serviceConnectionPanel);
	m_serviceConnectionPanel->setSettingsWidget(m_serviceConnectionSettingsPanel);
	serviceEditorTabs->addTab(m_serviceConnectionPanel, "Rolling stock connections");
	m_transferConnectionPanel = new TransferConnectionPanel(serviceEditorTabs);
	serviceEditorTabs->addTab(m_transferConnectionPanel, "Transfer connections");
	serviceEditorTabs->setMinimumSize(0, 0);

	m_serviceDock->setWidget(serviceEditorTabs);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_serviceDock);
	m_serviceDock->hide();
	m_window->tabifyDockWidget(m_signallingDock, m_serviceDock);
	m_host.registerEditorDock(m_serviceDock);

	// The case values that the planning of a timetable and the control of the traffic use, each in a dock of its own.
	m_timetableGenerationDock = new QDockWidget("Timetable Generation", m_window);
	m_timetableGenerationDock->setObjectName("timetableGenerationDock");
	m_timetableGenerationDock->setProperty("manualSection", QStringLiteral("timetable-generation"));
	m_timetableGenerationPanel = new TimetableGenerationPanel(m_timetableGenerationDock);
	m_timetableGenerationDock->setWidget(m_timetableGenerationPanel);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_timetableGenerationDock);
	m_timetableGenerationDock->hide();
	m_window->tabifyDockWidget(m_serviceDock, m_timetableGenerationDock);
	m_host.registerEditorDock(m_timetableGenerationDock);
	m_timetableGenerationPanel->setCommandLineOverrides(overridden(initial_variables.bufferTimeOverride, initial_variables.bufferTime),
		overridden(initial_variables.recoveryTimeOverride, initial_variables.recoveryTimePercentage));
	m_timetableGenerationPanel->setDocument(m_document);
	QObject::connect(m_timetableGenerationPanel, &TimetableGenerationPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });

	m_trafficManagementDock = new QDockWidget("Traffic Management", m_window);
	m_trafficManagementDock->setObjectName("trafficManagementDock");
	m_trafficManagementDock->setProperty("manualSection", QStringLiteral("traffic-management"));
	m_trafficManagementPanel = new TrafficManagementPanel(m_trafficManagementDock);
	m_trafficManagementDock->setWidget(m_trafficManagementPanel);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_trafficManagementDock);
	m_trafficManagementDock->hide();
	m_window->tabifyDockWidget(m_timetableGenerationDock, m_trafficManagementDock);
	m_host.registerEditorDock(m_trafficManagementDock);
	m_trafficManagementPanel->setDocument(m_document);
	QObject::connect(m_trafficManagementPanel, &TrafficManagementPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });

	// scenario library and incident editor. each
	// incident has a type (signal_failure or train_breakdown) and a target whose
	// valid choices depend on that type, analogous to a stop's platform choices
	// depending on the selected station.
	m_incidentDock = new QDockWidget("Scenarios", m_window);
	m_incidentDock->setObjectName("incidentDock");
	m_incidentDock->setProperty("manualSection", QStringLiteral("scenarios-editor"));
	QWidget* incidentWidget = new QWidget(m_incidentDock);
	QVBoxLayout* incidentLayout = new QVBoxLayout(incidentWidget);

	m_scenarioPanel = new ScenarioPanel(incidentWidget);

	// The header names the scenario whose entries the tabs show, also while the scenario list is on another tab. It stays on
	// one line, and a name wider than the dock is cut at the edge; the tooltip has all of it.
	QLabel* scenarioHeaderLabel = new QLabel(incidentWidget);
	scenarioHeaderLabel->setObjectName("scenarioHeaderLabel");
	scenarioHeaderLabel->setTextFormat(Qt::PlainText);
	scenarioHeaderLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	QFont scenarioHeaderFont = scenarioHeaderLabel->font();
	scenarioHeaderFont.setBold(true);
	scenarioHeaderLabel->setFont(scenarioHeaderFont);
	incidentLayout->addWidget(scenarioHeaderLabel, 0);

	QTabWidget* scenarioEditorTabs = new QTabWidget(incidentWidget);
	scenarioEditorTabs->setObjectName("scenarioEditorTabs");
	scenarioEditorTabs->addTab(m_scenarioPanel, "Scenario");

	m_incidentPanel = new IncidentPanel(scenarioEditorTabs);
	scenarioEditorTabs->addTab(m_incidentPanel, "Incidents");

	m_entranceDelayPanel = new EntranceDelayPanel(scenarioEditorTabs);
	scenarioEditorTabs->addTab(m_entranceDelayPanel, "Entrance delays");

	m_measurePanel = new MeasurePanel(scenarioEditorTabs);
	scenarioEditorTabs->addTab(m_measurePanel, "Measures");

	// A tab widget is as high as its highest tab, and the switches with their transitions need more height than the other tabs.
	// Their tab scrolls on its own, so that the dock keeps the height of the other tabs.
	auto* timetableSwitchScroll = new EditorLayout::VerticalScrollArea(scenarioEditorTabs);
	timetableSwitchScroll->setObjectName("timetableSwitchScroll");
	// Tab reaches the fields inside, and the area scrolls to show them.
	timetableSwitchScroll->setFocusPolicy(Qt::NoFocus);
	m_timetableSwitchPanel = new TimetableSwitchPanel(timetableSwitchScroll);
	timetableSwitchScroll->setWidget(m_timetableSwitchPanel);
	scenarioEditorTabs->addTab(timetableSwitchScroll, "Timetable switches");
	scenarioEditorTabs->setMinimumSize(0, 0);
	incidentLayout->addWidget(scenarioEditorTabs, 1);

	m_incidentDock->setWidget(incidentWidget);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_incidentDock);
	m_incidentDock->hide();
	m_trainUnitDock->hide();
	m_window->tabifyDockWidget(m_trafficManagementDock, m_incidentDock);
	m_host.registerEditorDock(m_incidentDock);

	m_scenarioPanel->setPrompts(prompts);
	m_scenarioPanel->setRunSelection(&runSelection);
	m_scenarioPanel->setDiagnostics(&m_session->diagnostics());
	m_scenarioPanel->setAdvancedDetails([this] { return m_host.advancedDetailsEnabled(); });
	m_scenarioPanel->setExportObserver([this] {
		const auto operation = m_host.captureTelemetryOperation();
		return [operation](const std::vector<SceneDiagnostic>& diagnostics) {
			operation.failure(telemetry::Operation::Export, telemetryDiagnosticError(diagnostics));
		};
	});
	m_scenarioPanel->setDocument(m_document);
	const auto showScenarioHeader = [scenarioHeaderLabel](const QString& text) {
		scenarioHeaderLabel->setText(text);
		scenarioHeaderLabel->setToolTip(text);
	};
	showScenarioHeader(m_scenarioPanel->headerText());
	QObject::connect(m_scenarioPanel, &ScenarioPanel::headerTextChanged, scenarioHeaderLabel, showScenarioHeader);
	QObject::connect(m_scenarioPanel, &ScenarioPanel::scenarioSelected, m_window, [this] {
		m_host.invalidateRunResults();
		m_host.updatePreviewSignallingLevel();
		m_host.refreshIncidentPanel();
		// The timetable switches of the scenario decide which occurrences of a timetable variant the run builds.
		m_servicePanel->refreshOccurrencePreview();
		m_networkSignallingPanel->updateScenarioNote();
	});
	QObject::connect(m_scenarioPanel, &ScenarioPanel::changed, m_window, [this] {
		m_host.refreshValidationPanel();
		m_host.updatePreviewSignallingLevel();
	});
	m_incidentPanel->setPrompts(prompts);
	m_incidentPanel->setRunSelection(&runSelection);
	m_incidentPanel->setOccurrenceDuration([this] { return m_host.serviceOccurrenceDuration(); });
	m_incidentPanel->setDocument(m_document);
	QObject::connect(m_incidentPanel, &IncidentPanel::changed, m_window, [this] {
		m_host.refreshValidationPanel();
		m_host.incidentClosureSelectionChanged();
	});
	QObject::connect(m_incidentPanel, &IncidentPanel::selectionChanged, m_window,
		[this] { m_host.incidentClosureSelectionChanged(); });
	m_endTargetPickShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), m_window);
	m_endTargetPickShortcut->setContext(Qt::WindowShortcut);
	m_endTargetPickShortcut->setEnabled(false);
	QObject::connect(m_endTargetPickShortcut, &QShortcut::activated, m_incidentPanel, &IncidentPanel::endTargetPick);
	// A dock behind another tab of its group stays shown, so the panel does not see it go.
	QObject::connect(m_incidentDock, &QDockWidget::visibilityChanged, m_window, [this](bool visible) {
		if (!visible)
			m_incidentPanel->endTargetPick();
		m_host.incidentDockShown(visible);
	});
	m_entranceDelayPanel->setPrompts(prompts);
	m_entranceDelayPanel->setRunSelection(&runSelection);
	m_entranceDelayPanel->setOccurrenceDuration([this] { return m_host.serviceOccurrenceDuration(); });
	m_entranceDelayPanel->setDocument(m_document);
	QObject::connect(m_entranceDelayPanel, &EntranceDelayPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	m_measurePanel->setPrompts(prompts);
	m_measurePanel->setRunSelection(&runSelection);
	m_measurePanel->setOccurrenceDuration([this] { return m_host.serviceOccurrenceDuration(); });
	m_measurePanel->setDocument(m_document);
	QObject::connect(m_measurePanel, &MeasurePanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	m_timetableSwitchPanel->setPrompts(prompts);
	m_timetableSwitchPanel->setRunSelection(&runSelection);
	m_timetableSwitchPanel->setOccurrenceDuration([this] { return m_host.serviceOccurrenceDuration(); });
	m_timetableSwitchPanel->setDocument(m_document);
	QObject::connect(m_timetableSwitchPanel, &TimetableSwitchPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });

	// Passenger authoring: a deliberately direct list/detail editor over the
	// canonical SceneModel.  Journeys and legs remain nested under the selected
	// passenger; no second tree model or transient copy is needed.
	m_passengerDock = new QDockWidget("Passengers", m_window);
	m_passengerDock->setObjectName("passengerDock");
	m_passengerDock->setProperty("manualSection", QStringLiteral("passengers-editor"));
	m_passengerSettingsPanel = new PassengerSettingsPanel(m_passengerDock);
	m_passengerPanel = new PassengerPanel(m_passengerDock);
	// The origin-destination demand and the passenger models belong to the case, not to a passenger, so they are panels
	// beside the passenger editor. A tab widget holds them, and the scroll area below wraps the tab widget like any other dock
	// content.
	m_demandPanel = new PassengerDemandPanel(m_passengerDock);
	m_dwellModelPanel = new DwellModelPanel(m_passengerDock);
	m_routeChoicePanel = new RouteChoicePanel(m_passengerDock);
	auto* passengerTabs = new QTabWidget(m_passengerDock);
	passengerTabs->setObjectName("passengerDockTabs");
	passengerTabs->addTab(m_passengerSettingsPanel, "General");
	passengerTabs->addTab(m_passengerPanel, "Passengers");
	passengerTabs->addTab(m_demandPanel, "Demand");
	passengerTabs->addTab(m_dwellModelPanel, "Dwell Time Model");
	passengerTabs->addTab(m_routeChoicePanel, "Route Choice Model");
	m_passengerDock->setWidget(passengerTabs);
	// A dock's viewport, rather than its form, limits the main window size.
	// Keep wide tables and enlarged-font controls reachable when space is tight.
	for (QDockWidget* dock : {m_caseSettingsDock, m_infrastructureDock, m_trainUnitDock, m_compositionDock, m_signallingDock,
			 m_serviceDock, m_timetableGenerationDock, m_trafficManagementDock, m_incidentDock, m_passengerDock}) {
		auto* content = dock->widget();
		auto* scroll = new EditorLayout::DockScrollArea(dock);
		scroll->setObjectName("editorContentScroll");
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		scroll->setMinimumSize(0, 0);
		scroll->setFocusPolicy(Qt::NoFocus);
		scroll->setWidget(content);
		dock->setWidget(scroll);
		// The wheel scrolls the dock over a field and changes the field only once it has focus.
		FocusWheel::watch(content);
		// Once any dock has been resized, Qt opens a dock at the width that its side of the window had last. An editor dock
		// that opens narrower than its size hint is widened to it, once the window has placed the dock.
		QObject::connect(dock->toggleViewAction(), &QAction::toggled, m_window, [window = m_window, dock]() {
			if (dock->isHidden() || dock->isFloating())
				return;
			dock->widget()->updateGeometry();
			if (dock->width() < dock->sizeHint().width())
				window->resizeDocks({dock}, {dock->sizeHint().width()}, Qt::Horizontal); }, Qt::QueuedConnection);
		QObject::connect(
			dock, &QDockWidget::topLevelChanged, m_window, [dock](bool floating) { fitFloatingDock(dock, floating); });
	}
	// A run disables the widget of a dock, which is its scroll area only after the loop above, so these docks wait for it.
	m_host.refreshInfrastructurePanel(false);
	m_timetableGenerationDock->widget()->setEnabled(false);
	m_trafficManagementDock->widget()->setEnabled(false);
	m_incidentDock->widget()->setEnabled(false);
	m_window->addDockWidget(Qt::RightDockWidgetArea, m_passengerDock);
	m_passengerDock->hide();
	m_window->tabifyDockWidget(m_serviceDock, m_passengerDock);
	m_host.registerEditorDock(m_passengerDock);

	m_passengerPanel->setPrompts(prompts);
	m_passengerPanel->setDiagnostics(&m_session->diagnostics());
	m_passengerPanel->setOccurrenceDuration([this] { return m_host.serviceOccurrenceDuration(); });
	m_passengerPanel->setImportFolderChooser([this]() -> QString {
		if (const auto& passengerSource = mainWindowTestHooks().passengerSource) {
			const QString sourcePath = passengerSource();
			if (!sourcePath.isEmpty())
				return sourcePath;
		}
		const QString startDir = m_session->sceneDir().isEmpty() ? QDir::homePath() : QFileInfo(m_session->sceneDir()).absolutePath();
		return QFileDialog::getExistingDirectory(m_window, "Select Legacy Passenger Folder", startDir);
	});
	m_passengerPanel->setDocument(m_document);
	m_demandPanel->setPrompts(prompts);
	m_demandPanel->setDiagnostics(&m_session->diagnostics());
	m_demandPanel->setOccurrenceDuration([this] { return m_host.serviceOccurrenceDuration(); });
	m_demandPanel->setCsvFileChooser([this](bool save, const QString& suggestedName) -> QString {
		// The folder of the scene, or the folder that holds a scene bundle.
		const QString& sceneDir = m_session->sceneDir();
		const QString startDir = sceneDir.isEmpty() ? QDir::homePath()
			: m_session->sceneIsBundle()			? QFileInfo(sceneDir).absolutePath()
													: sceneDir;
		const QString filter = "CSV files (*.csv);;All files (*)";
		return save ? QFileDialog::getSaveFileName(m_window, "Export Demand CSV", QDir(startDir).filePath(suggestedName), filter)
					: QFileDialog::getOpenFileName(m_window, "Import Demand CSV", startDir, filter);
	});
	m_demandPanel->setDocument(m_document);
	for (SceneEditorPanel* panel : std::initializer_list<SceneEditorPanel*>{m_passengerSettingsPanel, m_dwellModelPanel, m_routeChoicePanel}) {
		panel->setDocument(m_document);
		QObject::connect(panel, &SceneEditorPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	}
	m_passengerDock->widget()->setEnabled(false);
	QObject::connect(m_passengerPanel, &PassengerPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	QObject::connect(m_demandPanel, &PassengerDemandPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });

	m_servicePanel->setPrompts(prompts);
	m_timetableStopsPanel->setPrompts(prompts);
	m_servicePanel->setRunSelection(&runSelection);
	m_servicePanel->setOccurrenceDuration([this] { return m_host.serviceOccurrenceDuration(); });
	QObject::connect(m_servicePanel, &ServicePanel::selectedServiceChanged, m_timetableStopsPanel,
		&TimetableStopsPanel::setServiceId);
	QObject::connect(m_timetableStopsPanel, &TimetableStopsPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	// The window does not validate the edits that its own commit makes. When the text that it took changed the scene, the
	// scene is validated here, so that the validation is current also when the dialog is cancelled.
	QObject::connect(m_timetableStopsPanel, &TimetableStopsPanel::commitPendingEditsRequested, m_window, [this] {
		const quint64 revision = m_document->revision();
		m_host.commitPendingEditorValues();
		if (m_document->revision() != revision)
			m_host.refreshValidationPanel();
	});
	QObject::connect(m_servicePanel, &ServicePanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	m_servicePanel->setDocument(m_document);
	m_timetableVariantPanel->setPrompts(prompts);
	m_timetableVariantPanel->setDocument(m_document);
	QObject::connect(m_timetableVariantPanel, &TimetableVariantPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	m_timetableStopsPanel->setDocument(m_document);
	m_serviceConnectionPanel->setPrompts(prompts);
	m_serviceConnectionPanel->setDocument(m_document);
	QObject::connect(m_serviceConnectionPanel, &ServiceConnectionPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	m_serviceConnectionSettingsPanel->setDocument(m_document);
	QObject::connect(m_serviceConnectionSettingsPanel, &ServiceConnectionSettingsPanel::changed, m_window,
		[this] { m_host.refreshValidationPanel(); });
	m_transferConnectionPanel->setPrompts(prompts);
	m_transferConnectionPanel->setDocument(m_document);
	QObject::connect(m_transferConnectionPanel, &TransferConnectionPanel::changed, m_window, [this] { m_host.refreshValidationPanel(); });
	m_serviceDock->widget()->setEnabled(false);
	m_panels = {m_caseSettingsPanel, m_timetableGenerationPanel, m_trafficManagementPanel, m_trainUnitPanel, m_infrastructurePanel,
		m_networkSignallingPanel, m_signallingAreasPanel, m_virtualCouplingPanel, m_routesPanel, m_passengerSettingsPanel,
		m_passengerPanel, m_demandPanel, m_dwellModelPanel, m_routeChoicePanel, m_compositionPanel,
		m_servicePanel, m_timetableStopsPanel, m_timetableVariantPanel, m_serviceConnectionSettingsPanel, m_serviceConnectionPanel,
		m_transferConnectionPanel, m_scenarioPanel, m_incidentPanel, m_entranceDelayPanel, m_measurePanel, m_timetableSwitchPanel};
	for (SceneEditorPanel* panel : m_panels)
		QObject::connect(panel, &SceneEditorPanel::statusMessage, m_window,
			[this](const QString& text, int timeoutMs) { m_window->statusBar()->showMessage(text, timeoutMs); });
}

void EditorDocks::infrastructurePanelShown(InfrastructurePanel* panel, bool shown) {
	if (shown && panel != m_markingInfrastructurePanel) {
		// The mark of the panel before, on the canvas and in the line under its table, is hidden while the panel marks its
		// own row, so that the view stays.
		m_host.infrastructurePanelShown(false);
		m_markingInfrastructurePanel->setMarkShown(false);
		m_markingInfrastructurePanel = panel;
		m_host.updateInfrastructureMark();
	}
	if (panel == m_markingInfrastructurePanel)
		m_host.infrastructurePanelShown(shown);
}

InfrastructurePanel* EditorDocks::currentSignallingPanel() const {
	return m_signallingTabs->currentWidget() == m_routesPanel ? m_routesPanel : m_signallingAreasPanel;
}

QDockWidget* EditorDocks::frontInfrastructurePanel(InfrastructurePanel* panel) {
	QDockWidget* dock = m_infrastructureDock;
	if (panel != m_infrastructurePanel) {
		m_signallingTabs->setCurrentIndex(panel == m_routesPanel ? 1 : 0);
		dock = m_signallingDock;
	}
	// A dock that is in view sends no signal when it is shown again, so its panel takes the mark here. A dock out of view
	// gives it to the panel when it comes into view.
	if (dock->isVisible())
		infrastructurePanelShown(panel, true);
	return dock;
}
