#include "editors/DwellModelPanel.h"

#include "editors/EditorHelpers.h"
#include "widgets/EditorLayout.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <limits>
#include <vector>

namespace {
// The dwell coefficients that a run uses: those of the case when it gives all eight, else the defaults.
std::array<double, kPassengerDwellCoefficientCount> dwellCoefficients(const SceneSimulationSettings& settings) {
	std::array<double, kPassengerDwellCoefficientCount> coefficients = kDefaultPassengerDwellCoefficients;
	if (settings.passengerDwellCoefficients && settings.passengerDwellCoefficients->size() == kPassengerDwellCoefficientCount)
		std::copy_n(settings.passengerDwellCoefficients->begin(), kPassengerDwellCoefficientCount, coefficients.begin());
	return coefficients;
}

// The text with the Greek letter in place of each "beta", as the tooltips show it.
QString withGreekBeta(const char* text) {
	return QString::fromLatin1(text).replace(QLatin1String("beta"), QStringLiteral("\u03B2"));
}
} // namespace

DwellModelPanel::DwellModelPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("dwellModelPanel");
	auto* layout = new QVBoxLayout(this);
	auto* group = new QGroupBox("Dwell time model", this);
	group->setObjectName("dwellModelGroup");
	auto* form = new QFormLayout(group);
	// The labels are long, so a narrow dock puts a field under its label instead of scrolling sideways.
	form->setRowWrapPolicy(QFormLayout::WrapLongRows);
	QLabel* description = EditorLayout::wrappedLabel("Parameters of Gibson's model for the interaction between boarding and "
													 "alighting passengers and the dwell of trains at stations.",
		group);
	description->setObjectName("dwellModelDescription");
	form->addRow(description);
	struct CoefficientField {
		const char* objectName;
		const char* label;
		double step;
		const char* toolTip;
	};
	const std::array<CoefficientField, kPassengerDwellCoefficientCount> coefficientFields{{
		{"dwellBeta0Edit", "Min dwell time to open and close doors", 1.0,
			"beta0: the least dwell of a stop in seconds, to open and close the doors, whatever the passengers"},
		{"dwellBeta1Edit", "Extra time on a crowded platform", 1.0,
			"beta1: the seconds added to the dwell when the platform is crowded"},
		{"dwellBeta2Edit", "Time per boarding passenger", 0.1,
			"beta2: the seconds per passenger who boards at a door; the slowest door decides the dwell"},
		{"dwellBeta3Edit", "Extra time per boarding passenger, crowded platform", 0.1,
			"beta3: the seconds added per passenger who boards at a door when the platform is crowded"},
		{"dwellBeta4Edit", "Extra time per boarding passenger, crowded car", 0.01,
			"beta4: the seconds added per passenger who boards at a door when the car is crowded"},
		{"dwellBeta5Edit", "Time per alighting passenger", 0.1,
			"beta5: the seconds per passenger who alights at a door, before the speed-up"},
		{"dwellBeta6Edit", "Alighting speed-up per passenger at a door", 0.01,
			"beta6: the time per alighting passenger is beta5 times exp(-beta6 times min(alighting at the door, 1 / beta6)) "
			"when beta6 is positive, so it stays at least beta5 / e"},
		{"dwellBeta7Edit", "Extra time per alighting passenger, crowded train", 0.1,
			"beta7: the seconds added per passenger who alights at a door when the train is crowded on board"},
	}};
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta) {
		const CoefficientField& field = coefficientFields[beta];
		m_coefficientEdits[beta] =
			rangedNumberEdit(field.objectName, 0.0, kMaxPassengerDwellCoefficient, field.step, withGreekBeta(field.toolTip), group);
		// The name of the field, then its beta in brackets with the Greek letter, such as "Time per boarding passenger (beta2)".
		form->addRow(QStringLiteral("%1 (\u03B2%2)").arg(QLatin1String(field.label)).arg(beta), m_coefficientEdits[beta]);
	}
	m_platformCrowdingEdit = rangedNumberEdit("dwellPlatformCrowdingEdit", 0.0, 1.0, 0.05,
		withGreekBeta("A platform is crowded, for beta1 and beta3, when its passengers are above this share of its capacity"), group);
	form->addRow("Platform crowded above (share of capacity)", m_platformCrowdingEdit);
	m_onboardCrowdingEdit = rangedNumberEdit("dwellOnboardCrowdingEdit", 0.0, 1.0, 0.05,
		withGreekBeta("A train is crowded, for beta7 and the on-board crowding weight of the route choice, when its passengers on "
					  "board are above this share of its capacity"),
		group);
	form->addRow("Max allowed onboard occupancy rate (for passenger comfort)", m_onboardCrowdingEdit);
	m_carBoardingEdit = wholeNumberEdit("dwellCarBoardingEdit", 0, std::numeric_limits<int>::max(),
		withGreekBeta("A car is crowded, for beta4, when more passengers than this board it at a stop"), group);
	form->addRow("Threshold no. boarding passengers per car triggering a crowded car boarding", m_carBoardingEdit);
	m_restoreButton = new QPushButton("Restore defaults", group);
	m_restoreButton->setObjectName("dwellModelRestoreButton");
	m_restoreButton->setToolTip("Gives every coefficient and threshold of the dwell model its default again");
	form->addRow(m_restoreButton);
	layout->addWidget(group);
	layout->addStretch();

	for (QAbstractSpinBox* field : numberFields())
		connectValueChanged(field, this, [this] { commit(); });
	connect(m_restoreButton, &QPushButton::clicked, this, &DwellModelPanel::restoreDefaults);
	DwellModelPanel::refresh();
}

