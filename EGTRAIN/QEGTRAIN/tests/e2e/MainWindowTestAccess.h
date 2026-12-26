#pragma once

#include "app/EditorDocks.h"
#include "app/MainWindow.h"
#include "editors/SceneDocument.h"
#include "tests/NetworkPresenterTestAccess.h"
#include <QString>
#include <QStringList>
#include <functional>
#include <string>

class CaseChooserDialog;
class QDialog;

// The friend of MainWindow for the scripted GUI runs. Each scenario member starts one scenario and is defined in
// the source of that scenario in this folder. The hook members are what E2ERunner.cpp installs in MainWindowTestHooks
// and what connectRunSignals connects to the signals of the window's parts.
class MainWindowTestAccess {
public:
	static void runVisualPolish(MainWindow& w);
	static void visualPolishFrame(MainWindow& w, bool historical);
	// The trains of the displayed snapshot as at time t.
	static void updateTrainPosition(MainWindow& w, int t);
	static void runStationOverlay(MainWindow& w);
	static void runEditorSmoke(MainWindow& w);
	// The checks of Undo and Redo that the editor smoke makes, defined with it.
	static QStringList checkUndoRedo(MainWindow& w, const QString& scenePath, const QString& outFolder);
	// The checks of autosave and recovery that the editor smoke makes, defined with it.
	static QStringList checkRecovery(MainWindow& w, const QString& scenePath, const QString& outFolder);
	static void runSceneRender(MainWindow& w);
	static void runTrackPreview(MainWindow& w);
	static void runLegacyImport(MainWindow& w);
	static void runSceneDrop(MainWindow& w);
	static void runOutputFolder(MainWindow& w);
	// The selected track closure on the preview, after a run and in its replay, defined in TrackClosure.cpp.
	static void runTrackClosure(MainWindow& w);
	static void runCreatorAcceptance(MainWindow& w);
	// The crash and recovery runs, defined in Recovery.cpp. QEGTRAIN_E2E_RECOVERY names the script.
	static void runRecovery(MainWindow& w);
	// The pictures of docs/images, defined in Captures.cpp. QEGTRAIN_E2E_CAPTURES names the folder they go to.
	static void runCaptures(MainWindow& w);
	// The checks of the preview that the creator acceptance scenario makes, defined with it.
	static bool checkPreviewInfrastructure(MainWindow& w, QString& failure);
	static bool checkPreviewRuntimeParity(MainWindow& w, QString& failure, bool measuredPresentation = false);
	// Finds a station, a signal and, with expectTrain, a train through Edit > Find, defined in VisualPolish.cpp.
	static bool checkFind(MainWindow& w, bool expectTrain, QString& failure);

	// The autostart and the checks of a run and of what follows it, defined in PostRun.cpp.
	static void autostart(MainWindow& w);
	// Connects runResultsRefreshed, runSettled and, for the telemetry smoke, telemetryRunStarting to the signals of the
	// run controller and the Run Results dock.
	static void connectRunSignals(MainWindow& w);
	static void snapshotDelivered(MainWindow& w);
	/// The hook after each live snapshot is drawn: the check of the first train drawn at Fit, then checkSignalHeads.
	static void snapshotDrawn(MainWindow& w);
	static void checkSignalHeads(MainWindow& w);
	static void runResultsRefreshed(MainWindow& w);
	static bool runFinished(MainWindow& w);
	static void runSettled(MainWindow& w);
	static void routeDiagramBuilt(const std::function<std::string(const QStringList&)>& csv, const QStringList& trainIds,
		bool timetable);

	// The scripts for the dialogs that the window opens, defined in Dialogs.cpp. Each acts on the dialogs for which the
	// variables of its scenario are set.
	static void dialogShown(MainWindow& w, QDialog& dialog, const char* kind);
	static void dialogClosed(MainWindow& w, QDialog& dialog, const char* kind);

#ifdef EGTRAIN_ISOLATED_TELEMETRY_SMOKE
	// The telemetry smoke, defined in TelemetrySmoke.cpp: the isolated start of telemetry, the script that follows it, and the
	// checks that a run and the end of the window report.
	static bool startTelemetrySmoke(UpdateTelemetryController& controller);
	static void telemetryObservationStep(int step);
	static void telemetryRunStarting(MainWindow& w);
	static void telemetryWindowDestroyed();
#endif

