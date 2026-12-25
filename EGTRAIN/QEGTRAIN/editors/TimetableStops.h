#pragma once

// SceneDocument.h first: it includes the scene model, which has a member named signals, with the signals keyword of Qt
// undefined, so SectionInventory.h below finds the model included.
#include "editors/SceneDocument.h"
#include "editors/ChoiceCellDelegate.h"
#include "scene/SectionInventory.h"
#include "widgets/DialogLayout.h"

#include <QString>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

/// What the timetable table shows of a scene, and what a stop can be.
namespace TimetableStops {
/// Seconds since midnight of an "hh:mm:ss" base time; 0 when the text is empty or not a time of day.
long long baseTimeToSeconds(const std::string& hhmmss);
/// The name of a station, or its id when it has no name. A station that the scene does not have shows its id, and an empty
/// id shows "(missing station)".
QString stationDisplayName(const SceneModel& model, const std::string& stationId);
/// What is wrong with a stop on its route; empty for a stop that is on it.
QString stopResolutionText(SceneStopResolutionStatus status);
/// How serious that is: a warning when the platform or the route context needs a look, an error when the stop has no place
/// on the route, and nothing for a stop that is on it.
std::optional<DialogLayout::Severity> stopResolutionSeverity(SceneStopResolutionStatus status);
/// The line that names the base time while planned times show as seconds after it; empty for clock times.
QString baseTimeText(const SceneModel& model, bool clockMode);
/// The route visits at which a new stop at `position` can be, and in `problem` why there are none.
SceneRouteTraversal insertionVisits(const SceneModel& model, const SceneService& service, std::size_t position, std::string& problem);
/// The platforms that `visits` reach at the station, in the order of the route.
std::vector<std::string> platformsAt(const SceneRouteTraversal& visits, const std::string& stationId);
/// The stations that a stop with `visits` can choose: those of the visits in the order of the route, and after them the
/// station that the stop has when it is not one of them. A stop that can choose none has "(missing station)" without an id.
std::vector<ChoiceCellDelegate::Choice> stationChoices(const SceneModel& model, const SceneRouteTraversal& visits, const SceneStop& stop);
/// The platforms that a stop with `visits` can choose at its station: "(no platform)" without an id, platformsAt(), and
/// after them the platform that the stop has when it is not one of them. It is marked as not on the route when `visitsKnown`.
std::vector<ChoiceCellDelegate::Choice> platformChoices(const SceneRouteTraversal& visits, const SceneStop& stop, bool visitsKnown);
/// Whether two stops are the same in all that the scene keeps of them.
bool sameStop(const SceneStop& one, const SceneStop& other);
} // namespace TimetableStops

/// The field of a stop that a problem of validateStopDraft() belongs to.
enum class StopDraftField {
	None,			  ///< No field: the stop does not fit the timetable as a whole.
	Position,		  ///< The position of an added stop, which offers no station.
	PlannedArrival,	  ///< The planned arrival.
	PlannedDeparture, ///< The planned departure.
	Dwell,			  ///< The minimum dwell.
	Station,		  ///< The station.
	Platform		  ///< The platform.
};

/// The planned times and the dwell of a stop as they are typed.
struct StopDraftFields {
	QString arrivalText;			 ///< The text of the planned arrival; empty for a stop without one.
	QString departureText;			 ///< The text of the planned departure; empty for a stop without one.
	QString dwellText;				 ///< The text of the minimum dwell, in seconds.
	bool clockMode = false;			 ///< The planned times are clock times rather than seconds after the base time.
	long long baseOffsetSeconds = 0; ///< The base time in seconds since midnight.
};

/// The fields that show the planned times and the dwell of `stop`.
StopDraftFields stopDraftFields(const SceneStop& stop, bool clockMode, long long baseOffsetSeconds);

/// What validateStopDraft() found: the finished stop, or the first problem with its message and its field.
struct StopDraftCheck {
	bool ok = false;							 ///< True when the stop can be taken.
	SceneStop stop;								 ///< The draft with the planned times and the dwell of the fields, when ok.
	QString message;							 ///< The message of the problem, when not ok.
	StopDraftField field = StopDraftField::None; ///< The field of the problem, when not ok.
};

/// Checks a stop that is edited or added in this order: an added stop at a `position` that offers no station, the planned
/// arrival and departure, which must parse unless their text is empty, the dwell, a finite number of 0 or more, the
/// station, and a platform that is ambiguous on the route. An added stop is then inserted with insertSceneStop() into a
/// copy of `service`, and a refusal is the last problem. `draft` holds the station and the platform. A time or a dwell whose
/// text still shows the one of `draft` is kept as it is, and the station and the platform of an edited stop are checked
/// only when they differ from the stop at `position` of `service`, so what was wrong before does not keep another value
/// out. `service` is not changed.
StopDraftCheck validateStopDraft(const SceneModel& model, const SceneService& service, std::size_t position, bool adding,
	const SceneStop& draft, const StopDraftFields& fields);
