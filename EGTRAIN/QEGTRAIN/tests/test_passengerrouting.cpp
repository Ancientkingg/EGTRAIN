// Earliest-arrival routing of passengers over the timetable of a run (simulation/PassengerRouting.h).
//
// Stations are numbered 0 to 4 and called A to E in the comments. Times are seconds.

#include "simulation/PassengerRouting.h"

#include <QTest>
#include <algorithm>

#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <random>
#include <vector>

using passenger_routing::CostWeights;
using passenger_routing::kUnreached;
using passenger_routing::limitedStretchSeconds;
using passenger_routing::Plan;
using passenger_routing::Router;
using passenger_routing::Search;
using passenger_routing::Stop;
using passenger_routing::TrainProgress;
using passenger_routing::TrainState;
using passenger_routing::TrainTimetable;

namespace {

constexpr std::size_t A = 0, B = 1, C = 2, D = 3, E = 4;
constexpr std::size_t kStations = 5;

// A stop with an arrival and a departure; -1 leaves a time out.
Stop stop(std::size_t station, double arrival, double departure, int platform = 0) {
	return {static_cast<int>(station), platform, arrival, departure};
}

std::vector<TrainState> fresh(std::size_t trains) {
	return std::vector<TrainState>(trains);
}

// The progress of a train that is `delay` seconds late at `now`, with no speed limit.
TrainProgress lateBy(double delay, double now = 0.0) {
	TrainProgress progress;
	progress.delay = delay;
	progress.now = now;
	return progress;
}

// The state of a train with this progress. The threshold of these tests is 5 minutes; a case has its own.
TrainState predictedState(const TrainTimetable& timetable, const TrainProgress& progress, double lateThresholdSeconds = 300.0) {
	return passenger_routing::predictTrainState(timetable, progress, lateThresholdSeconds);
}

// The clock time hh:mm in seconds.
constexpr double daySeconds(int hours, int minutes) {
	return hours * 3600.0 + minutes * 60.0;
}

// A train from A to B to C: it leaves A at 9:42, is at B from 10:00 to 10:01 and reaches C at 10:16. A to B is 30 km, run at an
// average of 100 km/h.
TrainTimetable aToC() {
	return {{stop(A, -1, daySeconds(9, 42)), stop(B, daySeconds(10, 0), daySeconds(10, 1)), stop(C, daySeconds(10, 16), -1)}};
}

// The progress of aToC under a limit of 40 km/h: running 30 km from A to B takes 2,700 s and 12 km from B to C 1,080 s.
TrainProgress limitedAtA(double now) {
	TrainProgress progress;
	progress.now = now;
	progress.standing = true;
	progress.limited = true;
	progress.limits = {{kUnreached, {30000.0 / (40.0 / 3.6), 12000.0 / (40.0 / 3.6), -1.0}}};
	return progress;
}

// Cost weights with a transfer penalty of `transfer` seconds and a crowding factor of `crowding`, and the default time weights.
CostWeights penaltyAndCrowding(double transfer, double crowding = 1.0) {
	CostWeights weights;
	weights.transferSeconds = transfer;
	weights.crowding = crowding;
	return weights;
}

// The best plan that cheapestByTrying finds: its cost (Router::cost), arrival and number of trains; kUnreached cost and arrival
// when no plan reaches the destination.
struct Cheapest {
	double cost = kUnreached;
	double arrival = kUnreached;
	std::size_t trains = 0;
};

// The plan of least cost from origin to destination over every plan with at most maxTransfers transfers, and among those of equal
// cost the earliest arrival and then the fewest trains, found by trying them all with the rules of a search and of a passenger
// who follows the plan: boarding at a stop from TrainState::firstStop on with a planned departure, before the last stop served
// (TrainState::servedStops), in time after the walk, and not at a later call of the train at the same station and platform
// when an earlier one is in time; leaving at a later stop served with an arrival, at the first call with an arrival at that
// station after the boarding; and not boarding the train just left.
Cheapest cheapestByTrying(const std::vector<TrainTimetable>& trains, const std::vector<TrainState>& states, const CostWeights& weights,
	double secondsPerPlatform, std::size_t origin, double ready, int platform, std::size_t destination, int maxTransfers) {
	using passenger_routing::walkingSeconds;
	constexpr std::size_t kNone = static_cast<std::size_t>(-1);
	Cheapest best;
	std::function<void(std::size_t, double, int, std::size_t, int, double)> explore = [&](std::size_t station, double at, int onPlatform,
																						  std::size_t left, int legs, double cost) {
		if (station == destination) {
			const std::size_t used = static_cast<std::size_t>(legs);
			if (cost < best.cost || (cost == best.cost && (at < best.arrival || (at == best.arrival && used < best.trains))))
				best = {cost, at, used};
			return;
		}
		if (legs > maxTransfers)
			return;
		for (std::size_t train = 0; train < trains.size(); ++train) {
			const std::vector<Stop>& stops = trains[train].stops;
			const TrainState& state = states[train];
			const auto inTime = [&](std::size_t call) {
				return stops[call].departure >= 0.0
					&& at + walkingSeconds(onPlatform, stops[call].platformNumber, secondsPerPlatform) <= state.departure(trains[train], call);
			};
			const std::size_t served = std::min(stops.size(), state.servedStops);
			for (std::size_t board = state.firstStop; board + 1 < served; ++board) {
				if (static_cast<std::size_t>(stops[board].station) != station || train == left || !inTime(board))
					continue;
				bool earlierInTime = false;
				for (std::size_t call = state.firstStop; call < board; ++call)
					earlierInTime = earlierInTime
						|| (stops[call].station == stops[board].station && stops[call].platformNumber == stops[board].platformNumber && inTime(call));
				if (earlierInTime)
					continue;
				const double walk = walkingSeconds(onPlatform, stops[board].platformNumber, secondsPerPlatform);
				const double departure = state.departure(trains[train], board);
				const double boarded = cost + weights.walking * walk + weights.waiting * (departure - at - walk) + (legs > 0 ? weights.transferSeconds : 0.0);
				for (std::size_t alight = board + 1; alight < served; ++alight) {
					const double arrival = state.alightingTime(trains[train], alight);
					if (arrival < 0.0 || stops[alight].station < 0)
						continue;
					bool earlierCall = false;
					for (std::size_t call = board + 1; call < alight; ++call)
						earlierCall = earlierCall || (stops[call].station == stops[alight].station && state.alightingTime(trains[train], call) >= 0.0);
					if (earlierCall)
						continue;
					explore(static_cast<std::size_t>(stops[alight].station), arrival, stops[alight].platformNumber, train, legs + 1,
						boarded + weights.ride(state) * (arrival - departure));
				}
			}
		}
	};
	explore(origin, ready, platform, kNone, 0, 0.0);
	return best;
}

// A random timetable of trainCount trains over kStations stations, in whole seconds: 2 to 6 stops each with stands of up to 300 s,
// some without an arrival or a departure, on platforms 0 to 3 (0 for all with samePlatform). With repeats a train may call at a
// station more than once, at half of such calls on the platform of its call before; without, it calls at each at most once.
std::vector<TrainTimetable> randomTimetable(std::mt19937& random, std::size_t trainCount, bool samePlatform, bool repeats = true) {
	std::uniform_int_distribution<int> stopCount(2, 6), station(0, static_cast<int>(kStations) - 1), start(0, 600), run(30, 200),
		dwell(0, 300), platform(0, 3), percent(0, 99);
	std::vector<TrainTimetable> trains(trainCount);
	for (TrainTimetable& train : trains) {
		double at = start(random);
		const int count = repeats ? stopCount(random) : std::min(stopCount(random), static_cast<int>(kStations));
		const auto called = [&train](int candidate) {
			return std::any_of(train.stops.begin(), train.stops.end(), [candidate](const Stop& before) { return before.station == candidate; });
		};
		for (int index = 0; index < count; ++index) {
			int here = station(random);
			while ((!train.stops.empty() && here == train.stops.back().station) || (!repeats && called(here)))
				here = station(random);
			const double arrival = index == 0 || percent(random) < 10 ? -1.0 : at;
			at += dwell(random);
			const double departure = index + 1 == count || percent(random) < 10 ? -1.0 : at;
			int on = samePlatform ? 0 : platform(random);
			for (const Stop& before : train.stops)
				if (before.station == here && percent(random) < 50)
					on = before.platformNumber;
			train.stops.push_back({here, on, arrival, departure});
			at += run(random);
		}
	}
	return trains;
}

} // namespace

