#ifndef TIMETABLESTOPSPANEL_H
#define TIMETABLESTOPSPANEL_H

#include "editors/SceneEditorPanel.h"
#include "editors/TimetableStops.h"

#include <QPersistentModelIndex>
#include <QString>
#include <QtGlobal>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QEvent;
class QLabel;
class QPushButton;
class QTableWidget;

/// The timetable of one service: its stops in order, with the station, the platform, the dwell and the planned times,
/// which are edited in their cells, and the buttons that add, remove and move stops. The service is the one whose id the
/// panel is given.
///
/// A click, Return, F2 or typing opens a cell, and so do Tab, Shift+Tab, Up and Down in an open one, after its value is
/// taken. Return takes the value too, Escape drops it, and a cell that loses the focus takes it if it can. The station and
/// the platform are chosen from what the route reaches there. A value enters the service as one undo step, and only when
/// validateStopDraft() finds no problem. Otherwise the line under the table says what is wrong; the cell stays open after a
/// key and shows the stored value again after a click elsewhere.
///
/// A new stop gets a row in the table and enters the service, with insertSceneStop(), once its station is chosen. A new
/// stop, and a stop with another station, for which the route reaches several platforms waits for one of them to be chosen.
/// Leaving that choice open keeps the service as it was.
///
/// The five columns fill the width of the table down to their minimum widths: the platform and the times take what their
/// header and a typical value need and the station takes the rest. A table narrower than that shortens the columns, and
/// long text is elided. The minimum dwell is in seconds, and the planned arrival and departure are seconds from the base
/// time, shown either as such or as clock times; a planned time can be absent. A stop with a problem on its route has the
/// colour of a warning or of an error, and the line under the table names the problem of the selected stop.
class TimetableStopsPanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the widgets, empty until a loaded document and a service are set.
	explicit TimetableStopsPanel(QWidget* parent = nullptr);
	/// Closes an open cell without taking its value.
	~TimetableStopsPanel() override;

	/// Shows the stops of the service with this id, or none when the id is empty or no service has it. An open cell first
	/// gives its value to the service that was shown.
	void setServiceId(const QString& serviceId);
	/// Lists the stops of the service again. The current row and column stay where they still exist, and an open cell keeps
	/// what is typed in it.
	void refresh() override;
	/// Closes the open cell and takes its value if it can, as leaving the cell does. A new row without a station is removed.
	void commitPendingEditors() override;

	/// Opens a row for a new stop at the last position where the route reaches a station, or says under the table that there
	/// is none.
	void addStop();
	/// Opens a row for a new stop after the selected one, or says under the table why the route has no station there.
	void insertStopAfterSelected();
	/// Removes the selected stop.
	void removeStop();
	/// Moves the selected stop one place earlier.
	void moveStopUp();
	/// Moves the selected stop one place later.
	void moveStopDown();

	/// The stops: station, stop platform, minimum dwell in seconds, planned arrival and planned departure.
	QTableWidget* table() const { return m_table; }
	/// The button of addStop().
	QPushButton* addButton() const { return m_addButton; }
	/// The button of insertStopAfterSelected().
	QPushButton* insertAfterButton() const { return m_insertAfterButton; }
	/// The button of removeStop().
	QPushButton* removeButton() const { return m_removeButton; }
	/// The button of moveStopUp().
	QPushButton* moveUpButton() const { return m_moveUpButton; }
	/// The button of moveStopDown().
	QPushButton* moveDownButton() const { return m_moveDownButton; }
	/// Whether the planned times are shown as elapsed seconds from the base time or as clock times.
	QComboBox* timeModeCombo() const { return m_timeModeCombo; }
	/// The base time that the planned times count from.
	QLabel* timeBaseLabel() const { return m_timeBaseLabel; }
	/// The message above the table when there is no service or it has no stops, hidden otherwise.
	QLabel* emptyStateLabel() const { return m_emptyLabel; }
	/// The line under the table: why the last value was not taken, until the next edit, or else what is wrong with the
	/// selected stop on its route. Hidden without a message.
	QLabel* statusLabel() const { return m_statusLabel; }

Q_SIGNALS:
	/// The table shows the stops again, so what depends on the timetable of the services is out of date.
	void timetableRefreshed();
	/// The text that is still being typed in the other panels has to be taken into the document now, because the row of a new
	/// stop is about to open. Otherwise that text is taken when the row takes the focus, and a change of the service that it
	/// makes closes the row.
	void commitPendingEditsRequested();

protected:
	/// Shows the new document, without the open cell and the message of the one before.
	void documentReplaced() override;
	/// Lists the stops again when the case settings or the infrastructure change.
	void documentChanged(SceneDocument::ChangeKinds kinds) override;

