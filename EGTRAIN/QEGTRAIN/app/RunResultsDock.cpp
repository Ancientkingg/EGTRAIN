// RunController.h brings in SceneModel.h in the way that the member named signals needs, before the other Qt headers do.
#include "app/RunController.h"
#include "app/RunResultsDock.h"
#include "app/MainWindowSupport.h"
#include "app/ResultViews.h"
#include "diagrams/PassengerComparison.h"
#include "diagrams/ResultFrame.h"
#include "diagrams/ResultTable.h"
#include "diagrams/RunResults.h"
#include "editors/CountText.h"
#include "simulation/TrainLockup.h"
#include "util/TimeFormat.h"
#include "widgets/DialogLayout.h"
#include "widgets/EditorLayout.h"
#include "widgets/FlowLayout.h"
#include <QAction>
#include <QApplication>
#include <QColor>
#include <QDockWidget>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace {

// The height of the table with its header, the given number of rows and its horizontal scroll bar.
int tableHeight(const QTableWidget& table, int rows) {
	return table.horizontalHeader()->sizeHint().height() + rows * table.verticalHeader()->defaultSectionSize()
		+ table.horizontalScrollBar()->sizeHint().height() + 2 * table.frameWidth();
}

// A key figure of a run: the object name of its widget, the value, the caption below it and what its tooltip adds.
struct KeyFigure {
	const char* name;
	QString value;
	QString caption;
	QString toolTip;
};

// The heading of a section of the dock, in the style of the panel of a result window and in one line, with some space above it.
QLabel* dockHeading(const QString& title, QWidget* parent) {
	QLabel* heading = EditorLayout::sectionHeading(title, parent);
	heading->setProperty("resultSectionHeading", true);
	heading->setWordWrap(false);
	heading->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
	heading->setContentsMargins(0, 6, 0, 0);
	return heading;
}

// A widget with a heading above its key figures.
QWidget* keyFigureGroup(const QString& title, const std::vector<KeyFigure>& figures) {
	auto* group = new QWidget;
	auto* column = new QVBoxLayout(group);
	column->setContentsMargins(0, 0, 0, 0);
	column->setSpacing(4);
	QLabel* heading = dockHeading(title, group);
	heading->setObjectName("runResultsFigureGroup");
	column->addWidget(heading);
	auto* flow = new FlowLayout(24, 4);
	column->addLayout(flow);
	for (const KeyFigure& figure : figures) {
		auto* shown = new ResultFigure(figure.name, group);
		shown->setFigure(figure.value, figure.caption, figure.toolTip);
		flow->addWidget(shown);
	}
	return group;
}