class TestPassengerRouting : public QObject {
	Q_OBJECT

private slots:
	void walkingTimeGrowsWithPlatformDifference();
	void directTrainIsTaken();
	void departedTrainIsNotTaken();
	void earliestArrivalWinsOverEarliestDeparture();
	void walkingTimeSettingChangesTransfers();
	void equalArrivalKeepsFewerTrains();
	void equalArrivalAndTrainsTakesEarlierDeparture();
	void transferLimitIsKept();
	void transferNeedsWalkingTime();
	void trainStateLimitsBoardingAndShiftsTimes();
	void trainThatEndsEarlyServesNoLaterStop();
	void missingTimesBlockBoardingAndAlighting();
	void originAndUnknownStations();
	void statesOfTheWrongSizeReachNothing();
	void delayUpToTheThresholdKeepsPlannedTimes();
	void delayAboveTheThresholdShiftsLaterStops();
	void standingTrainCarriesItsHoldToLaterStops();
	void heldTrainNeverArrivesBeforeItLeaves();
	void negativePredictedTimesAreMissing();
	void stopWithoutTimesIsLeftWhenTheTrainGetsThere();
	void laterLimitTakesOverWhenTheFirstEnds();
	void standingTrainLeavesAStopWithoutTimesNow();
	void stopsAreNeverReachedBeforeTheStopBeforeIsLeft();
	void limitedStretchRunsAtTheLowerSpeed();
	void slowedTrainTakesTheLongerRunningTime();
	void slowedTrainLosesTimeFromWhereItIs();
	void limitThatEndsLeavesLaterRunsAlone();
	void passengerStaysWithLateTrainThatArrivesFirst();
	void transferPenaltyPrefersTheDirectTrain();
	void crowdedTrainIsAvoided();
	void passengerDoesNotLeaveATrainToBoardItAgain();
	void arrivalThatCannotBoardItsTrainAgainKeepsOneThatCan();
	void costCountsEveryPartOfAPlan();
	void searchByCostFindsTheLeastCost();
	void passengerLeavesATrainAtItsFirstCallAtTheStation();
	void passengerBoardsATrainAtItsFirstCallInTime();
	void searchByCostKeepsToTheStopsATrainServes();
	void arrivalThatCannotRideOnKeepsALaterOne();
	void arrivalThatMustBoardTheFirstCallKeepsALaterOne();
	void departureBeforeTheArrivalLocksNothing();
	void searchByCostWithTimeWeightsFindsTheEarliestArrival();
};

void TestPassengerRouting::walkingTimeGrowsWithPlatformDifference() {
	using passenger_routing::walkingSeconds;
	// The same platform needs no walking, an unknown platform neither.
	QCOMPARE(walkingSeconds(2, 2), 0.0);
	QCOMPARE(walkingSeconds(0, 5), 0.0);
	QCOMPARE(walkingSeconds(5, 0), 0.0);
	// 30 s per platform number of difference, in both directions.
	QCOMPARE(walkingSeconds(1, 2), 30.0);
	QCOMPARE(walkingSeconds(1, 3), 60.0);
	QCOMPARE(walkingSeconds(5, 1), 120.0);
	// The seconds per platform are a setting.
	QCOMPARE(walkingSeconds(1, 3, 45.0), 90.0);
	QCOMPARE(walkingSeconds(1, 3, 0.0), 0.0);
}

void TestPassengerRouting::walkingTimeSettingChangesTransfers() {
	// T0 arrives at B on platform 1 at 100; T1 leaves B from platform 3 at 150.
	const std::vector<TrainTimetable> trains{{{stop(A, -1, 50, 1), stop(B, 100, -1, 1)}}, {{stop(B, -1, 150, 3), stop(C, 300, -1)}}};
	const auto states = fresh(2);
	// 2 platforms of difference at 30 s is 60 s: ready at 160, too late for T1.
	QCOMPARE(Router(trains, kStations).search(A, 0, 2, states).arrival(C), kUnreached);
	// At 20 s per platform the walk is 40 s and the passenger is in time.
	QCOMPARE(Router(trains, kStations, 20.0).search(A, 0, 2, states).arrival(C), 300.0);
	// At 0 s per platform a platform number makes no difference.
	QCOMPARE(Router(trains, kStations, 0.0).search(A, 0, 2, states).arrival(C), 300.0);
}

void TestPassengerRouting::directTrainIsTaken() {
	// T0: A 100 - B 200/210 - C 300.
	const Router router({{{stop(A, -1, 100), stop(B, 200, 210), stop(C, 300, -1)}}}, kStations);
	const auto states = fresh(1);
	const Search search = router.search(A, 50, 2, states);
	QCOMPARE(search.arrival(B), 200.0);
	QCOMPARE(search.arrival(C), 300.0);
	QCOMPARE(search.arrival(D), kUnreached);
	const Plan plan = search.plan(C);
	QVERIFY(plan.reached());
	QCOMPARE(plan.legs.size(), std::size_t{1});
	QCOMPARE(plan.legs[0].train, std::size_t{0});
	QCOMPARE(plan.legs[0].boardStop, std::size_t{0});
	QCOMPARE(plan.legs[0].alightStop, std::size_t{2});
	QCOMPARE(plan.legs[0].departure, 100.0);
	QCOMPARE(plan.legs[0].arrival, 300.0);
	// A passenger who is ready exactly at the departure still boards.
	QCOMPARE(router.search(A, 100, 2, states).arrival(C), 300.0);
}

