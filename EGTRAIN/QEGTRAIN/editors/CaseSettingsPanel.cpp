#include "editors/CaseSettingsPanel.h"

#include "editors/EditorHelpers.h"
#include "widgets/ChoiceComboBox.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>

#include <algorithm>
#include <array>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {
// The ids sorted and without repeats, so that two lists of the same services compare equal.
std::vector<std::string> serviceSet(std::vector<std::string> ids) {
	std::sort(ids.begin(), ids.end());
	ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
	return ids;
}

// The line under the list of the services that couple, for a list with no service or with some.
QString couplingNoteText(bool none) {
	return none ? QStringLiteral("No service is checked, so every train in a level 4 area can couple.")
				: QStringLiteral("Only trains of checked services couple, and only to each other.");
}

// The dwell coefficients that a run uses: those of the case when it gives all eight, else the defaults.
std::array<double, kPassengerDwellCoefficientCount> dwellCoefficients(const SceneSimulationSettings& settings) {
	std::array<double, kPassengerDwellCoefficientCount> coefficients = kDefaultPassengerDwellCoefficients;
	if (settings.passengerDwellCoefficients && settings.passengerDwellCoefficients->size() == kPassengerDwellCoefficientCount)
		std::copy_n(settings.passengerDwellCoefficients->begin(), kPassengerDwellCoefficientCount, coefficients.begin());
	return coefficients;
}

// The key of the kind of safety margin that settings give, with "fixed" for a key that names no kind.
QString safetyMarginKindKey(const SceneSimulationSettings& settings) {
	return safetyMarginKindNamed(settings.safetyMarginKind) ? QString::fromStdString(settings.safetyMarginKind)
															: QString::fromLatin1(kDefaultSafetyMarginKind);
}
} // namespace

