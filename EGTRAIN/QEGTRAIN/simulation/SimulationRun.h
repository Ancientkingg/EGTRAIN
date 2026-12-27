#ifndef SIMULATIONRUN_H
#define SIMULATIONRUN_H

#include "simulation/DispatchMeasures.h"
#include "simulation/InitialParameters.h"
#include "simulation/Infrastructure.h"
#include "simulation/NumberGenerator.h"
#include "simulation/PassengerFlow.h"
#include "simulation/PassengerHistory.h"
#include "simulation/PassengerJourneys.h"
#include "simulation/PassengerNames.h"
#include "simulation/PassengerResults.h"
#include "simulation/Passengers.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/Signalling.h"
#include "simulation/TrainLockup.h"

#include <list>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

/// The infrastructure and the routes that the scene builder makes: the tracks, connections and stations of the network, its block
/// sections and detection sections, the single-track data and the routes of the trains.
///
/// The arrays of tracks, connections and stations get their size from the scene when the builder starts a build and nothing resizes
/// them after that, so the elements of a built infrastructure and the buffers that they hold stay where they are until the infrastructure is reset or replaced. A build that fails
/// puts the earlier infrastructure back as it was. The canvas keeps Node* and Arc* into the tracks and Connections* into the
/// connections, a section keeps TDS* into the detection sections, and the station boundaries keep Section* into the sections. These
/// pointers are valid until the next reset or build, so the window removes its items first.
struct RunInfrastructure {
	/// The tracks, sized by the builder to the tracks of the scene (numTrackLines).
	std::vector<BlockSet> blockSets;
	/// The connections between tracks, sized by the builder to the connections of the scene (numConnections).
	std::vector<Connections> connections;
	/// The stations, sized by the builder to the stations of the scene (numStations).
	std::vector<Stations> stations;
	int numTrackLines = 0;	///< Number of tracks in use.
	int numConnections = 0; ///< Number of connections in use.
	int numStations = 0;	///< Number of stations in use.

	/// The block sections of the network, sized once per scene by the builder.
	std::vector<Section> sections;
	/// Number of block sections.
	int numBlocks = 0;
	/// The track detection sections. The block sections point into this list.
	std::list<TDS> detectionSections;
	/// The recorded events of the infrastructure elements.
	std::list<InfraEvent> infraEvents;
	/// Set when createBlockConn needs more sections than the builder planned.
	bool derivedSectionsExceedPlan = false;

	/// The single-track limits (first plain block ID, last plain block ID, protected block ID at the first end, protected block ID at
	/// the last end).
	std::vector<std::tuple<std::string, std::string, std::string, std::string>> singleTrackLimits;
	/// The direction in which a train holds each limit. While a train is in the section of limit l, the section is closed to trains
	/// of the opposite direction: singleTrackHeld[l] is +1 when a train on a non-reversed route holds it, -1 for a reversed route,
	/// 0 when it is free. Routes against the holder see it as occupied.
	std::vector<int> singleTrackHeld;
	/// The pending reservations of each limit. Pending entries reserve before their last braking opportunity; forward wins
	/// simultaneous requests on a free zone.
	std::vector<std::vector<SingleTrackReservation>> singleTrackReservations;
	/// The zones of the limits on the routes, derived on first use by singleTrackZone. The index is limit * route count + route.
	std::vector<SingleTrackZone> singleTrackZones;
	/// The numbers of limits and of routes for which singleTrackZones was derived. A change in either derives the zones again.
	std::size_t singleTrackZoneLimits = 0, singleTrackZoneRoutes = 0; ///< See singleTrackZoneLimits.
	/// 1 for a route on which any limit has a zone.
	std::vector<char> singleTrackRouteZone;
	/// True once singleTrackZones has been derived.
	bool singleTrackZonesDerived = false;
	/// For each limit and route (index limit * route count + route): the index on the route of the first section that its trains
	/// must not enter at this step, because a train of the other direction holds the zone or uses the way out of the zone toward
	/// this route (SingleTrackZone::waitBefore); -1 for none. The zone itself is then closed to the route too.
	/// updateSingleTrackLocks sets it.
	std::vector<int> singleTrackClosures;
	/// By train index: 1 for a train that waits to enter the network and stays out of it at this step, because it would find no
	/// room after its first single-track zone and stand on the way out of that zone. updateSingleTrackLocks sets it.
	std::vector<char> singleTrackKeptOut;
	/// For each limit and route (index limit * route count + route): the indices of the trains that stand on the way out of the
	/// zone toward the route, or cannot stop before it any more, for the routes in use and those of the trains that wait for a
	/// pending handover. updateSingleTrackLocks sets it.
	std::vector<std::vector<int>> singleTrackWayOutTrains;
	/// The station entrance sections.
	std::vector<StationBoundarySection> stationBoundaries;

