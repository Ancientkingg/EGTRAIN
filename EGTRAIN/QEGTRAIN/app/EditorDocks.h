#ifndef EDITORDOCKS_H
#define EDITORDOCKS_H

#include <string>
#include <vector>

class CaseSettingsPanel;
class CompositionPanel;
class DwellModelPanel;
class EntranceDelayPanel;
class MeasurePanel;
class IncidentPanel;
class InfrastructurePanel;
class NetworkSignallingPanel;
class PassengerDemandPanel;
class PassengerPanel;
class PassengerSettingsPanel;
class QDockWidget;
class QMainWindow;
class QShortcut;
class QString;
class QTabWidget;
class RouteChoicePanel;
class RunSelection;
class ScenarioPanel;
class SceneDocument;
class SceneEditorPanel;
class SceneSession;
class ServiceConnectionPanel;
class ServiceConnectionSettingsPanel;
class ServicePanel;
class TimetableGenerationPanel;
class TimetableStopsPanel;
class TimetableSwitchPanel;
class TimetableVariantPanel;
class TrafficManagementPanel;
class TrainUnitPanel;
class TrainUnitSourceLinker;
class TransferConnectionPanel;
class UserPrompts;
class VirtualCouplingPanel;
struct SceneTrainUnit;
namespace telemetry {
class OperationObservation;
} // namespace telemetry

/// The editor docks at the right of the main window, in one group of tabs: Case Settings, Infrastructure, Rolling Stock
/// Units, Compositions, Signalling with the tabs Signalling System and Routes, Services with the stops of the selected
/// service and a Rolling stock connections tab, Timetable Generation, Traffic Management, Scenarios with its Incidents,
/// Entrance delays and Measures tabs, and Passengers, whose dock has the tabs General, Passengers, Demand, Dwell Time Model
/// and Route Choice Model. It builds the panels and their docks, which the window owns, and connects the panels to each
/// other, to the scene document and, through the Host, to the window.
///
/// Three infrastructure panels list the kinds of the infrastructure: the one of the Infrastructure dock, and in the
/// Signalling dock one for the signalling areas and one for the routes. The track preview marks the selected row of one
/// of them, the marking panel: the one that came into view last.
class EditorDocks {
public:
	/// What the editor docks ask of the window.
	class Host {
	public:
		virtual ~Host() = default;

		/// Puts a dock in the Editors menu and gives it Undo and Redo.
		virtual void registerEditorDock(QDockWidget* dock) = 0;
		/// Takes the pending edits of every editor panel into the scene.
		virtual void commitPendingEditorValues() = 0;
		/// Takes the pending edits and validates the scene again, after an edit in a panel.
		virtual void refreshValidationPanel() = 0;
		/// Takes the pending edits of the Scenario and Passenger panels only, which validation shows again from the scene,
		/// and validates the scene again, after a change that no user action made, such as the reload of a linked file. A
		/// field that is being typed in another panel keeps its text.
		virtual void commitScenarioAndPassengerEditsAndValidate() = 0;
		/// The base time of the case changed: the clock of a run starts this many seconds after midnight.
		virtual void setStartOffset(long long seconds) = 0;
		/// Enables the Infrastructure dock and the infrastructure of the Signalling dock as far as the scene and the run allow,
		/// and shows their panels again.
		virtual void refreshInfrastructurePanel(bool resetSelection) = 0;
		/// The selection of the marking panel changed, which the track preview marks.
		virtual void infrastructureSelectionChanged() = 0;
		/// Another panel has become the marking panel, so the track preview marks its selected row in place of the row of
		/// the panel before, or an edit has left the rows of its table as they are (InfrastructurePanel::editedInPlace()). A
		/// preview that is older than the model is drawn again, and the view stays.
		virtual void updateInfrastructureMark() = 0;
		/// The marking panel came into view or went out of it: its dock was shown or hidden, the tab of its dock came to the
		/// front of its group or went behind another one, or its tab in the dock did. The track preview shows the mark of its
		/// selected row only while it is in view.
		virtual void infrastructurePanelShown(bool shown) = 0;
		/// Shows the scenarios, the incidents and the entrance delays again.
		virtual void refreshIncidentPanel() = 0;
		/// The selected track closure changed, so the canvas preview of the closure updates.
		virtual void incidentClosureSelectionChanged() {}
		/// The Scenarios dock came into view or went out of it.
		virtual void incidentDockShown(bool shown) { (void)shown; }
		/// The selected scenario changed, so the results of the last run no longer match the next run.
		virtual void invalidateRunResults() = 0;
		/// The selected scenario changed or was edited: the track preview draws the signals of the signalling level that a run of it
		/// has.
		virtual void updatePreviewSignallingLevel() = 0;
		/// The window shows the results of a completed run.
		virtual bool hasRunResults() const = 0;
		/// Shows the source files of the selected train unit and how they were read.
		virtual void updateTrainUnitSourceStatus() = 0;
		/// Opens the tractive-effort plot of a train unit.
		virtual void plotTrainUnitTraction(const SceneTrainUnit& unit) = 0;
		/// Draws the open traction curves of the train unit `unitId` again, and closes them when it has no curve.
		virtual void refreshInputTractionDiagrams(const std::string& unitId) = 0;
		/// The train unit `oldId` is now `newId`: its open traction curves follow it.
		virtual void renameTractionDiagrams(const QString& oldId, const QString& newId) = 0;
		/// The time in seconds over which the occurrences of a service are counted.
		virtual double serviceOccurrenceDuration() const = 0;
		/// Advanced Details is on, so the Scenario panel shows its details.
		virtual bool advancedDetailsEnabled() const = 0;
		/// The telemetry record of the user action that is going on, which the export of a scenario reports to.
		virtual telemetry::OperationObservation captureTelemetryOperation() const noexcept = 0;
	};

