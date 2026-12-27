#ifndef SCENEMODEL_H
#define SCENEMODEL_H

#include "scene/PassengerDefaults.h"
#include "scene/PassengerDwellModel.h"
#include "scene/SafetyMargin.h"
#include "scene/SceneDiagnostic.h"
#include <array>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

/// The newest schema_version of scene.json that this application reads and writes. Schema 5 is schema 4 with dwell control that
/// acts only on some services or at some stations, which releases that read only schema 1 to 4 would run on every train at every
/// station, with the kind "dynamic" of safety margin, which they do not know and whose settings they would drop on a save, and with
/// the settings of the passenger mass in a case with passengers and the signalling level and the kind of safety margin of a scenario,
/// which they would drop without a message.
inline constexpr int kCurrentSceneSchemaVersion = 5;
/// The schema_version of a case with the keys of schema 4 and without those of schema 5. Schema 4 is schema 3 with the timetable
/// variants of services.json, which releases that read only schema 1 to 3 would run as regular services, and its transfer
/// connections, which they would drop without a message.
inline constexpr int kTimetableVariantsSceneSchemaVersion = 4;
/// The schema_version of a case with the keys of schema 3 and without those of schema 4 or 5. Schema 3 is schema 2 with the minimum
/// dwell of stations, the rolling stock connections and standby services of services.json, the kinds "time_gap" and
/// "relative_braking" of safety margin and the short turns of scenarios.json, which releases that read only schema 1 or 2 would
/// drop without a message or refuse.
inline constexpr int kMinimumDwellSceneSchemaVersion = 3;
/// The schema_version of a case with the measures of scenarios or the end_at_station of breakdowns and without the keys of
/// schema 3 to 5: schema 1 with those keys, which releases that read only schema 1 would drop without a message.
inline constexpr int kMeasuresSceneSchemaVersion = 2;
/// The oldest schema_version that this application reads as current. It writes this version for a case without the keys of the
/// newer versions, so that older releases still open every case that they can keep whole.
inline constexpr int kOldestCurrentSceneSchemaVersion = 1;

/// True for a schema_version from kOldestCurrentSceneSchemaVersion to kCurrentSceneSchemaVersion.
constexpr bool isCurrentSceneSchemaVersion(int version) {
	return version >= kOldestCurrentSceneSchemaVersion && version <= kCurrentSceneSchemaVersion;
}
/// The bundle_version of an .egscene bundle that this application reads and writes.
inline constexpr int kCurrentSceneBundleVersion = 1;

/// The coupling distance of virtual coupling in metres when the scene gives no value.
inline constexpr double kDefaultVirtualCouplingDistanceM = 30.0;
/// The smallest value of simulation_settings.virtual_coupling_distance_m.
inline constexpr double kMinVirtualCouplingDistanceM = 1.0;
/// The largest value of simulation_settings.virtual_coupling_distance_m.
inline constexpr double kMaxVirtualCouplingDistanceM = 500.0;
/// The speed tolerance of virtual coupling in m/s (1 km/h) when the scene gives no value.
inline constexpr double kDefaultVirtualCouplingSpeedToleranceMs = 0.278;
/// The smallest value of simulation_settings.virtual_coupling_speed_tolerance_ms.
inline constexpr double kMinVirtualCouplingSpeedToleranceMs = 0.01;
/// The largest value of simulation_settings.virtual_coupling_speed_tolerance_ms.
inline constexpr double kMaxVirtualCouplingSpeedToleranceMs = 10.0;
/// The margin in metres of the ends of authority that trains report at levels 3 and 4 when the scene gives no value.
inline constexpr double kDefaultEndOfAuthorityMarginM = 50.0;
/// The smallest value of simulation_settings.end_of_authority_margin_m.
inline constexpr double kMinEndOfAuthorityMarginM = 1.0;
/// The largest value of simulation_settings.end_of_authority_margin_m.
inline constexpr double kMaxEndOfAuthorityMarginM = 500.0;
/// The longest wait in seconds of a train that holds a transfer connection when neither the connection nor the scene gives one.
inline constexpr int kDefaultConnectionHoldMaxSeconds = 180;
/// The largest value of simulation_settings.connection_hold_max_s and of the max_wait_seconds of a transfer connection.
inline constexpr int kMaxConnectionHoldMaxSeconds = 3600;
/// The arrival pattern of demand passengers when the scene gives no value ("even").
inline constexpr const char* kDefaultPassengerDemandArrivals = "even";
/// Whether a run records the passenger history when the scene gives no value ("on").
inline constexpr const char* kDefaultPassengerHistory = "on";

/// The largest minimum_dwell_seconds of a station (one day).
inline constexpr int kMaxStationMinimumDwellSeconds = 86400;
/// The least time in seconds from the arrival of a train to its departure as the service it continues as, when neither the
/// connection nor the scene gives one (7 minutes).
inline constexpr int kDefaultTurnaroundSeconds = 420;
/// The default minimum time in seconds for uncoupling a split.
inline constexpr int kDefaultSplitSeconds = 180;
/// The default minimum time in seconds for coupling a join.
inline constexpr int kDefaultJoinSeconds = 300;
/// The largest default turnaround, split or join time, and min_turnaround_seconds override of a connection.
inline constexpr int kMaxTurnaroundSeconds = 86400;

/// The default minimum dwell time in seconds when dwell control shortens a late train's dwell.
inline constexpr double kDefaultDwellControlMinSeconds = 20.0;
/// The smallest value of simulation_settings.dwell_control_min_s, dwell_control_max_hold_s and dwell_control_late_threshold_s.
inline constexpr double kMinDwellControlSeconds = 0.0;
/// The largest value of simulation_settings.dwell_control_min_s, dwell_control_max_hold_s and dwell_control_late_threshold_s.
inline constexpr double kMaxDwellControlSeconds = 3600.0;
/// The default maximum hold time in seconds when dwell control extends a dwell for headway spacing.
inline constexpr double kDefaultDwellControlMaxHoldSeconds = 60.0;
/// The default fraction of the scheduled headway below which dwell control holds a train (0 to 1).
inline constexpr double kDefaultDwellControlHeadwayFraction = 0.8;
/// The default arrival lateness in seconds above which dwell control may shorten a train's dwell.
inline constexpr double kDefaultDwellControlLateThresholdSeconds = 60.0;