	/// The routes of the scene, in the order of the scene.
	std::vector<Route> routes;
	/// Number of routes.
	int numRoutes = 0;
	/// A number for each distinct section ID of the routes, counted from 0, so that the signalling step marks the occupied and
	/// connected sections by number and reads the marks of each route by number. numberRouteSections() fills it.
	std::unordered_map<std::string, int> sectionIdNumbers;
	/// For each route, the number of the ID of each of its sections. numberRouteSections() fills it.
	std::vector<std::vector<int>> routeSectionNumbers;
	/// Parsed identity of each diverging switch section ID of the run, keyed by section ID. numberRouteSections() fills it;
	/// connectedSectionIdentity() reads it and falls back to parsing an ID not in the table.
	std::unordered_map<std::string, ConnectedSectionIdentity> connectedSectionIdentities;

	/// Numbers the section IDs of the routes and caches the parsed diverging switch section identities again.
	/// setUpRoutesFromScene calls it once the routes are built. Code that changes the routes or the ID of a route section
	/// afterwards calls it before the next signalling step, so the tables never describe other routes.
	void numberRouteSections();
	/// Parsed identity of a diverging switch section ID, or nullptr when id is not one. Uses connectedSectionIdentities when
	/// the ID is in the table and falls back to parseConnectedSectionIdentity into fallback otherwise.
	const ConnectedSectionIdentity* connectedSectionIdentity(const std::string& id, ConnectedSectionIdentity& fallback) const;
	/// Returns every member to the state of a new object.
	void reset();
};

/// The state that one simulation run builds up and that the next run must not see.
///
/// The routines of the simulation library take the run that they work on as a parameter, and the
/// member functions of a train reach it through Train::run_, which the operations builder sets.
///
/// The process has one run, defaultRun(). It has a fixed address, so reset() clears every member in
/// place. The window reads the run through DispatchController::run(), which gives the same run; a test
/// that calls the builders itself passes it defaultRun() or a run of its own. DispatchController::prepareScene
/// clears it with reset(), builds a run apart from it and puts the finished run in its place with adopt(). A scene
/// with errors leaves it cleared, the infrastructure included. DispatchController::runSimulation then steps the run
/// on the thread of the run and adds the results, which stay until the next scene is prepared. A member that is added
/// here must be cleared in reset(), or in resetInfrastructure() when it belongs to the
/// infrastructure, and a member that points at another member needs a line in adopt().
///
/// Besides the run, the simulation uses this process-wide state: initial_variables (the options, which the operations
/// builder reads and writes and prepareScene copies into settings), the controller simulation, SimulationWorker::active(),
/// and the constants timestep (1 s), signalCode1 and signalCode2.
struct SimulationRun {
	/// The settings of the run: a copy of initial_variables that DispatchController::prepareScene takes once the scene is built. It holds
	/// the output folder and the buffer time and running time recovery of the run. A change to initial_variables after that does not
	/// reach the run.
	InitialParameters settings{0};

