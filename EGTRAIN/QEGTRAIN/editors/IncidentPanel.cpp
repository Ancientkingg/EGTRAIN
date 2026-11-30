#include "editors/IncidentPanel.h"

#include "editors/EditorHelpers.h"
#include "editors/EditorRules.h"
#include "scene/SceneIds.h"
#include "scene/SectionInventory.h"
#include "widgets/ChoiceComboBox.h"
#include "widgets/CompactDoubleSpinBox.h"
#include "widgets/EditorLayout.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <set>
#include <string>

namespace {

// The speed cap that the field shows: the stored one, the maximum speed of a speed restriction, or 40 km/h to start from when
// none is stored.
double shownReducedSpeed(const QDoubleSpinBox* edit, const SceneIncident* incident) {
	if (incident && incident->type == IncidentType::SpeedRestriction)
		return shownValue(edit, incident->maxSpeedKmh.value_or(40.0));
	const bool stored = incident && std::isfinite(incident->reducedSpeedKmh) && incident->reducedSpeedKmh > 0.0;
	return shownValue(edit, stored ? incident->reducedSpeedKmh : 40.0);
}

// The name of an incident type on screen.
QString typeText(IncidentType type) {
	if (type == IncidentType::SignalFailure)
		return QStringLiteral("Signal failure");
	if (type == IncidentType::SpeedRestriction)
		return QStringLiteral("Speed restriction");
	if (type == IncidentType::TrackClosure)
		return QStringLiteral("Track closure");
	return QStringLiteral("Train breakdown");
}

// The text of the row of an incident in the list.
QString rowLabel(const SceneIncident& incident) {
	QString label = QString::fromStdString(incident.id) + ": " + typeText(incident.type);
	if (isTrackIncident(incident.type)) {
		if (incident.maxSpeedKmh)
			label += QStringLiteral(", %1 km/h").arg(QString::number(*incident.maxSpeedKmh, 'g', 12));
		if (!incident.sections.empty()) {
			if (incident.sections.size() == 1)
				label += QStringLiteral(" (%1)").arg(QString::fromStdString(incident.sections.front()));
			else
				label += QStringLiteral(" (%1 sections)").arg(static_cast<int>(incident.sections.size()));
		} else if (!incident.fromNodeId.empty() && !incident.toNodeId.empty()) {
			label += QStringLiteral(" (%1 to %2)")
						 .arg(QString::fromStdString(incident.fromNodeId), QString::fromStdString(incident.toNodeId));
		}
		return label;
	}
	if (incident.hasOccurrence || incident.occurrence != 1)
		label += QString(" #%1").arg(incident.occurrence);
	if (incident.hasReducedSpeed || incident.reducedSpeedKmh != 0.0)
		label += QString(", %1 km/h").arg(incident.reducedSpeedKmh);
	if (incident.endAtStation == kEndAtNextStation)
		label += QStringLiteral(", ends at next station");
	else if (!incident.endAtStation.empty())
		label += QString(", ends at %1").arg(QString::fromStdString(incident.endAtStation));
	return label;
}

// Gives the incident the target with the occurrence as the target combo holds it: 0 for none, or for all occurrences of a
// service. False when the incident has that target already.
bool setTarget(SceneIncident& incident, const std::string& target, int occurrence) {
	const bool singular = incident.type != IncidentType::SignalFailure && occurrence > 0;
	occurrence = std::max(1, occurrence);
	if (incident.target == target && incident.hasOccurrence == singular && incident.occurrence == occurrence)
		return false;
	// A station of another service may not be a stop of this one.
	if (incident.target != target && incident.endAtStation != kEndAtNextStation)
		incident.endAtStation.clear();
	incident.target = target;
	incident.hasOccurrence = singular;
	incident.occurrence = occurrence;
	return true;
}

} // namespace

