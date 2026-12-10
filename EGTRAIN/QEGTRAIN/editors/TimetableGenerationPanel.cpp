#include "editors/TimetableGenerationPanel.h"

#include "editors/EditorHelpers.h"
#include "widgets/EditorLayout.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>

TimetableGenerationPanel::TimetableGenerationPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("timetableGenerationPanel");
	auto* layout = new QFormLayout(this);
	QLabel* heading = EditorLayout::sectionHeading("Automatic capacity-effective timetable generation", this);
	heading->setObjectName("timetableGenerationHeading");
	layout->addRow(heading);
	m_overrideNotice = new QLabel(this);
	m_overrideNotice->setObjectName("timetableGenerationOverrideNotice");
	m_overrideNotice->setWordWrap(true);
	m_overrideNotice->hide();
	layout->addRow(m_overrideNotice);
	m_bufferSecondsEdit = exactNumberEdit("timetableBufferSecondsEdit", this);
	m_bufferSecondsEdit->setToolTip("In seconds: a run adds this buffer to the release time of every blocking time, so it shapes the "
									"blocking times and the station headways that it writes after the run");
	layout->addRow("Buffer time (s)", m_bufferSecondsEdit);
	m_recoveryPercentEdit = exactNumberEdit("timetableRecoveryPercentEdit", this);
	m_recoveryPercentEdit->setToolTip("In percent of the running time: a run adds this running time supplement to every block "
									  "section of the blocking times, so it shapes the blocking times and the station headways "
									  "that it writes after the run");
	layout->addRow("Recovery time (%)", m_recoveryPercentEdit);

	for (QAbstractSpinBox* field : numberFields())
		connectValueChanged(field, this, [this] { commit(); });
	TimetableGenerationPanel::refresh();
}

TimetableGenerationPanel::~TimetableGenerationPanel() {
	// A panel that is a shown window closes in the QWidget destructor, after this one, and the field with the focus then
	// reports that editing finished.
	for (QAbstractSpinBox* field : numberFields())
		field->disconnect(this);
}

void TimetableGenerationPanel::setCommandLineOverrides(std::optional<double> bufferSeconds, std::optional<double> recoveryPercent) {
	const QString text = commandLineOverrideText({{"-b", bufferSeconds}, {"-c", recoveryPercent}});
	m_overrideNotice->setText(text);
	m_overrideNotice->setVisible(!text.isEmpty());
}

void TimetableGenerationPanel::refresh() {
	const bool loaded = hasScene();
	const SceneSimulationSettings defaults;
	const SceneSimulationSettings& settings = loaded ? m_document->model().settings : defaults;
	showSetting(m_bufferSecondsEdit, settings.bufferTimeSeconds, loaded);
	showSetting(m_recoveryPercentEdit, settings.recoveryTimePercent, loaded);
}

void TimetableGenerationPanel::commitPendingEditors() {
	// A number field commits only the text that is being typed in it, so that a value the user did not edit is kept.
	for (QAbstractSpinBox* field : numberFields()) {
		if (hasEditorFocus(field))
			field->interpretText();
	}
	commit();
}

void TimetableGenerationPanel::commit() {
	if (!hasScene())
		return;
	const SceneSimulationSettings& stored = m_document->model().settings;
	// A number field shows a stored value outside its range at the nearest limit, which is not an edit.
	const double bufferSeconds = m_bufferSecondsEdit->value();
	const bool bufferEdited = shownValue(m_bufferSecondsEdit, stored.bufferTimeSeconds) != bufferSeconds;
	const double recoveryPercent = m_recoveryPercentEdit->value();
	const bool recoveryEdited = shownValue(m_recoveryPercentEdit, stored.recoveryTimePercent) != recoveryPercent;
	if (!bufferEdited && !recoveryEdited)
		return;

	if (!m_document->edit(SceneDocument::CaseSettings, "Edit case settings", [&](SceneModel& edited) {
			if (bufferEdited) {
				edited.settings.hasBufferTime = true;
				edited.settings.bufferTimeSeconds = bufferSeconds;
			}
			if (recoveryEdited) {
				edited.settings.hasRecoveryTime = true;
				edited.settings.recoveryTimePercent = recoveryPercent;
			}
		}))
		return;
	emit changed();
}

std::array<QAbstractSpinBox*, 2> TimetableGenerationPanel::numberFields() const {
	return {m_bufferSecondsEdit, m_recoveryPercentEdit};
}
