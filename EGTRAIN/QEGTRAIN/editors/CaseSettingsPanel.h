#ifndef CASESETTINGSPANEL_H
#define CASESETTINGSPANEL_H

#include "editors/SceneEditorPanel.h"

#include <QString>

#include <optional>

class QDoubleSpinBox;
class QLabel;
class QLineEdit;

/// The scene-level values: name, description, base time (HH:MM:SS) and duration in seconds. The other settings of the case
/// have editors of their own: the passenger settings, the dwell time model and the route choice model in the Passengers dock,
/// the least connection times on the Rolling stock connections tab, the max transfer connection time on the Transfer
/// connections tab, the buffer and recovery time in Timetable Generation, dwell control in Traffic Management and the settings
/// of levels 3 and 4 in the group "Virtual coupling" of the Signalling dock. Opening the panel never changes the model, and
/// every edit takes the same path through commit().
class CaseSettingsPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the fields, disabled until a loaded document is set.
	explicit CaseSettingsPanel(QWidget* parent = nullptr);
	/// Lets go of the fields first, so that a field that loses the focus later in the teardown edits nothing.
	~CaseSettingsPanel() override;

	void refresh() override;
	/// Commits the text fields and the number field with the focus.
	void commitPendingEditors() override;
	/// Takes the values of the fields into the document, when one differs from what the field shows of the model, as one
	/// change "Edit case settings". The fields call it when editing finishes. A stored number outside the range of its
	/// field, which the field shows at the nearest limit, stays as it is until the user edits it. A duration that is set this
	/// way counts as given in the scene from then on.
	void commit();

	/// Names the duration that the command line (-h) gives every run of the session, in a line above the fields. Without a
	/// number it is not overridden, and no line shows. The field keeps showing the value of the case.
	void setCommandLineOverrides(std::optional<double> durationSeconds);
	/// The line that names the command-line overrides; hidden while there are none.
	QLabel* overrideNotice() const { return m_overrideNotice; }

	/// The field of the scene name.
	QLineEdit* nameEdit() const { return m_nameEdit; }
	/// The field of the scene description.
	QLineEdit* descriptionEdit() const { return m_descriptionEdit; }
	/// The field of the base time, the clock time HH:MM:SS from which the run and the service, stop and incident times
	/// count. The text is stored as it is typed.
	QLineEdit* baseTimeEdit() const { return m_baseTimeEdit; }
	/// The field of the duration of the run in seconds, 0 or more.
	QDoubleSpinBox* durationSecondsEdit() const { return m_durationSecondsEdit; }

Q_SIGNALS:
	/// The base time of the model has been set to this text. Emitted before the document is marked changed.
	void baseTimeChanged(const QString& baseTime);

private:
	QLabel* m_overrideNotice = nullptr;
	QLineEdit* m_nameEdit = nullptr;
	QLineEdit* m_descriptionEdit = nullptr;
	QLineEdit* m_baseTimeEdit = nullptr;
	QDoubleSpinBox* m_durationSecondsEdit = nullptr;
};

#endif // CASESETTINGSPANEL_H
