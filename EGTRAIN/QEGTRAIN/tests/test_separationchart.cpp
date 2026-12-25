// The result view Train separation: the chart of the separation of a train and its safety margin (diagrams/SeparationChart.h), the
// window with its choices, and the CSV of the window. The chart and the window show a run that is written here by hand. A convoy on the
// line fixture then goes the whole way, from the steps of the simulation to the window and to the file of the run.

#include "app/DispatchController.h"
#include "diagrams/CompletedRunData.h"
#include "diagrams/DiagramKey.h"
#include "diagrams/DiagramWindow.h"
#include "diagrams/RunCsv.h"
#include "diagrams/SeparationChart.h"
#include "diagrams/SeriesMeta.h"
#include "diagrams/TrainKeyList.h"
#include "scene/SceneModel.h"
#include "simulation/InitialParameters.h"
#include "support/ConvoyScene.h"
#include "widgets/LightPalette.h"
#ifdef signals
#undef signals
#endif

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QGraphicsObject>
#include <QImage>
#include <QLabel>
#include <QMouseEvent>
#include <QPalette>
#include <QRadioButton>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QtCharts/QAreaSeries>
#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QLineSeries>
#include <QtCharts/QValueAxis>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

// A sample with a margin of 50 m and the errors of the positions and the braking part given (m).
SeparationSample sampleOf(int step, int trainAhead, float separationM, float positionErrorM, float brakingM) {
	SeparationSample sample;
	sample.step = step;
	sample.trainAhead = trainAhead;
	sample.signallingLevel = 4;
	sample.constantM = 50;
	sample.positionErrorM = positionErrorM;
	sample.brakingM = brakingM;
	sample.separationM = separationM;
	return sample;
}

// Four trains that run 100 m in each step from kilometre 1 on. C follows no train. B runs behind A in the steps 2 to 5, behind none in
// 6, behind A in 7 and 8, and behind D from 9 on, which has left at the end of 11 and is there again in 12. D runs behind C.
CompletedRunData runOfFourTrains() {
	CompletedRunData run;
	run.settings.startOffsetSeconds = 7 * 3600;
	run.settings.movingBlock = true;
	for (const char* const name : {"A", "B", "C", "D"}) {
		CompletedTrain train;
		train.trainId = name;
		train.operatingCode = "code";
		train.serviceId = std::string("service ") + name;
		for (int step = 0; step < 20; ++step)
			train.trajectory.position.push_back(1000 + 100 * step);
		train.trajectory.segments = {{0, 19}};
		run.trains.push_back(train);
		TrainRunResult result;
		result.trainId = train.trainId;
		result.serviceId = train.serviceId;
		run.results.trains.push_back(result);
	}
	run.trains[1].separations = {
		sampleOf(2, 0, 900, 10, 0),
		sampleOf(3, 0, 800, 11, 0),
		sampleOf(4, 0, 700, 12, 0),
		sampleOf(5, 0, 600, 13, 0),
		sampleOf(7, 0, 400, 14, 0),
		sampleOf(8, 0, 300, 15, 2.5F),
		sampleOf(9, 3, 250, 16, 20),
		sampleOf(10, 3, 200, 0, 30),
		sampleOf(11, 3, std::numeric_limits<float>::quiet_NaN(), 0, 30),
		sampleOf(12, 3, 100, 10, 0)};
	run.trains[3].separations = {sampleOf(4, 2, 130, 0, 0), sampleOf(5, 2, 120, 0, 0), sampleOf(6, 2, 110, 0, 0)};
	run.trains[3].separations[1].signallingLevel = 3;
	return run;
}

constexpr int kB = 1; // The train B in runOfFourTrains.
constexpr int kD = 3; // The train D there.

// The chart of a train of run.
std::unique_ptr<QChart> chartOf(const CompletedRunData& run, int train, bool overTime, bool parts) {
	SeparationChartOptions options;
	options.overTime = overTime;
	options.parts = parts;
	return std::unique_ptr<QChart>(buildSeparationChart(run, train, options).chart);
}

