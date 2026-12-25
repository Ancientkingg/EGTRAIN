#include "diagrams/SeparationChart.h"

#include "diagrams/ChartTicks.h"
#include "diagrams/DiagramWindow.h"
#include "diagrams/RunCsv.h"
#include "diagrams/SeriesMeta.h"
#include "diagrams/TrainColors.h"
#include "util/TimeFormat.h"
#include "util/TrajectoryUtil.h"
#include "widgets/ChoiceComboBox.h"
#include "widgets/PlainToolTip.h"

#include <QCheckBox>
#include <QLabel>
#include <QPen>
#include <QRadioButton>
#include <QStringList>
#include <QtCharts/QAreaSeries>
#include <QtCharts/QLineSeries>
#include <QtCharts/QValueAxis>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace {

// A part of the margin: its look, its name in the Key and in the hover, and its length in a sample.
struct PartOfMargin {
	MarginPart part;
	const char* name;
	float SeparationSample::* lengthM;
};
// In the order of the stack, from the bottom.
constexpr PartOfMargin kParts[] = {
	{MarginPart::Constant, "Constant part", &SeparationSample::constantM},
	{MarginPart::PositionError, "Position error part", &SeparationSample::positionErrorM},
	{MarginPart::CommunicationDelay, "Communication delay part", &SeparationSample::communicationDelayM},
	{MarginPart::ControlDelay, "Control delay part", &SeparationSample::controlDelayM},
	{MarginPart::SpeedDependent, "Speed-dependent part", &SeparationSample::speedDependentM},
	{MarginPart::Braking, "Braking part", &SeparationSample::brakingM},
};

// A step of the chart: its place on the horizontal axis, its sample and its hover.
struct ChartStep {
	double x;
	const SeparationSample* sample;
	QString hover;
};
// Consecutive steps with the same train ahead, which one line connects.
using Stretch = std::vector<ChartStep>;

QString metres(double value) {
	return QString::number(value, 'f', 2) + QStringLiteral(" m");
}

// The hover of a step below the name of the train.
QString hoverText(const CompletedRunData& run, const SeparationSample& sample, double positionM, bool parts) {
	const double seconds = trajectoryTimeSeconds(sample.step, run.settings.timestepSeconds);
	QStringList lines{
		"Time: " + QString::fromStdString(formatSimTime(static_cast<long long>(std::floor(seconds)), run.settings.startOffsetSeconds)),
		"Position: " + QString::number(positionM / 1000.0, 'f', 3) + " km",
		"Train ahead: " + QString::fromStdString(run.trains[static_cast<std::size_t>(sample.trainAhead)].trainId),
		"Separation: " + metres(sample.separationM), "Safety margin: " + metres(sample.marginM())};
	if (parts)
		// In the order of the Key, from the top of the stack.
		for (auto part = std::rbegin(kParts); part != std::rend(kParts); ++part)
			if (sample.*part->lengthM != 0.0F) lines << QString::fromLatin1(part->name) + ": " + metres(sample.*part->lengthM);
	if (sample.signallingLevel == 3) lines << QStringLiteral("At level 3 the train also keeps its braking distance");
	return lines.join('\n');
}

// The stretches of the train, in the order of its run.
std::vector<Stretch> stretchesOf(const CompletedRunData& run, const CompletedTrain& train, const SeparationChartOptions& options) {
	std::vector<Stretch> stretches;
	const SeparationSample* previous = nullptr;
	for (const SeparationSample& sample : train.separations) {
		const std::optional<double> positionM = train.trajectory.at(train.trajectory.position, sample.step);
		if (!positionM || !std::isfinite(sample.separationM)) continue;
		if (!previous || sample.step != previous->step + 1 || sample.trainAhead != previous->trainAhead) stretches.emplace_back();
		const double x = options.overTime ? trajectoryTimeSeconds(sample.step, run.settings.timestepSeconds) : *positionM / 1000.0;
		stretches.back().push_back({x, &sample, hoverText(run, sample, *positionM, options.parts)});
		previous = &sample;
	}
	return stretches;
}

// The description of a series of the chart, listed in the Key as `kind`. The hover of its points says everything itself.
SeriesMeta metaOf(const QString& trainId, const char* kind) {
	SeriesMeta meta;
	meta.trainId = trainId;
	meta.keyKind = QString::fromLatin1(kind);
	meta.inspectionTitle = trainId;
	return meta;
}

// Adds the line of a stretch with the height that heightM gives each sample.
template <typename Height>
void addLine(QChart* chart, const Stretch& stretch, const QPen& pen, SeriesMeta meta, const Height& heightM) {
	auto* line = new QLineSeries();
	line->setName(meta.trainId);
	line->setPen(pen);
	line->setPointsVisible(stretch.size() == 1);
	for (const ChartStep& step : stretch) {
		line->append(step.x, heightM(*step.sample));
		meta.inspectionPoints << step.hover;
	}
	describeSeries(line, meta);
	chart->addSeries(line);
}

