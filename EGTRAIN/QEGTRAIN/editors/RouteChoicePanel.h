#ifndef ROUTECHOICEPANEL_H
#define ROUTECHOICEPANEL_H

#include "editors/SceneEditorPanel.h"

#include <array>
#include <utility>

class QAbstractSpinBox;
class QDoubleSpinBox;
class QSpinBox;

/// The Route Choice Model tab of the Passengers dock: the most transfers of a journey and the weights by which passengers
/// compare routes. Opening the panel never changes the model, and every edit takes the same path through commit().
class RouteChoicePanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the fields, disabled until a loaded document is set.
	explicit RouteChoicePanel(QWidget* parent = nullptr);
	/// Lets go of the fields first, so that a field that loses the focus later in the teardown edits nothing.
	~RouteChoicePanel() override;

	/// Shows the route choice settings of the case in the fields.
	void refresh() override;
	/// Commits the number field with the focus.
	void commitPendingEditors() override;
	/// Takes the values of the fields into the document, when one differs from what the field shows of the model, as one
	/// change "Edit case settings". A stored number outside the range of its field, which the field shows at the nearest
	/// limit, stays as it is until the user edits it.
	void commit();

	/// The field of the most transfers that a live passenger journey plans, 0 to kMaxPassengerMaxTransfers.
	QSpinBox* maxTransfersEdit() const { return m_maxTransfersEdit; }
	/// The field of the weight of a second on board of a train, 0 to kMaxPassengerTimeWeight.
	QDoubleSpinBox* inVehicleWeightEdit() const { return m_inVehicleWeightEdit; }
	/// The field of the weight of a second of waiting on a platform, 0 to kMaxPassengerTimeWeight.
	QDoubleSpinBox* waitingWeightEdit() const { return m_waitingWeightEdit; }
	/// The field of the weight of a second of walking between two platforms, 0 to kMaxPassengerTimeWeight.
	QDoubleSpinBox* walkingWeightEdit() const { return m_walkingWeightEdit; }
	/// The field of the seconds that a transfer counts as, 0 to kMaxPassengerTransferPenaltySeconds.
	QDoubleSpinBox* transferPenaltyEdit() const { return m_transferPenaltyEdit; }
	/// The field of the factor on the in-vehicle weight on a crowded train, kMinPassengerCrowdingWeight to
	/// kMaxPassengerCrowdingWeight.
	QDoubleSpinBox* crowdingWeightEdit() const { return m_crowdingWeightEdit; }

private:
	/// The number fields of the panel, which commit their edit, commit the text being typed in them and let go of the panel
	/// first.
	std::array<QAbstractSpinBox*, 6> numberFields() const;
	/// The weight fields, each with the setting of the case that it shows.
	std::array<std::pair<QDoubleSpinBox*, double SceneSimulationSettings::*>, 5> weightFields() const;

	QSpinBox* m_maxTransfersEdit = nullptr;
	QDoubleSpinBox* m_inVehicleWeightEdit = nullptr;
	QDoubleSpinBox* m_waitingWeightEdit = nullptr;
	QDoubleSpinBox* m_walkingWeightEdit = nullptr;
	QDoubleSpinBox* m_transferPenaltyEdit = nullptr;
	QDoubleSpinBox* m_crowdingWeightEdit = nullptr;
};

#endif // ROUTECHOICEPANEL_H
