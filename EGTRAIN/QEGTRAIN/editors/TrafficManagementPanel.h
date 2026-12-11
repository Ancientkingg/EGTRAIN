#ifndef TRAFFICMANAGEMENTPANEL_H
#define TRAFFICMANAGEMENTPANEL_H

#include "editors/SceneEditorPanel.h"

#include <array>

class QAbstractSpinBox;
class QCheckBox;
class QDoubleSpinBox;

/// The Traffic Management editor: in the group "Dwell time control", the switch and the four values of the dwell control of
/// trains, which closes the doors of a late train early and holds a train that runs too close behind the train ahead.
/// Opening the panel never changes the model, and every edit takes the same path through commit().
class TrafficManagementPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the fields, disabled until a loaded document is set.
	explicit TrafficManagementPanel(QWidget* parent = nullptr);
	/// Lets go of the fields first, so that a field that loses the focus later in the teardown edits nothing.
	~TrafficManagementPanel() override;

	/// Shows the dwell control of the case in the fields.
	void refresh() override;
	/// Commits the number field with the focus.
	void commitPendingEditors() override;
	/// Takes the values of the fields into the document, when one differs from what the field shows of the model, as one
	/// change "Edit case settings". A stored number outside the range of its field, which the field shows at the nearest
	/// limit, stays as it is until the user edits it.
	void commit();

	/// The check box that switches the dwell control of trains on.
	QCheckBox* dwellControlCheck() const { return m_dwellControlCheck; }
	/// The field of the least dwell in seconds when dwell control shortens a dwell, kMinDwellControlSeconds to
	/// kMaxDwellControlSeconds.
	QDoubleSpinBox* dwellControlMinEdit() const { return m_dwellControlMinEdit; }
	/// The field of the most hold in seconds when dwell control extends a dwell, kMinDwellControlSeconds to
	/// kMaxDwellControlSeconds.
	QDoubleSpinBox* dwellControlMaxHoldEdit() const { return m_dwellControlMaxHoldEdit; }
	/// The field of the share of the scheduled headway below which dwell control holds a train, 0 to 1.
	QDoubleSpinBox* dwellControlHeadwayFractionEdit() const { return m_dwellControlHeadwayFractionEdit; }
	/// The field of the arrival lateness in seconds above which dwell control may shorten a dwell, kMinDwellControlSeconds
	/// to kMaxDwellControlSeconds.
	QDoubleSpinBox* dwellControlLateThresholdEdit() const { return m_dwellControlLateThresholdEdit; }

private:
	/// The number fields of the panel, which commit their edit, commit the text being typed in them and let go of the panel
	/// first.
	std::array<QAbstractSpinBox*, 4> numberFields() const;

	QCheckBox* m_dwellControlCheck = nullptr;
	QDoubleSpinBox* m_dwellControlMinEdit = nullptr;
	QDoubleSpinBox* m_dwellControlMaxHoldEdit = nullptr;
	QDoubleSpinBox* m_dwellControlHeadwayFractionEdit = nullptr;
	QDoubleSpinBox* m_dwellControlLateThresholdEdit = nullptr;
};

#endif // TRAFFICMANAGEMENTPANEL_H