CaseSettingsPanel::CaseSettingsPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("caseSettingsPanel");
	QFormLayout* layout = new QFormLayout(this);
	m_overrideNotice = new QLabel(this);
	m_overrideNotice->setObjectName("caseOverrideNotice");
	m_overrideNotice->setWordWrap(true);
	m_overrideNotice->hide();
	layout->addRow(m_overrideNotice);
	m_nameEdit = new QLineEdit(this);
	m_nameEdit->setObjectName("caseNameEdit");
	m_descriptionEdit = new QLineEdit(this);
	m_descriptionEdit->setObjectName("caseDescriptionEdit");
	m_baseTimeEdit = new QLineEdit(this);
	m_baseTimeEdit->setObjectName("caseBaseTimeEdit");
	m_baseTimeEdit->setPlaceholderText("HH:MM:SS");
	layout->addRow("Name", m_nameEdit);
	layout->addRow("Description", m_descriptionEdit);
	layout->addRow("Base time", m_baseTimeEdit);
	m_durationSecondsEdit = exactNumberEdit("caseDurationSecondsEdit", this);
	m_bufferSecondsEdit = exactNumberEdit("caseBufferSecondsEdit", this);
	m_recoveryPercentEdit = exactNumberEdit("caseRecoveryPercentEdit", this);
	layout->addRow("Duration (s)", m_durationSecondsEdit);
	layout->addRow("Buffer (s)", m_bufferSecondsEdit);
	layout->addRow("Recovery (%)", m_recoveryPercentEdit);
	m_turnaroundSecondsEdit = new QSpinBox(this);
	m_turnaroundSecondsEdit->setObjectName("caseTurnaroundSecondsEdit");
	m_turnaroundSecondsEdit->setRange(0, kMaxTurnaroundSeconds);
	m_turnaroundSecondsEdit->setKeyboardTracking(false);
	m_turnaroundSecondsEdit->setToolTip("The least time from the arrival of a train to its departure as the next service, for the "
										"rolling stock connections without a turnaround of their own");
	layout->addRow("Minimum turnaround (s)", m_turnaroundSecondsEdit);
	m_joinSecondsEdit = new QSpinBox(this);
	m_joinSecondsEdit->setObjectName("caseJoinSecondsEdit");
	m_joinSecondsEdit->setRange(0, kMaxTurnaroundSeconds);
	m_joinSecondsEdit->setKeyboardTracking(false);
	m_joinSecondsEdit->setToolTip("The least time from the last arrival to the departure of the joined train, without a connection override");
	layout->addRow("Minimum join (s)", m_joinSecondsEdit);
	m_splitSecondsEdit = new QSpinBox(this);
	m_splitSecondsEdit->setObjectName("caseSplitSecondsEdit");
	m_splitSecondsEdit->setRange(0, kMaxTurnaroundSeconds);
	m_splitSecondsEdit->setKeyboardTracking(false);
	m_splitSecondsEdit->setToolTip("The least time from the arrival of the train to the departure of any part, without a connection override");
	layout->addRow("Minimum split (s)", m_splitSecondsEdit);
	m_maxTransfersEdit = new QSpinBox(this);
	m_maxTransfersEdit->setObjectName("caseMaxTransfersEdit");
	m_maxTransfersEdit->setRange(0, kMaxPassengerMaxTransfers);
	m_maxTransfersEdit->setKeyboardTracking(false);
	m_maxTransfersEdit->setToolTip("The most transfers that a passenger whose journey has no legs, or whose legs cannot be "
								   "followed, plans");
	layout->addRow("Passenger transfers", m_maxTransfersEdit);
	m_walkingSecondsEdit = new QSpinBox(this);
	m_walkingSecondsEdit->setObjectName("caseWalkingSecondsEdit");
	m_walkingSecondsEdit->setRange(0, kMaxPassengerWalkingSeconds);
	m_walkingSecondsEdit->setKeyboardTracking(false);
	m_walkingSecondsEdit->setToolTip("The walking time of a passenger at a transfer, in seconds per platform number of difference "
									 "between the two platforms; none on the same platform or when a platform number is unknown");
	layout->addRow("Passenger walking (s per platform)", m_walkingSecondsEdit);
	m_lateThresholdEdit = new QSpinBox(this);
	m_lateThresholdEdit->setObjectName("caseLateThresholdEdit");
	m_lateThresholdEdit->setRange(0, kMaxPassengerLateThresholdSeconds);
	m_lateThresholdEdit->setKeyboardTracking(false);
	m_lateThresholdEdit->setToolTip("The delay in seconds up to which passengers plan on the planned times of a train; a train that is "
									"later, or that runs under a speed limit, is planned on predicted times");
	layout->addRow("Passenger late threshold (s)", m_lateThresholdEdit);
	m_noRouteWaitEdit = new QSpinBox(this);
	m_noRouteWaitEdit->setObjectName("caseNoRouteWaitEdit");
	m_noRouteWaitEdit->setRange(0, kMaxPassengerNoRouteWaitSeconds);
	m_noRouteWaitEdit->setKeyboardTracking(false);
	m_noRouteWaitEdit->setToolTip("How long a passenger with no train to its destination waits on the platform, in seconds, before it "
								  "leaves the network; it plans again whenever the network changes. 0 leaves at once");
	layout->addRow("Passenger wait with no train (s)", m_noRouteWaitEdit);
	m_demandArrivalsCombo = new QComboBox(this);
	m_demandArrivalsCombo->setObjectName("caseDemandArrivalsCombo");
	m_demandArrivalsCombo->addItem("Even", QStringLiteral("even"));
	m_demandArrivalsCombo->addItem("Random", QStringLiteral("random"));
	m_demandArrivalsCombo->setToolTip("The arrival pattern of demand passengers: even spreads passengers evenly over the period of each "
									  "slice; random places them at independent random times");
	layout->addRow("Demand arrivals", m_demandArrivalsCombo);
	m_platformCapacityLimitCheck = new QCheckBox("Keep passengers off a full platform", this);
	m_platformCapacityLimitCheck->setObjectName("casePlatformCapacityLimitCheck");
	m_platformCapacityLimitCheck->setToolTip("When on, passengers who would exceed a platform's capacity wait at the station entrance until room appears");
	layout->addRow("Platform capacity limit", m_platformCapacityLimitCheck);
	m_passengerHistoryCombo = new QComboBox(this);
	m_passengerHistoryCombo->setObjectName("casePassengerHistoryCombo");
	m_passengerHistoryCombo->addItem("On", QStringLiteral("on"));
	m_passengerHistoryCombo->addItem("Off", QStringLiteral("off"));
	m_passengerHistoryCombo->setToolTip("Whether a run records what each passenger does and writes PassengerEvents.txt; off saves "
										"memory in runs with very many passengers");
	layout->addRow("Passenger history", m_passengerHistoryCombo);
	m_connectionHoldingCheck = new QCheckBox("Hold a train for transferring passengers", this);
	m_connectionHoldingCheck->setObjectName("caseConnectionHoldingCheck");
	m_connectionHoldingCheck->setToolTip("When on, a train that is due to leave a stop waits for a late train that brings enough "
										 "passengers who change to it there, up to the longest hold");
	layout->addRow("Connection holding", m_connectionHoldingCheck);
	m_connectionHoldMaxEdit = new QSpinBox(this);
	m_connectionHoldMaxEdit->setObjectName("caseConnectionHoldMaxEdit");
	m_connectionHoldMaxEdit->setRange(0, kMaxConnectionHoldMaxSeconds);
	m_connectionHoldMaxEdit->setKeyboardTracking(false);
	m_connectionHoldMaxEdit->setToolTip("The longest that a train waits for transferring passengers, in seconds");
	layout->addRow("Longest connection hold (s)", m_connectionHoldMaxEdit);
	m_connectionHoldMinPassengersEdit = new QSpinBox(this);
	m_connectionHoldMinPassengersEdit->setObjectName("caseConnectionHoldMinPassengersEdit");
	m_connectionHoldMinPassengersEdit->setRange(1, kMaxConnectionHoldMinPassengers);
	m_connectionHoldMinPassengersEdit->setKeyboardTracking(false);
	m_connectionHoldMinPassengersEdit->setToolTip("Minimum number of passengers changing from the feeder to the waiting train");
	layout->addRow("Fewest transferring passengers", m_connectionHoldMinPassengersEdit);

	QGroupBox* dwellControlGroup = new QGroupBox("Dwell control", this);
	dwellControlGroup->setObjectName("caseDwellControlGroup");
	QFormLayout* dwellControlLayout = new QFormLayout(dwellControlGroup);
	m_dwellControlCheck = new QCheckBox("Shorten or extend dwells to keep headways even", dwellControlGroup);
	m_dwellControlCheck->setObjectName("caseDwellControlCheck");
	m_dwellControlCheck->setToolTip("When on, late trains close their doors earlier than the passenger dwell model gives, and trains too close to the train ahead hold at platforms");
	dwellControlLayout->addRow(m_dwellControlCheck);
	const auto dwellControlNumber = [dwellControlGroup](const char* objectName, double minimum, double maximum, double step, const char* toolTip) {
		CompactDoubleSpinBox* edit = exactNumberEdit(objectName, dwellControlGroup);
		edit->setRange(minimum, maximum);
		edit->setSingleStep(step);
		edit->setToolTip(toolTip);
		return edit;
	};
	m_dwellControlMinEdit = dwellControlNumber("caseDwellControlMinEdit", kMinDwellControlSeconds, kMaxDwellControlSeconds, 5.0,
		"Least dwell time in seconds when dwell control shortens a late train's dwell; the scheduled dwell of the stop still applies");
	dwellControlLayout->addRow("Minimum dwell (s)", m_dwellControlMinEdit);
	m_dwellControlMaxHoldEdit = dwellControlNumber("caseDwellControlMaxHoldEdit", kMinDwellControlSeconds, kMaxDwellControlSeconds, 5.0,
		"Most extra holding time in seconds added after the model dwell when the train ahead is too close");
	dwellControlLayout->addRow("Maximum hold (s)", m_dwellControlMaxHoldEdit);
	m_dwellControlHeadwayFractionEdit = dwellControlNumber("caseDwellControlHeadwayFractionEdit", 0.0, 1.0, 0.05,
		"Hold a train when its headway behind the previous train on the same route falls below this fraction of the scheduled headway");
	dwellControlLayout->addRow("Target headway fraction", m_dwellControlHeadwayFractionEdit);
	m_dwellControlLateThresholdEdit = dwellControlNumber("caseDwellControlLateThresholdEdit", kMinDwellControlSeconds, kMaxDwellControlSeconds, 10.0,
		"Arrival lateness in seconds above which dwell control may shorten a train's dwell");
	dwellControlLayout->addRow("Late threshold (s)", m_dwellControlLateThresholdEdit);
	layout->addRow(dwellControlGroup);

	QGroupBox* dwellModel = new QGroupBox("Dwell model", this);
	dwellModel->setObjectName("caseDwellModelGroup");
	QFormLayout* dwellModelLayout = new QFormLayout(dwellModel);
	struct CoefficientField {
		const char* objectName;
		const char* label;
		double step;
		const char* toolTip;
	};
	const std::array<CoefficientField, kPassengerDwellCoefficientCount> coefficientFields{{
		{"caseDwellBeta0Edit", "Fixed time of a stop (s)", 1.0, "beta0: the seconds that every stop takes, whatever the passengers"},
		{"caseDwellBeta1Edit", "Extra time on a crowded platform (s)", 1.0,
			"beta1: the seconds added to the dwell when the platform is crowded"},
		{"caseDwellBeta2Edit", "Time per boarding passenger (s)", 0.1,
			"beta2: the seconds per passenger who boards at a door; the slowest door decides the dwell"},
		{"caseDwellBeta3Edit", "Extra per boarding passenger, crowded platform (s)", 0.1,
			"beta3: the seconds added per passenger who boards at a door when the platform is crowded"},
		{"caseDwellBeta4Edit", "Extra per boarding passenger, crowded car (s)", 0.01,
			"beta4: the seconds added per passenger who boards at a door when the car is crowded"},
		{"caseDwellBeta5Edit", "Time per alighting passenger (s)", 0.1,
			"beta5: the seconds per passenger who alights at a door, before the speed-up"},
		{"caseDwellBeta6Edit", "Alighting speed-up per passenger at a door", 0.01,
			"beta6: the time per alighting passenger is beta5 times exp(-beta6 times min(alighting at the door, 1 / beta6)) "
			"when beta6 is positive, so it stays at least beta5 / e"},
		{"caseDwellBeta7Edit", "Extra per alighting passenger, crowded train (s)", 0.1,
			"beta7: the seconds added per passenger who alights at a door when the train is crowded on board"},
	}};
	const auto dwellModelNumber = [dwellModel](const char* objectName, double maximum, double step, const char* toolTip) {
		CompactDoubleSpinBox* edit = exactNumberEdit(objectName, dwellModel);
		edit->setRange(0.0, maximum);
		edit->setSingleStep(step);
		edit->setToolTip(toolTip);
		return edit;
	};
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta) {
		const CoefficientField& field = coefficientFields[beta];
		m_dwellCoefficientEdits[beta] = dwellModelNumber(field.objectName, kMaxPassengerDwellCoefficient, field.step, field.toolTip);
		dwellModelLayout->addRow(field.label, m_dwellCoefficientEdits[beta]);
	}
	m_platformCrowdingEdit = dwellModelNumber("caseDwellPlatformCrowdingEdit", 1.0, 0.05,
		"A platform is crowded, for beta1 and beta3, when its passengers are above this share of its capacity");
	dwellModelLayout->addRow("Platform crowded above (share of capacity)", m_platformCrowdingEdit);
	m_onboardCrowdingEdit = dwellModelNumber("caseDwellOnboardCrowdingEdit", 1.0, 0.05,
		"A train is crowded, for beta7 and the crowding weight of the route choice, when its passengers on board are above this "
		"share of its capacity");
	dwellModelLayout->addRow("Train crowded above (share of capacity)", m_onboardCrowdingEdit);
	m_carBoardingEdit = new QSpinBox(dwellModel);
	m_carBoardingEdit->setObjectName("caseDwellCarBoardingEdit");
	m_carBoardingEdit->setRange(0, std::numeric_limits<int>::max());
	m_carBoardingEdit->setKeyboardTracking(false);
	m_carBoardingEdit->setToolTip("A car is crowded, for beta4, when more passengers than this board it at a stop");
	dwellModelLayout->addRow("Car crowded above (boarding passengers)", m_carBoardingEdit);
	m_dwellModelRestoreButton = new QPushButton("Restore defaults", dwellModel);
	m_dwellModelRestoreButton->setObjectName("caseDwellModelRestoreButton");
	m_dwellModelRestoreButton->setToolTip("Gives every coefficient and threshold of the dwell model its default again");
	dwellModelLayout->addRow(m_dwellModelRestoreButton);
	layout->addRow(dwellModel);

	QGroupBox* routeChoice = new QGroupBox("Route choice", this);
	routeChoice->setObjectName("caseRouteChoiceGroup");
	QFormLayout* routeLayout = new QFormLayout(routeChoice);
	const auto routeNumber = [routeChoice](const char* objectName, double minimum, double maximum, double step, const char* toolTip) {
		CompactDoubleSpinBox* edit = exactNumberEdit(objectName, routeChoice);
		edit->setRange(minimum, maximum);
		edit->setSingleStep(step);
		edit->setToolTip(toolTip);
		return edit;
	};
	m_inVehicleWeightEdit = routeNumber("caseInVehicleWeightEdit", 0.0, kMaxPassengerTimeWeight, 0.1,
		"How much a second on board of a train counts when a passenger compares routes");
	routeLayout->addRow("In-vehicle weight", m_inVehicleWeightEdit);
	m_waitingWeightEdit = routeNumber("caseWaitingWeightEdit", 0.0, kMaxPassengerTimeWeight, 0.1,
		"How much a second of waiting on a platform counts when a passenger compares routes");
	routeLayout->addRow("Waiting weight", m_waitingWeightEdit);
	m_walkingWeightEdit = routeNumber("caseWalkingWeightEdit", 0.0, kMaxPassengerTimeWeight, 0.1,
		"How much a second of walking between two platforms counts when a passenger compares routes");
	routeLayout->addRow("Walking weight", m_walkingWeightEdit);
	m_transferPenaltyEdit = routeNumber("caseTransferPenaltyEdit", 0.0, kMaxPassengerTransferPenaltySeconds, 60.0,
		"The seconds that each transfer adds when a passenger compares routes, as if the journey took that much longer");
	routeLayout->addRow("Transfer penalty (s)", m_transferPenaltyEdit);
	m_crowdingWeightEdit = routeNumber("caseCrowdingWeightEdit", kMinPassengerCrowdingWeight, kMaxPassengerCrowdingWeight, 0.1,
		"The factor on the in-vehicle weight on a train whose passengers on board are above the on-board crowding threshold when the "
		"passenger plans");
	routeLayout->addRow("Crowding weight", m_crowdingWeightEdit);
	layout->addRow(routeChoice);

	QGroupBox* coupling = new QGroupBox("Virtual coupling", this);
	coupling->setObjectName("caseVirtualCouplingGroup");
	QFormLayout* couplingLayout = new QFormLayout(coupling);
	const auto couplingNumber = [coupling](const char* objectName, double minimum, double maximum, double step, const char* toolTip) {
		CompactDoubleSpinBox* edit = exactNumberEdit(objectName, coupling);
		edit->setRange(minimum, maximum);
		edit->setSingleStep(step);
		edit->setToolTip(toolTip);
		return edit;
	};
	m_couplingDistanceEdit = couplingNumber("caseCouplingDistanceEdit", kMinVirtualCouplingDistanceM, kMaxVirtualCouplingDistanceM, 1.0,
		"A train couples to the train ahead within this distance of the end of authority that the train ahead reports, and a coupled "
		"train leaves the following mode when it falls further behind it");
	couplingLayout->addRow("Coupling distance (m)", m_couplingDistanceEdit);
	m_couplingSpeedToleranceEdit = couplingNumber("caseCouplingSpeedToleranceEdit", kMinVirtualCouplingSpeedToleranceMs,
		kMaxVirtualCouplingSpeedToleranceMs, 0.1, "A train couples to the train ahead when their speeds differ by less than this");
	couplingLayout->addRow("Speed tolerance (m/s)", m_couplingSpeedToleranceEdit);
	m_authorityMarginEdit = couplingNumber("caseAuthorityMarginEdit", kMinEndOfAuthorityMarginM, kMaxEndOfAuthorityMarginM, 1.0,
		"At levels 3 and 4 every train reports an end of authority this far behind its tail and one this far ahead of its head; "
		"it is the smallest safety margin of every kind");
	couplingLayout->addRow("Authority margin, levels 3 and 4 (m)", m_authorityMarginEdit);
	m_safetyMarginKindCombo = new ChoiceComboBox(coupling);
	m_safetyMarginKindCombo->setObjectName("caseSafetyMarginKindCombo");
	m_safetyMarginKindCombo->addItem("Fixed", QStringLiteral("fixed"));
	m_safetyMarginKindCombo->addItem("Time gap", QStringLiteral("time_gap"));
	m_safetyMarginKindCombo->addItem("Relative braking", QStringLiteral("relative_braking"));
	m_safetyMarginKindCombo->setToolTip("The distance that a train at level 3 or 4 keeps behind the tail of the train ahead: the "
										"authority margin at every speed, the authority margin plus its speed times the time gap, or "
										"the authority margin plus the braking distance that it needs beyond that of the train ahead "
										"plus its speed times the delay");
	couplingLayout->addRow("Safety margin", m_safetyMarginKindCombo);
	m_safetyMarginTimeGapEdit = couplingNumber("caseSafetyMarginTimeGapEdit", 0.0, kMaxSafetyMarginSeconds, 0.1,
		"The time gap of the kind Time gap: a train keeps its speed times this behind the authority margin of the train ahead");
	couplingLayout->addRow("Time gap (s)", m_safetyMarginTimeGapEdit);
	m_safetyMarginDelayEdit = couplingNumber("caseSafetyMarginDelayEdit", 0.0, kMaxSafetyMarginSeconds, 0.1,
		"The delay of the kind Relative braking, for the reaction and the communication between the trains: a train keeps its "
		"speed times this on top of the braking distances");
	couplingLayout->addRow("Delay (s)", m_safetyMarginDelayEdit);
	m_couplingServiceList = new QListWidget(coupling);
	m_couplingServiceList->setObjectName("caseCouplingServiceList");
	m_couplingServiceList->setToolTip("A train of a checked service couples only to a train of a checked service; the other trains "
									  "keep their distance as at level 3. With none checked every train can couple");
	couplingLayout->addRow("Services that couple", m_couplingServiceList);
	m_couplingServicesNote = new QLabel(coupling);
	m_couplingServicesNote->setObjectName("caseCouplingServicesNote");
	m_couplingServicesNote->setWordWrap(true);
	couplingLayout->addRow(m_couplingServicesNote);
	layout->addRow(coupling);

	connect(m_nameEdit, &QLineEdit::editingFinished, this, &CaseSettingsPanel::commit);
	connect(m_descriptionEdit, &QLineEdit::editingFinished, this, &CaseSettingsPanel::commit);
	connect(m_baseTimeEdit, &QLineEdit::editingFinished, this, &CaseSettingsPanel::commit);
	for (QDoubleSpinBox* edit : {m_durationSecondsEdit, m_bufferSecondsEdit, m_recoveryPercentEdit, m_couplingDistanceEdit,
			 m_couplingSpeedToleranceEdit, m_authorityMarginEdit, m_safetyMarginTimeGapEdit, m_safetyMarginDelayEdit,
			 m_dwellControlMinEdit, m_dwellControlMaxHoldEdit, m_dwellControlHeadwayFractionEdit, m_dwellControlLateThresholdEdit,
			 m_inVehicleWeightEdit, m_waitingWeightEdit, m_walkingWeightEdit, m_transferPenaltyEdit, m_crowdingWeightEdit,
			 m_platformCrowdingEdit, m_onboardCrowdingEdit})
		connect(edit, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { commit(); });
	for (QDoubleSpinBox* edit : m_dwellCoefficientEdits)
		connect(edit, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { commit(); });
	connect(m_carBoardingEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_dwellModelRestoreButton, &QPushButton::clicked, this, &CaseSettingsPanel::restoreDwellModelDefaults);
	connect(m_splitSecondsEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_joinSecondsEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_turnaroundSecondsEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_maxTransfersEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_walkingSecondsEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_lateThresholdEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_noRouteWaitEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_couplingServiceList, &QListWidget::itemChanged, this, [this](QListWidgetItem*) { commitCouplingServices(); });
	connect(m_demandArrivalsCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { commit(); });
	connect(m_safetyMarginKindCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
		commit();
		enableSafetyMarginFields();
	});
	connect(m_platformCapacityLimitCheck, &QCheckBox::toggled, this, [this](bool) { commit(); });
	connect(m_passengerHistoryCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { commit(); });
	connect(m_connectionHoldingCheck, &QCheckBox::toggled, this, [this](bool) { commit(); });
	connect(m_connectionHoldMaxEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_connectionHoldMinPassengersEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_dwellControlCheck, &QCheckBox::toggled, this, [this](bool) { commit(); });
	CaseSettingsPanel::refresh();
}

