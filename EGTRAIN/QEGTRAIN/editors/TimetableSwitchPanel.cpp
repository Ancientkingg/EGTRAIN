#include "editors/TimetableSwitchPanel.h"

#include "editors/EditorHelpers.h"
#include "scene/SceneIds.h"
#include "widgets/ChoiceComboBox.h"
#include "widgets/CompactDoubleSpinBox.h"
#include "widgets/EditorLayout.h"

#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>

namespace {

// The end of a new switch when the case gives no duration: one hour.
constexpr double kDefaultEndSeconds = 3600.0;

// The timetable variant of the scene with the id, or null.
const SceneTimetableVariant* findVariant(const SceneModel& model, const std::string& id) {
	const auto found = std::find_if(model.timetables.begin(), model.timetables.end(),
		[&id](const SceneTimetableVariant& variant) { return variant.id == id; });
	return found != model.timetables.end() ? &*found : nullptr;
}

// The row of the list: the variant and the window, such as "closure: Closure timetable from 400 s to 1000 s".
QString switchText(const SceneModel& model, const SceneTimetableSwitch& timetableSwitch) {
	const SceneTimetableVariant* variant = findVariant(model, timetableSwitch.timetable);
	const QString name = variant			? timetableVariantLabel(*variant)
		: timetableSwitch.timetable.empty() ? QStringLiteral("(none)")
											: QString("%1 (missing)").arg(QString::fromStdString(timetableSwitch.timetable));
	return QString("%1: %2 from %3 s to %4 s")
		.arg(QString::fromStdString(timetableSwitch.id), name, QString::number(timetableSwitch.startSeconds, 'g', 12),
			QString::number(timetableSwitch.endSeconds, 'g', 12));
}

// True when the incident has an end; as the run reads it, an end other than 0 counts as given.
bool hasEnd(const SceneIncident& incident) {
	return incident.hasEndSeconds || incident.endSeconds != 0.0;
}

} // namespace

TimetableSwitchPanel::TimetableSwitchPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("timetableSwitchPanel");
	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->addWidget(new QLabel("Timetable switches", this));
	// The list shows about three rows above its buttons in one row, so that the fields below keep the height of a short dock.
	m_listWidget = new QListWidget(this);
	m_listWidget->setObjectName("timetableSwitchListWidget");
	m_listWidget->setAccessibleName("Timetable switch library");
	m_listWidget->setFixedHeight(m_listWidget->fontMetrics().lineSpacing() * 3 + 2 * m_listWidget->frameWidth());
	layout->addWidget(m_listWidget);
	QGridLayout* buttonLayout = new QGridLayout();
	m_addButton = new QPushButton("Add", this);
	m_addButton->setObjectName("timetableSwitchAddButton");
	m_duplicateButton = new QPushButton("Duplicate", this);
	m_duplicateButton->setObjectName("timetableSwitchDuplicateButton");
	m_deleteButton = new QPushButton("Delete", this);
	m_deleteButton->setObjectName("timetableSwitchDeleteButton");
	buttonLayout->addWidget(m_addButton, 0, 0);
	buttonLayout->addWidget(m_duplicateButton, 0, 1);
	buttonLayout->addWidget(m_deleteButton, 0, 2);
	layout->addLayout(buttonLayout);
	m_emptyStateLabel = EditorLayout::emptyStateLabel(this);
	m_emptyStateLabel->setObjectName("timetableSwitchEmptyStateLabel");
	layout->addWidget(m_emptyStateLabel);
	QFormLayout* detailLayout = new QFormLayout();
	m_timetableCombo = new ChoiceComboBox(this);
	m_timetableCombo->setObjectName("timetableSwitchTimetableCombo");
	m_timetableCombo->setToolTip("The timetable variant that runs instead of the regular services that it replaces");
	detailLayout->addRow("Timetable variant", m_timetableCombo);
	m_startEdit = new CompactDoubleSpinBox(this);
	m_startEdit->setObjectName("timetableSwitchStartEdit");
	m_startEdit->setRange(0.0, std::numeric_limits<double>::max());
	m_startEdit->setDecimals(std::numeric_limits<double>::max_digits10);
	m_startEdit->setKeyboardTracking(false);
	m_startEdit->setToolTip("The occurrences whose first planned departure is at or after this time, in seconds from the start of the "
							"run, run the variant. Trains of the replaced services that run into a track closure end their run "
							"before it at this time");
	detailLayout->addRow("Start (s)", m_startEdit);
	m_endEdit = new CompactDoubleSpinBox(this);
	m_endEdit->setObjectName("timetableSwitchEndEdit");
	m_endEdit->setRange(0.0, std::numeric_limits<double>::max());
	m_endEdit->setDecimals(std::numeric_limits<double>::max_digits10);
	m_endEdit->setKeyboardTracking(false);
	m_endEdit->setToolTip("The occurrences whose first planned departure is at or after this time run the regular timetable again");
	detailLayout->addRow("End (s)", m_endEdit);
	QHBoxLayout* incidentLayout = new QHBoxLayout();
	m_incidentCombo = new ChoiceComboBox(this);
	m_incidentCombo->setObjectName("timetableSwitchIncidentCombo");
	m_incidentCombo->setToolTip("A track closure of the scenario, whose start and end Copy times copies into the switch");
	m_copyButton = new QPushButton("Copy times", this);
	m_copyButton->setObjectName("timetableSwitchCopyButton");
	m_copyButton->setToolTip("Copies the start and the end of the track closure into the switch. The switch keeps no link to it");
	incidentLayout->addWidget(m_incidentCombo, 1);
	incidentLayout->addWidget(m_copyButton);
	detailLayout->addRow("Track closure", incidentLayout);
	layout->addLayout(detailLayout);
	layout->addStretch();

	connect(m_listWidget, &QListWidget::currentRowChanged, this, [this](int) { updateDetail(); });
	connect(m_addButton, &QPushButton::clicked, this, &TimetableSwitchPanel::addSwitch);
	connect(m_duplicateButton, &QPushButton::clicked, this, &TimetableSwitchPanel::duplicateSwitch);
	connect(m_deleteButton, &QPushButton::clicked, this, &TimetableSwitchPanel::deleteSwitch);
	connect(m_timetableCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &TimetableSwitchPanel::commitTimetable);
	connect(m_startEdit, &QAbstractSpinBox::editingFinished, this, &TimetableSwitchPanel::commitStart);
	connect(m_endEdit, &QAbstractSpinBox::editingFinished, this, &TimetableSwitchPanel::commitEnd);
	connect(m_copyButton, &QPushButton::clicked, this, &TimetableSwitchPanel::copyIncidentTimes);
	TimetableSwitchPanel::refresh();
}

void TimetableSwitchPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// The Timetable variants tab edits the variants as services, and the case settings hold the duration of the run. The panel
	// edits only the scenarios, so these are edits of other panels.
	if (kinds & (SceneDocument::CaseSettings | SceneDocument::Services)) {
		takePendingText();
		refresh();
		return;
	}
	// The Incidents tab edits the scenarios too; the fields of the switch stay as they are.
	if (kinds.testFlag(SceneDocument::Scenarios))
		refreshIncidents();
}

const SceneScenario* TimetableSwitchPanel::scenario() const {
	return hasScene() ? m_runSelection->selectedScenario(m_document->model()) : nullptr;
}

const SceneTimetableSwitch* TimetableSwitchPanel::shownSwitch() const {
	const SceneScenario* selected = scenario();
	const int row = m_listWidget->currentRow();
	return selected && row >= 0 && row < static_cast<int>(selected->timetableSwitches.size())
		? &selected->timetableSwitches[static_cast<std::size_t>(row)]
		: nullptr;
}

const SceneTimetableSwitch* TimetableSwitchPanel::selectedSwitch() const {
	return canEdit() ? shownSwitch() : nullptr;
}

double TimetableSwitchPanel::runEndSeconds() const {
	const double duration = occurrenceDuration();
	return std::isfinite(duration) && duration > 0.0 ? duration : kDefaultEndSeconds;
}

bool TimetableSwitchPanel::editSwitches(const QString& label, const std::function<void(std::vector<SceneTimetableSwitch>&)>& mutate) {
	return m_document->edit(SceneDocument::Scenarios, label, [this, &mutate](SceneModel& model) {
		SceneScenario* selected = m_runSelection->selectedScenario(model);
		mutate(selected->timetableSwitches);
		m_runSelection->markScenarioModified(selected->id);
	});
}

bool TimetableSwitchPanel::editSelected(const QString& label, const std::function<void(SceneTimetableSwitch&)>& mutate) {
	const auto row = static_cast<std::size_t>(m_listWidget->currentRow());
	return editSwitches(label, [row, &mutate](std::vector<SceneTimetableSwitch>& switches) { mutate(switches[row]); });
}

