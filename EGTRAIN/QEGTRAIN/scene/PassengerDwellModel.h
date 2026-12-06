#ifndef PASSENGERDWELLMODEL_H
#define PASSENGERDWELLMODEL_H

#include <array>
#include <cstddef>

/// The number of coefficients (beta0 to beta7) of the passenger-dependent dwell model of Train::computePaxDependentDwellTimeAtStations.
inline constexpr std::size_t kPassengerDwellCoefficientCount = 8;

/// The largest value of a coefficient in passenger_dwell_coefficients.
inline constexpr double kMaxPassengerDwellCoefficient = 1000000.0;

/// The coefficients beta0 to beta7 used when passenger_dwell_coefficients is absent, a calibration on the Santiago de Chile
/// metro of the model of Gibson, Baeza and Willumsen (1989) as used by Fernandez, Burgos and Cortes (2007):
///  beta0 fixed time of a stop in s,
///  beta1 added to the dwell of the stop when the platform is crowded,
///  beta2 time per boarding passenger at a door in s,
///  beta3 added per boarding passenger when the platform is crowded,
///  beta4 added per boarding passenger when the car has many boarding passengers,
///  beta5 time per alighting passenger at a door in s,
///  beta6 rate at which that time falls, floored at beta5 / e above 1 / beta6 passengers when beta6 > 0,
///  beta7 added per alighting passenger when the train is crowded on board.
inline constexpr std::array<double, kPassengerDwellCoefficientCount> kDefaultPassengerDwellCoefficients{
	5.631, 0.000, 0.815, 0.564, 0.016, 2.012, 0.086, 0.562};
/// The platform occupancy rate above which the platform counts as crowded (passenger_platform_crowding_threshold).
inline constexpr double kDefaultPassengerPlatformCrowdingThreshold = 0.65;
/// The on-board occupancy rate above which the train counts as crowded (passenger_onboard_crowding_threshold).
inline constexpr double kDefaultPassengerOnboardCrowdingThreshold = 0.7;
/// The number of boarding passengers of a car above which the car counts as crowded (passenger_car_boarding_threshold).
inline constexpr int kDefaultPassengerCarBoardingThreshold = 15;

#endif // PASSENGERDWELLMODEL_H