void TestPassengerRouting::departedTrainIsNotTaken() {
	const Router router({{{stop(A, -1, 100), stop(C, 300, -1)}}}, kStations);
	const auto states = fresh(1);
	const Search search = router.search(A, 101, 2, states);
	QCOMPARE(search.arrival(C), kUnreached);
	QVERIFY(!search.plan(C).reached());
	QVERIFY(search.plan(C).legs.empty());
}

void TestPassengerRouting::earliestArrivalWinsOverEarliestDeparture() {
	// T0 leaves first but stops everywhere; T1 leaves later and arrives earlier.
	const Router router({{{stop(A, -1, 100), stop(B, 300, 310), stop(C, 600, -1)}}, {{stop(A, -1, 200), stop(C, 400, -1)}}},
		kStations);
	const auto states = fresh(2);
	const Search search = router.search(A, 0, 2, states);
	QCOMPARE(search.arrival(C), 400.0);
	QCOMPARE(search.plan(C).legs[0].train, std::size_t{1});
	// B is only served by T0.
	QCOMPARE(search.arrival(B), 300.0);
}

void TestPassengerRouting::equalArrivalKeepsFewerTrains() {
	// T0 runs A to C directly, arriving at 500. T1 to B and T2 from B to C also arrive at 500.
	const Router router({{{stop(A, -1, 300), stop(C, 500, -1)}}, {{stop(A, -1, 100), stop(B, 200, -1)}},
							{{stop(B, -1, 250), stop(C, 500, -1)}}},
		kStations);
	const auto states = fresh(3);
	const Plan plan = router.search(A, 0, 2, states).plan(C);
	QCOMPARE(plan.arrival, 500.0);
	QCOMPARE(plan.legs.size(), std::size_t{1});
	QCOMPARE(plan.legs[0].train, std::size_t{0});
}

void TestPassengerRouting::equalArrivalAndTrainsTakesEarlierDeparture() {
	// T0 leaves A at 300 and T1 at 100; both reach C at 500 without a change. The first one listed is not taken.
	const Router router({{{stop(A, -1, 300), stop(C, 500, -1)}}, {{stop(A, -1, 100), stop(C, 500, -1)}}}, kStations);
	const auto states = fresh(2);
	const Plan plan = router.search(A, 0, 2, states).plan(C);
	QCOMPARE(plan.arrival, 500.0);
	QCOMPARE(plan.legs.size(), std::size_t{1});
	QCOMPARE(plan.legs[0].train, std::size_t{1});
	// The predicted times count: with T1 late by 400 s it arrives later and T0 wins on arrival.
	std::vector<TrainState> late = fresh(2);
	late[1] = predictedState(router.trains()[1], lateBy(400.0));
	QCOMPARE(router.search(A, 0, 2, late).plan(C).legs[0].train, std::size_t{0});
	// Equal departure keeps the first train.
	const Router tie({{{stop(A, -1, 100), stop(C, 500, -1)}}, {{stop(A, -1, 100), stop(C, 500, -1)}}}, kStations);
	QCOMPARE(tie.search(A, 0, 2, states).plan(C).legs[0].train, std::size_t{0});
}

void TestPassengerRouting::transferLimitIsKept() {
	// A chain of three trains: A to B, B to C, C to D.
	const Router router({{{stop(A, -1, 100), stop(B, 200, -1)}}, {{stop(B, -1, 250), stop(C, 350, -1)}},
							{{stop(C, -1, 400), stop(D, 500, -1)}}},
		kStations);
	const auto states = fresh(3);
	QCOMPARE(router.search(A, 0, 0, states).arrival(B), 200.0);
	QCOMPARE(router.search(A, 0, 0, states).arrival(C), kUnreached);
	QCOMPARE(router.search(A, 0, 1, states).arrival(C), 350.0);
	QCOMPARE(router.search(A, 0, 1, states).arrival(D), kUnreached);
	const Plan plan = router.search(A, 0, 2, states).plan(D);
	QCOMPARE(plan.arrival, 500.0);
	QCOMPARE(plan.legs.size(), std::size_t{3});
	QCOMPARE(plan.legs[0].train, std::size_t{0});
	QCOMPARE(plan.legs[1].train, std::size_t{1});
	QCOMPARE(plan.legs[2].train, std::size_t{2});
	QCOMPARE(plan.legs[1].departure, 250.0);
	// A negative limit allows no transfer.
	QCOMPARE(router.search(A, 0, -3, states).arrival(C), kUnreached);
}

void TestPassengerRouting::transferNeedsWalkingTime() {
	// T0 arrives at B on platform 1 at 100. T1 leaves B from platform 5 at 200: the walk of 120 s misses it. T2 leaves
	// from platform 2 at 250.
	const Router router({{{stop(A, -1, 50, 1), stop(B, 100, -1, 1)}}, {{stop(B, -1, 200, 5), stop(C, 300, -1)}},
							{{stop(B, -1, 250, 2), stop(C, 350, -1)}}},
		kStations);
	const auto states = fresh(3);
	const Plan plan = router.search(A, 0, 2, states).plan(C);
	QCOMPARE(plan.arrival, 350.0);
	QCOMPARE(plan.legs[1].train, std::size_t{2});
	// A passenger who starts at B needs no walking and takes T1.
	QCOMPARE(router.search(B, 0, 2, states).arrival(C), 300.0);
	// One who stands on platform 1 at B at 100 walks 120 s to platform 5 as well, and misses T1.
	QCOMPARE(router.search(B, 100, 2, states, 1).arrival(C), 350.0);
}

void TestPassengerRouting::trainStateLimitsBoardingAndShiftsTimes() {
	// T0: A 100 - B 200/210 - C 300 - D 400.
	const Router router({{{stop(A, -1, 100), stop(B, 200, 210), stop(C, 300, 310), stop(D, 400, -1)}}}, kStations);
	std::vector<TrainState> states(1);
	// The train has left A and B: it can be boarded at C only.
	states[0].firstStop = 2;
	QCOMPARE(router.search(A, 0, 2, states).arrival(D), kUnreached);
	QCOMPARE(router.search(B, 0, 2, states).arrival(D), kUnreached);
	QCOMPARE(router.search(C, 0, 2, states).arrival(D), 400.0);
	// Predicted times 60 s later move departure and arrival; a passenger who comes after the planned departure still makes it.
	states[0].arrivals = {-1, 260, 360, 460};
	states[0].departures = {160, 270, 370, -1};
	const Plan plan = router.search(C, 350, 2, states).plan(D);
	QCOMPARE(plan.legs[0].departure, 370.0);
	QCOMPARE(plan.arrival, 460.0);
	// A train past its last stop is left out.
	states[0].firstStop = 4;
	QCOMPARE(router.search(C, 0, 2, states).arrival(D), kUnreached);
}

