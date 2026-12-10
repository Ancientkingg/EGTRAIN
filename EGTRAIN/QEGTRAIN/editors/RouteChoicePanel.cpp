#include "editors/RouteChoicePanel.h"

#include "editors/EditorHelpers.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <vector>

RouteChoicePanel::RouteChoicePanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("routeChoicePanel");
	auto* layout = new QVBoxLayout(this);
	auto* group = new QGroupBox("Route choice model", this);
	group->setObjectName("routeChoiceGroup");
	auto* form = new QFormLayout(group);
	m_maxTransfersEdit = new QSpinBox(group);
	m_maxTransfersEdit->setObjectName("routeChoiceMaxTransfersEdit");
	m_maxTransfersEdit->setRange(0, kMaxPassengerMaxTransfers);
	m_maxTransfersEdit->setKeyboardTracking(false);
	m_maxTransfersEdit->setToolTip("The most transfers, a number of changes between trains, that a passenger plans when its journey "
								   "has no legs or its legs cannot be followed");
	form->addRow("Max number of transfers", m_maxTransfersEdit);
	const auto number = [group](const char* objectName, double minimum, double maximum, double step, const char* toolTip) {
		CompactDoubleSpinBox* edit = exactNumberEdit(objectName, group);
		edit->setRange(minimum, maximum);
		edit->setSingleStep(step);
		edit->setToolTip(toolTip);
		return edit;
	};
	m_inVehicleWeightEdit = number("routeChoiceInVehicleWeightEdit", 0.0, kMaxPassengerTimeWeight, 0.1,
		"A factor without unit: how much a second on board of a train counts when a passenger compares routes; 1 counts it as a "
		"second");
	form->addRow("In-vehicle time weight", m_inVehicleWeightEdit);
	m_waitingWeightEdit = number("routeChoiceWaitingWeightEdit", 0.0, kMaxPassengerTimeWeight, 0.1,
		"A factor without unit: how much a second of waiting on a platform counts when a passenger compares routes; 1 counts it as "
		"a second");
	form->addRow("Waiting time weight", m_waitingWeightEdit);
	m_walkingWeightEdit = number("routeChoiceWalkingWeightEdit", 0.0, kMaxPassengerTimeWeight, 0.1,
		"A factor without unit: how much a second of walking between two platforms counts when a passenger compares routes; 1 "
		"counts it as a second");
	form->addRow("Walking time weight", m_walkingWeightEdit);
	m_transferPenaltyEdit = number("routeChoiceTransferPenaltyEdit", 0.0, kMaxPassengerTransferPenaltySeconds, 60.0,
		"In seconds: each transfer counts as this many seconds of travel time when a passenger compares routes. Max number of "
		"transfers limits how many transfers a journey has");
	form->addRow("Transfer penalty (s per transfer)", m_transferPenaltyEdit);
	m_crowdingWeightEdit = number("routeChoiceCrowdingWeightEdit", kMinPassengerCrowdingWeight, kMaxPassengerCrowdingWeight, 0.1,
		"A factor without unit on the in-vehicle time weight, on a train whose passengers on board are above the max allowed "
		"onboard occupancy rate of the dwell time model; 1 ignores crowding. Platform crowding does not enter route choice");
	form->addRow("On-board crowding weight", m_crowdingWeightEdit);
	layout->addWidget(group);
	layout->addStretch();

	connect(m_maxTransfersEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	for (const auto& field : weightFields())
		connect(field.first, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { commit(); });
	RouteChoicePanel::refresh();
}

RouteChoicePanel::~RouteChoicePanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	m_maxTransfersEdit->disconnect(this);
	for (const auto& field : weightFields())
		field.first->disconnect(this);
}

void RouteChoicePanel::refresh() {
	const bool loaded = hasScene();
	const SceneSimulationSettings defaults;
	const SceneSimulationSettings& settings = loaded ? m_document->model().settings : defaults;
	showSetting(m_maxTransfersEdit, settings.passengerMaxTransfers, loaded);
	for (const auto& [edit, value] : weightFields())
		showSetting(edit, settings.*value, loaded);
}

void RouteChoicePanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	if (hasEditorFocus(m_maxTransfersEdit))
		m_maxTransfersEdit->interpretText();
	for (const auto& field : weightFields()) {
		if (hasEditorFocus(field.first))
			field.first->interpretText();
	}
	commit();
}

void RouteChoicePanel::commit() {
	if (!hasScene())
		return;
	const SceneSimulationSettings& stored = m_document->model().settings;
	// A number field shows a stored value outside its range at the nearest limit, which is not an edit.
	const int maxTransfers = m_maxTransfersEdit->value();
	const bool transfersEdited = shownValue(m_maxTransfersEdit, stored.passengerMaxTransfers) != maxTransfers;
	const auto weights = weightFields();
	std::vector<bool> weightEdited(weights.size());
	for (std::size_t field = 0; field < weights.size(); ++field)
		weightEdited[field] = shownValue(weights[field].first, stored.*weights[field].second) != weights[field].first->value();
	const bool anyWeightEdited = std::find(weightEdited.begin(), weightEdited.end(), true) != weightEdited.end();
	if (!transfersEdited && !anyWeightEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			if (transfersEdited)
				edited.settings.passengerMaxTransfers = maxTransfers;
			for (std::size_t field = 0; field < weights.size(); ++field) {
				if (weightEdited[field])
					edited.settings.*weights[field].second = weights[field].first->value();
			}
		}))
		return;
	emit changed();
}

std::array<std::pair<QDoubleSpinBox*, double SceneSimulationSettings::*>, 5> RouteChoicePanel::weightFields() const {
	return {{{m_inVehicleWeightEdit, &SceneSimulationSettings::passengerInVehicleWeight},
		{m_waitingWeightEdit, &SceneSimulationSettings::passengerWaitingWeight},
		{m_walkingWeightEdit, &SceneSimulationSettings::passengerWalkingWeight},
		{m_transferPenaltyEdit, &SceneSimulationSettings::passengerTransferPenaltySeconds},
		{m_crowdingWeightEdit, &SceneSimulationSettings::passengerCrowdingWeight}}};
}
