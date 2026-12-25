#ifndef RUNRESULTSDOCK_H
#define RUNRESULTSDOCK_H

#include "app/ResultViews.h"

#include <QObject>
#include <QString>
#include <array>

class QDockWidget;
class QLabel;
class QMainWindow;
class QPushButton;
class QTableWidget;
class RunController;
namespace telemetry {
class OperationObservation;
} // namespace telemetry

/// A result view as the Diagrams menu and the result view menu of the Run Results dock list it.
struct ResultViewEntry {
	const char* name;			 ///< The name of the view, one of ResultViewName.
	void (ResultViews::*open)(); ///< The slot of ResultViews that opens the view.
	bool asksForInput;			 ///< A dialog asks for more input first, so its menu entries end in an ellipsis.
	bool startsGroup;			 ///< A separator comes before the entry.
};

/// The result views in the order of both menus, in three groups: the timetable and the delays, the charts of each train,
/// and the train paths, the blocking times and the capacity.
inline constexpr std::array<ResultViewEntry, 13> kResultViewEntries{{
	{ResultViewName::kTimetable, &ResultViews::showTimetableTable, false, false},
	{ResultViewName::kTimetableGraph, &ResultViews::showTimetableGraph, true, false},
	{ResultViewName::kDelays, &ResultViews::showDelayDiagram, true, false},
	{ResultViewName::kDelayAnalysis, &ResultViews::showDelayAnalysis, false, false},
	{ResultViewName::kSpeedDistance, &ResultViews::showSpeedDistanceDiagram, false, true},
	{ResultViewName::kSpeedTime, &ResultViews::showSpeedTimeDiagram, false, false},
	{ResultViewName::kTimeDistance, &ResultViews::showTimeDistanceDiagram, false, false},
	{ResultViewName::kTractiveEffortDistance, &ResultViews::showTractiveEffortDistanceDiagram, false, false},
	{ResultViewName::kTrainSeparation, &ResultViews::showTrainSeparationDiagram, false, false},
	{ResultViewName::kTrainPaths, &ResultViews::displayTrainPathDiagrams, true, true},
	{ResultViewName::kBlockingTime, &ResultViews::showBlockingTimeDiagram, true, false},
	{ResultViewName::kCapacity, &ResultViews::showCapacityAnalysis, true, false},
	{ResultViewName::kCapacityByArea, &ResultViews::showAreaCapacity, true, false},
}};

/// The Run Results dock: the table of the completed run, the lines that say which run it is, the menu that opens the result
/// views, the exports of the table, and the delay baseline. It sits at the bottom of the window and stays hidden until a
/// run has results.
class RunResultsDock : public QObject {
	Q_OBJECT

public:
	/// What the dock asks of the window.
	class Host {
	public:
		virtual ~Host() = default;

		/// The telemetry record of the user action that is going on, which the exports report to.
		virtual telemetry::OperationObservation captureTelemetryOperation() const noexcept = 0;
		/// The summary adds the incident evidence and the number of destination terminations.
		virtual bool advancedDetailsEnabled() const = 0;
	};

	/// Builds the dock and adds it to the bottom of the window, hidden. The entries of its result view menu open the
	/// windows of views, and the exports of the table go through the prompts of views. The window owns the widgets; the
	/// dock does not own `runController`, `views` or `host`.
	RunResultsDock(QMainWindow* window, RunController* runController, ResultViews* views, Host& host);

	/// The dock widget, which the window owns.
	QDockWidget* dock() const { return m_dock; }
	/// The table of the results: one row per train, then the network total. Times are clock times and H:MM:SS, speeds
	/// km/h, performance percent and energy kWh.
	QTableWidget* table() const { return m_table; }
	/// The lines that say which run the table shows.
	QLabel* summaryLabel() const { return m_summaryLabel; }
	/// The warning note naming any train lock-ups detected during the run; hidden when there were none.
	QLabel* lockupsLabel() const { return m_lockupsLabel; }
	/// The lines that summarise the passengers of the run; hidden when the run had no passengers.
	QLabel* passengerSummaryLabel() const { return m_passengerSummaryLabel; }
	/// The totals of dwell time won and added by dwell control; hidden when dwell control was off.
	QLabel* dwellControlSummaryLabel() const { return m_dwellControlSummaryLabel; }
	/// The text about the delay baseline (RunController::DelayBaselineState::feedback).
	QLabel* delayFeedbackLabel() const { return m_delayFeedbackLabel; }
	/// The button that exports the passenger summary as CSV; hidden when the run had no passengers.
	QPushButton* exportPassengerCsvButton() const { return m_exportPassengerCsvButton; }
	/// The button that makes the completed run the delay baseline.
	QPushButton* setDelayBaselineButton() const { return m_setDelayBaselineButton; }
	/// The button that compares the completed run with the delay baseline.
	QPushButton* compareDelayButton() const { return m_compareDelayButton; }
	/// The button that compares the passengers of the completed run with the baseline; hidden when the run had no passengers.
	QPushButton* comparePassengersButton() const { return m_comparePassengersButton; }
	/// The dispatching measures that the completed run applied, one line each (appliedMeasureText), after a line with the connections
	/// held when the run had transfer connections; hidden without any.
	QLabel* measuresLabel() const { return m_measuresLabel; }
	/// The button that adds the measures taken by hand during the run to the scenario of the run.
	QPushButton* saveMeasuresButton() const { return m_saveMeasuresButton; }

	/// Writes the table and the summary of the completed run and shows the dock, a third of the window high when it opens at
	/// the bottom. Does nothing without trains in the results.
	void refresh();
	/// Writes the lines that say which run the table shows and its status, each entry on a line of its own.
	void refreshSummary();
	/// Empties the table and hides the dock, which takes the title and the summary of a run without results.
	void clear(const QString& summary, const QString& title);
	/// Enables the result views, and the delay baseline buttons as far as the baseline allows.
	void updateAvailability(bool resultsAvailable);
	/// A number of seconds as H:MM:SS. The hours do not wrap at a day.
	static QString durationText(long long seconds);

signals:
	/// The table of a completed run has been written and the dock is shown.
	void refreshed();
	/// The user asked to add the measures taken by hand during the run to its scenario.
	void saveMeasuresRequested();

private:
	QMainWindow* const m_window;
	RunController* const m_runController;
	Host& m_host;
	UserPrompts& m_prompts;
	QDockWidget* m_dock = nullptr;
	QTableWidget* m_table = nullptr;
	QLabel* m_summaryLabel = nullptr;
	/// The note above the table describing lock-ups of the completed run.
	QLabel* m_lockupsLabel = nullptr;
	QLabel* m_passengerSummaryLabel = nullptr;
	/// Network dwell totals for a completed run with dwell control.
	QLabel* m_dwellControlSummaryLabel = nullptr;
	QLabel* m_delayFeedbackLabel = nullptr;
	QPushButton* m_exportPassengerCsvButton = nullptr;
	QPushButton* m_setDelayBaselineButton = nullptr;
	QPushButton* m_compareDelayButton = nullptr;
	QPushButton* m_comparePassengersButton = nullptr;
	QLabel* m_measuresCaption = nullptr;
	QLabel* m_measuresLabel = nullptr;
	QPushButton* m_saveMeasuresButton = nullptr;
};

#endif // RUNRESULTSDOCK_H
