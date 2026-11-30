// Length of a stop with and without passengers.
//
// A train of the scene tests/fixtures/scenes/crossovers stands at its last stop. The test counts the steps it stands
// there, in the order of a step of the simulation: the movement of the train, then the passenger phase that may lengthen
// the stop. The planned dwell is set below and above the dwell that one boarding passenger needs, with nobody waiting and
// with one passenger waiting. The stop lasts the planned dwell unless the passengers need longer. A step is one second.

#include "scene/SceneModel.h"
#include "simulation/DispatchMeasures.h"
#include "simulation/Infrastructure.h"
#include "simulation/NumberGenerator.h"
#include "simulation/PassengerFlow.h"
#include "simulation/PassengerHistory.h"
#include "simulation/PassengerResults.h"
#include "simulation/Passengers.h"
#include "simulation/RollingStock.h"
#include "simulation/Signalling.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"
#include "support/PassengerStep.h"
#include "util/Log.h"

#include <QScopeGuard>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <list>
#include <string>

static bool near(double a, double b) {
	return std::fabs(a - b) < 1e-4;
}

namespace {

constexpr int kFirstStep = 2;
constexpr int kLastStep = 400;

// The train entered at step 1, stands at the last stop of its service from step 2 and has no planned departure there.
Train trainAtLastStop(const Train& native, double plannedDwell) {
	Train service = native;
	service.departure_time = 1;
	const int station = service.numStations - 1;
	service.Stations[station].StepStopped = 0;
	service.Stations[station].StopTime = plannedDwell;
	service.ScheduledDepartures[station] = -1;
	service.stop = 1;
	service.instant_spatial_position[1] = service.stationRoutePositionMeters(station) - 0.002;
	service.instant_train_speed[1] = 0;
	service.trainDescription = "T1";
	return service;
}

// Passengers who wait for the train at its stop `at` (the last stop when -1), with a journey from there to its first stop.
std::list<Passenger> waitingFor(const Train& train, int count, int at = -1) {
	std::list<Passenger> passengers;
	const Node& stop = train.Stations[at < 0 ? train.numStations - 1 : at];
	for (int index = 0; index < count; ++index) {
		Passenger passenger;
		passenger.ID = "P" + std::to_string(index);
		passenger.IsIntheNetwork = true;
		passenger.CurrentStatus = PassengerStatus::OnPlatform;
		passenger.Current_Train_To_Wait = train.trainDescription;
		passenger.Current_WaitingStationID = stop.stationName;
		passenger.Current_WaitingStationPlatformID = stop.stationPlatformId;
		Journey journey;
		journey.ID = passenger.ID + ".j";
		journey.Dep_Station_ID = stop.stationName;
		journey.Arr_Station_ID = train.Stations[0].stationName;
		journey.N_Trips = 1;
		journey.IsJourneyStarted = true;
		Trip trip;
		trip.TripID = passenger.ID + ".t";
		trip.JourneyID = journey.ID;
		trip.Dep_Station_ID = stop.stationName;
		trip.Arr_Station_ID = journey.Arr_Station_ID;
		trip.Dep_Station_Platform_ID = stop.stationPlatformId;
		trip.TrainServiceDescription = train.trainDescription;
		trip.IsTripStarted = true;
		trip.Actual_Departure_Time = 0;
		journey.Trips.push_back(trip);
		passenger.Journeys.push_back(journey);
		passenger.current_JourneyID = journey.ID;
		passenger.current_TripID = trip.TripID;
		passenger.Current_Arrival_Station = journey.Arr_Station_ID;
		passengers.push_back(passenger);
	}
	return passengers;
}

// The number of steps at which the train stands at the stop, or -1 when it does not leave. The train is the only train of the run.
int lengthOfStop(const Train& native, double plannedDwell, int waiting) {
	Train service = trainAtLastStop(native, plannedDwell);
	const Node& stop = service.Stations[service.numStations - 1];
	StationPlatform platform;
	platform.StationID = stop.stationName;
	platform.ID = stop.stationPlatformId;
	std::list<Passenger> passengers = waitingFor(service, waiting);
	for (const Passenger& passenger : passengers)
		platform.Current_List_Pax_On_Platform.emplace_back(passenger.ID, 0.0);
	PassengerStepScope scope(defaultRun());
	scope.set({service}, std::move(passengers), {platform});
	defaultRun().settings.startingSimulationTime = 0;
	Train& moving = defaultRun().trains[0];

	for (int step = kFirstStep; step < kLastStep; ++step) {
		moving.trajectoryComputationIncludingMovingBlock(step);
		simulateTrainPassengerInteractions(defaultRun(), step);
		if (!moving.StoppedForServiceStop)
			return step - kFirstStep;
	}
	return -1;
}

// A passenger on board of the train who alights at its last stop and waits there, on the platform of the train, for a train T2
// to the first stop.
Passenger changingAtLastStop(const Train& train) {
	const Node& stop = train.Stations[train.numStations - 1];
	Passenger passenger;
	passenger.ID = "changer";
	passenger.IsIntheNetwork = true;
	passenger.CurrentStatus = PassengerStatus::OnBoard;
	passenger.Current_Train_Boarded = train.trainDescription;
	passenger.Current_Arrival_Station = stop.stationName;
	Journey journey;
	journey.ID = "changer.j";
	journey.Dep_Station_ID = train.Stations[1].stationName;
	journey.Arr_Station_ID = train.Stations[0].stationName;
	journey.N_Trips = 2;
	journey.IsJourneyStarted = true;
	Trip arriving;
	arriving.TripID = "changer.1";
	arriving.JourneyID = journey.ID;
	arriving.Dep_Station_ID = journey.Dep_Station_ID;
	arriving.Arr_Station_ID = stop.stationName;
	arriving.Arr_Station_Platform_ID = stop.stationPlatformId;
	arriving.TrainServiceDescription = train.trainDescription;
	arriving.IsTripStarted = true;
	Trip onward;
	onward.TripID = "changer.2";
	onward.JourneyID = journey.ID;
	onward.Dep_Station_ID = stop.stationName;
	onward.Dep_Station_Platform_ID = stop.stationPlatformId;
	onward.Arr_Station_ID = journey.Arr_Station_ID;
	onward.TrainServiceDescription = "T2";
	journey.Trips = {arriving, onward};
	passenger.Journeys.push_back(journey);
	passenger.current_JourneyID = journey.ID;
	passenger.current_TripID = arriving.TripID;
	return passenger;
}

// The dwell that the passengers give the train at its last stop when one passenger boards and one alights who then waits on
// the platform of the train for another train. The platform has room for `capacity` passengers.
double dwellWithChangeOnPlatform(const Train& native, int capacity) {
	Train service = trainAtLastStop(native, 0.0);
	service.Current_OnBoard_Passengers = 1;
	const int station = service.numStations - 1;
	StationPlatform platform;
	platform.StationID = service.Stations[station].stationName;
	platform.ID = service.Stations[station].stationPlatformId;
	platform.Max_Passenger_Volume = capacity;
	std::list<Passenger> passengers = waitingFor(service, 1);
	platform.Current_List_Pax_On_Platform.emplace_back(passengers.front().ID, 0.0);
	passengers.push_back(changingAtLastStop(service));
	PassengerStepScope scope(defaultRun());
	scope.set({service}, std::move(passengers), {platform});
	defaultRun().settings.startingSimulationTime = 0;
	Train& moving = defaultRun().trains[0];
	moving.trajectoryComputationIncludingMovingBlock(kFirstStep);
	simulateTrainPassengerInteractions(defaultRun(), kFirstStep);
	return moving.Stations[station].StopTime;
}

// The dwell of the passengers when one passenger boards: the fixed time of the stop and the time of that passenger at
// the one door that is used.
double boardingOnlyDwell(const Train& train) {
	const float* beta = train.GibsonDwellTimeParameters;
	return static_cast<double>(beta[0]) + beta[2];
}

const Train& nativeTrain() {
	return defaultRun().trains[0];
}

} // namespace

