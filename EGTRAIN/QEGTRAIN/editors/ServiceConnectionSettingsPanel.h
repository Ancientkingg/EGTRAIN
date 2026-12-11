#ifndef SERVICECONNECTIONSETTINGSPANEL_H
#define SERVICECONNECTIONSETTINGSPANEL_H

#include "editors/SceneEditorPanel.h"

#include <array>

class QAbstractSpinBox;
class QSpinBox;

/// The group "General rolling stock connection settings" at the top of the Rolling stock connections tab: the least times of
/// the case for a turnaround, a coupling and a decoupling, which every rolling stock connection without a time of its own
/// uses. Opening the panel never changes the model, and every edit takes the same path through commit().
class ServiceConnectionSettingsPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the fields, disabled until a loaded document is set.
	explicit ServiceConnectionSettingsPanel(QWidget* parent = nullptr);
	/// Lets go of the fields first, so that a field that loses the focus later in the teardown edits nothing.
	~ServiceConnectionSettingsPanel() override;

	/// Shows the least times of the case in the fields.
	void refresh() override;
	/// Commits the number field with the focus.
	void commitPendingEditors() override;
	/// Takes the values of the fields into the document, when one differs from what the field shows of the model, as one
	/// change "Edit case settings". A stored number outside the range of its field, which the field shows at the nearest
	/// limit, stays as it is until the user edits it.
	void commit();

	/// The field of the least turnaround in seconds (default_turnaround_seconds), 0 to kMaxTurnaroundSeconds.
	QSpinBox* turnaroundSecondsEdit() const { return m_turnaroundSecondsEdit; }
	/// The field of the least coupling time in seconds (default_join_seconds), 0 to kMaxTurnaroundSeconds.
	QSpinBox* couplingSecondsEdit() const { return m_couplingSecondsEdit; }
	/// The field of the least decoupling time in seconds (default_split_seconds), 0 to kMaxTurnaroundSeconds.
	QSpinBox* decouplingSecondsEdit() const { return m_decouplingSecondsEdit; }

private:
	/// The number fields of the panel, which commit their edit, commit the text being typed in them and let go of the panel
	/// first.
	std::array<QAbstractSpinBox*, 3> numberFields() const;

	QSpinBox* m_turnaroundSecondsEdit = nullptr;
	QSpinBox* m_couplingSecondsEdit = nullptr;
	QSpinBox* m_decouplingSecondsEdit = nullptr;
};

#endif // SERVICECONNECTIONSETTINGSPANEL_H
