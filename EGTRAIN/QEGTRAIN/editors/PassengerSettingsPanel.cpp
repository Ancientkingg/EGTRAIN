#include "editors/PassengerSettingsPanel.h"

#include "editors/EditorHelpers.h"
#include "widgets/EditorLayout.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <initializer_list>
#include <string>

namespace {
// A row with the choices Yes and No of `question`, which a screen reader names with the question. `objectName` starts the
// object names of both.
QWidget* yesNoRow(const QString& question, const QString& objectName, const QString& toolTip, QRadioButton*& yes,
	QRadioButton*& no, QWidget* parent) {
	auto* row = new QWidget(parent);
	auto* layout = new QHBoxLayout(row);
	layout->setContentsMargins(0, 0, 0, 0);
	yes = new QRadioButton(QStringLiteral("Yes"), row);
	no = new QRadioButton(QStringLiteral("No"), row);
	yes->setObjectName(objectName + QStringLiteral("YesRadio"));
	no->setObjectName(objectName + QStringLiteral("NoRadio"));
	for (QRadioButton* choice : {yes, no}) {
		choice->setAccessibleName(QStringLiteral("%1: %2").arg(question, choice->text()));
		choice->setToolTip(toolTip);
		layout->addWidget(choice);
	}
	layout->addStretch();
	return row;
}

// Checks Yes or No without reporting it as an edit, and enables both while `enabled`.
void showChoice(QRadioButton* yes, QRadioButton* no, bool yesChosen, bool enabled) {
	const QSignalBlocker yesBlocker(yes);
	const QSignalBlocker noBlocker(no);
	(yesChosen ? yes : no)->setChecked(true);
	yes->setEnabled(enabled);
	no->setEnabled(enabled);
}
} // namespace

PassengerSettingsPanel::PassengerSettingsPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("passengerSettingsPanel");
	auto* layout = new QVBoxLayout(this);
	auto* group = new QGroupBox("General passenger settings", this);
	group->setObjectName("passengerGeneralGroup");
	auto* form = new QFormLayout(group);
	QLabel* preferences = EditorLayout::sectionHeading("Passenger preference settings", group);
	preferences->setObjectName("passengerPreferenceHeading");
	form->addRow(preferences);
	m_walkingSecondsEdit = wholeNumberEdit("passengerWalkingSecondsEdit", 0, kMaxPassengerWalkingSeconds,
		"The walking time of a passenger at a transfer, in seconds per platform number of difference between the two platforms; "
		"none on the same platform or when a platform number is unknown",
		group);
	form->addRow("Walking time across platforms (s per platform)", m_walkingSecondsEdit);
	m_lateThresholdEdit = wholeNumberEdit("passengerLateThresholdEdit", 0, kMaxPassengerLateThresholdSeconds,
		"Up to this delay in seconds a passenger keeps waiting for the planned train. A later train, or one that runs under a "
		"speed limit, is planned on predicted times, so the passenger may take another train",
		group);
	form->addRow("Max waiting time for a late service (s)", m_lateThresholdEdit);
	m_noRouteWaitEdit = wholeNumberEdit("passengerNoRouteWaitEdit", 0, kMaxPassengerNoRouteWaitSeconds,
		"How long in seconds a passenger with no train to its destination waits on the platform; after this time it leaves the "
		"network. It plans again whenever the network changes, and 0 leaves at once",
		group);
	form->addRow("Max waiting time with no journey option (s)", m_noRouteWaitEdit);
	m_passengerMassEdit = rangedNumberEdit("passengerMassEdit", 0.0, kMaxPassengerMassKg, 5.0,
		"The mass in kg that each passenger on board adds to the train, so that a full train accelerates slower and uses more "
		"energy. The default of 75 kg is an assumption for an adult with hand luggage, and 0 leaves the passengers out of the mass",
		group);
	form->addRow("Average passenger mass (kg)", m_passengerMassEdit);
	const QString brakesQuestion = QStringLiteral("Do the brakes adapt to the load?");
	form->addRow(brakesQuestion,
		yesNoRow(brakesQuestion, QStringLiteral("passengerBrakesAdapt"),
			QStringLiteral("Yes: a train with passengers brakes with the deceleration of its units, like an empty one. No: its brake "
						   "force stays that of the empty train, so its braking distance grows with the passengers on board"),
			m_brakesAdaptYes, m_brakesAdaptNo, group));
	m_demandArrivalsCombo = new QComboBox(group);
	m_demandArrivalsCombo->setObjectName("passengerDemandArrivalsCombo");
	m_demandArrivalsCombo->addItem("Deterministic", QStringLiteral("even"));
	m_demandArrivalsCombo->addItem("Random", QStringLiteral("random"));
	m_demandArrivalsCombo->setToolTip("When the passengers of a demand slice arrive at their origin platform: Deterministic spreads "
									  "them evenly over the period of the slice, Random places them at independent random times");
	form->addRow("Arrival times at origin platform", m_demandArrivalsCombo);
	const QString queueQuestion = QStringLiteral("Join the waiting queue even on a full platform");
	form->addRow(queueQuestion,
		yesNoRow(queueQuestion, QStringLiteral("passengerFullPlatformQueue"),
			QStringLiteral("Yes: passengers join the waiting queue on their platform even when it is full. No: a passenger who "
						   "would exceed the capacity of the platform waits at the station entrance until there is room"),
			m_fullPlatformQueueYes, m_fullPlatformQueueNo, group));
	const QString detailsQuestion = QStringLiteral("Visualize real-time journey details");
	form->addRow(detailsQuestion,
		yesNoRow(detailsQuestion, QStringLiteral("passengerJourneyDetails"),
			QStringLiteral("Yes: a run records what each passenger does, for the passenger monitor and PassengerEvents.txt. No "
						   "saves memory in runs with very many passengers"),
			m_journeyDetailsYes, m_journeyDetailsNo, group));
	layout->addWidget(group);
	layout->addStretch();

	for (QAbstractSpinBox* field : numberFields())
		connectValueChanged(field, this, [this] { commit(); });
	connect(m_demandArrivalsCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { commit(); });
	// Yes toggles with every choice: it is checked or the other choice has taken its place.
	for (QRadioButton* yes : {m_brakesAdaptYes, m_fullPlatformQueueYes, m_journeyDetailsYes})
		connect(yes, &QRadioButton::toggled, this, [this](bool) { commit(); });
	PassengerSettingsPanel::refresh();
}