IncidentPanel::IncidentPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("incidentPanel");
	QVBoxLayout* layout = new QVBoxLayout(this);

	// the list of incidents and the buttons that manage it, in one row. The list shows about three rows, so that the fields
	// below keep the height of a short dock.
	QWidget* listPane = new QWidget(this);
	QVBoxLayout* listLayout = new QVBoxLayout(listPane);
	listLayout->addWidget(new QLabel("Incidents", listPane));
	m_listWidget = new QListWidget(listPane);
	m_listWidget->setObjectName("incidentListWidget");
	m_listWidget->setFixedHeight(m_listWidget->fontMetrics().lineSpacing() * 3 + 2 * m_listWidget->frameWidth());
	listLayout->addWidget(m_listWidget);
	QGridLayout* buttonLayout = new QGridLayout();
	m_addButton = new QPushButton("Add Incident", listPane);
	m_addButton->setObjectName("addIncidentButton");
	m_duplicateButton = new QPushButton("Duplicate", listPane);
	m_duplicateButton->setObjectName("duplicateIncidentButton");
	m_deleteButton = new QPushButton("Delete", listPane);
	m_deleteButton->setObjectName("deleteIncidentButton");
	buttonLayout->addWidget(m_addButton, 0, 0);
	buttonLayout->addWidget(m_duplicateButton, 0, 1);
	buttonLayout->addWidget(m_deleteButton, 0, 2);
	listLayout->addLayout(buttonLayout);
	layout->addWidget(listPane);

	// the fields of the selected incident; a check box that switches a field on comes before that field
	QWidget* detailPane = new QWidget(this);
	QVBoxLayout* detailOuter = new QVBoxLayout(detailPane);
	m_emptyStateLabel = EditorLayout::emptyStateLabel(detailPane);
	m_emptyStateLabel->setObjectName("incidentEmptyStateLabel");
	detailOuter->addWidget(m_emptyStateLabel);
	m_detailLayout = new QFormLayout();
	m_detailLayout->setRowWrapPolicy(QFormLayout::WrapAllRows);
	// The fields take the width of the form also on macOS, where they stay at their size hint by default.
	m_detailLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	m_idEdit = new QLineEdit(detailPane);
	m_idEdit->setObjectName("incidentIdEdit");
	m_detailLayout->addRow("Incident ID", m_idEdit);
	// The data of an item is the type as the scene stores it.
	m_typeCombo = new QComboBox(detailPane);
	m_typeCombo->setObjectName("incidentTypeCombo");
	for (const IncidentType type : {IncidentType::SignalFailure, IncidentType::TrainBreakdown, IncidentType::TrackClosure, IncidentType::SpeedRestriction})
		m_typeCombo->addItem(typeText(type), QString::fromLatin1(incidentTypeName(type)));
	m_detailLayout->addRow("Type", m_typeCombo);
	// A long train label is cut in the middle.
	m_targetCombo = new ChoiceComboBox(detailPane);
	m_targetCombo->setObjectName("incidentTargetCombo");
	m_pickTargetButton = new QToolButton(detailPane);
	m_pickTargetButton->setObjectName("incidentPickTargetButton");
	m_pickTargetButton->setCheckable(true);
	m_pickTargetButton->setIcon(QIcon(":/icons/pick-target.svg"));
	m_pickTargetButton->setText("Pick");
	m_pickTargetButton->setToolTip("Pick the target on the network view (Esc cancels)");
	m_pickTargetButton->setAccessibleName("Pick target on network view");
	// The label names the combo, and the pick button follows the combo on its row.
	m_targetLabel = new QLabel("Target", detailPane);
	m_targetLabel->setBuddy(m_targetCombo);
	m_targetRowWidget = new QWidget(detailPane);
	QHBoxLayout* targetLayout = new QHBoxLayout(m_targetRowWidget);
	targetLayout->setContentsMargins(0, 0, 0, 0);
	targetLayout->addWidget(m_targetCombo, 1);
	targetLayout->addWidget(m_pickTargetButton);
	m_detailLayout->addRow(m_targetLabel, m_targetRowWidget);

	// Track scope and geometry fields (shown only for track_closure and speed_restriction incidents).
	m_closureScopeLabel = new QLabel("Closed track", detailPane);
	m_closureScopeCombo = new QComboBox(detailPane);
	m_closureScopeCombo->setObjectName("incidentClosureScopeCombo");
	m_closureScopeCombo->addItem("Sections", QStringLiteral("sections"));
	m_closureScopeCombo->addItem("Between nodes", QStringLiteral("nodes"));
	m_closureScopeLabel->setBuddy(m_closureScopeCombo);
	m_detailLayout->addRow(m_closureScopeLabel, m_closureScopeCombo);

	m_closureSectionsLabel = new QLabel("Sections", detailPane);
	m_closureSectionsWidget = new QWidget(detailPane);
	QVBoxLayout* closureSectionsLayout = new QVBoxLayout(m_closureSectionsWidget);
	closureSectionsLayout->setContentsMargins(0, 0, 0, 0);
	m_closureSectionsList = new QListWidget(m_closureSectionsWidget);
	m_closureSectionsList->setObjectName("incidentClosureSectionsList");
	m_closureSectionsList->setFixedHeight(
		m_closureSectionsList->fontMetrics().lineSpacing() * 3 + 2 * m_closureSectionsList->frameWidth());
	closureSectionsLayout->addWidget(m_closureSectionsList);
	QHBoxLayout* closureSectionControls = new QHBoxLayout();
	closureSectionControls->setContentsMargins(0, 0, 0, 0);
	m_closureSectionAddCombo = new ChoiceComboBox(m_closureSectionsWidget);
	m_closureSectionAddCombo->setObjectName("incidentClosureSectionAddCombo");
	m_addClosureSectionButton = new QPushButton("Add", m_closureSectionsWidget);
	m_addClosureSectionButton->setObjectName("addIncidentClosureSectionButton");
	m_removeClosureSectionButton = new QPushButton("Remove", m_closureSectionsWidget);
	m_removeClosureSectionButton->setObjectName("removeIncidentClosureSectionButton");
	closureSectionControls->addWidget(m_closureSectionAddCombo, 1);
	closureSectionControls->addWidget(m_addClosureSectionButton);
	closureSectionControls->addWidget(m_removeClosureSectionButton);
	closureSectionsLayout->addLayout(closureSectionControls);
	m_detailLayout->addRow(m_closureSectionsLabel, m_closureSectionsWidget);

	m_closureNodesLabel = new QLabel("Nodes", detailPane);
	m_closureNodesWidget = new QWidget(detailPane);
	QFormLayout* closureNodesLayout = new QFormLayout(m_closureNodesWidget);
	closureNodesLayout->setContentsMargins(0, 0, 0, 0);
	closureNodesLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	m_fromNodeCombo = new ChoiceComboBox(m_closureNodesWidget);
	m_fromNodeCombo->setObjectName("incidentFromNodeCombo");
	m_toNodeCombo = new ChoiceComboBox(m_closureNodesWidget);
	m_toNodeCombo->setObjectName("incidentToNodeCombo");
	closureNodesLayout->addRow("From", m_fromNodeCombo);
	closureNodesLayout->addRow("To", m_toNodeCombo);
	m_detailLayout->addRow(m_closureNodesLabel, m_closureNodesWidget);

	m_closureSummaryLabel = EditorLayout::emptyStateLabel(detailPane);
	m_closureSummaryLabel->setObjectName("incidentClosureSummaryLabel");
	m_detailLayout->addRow(m_closureSummaryLabel);

	// The journey times of passengers count from midnight instead.
	const QString afterBaseTime = QStringLiteral("Seconds after the base time of the case.");
	m_startSecondsEdit = exactNumberEdit("incidentStartSecondsEdit", detailPane);
	m_startSecondsEdit->setToolTip(afterBaseTime);
	m_detailLayout->addRow("Start (s)", m_startSecondsEdit);
	m_hasEndSecondsCheck = new QCheckBox("End (s)", detailPane);
	m_hasEndSecondsCheck->setObjectName("incidentHasEndSecondsCheck");
	m_endSecondsEdit = exactNumberEdit("incidentEndSecondsEdit", detailPane);
	m_endSecondsEdit->setToolTip(afterBaseTime);
	m_endSecondsEdit->setAccessibleName("End (s)");
	m_detailLayout->addRow(m_hasEndSecondsCheck, m_endSecondsEdit);
	m_hasReducedSpeedCheck = new QCheckBox("Reduced speed", detailPane);
	m_hasReducedSpeedCheck->setObjectName("incidentHasReducedSpeedCheck");
	m_reducedSpeedKmhEdit = new CompactDoubleSpinBox(detailPane);
	m_reducedSpeedKmhEdit->setObjectName("incidentReducedSpeedKmhEdit");
	m_reducedSpeedKmhEdit->setAccessibleName("Reduced speed");
	m_reducedSpeedKmhEdit->setRange(0.01, 1000.0);
	m_reducedSpeedKmhEdit->setDecimals(std::numeric_limits<double>::max_digits10);
	m_reducedSpeedKmhEdit->setSuffix(" km/h");
	m_detailLayout->addRow(m_hasReducedSpeedCheck, m_reducedSpeedKmhEdit);
	m_terminateAtDestinationCheck = new QCheckBox("Terminate at destination", detailPane);
	m_terminateAtDestinationCheck->setObjectName("incidentTerminateAtDestinationCheck");
	m_detailLayout->addRow(m_terminateAtDestinationCheck);
	m_endAtStationCombo = new ChoiceComboBox(detailPane);
	m_endAtStationCombo->setObjectName("incidentEndAtStationCombo");
	m_endAtStationCombo->setToolTip(
		QStringLiteral("The train runs to this station and all passengers alight there. It stays on its track until the end time, or to "
					   "the end of the run without one, and then leaves the network."));
	m_detailLayout->addRow("End run at", m_endAtStationCombo);
	detailOuter->addLayout(m_detailLayout);
	detailOuter->addStretch();

	// the detail pane may become taller than the dock, so let it scroll rather
	// than overflowing and overlapping the tab bar
	QScrollArea* detailScroll = new QScrollArea(this);
	detailScroll->setWidgetResizable(true);
	detailScroll->setFrameShape(QFrame::NoFrame);
	// Tab reaches the fields inside, and the area scrolls to show them.
	detailScroll->setFocusPolicy(Qt::NoFocus);
	detailScroll->setWidget(detailPane);
	layout->addWidget(detailScroll, 2);

	connect(m_listWidget, &QListWidget::currentRowChanged, this, [this](int) {
		endTargetPick();
		updateDetail();
		emit selectionChanged();
	});
	connect(m_idEdit, &QLineEdit::editingFinished, this, &IncidentPanel::commitIdEdit);
	connect(m_typeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
		IncidentType type = IncidentType::SignalFailure;
		if (index >= 0 && incidentTypeFromName(m_typeCombo->itemData(index).toString().toStdString(), type))
			commitType(type);
	});
	connect(m_targetCombo, &QComboBox::currentTextChanged, this, [this] { commitTarget(); });
	connect(m_closureScopeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
		commitClosureScope(index >= 0 && m_closureScopeCombo->itemData(index).toString() == QLatin1String("nodes"));
	});
	connect(m_addClosureSectionButton, &QPushButton::clicked, this, &IncidentPanel::addClosureSection);
	connect(m_removeClosureSectionButton, &QPushButton::clicked, this, &IncidentPanel::removeClosureSection);
	connect(m_closureSectionsList, &QListWidget::currentRowChanged, this, [this](int row) {
		const SceneIncident* selected = selectedIncident();
		m_removeClosureSectionButton->setEnabled(selected && isTrackIncident(selected->type) && row >= 0);
	});
	connect(m_fromNodeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { commitClosureNodes(); });
	connect(m_toNodeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { commitClosureNodes(); });
	connect(m_startSecondsEdit, &QAbstractSpinBox::editingFinished, this, &IncidentPanel::commitStartSeconds);
	connect(m_endSecondsEdit, &QAbstractSpinBox::editingFinished, this, &IncidentPanel::commitEndSeconds);
	connect(m_hasReducedSpeedCheck, &QCheckBox::toggled, this, &IncidentPanel::commitHasReducedSpeed);
	connect(m_reducedSpeedKmhEdit, &QAbstractSpinBox::editingFinished, this, &IncidentPanel::commitReducedSpeed);
	connect(m_hasEndSecondsCheck, &QCheckBox::toggled, this, &IncidentPanel::commitHasEndSeconds);
	connect(m_terminateAtDestinationCheck, &QCheckBox::toggled, this, &IncidentPanel::commitTerminateAtDestination);
	connect(m_endAtStationCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &IncidentPanel::commitEndAtStation);
	connect(m_addButton, &QPushButton::clicked, this, qOverload<>(&IncidentPanel::addIncident));
	connect(m_duplicateButton, &QPushButton::clicked, this, &IncidentPanel::duplicateIncident);
	connect(m_deleteButton, &QPushButton::clicked, this, &IncidentPanel::deleteIncident);
	connect(m_pickTargetButton, &QToolButton::toggled, this, &IncidentPanel::targetPickToggled);
	IncidentPanel::refresh();
}

void IncidentPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// The occurrences that a breakdown can have as its target depend on the duration of the case and on the services, and
	// the signals and blocks of a signal failure on the infrastructure. The panel does not edit the infrastructure, and the
	// targets leave the other fields as they are. The pick ends before the text is taken, while the window still hears
	// of it: a taken speed shows the incidents again, which ends the pick with the signals of the panel blocked.
	if (kinds.testFlag(SceneDocument::Infrastructure)) {
		endTargetPick();
		takePendingText();
		refresh();
	} else if (kinds & (SceneDocument::CaseSettings | SceneDocument::Services)) {
		refreshTargets();
	}
}

void IncidentPanel::setDefaultTarget(std::function<IncidentTarget()> target) {
	m_defaultTarget = std::move(target);
}

bool IncidentPanel::offersTarget(const IncidentTarget& target) const {
	if (!hasScene())
		return false;
	const SceneModel& model = m_document->model();
	const std::string id = target.id.toStdString();
	if (target.type == IncidentType::SignalFailure) {
		const auto targets = signalFailureTargets(model);
		return std::find(targets.begin(), targets.end(), id) != targets.end();
	}
	return target.type == IncidentType::TrainBreakdown && target.occurrence >= 1
		&& std::any_of(model.services.begin(), model.services.end(), [this, &id, &target](const SceneService& service) {
			   return service.id == id && target.occurrence <= sceneServiceOccurrenceCount(service, occurrenceDuration());
		   });
}

