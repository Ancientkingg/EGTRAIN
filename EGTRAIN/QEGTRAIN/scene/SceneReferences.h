#ifndef SCENE_REFERENCES_H
#define SCENE_REFERENCES_H

#include "scene/SceneModel.h"

#include <string>
#include <vector>

// What still uses an entity, and how a rename reaches the entities that refer to it. The rename functions
// rewrite the references only; the caller renames the entity itself.

/// One description per use of the entity `id`, in the order found, for the message that blocks a delete. Empty
/// when nothing uses it. `facet` is an infrastructure table ("tracks", "nodes", "blocks", "connections",
/// "stations", "platforms", "signals", "routes") or one of "train_unit", "composition", "service" and "timetable" (a
/// timetable variant). The other infrastructure tables are not used by anything. `scope` is the id of the station that
/// holds a platform.
std::vector<std::string> sceneDirectDeleteConsumers(const SceneModel& model, const std::string& facet,
	const std::string& id, const std::string& scope = {});

/// A section reference names one block or connection, optionally wrapped as `@id@...`, or several of them joined
/// by '/'. This returns the ids in it, from parseSectionReferencePart; a part that names no block adds none.
std::vector<std::string> sceneBlockReferenceComponents(const std::string& reference);
/// `reference` with every component `oldId` replaced by `newId`.
std::string sceneRewriteBlockReference(const std::string& reference, const std::string& oldId,
	const std::string& newId);

/// Rewrites the track id in the nodes, arcs, blocks and signalling areas that sit on the track.
void sceneRewriteTrackReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the node id in arc and connection endpoints and platform nodes.
void sceneRewriteNodeReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the block id in routes, block dependencies, single-track restrictions, station boundaries,
/// signal-failure incident targets and protected sections of signals.
void sceneRewriteBlockReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the station id in stops, entrance delays, the stations of measures and of the transitions of timetable switches, rolling
/// stock connections and transfer connections, the stations of dwell control, and passenger journeys and legs.
void sceneRewriteStationReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the platform id in the stops at the platform of that station.
void sceneRewritePlatformReferences(SceneModel& model, const std::string& stationId, const std::string& oldId,
	const std::string& newId);
/// Stops at the platform move with it when the platform moves to another station.
void sceneMovePlatformReferences(SceneModel& model, const std::string& platformId,
	const std::string& fromStationId, const std::string& toStationId);
/// Rewrites the signal id in signal-failure incident targets.
void sceneRewriteSignalReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the route id in the route of services.
void sceneRewriteRouteReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the train unit id in the units of compositions.
void sceneRewriteTrainUnitReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the composition id in the composition of services.
void sceneRewriteCompositionReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the service id in entrance delays, train-breakdown incident targets, measures, the transitions of timetable switches,
/// passenger legs, the services that couple virtually, the services of dwell control, the minimum dwell exceptions of stations, the
/// services of rolling stock and transfer connections and the services that timetable variants replace.
void sceneRewriteServiceReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the timetable variant id in the timetable of services and in the timetable switches of scenarios.
void sceneRewriteTimetableReferences(SceneModel& model, const std::string& oldId, const std::string& newId);
/// Rewrites the scenario id in defaultScenarioId.
void sceneRewriteScenarioReferences(SceneModel& model, const std::string& oldId, const std::string& newId);

/// The train unit with this id, or null. The pointer points into the model.
const SceneTrainUnit* sceneTrainUnitById(const SceneModel& model, const std::string& id);

#endif // SCENE_REFERENCES_H
