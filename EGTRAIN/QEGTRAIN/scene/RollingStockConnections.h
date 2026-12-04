#ifndef ROLLING_STOCK_CONNECTIONS_H
#define ROLLING_STOCK_CONNECTIONS_H

#include "scene/SceneModel.h"

#include <cstddef>
#include <vector>

/// One expanded rolling stock connection between occurrences, at the station of the connection.
struct SceneRollingStockLink {
	std::size_t connection = 0; ///< Index of the connection in SceneModel::rollingStockConnections.
	int fromOccurrence = 1;		///< The occurrence of the connection's fromServiceId, counted from 1.
	int toOccurrence = 1;		///< The occurrence of its toServiceId that the train becomes, counted from 1.
	/// The least seconds from the arrival of A at the station to the departure of B (sceneConnectionTurnaroundSeconds).
	int turnaroundSeconds = 0;
	int part = 0; ///< Position counted from 1 at the front, or 0 when absent.
};

/// The links of one handover at a station, with its parts ordered from front to rear.
struct SceneRollingStockComponent {
	/// The number of arriving and leaving trains that the component joins.
	enum class Kind {
		Turnaround, ///< One arriving and one leaving train.
		Split,		///< One arriving and several leaving trains.
		Join,		///< Several arriving and one leaving train.
		Invalid		///< Several arriving and several leaving trains.
	};
	Kind kind = Kind::Turnaround;					   ///< Shape of the handover.
	std::vector<SceneServiceOccurrence> arriving = {}; ///< In part order for a join.
	std::vector<SceneServiceOccurrence> leaving = {};  ///< In part order for a split.
	std::vector<std::size_t> links = {};			   ///< Indices into the input links, in input order.
	int seconds = 0;								   ///< Longest resolved minimum time of its connections.
};

/// The connection override, or the scene default for kind. Invalid uses the turnaround default.
int sceneConnectionTurnaroundSeconds(const SceneModel& scene, const SceneRollingStockConnection& connection,
	SceneRollingStockComponent::Kind kind = SceneRollingStockComponent::Kind::Turnaround);

/// Groups arrival ends and departure starts separately, ordered by first link, with trains in part order.
std::vector<SceneRollingStockComponent> sceneRollingStockComponents(const SceneModel& scene,
	const std::vector<SceneRollingStockLink>& links);

/// The links of the rolling stock connections of scene in a run of durationSeconds (sceneServiceOccurrenceCount), in the order of
/// the connections and then of the occurrences of A. A connection whose services the scene does not have gives none, and so does
/// an occurrence of A that A does not have or whose partner B does not have. Validation reports those; the run, the validator
/// and the editor all take the links from here.
std::vector<SceneRollingStockLink> sceneRollingStockLinks(const SceneModel& scene, double durationSeconds);

#endif // ROLLING_STOCK_CONNECTIONS_H