// The series of a chart that the Key lists as kind.
template <typename Series>
QList<Series*> seriesOf(const QChart& chart, const QString& kind) {
	QList<Series*> found;
	for (QAbstractSeries* series : chart.series())
		if (auto* one = qobject_cast<Series*>(series); one && seriesMeta(series).keyKind == kind)
			found << one;
	return found;
}

// The kinds of the areas of a chart from the bottom of each stack to its top, with the number of steps of each.
QStringList areasOf(const QChart& chart) {
	QStringList areas;
	for (QAbstractSeries* series : chart.series())
		if (const auto* area = qobject_cast<QAreaSeries*>(series))
			areas << QStringLiteral("%1 %2").arg(seriesMeta(area).keyKind.value_or(QString())).arg(area->upperSeries()->count());
	return areas;
}

QValueAxis* axisOf(const QChart& chart, Qt::Orientation orientation) {
	return qobject_cast<QValueAxis*>(chart.axes(orientation).value(0));
}

// The window of the train with index train of run.
std::unique_ptr<DiagramWindow> windowOf(const std::shared_ptr<const CompletedRunData>& run, int train) {
	auto window = std::make_unique<DiagramWindow>(QStringLiteral("Train separation"));
	showTrainSeparation(*window, {run, train, QStringLiteral("Train separation"), QStringLiteral("Line / baseline"), {}});
	window->setMaximumSize(1200, 720);
	window->resize(1200, 720);
	window->show();
	QApplication::processEvents();
	return window;
}

QString contextOf(const DiagramWindow& window) {
	const auto* context = window.findChild<QLabel*>("diagramContext");
	return context ? context->text() : QString();
}

QStringList keyOf(const DiagramWindow& window) {
	const auto* key = window.findChild<DiagramKey*>("diagramKey");
	return key ? key->property("kinds").toStringList() : QStringList();
}

// The place of value on series in the viewport of the chart of the window.
QPoint placeOf(const QChartView& view, const QPointF& value, QAbstractSeries* series) {
	return view.mapFromScene(view.chart()->mapToScene(view.chart()->mapToPosition(value, series)));
}

// The tooltip of the window with the pointer at value on series.
QString tooltipAt(const DiagramWindow& window, const QPointF& value, QAbstractSeries* series) {
	auto* view = window.findChild<QChartView*>();
	const QPoint position = placeOf(*view, value, series);
	QMouseEvent event(QEvent::MouseMove, position, view->viewport()->mapToGlobal(position), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
	QApplication::sendEvent(view->viewport(), &event);
	const auto* tooltip = window.findChild<QLabel*>("diagramTooltip");
	return tooltip && tooltip->isVisible() ? tooltip->text() : QString();
}

// The full content of the file at path with the line endings of a CSV export.
std::string exportedText(const QString& path) {
	QFile file(path);
	return file.open(QIODevice::ReadOnly) ? file.readAll().replace("\n", "\r\n").toStdString() : std::string();
}

} // namespace

class TestSeparationChart : public QObject {
	Q_OBJECT

private slots:
	void initTestCase();
	void listsTheTrainsWithATrainAhead();
	void drawsTwoLinesForEachStretch_data();
	void drawsTwoLinesForEachStretch();
	void stacksThePartsUpToTheMargin();
	void namesItsAxes();
	void opensWithAReadableMargin();
	void writesTheRowsOfTheShownTrain();
	void opensOnTheSelectedTrain();
	void countsTheTrainsWithoutATrainAhead();
	void switchesTrainAxisAndParts();
	void describesAStep();
	void describesTheStepUnderThePointer();
	void selectsAPart();
	void showsAConvoy_data();
	void showsAConvoy();
};

// The same style on every platform, and one that follows a dark palette.
void TestSeparationChart::initTestCase() {
	QApplication::setStyle(QStringLiteral("Fusion"));
}

