#ifndef INCIDENTPANEL_H
#define INCIDENTPANEL_H

#include "editors/SceneEditorPanel.h"

#include <QString>

#include <functional>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QHideEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QToolButton;
class QWidget;

/// A target that an incident gets from outside the panel, such as from the selection on the network view.
struct IncidentTarget {
	std::optional<IncidentType> type; ///< The kind of incident; empty for no target.
	QString id;						  ///< The signal or block of a signal failure, or the service of a breakdown.
	int occurrence = 0;				  ///< The occurrence of the service of a breakdown, counted from 1; 0 for a signal failure.
};

/// The incidents of the selected scenario: a list to pick one, and the fields of the selected incident. An incident is a
/// signal failure or a train breakdown, and the targets it can have depend on that type: a signal or a block, or one
/// occurrence of a service. The choices of targets follow the infrastructure and the services of the document. The
/// scenario whose incidents are shown is the one that the run selection names. Start and end are whole seconds from the
/// start of the run, and the reduced speed is in km/h. The button next to the target combo starts picking the target on the
/// network view; the window does the picking and gives the panel the target.
class IncidentPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the widgets, empty until a loaded document is set.
	explicit IncidentPanel(QWidget* parent = nullptr);

	/// Gives the target that addIncident() gives a new incident. It is asked before the incident is added. A target that the
	/// combo does not offer, or none, leaves the new incident a signal failure without a target.
	void setDefaultTarget(std::function<IncidentTarget()> target);
	/// Lists the incidents of the selected scenario again and keeps the selected row where it still exists. Ends picking a
	/// target.
	void refresh() override;
	/// Takes the fields that are being edited into the document.
	void commitPendingEditors() override;
	/// Shows the fields of the selected incident again. While a run uses the scene they show it disabled.
	void updateDetail();
	/// Lists the choices of targets of the selected incident again.
	void refreshTargets();

	/// Appends an incident with a new unique id and start and end at 0 seconds, and selects it. It has the target of
	/// setDefaultTarget(), and the type of that target, when the combo offers it; otherwise it is a signal failure without
	/// a target. A scene without a scenario gets the baseline scenario first.
	void addIncident();
	/// Appends and selects an incident as addIncident() does, with this target and its type instead of the one of
	/// setDefaultTarget(). False, and nothing changes, when no incident can be added or the combo does not offer the target.
	bool addIncident(const IncidentTarget& target);
	/// Inserts a copy of the selected incident, with a new unique id, after it.
	void duplicateIncident();
	/// Deletes the selected incident and says in the status line that Undo restores it.
	void deleteIncident();
	/// Takes the id from the field. An empty or used id is dropped and the field shows the old id again.
	void commitIdEdit();
	/// Sets the type. Another type keeps only the target that is valid for it, and a signal failure loses what only a
	/// breakdown has.
	void commitType(IncidentType type);
	/// Takes the target from its combo: a signal or block, or a service with one occurrence or, for an older incident,
	/// all of them.
	void commitTarget();
	/// Gives the selected incident a target as the combos would: its type changes first when the target has another type,
	/// and the type and the target are one edit. False, and nothing changes, when no incident can be edited or the combo
	/// does not offer the target for its type.
	bool applyTarget(const IncidentTarget& target);
	/// True when the combo offers the target for its type: for a signal failure a signal or block of the document, for a
	/// breakdown an occurrence of a service from 1 to the number of its occurrences in the occurrence duration.
	bool offersTarget(const IncidentTarget& target) const;
	/// True while the pick button is checked: the window takes the next signal or train that is selected on the network
	/// view as the target.
	bool isPickingTarget() const;
	/// Unchecks the pick button. The panel ends picking itself when another incident is selected, when the incidents are
	/// listed again, when the target combo is disabled and when the panel is hidden.
	void endTargetPick();
	/// Takes the start from its field, in whole seconds; text that is no number counts as 0.
	void commitStartSeconds();
	/// Takes the end from its field, in whole seconds, and marks that the incident has one; text that is no number
	/// counts as 0.
	void commitEndSeconds();
	/// Takes the reduced speed in km/h from its field and marks that the incident has one; for a speed restriction it takes the
	/// maximum speed.
	void commitReducedSpeed();
	/// Gives the incident the reduced speed of the field, or none (0 km/h) when `checked` is false.
	void commitHasReducedSpeed(bool checked);
	/// Gives the incident an end, or none (0 seconds) when `checked` is false.
	void commitHasEndSeconds(bool checked);
	/// Sets the terminate-at-destination request of a breakdown (see the scene schema).
	void commitTerminateAtDestination(bool checked);
	/// Switches how a track closure or speed restriction selects its track: false for an explicit section list, true for between
	/// two nodes.
	void commitClosureScope(bool betweenNodes);
	/// Adds the section selected in closureSectionAddCombo() to the selected track closure.
	void addClosureSection();
	/// Removes the currently selected row from closureSectionsList() on the selected track closure.
	void removeClosureSection();
	/// Takes the from/to node pair from fromNodeCombo() and toNodeCombo() for the selected track closure.
	void commitClosureNodes();
	/// Takes where a breakdown ends the run of the train from the item at index of its combo: nowhere, the next station or a stop
	/// of the service. An end at a station drops the terminate-at-destination request, which cannot go with it.
	void commitEndAtStation(int index);

	/// The selected incident, or null when none is selected or the scene cannot be edited.
	const SceneIncident* selectedIncident() const;

	/// The incidents of the selected scenario, one row each.
	QListWidget* listWidget() const { return m_listWidget; }
	/// The field of the id of the selected incident.
	QLineEdit* idEdit() const { return m_idEdit; }
	/// The type: "Signal failure", "Train breakdown", "Track closure" or "Speed restriction", with the stored type name as item data.
	QComboBox* typeCombo() const { return m_typeCombo; }
	/// The targets for the type. The data of an item is the target id, and its data in role Qt::UserRole + 1 the
	/// occurrence, 0 for all occurrences of a service.
	QComboBox* targetCombo() const { return m_targetCombo; }
	/// The checkable button next to the target combo that starts and ends picking the target on the network view. It is
	/// enabled when the combo is.
	QToolButton* pickTargetButton() const { return m_pickTargetButton; }
	/// How a track closure names its track: "Sections" (data "sections") or "Between nodes" (data "nodes").
	QComboBox* closureScopeCombo() const { return m_closureScopeCombo; }
	/// The explicit list of closed sections of a track closure.
	QListWidget* closureSectionsList() const { return m_closureSectionsList; }
	/// The section picker used to append a section to a track closure.
	QComboBox* closureSectionAddCombo() const { return m_closureSectionAddCombo; }
	/// The button that appends the section chosen in closureSectionAddCombo().
	QPushButton* addClosureSectionButton() const { return m_addClosureSectionButton; }
	/// The button that removes the selected section from closureSectionsList().
	QPushButton* removeClosureSectionButton() const { return m_removeClosureSectionButton; }
	/// The start node combo for a node-pair track closure.
	QComboBox* fromNodeCombo() const { return m_fromNodeCombo; }
	/// The end node combo for a node-pair track closure.
	QComboBox* toNodeCombo() const { return m_toNodeCombo; }
	/// Summary of the resolved closed sections or path status for a track closure.
	QLabel* closureSummaryLabel() const { return m_closureSummaryLabel; }
	/// The start in seconds from the start of the run.
	QDoubleSpinBox* startSecondsEdit() const { return m_startSecondsEdit; }
	/// The end (the recovery) in seconds from the start of the run.
	QDoubleSpinBox* endSecondsEdit() const { return m_endSecondsEdit; }
	/// Whether the incident has an end. A reduced-speed breakdown without one lasts until the train reaches its
	/// destination.
	QCheckBox* hasEndSecondsCheck() const { return m_hasEndSecondsCheck; }
	/// Whether a breakdown caps the speed of the train instead of stopping it.
	QCheckBox* hasReducedSpeedCheck() const { return m_hasReducedSpeedCheck; }
	/// The speed cap of a breakdown in km/h.
	QDoubleSpinBox* reducedSpeedKmhEdit() const { return m_reducedSpeedKmhEdit; }
	/// The terminate-at-destination request of a breakdown. It is disabled while the breakdown ends the run at a station.
	QCheckBox* terminateAtDestinationCheck() const { return m_terminateAtDestinationCheck; }
	/// Where a breakdown ends the run of the train. The data of an item is the stored value: empty for nowhere, "next" for the next
	/// station where the train calls, or the id of a stop of the service.
	QComboBox* endAtStationCombo() const { return m_endAtStationCombo; }
	/// The message above the fields while no incident is selected; hidden otherwise.
	QLabel* emptyStateLabel() const { return m_emptyStateLabel; }
	/// The button of addIncident().
	QPushButton* addButton() const { return m_addButton; }
	/// The button of duplicateIncident().
	QPushButton* duplicateButton() const { return m_duplicateButton; }
	/// The button of deleteIncident().
	QPushButton* deleteButton() const { return m_deleteButton; }

