#ifndef PASSENGERSETTINGSPANEL_H
#define PASSENGERSETTINGSPANEL_H

#include "editors/SceneEditorPanel.h"

#include <array>

class QAbstractSpinBox;
class QComboBox;
class QDoubleSpinBox;
class QRadioButton;
class QSpinBox;

/// The General tab of the Passengers dock: in the group "General passenger settings", the passenger preference settings of
/// the case. They are the walking time across platforms, the longest waits for a late service and with no journey option, the
/// average mass of a passenger, whether the brakes of the trains adapt to the load, the arrival times at the origin platform,
/// whether passengers join the waiting queue on a full platform and whether a run records the journey details of every
/// passenger. Opening the panel never changes the model, and every edit takes the same path through commit().
class PassengerSettingsPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the fields, disabled until a loaded document is set.
	explicit PassengerSettingsPanel(QWidget* parent = nullptr);
	/// Lets go of the fields first, so that a field that loses the focus later in the teardown edits nothing.
	~PassengerSettingsPanel() override;

	/// Shows the settings of the case in the fields.
	void refresh() override;
	/// Commits the number field with the focus.
	void commitPendingEditors() override;
	/// Takes the values of the fields into the document, when one differs from what the field shows of the model, as one
	/// change "Edit case settings". The fields call it when editing finishes. A stored number outside the range of its
	/// field, which the field shows at the nearest limit, stays as it is until the user edits it.
	void commit();

	/// The field of the walking time of a passenger at a transfer, in seconds per platform number of difference, 0 to
	/// kMaxPassengerWalkingSeconds.
	QSpinBox* walkingSecondsEdit() const { return m_walkingSecondsEdit; }
	/// The field of the delay in seconds up to which a passenger waits for the planned train, 0 to
	/// kMaxPassengerLateThresholdSeconds.
	QSpinBox* lateThresholdEdit() const { return m_lateThresholdEdit; }
	/// The field of the seconds that a passenger with no train to its destination waits before it leaves, 0 to
	/// kMaxPassengerNoRouteWaitSeconds.
	QSpinBox* noRouteWaitEdit() const { return m_noRouteWaitEdit; }
	/// The field of the average mass in kg of a passenger, which a train carries for each passenger on board, 0 to
	/// kMaxPassengerMassKg.
	QDoubleSpinBox* passengerMassEdit() const { return m_passengerMassEdit; }
	/// The choice Yes (`yes` true) or No of "Do the brakes adapt to the load?": whether a train with passengers keeps the braking
	/// deceleration of its units (passenger_brakes_adapt_to_load).
	QRadioButton* brakesAdaptRadio(bool yes) const { return yes ? m_brakesAdaptYes : m_brakesAdaptNo; }
	/// The field of the arrival times of demand passengers at their origin platform, Deterministic or Random, with the key of
	/// passenger_demand_arrivals (`even` or `random`) as the data of each entry.
	QComboBox* demandArrivalsCombo() const { return m_demandArrivalsCombo; }
	/// The choice Yes (`yes` true) or No of "Join the waiting queue even on a full platform". No keeps the passengers who
	/// would exceed the capacity of their platform at the station entrance (passenger_platform_capacity_limit true).
	QRadioButton* fullPlatformQueueRadio(bool yes) const { return yes ? m_fullPlatformQueueYes : m_fullPlatformQueueNo; }
	/// The choice Yes (`yes` true) or No of "Visualize real-time journey details": whether a run records what each passenger
	/// does (passenger_history `on` or `off`).
	QRadioButton* journeyDetailsRadio(bool yes) const { return yes ? m_journeyDetailsYes : m_journeyDetailsNo; }

private:
	/// The number fields of the panel, which commit their edit, commit the text being typed in them and let go of the panel
	/// first.
	std::array<QAbstractSpinBox*, 4> numberFields() const;

	QSpinBox* m_walkingSecondsEdit = nullptr;
	QSpinBox* m_lateThresholdEdit = nullptr;
	QSpinBox* m_noRouteWaitEdit = nullptr;
	QDoubleSpinBox* m_passengerMassEdit = nullptr;
	QRadioButton* m_brakesAdaptYes = nullptr;
	QRadioButton* m_brakesAdaptNo = nullptr;
	QComboBox* m_demandArrivalsCombo = nullptr;
	QRadioButton* m_fullPlatformQueueYes = nullptr;
	QRadioButton* m_fullPlatformQueueNo = nullptr;
	QRadioButton* m_journeyDetailsYes = nullptr;
	QRadioButton* m_journeyDetailsNo = nullptr;
};

#endif // PASSENGERSETTINGSPANEL_H