void IncidentPanel::changeType(SceneIncident& incident, IncidentType type) const {
	incident.type = type;
	if (type != IncidentType::TrainBreakdown) {
		incident.hasOccurrence = false;
		incident.occurrence = 1;
		incident.hasReducedSpeed = false;
		incident.reducedSpeedKmh = 0.0;
		incident.terminateAtDestination = false;
		incident.endAtStation.clear();
	}
	if (type == IncidentType::SpeedRestriction)
		incident.maxSpeedKmh = 40.0;
	else
		incident.maxSpeedKmh.reset();
	if (!isTrackIncident(type)) {
		incident.sections.clear();
		incident.fromNodeId.clear();
		incident.toNodeId.clear();
	} else {
		incident.target.clear();
		incident.hasEndSeconds = true;
		return;
	}

	// when the type changes the valid target pool also changes; drop a target
	// that is no longer valid for the new type
	bool targetValid = incident.target.empty();
	if (!targetValid) {
		const SceneModel& model = m_document->model();
		if (type == IncidentType::SignalFailure) {
			const auto targets = signalFailureTargets(model);
			targetValid = std::find(targets.begin(), targets.end(), incident.target) != targets.end();
		} else {
			targetValid = std::any_of(model.services.begin(), model.services.end(),
				[&incident](const SceneService& service) { return service.id == incident.target; });
		}
	}
	if (!targetValid)
		incident.target.clear();
}

const std::vector<SceneIncident>& IncidentPanel::scenarioIncidents() const {
	static const std::vector<SceneIncident> none;
	const SceneScenario* scenario = hasScene() ? m_runSelection->selectedScenario(m_document->model()) : nullptr;
	return scenario ? scenario->incidents : none;
}

const SceneIncident* IncidentPanel::shownIncident() const {
	const auto& incidents = scenarioIncidents();
	const int row = m_listWidget->currentRow();
	return row >= 0 && row < static_cast<int>(incidents.size()) ? &incidents[static_cast<std::size_t>(row)] : nullptr;
}

const SceneIncident* IncidentPanel::selectedIncident() const {
	return canEdit() ? shownIncident() : nullptr;
}

bool IncidentPanel::editIncidents(const QString& label, const std::function<void(std::vector<SceneIncident>&)>& mutate) {
	return m_document->edit(SceneDocument::Scenarios, label, [this, &mutate](SceneModel& model) {
		SceneScenario* scenario = m_runSelection->selectedScenario(model);
		mutate(scenario->incidents);
		m_runSelection->markScenarioModified(scenario->id);
	});
}

bool IncidentPanel::editSelected(const QString& label, const std::function<void(SceneIncident&)>& mutate) {
	const auto row = static_cast<std::size_t>(m_listWidget->currentRow());
	if (!editIncidents(label, [row, &mutate](std::vector<SceneIncident>& incidents) { mutate(incidents[row]); }))
		return false;
	// The row label follows the edit in place instead of a rebuilt list, so a focus-out that lands on another control
	// keeps that pending click intact.
	const SceneIncident* incident = shownIncident();
	if (QListWidgetItem* item = m_listWidget->currentItem(); item && incident) {
		const QSignalBlocker blocker(m_listWidget);
		item->setText(rowLabel(*incident));
	}
	return true;
}

void IncidentPanel::refresh() {
	endTargetPick();
	const bool loaded = hasScene();
	const auto& incidents = scenarioIncidents();
	{
		const int previousRow = m_listWidget->currentRow();
		const QSignalBlocker blocker(m_listWidget);
		m_listWidget->clear();
		if (loaded) {
			for (const auto& incident : incidents)
				m_listWidget->addItem(rowLabel(incident));
		}
		restoreListSelection(m_listWidget, QString(), previousRow);
		m_listWidget->setEnabled(canEdit());
	}
	m_addButton->setEnabled(canEdit());
	updateDetail();
	emit selectionChanged();
}