Q_SIGNALS:
	/// The pick button was checked (true) or unchecked (false).
	void targetPickToggled(bool picking);
	/// The selected incident changed or the incident list was refreshed.
	void selectionChanged();

protected:
	/// Ends picking, unless the window system hid the panel, as when the window is minimized.
	void hideEvent(QHideEvent* event) override;
	/// Shows the choices of targets again when the case settings or the services change, and the incidents with them when the
	/// infrastructure changes.
	void documentChanged(SceneDocument::ChangeKinds kinds) override;

private:
	// Gives the incident another type: a signal failure loses what only a breakdown has, and a target that is not valid for
	// the type is dropped.
	void changeType(SceneIncident& incident, IncidentType type) const;
	// The incidents of the selected scenario.
	const std::vector<SceneIncident>& scenarioIncidents() const;
	// The incident in the selected row of the list, or null.
	const SceneIncident* shownIncident() const;
	// Applies `mutate` to the incidents of the selected scenario in one edit of the document and records that the scenario is
	// edited. A scene without a scenario gets the baseline scenario first. False when the document refuses the edit.
	bool editIncidents(const QString& label, const std::function<void(std::vector<SceneIncident>&)>& mutate);
	// As editIncidents(), for the incident in the selected row of the list, which there must be. The row shows the edited
	// incident afterwards.
	bool editSelected(const QString& label, const std::function<void(SceneIncident&)>& mutate);
	// Appends and selects a new incident with the target, or a signal failure without one for an empty type, in one edit.
	// The scene must be editable and have the selected scenario.
	void appendIncident(const IncidentTarget& target);

	// Refreshes the track closure section and node widgets from the selected incident.
	void refreshClosureControls(const SceneIncident* incident, bool editable);

	std::function<IncidentTarget()> m_defaultTarget;
	std::string m_closureNodesIncidentId;

	QListWidget* m_listWidget = nullptr;
	QPushButton* m_addButton = nullptr;
	QPushButton* m_duplicateButton = nullptr;
	QPushButton* m_deleteButton = nullptr;
	QFormLayout* m_detailLayout = nullptr;
	QLineEdit* m_idEdit = nullptr;
	QComboBox* m_typeCombo = nullptr;
	QLabel* m_targetLabel = nullptr;
	QWidget* m_targetRowWidget = nullptr;
	QComboBox* m_targetCombo = nullptr;
	QToolButton* m_pickTargetButton = nullptr;
	QLabel* m_closureScopeLabel = nullptr;
	QComboBox* m_closureScopeCombo = nullptr;
	QLabel* m_closureSectionsLabel = nullptr;
	QWidget* m_closureSectionsWidget = nullptr;
	QListWidget* m_closureSectionsList = nullptr;
	QComboBox* m_closureSectionAddCombo = nullptr;
	QPushButton* m_addClosureSectionButton = nullptr;
	QPushButton* m_removeClosureSectionButton = nullptr;
	QLabel* m_closureNodesLabel = nullptr;
	QWidget* m_closureNodesWidget = nullptr;
	QComboBox* m_fromNodeCombo = nullptr;
	QComboBox* m_toNodeCombo = nullptr;
	QLabel* m_closureSummaryLabel = nullptr;
	QDoubleSpinBox* m_startSecondsEdit = nullptr;
	QDoubleSpinBox* m_endSecondsEdit = nullptr;
	QCheckBox* m_hasEndSecondsCheck = nullptr;
	QCheckBox* m_hasReducedSpeedCheck = nullptr;
	QDoubleSpinBox* m_reducedSpeedKmhEdit = nullptr;
	QCheckBox* m_terminateAtDestinationCheck = nullptr;
	QComboBox* m_endAtStationCombo = nullptr;
	QLabel* m_emptyStateLabel = nullptr;
};

#endif // INCIDENTPANEL_H