	/// Docks for `window`, which build() fills. The docks do not own `host`.
	EditorDocks(QMainWindow* window, Host& host);

	/// Builds the panels and their docks, adds the docks to the right of the window, hidden, and connects them. The window
	/// calls it once. While it runs, the accessors return what it has built so far, so a Host call in between sees the
	/// panels that exist; before it, they return null. The docks do not own the arguments.
	void build(SceneDocument* document, UserPrompts* prompts, RunSelection& runSelection, SceneSession* session);

	/// The Case Settings panel.
	CaseSettingsPanel* caseSettingsPanel() const { return m_caseSettingsPanel; }
	/// The Case Settings dock.
	QDockWidget* caseSettingsDock() const { return m_caseSettingsDock; }
	/// The Infrastructure panel.
	InfrastructurePanel* infrastructurePanel() const { return m_infrastructurePanel; }
	/// The Infrastructure dock.
	QDockWidget* infrastructureDock() const { return m_infrastructureDock; }
	/// The Rolling Stock Units panel: the physical values and the piecewise traction rows of each unit.
	TrainUnitPanel* trainUnitPanel() const { return m_trainUnitPanel; }
	/// The Rolling Stock Units dock.
	QDockWidget* trainUnitDock() const { return m_trainUnitDock; }
	/// The links of the train units to their source files, which the Rolling Stock Units panel shows.
	TrainUnitSourceLinker* trainUnitSourceLinker() const { return m_trainUnitSourceLinker; }
	/// The Compositions panel.
	CompositionPanel* compositionPanel() const { return m_compositionPanel; }
	/// The Compositions dock.
	QDockWidget* compositionDock() const { return m_compositionDock; }
	/// The signalling system of the whole network, at the top of the tab Signalling System.
	NetworkSignallingPanel* networkSignallingPanel() const { return m_networkSignallingPanel; }
	/// The signalling areas, under the system of the network on the tab Signalling System: an infrastructure panel that
	/// offers that kind only.
	InfrastructurePanel* signallingAreasPanel() const { return m_signallingAreasPanel; }
	/// The settings of levels 3 and 4, at the bottom of the tab Signalling System.
	VirtualCouplingPanel* virtualCouplingPanel() const { return m_virtualCouplingPanel; }
	/// The tab Routes: an infrastructure panel that offers the routes only.
	InfrastructurePanel* routesPanel() const { return m_routesPanel; }
	/// The Signalling dock.
	QDockWidget* signallingDock() const { return m_signallingDock; }
	/// The three infrastructure panels: the one of the Infrastructure dock, the signalling areas and the routes.
	std::vector<InfrastructurePanel*> infrastructurePanels() const {
		return {m_infrastructurePanel, m_signallingAreasPanel, m_routesPanel};
	}
	/// The infrastructure panel whose selected row the track preview marks: the one that came into view last, at first the
	/// one of the Infrastructure dock.
	InfrastructurePanel* markingInfrastructurePanel() const { return m_markingInfrastructurePanel; }
	/// Brings the tab of an infrastructure panel to the front of its dock and returns the dock, which the caller shows. The
	/// panel marks its row on the canvas once it is in view.
	QDockWidget* frontInfrastructurePanel(InfrastructurePanel* panel);
	/// The Services panel: the fields of a service, with its stops below them.
	ServicePanel* servicePanel() const { return m_servicePanel; }
	/// The ordered stops of the selected service, inside the Services panel.
	TimetableStopsPanel* timetableStopsPanel() const { return m_timetableStopsPanel; }
	/// The Timetable variants tab of the Services dock: the timetable variants of the case.
	TimetableVariantPanel* timetableVariantPanel() const { return m_timetableVariantPanel; }
	/// The Rolling stock connections tab of the Services dock: the rolling stock connections between the services.
	ServiceConnectionPanel* serviceConnectionPanel() const { return m_serviceConnectionPanel; }
	/// The general rolling stock connection settings at the top of the Rolling stock connections tab.
	ServiceConnectionSettingsPanel* serviceConnectionSettingsPanel() const { return m_serviceConnectionSettingsPanel; }
	/// The Transfer connections tab of the Services dock: the trains that wait for passengers who change from another train.
	TransferConnectionPanel* transferConnectionPanel() const { return m_transferConnectionPanel; }
	/// The Services dock.
	QDockWidget* serviceDock() const { return m_serviceDock; }
	/// The Timetable Generation panel: the buffer and recovery time of the case.
	TimetableGenerationPanel* timetableGenerationPanel() const { return m_timetableGenerationPanel; }
	/// The Timetable Generation dock.
	QDockWidget* timetableGenerationDock() const { return m_timetableGenerationDock; }
	/// The Traffic Management panel: the dwell time control of trains.
	TrafficManagementPanel* trafficManagementPanel() const { return m_trafficManagementPanel; }
	/// The Traffic Management dock.
	QDockWidget* trafficManagementDock() const { return m_trafficManagementDock; }
	/// The Scenario tab of the Scenarios dock: the scenario library.
	ScenarioPanel* scenarioPanel() const { return m_scenarioPanel; }
	/// The Incidents tab of the Scenarios dock: the incidents of the selected scenario.
	IncidentPanel* incidentPanel() const { return m_incidentPanel; }
	/// Esc while the target of an incident is picked on the network view, which ends the pick. The window enables it only
	/// then.
	QShortcut* endTargetPickShortcut() const { return m_endTargetPickShortcut; }
	/// The Entrance delays tab of the Scenarios dock: the entrance delays of the selected scenario.
	EntranceDelayPanel* entranceDelayPanel() const { return m_entranceDelayPanel; }
	/// The Measures tab of the Scenarios dock: the dispatching measures of the selected scenario.
	MeasurePanel* measurePanel() const { return m_measurePanel; }
	/// The Timetable switches tab of the Scenarios dock: the timetable switches of the selected scenario.
	TimetableSwitchPanel* timetableSwitchPanel() const { return m_timetableSwitchPanel; }
	/// The Scenarios dock.
	QDockWidget* incidentDock() const { return m_incidentDock; }
	/// The General tab of the Passengers dock: the passenger preference settings of the case.
	PassengerSettingsPanel* passengerSettingsPanel() const { return m_passengerSettingsPanel; }
	/// The Passengers panel: the passengers with their journeys and ordered legs.
	PassengerPanel* passengerPanel() const { return m_passengerPanel; }
	/// The Demand tab of the Passengers dock: the origin-destination demand slices of the case.
	PassengerDemandPanel* demandPanel() const { return m_demandPanel; }
	/// The Dwell Time Model tab of the Passengers dock.
	DwellModelPanel* dwellModelPanel() const { return m_dwellModelPanel; }
	/// The Route Choice Model tab of the Passengers dock.
	RouteChoicePanel* routeChoicePanel() const { return m_routeChoicePanel; }
	/// The Passengers dock.
	QDockWidget* passengerDock() const { return m_passengerDock; }
	/// The editor panels, in the order in which the window takes their pending edits.
	const std::vector<SceneEditorPanel*>& panels() const { return m_panels; }

private:
	/// The infrastructure panel came into view or went out of it: the panel that comes into view becomes the marking panel,
	/// and the Host hears what the marking panel does.
	void infrastructurePanelShown(InfrastructurePanel* panel, bool shown);
	/// The panel of the tab of the Signalling dock that is in front: the signalling areas or the routes.
	InfrastructurePanel* currentSignallingPanel() const;