void TestPassengerRouting::trainThatEndsEarlyServesNoLaterStop() {
	// T0: A 100 - B 200/210 - C 300/310 - D 400, and T1: B 250 - D 500.
	const Router router({{{stop(A, -1, 100), stop(B, 200, 210), stop(C, 300, 310), stop(D, 400, -1)}}, {{stop(B, -1, 250), stop(D, 500, -1)}}},
		kStations);
	std::vector<TrainState> states(2);
	QCOMPARE(router.search(A, 0, 2, states).arrival(D), 400.0);
	// A measure ends T0 at C: it is left at B and C, but no longer reaches D, and it cannot be boarded at C.
	states[0].servedStops = 3;
	QCOMPARE(router.search(A, 0, 2, states).arrival(C), 300.0);
	QCOMPARE(router.search(C, 0, 2, states).arrival(D), kUnreached);
	// From A the passenger changes at B to T1.
	const Plan plan = router.search(A, 0, 2, states).plan(D);
	QCOMPARE(plan.arrival, 500.0);
	QCOMPARE(plan.legs.size(), std::size_t{2});
	QCOMPARE(plan.legs[1].train, std::size_t{1});
}

void TestPassengerRouting::missingTimesBlockBoardingAndAlighting() {
	// T0 has no departure at B and no arrival at C.
	const Router router({{{stop(A, -1, 100), stop(B, 200, -1), stop(C, -1, 310), stop(D, 400, -1)}}}, kStations);
	const auto states = fresh(1);
	const Search fromA = router.search(A, 0, 2, states);
	QCOMPARE(fromA.arrival(B), 200.0);
	QCOMPARE(fromA.arrival(C), kUnreached);
	QCOMPARE(fromA.arrival(D), 400.0);
	QCOMPARE(router.search(B, 0, 2, states).arrival(D), kUnreached);
}

void TestPassengerRouting::originAndUnknownStations() {
	// A stop at a station outside the router is ignored.
	const Router router({{{stop(A, -1, 100), stop(7, 150, 160), stop(E, 200, -1)}}}, kStations);
	const auto states = fresh(1);
	const Search search = router.search(A, 30, 2, states);
	QCOMPARE(search.arrival(A), 30.0);
	QVERIFY(search.plan(A).reached());
	QVERIFY(search.plan(A).legs.empty());
	QCOMPARE(search.arrival(E), 200.0);
	QCOMPARE(search.arrival(99), kUnreached);
	// An origin outside the router, or states that do not match the trains, reach nothing.
	QCOMPARE(router.search(99, 0, 2, states).arrival(E), kUnreached);
	QCOMPARE(router.search(A, 0, 2, fresh(2)).arrival(E), kUnreached);
}

void TestPassengerRouting::statesOfTheWrongSizeReachNothing() {
	const Router router({{{stop(A, -1, 100), stop(B, 200, -1)}}}, kStations);
	std::vector<TrainState> states(1);
	states[0].arrivals = {-1, 200, 300};
	states[0].departures = {100, -1, -1};
	QCOMPARE(router.search(A, 0, 2, states).arrival(B), kUnreached);
}

// Up to the threshold of 5 minutes the train keeps its planned times; above it the times are predicted. The case can set another
// threshold.
void TestPassengerRouting::delayUpToTheThresholdKeepsPlannedTimes() {
	const TrainTimetable train = aToC();
	const TrainState onPlan = predictedState(train, lateBy(300.0));
	QVERIFY(onPlan.arrivals.empty());
	QVERIFY(onPlan.departures.empty());
	QVERIFY(!onPlan.late);
	QVERIFY(!onPlan.slowed);
	QCOMPARE(onPlan.delay, 300.0);
	QCOMPARE(onPlan.arrival(train, 1), daySeconds(10, 0));
	const TrainState late = predictedState(train, lateBy(301.0));
	QVERIFY(late.late);
	QCOMPARE(late.arrival(train, 1), daySeconds(10, 0) + 301.0);
	QVERIFY(predictedState(train, lateBy(400.0), 600.0).arrivals.empty());
	QVERIFY(!predictedState(train, lateBy(1.0), 0.0).arrivals.empty());
}

// A train 10 minutes late at A that was due at B at 10:00 is predicted at B at 10:10, and every later time moves as much. A stop
// without a time keeps none.
void TestPassengerRouting::delayAboveTheThresholdShiftsLaterStops() {
	const TrainTimetable train = aToC();
	const TrainState state = predictedState(train, lateBy(600.0));
	QCOMPARE(state.departure(train, 0), daySeconds(9, 52));
	QCOMPARE(state.arrival(train, 1), daySeconds(10, 10));
	QCOMPARE(state.departure(train, 1), daySeconds(10, 11));
	QCOMPARE(state.arrival(train, 2), daySeconds(10, 26));
	QCOMPARE(state.arrival(train, 0), -1.0);
	QCOMPARE(state.departure(train, 2), -1.0);
}

// A train that stands at A 80 s after its planned departure is late by 80 s, within the threshold: it can be boarded at A now, and
// its later stops move by the 80 s it is held, since it cannot reach them on time.
void TestPassengerRouting::standingTrainCarriesItsHoldToLaterStops() {
	const TrainTimetable train = aToC();
	TrainProgress progress = lateBy(80.0, daySeconds(9, 42) + 80.0);
	progress.standing = true;
	const TrainState state = predictedState(train, progress);
	QVERIFY(!state.late);
	QCOMPARE(state.departure(train, 0), daySeconds(9, 42) + 80.0);
	QCOMPARE(state.arrival(train, 1), daySeconds(10, 0) + 80.0);
	QCOMPARE(state.departure(train, 1), daySeconds(10, 1) + 80.0);
	// Before its planned departure it keeps its planned times, and so does a train late by 80 s that is not held.
	progress.now = daySeconds(9, 40);
	QVERIFY(predictedState(train, progress).departures.empty());
	QVERIFY(predictedState(train, lateBy(80.0, daySeconds(9, 50))).departures.empty());
}

// A leaves at 100 and B is reached at 160; the train still stands at A at 200. It leaves A at 200 and reaches B at 260, also when
// the delay it is known to have is smaller than the time it is held.
void TestPassengerRouting::heldTrainNeverArrivesBeforeItLeaves() {
	const TrainTimetable train{{stop(A, -1, 100), stop(B, 160, -1)}};
	TrainProgress progress = lateBy(0.0, 200.0);
	progress.standing = true;
	const TrainState state = predictedState(train, progress);
	QCOMPARE(state.departure(train, 0), 200.0);
	QCOMPARE(state.arrival(train, 1), 260.0);
	const Router router({train}, kStations);
	const std::vector<TrainState> states{state};
	const Plan plan = router.search(A, 150, 2, states).plan(B);
	QCOMPARE(plan.legs.size(), std::size_t{1});
	QVERIFY(plan.legs[0].departure <= plan.legs[0].arrival);
}