DwellModelPanel::~DwellModelPanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	for (QAbstractSpinBox* field : numberFields())
		field->disconnect(this);
	m_restoreButton->disconnect(this);
}

void DwellModelPanel::refresh() {
	const bool loaded = hasScene();
	const SceneSimulationSettings defaults;
	const SceneSimulationSettings& settings = loaded ? m_document->model().settings : defaults;
	const std::array<double, kPassengerDwellCoefficientCount> coefficients = dwellCoefficients(settings);
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta)
		showSetting(m_coefficientEdits[beta], coefficients[beta], loaded);
	showSetting(m_platformCrowdingEdit, settings.passengerPlatformCrowdingThreshold.value_or(kDefaultPassengerPlatformCrowdingThreshold), loaded);
	showSetting(m_onboardCrowdingEdit, settings.passengerOnboardCrowdingThreshold.value_or(kDefaultPassengerOnboardCrowdingThreshold), loaded);
	showSetting(m_carBoardingEdit, settings.passengerCarBoardingThreshold.value_or(kDefaultPassengerCarBoardingThreshold), loaded);
	m_restoreButton->setEnabled(loaded);
}

void DwellModelPanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	for (QAbstractSpinBox* field : numberFields()) {
		if (hasEditorFocus(field))
			field->interpretText();
	}
	commit();
}

void DwellModelPanel::commit() {
	if (!hasScene())
		return;
	const SceneSimulationSettings& stored = m_document->model().settings;
	// An edited coefficient takes the value of its field, and the others keep what the run uses, also a stored value that their
	// field shows at a limit.
	std::array<double, kPassengerDwellCoefficientCount> coefficients = dwellCoefficients(stored);
	bool coefficientsEdited = false;
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta) {
		const QDoubleSpinBox* edit = m_coefficientEdits[beta];
		if (shownValue(edit, coefficients[beta]) != edit->value()) {
			coefficients[beta] = edit->value();
			coefficientsEdited = true;
		}
	}
	const double platformCrowding = m_platformCrowdingEdit->value();
	const double storedPlatformCrowding = stored.passengerPlatformCrowdingThreshold.value_or(kDefaultPassengerPlatformCrowdingThreshold);
	const bool platformCrowdingEdited = shownValue(m_platformCrowdingEdit, storedPlatformCrowding) != platformCrowding;
	const double onboardCrowding = m_onboardCrowdingEdit->value();
	const double storedOnboardCrowding = stored.passengerOnboardCrowdingThreshold.value_or(kDefaultPassengerOnboardCrowdingThreshold);
	const bool onboardCrowdingEdited = shownValue(m_onboardCrowdingEdit, storedOnboardCrowding) != onboardCrowding;
	const int carBoarding = m_carBoardingEdit->value();
	const int storedCarBoarding = stored.passengerCarBoardingThreshold.value_or(kDefaultPassengerCarBoardingThreshold);
	const bool carBoardingEdited = shownValue(m_carBoardingEdit, storedCarBoarding) != carBoarding;
	if (!coefficientsEdited && !platformCrowdingEdited && !onboardCrowdingEdited && !carBoardingEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			// An edited value is stored, also when it is the default, until Restore defaults leaves the keys out.
			SceneSimulationSettings& settings = edited.settings;
			if (coefficientsEdited)
				settings.passengerDwellCoefficients = std::vector<double>(coefficients.begin(), coefficients.end());
			if (platformCrowdingEdited)
				settings.passengerPlatformCrowdingThreshold = platformCrowding;
			if (onboardCrowdingEdited)
				settings.passengerOnboardCrowdingThreshold = onboardCrowding;
			if (carBoardingEdited)
				settings.passengerCarBoardingThreshold = carBoarding;
		}))
		return;
	emit changed();
}

void DwellModelPanel::restoreDefaults() {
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
	refresh();
	emit changed();
}

std::array<QAbstractSpinBox*, kPassengerDwellCoefficientCount + 3> DwellModelPanel::numberFields() const {
	std::array<QAbstractSpinBox*, kPassengerDwellCoefficientCount + 3> fields{};
	std::copy(m_coefficientEdits.begin(), m_coefficientEdits.end(), fields.begin());
	fields[kPassengerDwellCoefficientCount] = m_platformCrowdingEdit;
	fields[kPassengerDwellCoefficientCount + 1] = m_onboardCrowdingEdit;
	fields[kPassengerDwellCoefficientCount + 2] = m_carBoardingEdit;
	return fields;
}