/// The simulation_settings of scene.json. Each value counts only when its has* flag is set.
struct SceneSimulationSettings {
	bool hasDuration = false;		  ///< True when duration_seconds is given.
	double durationSeconds = 0.0;	  ///< Length of a run in seconds, counted from the base time.
	bool hasBufferTime = false;		  ///< True when buffer_time_seconds is given.
	double bufferTimeSeconds = 0.0;	  ///< Buffer time in seconds, rounded to whole seconds for the blocking times.
	bool hasRecoveryTime = false;	  ///< True when recovery_time_percent is given.
	double recoveryTimePercent = 0.0; ///< Recovery time in percent, rounded to a whole percent for the blocking times.
	/// The most transfers that a passenger journey without legs, or with legs that cannot be followed, may plan
	/// (passenger_max_transfers, 0 to 10). Always counts; the scene file holds it only when it differs from the default.
	int passengerMaxTransfers = kDefaultPassengerMaxTransfers;
	/// The walking time in seconds per platform number of difference between two platforms of a station
	/// (passenger_walking_seconds_per_platform, 0 to 600). Always counts; the scene file holds it only when it differs from the
	/// default.
	int passengerWalkingSecondsPerPlatform = kDefaultPassengerWalkingSeconds;
	/// The delay in seconds up to which passengers plan on the planned times of a train without a speed limit; above it they plan
	/// on predicted times (passenger_late_threshold_seconds, 0 to 3600). Always counts; the scene file holds it only when it
	/// differs from the default.
	int passengerLateThresholdSeconds = kDefaultPassengerLateThresholdSeconds;
	/// Whether platform passenger capacity limits entry to a platform (passenger_platform_capacity_limit). Off by default;
	/// the scene file holds it only when on.
	bool passengerPlatformCapacityLimit = false;
	/// Whether the brakes of the trains adapt to the load (passenger_brakes_adapt_to_load): a train then keeps the braking
	/// deceleration of its units with passengers on board, and otherwise their brake force. Off by default; the scene file holds
	/// it only when on.
	bool passengerBrakesAdaptToLoad = false;
	/// Whether automatic dwell control shortens dwells of late trains and extends dwells of bunched trains (dwell_control).
	/// Off by default; the scene file holds it only when on. Its other settings follow virtualCouplingServices.
	bool dwellControl = false;
	/// The longest wait in seconds of a train that holds a transfer connection without a max wait of its own
	/// (connection_hold_max_s, 0 to 3600). The scene file holds it only when it differs from the default.
	int connectionHoldMaxSeconds = kDefaultConnectionHoldMaxSeconds;
	/// The seconds that a passenger with no train to its destination waits on the platform for one before it leaves the network
	/// (passenger_no_route_wait_seconds, 0 to 86400); 0 leaves at once. Always counts; the scene file holds it only when it
	/// differs from the default.
	int passengerNoRouteWaitSeconds = kDefaultPassengerNoRouteWaitSeconds;
	/// The average mass in kg of a passenger, which the mass of a train includes while the passenger is on board
	/// (passenger_mass_kg, 0 to 200); 0 leaves the passengers out. Always counts; the scene file holds it only when it differs from
	/// the default.
	double passengerMassKg = kDefaultPassengerMassKg;
	/// The arrival pattern of demand passengers (passenger_demand_arrivals, "even" or "random"). Always counts; the
	/// scene file holds it only when it differs from the default.
	std::string passengerDemandArrivals = kDefaultPassengerDemandArrivals;
	/// Whether a run records what each passenger does and writes PassengerEvents.txt (passenger_history, "on" or "off"). Always
	/// counts; the scene file holds it only when it differs from the default.
	std::string passengerHistory = kDefaultPassengerHistory;
	/// The weight of a second on board of a train in the generalised cost by which passengers choose a route
	/// (passenger_in_vehicle_weight, 0 to 10). Always counts; the scene file holds it only when it differs from the default.
	double passengerInVehicleWeight = kDefaultPassengerInVehicleWeight;
	/// The weight of a second of waiting on a platform in the generalised cost (passenger_waiting_weight, 0 to 10). Always counts;
	/// the scene file holds it only when it differs from the default.
	double passengerWaitingWeight = kDefaultPassengerWaitingWeight;
	/// The weight of a second of walking between two platforms in the generalised cost (passenger_walking_weight, 0 to 10). Always
	/// counts; the scene file holds it only when it differs from the default.
	double passengerWalkingWeight = kDefaultPassengerWalkingWeight;
	/// The cost in seconds of each transfer in the generalised cost (passenger_transfer_penalty_seconds, 0 to 3600). Always counts;
	/// the scene file holds it only when it differs from the default.
	double passengerTransferPenaltySeconds = kDefaultPassengerTransferPenaltySeconds;
	/// The factor on the in-vehicle weight on a train whose on-board occupancy is above the on-board crowding threshold
	/// (passenger_crowding_weight, 1 to 10). Always counts; the scene file holds it only when it differs from the default.
	double passengerCrowdingWeight = kDefaultPassengerCrowdingWeight;
	/// The coefficients beta0 to beta7 of the passenger dwell model (passenger_dwell_coefficients). Empty uses
	/// kDefaultPassengerDwellCoefficients. The validator wants exactly kPassengerDwellCoefficientCount values.
	std::optional<std::vector<double>> passengerDwellCoefficients;
	/// The platform occupancy rate above which the platform is crowded (passenger_platform_crowding_threshold, 0 to 1). Empty uses
	/// kDefaultPassengerPlatformCrowdingThreshold.
	std::optional<double> passengerPlatformCrowdingThreshold;
	/// The on-board occupancy rate above which the train is crowded (passenger_onboard_crowding_threshold, 0 to 1). Empty uses
	/// kDefaultPassengerOnboardCrowdingThreshold.
	std::optional<double> passengerOnboardCrowdingThreshold;
	/// The boarding passengers of a car above which the car is crowded (passenger_car_boarding_threshold, 0 or more). Empty uses
	/// kDefaultPassengerCarBoardingThreshold.
	std::optional<int> passengerCarBoardingThreshold;
	/// The distance in metres to the end of authority of the train ahead within which a train couples virtually to it, and the
	/// lead of that authority beyond which a coupled train leaves the following mode (virtual_coupling_distance_m, 1 to 500).
	/// Always counts; the scene file holds it only when it differs from the default.
	double virtualCouplingDistanceM = kDefaultVirtualCouplingDistanceM;
	/// The difference in speed in m/s below which a train couples virtually to the train ahead
	/// (virtual_coupling_speed_tolerance_ms, 0.01 to 10). Always counts; the scene file holds it only when it differs from the
	/// default.
	double virtualCouplingSpeedToleranceMs = kDefaultVirtualCouplingSpeedToleranceMs;
	/// The margin in metres of the ends of authority that trains report at levels 3 and 4, behind the tail and ahead of the head
	/// of every train (end_of_authority_margin_m, 1 to 500). Always counts; the scene file holds it only when it differs from the
	/// default.
	double endOfAuthorityMarginM = kDefaultEndOfAuthorityMarginM;
	/// The kind of safety margin that a train at level 3 or 4 keeps behind the tail of the train ahead (safety_margin_kind,
	/// "fixed", "time_gap", "relative_braking" or "dynamic"). The minimum margin is endOfAuthorityMarginM. Always counts; the scene
	/// file holds it only when it differs from the default.
	std::string safetyMarginKind = kDefaultSafetyMarginKind;
	/// The time gap in seconds of the time gap kind (safety_margin_time_gap_seconds, 0 to 60). Always counts; the scene file holds
	/// it only when it differs from the default.
	double safetyMarginTimeGapSeconds = kDefaultSafetyMarginTimeGapSeconds;
	/// The delay in seconds of the relative braking kind (safety_margin_delay_seconds, 0 to 60). Always counts; the scene file
	/// holds it only when it differs from the default.
	double safetyMarginDelaySeconds = kDefaultSafetyMarginDelaySeconds;
	/// The communication delay in seconds of the dynamic kind (safety_margin_communication_delay_seconds, 0 to 60): the age of the
	/// data that a train at level 4 has of the train ahead. Always counts; the scene file holds it only when it differs from the
	/// default.
	double safetyMarginCommunicationDelaySeconds = kDefaultSafetyMarginCommunicationDelaySeconds;
	/// The control delay in seconds of the dynamic kind for the train units that give none
	/// (safety_margin_control_delay_seconds, 0 to 60). Always counts; the scene file holds it only when it differs from the default.
	double safetyMarginControlDelaySeconds = kDefaultSafetyMarginControlDelaySeconds;
	/// The error in metres of the odometer of a train at a signal, for the dynamic kind (safety_margin_odometer_error_m, 0 to
	/// 100). Always counts; the scene file holds it only when it differs from the default.
	double safetyMarginOdometerErrorM = kDefaultSafetyMarginOdometerErrorM;
	/// The share of the distance since the last signal by which that error grows (safety_margin_odometer_error_share, 0 to 1).
	/// Always counts; the scene file holds it only when it differs from the default.
	double safetyMarginOdometerErrorShare = kDefaultSafetyMarginOdometerErrorShare;
	/// The error in metres of satellite positioning, for the dynamic kind (safety_margin_gnss_error_m, 0 to 100). Always counts;
	/// the scene file holds it only when it differs from the default.
	double safetyMarginGnssErrorM = kDefaultSafetyMarginGnssErrorM;
	/// The services whose trains may couple virtually (virtual_coupling_services). A train couples to the train ahead only when
	/// both of their services are listed. Empty lets every train in a level 4 area couple; the scene file holds the list only
	/// when it is not empty.
	std::vector<std::string> virtualCouplingServices;
	/// Minimum dwell time in seconds when dwell control shortens a late train's dwell (dwell_control_min_s, 0 to 3600).
	/// Always counts when dwell_control is on; the scene file holds it only when it differs from the default.
	double dwellControlMinSeconds = kDefaultDwellControlMinSeconds;
	/// Maximum hold time in seconds added after the model dwell when dwell control extends a dwell (dwell_control_max_hold_s, 0 to 3600).
	/// Always counts when dwell_control is on; the scene file holds it only when it differs from the default.
	double dwellControlMaxHoldSeconds = kDefaultDwellControlMaxHoldSeconds;
	/// Fraction of the scheduled headway below which dwell control holds a train (dwell_control_headway_fraction, 0 to 1).
	/// Always counts when dwell_control is on; the scene file holds it only when it differs from the default.
	double dwellControlHeadwayFraction = kDefaultDwellControlHeadwayFraction;
	/// Arrival lateness in seconds above which dwell control may shorten a train's dwell (dwell_control_late_threshold_s, 0 to 3600).
	/// Always counts when dwell_control is on; the scene file holds it only when it differs from the default.
	double dwellControlLateThresholdSeconds = kDefaultDwellControlLateThresholdSeconds;
	/// The services whose trains dwell control changes (dwell_control_services). Empty stands for every service; the scene file holds
	/// the list only when it is not empty.
	std::vector<std::string> dwellControlServices;
	/// The stations at which dwell control changes a dwell (dwell_control_stations). Empty stands for every station; the scene file
	/// holds the list only when it is not empty.
	std::vector<std::string> dwellControlStations;
	/// The least time in seconds from the arrival of a train to its departure as the service that it continues as, for a rolling
	/// stock connection that gives none (default_turnaround_seconds, 0 to 86400). Always counts; the scene file holds it only
	/// when it differs from the default.
	int defaultTurnaroundSeconds = kDefaultTurnaroundSeconds;
	/// Minimum split time in seconds when a connection gives none (default_split_seconds, 0 to 86400).
	int defaultSplitSeconds = kDefaultSplitSeconds;
	/// Minimum join time in seconds when a connection gives none (default_join_seconds, 0 to 86400).
	int defaultJoinSeconds = kDefaultJoinSeconds;
};

