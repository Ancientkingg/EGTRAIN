#ifndef PassengerRouting_hpp
#define PassengerRouting_hpp

#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

/// Routing of passengers over the timetable of the trains of a run.
///
/// Stations and trains are indices; the caller maps them to the IDs of the run. Times are seconds on one clock of the
/// caller's choice. A search starts at an origin station at a time and finds, for every station, the earliest arrival
/// with at most a given number of transfers, and among the earliest arrivals the one with the fewest trains, and then the one
/// whose last train leaves earlier. It works in
/// rounds: round k holds the best arrivals that use k trains (round-based public transit routing, without the grouping of
/// trains into routes). A router with other than the default CostWeights finds the least generalised cost instead (see
/// CostWeights and Router::search).
namespace passenger_routing {

/// A time that is not reached.
inline constexpr double kUnreached = std::numeric_limits<double>::infinity();

/// Walking time in seconds per platform number of difference between two platforms of a station when the case gives no value.
inline constexpr double kDefaultWalkingSecondsPerPlatform = 30.0;

/// Walking time in seconds between two platforms of a station, from their platform numbers: secondsPerPlatform for each
/// platform number of difference, so none on the same platform. A number of 0 is an unknown platform and needs no walking.
double walkingSeconds(int fromPlatformNumber, int toPlatformNumber, double secondsPerPlatform = kDefaultWalkingSecondsPerPlatform);

/// One stop of a train: where it stops and its planned times. A time below 0 is missing: a train cannot be boarded at a
/// stop without a departure, nor left at a stop without an arrival.
struct Stop {
	int station = -1;		 ///< Index of the station; below 0 for a stop at no station of the router.
	int platformNumber = 0;	 ///< platformNumber of the platform of the stop; 0 when unknown.
	double arrival = -1.0;	 ///< Planned arrival; below 0 when the stop has none.
	double departure = -1.0; ///< Planned departure; below 0 when the stop has none.
};

/// The stops of one train in service order.
struct TrainTimetable {
	std::vector<Stop> stops; ///< The stops in service order.
};

/// What a search knows about a train now: where it can still be boarded, and the times it uses for its stops.
struct TrainState {
	/// The first stop where the train can still be boarded: the stop where it stands, or the next one. The train cannot be
	/// boarded at earlier stops; it is still left at its later stops. A value at or past the last stop leaves the train out.
	std::size_t firstStop = 0;
	/// The number of stops, from the first of its timetable, that the train still serves: a train that ends its run early serves
	/// none after that stop. It cannot be boarded at the last stop it serves, and it cannot be left at the stops after it.
	std::size_t servedStops = std::numeric_limits<std::size_t>::max();
	/// The predicted arrival at each stop of the train, one per stop of its timetable; below 0 at a stop without an arrival.
	/// Empty when the search uses the planned times.
	std::vector<double> arrivals;
	/// The predicted departure at each stop, like arrivals; empty when arrivals is.
	std::vector<double> departures;
	/// Seconds the train is late now, never negative. The search does not read it.
	double delay = 0.0;
	/// True when delay is above the late threshold, so that the times are predicted. The search does not read it.
	bool late = false;
	/// True while a speed limit applies to the train (TrainProgress::limited), or when it passes a speed restriction while that is
	/// in effect (TrainProgress::passages), so that the times are predicted. The search does not read it.
	bool slowed = false;
	/// True when the train is crowded: its passengers on board are above the on-board crowding threshold of its capacity. Only a
	/// search with a crowding weight (CostWeights::crowding) reads it.
	bool crowded = false;

