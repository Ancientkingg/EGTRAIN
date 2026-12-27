#ifndef COMPLETEDRUNDATA_H
#define COMPLETEDRUNDATA_H

#include "diagrams/BlockingTimeDiagram.h"
#include "diagrams/RouteDiagramCoordinates.h"
#include "diagrams/RunResults.h"
#include "scene/PassengerDwellModel.h"
#include "scene/SectionLabels.h"
#include "simulation/PassengerHistory.h"
#include "simulation/TrainSeparation.h"
#include "util/TrajectoryUtil.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Route;
struct SceneMeasure;
struct SceneModel;
struct SimulationRun;

// A finished run as plain values. It holds nothing of the simulation, so a window can show and export it
// after another run has replaced the simulation state. Only captureCompletedRun reads the simulation.

/// The time frame of the run.
struct CompletedRunSettings {
	double timestepSeconds = 1.0;														  ///< Length of one step in seconds
	double horizonSteps = 0.0;															  ///< Number of timesteps of the run
	long long startOffsetSeconds = 0;													  ///< Clock time of second 0, in seconds since midnight
	std::string caseName;																  ///< Name of the scene that was run
	double passengerOnboardCrowdingThreshold = kDefaultPassengerOnboardCrowdingThreshold; ///< On-board occupancy rate above which a train is crowded
	bool transferConnections = false;													  ///< True when the run had transfer connections, whose hold totals the Run Results dock shows
	bool hasPassengers = false;															  ///< True when the run simulated passengers
	bool dwellControl = false;															  ///< True when automatic dwell control was enabled for the run
	bool movingBlock = false;															  ///< True when a section of the run had level 3 or 4

	/// Length of the run in seconds.
	double horizonSeconds() const { return horizonSteps * timestepSeconds; }
};

/// The samples of one train over its active range. A series holds the samples from firstSample on and ends where
/// the train's own series ended, so a sample the train did not record is absent, not zero.
struct CompletedTrajectory {
	static constexpr std::uint32_t kNoBlock = 0xFFFFFFFFu; ///< What blockAt returns for a sample with no recorded block entry

	int firstSample = 0;					 ///< Sample index (step of the run) of the first element of every series
	std::vector<double> position;			 ///< Head position along the route of the train, in m
	std::vector<double> speed;				 ///< m/s
	std::vector<double> power;				 ///< W
	std::vector<double> energy;				 ///< MJ
	std::vector<double> effort;				 ///< Tractive effort at the wheel, in N
	std::vector<std::uint32_t> block;		 ///< Index into CompletedRunData::blockNames, or kNoBlock
	std::vector<TrajectorySegment> segments; ///< Runs of valid position samples, as sample indices

	/// The value of `series` at a sample index, or empty when the series has no such sample.
	std::optional<double> at(const std::vector<double>& series, int sample) const {
		const long long offset = static_cast<long long>(sample) - firstSample;
		if (offset < 0 || offset >= static_cast<long long>(series.size()))
			return std::nullopt;
		return series[static_cast<std::size_t>(offset)];
	}
	/// The block index at a sample index, or kNoBlock when there is none.
	std::uint32_t blockAt(int sample) const {
		const long long offset = static_cast<long long>(sample) - firstSample;
		return offset < 0 || offset >= static_cast<long long>(block.size()) ? kNoBlock : block[static_cast<std::size_t>(offset)];
	}
};

/// One stop of a train, in service order.
struct CompletedStop {
	std::string station;					///< Name used by the arrival statistics
	std::string nodeId;						///< Scene node of the stop
	double routeX = 0.0;					///< Route abscissa of the stop node in km
	double routePositionMeters = -1.0;		///< Position on the route in m, -1 when the station is not on the route
	double scheduledArrival = 0.0;			///< Planned arrival in seconds of the run, negative when the stop has none
	double scheduledDeparture = 0.0;		///< Planned departure in seconds of the run, negative when the stop has none
	bool stopped = false;					///< True when the train stood at this stop during the run
	double standStartSeconds = -1.0;		///< First step the train stood at this stop, in seconds of the run, negative when it did not stop
	bool hasStopCall = false;				///< True when the passenger step recorded counts for this stop
	int boarded = 0;						///< Passengers who boarded during the call
	int alighted = 0;						///< Passengers who alighted during the call
	int leftBehind = 0;						///< Passengers refused during the call
	int loadAfter = 0;						///< Passengers on board after the call, the load on the section after it
	std::vector<std::string> routeBlockIds; ///< Ids of the route's block sections that hold the station

	/// Whether the station lies on the route, within the allowed block sections when any are given.
	bool onRoute(const std::vector<std::string>& allowedBlockIds = {}) const {
		if (allowedBlockIds.empty())
			return !routeBlockIds.empty();
		return std::any_of(routeBlockIds.begin(), routeBlockIds.end(), [&allowedBlockIds](const std::string& id) {
			return std::find(allowedBlockIds.begin(), allowedBlockIds.end(), id) != allowedBlockIds.end();
		});
	}
};

