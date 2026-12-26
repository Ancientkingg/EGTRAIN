#include "editors/VirtualCouplingPanel.h"

#include "editors/EditorHelpers.h"
#include "widgets/ChoiceComboBox.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace {
// The line under the list of the services that couple, for a list with no service or with some.
QString couplingNoteText(bool none) {
	return none ? QStringLiteral("No service is checked, so every train in a level 4 area can couple.")
				: QStringLiteral("Only trains of checked services couple, and only to each other.");
}

// The key of the kind of safety margin that settings give, with "fixed" for a key that names no kind.
QString safetyMarginKindKey(const SceneSimulationSettings& settings) {
	return safetyMarginKindNamed(settings.safetyMarginKind) ? QString::fromStdString(settings.safetyMarginKind)
															: QString::fromLatin1(kDefaultSafetyMarginKind);
}
} // namespace

VirtualCouplingPanel::VirtualCouplingPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("virtualCouplingPanel");
	auto* layout = new QVBoxLayout(this);
	m_levelNote = new QLabel("These settings apply at levels 3 and 4.", this);
	m_levelNote->setObjectName("virtualCouplingLevelNote");
	m_levelNote->setWordWrap(true);
	layout->addWidget(m_levelNote);

	QGroupBox* coupling = new QGroupBox("Virtual coupling", this);
	coupling->setObjectName("virtualCouplingGroup");
	QFormLayout* couplingLayout = new QFormLayout(coupling);
	m_couplingDistanceEdit = rangedNumberEdit("couplingDistanceEdit", kMinVirtualCouplingDistanceM, kMaxVirtualCouplingDistanceM, 1.0,
		"A train couples to the train ahead within this distance of the end of authority that the train ahead reports, and a coupled "
		"train leaves the following mode when it falls further behind it",
		coupling);
	couplingLayout->addRow("Coupling distance (m)", m_couplingDistanceEdit);
	m_couplingSpeedToleranceEdit = rangedNumberEdit("couplingSpeedToleranceEdit", kMinVirtualCouplingSpeedToleranceMs,
		kMaxVirtualCouplingSpeedToleranceMs, 0.1, "A train couples to the train ahead when their speeds differ by less than this",
		coupling);
	couplingLayout->addRow("Speed tolerance (m/s)", m_couplingSpeedToleranceEdit);
	m_authorityMarginEdit = rangedNumberEdit("authorityMarginEdit", kMinEndOfAuthorityMarginM, kMaxEndOfAuthorityMarginM, 1.0,
		"At levels 3 and 4 every train reports an end of authority this far behind its tail and one this far ahead of its head; "
		"it is the smallest safety margin of every kind",
		coupling);
	couplingLayout->addRow("Authority margin, levels 3 and 4 (m)", m_authorityMarginEdit);
	m_safetyMarginKindCombo = new ChoiceComboBox(coupling);
	m_safetyMarginKindCombo->setObjectName("safetyMarginKindCombo");
	for (const SafetyMarginKindName& kind : kSafetyMarginKindNames)
		m_safetyMarginKindCombo->addItem(kind.label, QString::fromLatin1(kind.key));
	m_safetyMarginKindCombo->setToolTip("The distance that a train at level 3 or 4 keeps behind the tail of the train ahead: the "
										"authority margin at every speed, the authority margin plus its speed times the time gap, "
										"the authority margin plus the braking distance that it needs beyond that of the train ahead "
										"plus its speed times the delay, or the authority margin plus a part each for the position "
										"errors, the delays and an emergency braking of the train ahead");
	couplingLayout->addRow("Safety margin", m_safetyMarginKindCombo);
	m_safetyMarginTimeGapEdit = rangedNumberEdit("safetyMarginTimeGapEdit", 0.0, kMaxSafetyMarginSeconds, 0.1,
		"The time gap of the kind Time gap: a train keeps its speed times this behind the authority margin of the train ahead",
		coupling);
	couplingLayout->addRow("Time gap (s)", m_safetyMarginTimeGapEdit);
	m_safetyMarginDelayEdit = rangedNumberEdit("safetyMarginDelayEdit", 0.0, kMaxSafetyMarginSeconds, 0.1,
		"The delay of the kind Relative braking, for the reaction and the communication between the trains: a train keeps its "
		"speed times this on top of the braking distances",
		coupling);
	couplingLayout->addRow("Delay (s)", m_safetyMarginDelayEdit);
	m_communicationDelayEdit = rangedNumberEdit("safetyMarginCommunicationDelayEdit", 0.0, kMaxSafetyMarginSeconds, 0.1,
		"The communication delay of the kind Dynamic (risk factors): the age of what a train at level 4 knows of the train ahead, in "
		"which it may run further than the train ahead",
		coupling);
	couplingLayout->addRow("Communication delay (s)", m_communicationDelayEdit);
	m_controlDelayEdit = rangedNumberEdit("safetyMarginControlDelayEdit", 0.0, kMaxSafetyMarginSeconds, 0.1,
		"The control delay of the kind Dynamic (risk factors): the time in which a train changes its traction or brakes after it "
		"receives data, for the rolling stock units that give no control delay of their own",
		coupling);
	couplingLayout->addRow("Control delay (s)", m_controlDelayEdit);
	m_odometerErrorEdit = rangedNumberEdit("safetyMarginOdometerErrorEdit", 0.0, kMaxSafetyMarginErrorM, 1.0,
		"The odometer error of a train at a signal, for the kind Dynamic (risk factors); it counts for the train and for the train ahead",
		coupling);
	couplingLayout->addRow("Odometer error (m)", m_odometerErrorEdit);
	m_odometerErrorShareEdit = rangedNumberEdit("safetyMarginOdometerErrorShareEdit", 0.0, 1.0, 0.01,
		"The share of the distance since the last signal by which the odometer error grows, such as 0.05 for 5 m in 100 m",
		coupling);
	couplingLayout->addRow("Odometer error (share of distance)", m_odometerErrorShareEdit);
	m_gnssErrorEdit = rangedNumberEdit("safetyMarginGnssErrorEdit", 0.0, kMaxSafetyMarginErrorM, 1.0,
		"The error of satellite positioning of a train, for the kind Dynamic (risk factors); it counts for the train and for the train ahead",
		coupling);
	couplingLayout->addRow("GNSS error (m)", m_gnssErrorEdit);
	m_couplingServiceList = new QListWidget(coupling);
	m_couplingServiceList->setObjectName("couplingServiceList");
	m_couplingServiceList->setToolTip("A train of a checked service couples only to a train of a checked service; the other trains "
									  "keep their distance as at level 3. With none checked every train can couple");
	couplingLayout->addRow("Services that couple", m_couplingServiceList);
	m_couplingServicesNote = new QLabel(coupling);
	m_couplingServicesNote->setObjectName("couplingServicesNote");
	m_couplingServicesNote->setWordWrap(true);
	couplingLayout->addRow(m_couplingServicesNote);
	layout->addWidget(coupling);

	m_numberFields = {{m_couplingDistanceEdit, &SceneSimulationSettings::virtualCouplingDistanceM},
		{m_couplingSpeedToleranceEdit, &SceneSimulationSettings::virtualCouplingSpeedToleranceMs},
		{m_authorityMarginEdit, &SceneSimulationSettings::endOfAuthorityMarginM},
		{m_safetyMarginTimeGapEdit, &SceneSimulationSettings::safetyMarginTimeGapSeconds, "time_gap"},
		{m_safetyMarginDelayEdit, &SceneSimulationSettings::safetyMarginDelaySeconds, "relative_braking"},
		{m_communicationDelayEdit, &SceneSimulationSettings::safetyMarginCommunicationDelaySeconds, "dynamic"},
		{m_controlDelayEdit, &SceneSimulationSettings::safetyMarginControlDelaySeconds, "dynamic"},
		{m_odometerErrorEdit, &SceneSimulationSettings::safetyMarginOdometerErrorM, "dynamic"},
		{m_odometerErrorShareEdit, &SceneSimulationSettings::safetyMarginOdometerErrorShare, "dynamic"},
		{m_gnssErrorEdit, &SceneSimulationSettings::safetyMarginGnssErrorM, "dynamic"}};
	for (const NumberField& field : m_numberFields)
		connect(field.edit, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { commit(); });
	connect(m_couplingServiceList, &QListWidget::itemChanged, this, [this](QListWidgetItem*) { commitCouplingServices(); });
	connect(m_safetyMarginKindCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
		commit();
		enableSafetyMarginFields();
	});
	VirtualCouplingPanel::refresh();
}

