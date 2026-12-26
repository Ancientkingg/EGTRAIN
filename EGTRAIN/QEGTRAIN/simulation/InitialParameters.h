#ifndef INITIALPARAMETERS_H
#define INITIALPARAMETERS_H

#include "scene/PassengerDefaults.h"
#include "scene/PassengerDwellModel.h"
#include "scene/SafetyMargin.h"
#include "scene/SignallingLevel.h"

#include <array>
#include <string>
#include <vector>

/// The default seed of the run generator.
constexpr unsigned long kDefaultRandomSeed = 789350715;

/// The options of the process: the command line, the values of the scene that was built last and the live stream.
///
/// The process holds one object, the global initial_variables (declared in RollingStock.h). main and the window write it,
/// and buildOperationsFromScene writes the values of the scene into it when a build succeeds. DispatchController::prepareScene
/// copies it into SimulationRun::settings, and the run reads only that copy.
class InitialParameters {
public:
	/// Name of the scene that was built last, or of the case study that set_case chose before that. Empty when no case is chosen.
	std::string name;
	/// The turnaround in seconds of a short turn that gives none: the default_turnaround_seconds of the scene that was built last.
	int defaultTurnaroundSeconds;
	/// Base time of the scene in seconds since midnight. Step t of a run is at startingSimulationTime + t seconds since midnight.
	int startingSimulationTime;
	/// True when the process shows the window (-g 1), false for a run without a window (-g 0).
	bool GUI;
	/// Shows the passengers in the window (-pax, or the passenger view of the window). With it on, every step refreshes the waiting list of every platform.
	bool PAX_GUI = false;
	/// Length of the run in seconds. Steps t run from 0 while t < times, so with the step of 1 s it is also the number of steps.
	/// It is the value of -h when durationOverride is set, and otherwise the duration of the scene once it is built.
	double times;
	/// Number of tracks of the scene that was built last. The window shows it in its ready message.
	int numTrackLines;
	/// Number of routes of the scene that was built last. The window shows it in its ready message.
	int N_Routes;
	/// Set to 0 by the operations builder. Nothing else reads it.
	int num_OrderLists;
	/// The buffer time of the blocking times in seconds: the value of -b, or else the buffer time of the scene rounded to whole
	/// seconds, or 0.
	double bufferTime;
	/// The running time recovery in percent: the value of -c, or else the recovery time of the scene rounded to a whole number, or 0.
	double recoveryTimePercentage;
	/// The most transfers a plan of a live passenger journey may use (simulation_settings.passenger_max_transfers, 0 to 10).
	int passengerMaxTransfers = kDefaultPassengerMaxTransfers;
	/// Walking time in seconds per platform number of difference between two platforms of a station
	/// (simulation_settings.passenger_walking_seconds_per_platform, 0 to 600).
	int passengerWalkingSecondsPerPlatform = kDefaultPassengerWalkingSeconds;
	/// The delay in seconds up to which passengers plan on the planned times of a train without a speed limit
	/// (simulation_settings.passenger_late_threshold_seconds, 0 to 3600).
	int passengerLateThresholdSeconds = kDefaultPassengerLateThresholdSeconds;
	/// The seconds that a passenger with no train to its destination waits on the platform before it leaves the network
	/// (simulation_settings.passenger_no_route_wait_seconds, 0 to 86400); 0 leaves at once.
	int passengerNoRouteWaitSeconds = kDefaultPassengerNoRouteWaitSeconds;
	/// The average mass in kg of a passenger, which the mass of the train includes while the passenger is on board
	/// (simulation_settings.passenger_mass_kg, 0 to 200); 0 leaves the passengers out.
	double passengerMassKg = kDefaultPassengerMassKg;
	/// Whether the brakes of the trains adapt to the load, so that a train with passengers keeps the braking deceleration of its
	/// empty units instead of their brake force (simulation_settings.passenger_brakes_adapt_to_load).
	bool passengerBrakesAdaptToLoad = false;
	/// The arrival pattern of demand passengers (simulation_settings.passenger_demand_arrivals, "even" or "random").
	std::string passengerDemandArrivals = "even";
	/// Whether platform passenger capacity holds arriving passengers at the station entrance
	/// (simulation_settings.passenger_platform_capacity_limit).
	bool passengerPlatformCapacityLimit = false;
	/// Records the events of every passenger and writes PassengerEvents.txt (simulation_settings.passenger_history "on", or
	/// --passenger-history).
	bool passengerHistory = true;
	/// Whether automatic dwell control shortens dwells of late trains and extends dwells of bunched trains
	/// (simulation_settings.dwell_control).
	bool dwellControl = false;
	/// The weight of a second on board of a train in the route choice of passengers (simulation_settings.passenger_in_vehicle_weight).
	double passengerInVehicleWeight = kDefaultPassengerInVehicleWeight;
	/// The weight of a second of waiting on a platform in the route choice of passengers (simulation_settings.passenger_waiting_weight).
	double passengerWaitingWeight = kDefaultPassengerWaitingWeight;
	/// The weight of a second of walking between two platforms in the route choice of passengers
	/// (simulation_settings.passenger_walking_weight).
	double passengerWalkingWeight = kDefaultPassengerWalkingWeight;
	/// The cost in seconds of each transfer in the route choice of passengers (simulation_settings.passenger_transfer_penalty_seconds).
	double passengerTransferPenaltySeconds = kDefaultPassengerTransferPenaltySeconds;
	/// The factor on the in-vehicle weight on a crowded train in the route choice of passengers
	/// (simulation_settings.passenger_crowding_weight).
	double passengerCrowdingWeight = kDefaultPassengerCrowdingWeight;
	/// The coefficients beta0 to beta7 of the passenger dwell model of every train (simulation_settings.passenger_dwell_coefficients).
	std::array<double, kPassengerDwellCoefficientCount> passengerDwellCoefficients = kDefaultPassengerDwellCoefficients;
	/// The platform occupancy rate above which the dwell model counts the platform as crowded
	/// (simulation_settings.passenger_platform_crowding_threshold).
	double passengerPlatformCrowdingThreshold = kDefaultPassengerPlatformCrowdingThreshold;
	/// The on-board occupancy rate above which the dwell model counts the train as crowded
	/// (simulation_settings.passenger_onboard_crowding_threshold).
	double passengerOnboardCrowdingThreshold = kDefaultPassengerOnboardCrowdingThreshold;
	/// The boarding passengers of a car above which the dwell model counts the car as crowded
	/// (simulation_settings.passenger_car_boarding_threshold).
	int passengerCarBoardingThreshold = kDefaultPassengerCarBoardingThreshold;
	/// The distance in metres to the end of authority of the train ahead within which a train couples virtually, and the lead
	/// beyond which a coupled train leaves the following mode (simulation_settings.virtual_coupling_distance_m).
	double virtualCouplingDistanceM = 30;
	/// The difference in speed in m/s below which a train couples virtually (simulation_settings.virtual_coupling_speed_tolerance_ms).
	double virtualCouplingSpeedToleranceMs = 0.278;
	/// The margin in metres of the ends of authority that the trains report at levels 3 and 4
	/// (simulation_settings.end_of_authority_margin_m).
	double endOfAuthorityMarginM = 50;
	/// The safety margin that a train at level 3 or 4 keeps behind the tail of the train ahead, with endOfAuthorityMarginM as its
	/// minimum (simulation_settings.safety_margin_kind and the other keys that start with safety_margin). The control delay is a
	/// value of each train (Train::controlDelaySeconds).
	SafetyMarginRule safetyMargin;
	/// The services whose trains may couple virtually, sorted and without repeats (simulation_settings.virtual_coupling_services).
	/// Empty lets every train couple.
	std::vector<std::string> virtualCouplingServices;
	/// Minimum dwell time in seconds when dwell control shortens a late train's dwell
	/// (simulation_settings.dwell_control_min_s).
	double dwellControlMinSeconds = 20.0;
	/// Maximum hold time in seconds added after the model dwell when dwell control extends a dwell
	/// (simulation_settings.dwell_control_max_hold_s).
	double dwellControlMaxHoldSeconds = 60.0;
	/// Fraction of the scheduled headway below which dwell control holds a train
	/// (simulation_settings.dwell_control_headway_fraction).
	double dwellControlHeadwayFraction = 0.8;
	/// Arrival lateness in seconds above which dwell control may shorten a train's dwell
	/// (simulation_settings.dwell_control_late_threshold_s).
	double dwellControlLateThresholdSeconds = 60.0;
	/// A folder of legacy input files. main clears it before a run, and nothing in the program reads it.
	std::string InputMainFolder;
	/// Folder that a run writes its output files to. prepareScene sets it to the folder chosen in the window, if any, and to
	/// "Output" when it is empty.
	std::string OutputMainFolder;
	/// True when the case was named on the command line (-n, --scene or a file to open), or later in the window. The window then
	/// does not open the case chooser at startup.
	bool nArgProvided = false;
	/// True when -h gave times. The operations builder then keeps times instead of the duration of the scene.
	bool durationOverride = false;
	/// True when -b gave bufferTime. The operations builder then keeps it.
	bool bufferTimeOverride = false;
	/// True when -c gave recoveryTimePercentage. The operations builder then keeps it.
	bool recoveryTimeOverride = false;
	/// True when --passenger-history gave passengerHistory. The operations builder then keeps it.
	bool passengerHistoryOverride = false;
	/// Nothing reads this flag.
	bool enabled_log = true;
	/// Nothing reads this flag.
	bool log_to_file = true;
	/// Writes the per-train files in TEMP and TrainTrajectories/TrainPathDiagram.txt (--detailed-trajectories).
	bool exportDetailedTrajectories = false;
	/// Seeds the passenger sampling of a run (--seed, 1 to kMaxRandomSeed). Equal seeds give equal runs.
	unsigned long randomSeed = kDefaultRandomSeed;
	/// The change of the moving-block levels that prepareScene applies to the signalling areas of every run it builds
	/// (--signalling-level-override). The scene keeps its own levels.
	SignallingLevelOverride signallingLevelOverride = SignallingLevelOverride::None;
	/// The live stream (--live): the port of its state socket, 0 for a free port, or -1 when the stream is off.
	int livePort = -1;
	/// A state frame for every liveEvery-th step (--live-every).
	int liveEvery = 1;
	/// The stream also takes requests (--live-commands).
	bool liveCommands = false;

	/// Sets the numbers to 0 and GUI to true. A caseStudy above 0 is chosen with set_case.
	explicit InitialParameters(int caseStudy);
	/// Sets name to that of case study caseStudy: 1 Netherlands, 2 Paimpol, 3 Copenhagen, 4 Milano_Brescia,
	/// 5 Assignment_Gvc_Gdg_Ut. Another number clears name and logs a warning.
	void set_case(int caseStudy);
};

#endif