void TestSeparationChart::listsTheTrainsWithATrainAhead() {
	CompletedRunData run = runOfFourTrains();
	QCOMPARE(separationTrains(run), (std::vector<int>{kB, kD}));
	// The train ahead of A left in the only step that A recorded, so there is no separation to show.
	run.trains[0].separations = {sampleOf(3, 2, std::numeric_limits<float>::quiet_NaN(), 0, 0)};
	QCOMPARE(separationTrains(run), (std::vector<int>{kB, kD}));
	run.trains[1].separations.clear();
	run.trains[3].separations.clear();
	QVERIFY(separationTrains(run).empty());
}

void TestSeparationChart::drawsTwoLinesForEachStretch_data() {
	QTest::addColumn<bool>("overTime");
	QTest::newRow("over distance") << false;
	QTest::newRow("over time") << true;
}

// The lines of B break at step 6, which has no train ahead, between 8 and 9, where the train ahead changes, and at 11, whose separation
// is not known. The last stretch has one step, which its point shows.
void TestSeparationChart::drawsTwoLinesForEachStretch() {
	QFETCH(bool, overTime);
	const CompletedRunData run = runOfFourTrains();
	const std::unique_ptr<QChart> chart = chartOf(run, kB, overTime, false);
	const auto x = [overTime](int step) { return overTime ? step : (1000 + 100 * step) / 1000.0; };
	const QList<QList<QPointF>> separations{{{x(2), 900}, {x(3), 800}, {x(4), 700}, {x(5), 600}}, {{x(7), 400}, {x(8), 300}},
		{{x(9), 250}, {x(10), 200}}, {{x(12), 100}}};
	const QList<QList<QPointF>> margins{{{x(2), 60}, {x(3), 61}, {x(4), 62}, {x(5), 63}}, {{x(7), 64}, {x(8), 67.5}}, {{x(9), 86}, {x(10), 80}},
		{{x(12), 60}}};
	const QList<QLineSeries*> separationLines = seriesOf<QLineSeries>(*chart, QStringLiteral("Separation"));
	const QList<QLineSeries*> marginLines = seriesOf<QLineSeries>(*chart, QStringLiteral("Safety margin"));
	QCOMPARE(chart->series().size(), 8);
	QCOMPARE(separationLines.size(), 4);
	QCOMPARE(marginLines.size(), 4);
	for (qsizetype stretch = 0; stretch < 4; ++stretch) {
		QCOMPARE(separationLines[stretch]->points(), separations[stretch]);
		QCOMPARE(marginLines[stretch]->points(), margins[stretch]);
		QCOMPARE(separationLines[stretch]->pointsVisible(), stretch == 3);
		QCOMPARE(marginLines[stretch]->pointsVisible(), stretch == 3);
		// The two also differ without their colours.
		QCOMPARE(separationLines[stretch]->pen().style(), Qt::SolidLine);
		QCOMPARE(marginLines[stretch]->pen().style(), Qt::DashLine);
	}
}

// Each stretch has an area for each part that is not 0 in all its steps, stacked from 0 to the line of the margin with the constant
// part at the bottom. A stretch of one step has no area.
void TestSeparationChart::stacksThePartsUpToTheMargin() {
	const CompletedRunData run = runOfFourTrains();
	const std::unique_ptr<QChart> chart = chartOf(run, kB, false, true);
	QCOMPARE(areasOf(*chart),
		(QStringList{"Constant part 4", "Position error part 4", "Constant part 2", "Position error part 2", "Braking part 2",
			"Constant part 2", "Position error part 2", "Braking part 2"}));
	QCOMPARE(seriesOf<QLineSeries>(*chart, QStringLiteral("Separation")).size(), 4);
	const QList<QLineSeries*> margins = seriesOf<QLineSeries>(*chart, QStringLiteral("Safety margin"));
	QCOMPARE(margins.size(), 4);

	// The areas come before the lines of their stretch.
	QList<QPointF> top;
	qsizetype stretch = 0;
	for (QAbstractSeries* series : chart->series()) {
		if (const auto* area = qobject_cast<QAreaSeries*>(series)) {
			QCOMPARE(area->lowerSeries()->parent(), chart.get());
			QCOMPARE(area->upperSeries()->parent(), chart.get());
			const QList<QPointF> below = area->lowerSeries()->points();
			if (top.isEmpty())
				for (const QPointF& point : below) QCOMPARE(point.y(), 0.0);
			else
				QCOMPARE(below, top);
			top = area->upperSeries()->points();
		} else if (seriesMeta(series).keyKind == QStringLiteral("Safety margin")) {
			if (!top.isEmpty())
				QCOMPARE(top, margins[stretch]->points());
			top.clear();
			++stretch;
		}
	}
	QCOMPARE(stretch, 4);

	// A margin without parts is its constant part.
	QCOMPARE(areasOf(*chartOf(run, kD, false, true)), QStringList{"Constant part 3"});
}

