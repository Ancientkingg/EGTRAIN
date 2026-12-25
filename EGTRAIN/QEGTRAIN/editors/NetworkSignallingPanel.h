#ifndef NETWORKSIGNALLINGPANEL_H
#define NETWORKSIGNALLINGPANEL_H

#include "editors/SceneEditorPanel.h"

class QComboBox;
class QLabel;

/// The signalling system of the whole network, at the top of the tab Signalling System of the Signalling dock: a combo with
/// the six levels, which shows the level of every section when the signalling areas give them all the same one, and the
/// entry "Mixed" with a line that points to the areas when they do not. Choosing a level gives the network that level in one
/// undoable edit: it changes the level of the one network-wide area that covers every section, adds such an area when the
/// case has none, or else asks whether to replace every area by one. The dock edits the case; a line under the combo says so
/// when the selected scenario sets a level or a kind of safety margin of its own.
class NetworkSignallingPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the combo, disabled until a loaded document is set.
	explicit NetworkSignallingPanel(QWidget* parent = nullptr);

	/// Shows the level of the network, or Mixed. The combo is enabled when a scene with at least one section is loaded.
	void refresh() override;
	/// Does nothing: a choice in the combo is taken at once.
	void commitPendingEditors() override {}
	/// Shows the line about the selected scenario again. Call this when another scenario is selected.
	void updateScenarioNote();

	/// The combo of the levels 0 to 5, with the level as the data of each entry. While the areas give the sections different
	/// levels or leave some without one, it shows the entry Mixed, which has no data and cannot be chosen.
	QComboBox* systemCombo() const { return m_systemCombo; }
	/// The line under the combo, shown with Mixed, that says that the signalling areas set the system of each stretch.
	QLabel* mixedNote() const { return m_mixedNote; }
	/// The line that names the signalling level and the kind of safety margin that the selected scenario sets; hidden for a
	/// scenario that sets neither. The level is left out in a case without a signalling area, where it does nothing.
	QLabel* scenarioNote() const { return m_scenarioNote; }

protected:
	/// Shows the level again when another panel has changed the infrastructure, such as the signalling areas, and the line about
	/// the scenario when the scenarios have changed.
	void documentChanged(SceneDocument::ChangeKinds kinds) override;

private:
	/// Gives the network the level, as the class says. Shows the old value again when the user cancels the question or the
	/// document refuses the edit.
	void chooseLevel(int level);

	/// The combo of systemCombo().
	QComboBox* m_systemCombo = nullptr;
	/// The line of mixedNote().
	QLabel* m_mixedNote = nullptr;
	/// The line of scenarioNote().
	QLabel* m_scenarioNote = nullptr;
};

#endif // NETWORKSIGNALLINGPANEL_H
