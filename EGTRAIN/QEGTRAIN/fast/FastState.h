#ifndef FAST_STATE_H
#define FAST_STATE_H

#include "fast/FastModel.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fast {

/// A MovementAuthority with numbers for its IDs.
struct AuthorityS {
	int section = -1; ///< BSID.
	AuthorityKind kind = AuthorityKind::None;
	AuthorityTrainEnd part = AuthorityTrainEnd::None;
	bool reversed = false;
	bool passedOn = false;
	double absolute = -1;	 ///< AbsPosEoA.
	double relative = -1;	 ///< RelativePosEoA.
	double fromSection = -1; ///< EoA_Dist_From_BSID_Beg.
	int who = -1;			 ///< FastModel::descriptions number of TrainInfo.trainDescription.
	double position = -10000, speed = -1, acceleration = -10000;
	int currentSection = -1, nextSection = -1;
	int route = -1; ///< routeIndex.
};

struct StopS {
	int stepStopped = 0;		///< Stations[s].StepStopped.
	double stopTime = 0;		///< Stations[s].StopTime.
	double scheduledArrival = -1, scheduledDeparture = -1;
	double arrival = -1, standStart = -1, departure = -1;
	int arrivalName = -1;
};

struct TrainS {
	// The step before (t - 1) and this step (t) of the instant_* arrays. beginStep shifts them.
	double headBefore = 0, speedBefore = 0;
	double head = 0, speed = 0;
	double power = 0, powerBefore = 0, effort = 0, energy = 0, energyBefore = 0;
	int sectionUnderHead = -1; ///< instant_block_section_occupied at t.

	double departureTime = 0;
	double departureNotBefore = -1;
	double startX = 0;
	int entrySection = 0;
	bool entered = false, out = false; ///< CanEnter and OutOfSimulation.
	int entries = 0;				   ///< counter2.
	int endTime = -1;
	int firstActive = -1; ///< earliestActiveTrajectoryIndex.

	double massFactor = 0, tractionUnitMass = 0, wagonMass = 0, mass = 0, deceleration = 0; ///< setPassengerMass writes them.

	int temp = 0, stop = 0, counter = 0;
	int branch = 0; ///< stepBranch.
	bool gradientException = false;
	double targetX = 0, targetV = 0;			 ///< Xobmin and Vobmin.
	double previousX = 0, previousV = 0;		 ///< previousXob and previousVob.
	double currentX = 0, currentV = 0;			 ///< currentXob and currentVob.
	int planSteps = -1;							 ///< BrakStep. The plan holds planSteps + 1 states.
	std::vector<double> planHead, planSpeed;	 ///< Sbrak and Vbrak up to BrakStep.
	double ownStop = 0;
	bool ownStopIsAuthority = false;
	double fixedAuthorityEnd = 0;
	double leastBraking = 0;

	bool brakingForAuthority = false; ///< BrakingForEoA.
	bool stoppedForAuthority = false; ///< IsTrainStoppedForEoA.
	bool stopsForTrainAhead = false;
	AuthorityS lastReceived, lastStoppedAt, coupleAt;

	// Virtual coupling
	bool coupling = false, following = false, decoupling = false;
	int followingSteps = 0;
	int leader = -1; ///< descriptions number of LeadingTrainInFollowingMode.
	bool growingMarginTarget = false;
	double extraMarginApplied = 0, speedMarginFloor = 0, brakingMarginFloor = 0;
	double coupledPositionError = 0;

	// The section of the head as locateHead copied it: Bs
	int underSection = -1;	 ///< Index on the route, -1 before the first locateHead.
	double underCode = 270;	 ///< Bs.code
	SignalState underAspect = SignalState::Green;

	// Stops
	std::vector<StopS> stops;
	bool atServiceStop = false;
	int currentStop = -1, currentPlatform = -1, currentPlatformNumber = 0;

	// Operations
	int runEndStop = -1, runStartStop = 0;
	double runEndStandUntil = 0;
	int shortCallStop = -1;
	double shortCallMetres = 0;
	int partAhead = -1, joinPartner = -1;
	double joinStand = 0, joinCapFrom = 0;
	bool joinApproachClear = false, joinApproachLatched = false;
	bool leftAtStop = false, standby = false;
	int continuesIn = -1, formedIn = -1;
	std::vector<int> takeover; ///< takeoverSectionIds.
	int connectionHold = -1, connectionHeldStop = -1, connectionReadyStep = -1;
	bool terminationRequested = false, terminated = false;

	int onBoard = 0;
};

struct ReservationS {
	int train = -1, route = -1;
	double departure = 0, origin = 0, destination = 0, from = 0, to = 0;
};

/// Everything that a run changes.
struct FastState {
	int step = -1;
	std::vector<TrainS> trains;

	// By index in FastModel::routeSections: what the signalling writes
	std::vector<double> code;
	std::vector<SignalState> aspect;
	std::vector<double> signalLimit; ///< signalSpeedLimit, the same on every arc of a section.
	std::vector<double> endSpeed;	 ///< speedInBraking of the last arc.

	/// blocksOccupied and blocksConnected in the order of the lists, with a mark for each section number.
	std::vector<int> occupied, connected;
	std::vector<std::uint8_t> isOccupied, isConnected;

	std::vector<AuthorityS> authorities; ///< etcsMa in its order.
	int authoritiesStep = -1;

	// Single-track zones
	std::vector<int> held;					///< singleTrackHeld.
	std::vector<int> closures;				///< singleTrackClosures.
	std::vector<std::uint8_t> keptOut;		///< singleTrackKeptOut.
	std::vector<std::vector<int>> wayOutTrains; ///< singleTrackWayOutTrains.
	std::vector<std::vector<ReservationS>> reservations;

	// Operations
	std::vector<int> handoverStates; ///< RollingStockHandover::state.

	void occupy(int id) {
		if (!isOccupied[static_cast<std::size_t>(id)]) {
			isOccupied[static_cast<std::size_t>(id)] = 1;
			occupied.push_back(id);
		}
	}
	void connect(int id) {
		if (!isConnected[static_cast<std::size_t>(id)]) {
			isConnected[static_cast<std::size_t>(id)] = 1;
			connected.push_back(id);
		}
	}
};

/// The state of run after step t (or, before the first step, with t = -1).
void captureFastState(const SimulationRun& run, const FastModel& model, int t, FastState& state);

/// The first differences between the two states, one a line, or an empty text when every field has the same bits.
std::string describeDifference(const FastModel& model, const FastState& expected, const FastState& actual, int most = 8);

} // namespace fast

#endif // FAST_STATE_H
