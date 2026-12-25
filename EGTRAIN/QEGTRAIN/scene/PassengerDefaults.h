#ifndef PASSENGERDEFAULTS_H
#define PASSENGERDEFAULTS_H

// The defaults and the limits of the passenger settings of a case (simulation_settings in scene.json) that the scene and the
// simulation share. The dwell model has its own in scene/PassengerDwellModel.h.

/// The most transfers a plan of a live passenger journey may use when the scene gives no value.
inline constexpr int kDefaultPassengerMaxTransfers = 2;
/// The largest value of simulation_settings.passenger_max_transfers.
inline constexpr int kMaxPassengerMaxTransfers = 10;

/// The walking time in seconds per platform number of difference at a transfer when the scene gives no value.
inline constexpr int kDefaultPassengerWalkingSeconds = 30;
/// The largest value of simulation_settings.passenger_walking_seconds_per_platform.
inline constexpr int kMaxPassengerWalkingSeconds = 600;

/// The delay in seconds up to which passengers plan on the planned times of a train when the scene gives no value: 15 minutes.
inline constexpr int kDefaultPassengerLateThresholdSeconds = 900;
/// The largest value of simulation_settings.passenger_late_threshold_seconds.
inline constexpr int kMaxPassengerLateThresholdSeconds = 3600;

/// The seconds that a passenger with no train to its destination waits before it gives up, when the scene gives no value.
inline constexpr int kDefaultPassengerNoRouteWaitSeconds = 3600;
/// The largest value of simulation_settings.passenger_no_route_wait_seconds.
inline constexpr int kMaxPassengerNoRouteWaitSeconds = 86400;

/// The average mass in kg of a passenger on board when the scene gives no value: an assumption for an adult with hand luggage.
inline constexpr double kDefaultPassengerMassKg = 75.0;
/// The largest value of simulation_settings.passenger_mass_kg.
inline constexpr double kMaxPassengerMassKg = 200.0;

/// The weight of a second on board of a train in the route choice of passengers when the scene gives no value.
inline constexpr double kDefaultPassengerInVehicleWeight = 1.0;
/// The weight of a second of waiting on a platform in the route choice of passengers when the scene gives no value.
inline constexpr double kDefaultPassengerWaitingWeight = 1.0;
/// The weight of a second of walking between two platforms in the route choice of passengers when the scene gives no value.
inline constexpr double kDefaultPassengerWalkingWeight = 1.0;
/// The largest value of simulation_settings.passenger_in_vehicle_weight, passenger_waiting_weight and passenger_walking_weight.
inline constexpr double kMaxPassengerTimeWeight = 10.0;
/// The cost in seconds of a transfer in the route choice of passengers when the scene gives no value.
inline constexpr double kDefaultPassengerTransferPenaltySeconds = 0.0;
/// The largest value of simulation_settings.passenger_transfer_penalty_seconds.
inline constexpr double kMaxPassengerTransferPenaltySeconds = 3600.0;
/// The factor on the in-vehicle weight on a crowded train in the route choice of passengers when the scene gives no value.
inline constexpr double kDefaultPassengerCrowdingWeight = 1.0;
/// The smallest value of simulation_settings.passenger_crowding_weight.
inline constexpr double kMinPassengerCrowdingWeight = 1.0;
/// The largest value of simulation_settings.passenger_crowding_weight.
inline constexpr double kMaxPassengerCrowdingWeight = 10.0;

#endif // PASSENGERDEFAULTS_H