void IncidentPanel::updateDetail() {
	const SceneIncident* incident = shownIncident();
	const bool hasSelection = incident != nullptr;
	const bool editable = hasSelection && canEdit();
	const bool isBreakdown = hasSelection && incident->type == IncidentType::TrainBreakdown;
	const bool restriction = hasSelection && incident->type == IncidentType::SpeedRestriction;
	const bool isClosure = hasSelection && isTrackIncident(incident->type);
	QString emptyState;
	if (canEdit() && m_runSelection->selectedScenario(m_document->model()) && !hasSelection) {
		emptyState = scenarioIncidents().empty() ? QStringLiteral("This scenario has no incidents. Use Add Incident.")
												 : QStringLiteral("Select an incident or use Add Incident.");
	}
	DialogLayout::setHelp(m_emptyStateLabel, emptyState);

	{
		const QSignalBlocker blocker(m_idEdit);
		m_idEdit->setText(hasSelection ? QString::fromStdString(incident->id) : QString());
		m_idEdit->setEnabled(editable);
	}

	{
		const QSignalBlocker blocker(m_typeCombo);
		if (hasSelection) {
			m_typeCombo->setCurrentIndex(m_typeCombo->findData(QString::fromLatin1(incidentTypeName(incident->type))));
		} else {
			m_typeCombo->setCurrentIndex(0);
		}
		m_typeCombo->setEnabled(editable);
	}

	// the target choices depend on the type; refresh the target combo after the
	// type combo is already showing the correct value
	refreshTargets();
	refreshClosureControls(incident, editable);

	{
		const QSignalBlocker blocker(m_startSecondsEdit);
		m_startSecondsEdit->setValue(hasSelection ? incident->startSeconds : 0.0);
		m_startSecondsEdit->setEnabled(editable);
	}

	{
		const QSignalBlocker blocker(m_endSecondsEdit);
		m_endSecondsEdit->setValue(hasSelection ? incident->endSeconds : 0.0);
		m_endSecondsEdit->setEnabled(editable);
	}
	{
		const QSignalBlocker blocker(m_hasEndSecondsCheck);
		m_hasEndSecondsCheck->setChecked(hasSelection && (incident->hasEndSeconds || incident->endSeconds != 0.0));
		m_hasEndSecondsCheck->setEnabled(editable);
		// Only a breakdown with a reduced speed can go without an end.
		if (!hasSelection)
			m_hasEndSecondsCheck->setToolTip(QString());
		else if (isBreakdown)
			m_hasEndSecondsCheck->setToolTip(QStringLiteral(
				"Leave off to keep a slowed train slow until its destination, or a train that ends its run at a station there to the end of "
				"the run."));
		else if (isClosure)
			m_hasEndSecondsCheck->setToolTip(restriction ? QStringLiteral("A speed restriction needs an end.") : QStringLiteral("A track closure needs an end."));
		else
			m_hasEndSecondsCheck->setToolTip(QStringLiteral("A signal failure needs an end."));
	}
	{
		const QSignalBlocker blocker(m_hasReducedSpeedCheck);
		// A speed restriction always has a maximum speed, which the same field shows.
		m_hasReducedSpeedCheck->setText(restriction ? QStringLiteral("Maximum speed") : QStringLiteral("Reduced speed"));
		m_reducedSpeedKmhEdit->setAccessibleName(m_hasReducedSpeedCheck->text());
		m_hasReducedSpeedCheck->setChecked(restriction || (isBreakdown && (incident->hasReducedSpeed || incident->reducedSpeedKmh != 0.0)));
		m_hasReducedSpeedCheck->setEnabled(editable && isBreakdown);
	}
	{
		const QSignalBlocker blocker(m_reducedSpeedKmhEdit);
		m_reducedSpeedKmhEdit->setValue(shownReducedSpeed(m_reducedSpeedKmhEdit, hasSelection ? incident : nullptr));
		m_reducedSpeedKmhEdit->setEnabled(editable && (isBreakdown || restriction) && m_hasReducedSpeedCheck->isChecked());
	}
	{
		const QSignalBlocker blocker(m_terminateAtDestinationCheck);
		m_terminateAtDestinationCheck->setChecked(isBreakdown && incident->terminateAtDestination);
		m_terminateAtDestinationCheck->setEnabled(editable && isBreakdown && incident->endAtStation.empty());
	}
	{
		const QSignalBlocker blocker(m_endAtStationCombo);
		m_endAtStationCombo->clear();
		m_endAtStationCombo->addItem(QStringLiteral("(runs on)"), QString());
		m_endAtStationCombo->addItem(QStringLiteral("Next station"), QString::fromLatin1(kEndAtNextStation));
		if (isBreakdown) {
			const SceneModel& model = m_document->model();
			const auto service = std::find_if(model.services.begin(), model.services.end(),
				[incident](const SceneService& candidate) { return candidate.id == incident->target; });
			std::set<std::string> listed;
			if (service != model.services.end())
				for (const SceneStop& stop : service->stops)
					if (listed.insert(stop.stationId).second)
						m_endAtStationCombo->addItem(QString::fromStdString(stop.stationId), QString::fromStdString(stop.stationId));
			int index = m_endAtStationCombo->findData(QString::fromStdString(incident->endAtStation));
			if (index < 0) {
				m_endAtStationCombo->addItem(QString("%1 (not a stop)").arg(QString::fromStdString(incident->endAtStation)),
					QString::fromStdString(incident->endAtStation));
				index = m_endAtStationCombo->count() - 1;
			}
			m_endAtStationCombo->setCurrentIndex(index);
		}
		m_endAtStationCombo->setEnabled(editable && isBreakdown);
	}

	m_duplicateButton->setEnabled(editable);
	m_deleteButton->setEnabled(editable);
}

void IncidentPanel::refreshTargets() {
	const SceneIncident* incident = shownIncident();
	const bool signalFailure = incident && incident->type == IncidentType::SignalFailure;
	const bool isClosure = incident && isTrackIncident(incident->type);
	const SceneModel noScene;
	const IncidentTargetChoices choices = incident ? incidentTargetChoices(m_document->model(), incident, occurrenceDuration())
												   : incidentTargetChoices(noScene, nullptr, 0.0);
	const QSignalBlocker blocker(m_targetCombo);
	m_targetCombo->clear();
	for (const IncidentTargetChoice& entry : choices.entries) {
		m_targetCombo->addItem(entry.text, entry.target);
		const int index = m_targetCombo->count() - 1;
		if (entry.occurrence)
			m_targetCombo->setItemData(index, *entry.occurrence, Qt::UserRole + 1);
		m_targetCombo->setItemData(index, entry.toolTip, Qt::ToolTipRole);
	}
	m_targetCombo->setCurrentIndex(choices.current);
	const bool editable = incident != nullptr && canEdit() && !isClosure;
	if (!editable)
		endTargetPick();
	m_targetLabel->setVisible(!isClosure);
	m_targetRowWidget->setVisible(!isClosure);
	m_targetCombo->setEnabled(editable);
	m_pickTargetButton->setEnabled(editable);
	// The field shows this tip below the current target.
	if (!incident || isClosure)
		m_targetCombo->setToolTip(QString());
	else if (signalFailure)
		m_targetCombo->setToolTip(QStringLiteral("The signal or block that fails."));
	else
		m_targetCombo->setToolTip(QStringLiteral("The train that breaks down."));
}

