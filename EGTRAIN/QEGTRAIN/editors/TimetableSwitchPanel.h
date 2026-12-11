#ifndef TIMETABLESWITCHPANEL_H
#define TIMETABLESWITCHPANEL_H

#include "editors/SceneEditorPanel.h"

#include <QString>

#include <functional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;

/// The timetable switches of the selected scenario: a list to pick one, and the fields of the selected switch. A switch runs a
/// timetable variant instead of the regular services that it replaces for the occurrences whose first planned departure lies from
/// its start up to its end, in seconds of the run. A button copies the times of a track closure of the scenario into the switch.
/// Below, a second list holds the transition rules of the selected switch, with the fields of the selected rule: the train of a
/// replaced service, the station where it ends its run and the variant train that it may continue as there. The scenario whose
/// switches are shown is the one that the run selection names.
class TimetableSwitchPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the widgets, empty until a loaded document is set.
	explicit TimetableSwitchPanel(QWidget* parent = nullptr);

	/// Lists the switches of the selected scenario again and keeps the selected row where it still exists.
	void refresh() override;
	/// Takes the start and the end that are being edited into the document.
	void commitPendingEditors() override;
	/// Shows the fields of the selected switch again.
	void updateDetail();

	/// Appends a switch to the first timetable variant from 0 s to the end of the run, with a new unique id, and selects it.
	void addSwitch();
	/// Inserts a copy of the selected switch after it, with a new unique id.
	void duplicateSwitch();
	/// Deletes the selected switch and says in the status line that Undo restores it.
	void deleteSwitch();
	/// Takes the timetable variant at `index` of the timetable combo.
	void commitTimetable(int index);
	/// Takes the start in seconds from its field.
	void commitStart();
	/// Takes the end in seconds from its field.
	void commitEnd();
	/// Takes the announcement in seconds from its field; the start itself leaves the switch without an announcement of its own.
	void commitAnnounce();
	/// Copies the start and the end of the incident chosen in the incident combo into the selected switch in one edit. An incident
	/// without an end lasts to the end of the run, which becomes the end of the switch.
	void copyIncidentTimes();

	/// Appends a transition rule to the selected switch for occurrence 1 of the first regular service that its variant replaces,
	/// ending at the next stop, and selects it.
	void addTransition();
	/// Deletes the selected transition rule of the selected switch.
	void deleteTransition();
	/// Takes the service at `index` of the service combo of the rule. A new service resets the occurrence to 1 and the end to the
	/// next stop, without a train to continue as.
	void commitTransitionService(int index);
	/// Takes the occurrence of the rule from its field.
	void commitTransitionOccurrence();
	/// Takes the station at `index` of the end combo of the rule. The next stop clears the train that the rule continues as.
	void commitTransitionEnd(int index);
	/// Takes the variant service at `index` of the continue-as combo of the rule, with occurrence 1; (none) only ends the run.
	void commitContinueService(int index);
	/// Takes the occurrence that the rule continues as from its field.
	void commitContinueOccurrence();

	/// The selected switch, or null when none is selected or the scene cannot be edited.
	const SceneTimetableSwitch* selectedSwitch() const;
	/// The selected transition rule of the selected switch, or null.
	const SceneTimetableTransition* selectedTransition() const;

	/// The switches of the selected scenario, one row each.
	QListWidget* listWidget() const { return m_listWidget; }
	/// The timetable variants of the scene, each with its id as the data. A variant that the scene lacks is shown as missing.
	QComboBox* timetableCombo() const { return m_timetableCombo; }
	/// The start of the switch, in seconds of the run.
	QDoubleSpinBox* startEdit() const { return m_startEdit; }
	/// The end of the switch, in seconds of the run.
	QDoubleSpinBox* endEdit() const { return m_endEdit; }
	/// The announcement of the switch, in seconds of the run: its start unless it has one of its own.
	QDoubleSpinBox* announceEdit() const { return m_announceEdit; }
	/// The track closures of the selected scenario, each with its id as the data, whose times copyButton copies.
	QComboBox* incidentCombo() const { return m_incidentCombo; }
	/// The button of copyIncidentTimes().
	QPushButton* copyButton() const { return m_copyButton; }
	/// The message above the fields while no switch is selected; hidden otherwise.
	QLabel* emptyStateLabel() const { return m_emptyStateLabel; }
	/// The button of addSwitch().
	QPushButton* addButton() const { return m_addButton; }
	/// The button of duplicateSwitch().
	QPushButton* duplicateButton() const { return m_duplicateButton; }
	/// The button of deleteSwitch().
	QPushButton* deleteButton() const { return m_deleteButton; }
	/// The transition rules of the selected switch, one row each.
	QListWidget* transitionList() const { return m_transitionList; }
	/// The button of addTransition().
	QPushButton* transitionAddButton() const { return m_transitionAddButton; }
	/// The button of deleteTransition().
	QPushButton* transitionDeleteButton() const { return m_transitionDeleteButton; }
	/// The regular services that the variant of the switch replaces, each with its id as the data.
	QComboBox* transitionServiceCombo() const { return m_transitionServiceCombo; }
	/// The occurrence of the service whose train the rule ends.
	QSpinBox* transitionOccurrenceEdit() const { return m_transitionOccurrenceEdit; }
	/// Next stop, with kEndAtNextStation as the data, and the stops of the service after its first, each with its station id.
	QComboBox* transitionEndCombo() const { return m_transitionEndCombo; }
	/// (none), with an empty id as the data, and the services of the variant of the switch, each with its id.
	QComboBox* continueServiceCombo() const { return m_continueServiceCombo; }
	/// The occurrence of the variant service that the train continues as.
	QSpinBox* continueOccurrenceEdit() const { return m_continueOccurrenceEdit; }

