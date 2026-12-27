#include "editors/ChoiceCellDelegate.h"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QAbstractProxyModel>
#include <QComboBox>
#include <QCompleter>
#include <QEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QLineEdit>
#include <QSize>
#include <QStyle>
#include <QStyleOption>
#include <QWheelEvent>

#include <algorithm>

namespace {

// The editor of a cell that refers to other entities. It ignores the mouse wheel, so the wheel scrolls the table behind it,
// and the keys up and down without Alt or Ctrl, so they move to another row as from a text cell instead of choosing
// another entity.
class ReferenceComboBox : public QComboBox {
public:
	using QComboBox::QComboBox;

protected:
	void wheelEvent(QWheelEvent* event) override { event->ignore(); }
	void keyPressEvent(QKeyEvent* event) override {
		if (ChoiceCellDelegate::isRowKey(*event))
			event->ignore();
		else
			QComboBox::keyPressEvent(event);
	}
};

} // namespace

QWidget* ChoiceCellDelegate::createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const {
	const std::vector<Choice> offered = choices(index);
	m_editor = offered.empty() ? QStyledItemDelegate::createEditor(parent, option, index) : choiceEditor(parent, offered);
	if (m_editor)
		m_editor->setAccessibleName(index.model()->headerData(index.column(), Qt::Horizontal).toString().simplified());
	return m_editor;
}

QComboBox* ChoiceCellDelegate::choiceEditor(QWidget* parent, const std::vector<Choice>& offered) const {
	auto* combo = new ReferenceComboBox(parent);
	combo->setObjectName(QStringLiteral("choiceCellEditor"));
	combo->setEditable(true);
	combo->setInsertPolicy(QComboBox::NoInsert);
	const QFontMetrics metrics(combo->font());
	int widest = 0;
	for (const Choice& choice : offered) {
		combo->addItem(choice.label, choice.id);
		widest = std::max(widest, metrics.horizontalAdvance(choice.label));
	}
	QCompleter* completer = combo->completer();
	completer->setCompletionMode(QCompleter::PopupCompletion);
	completer->setFilterMode(Qt::MatchContains);
	completer->setCaseSensitivity(Qt::CaseInsensitive);
	auto* self = const_cast<ChoiceCellDelegate*>(this);
	// The lists show their labels in full, also under a narrow column.
	const int listWidth = widest + combo->style()->pixelMetric(QStyle::PM_ScrollBarExtent) + 4 * metrics.averageCharWidth();
	for (QAbstractItemView* list : {combo->view(), completer->popup()}) {
		list->setMinimumWidth(listWidth);
		list->installEventFilter(self);
	}
	// The edit ends after the combo has handled the choice. Its list can still be open then, with the focus in it.
	const auto endEdit = [self, editor = QPointer<QComboBox>(combo)] {
		if (!editor || editor != self->m_editor)
			return;
		closeLists(*editor);
		self->choiceMade();
	};
	QObject::connect(combo, &QComboBox::activated, self, endEdit, Qt::QueuedConnection);
	QObject::connect(completer, QOverload<const QModelIndex&>::of(&QCompleter::activated), self, endEdit, Qt::QueuedConnection);
	return combo;
}

void ChoiceCellDelegate::setEditorData(QWidget* editor, const QModelIndex& index) const {
	// The default editors of the text cells are line edits, so the only combo is one of choices.
	auto* combo = qobject_cast<QComboBox*>(editor);
	if (!combo) {
		QStyledItemDelegate::setEditorData(editor, index);
		return;
	}
	const QString id = index.data(Qt::EditRole).toString();
	combo->setCurrentIndex(combo->findData(id));
	if (combo->currentIndex() < 0)
		combo->setEditText(id);
	// All of the text is selected, with the cursor at its start, so that a narrow cell shows the id.
	const int length = static_cast<int>(combo->currentText().size());
	combo->lineEdit()->setSelection(length, -length);
}

