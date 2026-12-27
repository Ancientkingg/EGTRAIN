#pragma once

#include <cstdint>
#include <string>

/// The statistics of the completed journeys between one origin and one destination, in seconds. The means and the percentile
/// are -1 when no journey completed; a mean delay can also be negative for a journey that arrived early.
struct OriginDestinationSummary {
	std::string origin;				 ///< Origin station.
	std::string destination;		 ///< Destination station.
	int journeys = 0;				 ///< Journeys of the pair, finished or not.
	int completed = 0;				 ///< Journeys that reached the destination.
	int noRoute = 0;				 ///< Journeys that found no route.
	double meanWait = -1;			 ///< Mean waiting time of the completed journeys.
	double p95Wait = -1;			 ///< Waiting time below which 95 percent of the completed journeys fall, by nearest rank.
	double meanTravel = -1;			 ///< Mean of arrival minus appearance of the completed journeys.
	double meanDelay = -1;			 ///< Mean arrival delay of the completed journeys.
	double passengerHoursLost = 0.0; ///< Sum of the positive arrival delays of the completed journeys, divided by 3600.
	/// Seconds that the passengers of the journeys that found no route waited with no train before they gave up, in all
	/// (Journey::NoServiceWaited).
	double noRouteWait = 0.0;
	/// Mean of those seconds over the journeys that found no route; -1 when none did.
	double meanNoRouteWait = -1;

	/// Journeys of the pair that did not reach the destination: no route, or still on the way when the run ended.
	int notReached() const { return journeys - completed; }
};

/// Aggregate passenger figures of one run. All but the missed connections are computed from the same values that
/// PassengerJourneys.txt, StationStops.txt, ODSummary.txt and JourneyDelays.txt write.
///
/// The delays and the passenger-hours lost count the completed journeys only. A journey that did not reach its destination
/// adds nothing to them, so a run that strands passengers can show less delay than one that brings them home late; the
/// journeys not reached say how many were left out.
struct PassengerRunSummary {
	/// Total journeys in the run (rows in PassengerJourneys.txt and JourneyDelays.txt).
	int journeys = 0;
	/// Journeys that reached their destination (Outcome "completed" in PassengerJourneys.txt; numeric Delay in JourneyDelays.txt).
	int completedJourneys = 0;
	/// Journeys that left the network after finding no route (Outcome "no_route" in PassengerJourneys.txt).
	int noRouteJourneys = 0;
	/// Seconds that the passengers of those journeys waited with no train before they gave up, in all (sum of the NoRouteWait
	/// column of ODSummary.txt).
	double noRouteWaitSeconds = 0.0;
	/// Journeys still in progress or not started at the end of the run (Outcome "in_progress" in PassengerJourneys.txt).
	int inProgressJourneys = 0;
	/// Sum of the signed arrival delays of the completed journeys, in seconds (sum of the Delay column of PassengerJourneys.txt
	/// and of the numeric rows of JourneyDelays.txt). Zero when completedJourneys is 0.
	double totalDelaySeconds = 0.0;
	/// Mean arrival delay of the completed journeys, in seconds (totalDelaySeconds / completedJourneys). Zero when
	/// completedJourneys is 0; callers check completedJourneys > 0 because a real mean delay can be negative.
	double meanDelaySeconds = 0.0;
	/// Passenger-hours lost by the completed journeys against their planned arrival: the sum of max(0, Delay) over the
	/// completed journeys, divided by 3600.
	double passengerHoursLost = 0.0;
	/// Journeys that planned again after their first attempt, also when they found no train (Replanned = 1 in PassengerJourneys.txt).
	int replannedJourneys = 0;
	/// Journeys with at least one missed connection (Journey::MissedConnections above 0). No result file has this figure;
	/// the passenger step counts the missed connections during the run.
	int missedConnectionJourneys = 0;
	/// Total boarding refusals by trains across all calls where a train stood (sum of LeftBehind in StationStops.txt).
	int leftBehindEvents = 0;
	/// Distinct passengers refused boarding at least once (from Passenger::TrainThatRefusedBoarding,
	/// Passenger::StopThatRefusedBoarding and Journey::RefusedBy).
	int refusedPassengers = 0;

	/// Journeys that did not reach their destination (noRouteJourneys + inProgressJourneys).
	int notReachedJourneys() const { return noRouteJourneys + inProgressJourneys; }
	/// Mean of noRouteWaitSeconds over the journeys that found no route; 0 when none did.
	double meanNoRouteWaitSeconds() const { return noRouteJourneys > 0 ? noRouteWaitSeconds / noRouteJourneys : 0.0; }
};

/// One journey of a passenger as a completed run with a timetable switch keeps it for the analysis of the switch
/// (diagrams/TransitionPhases.h). It holds the planned departure and the values of the columns Delay, Replanned and Outcome of
/// PassengerJourneys.txt in 12 bytes, so that a run with many passengers keeps it cheaply.
struct PassengerJourneyRecord {
	/// When the passenger is due to enter the network: the departure drawn from the planned departure window of the journey
	/// (Journey::Actual_Planned_Departure_Time), in whole seconds from the start of the run, rounded down. Appeared in
	/// PassengerJourneys.txt is when the passenger actually entered.
	std::int32_t plannedDepartureSeconds = 0;
	/// The arrival delay of a completed journey against the arrival of its first plan (Journey::totalJourneyArrivalDelay); 0 for
	/// any other journey.
	std::int32_t delaySeconds = 0;
	bool completed = false; ///< The passenger reached the destination.
	bool noRoute = false;	///< No train could take the passenger to the destination, so the passenger left the network.
	bool replanned = false; ///< The journey planned again after its first attempt (Journey::IsReplanned).
};
