#include "editors/TimetableStops.h"

#include "scene/SceneModel.h"
#include "scene/StopInsertion.h"
#include "util/CsvWriter.h"
#include "util/TimeFormat.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

// How the stop at `position` resolves on the route once `stop` is added there or takes the place of the stop there.
SceneStopResolutionStatus draftResolution(const SceneModel& model, const SceneService& service, std::size_t position, bool adding, const SceneStop& stop) {
	SceneService candidate = service;
	if (adding)
		candidate.stops.insert(candidate.stops.begin() + position, stop);
	else
		candidate.stops[position] = stop;
	const auto resolutions = resolveSceneServiceStops(model, candidate, sceneServiceTraversal(model, candidate));
	return position < resolutions.size() ? resolutions[position].status : SceneStopResolutionStatus::UnresolvedRoute;
}

std::optional<double> plannedArrival(const SceneStop& stop) {
	return stop.hasPlannedArrival ? std::optional<double>(stop.plannedArrivalSeconds) : std::nullopt;
}

std::optional<double> plannedDeparture(const SceneStop& stop) {
	return stop.hasPlannedDeparture ? std::optional<double>(stop.plannedDepartureSeconds) : std::nullopt;
}

void setPlannedTimes(SceneStop& stop, const std::optional<double>& arrival, const std::optional<double>& departure) {
	stop.hasPlannedArrival = arrival.has_value();
	if (stop.hasPlannedArrival)
		stop.plannedArrivalSeconds = *arrival;
	stop.hasPlannedDeparture = departure.has_value();
	if (stop.hasPlannedDeparture)
		stop.plannedDepartureSeconds = *departure;
}

// Reads a planned time field into `value`, which is absent when the field has no text. False when the text does not parse.
bool parsePlannedField(const QString& text, bool clockMode, long long baseOffsetSeconds, std::optional<double>& value) {
	if (text.trimmed().isEmpty()) {
		value.reset();
		return true;
	}
	return parsePlannedTime(text.trimmed().toStdString(), clockMode, baseOffsetSeconds, value);
}

// Reads the dwell field into `value`, which stays as it is when the text still shows it. False when the text is not a
// finite number of 0 or more.
bool parseDwellField(const QString& text, double& value) {
	if (text.trimmed() == QString::fromStdString(csv::formatDouble(value)))
		return true;
	bool ok = false;
	const double dwell = text.trimmed().toDouble(&ok);
	if (!ok || !std::isfinite(dwell) || dwell < 0.0)
		return false;
	value = dwell;
	return true;
}

QString plannedTimeProblem(bool clockMode, const QString& field) {
	return clockMode ? QString("%1 must be a time such as 08:15:00, or +1d 00:10:00 for the next day.").arg(field)
					 : QString("%1 must be seconds after the base time, such as 120.").arg(field);
}

} // namespace

namespace TimetableStops {

long long baseTimeToSeconds(const std::string& hhmmss) {
	return sceneBaseTimeSeconds(hhmmss).value_or(0);
}

QString stationDisplayName(const SceneModel& model, const std::string& stationId) {
	return stationId.empty() ? QStringLiteral("(missing station)") : QString::fromStdString(sceneStationLabel(model, stationId));
}

QString stopResolutionText(SceneStopResolutionStatus status) {
	switch (status) {
		case SceneStopResolutionStatus::Resolved: return {};
		case SceneStopResolutionStatus::AmbiguousPlatform: return "Choose a platform: the route reaches more than one here.";
		case SceneStopResolutionStatus::OffRouteContext: return "Not on the route. The train does not stop here.";
		case SceneStopResolutionStatus::OutOfOrder: return "The route passes this station before the previous stop.";
		case SceneStopResolutionStatus::InvalidPlatform: return "The route does not use this platform.";
		case SceneStopResolutionStatus::UnknownStation: return "This station does not exist.";
		case SceneStopResolutionStatus::UnresolvedRoute: return "The route cannot be followed. Fix the route first.";
	}
	return {};
}

std::optional<DialogLayout::Severity> stopResolutionSeverity(SceneStopResolutionStatus status) {
	switch (status) {
		case SceneStopResolutionStatus::Resolved: return std::nullopt;
		case SceneStopResolutionStatus::AmbiguousPlatform:
		case SceneStopResolutionStatus::OffRouteContext:
		case SceneStopResolutionStatus::InvalidPlatform: return DialogLayout::Severity::Warning;
		case SceneStopResolutionStatus::OutOfOrder:
		case SceneStopResolutionStatus::UnknownStation:
		case SceneStopResolutionStatus::UnresolvedRoute: return DialogLayout::Severity::Error;
	}
	return DialogLayout::Severity::Error;
}

QString baseTimeText(const SceneModel& model, bool clockMode) {
	return clockMode ? QString()
					 : QString("Seconds after %1").arg(QString::fromStdString(model.baseTime.empty() ? std::string("00:00:00") : model.baseTime));
}

SceneRouteTraversal insertionVisits(const SceneModel& model, const SceneService& service, std::size_t position, std::string& problem) {
	const auto window = sceneStopInsertionWindow(model, service, position);
	problem = window.ok ? std::string() : window.problem;
	if (window.ok && window.visits.visits.empty())
		problem = "The route has no station here between the stops before and after.";
	return window.ok ? window.visits : SceneRouteTraversal();
}

std::vector<std::string> platformsAt(const SceneRouteTraversal& visits, const std::string& stationId) {
	std::vector<std::string> platforms;
	for (const SceneRouteVisit& visit : visits.visits)
		if (visit.stationId == stationId && !visit.platformId.empty()
			&& std::find(platforms.begin(), platforms.end(), visit.platformId) == platforms.end())
			platforms.push_back(visit.platformId);
	return platforms;
}

std::vector<ChoiceCellDelegate::Choice> stationChoices(const SceneModel& model, const SceneRouteTraversal& visits, const SceneStop& stop) {
	std::vector<std::string> stations;
	const auto offer = [&stations](const std::string& stationId) {
		if (!stationId.empty() && std::find(stations.begin(), stations.end(), stationId) == stations.end())
			stations.push_back(stationId);
	};
	for (const SceneRouteVisit& visit : visits.visits)
		offer(visit.stationId);
	offer(stop.stationId);
	if (stations.empty())
		stations.emplace_back();
	std::vector<ChoiceCellDelegate::Choice> choices;
	choices.reserve(stations.size());
	for (const std::string& stationId : stations)
		choices.push_back({stationDisplayName(model, stationId), QString::fromStdString(stationId)});
	return choices;
}

std::vector<ChoiceCellDelegate::Choice> platformChoices(const SceneRouteTraversal& visits, const SceneStop& stop, bool visitsKnown) {
	const std::vector<std::string> platforms = platformsAt(visits, stop.stationId);
	std::vector<ChoiceCellDelegate::Choice> choices = {{QStringLiteral("(no platform)"), QString()}};
	for (const std::string& platform : platforms)
		choices.push_back({QString::fromStdString(platform), QString::fromStdString(platform)});
	if (const QString platform = QString::fromStdString(stop.platformId);
		!platform.isEmpty() && std::find(platforms.begin(), platforms.end(), stop.platformId) == platforms.end())
		choices.push_back({visitsKnown ? platform + QStringLiteral(" (not on the route)") : platform, platform});
	return choices;
}

bool sameStop(const SceneStop& one, const SceneStop& other) {
	return one.stationId == other.stationId && one.platformId == other.platformId && one.dwellSeconds == other.dwellSeconds
		&& plannedArrival(one) == plannedArrival(other) && plannedDeparture(one) == plannedDeparture(other);
}

} // namespace TimetableStops