CaseSettingsPanel::~CaseSettingsPanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	QObject* const fields[] = {m_nameEdit, m_descriptionEdit, m_baseTimeEdit, m_durationSecondsEdit, m_bufferSecondsEdit,
		m_recoveryPercentEdit, m_turnaroundSecondsEdit, m_joinSecondsEdit, m_splitSecondsEdit, m_maxTransfersEdit, m_walkingSecondsEdit, m_lateThresholdEdit, m_noRouteWaitEdit,
		m_demandArrivalsCombo, m_platformCapacityLimitCheck, m_passengerHistoryCombo, m_connectionHoldingCheck,
		m_connectionHoldMaxEdit, m_connectionHoldMinPassengersEdit, m_dwellControlCheck, m_dwellControlMinEdit,
		m_dwellControlMaxHoldEdit, m_dwellControlHeadwayFractionEdit, m_dwellControlLateThresholdEdit, m_inVehicleWeightEdit, m_waitingWeightEdit,
		m_walkingWeightEdit, m_transferPenaltyEdit, m_crowdingWeightEdit, m_couplingDistanceEdit,
		m_couplingSpeedToleranceEdit, m_authorityMarginEdit, m_safetyMarginKindCombo, m_safetyMarginTimeGapEdit,
		m_safetyMarginDelayEdit, m_couplingServiceList, m_platformCrowdingEdit, m_onboardCrowdingEdit, m_carBoardingEdit,
		m_dwellModelRestoreButton};
	for (QObject* field : fields)
		field->disconnect(this);
	for (QObject* field : m_dwellCoefficientEdits)
		field->disconnect(this);
}

