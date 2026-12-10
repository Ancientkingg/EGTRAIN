#include "editors/TrafficManagementPanel.h"

#include "editors/EditorHelpers.h"
#include "widgets/EditorLayout.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QSignalBlocker>
#include <QVBoxLayout>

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
	const auto number = [group](const char* objectName, double minimum, double maximum, double step, const char* toolTip) {
		CompactDoubleSpinBox* edit = exactNumberEdit(objectName, group);
		edit->setRange(minimum, maximum);
		edit->setSingleStep(step);
		edit->setToolTip(toolTip);
		return edit;
	};
	m_dwellControlMinEdit = number("dwellControlMinEdit", kMinDwellControlSeconds, kMaxDwellControlSeconds, 5.0,
		"Least dwell time in seconds when dwell control shortens a late train's dwell; the scheduled dwell of the stop still applies");
	form->addRow("Minimum dwell (s)", m_dwellControlMinEdit);
	m_dwellControlMaxHoldEdit = number("dwellControlMaxHoldEdit", kMinDwellControlSeconds, kMaxDwellControlSeconds, 5.0,
		"Most extra holding time in seconds added after the model dwell when the train ahead is too close");
	form->addRow("Maximum hold (s)", m_dwellControlMaxHoldEdit);
	m_dwellControlHeadwayFractionEdit = number("dwellControlHeadwayFractionEdit", 0.0, 1.0, 0.05,
		"Hold a train when its headway behind the previous train on the same route falls below this fraction of the scheduled headway");
	form->addRow("Target headway fraction", m_dwellControlHeadwayFractionEdit);
	m_dwellControlLateThresholdEdit = number("dwellControlLateThresholdEdit", kMinDwellControlSeconds, kMaxDwellControlSeconds, 10.0,
		"Arrival lateness in seconds above which dwell control may shorten a train's dwell");
	form->addRow("Late threshold (s)", m_dwellControlLateThresholdEdit);
	layout->addWidget(group);
	layout->addStretch();

	connect(m_dwellControlCheck, &QCheckBox::toggled, this, [this](bool) { commit(); });
	for (QDoubleSpinBox* edit :
		{m_dwellControlMinEdit, m_dwellControlMaxHoldEdit, m_dwellControlHeadwayFractionEdit, m_dwellControlLateThresholdEdit})
		connect(edit, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { commit(); });
	TrafficManagementPanel::refresh();
}

TrafficManagementPanel::~TrafficManagementPanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	QObject* const fields[] = {m_dwellControlCheck, m_dwellControlMinEdit, m_dwellControlMaxHoldEdit,
		m_dwellControlHeadwayFractionEdit, m_dwellControlLateThresholdEdit};
	for (QObject* field : fields)
		field->disconnect(this);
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
}

void TrafficManagementPanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	for (QDoubleSpinBox* edit :
		{m_dwellControlMinEdit, m_dwellControlMaxHoldEdit, m_dwellControlHeadwayFractionEdit, m_dwellControlLateThresholdEdit}) {
		if (hasEditorFocus(edit))
			edit->interpretText();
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