// A predicted time below 0 is missing, like a planned one: a train cannot be left at a stop without a predicted arrival.
void TestPassengerRouting::negativePredictedTimesAreMissing() {
	const Router router({{{stop(A, -1, 100), stop(B, 200, -1)}}}, kStations);
	std::vector<TrainState> states(1);
	states[0].arrivals = {-1, -1};
	states[0].departures = {100, -1};
	QCOMPARE(router.search(A, 0, 2, states).arrival(B), kUnreached);
	states[0].arrivals = {-1, 200};
	states[0].departures = {-1, -1};
	QCOMPARE(router.search(A, -10, 2, states).arrival(B), kUnreached);
}

// The train enters at A, where it has no times, and is planned at B 2 km on 100 s after it sets off at 9:42. Under a limit of
// 10 m/s it needs 200 s from A, so it is predicted at B 100 s late.
void TestPassengerRouting::stopWithoutTimesIsLeftWhenTheTrainGetsThere() {
	const TrainTimetable train{{stop(A, -1, -1), stop(B, daySeconds(9, 42) + 100.0, daySeconds(9, 44)), stop(C, daySeconds(9, 50), -1)}};
	TrainProgress progress;
	progress.now = daySeconds(9, 40);
	progress.limited = true;
	progress.nextArrival = daySeconds(9, 42);
	progress.limits = {{kUnreached, {200.0, 300.0, -1.0}}};
	const TrainState state = predictedState(train, progress);
	QCOMPARE(state.arrival(train, 1), daySeconds(9, 42) + 200.0);
	QCOMPARE(state.departure(train, 1), daySeconds(9, 44) + 100.0);
	QCOMPARE(state.arrival(train, 2), daySeconds(9, 50) + 100.0);
}

// Two limits: the first, under which A to B takes 2,700 s, ends at 10:10; the second, under which B to C takes 1,200 s, lasts.
// The train leaves B at 10:28 under the second limit.
void TestPassengerRouting::laterLimitTakesOverWhenTheFirstEnds() {
	const TrainTimetable train = aToC();
	TrainProgress progress = limitedAtA(daySeconds(9, 42));
	progress.limits[0].ends = daySeconds(10, 10);
	progress.limits.push_back({kUnreached, {1800.0, 1200.0, -1.0}});
	const TrainState state = predictedState(train, progress);
	QCOMPARE(state.arrival(train, 1), daySeconds(10, 27));
	QCOMPARE(state.arrival(train, 2), daySeconds(10, 28) + 1200.0);
}

// The plain rule: 30 km under a limit of 40 km/h take 30,000 m / 11.11 m/s = 2,700 s. A stretch whose line speed is below the
// limit runs at its line speed, so it loses nothing to the limit.
void TestPassengerRouting::limitedStretchRunsAtTheLowerSpeed() {
	QCOMPARE(limitedStretchSeconds(30000.0, 0.0, 40.0 / 3.6), 2700.0);
	QCOMPARE(limitedStretchSeconds(30000.0, 160.0 / 3.6, 40.0 / 3.6), 2700.0);
	QCOMPARE(limitedStretchSeconds(1000.0, 10.0, 20.0), 100.0);
	QCOMPARE(limitedStretchSeconds(1000.0, std::numeric_limits<double>::infinity(), 20.0), 50.0);
}

// The train stands at A on time under a limit of 40 km/h. A to B, run in 18 minutes, takes 2,700 s under the limit, so the train is
// predicted at B at 10:27. The 27 minutes lost carry over to C, where the 12 km take 1,080 s under the limit, more than the 15
// planned minutes.
void TestPassengerRouting::slowedTrainTakesTheLongerRunningTime() {
	const TrainTimetable train = aToC();
	const TrainState state = predictedState(train, limitedAtA(daySeconds(9, 42)));
	QVERIFY(state.slowed);
	QVERIFY(!state.late);
	QCOMPARE(state.departure(train, 0), daySeconds(9, 42));
	QCOMPARE(state.arrival(train, 1), daySeconds(10, 27));
	QCOMPARE(state.departure(train, 1), daySeconds(10, 28));
	QCOMPARE(state.arrival(train, 2), daySeconds(10, 46));
	// A run that is faster under the limit than planned keeps its planned running time.
	TrainProgress fast = limitedAtA(daySeconds(9, 42));
	fast.limits[0].runs = {600.0, 600.0, -1.0};
	const TrainState onPlan = predictedState(train, fast);
	QCOMPARE(onPlan.arrival(train, 1), daySeconds(10, 0));
	QCOMPARE(onPlan.arrival(train, 2), daySeconds(10, 16));
	// A train that is also late adds the loss to its delay.
	TrainProgress late = limitedAtA(daySeconds(9, 52));
	late.delay = 600.0;
	QCOMPARE(predictedState(train, late).arrival(train, 1), daySeconds(10, 37));
}

// The train runs from A to B: under the limit it reaches B at 10:05 from where it is now. That arrival counts when it is later
// than the planned one plus the delay, and the run to C follows from it.
void TestPassengerRouting::slowedTrainLosesTimeFromWhereItIs() {
	const TrainTimetable train = aToC();
	TrainProgress progress = limitedAtA(daySeconds(9, 55));
	progress.standing = false;
	progress.firstStop = 1;
	progress.nextStop = 1;
	progress.nextArrival = daySeconds(10, 5);
	const TrainState state = predictedState(train, progress);
	QCOMPARE(state.arrival(train, 1), daySeconds(10, 5));
	QCOMPARE(state.arrival(train, 2), daySeconds(10, 6) + 1080.0);
	progress.nextArrival = daySeconds(9, 58);
	QCOMPARE(predictedState(train, progress).arrival(train, 1), daySeconds(10, 0));
	progress.delay = 240.0;
	QCOMPARE(predictedState(train, progress).arrival(train, 1), daySeconds(10, 4));
}

// The limit ends at 10:10, before the train leaves B at 10:28: the run to C keeps its planned running time.
void TestPassengerRouting::limitThatEndsLeavesLaterRunsAlone() {
	const TrainTimetable train = aToC();
	TrainProgress progress = limitedAtA(daySeconds(9, 42));
	progress.limits[0].ends = daySeconds(10, 10);
	const TrainState state = predictedState(train, progress);
	QCOMPARE(state.arrival(train, 1), daySeconds(10, 27));
	QCOMPARE(state.arrival(train, 2), daySeconds(10, 43));
}

// T0 is planned from A at 9:00 to B at 10:00, T1 20 minutes later. A passenger stays with T0 while it is 10 minutes late, as it still
// arrives first, and takes T1 when T0 is 30 minutes late.
void TestPassengerRouting::passengerStaysWithLateTrainThatArrivesFirst() {
	const Router router({{{stop(A, -1, daySeconds(9, 0)), stop(B, daySeconds(10, 0), -1)}}, {{stop(A, -1, daySeconds(9, 20)), stop(B, daySeconds(10, 20), -1)}}},
		kStations);
	std::vector<TrainState> states = fresh(2);
	states[0] = predictedState(router.trains()[0], lateBy(600.0));
	Plan plan = router.search(A, daySeconds(8, 50), 2, states).plan(B);
	QCOMPARE(plan.legs[0].train, std::size_t{0});
	QCOMPARE(plan.arrival, daySeconds(10, 10));
	states[0] = predictedState(router.trains()[0], lateBy(1800.0));
	plan = router.search(A, daySeconds(8, 50), 2, states).plan(B);
	QCOMPARE(plan.legs[0].train, std::size_t{1});
	QCOMPARE(plan.arrival, daySeconds(10, 20));
}

