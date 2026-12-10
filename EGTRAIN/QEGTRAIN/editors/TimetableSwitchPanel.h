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

/// The timetable switches of the selected scenario: a list to pick one, and the fields of the selected switch. A switch runs a
/// timetable variant instead of the regular services that it replaces for the occurrences whose first planned departure lies from
/// its start up to its end, in seconds of the run. A button copies the times of a track closure of the scenario into the switch.
/// The scenario whose switches are shown is the one that the run selection names.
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
	/// Copies the start and the end of the incident chosen in the incident combo into the selected switch in one edit. An incident
	/// without an end lasts to the end of the run, which becomes the end of the switch.
	void copyIncidentTimes();

	/// The selected switch, or null when none is selected or the scene cannot be edited.
	const SceneTimetableSwitch* selectedSwitch() const;

	/// The switches of the selected scenario, one row each.
	QListWidget* listWidget() const { return m_listWidget; }
	/// The timetable variants of the scene, each with its id as the data. A variant that the scene lacks is shown as missing.
	QComboBox* timetableCombo() const { return m_timetableCombo; }
	/// The start of the switch, in seconds of the run.
	QDoubleSpinBox* startEdit() const { return m_startEdit; }
	/// The end of the switch, in seconds of the run.
	QDoubleSpinBox* endEdit() const { return m_endEdit; }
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

	QListWidget* m_listWidget = nullptr;	  ///< See listWidget.
	QPushButton* m_addButton = nullptr;		  ///< See addButton.
	QPushButton* m_duplicateButton = nullptr; ///< See duplicateButton.
	QPushButton* m_deleteButton = nullptr;	  ///< See deleteButton.
	QComboBox* m_timetableCombo = nullptr;	  ///< See timetableCombo.
	QDoubleSpinBox* m_startEdit = nullptr;	  ///< See startEdit.
	QDoubleSpinBox* m_endEdit = nullptr;	  ///< See endEdit.
	QComboBox* m_incidentCombo = nullptr;	  ///< See incidentCombo.
	QPushButton* m_copyButton = nullptr;	  ///< See copyButton.
	QLabel* m_emptyStateLabel = nullptr;	  ///< See emptyStateLabel.
};

#endif // TIMETABLESWITCHPANEL_H