PassengerSettingsPanel::~PassengerSettingsPanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	for (QAbstractSpinBox* field : numberFields())
		field->disconnect(this);
	for (QObject* choice :
		std::initializer_list<QObject*>{m_brakesAdaptYes, m_demandArrivalsCombo, m_fullPlatformQueueYes, m_journeyDetailsYes})
		choice->disconnect(this);
}

void PassengerSettingsPanel::refresh() {
	const bool loaded = hasScene();
	const SceneSimulationSettings defaults;
	const SceneSimulationSettings& settings = loaded ? m_document->model().settings : defaults;
	showSetting(m_walkingSecondsEdit, settings.passengerWalkingSecondsPerPlatform, loaded);
	showSetting(m_lateThresholdEdit, settings.passengerLateThresholdSeconds, loaded);
	showSetting(m_noRouteWaitEdit, settings.passengerNoRouteWaitSeconds, loaded);
	showSetting(m_passengerMassEdit, settings.passengerMassKg, loaded);
	showChoice(m_brakesAdaptYes, m_brakesAdaptNo, settings.passengerBrakesAdaptToLoad, loaded);
	{
		const QSignalBlocker blocker(m_demandArrivalsCombo);
		m_demandArrivalsCombo->setCurrentIndex(settings.passengerDemandArrivals == "random" ? 1 : 0);
		m_demandArrivalsCombo->setEnabled(loaded);
	}
	showChoice(m_fullPlatformQueueYes, m_fullPlatformQueueNo, !settings.passengerPlatformCapacityLimit, loaded);
	showChoice(m_journeyDetailsYes, m_journeyDetailsNo, settings.passengerHistory != "off", loaded);
}

void PassengerSettingsPanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	for (QAbstractSpinBox* field : numberFields()) {
		if (hasEditorFocus(field))
			field->interpretText();
	}
	commit();
}

void PassengerSettingsPanel::commit() {
	if (!hasScene())
		return;
	const SceneSimulationSettings& stored = m_document->model().settings;
	// A number field shows a stored value outside its range at the nearest limit, which is not an edit.
	const int walkingSeconds = m_walkingSecondsEdit->value();
	const bool walkingEdited = shownValue(m_walkingSecondsEdit, stored.passengerWalkingSecondsPerPlatform) != walkingSeconds;
	const int lateThreshold = m_lateThresholdEdit->value();
	const bool lateThresholdEdited = shownValue(m_lateThresholdEdit, stored.passengerLateThresholdSeconds) != lateThreshold;
	const int noRouteWait = m_noRouteWaitEdit->value();
	const bool noRouteWaitEdited = shownValue(m_noRouteWaitEdit, stored.passengerNoRouteWaitSeconds) != noRouteWait;
	const double passengerMass = m_passengerMassEdit->value();
	const bool passengerMassEdited = shownValue(m_passengerMassEdit, stored.passengerMassKg) != passengerMass;
	const bool brakesAdapt = m_brakesAdaptYes->isChecked();
	const bool brakesAdaptEdited = stored.passengerBrakesAdaptToLoad != brakesAdapt;
	const std::string demandArrivals = m_demandArrivalsCombo->currentData().toString().toStdString();
	const bool demandArrivalsEdited = (stored.passengerDemandArrivals == "random" ? "random" : "even") != demandArrivals;
	const bool platformCapacityLimit = m_fullPlatformQueueNo->isChecked();
	const bool platformCapacityLimitEdited = stored.passengerPlatformCapacityLimit != platformCapacityLimit;
	const std::string passengerHistory = m_journeyDetailsNo->isChecked() ? "off" : "on";
	const bool passengerHistoryEdited = (stored.passengerHistory == "off" ? "off" : "on") != passengerHistory;
	if (!walkingEdited && !lateThresholdEdited && !noRouteWaitEdited && !passengerMassEdited && !brakesAdaptEdited
		&& !demandArrivalsEdited && !platformCapacityLimitEdited && !passengerHistoryEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			SceneSimulationSettings& settings = edited.settings;
			if (walkingEdited)
				settings.passengerWalkingSecondsPerPlatform = walkingSeconds;
			if (lateThresholdEdited)
				settings.passengerLateThresholdSeconds = lateThreshold;
			if (noRouteWaitEdited)
				settings.passengerNoRouteWaitSeconds = noRouteWait;
			if (passengerMassEdited)
				settings.passengerMassKg = passengerMass;
			if (brakesAdaptEdited)
				settings.passengerBrakesAdaptToLoad = brakesAdapt;
			if (demandArrivalsEdited)
				settings.passengerDemandArrivals = demandArrivals;
			if (platformCapacityLimitEdited)
				settings.passengerPlatformCapacityLimit = platformCapacityLimit;
			if (passengerHistoryEdited)
				settings.passengerHistory = passengerHistory;
		}))
		return;
	emit changed();
}

std::array<QAbstractSpinBox*, 4> PassengerSettingsPanel::numberFields() const {
	return {m_walkingSecondsEdit, m_lateThresholdEdit, m_noRouteWaitEdit, m_passengerMassEdit};
}
