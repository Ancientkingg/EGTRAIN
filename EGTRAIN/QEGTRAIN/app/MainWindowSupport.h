#pragma once

#include "diagrams/RunCsv.h"
#include "diagrams/RunResults.h"
#include "graphics/AnnotationPlacement.h"
#include "graphics/NetworkView.h"
#include "graphics/VisualPolish.h"
#include "graphics/items/SignalItem.h"
#include "scene/SceneModel.h"
#include "scene/TrackPreview.h"
#include "util/CsvWriter.h"
#include "widgets/SettingsDialog.h"
#include <QAbstractItemModel>
#include <QComboBox>
#include <QList>
#include <QMetaObject>
#include <QPointF>
#include <QScrollBar>
#include <QString>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// What MainWindow.cpp and the scripted runs in tests/e2e share.

/// The name of a train in the train list, to which the entry text adds a state.
constexpr int kFollowNameRole = Qt::UserRole + 1;
/// Widest the status clause about Follow gets, in pixels. It shows the state of a train with a name of 25 characters
/// and its scheduled time, and leaves the rest of a 1024 px status bar to the message on the left. Longer text is elided.
constexpr int kFollowStatusMaxWidth = 400;

/// Seconds since midnight of an "hh:mm:ss" base time; 0 when the text is empty or not a time of day, as
/// `sceneBaseTimeSeconds` reads it.
inline int baseTimeToSeconds(const std::string& hhmmss) {
	return sceneBaseTimeSeconds(hhmmss).value_or(0);
}

/// The longest delay between two steps of a run, in milliseconds: the delay at the slow end of the speed slider, whose
/// range is 0 to this value.
constexpr int kMaxStepDelayMs = 500;
/// The delay between two steps, in milliseconds: how far `sliderValue` is from the fast end of the speed slider.
inline int stepDelayForSlider(int sliderValue) {
	return kMaxStepDelayMs - sliderValue;
}

/// The speeds of the replay of a finished run that the speed box offers, in simulated seconds per second of real time.
inline constexpr int kReplaySpeeds[] = {1, 2, 5, 10, 30, 60};
/// The speed of the replay that the speed box starts with.
inline constexpr int kDefaultReplaySpeed = 10;

/// One step of Play: the simulated seconds it moves on and the real milliseconds between two steps.
struct ReplayPlaybackStep {
	int seconds = 1;	   ///< Simulated seconds from one shown second to the next.
	int intervalMs = 1000; ///< Real milliseconds between two steps.
};
/// The step of Play at a replay speed in simulated seconds per second of real time: one second per step up to 10x, so
/// that a step comes at most every 100 ms, and then a step of speed / 10 seconds every 100 ms. That is 1 s per 1000 ms,
/// 1 per 500, 1 per 200, 1 per 100, 3 per 100 and 6 per 100, never more than ten updates per second.
inline ReplayPlaybackStep replayPlaybackStep(int speed) {
	const int seconds = std::max(1, speed / 10);
	return {seconds, 1000 * seconds / speed};
}

/// What the train list reports while 'frames' shows frames that change no state. Every row gets a
/// marker text first. The list is left alone only if it reports no change and each marker is still
/// there, so a row that is written again with the text it already has is noticed too.
struct FollowListUnderFrames {
	int changes = 0;	  ///< Changes of the model of the list: changed data, inserted or removed rows, and resets.
	bool rowsKept = true; ///< Every row still holds its marker text.
};

/// Writes a marker text into every row of `list`, runs `frames` and reports what the list did meanwhile.
inline FollowListUnderFrames showFramesOverMarkedList(QComboBox* list, const std::function<void()>& frames) {
	const QString marker = QStringLiteral("not written");
	for (int row = 0; row < list->count(); ++row)
		list->setItemText(row, marker);
	FollowListUnderFrames result;
	const auto countChange = [&result]() { ++result.changes; };
	const QAbstractItemModel* model = list->model();
	const QList<QMetaObject::Connection> counters{
		QObject::connect(model, &QAbstractItemModel::dataChanged, list, countChange),
		QObject::connect(model, &QAbstractItemModel::rowsInserted, list, countChange),
		QObject::connect(model, &QAbstractItemModel::rowsRemoved, list, countChange),
		QObject::connect(model, &QAbstractItemModel::modelReset, list, countChange)};
	frames();
	for (const QMetaObject::Connection& counter : counters)
		QObject::disconnect(counter);
	for (int row = 0; row < list->count(); ++row)
		result.rowsKept = result.rowsKept && list->itemText(row) == marker;
	return result;
}