protected:
	/// Refreshes when the case settings or the services, which hold the timetable variants, change, and lists the incidents again
	/// when the scenarios change.
	void documentChanged(SceneDocument::ChangeKinds kinds) override;

private:
	// The selected scenario.
	const SceneScenario* scenario() const;
	// The switch in the selected row of the list, or null.
	const SceneTimetableSwitch* shownSwitch() const;
	// The end of the run in seconds, the end of a new switch and of one whose incident has no end.
	double runEndSeconds() const;
	// Lists the track closures of the selected scenario in the incident combo and keeps the chosen one where it still exists.
	void refreshIncidents();
	// Applies `mutate` to the switches of the selected scenario in one edit of the document and records that the scenario is
	// edited. False when the document refuses the edit.
	bool editSwitches(const QString& label, const std::function<void(std::vector<SceneTimetableSwitch>&)>& mutate);
	// As editSwitches(), for the switch in the selected row of the list, which there must be.
	bool editSelected(const QString& label, const std::function<void(SceneTimetableSwitch&)>& mutate);
	// Refreshes, says that the panel changed and selects `row`.
	void showEdited(int row);
	// Lists the transition rules of the shown switch again, keeping the selected row where it still exists.
	void refreshTransitions();
	// Shows the fields of the selected transition rule again.
	void updateTransitionDetail();
	// As editSelected(), for the selected transition rule of the selected switch, which there must be; then shows it again.
	void editTransition(const QString& label, const std::function<void(SceneTimetableTransition&)>& mutate);
	// As showEdited() for the selected switch, and then selects transition rule `row`.
	void showEditedTransition(int row);

	QListWidget* m_listWidget = nullptr;			 ///< See listWidget.
	QPushButton* m_addButton = nullptr;				 ///< See addButton.
	QPushButton* m_duplicateButton = nullptr;		 ///< See duplicateButton.
	QPushButton* m_deleteButton = nullptr;			 ///< See deleteButton.
	QComboBox* m_timetableCombo = nullptr;			 ///< See timetableCombo.
	QDoubleSpinBox* m_startEdit = nullptr;			 ///< See startEdit.
	QDoubleSpinBox* m_endEdit = nullptr;			 ///< See endEdit.
	QDoubleSpinBox* m_announceEdit = nullptr;		 ///< See announceEdit.
	QComboBox* m_incidentCombo = nullptr;			 ///< See incidentCombo.
	QPushButton* m_copyButton = nullptr;			 ///< See copyButton.
	QLabel* m_emptyStateLabel = nullptr;			 ///< See emptyStateLabel.
	QListWidget* m_transitionList = nullptr;		 ///< See transitionList.
	QPushButton* m_transitionAddButton = nullptr;	 ///< See transitionAddButton.
	QPushButton* m_transitionDeleteButton = nullptr; ///< See transitionDeleteButton.
	QComboBox* m_transitionServiceCombo = nullptr;	 ///< See transitionServiceCombo.
	QSpinBox* m_transitionOccurrenceEdit = nullptr;	 ///< See transitionOccurrenceEdit.
	QComboBox* m_transitionEndCombo = nullptr;		 ///< See transitionEndCombo.
	QComboBox* m_continueServiceCombo = nullptr;	 ///< See continueServiceCombo.
	QSpinBox* m_continueOccurrenceEdit = nullptr;	 ///< See continueOccurrenceEdit.
};

#endif // TIMETABLESWITCHPANEL_H
