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
	m_safetyMarginKindCombo->addItem("Fixed", QStringLiteral("fixed"));
	m_safetyMarginKindCombo->addItem("Time gap", QStringLiteral("time_gap"));
	m_safetyMarginKindCombo->addItem("Relative braking", QStringLiteral("relative_braking"));
	m_safetyMarginKindCombo->setToolTip("The distance that a train at level 3 or 4 keeps behind the tail of the train ahead: the "
										"authority margin at every speed, the authority margin plus its speed times the time gap, or "
										"the authority margin plus the braking distance that it needs beyond that of the train ahead "
										"plus its speed times the delay");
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

	for (QDoubleSpinBox* edit : numberFields())
		connect(edit, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { commit(); });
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
	for (QDoubleSpinBox* edit : numberFields())
		edit->disconnect(this);
	m_safetyMarginKindCombo->disconnect(this);
	m_couplingServiceList->disconnect(this);
}

void VirtualCouplingPanel::refresh() {
	const bool loaded = hasScene();
	const SceneSimulationSettings defaults;
	const SceneSimulationSettings& settings = loaded ? m_document->model().settings : defaults;
	showSetting(m_couplingDistanceEdit, settings.virtualCouplingDistanceM, loaded);
	showSetting(m_couplingSpeedToleranceEdit, settings.virtualCouplingSpeedToleranceMs, loaded);
	showSetting(m_authorityMarginEdit, settings.endOfAuthorityMarginM, loaded);
	{
		const QSignalBlocker blocker(m_safetyMarginKindCombo);
		m_safetyMarginKindCombo->setCurrentIndex(m_safetyMarginKindCombo->findData(safetyMarginKindKey(settings)));
		m_safetyMarginKindCombo->setEnabled(loaded);
	}
	showSetting(m_safetyMarginTimeGapEdit, settings.safetyMarginTimeGapSeconds, false);
	showSetting(m_safetyMarginDelayEdit, settings.safetyMarginDelaySeconds, false);
	enableSafetyMarginFields();
	const std::vector<std::string>& listed = settings.virtualCouplingServices;
	{
		const QSignalBlocker blocker(m_couplingServiceList);
		m_couplingServiceList->clear();
		std::vector<std::string> ids;
		if (loaded)
			for (const SceneService& service : m_document->model().services)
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

void VirtualCouplingPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// The panel edits no service, so this is an edit of another panel. The text being typed in a field is taken first, so
	// that refresh() does not drop it; the list of services that couple is not taken, and refresh() shows it from the model.
	if (kinds.testFlag(SceneDocument::Services)) {
		takePendingText();
		refresh();
	}
}

void VirtualCouplingPanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	for (QDoubleSpinBox* edit : numberFields()) {
		if (hasEditorFocus(edit))
			edit->interpretText();
	}
	commit();
}

void VirtualCouplingPanel::commit() {
	if (!hasScene())
		return;
	const SceneSimulationSettings& stored = m_document->model().settings;
	// A number field shows a stored value outside its range at the nearest limit, which is not an edit.
	const double couplingDistance = m_couplingDistanceEdit->value();
	const bool couplingDistanceEdited = shownValue(m_couplingDistanceEdit, stored.virtualCouplingDistanceM) != couplingDistance;
	const double speedTolerance = m_couplingSpeedToleranceEdit->value();
	const bool speedToleranceEdited = shownValue(m_couplingSpeedToleranceEdit, stored.virtualCouplingSpeedToleranceMs) != speedTolerance;
	const double authorityMargin = m_authorityMarginEdit->value();
	const bool authorityMarginEdited = shownValue(m_authorityMarginEdit, stored.endOfAuthorityMarginM) != authorityMargin;
	const QString marginKind = m_safetyMarginKindCombo->currentData().toString();
	const bool marginKindEdited = safetyMarginKindKey(stored) != marginKind;
	const double timeGap = m_safetyMarginTimeGapEdit->value();
	const bool timeGapEdited = shownValue(m_safetyMarginTimeGapEdit, stored.safetyMarginTimeGapSeconds) != timeGap;
	const double marginDelay = m_safetyMarginDelayEdit->value();
	const bool marginDelayEdited = shownValue(m_safetyMarginDelayEdit, stored.safetyMarginDelaySeconds) != marginDelay;
	if (!couplingDistanceEdited && !speedToleranceEdited && !authorityMarginEdited && !marginKindEdited && !timeGapEdited
		&& !marginDelayEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			SceneSimulationSettings& settings = edited.settings;
			if (couplingDistanceEdited)
				settings.virtualCouplingDistanceM = couplingDistance;
			if (speedToleranceEdited)
				settings.virtualCouplingSpeedToleranceMs = speedTolerance;
			if (authorityMarginEdited)
				settings.endOfAuthorityMarginM = authorityMargin;
			if (marginKindEdited)
				settings.safetyMarginKind = marginKind.toStdString();
			if (timeGapEdited)
				settings.safetyMarginTimeGapSeconds = timeGap;
			if (marginDelayEdited)
				settings.safetyMarginDelaySeconds = marginDelay;
		}))
		return;
	emit changed();
}

void VirtualCouplingPanel::enableSafetyMarginFields() {
	const QString kind = m_safetyMarginKindCombo->currentData().toString();
	m_safetyMarginTimeGapEdit->setEnabled(hasScene() && kind == QLatin1String("time_gap"));
	m_safetyMarginDelayEdit->setEnabled(hasScene() && kind == QLatin1String("relative_braking"));
}

void VirtualCouplingPanel::commitCouplingServices() {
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

std::array<QDoubleSpinBox*, 5> VirtualCouplingPanel::numberFields() const {
	return {m_couplingDistanceEdit, m_couplingSpeedToleranceEdit, m_authorityMarginEdit, m_safetyMarginTimeGapEdit,
		m_safetyMarginDelayEdit};
}