// A length of time to read at a glance: "45 s", "17 min 27 s" or "1 h 5 min".
QString timeSpanText(double seconds) {
	const long long whole = std::llround(seconds);
	if (whole < 60)
		return QStringLiteral("%1 s").arg(whole);
	if (whole < 3600)
		return QStringLiteral("%1 min %2 s").arg(whole / 60).arg(whole % 60);
	const long long minutes = std::llround(seconds / 60);
	return QStringLiteral("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

// The time span of a delay with its sign, such as "+17 min 27 s"; a delay that rounds to 0 s has none.
QString delayText(double seconds) {
	const QString sign = seconds >= 0.5 ? QStringLiteral("+") : seconds <= -0.5 ? QStringLiteral("-")
																				: QString();
	return sign + timeSpanText(std::abs(seconds));
}

// The caption of a part of the journeys with its share of all of them. A share of 0% or 100% stands for none or all.
QString shareCaption(const QString& caption, int part, int whole) {
	if (part == 0)
		return caption;
	const int percent = qRound(100.0 * part / whole);
	const QString share = percent == 0	 ? QStringLiteral("under 1%")
		: percent == 100 && part < whole ? QStringLiteral("over 99%")
										 : QStringLiteral("%1%").arg(percent);
	return QStringLiteral("%1 (%2)").arg(caption, share);
}

// The key figures of the passengers of a run: how their journeys ended, the delay of the completed ones, and what a disruption or
// a full train did to them.
std::vector<QWidget*> passengerFigureGroups(const PassengerRunSummary& summary) {
	std::vector<KeyFigure> journeys{
		{"runResultsCompleted", QString::number(summary.completedJourneys),
			shareCaption(QStringLiteral("Completed"), summary.completedJourneys, summary.journeys),
			QStringLiteral("Journeys that reached their destination")},
		{"runResultsInProgress", QString::number(summary.inProgressJourneys),
			shareCaption(QStringLiteral("In progress"), summary.inProgressJourneys, summary.journeys),
			QStringLiteral("Journeys on their way or not started when the run ended")},
		{"runResultsNoRoute", QString::number(summary.noRouteJourneys),
			shareCaption(QStringLiteral("No route"), summary.noRouteJourneys, summary.journeys),
			QStringLiteral("Journeys whose passengers found no train to their destination and gave up")}};
	if (summary.noRouteJourneys > 0)
		journeys.push_back({"runResultsNoRouteWait", timeSpanText(summary.meanNoRouteWaitSeconds()),
			QStringLiteral("Mean wait before giving up"),
			QStringLiteral("How long the passengers without a route waited with no train before they gave up: %1 s on average, "
						   "%2 s in all")
				.arg(decimalText(summary.meanNoRouteWaitSeconds()), decimalText(summary.noRouteWaitSeconds))});

	const bool completed = summary.completedJourneys > 0;
	const std::vector<KeyFigure> delay{
		{"runResultsMeanDelay", completed ? delayText(summary.meanDelaySeconds) : QStringLiteral("-"), QStringLiteral("Mean delay"),
			completed ? QStringLiteral("Arrival against the first plan of the journey: %1 s on average, %2 s in all")
							.arg(signedDecimalText(summary.meanDelaySeconds), signedDecimalText(summary.totalDelaySeconds))
					  : QString()},
		{"runResultsHoursLost", decimalText(summary.passengerHoursLost, summary.passengerHoursLost < 10 ? 3 : 1) + QStringLiteral(" h"),
			QStringLiteral("Passenger-hours lost"),
			QStringLiteral("The late arrivals added up: %1 h. A journey that did not arrive adds nothing")
				.arg(decimalText(summary.passengerHoursLost, 3))}};

	const std::vector<KeyFigure> disruption{
		{"runResultsPlannedAgain", QString::number(summary.replannedJourneys), QStringLiteral("Planned again"),
			QStringLiteral("Journeys whose plan changed or failed, and journeys that had no train at first but found one later")},
		{"runResultsLeftBehind", QString::number(summary.refusedPassengers),
			summary.leftBehindEvents > 0
				? QStringLiteral("Left behind (%1)").arg(countText(summary.leftBehindEvents, QStringLiteral("time"), QStringLiteral("times")))
				: QStringLiteral("Left behind"),
			QStringLiteral("Passengers whom a full train or a shortened dwell left on the platform; the same passenger can be left "
						   "behind more than once")},
		{"runResultsMissedConnection", QString::number(summary.missedConnectionJourneys), QStringLiteral("Missed a connection"),
			QStringLiteral("Journeys that missed at least one connection between trains")}};

	return {keyFigureGroup(countText(summary.journeys, QStringLiteral("passenger journey"), QStringLiteral("passenger journeys")), journeys),
		keyFigureGroup(QStringLiteral("Delay of the completed journeys"), delay), keyFigureGroup(QStringLiteral("Disruption"), disruption)};
}

// The dwell time that dwell control won and added in a run.
QWidget* dwellControlFigureGroup(const RunResults& results) {
	const auto stops = [](int count) { return countText(count, QStringLiteral("stop"), QStringLiteral("stops")); };
	return keyFigureGroup(QStringLiteral("Dwell control"),
		{{"runResultsDwellWon", decimalText(results.totalDwellWonSeconds, 1) + QStringLiteral(" s"),
			 QStringLiteral("Won (%1)").arg(stops(results.totalDwellShortenedStops)), QStringLiteral("Dwell time that dwell control took away")},
			{"runResultsDwellAdded", decimalText(results.totalDwellAddedSeconds, 1) + QStringLiteral(" s"),
				QStringLiteral("Added (%1)").arg(stops(results.totalDwellExtendedStops)), QStringLiteral("Dwell time that dwell control added")}});
}

// The columns of the table, with those of dwell control and of the rolling stock connections only when asked for.
void setRunResultsTableColumns(QTableWidget* table, bool includeDwellControl, bool includeTurnaround) {
	QStringList headers = {"Train", "Operating code", "Performance (%)", "Maximum speed (km/h)", "Start time (hh:mm:ss)", "End time (hh:mm:ss)", "Travel time (h:mm:ss)",
		"Energy (kWh)", "Energy with regen (kWh)",
		"Substation (kWh)", "Substation with regen (kWh)", "Max load (passengers)", "Average load (passengers)"};
	if (includeDwellControl)
		headers << "Dwell won (s)" << "Dwell added (s)";
	if (includeTurnaround)
		headers << "Formed from" << "Turnaround delay (s)";
	table->setColumnCount(headers.size());
	table->setHorizontalHeaderLabels(headers);
	table->horizontalHeaderItem(11)->setToolTip("Most passengers on board during the run");
	table->horizontalHeaderItem(12)->setToolTip("Passengers on board, averaged over the time the train was in the simulation");
	// The energy headers are short; the tooltip of each gives the full name.
	const QStringList energyNames{"Energy consumed (kWh)", "Energy consumed with regenerative braking (kWh)", "Substation request (kWh)",
		"Substation request with regenerative braking (kWh)"};
	for (int index = 0; index < energyNames.size(); ++index)
		table->horizontalHeaderItem(7 + index)->setToolTip(energyNames[index]);
	if (includeDwellControl) {
		table->horizontalHeaderItem(13)->setToolTip("Total dwell time shortened by dwell control across the train's stops");
		table->horizontalHeaderItem(14)->setToolTip("Total dwell time added by dwell control across the train's stops");
	}
	if (includeTurnaround) {
		const int column = includeDwellControl ? 15 : 13;
		table->horizontalHeaderItem(column)->setToolTip("The train that the train of this service continued from");
		table->horizontalHeaderItem(column + 1)->setToolTip("How late the train left its first stop because of the turnaround after "
															"the arrival of the train it continued from");
	}
}

} // namespace

RunResultsDock::RunResultsDock(QMainWindow* window, RunController* runController, ResultViews* views, Host& host)
	: m_window(window), m_runController(runController), m_host(host), m_prompts(views->prompts()) {
	m_dock = new QDockWidget("Run Results", m_window);
	m_dock->setObjectName("runResultsDock");
	m_dock->setAllowedAreas(Qt::AllDockWidgetAreas);
	m_table = new QTableWidget(m_dock);
	m_table->setObjectName("runResultsTable");
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	setRunResultsTableColumns(m_table, false, false);
	m_table->setAlternatingRowColors(true);
	m_table->horizontalHeader()->setStretchLastSection(true);
	// Tab leaves the table for the buttons after it; the arrow keys move between the cells.
	m_table->setTabKeyNavigation(false);

	QWidget* container = new QWidget(m_dock);
	QVBoxLayout* containerLayout = new QVBoxLayout(container);
	containerLayout->setContentsMargins(8, 4, 8, 8);
	m_summaryLabel = EditorLayout::wrappedLabel(QString(), container);
	m_summaryLabel->setObjectName("runResultsContextLabel");
	containerLayout->addWidget(m_summaryLabel);
	// The rows of buttons wrap in a narrow dock, so that no button is cut off.
	auto* resultViews = new FlowLayout(6, 6);
	auto* diagramsButton = new QToolButton(container);
	diagramsButton->setText("Open result view...");
	diagramsButton->setObjectName("runResultsViewsButton");
	diagramsButton->setPopupMode(QToolButton::InstantPopup);
	// The text size of the push buttons beside it; macOS gives a tool button a smaller font.
	diagramsButton->setFont(QApplication::font());
	QMenu* resultMenu = new QMenu(diagramsButton);
	diagramsButton->setMenu(resultMenu);
	for (const ResultViewEntry& view : kResultViewEntries) {
		if (view.startsGroup)
			resultMenu->addSeparator();
		QAction* action = resultMenu->addAction(view.asksForInput ? QString(view.name) + "..." : QString(view.name));
		action->setObjectName(QString("resultView_%1").arg(view.name).remove(' '));
		QObject::connect(action, &QAction::triggered, views, view.open);
	}
	resultViews->addWidget(diagramsButton);
	QPushButton* exportCsvBtn = new QPushButton("Export CSV...", container);
	exportCsvBtn->setObjectName("resultView_ExportCSV");
	exportCsvBtn->setToolTip("Write travel time, energy and passenger load per train to a CSV file");
	QObject::connect(exportCsvBtn, &QPushButton::clicked, m_dock, [this]() {
		const auto operation = m_host.captureTelemetryOperation();
		const std::shared_ptr<const CompletedRunData> run = m_runController->completedRun();
		saveCsvInteractive(
			m_window, m_prompts, "run_summary.csv", operation,
			[run] { return run ? buildRunSummaryCsv(run->results, run->settings.dwellControl) : std::string(); },
			[run](const QString& path, const std::string& bytes) {
				return QString::fromStdString(
					writeRunArtifactWithProvenance(path.toStdString(), "csv", bytes, run ? run->provenance : RunProvenance()));
			});
	});
	QPushButton* exportPngBtn = new QPushButton("Export PNG...", container);
	exportPngBtn->setObjectName("resultView_ExportPNG");
	exportPngBtn->setToolTip("Save the table as an image");
	QObject::connect(exportPngBtn, &QPushButton::clicked, m_dock, [this]() {
		// The image and the provenance are those of the run that the table shows once the save dialog has closed.
		const auto png = [this] { return pngBytes(fullTableImage(*m_table)); };
		const auto write = [this](const QString& path, const char* suffix, const std::string& bytes) {
			const std::shared_ptr<const CompletedRunData> run = m_runController->completedRun();
			return QString::fromStdString(
				writeRunArtifactWithProvenance(path.toStdString(), suffix, bytes, run ? run->provenance : RunProvenance()));
		};
		saveExportInteractive(m_window, m_prompts, telemetry::ExportKind::Png, "Export Table", "run_summary.png",
			m_host.captureTelemetryOperation(), png, write);
	});
	resultViews->addWidget(exportCsvBtn);
	resultViews->addWidget(exportPngBtn);
	m_exportPassengerCsvButton = new QPushButton("Export passenger CSV...", container);
	m_exportPassengerCsvButton->setObjectName("exportPassengerCsvButton");
	m_exportPassengerCsvButton->setToolTip("Write the passenger summary and the figures of each origin-destination pair to a CSV file");
	m_exportPassengerCsvButton->hide();
	QObject::connect(m_exportPassengerCsvButton, &QPushButton::clicked, m_dock, [this]() {
		const auto operation = m_host.captureTelemetryOperation();
		const std::shared_ptr<const CompletedRunData> run = m_runController->completedRun();
		saveCsvInteractive(
			m_window, m_prompts, "passenger_summary.csv", operation,
			[run] {
				return run && run->settings.hasPassengers ? passengerSummaryCsv(run->passengerSummary, run->originDestinations) : std::string();
			},
			[run](const QString& path, const std::string& bytes) {
				return QString::fromStdString(
					writeRunArtifactWithProvenance(path.toStdString(), "csv", bytes, run ? run->provenance : RunProvenance()));
			});
	});
	resultViews->addWidget(m_exportPassengerCsvButton);
	containerLayout->addLayout(resultViews);
	m_lockupsLabel = EditorLayout::wrappedLabel(QString(), container);
	m_lockupsLabel->setObjectName("runResultsLockupsLabel");
	m_lockupsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_lockupsLabel->hide();
	containerLayout->addWidget(m_lockupsLabel);
	// The table takes the height that the other lines and buttons leave, at least its header and one row. A lower dock scrolls
	// its whole content, so the dock leaves the canvas its room; the delay comparison below the table keeps the table in view.
	// As a height-for-width item without a layout the table asks for its minimum height next to the wrapped labels, so the
	// scrolled content has room for both.
	QSizePolicy tablePolicy = m_table->sizePolicy();
	tablePolicy.setHeightForWidth(true);
	m_table->setSizePolicy(tablePolicy);
	m_table->setMinimumHeight(tableHeight(*m_table, 1));
	containerLayout->addWidget(m_table, 1);
	// Tab reaches the buttons above the table before the table.
	QWidget::setTabOrder(exportPngBtn, m_exportPassengerCsvButton);
	QWidget::setTabOrder(m_exportPassengerCsvButton, m_table);
	m_figures = new QWidget(container);
	m_figures->setObjectName("runResultsFigures");
	new FlowLayout(40, 6, m_figures);
	m_figures->hide();
	containerLayout->addWidget(m_figures);
	auto* delayRow = new FlowLayout(6, 6);
	QLabel* delayCaption = dockHeading("Delay comparison", container);
	delayCaption->setObjectName("delayComparisonCaption");
	containerLayout->addWidget(delayCaption);
	m_delayFeedbackLabel = EditorLayout::wrappedLabel(QString(), container);
	m_delayFeedbackLabel->setObjectName("delayFeedbackLabel");
	containerLayout->addWidget(m_delayFeedbackLabel);
	m_setDelayBaselineButton = new QPushButton("Set delay baseline", container);
	m_setDelayBaselineButton->setObjectName("setDelayBaselineButton");
	m_setDelayBaselineButton->setToolTip("Use this run as the delay baseline");
	QObject::connect(m_setDelayBaselineButton, &QPushButton::clicked, m_runController, &RunController::setDelayBaseline);
	delayRow->addWidget(m_setDelayBaselineButton);
	m_compareDelayButton = new QPushButton("Compare delays", container);
	m_compareDelayButton->setObjectName("compareDelayButton");
	m_compareDelayButton->setToolTip("Compare this run with the delay baseline");
	QObject::connect(m_compareDelayButton, &QPushButton::clicked, views, &ResultViews::showDelayComparison);
	delayRow->addWidget(m_compareDelayButton);
	m_comparePassengersButton = new QPushButton("Compare passengers", container);
	m_comparePassengersButton->setObjectName("comparePassengersButton");
	m_comparePassengersButton->setToolTip("Compare the passengers of this run with the baseline");
	m_comparePassengersButton->hide();
	QObject::connect(m_comparePassengersButton, &QPushButton::clicked, views, &ResultViews::showPassengerComparison);
	delayRow->addWidget(m_comparePassengersButton);
	containerLayout->addLayout(delayRow);
	m_measuresCaption = dockHeading("Measures", container);
	m_measuresCaption->setObjectName("measuresCaption");
	containerLayout->addWidget(m_measuresCaption);
	m_measuresLabel = EditorLayout::wrappedLabel(QString(), container);
	m_measuresLabel->setObjectName("measuresLabel");
	m_measuresLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	containerLayout->addWidget(m_measuresLabel);
	QHBoxLayout* measuresRow = new QHBoxLayout();
	m_saveMeasuresButton = new QPushButton("Save measures to scenario", container);
	m_saveMeasuresButton->setObjectName("saveMeasuresButton");
	QObject::connect(m_saveMeasuresButton, &QPushButton::clicked, this, &RunResultsDock::saveMeasuresRequested);
	measuresRow->addWidget(m_saveMeasuresButton);
	measuresRow->addStretch();
	containerLayout->addLayout(measuresRow);
	m_measuresCaption->hide();
	m_measuresLabel->hide();
	m_saveMeasuresButton->hide();
	auto* scroll = new EditorLayout::VerticalScrollArea(m_dock);
	scroll->setFocusPolicy(Qt::NoFocus);
	scroll->setWidget(container);
	m_dock->setWidget(scroll);
	m_window->addDockWidget(Qt::BottomDockWidgetArea, m_dock);
	m_dock->hide();
}

void RunResultsDock::refresh() {
	if (!m_runController->completedRun() || m_runController->completedRun()->results.trains.empty())
		return;
	const std::shared_ptr<const CompletedRunData> run = m_runController->completedRun();
	refreshSummary();
	m_dock->setWindowTitle(QStringLiteral("Run Results"));

	const RunResults& results = run->results;
	const bool showDwellControl = run->settings.dwellControl;
	const bool showTurnaround = hasFormedTrains(results);
	const int turnaroundColumn = showDwellControl ? 15 : 13;
	setRunResultsTableColumns(m_table, showDwellControl, showTurnaround);
	m_table->clearContents();
	m_table->setRowCount(static_cast<int>(results.trains.size()) + 1);

	// Start and end as clock times, travel time as a duration, energy with one
	// decimal; a dash marks values the run did not produce.
	const auto clockText = [&run](const RunResultValue& value) {
		return value.available
			? QString::fromStdString(formatSimTime(static_cast<long long>(value.value), run->settings.startOffsetSeconds))
			: QStringLiteral("-");
	};
	const auto runDurationText = [](const RunResultValue& value) {
		return value.available ? durationText(static_cast<long long>(value.value)) : QStringLiteral("-");
	};
	const auto energyText = [](const RunResultValue& value) {
		return value.available ? QString::number(value.value, 'f', 1) : QStringLiteral("-");
	};
	const auto loadText = [](const RunResultValue& value, int decimals) {
		return value.available ? QString::number(value.value, 'f', decimals) : QStringLiteral("-");
	};
	for (int row = 0; row < static_cast<int>(results.trains.size()); ++row) {
		const TrainRunResult& result = results.trains[static_cast<std::size_t>(row)];
		auto* trainItem = new QTableWidgetItem(result.lockedUp
				? QStringLiteral("%1 (locked up)").arg(QString::fromStdString(result.trainId))
				: QString::fromStdString(result.trainId));
		if (result.lockedUp) {
			trainItem->setToolTip(QStringLiteral("This train was part of a lock-up during the run."));
			trainItem->setBackground(QColor(QStringLiteral("#f5eadc")));
			trainItem->setForeground(QColor(QStringLiteral("#74451c")));
		}
		m_table->setItem(row, 0, trainItem);
		m_table->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(result.operatingCode)));
		m_table->setItem(row, 2,
			new QTableWidgetItem(QString::number(result.performancePercent, 'f', 1)));
		m_table->setItem(row, 3,
			new QTableWidgetItem(QString::number(result.appliedMaximumSpeedKmh, 'f', 1)));
		m_table->setItem(row, 4, new QTableWidgetItem(clockText(result.startSeconds)));
		m_table->setItem(row, 5, new QTableWidgetItem(clockText(result.endSeconds)));
		m_table->setItem(row, 6, new QTableWidgetItem(runDurationText(result.travelSeconds)));
		m_table->setItem(row, 7, new QTableWidgetItem(energyText(result.energyConsumedKWh)));
		m_table->setItem(row, 8, new QTableWidgetItem(energyText(result.energyWithRegenKWh)));
		m_table->setItem(row, 9, new QTableWidgetItem(energyText(result.substationKWh)));
		m_table->setItem(row, 10, new QTableWidgetItem(energyText(result.substationWithRegenKWh)));
		m_table->setItem(row, 11, new QTableWidgetItem(loadText(result.peakOnBoardPassengers, 0)));
		m_table->setItem(row, 12, new QTableWidgetItem(loadText(result.averageOnBoardPassengers, 1)));
		if (showDwellControl) {
			m_table->setItem(row, 13, new QTableWidgetItem(decimalText(result.dwellWonSeconds, 1)));
			m_table->setItem(row, 14, new QTableWidgetItem(decimalText(result.dwellAddedSeconds, 1)));
		}
		if (showTurnaround) {
			m_table->setItem(row, turnaroundColumn, new QTableWidgetItem(QString::fromStdString(result.formedFromTrainId)));
			const bool formed = !result.formedFromTrainId.empty();
			m_table->setItem(row, turnaroundColumn + 1, new QTableWidgetItem(formed ? decimalText(result.turnaroundDelaySeconds, 1) : QString()));
		}
	}

	const int totalRow = static_cast<int>(results.trains.size());
	m_table->setItem(totalRow, 0, new QTableWidgetItem(QStringLiteral("Network total")));
	m_table->setItem(totalRow, 1, new QTableWidgetItem(QStringLiteral("-")));
	m_table->setItem(totalRow, 2, new QTableWidgetItem(QStringLiteral("-")));
	m_table->setItem(totalRow, 3, new QTableWidgetItem(QStringLiteral("-")));
	m_table->setItem(totalRow, 4, new QTableWidgetItem(clockText(results.networkStartSeconds)));
	m_table->setItem(totalRow, 5, new QTableWidgetItem(clockText(results.networkEndSeconds)));
	m_table->setItem(totalRow, 6, new QTableWidgetItem(runDurationText(results.networkTravelSeconds)));
	m_table->setItem(totalRow, 7, new QTableWidgetItem(energyText(results.energyConsumedKWh)));
	m_table->setItem(totalRow, 8, new QTableWidgetItem(energyText(results.energyWithRegenKWh)));
	m_table->setItem(totalRow, 9, new QTableWidgetItem(energyText(results.substationKWh)));
	m_table->setItem(totalRow, 10, new QTableWidgetItem(energyText(results.substationWithRegenKWh)));
	m_table->setItem(totalRow, 11, new QTableWidgetItem(QStringLiteral("-")));
	m_table->setItem(totalRow, 12, new QTableWidgetItem(QStringLiteral("-")));
	if (showDwellControl) {
		m_table->setItem(totalRow, 13, new QTableWidgetItem(decimalText(results.totalDwellWonSeconds, 1)));
		m_table->setItem(totalRow, 14, new QTableWidgetItem(decimalText(results.totalDwellAddedSeconds, 1)));
	}
	if (showTurnaround) {
		m_table->setItem(totalRow, turnaroundColumn, new QTableWidgetItem(QStringLiteral("-")));
		m_table->setItem(totalRow, turnaroundColumn + 1, new QTableWidgetItem(QStringLiteral("-")));
	}
	// Names stay left-aligned; numbers and times are right-aligned, as in every table of results.
	for (int row = 0; row <= totalRow; ++row)
		for (int column = 2; column < m_table->columnCount(); ++column)
			if (!showTurnaround || column != turnaroundColumn)
				m_table->item(row, column)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
	m_table->resizeColumnsToContents();
	const bool openingResults = !m_dock->isVisible();
	m_dock->show();
	m_dock->raise();
	if (openingResults && !m_dock->isFloating() && m_window->dockWidgetArea(m_dock) == Qt::BottomDockWidgetArea) {
		m_window->resizeDocks({m_dock}, {m_window->height() / 3}, Qt::Vertical);
		// Higher than a third when the table would show fewer than its header and three rows, but at most half of the height
		// that the dock shares with the network view above it, so that a small window keeps a usable canvas.
		m_window->layout()->activate();
		const auto* scroll = static_cast<const QScrollArea*>(m_dock->widget());
		const int besideTable = m_dock->height() - scroll->viewport()->height() + scroll->widget()->height() - m_table->height();
		const auto* central = m_window->centralWidget();
		const auto* canvas = central ? central->findChild<QGraphicsView*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
		if (canvas) {
			const int half = (m_dock->height() + canvas->height()) / 2;
			m_window->resizeDocks({m_dock}, {std::min(std::max(m_dock->height(), besideTable + tableHeight(*m_table, 3)), half)}, Qt::Vertical);
		}
	}
	emit refreshed();
}