/// A track: a chain of nodes joined by arcs, with its own kilometre chainage.
struct SceneTrack { std::string id; /**< Unique id of the track. */ };

/// How the preview draws one track (views.json). It does not change the simulation.
struct SceneTrackView {
	std::string trackId; ///< The track it applies to.
	int level = 0;		 ///< Lateral offset of the track in the preview, in steps of a fixed distance.
	int region = 0;		 ///< Region id whose station anchors place the track in the preview.
	bool visible = true; ///< False leaves the track out of the preview; the simulation still uses it.
	/// True draws the track as a double switch: without its first and last arc and without node dots. The
	/// simulation still uses every arc.
	bool doubleSwitch = false;
};

/// A point of a track.
struct SceneNode {
	std::string id;		 ///< Unique id of the node.
	std::string trackId; ///< The track the node lies on.
	double xKm = 0.0;	 ///< Chainage along the track in kilometres.
	double yKm = 0.0;	 ///< Second coordinate in kilometres.
};

/// The stretch of a track between two nodes, with its geometry and speed limit.
struct SceneArc {
	std::string id;				   ///< Unique id of the arc.
	std::string trackId;		   ///< The track the arc lies on.
	std::string fromNodeId;		   ///< Node at the start, in the direction of the track.
	std::string toNodeId;		   ///< Node at the end, in the direction of the track.
	double curvatureRadiusM = 0.0; ///< Radius of curvature in metres; 0 means straight.
	/// Rise per length, so 0.01 is a 1 % slope, despite the name and the key gradient_percent. The value is
	/// stored and simulated unchanged; a route driven against the track direction sees the opposite sign.
	double gradientPercent = 0.0;
	double speedLimitMs = 0.0; ///< Speed limit in m/s.
};

/// A block of a track. The blocks of a track follow each other in file order from the first node of the
/// track, each as long as lengthKm.
struct SceneBlock {
	std::string id;		   ///< Unique id of the block. It cannot contain '/'.
	std::string trackId;   ///< The track the block lies on.
	double lengthKm = 0.0; ///< Length along the chainage of the track in kilometres.
};

/// A connection between two nodes. Each pair of blocks that hold its nodes gives a switch section.
struct SceneConnection {
	std::string id;				///< Unique id of the connection.
	std::string fromNodeId;		///< One node.
	std::string toNodeId;		///< The other node.
	bool hasSpeedLimit = false; ///< True when speed_limit_ms is given.
	double speedLimitMs = 0.0;	///< Speed limit over the switch in m/s.
};

/// Length of a platform in metres when the platform states none.
inline constexpr double kDefaultPlatformLengthM = 100.0;
/// Width of a platform in metres when the platform states none.
inline constexpr double kDefaultPlatformWidthM = 2.5;

/// A platform of a station.
struct ScenePlatform {
	std::string id;							  ///< Id of the platform, unique within its station.
	std::vector<std::string> nodeIds;		  ///< The nodes at which trains stop at this platform.
	bool hasLength = false;					  ///< True when length_m is given.
	double lengthM = kDefaultPlatformLengthM; ///< Length in metres.
	bool hasWidth = false;					  ///< True when width_m is given.
	double widthM = kDefaultPlatformWidthM;	  ///< Width in metres.
};

/// Passenger capacity of a platform of this length and width in metres, before it is rounded to the
/// integer the runtime stores: the area divided by pi times 0.8 squared, times 0.8.
double scenePlatformCapacity(double lengthM, double widthM);

/// A station with its platforms.
struct SceneStation {
	std::string id;			  ///< Unique id of the station.
	std::string name;		  ///< Display name; the id is shown when it is empty.
	bool hasPosition = false; ///< True when position_km is given.
	/// Chainage in kilometres. A station without platforms binds to the nodes at this chainage.
	double positionKm = 0.0;
	std::vector<ScenePlatform> platforms; ///< The platforms, in file order.
	bool hasMinimumDwell = false;		  ///< True when minimum_dwell_seconds is given.
	/// The least time in seconds that a train stands at a call here, for example for a change of crew (0 to 86400).
	int minimumDwellSeconds = 0;
	std::string minimumDwellReason = {}; ///< Why the station has a minimum dwell, such as "crew change"; empty when not given.
	/// The services whose calls here keep their own dwell (minimum_dwell_except_services).
	std::vector<std::string> minimumDwellExceptServices = {};
	/// True when area_start_km and area_end_km are given: the stretch whose blocks give the station headways of the
	/// macroscopic model of a run. It changes nothing else of a run.
	bool hasArea = false;
	double areaStartKm = 0.0; ///< Start of the area in kilometres of chainage; meaningful only when hasArea is set.
	double areaEndKm = 0.0;	  ///< End of the area in kilometres of chainage, above areaStartKm; meaningful only when hasArea is set.
};

/// The name of a station as every view and the run use it: its name, or its id when it has no name.
inline std::string sceneStationLabel(const SceneStation& station) {
	return station.name.empty() ? station.id : station.name;
}

/// The minimum dwell in seconds that the station gives a call of the service: its minimum_dwell_seconds, or 0 when it has none
/// or lists the service among its exceptions.
int sceneStationMinimumDwellSeconds(const SceneStation& station, const std::string& serviceId);
/// The minimum dwell of the station as the views show it, such as "Minimum dwell 300 s (crew change)"; empty when it has none.
std::string sceneStationMinimumDwellText(const SceneStation& station);

/// Where the preview places a station (views.json). It does not change the simulation.
struct SceneStationView {
	std::string stationId;	///< The station it applies to.
	double latitude = 0.0;	///< Latitude in degrees.
	double longitude = 0.0; ///< Longitude in degrees.
	/// Pairs of a region id and the chainage in kilometres at which the station lies on the tracks of
	/// that region.
	std::vector<std::pair<int, double>> regions;
	std::vector<std::string> corridors; ///< Corridor names of the station.
};

/// A signal.
struct SceneSignal {
	std::string id;				  ///< Unique id of the signal.
	std::string protectedSection; ///< Section reference of the section the signal protects; empty when none.
};