class TestStopDwell : public QObject {
	Q_OBJECT

private slots:
	void initTestCase();
	void passengerDwell();
	void stopLength_data();
	void stopLength();
	void morePassengersLengthenStop();
	void passengerWhoChangesOnThePlatformCountsOnce();
	void stationPositionsCacheMatchesComputation();
	void fractionalWagonCount_data();
	void fractionalWagonCount();
	/// Dwell at the legacy calibration point: 10 boarding and 10 alighting passengers per door.
	void legacyCalibrationPoint();
	/// Dwell control shortens a late train's dwell to max(min, scheduled), leaves excess passengers behind and records the measure,
	/// but not for lateness that its own holds at earlier stops caused.
	void dwellControlShortensLateTrainAndLeavesBehind();
	/// Dwell control extends a bunched train's dwell up to max hold while passengers keep boarding, and extends rather than shortens when both late and bunched.
	/// A hold ends when the run of the train ends at the stop.
	void dwellControlExtendsBunchedTrainAndBoardsDuringHold();
	/// A train held by dwell control before a single-track zone does not hold the zone while dwelling.
	void dwellControlHoldLeavesSingleTrackZoneFree();


private:
	// The dwell that one boarding passenger needs (8 s with the parameters of the builder), and planned dwells below and
	// above it.
	int m_needed = 0;
	int m_below = 0;
	int m_above = 0;
};

void TestStopDwell::initTestCase() {
	// The scene prepares a run.
	const auto loaded = loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/crossovers");
	QVERIFY(!hasErrors(loaded.diagnostics));
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), loaded.scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), loaded.scene, "baseline", {{"F1", 1}})));
	QCOMPARE(defaultRun().numTrains, 1);
	defaultRun().settings.PAX_GUI = true;
	eglog::setSink([](eglog::Category, eglog::Level, const std::string&) {});
	m_needed = static_cast<int>(boardingOnlyDwell(nativeTrain()));
	m_below = 4;
	m_above = m_needed + 15;
}