/// One train of the run: its identity, blocking times, stops and recorded samples.
struct CompletedTrain {
	std::string trainId;				 ///< Name of the train in the run
	std::string operatingCode;			 ///< Operating code of the service
	std::string serviceId;				 ///< Scene service that the train runs
	int serviceOccurrence = 1;			 ///< Occurrence of the service, from 1
	int routeIndex = -1;				 ///< Index into CompletedRunData::routes, or out of range
	std::string routeId;				 ///< Id of the route of the train
	double scheduledDepartureTime = 0.0; ///< Scheduled entry of the service occurrence, in seconds of the run
	/// Step before the first step in which the train moves, in seconds of the run. 0 when the blocking-time
	/// stage has not set it.
	int runStartTime = 0;
	int passengerCapacity = 0;						  ///< Maximum passengers on board (Train::MAX_OnBoard_Passengers)
	std::vector<BlockingTimeDiagramInput> blockTimes; ///< Blocking times of the train, as Train::BlockTime holds them
	std::vector<CompletedStop> stops;				  ///< In service order
	CompletedTrajectory trajectory;					  ///< Recorded samples
	/// The steps in which the train had a train ahead at level 3 or 4 (trainSeparations), whose index is that in
	/// CompletedRunData::trains.
	std::vector<SeparationSample> separations = {};
};

/// One route of the run.
struct CompletedRoute {
	std::string id;						   ///< Route id
	std::string corridor;				   ///< Corridor name, empty when the route has none
	bool reversedDirection = false;		   ///< True when trains run opposite to the route definition direction
	std::vector<BlockSectionInput> blocks; ///< In route order
	RouteDiagramPath path;				   ///< Nodes of the route, with the stations of the scene
};

/// The finished run that the result windows show and export.
struct CompletedRunData {
	CompletedRunSettings settings;							  ///< Time frame of the run
	std::vector<std::string> blockNames;					  ///< Names of the blocks that the trajectories refer to
	std::vector<CompletedTrain> trains;						  ///< In run order
	std::vector<CompletedRoute> routes;						  ///< In the order of the simulation's routes
	RunResults results;										  ///< Run Results table
	std::vector<TimetableResultRow> timetable;				  ///< Planned and simulated times of every stop
	RunProvenance provenance;								  ///< Inputs and settings of the run, for the export sidecars
	SceneSectionLabels sectionLabels;						  ///< Labels of the sections of the scene that was run, for the windows
	PassengerRunSummary passengerSummary;					  ///< Aggregate passenger figures of the run (zero when settings.hasPassengers is false)
	std::vector<OriginDestinationSummary> originDestinations; ///< Per-OD passenger statistics of the run (empty when settings.hasPassengers is false)
	/// One record for each passenger journey of the run (passengerJourneyRecords), empty when settings.hasPassengers is false or the
	/// run has no timetable switch.
	std::vector<PassengerJourneyRecord> passengerJourneys = {};
	/// The timetable switches of the run (SimulationRun::timetableSwitches) with the trains that each changed; empty for a run without one.
	std::vector<TimetableSwitchResult> timetableSwitches = {};
	/// A line for each dispatching measure that the run applied, from its scenario and by hand, in the order in which they took
	/// effect (appliedMeasureText in simulation/DispatchMeasures.h).
	std::vector<std::string> measureLines;
	/// A measure of the run changed the run of a train (measureChangedTrain), so the run cannot be the delay baseline.
	bool measuresChangedATrain = false;
	/// The connections that the transfer connections of the run held (countConnectionHolds in simulation/DispatchMeasures.h).
	int connectionsHeld = 0;
	/// The transferring passengers who boarded a train that held a connection for them.
	int connectionHoldPassengers = 0;
	/// The measures that were taken by hand during the run, as measures of a scenario of the scene that was run
	/// (byHandSceneMeasures), or null when there were none. Save measures to scenario adds them; any edit of the scene discards
	/// the results first. The list is shared, so that this header needs no scene header, which the files that include it after
	/// Qt could not include.
	std::shared_ptr<const std::vector<SceneMeasure>> byHandMeasures;
	/// What each passenger did during the run, for the replay and the passenger windows. Empty when settings.hasPassengers is false or
	/// the run kept no history (simulation_settings.passenger_history off).
	CompletedPassengerHistory passengerHistory;

	/// True when routeIndex indexes routes.
	bool hasRoute(int routeIndex) const { return routeIndex >= 0 && routeIndex < static_cast<int>(routes.size()); }
};

/// The route as the nodes of its path, with the stations of the scene when it is given.
RouteDiagramPath routeDiagramPath(const Route& route, const SceneModel* scene);
/// The block sections of the route in route order, with their ends in km on the route and in geo X, and whether each
/// holds a diverging switch.
std::vector<BlockSectionInput> blockSectionInputsForRoute(const Route& route);

/// Copies the finished run out of the simulation. The scene gives the route nodes their station names and the sections
/// their labels, and may be null.
/// `startOffsetSeconds` is the clock time of second 0, in seconds since midnight.
CompletedRunData captureCompletedRun(const SimulationRun& run, const SceneModel* scene, long long startOffsetSeconds,
	const RunProvenance& provenance);

#endif // COMPLETEDRUNDATA_H