void IncidentPanel::refreshClosureControls(const SceneIncident* incident, bool editable) {
	const bool isClosure = incident && isTrackIncident(incident->type);
	if (!isClosure || incident->id != m_closureNodesIncidentId)
		m_closureNodesIncidentId.clear();
	const bool useNodes = isClosure
		&& (!incident->fromNodeId.empty() || !incident->toNodeId.empty()
			|| (incident->sections.empty() && incident->id == m_closureNodesIncidentId));
	const bool showSections = isClosure && !useNodes;
	const bool showNodes = isClosure && useNodes;

	m_closureScopeLabel->setText(incident && incident->type == IncidentType::SpeedRestriction ? "Restricted track" : "Closed track");
	m_closureScopeLabel->setVisible(isClosure);
	m_closureScopeCombo->setVisible(isClosure);
	m_closureSectionsLabel->setVisible(showSections);
	m_closureSectionsWidget->setVisible(showSections);
	m_closureNodesLabel->setVisible(showNodes);
	m_closureNodesWidget->setVisible(showNodes);

	if (!isClosure) {
		DialogLayout::setHelp(m_closureSummaryLabel, QString());
		return;
	}

	{
		const QSignalBlocker blocker(m_closureScopeCombo);
		m_closureScopeCombo->setCurrentIndex(useNodes ? 1 : 0);
		m_closureScopeCombo->setEnabled(editable);
	}

	const SceneModel& model = m_document->model();
	const SceneSectionInventory inventory = buildSceneSectionInventory(model);
	const SceneSectionLabels labels = sceneSectionLabels(inventory);

	{
		const int previousRow = m_closureSectionsList->currentRow();
		const QSignalBlocker blocker(m_closureSectionsList);
		m_closureSectionsList->clear();
		for (const std::string& ref : incident->sections) {
			const SceneSectionDescriptor* resolved = inventory.resolve(ref);
			const QString label = resolved ? QString::fromStdString(labels.label(resolved->id))
										   : QStringLiteral("%1 (missing)").arg(QString::fromStdString(ref));
			auto* item = new QListWidgetItem(label);
			item->setData(Qt::UserRole, QString::fromStdString(ref));
			item->setToolTip(QString::fromStdString(ref));
			m_closureSectionsList->addItem(item);
		}
		if (m_closureSectionsList->count() > 0)
			m_closureSectionsList->setCurrentRow(std::clamp(previousRow, 0, m_closureSectionsList->count() - 1));
		m_closureSectionsList->setEnabled(editable);
	}
	{
		const QSignalBlocker blocker(m_closureSectionAddCombo);
		const QString previous = m_closureSectionAddCombo->currentData().toString();
		m_closureSectionAddCombo->clear();
		m_closureSectionAddCombo->addItem(QStringLiteral("Choose section"), QString());
		for (const TrackClosureChoice& choice : trackClosureSectionChoices(model))
			m_closureSectionAddCombo->addItem(choice.text, choice.id);
		const int found = previous.isEmpty() ? 0 : m_closureSectionAddCombo->findData(previous);
		m_closureSectionAddCombo->setCurrentIndex(std::max(0, found));
		m_closureSectionAddCombo->setEnabled(editable);
	}
	m_addClosureSectionButton->setEnabled(editable);
	m_removeClosureSectionButton->setEnabled(editable && m_closureSectionsList->currentRow() >= 0);

	const auto fillNodeCombo = [&](QComboBox* combo, const std::string& currentId) {
		const QSignalBlocker blocker(combo);
		combo->clear();
		combo->addItem(QStringLiteral("Choose node"), QString());
		int current = 0;
		for (const TrackClosureChoice& choice : trackClosureNodeChoices(model)) {
			combo->addItem(choice.text, choice.id);
			if (choice.id.toStdString() == currentId)
				current = combo->count() - 1;
		}
		if (current == 0 && !currentId.empty()) {
			combo->addItem(QStringLiteral("%1 (missing)").arg(QString::fromStdString(currentId)),
				QString::fromStdString(currentId));
			current = combo->count() - 1;
		}
		combo->setCurrentIndex(current);
		combo->setEnabled(editable);
	};
	fillNodeCombo(m_fromNodeCombo, incident->fromNodeId);
	fillNodeCombo(m_toNodeCombo, incident->toNodeId);

	const SceneTrackClosureResolution resolved = resolveClosedTrackSections(model, inventory, *incident);
	QString summary;
	switch (resolved.status) {
		case SceneTrackClosureStatus::Resolved: {
			QStringList names;
			for (const std::string& secId : resolved.sectionIds)
				names << QString::fromStdString(labels.label(secId));
			summary = (incident->type == IncidentType::SpeedRestriction ? QStringLiteral("Restricts %1 (%2)") : QStringLiteral("Closes %1 (%2)"))
						  .arg(names.size() == 1 ? QStringLiteral("1 section")
												 : QStringLiteral("%1 sections").arg(names.size()),
							  names.join(QStringLiteral(", ")));
			break;
		}
		case SceneTrackClosureStatus::Empty:
			summary = useNodes ? QStringLiteral("Choose start and end nodes.")
							   : QStringLiteral("Add at least one section.");
			break;
		case SceneTrackClosureStatus::MixedScope:
			summary = QStringLiteral("Use either sections or between nodes, not both.");
			break;
		case SceneTrackClosureStatus::UnknownFromNode:
			summary = resolved.failedReference.empty()
				? QStringLiteral("Choose both start and end nodes.")
				: QStringLiteral("Unknown start node '%1'.").arg(QString::fromStdString(resolved.failedReference));
			break;
		case SceneTrackClosureStatus::UnknownToNode:
			summary = resolved.failedReference.empty()
				? QStringLiteral("Choose both start and end nodes.")
				: QStringLiteral("Unknown end node '%1'.").arg(QString::fromStdString(resolved.failedReference));
			break;
		case SceneTrackClosureStatus::SameNode:
			summary = QStringLiteral("Start and end nodes must differ.");
			break;
		case SceneTrackClosureStatus::MissingPath:
			summary = QStringLiteral("No direct track path between these nodes.");
			break;
		case SceneTrackClosureStatus::AmbiguousPath:
			summary = QStringLiteral("More than one track path between these nodes; list sections instead.");
			break;
		case SceneTrackClosureStatus::NoSectionsOnPath:
			summary = QStringLiteral("No block or switch sections lie between these nodes.");
			break;
		case SceneTrackClosureStatus::UnknownSection:
			summary = QStringLiteral("Unknown section '%1'.").arg(QString::fromStdString(resolved.failedReference));
			break;
		case SceneTrackClosureStatus::AmbiguousSection:
			summary = QStringLiteral("Ambiguous section '%1'.").arg(QString::fromStdString(resolved.failedReference));
			break;
	}
	DialogLayout::setHelp(m_closureSummaryLabel, summary);
}