void CaseSettingsPanel::setCommandLineOverrides(std::optional<double> durationSeconds, std::optional<double> bufferSeconds,
	std::optional<double> recoveryPercent) {
	QStringList options;
	const auto add = [&options](const char* option, const std::optional<double>& value) {
		if (value)
			options << QStringLiteral("%1 %2").arg(option).arg(*value, 0, 'g', 12);
	};
	add("-h", durationSeconds);
	add("-b", bufferSeconds);
	add("-c", recoveryPercent);
	const QString last = options.isEmpty() ? QString() : options.takeLast();
	const QString listed = options.isEmpty() ? last : options.join(QStringLiteral(", ")) + QStringLiteral(" and ") + last;
	m_overrideNotice->setText(listed.isEmpty() ? QString()
											   : QStringLiteral("This session uses %1 from the command line instead of the values of "
																"the case, for every run and every case it opens.")
													 .arg(listed));
	m_overrideNotice->setVisible(!listed.isEmpty());
}

void CaseSettingsPanel::refresh() {
	const bool loaded = hasScene();
	const SceneModel empty;
	const SceneModel& model = loaded ? m_document->model() : empty;
	{
		const QSignalBlocker blocker(m_nameEdit);
		m_nameEdit->setText(QString::fromStdString(model.name));
		// The field shows the start of a text that is longer than the field.
		m_nameEdit->setCursorPosition(0);
		m_nameEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_descriptionEdit);
		m_descriptionEdit->setText(QString::fromStdString(model.description));
		m_descriptionEdit->setCursorPosition(0);
		m_descriptionEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_baseTimeEdit);
		m_baseTimeEdit->setText(QString::fromStdString(model.baseTime));
		m_baseTimeEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_durationSecondsEdit);
		m_durationSecondsEdit->setValue(model.settings.durationSeconds);
		m_durationSecondsEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_bufferSecondsEdit);
		m_bufferSecondsEdit->setValue(model.settings.bufferTimeSeconds);
		m_bufferSecondsEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_recoveryPercentEdit);
		m_recoveryPercentEdit->setValue(model.settings.recoveryTimePercent);
		m_recoveryPercentEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_splitSecondsEdit);
		m_splitSecondsEdit->setValue(model.settings.defaultSplitSeconds);
		m_splitSecondsEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_joinSecondsEdit);
		m_joinSecondsEdit->setValue(model.settings.defaultJoinSeconds);
		m_joinSecondsEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_turnaroundSecondsEdit);
		m_turnaroundSecondsEdit->setValue(model.settings.defaultTurnaroundSeconds);
		m_turnaroundSecondsEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_maxTransfersEdit);
		m_maxTransfersEdit->setValue(model.settings.passengerMaxTransfers);
		m_maxTransfersEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_walkingSecondsEdit);
		m_walkingSecondsEdit->setValue(model.settings.passengerWalkingSecondsPerPlatform);
		m_walkingSecondsEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_lateThresholdEdit);
		m_lateThresholdEdit->setValue(model.settings.passengerLateThresholdSeconds);
		m_lateThresholdEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_noRouteWaitEdit);
		m_noRouteWaitEdit->setValue(model.settings.passengerNoRouteWaitSeconds);
		m_noRouteWaitEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_demandArrivalsCombo);
		m_demandArrivalsCombo->setCurrentIndex(model.settings.passengerDemandArrivals == "random" ? 1 : 0);
		m_demandArrivalsCombo->setEnabled(loaded);
	}
	for (const auto& [edit, value] : routeFields()) {
		const QSignalBlocker blocker(edit);
		edit->setValue(model.settings.*value);
		edit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_platformCapacityLimitCheck);
		m_platformCapacityLimitCheck->setChecked(model.settings.passengerPlatformCapacityLimit);
		m_platformCapacityLimitCheck->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_passengerHistoryCombo);
		m_passengerHistoryCombo->setCurrentIndex(model.settings.passengerHistory == "off" ? 1 : 0);
		m_passengerHistoryCombo->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_connectionHoldingCheck);
		m_connectionHoldingCheck->setChecked(model.settings.connectionHolding);
		m_connectionHoldingCheck->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_connectionHoldMaxEdit);
		m_connectionHoldMaxEdit->setValue(model.settings.connectionHoldMaxSeconds);
		m_connectionHoldMaxEdit->setEnabled(loaded && model.settings.connectionHolding);
	}
	{
		const QSignalBlocker blocker(m_connectionHoldMinPassengersEdit);
		m_connectionHoldMinPassengersEdit->setValue(model.settings.connectionHoldMinPassengers);
		m_connectionHoldMinPassengersEdit->setEnabled(loaded && model.settings.connectionHolding);
	}
	{
		const QSignalBlocker blocker(m_dwellControlCheck);
		m_dwellControlCheck->setChecked(model.settings.dwellControl);
		m_dwellControlCheck->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_dwellControlMinEdit);
		m_dwellControlMinEdit->setValue(model.settings.dwellControlMinSeconds);
		m_dwellControlMinEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_dwellControlMaxHoldEdit);
		m_dwellControlMaxHoldEdit->setValue(model.settings.dwellControlMaxHoldSeconds);
		m_dwellControlMaxHoldEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_dwellControlHeadwayFractionEdit);
		m_dwellControlHeadwayFractionEdit->setValue(model.settings.dwellControlHeadwayFraction);
		m_dwellControlHeadwayFractionEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_dwellControlLateThresholdEdit);
		m_dwellControlLateThresholdEdit->setValue(model.settings.dwellControlLateThresholdSeconds);
		m_dwellControlLateThresholdEdit->setEnabled(loaded);
	}
	showDwellModel(model.settings, loaded);
	{
		const QSignalBlocker blocker(m_couplingDistanceEdit);
		m_couplingDistanceEdit->setValue(model.settings.virtualCouplingDistanceM);
		m_couplingDistanceEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_couplingSpeedToleranceEdit);
		m_couplingSpeedToleranceEdit->setValue(model.settings.virtualCouplingSpeedToleranceMs);
		m_couplingSpeedToleranceEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_authorityMarginEdit);
		m_authorityMarginEdit->setValue(model.settings.endOfAuthorityMarginM);
		m_authorityMarginEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_safetyMarginKindCombo);
		m_safetyMarginKindCombo->setCurrentIndex(m_safetyMarginKindCombo->findData(safetyMarginKindKey(model.settings)));
		m_safetyMarginKindCombo->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_safetyMarginTimeGapEdit);
		m_safetyMarginTimeGapEdit->setValue(model.settings.safetyMarginTimeGapSeconds);
	}
	{
		const QSignalBlocker blocker(m_safetyMarginDelayEdit);
		m_safetyMarginDelayEdit->setValue(model.settings.safetyMarginDelaySeconds);
	}
	enableSafetyMarginFields();
	const std::vector<std::string>& listed = model.settings.virtualCouplingServices;
	{
		const QSignalBlocker blocker(m_couplingServiceList);
		m_couplingServiceList->clear();
		std::vector<std::string> ids;
		for (const SceneService& service : model.services)
			ids.push_back(service.id);
		for (const std::string& id : listed) {
			if (std::find(ids.begin(), ids.end(), id) == ids.end())
				ids.push_back(id);
		}
		for (const std::string& id : ids) {
			auto* item = new QListWidgetItem(QString::fromStdString(id), m_couplingServiceList);
			item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
			item->setCheckState(std::find(listed.begin(), listed.end(), id) != listed.end() ? Qt::Checked : Qt::Unchecked);
		}
		m_couplingServiceList->setEnabled(loaded);
	}
	m_couplingServicesNote->setText(couplingNoteText(listed.empty()));
}

void CaseSettingsPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// The panel edits no service, so this is an edit of another panel. The text being typed in a field is taken first, so
	// that refresh() does not drop it; the list of services that couple is not taken, and refresh() shows it from the model.
	if (kinds.testFlag(SceneDocument::Services)) {
		takePendingText();
		refresh();
	}
}

void CaseSettingsPanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	for (QDoubleSpinBox* edit : {m_durationSecondsEdit, m_bufferSecondsEdit, m_recoveryPercentEdit, m_couplingDistanceEdit,
			 m_couplingSpeedToleranceEdit, m_authorityMarginEdit, m_safetyMarginTimeGapEdit, m_safetyMarginDelayEdit,
			 m_dwellControlMinEdit, m_dwellControlMaxHoldEdit, m_dwellControlHeadwayFractionEdit, m_dwellControlLateThresholdEdit,
			 m_inVehicleWeightEdit, m_waitingWeightEdit, m_walkingWeightEdit, m_transferPenaltyEdit, m_crowdingWeightEdit,
			 m_platformCrowdingEdit, m_onboardCrowdingEdit}) {
		if (hasEditorFocus(edit))
			edit->interpretText();
	}
	for (QDoubleSpinBox* edit : m_dwellCoefficientEdits) {
		if (hasEditorFocus(edit))
			edit->interpretText();
	}
	if (hasEditorFocus(m_carBoardingEdit))
		m_carBoardingEdit->interpretText();
	if (hasEditorFocus(m_splitSecondsEdit))
		m_splitSecondsEdit->interpretText();
	if (hasEditorFocus(m_joinSecondsEdit))
		m_joinSecondsEdit->interpretText();
	if (hasEditorFocus(m_turnaroundSecondsEdit))
		m_turnaroundSecondsEdit->interpretText();
	if (hasEditorFocus(m_maxTransfersEdit))
		m_maxTransfersEdit->interpretText();
	if (hasEditorFocus(m_walkingSecondsEdit))
		m_walkingSecondsEdit->interpretText();
	if (hasEditorFocus(m_lateThresholdEdit))
		m_lateThresholdEdit->interpretText();
	if (hasEditorFocus(m_noRouteWaitEdit))
		m_noRouteWaitEdit->interpretText();
	commit();
}

