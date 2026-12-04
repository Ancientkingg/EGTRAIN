#ifndef ROLLING_STOCK_CONNECTIONS_H
#define ROLLING_STOCK_CONNECTIONS_H

#include "scene/SceneModel.h"

#include <cstddef>
#include <vector>

/// One handover of a train that a rolling stock connection makes in a run: an occurrence of service A continues as an
/// occurrence of service B at the station of the connection.
struct SceneRollingStockLink {
	std::size_t connection = 0; ///< Index of the connection in SceneModel::rollingStockConnections.
	int fromOccurrence = 1;		///< The occurrence of the connection's fromServiceId, counted from 1.
	int toOccurrence = 1;		///< The occurrence of its toServiceId that the train becomes, counted from 1.
	/// The least seconds from the arrival of A at the station to the departure of B (sceneConnectionTurnaroundSeconds).
	int turnaroundSeconds = 0;
};

/// The turnaround of connection: its min_turnaround_seconds when given, otherwise the default_turnaround_seconds of the scene.
int sceneConnectionTurnaroundSeconds(const SceneModel& scene, const SceneRollingStockConnection& connection);

/// The links of the rolling stock connections of scene in a run of durationSeconds (sceneServiceOccurrenceCount), in the order of
/// the connections and then of the occurrences of A. A connection whose services the scene does not have gives none, and so does
/// an occurrence of A that A does not have or whose partner B does not have. Validation reports those; the run, the validator
/// and the editor all take the links from here.
std::vector<SceneRollingStockLink> sceneRollingStockLinks(const SceneModel& scene, double durationSeconds);

#endif // ROLLING_STOCK_CONNECTIONS_H
