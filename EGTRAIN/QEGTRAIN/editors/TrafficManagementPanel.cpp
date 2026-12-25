#include "editors/TrafficManagementPanel.h"

#include "editors/EditorHelpers.h"
#include "widgets/EditorLayout.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <string>
#include <utility>
#include <vector>

namespace {
// The line under the lists of the services and the stations, for the lists of `settings`.
QString scopeNoteText(const SceneSimulationSettings& settings) {
	return QStringLiteral("When on, dwell time control acts on the trains of %1, at %2. With none checked, a list stands for all.")
		.arg(settings.dwellControlServices.empty() ? QStringLiteral("every service") : QStringLiteral("the checked services"),
			settings.dwellControlStations.empty() ? QStringLiteral("every station") : QStringLiteral("the checked stations"));
}

// An empty list of check boxes, as high as eight lines of text.
QListWidget* checkList(const char* objectName, const QString& toolTip, QWidget* parent) {
	auto* list = new QListWidget(parent);
	list->setObjectName(objectName);
	list->setToolTip(toolTip);
	list->setFixedHeight(list->fontMetrics().lineSpacing() * 8 + 2 * list->frameWidth());
	return list;
}
} // namespace

TrafficManagementPanel::TrafficManagementPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("trafficManagementPanel");
	auto* layout = new QVBoxLayout(this);
	QLabel* heading = EditorLayout::sectionHeading("Real-time traffic management", this);
	heading->setObjectName("trafficManagementHeading");
	layout->addWidget(heading);
	auto* group = new QGroupBox("Dwell time control", this);
	group->setObjectName("dwellControlGroup");
	auto* form = new QFormLayout(group);
	m_dwellControlCheck = new QCheckBox("Shorten or extend dwells to keep headways even", group);
	m_dwellControlCheck->setObjectName("dwellControlCheck");
	m_dwellControlCheck->setToolTip("Acts on trains: when on, a late train closes its doors earlier than the passenger dwell model "
									"gives, and a train too close to the train ahead holds at the platform");
	form->addRow(m_dwellControlCheck);
	m_dwellControlMinEdit = rangedNumberEdit("dwellControlMinEdit", kMinDwellControlSeconds, kMaxDwellControlSeconds, 5.0,
		"Least dwell time in seconds when dwell control shortens a late train's dwell; the scheduled dwell of the stop still applies",
		group);
	form->addRow("Minimum dwell (s)", m_dwellControlMinEdit);
	m_dwellControlMaxHoldEdit = rangedNumberEdit("dwellControlMaxHoldEdit", kMinDwellControlSeconds, kMaxDwellControlSeconds, 5.0,
		"Most extra holding time in seconds added after the model dwell when the train ahead is too close", group);
	form->addRow("Maximum hold (s)", m_dwellControlMaxHoldEdit);
	m_dwellControlHeadwayFractionEdit = rangedNumberEdit("dwellControlHeadwayFractionEdit", 0.0, 1.0, 0.05,
		"Hold a train when its headway behind the previous train on the same route falls below this fraction of the scheduled headway",
		group);
	form->addRow("Target headway fraction", m_dwellControlHeadwayFractionEdit);
	m_dwellControlLateThresholdEdit = rangedNumberEdit("dwellControlLateThresholdEdit", kMinDwellControlSeconds,
		kMaxDwellControlSeconds, 10.0, "Arrival lateness in seconds above which dwell control may shorten a train's dwell", group);
	form->addRow("Late threshold (s)", m_dwellControlLateThresholdEdit);
	m_dwellControlServiceList = checkList("dwellControlServiceList",
		"Dwell time control changes the dwells of the trains of checked services; with none checked, those of every train", group);
	form->addRow("Services", m_dwellControlServiceList);
	m_dwellControlStationList = checkList("dwellControlStationList",
		"Dwell time control changes the dwells at checked stations; with none checked, those at every station", group);
	form->addRow("Stations", m_dwellControlStationList);
	m_dwellControlScopeNote = EditorLayout::wrappedLabel(QString(), group);
	m_dwellControlScopeNote->setObjectName("dwellControlScopeNote");
	form->addRow(m_dwellControlScopeNote);
	layout->addWidget(group);
	layout->addStretch();

	connect(m_dwellControlCheck, &QCheckBox::toggled, this, [this](bool) { commit(); });
	for (QAbstractSpinBox* field : numberFields())
		connectValueChanged(field, this, [this] { commit(); });
	connect(m_dwellControlServiceList, &QListWidget::itemChanged, this,
		[this](QListWidgetItem*) { commitIds(m_dwellControlServiceList, &SceneSimulationSettings::dwellControlServices); });
	connect(m_dwellControlStationList, &QListWidget::itemChanged, this,
		[this](QListWidgetItem*) { commitIds(m_dwellControlStationList, &SceneSimulationSettings::dwellControlStations); });
	TrafficManagementPanel::refresh();
}