void IncidentPanel::addIncident() {
	if (!canEdit())
		return;
	// Asked before the edit, which can clear what the target comes from.
	const IncidentTarget target = m_defaultTarget ? m_defaultTarget() : IncidentTarget();
	appendIncident(offersTarget(target) ? target : IncidentTarget());
}

bool IncidentPanel::addIncident(const IncidentTarget& target) {
	if (!offersTarget(target) || !canEdit())
		return false;
	appendIncident(target);
	return true;
}

void IncidentPanel::appendIncident(const IncidentTarget& target) {
	SceneIncident incident;
	incident.id = sceneUniqueIncidentId(m_document->model(), "new_incident");
	incident.type = IncidentType::SignalFailure;
	incident.hasEndSeconds = true;
	if (target.type) {
		changeType(incident, *target.type);
		setTarget(incident, target.id.toStdString(), target.occurrence);
	}
	if (!editIncidents("Add incident", [&incident](std::vector<SceneIncident>& incidents) { incidents.push_back(incident); }))
		return;

	refresh();
	emit changed();

	m_listWidget->setCurrentRow(static_cast<int>(scenarioIncidents().size()) - 1);
}

void IncidentPanel::duplicateIncident() {
	const SceneIncident* selected = selectedIncident();
	if (!selected)
		return;

	const int row = m_listWidget->currentRow();
	SceneIncident duplicate = *selected;
	duplicate.id = sceneUniqueIncidentId(m_document->model(), duplicate.id + "_copy");
	if (!editIncidents("Duplicate incident", [row, &duplicate](std::vector<SceneIncident>& incidents) {
			incidents.insert(incidents.begin() + row + 1, duplicate);
		}))
		return;

	refresh();
	emit changed();

	m_listWidget->setCurrentRow(row + 1);
}

void IncidentPanel::deleteIncident() {
	const SceneIncident* selected = selectedIncident();
	if (!selected)
		return;

	const int row = m_listWidget->currentRow();
	const QString id = QString::fromStdString(selected->id);
	if (!editIncidents("Delete incident", [row](std::vector<SceneIncident>& incidents) { incidents.erase(incidents.begin() + row); }))
		return;

	refresh();
	emit changed();
	reportDeleted(QString("incident '%1'").arg(id));
}

void IncidentPanel::commitIdEdit() {
	const SceneIncident* incident = selectedIncident();
	if (!incident)
		return;
	const std::string newId = m_idEdit->text().trimmed().toStdString();
	if (newId == incident->id)
		return;
	if (newId.empty()) {
		m_prompts->showError(this, "Invalid Incident ID", "Incident IDs must not be empty.", true);
		updateDetail();
		return;
	}
	if (sceneUniqueIncidentId(m_document->model(), newId) != newId) {
		m_prompts->showError(this, "Duplicate Incident ID", "Incident IDs must be unique across all scenarios.", true);
		updateDetail();
		return;
	}

	const std::string oldId = incident->id;
	if (!editSelected("Rename incident", [&newId](SceneIncident& edited) { edited.id = newId; }))
		return;
	if (m_closureNodesIncidentId == oldId)
		m_closureNodesIncidentId = newId;

	emit changed();
}

void IncidentPanel::commitType(IncidentType newType) {
	const SceneIncident* incident = selectedIncident();
	if (!incident)
		return;
	if (newType == incident->type)
		return;

	if (!editSelected("Change incident type", [this, &newType](SceneIncident& edited) { changeType(edited, newType); }))
		return;

	// The target choices and breakdown-only controls both depend on the type.
	updateDetail();
	emit changed();
}

void IncidentPanel::commitTarget() {
	const SceneIncident* incident = selectedIncident();
	if (!incident)
		return;
	SceneIncident updated = *incident;
	if (!setTarget(updated, m_targetCombo->currentData().toString().toStdString(),
			m_targetCombo->currentData(Qt::UserRole + 1).toInt()))
		return;
	if (!editSelected("Change incident target", [&updated](SceneIncident& edited) { edited = updated; }))
		return;
	updateDetail();
	emit changed();
}

bool IncidentPanel::applyTarget(const IncidentTarget& target) {
	const SceneIncident* incident = selectedIncident();
	if (!incident || !target.type || !offersTarget(target))
		return false;
	const bool typeChanged = incident->type != *target.type;
	SceneIncident updated = *incident;
	if (typeChanged)
		changeType(updated, *target.type);
	if (!setTarget(updated, target.id.toStdString(), target.occurrence) && !typeChanged)
		return true;
	if (!editSelected("Change incident target", [&updated](SceneIncident& edited) { edited = updated; }))
		return false;
	updateDetail();
	emit changed();
	return true;
}

bool IncidentPanel::isPickingTarget() const {
	return m_pickTargetButton->isChecked();
}

void IncidentPanel::endTargetPick() {
	m_pickTargetButton->setChecked(false);
}

void IncidentPanel::hideEvent(QHideEvent* event) {
	if (!event->spontaneous())
		endTargetPick();
	SceneEditorPanel::hideEvent(event);
}

void IncidentPanel::commitStartSeconds() {
	const SceneIncident* incident = selectedIncident();
	if (!incident)
		return;

	const double newValue = m_startSecondsEdit->value();
	if (newValue == shownValue(m_startSecondsEdit, incident->startSeconds))
		return;

	if (!editSelected("Change incident start", [newValue](SceneIncident& edited) { edited.startSeconds = newValue; }))
		return;

	emit changed();
}

void IncidentPanel::commitEndSeconds() {
	const SceneIncident* incident = selectedIncident();
	if (!incident)
		return;

	// The field shows the end while its box is off too. Leaving it as it is does not switch the end on.
	const double newValue = m_endSecondsEdit->value();
	if (newValue == shownValue(m_endSecondsEdit, incident->endSeconds))
		return;

	if (!editSelected("Change incident end", [newValue](SceneIncident& edited) {
			edited.endSeconds = newValue;
			edited.hasEndSeconds = true;
		}))
		return;

	emit changed();
}

