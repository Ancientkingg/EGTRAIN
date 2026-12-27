#ifndef VIRTUALCOUPLINGPANEL_H
#define VIRTUALCOUPLINGPANEL_H

#include "editors/SceneEditorPanel.h"

#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;

/// The settings of levels 3 and 4, at the bottom of the tab Signalling System of the Signalling dock: a line that says where
/// they apply, then the group "Virtual coupling" with the coupling distance, the speed tolerance, the authority margin, the
/// kind of safety margin with the settings of the kinds, and the services whose trains couple. Opening the panel never changes
/// the model, and every edit of a number or the kind takes the same path through commit().
class VirtualCouplingPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the fields, disabled until a loaded document is set.
	explicit VirtualCouplingPanel(QWidget* parent = nullptr);
	/// Lets go of the fields first, so that a field that loses the focus later in the teardown edits nothing.
	~VirtualCouplingPanel() override;

	/// Shows the settings of the case in the fields and the services of the case in the list.
	void refresh() override;
	/// Commits the number field with the focus.
	void commitPendingEditors() override;
	/// Takes the numbers and the kind of safety margin into the document, when one differs from what the field shows of the
	/// model, as one change "Edit case settings". A stored number outside the range of its field, which the field shows at the
	/// nearest limit, stays as it is until the user edits it. The list of services that couple is not taken here: a check in
	/// it is taken at once.
	void commit();

	/// The line above the group that says that the settings apply at levels 3 and 4.
	QLabel* levelNote() const { return m_levelNote; }
	/// The field of the virtual coupling distance in metres, 1 to 500.
	QDoubleSpinBox* couplingDistanceEdit() const { return m_couplingDistanceEdit; }
	/// The field of the virtual coupling speed tolerance in m/s, 0.01 to 10.
	QDoubleSpinBox* couplingSpeedToleranceEdit() const { return m_couplingSpeedToleranceEdit; }
	/// The field of the margin in metres of the ends of authority that trains report at levels 3 and 4, 1 to 500.
	QDoubleSpinBox* authorityMarginEdit() const { return m_authorityMarginEdit; }
	/// The field of the kind of safety margin at levels 3 and 4: Fixed, Time gap, Relative braking or Dynamic (risk factors), with
	/// the key of safety_margin_kind as the data of each entry.
	QComboBox* safetyMarginKindCombo() const { return m_safetyMarginKindCombo; }
	/// The field of the time gap of the safety margin in seconds, 0 to 60; enabled only while the case or a scenario has the
	/// kind Time gap.
	QDoubleSpinBox* safetyMarginTimeGapEdit() const { return m_safetyMarginTimeGapEdit; }
	/// The field of the delay of the safety margin in seconds, 0 to 60; enabled only while the case or a scenario has the kind
	/// Relative braking.
	QDoubleSpinBox* safetyMarginDelayEdit() const { return m_safetyMarginDelayEdit; }
	/// The field of the communication delay in seconds, 0 to 60; this one and the four after it are enabled only while the case or a
	/// scenario has the kind Dynamic (risk factors).
	QDoubleSpinBox* communicationDelayEdit() const { return m_communicationDelayEdit; }
	/// The field of the control delay in seconds of the trains whose units give none, 0 to 60.
	QDoubleSpinBox* controlDelayEdit() const { return m_controlDelayEdit; }
	/// The field of the odometer error in metres at a signal, 0 to 100.
	QDoubleSpinBox* odometerErrorEdit() const { return m_odometerErrorEdit; }
	/// The field of the share of the distance since the last signal that the odometer error grows by, 0 to 1.
	QDoubleSpinBox* odometerErrorShareEdit() const { return m_odometerErrorShareEdit; }
	/// The field of the error in metres of satellite positioning, 0 to 100.
	QDoubleSpinBox* gnssErrorEdit() const { return m_gnssErrorEdit; }
	/// The services of the case, each checked when its trains may couple virtually; with none checked every train may couple.
	/// A listed id that names no service of the case follows them, checked, so that it can be unchecked.
	QListWidget* couplingServiceList() const { return m_couplingServiceList; }
	/// The line under the list of services that says which trains may couple.
	QLabel* couplingServicesNote() const { return m_couplingServicesNote; }

protected:
	/// Shows the services of the case again in the list of services that couple when another panel has changed them, and enables
	/// the time gap and the delay again when the scenarios have changed.
	void documentChanged(SceneDocument::ChangeKinds kinds) override;

private:
	/// A number field of the panel.
	struct NumberField {
		QDoubleSpinBox* edit = nullptr;						 ///< The field.
		double SceneSimulationSettings::* setting = nullptr; ///< The setting that it shows and edits.
		const char* marginKind = nullptr;					 ///< The kind of safety margin that alone uses the setting, or null.
	};

	/// Takes the checked services of the list into the document as one change "Edit case settings", when they differ from
	/// the services that couple in the model in more than their order. Only a check in the list calls it: the list always
	/// shows the model, so commit() and commitPendingEditors() never take it, and an edit of another panel, such as the
	/// rename of a service, is not undone by the list.
	void commitCouplingServices();
	/// Enables the fields that only one kind of safety margin uses while the combo or a scenario of the case has that kind.
	void enableSafetyMarginFields();

	/// The number fields, which commit their edit, commit the text being typed in them and let go of the panel first.
	std::vector<NumberField> m_numberFields;
	/// The line of levelNote().
	QLabel* m_levelNote = nullptr;
	/// The coupling distance in metres.
	QDoubleSpinBox* m_couplingDistanceEdit = nullptr;
	/// The speed tolerance in m/s.
	QDoubleSpinBox* m_couplingSpeedToleranceEdit = nullptr;
	/// The authority margin in metres.
	QDoubleSpinBox* m_authorityMarginEdit = nullptr;
	/// The kind of safety margin.
	QComboBox* m_safetyMarginKindCombo = nullptr;
	/// The time gap of the safety margin in seconds.
	QDoubleSpinBox* m_safetyMarginTimeGapEdit = nullptr;
	/// The delay of the safety margin in seconds.
	QDoubleSpinBox* m_safetyMarginDelayEdit = nullptr;
	/// The communication delay in seconds.
	QDoubleSpinBox* m_communicationDelayEdit = nullptr;
	/// The control delay in seconds.
	QDoubleSpinBox* m_controlDelayEdit = nullptr;
	/// The odometer error in metres.
	QDoubleSpinBox* m_odometerErrorEdit = nullptr;
	/// The share of the distance in the odometer error.
	QDoubleSpinBox* m_odometerErrorShareEdit = nullptr;
	/// The error of satellite positioning in metres.
	QDoubleSpinBox* m_gnssErrorEdit = nullptr;
	/// The services that couple.
	QListWidget* m_couplingServiceList = nullptr;
	/// The line under the services.
	QLabel* m_couplingServicesNote = nullptr;
};

#endif // VIRTUALCOUPLINGPANEL_H