void CaseSettingsPanel::commit() {
	if (!hasScene())
		return;
	const SceneModel& model = m_document->model();
	const std::string name = m_nameEdit->text().toStdString();
	const std::string description = m_descriptionEdit->text().toStdString();
	const std::string baseTime = m_baseTimeEdit->text().toStdString();
	const double durationSeconds = m_durationSecondsEdit->value();
	const double bufferSeconds = m_bufferSecondsEdit->value();
	const double recoveryPercent = m_recoveryPercentEdit->value();
	const bool baseTimeEdited = model.baseTime != baseTime;
	// A number field shows a stored value outside its range at the nearest limit, which is not an edit.
	const bool durationEdited = shownValue(m_durationSecondsEdit, model.settings.durationSeconds) != durationSeconds;
	const bool bufferEdited = shownValue(m_bufferSecondsEdit, model.settings.bufferTimeSeconds) != bufferSeconds;
	const bool recoveryEdited = shownValue(m_recoveryPercentEdit, model.settings.recoveryTimePercent) != recoveryPercent;
	const int splitSeconds = m_splitSecondsEdit->value();
	const bool splitEdited = std::clamp(model.settings.defaultSplitSeconds, 0, kMaxTurnaroundSeconds) != splitSeconds;
	const int joinSeconds = m_joinSecondsEdit->value();
	const bool joinEdited = std::clamp(model.settings.defaultJoinSeconds, 0, kMaxTurnaroundSeconds) != joinSeconds;
	const int turnaroundSeconds = m_turnaroundSecondsEdit->value();
	const bool turnaroundEdited = std::clamp(model.settings.defaultTurnaroundSeconds, 0, kMaxTurnaroundSeconds) != turnaroundSeconds;
	const int maxTransfers = m_maxTransfersEdit->value();
	const bool transfersEdited = std::clamp(model.settings.passengerMaxTransfers, 0, kMaxPassengerMaxTransfers) != maxTransfers;
	const int walkingSeconds = m_walkingSecondsEdit->value();
	const bool walkingEdited = std::clamp(model.settings.passengerWalkingSecondsPerPlatform, 0, kMaxPassengerWalkingSeconds) != walkingSeconds;
	const int lateThreshold = m_lateThresholdEdit->value();
	const bool lateThresholdEdited = std::clamp(model.settings.passengerLateThresholdSeconds, 0, kMaxPassengerLateThresholdSeconds) != lateThreshold;
	const int noRouteWait = m_noRouteWaitEdit->value();
	const bool noRouteWaitEdited = std::clamp(model.settings.passengerNoRouteWaitSeconds, 0, kMaxPassengerNoRouteWaitSeconds) != noRouteWait;
	const std::string demandArrivals = m_demandArrivalsCombo->currentIndex() == 1 ? "random" : "even";
	const std::string currentArrivals = model.settings.passengerDemandArrivals == "random" ? "random" : "even";
	const bool demandArrivalsEdited = currentArrivals != demandArrivals;
	const bool platformCapacityLimit = m_platformCapacityLimitCheck->isChecked();
	const bool platformCapacityLimitEdited = model.settings.passengerPlatformCapacityLimit != platformCapacityLimit;
	const std::string passengerHistory = m_passengerHistoryCombo->currentIndex() == 1 ? "off" : "on";
	const bool passengerHistoryEdited = (model.settings.passengerHistory == "off" ? "off" : "on") != passengerHistory;
	const bool connectionHolding = m_connectionHoldingCheck->isChecked();
	const int holdMax = m_connectionHoldMaxEdit->value();
	const int holdMinPassengers = m_connectionHoldMinPassengersEdit->value();
	const bool connectionHoldingEdited = model.settings.connectionHolding != connectionHolding;
	const bool holdMaxEdited = std::clamp(model.settings.connectionHoldMaxSeconds, 0, kMaxConnectionHoldMaxSeconds) != holdMax;
	const bool holdMinPassengersEdited = std::clamp(model.settings.connectionHoldMinPassengers, 1, kMaxConnectionHoldMinPassengers) != holdMinPassengers;
	const bool holdEdited = connectionHoldingEdited || holdMaxEdited || holdMinPassengersEdited;
	const bool dwellControl = m_dwellControlCheck->isChecked();
	const bool dwellControlEdited = model.settings.dwellControl != dwellControl;
	const double dwellControlMin = m_dwellControlMinEdit->value();
	const bool dwellControlMinEdited = shownValue(m_dwellControlMinEdit, model.settings.dwellControlMinSeconds) != dwellControlMin;
	const double dwellControlMaxHold = m_dwellControlMaxHoldEdit->value();
	const bool dwellControlMaxHoldEdited = shownValue(m_dwellControlMaxHoldEdit, model.settings.dwellControlMaxHoldSeconds) != dwellControlMaxHold;
	const double dwellControlHeadwayFraction = m_dwellControlHeadwayFractionEdit->value();
	const bool dwellControlHeadwayFractionEdited =
		shownValue(m_dwellControlHeadwayFractionEdit, model.settings.dwellControlHeadwayFraction) != dwellControlHeadwayFraction;
	const double dwellControlLateThreshold = m_dwellControlLateThresholdEdit->value();
	const bool dwellControlLateThresholdEdited =
		shownValue(m_dwellControlLateThresholdEdit, model.settings.dwellControlLateThresholdSeconds) != dwellControlLateThreshold;
	const bool dwellControlAnyEdited = dwellControlEdited || dwellControlMinEdited || dwellControlMaxHoldEdited
		|| dwellControlHeadwayFractionEdited || dwellControlLateThresholdEdited;
	const double couplingDistance = m_couplingDistanceEdit->value();
	const bool couplingDistanceEdited = shownValue(m_couplingDistanceEdit, model.settings.virtualCouplingDistanceM) != couplingDistance;
	const double speedTolerance = m_couplingSpeedToleranceEdit->value();
	const bool speedToleranceEdited = shownValue(m_couplingSpeedToleranceEdit, model.settings.virtualCouplingSpeedToleranceMs) != speedTolerance;
	const double authorityMargin = m_authorityMarginEdit->value();
	const bool authorityMarginEdited = shownValue(m_authorityMarginEdit, model.settings.endOfAuthorityMarginM) != authorityMargin;
	const QString marginKind = m_safetyMarginKindCombo->currentData().toString();
	const bool marginKindEdited = safetyMarginKindKey(model.settings) != marginKind;
	const double timeGap = m_safetyMarginTimeGapEdit->value();
	const bool timeGapEdited = shownValue(m_safetyMarginTimeGapEdit, model.settings.safetyMarginTimeGapSeconds) != timeGap;
	const double marginDelay = m_safetyMarginDelayEdit->value();
	const bool marginDelayEdited = shownValue(m_safetyMarginDelayEdit, model.settings.safetyMarginDelaySeconds) != marginDelay;
	const bool couplingEdited = couplingDistanceEdited || speedToleranceEdited || authorityMarginEdited || marginKindEdited
		|| timeGapEdited || marginDelayEdited;
	// The route choice weights that differ from what their fields show of the model.
	const auto routes = routeFields();
	std::vector<bool> routeEdited(routes.size());
	for (std::size_t field = 0; field < routes.size(); ++field)
		routeEdited[field] = shownValue(routes[field].first, model.settings.*routes[field].second) != routes[field].first->value();
	const bool anyRouteEdited = std::find(routeEdited.begin(), routeEdited.end(), true) != routeEdited.end();
	// An edited coefficient takes the value of its field, and the others keep what the run uses, also a stored value that their
	// field shows at a limit.
	std::array<double, kPassengerDwellCoefficientCount> coefficients = dwellCoefficients(model.settings);
	bool coefficientsEdited = false;
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta) {
		const QDoubleSpinBox* edit = m_dwellCoefficientEdits[beta];
		if (shownValue(edit, coefficients[beta]) != edit->value()) {
			coefficients[beta] = edit->value();
			coefficientsEdited = true;
		}
	}
	const SceneSimulationSettings& stored = model.settings;
	const double platformCrowding = m_platformCrowdingEdit->value();
	const double storedPlatformCrowding = stored.passengerPlatformCrowdingThreshold.value_or(kDefaultPassengerPlatformCrowdingThreshold);
	const bool platformCrowdingEdited = shownValue(m_platformCrowdingEdit, storedPlatformCrowding) != platformCrowding;
	const double onboardCrowding = m_onboardCrowdingEdit->value();
	const double storedOnboardCrowding = stored.passengerOnboardCrowdingThreshold.value_or(kDefaultPassengerOnboardCrowdingThreshold);
	const bool onboardCrowdingEdited = shownValue(m_onboardCrowdingEdit, storedOnboardCrowding) != onboardCrowding;
	const int carBoarding = m_carBoardingEdit->value();
	const bool carBoardingEdited = std::max(stored.passengerCarBoardingThreshold.value_or(kDefaultPassengerCarBoardingThreshold), 0) != carBoarding;
	const bool dwellModelEdited = coefficientsEdited || platformCrowdingEdited || onboardCrowdingEdited || carBoardingEdited;
	if (model.name == name && model.description == description && !baseTimeEdited && !durationEdited
		&& !bufferEdited && !recoveryEdited && !splitEdited && !joinEdited && !turnaroundEdited && !transfersEdited && !walkingEdited && !lateThresholdEdited && !noRouteWaitEdited
		&& !demandArrivalsEdited && !platformCapacityLimitEdited && !passengerHistoryEdited && !holdEdited && !dwellControlAnyEdited
		&& !couplingEdited && !anyRouteEdited && !dwellModelEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			edited.name = name;
			edited.description = description;
			edited.baseTime = baseTime;
			if (durationEdited) {
				edited.settings.hasDuration = true;
				edited.settings.durationSeconds = durationSeconds;
			}
			if (bufferEdited) {
				edited.settings.hasBufferTime = true;
				edited.settings.bufferTimeSeconds = bufferSeconds;
			}
			if (recoveryEdited) {
				edited.settings.hasRecoveryTime = true;
				edited.settings.recoveryTimePercent = recoveryPercent;
			}
			if (splitEdited)
				edited.settings.defaultSplitSeconds = splitSeconds;
			if (joinEdited)
				edited.settings.defaultJoinSeconds = joinSeconds;
			if (turnaroundEdited)
				edited.settings.defaultTurnaroundSeconds = turnaroundSeconds;
			if (transfersEdited)
				edited.settings.passengerMaxTransfers = maxTransfers;
			if (walkingEdited)
				edited.settings.passengerWalkingSecondsPerPlatform = walkingSeconds;
			if (lateThresholdEdited)
				edited.settings.passengerLateThresholdSeconds = lateThreshold;
			if (noRouteWaitEdited)
				edited.settings.passengerNoRouteWaitSeconds = noRouteWait;
			for (std::size_t field = 0; field < routes.size(); ++field)
				if (routeEdited[field])
					edited.settings.*routes[field].second = routes[field].first->value();
			// An edited dwell model value is stored, also when it is the default, until Restore defaults leaves the keys out.
			if (coefficientsEdited)
				edited.settings.passengerDwellCoefficients = std::vector<double>(coefficients.begin(), coefficients.end());
			if (platformCrowdingEdited)
				edited.settings.passengerPlatformCrowdingThreshold = platformCrowding;
			if (onboardCrowdingEdited)
				edited.settings.passengerOnboardCrowdingThreshold = onboardCrowding;
			if (carBoardingEdited)
				edited.settings.passengerCarBoardingThreshold = carBoarding;
			if (couplingDistanceEdited)
				edited.settings.virtualCouplingDistanceM = couplingDistance;
			if (speedToleranceEdited)
				edited.settings.virtualCouplingSpeedToleranceMs = speedTolerance;
			if (authorityMarginEdited)
				edited.settings.endOfAuthorityMarginM = authorityMargin;
			if (marginKindEdited)
				edited.settings.safetyMarginKind = marginKind.toStdString();
			if (timeGapEdited)
				edited.settings.safetyMarginTimeGapSeconds = timeGap;
			if (marginDelayEdited)
				edited.settings.safetyMarginDelaySeconds = marginDelay;
			if (demandArrivalsEdited)
				edited.settings.passengerDemandArrivals = demandArrivals;
			if (platformCapacityLimitEdited)
				edited.settings.passengerPlatformCapacityLimit = platformCapacityLimit;
			if (passengerHistoryEdited)
				edited.settings.passengerHistory = passengerHistory;
			if (connectionHoldingEdited)
				edited.settings.connectionHolding = connectionHolding;
			if (holdMaxEdited)
				edited.settings.connectionHoldMaxSeconds = holdMax;
			if (holdMinPassengersEdited)
				edited.settings.connectionHoldMinPassengers = holdMinPassengers;
			if (dwellControlEdited)
				edited.settings.dwellControl = dwellControl;
			if (dwellControlMinEdited)
				edited.settings.dwellControlMinSeconds = dwellControlMin;
			if (dwellControlMaxHoldEdited)
				edited.settings.dwellControlMaxHoldSeconds = dwellControlMaxHold;
			if (dwellControlHeadwayFractionEdited)
				edited.settings.dwellControlHeadwayFraction = dwellControlHeadwayFraction;
			if (dwellControlLateThresholdEdited)
				edited.settings.dwellControlLateThresholdSeconds = dwellControlLateThreshold;
			if (baseTimeEdited)
				emit baseTimeChanged(m_baseTimeEdit->text());
		}))
		return;
	emit changed();
}

