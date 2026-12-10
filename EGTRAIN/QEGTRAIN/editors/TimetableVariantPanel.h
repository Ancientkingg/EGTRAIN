#ifndef TIMETABLEVARIANTPANEL_H
#define TIMETABLEVARIANTPANEL_H

#include "editors/SceneEditorPanel.h"

#include <QString>

#include <functional>

class QPushButton;
class QTableWidget;
class QTableWidgetItem;

/// The timetable variants of the case, one row each: the id and the name, which the user edits in place, and the regular
/// services that the variant replaces. A variant holds the services that run instead of those, for example during a closure; a
/// service is put in a variant with the Timetable field of the Services tab. Renaming a variant rewrites the services in it, and
/// deleting one that a service is in is refused.
class TimetableVariantPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the widgets, empty until a loaded document is set.
	explicit TimetableVariantPanel(QWidget* parent = nullptr);

	/// Lists the variants again and keeps the selected row where it still exists.
	void refresh() override;
	/// Does nothing: the table takes the text of a cell when the user leaves it.
	void commitPendingEditors() override {}

	/// Appends a timetable variant with a new unique id that replaces every regular service, and selects it.
	void addVariant();
	/// Asks which regular services the selected timetable variant replaces; none checked replaces them all.
	void editVariantReplaces();
	/// Deletes the selected timetable variant and says in the status line that Undo restores it; refused while a service
	/// belongs to it.
	void deleteVariant();

	/// The timetable variants, one row each: the id and the name, which the user edits in place, and the services that the
	/// variant replaces.
	QTableWidget* variantTable() const { return m_variantTable; }
	/// The button of addVariant().
	QPushButton* addVariantButton() const { return m_addVariantButton; }
	/// The button of editVariantReplaces().
	QPushButton* variantReplacesButton() const { return m_variantReplacesButton; }
	/// The button of deleteVariant().
	QPushButton* deleteVariantButton() const { return m_deleteVariantButton; }

protected:
	/// Lists the variants again when the services change, also through another panel: a rename of a service shows in the
	/// services that a variant replaces.
	void documentChanged(SceneDocument::ChangeKinds kinds) override;

private:
	/// Edits the variants in the document under `undoLabel`. The panel shows the result itself, so it does not list them again
	/// meanwhile.
	bool editVariants(const QString& undoLabel, const std::function<void(SceneModel&)>& apply);
	/// Takes the id or the name of a timetable variant that the user has typed in its cell. An empty or used id is
	/// refused, and the cell shows the old id again.
	void commitVariantCell(QTableWidgetItem* item);
	/// The selected timetable variant, or -1.
	int selectedVariantRow() const;
	/// Enables the buttons that act on the selected timetable variant.
	void updateVariantButtons();

	bool m_updatingVariantTable = false;			///< True while the panel itself writes the cells of the variant table.
	bool m_editing = false;							///< True while the panel edits the document.
	QTableWidget* m_variantTable = nullptr;			///< The timetable variants.
	QPushButton* m_addVariantButton = nullptr;		///< Adds a timetable variant.
	QPushButton* m_variantReplacesButton = nullptr; ///< Chooses the services that the selected variant replaces.
	QPushButton* m_deleteVariantButton = nullptr;	///< Deletes the selected timetable variant.
};

#endif // TIMETABLEVARIANTPANEL_H