// The dwell of the passengers alone: nobody gives none, one passenger gives the fixed time of the stop and the time of
// that passenger at the one door that is used.
void TestStopDwell::passengerDwell() {
	Train formula = nativeTrain();
	formula.Current_OnBoard_Passengers = 0;
	const float* beta = formula.GibsonDwellTimeParameters;
	const auto dwell = [&formula, beta](int boarding, int alighting) {
		return formula.computePaxDependentDwellTimeAtStations(boarding, alighting, 0.0, beta[0], beta[1], beta[2], beta[3], beta[4], beta[5], beta[6], beta[7]);
	};
	const double boardingOnly = boardingOnlyDwell(formula);
	const double alightingOnly = static_cast<double>(beta[0]) + beta[5] * std::exp(-static_cast<double>(beta[6]));
	QCOMPARE_EQ(dwell(0, 0), 0.0);
	QVERIFY2(near(dwell(1, 0), boardingOnly), "one boarding passenger: the fixed time and one boarding time");
	QVERIFY2(near(dwell(0, 1), alightingOnly), "one alighting passenger: the fixed time and one alighting time");
	// More passengers need a longer dwell.
	QCOMPARE_GT(dwell(80, 0), dwell(1, 0));
	QCOMPARE_GT(dwell(0, 80), dwell(0, 1));
}

void TestStopDwell::stopLength_data() {
	QTest::addColumn<int>("planned");
	QTest::addColumn<int>("waiting");
	QTest::addColumn<int>("expected");
	QTest::newRow("nobody waits, planned dwell below the passenger dwell: the planned dwell") << m_below << 0 << m_below;
	QTest::newRow("nobody waits, planned dwell above the passenger dwell: the planned dwell") << m_above << 0 << m_above;
	QTest::newRow("one passenger boards, planned dwell below the passenger dwell: the passenger dwell") << m_below << 1 << m_needed;
	QTest::newRow("one passenger boards, planned dwell above the passenger dwell: the planned dwell") << m_above << 1 << m_above;
}

void TestStopDwell::stopLength() {
	QFETCH(int, planned);
	QFETCH(int, waiting);
	QFETCH(int, expected);
	QCOMPARE(lengthOfStop(nativeTrain(), planned, waiting), expected);
}

void TestStopDwell::morePassengersLengthenStop() {
	QCOMPARE_GT(lengthOfStop(nativeTrain(), m_below, 8), m_needed);
}

// One passenger waits for the train and boards. One alights and waits on the same platform for another train. The platform
// holds 2 passengers then: the one who waited and the one from the train. That is half of a platform for 4, under the
// crowding threshold, so the dwell is that of a platform with room to spare. A platform for 2 is crowded and lengthens it.
void TestStopDwell::passengerWhoChangesOnThePlatformCountsOnce() {
	const double roomy = dwellWithChangeOnPlatform(nativeTrain(), 1000);
	QCOMPARE_GT(roomy, 0.0);
	QVERIFY2(near(dwellWithChangeOnPlatform(nativeTrain(), 4), roomy), "2 passengers do not crowd a platform for 4");
	QCOMPARE_GT(dwellWithChangeOnPlatform(nativeTrain(), 2), roomy);
}