	// The editor panels and their docks, the source links of the train units and the shortcut that ends a target pick,
	// which the scenarios reach through these.
	/// The Case Settings panel.
	static CaseSettingsPanel* caseSettingsPanel(MainWindow& w) { return w.m_editorDocks.caseSettingsPanel(); }
	/// The Case Settings dock.
	static QDockWidget* caseSettingsDock(MainWindow& w) { return w.m_editorDocks.caseSettingsDock(); }
	/// The Infrastructure panel.
	static InfrastructurePanel* infrastructurePanel(MainWindow& w) { return w.m_editorDocks.infrastructurePanel(); }
	/// The Infrastructure dock.
	static QDockWidget* infrastructureDock(MainWindow& w) { return w.m_editorDocks.infrastructureDock(); }
	/// The Rolling Stock Units panel.
	static TrainUnitPanel* trainUnitPanel(MainWindow& w) { return w.m_editorDocks.trainUnitPanel(); }
	/// The Rolling Stock Units dock.
	static QDockWidget* trainUnitDock(MainWindow& w) { return w.m_editorDocks.trainUnitDock(); }
	/// The links of the train units to their source files.
	static TrainUnitSourceLinker* trainUnitSourceLinker(MainWindow& w) { return w.m_editorDocks.trainUnitSourceLinker(); }
	/// Takes a linked file the way a change that the watcher reports is taken. A change that the watcher reports while the
	/// question about the file is open then waits for the answer instead of asking again.
	static void takeLinkedFile(MainWindow& w, const QString& path);
	/// The Compositions panel.
	static CompositionPanel* compositionPanel(MainWindow& w) { return w.m_editorDocks.compositionPanel(); }
	/// The Compositions dock.
	static QDockWidget* compositionDock(MainWindow& w) { return w.m_editorDocks.compositionDock(); }
	/// The system of the whole network, at the top of the tab Signalling System of the Signalling dock.
	static NetworkSignallingPanel* networkSignallingPanel(MainWindow& w) { return w.m_editorDocks.networkSignallingPanel(); }
	/// The signalling areas on the tab Signalling System.
	static InfrastructurePanel* signallingAreasPanel(MainWindow& w) { return w.m_editorDocks.signallingAreasPanel(); }
	/// The settings of levels 3 and 4 on the tab Signalling System.
	static VirtualCouplingPanel* virtualCouplingPanel(MainWindow& w) { return w.m_editorDocks.virtualCouplingPanel(); }
	/// The tab Routes of the Signalling dock.
	static InfrastructurePanel* routesPanel(MainWindow& w) { return w.m_editorDocks.routesPanel(); }
	/// The Signalling dock.
	static QDockWidget* signallingDock(MainWindow& w) { return w.m_editorDocks.signallingDock(); }
	/// The Services panel.
	static ServicePanel* servicePanel(MainWindow& w) { return w.m_editorDocks.servicePanel(); }
	/// The stops of the selected service, inside the Services panel.
	static TimetableStopsPanel* timetableStopsPanel(MainWindow& w) { return w.m_editorDocks.timetableStopsPanel(); }
	/// The Services dock.
	static QDockWidget* serviceDock(MainWindow& w) { return w.m_editorDocks.serviceDock(); }
	/// The general rolling stock connection settings at the top of the Rolling stock connections tab.
	static ServiceConnectionSettingsPanel* serviceConnectionSettingsPanel(MainWindow& w) {
		return w.m_editorDocks.serviceConnectionSettingsPanel();
	}
	/// The Transfer connections tab of the Services dock.
	static TransferConnectionPanel* transferConnectionPanel(MainWindow& w) { return w.m_editorDocks.transferConnectionPanel(); }
	/// The Timetable Generation panel.
	static TimetableGenerationPanel* timetableGenerationPanel(MainWindow& w) { return w.m_editorDocks.timetableGenerationPanel(); }
	/// The Timetable Generation dock.
	static QDockWidget* timetableGenerationDock(MainWindow& w) { return w.m_editorDocks.timetableGenerationDock(); }
	/// The Traffic Management panel.
	static TrafficManagementPanel* trafficManagementPanel(MainWindow& w) { return w.m_editorDocks.trafficManagementPanel(); }
	/// The Traffic Management dock.
	static QDockWidget* trafficManagementDock(MainWindow& w) { return w.m_editorDocks.trafficManagementDock(); }
	/// The Scenario tab of the Scenarios dock.
	static ScenarioPanel* scenarioPanel(MainWindow& w) { return w.m_editorDocks.scenarioPanel(); }
	/// The Incidents tab of the Scenarios dock.
	static IncidentPanel* incidentPanel(MainWindow& w) { return w.m_editorDocks.incidentPanel(); }
	/// Esc while the target of an incident is picked on the network view.
	static QShortcut* endTargetPickShortcut(MainWindow& w) { return w.m_editorDocks.endTargetPickShortcut(); }
	/// The Entrance delays tab of the Scenarios dock.
	static EntranceDelayPanel* entranceDelayPanel(MainWindow& w) { return w.m_editorDocks.entranceDelayPanel(); }
	/// The Measures tab of the Scenarios dock.
	static MeasurePanel* measurePanel(MainWindow& w) { return w.m_editorDocks.measurePanel(); }
	/// The Timetable switches tab of the Scenarios dock.
	static TimetableSwitchPanel* timetableSwitchPanel(MainWindow& w) { return w.m_editorDocks.timetableSwitchPanel(); }
	/// The Scenarios dock.
	static QDockWidget* incidentDock(MainWindow& w) { return w.m_editorDocks.incidentDock(); }
	/// The Passengers panel.
	static PassengerPanel* passengerPanel(MainWindow& w) { return w.m_editorDocks.passengerPanel(); }
	/// The General tab of the Passengers dock.
	static PassengerSettingsPanel* passengerSettingsPanel(MainWindow& w) { return w.m_editorDocks.passengerSettingsPanel(); }
	/// The Dwell Time Model tab of the Passengers dock.
	static DwellModelPanel* dwellModelPanel(MainWindow& w) { return w.m_editorDocks.dwellModelPanel(); }
	/// The Route Choice Model tab of the Passengers dock.
	static RouteChoicePanel* routeChoicePanel(MainWindow& w) { return w.m_editorDocks.routeChoicePanel(); }
	/// The Passengers dock.
	static QDockWidget* passengerDock(MainWindow& w) { return w.m_editorDocks.passengerDock(); }

