#ifndef PASSENGERMONITORDOCK_H
#define PASSENGERMONITORDOCK_H

#include "simulation/PassengerMonitor.h"

#include <QObject>
#include <QString>
#include <string>
#include <vector>

class QCheckBox;
class QDockWidget;
class QLabel;
class QLineEdit;
class QMainWindow;
class QPushButton;
class QTabWidget;
class QTableWidget;
class QTreeWidget;
class QWidget;

/// The Passenger Monitor dock: one passenger at a time with its journey, where it is, its plan, its expected arrival and its
/// history, a list of pinned passengers to compare, and a search that lists passengers by ID, station or state. It is closed
/// until the user opens it, and works during a run, while it is paused and in the replay after it.
///
/// The dock reads nothing itself. The window gives it what it has of the passengers that it watches (watchedPassengers) with
/// setPassengers, from the snapshots of a run or from the completed run, and does the searches that it asks for
/// (searchRequested) and gives their results back with showSearchResult.
class PassengerMonitorDock : public QObject {
	Q_OBJECT

public:
	/// The most passengers that the dock watches at once: the one it shows and the pinned ones.
	static constexpr std::size_t kWatchLimit = 8;
	/// The most passengers that can be pinned, so that they and the passenger shown are at most kWatchLimit.
	static constexpr std::size_t kPinLimit = kWatchLimit - 1;

	/// Builds the dock and adds it to the right side of the window, hidden. The window owns the widgets.
	explicit PassengerMonitorDock(QMainWindow* window);

	/// The dock widget, which the window owns.
	QDockWidget* dock() const { return m_dock; }
	/// The ID of the passenger shown, or empty.
	const std::string& shownPassenger() const { return m_shown; }
	/// The pinned passengers, in the order in which they were pinned.
	const std::vector<std::string>& pinnedPassengers() const { return m_pinned; }
	/// The passengers that the dock needs: the one shown first, then the pinned ones; at most kWatchLimit, each once.
	std::vector<std::string> watchedPassengers() const;
	/// What the window last gave of the passenger shown, or null when it gave nothing of it.
	const MonitoredPassenger* shownData() const;
	/// True while Follow is on.
	bool following() const;

	/// Shows the passenger with this ID; with `reveal`, also opens the dock and brings it to the front.
	void showPassenger(const std::string& id, bool reveal);
	/// Pins the passenger, unless kPinLimit passengers are pinned already; returns whether it is pinned.
	bool pin(const std::string& id);
	/// Unpins the passenger.
	void unpin(const std::string& id);
	/// Shows what the window has of the watched passengers (in any order; one it has nothing of shows as waiting for data), and
	/// `status`, a line that says what the dock shows, such as "Run at 08:12:00".
	void setPassengers(const std::vector<MonitoredPassenger>& passengers, const QString& status);
	/// Opens the dock and asks for the passengers that the query lists, under the heading `title`, such as "Waiting at Guingamp".
	void listPassengers(const PassengerQuery& query, const QString& title);
	/// Shows what a search found, when it answers the latest request.
	void showSearchResult(const PassengerSearchResult& result);
	/// Sets the line of the search to say why it found nothing, such as "Start a run to find passengers".
	void showSearchUnavailable(const QString& reason);
	/// Forgets the passengers, the pins, the search and Follow, for a new case.
	void clear();
	/// Forgets what the run gave and found, the search results and Follow, for a new run or an edit of the case, and keeps
	/// the passenger shown and the pins, which the next run shows again.
	void forgetRun();
	/// Switches Follow off without asking the window, such as when the passenger leaves the canvas.
	void stopFollowing();