// Within a step of a run the route position of a stop can come from the cache of the train. It equals the computation for every
// stop on both routes of the scene, also after a change of the route, of the X of a stop or of the arrival name of a stop at X 0.
void TestStopDwell::stationPositionsCacheMatchesComputation() {
	Train train = nativeTrain();
	QCOMPARE(defaultRun().infra.routes.size(), std::size_t{2});
	// The first stop, A, lies at X 0, so the cache does not keep its position.
	QCOMPARE(train.numStations, 3);
	QCOMPARE_EQ(train.Stations[0].X, 0.0);
	QVERIFY(train.Stations[1].X != 0 && train.Stations[2].X != 0);
	// Every stop, and an index on either side, gives the result of the computation, bit for bit.
	const auto matches = [&train] {
		for (int stop = -1; stop <= train.numStations; ++stop) {
			const double cached = train.stationRoutePositionMeters(stop);
			const double computed = train.uncachedStationRoutePositionMeters(stop);
			if (std::memcmp(&cached, &computed, sizeof(double)) != 0)
				return false;
		}
		return true;
	};
	// The number of stops whose position the cache holds now.
	const auto held = [&train] {
		int count = 0;
		for (int stop = 0; stop < train.numStations; ++stop) {
			double position = 0.0;
			count += train.stepCache.findStationPosition(stop, train.indexOfRoute, train.Stations[stop].X, position) ? 1 : 0;
		}
		return count;
	};

	int step = 1;
	for (int route : {0, 1, 0}) {
		// A run does not change the route of a train, but the route is part of the key.
		train.indexOfRoute = route;
		train.stepCache.beginStep(step++);
		QCOMPARE(held(), 0);
		QVERIFY(matches());
		QCOMPARE(held(), 2);
		train.stepCache.endStep();
		// The positions are kept while each step follows the one before.
		train.stepCache.beginStep(step++);
		QCOMPARE(held(), 2);
		QVERIFY(matches());
		train.stepCache.endStep();
	}
	// The X of a stop is part of the key.
	const double second = train.uncachedStationRoutePositionMeters(1);
	train.Stations[1].X += 0.05;
	QVERIFY(train.uncachedStationRoutePositionMeters(1) != second);
	train.stepCache.beginStep(step++);
	QCOMPARE(held(), 1);
	QVERIFY(matches());
	// A stop at X 0 takes its position from the stations of the run by its arrival name, which an arrival can change.
	const double byName = train.uncachedStationRoutePositionMeters(0);
	train.StationArrivalNames[0] = train.Stations[2].stationName;
	QVERIFY(train.uncachedStationRoutePositionMeters(0) != byName);
	QVERIFY(matches());
	train.stepCache.endStep();
	// Outside a step every position is computed, and a step that does not follow the last one starts empty.
	QCOMPARE(held(), 0);
	QVERIFY(matches());
	train.stepCache.beginStep(0);
	QCOMPARE(held(), 0);
	train.stepCache.endStep();
}

void TestStopDwell::fractionalWagonCount_data() {
	QTest::addColumn<double>("wagons");
	QTest::newRow("half a wagon: the two doors of the power unit") << 0.5;
	QTest::newRow("two and a half wagons: the six doors of three cars") << 2.5;
}

// A scene can give a unit a fractional number of wagons. The passengers are split over the power unit and the whole
// wagons, two doors to a car, so the fraction adds no door: one boarding passenger gives the fixed time and one boarding
// time, and a larger flow gives the dwell of the whole wagons.
void TestStopDwell::fractionalWagonCount() {
	QFETCH(double, wagons);
	// The two dwells of a comparison draw the same split of the passengers at the doors.
	const NumberGenerator draws = defaultRun().numberGenerator;
	const auto dwell = [&draws](double count, int boarding, int alighting) {
		Train formula = nativeTrain();
		formula.number_of_wagons = count;
		formula.Current_OnBoard_Passengers = 0;
		defaultRun().numberGenerator = draws;
		const float* beta = formula.GibsonDwellTimeParameters;
		return formula.computePaxDependentDwellTimeAtStations(boarding, alighting, 0.0, beta[0], beta[1], beta[2], beta[3], beta[4], beta[5], beta[6], beta[7]);
	};
	QCOMPARE(dwell(wagons, 1, 0), boardingOnlyDwell(nativeTrain()));
	QCOMPARE_EQ(dwell(wagons, 40, 20), dwell(std::floor(wagons), 40, 20));
}

// A door with 10 boarding and 10 alighting passengers gives the legacy calibration dwell of 40 s (within rounding
// of beta6) with no crowding terms.
void TestStopDwell::legacyCalibrationPoint() {
	Train formula = nativeTrain();
	formula.number_of_wagons = 0;
	formula.Current_OnBoard_Passengers = 0;
	constexpr unsigned long kSeedB = 987654321;
	const NumberGenerator savedDraws = defaultRun().numberGenerator;
	// The seed splits 20 boarding and 20 alighting passengers into exactly 10 of each on both doors of the car.
	defaultRun().numberGenerator = NumberGenerator(kSeedB);
	const int previousThreshold = defaultRun().settings.passengerCarBoardingThreshold;
	defaultRun().settings.passengerCarBoardingThreshold = 25;
	const auto restoreSettings = qScopeGuard([savedDraws, previousThreshold] {
		defaultRun().settings.passengerCarBoardingThreshold = previousThreshold;
		defaultRun().numberGenerator = savedDraws;
	});
	const float* beta = formula.GibsonDwellTimeParameters;
	const double dwell = formula.computePaxDependentDwellTimeAtStations(
		20, 20, 0.0, beta[0], beta[1], beta[2], beta[3], beta[4], beta[5], beta[6], beta[7]);
	const double expected = static_cast<double>(beta[0]) + 10.0 * beta[2]
		+ 10.0 * (beta[5] * std::exp(-static_cast<double>(beta[6]) * 10.0));
	QVERIFY2(near(dwell, expected), "10 boarding and 10 alighting passengers give the calibrated dwell");
	QVERIFY2(near(dwell, 40.1379), "pins the dwell of 40.1379 s that beta6 = 0.04 gives");
}