TrafficManagementPanel::~TrafficManagementPanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	m_dwellControlCheck->disconnect(this);
	for (QAbstractSpinBox* field : numberFields())
		field->disconnect(this);
	m_dwellControlServiceList->disconnect(this);
	m_dwellControlStationList->disconnect(this);
}

void TrafficManagementPanel::refresh() {
	const bool loaded = hasScene();
	const SceneSimulationSettings defaults;
	const SceneSimulationSettings& settings = loaded ? m_document->model().settings : defaults;
	{
		const QSignalBlocker blocker(m_dwellControlCheck);
		m_dwellControlCheck->setChecked(settings.dwellControl);
		m_dwellControlCheck->setEnabled(loaded);
	}
	showSetting(m_dwellControlMinEdit, settings.dwellControlMinSeconds, loaded);
	showSetting(m_dwellControlMaxHoldEdit, settings.dwellControlMaxHoldSeconds, loaded);
	showSetting(m_dwellControlHeadwayFractionEdit, settings.dwellControlHeadwayFraction, loaded);
	showSetting(m_dwellControlLateThresholdEdit, settings.dwellControlLateThresholdSeconds, loaded);
	std::vector<std::pair<std::string, QString>> services;
	std::vector<std::pair<std::string, QString>> stations;
	if (loaded) {
		for (const SceneService& service : m_document->model().services)
			services.emplace_back(service.id, QString::fromStdString(service.id));
		for (const SceneStation& station : m_document->model().stations)
			stations.emplace_back(station.id, QString::fromStdString(sceneStationLabel(station)));
	}
	showIdChecks(m_dwellControlServiceList, std::move(services), settings.dwellControlServices);
	m_dwellControlServiceList->setEnabled(loaded);
	showIdChecks(m_dwellControlStationList, std::move(stations), settings.dwellControlStations);
	m_dwellControlStationList->setEnabled(loaded);
	m_dwellControlScopeNote->setText(scopeNoteText(settings));
}

void TrafficManagementPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// The panel edits no service and no station, so this is an edit of another panel. The text being typed in a field is taken
	// first, so that refresh() does not drop it; the lists are not taken, and refresh() shows them from the model.
	if (kinds & (SceneDocument::Services | SceneDocument::Infrastructure)) {
		takePendingText();
		refresh();
	}
}

void TrafficManagementPanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	for (QAbstractSpinBox* field : numberFields()) {
		if (hasEditorFocus(field))
			field->interpretText();
	}
	commit();
}

void TrafficManagementPanel::commit() {
	if (!hasScene())
		return;
	const SceneSimulationSettings& stored = m_document->model().settings;
	const bool dwellControl = m_dwellControlCheck->isChecked();
	const bool dwellControlEdited = stored.dwellControl != dwellControl;
	// A number field shows a stored value outside its range at the nearest limit, which is not an edit.
	const double minSeconds = m_dwellControlMinEdit->value();
	const bool minEdited = shownValue(m_dwellControlMinEdit, stored.dwellControlMinSeconds) != minSeconds;
	const double maxHold = m_dwellControlMaxHoldEdit->value();
	const bool maxHoldEdited = shownValue(m_dwellControlMaxHoldEdit, stored.dwellControlMaxHoldSeconds) != maxHold;
	const double headwayFraction = m_dwellControlHeadwayFractionEdit->value();
	const bool headwayFractionEdited = shownValue(m_dwellControlHeadwayFractionEdit, stored.dwellControlHeadwayFraction) != headwayFraction;
	const double lateThreshold = m_dwellControlLateThresholdEdit->value();
	const bool lateThresholdEdited = shownValue(m_dwellControlLateThresholdEdit, stored.dwellControlLateThresholdSeconds) != lateThreshold;
	if (!dwellControlEdited && !minEdited && !maxHoldEdited && !headwayFractionEdited && !lateThresholdEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			SceneSimulationSettings& settings = edited.settings;
			if (dwellControlEdited)
				settings.dwellControl = dwellControl;
			if (minEdited)
				settings.dwellControlMinSeconds = minSeconds;
			if (maxHoldEdited)
				settings.dwellControlMaxHoldSeconds = maxHold;
			if (headwayFractionEdited)
				settings.dwellControlHeadwayFraction = headwayFraction;
			if (lateThresholdEdited)
				settings.dwellControlLateThresholdSeconds = lateThreshold;
		}))
		return;
	emit changed();
}

void TrafficManagementPanel::commitIds(const QListWidget* list, std::vector<std::string> SceneSimulationSettings::* setting) {
	if (!hasScene())
		return;
	const std::vector<std::string> ids = checkedIds(list);
	if (sameIds(ids, m_document->model().settings.*setting))
		return;
	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) { edited.settings.*setting = ids; }))
		return;
	m_dwellControlScopeNote->setText(scopeNoteText(m_document->model().settings));
	emit changed();
}

std::array<QAbstractSpinBox*, 4> TrafficManagementPanel::numberFields() const {
	return {m_dwellControlMinEdit, m_dwellControlMaxHoldEdit, m_dwellControlHeadwayFractionEdit, m_dwellControlLateThresholdEdit};
}
