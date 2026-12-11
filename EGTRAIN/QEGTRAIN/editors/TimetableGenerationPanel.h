#ifndef TIMETABLEGENERATIONPANEL_H
#define TIMETABLEGENERATIONPANEL_H

#include "editors/SceneEditorPanel.h"

#include <array>
#include <optional>

class QAbstractSpinBox;
class QDoubleSpinBox;
class QLabel;

/// The Timetable Generation editor: the buffer time and the recovery time of the case, which shape the blocking times and
/// the station headways that a run writes, with a note when the command line replaces them (-b and -c). Opening the panel
/// never changes the model, and every edit takes the same path through commit().
class TimetableGenerationPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the fields, disabled until a loaded document is set.
	explicit TimetableGenerationPanel(QWidget* parent = nullptr);
	/// Lets go of the fields first, so that a field that loses the focus later in the teardown edits nothing.
	~TimetableGenerationPanel() override;

	/// Names the values that the command line gives for every run of the session (-b, -c), which take the place of those
	/// in the fields; none hides the note.
	void setCommandLineOverrides(std::optional<double> bufferSeconds, std::optional<double> recoveryPercent);

	/// Shows the buffer and recovery time of the case in the fields.
	void refresh() override;
	/// Commits the number field with the focus.
	void commitPendingEditors() override;
	/// Takes the values of the fields into the document, when one differs from what the field shows of the model, as one
	/// change "Edit case settings". An edited value is stored with its key, also when it is 0. A stored number outside the
	/// range of its field, which the field shows at the nearest limit, stays as it is until the user edits it.
	void commit();

	/// The field of the buffer time of the case, in seconds.
	QDoubleSpinBox* bufferSecondsEdit() const { return m_bufferSecondsEdit; }
	/// The field of the recovery time of the case, in percent.
	QDoubleSpinBox* recoveryPercentEdit() const { return m_recoveryPercentEdit; }
	/// The line above the fields that names the command-line overrides; hidden without any.
	QLabel* overrideNotice() const { return m_overrideNotice; }

private:
	/// The number fields of the panel, which commit their edit, commit the text being typed in them and let go of the panel
	/// first.
	std::array<QAbstractSpinBox*, 2> numberFields() const;

	QLabel* m_overrideNotice = nullptr;
	QDoubleSpinBox* m_bufferSecondsEdit = nullptr;
	QDoubleSpinBox* m_recoveryPercentEdit = nullptr;
};

#endif // TIMETABLEGENERATIONPANEL_H
