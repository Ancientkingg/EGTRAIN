#pragma once

#include <Qt>

class QLineEdit;
class QPushButton;
class QString;
class TimetableStopsPanel;
struct SceneStop;

/// Edits the stops of a timetable in the cells of its table with the keys of a user, for the scripted runs.
namespace StopCells {

/// The columns of the table.
enum Column { Station,
	Platform,
	Dwell,
	Arrival,
	Departure };

/// Opens a cell, without the list of its choices, and gives the field in which its value is typed; null when the cell does
/// not open.
QLineEdit* open(TimetableStopsPanel& panel, int row, Column column);
/// Presses a key in the open cell. True when that closed the cell.
bool press(TimetableStopsPanel& panel, Qt::Key key);
/// Opens a cell, replaces its text and presses Return. True when the stop took the value; the cell stays open otherwise.
bool enter(TimetableStopsPanel& panel, int row, Column column, const QString& text);
/// Clicks a button that opens the row of a new stop, chooses the station and the platform of `stop` in it, and enters the
/// dwell and the planned times of `stop` as elapsed seconds, which the table has to show. Gives the row, or -1 when no row
/// opens or a value is refused, whose cell then stays open.
int add(TimetableStopsPanel& panel, QPushButton& button, const SceneStop& stop);

} // namespace StopCells