void IncidentPanel::commitReducedSpeed() {
	const SceneIncident* incident = selectedIncident();
	if (!incident)
		return;
	const double speed = m_reducedSpeedKmhEdit->value();
	const bool restriction = incident->type == IncidentType::SpeedRestriction;
	// A speed restriction without a valid maximum speed takes the one shown, also when it is the default.
	const bool stored = !restriction || (incident->maxSpeedKmh && std::isfinite(*incident->maxSpeedKmh) && *incident->maxSpeedKmh > 0.0);
	if (stored && speed == shownReducedSpeed(m_reducedSpeedKmhEdit, incident))
		return;
	if (!editSelected(restriction ? "Change incident maximum speed" : "Change incident reduced speed", [speed, restriction](SceneIncident& edited) {
			if (restriction) {
				edited.maxSpeedKmh = speed;
			} else {
				edited.reducedSpeedKmh = speed;
				edited.hasReducedSpeed = true;
			}
		}))
		return;
	refresh();
	emit changed();
}

void IncidentPanel::commitHasReducedSpeed(bool checked) {
	const SceneIncident* incident = selectedIncident();
	if (!incident)
		return;
	if (incident->hasReducedSpeed == checked)
		return;
	const double speed = checked ? m_reducedSpeedKmhEdit->value() : 0.0;
	if (!editSelected("Change incident reduced speed", [checked, speed](SceneIncident& edited) {
			edited.hasReducedSpeed = checked;
			edited.reducedSpeedKmh = speed;
		}))
		return;
	updateDetail();
	emit changed();
}

void IncidentPanel::commitHasEndSeconds(bool checked) {
	const SceneIncident* incident = selectedIncident();
	if (!incident)
		return;
	if (incident->hasEndSeconds == checked)
		return;
	if (!editSelected("Change incident end", [checked](SceneIncident& edited) {
			edited.hasEndSeconds = checked;
			if (!checked)
				edited.endSeconds = 0.0;
		}))
		return;
	updateDetail();
	emit changed();
}

void IncidentPanel::commitTerminateAtDestination(bool checked) {
	const SceneIncident* incident = selectedIncident();
	if (!incident)
		return;
	if (incident->terminateAtDestination == checked)
		return;
	if (!editSelected("Change incident termination", [checked](SceneIncident& edited) { edited.terminateAtDestination = checked; }))
		return;
	emit changed();
}

void IncidentPanel::commitClosureScope(bool betweenNodes) {
	const SceneIncident* incident = selectedIncident();
	if (!incident || !isTrackIncident(incident->type))
		return;
	m_closureNodesIncidentId = betweenNodes ? incident->id : std::string();
	const bool needsClear = betweenNodes ? !incident->sections.empty()
										 : (!incident->fromNodeId.empty() || !incident->toNodeId.empty());
	if (needsClear) {
		if (!editSelected("Change closed track scope", [betweenNodes](SceneIncident& edited) {
				if (betweenNodes) {
					edited.sections.clear();
				} else {
					edited.fromNodeId.clear();
					edited.toNodeId.clear();
				}
			}))
			return;
		emit changed();
	}
	updateDetail();
}

void IncidentPanel::addClosureSection() {
	const SceneIncident* incident = selectedIncident();
	if (!incident || !isTrackIncident(incident->type))
		return;
	const std::string ref = m_closureSectionAddCombo->currentData().toString().toStdString();
	if (ref.empty())
		return;
	if (std::find(incident->sections.begin(), incident->sections.end(), ref) != incident->sections.end())
		return;
	m_closureNodesIncidentId.clear();
	if (!editSelected("Add closed section", [&ref](SceneIncident& edited) {
			edited.fromNodeId.clear();
			edited.toNodeId.clear();
			edited.sections.push_back(ref);
		}))
		return;
	updateDetail();
	emit changed();
}

void IncidentPanel::removeClosureSection() {
	const SceneIncident* incident = selectedIncident();
	if (!incident || !isTrackIncident(incident->type))
		return;
	const int row = m_closureSectionsList->currentRow();
	if (row < 0 || row >= static_cast<int>(incident->sections.size()))
		return;
	if (!editSelected("Remove closed section", [row](SceneIncident& edited) {
			edited.sections.erase(edited.sections.begin() + row);
		}))
		return;
	updateDetail();
	emit changed();
}

void IncidentPanel::commitClosureNodes() {
	const SceneIncident* incident = selectedIncident();
	if (!incident || !isTrackIncident(incident->type))
		return;
	const std::string fromId = m_fromNodeCombo->currentData().toString().toStdString();
	const std::string toId = m_toNodeCombo->currentData().toString().toStdString();
	if (incident->fromNodeId == fromId && incident->toNodeId == toId && incident->sections.empty())
		return;
	m_closureNodesIncidentId = incident->id;
	if (!editSelected("Change closed track nodes", [&fromId, &toId](SceneIncident& edited) {
			edited.sections.clear();
			edited.fromNodeId = fromId;
			edited.toNodeId = toId;
		}))
		return;
	updateDetail();
	emit changed();
}

void IncidentPanel::commitEndAtStation(int index) {
	const SceneIncident* incident = selectedIncident();
	if (!incident || index < 0)
		return;
	const std::string station = m_endAtStationCombo->itemData(index).toString().toStdString();
	if (incident->endAtStation == station)
		return;
	if (!editSelected("Change where the breakdown ends the run", [&station](SceneIncident& edited) {
			edited.endAtStation = station;
			if (!station.empty())
				edited.terminateAtDestination = false;
		}))
		return;
	updateDetail();
	emit changed();
}

void IncidentPanel::commitPendingEditors() {
	if (!canEdit())
		return;
	commitIdEdit();
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	if (hasEditorFocus(m_startSecondsEdit)) {
		m_startSecondsEdit->interpretText();
		commitStartSeconds();
	}
	if (hasEditorFocus(m_endSecondsEdit)) {
		m_endSecondsEdit->interpretText();
		commitEndSeconds();
	}
	if (hasEditorFocus(m_reducedSpeedKmhEdit)) {
		m_reducedSpeedKmhEdit->interpretText();
		commitReducedSpeed();
	}
}