	/// IDs of the block sections that trains occupy. The signalling routines fill the list during a step and the step clears it.
	std::list<std::string> blocksOccupied;
	/// IDs of the block sections connected to the occupied ones, filled and cleared like blocksOccupied.
	std::list<std::string> blocksConnected;
	/// Movement authorities of the current step: those of levels 3 and 4, and the failed signals at every level.
	std::list<MovementAuthority> etcsMa;
	/// The step whose train positions and speeds the authorities in etcsMa hold (ReportAllTrainPositionsToRBC), or -1 when no step
	/// has reported them, as for authorities that a test sets by hand.
	int etcsMaStep = -1;

	/// Incidents of the selected scenario.
	std::vector<SimulationIncident> incidents;
	/// The dispatching measures of the selected scenario, in the order of their times.
	std::vector<DispatchMeasure> measures;
	/// The index in measures of the first one that applyDueMeasures has not applied yet.
	std::size_t nextMeasure = 0;
	/// Every measure that the run applied, from the scenario or by hand, in the order in which they took effect.
	std::vector<AppliedMeasure> appliedMeasures;
	/// The breakdowns that have ended the run of a train (applyBreakdownRunEnds), as pairs of the index of the breakdown in
	/// incidents and the index of the train in trains, so that each acts on a train once.
	std::vector<std::pair<std::size_t, std::size_t>> breakdownRunEnds;
	/// The rolling stock handovers of the run, one for each linked pair of trains of the scene rolling stock connections, in the
	/// order of the connections and their occurrences. Train::continuesIn and Train::formedIn index it.
	std::vector<RollingStockHandover> handovers;
	/// The transfer connections of the scene, one for each pair of trains that they pair, in the order of the trains that wait
	/// (RunTransferConnection::connecting). holdConnections holds those trains for their feeders.
	std::vector<RunTransferConnection> transferConnections;
	/// The timetable switches of the selected scenario, in its order, with the trains that each changes. applyTimetableSwitches
	/// applies them.
	std::vector<RunTimetableSwitch> timetableSwitches;

	/// Step of each virtual coupling notice of the run, in seconds from the start of the run.
	std::vector<int> vcMsgTimestep;
	/// Train of each virtual coupling notice.
	std::vector<std::string> vcMsgTrain;
	/// Text of each virtual coupling notice.
	std::vector<std::string> vcMsgText;

	/// The platforms of the network.
	std::list<StationPlatform> platforms;
	/// Number of platforms.
	int numPlatforms = 0;
	/// The passengers of the run.
	std::list<Passenger> passengers;
	/// Number of passengers.
	int numPassengers = 0;
	/// The names of the passengers: those that the case gives and the seed of the others. The operations builder sets it with
	/// the passengers, and reset() clears it.
	PassengerNames passengerNames;
	/// Looks passengers up by ID. An index describes its list only while the list keeps its elements, so reset()
	/// clears it with the list.
	PassengerIndex passengerIndex;
	/// Looks platforms up by ID. The rule of passengerIndex applies.
	PlatformIndex platformIndex;
	/// Where the passengers are: the journeys about to start, the passengers on board and those waiting at the platforms. The
	/// passenger step builds it from the passengers when it first needs it, and reset() and adopt() empty it.
	PassengerFlow passengerFlow;
	/// The router of the run and what the passenger step needs to plan journeys on it. Built when the step first needs it, and
	/// reset() and adopt() empty it with passengerFlow.
	PassengerJourneys passengerJourneys;
	/// What the passenger step counted at each call of a train at a stop, for StationStops.txt. reset() and adopt() empty it
	/// with passengerFlow.
	StopCallLog stopCalls;
	/// What happened to each passenger during the run, for PassengerEvents.txt and the windows. The passenger step starts it with
	/// passengerFlow, on when settings.passengerHistory is, and reset() and adopt() empty it with passengerFlow.
	PassengerHistory passengerHistory;
	/// The passenger totals of each station since the start of the run, by station name; emptied with passengerHistory.
	std::unordered_map<std::string, StationPlanTotals> stationPlanTotals;

