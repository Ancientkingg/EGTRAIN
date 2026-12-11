#ifndef DWELLMODELPANEL_H
#define DWELLMODELPANEL_H

#include "editors/SceneEditorPanel.h"
#include "scene/PassengerDwellModel.h"

#include <array>
#include <cstddef>

class QAbstractSpinBox;
class QDoubleSpinBox;
class QPushButton;
class QSpinBox;

/// The Dwell Time Model tab of the Passengers dock: the coefficients of Gibson's dwell time model (beta0 to beta7) and its
/// three crowding thresholds, with Restore defaults. Opening the panel never changes the model, and every edit of a field
/// takes the same path through commit().
class DwellModelPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the fields, disabled until a loaded document is set.
	explicit DwellModelPanel(QWidget* parent = nullptr);
	/// Lets go of the fields first, so that a field that loses the focus later in the teardown edits nothing.
	~DwellModelPanel() override;

	/// Shows the dwell model of the case in the fields, the defaults where the case sets none.
	void refresh() override;
	/// Commits the number field with the focus.
	void commitPendingEditors() override;
	/// Takes the values of the fields into the document, when one differs from what the field shows of the model, as one
	/// change "Edit case settings". An edited coefficient stores all eight, and an edited threshold only that threshold. A
	/// stored number outside the range of its field, which the field shows at the nearest limit, stays as it is until the
	/// user edits it.
	void commit();

	/// The field of coefficient `beta` (beta0 to beta7) of the dwell model, 0 to kMaxPassengerDwellCoefficient. A case that
	/// gives no coefficients shows kDefaultPassengerDwellCoefficients, and the first edit stores all eight.
	QDoubleSpinBox* coefficientEdit(std::size_t beta) const { return m_coefficientEdits.at(beta); }
	/// The field of the share of its capacity above which a platform is crowded, 0 to 1.
	QDoubleSpinBox* platformCrowdingEdit() const { return m_platformCrowdingEdit; }
	/// The field of the share of its capacity above which a train is crowded on board, the max allowed onboard occupancy
	/// rate, 0 to 1.
	QDoubleSpinBox* onboardCrowdingEdit() const { return m_onboardCrowdingEdit; }
	/// The field of the number of boarding passengers above which a car is crowded, 0 or more.
	QSpinBox* carBoardingEdit() const { return m_carBoardingEdit; }
	/// The button that gives the dwell model its defaults again (restoreDefaults).
	QPushButton* restoreButton() const { return m_restoreButton; }

private:
	/// Leaves the four dwell model keys out of the case, so that it uses the defaults again, as one change "Restore dwell
	/// model defaults". Nothing changes when the case sets none of them.
	void restoreDefaults();
	/// The number fields of the panel, which commit their edit, commit the text being typed in them and let go of the panel
	/// first.
	std::array<QAbstractSpinBox*, kPassengerDwellCoefficientCount + 3> numberFields() const;

	/// The fields of the coefficients beta0 to beta7.
	std::array<QDoubleSpinBox*, kPassengerDwellCoefficientCount> m_coefficientEdits{};
	QDoubleSpinBox* m_platformCrowdingEdit = nullptr;
	QDoubleSpinBox* m_onboardCrowdingEdit = nullptr;
	QSpinBox* m_carBoardingEdit = nullptr;
	QPushButton* m_restoreButton = nullptr;
};

#endif // DWELLMODELPANEL_H