	/// The arrival at stop that a search uses: the predicted one, or the planned one of train when there are none.
	double arrival(const TrainTimetable& train, std::size_t stop) const { return arrivals.empty() ? train.stops[stop].arrival : arrivals[stop]; }
	/// The departure at stop that a search uses: the predicted one, or the planned one of train when there are none.
	double departure(const TrainTimetable& train, std::size_t stop) const {
		return departures.empty() ? train.stops[stop].departure : departures[stop];
	}
	/// The latest time at which a passenger can be on the platform to board the train at stop: the departure there, or, at a stop
	/// without a planned departure, the arrival, as the train leaves such a stop when it gets there. Below 0 when the stop has
	/// neither. A search boards only at stops with a planned departure, where this is departure().
	double boardingDeadline(const TrainTimetable& train, std::size_t stop) const {
		return train.stops[stop].departure >= 0.0 ? departure(train, stop) : arrival(train, stop);
	}
	/// The time at which a passenger who leaves the train at stop is there: arrival(), or below 0 at a stop without a planned
	/// arrival, where a search does not leave the train.
	double alightingTime(const TrainTimetable& train, std::size_t stop) const { return train.stops[stop].arrival < 0.0 ? -1.0 : arrival(train, stop); }
};

/// The late threshold in seconds when the case gives no value: passengers plan on the planned times of a train that is late
/// by this or less.
inline constexpr double kDefaultLateThresholdSeconds = 300.0;

/// Seconds to run lengthMetres at the lower of speedMs, the speed of the train on that stretch without the limit, and limitMs,
/// the speed limit (both m/s). A speed of 0 or less, or one that is not finite, is unknown, and the stretch runs at the limit.
/// Acceleration and braking are not counted.
double limitedStretchSeconds(double lengthMetres, double speedMs, double limitMs);

/// The running times of a train under one speed limit, while that limit applies.
struct LimitPeriod {
	/// When the limit stops applying; kUnreached when it lasts to the end of the route. A run that starts at this time or later
	/// is not limited by it.
	double ends = kUnreached;
	/// runs[s]: seconds the train needs under the limit from stop s to stop s + 1; below 0 when not known.
	std::vector<double> runs;
};

/// A speed restriction on a run of a train that is still to make. It lengthens the run only when the train passes the
/// restricted stretch, from its head reaching it to its tail leaving it, while the restriction is in effect. Times are seconds
/// on the clock of the router; the times along the run are counted without the restriction.
struct RestrictionPassage {
	std::size_t from = 0;	  ///< The run from stop `from` to stop from + 1; TrainProgress::nextStop for the current run.
	bool current = false;	  ///< True for the run from where the train is now to TrainProgress::nextStop.
	double setOff = -1.0;	  ///< When the train sets off on the current run; below 0 for the other runs.
	double runSeconds = 0.0;  ///< Seconds the run takes without the restriction.
	double reaches = 0.0;	  ///< Seconds from the start of the run until the head reaches the stretch.
	double clears = 0.0;	  ///< Seconds from the start of the run until the tail has left the stretch.
	double starts = 0.0;	  ///< When the restriction starts.
	double ends = 0.0;		  ///< When the restriction ends; it applies up to, but not including, this time.
	double lostSeconds = 0.0; ///< Seconds that the restriction adds to the run, above 0.

	/// True when a train that starts the run at leave passes the stretch while the restriction is in effect.
	bool appliesTo(double leave) const { return leave + reaches < ends && leave + clears > starts; }
};

/// What a prediction of the times of a train starts from. Times are seconds on the clock of the router.
struct TrainProgress {
	std::size_t firstStop = 0; ///< TrainState::firstStop.
	double delay = 0.0;		   ///< Seconds the train is late now, never negative.
	double now = 0.0;		   ///< The time now.
	bool standing = false;	   ///< True while the train stands at firstStop.
	/// True while a speed limit applies to the train; nextStop, nextArrival and limits then say what it costs.
	bool limited = false;
	/// The stop the train runs to: firstStop while it stands there, otherwise the first stop ahead of it. At or past the last
	/// stop when there is none.
	std::size_t nextStop = 0;
	/// The earliest arrival at nextStop from where the train is now, under the limit that applies when it sets off from there;
	/// below 0 when it is not known or when no limit applies then.
	double nextArrival = -1.0;
	/// The limits from now on in time order, each from the end of the one before until its own end. A run counts under the limit
	/// that applies when it starts; a run that starts after the last end is not limited. Read from nextStop on.
	std::vector<LimitPeriod> limits;
	/// The speed restrictions on the runs still to make, one per restriction and run, in the order of the runs.
	std::vector<RestrictionPassage> passages;
};

/// The state that a search uses for a train with this timetable and progress. A train that is late by lateThresholdSeconds or
/// less, has no speed limit and is not held keeps its planned times. Otherwise each time is predicted: the planned time plus the
/// delay. A train that stands at firstStop past its planned departure there leaves it now at the earliest, whatever its delay,
/// and its later times move as much, so that it can be boarded until now and never arrives before it leaves. Under a limit
/// each run still to make takes the longer of its planned running time and its running time under the limit, with the time
/// lost carried to the later stops like a delay; a stop without planned times is left as soon as the train gets there, and a
/// standing train leaves its stop now at the earliest. A speed restriction (TrainProgress::passages) that the train passes
/// while it is in effect, on the predicted times, adds its lost seconds to the run: to the running time under the limit, or to
/// the running time without the restriction when no limit applies, and the run then takes the longer of that and its planned
/// running time. The train is then slowed as under a limit; a restriction that it passes outside its period changes nothing.
/// The predicted times never decrease along the stops.
TrainState predictTrainState(const TrainTimetable& timetable, const TrainProgress& progress, double lateThresholdSeconds = kDefaultLateThresholdSeconds);

/// One ride of a plan: a train from the stop where the passenger boards to the stop where the passenger leaves it.
struct Leg {
	std::size_t train = 0;		   ///< Index of the train.
	std::size_t boardStop = 0;	   ///< Index in the stops of the train of the stop where the passenger boards.
	std::size_t alightStop = 0;	   ///< Index in the stops of the train of the stop where the passenger leaves.
	double departure = kUnreached; ///< At boardStop, as the TrainState of the train gives it.
	double arrival = kUnreached;   ///< At alightStop, as the TrainState of the train gives it.
};

/// The rides from the origin to one destination, in travel order; empty when the destination is not reached or is the
/// origin.
struct Plan {
	std::vector<Leg> legs;		 ///< The rides in travel order.
	double arrival = kUnreached; ///< The arrival at the destination; kUnreached when it is not reached.
	/// True when the destination is reached, also when it is the origin and the plan has no legs.
	bool reached() const { return arrival != kUnreached; }
};

/// The weights of the generalised cost by which passengers compare routes. The cost of a route from the time a passenger is ready
/// on a platform is the sum of the seconds of walking to each train times walking, of waiting for it on the platform times waiting,
/// of riding it, from its departure where the passenger boards to its arrival where the passenger leaves it, times inVehicle, and
/// transferSeconds for each train after the first of the journey. On a crowded train (TrainState::crowded) the seconds of riding
/// count crowding times inVehicle. Every weight is 0 or more and crowding 1 or more.
///
/// With the defaults the cost of a route is its travel time, and a search finds the earliest arrival as before.
struct CostWeights {
	double inVehicle = 1.0;		  ///< Weight of a second on board of a train.
	double waiting = 1.0;		  ///< Weight of a second of waiting on a platform.
	double walking = 1.0;		  ///< Weight of a second of walking between two platforms.
	double transferSeconds = 0.0; ///< Cost of each train after the first of the journey, in seconds.
	double crowding = 1.0;		  ///< Factor on inVehicle on a crowded train.