	/// Statistics over the trains of the input delay, the entrance delay plus the station disturbances, in seconds.
	DelayStats totalInputDelays;
	/// Statistics over the trains of the entrance delay that the scenario sets, in seconds.
	DelayStats entranceInputDelays;
	/// Statistics over the trains of the station disturbances, in seconds. Nothing sets a disturbance, so they are 0.
	DelayStats disturbanceInput;
	/// Delay statistics at the final stop of every train, which the files show under kFinalStationName.
	DelayStats finalStation;

	/// The trains of the scene. The operations builder creates the vector once per build with
	/// exactly the trains of the scene, and it does not grow while the trains are live.
	std::vector<Train> trains;
	/// Number of trains.
	int numTrains = 0;
	/// The index in trains of each trainDescription. The operations builder fills it with trains, and reset() empties it.
	std::unordered_map<std::string, int> trainIndex;
	/// The train of trains with this trainDescription, or null. Looks in trainIndex first and searches trains when the index does
	/// not name that train, as for trains that a test sets by hand.
	const Train* trainNamed(const std::string& description) const;

	/// The draws of the passenger sampling. The operations builder seeds it from initial_variables.randomSeed.
	NumberGenerator numberGenerator{kDefaultRandomSeed};

	/// Signalling system delay in seconds (set to x-1 to get x seconds delay, accounting for timestep). The signalling reads the
	/// positions of the trains this many whole steps back. Nothing in the program sets it, so a run keeps 0.
	double signallingDelay = 0;
	/// Time of the steps in seconds as clock() measures it, summed over the run.
	double compTimeEgtrain = 0;
	/// Written to the computing times file next to compTimeEgtrain. Nothing in the program sets it, so it stays 0.
	double compTimeRoma = 0;

	/// The infrastructure and the routes. The scene builder replaces them, and the previous ones stay in place until then.
	RunInfrastructure infra;

	/// Mutual wait cycles of two or more trains that held for at least kLockupThresholdSeconds during the run.
	std::vector<TrainLockup> lockups;
	/// Per-run tracker and section occupation cache used by detectLockups across steps; emptied by reset() and adopt().
	LockupTracker lockupTracker;

	/// Returns every member except the infrastructure to the state of a new run.
	void reset();
	/// Returns the infrastructure to the state of a new run.
	void resetInfrastructure();
	/// Replaces every member by that of a run that the builders have filled. The lists and vectors move, so
	/// their elements stay where they are and the pointers between the elements stay valid. The trains are
	/// pointed at this run and the indexes are built again for the lists of this run. The staged run is left
	/// without contents and is not used again.
	void adopt(SimulationRun&& staged);
};

/// The run of the process. Its address never changes.
SimulationRun& defaultRun();

/// The X position in kilometres of a point of the train at step t, as Train::trainXPosition gives it, for a train that is read and
/// not changed. The point lies wagon * train_length / (number_of_wagons + 1) metres behind the head, so wagon 0 is the head and
/// wagon number_of_wagons + 1 the tail. Returns -1 when the point is on no section of the route.
double trainXPositionOf(const Train& train, int t, int wagon = 0);

// These two read the route of the train, so they are defined here and not in RollingStock.h.
inline bool Train::obeysAuthority(const MovementAuthority& authority) const {
	return authority.type != AuthorityKind::SignalFailure
		|| (authority.ReversedDirection == run_->infra.routes[indexOfRoute].reversed_direction
			&& (authority.routeIndex < 0 || authority.routeIndex == indexOfRoute));
}

inline bool Train::isInTheWay(const MovementAuthority& authority) const {
	const bool sameDirection = authority.ReversedDirection == run_->infra.routes[indexOfRoute].reversed_direction;
	return obeysAuthority(authority)
		&& (authority.type != AuthorityKind::TrainEnd || authority.typePart == (sameDirection ? AuthorityTrainEnd::Tale : AuthorityTrainEnd::Front));
}

inline double Train::authorityRoutePosition(const MovementAuthority& authority, const Section& section) const {
	return run_->infra.routes[indexOfRoute].reversed_direction
		? section.GeoXBegNode - authority.AbsPosEoA + section.start_node.X * 1000
		: authority.AbsPosEoA + section.movedMetres();
}

#endif // SIMULATIONRUN_H
