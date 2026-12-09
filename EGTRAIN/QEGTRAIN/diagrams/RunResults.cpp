#include "diagrams/RunResults.h"

#include "scene/SceneModel.h"
#include "diagrams/SimulationHeaders.h"
#include "simulation/RollingStockHandover.h"
#include "util/TrajectoryUtil.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <utility>

namespace {

struct SceneHashResult {
	std::string hash;
	std::string reason;
};

QString absolutePath(const std::string& path) {
	return QFileInfo(QString::fromStdString(path)).absoluteFilePath();
}

bool readFile(const QString& path, QByteArray& bytes) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return false;
	bytes = file.readAll();
	return file.error() == QFile::NoError;
}

std::string hexDigest(const QByteArray& bytes) {
	return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
}

SceneHashResult hashBundle(const QString& path) {
	QByteArray bytes;
	if (!readFile(path, bytes))
		return {{}, "saved case file is missing or unreadable"};
	return {hexDigest(bytes), {}};
}

SceneHashResult hashDirectory(const QString& path) {
	const SceneInputSnapshot snapshot = readSceneDirectorySnapshot(path.toStdString());
	return snapshot.bytes.empty()
		? SceneHashResult{{}, snapshot.reason}
		: SceneHashResult{hexDigest(QByteArray::fromStdString(snapshot.bytes)), {}};
}

QJsonValue finiteJsonNumber(double value) {
	return std::isfinite(value) ? QJsonValue(value) : QJsonValue();
}

QJsonObject runJson(const RunProvenance& run) {
	QJsonObject input;
	input.insert(QStringLiteral("kind"), QString::fromStdString(run.input.kind));
	input.insert(QStringLiteral("path"), QString::fromStdString(run.input.path));
	input.insert(QStringLiteral("sha256"), QString::fromStdString(run.input.sha256));
	input.insert(QStringLiteral("dirty"), run.input.dirty);
	input.insert(QStringLiteral("reproducible"), run.input.reproducible);
	input.insert(QStringLiteral("status"), QString::fromStdString(run.input.status));
	input.insert(QStringLiteral("reason"), QString::fromStdString(run.input.reason));

	QJsonArray selected;
	for (const RunOccurrenceProvenance& occurrence : run.selectedOccurrences) {
		QJsonObject item;
		item.insert(QStringLiteral("service_id"), QString::fromStdString(occurrence.serviceId));
		item.insert(QStringLiteral("occurrence"), occurrence.occurrence);
		item.insert(QStringLiteral("operating_code"), QString::fromStdString(occurrence.operatingCode));
		selected.append(item);
	}

	QJsonObject result;
	result.insert(QStringLiteral("case_name"), QString::fromStdString(run.caseName));
	result.insert(QStringLiteral("scene_schema_version"), run.sceneSchemaVersion);
	result.insert(QStringLiteral("input"), input);
	result.insert(QStringLiteral("applied_scenario"), QString::fromStdString(run.appliedScenario));
	result.insert(QStringLiteral("base_time_seconds"), finiteJsonNumber(run.baseTimeSeconds));
	result.insert(QStringLiteral("duration_seconds"), finiteJsonNumber(run.durationSeconds));
	result.insert(QStringLiteral("timestep_seconds"), finiteJsonNumber(run.timestepSeconds));
	result.insert(QStringLiteral("buffer_seconds"), finiteJsonNumber(run.bufferSeconds));
	result.insert(QStringLiteral("recovery_percent"), finiteJsonNumber(run.recoveryPercent));
	result.insert(QStringLiteral("pax_mode"), run.paxMode);
	result.insert(QStringLiteral("random_seed"), static_cast<qint64>(run.randomSeed));
	result.insert(QStringLiteral("signalling_level_override"), QString::fromLatin1(signallingLevelOverrideName(run.signallingLevelOverride)));
	result.insert(QStringLiteral("selected_occurrences"), selected);
	return result;
}

