#ifndef FAST_ENGINE_H
#define FAST_ENGINE_H

#include "fast/FastModel.h"
#include "fast/FastState.h"

namespace fast {

/// The phases of runSimulationStep (simulation/Simulation.cpp), in its order. Each fast phase takes the state that the phase
/// before left and gives the one of the reference after the same phase, bit for bit.
enum class Phase {
	Operations,			  ///< applyDueMeasures to updateJoinApproaches. FastOperations.cpp
	PassengersEnter,	  ///< enterPassengersAndRefreshPlatforms. FastPassengers.cpp
	Trains,				  ///< The movement loop over the trains. FastMotion.cpp, FastBraking.cpp, FastEntrance.cpp
	PassengersAtStops,	  ///< simulateTrainPassengerInteractions. FastPassengers.cpp
	Connections,		  ///< holdConnections. FastOperations.cpp
	Occupation,			  ///< Clears the authorities, Occupy_Block_Sections_Of_Route. FastOccupation.cpp
	Failures,			  ///< Apply_Signal_Failures_Mixed_Signalling. FastSignalling.cpp
	SingleTrackAuthorities, ///< Apply_Single_Track_Authorities_Mixed_Signalling. FastSignalling.cpp
	Positions,			  ///< ReportAllTrainPositionsToRBC. FastMovingBlock.cpp
	StationAreas,		  ///< protectStationAreas. FastSignalling.cpp
	Release,			  ///< releaseMixedSignallingSystem. FastSignalling.cpp
	Activate,			  ///< activateMixedSignallingSystem. FastSignalling.cpp
	Unlock,				  ///< unlockDoubleSwitches and clearing the lists of the sections. FastSignalling.cpp
	Count
};
const char* phaseName(Phase phase);

void stepOperations(const FastModel& model, FastState& state, int t);
void stepPassengersEnter(const FastModel& model, FastState& state, int t);
void stepTrains(const FastModel& model, FastState& state, int t);
void stepPassengersAtStops(const FastModel& model, FastState& state, int t);
void stepConnections(const FastModel& model, FastState& state, int t);
void stepOccupation(const FastModel& model, FastState& state, int t);
void stepFailures(const FastModel& model, FastState& state, int t);
void stepSingleTrackAuthorities(const FastModel& model, FastState& state, int t);
void stepPositions(const FastModel& model, FastState& state, int t);
void stepStationAreas(const FastModel& model, FastState& state, int t);
void stepRelease(const FastModel& model, FastState& state, int t);
void stepActivate(const FastModel& model, FastState& state, int t);
void stepUnlock(const FastModel& model, FastState& state, int t);

void runPhase(Phase phase, const FastModel& model, FastState& state, int t);

/// One step, every phase.
void fastStep(const FastModel& model, FastState& state, int t);

} // namespace fast

#endif // FAST_ENGINE_H