void RunResultsDock::refreshSummary() {
	if (!m_runController->completedRun() || m_runController->completedRun()->results.trains.empty())
		return;
	int destinationTerminationCount = 0;
	for (const TrainRunResult& result : m_runController->completedRun()->results.trains) {
		if (result.destinationTerminated)
			++destinationTerminationCount;
	}
	QString summary = QString("Run: %1\nOccurrences: %2\nStatus: Completed")
						  .arg(completedRunContext(m_runController->completedRun()->provenance),
							  QString::fromStdString(runOccurrencesText(m_runController->lastRunSelectedOccurrences(),
								  m_runController->lastRunTotalOccurrences(), m_runController->lastRunSelectedInPeriodOccurrences())));
	if (m_host.advancedDetailsEnabled()) {
		summary += QString("\n%1\nDestination terminations: %2")
					   .arg(QString::fromStdString(directIncidentEvidenceText(m_runController->completedRun()->results)))
					   .arg(destinationTerminationCount);
	}
	if (const auto& baseline = m_runController->delayBaseline())
		summary += QString("\nDelay baseline: %1").arg(completedRunContext(baseline->provenance));
	m_summaryLabel->setText(summary);
	const CompletedRunData& completed = *m_runController->completedRun();
	if (!completed.results.lockups.empty()) {
		QStringList lockupLines;
		lockupLines.reserve(static_cast<qsizetype>(completed.results.lockups.size()));
		for (const TrainLockup& lockup : completed.results.lockups)
			lockupLines << QString::fromStdString(formatLockupNotice(lockup, completed.settings.startOffsetSeconds));
		DialogLayout::setStatus(m_lockupsLabel, DialogLayout::Severity::Warning, lockupLines.join('\n'));
	} else {
		DialogLayout::setStatus(m_lockupsLabel, DialogLayout::Severity::Neutral, QString());
	}
	clearFigures();
	if (completed.settings.hasPassengers)
		for (QWidget* group : passengerFigureGroups(completed.passengerSummary))
			m_figures->layout()->addWidget(group);
	if (completed.settings.dwellControl)
		m_figures->layout()->addWidget(dwellControlFigureGroup(completed.results));
	m_figures->setVisible(completed.settings.hasPassengers || completed.settings.dwellControl);

	QStringList measures;
	if (completed.settings.transferConnections) {
		QString held = QStringLiteral("Connections held: %1").arg(completed.connectionsHeld);
		if (completed.settings.hasPassengers)
			held += QStringLiteral(", made by %1 transferring %2")
						.arg(completed.connectionHoldPassengers)
						.arg(completed.connectionHoldPassengers == 1 ? QStringLiteral("passenger") : QStringLiteral("passengers"));
		measures << held;
	}
	for (const std::string& line : completed.measureLines)
		measures << QString::fromStdString(line);
	m_measuresLabel->setText(measures.join('\n'));
	m_measuresCaption->setVisible(!measures.isEmpty());
	m_measuresLabel->setVisible(!measures.isEmpty());
	m_saveMeasuresButton->setVisible(completed.byHandMeasures != nullptr);
}