// At 100 the train stands at A, which has no times; B is 2 km on and planned at 200. Under 36 km/h it leaves A now and is at B at
// 300.
void TestPassengerRouting::standingTrainLeavesAStopWithoutTimesNow() {
	const TrainTimetable train{{stop(A, -1, -1), stop(B, 200, -1)}};
	TrainProgress progress;
	progress.now = 100.0;
	progress.standing = true;
	progress.limited = true;
	progress.limits = {{kUnreached, {200.0, -1.0}}};
	QCOMPARE(predictedState(train, progress).arrival(train, 1), 300.0);
}

// The train leaves A at 100 under a limit that ends at 200 and reaches C, which has no times, at 300. The run on from C is not
// limited, but the train cannot reach B, planned at 220, before it leaves C.
void TestPassengerRouting::stopsAreNeverReachedBeforeTheStopBeforeIsLeft() {
	const TrainTimetable train{{stop(A, -1, 100), stop(C, -1, -1), stop(B, 220, -1)}};
	TrainProgress progress;
	progress.now = 100.0;
	progress.standing = true;
	progress.limited = true;
	progress.limits = {{200.0, {200.0, 50.0, -1.0}}};
	const TrainState state = predictedState(train, progress);
	QCOMPARE(state.departure(train, 0), 100.0);
	QVERIFY(state.arrival(train, 2) >= 300.0);
}

// T0 runs from A to C direct and arrives at 600; T1 to B and T2 from B to C arrive at 400. Without weights the change wins; a
// transfer penalty of 300 s makes it cost 700 against 600, and the direct train wins, while one of 100 s keeps the change.
void TestPassengerRouting::transferPenaltyPrefersTheDirectTrain() {
	const std::vector<TrainTimetable> trains{{{stop(A, -1, 100), stop(C, 600, -1)}}, {{stop(A, -1, 100), stop(B, 200, -1)}},
		{{stop(B, -1, 250), stop(C, 400, -1)}}};
	const auto states = fresh(3);
	QCOMPARE(Router(trains, kStations).search(A, 0, 2, states).plan(C).legs.size(), std::size_t{2});
	const Router penalised(trains, kStations, 30.0, penaltyAndCrowding(300.0));
	const Search search = penalised.search(A, 0, 2, states);
	const Plan plan = search.plan(C);
	QCOMPARE(plan.legs.size(), std::size_t{1});
	QCOMPARE(plan.legs[0].train, std::size_t{0});
	QCOMPARE(plan.arrival, 600.0);
	QCOMPARE(search.arrival(C), 600.0);
	QCOMPARE(penalised.cost(plan, 0, 0, states, 0), 600.0);
	QCOMPARE(Router(trains, kStations, 30.0, penaltyAndCrowding(100.0)).search(A, 0, 2, states).plan(C).legs.size(), std::size_t{2});
	// B is still reached by T1.
	QCOMPARE(search.arrival(B), 200.0);
}

// T0 leaves A at 100 and reaches C at 300; T1 leaves at 200 and reaches C at 450. Crowded, T0 costs 100 s of waiting and 200 s of
// riding at twice the weight, 500 against 450 for T1.
void TestPassengerRouting::crowdedTrainIsAvoided() {
	const std::vector<TrainTimetable> trains{{{stop(A, -1, 100), stop(C, 300, -1)}}, {{stop(A, -1, 200), stop(C, 450, -1)}}};
	const Router router(trains, kStations, 30.0, penaltyAndCrowding(0.0, 2.0));
	std::vector<TrainState> states = fresh(2);
	QCOMPARE(router.search(A, 0, 2, states).plan(C).legs[0].train, std::size_t{0});
	states[0].crowded = true;
	const Plan plan = router.search(A, 0, 2, states).plan(C);
	QCOMPARE(plan.legs[0].train, std::size_t{1});
	QCOMPARE(router.cost(plan, 0, 0, states, 0), 450.0);
	// Without a crowding weight a crowded train counts as any other.
	QCOMPARE(Router(trains, kStations).search(A, 0, 2, states).plan(C).legs[0].train, std::size_t{0});
}

// T0 is crowded and stands at B from 200 to 400. Leaving it there and boarding it again would turn 200 s of riding at three times
// the weight into 200 s of waiting, but a passenger stays on board.
void TestPassengerRouting::passengerDoesNotLeaveATrainToBoardItAgain() {
	const Router router({{{stop(A, -1, 100), stop(B, 200, 400), stop(C, 500, -1)}}}, kStations, 30.0, penaltyAndCrowding(0.0, 3.0));
	std::vector<TrainState> states = fresh(1);
	states[0].crowded = true;
	const Plan plan = router.search(A, 100, 2, states).plan(C);
	QCOMPARE(plan.legs.size(), std::size_t{1});
	QCOMPARE(router.cost(plan, 100, 0, states, 0), 1200.0);
}

// A ride costs twice a wait. T0 reaches B at 200 and stands there until 400; T1 reaches B at 205. At B the arrival on T0 costs 200
// and the one on T1 210, but only the one on T1 can board T0 at B and wait on the platform: T1 then T0 costs 605 to C, staying on
// T0 800.
void TestPassengerRouting::arrivalThatCannotBoardItsTrainAgainKeepsOneThatCan() {
	CostWeights weights;
	weights.inVehicle = 2.0;
	const Router router({{{stop(A, -1, 100), stop(B, 200, 400), stop(C, 500, -1)}}, {{stop(A, -1, 100), stop(B, 205, -1)}}}, kStations, 30.0,
		weights);
	const auto states = fresh(2);
	const Plan plan = router.search(A, 100, 2, states).plan(C);
	QCOMPARE(plan.legs.size(), std::size_t{2});
	QCOMPARE(plan.legs[0].train, std::size_t{1});
	QCOMPARE(plan.legs[1].train, std::size_t{0});
	QCOMPARE(router.cost(plan, 100, 0, states, 0), 605.0);
	QCOMPARE(cheapestByTrying(router.trains(), states, weights, 30.0, A, 100, 0, C, 2).cost, 605.0);
}

