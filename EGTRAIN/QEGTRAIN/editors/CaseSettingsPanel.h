#ifndef CASESETTINGSPANEL_H
#define CASESETTINGSPANEL_H

#include "editors/SceneEditorPanel.h"

#include <QString>

#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSpinBox;

/// The scene-level values: name, description, base time (HH:MM:SS), duration in seconds, connection holding and, in the group
/// "Virtual coupling", the settings of levels 3 and 4. The other settings of the case have editors of their own: the
/// passenger settings, the dwell time model and the route choice model in the Passengers dock, the least connection times on
/// the Rolling stock connections tab, the buffer and recovery time in Timetable Generation and dwell control in Traffic
/// Management. Opening the panel never changes the model, and every edit takes the same path through commit().
class CaseSettingsPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the fields, disabled until a loaded document is set.
	explicit CaseSettingsPanel(QWidget* parent = nullptr);
	/// Lets go of the fields first, so that a field that loses the focus later in the teardown edits nothing.
	~CaseSettingsPanel() override;

	void refresh() override;
	/// Commits the text fields and the number field with the focus.
	void commitPendingEditors() override;
	/// Takes the values of the fields into the document, when one differs from what the field shows of the model, as one
	/// change "Edit case settings". The fields call it when editing finishes. A stored number outside the range of its
	/// field, which the field shows at the nearest limit, stays as it is until the user edits it. A duration that is set this
	/// way counts as given in the scene from then on. The list of services that couple is not taken here: a check in it is
	/// taken at once.
	void commit();

	/// Names the duration that the command line (-h) gives every run of the session, in a line above the fields. Without a
	/// number it is not overridden, and no line shows. The field keeps showing the value of the case.
	void setCommandLineOverrides(std::optional<double> durationSeconds);
	/// The line that names the command-line overrides; hidden while there are none.
	QLabel* overrideNotice() const { return m_overrideNotice; }

	/// The field of the scene name.
	QLineEdit* nameEdit() const { return m_nameEdit; }
	/// The field of the scene description.
	QLineEdit* descriptionEdit() const { return m_descriptionEdit; }
	/// The field of the base time, the clock time HH:MM:SS from which the run and the service, stop and incident times
	/// count. The text is stored as it is typed.
	QLineEdit* baseTimeEdit() const { return m_baseTimeEdit; }
	/// The field of the duration of the run in seconds, 0 or more.
	QDoubleSpinBox* durationSecondsEdit() const { return m_durationSecondsEdit; }
	/// The field of the virtual coupling distance in metres, 1 to 500.
	QDoubleSpinBox* couplingDistanceEdit() const { return m_couplingDistanceEdit; }
	/// The field of the virtual coupling speed tolerance in m/s, 0.01 to 10.
	QDoubleSpinBox* couplingSpeedToleranceEdit() const { return m_couplingSpeedToleranceEdit; }
	/// The field of the margin in metres of the ends of authority that trains report at levels 3 and 4, 1 to 500.
	QDoubleSpinBox* authorityMarginEdit() const { return m_authorityMarginEdit; }
	/// The field of the kind of safety margin at levels 3 and 4: Fixed, Time gap or Relative braking, with the key of
	/// safety_margin_kind as the data of each entry.
	QComboBox* safetyMarginKindCombo() const { return m_safetyMarginKindCombo; }
	/// The field of the time gap of the safety margin in seconds, 0 to 60; enabled only for the kind Time gap.
	QDoubleSpinBox* safetyMarginTimeGapEdit() const { return m_safetyMarginTimeGapEdit; }
	/// The field of the delay of the safety margin in seconds, 0 to 60; enabled only for the kind Relative braking.
	QDoubleSpinBox* safetyMarginDelayEdit() const { return m_safetyMarginDelayEdit; }
	/// The services of the case, each checked when its trains may couple virtually; with none checked every train may couple.
	/// A listed id that names no service of the case follows them, checked, so that it can be unchecked.
	QListWidget* couplingServiceList() const { return m_couplingServiceList; }
	/// The line under the list of services that says which trains may couple.
	QLabel* couplingServicesNote() const { return m_couplingServicesNote; }
	/// The check box that lets a train due to leave a stop wait for a late feeder train with transferring passengers.
	QCheckBox* connectionHoldingCheck() const { return m_connectionHoldingCheck; }
	/// The field of the longest that a train holds a connection, in seconds, 0 to 3600.
	QSpinBox* connectionHoldMaxEdit() const { return m_connectionHoldMaxEdit; }
	/// The field of the fewest transferring passengers for whom a train holds a connection, 1 to 100000.
	QSpinBox* connectionHoldMinPassengersEdit() const { return m_connectionHoldMinPassengersEdit; }

Q_SIGNALS:
	/// The base time of the model has been set to this text. Emitted before the document is marked changed.
	void baseTimeChanged(const QString& baseTime);

protected:
	/// Shows the services of the case again in the list of services that couple when another panel has changed them.
	void documentChanged(SceneDocument::ChangeKinds kinds) override;

private:
	/// Takes the checked services of the list into the document as one change "Edit case settings", when they differ from
	/// the services that couple in the model in more than their order. Only a check in the list calls it: the list always
	/// shows the model, so commit() and commitPendingEditors() never take it, and an edit of another panel, such as the
	/// rename of a service, is not undone by the list.
	void commitCouplingServices();
	/// Enables the time gap and delay fields of the safety margin for the kind that the combo shows, when a scene is loaded.
	void enableSafetyMarginFields();

	QLabel* m_overrideNotice = nullptr;
	QLineEdit* m_nameEdit = nullptr;
	QLineEdit* m_descriptionEdit = nullptr;
	QLineEdit* m_baseTimeEdit = nullptr;
	QDoubleSpinBox* m_durationSecondsEdit = nullptr;
	QDoubleSpinBox* m_couplingDistanceEdit = nullptr;
	QDoubleSpinBox* m_couplingSpeedToleranceEdit = nullptr;
	QDoubleSpinBox* m_authorityMarginEdit = nullptr;
	/// The kind of safety margin.
	QComboBox* m_safetyMarginKindCombo = nullptr;
	/// The time gap of the safety margin in seconds.
	QDoubleSpinBox* m_safetyMarginTimeGapEdit = nullptr;
	/// The delay of the safety margin in seconds.
	QDoubleSpinBox* m_safetyMarginDelayEdit = nullptr;
	QListWidget* m_couplingServiceList = nullptr;
	QLabel* m_couplingServicesNote = nullptr;
	/// Enables connection holding for this case.
	QCheckBox* m_connectionHoldingCheck = nullptr;
	/// Maximum wait in seconds.
	QSpinBox* m_connectionHoldMaxEdit = nullptr;
	/// Minimum number of transfers from one feeder.
	QSpinBox* m_connectionHoldMinPassengersEdit = nullptr;
};

#endif // CASESETTINGSPANEL_H
