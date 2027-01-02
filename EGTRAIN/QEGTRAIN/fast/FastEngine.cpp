#include "fast/FastEngine.h"

namespace fast {

const char* phaseName(Phase phase) {
	static const char* const names[] = {"operations", "passengers_enter", "trains", "passengers_at_stops", "connections", "occupation",
		"failures", "single_track_authorities", "positions", "station_areas", "release", "activate", "unlock"};
	return names[static_cast<int>(phase)];
}

void runPhase(Phase phase, const FastModel& model, FastState& state, int t) {
	switch (phase) {
	case Phase::Operations: return stepOperations(model, state, t);
	case Phase::PassengersEnter: return stepPassengersEnter(model, state, t);
	case Phase::Trains: return stepTrains(model, state, t);
	case Phase::PassengersAtStops: return stepPassengersAtStops(model, state, t);
	case Phase::Connections: return stepConnections(model, state, t);
	case Phase::Occupation: return stepOccupation(model, state, t);
	case Phase::Failures: return stepFailures(model, state, t);
	case Phase::SingleTrackAuthorities: return stepSingleTrackAuthorities(model, state, t);
	case Phase::Positions: return stepPositions(model, state, t);
	case Phase::StationAreas: return stepStationAreas(model, state, t);
	case Phase::Release: return stepRelease(model, state, t);
	case Phase::Activate: return stepActivate(model, state, t);
	case Phase::Unlock: return stepUnlock(model, state, t);
	case Phase::Count: break;
	}
}

void fastStep(const FastModel& model, FastState& state, int t) {
	state.step = t;
	for (int phase = 0; phase < static_cast<int>(Phase::Count); ++phase)
		runPhase(static_cast<Phase>(phase), model, state, t);
}

} // namespace fast
