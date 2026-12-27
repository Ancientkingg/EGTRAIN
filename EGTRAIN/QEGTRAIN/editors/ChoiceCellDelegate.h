#ifndef CHOICECELLDELEGATE_H
#define CHOICECELLDELEGATE_H

#include <QPointer>
#include <QString>
#include <QStyledItemDelegate>
#include <QWidget>

#include <optional>
#include <vector>

class QComboBox;
class QKeyEvent;

/// The delegate of a table in which some cells refer to other entities, such as the track of a node or the station of a
/// stop. The editor of such a cell is a combo of the labels of the entities, in which the user can also type, and which
/// completes what is typed from any part of a label, ignoring case. Choosing an entity in its list ends the edit, as Return
/// does. The other cells get the editor of QStyledItemDelegate. The value that an editor starts with is the Qt::EditRole of
/// its cell: an id where there are choices. The delegate knows the editor that it has open on a cell. The widgets that a
/// panel puts in cells with setCellWidget() are not its editors.
class ChoiceCellDelegate : public QStyledItemDelegate {
public:
	/// An entity that a cell can refer to: the text that names it in a list, and the id that the cell takes.
	struct Choice {
		/// The text in the list, such as "B0.node.41 (B0)".
		QString label;
		/// The id that the cell takes when the entity is chosen.
		QString id;
	};

	using QStyledItemDelegate::QStyledItemDelegate;

	/// Makes the editor of a cell, named after the header of its column, and keeps it as the open editor.
	QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	/// A combo of choices shows the item of the id in the cell, or the id itself when it offers no item for it.
	void setEditorData(QWidget* editor, const QModelIndex& index) const override;
	/// A combo of choices is as wide as the label of the entity in the cell, as far as the table is; where the cell is
	/// narrower it covers the cells to its right. The view also places the widgets that a panel puts in cells through this
	/// function; they keep the size of their cell.
	void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	/// A combo of choices gives the cell its chosenId(), or else the text as it is typed.
	void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override;
	/// Forgets the open editor when the view lets it go, and destroys it as QStyledItemDelegate does.
	void destroyEditor(QWidget* editor, const QModelIndex& index) const override;

	/// The editor that is open on a cell, or null.
	QWidget* openEditor() const { return m_editor; }
	/// Takes the text of the open editor into its cell and closes the editor, as leaving it does: the view writes the text
	/// with setModelData(). Does nothing without an open editor.
	void commitOpenEditor();
	/// Whether a key moves from an open cell to another row: up, down or a page key without Alt or Ctrl.
	static bool isRowKey(const QKeyEvent& press);

protected:
	/// The entities that a cell can refer to, in the order of the list; none for a cell that takes any text.
	virtual std::vector<Choice> choices(const QModelIndex& index) const = 0;
	/// Called once the combo has handled a choice in its list, while the editor is still open and its list is closed. The
	/// default is commitOpenEditor().
	virtual void choiceMade() { commitOpenEditor(); }
	/// The id of the item that a combo of choices shows: the item chosen in it, or the one whose label or id is typed, also in
	/// another case. No value for any other text.
	static std::optional<QString> chosenId(const QComboBox& combo);
	/// Hides the lists of a combo of choices at once: all its items, and the ones that complete what is typed. The combo has
	/// the focus again then, which the table gets from it when the editor closes.
	static void closeLists(QComboBox& combo);
	/// Tab and Shift+Tab in an open list of the combo choose the marked item and then act as in the combo, and so does Return
	/// in the list of completions while no item is marked in it.
	bool eventFilter(QObject* watched, QEvent* event) override;

private:
	// The combo of the choices of a cell, with each id as the data of its label.
	QComboBox* choiceEditor(QWidget* parent, const std::vector<Choice>& offered) const;

	mutable QPointer<QWidget> m_editor;
};

#endif // CHOICECELLDELEGATE_H