void TestSeparationChart::namesItsAxes() {
	const CompletedRunData run = runOfFourTrains();
	for (const bool overTime : {false, true}) {
		const std::unique_ptr<QChart> chart = chartOf(run, kB, overTime, true);
		const QValueAxis* horizontal = axisOf(*chart, Qt::Horizontal);
		const QValueAxis* vertical = axisOf(*chart, Qt::Vertical);
		QVERIFY(horizontal && vertical);
		QCOMPARE(horizontal->titleText(), overTime ? QStringLiteral("Time") : QStringLiteral("Distance (km)"));
		QCOMPARE(horizontal->min(), overTime ? 2.0 : 1.2);
		QCOMPARE(horizontal->max(), overTime ? 12.0 : 2.2);
		QCOMPARE(vertical->titleText(), QStringLiteral("Separation and safety margin (m)"));
		QCOMPARE(vertical->min(), 0.0);
		QCOMPARE(vertical->max(), 900.0);
		for (QAbstractSeries* series : chart->series())
			QCOMPARE(series->attachedAxes().size(), 2);
	}
}

// The largest margin of B is 86 m, against a separation of up to 900 m.
void TestSeparationChart::opensWithAReadableMargin() {
	const auto run = std::make_shared<const CompletedRunData>(runOfFourTrains());
	const std::unique_ptr<DiagramWindow> window = windowOf(run, kB);
	const auto opened = window->visibleRange(Qt::Vertical);
	QVERIFY(opened.has_value());
	QCOMPARE(opened->first, 0.0);
	QCOMPARE(opened->second, 700.0); // 8 times the largest margin, 86 m, up to a round tick
	// Fit shows the whole separation.
	auto* fit = window->findChild<QToolButton*>("diagramFit");
	QVERIFY(fit != nullptr);
	fit->click();
	const auto whole = window->visibleRange(Qt::Vertical);
	QVERIFY(whole.has_value());
	QCOMPARE_GE(whole->second, 900.0);

	// A train that stays farther behind than that shows its nearest separation.
	auto far = std::make_shared<CompletedRunData>(runOfFourTrains());
	for (SeparationSample& sample : far->trains[kD].separations)
		sample.separationM += 1000;
	const auto farOpened = windowOf(far, kD)->visibleRange(Qt::Vertical);
	QVERIFY(farOpened.has_value());
	QCOMPARE_GT(farOpened->second, 1110.0);
}