StopDraftFields stopDraftFields(const SceneStop& stop, bool clockMode, long long baseOffsetSeconds) {
	StopDraftFields fields;
	fields.arrivalText = QString::fromStdString(formatPlannedTime(plannedArrival(stop), clockMode, baseOffsetSeconds));
	fields.departureText = QString::fromStdString(formatPlannedTime(plannedDeparture(stop), clockMode, baseOffsetSeconds));
	fields.dwellText = QString::fromStdString(csv::formatDouble(stop.dwellSeconds));
	fields.clockMode = clockMode;
	fields.baseOffsetSeconds = baseOffsetSeconds;
	return fields;
}

StopDraftCheck validateStopDraft(const SceneModel& model, const SceneService& service, std::size_t position, bool adding,
	const SceneStop& draft, const StopDraftFields& fields) {
	StopDraftCheck check;
	const auto problem = [&check](const QString& message, StopDraftField field) {
		check.message = message;
		check.field = field;
		return check;
	};
	if (adding) {
		std::string windowProblem;
		TimetableStops::insertionVisits(model, service, position, windowProblem);
		if (!windowProblem.empty())
			return problem(QString::fromStdString(windowProblem), StopDraftField::Position);
	}
	std::optional<double> arrival = plannedArrival(draft);
	std::optional<double> departure = plannedDeparture(draft);
	if (!parsePlannedField(fields.arrivalText, fields.clockMode, fields.baseOffsetSeconds, arrival))
		return problem(plannedTimeProblem(fields.clockMode, "Planned arrival"), StopDraftField::PlannedArrival);
	if (!parsePlannedField(fields.departureText, fields.clockMode, fields.baseOffsetSeconds, departure))
		return problem(plannedTimeProblem(fields.clockMode, "Planned departure"), StopDraftField::PlannedDeparture);
	double dwell = draft.dwellSeconds;
	if (!parseDwellField(fields.dwellText, dwell))
		return problem("Minimum dwell must be 0 or more seconds.", StopDraftField::Dwell);
	const bool changedAssignment = adding || draft.stationId != service.stops[position].stationId
		|| draft.platformId != service.stops[position].platformId;
	if (changedAssignment && draft.stationId.empty())
		return problem("Choose a station for this timetable stop.", StopDraftField::Station);
	if (changedAssignment && draftResolution(model, service, position, adding, draft) == SceneStopResolutionStatus::AmbiguousPlatform)
		return problem(TimetableStops::stopResolutionText(SceneStopResolutionStatus::AmbiguousPlatform), StopDraftField::Platform);
	SceneStop stop = draft;
	setPlannedTimes(stop, arrival, departure);
	stop.dwellSeconds = dwell;
	if (adding) {
		SceneService inserted = service;
		const auto result = insertSceneStop(model, inserted, position, stop);
		if (!result.inserted)
			return problem(QString::fromStdString(result.error), StopDraftField::None);
	}
	check.ok = true;
	check.stop = std::move(stop);
	return check;
}
