#include "editors/ServiceConnectionSettingsPanel.h"

#include "editors/EditorHelpers.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QSpinBox>
#include <QVBoxLayout>

ServiceConnectionSettingsPanel::ServiceConnectionSettingsPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("serviceConnectionSettingsPanel");
	auto* layout = new QVBoxLayout(this);
	// The panel sits at the top of the connection panel, whose margins it shares.
	layout->setContentsMargins(0, 0, 0, 0);
	auto* group = new QGroupBox("General rolling stock connection settings", this);
	group->setObjectName("connectionSettingsGroup");
	auto* form = new QFormLayout(group);
	const auto secondsEdit = [group](const char* objectName, const char* toolTip) {
		auto* edit = new QSpinBox(group);
		edit->setObjectName(objectName);
		edit->setRange(0, kMaxTurnaroundSeconds);
		edit->setKeyboardTracking(false);
		edit->setToolTip(toolTip);
		return edit;
	};
	m_turnaroundSecondsEdit = secondsEdit("connectionTurnaroundSecondsEdit",
		"The least time from the arrival of a train to its departure as the next service, for the rolling stock connections "
		"without a minimum time of their own");
	form->addRow("Minimum turnaround time (s)", m_turnaroundSecondsEdit);
	m_couplingSecondsEdit = secondsEdit("connectionCouplingSecondsEdit",
		"The least time from the last arrival to the departure of the coupled train, for the rolling stock connections without a "
		"minimum time of their own");
	form->addRow("Minimum coupling time (s)", m_couplingSecondsEdit);
	m_decouplingSecondsEdit = secondsEdit("connectionDecouplingSecondsEdit",
		"The least time from the arrival of the train to the departure of any of its parts, for the rolling stock connections "
		"without a minimum time of their own");
	form->addRow("Minimum decoupling time (s)", m_decouplingSecondsEdit);
	layout->addWidget(group);

	for (QSpinBox* edit : {m_turnaroundSecondsEdit, m_couplingSecondsEdit, m_decouplingSecondsEdit})
		connect(edit, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { commit(); });
	ServiceConnectionSettingsPanel::refresh();
}

ServiceConnectionSettingsPanel::~ServiceConnectionSettingsPanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	for (QSpinBox* edit : {m_turnaroundSecondsEdit, m_couplingSecondsEdit, m_decouplingSecondsEdit})
		edit->disconnect(this);
}

void ServiceConnectionSettingsPanel::refresh() {
	const bool loaded = hasScene();
	const SceneSimulationSettings defaults;
	const SceneSimulationSettings& settings = loaded ? m_document->model().settings : defaults;
	showSetting(m_turnaroundSecondsEdit, settings.defaultTurnaroundSeconds, loaded);
	showSetting(m_couplingSecondsEdit, settings.defaultJoinSeconds, loaded);
	showSetting(m_decouplingSecondsEdit, settings.defaultSplitSeconds, loaded);
}

void ServiceConnectionSettingsPanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	for (QSpinBox* edit : {m_turnaroundSecondsEdit, m_couplingSecondsEdit, m_decouplingSecondsEdit}) {
		if (hasEditorFocus(edit))
			edit->interpretText();
	}
	commit();
}

void ServiceConnectionSettingsPanel::commit() {
	if (!hasScene())
		return;
	const SceneSimulationSettings& stored = m_document->model().settings;
	// A number field shows a stored value outside its range at the nearest limit, which is not an edit.
	const int turnaroundSeconds = m_turnaroundSecondsEdit->value();
	const bool turnaroundEdited = shownValue(m_turnaroundSecondsEdit, stored.defaultTurnaroundSeconds) != turnaroundSeconds;
	const int couplingSeconds = m_couplingSecondsEdit->value();
	const bool couplingEdited = shownValue(m_couplingSecondsEdit, stored.defaultJoinSeconds) != couplingSeconds;
	const int decouplingSeconds = m_decouplingSecondsEdit->value();
	const bool decouplingEdited = shownValue(m_decouplingSecondsEdit, stored.defaultSplitSeconds) != decouplingSeconds;
	if (!turnaroundEdited && !couplingEdited && !decouplingEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			if (turnaroundEdited)
				edited.settings.defaultTurnaroundSeconds = turnaroundSeconds;
			if (couplingEdited)
				edited.settings.defaultJoinSeconds = couplingSeconds;
			if (decouplingEdited)
				edited.settings.defaultSplitSeconds = decouplingSeconds;
		}))
		return;
	emit changed();
}