// Adds the areas of the parts of the margin over a stretch, stacked from 0, each with a closed outline, which the hover reads and
// the Key draws.
void addParts(QChart* chart, const Stretch& stretch, const QString& trainId, bool darkBackground) {
	std::vector<double> topM(stretch.size(), 0.0); // of the parts added so far, by step
	for (const PartOfMargin& part : kParts) {
		if (std::all_of(stretch.begin(), stretch.end(), [&part](const ChartStep& step) { return step.sample->*part.lengthM == 0.0F; }))
			continue;
		// An area series does not own its two lines, so the chart does.
		auto* lower = new QLineSeries(chart);
		auto* upper = new QLineSeries(chart);
		for (std::size_t index = 0; index < stretch.size(); ++index) {
			lower->append(stretch[index].x, topM[index]);
			topM[index] += static_cast<double>(stretch[index].sample->*part.lengthM);
			upper->append(stretch[index].x, topM[index]);
		}
		SeriesMeta meta = metaOf(trainId, part.name);
		auto* fill = new QAreaSeries(upper, lower);
		fill->setName(trainId);
		describeSeries(fill, meta);
		auto* outline = new QLineSeries();
		outline->setName(trainId);
		meta.inspectionFilled = true;
		const auto addCorner = [&stretch, &meta, outline](const QLineSeries* edge, std::size_t index) {
			outline->append(edge->at(static_cast<int>(index)));
			meta.inspectionPoints << stretch[index].hover;
		};
		for (std::size_t index = 0; index < stretch.size(); ++index) addCorner(lower, index);
		for (std::size_t index = stretch.size(); index-- > 0;) addCorner(upper, index);
		addCorner(lower, 0);
		describeSeries(outline, meta);
		styleMarginPart(fill, outline, part.part, darkBackground);
		chart->addSeries(fill);
		chart->addSeries(outline);
	}
}

} // namespace

std::vector<int> separationTrains(const CompletedRunData& run) {
	std::vector<int> trains;
	for (std::size_t index = 0; index < run.trains.size(); ++index) {
		const std::vector<SeparationSample>& samples = run.trains[index].separations;
		if (std::any_of(samples.begin(), samples.end(), [](const SeparationSample& sample) { return std::isfinite(sample.separationM); }))
			trains.push_back(static_cast<int>(index));
	}
	return trains;
}

SeparationChart buildSeparationChart(const CompletedRunData& run, int train, const SeparationChartOptions& options) {
	const CompletedTrain& shown = run.trains[static_cast<std::size_t>(train)];
	const QString name = QString::fromStdString(shown.trainId);
	SeriesMeta separation = metaOf(name, "Separation");
	const QPen separationPen(options.trainColour, 2.0);
	separation.keyPen = separationPen;
	SeriesMeta margin = metaOf(name, "Safety margin");
	margin.ownColour = true;

	auto* chart = new QChart();
	double left = std::numeric_limits<double>::max(), right = std::numeric_limits<double>::lowest();
	double lowest = 0.0, highest = 0.0, largestMargin = 0.0, nearest = std::numeric_limits<double>::max();
	for (const Stretch& stretch : stretchesOf(run, shown, options)) {
		// An area needs two steps.
		if (options.parts && stretch.size() > 1) addParts(chart, stretch, name, options.darkBackground);
		addLine(chart, stretch, separationPen, separation, [](const SeparationSample& sample) { return sample.separationM; });
		// Over the separation, so that both show where the train keeps exactly its margin.
		addLine(chart, stretch, QPen(options.marginColour, 2.0, Qt::DashLine), margin, [](const SeparationSample& sample) { return sample.marginM(); });
		for (const ChartStep& step : stretch) {
			const double separationM = step.sample->separationM, marginM = step.sample->marginM();
			left = std::min(left, step.x);
			right = std::max(right, step.x);
			lowest = std::min(lowest, separationM);
			highest = std::max({highest, separationM, marginM});
			largestMargin = std::max(largestMargin, marginM);
			nearest = std::min(nearest, separationM);
		}
	}

	auto* axisX = new QValueAxis();
	auto* axisY = new QValueAxis();
	axisX->setTitleText(options.overTime ? QStringLiteral("Time") : QStringLiteral("Distance (km)"));
	axisY->setTitleText(QStringLiteral("Separation and safety margin (m)"));
	if (chart->series().isEmpty()) left = right = 0.0;
	axisX->setRange(left, std::max(right, left + (options.overTime ? 1.0 : 0.02)));
	axisY->setRange(lowest, std::max(highest, lowest + 1.0));
	chart->addAxis(axisX, Qt::AlignBottom);
	chart->addAxis(axisY, Qt::AlignLeft);
	for (QAbstractSeries* series : chart->series()) {
		series->attachAxis(axisX);
		series->attachAxis(axisY);
	}
	const auto first = widenedTickRange(lowest, std::max(8.0 * largestMargin, 1.2 * nearest));
	return {chart, first ? first->second : highest};
}

