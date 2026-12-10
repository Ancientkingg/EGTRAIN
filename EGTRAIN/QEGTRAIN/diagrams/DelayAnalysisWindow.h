#ifndef DELAYANALYSISWINDOW_H
#define DELAYANALYSISWINDOW_H

#include "diagrams/DelayAnalysis.h"
#include "diagrams/RunResults.h"
#include "diagrams/TransitionPhases.h"
#include "telemetry/TelemetryOperation.h"
#include "widgets/UserPrompts.h"

#include <QDialog>
#include <QString>

#include <optional>
#include <string>
#include <utility>
#include <vector>

class QBarSet;
class QChartView;
class QComboBox;
class QLabel;
class QPushButton;
class QTabWidget;
class QTableWidget;
class QValueAxis;
class ResultFigure;
class TrainFilterButton;

// The window of the delay analysis (diagrams/DelayAnalysis.h). It shows the delay of each call against the
// authored plan, a summary with counts and thresholds, a histogram of the delays in classes, the additional delay
// against a baseline run and, for a run with a timetable switch, its phases and figures over time (diagrams/TransitionPhases.h).
// A value that does not exist is shown as "-" and is counted next to the figures, never shown as 0.

/// The words of the window and of delay_analysis.csv for a status, such as "Not reached".
QString delayStatusText(TimetableValueStatus status);
/// The words of the window and of delay_analysis.csv for a delay class, such as "On time".
QString delayClassText(DelayClass delayClass);
/// The words of the window and of delay_analysis.csv for a change against the baseline, such as "Later".
QString delayChangeText(DelayChange change);
/// Why a baseline cannot be used, in a sentence. The diagnostic names the occurrence for the occurrence kinds.
QString delayDiagnosticText(const DelayDiagnostic& diagnostic);
/// The words of the window and of transition_phases.csv for a phase, such as "Transition in".
QString transitionPhaseText(TransitionPhase phase);

// The CSV text of each tab. Times and delays are in seconds and a value that does not exist is an empty field. Empty when
// the tab has no row.

/// The CSV text of the Calls tab: one record for each event.
std::string delayCallsCsv(const std::vector<DelayEvent>& events);
/// The CSV text of the Summary tab: one station record for each station and one network record. The share columns
/// come in pairs, the count and the percentage, for each threshold of the summary.
std::string delaySummaryCsv(const DelaySummary& summary, DelayEventKind kind);
/// The CSV text of the Punctuality tab: one record for each class, then one for each status without a delay with its
/// count of events. Empty when no event is available.
std::string delayHistogramCsv(const DelayHistogram& histogram, DelayEventKind kind);
/// The CSV text of the Against baseline tab: an occurrence record for each occurrence (the final arrival, the input
/// delay, the evidence and the secondary delay), a call record for each call and one total record. Empty when the
/// comparison is not compatible.
std::string delayBaselineCsv(const DelayBaselineComparison& comparison);
/// The CSV text of the Phases view of the Transition tab: one record for each phase of each switch, with its planned time span, the
/// recovery of its switch and its figures. Empty without a switch.
std::string transitionPhasesCsv(const std::vector<TransitionAnalysis>& analyses);
/// The CSV text of the Over time view of the Transition tab: one record for each bin, with its figures and the rolling punctuality.
/// Empty without a bin.
std::string delayOverTimeCsv(const std::vector<DelayOverTimeBin>& bins);