/// A stretch of chainage with one signalling level.
struct SceneSignallingArea {
	std::string id;		  ///< Unique id of the area.
	double startKm = 0.0; ///< Start of the stretch in kilometres of chainage.
	double endKm = 0.0;	  ///< End of the stretch in kilometres of chainage.
	/// Signalling level 0 to 5 (SignallingLevel), or kSignallingLevelUnset for an area without a chosen system.
	int level = 0;
	std::string trackId; ///< The track the area applies to. Empty means network-wide.
};

/// A route: the sections a train runs over, in travel order.
struct SceneRoute {
	std::string id;					 ///< Unique id of the route.
	std::vector<std::string> blocks; ///< Section references in travel order.
	bool hasCorridor = false;		 ///< True when corridor is given.
	std::string corridor;			 ///< Corridor name that groups routes in the result views.
	/// True when the route runs against the direction of its tracks. It has to agree with the order of blocks.
	bool reversed = false;
};

/// Adds section dependsOn to the sections that the builder treats as joined to section block by a switch, beside
/// the switch sections derived from block.
struct SceneBlockDependency {
	std::string block;	   ///< Section reference of the section that gets the dependency.
	std::string dependsOn; ///< Section reference of the section added to it.
};

/// A single-track stretch that trains of one direction hold at a time.
struct SceneSingleTrackRestriction {
	std::string startBlock;			 ///< First plain section of the stretch, in either order with endBlock.
	std::string endBlock;			 ///< Last plain section of the stretch.
	std::string protectedStartBlock; ///< Section at one end where a passing loop joins the stretch.
	/// Section at the other end where a passing loop joins the stretch; endBlock again for a stub track.
	std::string protectedEndBlock;
};

/// The entrance of a station area. For a train that approaches it on a route of the given direction, the
/// entrance is held occupied while a section after it, up to the exit, is occupied.
struct SceneStationBoundary {
	std::string entranceBlock; ///< Section reference of the entrance section.
	bool hasExitBlock = false; ///< True when exit_block is given.
	std::string exitBlock;	   ///< Section reference of the last section checked; without it, to the route end.
	/// The routes it applies to: true for routes driven in reverse, false for routes driven forward.
	bool direction = false;
};

/// The physical data of a train unit, in the units their names state.
struct SceneTrainPhysical {
	double mass_of_traction_unit_kg = 0.0; ///< Mass of the traction unit in kg.
	double mass_of_a_wagon_kg = 0.0;	   ///< Mass of one wagon in kg.
	double number_of_wagons = 0.0;		   ///< Number of wagons.
	double max_speed_ms = 0.0;			   ///< Maximum speed in m/s.
	double max_deceleration_ms2 = 0.0;	   ///< Maximum braking deceleration in m/s².
	double frontal_area_m2 = 0.0;		   ///< Frontal area in m², used in the wagon resistance.
	/// Factor of the speed term of the wagon resistance. The simulation multiplies it by the speed in km/h.
	double resistance_coefficient = 0.0;
	double jerk_ms3 = 0.0; ///< Rate of change of the braking deceleration in m/s³.
	double length_m = 0.0; ///< Length of the unit in metres.
	/// Emergency braking deceleration in m/s², for the dynamic safety margin behind the unit; emergencyDecelerationMs2 gives the
	/// one of a unit without it.
	std::optional<double> emergency_deceleration_ms2 = std::nullopt;
	/// Control delay in seconds, for the dynamic safety margin; without it the unit has that of the case
	/// (SceneSimulationSettings::safetyMarginControlDelaySeconds).
	std::optional<double> control_delay_seconds = std::nullopt;
};

/// A train unit: its physical data and its tractive effort curve.
struct SceneTrainUnit {
	std::string id;				 ///< Unique id of the unit.
	bool hasPhysical = false;	 ///< True when the physical object is given.
	SceneTrainPhysical physical; ///< The physical data; meaningful only when hasPhysical is set.
	/// Rows of [v_lower, v_upper, c0, c1, c2]: the tractive effort in N is c0 + c1 v + c2 v² for a speed v
	/// from v_lower up to v_upper. The simulation compares the bounds with speeds in m/s.
	std::vector<std::array<double, 5>> tractionCurve;
	/// Passengers the unit can carry, seats and standing; meaningful only when hasPassengerCapacity is set. A locomotive
	/// carries 0.
	int passengerCapacity = 0;
	bool hasPassengerCapacity = false; ///< True when passenger_capacity is given.
	std::string sourceDataFile;		   ///< Path of the vehicle data file the editor reads the physical data from; empty when none.
	std::string sourceTractionFile;	   ///< Path of the traction file the editor reads the curve from; empty when none.
};

/// A composition: the train units that run together as one train.
struct SceneComposition {
	std::string id;					///< Unique id of the composition.
	std::vector<std::string> units; ///< Train unit ids in order; one id may repeat.
};

/// Runtime-ready composition data shared by the native operations builder and the legacy compatibility
/// exporter.
struct SceneCompositionRuntime {
	SceneTrainPhysical physical;					  ///< The combined physical data, as buildSceneComposition makes it.
	std::vector<std::array<double, 5>> tractionCurve; ///< The combined curve, in the form of SceneTrainUnit::tractionCurve.
	/// The units of the composition in order. They point into the source scene, which owns them.
	std::vector<const SceneTrainUnit*> units;
	/// The sum of the passenger capacities of the units when every unit gives one; -1 otherwise, and the simulation then
	/// takes its default from the number of wagons.
	int passengerCapacity = -1;
	double emergencyDecelerationMs2 = kDefaultEmergencyDecelerationMs2;	  ///< The lowest emergency deceleration of the units in m/s².
	double controlDelaySeconds = kDefaultSafetyMarginControlDelaySeconds; ///< The longest control delay of the units in seconds.
};

/// A planned call of a service at a station. Times are seconds after the base time of the scene.
struct SceneStop {
	std::string stationId;				  ///< The station of the call.
	std::string platformId;				  ///< The platform of that station; empty when not given.
	bool hasPlannedArrival = false;		  ///< True when planned_arrival_seconds is given.
	bool hasPlannedDeparture = false;	  ///< True when planned_departure_seconds is given.
	double plannedArrivalSeconds = 0.0;	  ///< Planned arrival in seconds after the base time.
	double plannedDepartureSeconds = 0.0; ///< Planned departure in seconds after the base time.
	double dwellSeconds = 0.0;			  ///< Least time the train stands at the stop, in seconds.
};

/// The least time in seconds that a train of the service stands at the stop at the station: the dwell of the stop, or the
/// minimum dwell of the station (sceneStationMinimumDwellSeconds) when that is longer.
double sceneStopDwellSeconds(const SceneStation& station, const std::string& serviceId, const SceneStop& stop);

/// A service: a train of one composition on one route, with its timetable, possibly repeated.
struct SceneService {
	std::string id;			   ///< Unique id of the service; it does not change for repeated occurrences.
	std::string operatingCode; ///< Operating code shown for the train; empty means the id. Services may share one.
	std::string composition;   ///< Id of the composition.
	std::string route;		   ///< Id of the route.
	/// Percentage, 1 to 100, of the tractive effort and of the commanded maximum speed. Braking is not scaled.
	double performancePercent = 100.0;
	bool hasMaximumSpeed = false; ///< True when maximum_speed_kmh is given.
	/// Speed cap of the service in km/h. The lower of it and the composition maximum applies.
	double maximumSpeedKmh = 0.0;
	bool through = false;			   ///< The legacy through flag. The stops decide the calls.
	bool standby = false;			   ///< True when the service runs only as the return of a short turn that forms it.
	bool hasEntryTime = false;		   ///< True when entry_time_seconds is given.
	double entryTimeSeconds = 0.0;	   ///< Entry into the network in seconds after the base time.
	bool hasRepeat = false;			   ///< True when the service repeats.
	double headwaySeconds = 0.0;	   ///< Time between occurrences in seconds.
	bool hasRepeatCount = false;	   ///< True when repeatCount is given.
	int repeatCount = 0;			   ///< Total number of occurrences, the first one included.
	bool hasOperatingCodeStep = false; ///< True when operatingCodeStep is given.
	/// Amount added to a numeric operating code for each later occurrence. A step of 0 is invalid.
	int operatingCodeStep = 0;
	std::vector<SceneStop> stops; ///< The planned calls in order. Empty means no calls.
	std::string category;		  ///< Category label for display; empty means none. It does not change the simulation.
	/// Display colour as "#RRGGBB"; empty means the default colour. It does not change the simulation.
	std::string visualizationColor;
	/// Id of the timetable variant that the service belongs to; empty for a service of the regular timetable. Only a run whose
	/// scenario switches to the variant builds the service (sceneOccurrenceBuilt).
	std::string timetable;
};