void TimetableSwitchPanel::showEdited(int row) {
	refresh();
	emit changed();
	m_listWidget->setCurrentRow(row);
}

void TimetableSwitchPanel::refresh() {
	const SceneScenario* selected = scenario();
	{
		const int previousRow = m_listWidget->currentRow();
		const QSignalBlocker blocker(m_listWidget);
		m_listWidget->clear();
		if (selected)
			for (const SceneTimetableSwitch& timetableSwitch : selected->timetableSwitches)
				m_listWidget->addItem(switchText(m_document->model(), timetableSwitch));
		restoreListSelection(m_listWidget, QString(), previousRow);
		m_listWidget->setEnabled(canEdit());
	}
	m_addButton->setEnabled(canEdit() && selected != nullptr);
	refreshIncidents();
	updateDetail();
}

void TimetableSwitchPanel::refreshIncidents() {
	const SceneScenario* selected = scenario();
	const QSignalBlocker blocker(m_incidentCombo);
	const QVariant chosen = m_incidentCombo->currentData();
	m_incidentCombo->clear();
	if (selected)
		for (const SceneIncident& incident : selected->incidents)
			if (incident.type == IncidentType::TrackClosure)
				m_incidentCombo->addItem(QString("%1 (%2 s to %3)")
											 .arg(QString::fromStdString(incident.id), QString::number(incident.startSeconds, 'g', 12),
												 hasEnd(incident) ? QString("%1 s").arg(QString::number(incident.endSeconds, 'g', 12))
																  : QStringLiteral("the end of the run")),
					QString::fromStdString(incident.id));
	const int index = m_incidentCombo->findData(chosen);
	m_incidentCombo->setCurrentIndex(index >= 0 ? index : 0);
	const bool enabled = selectedSwitch() != nullptr && m_incidentCombo->count() > 0;
	m_incidentCombo->setEnabled(enabled);
	m_copyButton->setEnabled(enabled);
}

void TimetableSwitchPanel::updateDetail() {
	const SceneTimetableSwitch* timetableSwitch = shownSwitch();
	const bool enabled = canEdit() && timetableSwitch != nullptr;
	const SceneModel noScene;
	const SceneModel& model = m_document ? m_document->model() : noScene;
	{
		const QSignalBlocker blocker(m_timetableCombo);
		m_timetableCombo->clear();
		for (const SceneTimetableVariant& variant : model.timetables)
			m_timetableCombo->addItem(timetableVariantLabel(variant), QString::fromStdString(variant.id));
		if (timetableSwitch) {
			int index = m_timetableCombo->findData(QString::fromStdString(timetableSwitch->timetable));
			if (index < 0) {
				m_timetableCombo->addItem(timetableSwitch->timetable.empty()
						? QStringLiteral("(none)")
						: QString("%1 (missing)").arg(QString::fromStdString(timetableSwitch->timetable)),
					QString::fromStdString(timetableSwitch->timetable));
				index = m_timetableCombo->count() - 1;
			}
			m_timetableCombo->setCurrentIndex(index);
		}
		m_timetableCombo->setEnabled(enabled);
	}
	{
		const QSignalBlocker blocker(m_startEdit);
		m_startEdit->setValue(timetableSwitch ? timetableSwitch->startSeconds : 0.0);
		m_startEdit->setEnabled(enabled);
	}
	{
		const QSignalBlocker blocker(m_endEdit);
		m_endEdit->setValue(timetableSwitch ? timetableSwitch->endSeconds : 0.0);
		m_endEdit->setEnabled(enabled);
	}
	const bool canCopy = enabled && m_incidentCombo->count() > 0;
	m_incidentCombo->setEnabled(canCopy);
	m_copyButton->setEnabled(canCopy);
	QString emptyState;
	if (canEdit() && scenario() && !timetableSwitch)
		emptyState = m_listWidget->count() == 0 ? QStringLiteral("This scenario has no timetable switches. Use Add.")
												: QStringLiteral("Select a timetable switch or use Add.");
	DialogLayout::setHelp(m_emptyStateLabel, emptyState);
	m_duplicateButton->setEnabled(enabled);
	m_deleteButton->setEnabled(enabled);
}