// Writes the sidecar of the artifact at artifactPath. Returns why that failed, after the file name of the sidecar, or an
// empty string.
std::string writeSidecar(const std::string& artifactPath, const std::string& artifactKind,
	const QJsonObject& runObject, const QJsonObject* baselineObject = nullptr,
	const QJsonObject* scenarioObject = nullptr) {
	const QString path = QString::fromStdString(artifactPath);
	QFileInfo artifactInfo(path);
	QJsonObject artifact;
	artifact.insert(QStringLiteral("kind"), QString::fromStdString(artifactKind));
	artifact.insert(QStringLiteral("file_name"), artifactInfo.fileName());
	QJsonObject root;
	root.insert(QStringLiteral("schema_version"), 1);
	root.insert(QStringLiteral("artifact"), artifact);
	if (baselineObject && scenarioObject) {
		root.insert(QStringLiteral("baseline_run"), *baselineObject);
		root.insert(QStringLiteral("scenario_run"), *scenarioObject);
	} else {
		root.insert(QStringLiteral("run"), runObject);
	}

	const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
	QSaveFile file(path + QStringLiteral(".provenance.json"));
	if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit())
		return {};
	return (QFileInfo(file.fileName()).fileName() + QStringLiteral(": ") + file.errorString()).toStdString();
}

// Writes the artifact, then the sidecar with writeProvenance, and keeps the artifact only when both were written. Returns
// why a write failed, or an empty string.
template <typename SidecarWriter>
std::string writeArtifactWithSidecar(const std::string& artifactPath,
	const std::string& artifactBytes, SidecarWriter writeProvenance) {
	const QString path = QString::fromStdString(artifactPath);
	QSaveFile artifact(path);
	const QByteArray bytes = QByteArray::fromStdString(artifactBytes);
	if (!artifact.open(QIODevice::WriteOnly) || artifact.write(bytes) != bytes.size())
		return artifact.errorString().toStdString();
	if (std::string error = writeProvenance(); !error.empty())
		return error;
	if (artifact.commit())
		return {};
	QFile::remove(path + QStringLiteral(".provenance.json"));
	return artifact.errorString().toStdString();
}

RunResultValue availableValue(double value) {
	return std::isfinite(value) ? RunResultValue{true, value} : RunResultValue{};
}

RunResultValue availableTimetableValue(double value) {
	return std::isfinite(value) && value >= 0.0 ? RunResultValue{true, value} : RunResultValue{};
}

const TrainEvent* timetableEventForOccurrence(const Train& train, const std::string& stationId,
	int occurrence) {
	int seen = 0;
	for (const TrainEvent& event : train.TimetablePoints) {
		if (event.SuccessorID != stationId)
			continue;
		if (++seen == occurrence)
			return &event;
	}
	return nullptr;
}

RunResultValue delayValue(const RunResultValue& planned, const RunResultValue& simulated) {
	if (!planned.available || !simulated.available)
		return {};
	return availableValue(simulated.value - planned.value);
}

TimetableValueStatus timetableValueStatus(const RunResultValue& planned, const RunResultValue& simulated) {
	if (planned.available)
		return simulated.available ? TimetableValueStatus::Available : TimetableValueStatus::NotReached;
	return simulated.available ? TimetableValueStatus::NoPlan : TimetableValueStatus::NoPlanAndNotReached;
}

bool coveredAndFinite(const std::vector<double>& values, int first, int last) {
	if (first < 0 || last < first || last >= static_cast<int>(values.size()))
		return false;
	for (int index = first; index <= last; ++index) {
		if (!std::isfinite(values[static_cast<std::size_t>(index)]))
			return false;
	}
	return true;
}

void addTotal(const RunResultValue& value, double& sum, bool& complete) {
	if (!value.available) {
		complete = false;
		return;
	}
	sum += value.value;
}

} // namespace

std::string hashSceneBundle(const std::string& bundlePath) {
	return hashBundle(absolutePath(bundlePath)).hash;
}

std::string hashSceneDirectory(const std::string& sceneDirectory) {
	return hashDirectory(absolutePath(sceneDirectory)).hash;
}

std::string hashSceneInputSnapshot(const std::string& snapshot) {
	return snapshot.empty() ? std::string() : hexDigest(QByteArray::fromStdString(snapshot));
}

RunInputProvenance captureSavedInput(const std::string& savedPath, const std::string& inputKind,
	bool dirty, const std::string& savedSha256) {
	RunInputProvenance result;
	result.kind = savedPath.empty() ? "unsaved" : inputKind;
	result.path = savedPath.empty() ? std::string() : absolutePath(savedPath).toStdString();
	result.dirty = dirty;
	if (savedPath.empty()) {
		result.status = "non-reproducible";
		result.reason = "input is unsaved";
		return result;
	}

	const SceneHashResult hash = inputKind == "bundle"
		? hashBundle(QString::fromStdString(result.path))
		: hashDirectory(QString::fromStdString(result.path));
	const bool changedOnDisk = !savedSha256.empty() && hash.hash != savedSha256;
	result.sha256 = changedOnDisk ? savedSha256 : hash.hash;
	if (dirty) {
		result.status = "non-reproducible";
		result.reason = "input is dirty";
		if (changedOnDisk)
			result.reason += "; saved input changed since it was loaded or saved";
		else if (!hash.reason.empty())
			result.reason += "; " + hash.reason;
		return result;
	}
	if (changedOnDisk) {
		result.status = "non-reproducible";
		result.reason = hash.hash.empty()
			? hash.reason
			: "saved input changed since it was loaded or saved";
		return result;
	}
	if (hash.hash.empty()) {
		result.status = "non-reproducible";
		result.reason = hash.reason.empty() ? "saved input is missing or unreadable" : hash.reason;
		return result;
	}
	if (savedSha256.empty()) {
		result.status = "non-reproducible";
		result.reason = "loaded input snapshot could not be verified";
		return result;
	}
	result.reproducible = true;
	result.status = "reproducible";
	return result;
}