void showTrainSeparation(DiagramWindow& window, const TrainSeparationSource& source) {
	const CompletedRunData& run = *source.run;
	const std::vector<int> trains = separationTrains(run);

	auto* trainLabel = new QLabel(QStringLiteral("Train"), &window);
	auto* list = new ChoiceComboBox(&window);
	list->setObjectName(QStringLiteral("separationTrain"));
	list->setAccessibleName(trainLabel->text());
	list->setToolTip(plainToolTip(QStringLiteral("The trains that followed another train at level 3 or 4")));
	// The list keeps the width of the panel and shortens a long name.
	list->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	list->setMinimumContentsLength(8);
	for (const int train : trains) list->addItem(QString::fromStdString(run.trains[static_cast<std::size_t>(train)].trainId), train);
	list->setCurrentIndex(std::max(0, list->findData(source.train)));
	QList<QWidget*> controls{trainLabel, list};
	if (const std::size_t others = run.trains.size() - trains.size(); others > 0) {
		auto* note = new QLabel(QString("%1 followed no other train at level 3 or 4").arg(others == 1 ? QStringLiteral("1 train") : QString("%1 trains").arg(others)), &window);
		note->setObjectName(QStringLiteral("separationNote"));
		note->setProperty("dialogHelp", true);
		note->setWordWrap(true);
		controls << note;
	}
	auto* axisLabel = new QLabel(QStringLiteral("Horizontal axis"), &window);
	axisLabel->setContentsMargins(0, 6, 0, 0);
	auto* distance = new QRadioButton(QStringLiteral("Distance"), &window);
	distance->setObjectName(QStringLiteral("separationAxis_distance"));
	distance->setToolTip(plainToolTip(QStringLiteral("The position of the train on its route")));
	distance->setChecked(true);
	auto* time = new QRadioButton(QStringLiteral("Time"), &window);
	time->setObjectName(QStringLiteral("separationAxis_time"));
	time->setToolTip(plainToolTip(QStringLiteral("The time of the run")));
	auto* parts = new QCheckBox(QStringLiteral("Parts of the margin"), &window);
	parts->setObjectName(QStringLiteral("separationParts"));
	parts->setToolTip(plainToolTip(QStringLiteral("Stack the parts that add up to the safety margin")));
	controls << axisLabel << distance << time << parts;
	window.addDisplayControls(controls);

	const QHash<QString, QString> services = trainServicesForRun(run.results);
	window.setTrainColors(source.serviceColours);
	window.setTrainServices(services);
	window.setCsvProvider(csvProviderFrom(source.run, &separationCsvFrom), QStringLiteral("train_separation.csv"));

	// The controls belong to the window, so it is there whenever one of them calls this.
	const auto show = [&window, source, services, list, time, parts](bool keepHorizontal, bool keepVertical) {
		const CompletedRunData& shownRun = *source.run;
		const int train = list->currentData().toInt();
		const CompletedTrain& shown = shownRun.trains[static_cast<std::size_t>(train)];
		const QString name = QString::fromStdString(shown.trainId);
		// The trains ahead in the order in which the train followed them.
		QStringList ahead;
		for (const SeparationSample& sample : shown.separations)
			if (const QString other = QString::fromStdString(shownRun.trains[static_cast<std::size_t>(sample.trainAhead)].trainId); !ahead.contains(other))
				ahead << other;
		window.setPresentation(source.title, source.context + QStringLiteral(" \u00b7 %1 behind %2").arg(name, ahead.join(QStringLiteral(", "))));

		SeparationChartOptions options;
		options.overTime = time->isChecked();
		options.parts = parts->isChecked();
		// The window shows one train, to which its colour rule gives this colour.
		options.trainColour = trainColourPlan({{name, services.value(name), true, QString()}}, source.serviceColours).colours.value(name);
		options.marginColour = window.palette().color(QPalette::WindowText);
		options.darkBackground = isDarkBackground(window.palette());
		const SeparationChart built = buildSeparationChart(shownRun, train, options);
		const auto horizontal = window.visibleRange(Qt::Horizontal);
		const auto vertical = window.visibleRange(Qt::Vertical);
		// Before the chart, so that the new axis gets its round ticks or its clock times.
		window.setTimeAxisX(options.overTime, shownRun.settings.startOffsetSeconds);
		window.setChart(built.chart);
		if (keepHorizontal && horizontal) window.setVisibleRange(Qt::Horizontal, horizontal->first, horizontal->second);
		if (keepVertical && vertical)
			window.setVisibleRange(Qt::Vertical, vertical->first, vertical->second);
		else if (const auto full = window.visibleRange(Qt::Vertical))
			window.setVisibleRange(Qt::Vertical, full->first, built.firstTopM);
	};
	QObject::connect(list, qOverload<int>(&QComboBox::currentIndexChanged), &window, [show](int) { show(false, false); });
	// The two buttons exclude each other, so the state of Time names the axis.
	QObject::connect(time, &QRadioButton::toggled, &window, [show](bool) { show(false, true); });
	QObject::connect(parts, &QCheckBox::toggled, &window, [show](bool) { show(true, true); });
	show(false, false);
}