void ChoiceCellDelegate::updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& index) const {
	QStyledItemDelegate::updateEditorGeometry(editor, option, index);
	auto* combo = editor == m_editor ? qobject_cast<QComboBox*>(editor) : nullptr;
	if (!combo)
		return;
	const QString id = index.data(Qt::EditRole).toString();
	const int item = combo->findData(id);
	const QString label = item < 0 ? id : combo->itemText(item);
	QStyleOptionComboBox box;
	box.initFrom(combo);
	box.editable = true;
	const QFontMetrics metrics(combo->font());
	const QSize text(metrics.horizontalAdvance(label) + metrics.averageCharWidth(), combo->height());
	const int width = combo->style()->sizeFromContents(QStyle::CT_ComboBox, &box, text, combo).width();
	// The arrow stays in the table where the label is wider than the table.
	const int available = combo->parentWidget()->width() - combo->x();
	combo->resize(std::max(combo->width(), std::min(width, available)), combo->height());
}

std::optional<QString> ChoiceCellDelegate::chosenId(const QComboBox& combo) {
	const QString text = combo.currentText().trimmed();
	// Two entities can have the same label, so the item that was chosen comes before the first one with its label.
	int item = combo.currentIndex();
	if (item < 0 || combo.itemText(item).trimmed() != text)
		item = combo.findText(text, Qt::MatchExactly | Qt::MatchCaseSensitive);
	if (item < 0)
		item = combo.findText(text, Qt::MatchFixedString);
	if (item < 0)
		item = combo.findData(text, Qt::UserRole, Qt::MatchFixedString);
	return item < 0 ? std::nullopt : std::optional<QString>(combo.itemData(item).toString());
}

void ChoiceCellDelegate::setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const {
	if (const auto* combo = qobject_cast<const QComboBox*>(editor))
		model->setData(index, chosenId(*combo).value_or(combo->currentText().trimmed()), Qt::EditRole);
	else
		QStyledItemDelegate::setModelData(editor, model, index);
}

void ChoiceCellDelegate::destroyEditor(QWidget* editor, const QModelIndex& index) const {
	if (editor == m_editor)
		m_editor = nullptr;
	QStyledItemDelegate::destroyEditor(editor, index);
}

void ChoiceCellDelegate::commitOpenEditor() {
	QWidget* editor = m_editor;
	if (!editor)
		return;
	emit commitData(editor);
	// A commit that fills the table again has closed the editor already.
	if (editor == m_editor)
		emit closeEditor(editor);
}

bool ChoiceCellDelegate::isRowKey(const QKeyEvent& press) {
	const int key = press.key();
	const bool rowKey = key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_PageUp || key == Qt::Key_PageDown;
	return rowKey && !(press.modifiers() & (Qt::AltModifier | Qt::ControlModifier));
}

void ChoiceCellDelegate::closeLists(QComboBox& combo) {
	combo.completer()->popup()->hide();
	// QComboBox::hidePopup() keeps the list open for a moment in the macOS style, which flashes the chosen item.
	combo.view()->window()->hide();
}

bool ChoiceCellDelegate::eventFilter(QObject* watched, QEvent* event) {
	const auto* list = qobject_cast<QAbstractItemView*>(watched);
	if (!list)
		return QStyledItemDelegate::eventFilter(watched, event);
	// A list keeps its other keys. It would pass Tab on to the window, which then moves the focus out of the table.
	auto* combo = qobject_cast<QComboBox*>(m_editor.data());
	if (!combo || event->type() != QEvent::KeyPress)
		return false;
	const int key = static_cast<QKeyEvent*>(event)->key();
	const QModelIndex marked = list->currentIndex();
	const bool leaves = key == Qt::Key_Tab || key == Qt::Key_Backtab;
	const bool takesText = (key == Qt::Key_Return || key == Qt::Key_Enter) && !marked.isValid();
	if (!leaves && !takesText)
		return false;
	if (marked.isValid()) {
		// The list of completions shows the matching items of the combo only.
		const auto* matches = qobject_cast<const QAbstractProxyModel*>(marked.model());
		combo->setCurrentIndex(matches ? matches->mapToSource(marked).row() : marked.row());
	}
	closeLists(*combo);
	return combo == m_editor ? eventFilter(combo, event) : true;
}