// T0 runs from A (platform 1) at 100 to B (platform 2) at 200; T1 from B (platform 4) at 300 to C at 400, crowded.
void TestPassengerRouting::costCountsEveryPartOfAPlan() {
	CostWeights weights;
	weights.inVehicle = 1.5;
	weights.waiting = 2.0;
	weights.walking = 3.0;
	weights.transferSeconds = 100.0;
	weights.crowding = 2.0;
	const Router router({{{stop(A, -1, 100, 1), stop(B, 200, -1, 2)}}, {{stop(B, -1, 300, 4), stop(C, 400, -1)}}}, kStations, 30.0, weights);
	std::vector<TrainState> states = fresh(2);
	states[1].crowded = true;
	const Plan plan{{{0, 0, 1, 100.0, 200.0}, {1, 0, 1, 300.0, 400.0}}, 400.0};
	// From platform 3 at 0: a walk of 60 s (180) and a wait of 40 s (80) for T0, its ride (150), a walk of 60 s (180) and a wait
	// of 40 s (80) at B, a transfer (100) and the crowded ride of T1 (300).
	QCOMPARE(router.cost(plan, 0, 3, states, 0), 1070.0);
	// After another train of the journey the first boarding is a transfer too.
	QCOMPARE(router.cost(plan, 0, 3, states, 1), 1170.0);
	// On board of T0 at 150 the passenger rides on: 50 s of riding (75) and the rest from B.
	QCOMPARE(router.cost(plan, 150, 0, states, 1, true), 735.0);
	// A passenger who comes after the departure boards when the walk ends, and pays no wait.
	const Plan late{{{1, 0, 1, 300.0, 400.0}}, 400.0};
	QCOMPARE(router.cost(late, 320, 4, states, 0), 240.0);
	QCOMPARE(router.cost(Plan(), 0, 0, states, 0), kUnreached);
	const Plan unknown{{{5, 0, 1, 300.0, 400.0}}, 400.0};
	QCOMPARE(router.cost(unknown, 0, 0, states, 0), kUnreached);
}

// A passenger leaves a train at its first call at a station after boarding, as the trips of the plan do. T0 calls at B twice, at
// platform 1 at 100 and at platform 4 at 300; U leaves platform 4 of B at 330 for D. A ride costs a wait and walking twice as
// much. Riding T0 to its second call at B would cost 530, but the passenger leaves it at the first: 100 s of riding, a walk of
// 90 s (180) and a wait of 140 s (280) at B, and U (170).
void TestPassengerRouting::passengerLeavesATrainAtItsFirstCallAtTheStation() {
	CostWeights weights;
	weights.waiting = 2.0;
	weights.walking = 2.0;
	const Router router({{{stop(A, -1, 0, 1), stop(B, 100, 110, 1), stop(C, 200, 210), stop(B, 300, 310, 4), stop(E, 400, -1)}},
							{{stop(B, -1, 330, 4), stop(D, 500, -1)}}},
		kStations, 30.0, weights);
	const auto states = fresh(2);
	const Plan plan = router.search(A, 0, 2, states, 1).plan(D);
	QCOMPARE(plan.legs.size(), std::size_t{2});
	QCOMPARE(plan.legs[0].alightStop, std::size_t{1});
	QCOMPARE(router.cost(plan, 0, 1, states, 0), 730.0);
}

// A passenger boards a train at its first call at the station and platform that it reaches in time, as the trips of the plan do.
// T0 calls at B twice on platform 1, leaving at 100 and at 300, and reaches E at 400. A ride costs three times a wait: boarding
// at the second call would cost 600, but the passenger boards at the first, 100 s of waiting and 300 s of riding.
void TestPassengerRouting::passengerBoardsATrainAtItsFirstCallInTime() {
	CostWeights weights;
	weights.inVehicle = 3.0;
	const Router router({{{stop(B, -1, 100, 1), stop(C, 150, 160), stop(B, 250, 300, 1), stop(E, 400, -1)}}}, kStations, 30.0, weights);
	const auto states = fresh(1);
	const Plan plan = router.search(B, 0, 2, states, 1).plan(E);
	QCOMPARE(plan.legs.size(), std::size_t{1});
	QCOMPARE(plan.legs[0].boardStop, std::size_t{0});
	QCOMPARE(router.cost(plan, 0, 1, states, 0), 1000.0);
	// From 150 the first call is gone, and the passenger boards at the second.
	QCOMPARE(router.search(B, 150, 2, states, 1).plan(E).legs[0].boardStop, std::size_t{2});
}

// An arrival from a train that calls at a station twice keeps a later arrival that boards that train again, even when it is
// cheaper once it waits: riding on, it would have to leave the train at the first call at the next station. A wait costs three
// times a ride. T0 runs A 0, B 100/110, C 200/210 and B again at 300; U leaves B at 320 for D at 400; W leaves A at 50 and
// reaches C at 205. Riding T0 to C costs 200, less than W to C with its wait (305) and the wait to 205. But on T0 from A the
// passenger leaves at the first call at B, 220 s before U (840 in all), while W, T0 from C and U cost 550.
void TestPassengerRouting::arrivalThatCannotRideOnKeepsALaterOne() {
	CostWeights weights;
	weights.waiting = 3.0;
	const Router router({{{stop(A, -1, 0), stop(B, 100, 110), stop(C, 200, 210), stop(B, 300, -1)}}, {{stop(B, -1, 320), stop(D, 400, -1)}},
							{{stop(A, -1, 50), stop(C, 205, -1)}}},
		kStations, 30.0, weights);
	const auto states = fresh(3);
	const Plan plan = router.search(A, 0, 2, states).plan(D);
	QCOMPARE(router.cost(plan, 0, 0, states, 0), 550.0);
	QCOMPARE(plan.legs.size(), std::size_t{3});
}

// An earlier arrival at a station where a train departs twice from the same platform keeps a later one, even when it is
// cheaper once it waits: it has to board at the first call and ride round. A ride costs three times a wait. T0 leaves B at 100,
// calls at C and leaves B again at 300 for E at 400; V reaches B from A at 10 and W at 200. From V the passenger boards T0 at
// 100 (1,020 in all); from W at 300 (1,000 in all), although the arrival from V costs less than that from W with the wait to 200.
void TestPassengerRouting::arrivalThatMustBoardTheFirstCallKeepsALaterOne() {
	CostWeights weights;
	weights.inVehicle = 3.0;
	const Router router({{{stop(B, -1, 100), stop(C, 150, 160), stop(B, 250, 300), stop(E, 400, -1)}}, {{stop(A, -1, 0), stop(B, 10, -1)}},
							{{stop(A, -1, 0), stop(B, 200, -1)}}},
		kStations, 30.0, weights);
	const auto states = fresh(3);
	const Plan plan = router.search(A, 0, 2, states).plan(E);
	QCOMPARE(router.cost(plan, 0, 0, states, 0), 1000.0);
	QCOMPARE(plan.legs.front().train, std::size_t{2});
}

// A departure before the arrival at a stop, as broken data can have, gives an arrival there no credit over a later one. A ride
// costs three times a wait. T0 reaches B at 300 and leaves it at 200; T1 leaves A at 100 and reaches B at 350; U leaves B at 400
// for D at 500. The arrival from T1 costs 850 against 900 from T0, and the plan through T1 costs 1200 against 1300.
void TestPassengerRouting::departureBeforeTheArrivalLocksNothing() {
	CostWeights weights;
	weights.inVehicle = 3.0;
	const Router router({{{stop(A, -1, 0), stop(B, 300, 200), stop(C, 400, -1)}}, {{stop(A, -1, 100), stop(B, 350, -1)}},
							{{stop(B, -1, 400), stop(D, 500, -1)}}},
		kStations, 30.0, weights);
	const auto states = fresh(3);
	const Plan plan = router.search(A, 0, 2, states).plan(D);
	QCOMPARE(router.cost(plan, 0, 0, states, 0), 1200.0);
	QCOMPARE(plan.legs.front().train, std::size_t{1});
}