std::string writeRunArtifactWithProvenance(const std::string& artifactPath,
	const std::string& artifactKind, const std::string& artifactBytes,
	const RunProvenance& run) {
	return writeArtifactWithSidecar(artifactPath, artifactBytes, [&]() {
		return writeSidecar(artifactPath, artifactKind, runJson(run));
	});
}

std::string writeDelayArtifactWithProvenance(const std::string& artifactPath,
	const std::string& artifactKind, const std::string& artifactBytes,
	const RunProvenance& baselineRun, const RunProvenance& scenarioRun) {
	const QJsonObject baseline = runJson(baselineRun);
	const QJsonObject scenario = runJson(scenarioRun);
	return writeArtifactWithSidecar(artifactPath, artifactBytes, [&]() {
		return writeSidecar(artifactPath, artifactKind, {}, &baseline, &scenario);
	});
}

std::vector<TimetableResultRow> buildTimetableResults(const std::vector<const Train*>& trains) {
	std::vector<TimetableResultRow> results;
	if (trains.empty())
		return results;

	for (const Train* trainPtr : trains) {
		if (!trainPtr || trainPtr->dormant())
			continue;
		const Train& train = *trainPtr;
		if (train.Stations.empty() || train.numStations <= 0)
			continue;
		const int stationCount = std::min(train.numStations, static_cast<int>(Train::kMaxTimetableStations));
		if (train.numStations > Train::kMaxTimetableStations) {
			std::cerr << "Timetable results for train " << train.trainDescription << " truncated to "
					  << Train::kMaxTimetableStations << " stations ("
					  << train.numStations - Train::kMaxTimetableStations << " later stops dropped)\n";
		}
		for (int stationIndex = 0; stationIndex < stationCount; ++stationIndex) {
			TimetableResultRow row;
			row.trainId = train.trainDescription;
			row.operatingCode = train.operatingCode;
			row.serviceId = train.serviceId;
			row.occurrence = train.serviceOccurrence;
			row.stationId = train.stationNameForArrivalStats(stationIndex);
			row.journeyIndex = stationIndex + 1;
			for (int previous = 0; previous <= stationIndex; ++previous) {
				if (train.stationNameForArrivalStats(previous) == row.stationId)
					++row.callIndex;
			}
			row.plannedArrivalSeconds = availableTimetableValue(train.ScheduledArrivals[stationIndex]);
			row.plannedDepartureSeconds = availableTimetableValue(train.ScheduledDepartures[stationIndex]);

			if (const TrainEvent* event = timetableEventForOccurrence(train, row.stationId, row.callIndex)) {
				row.simulatedArrivalSeconds = availableTimetableValue(event->Time);
				row.simulatedDepartureSeconds = availableTimetableValue(event->Time2);
			}
			row.arrivalDelaySeconds = delayValue(row.plannedArrivalSeconds, row.simulatedArrivalSeconds);
			row.departureDelaySeconds = delayValue(row.plannedDepartureSeconds, row.simulatedDepartureSeconds);
			row.arrivalStatus = timetableValueStatus(row.plannedArrivalSeconds, row.simulatedArrivalSeconds);
			row.departureStatus = timetableValueStatus(row.plannedDepartureSeconds, row.simulatedDepartureSeconds);
			results.push_back(std::move(row));
		}
	}
	return results;
}