/// True when the service belongs to a timetable variant rather than to the regular timetable.
inline bool sceneServiceIsVariant(const SceneService& service) {
	return !service.timetable.empty();
}

/// A timetable variant: the services that run instead of some regular services, for example during a closure. Services name it
/// in their timetable key.
struct SceneTimetableVariant {
	std::string id;	  ///< Unique id of the variant.
	std::string name; ///< Name shown for the variant; empty shows the id.
	/// The regular services that the variant replaces; empty for every regular service.
	std::vector<std::string> replaces;
};

/// A rolling stock connection from the last stop of service A to the first stop of service B at station X. A part position
/// identifies one branch of a split or join; without parts, the same whole train continues as B. Occurrence filters and offsets
/// select which runs of the services connect.
struct SceneRollingStockConnection {
	std::string id;				   ///< Unique id of the connection.
	std::string fromServiceId;	   ///< Service A, which ends at stationId.
	std::string toServiceId;	   ///< Service B, which starts at stationId.
	std::string stationId;		   ///< Station X, the last stop of A and the first stop of B.
	bool hasMinTurnaround = false; ///< True when min_turnaround_seconds is given.
	/// The least seconds from arrival at X to departure; without it the scene default for the component kind applies.
	int minTurnaroundSeconds = 0;
	/// The occurrences of A that the connection applies to, counted from 1; empty for every occurrence that has a partner in B.
	std::vector<int> occurrences = {};
	/// The difference from an occurrence of A to the occurrence of B that it becomes: occurrence n of A continues as occurrence
	/// n + occurrenceOffset of B (occurrence_offset, 0 by default).
	int occurrenceOffset = 0;
	bool hasPart = false; ///< True when part is given.
	/// Position of the leaving split part or arriving join part, counted from 1 at the front.
	int part = 0;
};

/// A transfer connection: the train of the connecting service waits at a station for the train of the feeder service, so that
/// passengers can change from one to the other. Occurrence filters and an offset pair the runs of the two services.
struct SceneTransferConnection {
	std::string id;			   ///< Unique id among the transfer connections.
	std::string fromServiceId; ///< The feeder service, whose train passengers leave.
	std::string toServiceId;   ///< The connecting service, whose train waits.
	std::string stationId;	   ///< The station where both services call and the connecting train waits.
	bool hasMaxWait = false;   ///< True when max_wait_seconds is given.
	/// The longest wait in seconds from the first possible departure of the connecting train; without it the case value
	/// SceneSimulationSettings::connectionHoldMaxSeconds applies.
	int maxWaitSeconds = 0;
	/// The occurrences of the connecting service that wait, counted from 1; empty for every occurrence.
	std::vector<int> occurrences = {};
	/// Occurrence n of the connecting service waits for occurrence n + occurrenceOffset of the feeder (occurrence_offset, 0 by
	/// default).
	int occurrenceOffset = 0;
};

/// One run of a service: the service id with a 1-based occurrence number.
struct SceneServiceOccurrence {
	std::string serviceId; ///< The service.
	int occurrence = 1;	   ///< The occurrence, counted from 1.

	/// True when both members are equal.
	bool operator==(const SceneServiceOccurrence& other) const {
		return serviceId == other.serviceId && occurrence == other.occurrence;
	}
	/// True when a member differs.
	bool operator!=(const SceneServiceOccurrence& other) const {
		return !(*this == other);
	}
	/// Orders by service id, then by occurrence.
	bool operator<(const SceneServiceOccurrence& other) const {
		return serviceId < other.serviceId
			|| (serviceId == other.serviceId && occurrence < other.occurrence);
	}
};

/// The occurrences chosen for a run. An empty set means every occurrence.
using SceneRunSelection = std::set<SceneServiceOccurrence>;

/// The kind of an incident.
enum class IncidentType {
	SignalFailure,	///< A signal or section fails; the scene file and the legacy file spell it "signal_failure".
	TrainBreakdown, ///< A train breaks down; the scene file and the legacy file spell it "train_breakdown".
	TrackClosure,	///< One or more sections, or the track between two nodes, are closed; the scene file spells it "track_closure".
	/// A maximum speed on one or more sections, or on the track between two nodes, for a period; the scene file spells it
	/// "speed_restriction". Legacy files have no such incident.
	SpeedRestriction,
};

/// True for the types that apply to sections or to the track between two nodes, instead of to a target: track_closure and
/// speed_restriction.
constexpr bool isTrackIncident(IncidentType type) {
	return type == IncidentType::TrackClosure || type == IncidentType::SpeedRestriction;
}

/// The spelling of an incident type in scene files: "signal_failure", "train_breakdown", "track_closure" or "speed_restriction".
const char* incidentTypeName(IncidentType type);

/// Reads the spelling of an incident type into type. False, with type unchanged, for any other text.
bool incidentTypeFromName(const std::string& name, IncidentType& type);

/// An incident of a scenario. Times are seconds after the base time of the scene.
struct SceneIncident {
	std::string id;									 ///< Unique id of the incident.
	IncidentType type = IncidentType::SignalFailure; ///< The kind of incident.
	/// A signal id or section reference for a signal failure, a service id for a breakdown. Empty for a track closure and a
	/// speed restriction.
	std::string target;
	double startSeconds = 0.0; ///< Start in seconds after the base time.
	/// End in seconds after the base time; the incident lasts from startSeconds up to it.
	double endSeconds = 0.0;
	// The optional breakdown fields follow the first five members, so an aggregate initializer of those
	// five gives a breakdown that holds the train until endSeconds.
	/// True when occurrence is given. An occurrence other than 1 also counts; otherwise every occurrence is targeted.
	bool hasOccurrence = false;
	int occurrence = 1;			  ///< The occurrence of the target service, counted from 1.
	bool hasReducedSpeed = false; ///< True when reduced_speed_kmh is given. A nonzero reducedSpeedKmh also counts.
	/// Speed cap in km/h during a breakdown, instead of a hold. Without an end it lasts to the route end.
	double reducedSpeedKmh = 0.0;
	bool terminateAtDestination = false; ///< True when the train is to end its run at its route end.
	bool hasEndSeconds = false;			 ///< True when end_seconds is given. A nonzero endSeconds also counts as an end.
	/// Section references closed by a track closure or restricted by a speed restriction ("sections"). Empty when the incident
	/// uses fromNodeId and toNodeId.
	std::vector<std::string> sections = {};
	/// Start node id of a track closure or speed restriction between two nodes ("from_node"). Empty when the incident lists
	/// sections directly.
	std::string fromNodeId = {};
	/// End node id of a track closure or speed restriction between two nodes ("to_node"). Empty when the incident lists
	/// sections directly.
	std::string toNodeId = {};
	/// Where a breakdown ends the run of the train: empty when it does not, kEndAtNextStation for the next station where the train
	/// calls after the start of the breakdown, or otherwise the id of a station on its route. The train runs there, stops and
	/// stays on its track until endSeconds, or to the end of the run without an end, and then leaves the network.
	std::string endAtStation{};
	/// The maximum speed in km/h of a speed restriction ("max_speed_kmh"); not set for the other types.
	std::optional<double> maxSpeedKmh{};
};

/// The value of end_at_station that ends the run of the train at the next station where it calls after the breakdown starts.
inline constexpr const char* kEndAtNextStation = "next";