VirtualCouplingPanel::~VirtualCouplingPanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	for (const NumberField& field : m_numberFields)
		field.edit->disconnect(this);
	m_safetyMarginKindCombo->disconnect(this);
	m_couplingServiceList->disconnect(this);
}

void VirtualCouplingPanel::refresh() {
	const bool loaded = hasScene();
	const SceneSimulationSettings defaults;
	const SceneSimulationSettings& settings = loaded ? m_document->model().settings : defaults;
	for (const NumberField& field : m_numberFields)
		showSetting(field.edit, settings.*field.setting, loaded && !field.marginKind);
	{
		const QSignalBlocker blocker(m_safetyMarginKindCombo);
		m_safetyMarginKindCombo->setCurrentIndex(m_safetyMarginKindCombo->findData(safetyMarginKindKey(settings)));
		m_safetyMarginKindCombo->setEnabled(loaded);
	}
	enableSafetyMarginFields();
	std::vector<std::pair<std::string, QString>> services;
	if (loaded)
		for (const SceneService& service : m_document->model().services)
			services.emplace_back(service.id, QString::fromStdString(service.id));
	showIdChecks(m_couplingServiceList, std::move(services), settings.virtualCouplingServices);
	m_couplingServiceList->setEnabled(loaded);
	m_couplingServicesNote->setText(couplingNoteText(settings.virtualCouplingServices.empty()));
}

void VirtualCouplingPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// The panel edits no service, so this is an edit of another panel. The text being typed in a field is taken first, so
	// that refresh() does not drop it; the list of services that couple is not taken, and refresh() shows it from the model.
	if (kinds.testFlag(SceneDocument::Services)) {
		takePendingText();
		refresh();
	} else if (kinds.testFlag(SceneDocument::Scenarios)) {
		enableSafetyMarginFields();
	}
}

void VirtualCouplingPanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	for (const NumberField& field : m_numberFields) {
		if (hasEditorFocus(field.edit))
			field.edit->interpretText();
	}
	commit();
}

void VirtualCouplingPanel::commit() {
	if (!hasScene())
		return;
	const SceneSimulationSettings& stored = m_document->model().settings;
	std::vector<std::pair<double SceneSimulationSettings::*, double>> edits;
	for (const NumberField& field : m_numberFields) {
		// A number field shows a stored value outside its range at the nearest limit, which is not an edit.
		const double value = field.edit->value();
		if (shownValue(field.edit, stored.*field.setting) != value)
			edits.emplace_back(field.setting, value);
	}
	const QString marginKind = m_safetyMarginKindCombo->currentData().toString();
	const bool marginKindEdited = safetyMarginKindKey(stored) != marginKind;
	if (edits.empty() && !marginKindEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			for (const auto& [setting, value] : edits)
				edited.settings.*setting = value;
			if (marginKindEdited)
				edited.settings.safetyMarginKind = marginKind.toStdString();
		}))
		return;
	emit changed();
}

void VirtualCouplingPanel::enableSafetyMarginFields() {
	// A run of a scenario with a kind of its own takes the settings of that kind from the case.
	const auto used = [this](const char* kind) {
		if (!hasScene())
			return false;
		const std::vector<SceneScenario>& scenarios = m_document->model().scenarios;
		return m_safetyMarginKindCombo->currentData().toString() == QLatin1String(kind)
			|| std::any_of(scenarios.begin(), scenarios.end(),
				[kind](const SceneScenario& scenario) { return scenario.safetyMarginKind == kind; });
	};
	for (const NumberField& field : m_numberFields)
		if (field.marginKind)
			field.edit->setEnabled(used(field.marginKind));
}

void VirtualCouplingPanel::commitCouplingServices() {
	if (!hasScene())
		return;
	const std::vector<std::string> services = checkedIds(m_couplingServiceList);
	if (sameIds(services, m_document->model().settings.virtualCouplingServices))
		return;
	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings",
			[&services](SceneModel& edited) { edited.settings.virtualCouplingServices = services; }))
		return;
	m_couplingServicesNote->setText(couplingNoteText(services.empty()));
	emit changed();
}