void TestStopDwell::dwellControlShortensLateTrainAndLeavesBehind() {
	constexpr int kStandStart = 200;
	const auto runShortenCase = [](double scheduledDwell, double minDwell, double arrivalLateness, bool controlOn, double heldEarlier) {
		// The stop is an intermediate one: dwell control leaves the dwell at the last stop of a train alone.
		Train service = nativeTrain();
		service.trainDescription = "T1";
		service.departure_time = 1;
		const int stop = 1;
		service.Stations[stop].StepStopped = 0;
		service.Stations[stop].StopTime = scheduledDwell;
		service.Stations[stop].dwellTime = scheduledDwell;
		service.StationDwellControlSeconds[0] = heldEarlier; // dwell control held the train this long at the stop before
		service.ScheduledArrivals[stop] = kStandStart - arrivalLateness;
		service.ScheduledDepartures[stop] = kStandStart - arrivalLateness + scheduledDwell;
		service.stop = kStandStart - 1;
		service.instant_spatial_position[kStandStart - 1] = service.stationRoutePositionMeters(stop) - 0.002;
		service.instant_train_speed[kStandStart - 1] = 0.0;
		StationPlatform platform;
		platform.StationID = service.Stations[stop].stationName;
		platform.ID = service.Stations[stop].stationPlatformId;
		std::list<Passenger> passengers = waitingFor(service, 40, stop);
		for (const Passenger& passenger : passengers)
			platform.Current_List_Pax_On_Platform.emplace_back(passenger.ID, 0.0);
		PassengerStepScope scope(defaultRun());
		scope.set({service}, std::move(passengers), {platform});
		defaultRun().settings.startingSimulationTime = 0;
		defaultRun().settings.dwellControl = controlOn;
		defaultRun().settings.dwellControlMinSeconds = minDwell;
		defaultRun().settings.dwellControlLateThresholdSeconds = 60.0;
		defaultRun().appliedMeasures.clear();
		defaultRun().numberGenerator = NumberGenerator(kDefaultRandomSeed);
		Train& moving = defaultRun().trains[0];
		int stoodSteps = -1;
		for (int step = kStandStart; step < kStandStart + 200; ++step) {
			moving.trajectoryComputationIncludingMovingBlock(step);
			simulateTrainPassengerInteractions(defaultRun(), step);
			if (!moving.StoppedForServiceStop) {
				stoodSteps = step - kStandStart;
				break;
			}
		}
		const StopCallCounts* counts = defaultRun().stopCalls.find(0, stop);
		const int boarded = counts != nullptr ? counts->boarded : 0;
		const int leftBehind = counts != nullptr ? counts->leftBehind : 0;
		const double delta = moving.StationDwellControlSeconds[stop];
		const std::string stopsFile = stationStopsText(defaultRun());
		const std::size_t measures = defaultRun().appliedMeasures.size();
		const auto& events = defaultRun().passengerHistory.events();
		const auto dwellRefusals = std::count_if(events.begin(), events.end(), [](const PassengerEvent& event) {
			return event.kind == PassengerEventKind::Refused && event.reason == PassengerEventReason::DwellShortened;
		});
		// the total of the station on its card
		const auto totals = defaultRun().stationPlanTotals.find(service.Stations[stop].stationName);
		const int stationLeftBehind = totals != defaultRun().stationPlanTotals.end() ? totals->second.leftBehind : 0;
		return std::make_tuple(stoodSteps, boarded, leftBehind, delta, stopsFile, measures, static_cast<int>(dwellRefusals), stationLeftBehind);
	};

	// Off: full model dwell, all 40 board, no dwell control columns in StationStops.txt.
	const auto [offDwell, offBoarded, offLeft, offDelta, offStops, offMeasures, offDwellRefusals, offCard] = runShortenCase(15.0, 20.0, 120.0, false, 0.0);
	QCOMPARE_GT(offDwell, 35);
	QCOMPARE(offBoarded, 40);
	QCOMPARE(offLeft, 0);
	QCOMPARE_EQ(offDelta, 0.0);
	QVERIFY(offStops.find("DwellWon") == std::string::npos);
	QCOMPARE(offMeasures, std::size_t{0});
	QCOMPARE(offDwellRefusals, 0);
	QCOMPARE(offCard, 0);

	// On and late (120 s > 60 s), minimum 19.5 s: closes at 20 s, leaves excess passengers behind.
	const auto [minDwell, minBoarded, minLeft, minDelta, minStops, minMeasures, minDwellRefusals, minCard] = runShortenCase(15.0, 19.5, 120.0, true, 0.0);
	QCOMPARE(minDwell, 20);
	QCOMPARE_GT(minLeft, 0);
	QCOMPARE(minBoarded + minLeft, 40);
	QCOMPARE_EQ(minDelta, -static_cast<double>(offDwell - 20));
	QVERIFY(minStops.find("\tDwellWon\tDwellAdded\n") != std::string::npos);
	QCOMPARE(minMeasures, std::size_t{1});
	// Each passenger left behind is refused for the shortened dwell, not for a full train.
	QCOMPARE(minDwellRefusals, minLeft);
	// The station card counts each of these refusals once in its total of passengers left behind.
	QCOMPARE(minCard, minLeft);

	// On and late, scheduled (25) > min (20): closes at max(20, 25) = 25 s.
	const auto [schedDwell, schedBoarded, schedLeft, schedDelta, schedStops, schedMeasures, schedDwellRefusals, schedCard] = runShortenCase(25.0, 20.0, 120.0, true, 0.0);
	QCOMPARE(schedDwell, 25);
	QCOMPARE_GT(schedLeft, 0);
	QCOMPARE(schedBoarded + schedLeft, 40);
	QCOMPARE_LT(schedDelta, 0.0);
	QCOMPARE(schedMeasures, std::size_t{1});
	QCOMPARE(schedDwellRefusals, schedLeft);

	// On and at the lateness threshold: does not shorten, all 40 board.
	const auto [onTimeDwell, onTimeBoarded, onTimeLeft, onTimeDelta, onTimeStops, onTimeMeasures, onTimeDwellRefusals, onTimeCard] = runShortenCase(15.0, 20.0, 60.0, true, 0.0);
	QCOMPARE(onTimeDwell, offDwell);
	QCOMPARE(onTimeBoarded, 40);
	QCOMPARE(onTimeLeft, 0);
	QCOMPARE_EQ(onTimeDelta, 0.0);
	QCOMPARE(onTimeMeasures, std::size_t{0});
	QCOMPARE(onTimeDwellRefusals, 0);

	// 120 s late after a hold of 70 s at the stop before: 50 s of the lateness is not its own hold, below the threshold, so the
	// dwell is not shortened. After a hold of 50 s, 70 s remain and it is.
	const auto [heldDwell, heldBoarded, heldLeft, heldDelta, heldStops, heldMeasures, heldDwellRefusals, heldCard] = runShortenCase(15.0, 20.0, 120.0, true, 70.0);
	QCOMPARE(heldDwell, offDwell);
	QCOMPARE(heldBoarded, 40);
	QCOMPARE(heldLeft, 0);
	QCOMPARE_EQ(heldDelta, 0.0);
	QCOMPARE(heldMeasures, std::size_t{0});
	QCOMPARE(heldDwellRefusals, 0);
	const auto [shortHoldDwell, shortHoldBoarded, shortHoldLeft, shortHoldDelta, shortHoldStops, shortHoldMeasures, shortHoldRefusals, shortHoldCard] =
		runShortenCase(15.0, 20.0, 120.0, true, 50.0);
	QCOMPARE(shortHoldDwell, 20);
	QCOMPARE(shortHoldBoarded + shortHoldLeft, 40);
	QCOMPARE(shortHoldRefusals, shortHoldLeft);
	QCOMPARE_LT(shortHoldDelta, 0.0);
	QCOMPARE(shortHoldMeasures, std::size_t{1});
}