/// The kind of a dispatching measure: an answer to a disruption that helps the timetable recover, not a disruption itself.
enum class MeasureType {
	CancelService, ///< Cancels a service from a time, completely or from a station on; spelt "cancel_service".
	/// Holds a train at a stop for the passengers of a late feeder train who change to it there; spelt "hold_connection". Only
	/// the connection holding of a run takes it, so scene files do not hold it.
	HoldConnection,
	/// Ends the run of one occurrence of a service at a station, where the same train continues as an occurrence of another
	/// service in the other direction; spelt "short_turn".
	ShortTurn,
};

/// The spelling of a measure type: "cancel_service", "short_turn" or "hold_connection".
const char* measureTypeName(MeasureType type);

/// Reads the spelling of a measure type of a scene file into type: "cancel_service" or "short_turn". False, with type unchanged,
/// for any other text, "hold_connection" included.
bool measureTypeFromName(const std::string& name, MeasureType& type);

/// A dispatching measure of a scenario, which the run applies at its time. A cancellation ends the run of the train at its call
/// at fromStationId, or, without a station, takes the train out of service: it does not enter, or ends its run at its next stop.
struct SceneMeasure {
	std::string id;								   ///< Unique id of the measure.
	MeasureType type = MeasureType::CancelService; ///< The kind of measure.
	std::string serviceId;						   ///< The service it applies to.
	bool hasOccurrence = false;					   ///< True when occurrence is given; otherwise every occurrence of the service.
	int occurrence = 1;							   ///< The occurrence of the service, counted from 1.
	double timeSeconds = 0.0;					   ///< When the measure takes effect, in seconds after the base time.
	/// The station where the train ends its run: from_station of a cancellation, where empty cancels it completely, or station of
	/// a short turn.
	std::string fromStationId;
	std::string returnServiceId = {};  ///< A short turn: the service of the train that the train continues as (return_service).
	int returnOccurrence = 1;		   ///< A short turn: the occurrence of returnServiceId, counted from 1 (return_occurrence).
	bool hasTurnaroundSeconds = false; ///< A short turn: true when turnaround_seconds is given, instead of the case default.
	/// A short turn: the least seconds from the arrival at the station to the departure of the return (turnaround_seconds).
	int turnaroundSeconds = 0;
};

/// A delay added to the planned departure of one occurrence at one of its stops.
struct SceneEntranceDelay {
	std::string serviceId;	   ///< The service.
	int occurrence = 1;		   ///< The occurrence, counted from 1.
	std::string stationId;	   ///< The station; the first stop of the occurrence there gets the delay.
	double delaySeconds = 0.0; ///< Delay in seconds.
};

/// A transition rule of a timetable switch: at the start of the window the train of one occurrence of a regular service that the
/// variant replaces, and whose first planned departure is before the start, ends its run at a station, and with continueAsServiceId
/// continues there as an occurrence of a service of the variant whose first stop is that station. The rule replaces the default
/// transition for that train.
struct SceneTimetableTransition {
	std::string serviceId; ///< The regular service of the train (service).
	int occurrence = 1;	   ///< The occurrence of the service, counted from 1 (occurrence).
	/// The id of the station where the train ends its run, or kEndAtNextStation for its next stop, the one where it stands included
	/// (end_at_station).
	std::string endAtStation;
	/// The service of the variant whose occurrence the train continues as (continue_as.service); empty when it only ends its run.
	std::string continueAsServiceId = {};
	int continueAsOccurrence = 1; ///< The occurrence of continueAsServiceId, counted from 1 (continue_as.occurrence).
};

/// A switch of a scenario to a timetable variant from startSeconds up to endSeconds. The occurrences whose first planned departure
/// (sceneServiceFirstDeparture) lies in [startSeconds, endSeconds) run the timetable of the variant: those of its services run, and
/// those of the regular services that it replaces are cancelled before they enter. Times are seconds after the base time.
struct SceneTimetableSwitch {
	std::string id;			   ///< Unique id among the timetable switches.
	std::string timetable;	   ///< The id of the timetable variant that the scenario switches to.
	double startSeconds = 0.0; ///< The start of the window, S.
	double endSeconds = 0.0;   ///< The end of the window, E, after its start.
	/// The announcement A, not after S, from which passengers see the trains of the variant and the run cancels the suspended
	/// occurrences (announce_seconds); unset for an announcement at S, which the writer also leaves out.
	std::optional<double> announceSeconds = {};
	/// The transition rules (transitions), at most one for each train, which the writer leaves out while there are none.
	std::vector<SceneTimetableTransition> transitions = {};
};

/// A named set of incidents, entrance delays, dispatching measures and timetable switches. It can also run the case at another
/// signalling level or with another kind of safety margin.
struct SceneScenario {
	std::string id;									///< Unique id of the scenario.
	std::string name;								///< Display name.
	std::string description;						///< Free text; empty when none.
	std::vector<SceneIncident> incidents;			///< The incidents.
	std::vector<SceneEntranceDelay> entranceDelays; ///< The entrance delays.
	std::vector<SceneMeasure> measures;				///< The dispatching measures, which the writer leaves out while there are none.
	/// The switches to timetable variants (timetable_switches), which the writer leaves out while there are none. They may follow
	/// each other but not overlap.
	std::vector<SceneTimetableSwitch> timetableSwitches = {};
	/// The level that a run of the scenario gives every signalling area (signalling_level), 0 to 5; unset when the areas keep theirs.
	std::optional<int> signallingLevel = {};
	/// The kind of safety margin in a run of the scenario (safety_margin_kind), a key of kSafetyMarginKindNames; empty for the kind
	/// of the case.
	std::string safetyMarginKind = {};
};


/// One leg of a passenger journey: a ride on one occurrence of a service.
struct ScenePassengerLeg {
	std::string id;					  ///< Id of the leg, unique across all journeys.
	std::string originStationId;	  ///< Station where the passenger boards.
	std::string destinationStationId; ///< Station where the passenger alights.
	std::string serviceId;			  ///< The service ridden.
	int occurrence = 1;				  ///< The occurrence of that service, counted from 1.
};

/// A journey of a passenger. Its times are seconds since midnight, not since the base time.
struct ScenePassengerJourney {
	std::string id;							   ///< Id of the journey, unique across all passengers.
	std::string activity;					   ///< Activity label; empty when none.
	std::string originStationId;			   ///< First station of the journey.
	std::string destinationStationId;		   ///< Last station of the journey.
	double plannedDepartureStartSeconds = 0.0; ///< Start of the planned departure window, in seconds since midnight.
	double plannedDepartureEndSeconds = 0.0;   ///< End of the planned departure window, in seconds since midnight.
	double plannedArrivalStartSeconds = 0.0;   ///< Start of the planned arrival window, in seconds since midnight.
	double plannedArrivalEndSeconds = 0.0;	   ///< End of the planned arrival window, in seconds since midnight.
	std::vector<ScenePassengerLeg> legs;	   ///< The legs in order; may be empty.
};

/// A passenger with its journeys.
struct ScenePassenger {
	std::string id;								 ///< Unique id of the passenger.
	std::vector<ScenePassengerJourney> journeys; ///< The journeys.
	/// The name that the case gives the passenger instead of a generated one; none for a generated name. The validator wants it
	/// non-empty and without a tab or a line break.
	std::optional<std::string> name = {};
};

/// The passengers who travel from one station to another during a demand slice.
struct ScenePassengerDemandCell {
	std::string originStationId;	  ///< Station where the passengers appear.
	std::string destinationStationId; ///< Station they travel to.
	int count = 0;					  ///< Number of passengers; at least 1.
};

/// The seconds since midnight of a base time written as HH:MM:SS, from 00:00:00 to 23:59:59, or nothing for any other
/// text.
std::optional<int> sceneBaseTimeSeconds(const std::string& text);

/// The largest value of a train unit's passenger_capacity, the limit of the editor field. It keeps the capacity of a
/// composition inside an int.
inline constexpr int kMaxPassengerCapacity = 100000;

/// The most passengers that the demand slices of a scene may hold together; staging makes one passenger each.
inline constexpr long long kMaxScenePassengerDemand = 1000000;