	/// True when every weight has its default, so that a search finds the earliest arrival.
	bool isDefault() const {
		return inVehicle == 1.0 && waiting == 1.0 && walking == 1.0 && transferSeconds == 0.0 && crowding == 1.0;
	}
	/// The weight of a second on board of a train in this state: inVehicle, times crowding when it is crowded.
	double ride(const TrainState& state) const { return state.crowded ? inVehicle * crowding : inVehicle; }
};

/// The result of one search from an origin: the best arrival at every station in every round.
class Search {
public:
	/// The earliest arrival at station with at most maxTransfers transfers; kUnreached when none. With weights that are not the
	/// defaults, the arrival of the plan with the least cost.
	double arrival(std::size_t station) const;
	/// The rides of the earliest arrival at station, with the fewest trains among the earliest. With weights that are not the
	/// defaults, the rides of the least cost (see Router::search).
	Plan plan(std::size_t station) const;

private:
	friend class Router;
	struct Label {
		double arrival = kUnreached;
		int platformNumber = 0;
		std::size_t train = 0;
		std::size_t boardStop = 0;
		std::size_t alightStop = 0;
	};
	/// An arrival at a station of a search by cost: one of the arrivals at the station that no other one beats (see Router::search).
	struct CostLabel {
		double arrival = kUnreached; ///< When the passenger is at the station.
		double cost = 0.0;			 ///< The cost from the origin to here.
		int platformNumber = 0;		 ///< The platform where the passenger is.
		std::size_t train = 0;		 ///< The train that brought the passenger here; unused in round 0.
		std::size_t boardStop = 0;	 ///< The stop of the train where the passenger boarded it.
		std::size_t alightStop = 0;	 ///< The stop of the train where the passenger left it.
		std::size_t previous = 0;	 ///< The label in the round before from which the train was boarded.
		double departure = 0.0;		 ///< The departure of the train where it was boarded.
		/// What the train that the passenger left here could still save over boarding it again from here, which the passenger
		/// cannot do: added to the cost when this label is compared with an arrival that can board that train.
		double lock = 0.0;
	};
	const std::vector<TrainTimetable>* trains_ = nullptr;
	const std::vector<TrainState>* states_ = nullptr;
	std::vector<std::vector<Label>> rounds_; ///< rounds_[k][station]: the best arrival with exactly k trains; round 0 is the origin.
	std::vector<double> best_;				 ///< The best arrival at each station over all rounds.
	/// costRounds_[k]: the labels of a search by cost that round k made, with exactly k trains; round 0 holds the origin.
	std::vector<std::vector<CostLabel>> costRounds_;
	/// For each station the round and index of the label of least cost in costRounds_; empty in a search by arrival.
	std::vector<std::pair<std::size_t, std::size_t>> chosen_;
};

/// The trains of a run, with an index from stations to the trains that stop there.
class Router {
public:
	/// Keeps the timetables. A stop with a station outside stationCount is ignored. A transfer walks secondsPerPlatform per
	/// platform number of difference (see walkingSeconds). The searches compare routes by weights.
	Router(std::vector<TrainTimetable> trains, std::size_t stationCount, double walkingSecondsPerPlatform = kDefaultWalkingSecondsPerPlatform,
		CostWeights weights = {});