	// Whether a scenario has begun its checks, which it does once, and how often it has waited for the first train to be
	// drawn. A run starts one scenario.
	static inline bool scenarioStarted = false;
	static inline int scenarioAttempts = 0;
	// Whether the editor smoke has begun its checks.
	static inline bool editorSmokeStarted = false;
	// Whether the recovery prompt has opened in this run.
	static inline bool recoveryPromptSeen = false;

private:
	static void chooserShown(MainWindow& w, CaseChooserDialog& dialog);
	static void chooserClosed(MainWindow& w, CaseChooserDialog& dialog);
	static void reviewShown(MainWindow& w, QDialog& review);
	static void reviewClosed(MainWindow& w, QDialog& review);
	static void recoveryPromptShown(QDialog& prompt);
	static void runReplaySignals(MainWindow& w);
	/// The entries that are wrong in the menu of a signal that failed at failedTime and has left the canvas since.
	static QStringList checkMenuAfterFailure(MainWindow& w, SignalItem* signal, int failedTime);
	static void checkOperationalCompletion(MainWindow& w);
	static bool checkReplayWholeRun(MainWindow& w, int middle, QString& failure);
	static bool checkReplayRow(MainWindow& w, int middle, QString& failure);
	static bool checkReplayPlay(MainWindow& w, int middle, QString& failure);
	static bool replaySliderCovers(const MainWindow& w, int from, int to);
	static QSize replayRowSizeAt(MainWindow& w, int time);
#ifdef EGTRAIN_ISOLATED_TELEMETRY_SMOKE
	static void runTelemetrySmoke(MainWindow& w, int stage);
#endif
};