void TestSeparationChart::writesTheRowsOfTheShownTrain() {
	const auto run = std::make_shared<const CompletedRunData>(runOfFourTrains());
	const std::string csv = separationCsvFrom(*run, {QStringLiteral("D")});
	QCOMPARE(csv,
		std::string("Train,Operating code,Service ID,Occurrence,Time[s],Position[m],Signalling level,Train ahead,Separation[m],Margin[m],"
					"Constant part[m],Position error part[m],Communication delay part[m],Control delay part[m],Braking part[m],Speed-dependent part[m]\r\n"
					"D,code,service D,1,4,1400,4,C,130,50,50,0,0,0,0,0\r\n"
					"D,code,service D,1,5,1500,3,C,120,50,50,0,0,0,0,0\r\n"
					"D,code,service D,1,6,1600,4,C,110,50,50,0,0,0,0,0\r\n"));
	// A step without a known separation keeps its row with an empty field.
	QVERIFY(separationCsvFrom(*run, {QStringLiteral("B")}).find("\r\nB,code,service B,1,11,2100,4,D,,80,50,0,0,0,30,0\r\n") != std::string::npos);
	QVERIFY(separationCsvFrom(*run, {QStringLiteral("A"), QStringLiteral("C")}).empty());

	const std::unique_ptr<DiagramWindow> window = windowOf(run, kD);
	QCOMPARE(window->csvContent(), csv);
}

// A selected train that followed no other leaves the first train that did.
void TestSeparationChart::opensOnTheSelectedTrain() {
	const auto run = std::make_shared<const CompletedRunData>(runOfFourTrains());
	for (const auto& [selected, shown, context] : {std::tuple{kD, "D", "D behind C"}, std::tuple{0, "B", "B behind A, D"}, std::tuple{-1, "B", "B behind A, D"}}) {
		const std::unique_ptr<DiagramWindow> window = windowOf(run, selected);
		const auto* list = window->findChild<QComboBox*>("separationTrain");
		QVERIFY(list != nullptr);
		QCOMPARE(list->count(), 2);
		QCOMPARE(list->currentText(), QString::fromLatin1(shown));
		QCOMPARE(contextOf(*window), QStringLiteral("Line / baseline \u00b7 ") + QString::fromLatin1(context));
		QCOMPARE(window->windowTitle(), QStringLiteral("Train separation"));
		const auto* trains = window->findChild<TrainKeyList*>("trainKeyList");
		QVERIFY(trains != nullptr);
		QCOMPARE(trains->trainIds(), QStringList{QString::fromLatin1(shown)});
	}
}

void TestSeparationChart::countsTheTrainsWithoutATrainAhead() {
	auto run = std::make_shared<CompletedRunData>(runOfFourTrains());
	const auto noteOf = [&run] {
		const std::unique_ptr<DiagramWindow> window = windowOf(run, -1);
		const auto* note = window->findChild<QLabel*>("separationNote");
		return note ? note->text() : QString();
	};
	QCOMPARE(noteOf(), QStringLiteral("2 trains followed no other train at level 3 or 4"));
	run->trains[0].separations = run->trains[3].separations;
	QCOMPARE(noteOf(), QStringLiteral("1 train followed no other train at level 3 or 4"));
	run->trains[2].separations = run->trains[3].separations;
	QCOMPARE(noteOf(), QString());
}