	/// The number of trains.
	std::size_t trainCount() const { return trains_.size(); }
	/// The number of stations.
	std::size_t stationCount() const { return stationCount_; }
	/// The timetables of the trains, in the order they were given.
	const std::vector<TrainTimetable>& trains() const { return trains_; }
	/// The weights by which the searches compare routes.
	const CostWeights& weights() const { return weights_; }
	/// Lets passengers board train at stop, where it had no departure, from departure in seconds of the day: a short turn that forms
	/// the train there makes it start at that stop. Nothing changes for a stop that has a departure, or that is the last one.
	void allowBoarding(std::size_t train, std::size_t stop, double departure);

	/// Searches from origin, where the passenger is ready at readyTime, with at most maxTransfers transfers. states holds
	/// one TrainState per train, whose predicted times are empty or one per stop, and must outlive the result, like the
	/// router; other states reach nothing. A transfer needs walkingSeconds between the
	/// platform of the arrival and that of the departure. The first boarding needs walkingSeconds from originPlatformNumber,
	/// the platform where the passenger stands; 0, the default, for a passenger who just entered the station.
	///
	/// With weights that are not the defaults the search finds, for every station, the plan of least cost (CostWeights) with at
	/// most maxTransfers transfers, and among plans of equal cost the earliest arrival, then the fewest trains and then the
	/// last train that leaves earlier. A passenger does not leave a train to board it again at once, boards a train at its first
	/// call at the station and platform that the passenger is in time for, and leaves it at its first call with an arrival at a
	/// station after boarding, as the passenger who follows the plan does. Each round keeps, at each station, every arrival that
	/// no arrival of that round or of an earlier one beats: an arrival on the same platform that is no later and costs no more,
	/// once its waiting from its arrival to the later one is counted, beats it, as it reaches every train the later one reaches
	/// at no more cost. An arrival beats none other at a station where a train departs twice from the same platform, as the
	/// earlier one may have to board that train at its first call there, nor when it comes from a train that calls at a station
	/// twice, as a passenger who rides that train on may not be able to leave it where one who boards it again can.
	Search search(std::size_t origin, double readyTime, int maxTransfers, const std::vector<TrainState>& states,
		int originPlatformNumber = 0) const;

	/// The generalised cost of plan (CostWeights) for a passenger ready at readyTime on the platform with platformNumber, on the
	/// times of the legs and the crowding of states, one per train. The journey has ridden `ridden` trains before the plan, so
	/// that each train of the plan after the first of the journey costs a transfer. With onBoard the passenger is on board of the
	/// train of the first leg at readyTime and stays on it: that leg has no walking, waiting or transfer, and its ride counts
	/// from readyTime. A passenger boards a leg at its departure or, when the departure is unknown or already past, once the
	/// walk there ends. kUnreached when the plan is not reached or names a train or stop that does not exist.
	double cost(const Plan& plan, double readyTime, int platformNumber, const std::vector<TrainState>& states, std::size_t ridden,
		bool onBoard = false) const;

private:
	/// Router::search with weights that are not the defaults.
	Search searchByCost(std::size_t origin, double readyTime, int maxTransfers, const std::vector<TrainState>& states,
		int originPlatformNumber) const;

	std::vector<TrainTimetable> trains_;
	std::size_t stationCount_;
	double walkingSecondsPerPlatform_;
	CostWeights weights_;
	/// For each station, the pairs of train and stop index where a train departs from it.
	std::vector<std::vector<std::pair<std::size_t, std::size_t>>> departures_;
	/// For each train and each of its stops, the stop before it where the train calls at the same station; npos (-1) when there is
	/// none. A passenger leaves a train at the first call at a station after boarding and boards it at the first call in time,
	/// which a search by cost has to follow.
	std::vector<std::vector<std::size_t>> previousCall_;
	/// The trains that call at a station more than once.
	std::vector<std::size_t> revisitingTrains_;
};

} // namespace passenger_routing

#endif