std::array<std::pair<QDoubleSpinBox*, double SceneSimulationSettings::*>, 5> CaseSettingsPanel::routeFields() const {
	return {{{m_inVehicleWeightEdit, &SceneSimulationSettings::passengerInVehicleWeight},
		{m_waitingWeightEdit, &SceneSimulationSettings::passengerWaitingWeight},
		{m_walkingWeightEdit, &SceneSimulationSettings::passengerWalkingWeight},
		{m_transferPenaltyEdit, &SceneSimulationSettings::passengerTransferPenaltySeconds},
		{m_crowdingWeightEdit, &SceneSimulationSettings::passengerCrowdingWeight}}};
}

void CaseSettingsPanel::showDwellModel(const SceneSimulationSettings& settings, bool loaded) {
	const std::array<double, kPassengerDwellCoefficientCount> coefficients = dwellCoefficients(settings);
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta) {
		const QSignalBlocker blocker(m_dwellCoefficientEdits[beta]);
		m_dwellCoefficientEdits[beta]->setValue(coefficients[beta]);
		m_dwellCoefficientEdits[beta]->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_platformCrowdingEdit);
		m_platformCrowdingEdit->setValue(settings.passengerPlatformCrowdingThreshold.value_or(kDefaultPassengerPlatformCrowdingThreshold));
		m_platformCrowdingEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_onboardCrowdingEdit);
		m_onboardCrowdingEdit->setValue(settings.passengerOnboardCrowdingThreshold.value_or(kDefaultPassengerOnboardCrowdingThreshold));
		m_onboardCrowdingEdit->setEnabled(loaded);
	}
	{
		const QSignalBlocker blocker(m_carBoardingEdit);
		m_carBoardingEdit->setValue(settings.passengerCarBoardingThreshold.value_or(kDefaultPassengerCarBoardingThreshold));
		m_carBoardingEdit->setEnabled(loaded);
	}
	m_dwellModelRestoreButton->setEnabled(loaded);
}