// Another train starts at the first range of its chart, the other axis keeps the vertical zoom, and the parts keep the whole zoom.
void TestSeparationChart::switchesTrainAxisAndParts() {
	const auto run = std::make_shared<const CompletedRunData>(runOfFourTrains());
	const std::unique_ptr<DiagramWindow> window = windowOf(run, kB);
	auto* list = window->findChild<QComboBox*>("separationTrain");
	auto* distance = window->findChild<QRadioButton*>("separationAxis_distance");
	auto* time = window->findChild<QRadioButton*>("separationAxis_time");
	auto* parts = window->findChild<QCheckBox*>("separationParts");
	QVERIFY(list && distance && time && parts);
	QVERIFY(distance->isChecked());
	QVERIFY(!parts->isChecked());
	QCOMPARE(keyOf(*window), (QStringList{"Separation", "Safety margin"}));

	const auto ranges = [&window] { return std::pair{window->visibleRange(Qt::Horizontal), window->visibleRange(Qt::Vertical)}; };
	const auto first = ranges();
	window->setVisibleRange(Qt::Horizontal, 1.4, 1.8);
	window->setVisibleRange(Qt::Vertical, 20, 220);
	const auto zoomed = ranges();
	QVERIFY(zoomed != first);
	parts->click();
	QCOMPARE(ranges(), zoomed);
	// The parts of the margin of B, from the top of the stack.
	QCOMPARE(keyOf(*window), (QStringList{"Separation", "Safety margin", "Braking part", "Position error part", "Constant part"}));

	time->click();
	QCOMPARE(ranges().first, (std::optional{QPair<double, double>(2, 12)}));
	QCOMPARE(ranges().second, zoomed.second);
	QVERIFY(parts->isChecked());
	const auto* view = window->findChild<QChartView*>();
	QStringList titles;
	for (const QAbstractAxis* axis : view->chart()->axes(Qt::Horizontal))
		if (axis->isVisible()) titles << axis->titleText();
	QCOMPARE(titles, QStringList{"Time (hh:mm)"});

	list->setCurrentIndex(list->findText(QStringLiteral("D")));
	QCOMPARE(contextOf(*window), QStringLiteral("Line / baseline \u00b7 D behind C"));
	QCOMPARE(ranges().first, (std::optional{QPair<double, double>(4, 6)}));
	QVERIFY(ranges().second != zoomed.second);
	QCOMPARE(keyOf(*window), (QStringList{"Separation", "Safety margin", "Constant part"}));
	QCOMPARE(window->csvContent(), separationCsvFrom(*run, {QStringLiteral("D")}));

	list->setCurrentIndex(list->findText(QStringLiteral("B")));
	distance->click();
	parts->click();
	QCOMPARE(ranges(), first);
	QCOMPARE(keyOf(*window), (QStringList{"Separation", "Safety margin"}));
}

void TestSeparationChart::describesAStep() {
	const auto run = std::make_shared<const CompletedRunData>(runOfFourTrains());
	const std::unique_ptr<DiagramWindow> window = windowOf(run, kB);
	auto* view = window->findChild<QChartView*>();
	QVERIFY(view != nullptr);
	const auto lineOf = [view](const char* kind, qsizetype stretch) { return seriesOf<QLineSeries>(*view->chart(), QString::fromLatin1(kind)).value(stretch); };
	const QString step8 = QStringLiteral("B\nTime: 07:00:08\nPosition: 1.800 km\nTrain ahead: A\nSeparation: 300.00 m\nSafety margin: 67.50 m");
	QCOMPARE(tooltipAt(*window, {1.8, 300}, lineOf("Separation", 1)), step8);
	QCOMPARE(tooltipAt(*window, {1.8, 67.5}, lineOf("Safety margin", 1)), step8);

	auto* parts = window->findChild<QCheckBox*>("separationParts");
	QVERIFY(parts != nullptr);
	parts->click();
	QApplication::processEvents();
	const QString withParts = step8 + QStringLiteral("\nBraking part: 2.50 m\nPosition error part: 15.00 m\nConstant part: 50.00 m");
	QCOMPARE(tooltipAt(*window, {1.8, 300}, lineOf("Separation", 1)), withParts);
	// Within an area, away from the lines.
	QCOMPARE(tooltipAt(*window, {1.795, 25}, lineOf("Separation", 1)), withParts);

	// D is at level 3 in step 5 only.
	auto* list = window->findChild<QComboBox*>("separationTrain");
	QVERIFY(list != nullptr);
	list->setCurrentIndex(list->findText(QStringLiteral("D")));
	QApplication::processEvents();
	const QString note = QStringLiteral("At level 3 the train also keeps its braking distance");
	QVERIFY(tooltipAt(*window, {1.5, 120}, lineOf("Separation", 0)).endsWith(note));
	QVERIFY(!tooltipAt(*window, {1.6, 110}, lineOf("Separation", 0)).contains(note));
}