/// Origin-destination demand during one period of the day. Its passengers appear evenly spread over the period and
/// travel on the earliest connection. Slices of a scene do not overlap.
struct ScenePassengerDemandSlice {
	std::string id;								 ///< Unique id of the slice.
	double startSeconds = 0.0;					 ///< Start of the period, in seconds since midnight.
	double endSeconds = 0.0;					 ///< End of the period, in seconds since midnight; after the start.
	std::vector<ScenePassengerDemandCell> cells; ///< One cell per origin and destination pair with passengers.
};

/// The stops of a service where a passenger leg boards and alights.
struct SceneServiceStopPair {
	std::size_t originIndex = 0;	  ///< Index into SceneService::stops of the boarding stop.
	std::size_t destinationIndex = 0; ///< Index into SceneService::stops of the alighting stop.
};

/// A row of import_report in scene.json. The counts describe the conversion source, not a run.
struct SceneImportReportRow {
	std::string category;		  ///< The kind of record converted.
	std::string sourceFile;		  ///< The legacy file it was read from; empty when not given.
	int sourceCount = 0;		  ///< Records in the source.
	int convertedCount = 0;		  ///< Records converted.
	int skippedCount = 0;		  ///< Records skipped.
	int unresolvedReferences = 0; ///< References that could not be resolved.
};

/// The whole scene: the content of the scene files and the summaries derived from them.
struct SceneModel {
	int schemaVersion = 0;			 ///< schema_version of scene.json; 0 when not read.
	std::string savedWithAppVersion; ///< Version of the application that saved the scene; empty when not recorded.
	std::string name;				 ///< Name of the scene.
	std::string description;		 ///< Free text; empty when none.
	/// Clock time "HH:MM:SS" at which a run starts. Times of services and incidents count from it.
	std::string baseTime;
	SceneSimulationSettings settings; ///< The simulation settings.

	std::set<std::string> sourceFiles;				///< Names of the scene files present at load or save; derived.
	std::vector<SceneImportReportRow> importReport; ///< Rows of import_report.
	std::vector<SceneTrack> tracks;					///< infrastructure.json tracks.
	std::vector<SceneTrackView> trackViews;			///< views.json tracks.
	std::vector<SceneNode> nodes;					///< infrastructure.json nodes.
	std::vector<SceneArc> arcs;						///< infrastructure.json arcs.
	std::vector<SceneBlock> blocks;					///< infrastructure.json blocks.
	std::vector<SceneConnection> connections;		///< infrastructure.json connections.
	std::vector<SceneStation> stations;				///< stations.json stations.
	std::vector<SceneStationView> stationViews;		///< views.json stations.
	/// signalling.json signals. Code that includes Qt reads them through sceneSignals().
	std::vector<SceneSignal> signals;
	std::vector<SceneSignallingArea> signallingAreas;				  ///< signalling.json signalling_areas.
	std::vector<SceneRoute> routes;									  ///< signalling.json routes.
	std::vector<SceneBlockDependency> blockDependencies;			  ///< signalling.json block_dependencies.
	std::vector<SceneSingleTrackRestriction> singleTrackRestrictions; ///< signalling.json single_track_restrictions.
	std::vector<SceneStationBoundary> stationBoundaries;			  ///< signalling.json station_boundaries.
	std::vector<SceneTrainUnit> trainUnits;							  ///< rolling_stock.json train_units.
	std::vector<SceneComposition> compositions;						  ///< rolling_stock.json compositions.
	std::vector<SceneService> services;								  ///< services.json services.
	/// services.json rolling_stock_connections, which the writer leaves out while there are none. They are not the infrastructure
	/// connections of `connections`.
	std::vector<SceneRollingStockConnection> rollingStockConnections;
	/// services.json timetables: the timetable variants, which the writer leaves out while there are none.
	std::vector<SceneTimetableVariant> timetables;
	/// services.json transfer_connections, which the writer leaves out while there are none.
	std::vector<SceneTransferConnection> transferConnections;
	std::string defaultScenarioId;							///< Id of the scenario a run uses.
	std::vector<SceneScenario> scenarios;					///< scenarios.json scenarios.
	std::vector<ScenePassenger> passengers;					///< passengers.json passengers.
	std::vector<ScenePassengerDemandSlice> passengerDemand; ///< passengers.json demand slices.

	/// True when a run of the scene has passengers: listed passengers, or demand slices that become passengers.
	bool hasPassengers() const { return !passengers.empty() || !passengerDemand.empty(); }
};

/// A new scene: current schema, base time 08:00:00, a duration of 3600 s, zero buffer and recovery
/// time, and the baseline scenario.
SceneModel makeNewSceneModel();

/// The scenario of a case that stores none: id "baseline", no incidents and no entrance delays.
SceneScenario makeBaselineScenario();

/// The name of the station with this id, as `sceneStationLabel` gives it; the id itself when the scene has no such
/// station.
std::string sceneStationLabel(const SceneModel& model, const std::string& stationId);

/// The scene name as one component of an output path, or "scene" when the name is not a valid file name
/// on Windows.
std::string sceneOutputDirectoryComponent(const std::string& sceneName);
/// Accepts exactly "#" followed by six hexadecimal digits in either case, and then sets each given
/// channel to 0 to 255.
bool sceneParseVisualizationColor(const std::string& text, int* red = nullptr, int* green = nullptr,
	int* blue = nullptr);
/// The visualization_color text of the service with this id; empty when the
/// service has none or the id is unknown.
std::string sceneServiceVisualizationColor(const SceneModel& model, const std::string& serviceId);
/// Entry time of an occurrence in seconds after the base time: entry_time_seconds, else the planned
/// departure of the first stop, else 0, plus (occurrence - 1) headways when the service repeats.
double sceneServiceScheduledEntry(const SceneService& service, int occurrence = 1);
/// Number of occurrences whose entry lies in [0, durationSeconds). A non-empty selection counts only
/// the selected occurrences of this service. 0 when the duration is not positive.
int sceneServiceInWindowCount(const SceneService& service, double durationSeconds,
	const SceneRunSelection& selection = {});
/// Number of occurrences in a run of this many seconds: 1 without repeat, the repeat count when given,
/// otherwise the duration divided by the headway, rounded up, and at least 1.
int sceneServiceOccurrenceCount(const SceneService& service, double durationSeconds);
/// The first planned departure of an occurrence of the service in seconds after the base time: the planned departure of the first
/// stop that has one, plus (occurrence - 1) headways when the service repeats. Without such a stop, its scheduled entry
/// (sceneServiceScheduledEntry). A timetable switch takes an occurrence by this time, not by its entry.
double sceneServiceFirstDeparture(const SceneService& service, int occurrence = 1);
/// The timetable switch of scenario (null for none) that covers the occurrence of service: one whose window holds the first planned
/// departure of the occurrence and that switches to the variant of the service, or, for a regular service, to a variant that
/// replaces it, whose occurrence is then suspended. Null when no switch does.
const SceneTimetableSwitch* sceneOccurrenceSwitch(const SceneModel& scene, const SceneScenario* scenario, const SceneService& service,
	int occurrence);
/// True when the timetable variant of the switch replaces the service: a service of the regular timetable that the variant names in
/// its replaces list, or any when the list is empty. False for a service of a timetable variant and for a switch to an unknown variant.
bool sceneSwitchReplacesService(const SceneModel& scene, const SceneTimetableSwitch& timetableSwitch, const SceneService& service);
/// True when a run of scenario (null for none) can build occurrences of the service: a service of the regular timetable, or of a
/// timetable variant that a switch of the scenario names.
bool sceneServiceInRun(const SceneScenario* scenario, const SceneService& service);
/// True when a run of scenario (null for none) builds the occurrence of the service: every occurrence of a regular service,
/// including those that a switch suspends, which the run cancels before they enter, and only the occurrences of a service of a
/// timetable variant that a switch of the scenario covers (sceneOccurrenceSwitch). Every decision of what a run builds goes
/// through here.
bool sceneOccurrenceBuilt(const SceneModel& scene, const SceneScenario* scenario, const SceneService& service, int occurrence);
/// The occurrences from 1 up to count of the service for which sceneOccurrenceBuilt holds, in order, and at most limit of them:
/// every one of a regular service, and of a timetable variant service those that a switch of scenario covers.
std::vector<int> sceneBuiltOccurrences(const SceneScenario* scenario, const SceneService& service, int count, int limit);
/// How many of the occurrences from 1 up to count of the service sceneBuiltOccurrences lists without a limit.
int sceneBuiltOccurrenceCount(const SceneScenario* scenario, const SceneService& service, int count);
/// Operating code of an occurrence: the code plus the step per occurrence when a step is set,
/// "code-occurrence" for another repeated service, the code itself otherwise. Empty when it cannot be made.
std::string sceneServiceOccurrenceOperatingCode(const SceneService& service, int occurrence);
/// Finds the first stop at the leg origin and the first later stop at its destination. Returns false,
/// leaving result unchanged, when there is no such pair.
bool resolveScenePassengerLegStops(const SceneService& service, const ScenePassengerLeg& leg,
	SceneServiceStopPair& result);