void CaseSettingsPanel::restoreDwellModelDefaults() {
	if (!hasScene())
		return;
	const SceneSimulationSettings& settings = m_document->model().settings;
	if (!settings.passengerDwellCoefficients && !settings.passengerPlatformCrowdingThreshold
		&& !settings.passengerOnboardCrowdingThreshold && !settings.passengerCarBoardingThreshold)
		return;
	if (!m_document->edit(SceneDocument::CaseSettings, "Restore dwell model defaults", [](SceneModel& edited) {
			edited.settings.passengerDwellCoefficients.reset();
			edited.settings.passengerPlatformCrowdingThreshold.reset();
			edited.settings.passengerOnboardCrowdingThreshold.reset();
			edited.settings.passengerCarBoardingThreshold.reset();
		}))
		return;
	showDwellModel(m_document->model().settings, true);
	emit changed();
}

void CaseSettingsPanel::enableSafetyMarginFields() {
	const QString kind = m_safetyMarginKindCombo->currentData().toString();
	m_safetyMarginTimeGapEdit->setEnabled(hasScene() && kind == QLatin1String("time_gap"));
	m_safetyMarginDelayEdit->setEnabled(hasScene() && kind == QLatin1String("relative_braking"));
}

void CaseSettingsPanel::commitCouplingServices() {
	if (!hasScene())
		return;
	std::vector<std::string> services;
	for (int row = 0; row < m_couplingServiceList->count(); ++row) {
		const QListWidgetItem* item = m_couplingServiceList->item(row);
		if (item->checkState() == Qt::Checked)
			services.push_back(item->text().toStdString());
	}
	// The order of the list in the file is not an edit.
	if (serviceSet(services) == serviceSet(m_document->model().settings.virtualCouplingServices))
		return;
	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings",
			[&services](SceneModel& edited) { edited.settings.virtualCouplingServices = services; }))
		return;
	m_couplingServicesNote->setText(couplingNoteText(services.empty()));
	emit changed();
}