// Within a part the tooltip is that of the step under the pointer, also where the edge is so steep that the corner of another step is
// nearer.
void TestSeparationChart::describesTheStepUnderThePointer() {
	auto run = std::make_shared<CompletedRunData>(runOfFourTrains());
	run->trains[kB].separations.clear();
	for (int step = 0; step < 20; ++step)
		run->trains[kB].separations.push_back(sampleOf(step, 0, 900, 0, 30.0F * static_cast<float>(step)));
	const std::unique_ptr<DiagramWindow> window = windowOf(run, kB);
	auto* parts = window->findChild<QCheckBox*>("separationParts");
	auto* view = window->findChild<QChartView*>();
	QVERIFY(parts && view);
	parts->click();
	QApplication::processEvents();
	QLineSeries* line = seriesOf<QLineSeries>(*view->chart(), QStringLiteral("Separation")).value(0);
	QVERIFY(line != nullptr);
	for (int step = 1; step < 19; ++step) {
		// The middle of the braking part, which stands on the constant part of 50 m.
		const QString text = tooltipAt(*window, {1 + 0.1 * step, 50 + 15.0 * step}, line);
		QVERIFY2(text.contains(QStringLiteral("\nBraking part: %1 m\n").arg(30.0 * step, 0, 'f', 2)),
			qPrintable(QStringLiteral("step %1: %2").arg(step).arg(text)));
	}
}

// A click in a part selects it: Selected describes the step, and the outline follows the edge of the part.
void TestSeparationChart::selectsAPart() {
	auto run = std::make_shared<CompletedRunData>(runOfFourTrains());
	// The braking part is a triangle from 50 m over the steps 2 to 4 with its top at 350 m.
	run->trains[kB].separations = {sampleOf(2, 0, 900, 0, 0), sampleOf(3, 0, 800, 0, 300), sampleOf(4, 0, 700, 0, 0)};
	const std::unique_ptr<DiagramWindow> window = windowOf(run, kB);
	auto* parts = window->findChild<QCheckBox*>("separationParts");
	auto* view = window->findChild<QChartView*>();
	const auto* lines = window->findChild<QLabel*>("diagramPinLabel");
	QVERIFY(parts && view && lines);
	parts->click();
	QApplication::processEvents();
	QLineSeries* line = seriesOf<QLineSeries>(*view->chart(), QStringLiteral("Separation")).value(0);
	QVERIFY(line != nullptr);
	QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, placeOf(*view, {1.3, 200}, line));
	QApplication::processEvents();
	QVERIFY2(lines->text().contains(QStringLiteral("Braking part: 300.00 m")), qPrintable(lines->text()));

	auto* outline = view->chart()->findChild<QGraphicsObject*>("diagramSelectionOutline");
	QVERIFY(outline != nullptr);
	const QImage with = view->grab().toImage();
	outline->hide();
	const QImage without = view->grab().toImage();
	const auto drawsAt = [&](const QPointF& value) {
		const qreal ratio = with.devicePixelRatio();
		const QPointF place = QPointF(placeOf(*view, value, line)) * ratio;
		const QRect around = QRectF(place - QPointF(4, 4) * ratio, QSizeF(8, 8) * ratio).toAlignedRect();
		return with.copy(around) != without.copy(around);
	};
	QVERIFY(drawsAt({1.3, 350}));
	QVERIFY(drawsAt({1.25, 200}));
	QVERIFY(!drawsAt({1.2, 350}));
}

void TestSeparationChart::showsAConvoy_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("kind");
	QTest::newRow("level 4, dynamic") << 4 << QStringLiteral("dynamic");
	QTest::newRow("level 4, time gap") << 4 << QStringLiteral("time_gap");
	QTest::newRow("level 4, relative braking") << 4 << QStringLiteral("relative_braking");
	QTest::newRow("level 3, dynamic") << 3 << QStringLiteral("dynamic");
}