void TestStopDwell::dwellControlExtendsBunchedTrainAndBoardsDuringHold() {
	// The leader left B at 500 s, 200 s after its scheduled departure.
	// With runEndStep, a cancellation from B in that step ends the run of the follower there; leftAtStop says it left the network.
	bool leftAtStop = false;
	const auto runExtendCase = [&leftAtStop](double followerSchedArr, double followerSchedDep, int followerStandStart, int lateArrivalPaxTime,
								   int runEndStep = -1) {
		Train leader = nativeTrain();
		leader.trainDescription = "L1";
		const int stop = 1; // Station B (intermediate stop, not terminus)
		leader.ScheduledArrivals[stop] = 280.0;
		leader.ScheduledDepartures[stop] = 300.0;
		leader.StationDepartures[stop] = 500.0; // leader departed late at 500 s
		leader.OutOfSimulation = true;

		Train follower = nativeTrain();
		follower.trainDescription = "L2";
		follower.departure_time = 1;
		follower.Stations[stop].dwellTime = 20.0;
		follower.Stations[stop].StopTime = 20.0;
		follower.Stations[stop].StepStopped = 0;
		follower.ScheduledArrivals[stop] = followerSchedArr;
		follower.ScheduledDepartures[stop] = followerSchedDep;
		follower.stop = followerStandStart - 1;
		follower.instant_spatial_position[followerStandStart - 1] = follower.stationRoutePositionMeters(stop) - 0.002;
		follower.instant_train_speed[followerStandStart - 1] = 0.0;

		StationPlatform platform;
		platform.StationID = follower.Stations[stop].stationName;
		platform.ID = follower.Stations[stop].stationPlatformId;
		// One passenger arrives during the hold.
		Passenger pax;
		pax.ID = "late-arriver";
		pax.IsIntheNetwork = false;
		Journey journey;
		journey.ID = "j1";
		journey.Mode = JourneyMode::Assigned;
		journey.Dep_Station_ID = platform.StationID;
		journey.Arr_Station_ID = follower.Stations[2].stationName;
		journey.Actual_Planned_Departure_Time = lateArrivalPaxTime;
		journey.N_Trips = 1;
		Trip trip;
		trip.TripID = "t1";
		trip.JourneyID = "j1";
		trip.Dep_Station_ID = platform.StationID;
		trip.Arr_Station_ID = journey.Arr_Station_ID;
		trip.Dep_Station_Platform_ID = platform.ID;
		trip.TrainServiceDescription = follower.trainDescription;
		journey.Trips.push_back(trip);
		pax.Journeys.push_back(journey);

		PassengerStepScope scope(defaultRun());
		scope.set({leader, follower}, {pax}, {platform});
		defaultRun().settings.startingSimulationTime = 0;
		defaultRun().settings.dwellControl = true;
		defaultRun().settings.dwellControlMaxHoldSeconds = 60.0;
		defaultRun().settings.dwellControlHeadwayFraction = 0.8;
		defaultRun().settings.dwellControlLateThresholdSeconds = 60.0;
		defaultRun().appliedMeasures.clear();
		Train& moving = defaultRun().trains[1];
		int departStep = -1;
		for (int step = followerStandStart; step < followerStandStart + 200; ++step) {
			if (step == runEndStep) {
				DispatchMeasure cancel;
				cancel.id = "cancel-from-b";
				cancel.serviceId = moving.serviceId;
				cancel.occurrence = moving.serviceOccurrence;
				cancel.fromStation = moving.Stations[stop].stationName;
				cancel.timeSeconds = step;
				applyMeasure(defaultRun(), cancel, step);
			}
			enterPassengersAndRefreshPlatforms(defaultRun(), step);
			moving.trajectoryComputationIncludingMovingBlock(step);
			simulateTrainPassengerInteractions(defaultRun(), step);
			if (!moving.StoppedForServiceStop) {
				departStep = step;
				break;
			}
		}
		const int boarded = defaultRun().stopCalls.find(1, stop) != nullptr ? defaultRun().stopCalls.find(1, stop)->boarded : 0;
		const double delta = moving.StationDwellControlSeconds[stop];
		// The record of the hold gives the seconds that the stop shows.
		const bool extendedMeasure = std::any_of(defaultRun().appliedMeasures.begin(), defaultRun().appliedMeasures.end(),
			[delta](const AppliedMeasure& applied) {
				return applied.effects.front().outcome == MeasureOutcome::DwellExtended && applied.effects.front().dwellDeltaSeconds == delta;
			});
		leftAtStop = moving.leftNetworkAtStop;
		return std::make_tuple(departStep, boarded, delta, extendedMeasure);
	};

	// Follower scheduled dep 600 (scheduled headway 300, target gap 240). Leader left at 500.
	// Uncontrolled departure is 601 (gap 101 < 240), the 60 s hold limit from the end of the model dwell gives a departure at 660.
	// Passenger arrives at 630 (during the hold) and boards.
	const auto [dep1, boarded1, delta1, ext1] = runExtendCase(580.0, 600.0, 580, 630);
	QCOMPARE(dep1, 660);
	QCOMPARE(boarded1, 1);
	QCOMPARE_EQ(delta1, 59.0);
	QVERIFY(ext1);

	// An early train serves the entire hold within its wait for its scheduled departure.
	const auto [earlyDeparture, earlyBoarded, earlyAdded, earlyMeasure] = runExtendCase(580.0, 600.0, 510, 575);
	QCOMPARE(earlyDeparture, 601);
	QCOMPARE(earlyBoarded, 1);
	QCOMPARE_EQ(earlyAdded, 0.0);
	QVERIFY(!earlyMeasure);

	// Follower is BOTH late (arrived at 670, 90 s late > 60 s) AND too close to leader (gap 690 - 500 = 190 < 240):
	// extends by 50 s (to 740) to reach the target gap.
	const auto [dep2, boarded2, delta2, ext2] = runExtendCase(580.0, 600.0, 670, 710);
	QCOMPARE(dep2, 740);
	QCOMPARE(boarded2, 1);
	QCOMPARE_EQ(delta2, 50.0);
	QVERIFY(ext2);

	// The run of the held follower ends at B at 620 s: it leaves the network at once, after 19 s of the hold.
	const auto [endDeparture, endBoarded, endAdded, endMeasure] = runExtendCase(580.0, 600.0, 580, 610, 620);
	QCOMPARE(endDeparture, 620);
	QCOMPARE(endBoarded, 1);
	QCOMPARE_EQ(endAdded, 19.0);
	QVERIFY(endMeasure);
	QVERIFY(leftAtStop);

	// Its run ends at B at 590 s, before the hold would add time: it leaves when the dwell without the hold ends, and nothing is added.
	const auto [earlyEndDeparture, earlyEndBoarded, earlyEndAdded, earlyEndMeasure] = runExtendCase(580.0, 600.0, 580, 585, 590);
	QCOMPARE(earlyEndDeparture, 601);
	QCOMPARE(earlyEndBoarded, 1);
	QCOMPARE_EQ(earlyEndAdded, 0.0);
	QVERIFY(earlyEndMeasure);
	QVERIFY(leftAtStop);
}