RunResults buildRunResults(const std::vector<const Train*>& trains, double timestepSeconds,
	const std::vector<TrainLockup>& lockups) {
	RunResults results;
	results.lockups = lockups;
	if (trains.empty() || !std::isfinite(timestepSeconds))
		return results;

	const auto isLockedUpTrain = [&lockups](const std::string& trainId) {
		for (const TrainLockup& lockup : lockups)
			for (const LockupWait& wait : lockup.waits)
				if (wait.trainId == trainId)
					return true;
		return false;
	};

	results.trains.reserve(trains.size());
	for (const Train* trainPtr : trains) {
		if (!trainPtr || trainPtr->dormant())
			continue;
		const Train& train = *trainPtr;
		TrainRunResult row;
		row.trainId = train.trainDescription;
		row.operatingCode = train.operatingCode;
		row.serviceId = train.serviceId;
		row.occurrence = train.serviceOccurrence;
		row.standby = train.standby;
		row.performancePercent = train.servicePerformancePercent;
		row.hasConfiguredMaximumSpeed = train.hasConfiguredMaximumSpeed;
		row.configuredMaximumSpeedKmh = train.configuredMaximumSpeedKmh;
		row.compositionMaximumSpeedMs = train.compositionMaximumSpeedMs;
		row.appliedMaximumSpeedMs = train.appliedMaximumSpeedMs;
		row.appliedMaximumSpeedKmh = train.appliedMaximumSpeedKmh;
		row.directIncidentIds = train.directIncidentIds;
		if (!row.directIncidentIds.empty() && std::isfinite(train.firstDirectIncidentTime)
			&& train.firstDirectIncidentTime >= 0.0) {
			row.firstDirectIncidentTime = availableValue(train.firstDirectIncidentTime);
			row.firstDirectIncidentLocation = availableValue(train.firstDirectIncidentLocation);
		}
		if (train.onBoardPassengerSteps > 0) {
			row.peakOnBoardPassengers = availableValue(train.peakOnBoardPassengers);
			row.averageOnBoardPassengers = availableValue(
				static_cast<double>(train.onBoardPassengerStepSum) / train.onBoardPassengerSteps);
		}
		row.destinationTerminationRequested = train.destinationTerminationRequested;
		row.destinationTerminated = train.destinationTerminated;
		// Only a dispatching measure takes a train out of the run before it enters (applyMeasure).
		row.cancelledBeforeEntry = train.OutOfSimulation && train.earliestActiveTrajectoryIndex < 0;
		row.entranceDelaySeconds = train.EntranceDelay;
		row.entranceDelayStationId = train.entranceDelayStationId;
		row.formedFromTrainId = train.formedFrom;
		row.formedFromTrainIds = train.formedFromTrains;
		row.firstJourneyIndex = train.runStartStop + 1;
		row.lockedUp = !lockups.empty() && isLockedUpTrain(row.trainId);
		if (train.departureNotBefore >= 0.0) {
			row.turnaroundReadySeconds = availableValue(train.departureNotBefore);
			row.turnaroundDelaySeconds =
				turnaroundDelaySeconds(train.departureNotBefore, train.ScheduledDepartures[train.runStartStop], firstDepartureSeconds(train));
		}
		const int stopCount = std::min({train.numStations, static_cast<int>(Train::kMaxTimetableStations),
			static_cast<int>(train.Stations.size())});
		for (int stopIndex = 0; stopIndex < stopCount; ++stopIndex) {
			const double delta = train.StationDwellControlSeconds[stopIndex];
			if (delta < 0.0) {
				row.dwellWonSeconds += -delta;
				++row.dwellShortenedStops;
			} else if (delta > 0.0) {
				row.dwellAddedSeconds += delta;
				++row.dwellExtendedStops;
			}
		}

		const bool boundsInPositionSeries = train.earliestActiveTrajectoryIndex >= 0
			&& train.End_Time >= train.earliestActiveTrajectoryIndex
			&& train.End_Time < static_cast<int>(train.instant_spatial_position.size());
		const auto segments = boundsInPositionSeries
			? validTrajectorySegments(train.instant_spatial_position,
				  train.earliestActiveTrajectoryIndex, train.End_Time)
			: std::vector<TrajectorySegment>();

		if (!segments.empty() && std::isfinite(timestepSeconds)) {
			const int first = segments.front().first;
			const int last = segments.back().last;
			row.startSeconds = availableValue(trajectoryTimeSeconds(first, timestepSeconds));
			row.endSeconds = availableValue(trajectoryTimeSeconds(last, timestepSeconds));
			if (row.startSeconds.available && row.endSeconds.available)
				row.travelSeconds = availableValue(row.endSeconds.value - row.startSeconds.value);

			const bool energySeriesAvailable =
				coveredAndFinite(train.instant_train_power_consumption, first, last) && coveredAndFinite(train.instant_train_energy_consumption, first, last);
			if (energySeriesAvailable) {
				row.energyConsumedKWh = availableValue(energyMJKWh(train.TotalEnergyConsumed));
				row.energyWithRegenKWh = availableValue(energyMJKWh(train.TotalEnergyConsWithRegBrak));
				row.substationKWh = availableValue(energyMJKWh(train.TotalEnergySubstationRequest));
				row.substationWithRegenKWh = availableValue(energyMJKWh(train.TotalEnergySubstRequestWithRegBrak));
			}
		}

		results.trains.push_back(std::move(row));
	}

	double energyConsumed = 0.0;
	double energyWithRegen = 0.0;
	double substation = 0.0;
	double substationWithRegen = 0.0;
	double networkStart = std::numeric_limits<double>::infinity();
	double networkEnd = -std::numeric_limits<double>::infinity();
	bool networkTimesComplete = std::any_of(results.trains.begin(), results.trains.end(),
		[](const TrainRunResult& row) { return !row.cancelledBeforeEntry; });
	bool energyConsumedComplete = true;
	bool energyWithRegenComplete = true;
	bool substationComplete = true;
	bool substationWithRegenComplete = true;
	for (const TrainRunResult& row : results.trains) {
		if (row.cancelledBeforeEntry)
			continue;
		if (!row.startSeconds.available || !row.endSeconds.available || !row.travelSeconds.available) {
			networkTimesComplete = false;
		} else {
			networkStart = std::min(networkStart, row.startSeconds.value);
			networkEnd = std::max(networkEnd, row.endSeconds.value);
		}
		addTotal(row.energyConsumedKWh, energyConsumed, energyConsumedComplete);
		addTotal(row.energyWithRegenKWh, energyWithRegen, energyWithRegenComplete);
		addTotal(row.substationKWh, substation, substationComplete);
		addTotal(row.substationWithRegenKWh, substationWithRegen,
			substationWithRegenComplete);
		results.totalDwellWonSeconds += row.dwellWonSeconds;
		results.totalDwellAddedSeconds += row.dwellAddedSeconds;
		results.totalDwellShortenedStops += row.dwellShortenedStops;
		results.totalDwellExtendedStops += row.dwellExtendedStops;
	}
	if (networkTimesComplete) {
		results.networkStartSeconds = availableValue(networkStart);
		results.networkEndSeconds = availableValue(networkEnd);
		results.networkTravelSeconds = availableValue(networkEnd - networkStart);
	}
	if (energyConsumedComplete)
		results.energyConsumedKWh = availableValue(energyConsumed);
	if (energyWithRegenComplete)
		results.energyWithRegenKWh = availableValue(energyWithRegen);
	if (substationComplete)
		results.substationKWh = availableValue(substation);
	if (substationWithRegenComplete)
		results.substationWithRegenKWh = availableValue(substationWithRegen);
	// Of several trains that formed a train, the one whose arrival at the stop where it ended its run came last; only once the train
	// has a ready time, so not for a join that was never done.
	for (TrainRunResult& row : results.trains) {
		if (row.formedFromTrainIds.size() < 2 || !row.turnaroundReadySeconds.available)
			continue;
		double latest = -1.0;
		for (const std::string& id : row.formedFromTrainIds) {
			const auto found = std::find_if(trains.begin(), trains.end(), [&id](const Train* train) { return train && train->trainDescription == id; });
			if (found == trains.end())
				continue;
			const Train& from = **found;
			const int end = from.runEndStop >= 0 ? from.runEndStop : from.numStations - 1;
			const double arrival = end >= 0 ? from.StationArrivals[end] : -1.0;
			if (arrival > latest) {
				latest = arrival;
				row.readyAfterTrainId = id;
			}
		}
	}
	return results;
}

std::string directIncidentEvidenceText(const RunResults& results) {
	const auto withEvidence = std::count_if(results.trains.begin(), results.trains.end(),
		[](const TrainRunResult& train) { return !train.directIncidentIds.empty(); });
	return "Incidents acted on " + std::to_string(withEvidence) + " of " + std::to_string(results.trains.size())
		+ (results.trains.size() == 1 ? " train" : " trains");
}

std::string runOccurrencesText(int selected, int total, int selectedInPeriod) {
	std::string text = std::to_string(selected) + "/" + std::to_string(total) + " selected";
	if (selectedInPeriod != selected)
		text += ", " + std::to_string(selectedInPeriod) + " in the run period";
	return text;
}

bool hasFormedTrains(const RunResults& results) {
	return std::any_of(results.trains.begin(), results.trains.end(), [](const TrainRunResult& train) { return !train.formedFromTrainId.empty(); });
}