// Four trains on the line fixture. The window shows the rows of the file of the run, train by train.
void TestSeparationChart::showsAConvoy() {
	QFETCH(int, level);
	QFETCH(QString, kind);
	const SceneLoadResult loaded = loadScene(std::string(EGTRAIN_TEST_SOURCE_DIR) + "/fixtures/scenes/line");
	QVERIFY(!hasErrors(loaded.diagnostics));
	const SceneModel scene = convoyScene(loaded.scene, "F1", 4, level, kind.toStdString());
	QTemporaryDir folder;
	initial_variables.OutputMainFolder = folder.path().toStdString();
	std::ostringstream sink;
	std::streambuf* saved = std::cout.rdbuf(sink.rdbuf());
	const bool prepared = !hasErrors(simulation.prepareScene(scene));
	if (prepared)
		simulation.runSimulation();
	std::cout.rdbuf(saved);
	QVERIFY(prepared);
	QVERIFY(simulation.lastRunCompleted());

	RunProvenance provenance;
	const auto run = std::make_shared<const CompletedRunData>(captureCompletedRun(simulation.run(), &scene, initial_variables.startingSimulationTime, provenance));
	QVERIFY(run->settings.movingBlock);
	QCOMPARE(separationTrains(*run), (std::vector<int>{1, 2, 3}));
	const std::string file = exportedText(folder.filePath("TrainTrajectories/TrainSeparation.csv"));
	QVERIFY(!file.empty());
	QCOMPARE(separationCsvFrom(*run, trainIdsFrom(*run)), file);

	const std::unique_ptr<DiagramWindow> window = windowOf(run, 1);
	QCOMPARE(contextOf(*window), QStringLiteral("Line / baseline \u00b7 C2-1 behind C1-1"));
	QVERIFY(!window->exportedFigure().isNull());

	// Pictures for a look at the window, in the folder that the variable names: with the style sheet of the application, which is light
	// only, and in dark colours without it.
	const QString pictures = qEnvironmentVariable("EGTRAIN_SAVE_SEPARATION_PNG");
	if (pictures.isEmpty())
		return;
	auto* time = window->findChild<QRadioButton*>("separationAxis_time");
	auto* distance = window->findChild<QRadioButton*>("separationAxis_distance");
	auto* parts = window->findChild<QCheckBox*>("separationParts");
	QVERIFY(time && distance && parts);
	QFile sheet(QStringLiteral(EGTRAIN_DIALOG_QSS));
	QVERIFY2(sheet.open(QIODevice::ReadOnly), qPrintable("cannot read " + sheet.fileName()));
	// The test program has no Qt resources, so the style sheet reads the icons from their files.
	const QString styleSheet =
		QString::fromUtf8(sheet.readAll()).replace(QStringLiteral(":/icons/"), QFileInfo(sheet).absolutePath() + QStringLiteral("/../icons/"));
	const QPalette light = lightFusionPalette();
	QPalette dark = light;
	dark.setColor(QPalette::Base, QColor(0x1e, 0x1e, 0x1e));
	dark.setColor(QPalette::Window, QColor(0x25, 0x25, 0x26));
	dark.setColor(QPalette::WindowText, QColor(0xeb, 0xeb, 0xeb));
	dark.setColor(QPalette::Text, QColor(0xeb, 0xeb, 0xeb));
	dark.setColor(QPalette::Button, QColor(0x3a, 0x3a, 0x3c));
	dark.setColor(QPalette::ButtonText, QColor(0xeb, 0xeb, 0xeb));
	for (const bool darkWindow : {false, true}) {
		window->setStyleSheet(darkWindow ? QString() : styleSheet);
		window->setPalette(darkWindow ? dark : light);
		QTest::qWait(20);
		for (const bool withParts : {false, true}) {
			parts->setChecked(withParts);
			for (QRadioButton* axis : {time, distance}) {
				axis->click();
				QTest::qWait(20);
				const QString name = QStringLiteral("%1/level%2_%3_%4_%5_%6.png")
										 .arg(pictures)
										 .arg(level)
										 .arg(kind, axis == time ? QStringLiteral("time") : QStringLiteral("distance"),
											 withParts ? QStringLiteral("parts") : QStringLiteral("margin"),
											 darkWindow ? QStringLiteral("dark") : QStringLiteral("light"));
				QVERIFY(window->grab().save(name));
			}
		}
	}
}

QTEST_MAIN(TestSeparationChart)
#include "test_separationchart.moc"
