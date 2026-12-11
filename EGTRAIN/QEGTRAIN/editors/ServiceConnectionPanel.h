#ifndef SERVICECONNECTIONPANEL_H
#define SERVICECONNECTIONPANEL_H

#include "editors/SceneEditorPanel.h"

#include <QString>

#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class ServiceConnectionSettingsPanel;

/// The rolling stock connections of the scene: a list to pick one, and the fields of the selected connection. A connection lets
/// the train of a service continue as another service at the last stop of the first, which is the first stop of the second, no
/// earlier than a minimum turnaround after its arrival: its own, or the default of the case that the general rolling stock
/// connection settings above the list show. It links each occurrence of the first service to the occurrence of the second that
/// the offset gives, or only the occurrences that it names.
class ServiceConnectionPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the widgets, empty until a loaded document is set.
	explicit ServiceConnectionPanel(QWidget* parent = nullptr);

	/// Puts the general rolling stock connection settings at the top of the panel, above the list, and first in the order in
	/// which Tab moves through the fields.
	void setSettingsWidget(ServiceConnectionSettingsPanel* settings);
	/// Lists the connections again and keeps the selected row where it still exists.
	void refresh() override;
	/// Takes the minimum time, the part, the occurrences and the offset that are being edited into the document.
	void commitPendingEditors() override;
	/// Shows the fields of the selected connection again.
	void updateDetail();

	/// Appends a connection from the first service to the second, or to the first in a scene with one service, at the last stop of
	/// the first, with a new unique id, and selects it.
	void addConnection();
	/// Deletes the selected connection and says in the status line that Undo restores it.
	void deleteConnection();
	/// Takes the arriving service at `index` of its combo, and its last stop as the station.
	void commitFromService(int index);
	/// Takes the leaving service at `index` of its combo.
	void commitToService(int index);
	/// Takes the station at `index` of the station combo.
	void commitStation(int index);
	/// Takes the own minimum time check box: unchecked, the case default for the component kind applies.
	void commitOwnTurnaround(bool own);
	/// Takes the minimum turnaround in seconds from its field.
	void commitTurnaround();
	/// Takes the occurrences from their field, such as "1, 3"; an empty field links every occurrence.
	void commitOccurrences();
	/// Takes the part position, counted from 1 at the front; 0 leaves it out.
	void commitPart();
	/// Takes the occurrence offset from its field.
	void commitOffset();

	/// The selected connection, or null when none is selected or the scene cannot be edited.
	const SceneRollingStockConnection* selectedConnection() const;

	/// The connections of the scene, one row each.
	QListWidget* listWidget() const { return m_listWidget; }
	/// The services of the scene, each with its id as the data: the one whose train arrives.
	QComboBox* fromServiceCombo() const { return m_fromServiceCombo; }
	/// The services of the scene, each with its id as the data: the one that the train continues as.
	QComboBox* toServiceCombo() const { return m_toServiceCombo; }
	/// The stations of the scene, each with its id as the data.
	QComboBox* stationCombo() const { return m_stationCombo; }
	/// Checked when the connection has its own minimum turnaround.
	QCheckBox* ownTurnaroundCheck() const { return m_ownTurnaroundCheck; }
	/// The minimum turnaround in seconds; it shows the default of the case while the check box is unchecked.
	QSpinBox* turnaroundEdit() const { return m_turnaroundEdit; }
	/// The occurrences of the arriving service that the connection links, separated by commas; empty for every occurrence.
	QLineEdit* occurrencesEdit() const { return m_occurrencesEdit; }
	/// The part position, counted from 1 at the front, or 0 for no part.
	QSpinBox* partEdit() const { return m_partEdit; }
	/// How many occurrences later the leaving occurrence comes than the arriving one.
	QSpinBox* offsetEdit() const { return m_offsetEdit; }
	/// The message above the fields while no connection is selected; hidden otherwise.
	QLabel* emptyStateLabel() const { return m_emptyStateLabel; }
	/// The button of addConnection().
	QPushButton* addButton() const { return m_addButton; }
	/// The button of deleteConnection().
	QPushButton* deleteButton() const { return m_deleteButton; }

protected:
	/// Refreshes when the case settings, the infrastructure or the services change.
	void documentChanged(SceneDocument::ChangeKinds kinds) override;

private:
	// The connection in the selected row of the list, or null.
	const SceneRollingStockConnection* shownConnection() const;
	// Applies `mutate` to the connection in the selected row, which there must be, in one edit of the document, then refreshes
	// and says that the panel changed. False when the document refuses the edit.
	bool editSelected(const QString& label, const std::function<void(SceneRollingStockConnection&)>& mutate);
	// Fills `combo` with the services of the scene and selects `id`, listed as missing when the scene lacks it.
	void fillServices(QComboBox* combo, const std::string& id) const;

	QListWidget* m_listWidget = nullptr;
	QPushButton* m_addButton = nullptr;
	QPushButton* m_deleteButton = nullptr;
	QComboBox* m_fromServiceCombo = nullptr;
	QComboBox* m_toServiceCombo = nullptr;
	QComboBox* m_stationCombo = nullptr;
	QCheckBox* m_ownTurnaroundCheck = nullptr;
	QSpinBox* m_turnaroundEdit = nullptr;
	QLineEdit* m_occurrencesEdit = nullptr;
	/// The optional position of this connection in a coupling or decoupling.
	QSpinBox* m_partEdit = nullptr;
	QSpinBox* m_offsetEdit = nullptr;
	QLabel* m_emptyStateLabel = nullptr;
};

#endif // SERVICECONNECTIONPANEL_H