	QMainWindow* const m_window;
	Host& m_host;
	SceneDocument* m_document = nullptr;
	SceneSession* m_session = nullptr;
	QDockWidget* m_caseSettingsDock = nullptr;
	CaseSettingsPanel* m_caseSettingsPanel = nullptr;
	QDockWidget* m_infrastructureDock = nullptr;
	InfrastructurePanel* m_infrastructurePanel = nullptr;
	QDockWidget* m_trainUnitDock = nullptr;
	TrainUnitPanel* m_trainUnitPanel = nullptr;
	TrainUnitSourceLinker* m_trainUnitSourceLinker = nullptr;
	QDockWidget* m_compositionDock = nullptr;
	CompositionPanel* m_compositionPanel = nullptr;
	QDockWidget* m_signallingDock = nullptr;
	/// The tabs Signalling System and Routes.
	QTabWidget* m_signallingTabs = nullptr;
	NetworkSignallingPanel* m_networkSignallingPanel = nullptr;
	InfrastructurePanel* m_signallingAreasPanel = nullptr;
	VirtualCouplingPanel* m_virtualCouplingPanel = nullptr;
	InfrastructurePanel* m_routesPanel = nullptr;
	/// The Signalling dock is in view: shown, and in front of its group of tabs.
	bool m_signallingDockShown = false;
	InfrastructurePanel* m_markingInfrastructurePanel = nullptr;
	QDockWidget* m_serviceDock = nullptr;
	ServicePanel* m_servicePanel = nullptr;
	TimetableStopsPanel* m_timetableStopsPanel = nullptr;
	TimetableVariantPanel* m_timetableVariantPanel = nullptr;
	ServiceConnectionPanel* m_serviceConnectionPanel = nullptr;
	ServiceConnectionSettingsPanel* m_serviceConnectionSettingsPanel = nullptr;
	QDockWidget* m_timetableGenerationDock = nullptr;
	TimetableGenerationPanel* m_timetableGenerationPanel = nullptr;
	QDockWidget* m_trafficManagementDock = nullptr;
	TrafficManagementPanel* m_trafficManagementPanel = nullptr;
	TransferConnectionPanel* m_transferConnectionPanel = nullptr; ///< The panel of transferConnectionPanel().
	QDockWidget* m_incidentDock = nullptr;
	ScenarioPanel* m_scenarioPanel = nullptr;
	IncidentPanel* m_incidentPanel = nullptr;
	QShortcut* m_endTargetPickShortcut = nullptr;
	EntranceDelayPanel* m_entranceDelayPanel = nullptr;
	MeasurePanel* m_measurePanel = nullptr;
	TimetableSwitchPanel* m_timetableSwitchPanel = nullptr; ///< The panel of timetableSwitchPanel().
	QDockWidget* m_passengerDock = nullptr;
	PassengerSettingsPanel* m_passengerSettingsPanel = nullptr;
	PassengerPanel* m_passengerPanel = nullptr;
	PassengerDemandPanel* m_demandPanel = nullptr;
	DwellModelPanel* m_dwellModelPanel = nullptr;
	RouteChoicePanel* m_routeChoicePanel = nullptr;
	std::vector<SceneEditorPanel*> m_panels;
};

#endif // EDITORDOCKS_H