	/// The search field.
	QLineEdit* searchEdit() const { return m_searchEdit; }
	/// The passengers that the last search found.
	QTableWidget* matchesTable() const { return m_matches; }
	/// The line above the matches, which says what was found.
	QLabel* matchesLabel() const { return m_matchesLabel; }
	/// The pinned passengers.
	QTableWidget* pinnedTable() const { return m_pinnedTable; }
	/// The name of the passenger shown.
	QLabel* titleLabel() const { return m_title; }
	/// The origin, destination and activity of the journey.
	QLabel* journeyLabel() const { return m_journey; }
	/// Where the passenger is.
	QLabel* whereLabel() const { return m_where; }
	/// The train that the passenger waits for or rides.
	QLabel* trainLabel() const { return m_train; }
	/// When the passenger entered the network.
	QLabel* enteredLabel() const { return m_entered; }
	/// The expected arrival: planned, predicted and the difference.
	QLabel* arrivalLabel() const { return m_arrival; }
	/// The legs of the plan.
	QTableWidget* planTable() const { return m_plan; }
	/// The events of the passenger, newest last; a plan has its legs, and the legs before it, as child rows.
	QTreeWidget* historyTree() const { return m_history; }
	/// The line that says what the dock shows.
	QLabel* statusLabel() const { return m_status; }
	/// Pins or unpins the passenger shown.
	QPushButton* pinButton() const { return m_pinButton; }
	/// Keeps the passenger in view.
	QCheckBox* followCheck() const { return m_follow; }
	/// Exports the history of the passenger shown as CSV.
	QPushButton* exportButton() const { return m_exportButton; }

signals:
	/// The passengers that the dock watches changed: the window asks the run about them, or reads them from the completed run.
	void watchedChanged();
	/// The dock asks for a search. `request` numbers it, and showSearchResult takes only the result of the latest one.
	void searchRequested(const PassengerQuery& query, int request);
	/// Follow was switched on or off by the user.
	void followChanged(bool on);
	/// The user asked to export the history of the passenger shown.
	void exportRequested();

private:
	/// Asks for a search of the words in the search field.
	void search();
	/// Shows the passenger shown from what the window gave last.
	void refreshDetails();
	/// Fills the table of pinned passengers.
	void refreshPinned();
	/// Selects the row of the passenger shown in the found passengers, or none.
	void selectShownMatch();
	/// Enables Pin, Follow and Export CSV... for the passenger shown.
	void updateButtons();

	QDockWidget* m_dock = nullptr;		   ///< The dock, which the window owns.
	QLineEdit* m_searchEdit = nullptr;	   ///< The search field.
	QPushButton* m_findButton = nullptr;   ///< Find, which searches.
	QLabel* m_matchesLabel = nullptr;	   ///< What the last search found, in words.
	QTableWidget* m_matches = nullptr;	   ///< The passengers that the last search found.
	QLabel* m_pinnedHeading = nullptr;	   ///< The heading of the pinned passengers.
	QTableWidget* m_pinnedTable = nullptr; ///< The pinned passengers.
	QLabel* m_hint = nullptr;			   ///< How to choose a passenger, while none is shown.
	QWidget* m_details = nullptr;		   ///< The passenger shown, while one is.
	QLabel* m_title = nullptr;			   ///< The name of the passenger shown.
	QPushButton* m_pinButton = nullptr;	   ///< Pin or Unpin.
	QCheckBox* m_follow = nullptr;		   ///< Follow.
	QLabel* m_journey = nullptr;		   ///< The journey of the moment.
	QLabel* m_where = nullptr;			   ///< Where the passenger is.
	QLabel* m_train = nullptr;			   ///< The train that the passenger waits for or rides.
	QLabel* m_entered = nullptr;		   ///< When the passenger entered the network.
	QLabel* m_arrival = nullptr;		   ///< The expected arrival.
	QTabWidget* m_tabs = nullptr;		   ///< The tabs Plan and History.
	QTableWidget* m_plan = nullptr;		   ///< The legs of the plan.
	QTreeWidget* m_history = nullptr;	   ///< The events of the passenger.
	QLabel* m_status = nullptr;			   ///< What the dock shows, such as "Replay at 08:20:40".
	QPushButton* m_exportButton = nullptr; ///< Export CSV...

	std::string m_shown;					///< The ID of the passenger shown, or empty.
	std::vector<std::string> m_pinned;		///< The pinned passengers, in the order in which they were pinned.
	std::vector<MonitoredPassenger> m_data; ///< What the window gave last of the watched passengers.
	int m_request = 0;						///< The number of the latest search that the dock asked for.
	QString m_listTitle;					///< The heading of the latest search, such as "Waiting at Guingamp".
	/// What the table of pinned passengers shows, so that a frame that changed nothing in it leaves it as it is.
	QStringList m_pinnedShown;
	/// What the plan table shows, so that a frame that changed nothing in it leaves it as it is.
	QStringList m_planShown;
	/// What the history shows, so that a frame that changed nothing in it leaves it, and what the user opened in it, as it is.
	QStringList m_historyShown;
};

#endif // PASSENGERMONITORDOCK_H