/// Pans the view by a third of its width, as a drag of the user does, to the side that has room.
inline void panViewAway(NetworkView* view) {
	QScrollBar* bar = view->horizontalScrollBar();
	const int distance = view->viewport()->width() / 3;
	bar->setValue(bar->value() + distance <= bar->maximum() ? bar->value() + distance : bar->value() - distance);
}

/// The incident IDs joined with ";".
inline std::string joinIncidentIds(const std::vector<std::string>& ids) {
	std::string result;
	for (const std::string& id : ids) {
		if (!result.empty())
			result += ";";
		result += id;
	}
	return result;
}

/// The Termination outcome column of the run summary: whether the termination at the destination was requested and
/// done.
inline std::string terminationOutcome(bool requested, bool terminated) {
	if (!requested)
		return "not requested";
	return terminated ? "terminated at destination" : "not terminated at destination";
}

/// Run summary: per-train start, end, travel time, and energy totals, plus a
/// network totals row. Times are seconds, energy kWh, the incident location metres, and the units are in the column
/// names. When includeDwellControl is true, appends Dwell won[s] and Dwell added[s]; when a rolling stock connection formed a train
/// (hasFormedTrains), appends Formed from and Turnaround delay[s]. Empty when the run has no trains.
inline std::string buildRunSummaryCsv(const RunResults& results, bool includeDwellControl = false) {
	const bool includeTurnaround = hasFormedTrains(results);
	std::vector<std::vector<std::string>> rows;
	for (const TrainRunResult& t : results.trains) {
		std::vector<std::string> row = {t.trainId,
			t.operatingCode,
			csv::formatDouble(t.performancePercent),
			csv::formatDouble(t.appliedMaximumSpeedKmh),
			csvValue(t.startSeconds),
			csvValue(t.endSeconds),
			csvValue(t.travelSeconds),
			csvValue(t.energyConsumedKWh),
			csvValue(t.energyWithRegenKWh),
			csvValue(t.substationKWh),
			csvValue(t.substationWithRegenKWh),
			joinIncidentIds(t.directIncidentIds),
			csvValue(t.firstDirectIncidentTime),
			csvValue(t.firstDirectIncidentLocation),
			terminationOutcome(t.destinationTerminationRequested, t.destinationTerminated),
			csvValue(t.peakOnBoardPassengers),
			csvValue(t.averageOnBoardPassengers)};
		if (includeDwellControl) {
			row.push_back(csv::formatDouble(t.dwellWonSeconds));
			row.push_back(csv::formatDouble(t.dwellAddedSeconds));
		}
		if (includeTurnaround) {
			row.push_back(t.formedFromTrainId);
			row.push_back(t.formedFromTrainId.empty() ? std::string(csv::kMissingValue) : csv::formatDouble(t.turnaroundDelaySeconds));
		}
		rows.push_back(std::move(row));
	}
	std::vector<std::string> totalRow = {"Network total",
		std::string(csv::kMissingValue),
		std::string(csv::kMissingValue),
		std::string(csv::kMissingValue),
		csvValue(results.networkStartSeconds),
		csvValue(results.networkEndSeconds),
		csvValue(results.networkTravelSeconds),
		csvValue(results.energyConsumedKWh),
		csvValue(results.energyWithRegenKWh),
		csvValue(results.substationKWh),
		csvValue(results.substationWithRegenKWh),
		std::string(csv::kMissingValue),
		std::string(csv::kMissingValue),
		std::string(csv::kMissingValue),
		std::string(csv::kMissingValue),
		std::string(csv::kMissingValue),
		std::string(csv::kMissingValue)};
	if (includeDwellControl) {
		totalRow.push_back(csv::formatDouble(results.totalDwellWonSeconds));
		totalRow.push_back(csv::formatDouble(results.totalDwellAddedSeconds));
	}
	if (includeTurnaround) {
		totalRow.emplace_back(csv::kMissingValue);
		totalRow.emplace_back(csv::kMissingValue);
	}
	rows.push_back(std::move(totalRow));
	if (results.trains.empty())
		return std::string();
	std::vector<std::string> headers = {"Train", "Operating code", "Performance [%]", "Applied maximum speed [km/h]", "Start[s]", "End[s]", "Travel time[s]", "Energy consumed[kWh]",
		"Energy with regen[kWh]", "Substation[kWh]", "Substation with regen[kWh]", "Incident IDs",
		"First direct time[s]", "First direct location[m]", "Termination outcome", "Peak passengers on board",
		"Average passengers on board"};
	if (includeDwellControl) {
		headers.emplace_back("Dwell won[s]");
		headers.emplace_back("Dwell added[s]");
	}
	if (includeTurnaround) {
		headers.emplace_back("Formed from");
		headers.emplace_back("Turnaround delay[s]");
	}
	return csv::makeDocument(headers, rows);
}