private:
	/// The delegate of the table, which passes the keys and the values of the open cell on to the panel.
	class CellDelegate;

	/// What became of the value of a cell.
	enum class Take {
		Refused,	   ///< It did not enter the service.
		Taken,		   ///< The stop has it.
		NeedsPlatform, ///< The stop has the station in the table only, until its platform is chosen.
		Added		   ///< The new stop is in the service.
	};

	/// A stop in the table that is not in the service like this: a new one, or one whose new station needs a platform.
	struct Draft {
		int row = 0;					///< Its row in the table.
		bool adding = false;			///< The stop is new, and its row is not one of the service.
		SceneStop stop;					///< The stop as far as it is chosen.
		QPersistentModelIndex returnTo; ///< The cell that is current again when a new stop is dropped.
	};

	// Fits the columns again when the table is resized or its font changes, and keeps a click with the cell that it opens.
	bool eventFilter(QObject* watched, QEvent* event) override;
	// The position of the shown service in the model, or -1.
	int serviceRow() const;
	// Whether the row is that of a new stop.
	bool isNewRow(int row) const { return m_draft && m_draft->adding && m_draft->row == row; }
	// The position in the service of the stop in a row, or of the new stop once it is in the service.
	std::size_t stopPosition(int row) const;
	// The stop that a row shows: the draft or a stop of the service.
	const SceneStop& shownStop(const SceneService& service, int row) const;
	// The visits of the route that the stop in a row can choose from. In `problem` why they are not known, as after a stop that has
	// no place itself, and for a new stop also why there are none.
	SceneRouteTraversal stopVisits(const SceneModel& model, const SceneService& service, int row, std::string& problem) const;
	// The stations or the platforms that a cell can choose from; none in the columns of text.
	std::vector<ChoiceCellDelegate::Choice> cellChoices(int row, int column) const;
	// Fills the cells of a row.
	void showStop(const SceneModel& model, const SceneService& service, int row);
	void updateActions();
	// Shows in the line under the table why the last value was refused, or else the problem of the selected stop.
	void updateStatus();
	// Gives the columns widths that add up to the width of the table, without a horizontal scroll bar.
	void fitColumns();
	// Calls `change`, which can move the cells of the table, once the click or the key that made it necessary is handled. A
	// click on another cell first takes the value of the open one, and only then the table looks up the clicked cell.
	void callAfterEvent(void (TimetableStopsPanel::*change)());

	// Makes a cell current without opening it.
	void selectCell(int row, int column);
	// Opens a cell. The open cell is closed without taking its value.
	void openCell(int row, int column);
	// Opens a station or a platform cell with its list, in which the first station or platform is marked.
	void openChoices(int row, int column);
	// Opens the row of a new stop at a position of the timetable.
	void beginStop(int row);
	// Takes the value of a cell: the id of a choice or a text. `offered` is false for a text that is none of the choices of
	// the cell.
	Take takeCell(int row, int column, const QString& value, bool offered);
	// Takes the value of a cell that is being left. A draft that is not complete then is dropped.
	void leaveCell(int row, int column, const QString& value, bool offered);
	// Closes the open cell without taking its value, and drops the draft.
	void cancelCell();
	void dropDraft();
	// Tells why a value was not taken, until the next edit; an empty message takes the last one away.
	void refuse(const QString& message);
	// Takes the last message away, because the table is about to show something else. The message about a value that the same
	// click or key made the panel refuse stays.
	void forgetRefusal();
	// Applies `apply` to the shown service as one undo step, shows the stops and tells the window. The current row stays, or
	// becomes `selectRow` when that is not negative. False when the document refuses the edit.
	bool editStops(const QString& label, const std::function<void(const SceneModel&, SceneService&)>& apply, int selectRow = -1);
	void moveStop(int offset, const QString& label);

	std::string m_serviceId;
	// Whether the planned times are shown as clock times rather than as elapsed seconds.
	bool m_clockMode = false;
	// The panel is making or telling an edit of its own.
	bool m_editing = false;
	std::optional<Draft> m_draft;
	// How the stop of each row resolves on the route.
	std::vector<SceneStopResolutionStatus> m_resolutions;
	// Why the last value was not taken; empty from the next edit on. The revision is the one of the document while the line
	// under the table tells it, and is unset until the click or the key that led to the refusal is over.
	QString m_refusal;
	std::optional<quint64> m_refusalRevision;
	// The cell of the last mouse press on the table, as long as it exists, and the time of that press in the milliseconds of
	// the events. A press on the open cell does not count.
	QPersistentModelIndex m_pressedCell;
	quint64 m_pressTime = 0;
	QComboBox* m_timeModeCombo = nullptr;
	QLabel* m_timeBaseLabel = nullptr;
	QLabel* m_emptyLabel = nullptr;
	QTableWidget* m_table = nullptr;
	CellDelegate* m_cellDelegate = nullptr;
	QLabel* m_statusLabel = nullptr;
	QPushButton* m_addButton = nullptr;
	QPushButton* m_insertAfterButton = nullptr;
	QPushButton* m_removeButton = nullptr;
	QPushButton* m_moveUpButton = nullptr;
	QPushButton* m_moveDownButton = nullptr;
};

#endif // TIMETABLESTOPSPANEL_H