void TimetableSwitchPanel::addSwitch() {
	if (!canEdit() || !scenario())
		return;
	const SceneModel& model = m_document->model();
	SceneTimetableSwitch timetableSwitch;
	timetableSwitch.id = sceneUniqueTimetableSwitchId(model, "switch");
	if (!model.timetables.empty())
		timetableSwitch.timetable = model.timetables.front().id;
	timetableSwitch.endSeconds = runEndSeconds();
	if (!editSwitches("Add timetable switch",
			[&timetableSwitch](std::vector<SceneTimetableSwitch>& switches) { switches.push_back(timetableSwitch); }))
		return;
	showEdited(static_cast<int>(scenario()->timetableSwitches.size()) - 1);
}

void TimetableSwitchPanel::duplicateSwitch() {
	const SceneTimetableSwitch* selected = selectedSwitch();
	if (!selected)
		return;
	const int row = m_listWidget->currentRow();
	SceneTimetableSwitch duplicate = *selected;
	duplicate.id = sceneUniqueTimetableSwitchId(m_document->model(), selected->id + "_copy");
	if (!editSwitches("Duplicate timetable switch", [row, &duplicate](std::vector<SceneTimetableSwitch>& switches) {
			switches.insert(switches.begin() + row + 1, duplicate);
		}))
		return;
	showEdited(row + 1);
}

void TimetableSwitchPanel::deleteSwitch() {
	const SceneTimetableSwitch* selected = selectedSwitch();
	if (!selected)
		return;
	const int row = m_listWidget->currentRow();
	const QString description = QString::fromStdString(selected->id);
	if (!editSwitches("Delete timetable switch",
			[row](std::vector<SceneTimetableSwitch>& switches) { switches.erase(switches.begin() + row); }))
		return;
	refresh();
	emit changed();
	reportDeleted(QString("timetable switch '%1'").arg(description));
}

void TimetableSwitchPanel::commitTimetable(int index) {
	const SceneTimetableSwitch* timetableSwitch = selectedSwitch();
	if (index < 0 || !timetableSwitch)
		return;
	const std::string id = m_timetableCombo->itemData(index).toString().toStdString();
	if (id == timetableSwitch->timetable)
		return;
	if (editSelected("Change timetable switch variant", [&id](SceneTimetableSwitch& edited) { edited.timetable = id; }))
		showEdited(m_listWidget->currentRow());
}

void TimetableSwitchPanel::commitStart() {
	const SceneTimetableSwitch* timetableSwitch = selectedSwitch();
	const double seconds = m_startEdit->value();
	if (timetableSwitch && timetableSwitch->startSeconds != seconds
		&& editSelected("Change timetable switch start", [seconds](SceneTimetableSwitch& edited) { edited.startSeconds = seconds; }))
		showEdited(m_listWidget->currentRow());
}

void TimetableSwitchPanel::commitEnd() {
	const SceneTimetableSwitch* timetableSwitch = selectedSwitch();
	const double seconds = m_endEdit->value();
	if (timetableSwitch && timetableSwitch->endSeconds != seconds
		&& editSelected("Change timetable switch end", [seconds](SceneTimetableSwitch& edited) { edited.endSeconds = seconds; }))
		showEdited(m_listWidget->currentRow());
}

void TimetableSwitchPanel::copyIncidentTimes() {
	const SceneTimetableSwitch* timetableSwitch = selectedSwitch();
	const SceneScenario* selected = scenario();
	if (!timetableSwitch || !selected)
		return;
	const std::string id = m_incidentCombo->currentData().toString().toStdString();
	const auto incident = std::find_if(selected->incidents.begin(), selected->incidents.end(),
		[&id](const SceneIncident& candidate) { return candidate.type == IncidentType::TrackClosure && candidate.id == id; });
	if (incident == selected->incidents.end())
		return;
	const double start = incident->startSeconds;
	const double end = hasEnd(*incident) ? incident->endSeconds : runEndSeconds();
	if (timetableSwitch->startSeconds == start && timetableSwitch->endSeconds == end)
		return;
	if (editSelected("Copy incident times to timetable switch", [start, end](SceneTimetableSwitch& edited) {
			edited.startSeconds = start;
			edited.endSeconds = end;
		}))
		showEdited(m_listWidget->currentRow());
}

void TimetableSwitchPanel::commitPendingEditors() {
	if (!canEdit())
		return;
	if (hasEditorFocus(m_startEdit)) {
		m_startEdit->interpretText();
		commitStart();
	}
	if (hasEditorFocus(m_endEdit)) {
		m_endEdit->interpretText();
		commitEnd();
	}
}