void TestStopDwell::dwellControlHoldLeavesSingleTrackZoneFree() {
	// L1 is held at B until 440 s (scheduled 300 s) and clears C before 740 s.
	// L2 arrives at B at 700 s (scheduled dep 720 s; scheduled headway 420 s, target gap 336 s) and is held by dwell control
	// for 55 s (until 776 s). Opposing R1 enters at 740 s and reserves the single-track zone 5-B0..6-B0 while L2 holds.
	const auto loaded = loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/line");
	QVERIFY(!hasErrors(loaded.diagnostics));
	SceneModel scene = loaded.scene;
	scene.settings.durationSeconds = 1800.0;
	scene.settings.dwellControl = true;
	scene.settings.dwellControlMaxHoldSeconds = 60.0;
	scene.settings.dwellControlHeadwayFraction = 0.8;
	SceneSignallingArea area;
	area.id = "area.all";
	area.startKm = 0.0;
	area.endKm = 16.0;
	area.level = 0;
	scene.signallingAreas = {area};
	scene.singleTrackRestrictions = {{"5-B0", "6-B0", "4-B0", "7-B0"}};
	SceneRoute reverse;
	reverse.id = "routeCB";
	reverse.blocks = {"7-B0", "6-B0", "5-B0", "4-B0"};
	scene.routes.push_back(reverse);
	scene.services.clear();

	const auto addFwd = [&](const std::string& id, double entry, double arrB, double depB, double arrC) {
		SceneService svc;
		svc.id = svc.operatingCode = id;
		svc.composition = "SLT_Sprinter";
		svc.route = "route0";
		svc.hasEntryTime = true;
		svc.entryTimeSeconds = entry;
		svc.stops.push_back({"A", "A.platform.1", false, true, 0.0, entry + 30.0, 0.0});
		svc.stops.push_back({"B", "B.platform.1", true, true, arrB, depB, 20.0});
		svc.stops.push_back({"C", "C.platform.1", true, false, arrC, 0.0, 20.0});
		scene.services.push_back(std::move(svc));
	};
	addFwd("L1", 10.0, 280.0, 300.0, 600.0);
	addFwd("L2", 420.0, 700.0, 720.0, 1020.0);
	SceneService opp;
	opp.id = opp.operatingCode = "R1";
	opp.composition = "SLT_Sprinter";
	opp.route = "routeCB";
	opp.hasEntryTime = true;
	opp.entryTimeSeconds = 740.0;
	opp.stops.push_back({"C", "C.platform.1", false, true, 0.0, 750.0, 0.0});
	opp.stops.push_back({"B", "B.platform.1", true, false, 1020.0, 0.0, 20.0});
	scene.services.push_back(std::move(opp));
	SceneScenario baseline;
	baseline.id = "baseline";
	baseline.name = "Baseline";
	baseline.incidents.push_back({"hold-l1", IncidentType::TrainBreakdown, "L1", 290.0, 440.0});
	scene.scenarios = {baseline};

	SimulationRun run;
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(run, scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(run, scene, "baseline")));
	run.settings = initial_variables;
	TrainMovementOrder order(run);
	bool observedHoldingWithoutZoneLock = false;
	bool observedOpposingHeldZoneDuringHold = false;
	const int steps = static_cast<int>(run.settings.times);
	for (int t = 0; t < steps; ++t) {
		runSimulationStep(run, t, order);
		const Train& l2 = run.trains[1];
		if (l2.StationDwellControlSeconds[1] > 0.0 && l2.StoppedForServiceStop && l2.CurrentServiceStop == "B" && t >= 722 && t <= 770) {
			QVERIFY2(l2.dwellsAtServiceStop(t), "held train must report dwellsAtServiceStop during dwell control hold");
			const auto& reservations = run.infra.singleTrackReservations[0];
			const bool l2Reserved = std::any_of(reservations.begin(), reservations.end(),
				[](const SingleTrackReservation& r) { return r.trainDescription == "L2-1"; });
			QVERIFY2(!l2Reserved, "held train must not reserve single-track zone while holding");
			observedHoldingWithoutZoneLock = true;
			if (run.infra.singleTrackHeld[0] == -1)
				observedOpposingHeldZoneDuringHold = true;
		}
	}
	QVERIFY(observedHoldingWithoutZoneLock);
	QVERIFY(observedOpposingHeldZoneDuringHold);
	// Both L2 and opposing R1 finish their runs without deadlock.
	QVERIFY(run.trains[1].OutOfSimulation);
	QVERIFY(run.trains[2].OutOfSimulation);
}

QTEST_APPLESS_MAIN(TestStopDwell)
#include "test_stopdwell.moc"
