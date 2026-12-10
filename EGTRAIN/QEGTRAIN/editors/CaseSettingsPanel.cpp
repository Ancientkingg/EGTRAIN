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
#include <QSignalBlocker>
#include <QSpinBox>

#include <algorithm>
#include <string>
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
	layout->addRow("Duration (s)", m_durationSecondsEdit);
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
	for (QDoubleSpinBox* edit : {m_durationSecondsEdit, m_couplingDistanceEdit, m_couplingSpeedToleranceEdit, m_authorityMarginEdit,
			 m_safetyMarginTimeGapEdit, m_safetyMarginDelayEdit})
		connect(edit, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { commit(); });
	connect(m_couplingServiceList, &QListWidget::itemChanged, this, [this](QListWidgetItem*) { commitCouplingServices(); });
	connect(m_safetyMarginKindCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
		commit();
		enableSafetyMarginFields();
	});
	connect(m_connectionHoldingCheck, &QCheckBox::toggled, this, [this](bool) { commit(); });
	connect(m_connectionHoldMaxEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	connect(m_connectionHoldMinPassengersEdit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	CaseSettingsPanel::refresh();
}

CaseSettingsPanel::~CaseSettingsPanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	QObject* const fields[] = {m_nameEdit, m_descriptionEdit, m_baseTimeEdit, m_durationSecondsEdit, m_connectionHoldingCheck,
		m_connectionHoldMaxEdit, m_connectionHoldMinPassengersEdit, m_couplingDistanceEdit, m_couplingSpeedToleranceEdit,
		m_authorityMarginEdit, m_safetyMarginKindCombo, m_safetyMarginTimeGapEdit, m_safetyMarginDelayEdit, m_couplingServiceList};
	for (QObject* field : fields)
		field->disconnect(this);
}

void CaseSettingsPanel::setCommandLineOverrides(std::optional<double> durationSeconds) {
	const QString text = commandLineOverrideText({{"-h", durationSeconds}});
	m_overrideNotice->setText(text);
	m_overrideNotice->setVisible(!text.isEmpty());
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
	for (QDoubleSpinBox* edit : {m_durationSecondsEdit, m_couplingDistanceEdit, m_couplingSpeedToleranceEdit, m_authorityMarginEdit,
			 m_safetyMarginTimeGapEdit, m_safetyMarginDelayEdit}) {
		if (hasEditorFocus(edit))
			edit->interpretText();
	}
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
	const bool baseTimeEdited = model.baseTime != baseTime;
	// A number field shows a stored value outside its range at the nearest limit, which is not an edit.
	const bool durationEdited = shownValue(m_durationSecondsEdit, model.settings.durationSeconds) != durationSeconds;
	const bool connectionHolding = m_connectionHoldingCheck->isChecked();
	const int holdMax = m_connectionHoldMaxEdit->value();
	const int holdMinPassengers = m_connectionHoldMinPassengersEdit->value();
	const bool connectionHoldingEdited = model.settings.connectionHolding != connectionHolding;
	const bool holdMaxEdited = std::clamp(model.settings.connectionHoldMaxSeconds, 0, kMaxConnectionHoldMaxSeconds) != holdMax;
	const bool holdMinPassengersEdited = std::clamp(model.settings.connectionHoldMinPassengers, 1, kMaxConnectionHoldMinPassengers) != holdMinPassengers;
	const bool holdEdited = connectionHoldingEdited || holdMaxEdited || holdMinPassengersEdited;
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
	if (model.name == name && model.description == description && !baseTimeEdited && !durationEdited && !holdEdited && !couplingEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			edited.name = name;
			edited.description = description;
			edited.baseTime = baseTime;
			if (durationEdited) {
				edited.settings.hasDuration = true;
				edited.settings.durationSeconds = durationSeconds;
			}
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
			if (connectionHoldingEdited)
				edited.settings.connectionHolding = connectionHolding;
			if (holdMaxEdited)
				edited.settings.connectionHoldMaxSeconds = holdMax;
			if (holdMinPassengersEdited)
				edited.settings.connectionHoldMinPassengers = holdMinPassengers;
			if (baseTimeEdited)
				emit baseTimeChanged(m_baseTimeEdit->text());
		}))
		return;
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
