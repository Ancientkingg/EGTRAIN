#include "tests/e2e/StopCells.h"

#include "editors/TimetableStops.h"
#include "editors/TimetableStopsPanel.h"

#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QModelIndex>
#include <QPushButton>
#include <QString>
#include <QTableWidget>
#include <QWidget>

namespace {

// The editor of the open cell, which is the current one; null when no cell is open.
QWidget* openEditor(const TimetableStopsPanel& panel) {
	return panel.table()->indexWidget(panel.table()->currentIndex());
}

} // namespace

QLineEdit* StopCells::open(TimetableStopsPanel& panel, int row, Column column) {
	QTableWidget* table = panel.table();
	QTableWidgetItem* cell = table->item(row, column);
	if (!cell)
		return nullptr;
	// In a table that is in view the cell opens when it becomes the current one.
	table->setCurrentItem(cell);
	if (!openEditor(panel))
		table->editItem(cell);
	QWidget* editor = openEditor(panel);
	auto* combo = qobject_cast<QComboBox*>(editor);
	if (!combo)
		return qobject_cast<QLineEdit*>(editor);
	combo->hidePopup();
	return combo->lineEdit();
}

bool StopCells::press(TimetableStopsPanel& panel, Qt::Key key) {
	const QModelIndex cell = panel.table()->currentIndex();
	QWidget* editor = openEditor(panel);
	if (!editor)
		return false;
	QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
	QApplication::sendEvent(editor, &event);
	return panel.table()->indexWidget(cell) != editor;
}

bool StopCells::enter(TimetableStopsPanel& panel, int row, Column column, const QString& text) {
	QLineEdit* field = open(panel, row, column);
	if (!field)
		return false;
	field->setText(text);
	return press(panel, Qt::Key_Return);
}

int StopCells::add(TimetableStopsPanel& panel, QPushButton& button, const SceneStop& stop) {
	const int rows = panel.table()->rowCount();
	button.click();
	if (panel.table()->rowCount() == rows)
		return -1;
	const int row = panel.table()->currentRow();
	const StopDraftFields fields = stopDraftFields(stop, false, 0);
	const bool entered = enter(panel, row, Station, QString::fromStdString(stop.stationId))
		// Only a station with several platforms leaves the edit in the platform cell.
		&& (panel.table()->currentColumn() != Platform || enter(panel, row, Platform, QString::fromStdString(stop.platformId)))
		&& enter(panel, row, Dwell, fields.dwellText) && enter(panel, row, Arrival, fields.arrivalText)
		&& enter(panel, row, Departure, fields.departureText);
	return entered ? row : -1;
}