// A search by cost, like a search by arrival, neither boards a train at the last stop it serves nor leaves it after that stop.
void TestPassengerRouting::searchByCostKeepsToTheStopsATrainServes() {
	// T0: A 100 - B 200/210 - C 300/310 - D 400, and T1: B 250 - D 500. No train is crowded.
	const Router router({{{stop(A, -1, 100), stop(B, 200, 210), stop(C, 300, 310), stop(D, 400, -1)}}, {{stop(B, -1, 250), stop(D, 500, -1)}}},
		kStations, 30.0, penaltyAndCrowding(0.0, 2.0));
	std::vector<TrainState> states(2);
	QCOMPARE(router.search(A, 0, 2, states).arrival(D), 400.0);
	// A measure ends T0 at C: it is left at B and C, but no longer reaches D, and it cannot be boarded at C.
	states[0].servedStops = 3;
	QCOMPARE(router.search(A, 0, 2, states).arrival(C), 300.0);
	QCOMPARE(router.search(C, 0, 2, states).arrival(D), kUnreached);
	// From A the passenger changes at B to T1.
	const Plan plan = router.search(A, 0, 2, states).plan(D);
	QCOMPARE(plan.arrival, 500.0);
	QCOMPARE(plan.legs.size(), std::size_t{2});
	QCOMPARE(plan.legs[1].train, std::size_t{1});
}

// On random timetables with random weights, the plan that a search by cost finds costs as little as the cheapest plan found by
// trying every plan, from every origin to every destination, and of the plans of that cost it arrives earliest and then has the
// fewest trains; none is found where no plan reaches. The last 1000 networks have no train that calls at a station twice, where
// arrivals beat others by the finite lock.
void TestPassengerRouting::searchByCostFindsTheLeastCost() {
	std::mt19937 random(7); // NOLINT(bugprone-random-generator-seed): the same networks on every run
	const double inVehicle[] = {0.0, 0.5, 1.0, 2.0};
	const double waiting[] = {0.0, 0.5, 1.0, 2.0, 3.0};
	const double walking[] = {0.0, 1.0, 2.5};
	const double transfer[] = {0.0, 60.0, 300.0};
	const double crowding[] = {1.0, 1.5, 3.0};
	std::uniform_int_distribution<int> pick(0, 99), transfers(0, 3), readyAt(0, 400), firstStop(0, 1), servedStops(1, 4);
	int compared = 0;
	for (int network = 0; network < 2000; ++network) {
		const std::vector<TrainTimetable> trains = randomTimetable(random, 12, false, network < 1000);
		std::vector<TrainState> states = fresh(trains.size());
		for (TrainState& state : states) {
			state.crowded = pick(random) < 30;
			state.firstStop = pick(random) < 10 ? static_cast<std::size_t>(firstStop(random)) : 0;
			if (pick(random) < 10)
				state.servedStops = static_cast<std::size_t>(servedStops(random));
		}
		CostWeights weights;
		weights.inVehicle = inVehicle[pick(random) % 4];
		weights.waiting = waiting[pick(random) % 5];
		weights.walking = walking[pick(random) % 3];
		weights.transferSeconds = transfer[pick(random) % 3];
		weights.crowding = crowding[pick(random) % 3];
		if (weights.isDefault())
			weights.transferSeconds = 60.0;
		const Router router(trains, kStations, 30.0, weights);
		const int maxTransfers = transfers(random);
		for (std::size_t origin = 0; origin < kStations; ++origin) {
			const double ready = readyAt(random);
			const int platform = pick(random) % 4;
			const Search search = router.search(origin, ready, maxTransfers, states, platform);
			for (std::size_t destination = 0; destination < kStations; ++destination) {
				const Cheapest cheapest = cheapestByTrying(trains, states, weights, 30.0, origin, ready, platform, destination, maxTransfers);
				const double expected = cheapest.cost;
				const Plan plan = search.plan(destination);
				const double found = router.cost(plan, ready, platform, states, 0);
				if (expected == kUnreached) {
					QVERIFY2(!plan.reached(), qPrintable(QStringLiteral("network %1 from %2 to %3").arg(network).arg(origin).arg(destination)));
					continue;
				}
				QVERIFY2(std::fabs(found - expected) < 1e-6,
					qPrintable(QStringLiteral("network %1 from %2 to %3: %4 instead of %5").arg(network).arg(origin).arg(destination).arg(found).arg(expected)));
				QCOMPARE(search.arrival(destination), plan.arrival);
				// The times and weights are multiples of a quarter, so that equal costs are equal exactly.
				QVERIFY2(plan.arrival == cheapest.arrival && plan.legs.size() == cheapest.trains,
					qPrintable(QStringLiteral("network %1 from %2 to %3: arrival %4 with %5 trains instead of %6 with %7")
							.arg(network)
							.arg(origin)
							.arg(destination)
							.arg(plan.arrival)
							.arg(plan.legs.size())
							.arg(cheapest.arrival)
							.arg(cheapest.trains)));
				++compared;
			}
		}
	}
	QVERIFY(compared > 1000);
}

// With the time weights at their defaults and a transfer penalty far below a second, a search by cost finds the earliest arrival
// at every station, as a search by arrival does, on timetables in whole seconds without walking.
void TestPassengerRouting::searchByCostWithTimeWeightsFindsTheEarliestArrival() {
	std::mt19937 random(2026); // NOLINT(bugprone-random-generator-seed): the same networks on every run
	std::uniform_int_distribution<int> transfers(0, 2), readyAt(0, 400);
	for (int network = 0; network < 300; ++network) {
		const std::vector<TrainTimetable> trains = randomTimetable(random, 8, true);
		const auto states = fresh(trains.size());
		const Router byArrival(trains, kStations);
		const Router byCost(trains, kStations, 30.0, penaltyAndCrowding(0.001));
		const int maxTransfers = transfers(random);
		for (std::size_t origin = 0; origin < kStations; ++origin) {
			const double ready = readyAt(random);
			const Search earliest = byArrival.search(origin, ready, maxTransfers, states);
			const Search cheapest = byCost.search(origin, ready, maxTransfers, states);
			for (std::size_t destination = 0; destination < kStations; ++destination) {
				QCOMPARE(cheapest.arrival(destination), earliest.arrival(destination));
				QCOMPARE(cheapest.plan(destination).legs.size(), earliest.plan(destination).legs.size());
			}
		}
	}
}

QTEST_APPLESS_MAIN(TestPassengerRouting)
#include "test_passengerrouting.moc"