/// The result window. Not modal. It holds the runs as values, so it can outlive them. The tabs lie at the left and a
/// panel at the right holds the key figures of the selection, the filters and the export.
class DelayAnalysisWindow : public QDialog {
public:
	/// `baseline` is the baseline run when one is set. The Against baseline tab compares it with `scenario`.
	DelayAnalysisWindow(DelayRunSnapshot scenario, std::optional<DelayRunSnapshot> baseline, QWidget* parent = nullptr);
	/// Sets the function that gives the telemetry observation of an export; empty for none.
	void setTelemetryCapture(telemetry::CaptureOperation capture) { m_telemetryCapture = std::move(capture); }
	/// Sets the prompts of the export, which ask whether to replace a file and show what went wrong. Null restores the
	/// prompts of the window, which show every message.
	void setPrompts(UserPrompts* prompts) { m_prompts = prompts ? prompts : &m_ownPrompts; }
	/// Shows the Against baseline tab. The window opens on the Calls tab.
	void showBaselineTab();
	/// The file name that the export offers for the visible tab: delay_histogram.csv for Punctuality,
	/// delay_comparison.csv for Against baseline, transition_phases.csv or delay_over_time.csv for the visible view of Transition,
	/// else delay_analysis.csv.
	QString suggestedFileName() const;
	/// Writes the visible tab, for the occurrences, stations and events that are selected, and the provenance sidecar.
	/// The Against baseline tab, and the Transition tab when a baseline is set, write the provenance of both runs. False when the
	/// tab has no row or a write fails.
	bool exportCsvTo(const QString& path) const;

protected:
	/// Answers a tooltip request over the Punctuality chart with the tooltip of the bar under the pointer.
	bool eventFilter(QObject* watched, QEvent* event) override;

private:
	void refresh();
	void fillFigures();
	void fillCalls();
	void fillSummary();
	void fillHistogram();
	void fillBaseline();
	void addTransitionTab();
	void updateExport();
	std::string currentCsv() const;
	QString writeCsv(const QString& path, const std::string& content) const;
	void exportCsv();
	QString histogramToolTip(int index) const;

	DelayRunSnapshot m_scenario;
	std::optional<DelayRunSnapshot> m_baseline;
	std::vector<DelayEvent> m_events;
	DelayBaselineComparison m_comparison;
	int m_occurrenceCount = 0;
	int m_stationCount = 0;

	// What the tabs show for the selection.
	std::vector<DelayEvent> m_shownEvents;
	DelaySummary m_shownSummary;
	DelayHistogram m_shownHistogram;
	DelayEventKind m_shownKind = DelayEventKind::Arrival;
	DelayBaselineComparison m_shownBaseline;
	// The phases and bins of a run with a timetable switch, over the whole run.
	std::vector<TransitionAnalysis> m_transitions;
	std::vector<DelayOverTimeBin> m_overTime;

	TrainFilterButton* m_occurrences = nullptr;
	TrainFilterButton* m_stations = nullptr;
	QComboBox* m_kind = nullptr;
	QTabWidget* m_tabs = nullptr;
	QTableWidget* m_callsTable = nullptr;
	QTableWidget* m_summaryTable = nullptr;
	QLabel* m_histogramNote = nullptr;
	QLabel* m_histogramCounts = nullptr;
	QChartView* m_histogramView = nullptr;
	QBarSet* m_histogramBars = nullptr;
	int m_hoveredBar = -1; // the class of the bar under the pointer, or -1
	QValueAxis* m_histogramAxis = nullptr;
	QLabel* m_baselineNote = nullptr;
	QWidget* m_baselineResults = nullptr;
	QLabel* m_baselineTotals = nullptr;
	QTableWidget* m_baselineOccurrences = nullptr;
	QTableWidget* m_baselineCalls = nullptr;
	QTableWidget* m_baselineDiagnostics = nullptr;
	QTabWidget* m_transitionViews = nullptr; // Phases and Over time; null for a run without a timetable switch
	QPushButton* m_exportButton = nullptr;
	ResultFigure* m_sumFigure = nullptr;
	ResultFigure* m_meanFigure = nullptr;
	ResultFigure* m_earlyLateFigure = nullptr;
	telemetry::CaptureOperation m_telemetryCapture;
	UserPrompts m_ownPrompts;
	UserPrompts* m_prompts = &m_ownPrompts;
};

#endif // DELAYANALYSISWINDOW_H
