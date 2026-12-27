#ifndef SEPARATIONCHART_H
#define SEPARATIONCHART_H

#include "diagrams/CompletedRunData.h"

#include <QColor>
#include <QHash>
#include <QString>
#include <QtCharts/QChart>

#include <memory>
#include <vector>

class DiagramWindow;

// The result view Train separation: the distance from a train to the train ahead of it at level 3 or 4, and the safety margin
// that it kept there (simulation/TrainSeparation.h).

/// The trains that had a train ahead at a known separation at level 3 or 4, as indices into CompletedRunData::trains, in run order.
std::vector<int> separationTrains(const CompletedRunData& run);

/// What the chart of the separation of a train shows.
struct SeparationChartOptions {
	bool overTime = false;			 ///< The horizontal axis is the time of the run, else the position of the train on its route.
	bool parts = false;				 ///< The parts of the safety margin are stacked below its line.
	QColor trainColour = Qt::blue;	 ///< The colour that the window gives the train, for the sample of the separation in the Key.
	QColor marginColour = Qt::black; ///< The colour of the line of the safety margin.
	bool darkBackground = false;	 ///< The parts take their colours for a dark background (styleMarginPart).
};

/// The chart of the separation of a train and what its window needs next.
struct SeparationChart {
	QChart* chart = nullptr; ///< The chart, which belongs to the caller until DiagramWindow::setChart takes it.
	/// The upper end (m) of the vertical range that the window opens with: 8 times the largest margin, so that the margin and its
	/// parts can be read when the separation is far larger, or a bit more than the nearest separation when that is higher, up to a
	/// round tick.
	double firstTopM = 0.0;
};

/// The chart of the train at index train of run.trains: a line for the separation in the colour of the train and a dashed line for
/// the safety margin, each broken where the train has no train ahead at level 3 or 4 and where the train ahead changes. With
/// SeparationChartOptions::parts, areas stacked from 0 up to the line of the margin show its parts, the constant part at the
/// bottom; a part that is 0 on a whole stretch of the line has no area there. The hover of a step gives the time, the position, the
/// train ahead, the separation, the margin and, with the parts, every part that is not 0.
SeparationChart buildSeparationChart(const CompletedRunData& run, int train, const SeparationChartOptions& options);

/// The separations of a completed run, for showTrainSeparation.
struct TrainSeparationSource {
	std::shared_ptr<const CompletedRunData> run; ///< The completed run, with a train in separationTrains.
	int train = -1;								 ///< The train to open with; the first of separationTrains when it is not among them.
	QString title;								 ///< The title of the window.
	QString context;							 ///< The context of the header before the train, such as the case and scenario.
	QHash<QString, QColor> serviceColours;		 ///< The colour of each train by its service (trainColorsForRun).
};

/// Shows in window the separation of one train of source, with its choices in the Display section: the train, the horizontal axis,
/// and the parts of the margin. Each choice builds the chart again. Another train starts at the first vertical range of its chart
/// (SeparationChart::firstTopM), another axis keeps the vertical zoom, and the parts keep the whole zoom. The CSV export has the
/// rows of the train that the window shows.
void showTrainSeparation(DiagramWindow& window, const TrainSeparationSource& source);

#endif // SEPARATIONCHART_H
