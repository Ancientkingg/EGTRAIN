#ifndef CASESETTINGSPANEL_H
#define CASESETTINGSPANEL_H

#include "editors/SceneEditorPanel.h"
#include "scene/PassengerDwellModel.h"

#include <QString>

#include <array>
#include <cstddef>
#include <optional>
#include <utility>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;

/// The scene-level values: name, description, base time (HH:MM:SS), duration and buffer time in seconds, recovery time in
/// percent, the passenger settings, in the group "Dwell model" the coefficients and crowding thresholds of the passenger dwell
/// model, in the group "Route choice" the weights by which passengers choose a route, and, in the group "Virtual coupling", the
/// settings of levels 3 and 4. Opening the panel never
/// changes the model, and every edit takes the same path through commit().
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
	/// field, which the field shows at the nearest limit, stays as it is until the user edits it. A duration, buffer or
	/// recovery value that is set this way counts as given in the scene from then on. The list of services that couple is
	/// not taken here: a check in it is taken at once.
	void commit();

	/// Names the values that the command line (-h, -b and -c) replaces in every run of the session, in a line above the
	/// fields. A value without a number is not overridden, and no line shows when none is. The fields keep showing the
	/// values of the case.
	void setCommandLineOverrides(std::optional<double> durationSeconds, std::optional<double> bufferSeconds,
		std::optional<double> recoveryPercent);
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
	/// The field of the buffer time in seconds, 0 or more.
	QDoubleSpinBox* bufferSecondsEdit() const { return m_bufferSecondsEdit; }
	/// The field of the recovery time in percent, 0 or more.
	QDoubleSpinBox* recoveryPercentEdit() const { return m_recoveryPercentEdit; }
	/// The field of the default minimum turnaround of the rolling stock connections in seconds, 0 to kMaxTurnaroundSeconds.
	QSpinBox* turnaroundSecondsEdit() const { return m_turnaroundSecondsEdit; }
	/// The default minimum split time in seconds, 0 to kMaxTurnaroundSeconds.
	QSpinBox* splitSecondsEdit() const { return m_splitSecondsEdit; }
	/// The default minimum join time in seconds, 0 to kMaxTurnaroundSeconds.
	QSpinBox* joinSecondsEdit() const { return m_joinSecondsEdit; }
	/// The field of the most transfers that a live passenger journey plans, 0 to 10.
	QSpinBox* maxTransfersEdit() const { return m_maxTransfersEdit; }
	/// The field of the walking time in seconds per platform of difference at a transfer.
	QSpinBox* walkingSecondsEdit() const { return m_walkingSecondsEdit; }
	/// The field of the delay in seconds up to which passengers plan on the planned times of a train, 0 to 3600.
	QSpinBox* lateThresholdEdit() const { return m_lateThresholdEdit; }
	/// The field of the seconds that a passenger with no train to its destination waits before it leaves, 0 to 86400.
	QSpinBox* noRouteWaitEdit() const { return m_noRouteWaitEdit; }
	/// The field of the weight of a second on board of a train in the route choice of passengers, 0 to 10.
	QDoubleSpinBox* inVehicleWeightEdit() const { return m_inVehicleWeightEdit; }
	/// The field of the weight of a second of waiting on a platform in the route choice of passengers, 0 to 10.
	QDoubleSpinBox* waitingWeightEdit() const { return m_waitingWeightEdit; }
	/// The field of the weight of a second of walking between two platforms in the route choice of passengers, 0 to 10.
	QDoubleSpinBox* walkingWeightEdit() const { return m_walkingWeightEdit; }
	/// The field of the cost in seconds of a transfer in the route choice of passengers, 0 to 3600.
	QDoubleSpinBox* transferPenaltyEdit() const { return m_transferPenaltyEdit; }
	/// The field of the factor on the in-vehicle weight on a crowded train in the route choice of passengers, 1 to 10.
	QDoubleSpinBox* crowdingWeightEdit() const { return m_crowdingWeightEdit; }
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
	/// The field of the arrival pattern of demand passengers, Even or Random.
	QComboBox* demandArrivalsCombo() const { return m_demandArrivalsCombo; }
	/// The check box that enforces platform passenger capacity at station entrances.
	QCheckBox* platformCapacityLimitCheck() const { return m_platformCapacityLimitCheck; }
	/// The field of the passenger history, On or Off.
	QComboBox* passengerHistoryCombo() const { return m_passengerHistoryCombo; }
	/// The check box that lets a train due to leave a stop wait for a late feeder train with transferring passengers.
	QCheckBox* connectionHoldingCheck() const { return m_connectionHoldingCheck; }
	/// The field of the longest that a train holds a connection, in seconds, 0 to 3600.
	QSpinBox* connectionHoldMaxEdit() const { return m_connectionHoldMaxEdit; }
	/// The field of the fewest transferring passengers for whom a train holds a connection, 1 to 100000.
	QSpinBox* connectionHoldMinPassengersEdit() const { return m_connectionHoldMinPassengersEdit; }
	/// The check box that enables automatic dwell control.
	QCheckBox* dwellControlCheck() const { return m_dwellControlCheck; }
	/// The field of the minimum dwell time in seconds when dwell control shortens a dwell, 0 to 3600.
	QDoubleSpinBox* dwellControlMinEdit() const { return m_dwellControlMinEdit; }
	/// The field of the maximum hold time in seconds when dwell control extends a dwell, 0 to 3600.
	QDoubleSpinBox* dwellControlMaxHoldEdit() const { return m_dwellControlMaxHoldEdit; }
	/// The field of the target headway fraction below which dwell control holds a train, 0 to 1.
	QDoubleSpinBox* dwellControlHeadwayFractionEdit() const { return m_dwellControlHeadwayFractionEdit; }
	/// The field of the arrival lateness in seconds above which dwell control may shorten a dwell, 0 to 3600.
	QDoubleSpinBox* dwellControlLateThresholdEdit() const { return m_dwellControlLateThresholdEdit; }
	/// The field of coefficient `beta` (beta0 to beta7) of the passenger dwell model, 0 to 1,000,000. A case that gives no
	/// coefficients shows kDefaultPassengerDwellCoefficients, and the first edit stores all eight.
	QDoubleSpinBox* dwellCoefficientEdit(std::size_t beta) const { return m_dwellCoefficientEdits.at(beta); }
	/// The field of the share of its capacity above which a platform is crowded in the dwell model, 0 to 1.
	QDoubleSpinBox* platformCrowdingEdit() const { return m_platformCrowdingEdit; }
	/// The field of the share of its capacity above which a train is crowded on board, 0 to 1.
	QDoubleSpinBox* onboardCrowdingEdit() const { return m_onboardCrowdingEdit; }
	/// The field of the number of boarding passengers above which a car is crowded in the dwell model, 0 or more.
	QSpinBox* carBoardingEdit() const { return m_carBoardingEdit; }
	/// The button that gives the dwell model its defaults again (restoreDwellModelDefaults).
	QPushButton* dwellModelRestoreButton() const { return m_dwellModelRestoreButton; }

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
	/// The number fields of the group "Route choice", each with the setting of the case that it shows.
	std::array<std::pair<QDoubleSpinBox*, double SceneSimulationSettings::*>, 5> routeFields() const;
	/// Shows the dwell model of `settings` in the fields of the group "Dwell model", the defaults where the case sets none.
	void showDwellModel(const SceneSimulationSettings& settings, bool loaded);
	/// Leaves the four dwell model keys out of the case, so that it uses the defaults again, as one change "Restore dwell
	/// model defaults". Nothing changes when the case sets none of them.
	void restoreDwellModelDefaults();
	/// Enables the time gap and delay fields of the safety margin for the kind that the combo shows, when a scene is loaded.
	void enableSafetyMarginFields();

	QLabel* m_overrideNotice = nullptr;
	QLineEdit* m_nameEdit = nullptr;
	QLineEdit* m_descriptionEdit = nullptr;
	QLineEdit* m_baseTimeEdit = nullptr;
	QDoubleSpinBox* m_durationSecondsEdit = nullptr;
	QDoubleSpinBox* m_bufferSecondsEdit = nullptr;
	QDoubleSpinBox* m_recoveryPercentEdit = nullptr;
	QSpinBox* m_turnaroundSecondsEdit = nullptr;
	/// The minimum time for a split without a connection override.
	QSpinBox* m_splitSecondsEdit = nullptr;
	/// The minimum time for a join without a connection override.
	QSpinBox* m_joinSecondsEdit = nullptr;
	QSpinBox* m_maxTransfersEdit = nullptr;
	QSpinBox* m_walkingSecondsEdit = nullptr;
	QSpinBox* m_lateThresholdEdit = nullptr;
	QSpinBox* m_noRouteWaitEdit = nullptr;
	QDoubleSpinBox* m_inVehicleWeightEdit = nullptr;
	QDoubleSpinBox* m_waitingWeightEdit = nullptr;
	QDoubleSpinBox* m_walkingWeightEdit = nullptr;
	QDoubleSpinBox* m_transferPenaltyEdit = nullptr;
	QDoubleSpinBox* m_crowdingWeightEdit = nullptr;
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
	QComboBox* m_demandArrivalsCombo = nullptr;
	QCheckBox* m_platformCapacityLimitCheck = nullptr;
	QComboBox* m_passengerHistoryCombo = nullptr;
	/// Enables connection holding for this case.
	QCheckBox* m_connectionHoldingCheck = nullptr;
	/// Maximum wait in seconds.
	QSpinBox* m_connectionHoldMaxEdit = nullptr;
	/// Minimum number of transfers from one feeder.
	QSpinBox* m_connectionHoldMinPassengersEdit = nullptr;
	/// Enables dwell control for this case.
	QCheckBox* m_dwellControlCheck = nullptr;
	/// Minimum shortened dwell in seconds.
	QDoubleSpinBox* m_dwellControlMinEdit = nullptr;
	/// Maximum headway hold in seconds.
	QDoubleSpinBox* m_dwellControlMaxHoldEdit = nullptr;
	/// Target fraction of the planned headway.
	QDoubleSpinBox* m_dwellControlHeadwayFractionEdit = nullptr;
	/// Arrival lateness that permits shortening, in seconds.
	QDoubleSpinBox* m_dwellControlLateThresholdEdit = nullptr;
	/// The fields of the dwell coefficients beta0 to beta7.
	std::array<QDoubleSpinBox*, kPassengerDwellCoefficientCount> m_dwellCoefficientEdits{};
	/// Platform crowding threshold of the dwell model.
	QDoubleSpinBox* m_platformCrowdingEdit = nullptr;
	/// On-board crowding threshold of the dwell model.
	QDoubleSpinBox* m_onboardCrowdingEdit = nullptr;
	/// Car boarding threshold of the dwell model.
	QSpinBox* m_carBoardingEdit = nullptr;
	/// Restores the defaults of the dwell model.
	QPushButton* m_dwellModelRestoreButton = nullptr;
};

#endif // CASESETTINGSPANEL_H
