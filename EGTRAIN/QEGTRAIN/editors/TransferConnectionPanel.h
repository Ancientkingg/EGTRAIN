#ifndef TRANSFERCONNECTIONPANEL_H
#define TRANSFERCONNECTIONPANEL_H

#include "editors/SceneEditorPanel.h"

#include <QString>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;

/// The transfer connections of the scene: the max transfer connection time of the case, a list to pick a connection, and the
/// fields of the selected one. A transfer connection lets the train of the connecting service wait at a station for the train of
/// the feeder service, up to its own max wait or the case time, so that passengers can change. It pairs each occurrence of the
/// connecting service with the occurrence of the feeder that the offset gives, or only the occurrences that it names.
class TransferConnectionPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the widgets, empty until a loaded document is set.
	explicit TransferConnectionPanel(QWidget* parent = nullptr);

	/// Shows the case time and lists the connections again, keeping the selected row where it still exists.
	void refresh() override;
	/// Takes the times, the occurrences and the offset that are being edited into the document.
	void commitPendingEditors() override;
	/// Shows the fields of the selected connection again.
	void updateDetail();

	/// Appends a connection in which the second service waits for the first, or the first for itself in a scene with one service,
	/// at the first stop of the waiting service where the feeder also calls, with a new unique id, and selects it.
	void addConnection();
	/// Deletes the selected connection and says in the status line that Undo restores it.
	void deleteConnection();
	/// Takes the max transfer connection time of the case from its field.
	void commitCaseMaxWait();
	/// Takes the feeder service at `index` of its combo.
	void commitFromService(int index);
	/// Takes the connecting service at `index` of its combo.
	void commitToService(int index);
	/// Takes the station at `index` of the station combo.
	void commitStation(int index);
	/// Takes the own max wait check box: unchecked, the max transfer connection time of the case applies.
	void commitOwnMaxWait(bool own);
	/// Takes the own max wait in seconds from its field.
	void commitMaxWait();
	/// Takes the occurrences from their field, such as "1, 3"; an empty field lets every occurrence wait.
	void commitOccurrences();
	/// Takes the occurrence offset from its field.
	void commitOffset();

	/// The selected connection, or null when none is selected or the scene cannot be edited.
	const SceneTransferConnection* selectedConnection() const;

	/// The max transfer connection time of the case in seconds, which a connection without its own max wait uses.
	QSpinBox* caseMaxWaitEdit() const { return m_caseMaxWaitEdit; }
	/// The transfer connections of the scene, one row each.
	QListWidget* listWidget() const { return m_listWidget; }
	/// The services of the scene, each with its id as the data: the one whose train passengers leave.
	QComboBox* fromServiceCombo() const { return m_fromServiceCombo; }
	/// The services of the scene, each with its id as the data: the one whose train waits.
	QComboBox* toServiceCombo() const { return m_toServiceCombo; }
	/// The stations of the scene, each with its id as the data.
	QComboBox* stationCombo() const { return m_stationCombo; }
	/// Checked when the connection has its own max wait.
	QCheckBox* ownMaxWaitCheck() const { return m_ownMaxWaitCheck; }
	/// The own max wait in seconds; it shows the case time while the check box is unchecked.
	QSpinBox* maxWaitEdit() const { return m_maxWaitEdit; }
	/// The occurrences of the connecting service that wait, separated by commas; empty for every occurrence.
	QLineEdit* occurrencesEdit() const { return m_occurrencesEdit; }
	/// How many occurrences later the feeder occurrence comes than the waiting one.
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
	/// The connection in the selected row of the list, or null.
	const SceneTransferConnection* shownConnection() const;
	/// Applies `mutate` to the connection in the selected row, which there must be, in one edit of the document, then refreshes
	/// and says that the panel changed. False when the document refuses the edit.
	bool editSelected(const QString& label, const std::function<void(SceneTransferConnection&)>& mutate);
	/// Fills `combo` with the services of the scene and selects `id`, listed as missing when the scene lacks it.
	void fillServices(QComboBox* combo, const std::string& id) const;

	QSpinBox* m_caseMaxWaitEdit = nullptr;	 ///< The field of caseMaxWaitEdit().
	QListWidget* m_listWidget = nullptr;	 ///< The list of listWidget().
	QPushButton* m_addButton = nullptr;		 ///< The button of addButton().
	QPushButton* m_deleteButton = nullptr;	 ///< The button of deleteButton().
	QComboBox* m_fromServiceCombo = nullptr; ///< The combo of fromServiceCombo().
	QComboBox* m_toServiceCombo = nullptr;	 ///< The combo of toServiceCombo().
	QComboBox* m_stationCombo = nullptr;	 ///< The combo of stationCombo().
	QCheckBox* m_ownMaxWaitCheck = nullptr;	 ///< The check box of ownMaxWaitCheck().
	QSpinBox* m_maxWaitEdit = nullptr;		 ///< The field of maxWaitEdit().
	QLineEdit* m_occurrencesEdit = nullptr;	 ///< The field of occurrencesEdit().
	QSpinBox* m_offsetEdit = nullptr;		 ///< The field of offsetEdit().
	QLabel* m_emptyStateLabel = nullptr;	 ///< The label of emptyStateLabel().
};

#endif // TRANSFERCONNECTIONPANEL_H