QString RunResultsDock::durationText(long long seconds) {
	return QString::fromStdString(formatDurationSeconds(seconds));
}

void RunResultsDock::clearFigures() {
	qDeleteAll(m_figures->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly));
}

void RunResultsDock::clear(const QString& summary, const QString& title) {
	m_table->setRowCount(0);
	m_summaryLabel->setText(summary);
	DialogLayout::setStatus(m_lockupsLabel, DialogLayout::Severity::Neutral, QString());
	clearFigures();
	m_figures->hide();
	m_exportPassengerCsvButton->hide();
	m_comparePassengersButton->hide();
	m_dock->setWindowTitle(title);
	m_dock->hide();
}

void RunResultsDock::updateAvailability(bool resultsAvailable) {
	if (auto* viewsButton = m_dock->findChild<QToolButton*>("runResultsViewsButton"))
		viewsButton->setEnabled(resultsAvailable);
	for (QPushButton* button : m_dock->findChildren<QPushButton*>()) {
		if (button->objectName().startsWith("resultView_"))
			button->setEnabled(resultsAvailable);
	}
	for (QAction* action : m_dock->findChildren<QAction*>())
		if (action->objectName().startsWith("resultView_"))
			action->setEnabled(resultsAvailable);
	const RunController::DelayBaselineState delay = m_runController->delayBaselineState(resultsAvailable);
	m_setDelayBaselineButton->setEnabled(delay.canSet);
	m_setDelayBaselineButton->setToolTip(delay.canSet
			? QStringLiteral("Use this run as the delay baseline")
			: QStringLiteral("Needs a completed run without incidents, entrance delays or measures"));
	m_compareDelayButton->setEnabled(delay.canCompare);
	m_saveMeasuresButton->setEnabled(resultsAvailable);
	m_saveMeasuresButton->setToolTip(resultsAvailable
			? QStringLiteral("Add the measures taken by hand to the scenario of this run, so that running it again repeats them")
			: QStringLiteral("Needs the results of a completed run"));
	m_compareDelayButton->setToolTip(delay.canCompare
			? QStringLiteral("Compare this run with the delay baseline")
			: QStringLiteral("Needs a baseline and a run with incidents, entrance delays, measures, a timetable switch or another signalling "
							 "level or safety margin"));
	const bool currentHasPassengers = resultsAvailable && m_runController->completedRun()
		&& m_runController->completedRun()->settings.hasPassengers;
	const bool baselineSet = m_runController->delayBaseline().has_value();
	const bool baselineHasPassengers = baselineSet && m_runController->delayBaseline()->hasPassengers;
	m_exportPassengerCsvButton->setVisible(currentHasPassengers);
	m_exportPassengerCsvButton->setEnabled(currentHasPassengers);
	m_comparePassengersButton->setVisible(currentHasPassengers);
	m_comparePassengersButton->setEnabled(delay.canComparePassengers);
	m_comparePassengersButton->setToolTip(delay.canComparePassengers
			? QStringLiteral("Compare the passengers of this run with the baseline")
			: !currentHasPassengers	 ? QStringLiteral("Needs a completed run with passengers")
			: !baselineSet			 ? QStringLiteral("Set a baseline first")
			: !baselineHasPassengers ? QStringLiteral("The baseline run has no passengers")
									 : QStringLiteral("Needs a baseline and a run that both have passengers"));
	m_delayFeedbackLabel->setText(delay.feedback);
}