/// Resolves the ordered, possibly repeated, unit references of a composition. A single unit is copied. Two or more
/// are combined: traction unit masses, wagon counts and lengths add up, the wagon mass becomes the mean per wagon,
/// the resistance coefficient the mass-weighted mean, the lowest speed, deceleration and jerk apply, the first
/// frontal area is kept, and the traction curves add up per speed band. Returns false and sets diagnostic on failure.
bool buildSceneComposition(const SceneModel& scene, const std::string& compositionId,
	SceneCompositionRuntime& result, std::string& diagnostic);

/// Gravitational acceleration [m/s^2] that the gradient and braking limits are
/// derived from.
inline constexpr double kSceneGravityMs2 = 9.81;

/// Factor on the total train mass in the equation of motion: 1.09 on the traction unit mass and 1.06 on
/// the wagon mass, divided by the total mass.
double sceneTrainMassFactor(const SceneTrainPhysical& physical);

/// The scenario that defaultScenarioId names, or the first one when it names none. Adds the baseline
/// scenario when the scene has none, and sets defaultScenarioId when it is empty.
SceneScenario* defaultScenario(SceneModel& scene);
/// The scenario that defaultScenarioId names, or the first one when it names none; null when there is none.
const SceneScenario* defaultScenario(const SceneModel& scene);
/// The scenario that a run uses for scenarioId: the one with that id, or for an empty id the one that defaultScenarioId names, or
/// the first one when that is empty too. Null when no scenario has the id, or when there is none.
const SceneScenario* sceneRunScenario(const SceneModel& scene, const std::string& scenarioId);
/// The scene as a run of scenario has it: a copy of which every signalling area has the level of the scenario, and the settings its
/// kind of safety margin. Nothing for a scenario that gives neither, or for a null one: that run has the scene itself.
std::optional<SceneModel> sceneAsRunByScenario(const SceneModel& scene, const SceneScenario* scenario);
/// A scenario as a list shows it: its name, or its ID when it has none, and in brackets the markers, such as "default".
/// When another scenario of the scene shows the same name, its ID comes first in the brackets, so that the two can be
/// told apart: "New scenario (new_scenario_2, modified)".
std::string sceneScenarioLabel(const SceneModel& scene, const SceneScenario& scenario,
	const std::vector<std::string>& markers = {});
/// Says that the scene has no scenario `id` and names the ids that it has, for a caller that chose the id. Empty when the
/// scene has the scenario, and for an empty id, which stands for the default scenario.
std::string sceneMissingScenarioMessage(const SceneModel& scene, const std::string& id);
/// The incidents of defaultScenario(scene).
std::vector<SceneIncident>& defaultScenarioIncidents(SceneModel& scene);
/// The incidents of defaultScenario(scene); an empty list when the scene has no scenario.
const std::vector<SceneIncident>& defaultScenarioIncidents(const SceneModel& scene);

/// The signals of the scene. Code that includes Qt reads them here, because Qt defines signals as a keyword
/// and so SceneModel::signals does not compile there.
std::vector<SceneSignal>& sceneSignals(SceneModel& scene);
/// The signals of the scene, read-only.
const std::vector<SceneSignal>& sceneSignals(const SceneModel& scene);

/// When saveScene writes a file of a scene directory.
enum class SceneFileWrite {
	Always,			///< On every save.
	WithViews,		///< When the scene has track or station views.
	WithPassengers, ///< When the scene has passengers or passenger demand.
	Never,			///< Never; the loader still reads it from an older scene.
};

/// A file of a scene directory.
struct SceneFile {
	const char* name;	  ///< The file name.
	bool required;		  ///< True when loadScene cannot load a directory without it.
	SceneFileWrite write; ///< When saveScene writes it.
};

/// Every file of a scene directory, in the order in which saveScene writes them. The snapshot of a directory holds all of
/// them. A bundle holds the files that saveScene writes, and those that it always writes are required there.
inline constexpr std::array<SceneFile, 10> kSceneFiles{{
	{"scene.json", true, SceneFileWrite::Always},
	{"infrastructure.json", true, SceneFileWrite::Always},
	{"stations.json", true, SceneFileWrite::Always},
	{"signalling.json", true, SceneFileWrite::Always},
	{"rolling_stock.json", true, SceneFileWrite::Always},
	{"services.json", true, SceneFileWrite::Always},
	{"scenarios.json", false, SceneFileWrite::Always},
	{"views.json", false, SceneFileWrite::WithViews},
	{"passengers.json", false, SceneFileWrite::WithPassengers},
	{"incidents.json", false, SceneFileWrite::Never},
}};

/// True when name is the name of a file in kSceneFiles.
bool isSceneFileName(const std::string& name);
/// True when saveScene writes file for scene.
bool sceneFileWritten(const SceneFile& file, const SceneModel& scene);

/// The result of loading a scene directory or bundle.
struct SceneLoadResult {
	SceneModel scene;						  ///< The scene; partial on structural failure.
	std::vector<SceneDiagnostic> diagnostics; ///< Problems found while loading.
	/// The bytes read: for a directory its scene files as buildSceneDirectorySnapshot encodes them, for a
	/// bundle the bundle file.
	std::string inputSnapshot;
	std::optional<int> bundleVersion; ///< bundle_version of a bundle; empty for a directory.
};

/// The scene files of a directory as one byte string.
struct SceneInputSnapshot {
	std::string bytes;	///< The files as buildSceneDirectorySnapshot encodes them; empty on failure.
	std::string reason; ///< Why the files could not be read; empty on success.
};

/// Encodes pairs of a file name and its content, sorted by name, as "name length:name:content length:content"
/// one after the other.
std::string buildSceneDirectorySnapshot(
	const std::vector<std::pair<std::string, std::string>>& files);
/// Reads the six required scene files and the optional scenarios, incidents, passengers and views files of
/// a directory into a snapshot.
SceneInputSnapshot readSceneDirectorySnapshot(const std::string& sceneDir);

/// Reads a scene directory. The diagnostics cover files, JSON shape and field types; validateScene checks
/// the rest.
SceneLoadResult loadScene(const std::string& sceneDir);
/// Sets sourceFiles to the files that a save writes, and schemaVersion to the version that it writes.
void refreshSavedSceneMetadata(SceneModel& scene);
/// The schema_version that a save of scene writes: kCurrentSceneSchemaVersion when dwell control is on and limited to some services
/// or stations, the safety margin kind is "dynamic", a scenario sets the signalling level or the kind of safety margin, or a scene
/// with passengers or demand has settings of the passenger mass that differ from the defaults, otherwise
/// kTimetableVariantsSceneSchemaVersion when the scene has timetable variants, a service names one, a scenario switches to one or
/// the scene has transfer connections, otherwise kMinimumDwellSceneSchemaVersion when a station has
/// a minimum dwell, the scene has rolling stock connections or a standby service, the safety margin kind is not "fixed" or a
/// scenario has a short turn, otherwise kMeasuresSceneSchemaVersion when a scenario has measures or a breakdown that ends the run of
/// a train at a station (SceneIncident::endAtStation), otherwise kOldestCurrentSceneSchemaVersion.
int sceneSchemaVersionToWrite(const SceneModel& scene);

#endif // SCENEMODEL_H
