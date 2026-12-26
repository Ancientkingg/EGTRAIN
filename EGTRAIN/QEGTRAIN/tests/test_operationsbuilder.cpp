#include "scene/SceneFieldReader.h"
#include "scene/SceneModel.h"
#include "scene/SceneValidator.h"
#include "scene/SceneWriter.h"
#include "scene/SignallingLevel.h"
#include "scene/SignallingLevelNames.h"
#include "simulation/DispatchMeasures.h"
#include "simulation/GuiSimulationSnapshot.h"
#include "simulation/PassengerFlow.h"
#include "simulation/Passengers.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/Signalling.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"
#include "diagrams/CompletedRunData.h"
#include "diagrams/RouteDiagramCoordinates.h"
#include "support/PassengerStep.h"
#include "util/Log.h"
#include "util/timeutil.hpp"

// The Qt headers come before the undef: Qt defines `signals`, and the scene model has a member of that name.
#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#ifdef signals
#undef signals
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#if defined(__SANITIZE_ADDRESS__)
#define TEST_ADDRESS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define TEST_ADDRESS_SANITIZER 1
#endif
#endif
#ifdef TEST_ADDRESS_SANITIZER
#include <sanitizer/asan_interface.h>
#endif
#if defined(_MSC_VER)
#define TEST_NOINLINE __declspec(noinline)
#else
#define TEST_NOINLINE __attribute__((noinline))
#endif

namespace {

// While above 0, operator new refuses or counts each allocation of at least this many bytes.
std::atomic<std::size_t> g_largeAllocationBytes{0};
std::atomic<bool> g_refuseLargeAllocations{false};
std::atomic<std::size_t> g_countedLargeAllocationBytes{0};

// While it lives, every allocation of at least `bytes` bytes throws std::bad_alloc when `refuse` is set, and is counted
// otherwise. A test can so make the samples of a long run fail without allocating them.
class LargeAllocations {
public:
	LargeAllocations(std::size_t bytes, bool refuse) {
		g_refuseLargeAllocations = refuse;
		g_countedLargeAllocationBytes = 0;
		g_largeAllocationBytes = bytes;
	}
	~LargeAllocations() { g_largeAllocationBytes = 0; }
	LargeAllocations(const LargeAllocations&) = delete;
	LargeAllocations& operator=(const LargeAllocations&) = delete;
	// The bytes of the allocations counted so far.
	static std::size_t counted() { return g_countedLargeAllocationBytes; }
};

} // namespace

// The test program replaces the allocation functions of the standard library for LargeAllocations. They are not inlined,
// so that GCC does not pair the malloc and free inside them with the new and delete of their callers.
TEST_NOINLINE void* operator new(std::size_t size) {
	const std::size_t large = g_largeAllocationBytes;
	if (large > 0 && size >= large) {
		if (g_refuseLargeAllocations)
			throw std::bad_alloc();
		g_countedLargeAllocationBytes += size;
	}
	if (void* memory = std::malloc(size > 0 ? size : 1))
		return memory;
	throw std::bad_alloc();
}

TEST_NOINLINE void operator delete(void* memory) noexcept {
	std::free(memory);
}

TEST_NOINLINE void operator delete(void* memory, std::size_t /*size*/) noexcept {
	std::free(memory);
}

// std::stable_sort allocates its buffer with the nothrow form. Without this replacement AddressSanitizer allocates it
// with its own operator new and reports the free in the operator delete above as a mismatch.
TEST_NOINLINE void* operator new(std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
	try {
		return ::operator new(size);
	} catch (const std::bad_alloc&) {
		return nullptr;
	}
}

TEST_NOINLINE void operator delete(void* memory, const std::nothrow_t& /*tag*/) noexcept {
	std::free(memory);
}

// The builders write the run of the process. The slots run in the order of their declaration, which is the order of the
// groups of checks before them, and each slot builds the scene that it reads, so that it also passes alone.
class TestOperationsBuilder : public QObject {
	Q_OBJECT

private slots:
	void recordedDrawsOfFixedSeeds_data();
	void recordedDrawsOfFixedSeeds();
	void generatorAdvancesAndLimitsDraws();
	void platformNumberOfId_data();
	void platformNumberOfId();
	void copiedBlockingTimeKeepsOwnTimes();
	void negativeBlockingTimeIndexThrows();
	void diagramFixtureSharesReferenceCoordinates();
	void buildsCompleteFixture();
	void unitPassengerCapacitiesAddUp();
	void takesWeakestEmergencyBrakeAndLongestControlDelay();
	void directBlockSignalFailureStaysCompatible();
	void unboundSignalFailureIsRejected();
	void ambiguousSignalFailureIsRejected();
	void reducedBreakdownTargetsOneOccurrence();
	void breakdownEndAtStationNamesTheRunStation();
	void refusesConnectedTrainThatCannotStartAtItsStop();
	/// Transfer connections pair the occurrences of the run by their offset and filter, with the max wait of each resolved.
	void pairsTransferConnections();
	/// A transfer connection with a service of a timetable variant pairs no trains.
	void leavesOutTransferConnectionsOfVariants();
	/// A timetable switch builds the variant occurrences whose first planned departure lies in its window and lists the trains that
	/// it suspends, builds and may end.
	void buildsTimetableSwitchOccurrences();
	/// A turnaround from a variant occurrence that a switch builds into a regular occurrence after the window is kept, and dropped
	/// when the run does not build the variant occurrence; one into a regular occurrence that the switch suspends is dropped.
	void linksSwitchedOccurrences();
	/// A standby occurrence starts at stop zero regardless of its entry time and waits to be formed.
	void buildsDormantStandbyAtFirstStop();
	/// Standby returns retain the shared platform and reversal validation, and a refused layout leaves the run as it was.
	void standbyReturnLayoutIsChecked();
	/// A transition rule that continues as a variant train lets that train enter no earlier than the start of the switch, and its
	/// short turn is checked at run start, with the fix of a route that starts at the station.
	void checksTransitionHandovers();
	void buildsPlatformGeometryAndPassengers();
	void demandSlicesStageLivePassengers();
	void demandStagingIgnoresTheOrderOfTheFile();
	void demandArrivalsSupportEvenAndRandomPatterns();
	void commandLineBufferAndRecoveryStay();
	void passengerHistoryFollowsTheSceneUnlessOverridden();
	void sceneDwellSettingsReachTheDwellModel();
	void routeChoiceWeightsReachTheRunSettings();
	void passengerMassReachesTheRunSettings();
	void steppedOperatingCodesReachOccurrences();
	void serviceCapAndPerformanceApplyPerTrain();
	void occurrenceSelectionOmitsExcludedJourneys();
	void legacyReversePassengerLegIsOmitted();
	void repeatedStopsKeepOrderedPair();
	void sparseSelectionExpandsSelectedOccurrence();
	void outOfPatternEntranceDelayIsRejected();
	void rejectsInvalidEntranceDelay_data();
	void rejectsInvalidEntranceDelay();
	void sortsNonFiniteEventTimesLast();
	void invalidScenarioKeepsRuntimeState();
	void reversedRouteResolvesStopNodes();
	void resolvesPlatformsInRouteOrder();
	void stopsKeepPlatformNumbers();
	void repeatedStationHasHaltPerCall();
	void routeExternalRowsKeepPlannedTimes();
	void shortHorizonOmitsLateJourneys();
	void durationOverrideSizesRuntimeVectors();
	void durationOverrideIsCheckedAsOption();
	void trainSamplesTakeTheirBytesPerStep();
	void runOverSampleLimitIsRefused();
	void runAtSampleLimitIsNotRefused();
	void failedSampleAllocationIsReported();
	void reducedPerformanceDelaysCompletion();
	void reducedPerformanceLowersTrackSpeed();
	void reducedPerformanceBrakesBeforeLowerTrackSpeed();
	void reducedPerformanceKeepsSignalSpeed();
	void serviceWithoutEntryTimeStartsAtFirstStop();
	void callGetsStationMinimumDwell();
	void zeroStopThroughServiceStaysSafe();
	void stationStatisticsOfSmallPopulations();
	void passengerRatesAndDwellTerms();
	void indexesFindPassengersAndPlatforms();
	void boardingUsesWaitingListOfPlatform();
	void waitingPassengersAreListedByDeparture();
	void platformListKeepsTheFirstPassengersAndDestinationsCountAll();
	void boardingWithoutPassengerGuiKeepsPlatformList();
	void brakingPointSearch();
	void brakingPointAtGradientChange();
	void brakingTargetsStayPerTrain();
	void movingBlockEndOfAuthorityWinsTieWithStop();
	void safetyMarginKeepsTheTailTarget_data();
	void safetyMarginKeepsTheTailTarget();
	void dynamicMarginOfAPair();
	void brakingStartCacheMatchesComputation();
	void brakingStartCacheBelongsToOneTrain();
	void drawsBrakingCurveThatReachesSpeed();
	void brakingWithoutReachingSpeed_data();
	void brakingWithoutReachingSpeed();
	void brakingStepValues();
	void stretchInsideOneArcTakesItsGradient();
	void inverseStepsSolveForwardModel_data();
	void inverseStepsSolveForwardModel();
	void lateNativeStateUsesFallback();
	/// A train that stops for a train ahead and brakes in full, because no plan reaches its target, stops no further on than its
	/// braking curve from the same state, also where it gains speed on a fall before a rise.
	void trainAheadFallbackStaysOnCurve();
	void zeroSpeedTerminalsKeepCoordinate();
	void changedLateTargetKeepsHistory();
	void rejectsInvalidInverseBranches();
	void linearInverseSolvesActualStartStep();
	void nonMonotoneInverseRecovers();
	void brakingLookupMatchesLinearReference();
	void backwardBrakingCursorMatchesLookup();
	void parkedTrainIsNotShortOfBrakingPoint();
	void timetablePointOfStopIgnoresLastPlace();
	void brakingPhase();
	void level4Transitions_data();
	void level4Transitions();
	void stationaryBrakingCompletesDwell();
	void signalFailureEvidence_data();
	void signalFailureEvidence();
	void seedsGiveRepeatableDraws();
	void preparesWithoutFileAccess();
	void firstRouteSectionWithVirtualSignal();
	void levelBorderAspects_data();
	void levelBorderAspects();
	void unsetLevelTakesNoChainOfLevel0();
	void trainStorageHoldsLastBuild();
	void singleTrackLocks();
	void singleTrackServiceStops();
	void singleTrackWaysOut();
	void singleTrackRoomOrder();
	void singleTrackRoomWithinRun();
	void signallingFindsSectionsById();
	void signallingRejectsUnnumberedRoutes();
	void rollingStockMessages();
	void aspectIsRestrictive_data();
	void aspectIsRestrictive();
	void stagesAndSimulatesTrackClosure();
	void trackClosureRoomIgnoresTrainsLeavingBeforeClosure();
	void enteredMovingBlockTrainSkipsEntranceOpposingCheck();
	void connectedSectionIdentityTableMatchesParser();
	void brakingPredictionCacheMatchesPredictBraking();
	void standingAtClosedBorderUsesKnownSectionIndex();
	void cleanup();
	void cleanupTestCase();

private:
	bool m_failed = false;
};

static bool hasCode(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code) {
	return std::any_of(diagnostics.begin(), diagnostics.end(), [&code](const SceneDiagnostic& diagnostic) {
		return diagnostic.code == code;
	});
}

static bool hasCodeAndSeverity(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code,
	SceneSeverity severity) {
	return std::any_of(diagnostics.begin(), diagnostics.end(), [&code, severity](const SceneDiagnostic& diagnostic) {
		return diagnostic.code == code && diagnostic.severity == severity;
	});
}

static SceneTrainUnit unit(const std::string& id, double tractionMass, double wagonMass,
	double wagons, double maxSpeed, double deceleration, double area, double resistance,
	double jerk, double length, const std::string& dataFile, const std::string& tractionFile,
	double firstBandForce, double secondBandForce) {
	SceneTrainUnit result;
	result.id = id;
	result.hasPhysical = true;
	result.physical = {tractionMass, wagonMass, wagons, maxSpeed, deceleration, area,
		resistance, jerk, length};
	result.tractionCurve = {{{0.0, 10.0, firstBandForce, 0.0, 0.0},
		{10.0, 20.0, secondBandForce, 0.0, 0.0}}};
	result.sourceDataFile = dataFile;
	result.sourceTractionFile = tractionFile;
	return result;
}

static SceneModel completeScene() {
	SceneModel scene;
	scene.name = "native-operations-fixture";
	scene.baseTime = "06:30:00";
	scene.settings.hasDuration = true;
	scene.settings.durationSeconds = 90.0;
	scene.settings.hasBufferTime = true;
	scene.settings.bufferTimeSeconds = 7.0;
	scene.settings.hasRecoveryTime = true;
	scene.settings.recoveryTimePercent = 12.0;
	scene.sourceFiles.insert("/does/not/exist/trains.json");
	scene.sourceFiles.insert("weird:provenance/services.json");

	scene.tracks = {{"track.native"}};
	scene.nodes = {{"node.0", "track.native", 0.0, 0.0},
		{"node.1", "track.native", 1.0, 0.0},
		{"node.2", "track.native", 2.0, 0.0},
		{"node.3", "track.native", 3.0, 0.0}};
	scene.arcs = {{"arc.0", "track.native", "node.0", "node.1", 0.0, 0.0, 20.0},
		{"arc.1", "track.native", "node.1", "node.2", 0.0, 0.0, 20.0},
		{"arc.2", "track.native", "node.2", "node.3", 0.0, 0.0, 20.0}};
	scene.blocks = {{"block.0", "track.native", 1.0}, {"block.1", "track.native", 1.0},
		{"block.2", "track.native", 1.0}};
	scene.signals = {{"signal.0", "block.1"}};

	scene.stations = {
		{"station.0", "Zero", false, 0.0, {{"platform.0", {"node.0"}}}},
		{"station.1", "One", false, 0.0, {{"platform.1", {"node.1"}}}},
		{"station.2", "Two", false, 0.0, {{"platform.2", {"node.2"}}}}};
	scene.routes = {{"route.native", {"block.0", "block.1", "block.2"}, false, {}, false}};
	scene.trainUnits = {
		unit("unit.1", 100.0, 40.0, 2.0, 30.0, 1.0, 2.0, 0.1, 1.0, 20.0,
			"/missing/unit-data", "weird:unit-traction", 1.0, 2.0),
		unit("unit.2", 80.0, 30.0, 1.0, 25.0, 1.2, 1.5, 0.2, 1.2, 10.0,
			"nonexistent:physical", "/not/a/file", 3.0, 4.0)};
	scene.compositions = {{"composition.native", {"unit.1", "unit.2"}}};

	SceneService service;
	service.id = "service.native";
	service.operatingCode = "9707";
	service.composition = "composition.native";
	service.route = "route.native";
	service.hasEntryTime = true;
	service.entryTimeSeconds = 100.0;
	service.hasRepeat = true;
	service.headwaySeconds = 30.0;
	service.stops = {
		{"station.0", "platform.0", false, true, -1.0, 110.0, 2.0},
		{"station.1", "platform.1", true, true, 120.0, 125.0, 3.0},
		{"station.2", "platform.2", true, false, 130.0, -1.0, 2.0}};
	scene.services.push_back(service);

	SceneScenario baseline;
	baseline.id = "scenario.base";
	scene.scenarios.push_back(baseline);
	SceneScenario selected;
	selected.id = "scenario.selected";
	selected.incidents = {{"incident.signal", IncidentType::SignalFailure, "signal.0", 20.0, 40.0},
		{"incident.breakdown", IncidentType::TrainBreakdown, "service.native", 50.0, 70.0}};
	selected.entranceDelays = {{"service.native", 2, "station.0", 5.0},
		{"service.native", 2, "station.1", 5.0}};
	scene.scenarios.push_back(selected);
	scene.defaultScenarioId = "scenario.base";

	ScenePassenger passenger;
	passenger.id = "passenger.1";
	ScenePassengerJourney journey;
	journey.id = "journey.1";
	journey.activity = "work";
	journey.originStationId = "station.0";
	journey.destinationStationId = "station.2";
	journey.plannedDepartureStartSeconds = 100.0;
	journey.plannedDepartureEndSeconds = 110.0;
	journey.plannedArrivalStartSeconds = 130.0;
	journey.plannedArrivalEndSeconds = 140.0;
	journey.legs.push_back({"leg.1", "station.0", "station.1", "service.native", 2});
	journey.legs.push_back({"leg.2", "station.1", "station.2", "service.native", 2});
	passenger.journeys.push_back(journey);
	ScenePassengerJourney unrouted = journey;
	unrouted.id = "journey.unrouted";
	unrouted.legs.clear();
	passenger.journeys.push_back(unrouted);
	scene.passengers.push_back(passenger);
	return scene;
}

static bool near(double a, double b) {
	return std::fabs(a - b) < 1e-9;
}

static const unsigned long kSeedA = 123456789;
static const unsigned long kSeedB = 987654321;

// Dwell time of a boarding and alighting flow. The passenger split at the doors
// is drawn from the run generator, which is reseeded before each call so that
// every call gets the same draws.
static double seededDwellTime(Train& train, double platformRate, int boarding = 40, int alighting = 20,
	unsigned long seed = kSeedA) {
	defaultRun().numberGenerator = NumberGenerator(seed);
	return train.computePaxDependentDwellTimeAtStations(boarding, alighting, platformRate, kDefaultPassengerDwellCoefficients);
}

// Draws of the generator for fixed seeds, recorded from the algorithm as it is.
// The uniform draws are one product of an integer below 2^31 and the constant
// 1 / 2147483647, so they are identical on every platform. The Gaussian draws
// pass through sqrt and log, which may differ in the last bits between math
// libraries, so they are compared with a tolerance far above that.
struct RecordedDraws {
	unsigned long seed;
	double uniform[4];
	int integer[6];
	double gaussian[4];
	double scaled[2];
};
static const RecordedDraws kRecordedDraws[] = {
	{kSeedA, {0.91197702843322281, 0.061727229068860051, 0.3969884758801146, 0.35162865992245668}, {91, 6, 39, 35, 82, 75},
		{-1.6577351000707685, -1.150935343416547, 0.54755957323394899, 0.69422240928046186},
		{6.6845297998584634, 7.6981293131669055}},
	{789350715, {0.71631288189269271, 0.78997236666733972, 0.84746502938096646, 0.094018201387495823}, {71, 78, 84, 9, 89, 67},
		{0.91194289224928671, 0.68028894411965013, 0.29900609005941814, 0.68283721049533164},
		{11.823885784498573, 11.3605778882393}},
	// Draws at both ends of the valid seed range: seed 1 and the largest seed.
	{1, {0.41599935685098144, 0.091964890757559287, 0.75641048595142113, 0.52970019333516261}, {41, 9, 75, 52, 93, 38},
		{-0.83685380259280617, -0.17227992407322446, 0.18711744825407453, 1.6154398490064397},
		{8.3262923948143879, 9.6554401518535506}},
	{kMaxRandomSeed, {0.93315776248143878, 0.61649792251014057, 0.58251402554219311, 0.31322728763950397},
		{93, 61, 58, 31, 29, 8}, {0.17116944175794566, 0.63643514664920209, -1.7312639403219627, 0.76485239833256835},
		{10.342338883515891, 11.272870293298404}},
};

void TestOperationsBuilder::recordedDrawsOfFixedSeeds_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(std::size(kRecordedDraws)); ++index)
		QTest::newRow(("seed " + std::to_string(kRecordedDraws[index].seed)).c_str()) << index;
}

void TestOperationsBuilder::recordedDrawsOfFixedSeeds() {
	QFETCH(int, index);
	const RecordedDraws& row = kRecordedDraws[index];
	const auto close = [](double a, double b, double tolerance) { return std::fabs(a - b) <= tolerance; };
	NumberGenerator uniform(row.seed);
	for (int draw = 0; draw < 4; ++draw)
		QVERIFY2(close(uniform.getUniformFloat(), row.uniform[draw], 1e-15), "uniform draws of a fixed seed match");
	NumberGenerator integer(row.seed);
	for (int draw = 0; draw < 6; ++draw)
		QVERIFY2(integer.getUniformInteger(0, 99) == row.integer[draw], "integer draws of a fixed seed match");
	NumberGenerator gaussian(row.seed);
	for (int draw = 0; draw < 4; ++draw)
		QVERIFY2(close(gaussian.getGaussianFloat(), row.gaussian[draw], 1e-12), "Gaussian draws of a fixed seed match");
	NumberGenerator scaled(row.seed);
	for (int draw = 0; draw < 2; ++draw)
		QVERIFY2(close(scaled.getGaussianFloat(10, 2), row.scaled[draw], 1e-12), "scaled Gaussian draws of a fixed seed match");
}

void TestOperationsBuilder::generatorAdvancesAndLimitsDraws() {
	const auto close = [](double a, double b, double tolerance) { return std::fabs(a - b) <= tolerance; };
	NumberGenerator first(kSeedA), second(kSeedA);
	second.getUniformFloat();
	QVERIFY2(first.getUniformFloat() != second.getUniformFloat(), "draws advance the generator");

	// The largest seed is the number given for --seed.
	QCOMPARE(kMaxRandomSeed, 2147483646UL);

	// The 1286th draw of seed 1 is the first one that reaches the upper limit of 1 - 1.2e-7. The value
	// before the limit is applied is 2147483531 / 2147483647.
	const double aroundLimit[] = {0.51375901117630252, 0.961920628306419};
	NumberGenerator limit(1);
	for (int index = 0; index < 1284; ++index)
		limit.getUniformFloat();
	QVERIFY2(close(limit.getUniformFloat(), aroundLimit[0], 1e-15), "the draw before the upper limit matches");
	QVERIFY2(close(limit.getUniformFloat(), 1.0 - 1.2e-7, 1e-15), "a draw above 1 - 1.2e-7 is limited to 1 - 1.2e-7");
	QVERIFY2(close(limit.getUniformFloat(), aroundLimit[1], 1e-15), "the draw after the upper limit matches");

	// Restarting the run generator from a seed repeats its draws, and the default seed restores its initial state.
	const auto restoreGenerator = qScopeGuard([] { defaultRun().numberGenerator = NumberGenerator(kDefaultRandomSeed); });
	defaultRun().numberGenerator = NumberGenerator(kSeedA);
	const double firstRunDraw = defaultRun().numberGenerator.getUniformFloat();
	QVERIFY2(close(firstRunDraw, kRecordedDraws[0].uniform[0], 1e-15), "the run generator starts from the seed it is given");
	defaultRun().numberGenerator.getUniformFloat();
	defaultRun().numberGenerator = NumberGenerator(kSeedA);
	QVERIFY2(close(defaultRun().numberGenerator.getUniformFloat(), firstRunDraw, 1e-15), "restarting the run generator repeats its draws");
}

void TestOperationsBuilder::platformNumberOfId_data() {
	QTest::addColumn<QString>("id");
	QTest::addColumn<int>("number");
	QTest::newRow("label") << "Platform_4" << 4;
	QTest::newRow("two digits") << "Platform_12" << 12;
	QTest::newRow("number alone") << "3" << 3;
	QTest::newRow("truncated") << "2.9" << 2;
	QTest::newRow("trailing text") << "Platform_2a" << 2;
	QTest::newRow("exponent") << "Platform_1e2" << 100;
	QTest::newRow("negative") << "Platform_-2" << -2;
	QTest::newRow("leading space") << " Platform_5" << 5;
	QTest::newRow("number before the label") << "7_Platform_1" << 7;
	QTest::newRow("text before the label") << "x_Platform_7" << 0;
	QTest::newRow("label twice") << "Platform_Platform_3" << 0;
	QTest::newRow("label alone") << "Platform_" << 0;
	QTest::newRow("lower case") << "platform_6" << 0;
	QTest::newRow("scene id") << "B.platform.1" << 0;
	QTest::newRow("short id") << "P1" << 0;
	QTest::newRow("no platform") << "None" << 0;
	QTest::newRow("empty") << "" << 0;
	QTest::newRow("reads as not a number") << "Nantes.platform.1" << 0;
	QTest::newRow("reads as infinity") << "INF.platform.2" << 0;
	QTest::newRow("beyond int") << "Platform_1e30" << 0;
	QTest::newRow("below int") << "Platform_-1e30" << 0;
	QTest::newRow("largest int") << "Platform_2147483647.9" << std::numeric_limits<int>::max();
	QTest::newRow("lowest int") << "Platform_-2147483648.9" << std::numeric_limits<int>::min();
}

void TestOperationsBuilder::platformNumberOfId() {
	QFETCH(QString, id);
	QFETCH(int, number);
	QCOMPARE(platformNumber(id.toStdString()), number);
}

void TestOperationsBuilder::copiedBlockingTimeKeepsOwnTimes() {
	BlockingTimes source;
	source.setupTime = 2.0;
	source.sightReacTime = 5.0;
	BlockingTimes copy;
	copy = source;
	// A copied blocking time keeps its own sight and reaction time.
	QCOMPARE_EQ(copy.setupTime, 2.0);
	QCOMPARE_EQ(copy.sightReacTime, 5.0);
}

// A negative index of the blocking times throws, so that the run fails with the message instead of ending the program.
void TestOperationsBuilder::negativeBlockingTimeIndexThrows() {
	BlockingTimeList times;
	times[2].BlockID = "B3";
	const BlockingTimeList& readOnly = times;
	std::string error;
	try {
		error = times[-1].BlockID;
	} catch (const std::out_of_range& thrown) {
		error = thrown.what();
	}
	// The message names the index and the size of the list.
	QCOMPARE(error, std::string("Blocking time index -1 is negative; the list has 3 entries"));
	error.clear();
	try {
		error = readOnly[-4].BlockID;
	} catch (const std::out_of_range& thrown) {
		error = thrown.what();
	}
	// A read-only list throws as well.
	QCOMPARE(error, std::string("Blocking time index -4 is negative; the list has 3 entries"));
	// The entries stay as they were.
	QCOMPARE(readOnly[2].BlockID, "B3");
}

static bool sameSections(const std::vector<BlockSectionInput>& actual, const std::vector<BlockSectionInput>& expected) {
	if (actual.size() != expected.size())
		return false;
	for (std::size_t i = 0; i < actual.size(); ++i)
		if (actual[i].id != expected[i].id || std::fabs(actual[i].startKm - expected[i].startKm) > 1e-9
			|| std::fabs(actual[i].endKm - expected[i].endKm) > 1e-9)
			return false;
	return true;
}

void TestOperationsBuilder::diagramFixtureSharesReferenceCoordinates() {
	// Exercise native route construction, stop resolution and chart coordinate
	// extraction together. The second route traverses the same track backwards.
	SceneModel diagramScene = completeScene();
	for (auto& node : diagramScene.nodes) {
		node.xKm += 42.0;
		node.yKm = 900.0 + node.xKm; // map geometry is not the route X basis
	}
	SceneRoute reverseRoute = diagramScene.routes.front();
	reverseRoute.id = "route.reverse";
	reverseRoute.blocks = {"block.2", "block.1", "block.0"};
	reverseRoute.reversed = true;
	diagramScene.routes.push_back(reverseRoute);
	SceneService reverseService = diagramScene.services.front();
	reverseService.id = "service.reverse";
	reverseService.route = reverseRoute.id;
	reverseService.stops = {reverseService.stops[2], reverseService.stops[1], reverseService.stops[0]};
	diagramScene.services.push_back(reverseService);
	const auto diagramInfra = buildInfrastructureAndSignallingFromScene(defaultRun(), diagramScene);
	const auto diagramOps = hasErrors(diagramInfra) ? diagramInfra
													: buildOperationsFromScene(defaultRun(), diagramScene, "scenario.base");
	// Forward and reverse diagram fixture builds through native paths.
	QVERIFY(!hasErrors(diagramInfra));
	QVERIFY(!hasErrors(diagramOps));
	if (defaultRun().numTrains <= 1)
		return;
	const RouteDiagramPath reference = routeDiagramPath(defaultRun().infra.routes[defaultRun().trains[0].indexOfRoute], &diagramScene);
	const auto identity = buildRouteDiagramProjection(reference, reference);
	const Train& forward = defaultRun().trains[0];
	const Train& reverse = defaultRun().trains[defaultRun().numTrains - 1];
	const RouteDiagramPath reversePath = routeDiagramPath(defaultRun().infra.routes[reverse.indexOfRoute], &diagramScene);
	const auto reverseProjection = buildRouteDiagramProjection(reversePath, reference);
	const auto stopOf = [](const Train& train, int index) {
		CompletedStop stop;
		stop.nodeId = train.Stations[index].sceneNodeId;
		stop.routeX = train.Stations[index].X;
		return stop;
	};
	const auto forwardStop = routeDiagramStopPosition(stopOf(forward, 1), reference, identity);
	const auto backwardStop = routeDiagramStopPosition(stopOf(reverse, 1), reversePath, reverseProjection);
	// Native forward/reverse stop nodes share reference coordinates.
	QVERIFY(forwardStop.has_value());
	QVERIFY(backwardStop.has_value());
	QVERIFY(std::fabs(*forwardStop - 43.0) < 1e-6);
	QVERIFY(std::fabs(*backwardStop - 43.0) < 1e-6);
	const double forwardSample = forward.Stations[1].X * 1000.0;
	const double reverseSample = reverse.Stations[1].X * 1000.0;
	const auto forwardAtSample = identity.map(routeDiagramTrajectoryKm(forwardSample));
	const auto reverseAtSample = reverseProjection.map(routeDiagramTrajectoryKm(reverseSample));
	// Runtime sample metres project without a second direction reversal.
	QVERIFY(forwardAtSample.has_value());
	QVERIFY(reverseAtSample.has_value());
	QVERIFY(std::fabs(*forwardAtSample - *forwardStop) < 1e-6);
	QVERIFY(std::fabs(*reverseAtSample - *backwardStop) < 1e-6);
	// Forward: block.0 to block.2 over the nodes at 42 to 45 km. Reversed: the route length is the
	// end of the first listed block (45 km) and each section becomes [length - end, length - start],
	// so the sections run 0 to 1, 1 to 2 and 2 to 3 km in travel direction.
	const std::vector<BlockSectionInput> forwardSections = {{"@block.0@", 42.0, 43.0}, {"@block.1@", 43.0, 44.0},
		{"@block.2@", 44.0, 45.0}};
	const std::vector<BlockSectionInput> reverseSections = {{"@block.2@", 0.0, 1.0}, {"@block.1@", 1.0, 2.0},
		{"@block.0@", 2.0, 3.0}};
	QVERIFY2(sameSections(blockSectionInputsForRoute(defaultRun().infra.routes[forward.indexOfRoute]), forwardSections),
		"forward route sections keep the block ends in route order");
	QVERIFY2(sameSections(blockSectionInputsForRoute(defaultRun().infra.routes[reverse.indexOfRoute]), reverseSections),
		"reversed route sections increase along the travel direction");
}

// The complete fixture with the historical through flag, which its nonempty stops take precedence over.
static SceneModel throughScene() {
	SceneModel scene = completeScene();
	scene.services[0].through = true;
	return scene;
}

// A composition carries the sum of the passenger capacities of its units when each unit gives one; otherwise its trains
// take the default capacity from the number of wagons, 1200 for the three wagons of the fixture.
void TestOperationsBuilder::unitPassengerCapacitiesAddUp() {
	const auto capacityOfFirstTrain = [](const SceneModel& scene) {
		auto diagnostics = buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
		if (hasErrors(diagnostics))
			return -1;
		diagnostics = buildOperationsFromScene(defaultRun(), scene, "scenario.selected");
		return hasErrors(diagnostics) || defaultRun().trains.empty() ? -1 : defaultRun().trains[0].MAX_OnBoard_Passengers;
	};
	SceneModel scene = throughScene();
	QCOMPARE(scene.trainUnits.size(), std::size_t{2});
	QCOMPARE(capacityOfFirstTrain(scene), 1200);
	scene.trainUnits[0].hasPassengerCapacity = true;
	scene.trainUnits[0].passengerCapacity = 0;
	QCOMPARE(capacityOfFirstTrain(scene), 1200);
	QVERIFY(hasCode(validateScene(scene), "scene.composition.capacity.partial"));
	scene.trainUnits[1].hasPassengerCapacity = true;
	scene.trainUnits[1].passengerCapacity = 412;
	QCOMPARE(capacityOfFirstTrain(scene), 412);
	scene.trainUnits[0].passengerCapacity = 88;
	QCOMPARE(capacityOfFirstTrain(scene), 500);
	QVERIFY(!hasCode(validateScene(scene), "scene.composition.capacity.partial"));
	// The capacity is written with the unit and read back; a unit without one has no key.
	std::vector<SceneDiagnostic> readDiagnostics;
	SceneModel loaded;
	decodeRollingStock(SceneFieldReader("rolling_stock.json", kSceneFileFieldCodes, readDiagnostics),
		encodeRollingStock(scene), loaded);
	QVERIFY(!hasErrors(readDiagnostics));
	QCOMPARE(loaded.trainUnits[0].passengerCapacity, 88);
	QVERIFY(loaded.trainUnits[1].hasPassengerCapacity);
	scene.trainUnits[1].hasPassengerCapacity = false;
	QVERIFY(!encodeRollingStock(scene)["train_units"][1].contains("passenger_capacity"));
	scene.trainUnits[0].passengerCapacity = -1;
	QVERIFY(hasCode(validateScene(scene), "scene.train.capacity"));
}

// A train brakes in an emergency as its weakest unit and has the longest control delay of its units. A unit without a value of its
// own has 1.2 m/s2, or its service deceleration when that is higher, and the control delay of the case.
void TestOperationsBuilder::takesWeakestEmergencyBrakeAndLongestControlDelay() {
	const auto firstTrain = [](const SceneModel& scene) {
		auto diagnostics = buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
		if (!hasErrors(diagnostics))
			diagnostics = buildOperationsFromScene(defaultRun(), scene, "scenario.selected");
		return hasErrors(diagnostics) || defaultRun().trains.empty()
			? std::pair{-1.0, -1.0}
			: std::pair{defaultRun().trains[0].emergencyDeceleration, defaultRun().trains[0].controlDelaySeconds};
	};
	SceneModel scene = throughScene();
	QCOMPARE(scene.trainUnits.size(), std::size_t{2});
	SceneTrainPhysical& front = scene.trainUnits[0].physical;
	SceneTrainPhysical& rear = scene.trainUnits[1].physical;
	front.max_deceleration_ms2 = rear.max_deceleration_ms2 = 0.8;
	QCOMPARE(firstTrain(scene), (std::pair{1.2, 1.0}));
	scene.settings.safetyMarginControlDelaySeconds = 3.0;
	front.max_deceleration_ms2 = 1.4;
	QCOMPARE(firstTrain(scene), (std::pair{1.2, 3.0}));
	rear.emergency_deceleration_ms2 = 1.5;
	QCOMPARE(firstTrain(scene), (std::pair{1.4, 3.0}));
	front.emergency_deceleration_ms2 = 1.6;
	front.control_delay_seconds = 2.0;
	QCOMPARE(firstTrain(scene), (std::pair{1.5, 3.0}));
	rear.control_delay_seconds = 0.5;
	QCOMPARE(firstTrain(scene), (std::pair{1.5, 2.0}));
	// The values are written with the unit and read back; a unit without them has no key.
	std::vector<SceneDiagnostic> readDiagnostics;
	SceneModel loaded;
	decodeRollingStock(SceneFieldReader("rolling_stock.json", kSceneFileFieldCodes, readDiagnostics), encodeRollingStock(scene), loaded);
	QVERIFY(!hasErrors(readDiagnostics));
	QCOMPARE(loaded.trainUnits[0].physical.emergency_deceleration_ms2, std::optional<double>(1.6));
	QCOMPARE(loaded.trainUnits[0].physical.control_delay_seconds, std::optional<double>(2.0));
	const auto physicalOf = [](const SceneModel& model) { return encodeRollingStock(model)["train_units"][0]["physical"]; };
	QVERIFY(!physicalOf(throughScene()).contains("emergency_deceleration_ms2"));
	QVERIFY(!physicalOf(throughScene()).contains("control_delay_seconds"));
}

void TestOperationsBuilder::buildsCompleteFixture() {
	const std::string savedInputFolder = initial_variables.InputMainFolder;
	const auto restoreInputFolder = qScopeGuard([&savedInputFolder] { initial_variables.InputMainFolder = savedInputFolder; });
	SceneModel scene = throughScene();
	initial_variables.InputMainFolder = "/__egtrain_nonexistent_native_input__";
	auto infrastructureDiagnostics = buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
	QVERIFY2(!hasErrors(infrastructureDiagnostics), "M2 infrastructure builder accepts the complete fixture");

	const auto diagnostics = buildOperationsFromScene(defaultRun(), scene, "scenario.selected");
	QVERIFY2(!hasErrors(diagnostics), "M3 operations builder accepts the complete fixture");
	// A short turn names the station where the train turns.
	SceneModel turnWithoutStation = scene;
	SceneMeasure turn;
	turn.id = "turn";
	turn.type = MeasureType::ShortTurn;
	turn.serviceId = turn.returnServiceId = scene.services[0].id;
	turn.hasOccurrence = true;
	turn.occurrence = 1;
	for (SceneScenario& scenario : turnWithoutStation.scenarios)
		scenario.measures.push_back(turn);
	QVERIFY2(hasCode(buildOperationsFromScene(defaultRun(), turnWithoutStation, "scenario.selected"), "scene.native.measure.station"),
		"native operations rejects a short turn without a station");
	// Historical through flag does not discard scheduled stops.
	QCOMPARE(defaultRun().trains[0].numStations, 3);
	SceneModel tooManyStops = completeScene();
	while (tooManyStops.services[0].stops.size() <= static_cast<std::size_t>(Train::kMaxTimetableStations))
		tooManyStops.services[0].stops.push_back(tooManyStops.services[0].stops.back());
	const auto tooManyStopsDiagnostics = buildOperationsFromScene(defaultRun(), tooManyStops, "scenario.base");
	QVERIFY2(hasCode(tooManyStopsDiagnostics, "scene.native.capacity.stops"),
		"native operations rejects one stop above the timetable limit");
	SceneModel tooManyTrains = completeScene();
	tooManyTrains.services[0].hasRepeatCount = true;
	tooManyTrains.services[0].repeatCount = Max_N_Reg + 1;
	const auto tooManyTrainsDiagnostics = buildOperationsFromScene(defaultRun(), tooManyTrains, "scenario.base");
	QVERIFY2(hasCode(tooManyTrainsDiagnostics, "scene.native.capacity.trains"),
		"native operations rejects one expanded train above the limit");
	// Native builders do not access or rewrite the legacy input folder.
	QCOMPARE(initial_variables.InputMainFolder, "/__egtrain_nonexistent_native_input__");
	// Repeat expansion populates train counts.
	QCOMPARE(defaultRun().numTrains, 3);
	// Occurrence IDs are canonical and stable.
	QCOMPARE(defaultRun().trains[0].trainDescription, "service.native-1");
	QCOMPARE(defaultRun().trains[1].trainDescription, "service.native-2");
	QCOMPARE(defaultRun().trains[2].trainDescription, "service.native-3");
	// Occurrences share the canonical service type.
	QCOMPARE(defaultRun().trains[0].type, "service.native");
	// Repeated services without a step expose readable operating codes.
	QCOMPARE(defaultRun().trains[0].operatingCode, "9707-1");
	QCOMPARE(defaultRun().trains[1].operatingCode, "9707-2");
	QCOMPARE(defaultRun().trains[2].operatingCode, "9707-3");
	// Ordered multi-unit physical and traction data is aggregated.
	QCOMPARE_EQ(defaultRun().trains[0].number_of_wagons, 3.0);
	QCOMPARE_EQ(defaultRun().trains[0].total_train_mass, 290.0);
	QCOMPARE(defaultRun().trains[0].velocityIntervals, 2);
	// Built train capacity follows the aggregated wagon count.
	QCOMPARE(defaultRun().trains[0].MAX_OnBoard_Passengers, 1200);
	QCOMPARE(defaultRun().trains[0].Current_OnBoard_Passengers, 0);
	// Canonical entry times remain scheduled times.
	QCOMPARE_EQ(defaultRun().trains[0].scheduled_departure_time, 100.0);
	QCOMPARE_EQ(defaultRun().trains[1].scheduled_departure_time, 130.0);
	QCOMPARE_EQ(defaultRun().trains[2].scheduled_departure_time, 160.0);
	// Optional timetable fields retain runtime -1 sentinels.
	QCOMPARE_EQ(defaultRun().trains[0].ScheduledArrivals[0], -1.0);
	QCOMPARE_EQ(defaultRun().trains[0].ScheduledArrivals[1], 120.0);
	QCOMPARE_EQ(defaultRun().trains[0].ScheduledDepartures[2], -1.0);
	// Planned references retain a valid route-origin station at kilometre zero.
	QVERIFY(defaultRun().trains[0].stationIsOnRoute(0));
	QCOMPARE_EQ(defaultRun().trains[0].stationRoutePositionMeters(0), 0.0);
	Node offRouteStation;
	offRouteStation.station = true;
	offRouteStation.stationName = "Outside";
	Train routeMembershipProbe;
	routeMembershipProbe.run_ = &defaultRun();
	routeMembershipProbe.Stations.push_back(offRouteStation);
	routeMembershipProbe.numStations = 1;
	routeMembershipProbe.indexOfRoute = defaultRun().trains[0].indexOfRoute;
	// Route-external static timetable stops remain inert in planned route results.
	QVERIFY(!routeMembershipProbe.stationIsOnRoute(0));
	QVERIFY(routeMembershipProbe.stationRoutePositionMeters(0) < 0.0);
	// Tractive-effort samples are allocated with the trajectory.
	QCOMPARE(defaultRun().trains[0].instant_train_tractive_effort.size(), defaultRun().trains[0].instant_spatial_position.size());
	// Selected entrance delays apply to the requested occurrence and stops.
	QCOMPARE_EQ(defaultRun().trains[1].ScheduledDepartures[0], 145.0);
	QCOMPARE_EQ(defaultRun().trains[1].ScheduledDepartures[1], 160.0);
	QCOMPARE_EQ(defaultRun().trains[1].EntranceDelay, 5.0);
	// The first delayed stop of the delayed occurrence names the entrance delay station.
	QVERIFY(defaultRun().trains[0].entranceDelayStationId.empty());
	QCOMPARE(defaultRun().trains[1].entranceDelayStationId, "Zero");
	QVERIFY(defaultRun().trains[2].entranceDelayStationId.empty());
	// Trains may enter at their scheduled times.
	QCOMPARE_EQ(defaultRun().trains[0].departure_time, 100.0);
	QCOMPARE_EQ(defaultRun().trains[1].departure_time, 130.0);
	QCOMPARE_EQ(defaultRun().trains[2].departure_time, 160.0);
	// Only the selected scenario reaches runtime incidents.
	QCOMPARE(defaultRun().incidents.size(), std::size_t(2));
	QCOMPARE(defaultRun().incidents[0].target, "signal.0");
	QCOMPARE(defaultRun().incidents[1].target, "service.native");
	// Legacy breakdown incidents retain full-hold runtime defaults.
	QCOMPARE(defaultRun().incidents[1].id, "incident.breakdown");
	QVERIFY(defaultRun().incidents[1].hasEndSeconds);
	QVERIFY(!defaultRun().incidents[1].hasOccurrence);
	QVERIFY(!defaultRun().incidents[1].hasReducedSpeed);
	// Signal failure resolves its protected section to the exact runtime ID.
	QCOMPARE(defaultRun().incidents.front().resolvedSectionIDs, std::vector<std::string>{"@block.1@"});
}

void TestOperationsBuilder::directBlockSignalFailureStaysCompatible() {
	SceneModel directBlockIncident = completeScene();
	directBlockIncident.signals.front().protectedSection.clear();
	directBlockIncident.scenarios[1].incidents[0].target = "block.1";
	const auto directInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), directBlockIncident);
	const auto directOperations = buildOperationsFromScene(defaultRun(), directBlockIncident, "scenario.selected");
	// Direct base-block signal failures remain compatible without signal binding.
	QVERIFY(!hasErrors(directInfrastructure));
	QVERIFY(!hasErrors(directOperations));
	QVERIFY(!defaultRun().incidents.empty());
	QCOMPARE(defaultRun().incidents.front().resolvedSectionIDs, std::vector<std::string>{"@block.1@"});
}

void TestOperationsBuilder::unboundSignalFailureIsRejected() {
	SceneModel unboundSignal = completeScene();
	unboundSignal.signals.front().protectedSection.clear();
	const auto unboundInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), unboundSignal);
	const auto unboundOperations = buildOperationsFromScene(defaultRun(), unboundSignal, "scenario.selected");
	// Targeting an unbound signal fails operations staging instead of guessing.
	QVERIFY(!hasErrors(unboundInfrastructure));
	QVERIFY(hasErrors(unboundOperations));
}

void TestOperationsBuilder::ambiguousSignalFailureIsRejected() {
	SceneModel ambiguousSignalTarget = completeScene();
	ambiguousSignalTarget.blocks.front().id = "signal.0";
	ambiguousSignalTarget.routes.front().blocks.front() = "signal.0";
	const auto ambiguousInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), ambiguousSignalTarget);
	const auto ambiguousOperations = buildOperationsFromScene(defaultRun(), ambiguousSignalTarget, "scenario.selected");
	// A signal failure target matching both a signal and block is rejected as ambiguous.
	QVERIFY(!hasErrors(ambiguousInfrastructure));
	QVERIFY(hasErrors(ambiguousOperations));
}

// A breakdown that ends the run at a station needs no end time and names the station as the run names it; it does not hold the
// train. A station that the service does not call at is refused.
// A train that a rolling stock connection forms starts at its first stop, which must lie past the start of its route; the first stop
// of the fixture lies at the start of the route, so the run is refused. Without the connection, or without the arriving train in
// the run, the train enters there as before.
void TestOperationsBuilder::refusesConnectedTrainThatCannotStartAtItsStop() {
	SceneModel scene = completeScene();
	SceneService second = scene.services[0];
	second.id = "service.second";
	second.hasRepeat = false;
	scene.services.push_back(second);
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	QVERIFY(defaultRun().handovers.empty());
	scene.rollingStockConnections = {{"turn", "service.native", "service.second", "station.2"}};
	QVERIFY(hasCode(buildOperationsFromScene(defaultRun(), scene, "scenario.base"), "scene.native.connection.start"));
	// A run without the arriving train does not form the other one, which enters as before.
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base", {{"service.second", 1}})));
	QVERIFY(defaultRun().handovers.empty());
}

// Occurrence 1 of service.native waits at One for occurrence 2, up to the case time; occurrence 3 would wait for occurrence 4,
// which the run does not have. Service.second waits there for occurrence 1 up to its own 90 s. The run lists the connections in
// the order of the waiting trains.
void TestOperationsBuilder::pairsTransferConnections() {
	SceneModel scene = completeScene();
	SceneService second = scene.services[0];
	second.id = "service.second";
	second.hasRepeat = false;
	scene.services.push_back(second);
	scene.settings.connectionHoldMaxSeconds = 200;
	scene.transferConnections = {{"second", "service.native", "service.second", "station.1"}, {"same", "service.native", "service.native", "station.1"}};
	scene.transferConnections[0].hasMaxWait = true;
	scene.transferConnections[0].maxWaitSeconds = 90;
	scene.transferConnections[1].occurrences = {1, 3};
	scene.transferConnections[1].occurrenceOffset = 1;
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	const SimulationRun& run = defaultRun();
	const auto index = [&run](const std::string& name) {
		for (std::size_t train = 0; train < run.trains.size(); ++train)
			if (run.trains[train].trainDescription == name)
				return static_cast<int>(train);
		return -1;
	};
	QCOMPARE(run.transferConnections.size(), std::size_t(2));
	const RunTransferConnection& same = run.transferConnections[0];
	QCOMPARE(same.id, std::string("same"));
	QCOMPARE(same.feeder, index("service.native-2"));
	QCOMPARE(same.connecting, index("service.native-1"));
	QCOMPARE(same.station, std::string("One"));
	QCOMPARE(same.maxWaitSeconds, 200);
	const RunTransferConnection& own = run.transferConnections[1];
	QCOMPARE(own.id, std::string("second"));
	QCOMPARE(own.feeder, index("service.native-1"));
	QCOMPARE(own.connecting, index("service.second-1"));
	QCOMPARE(own.maxWaitSeconds, 90);
	QVERIFY(own.connecting > same.connecting);
	QCOMPARE(transferConnectionMaxWait(run, index("service.native-1"), index("service.second-1"), "One"), 90);
}

// Service.second is in the timetable variant "closure", so neither the connection that it feeds nor the one where it waits holds
// a train; the connection of service.native with itself still pairs its occurrences.
void TestOperationsBuilder::leavesOutTransferConnectionsOfVariants() {
	SceneModel scene = completeScene();
	SceneService second = scene.services[0];
	second.id = "service.second";
	second.hasRepeat = false;
	second.timetable = "closure";
	scene.services.push_back(second);
	scene.timetables.push_back({"closure", "Closure", {}});
	scene.transferConnections = {{"feeds", "service.second", "service.native", "station.1"},
		{"waits", "service.native", "service.second", "station.1"}, {"same", "service.native", "service.native", "station.1"}};
	scene.transferConnections[2].occurrenceOffset = 1;
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	const std::vector<RunTransferConnection>& connections = defaultRun().transferConnections;
	QVERIFY(!connections.empty());
	for (const RunTransferConnection& connection : connections)
		QCOMPARE(connection.id, std::string("same"));
}

// service.native leaves station.0 at 110 s and then every 30 s, and service.closure, in the variant closure that replaces it, at
// the same times. The switch of scenario.base from 140 s to 170 s holds the first departure of occurrence 2 only: the run builds
// service.closure-2, and service.native-2 too, to be cancelled before it enters. service.native-1, which leaves before the
// switch, is an old-plan train. Scenario.selected has no switch and builds no variant train.
void TestOperationsBuilder::buildsTimetableSwitchOccurrences() {
	SceneModel scene = completeScene();
	SceneService closure = scene.services[0];
	closure.id = "service.closure";
	closure.timetable = "closure";
	scene.services.push_back(closure);
	scene.timetables.push_back({"closure", "Closure", {"service.native"}});
	scene.scenarios[0].timetableSwitches.push_back({"switch", "closure", 140.0, 170.0});
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	const SimulationRun& run = defaultRun();
	const auto index = [&run](const std::string& name) {
		for (std::size_t train = 0; train < run.trains.size(); ++train)
			if (run.trains[train].trainDescription == name)
				return static_cast<int>(train);
		return -1;
	};
	QVERIFY(index("service.native-2") >= 0);
	QVERIFY(index("service.closure-2") >= 0);
	QCOMPARE(index("service.closure-1"), -1);
	QCOMPARE(index("service.closure-3"), -1);
	QCOMPARE(run.timetableSwitches.size(), std::size_t(1));
	const RunTimetableSwitch& runtime = run.timetableSwitches[0];
	QCOMPARE(runtime.id, std::string("switch"));
	QCOMPARE(runtime.startSeconds, 140.0);
	QCOMPARE(runtime.endSeconds, 170.0);
	QCOMPARE(runtime.suspendedTrains, std::vector<int>({index("service.native-2")}));
	QCOMPARE(runtime.pendingSuspended, runtime.suspendedTrains);
	QCOMPARE(runtime.variantTrains, std::vector<int>({index("service.closure-2")}));
	QCOMPARE(runtime.oldPlanTrains, std::vector<int>({index("service.native-1")}));
	// The variant train ends its run at its last stop.
	const Train& variant = run.trains[static_cast<std::size_t>(index("service.closure-2"))];
	QCOMPARE(variant.runEndStop, variant.numStations - 1);
	QCOMPARE(run.trains[static_cast<std::size_t>(index("service.native-1"))].runEndStop, -1);

	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.selected")));
	QVERIFY(defaultRun().timetableSwitches.empty());
	QCOMPARE(index("service.closure-2"), -1);
}

// service.shuttle, in the variant "closure", runs from Zero to Two, and its train turns there into service.back, a regular service
// that runs back to Zero on its own reversed route and leaves Two at 200 s. The switch from 100 s to 120 s builds the shuttle,
// first due at 110 s, and keeps service.back, due after the window, so the run hands the train over. The scenario without the switch
// does not build the shuttle and drops the turnaround; service.back enters on its own. With a window up to 300 s the switch suspends
// service.back too, so the turnaround is dropped although both occurrences are built.
void TestOperationsBuilder::linksSwitchedOccurrences() {
	SceneModel scene = completeScene();
	scene.routes.push_back({"route.back", {"block.2", "block.1", "block.0"}, false, {}, true});
	SceneService shuttle = scene.services[0];
	shuttle.id = "service.shuttle";
	shuttle.hasRepeat = false;
	shuttle.timetable = "closure";
	scene.services.push_back(shuttle);
	SceneService back = scene.services[0];
	back.id = "service.back";
	back.hasRepeat = false;
	back.route = "route.back";
	back.stops = {{"station.2", "platform.2", false, true, -1.0, 200.0, 2.0},
		{"station.1", "platform.1", true, true, 210.0, 215.0, 3.0},
		{"station.0", "platform.0", true, false, 220.0, -1.0, 2.0}};
	scene.services.push_back(back);
	scene.rollingStockConnections = {{"turn", "service.shuttle", "service.back", "station.2"}};
	scene.timetables.push_back({"closure", "Closure", {"service.native"}});
	scene.scenarios[0].timetableSwitches.push_back({"switch", "closure", 100.0, 120.0});
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	const auto handoverServices = [] {
		std::vector<std::string> services;
		for (const RollingStockHandover& handover : defaultRun().handovers)
			services.push_back(defaultRun().trains[static_cast<std::size_t>(handover.predecessors.front())].serviceId + ">"
				+ defaultRun().trains[static_cast<std::size_t>(handover.successors.front())].serviceId);
		return services;
	};
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	QCOMPARE(handoverServices(), std::vector<std::string>({"service.shuttle>service.back"}));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.selected")));
	QVERIFY(handoverServices().empty());
	QVERIFY(defaultRun().trainNamed("service.back-1") != nullptr);
	scene.timetables.back().replaces.push_back("service.back");
	scene.scenarios[0].timetableSwitches.back().endSeconds = 300.0;
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	QVERIFY(handoverServices().empty());
	QVERIFY(defaultRun().trainNamed("service.shuttle-1") != nullptr);
	const std::vector<int>& suspended = defaultRun().timetableSwitches.front().suspendedTrains;
	QVERIFY(std::any_of(suspended.begin(), suspended.end(),
		[](int train) { return defaultRun().trains[static_cast<std::size_t>(train)].serviceId == "service.back"; }));
}

void TestOperationsBuilder::buildsDormantStandbyAtFirstStop() {
	SceneModel scene = completeScene();
	SceneService standby = scene.services[0];
	standby.id = "service.standby";
	standby.hasRepeat = false;
	standby.standby = true;
	scene.services.push_back(standby);
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	// Its first stop is at the start of its route, where it cannot stand.
	QVERIFY(hasCode(buildOperationsFromScene(defaultRun(), scene, "scenario.base"), "scene.native.standby.start"));
	SceneService& service = scene.services.back();
	service.stops.erase(service.stops.begin());
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	QVERIFY(!defaultRun().trains.front().standby);
	const Train& train = defaultRun().trains.back();
	QVERIFY(train.standby);
	QVERIFY(train.dormant());
	QVERIFY(!train.CanEnter);
	QCOMPARE(train.runStartStop, 0);
	QCOMPARE(train.formedIn, -1);
	QCOMPARE(train.Start_Node_X, 1.0 - kStopHoldbackM / 1000);
	// It stands at its first stop from its arrival there, whatever its entry time of 100 s.
	QCOMPARE(train.departure_time, 120.0);
	service.stops.front().hasPlannedDeparture = false;
	QVERIFY(hasCode(buildOperationsFromScene(defaultRun(), scene, "scenario.base"), "scene.native.standby.start"));
}

void TestOperationsBuilder::standbyReturnLayoutIsChecked() {
	SceneModel scene = std::move(loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/line").scene);
	SceneService& returning = *std::find_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "R1"; });
	returning.standby = true;
	returning.stops.erase(returning.stops.begin());
	SceneMeasure measure;
	measure.id = "turn";
	measure.type = MeasureType::ShortTurn;
	measure.serviceId = "F1";
	measure.hasOccurrence = true;
	measure.fromStationId = "B";
	measure.returnServiceId = "R1";
	scene.scenarios[0].measures = {measure};
	const SceneRunSelection selection = {{"F1", 1}, {"R1", 1}};
	const std::string scenario = scene.scenarios[0].id;
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, scenario, selection)));
	// The platform at B is shorter than the train.
	ScenePlatform& platform = std::find_if(scene.stations.begin(), scene.stations.end(), [](const SceneStation& candidate) {
		return candidate.id == "B";
	})->platforms.front();
	platform.hasLength = true;
	platform.lengthM = 1.0;
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	// The refused build leaves the trains of the run and initial_variables as the build before made them, also with another duration.
	const double times = initial_variables.times;
	const std::size_t samples = defaultRun().trains.front().instant_train_speed.size();
	scene.settings.durationSeconds += 600.0;
	QVERIFY(hasCode(buildOperationsFromScene(defaultRun(), scene, scenario, selection), "scene.measure.short_turn.platform"));
	QCOMPARE_EQ(initial_variables.times, times);
	QCOMPARE(defaultRun().numTrains, 2);
	QCOMPARE(defaultRun().trains.front().instant_train_speed.size(), samples);
	QVERIFY(defaultRun().trains.back().standby);
	scene.settings.durationSeconds -= 600.0;
	platform.hasLength = false;
	platform.lengthM = kDefaultPlatformLengthM;
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	// A route from B to C runs the same way as F1.
	returning.route = "route0";
	returning.stops.back().stationId = "C";
	returning.stops.back().platformId = "C.platform.1";
	QVERIFY(hasCode(buildOperationsFromScene(defaultRun(), scene, scenario, selection), "scene.measure.short_turn.turn"));
}

// The variant short replaces F1, which leaves A at 120 s, and runs VB, R1 from B on, which leaves B at 660 s. The switch from 400 s
// to 1300 s ends F1 at B and continues it as VB, which enters at 60 s like R1 and therefore at 400 s instead; entering at 500 s it
// keeps its time. On a route that starts at B, VB cannot stand at B, and the run refuses the rule.
void TestOperationsBuilder::checksTransitionHandovers() {
	SceneModel scene = std::move(loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/line").scene);
	SceneService variant = *std::find_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "R1"; });
	variant.id = variant.operatingCode = "VB";
	variant.timetable = "short";
	variant.stops.erase(variant.stops.begin());
	scene.services.push_back(variant);
	scene.timetables.push_back({"short", "Short", {"F1"}});
	SceneTimetableSwitch timetableSwitch{"switch-short", "short", 400.0, 1300.0};
	timetableSwitch.transitions.push_back({"F1", 1, "B", "VB", 1});
	scene.scenarios[0].timetableSwitches = {timetableSwitch};
	const SceneRunSelection selection = {{"F1", 1}, {"VB", 1}};
	const std::string scenario = scene.scenarios[0].id;
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, scenario, selection)));
	QCOMPARE_EQ(defaultRun().trainNamed("VB-1")->departure_time, 400.0);
	const RunTimetableSwitch& runtime = defaultRun().timetableSwitches.front();
	QCOMPARE(runtime.transitions.size(), std::size_t(1));
	QCOMPARE(defaultRun().trains[static_cast<std::size_t>(runtime.transitions.front().continueAs)].trainDescription, std::string("VB-1"));
	SceneService& added = scene.services.back();
	added.entryTimeSeconds = 500.0;
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, scenario, selection)));
	QCOMPARE_EQ(defaultRun().trainNamed("VB-1")->departure_time, 500.0);
	scene.routes.push_back({"routeBA", {"3-B0", "2-B0", "1-B0", "0-B0"}, false, {}, false});
	added.route = "routeBA";
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	const std::vector<SceneDiagnostic> diagnostics = buildOperationsFromScene(defaultRun(), scene, scenario, selection);
	const auto refusal = std::find_if(diagnostics.begin(), diagnostics.end(),
		[](const SceneDiagnostic& diagnostic) { return diagnostic.code == "scene.measure.short_turn.turn"; });
	QVERIFY(refusal != diagnostics.end());
	QCOMPARE(refusal->path, std::string("timetable_switches[switch-short].transitions"));
	QCOMPARE(refusal->suggestedFix, std::string("Start the route of the service before its first stop"));
}

void TestOperationsBuilder::breakdownEndAtStationNamesTheRunStation() {
	SceneModel scene = completeScene();
	SceneIncident& breakdown = scene.scenarios[1].incidents[1];
	breakdown.hasEndSeconds = false;
	breakdown.endSeconds = 0.0;
	breakdown.endAtStation = "station.1";
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.selected")));
	const SimulationIncident& runtime = defaultRun().incidents[1];
	QVERIFY(runtime.endsRun);
	QCOMPARE(runtime.endStation, std::string("One"));
	QVERIFY(!Incident_Holds_Train(defaultRun(), "service.native-1", 60));
	breakdown.endAtStation = kEndAtNextStation;
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.selected")));
	QVERIFY(defaultRun().incidents[1].endsRun);
	QVERIFY(defaultRun().incidents[1].endStation.empty());
	scene.services[0].stops.erase(scene.services[0].stops.begin() + 1);
	breakdown.endAtStation = "station.1";
	QVERIFY(hasCode(buildOperationsFromScene(defaultRun(), scene, "scenario.selected"), "scene.native.incident.station"));
}

// The checks of the platform list read the run that this build left, as before.
void TestOperationsBuilder::reducedBreakdownTargetsOneOccurrence() {
	SceneModel occurrenceSpecific = completeScene();
	SceneIncident& occurrenceBreakdown = occurrenceSpecific.scenarios[1].incidents[1];
	occurrenceBreakdown.hasOccurrence = true;
	occurrenceBreakdown.occurrence = 2;
	occurrenceBreakdown.hasReducedSpeed = true;
	occurrenceBreakdown.reducedSpeedKmh = 40.0;
	occurrenceBreakdown.hasEndSeconds = false;
	occurrenceBreakdown.endSeconds = 0.0;
	occurrenceBreakdown.terminateAtDestination = true;
	const auto occurrenceInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), occurrenceSpecific);
	const auto occurrenceOperations = buildOperationsFromScene(defaultRun(), occurrenceSpecific, "scenario.selected");
	// Reduced breakdown staging targets one occurrence and continues without recovery.
	QVERIFY(!hasErrors(occurrenceInfrastructure));
	QVERIFY(!hasErrors(occurrenceOperations));
	QCOMPARE(defaultRun().incidents.size(), std::size_t(2));
	QVERIFY(defaultRun().incidents[1].hasOccurrence);
	QCOMPARE(defaultRun().incidents[1].occurrence, 2);
	QVERIFY(defaultRun().incidents[1].hasReducedSpeed);
	QVERIFY(std::fabs(defaultRun().incidents[1].reducedSpeedKmh - 40.0) < 1e-9);
	QVERIFY(!Incident_Holds_Train(defaultRun(), "service.native-2", 50));
	QVERIFY(defaultRun().trains[1].destinationTerminationRequested);
	QVERIFY(!defaultRun().trains[0].destinationTerminationRequested);
	QVERIFY(!defaultRun().trains[2].destinationTerminationRequested);
	defaultRun().trains[1].directIncidentIds.clear();
	// A nonbinding breakdown cap is not recorded as direct evidence.
	QVERIFY(std::fabs(defaultRun().trains[1].effectiveIncidentSpeedLimit(10.0, 50) - 10.0) < 1e-9);
	QVERIFY(defaultRun().trains[1].directIncidentIds.empty());
	// A binding cap records direct evidence only on the targeted occurrence.
	QVERIFY(std::fabs(defaultRun().trains[1].effectiveIncidentSpeedLimit(25.0, 50) - 40.0 / 3.6) < 1e-9);
	QCOMPARE(defaultRun().trains[1].directIncidentIds, std::vector<std::string>{"incident.breakdown"});
	QVERIFY(std::fabs(defaultRun().trains[0].effectiveIncidentSpeedLimit(25.0, 50) - 25.0) < 1e-9);
	SimulationIncident overlappingHold = defaultRun().incidents[1];
	overlappingHold.id = "incident.hold";
	overlappingHold.hasReducedSpeed = false;
	overlappingHold.reducedSpeedKmh = 0.0;
	overlappingHold.hasEndSeconds = true;
	overlappingHold.startSeconds = 45.0;
	overlappingHold.endSeconds = 55.0;
	defaultRun().incidents.push_back(overlappingHold);
	// An overlapping full hold dominates an earlier reduced-speed incident.
	QVERIFY(Incident_Holds_Train(defaultRun(), "service.native-2", 50));
	const SimulationIncident* const active = Active_Train_Breakdown(defaultRun(), "service.native-2", 50);
	if (active == nullptr)
		QFAIL("an overlapping full hold dominates an earlier reduced-speed incident");
	QCOMPARE(active->id, "incident.hold");
	SimulationIncident strictCap = defaultRun().incidents[1];
	strictCap.id = "incident.strict-cap";
	strictCap.reducedSpeedKmh = 30.0;
	defaultRun().incidents.push_back(strictCap);
	defaultRun().trains[1].directIncidentIds.clear();
	// The strictest concurrent cap supplies the governing direct evidence.
	QVERIFY(std::fabs(defaultRun().trains[1].effectiveIncidentSpeedLimit(25.0, 60) - 30.0 / 3.6) < 1e-9);
	QCOMPARE(defaultRun().trains[1].directIncidentIds, std::vector<std::string>{"incident.strict-cap"});
	// Native operations reuses the M2 platform list.
	QCOMPARE(defaultRun().platforms.size(), std::size_t(3));
	// Platform stopping lists use stable occurrence descriptions.
	QCOMPARE(defaultRun().platforms.front().List_Trains_Stopping_At_Platform.front(), "service.native-1");
}

void TestOperationsBuilder::demandSlicesStageLivePassengers() {
	SceneModel scene = completeScene();
	ScenePassengerDemandSlice slice;
	slice.id = "morning";
	slice.startSeconds = 100.0;
	slice.endSeconds = 200.0;
	slice.cells.push_back({"station.0", "station.2", 4});
	slice.cells.push_back({"station.0", "station.unknown", 2});
	scene.passengerDemand.push_back(slice);
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	// The passenger of the scene comes first, then one per passenger of each cell; a cell with an unknown station adds none.
	QCOMPARE(defaultRun().passengers.size(), std::size_t(5));
	auto passenger = std::next(defaultRun().passengers.begin());
	for (int number = 0; number < 4; ++number, ++passenger) {
		QCOMPARE(passenger->ID, "morning:station.0>station.2#" + std::to_string(number));
		QCOMPARE(passenger->Journeys.size(), std::size_t(1));
		const Journey& journey = passenger->Journeys.front();
		QCOMPARE(journey.ID, passenger->ID + ".1");
		QCOMPARE(journey.Dep_Station_ID, defaultRun().passengers.front().Journeys.front().Dep_Station_ID);
		QCOMPARE(journey.Arr_Station_ID, defaultRun().passengers.front().Journeys.front().Arr_Station_ID);
		// Evenly spread over the period, and planned live: no legs.
		QCOMPARE(journey.Actual_Planned_Departure_Time, 100.0 + 25.0 * number);
		QVERIFY(journey.Trips.empty());
		QVERIFY(journey.Mode == JourneyMode::Live);
	}
	QVERIFY(defaultRun().passengerIndex.covers(defaultRun().passengers));
}

void TestOperationsBuilder::demandStagingIgnoresTheOrderOfTheFile() {
	const ScenePassengerDemandSlice morning{"morning", 100.0, 200.0, {{"station.0", "station.2", 2}, {"station.1", "station.0", 1}, {"station.1", "station.2", 1}}};
	const ScenePassengerDemandSlice evening{"evening", 300.0, 400.0, {{"station.2", "station.0", 1}, {"station.0", "station.1", 2}}};
	// The passengers that a scene with these slices stages for demand, in list order.
	const auto stagedIds = [](const std::vector<ScenePassengerDemandSlice>& slices, const std::vector<std::size_t>& cellOrder) {
		SceneModel scene = completeScene();
		scene.passengerDemand = slices;
		// Reorders the cells of each slice: cellOrder[i] is the position in the file of the cell that comes i-th.
		for (ScenePassengerDemandSlice& slice : scene.passengerDemand) {
			std::vector<ScenePassengerDemandCell> reordered;
			for (const std::size_t position : cellOrder)
				if (position < slice.cells.size())
					reordered.push_back(slice.cells[position]);
			slice.cells = reordered;
		}
		std::vector<std::string> ids;
		if (hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene))
			|| hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")))
			return ids;
		for (auto passenger = std::next(defaultRun().passengers.begin()); passenger != defaultRun().passengers.end(); ++passenger)
			ids.push_back(passenger->ID);
		return ids;
	};
	const std::vector<std::string> sorted = stagedIds({morning, evening}, {0, 1, 2});
	// Slices by start, cells by origin and then destination in the order of the stations, then the passengers of a cell.
	const std::vector<std::string> expected{"morning:station.0>station.2#0", "morning:station.0>station.2#1",
		"morning:station.1>station.0#0", "morning:station.1>station.2#0", "evening:station.0>station.1#0",
		"evening:station.0>station.1#1", "evening:station.2>station.0#0"};
	QCOMPARE(sorted, expected);
	// The same slices and cells in another order stage the same passengers in the same order.
	QCOMPARE(stagedIds({evening, morning}, {0, 1, 2}), expected);
	QCOMPARE(stagedIds({morning, evening}, {2, 1, 0}), expected);
	QCOMPARE(stagedIds({evening, morning}, {1, 2, 0}), expected);
}

// Demand arrivals support even and random arrival patterns: even arrivals place passengers at evenly spaced intervals,
// while random arrivals place cell.count independent uniform draws in [start, end) sorted by passenger number; draws
// repeat for the same seed, differ for another seed, and leave the run's random generator unaffected.
void TestOperationsBuilder::demandArrivalsSupportEvenAndRandomPatterns() {
	const auto restoreSeed = qScopeGuard([saved = initial_variables.randomSeed] { initial_variables.randomSeed = saved; });
	SceneModel scene = completeScene();
	scene.passengers.clear();
	ScenePassengerDemandSlice slice;
	slice.id = "slice0809";
	slice.startSeconds = 28800.0;
	slice.endSeconds = 32400.0;
	slice.cells.push_back({"station.0", "station.2", 50});
	scene.passengerDemand.push_back(slice);

	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));

	// Even arrivals: exactly evenly spaced over the period.
	scene.settings.passengerDemandArrivals = "even";
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	QCOMPARE(defaultRun().passengers.size(), std::size_t(50));
	int index = 0;
	for (const Passenger& passenger : defaultRun().passengers) {
		QCOMPARE(passenger.Journeys.size(), std::size_t(1));
		const double expectedTime = 28800.0 + index * 3600.0 / 50.0;
		QCOMPARE(passenger.Journeys.front().Actual_Planned_Departure_Time, expectedTime);
		++index;
	}

	// Random arrivals with seed 42.
	scene.settings.passengerDemandArrivals = "random";
	initial_variables.randomSeed = 42UL;
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	QCOMPARE(defaultRun().passengers.size(), std::size_t(50));
	std::vector<double> seed42Times;
	seed42Times.reserve(50);
	for (const Passenger& passenger : defaultRun().passengers) {
		const double time = passenger.Journeys.front().Actual_Planned_Departure_Time;
		QVERIFY2(time >= 28800.0 && time < 32400.0, "time must fall within the slice [start, end)");
		seed42Times.push_back(time);
	}
	// Sorted ascending by passenger number.
	for (std::size_t i = 1; i < seed42Times.size(); ++i) {
		QVERIFY2(seed42Times[i] >= seed42Times[i - 1], "times must be sorted ascending");
	}
	// Not all evenly spaced.
	bool hasUnevenSpacing = false;
	for (std::size_t i = 2; i < seed42Times.size(); ++i) {
		if (std::abs((seed42Times[i] - seed42Times[i - 1]) - (seed42Times[i - 1] - seed42Times[i - 2])) > 1e-4) {
			hasUnevenSpacing = true;
			break;
		}
	}
	QVERIFY2(hasUnevenSpacing, "random arrival times must not be evenly spaced");

	// A second build with the same seed produces identical times.
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	std::vector<double> repeatTimes;
	repeatTimes.reserve(50);
	for (const Passenger& passenger : defaultRun().passengers)
		repeatTimes.push_back(passenger.Journeys.front().Actual_Planned_Departure_Time);
	QCOMPARE(repeatTimes, seed42Times);

	// A different seed produces different times.
	initial_variables.randomSeed = 99999UL;
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	std::vector<double> otherSeedTimes;
	otherSeedTimes.reserve(50);
	for (const Passenger& passenger : defaultRun().passengers)
		otherSeedTimes.push_back(passenger.Journeys.front().Actual_Planned_Departure_Time);
	QVERIFY(otherSeedTimes != seed42Times);

	// Seed derivation helper produces valid seeds in 1..kMaxRandomSeed for edge seeds.
	QVERIFY(deriveDemandRandomSeed(0UL) >= 1UL && deriveDemandRandomSeed(0UL) <= kMaxRandomSeed);
	QVERIFY(deriveDemandRandomSeed(1UL) >= 1UL && deriveDemandRandomSeed(1UL) <= kMaxRandomSeed);
	QVERIFY(deriveDemandRandomSeed(kMaxRandomSeed) >= 1UL && deriveDemandRandomSeed(kMaxRandomSeed) <= kMaxRandomSeed);
	QVERIFY(deriveDemandRandomSeed(0x5bf03635UL) >= 1UL && deriveDemandRandomSeed(0x5bf03635UL) <= kMaxRandomSeed);
	QVERIFY(deriveDemandRandomSeed(0x5bf03635UL ^ 0x7fffffffUL) >= 1UL && deriveDemandRandomSeed(0x5bf03635UL ^ 0x7fffffffUL) <= kMaxRandomSeed);

	// Demand arrivals do not draw from run.numberGenerator, preserving window sampling and later draws.
	SceneModel sampledScene = completeScene();
	sampledScene.passengerDemand.push_back(slice);
	initial_variables.randomSeed = 12345UL;
	sampledScene.settings.passengerDemandArrivals = "even";
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), sampledScene, "scenario.base")));
	const double sampledEven = defaultRun().passengers.front().Journeys.front().Actual_Planned_Departure_Time;
	sampledScene.settings.passengerDemandArrivals = "random";
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), sampledScene, "scenario.base")));
	const double sampledRandom = defaultRun().passengers.front().Journeys.front().Actual_Planned_Departure_Time;
	QCOMPARE(sampledRandom, sampledEven);
}

void TestOperationsBuilder::buildsPlatformGeometryAndPassengers() {
	SceneModel geometry = completeScene();
	geometry.stations[0].platforms[0].hasLength = true;
	geometry.stations[0].platforms[0].lengthM = 140.0;
	geometry.stations[0].platforms[0].hasWidth = true;
	geometry.stations[0].platforms[0].widthM = 3.0;
	const auto geometryInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), geometry);
	const auto geometryOperations = buildOperationsFromScene(defaultRun(), geometry, "scenario.selected");
	// Explicit platform geometry reaches native operations.
	QVERIFY(!hasErrors(geometryInfrastructure));
	QVERIFY(!hasErrors(geometryOperations));
	QCOMPARE(defaultRun().platforms.size(), std::size_t(3));
	auto platform = defaultRun().platforms.begin();
	// Native platform capacity keeps the existing area formula.
	QCOMPARE_EQ(platform->length, 140.0);
	QCOMPARE_EQ(platform->width, 3.0);
	QCOMPARE(platform->Max_Passenger_Volume, static_cast<int>((140.0 * 3.0) / (3.14159 * std::pow(0.8, 2)) * 0.8));
	++platform;
	// Absent platform geometry keeps effective defaults.
	QVERIFY(platform != defaultRun().platforms.end());
	QCOMPARE_EQ(platform->length, 100.0);
	QCOMPARE_EQ(platform->width, 2.5);
	// Passenger journeys are built without filesystem input.
	QCOMPARE(defaultRun().passengers.size(), std::size_t(1));
	// The last accepted build is indexed.
	QVERIFY(!defaultRun().passengers.empty());
	QVERIFY(defaultRun().passengerIndex.covers(defaultRun().passengers));
	QVERIFY(defaultRun().passengerIndex.find(defaultRun().passengers.front().ID) == std::vector<Passenger*>({&defaultRun().passengers.front()}));
	QVERIFY(!defaultRun().platforms.empty());
	QVERIFY(defaultRun().platformIndex.covers(defaultRun().platforms));
	QVERIFY(defaultRun().platformIndex.find(defaultRun().platforms.front().StationID, defaultRun().platforms.front().ID)
		== &defaultRun().platforms.front());
	if (!defaultRun().passengers.front().Journeys.empty()) {
		const Journey& journey = defaultRun().passengers.front().Journeys.front();
		// Passenger windows are sampled in memory.
		QCOMPARE(journey.N_Trips, 2);
		QVERIFY(std::isfinite(journey.Actual_Planned_Departure_Time));
		QVERIFY(journey.Actual_Planned_Departure_Time >= 100.0);
		QVERIFY(journey.Actual_Planned_Departure_Time <= 110.0);
		if (!journey.Trips.empty()) {
			const Trip& first = journey.Trips.front();
			const Trip& last = journey.Trips.back();
			// Passenger legs map to occurrence stop platforms.
			QCOMPARE(first.TrainServiceDescription, "service.native-2");
			QCOMPARE(first.Dep_Station_Platform_ID, "platform.0");
			QCOMPARE(last.Arr_Station_Platform_ID, "platform.2");
			// Every leg takes its planned times from the stops of its train, in seconds since midnight (the base time is 23400).
			QVERIFY(first.Planned_Departure_Time >= 23400 + 100);
			QCOMPARE(first.Planned_Arrival_Time, 23550);
			QVERIFY(last.Planned_Departure_Time >= 23400);
			QVERIFY(last.Planned_Arrival_Time >= 23400 + 130);
		}
		auto unrouted = defaultRun().passengers.front().Journeys.begin();
		++unrouted;
		// Legless canonical journeys remain present.
		QVERIFY(unrouted != defaultRun().passengers.front().Journeys.end());
		QCOMPARE(unrouted->N_Trips, 0);
	}
	// Canonical simulation settings are committed.
	QCOMPARE(initial_variables.name, "native-operations-fixture");
	QCOMPARE(initial_variables.startingSimulationTime, 23400);
	QCOMPARE_EQ(initial_variables.times, 90.0);
	QCOMPARE_EQ(initial_variables.bufferTime, 7.0);
	QCOMPARE_EQ(initial_variables.recoveryTimePercentage, 12.0);
	QCOMPARE(initial_variables.num_OrderLists, 0);
}

void TestOperationsBuilder::commandLineBufferAndRecoveryStay() {
	// A buffer time and a recovery time from the command line replace the ones of the scene. The operations are staged on
	// the infrastructure of the fixture.
	const auto clearOverrides = qScopeGuard([] {
		initial_variables.bufferTimeOverride = false;
		initial_variables.recoveryTimeOverride = false;
	});
	buildInfrastructureAndSignallingFromScene(defaultRun(), completeScene());
	initial_variables.bufferTimeOverride = true;
	initial_variables.bufferTime = 2.5;
	initial_variables.recoveryTimeOverride = true;
	initial_variables.recoveryTimePercentage = 3.5;
	const auto overridden = buildOperationsFromScene(defaultRun(), completeScene(), "scenario.selected");
	// The buffer time and the recovery time of the command line stay.
	QVERIFY(!hasErrors(overridden));
	QCOMPARE_EQ(initial_variables.bufferTime, 2.5);
	QCOMPARE_EQ(initial_variables.recoveryTimePercentage, 3.5);
}

void TestOperationsBuilder::passengerHistoryFollowsTheSceneUnlessOverridden() {
	// The passenger history of the scene reaches the run settings; --passenger-history replaces it.
	const auto clearOverride = qScopeGuard([] {
		initial_variables.passengerHistoryOverride = false;
		initial_variables.passengerHistory = true;
	});
	buildInfrastructureAndSignallingFromScene(defaultRun(), completeScene());
	SceneModel scene = completeScene();
	scene.settings.passengerHistory = "off";
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.selected")));
	QVERIFY(!initial_variables.passengerHistory);
	scene.settings.passengerHistory = "on";
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.selected")));
	QVERIFY(initial_variables.passengerHistory);
	initial_variables.passengerHistoryOverride = true;
	initial_variables.passengerHistory = false;
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.selected")));
	QVERIFY(!initial_variables.passengerHistory);
}

// The dwell settings of the scene reach the trains and the run settings, and the run settings drive the dwell model.
// The route choice weights of the scene reach the run settings; a build of a scene without them gives the defaults.
void TestOperationsBuilder::routeChoiceWeightsReachTheRunSettings() {
	const auto restoreSettings = qScopeGuard([] {
		defaultRun().settings = InitialParameters(0);
		defaultRun().numberGenerator = NumberGenerator(kDefaultRandomSeed);
	});
	const auto build = [](const SceneModel& scene) {
		buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
		return buildOperationsFromScene(defaultRun(), scene, "scenario.selected");
	};
	SceneModel weighted = completeScene();
	weighted.settings.passengerInVehicleWeight = 1.5;
	weighted.settings.passengerWaitingWeight = 2.0;
	weighted.settings.passengerWalkingWeight = 0.5;
	weighted.settings.passengerTransferPenaltySeconds = 300.0;
	weighted.settings.passengerCrowdingWeight = 3.0;
	QVERIFY(!hasErrors(build(weighted)));
	QCOMPARE_EQ(initial_variables.passengerInVehicleWeight, 1.5);
	QCOMPARE_EQ(initial_variables.passengerWaitingWeight, 2.0);
	QCOMPARE_EQ(initial_variables.passengerWalkingWeight, 0.5);
	QCOMPARE_EQ(initial_variables.passengerTransferPenaltySeconds, 300.0);
	QCOMPARE_EQ(initial_variables.passengerCrowdingWeight, 3.0);
	QVERIFY(!hasErrors(build(completeScene())));
	QCOMPARE_EQ(initial_variables.passengerInVehicleWeight, 1.0);
	QCOMPARE_EQ(initial_variables.passengerWaitingWeight, 1.0);
	QCOMPARE_EQ(initial_variables.passengerWalkingWeight, 1.0);
	QCOMPARE_EQ(initial_variables.passengerTransferPenaltySeconds, 0.0);
	QCOMPARE_EQ(initial_variables.passengerCrowdingWeight, 1.0);
}

// The passenger mass and the brakes that adapt to the load reach the run settings; a build of a scene without them gives the defaults.
void TestOperationsBuilder::passengerMassReachesTheRunSettings() {
	const auto restoreSettings = qScopeGuard([] {
		defaultRun().settings = InitialParameters(0);
		defaultRun().numberGenerator = NumberGenerator(kDefaultRandomSeed);
	});
	const auto build = [](const SceneModel& scene) {
		buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
		return buildOperationsFromScene(defaultRun(), scene, "scenario.selected");
	};
	SceneModel scene = completeScene();
	scene.settings.passengerMassKg = 82.5;
	scene.settings.passengerBrakesAdaptToLoad = true;
	QVERIFY(!hasErrors(build(scene)));
	QCOMPARE_EQ(initial_variables.passengerMassKg, 82.5);
	QVERIFY(initial_variables.passengerBrakesAdaptToLoad);
	QVERIFY(!hasErrors(build(completeScene())));
	QCOMPARE_EQ(initial_variables.passengerMassKg, 75.0);
	QVERIFY(!initial_variables.passengerBrakesAdaptToLoad);
}

void TestOperationsBuilder::sceneDwellSettingsReachTheDwellModel() {
	const auto restoreSettings = qScopeGuard([] {
		defaultRun().settings = InitialParameters(0);
		defaultRun().numberGenerator = NumberGenerator(kDefaultRandomSeed);
	});
	const auto dwellOf = [](const Train& train, double platformRate) {
		defaultRun().numberGenerator = NumberGenerator(kSeedA);
		Train formula = train;
		return formula.computePaxDependentDwellTimeAtStations(40, 20, platformRate, defaultRun().settings.passengerDwellCoefficients);
	};
	const auto build = [](const SceneModel& scene) {
		buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
		return buildOperationsFromScene(defaultRun(), scene, "scenario.selected");
	};

	QVERIFY(!hasErrors(build(completeScene())));
	const std::array<double, kPassengerDwellCoefficientCount> defaults{5.631, 0.0, 0.815, 0.564, 0.016, 2.012, 0.086, 0.562};
	QVERIFY(initial_variables.passengerDwellCoefficients == defaults);
	QCOMPARE_EQ(initial_variables.passengerPlatformCrowdingThreshold, 0.65);
	QCOMPARE_EQ(initial_variables.passengerOnboardCrowdingThreshold, 0.7);
	QCOMPARE(initial_variables.passengerCarBoardingThreshold, 15);
	Train train = defaultRun().trains[0];
	train.run_ = &defaultRun();
	train.number_of_wagons = 0.0;
	train.MAX_OnBoard_Passengers = trainPassengerCapacity(train.number_of_wagons);
	defaultRun().settings = initial_variables;
	const double unset = dwellOf(train, 0.5);

	// Giving the default values gives the same dwell time as giving nothing.
	SceneModel explicitDefaults = completeScene();
	explicitDefaults.settings.passengerDwellCoefficients =
		std::vector<double>(kDefaultPassengerDwellCoefficients.begin(), kDefaultPassengerDwellCoefficients.end());
	explicitDefaults.settings.passengerPlatformCrowdingThreshold = 0.65;
	explicitDefaults.settings.passengerOnboardCrowdingThreshold = 0.7;
	explicitDefaults.settings.passengerCarBoardingThreshold = 15;
	QVERIFY(!hasErrors(build(explicitDefaults)));
	defaultRun().settings = initial_variables;
	QCOMPARE_EQ(dwellOf(train, 0.5), unset);

	// A changed beta0 changes the dwell time by the same amount.
	SceneModel changed = completeScene();
	changed.settings.passengerDwellCoefficients = std::vector<double>{7.631, 0.0, 0.815, 0.564, 0.016, 2.012, 0.086, 0.562};
	QVERIFY(!hasErrors(build(changed)));
	QCOMPARE_EQ(initial_variables.passengerDwellCoefficients[0], 7.631);
	defaultRun().settings = initial_variables;
	QVERIFY2(near(dwellOf(train, 0.5) - unset, 2.0), "beta0 is the fixed time of a stop");

	// The thresholds of the run settings decide when a crowding term applies. The seed puts 13 and 27 boarding and 7 and 13
	// alighting passengers at the two doors, so the second door decides and each crowding term counts its passengers there.
	defaultRun().settings = InitialParameters(0);
	QVERIFY2(near(dwellOf(train, 0.7) - dwellOf(train, 0.6), 27.0 * 0.564), "platform crowding applies above 0.65");
	defaultRun().settings.passengerPlatformCrowdingThreshold = 0.8;
	QVERIFY2(near(dwellOf(train, 0.7), dwellOf(train, 0.6)), "a platform threshold of 0.8 leaves 0.7 uncrowded");
	defaultRun().settings = InitialParameters(0);
	const double crowdedCars = dwellOf(train, 0.5);
	defaultRun().settings.passengerCarBoardingThreshold = 1000;
	QVERIFY2(near(crowdedCars - dwellOf(train, 0.5), 27.0 * 0.016), "a car threshold of 1000 removes beta4");
	defaultRun().settings = InitialParameters(0);
	train.Current_OnBoard_Passengers = 240;
	const double crowdedTrain = dwellOf(train, 0.5);
	defaultRun().settings.passengerOnboardCrowdingThreshold = 0.9;
	QVERIFY2(near(crowdedTrain - dwellOf(train, 0.5), 13.0 * 0.562), "an on-board threshold of 0.9 leaves 80 percent uncrowded");
}

void TestOperationsBuilder::steppedOperatingCodesReachOccurrences() {
	SceneModel stepped = completeScene();
	stepped.services[0].operatingCode = "1723";
	stepped.services[0].hasRepeatCount = true;
	stepped.services[0].repeatCount = 4;
	stepped.services[0].hasOperatingCodeStep = true;
	stepped.services[0].operatingCodeStep = 2;
	const auto steppedInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), stepped);
	const auto steppedOperations = buildOperationsFromScene(defaultRun(), stepped, "scenario.selected");
	// Explicit repeat count and stepped operating codes reach each occurrence.
	QVERIFY(!hasErrors(steppedInfrastructure));
	QVERIFY(!hasErrors(steppedOperations));
	QCOMPARE(defaultRun().numTrains, 4);
	QCOMPARE(defaultRun().trains[0].operatingCode, "1723");
	QCOMPARE(defaultRun().trains[1].operatingCode, "1725");
	QCOMPARE(defaultRun().trains[3].operatingCode, "1729");
}

void TestOperationsBuilder::serviceCapAndPerformanceApplyPerTrain() {
	SceneModel tuned = completeScene();
	tuned.services[0].performancePercent = 50.0;
	tuned.services[0].hasMaximumSpeed = true;
	tuned.services[0].maximumSpeedKmh = 20.0;
	SceneService sharedService = tuned.services[0];
	sharedService.id = "service.other";
	sharedService.operatingCode = "other";
	sharedService.hasRepeat = false;
	sharedService.hasRepeatCount = false;
	sharedService.hasOperatingCodeStep = false;
	sharedService.performancePercent = 100.0;
	sharedService.hasMaximumSpeed = false;
	sharedService.hasEntryTime = true;
	sharedService.entryTimeSeconds = 200.0;
	tuned.services.push_back(sharedService);
	const auto tunedInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), tuned);
	const auto tunedOperations = buildOperationsFromScene(defaultRun(), tuned, "scenario.selected");
	// Service cap and performance apply in precedence order per train.
	QVERIFY(!hasErrors(tunedInfrastructure));
	QVERIFY(!hasErrors(tunedOperations));
	QCOMPARE(defaultRun().numTrains, 4);
	QVERIFY(std::fabs(defaultRun().trains[0].compositionMaximumSpeedMs - 25.0) < 1e-9);
	QVERIFY(std::fabs(defaultRun().trains[0].max_train_speed - (20.0 / 3.6 * 0.5)) < 1e-9);
	QVERIFY(std::fabs(defaultRun().trains[3].max_train_speed - 25.0) < 1e-9);
	// Services sharing a composition do not mutate source rolling-stock data.
	QCOMPARE_EQ(tuned.trainUnits[0].physical.max_speed_ms, 30.0);
	QCOMPARE_EQ(tuned.trainUnits[1].physical.max_speed_ms, 25.0);
	QCOMPARE(tuned.compositions[0].units, std::vector<std::string>({"unit.1", "unit.2"}));
	const double previousPerformance = defaultRun().trains[0].servicePerformancePercent;
	defaultRun().trains[0].servicePerformancePercent = 100.0;
	const double fullForce = defaultRun().trains[0].tractiveEffort(5.0);
	defaultRun().trains[0].servicePerformancePercent = 50.0;
	const double reducedForce = defaultRun().trains[0].tractiveEffort(5.0);
	defaultRun().trains[0].servicePerformancePercent = previousPerformance;
	// Performance scales tractive effort exactly once.
	QVERIFY(fullForce > 0.0);
	QVERIFY(std::fabs(reducedForce - fullForce * 0.5) < 1e-9);
}

void TestOperationsBuilder::occurrenceSelectionOmitsExcludedJourneys() {
	SceneModel selectedScene = completeScene();
	selectedScene.scenarios[1].entranceDelays.push_back(
		{"service.native", 1, "station.0", 7.0});
	ScenePassengerJourney excludedJourney = selectedScene.passengers[0].journeys[0];
	excludedJourney.id = "journey.excluded";
	for (ScenePassengerLeg& leg : excludedJourney.legs) {
		leg.id += ".excluded";
		leg.occurrence = 1;
	}
	selectedScene.passengers[0].journeys.push_back(excludedJourney);
	ScenePassengerJourney mixedJourney = selectedScene.passengers[0].journeys[0];
	mixedJourney.id = "journey.mixed";
	mixedJourney.legs[0].id += ".mixed";
	mixedJourney.legs[0].occurrence = 1;
	mixedJourney.legs[1].id += ".mixed";
	mixedJourney.legs[1].occurrence = 2;
	selectedScene.passengers[0].journeys.push_back(mixedJourney);
	const SceneRunSelection onlySecond{{"service.native", 2}};
	const auto selectedInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), selectedScene);
	const auto selectedOperations = buildOperationsFromScene(defaultRun(), selectedScene, "scenario.selected", onlySecond);
	bool selectedJourneyHasTrips = false;
	bool excludedJourneyOmitted = true;
	bool mixedJourneyOmitted = true;
	if (!defaultRun().passengers.empty()) {
		for (const Journey& journey : defaultRun().passengers.front().Journeys) {
			if (journey.ID == "journey.1")
				selectedJourneyHasTrips = journey.N_Trips == 2;
			if (journey.ID == "journey.excluded")
				excludedJourneyOmitted = false;
			if (journey.ID == "journey.mixed")
				mixedJourneyOmitted = false;
		}
	}
	// Occurrence selection omits journeys with excluded passenger legs.
	QVERIFY(!hasErrors(selectedInfrastructure));
	QVERIFY(!hasErrors(selectedOperations));
	QCOMPARE(defaultRun().numTrains, 1);
	QCOMPARE(defaultRun().trains[0].trainDescription, "service.native-2");
	QCOMPARE_EQ(defaultRun().trains[0].EntranceDelay, 5.0);
	QVERIFY(selectedJourneyHasTrips);
	QVERIFY(excludedJourneyOmitted);
	QVERIFY(mixedJourneyOmitted);

	// The rejected build that follows keeps the run of the selection.
	SceneModel reversePassengerLeg = completeScene();
	reversePassengerLeg.passengers[0].journeys[0].originStationId = "station.2";
	reversePassengerLeg.passengers[0].journeys[0].destinationStationId = "station.1";
	reversePassengerLeg.passengers[0].journeys[0].legs = {
		{"leg.reverse", "station.2", "station.1", "service.native", 2}};
	const int previousReverseRegions = defaultRun().numTrains;
	const std::string previousReverseName = initial_variables.name;
	const std::size_t previousReversePassengerCount = defaultRun().passengers.size();
	const auto reversePassengerInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), reversePassengerLeg);
	const auto reversePassengerDiagnostics = buildOperationsFromScene(defaultRun(), reversePassengerLeg, "scenario.base", onlySecond);
	// Native preflight rejects reverse passenger legs before state publication.
	QVERIFY(!hasErrors(reversePassengerInfrastructure));
	QVERIFY(hasCode(reversePassengerDiagnostics, "scene.native.passenger.order"));
	QCOMPARE(defaultRun().numTrains, previousReverseRegions);
	QCOMPARE(initial_variables.name, previousReverseName);
	QCOMPARE(defaultRun().passengers.size(), previousReversePassengerCount);
}

void TestOperationsBuilder::legacyReversePassengerLegIsOmitted() {
	SceneModel legacyReversePassengerLeg = completeScene();
	legacyReversePassengerLeg.passengers[0].journeys[0].originStationId = "station.2";
	legacyReversePassengerLeg.passengers[0].journeys[0].destinationStationId = "station.1";
	legacyReversePassengerLeg.passengers[0].journeys[0].legs = {
		{"leg.reverse", "station.2", "station.1", "service.native", 2}};
	legacyReversePassengerLeg.importReport.push_back({"legacy_root", ""});
	const SceneRunSelection onlySecond{{"service.native", 2}};
	const auto legacyReverseInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), legacyReversePassengerLeg);
	const auto legacyReverseDiagnostics = buildOperationsFromScene(defaultRun(),
		legacyReversePassengerLeg, "scenario.base", onlySecond);
	bool legacyReverseJourneyOmitted = !defaultRun().passengers.empty();
	if (!defaultRun().passengers.empty()) {
		for (const Journey& journey : defaultRun().passengers.front().Journeys)
			legacyReverseJourneyOmitted = legacyReverseJourneyOmitted && journey.ID != "journey.1";
	}
	// Legacy reverse passenger legs are warned and omitted as a whole journey.
	QVERIFY(!hasErrors(legacyReverseInfrastructure));
	QVERIFY(!hasErrors(legacyReverseDiagnostics));
	QVERIFY(hasCodeAndSeverity(legacyReverseDiagnostics, "scene.native.passenger.order", SceneSeverity::Warning));
	QVERIFY(legacyReverseJourneyOmitted);
}

void TestOperationsBuilder::repeatedStopsKeepOrderedPair() {
	const SceneRunSelection onlySecond{{"service.native", 2}};
	SceneModel repeatedPassengerStops = completeScene();
	repeatedPassengerStops.services[0].stops = {
		{"station.2", "platform.2", true, true, 100.0, 110.0, 0.0},
		{"station.1", "platform.1", true, true, 120.0, 130.0, 0.0},
		{"station.2", "platform.2", true, true, 140.0, 150.0, 0.0}};
	buildInfrastructureAndSignallingFromScene(defaultRun(), repeatedPassengerStops);
	QVERIFY2(hasCode(buildOperationsFromScene(defaultRun(), repeatedPassengerStops, "scenario.base", onlySecond),
				 "scene.native.ref.stop.order"),
		"repeated calls cannot reuse an earlier route visit");
	// Two distinct visits to the same platform, separated by station One.
	repeatedPassengerStops.stations[0].platforms[0].nodeIds = {"node.3"};
	repeatedPassengerStops.stations[2].platforms[0].nodeIds = {"node.0", "node.2"};
	ScenePassengerJourney& repeatedJourney = repeatedPassengerStops.passengers[0].journeys[0];
	repeatedJourney.originStationId = "station.1";
	repeatedJourney.destinationStationId = "station.2";
	repeatedJourney.legs = {{"leg.repeated", "station.1", "station.2", "service.native", 2}};
	SceneServiceStopPair repeatedPair;
	const auto repeatedInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), repeatedPassengerStops);
	const auto repeatedOperations = buildOperationsFromScene(defaultRun(), repeatedPassengerStops, "scenario.base", onlySecond);
	bool repeatedJourneyStaged = false;
	if (!defaultRun().passengers.empty()) {
		for (const Journey& journey : defaultRun().passengers.front().Journeys) {
			if (journey.ID == "journey.1")
				repeatedJourneyStaged = journey.N_Trips == 1 && !journey.Trips.empty()
					&& journey.Trips.front().Dep_Station_Platform_ID == "platform.1"
					&& journey.Trips.front().Arr_Station_Platform_ID == "platform.2";
		}
	}
	// Native passenger staging follows the repeated-stop ordered pair.
	QVERIFY(!hasErrors(repeatedInfrastructure));
	QVERIFY(!hasErrors(repeatedOperations));
	QVERIFY(resolveScenePassengerLegStops(repeatedPassengerStops.services[0], repeatedJourney.legs[0], repeatedPair));
	QCOMPARE(repeatedPair.originIndex, std::size_t(1));
	QCOMPARE(repeatedPair.destinationIndex, std::size_t(2));
	QCOMPARE_EQ(defaultRun().trains[0].Stations[0].X, 0.0);
	QCOMPARE_EQ(defaultRun().trains[0].Stations[2].X, 2.0);
	QVERIFY(repeatedJourneyStaged);

	// The rejected build that follows keeps the run of the repeated stops and is staged on their infrastructure.
	SceneModel invalidUnselectedPassenger = completeScene();
	invalidUnselectedPassenger.passengers[0].journeys[0].legs[0].serviceId = "service.missing";
	invalidUnselectedPassenger.passengers[0].journeys[0].legs[0].occurrence = 1;
	const int previousRegions = defaultRun().numTrains;
	const std::string previousTrainDescription = defaultRun().trains[0].trainDescription;
	const std::string previousOperationsName = initial_variables.name;
	const std::size_t previousPassengerCount = defaultRun().passengers.size();
	const auto invalidUnselectedPassengerDiagnostics = buildOperationsFromScene(defaultRun(),
		invalidUnselectedPassenger, "scenario.selected", onlySecond);
	// Invalid unselected passenger legs are rejected before native state publication.
	QVERIFY(hasErrors(invalidUnselectedPassengerDiagnostics));
	QVERIFY(hasCode(invalidUnselectedPassengerDiagnostics, "scene.native.passenger.service"));
	QCOMPARE(defaultRun().numTrains, previousRegions);
	QCOMPARE(defaultRun().trains[0].trainDescription, previousTrainDescription);
	QCOMPARE(initial_variables.name, previousOperationsName);
	QCOMPARE(defaultRun().passengers.size(), previousPassengerCount);
}

void TestOperationsBuilder::sparseSelectionExpandsSelectedOccurrence() {
	SceneModel sparsePattern = completeScene();
	sparsePattern.services[0].hasRepeatCount = true;
	sparsePattern.services[0].repeatCount = 1000000000;
	const SceneRunSelection lateOccurrence{{"service.native", 999999999}};
	const auto sparseInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), sparsePattern);
	const auto sparseOperations = buildOperationsFromScene(defaultRun(),
		sparsePattern, "scenario.selected", lateOccurrence);
	// A sparse selection does not expand every occurrence in a large pattern.
	QVERIFY(!hasErrors(sparseInfrastructure));
	QVERIFY(!hasErrors(sparseOperations));
	QCOMPARE(defaultRun().numTrains, 1);
	QCOMPARE(defaultRun().trains[0].trainDescription, "service.native-999999999");
	const SceneRunSelection invalidSelections{{"service.native", 1000000001}, {"service.missing", 1}};
	const auto invalidSelectionOperations = buildOperationsFromScene(defaultRun(),
		sparsePattern, "scenario.selected", invalidSelections);
	// Invalid sparse selections retain native selection diagnostics.
	QVERIFY(hasCode(invalidSelectionOperations, "scene.native.selection.occurrence"));
	QVERIFY(hasCode(invalidSelectionOperations, "scene.native.selection.service"));
}

void TestOperationsBuilder::outOfPatternEntranceDelayIsRejected() {
	SceneModel outOfPattern = completeScene();
	outOfPattern.services[0].hasRepeatCount = true;
	outOfPattern.services[0].repeatCount = 1;
	const auto outOfPatternInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), outOfPattern);
	const auto outOfPatternOperations = buildOperationsFromScene(defaultRun(), outOfPattern, "scenario.selected");
	const SceneRunSelection firstOccurrence{{"service.native", 1}};
	const auto excludedOutOfPatternOperations = buildOperationsFromScene(defaultRun(),
		outOfPattern, "scenario.selected", firstOccurrence);
	// Out-of-pattern entrance delays are rejected for all and selected runs.
	QVERIFY(!hasErrors(outOfPatternInfrastructure));
	QVERIFY(hasCode(outOfPatternOperations, "scene.native.entrance.occurrence"));
	QVERIFY(hasCode(excludedOutOfPatternOperations, "scene.native.entrance.occurrence"));
}

// Entrance delays of the selected scenario that native staging rejects, in a run of all trains and in a run of the
// first occurrence.
struct InvalidEntranceDelay {
	const char* message;
	const char* code;
	void (*change)(SceneModel&);
};
static const InvalidEntranceDelay kInvalidEntranceDelays[] = {
	{"native staging rejects a non-finite entrance delay", "scene.native.entrance.value",
		[](SceneModel& scene) { scene.scenarios[1].entranceDelays[0].delaySeconds = std::numeric_limits<double>::quiet_NaN(); }},
	{"native staging rejects an entrance-delay station outside the service stops", "scene.native.entrance.station",
		[](SceneModel& scene) {
			scene.stations.push_back({"station.other", "Other", true, 3.0, {}});
			scene.scenarios[1].entranceDelays[0].stationId = "station.other";
		}},
	{"native staging rejects an entrance-delay stop without a planned departure", "scene.native.entrance.timetable",
		[](SceneModel& scene) { scene.scenarios[1].entranceDelays[0].stationId = "station.2"; }},
	{"native staging rejects conflicting delays for one service occurrence", "scene.native.entrance.conflict",
		[](SceneModel& scene) {
			scene.scenarios[1].entranceDelays.push_back(
				{"service.native", 2, "station.0", 10.0});
		}},
};

void TestOperationsBuilder::rejectsInvalidEntranceDelay_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(std::size(kInvalidEntranceDelays)); ++index)
		QTest::newRow(kInvalidEntranceDelays[index].message) << index;
}

void TestOperationsBuilder::rejectsInvalidEntranceDelay() {
	QFETCH(int, index);
	const InvalidEntranceDelay& test = kInvalidEntranceDelays[index];
	SceneModel invalid = completeScene();
	test.change(invalid);
	const SceneRunSelection firstOccurrence{{"service.native", 1}};
	const auto infrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), invalid);
	const auto operations = buildOperationsFromScene(defaultRun(), invalid, "scenario.selected");
	const auto selectedOperations = buildOperationsFromScene(defaultRun(),
		invalid, "scenario.selected", firstOccurrence);
	QVERIFY(!hasErrors(infrastructure));
	QVERIFY(hasCode(operations, test.code));
	QVERIFY(hasCode(selectedOperations, test.code));
}

void TestOperationsBuilder::sortsNonFiniteEventTimesLast() {
	TrainEvent finiteLate;
	finiteLate.Time = 2.0;
	TrainEvent finiteEarly;
	finiteEarly.Time = 1.0;
	TrainEvent nanFirst;
	nanFirst.Time = std::numeric_limits<double>::quiet_NaN();
	nanFirst.trainDescription = "nan-first";
	TrainEvent nanLast;
	nanLast.Time = std::numeric_limits<double>::quiet_NaN();
	nanLast.trainDescription = "nan-last";
	std::list<TrainEvent> unorderedEvents = {nanFirst, finiteLate, finiteEarly, nanLast};
	orderListOfTrainEvents(unorderedEvents);
	const auto eventIt = unorderedEvents.begin();
	// Train event sorting terminates and places non-finite times last.
	QCOMPARE(unorderedEvents.size(), std::size_t(4));
	QCOMPARE_EQ(eventIt->Time, 1.0);
	QCOMPARE_EQ(std::next(eventIt)->Time, 2.0);
	QVERIFY(std::isnan(std::next(eventIt, 2)->Time));
	QVERIFY(std::isnan(std::next(eventIt, 3)->Time));
	QCOMPARE(std::next(eventIt, 2)->trainDescription, "nan-first");
	QCOMPARE(std::next(eventIt, 3)->trainDescription, "nan-last");
}

void TestOperationsBuilder::invalidScenarioKeepsRuntimeState() {
	// The runtime state of the complete fixture, which the invalid build keeps.
	const SceneModel scene = throughScene();
	QVERIFY2(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)),
		"M2 infrastructure builder accepts the complete fixture");
	QVERIFY2(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.selected")),
		"M3 operations builder accepts the complete fixture");
	const std::string previousDescription = defaultRun().trains[0].trainDescription;
	const std::size_t previousIncidentCount = defaultRun().incidents.size();
	const std::string previousName = initial_variables.name;
	const auto invalidDiagnostics = buildOperationsFromScene(defaultRun(), scene, "scenario.missing");
	QVERIFY2(hasErrors(invalidDiagnostics), "an invalid selected scenario is rejected");
	// Invalid operations build preserves prior runtime state.
	QCOMPARE(defaultRun().trains[0].trainDescription, previousDescription);
	QCOMPARE(defaultRun().incidents.size(), previousIncidentCount);
	QCOMPARE(initial_variables.name, previousName);
}

void TestOperationsBuilder::reversedRouteResolvesStopNodes() {
	SceneModel reversed = completeScene();
	reversed.routes[0].blocks = {"block.2", "block.1", "block.0"};
	std::reverse(reversed.services[0].stops.begin(), reversed.services[0].stops.end());
	reversed.passengers.clear();
	const auto reversedInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), reversed);
	const auto reversedOperations = buildOperationsFromScene(defaultRun(), reversed, "scenario.selected");
	// Reversed routes resolve stop nodes without legacy node-list storage.
	QVERIFY(!hasErrors(reversedInfrastructure));
	QVERIFY(!hasErrors(reversedOperations));
}

void TestOperationsBuilder::resolvesPlatformsInRouteOrder() {
	SceneModel ordered = completeScene();
	ordered.passengers.clear();
	ordered.services[0].stops[1].platformId.clear();
	buildInfrastructureAndSignallingFromScene(defaultRun(), ordered);
	// A unique reachable platform resolves without an explicit selection.
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), ordered, "scenario.base")));
	QCOMPARE(defaultRun().trains[0].Stations[1].stationPlatformId, "platform.1");
	ordered.stations[1].platforms.push_back({"platform.other", {"node.3"}});
	buildInfrastructureAndSignallingFromScene(defaultRun(), ordered);
	QVERIFY2(hasCode(buildOperationsFromScene(defaultRun(), ordered, "scenario.base"),
				 "scene.native.ref.platform.ambiguous"),
		"multiple reachable platforms require an explicit choice");
	ordered.services[0].stops[1].platformId = "platform.other";
	QVERIFY2(hasCode(buildOperationsFromScene(defaultRun(), ordered, "scenario.base"), "scene.native.ref.stop.order"),
		"an explicit late platform cannot be followed by an earlier station");
}

// The number that the walking time of a transfer starts from: a stopped train has the number of its stop, and of its last stop at a
// station that it calls at twice.
void TestOperationsBuilder::stopsKeepPlatformNumbers() {
	SceneModel scene = completeScene();
	scene.passengers.clear();
	scene.stations[0].platforms[0].nodeIds = {"node.3"};
	scene.stations[1].platforms[0].id = "Platform_4";
	scene.stations[2].platforms = {{"Platform_3", {"node.0"}}, {"Platform_5", {"node.2"}}};
	scene.services[0].stops = {
		{"station.2", "Platform_3", true, true, 100.0, 110.0, 0.0},
		{"station.1", "Platform_4", true, true, 120.0, 130.0, 0.0},
		{"station.2", "Platform_5", true, true, 140.0, 150.0, 0.0}};
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	Train train = defaultRun().trains[0];
	QCOMPARE(train.stationPlatformNumber[0], 3);
	QCOMPARE(train.stationPlatformNumber[1], 4);
	QCOMPARE(train.stationPlatformNumber[2], 5);

	Arc arrival;
	arrival.endNode = train.Stations[1];
	train.serviceStopStep(1, arrival, 0, false);
	QCOMPARE(train.currentServiceStopPlatformNumber, 4);
	arrival.endNode = train.Stations[0];
	train.serviceStopStep(1, arrival, 0, false);
	QCOMPARE(train.currentServiceStopPlatformNumber, 5);
}

// A service that calls at a station twice halts once per call: each call has its own arrival, dwell, and departure.
void TestOperationsBuilder::repeatedStationHasHaltPerCall() {
	SceneModel scene = completeScene();
	scene.passengers.clear();
	scene.stations[0].platforms[0].nodeIds = {"node.3"};
	scene.stations[1].platforms[0].id = "Platform_4";
	scene.stations[2].platforms = {{"Platform_3", {"node.0"}}, {"Platform_5", {"node.2"}}};
	scene.services[0].stops = {
		{"station.2", "Platform_3", true, true, 100.0, 110.0, 0.0},
		{"station.1", "Platform_4", true, true, 120.0, 130.0, 0.0},
		{"station.2", "Platform_5", true, true, 140.0, 150.0, 0.0}};
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	Train train = defaultRun().trains[0];
	for (int s = 0; s < 3; ++s) {
		train.Stations[s].StopTime = 3;
		train.Stations[s].StepStopped = 0;
		train.ScheduledDepartures[s] = 8 + 4 * s;
		train.StationArrivals[s] = train.StationDepartures[s] = -1;
	}
	// Call s is stood at from time first[s] on, and left at time left[s].
	const int first[3] = {1, 10, 14};
	const int left[3] = {9, 13, 17};
	const int stops[3] = {0, 1, 2};
	int time = 1;
	for (int call = 0; call < 3; ++call) {
		Arc arrival;
		arrival.endNode = train.Stations[stops[call]];
		for (; time <= left[call]; ++time)
			train.serviceStopStep(time, arrival, 0, false);
		QVERIFY2(!train.StoppedForServiceStop, "the train has left");
		QCOMPARE_EQ(train.StationStandStarts[call], first[call] * timestep);
		QCOMPARE_EQ(train.StationDepartures[call], left[call] * timestep);
		QCOMPARE(train.Stations[call].StepStopped, left[call] - first[call] + 1);
	}
	QCOMPARE(train.StationArrivals[0], first[0] * timestep);
	QCOMPARE(train.StationArrivals[2], first[2] * timestep);
}

void TestOperationsBuilder::routeExternalRowsKeepPlannedTimes() {
	SceneModel routeExternal = completeScene();
	routeExternal.routes[0].blocks = {"block.0", "block.1"};
	routeExternal.stations.push_back(
		{"station.3", "Three", true, 3.0, {{"platform.3", {"node.3"}}}});
	routeExternal.services[0].stops.push_back(
		{"station.3", {}, true, true, -120.0, -60.0, 2.0});
	routeExternal.passengers.clear();
	const auto routeExternalInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), routeExternal);
	const auto routeExternalOperations = buildOperationsFromScene(defaultRun(), routeExternal, "scenario.base");
	// Pre-entry and post-exit timetable rows remain valid without an invented platform.
	QVERIFY(!hasErrors(routeExternalInfrastructure));
	QVERIFY(!hasErrors(routeExternalOperations));
	// Route-external timetable rows preserve negative relative planned times.
	QCOMPARE(defaultRun().trains[0].numStations, 4);
	QCOMPARE(defaultRun().trains[0].Stations[3].stationPlatformId, "");
	QCOMPARE_EQ(defaultRun().trains[0].ScheduledArrivals[3], -120.0);
	QCOMPARE_EQ(defaultRun().trains[0].ScheduledDepartures[3], -60.0);
}

void TestOperationsBuilder::shortHorizonOmitsLateJourneys() {
	SceneModel shortHorizon = completeScene();
	shortHorizon.settings.durationSeconds = 20.0;
	const auto shortInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), shortHorizon);
	const auto shortOperations = buildOperationsFromScene(defaultRun(), shortHorizon, "scenario.base");
	// Passenger journeys beyond a shortened run horizon are omitted whole.
	QVERIFY(!hasErrors(shortInfrastructure));
	QVERIFY(!hasErrors(shortOperations));
	QCOMPARE(defaultRun().numTrains, 1);
	QCOMPARE(defaultRun().passengers.size(), std::size_t(1));
	QCOMPARE(defaultRun().passengers.front().Journeys.size(), std::size_t(1));
	QCOMPARE(defaultRun().passengers.front().Journeys.front().ID, "journey.unrouted");
	QCOMPARE(defaultRun().passengers.front().Journeys.front().N_Trips, 0);
}

void TestOperationsBuilder::durationOverrideSizesRuntimeVectors() {
	const auto clearOverride = qScopeGuard([] { initial_variables.durationOverride = false; });
	initial_variables.times = 120.0;
	initial_variables.durationOverride = true;
	SceneModel extendedHorizon = completeScene();
	const auto extendedInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), extendedHorizon);
	const auto extendedOperations = buildOperationsFromScene(defaultRun(), extendedHorizon, "scenario.selected");
	// Duration override sizes repeated services and runtime vectors to the effective horizon.
	QVERIFY(!hasErrors(extendedInfrastructure));
	QVERIFY(!hasErrors(extendedOperations));
	QCOMPARE_EQ(initial_variables.times, 120.0);
	QCOMPARE(defaultRun().numTrains, 4);
	QCOMPARE(defaultRun().trains[0].instant_train_speed.size(), std::size_t(120));
}

// A duration of -h that is not valid is reported as the value of -h, not as the duration of the scene.
void TestOperationsBuilder::durationOverrideIsCheckedAsOption() {
	const auto clearOverride = qScopeGuard([] { initial_variables.durationOverride = false; });
	initial_variables.times = 0.0;
	initial_variables.durationOverride = true;
	const SceneModel scene = completeScene();
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	const std::vector<SceneDiagnostic> diagnostics = buildOperationsFromScene(defaultRun(), scene, "scenario.selected");
	const auto duration = std::find_if(diagnostics.begin(), diagnostics.end(),
		[](const SceneDiagnostic& diagnostic) { return diagnostic.code == "scene.native.time.duration"; });
	if (duration == diagnostics.end())
		QFAIL("a duration of 0 s from -h is not reported");
	QCOMPARE(duration->path, std::string());
	QVERIFY2(duration->message.find("-h") != std::string::npos, duration->message.c_str());
	for (const SceneDiagnostic& diagnostic : diagnostics)
		QVERIFY2(diagnostic.path != "settings.duration_seconds", diagnostic.message.c_str());
}

// The complete fixture with one train of strong stock that enters at 0 s and runs through without a stop, in a run of
// 600 s.
static SceneModel trajectoryPerformanceScene(double performancePercent) {
	SceneModel trajectoryPerformance = completeScene();
	trajectoryPerformance.settings.durationSeconds = 600.0;
	trajectoryPerformance.services[0].hasEntryTime = true;
	trajectoryPerformance.services[0].entryTimeSeconds = 0.0;
	trajectoryPerformance.services[0].hasRepeatCount = true;
	trajectoryPerformance.services[0].repeatCount = 1;
	trajectoryPerformance.services[0].through = false;
	trajectoryPerformance.services[0].stops.clear();
	trajectoryPerformance.passengers.clear();
	for (SceneTrainUnit& trainUnit : trajectoryPerformance.trainUnits)
		for (auto& band : trainUnit.tractionCurve)
			band[2] = 10000.0;
	trajectoryPerformance.services[0].performancePercent = performancePercent;
	return trajectoryPerformance;
}

// The bytes that the samples of a train take for each step: five double and a 32-bit section index.
constexpr std::size_t kSampleBytesPerStep = 5 * sizeof(double) + sizeof(std::int32_t);
// The bytes for each step of a train of a run that exports detailed trajectories, which also keeps BX.
constexpr std::size_t kDetailedSampleBytesPerStep = kSampleBytesPerStep + sizeof(double);
// The most memory that the samples of the trains of one run may take.
constexpr std::size_t kSampleLimitBytes = std::size_t{4} << 30;
// No allocation of the builds below is this large, except those of the samples of a long run.
constexpr std::size_t kSampleAllocationBytes = std::size_t{64} << 20;

// The build of the operations of scene while every allocation of kSampleAllocationBytes or more fails. False when
// std::bad_alloc left the build.
static bool buildWithoutLargeAllocations(const SceneModel& scene, std::vector<SceneDiagnostic>& diagnostics) {
	const LargeAllocations refused(kSampleAllocationBytes, true);
	try {
		diagnostics = buildOperationsFromScene(defaultRun(), scene, "scenario.base");
	} catch (const std::bad_alloc&) {
		return false;
	}
	return true;
}

static const SceneDiagnostic* diagnosticWithCode(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code) {
	const auto found = std::find_if(diagnostics.begin(), diagnostics.end(),
		[&code](const SceneDiagnostic& diagnostic) { return diagnostic.code == code; });
	return found == diagnostics.end() ? nullptr : &*found;
}

// The bytes that the sample vectors of a train allocate for `steps` steps, with BX when detailed. Each sample vector takes
// at least 4 bytes for each step; smaller allocations are not samples.
static std::size_t sampleBytesFor(int steps, bool detailed) {
	Train train;
	const LargeAllocations samples(static_cast<std::size_t>(steps), false);
	train.setTrainVectorSizesFromInput(steps, detailed);
	return LargeAllocations::counted();
}

// The samples of a train take kSampleBytesPerStep bytes for each step, and kDetailedSampleBytesPerStep in a run that exports
// detailed trajectories, which the memory estimate of the builder counts. The difference of two sizes leaves out the bytes
// that the standard library adds to each block (MSVC adds a few to every block of 4096 bytes or more).
void TestOperationsBuilder::trainSamplesTakeTheirBytesPerStep() {
	QCOMPARE(sampleBytesFor(8192, false) - sampleBytesFor(4096, false), kSampleBytesPerStep * 4096);
	QCOMPARE(sampleBytesFor(8192, true) - sampleBytesFor(4096, true), kDetailedSampleBytesPerStep * 4096);
}

// A run whose samples would take more than 4 GiB is refused before its trains are built, with the estimate, the number of
// trains and the duration in the message. With the duration of -h the message names -h and not the field of the scene. A
// run that exports detailed trajectories counts BX too.
void TestOperationsBuilder::runOverSampleLimitIsRefused() {
	const auto restore = qScopeGuard([] {
		initial_variables.durationOverride = false;
		initial_variables.exportDetailedTrajectories = false;
	});
	const std::size_t steps = kSampleLimitBytes / kSampleBytesPerStep + 1;
	SceneModel scene = trajectoryPerformanceScene(100.0);
	scene.settings.durationSeconds = static_cast<double>(steps);
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	std::vector<SceneDiagnostic> diagnostics;
	QVERIFY2(buildWithoutLargeAllocations(scene, diagnostics), "the build allocated the samples");
	const SceneDiagnostic* refusal = diagnosticWithCode(diagnostics, "scene.native.memory.limit");
	if (refusal == nullptr)
		QFAIL("a run over the limit is not refused");
	QVERIFY(refusal->severity == SceneSeverity::Error);
	QCOMPARE(refusal->path, std::string("settings.duration_seconds"));
	const std::string expected = " GiB of memory for 1 train over " + std::to_string(steps)
		+ " s, more than the limit of 4 GiB. Shorten the duration or run fewer trains.";
	QVERIFY2(refusal->message.rfind("The run needs about ", 0) == 0, refusal->message.c_str());
	QVERIFY2(refusal->message.find(expected) != std::string::npos, refusal->message.c_str());

	initial_variables.times = static_cast<double>(steps);
	initial_variables.durationOverride = true;
	QVERIFY2(buildWithoutLargeAllocations(scene, diagnostics), "the build with -h allocated the samples");
	refusal = diagnosticWithCode(diagnostics, "scene.native.memory.limit");
	if (refusal == nullptr)
		QFAIL("a run over the limit of -h is not refused");
	QCOMPARE(refusal->path, std::string());
	QVERIFY2(refusal->message.find("for 1 train over the " + std::to_string(steps) + " s of -h,") != std::string::npos,
		refusal->message.c_str());

	// With BX the run is refused at fewer steps.
	initial_variables.durationOverride = false;
	initial_variables.exportDetailedTrajectories = true;
	const std::size_t detailedSteps = kSampleLimitBytes / kDetailedSampleBytesPerStep + 1;
	scene.settings.durationSeconds = static_cast<double>(detailedSteps);
	QVERIFY2(buildWithoutLargeAllocations(scene, diagnostics), "the detailed build allocated the samples");
	QVERIFY2(diagnosticWithCode(diagnostics, "scene.native.memory.limit") != nullptr, "a detailed run over the limit is not refused");
}

// A run whose samples take 4 GiB or a little less is not refused by the estimate: its build goes on to allocate them, which
// fails here.
void TestOperationsBuilder::runAtSampleLimitIsNotRefused() {
	// The most whole steps whose samples fit in the limit.
	const std::size_t steps = kSampleLimitBytes / kSampleBytesPerStep;
	SceneModel scene = trajectoryPerformanceScene(100.0);
	scene.settings.durationSeconds = static_cast<double>(steps);
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	std::vector<SceneDiagnostic> diagnostics;
	QVERIFY2(buildWithoutLargeAllocations(scene, diagnostics), "std::bad_alloc left the build");
	QVERIFY(diagnosticWithCode(diagnostics, "scene.native.memory.limit") == nullptr);
	QVERIFY(diagnosticWithCode(diagnostics, "scene.native.memory.free") != nullptr);

	// A run that exports detailed trajectories keeps BX too: fewer steps fit, and the most that fit are not refused either.
	const auto clearDetail = qScopeGuard([] { initial_variables.exportDetailedTrajectories = false; });
	initial_variables.exportDetailedTrajectories = true;
	const std::size_t detailedSteps = kSampleLimitBytes / kDetailedSampleBytesPerStep;
	scene.settings.durationSeconds = static_cast<double>(detailedSteps);
	QVERIFY2(buildWithoutLargeAllocations(scene, diagnostics), "std::bad_alloc left the detailed build");
	QVERIFY(diagnosticWithCode(diagnostics, "scene.native.memory.limit") == nullptr);
	QVERIFY(diagnosticWithCode(diagnostics, "scene.native.memory.free") != nullptr);
}

// Samples that do not fit in the memory that is free give an error that names the number of trains and the duration, and
// the trains of the run and initial_variables stay those of the build before.
void TestOperationsBuilder::failedSampleAllocationIsReported() {
	const auto clearOverride = qScopeGuard([] { initial_variables.durationOverride = false; });
	SceneModel scene = trajectoryPerformanceScene(100.0);
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")));
	QCOMPARE(defaultRun().trains[0].instant_train_speed.size(), std::size_t(600));
	// The samples of one train over 2000000 s take less than the limit, and each of them 8 MB or more.
	scene.settings.durationSeconds = 2000000.0;
	std::vector<SceneDiagnostic> diagnostics;
	{
		const LargeAllocations refused(std::size_t{1} << 20, true);
		try {
			diagnostics = buildOperationsFromScene(defaultRun(), scene, "scenario.base");
		} catch (const std::bad_alloc&) {
			QFAIL("std::bad_alloc left the build");
		}
	}
	const SceneDiagnostic* failure = diagnosticWithCode(diagnostics, "scene.native.memory.free");
	if (failure == nullptr)
		QFAIL("samples that cannot be allocated are not reported");
	QVERIFY(failure->severity == SceneSeverity::Error);
	QCOMPARE(failure->path, std::string("settings.duration_seconds"));
	QCOMPARE(failure->message, std::string("The run needs more memory than is free for 1 train over 2000000 s. Shorten the "
										   "duration, run fewer trains or close other programs."));
	QCOMPARE(defaultRun().numTrains, 1);
	QCOMPARE(defaultRun().trains[0].instant_train_speed.size(), std::size_t(600));
	QCOMPARE_EQ(initial_variables.times, 600.0);

	initial_variables.times = 2000000.0;
	initial_variables.durationOverride = true;
	{
		const LargeAllocations refused(std::size_t{1} << 20, true);
		try {
			diagnostics = buildOperationsFromScene(defaultRun(), scene, "scenario.base");
		} catch (const std::bad_alloc&) {
			QFAIL("std::bad_alloc left the build with -h");
		}
	}
	failure = diagnosticWithCode(diagnostics, "scene.native.memory.free");
	if (failure == nullptr)
		QFAIL("samples of -h that cannot be allocated are not reported");
	QCOMPARE(failure->path, std::string());
	QVERIFY2(failure->message.find("for 1 train over the 2000000 s of -h.") != std::string::npos, failure->message.c_str());
}

void TestOperationsBuilder::reducedPerformanceDelaysCompletion() {
	SceneModel trajectoryPerformance = trajectoryPerformanceScene(100.0);
	const auto trajectoryFullInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), trajectoryPerformance);
	const auto trajectoryFullOperations = buildOperationsFromScene(defaultRun(), trajectoryPerformance, "scenario.base");
	// Runs the first train through the live movement step that the dispatch loop uses.
	const auto simulateFirstTrainMovement = [&]() {
		for (int t = 0; t < initial_variables.times; t++) {
			defaultRun().trains[0].trajectoryComputationIncludingMovingBlock(t);
			defaultRun().trains[0].recordEarliestActiveTrajectoryIndex(t);
		}
	};
	int fullPerformanceEnd = -1;
	if (!hasErrors(trajectoryFullInfrastructure) && !hasErrors(trajectoryFullOperations) && defaultRun().numTrains == 1) {
		simulateFirstTrainMovement();
		fullPerformanceEnd = defaultRun().trains[0].End_Time;
	}
	trajectoryPerformance.services[0].performancePercent = 50.0;
	const auto trajectoryReducedInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), trajectoryPerformance);
	const auto trajectoryReducedOperations = buildOperationsFromScene(defaultRun(), trajectoryPerformance, "scenario.base");
	int reducedPerformanceEnd = -1;
	if (!hasErrors(trajectoryReducedInfrastructure) && !hasErrors(trajectoryReducedOperations) && defaultRun().numTrains == 1) {
		simulateFirstTrainMovement();
		reducedPerformanceEnd = defaultRun().trains[0].End_Time;
	}
	// Reduced performance delays native route completion.
	QVERIFY(fullPerformanceEnd >= 0);
	QVERIFY(reducedPerformanceEnd > fullPerformanceEnd);
}

// Builds scene, sets the speeds at the ends of the arcs from the track speed limits as the signalling does in every step,
// calls beforeRun, when given, and runs the train through the live movement step that the dispatch loop uses. False when
// the build fails or makes more or fewer than one train.
static bool runOneTrain(const SceneModel& scene, const std::function<void(SimulationRun&)>& beforeRun = nullptr) {
	if (hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene))
		|| hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")) || defaultRun().numTrains != 1)
		return false;
	for (int r = 0; r < defaultRun().infra.numRoutes; r++)
		setInfraSpeedLimits(defaultRun().infra.routes[r].sequence_of_block_sections.data(), defaultRun().infra.routes[r].N_Block_Sections);
	if (beforeRun)
		beforeRun(defaultRun());
	for (int t = 0; t < initial_variables.times; t++) {
		defaultRun().trains[0].trajectoryComputationIncludingMovingBlock(t);
		defaultRun().trains[0].recordEarliestActiveTrajectoryIndex(t);
	}
	return true;
}

// The lowest and highest of some speeds in m/s; infinity and 0 when there are none.
struct SpeedRange {
	double lowest = std::numeric_limits<double>::infinity();
	double highest = 0.0;
};

// The lowest and highest speeds (m/s) of the train of the run in the steps that end with its head from from up to to (m).
static SpeedRange speedsBetween(double from, double to) {
	const Train& train = defaultRun().trains[0];
	SpeedRange range;
	for (std::size_t t = 0; t < train.instant_train_speed.size(); ++t)
		if (train.instant_spatial_position[t] >= from && train.instant_spatial_position[t] < to) {
			range.lowest = std::min(range.lowest, train.instant_train_speed[t]);
			range.highest = std::max(range.highest, train.instant_train_speed[t]);
		}
	return range;
}

// trajectoryPerformanceScene with train units of 80 t and 40 t wagons and a tractive effort of 200 kN up to 40 m/s, so
// that the train needs some distance to brake. Its maximum speed stays 25 m/s, above the track speed limit of 20 m/s.
static SceneModel heavyTrainScene(double performancePercent) {
	SceneModel scene = trajectoryPerformanceScene(performancePercent);
	for (SceneTrainUnit& trainUnit : scene.trainUnits) {
		trainUnit.physical.mass_of_traction_unit_kg = 80000.0;
		trainUnit.physical.mass_of_a_wagon_kg = 40000.0;
		trainUnit.tractionCurve = {{{0.0, 40.0, 200000.0, 0.0, 0.0}}};
	}
	return scene;
}

// 85 % of the maximum speed of the train, 21.25 m/s, is still above the track speed limit of 20 m/s. Reduced performance
// still lowers the speed the train runs at to that share of the track speed limit.
void TestOperationsBuilder::reducedPerformanceLowersTrackSpeed() {
	QVERIFY(runOneTrain(heavyTrainScene(100.0)));
	QCOMPARE_EQ(speedsBetween(0.0, 3000.0).highest, 20.0);
	QVERIFY(runOneTrain(heavyTrainScene(85.0)));
	QCOMPARE_EQ(speedsBetween(0.0, 3000.0).highest, 17.0);
}

// Before the last arc, whose track speed limit is 10 m/s, a train at 85 % slows down from 17 m/s to 8.5 m/s before it
// reaches the arc, not after, and then runs the whole arc at 8.5 m/s.
void TestOperationsBuilder::reducedPerformanceBrakesBeforeLowerTrackSpeed() {
	SceneModel scene = heavyTrainScene(85.0);
	scene.arcs[2].speedLimitMs = 10.0;
	QVERIFY(runOneTrain(scene));
	QCOMPARE_EQ(speedsBetween(1000.0, 2000.0).highest, 17.0);
	const SpeedRange lastArc = speedsBetween(2000.0, 3000.0);
	QCOMPARE_EQ(lastArc.lowest, 8.5);
	QCOMPARE_EQ(lastArc.highest, 8.5);
}

// A signal speed limit applies unscaled: under a signal speed limit of 10 m/s on the second arc a train at 85 % runs at
// 10 m/s there, not at 8.5 m/s. The speed at the end of the first arc is the lower of the track and signal speed limits of
// the second, as an aspect sets it.
void TestOperationsBuilder::reducedPerformanceKeepsSignalSpeed() {
	QVERIFY(runOneTrain(heavyTrainScene(85.0), [](SimulationRun& run) {
		Section* sections = run.infra.routes[0].sequence_of_block_sections.data();
		sections[1].arcs_in_signalling_block_section[0].signalSpeedLimit = 10.0;
		sections[0].arcs_in_signalling_block_section[sections[0].total_arcs - 1].speedInBraking = 10.0;
	}));
	QCOMPARE_EQ(speedsBetween(1000.0, 2000.0).highest, 10.0);
}

void TestOperationsBuilder::serviceWithoutEntryTimeStartsAtFirstStop() {
	SceneModel scene = trajectoryPerformanceScene(100.0);
	SceneService& service = scene.services[0];
	service.hasEntryTime = false;
	service.repeatCount = 2;
	service.stops = {{"station.2", "platform.2", false, true, -1.0, 60.0, 20.0}};
	const auto build = [&scene] {
		return !hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene))
			&& !hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base"));
	};
	// The train stands at its first stop from its dwell before the planned departure. A later occurrence shifts by the headway.
	QVERIFY(build());
	QCOMPARE(defaultRun().trains[0].Start_Node_X * 1000, 2000.0 - kStopHoldbackM);
	QCOMPARE(defaultRun().trains[0].entrySection, 1);
	QCOMPARE_EQ(defaultRun().trains[0].departure_time, 40.0);
	QCOMPARE_EQ(defaultRun().trains[0].scheduled_departure_time, 60.0);
	QCOMPARE_EQ(defaultRun().trains[1].departure_time, 70.0);
	// A planned arrival before that moment is when the train stands there.
	service.stops[0].hasPlannedArrival = true;
	service.stops[0].plannedArrivalSeconds = 30.0;
	QVERIFY(build());
	QCOMPARE_EQ(defaultRun().trains[0].departure_time, 30.0);
	// The train is not placed before the start of the run.
	service.stops[0].hasPlannedArrival = false;
	service.stops[0].dwellSeconds = 100.0;
	QVERIFY(build());
	QCOMPARE_EQ(defaultRun().trains[0].departure_time, 0.0);
	// With an entry time, or with its first stop at the start of the route, the train enters at the start of the route.
	service.hasEntryTime = true;
	service.entryTimeSeconds = 10.0;
	QVERIFY(build());
	QCOMPARE_EQ(defaultRun().trains[0].Start_Node_X, 0.0);
	QCOMPARE(defaultRun().trains[0].entrySection, 0);
	QCOMPARE_EQ(defaultRun().trains[0].departure_time, 10.0);
	service.hasEntryTime = false;
	service.stops = {{"station.0", "platform.0", false, true, -1.0, 60.0, 20.0}};
	QVERIFY(build());
	QCOMPARE_EQ(defaultRun().trains[0].Start_Node_X, 0.0);
	QCOMPARE_EQ(defaultRun().trains[0].departure_time, 60.0);
}

// A call at a station with a minimum dwell gets the longer of the dwell of its stop and the minimum. A service that the station
// lists as an exception keeps its own dwell, and a train that passes the station has no stop there.
void TestOperationsBuilder::callGetsStationMinimumDwell() {
	const QString fixture = QDir(QStringLiteral(EGTRAIN_TEST_SOURCE_DIR)).filePath("fixtures/scenes/line");
	SceneLoadResult loaded = loadScene(fixture.toStdString());
	QVERIFY(!hasErrors(loaded.diagnostics));
	SceneModel& scene = loaded.scene;
	QCOMPARE(scene.stations[1].id, std::string("B"));
	scene.stations[1].hasMinimumDwell = true;
	scene.stations[1].minimumDwellSeconds = 300;
	scene.stations[1].minimumDwellReason = "crew change";
	scene.stations[1].minimumDwellExceptServices = {"F1"};
	scene.stations[2].hasMinimumDwell = true;
	scene.stations[2].minimumDwellSeconds = 50;
	SceneService passing = scene.services[0];
	passing.id = passing.operatingCode = "P1";
	passing.stops.erase(passing.stops.begin() + 1);
	scene.services.push_back(passing);
	const SceneRunSelection selection{{"T1", 1}, {"F1", 1}, {"L1", 1}, {"P1", 1}};
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "baseline", selection)));
	const auto train = [](const char* description) -> const Train& {
		return *std::find_if(defaultRun().trains.begin(), defaultRun().trains.end(),
			[description](const Train& candidate) { return candidate.trainDescription == description; });
	};
	const Train& called = train("T1-1");
	// T1 stops at A with no minimum, at B for 300 s instead of 60 s and at C for 50 s instead of 0 s.
	QCOMPARE_EQ(called.Stations[0].dwellTime, 0.0);
	QCOMPARE_EQ(called.Stations[1].dwellTime, 300.0);
	QCOMPARE_EQ(called.Stations[1].StopTime, 300.0 / timestep);
	QCOMPARE_EQ(called.Stations[2].dwellTime, 50.0);
	// F1 is an exception at B, and the 100 s of L1 at C are longer than the minimum there.
	QCOMPARE_EQ(train("F1-1").Stations[1].dwellTime, 60.0);
	QCOMPARE_EQ(train("L1-1").Stations[2].dwellTime, 100.0);
	// P1 passes B: it stops at A and C only.
	const Train& passed = train("P1-1");
	QCOMPARE(passed.numStations, 2);
	QCOMPARE(passed.Stations[0].stationName, std::string("A"));
	QCOMPARE(passed.Stations[1].stationName, std::string("C"));
	QCOMPARE_EQ(passed.Stations[1].dwellTime, 50.0);

	// The timetable of the run notes the calls that the minimum dwell of their station made longer, and only those.
	const CompletedRunData captured = captureCompletedRun(defaultRun(), &scene, 0, RunProvenance());
	std::map<std::pair<std::string, int>, std::string> notes;
	for (const TimetableResultRow& row : captured.timetable)
		notes[{row.trainId, row.journeyIndex}] = row.dwellNote;
	QCOMPARE(notes.size(), std::size_t(11));
	const auto note = [&notes](const char* trainId, int journeyIndex) { return notes[std::make_pair(std::string(trainId), journeyIndex)]; };
	QCOMPARE(note("T1-1", 1), std::string());
	QCOMPARE(note("T1-1", 2), std::string("Minimum dwell 300 s (crew change)"));
	QCOMPARE(note("T1-1", 3), std::string("Minimum dwell 50 s"));
	QCOMPARE(note("F1-1", 2), std::string());
	QCOMPARE(note("L1-1", 3), std::string());
	QCOMPARE(note("P1-1", 2), std::string("Minimum dwell 50 s"));
}

void TestOperationsBuilder::zeroStopThroughServiceStaysSafe() {
	const SceneModel trajectoryPerformance = trajectoryPerformanceScene(50.0);
	const auto safetyInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), trajectoryPerformance);
	const auto safetyOperations = buildOperationsFromScene(defaultRun(), trajectoryPerformance, "scenario.base");
	// Runtime safety fixture builds one zero-stop through service.
	QVERIFY(!hasErrors(safetyInfrastructure));
	QVERIFY(!hasErrors(safetyOperations));
	QCOMPARE(defaultRun().numTrains, 1);
	Train& through = defaultRun().trains[0];
	through.departure_time = 0.0;
	through.checkTrainArrDep(0);
	Stations finalProbe;
	finalProbe.stationName = "Final_Station";
	finalProbe.totalArrivalDelay = finalProbe.Max_TotalDelay = finalProbe.Max_Cons_Delay = 42.0;
	calculateDelayStatsAtStation(defaultRun(), finalProbe);
	// Zero-stop through service has unavailable final-station statistics.
	QCOMPARE(through.numStations, 0);
	QCOMPARE(finalProbe.N_Stopped_Trains, 0);
	QCOMPARE_EQ(finalProbe.Av_Arrival_Delay, -1.0);
	QCOMPARE_EQ(finalProbe.Std_Arrival_Delay, -1.0);
	QCOMPARE_EQ(finalProbe.totalArrivalDelay, 0.0);
	QCOMPARE_EQ(finalProbe.Max_TotalDelay, -1.0);
	QCOMPARE_EQ(finalProbe.Max_Cons_Delay, -1.0);
	finalProbe.totalArrivalDelay = finalProbe.Max_TotalDelay = finalProbe.Max_Cons_Delay = 42.0;
	calculatePosAndNegDelayStatsAtStation(defaultRun(), finalProbe);
	QCOMPARE(finalProbe.N_Stopped_Trains, 0);
	QCOMPARE_EQ(finalProbe.Av_Arrival_Delay, -1.0);
	QCOMPARE_EQ(finalProbe.Std_Arrival_Delay, -1.0);
	QCOMPARE_EQ(finalProbe.totalArrivalDelay, 0.0);
	QCOMPARE_EQ(finalProbe.Max_TotalDelay, -1.0);
	QCOMPARE_EQ(finalProbe.Max_Cons_Delay, -1.0);

	through.trajectoryComputationIncludingMovingBlock(0);
	// Time zero initializes the live trajectory without entering or advancing.
	QVERIFY(!through.CanEnter);
	QCOMPARE_EQ(through.instant_train_speed[0], 0.0);
	QCOMPARE_EQ(through.instant_spatial_position[0], through.Start_Node_X * 1000);

	Route& route = defaultRun().infra.routes[through.indexOfRoute];
	defaultRun().signallingDelay = 0.0;
	through.CanEnter = true;
	through.OutOfSimulation = false;
	const int nextHead = route.N_Block_Sections - 2;
	const Section& nextSection = route.sequence_of_block_sections[nextHead];
	through.instant_spatial_position[1] =
		(nextSection.start_node.X + nextSection.end_node.X) * 500.0;
	defaultRun().infra.stationBoundaries.clear();
	defaultRun().infra.stationBoundaries.emplace_back(&route.sequence_of_block_sections[nextHead + 1],
		route.reversed_direction, nullptr);
	defaultRun().blocksOccupied.clear();
	defaultRun().blocksConnected.clear();
	protectStationAreas(defaultRun(), 1);
	QVERIFY2(std::find(defaultRun().blocksConnected.begin(), defaultRun().blocksConnected.end(),
				 route.sequence_of_block_sections[nextHead + 1].ID)
			!= defaultRun().blocksConnected.end(),
		"zero-stop train keeps station-boundary route protection without stop indexing");

	// One section stored past N_Block_Sections: the lookahead must not read it.
	route.sequence_of_block_sections.emplace_back();
	{
		Section& outOfRoute = route.sequence_of_block_sections[route.N_Block_Sections];
		outOfRoute.ID = "out.of.route";
		const Section& tail = route.sequence_of_block_sections[route.N_Block_Sections - 1];
		through.instant_spatial_position[1] = (tail.start_node.X + tail.end_node.X) * 500.0;
		defaultRun().infra.stationBoundaries.clear();
		defaultRun().infra.stationBoundaries.emplace_back(&outOfRoute, route.reversed_direction, nullptr);
		defaultRun().blocksOccupied.clear();
		defaultRun().blocksConnected.clear();
		protectStationAreas(defaultRun(), 1);
		QVERIFY2(std::find(defaultRun().blocksConnected.begin(), defaultRun().blocksConnected.end(), outOfRoute.ID)
				== defaultRun().blocksConnected.end(),
			"station lookahead ignores sections beyond the actual route tail");
		defaultRun().infra.stationBoundaries.clear();
	}
	route.sequence_of_block_sections.pop_back();

	// The train ends at Asd and so does a train that has left. Nothing ahead is occupied, so the entrance stays free.
	Regional terminating;
	terminating.ID = through.ID + 1;
	terminating.type = through.type;
	terminating.OutOfSimulation = true;
	terminating.Stations.resize(1);
	terminating.Stations[0].stationName = "Asd";
	terminating.numStations = 1;
	const std::vector<Node> savedStations = through.Stations;
	through.Stations = terminating.Stations;
	through.numStations = 1;
	const Section& beforeEntrance = route.sequence_of_block_sections[nextHead];
	through.instant_spatial_position[1] = (beforeEntrance.start_node.X + beforeEntrance.end_node.X) * 500.0;
	defaultRun().trains.push_back(terminating);
	defaultRun().numTrains = 2;
	defaultRun().infra.stationBoundaries.emplace_back(&route.sequence_of_block_sections[nextHead + 1],
		route.reversed_direction, nullptr);
	defaultRun().blocksOccupied.clear();
	defaultRun().blocksConnected.clear();
	protectStationAreas(defaultRun(), 1);
	QVERIFY2(std::find(defaultRun().blocksOccupied.begin(), defaultRun().blocksOccupied.end(),
				 route.sequence_of_block_sections[nextHead + 1].ID)
			== defaultRun().blocksOccupied.end(),
		"a train that ends at Asd where a train that has left also ended does not occupy a free station entrance");
	defaultRun().infra.stationBoundaries.clear();
	defaultRun().trains.pop_back();
	defaultRun().numTrains = 1;
	defaultRun().trains[0].Stations = savedStations;
	defaultRun().trains[0].numStations = 0;
}

void TestOperationsBuilder::stationStatisticsOfSmallPopulations() {
	SceneModel statisticsScene = completeScene();
	statisticsScene.services[0].hasRepeatCount = true;
	statisticsScene.services[0].repeatCount = 3;
	const auto statisticsInfrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), statisticsScene);
	const auto statisticsOperations = buildOperationsFromScene(defaultRun(), statisticsScene, "scenario.base");
	// Station statistics fixture builds three trains.
	QVERIFY(!hasErrors(statisticsInfrastructure));
	QVERIFY(!hasErrors(statisticsOperations));
	QCOMPARE(defaultRun().numTrains, 3);
	Stations statistics;
	statistics.stationName = "Final_Station";
	for (int trainIndex = 0; trainIndex < 3; ++trainIndex) {
		defaultRun().trains[trainIndex].numStations = 1;
		defaultRun().trains[trainIndex].StationArrivals[0] = -1;
		defaultRun().trains[trainIndex].ScheduledArrivals[0] = 0;
		defaultRun().trains[trainIndex].StationDelay[0] = -1;
		defaultRun().trains[trainIndex].StationConsecDelay[0] = -1;
	}

	defaultRun().numTrains = 0;
	calculateDelayStatsAtStation(defaultRun(), statistics);
	Compute_Input_Delays(defaultRun());
	// Empty delay populations keep the unavailable representation.
	QCOMPARE(statistics.N_Stopped_Trains, 0);
	QCOMPARE_EQ(statistics.Av_Arrival_Delay, -1.0);
	QCOMPARE_EQ(statistics.Std_Arrival_Delay, -1.0);
	QCOMPARE_EQ(statistics.totalArrivalDelay, 0.0);
	QCOMPARE_EQ(defaultRun().totalInputDelays.Av_Arrival_Delay, -1.0);
	QCOMPARE_EQ(defaultRun().entranceInputDelays.Std_Arrival_Delay, -1.0);
	QCOMPARE_EQ(defaultRun().disturbanceInput.Perc_Delayed_T, -1.0);

	defaultRun().numTrains = 1;
	defaultRun().trains[0].StationArrivals[0] = 100;
	defaultRun().trains[0].StationDelay[0] = 12;
	defaultRun().trains[0].StationConsecDelay[0] = 3;
	calculateDelayStatsAtStation(defaultRun(), statistics);
	// One positive station-delay sample has zero deviation.
	QCOMPARE_EQ(statistics.Av_Arrival_Delay, 12.0);
	QCOMPARE_EQ(statistics.Std_Arrival_Delay, 0.0);
	QCOMPARE_EQ(statistics.totalArrivalDelay, 12.0);
	QCOMPARE_EQ(statistics.Max_TotalDelay, 12.0);
	QVERIFY(std::isfinite(statistics.Perc_Delayed_T));

	defaultRun().trains[0].StationDelay[0] = -1;
	calculatePosAndNegDelayStatsAtStation(defaultRun(), statistics);
	// A one-second early arrival is not confused with the delay sentinel.
	QCOMPARE(statistics.N_Stopped_Trains, 1);
	QCOMPARE_EQ(statistics.Av_Arrival_Delay, -1.0);
	QCOMPARE_EQ(statistics.Std_Arrival_Delay, 0.0);
	QCOMPARE_EQ(statistics.totalArrivalDelay, -1.0);

	defaultRun().trains[0].StationDelay[0] = -12;
	defaultRun().trains[0].StationConsecDelay[0] = -3;
	calculatePosAndNegDelayStatsAtStation(defaultRun(), statistics);
	// One negative station-delay sample remains valid with zero deviation.
	QCOMPARE_EQ(statistics.Av_Arrival_Delay, -12.0);
	QCOMPARE_EQ(statistics.Std_Arrival_Delay, 0.0);
	QCOMPARE_EQ(statistics.Max_TotalDelay, -12.0);
	QCOMPARE_EQ(statistics.Max_Cons_Delay, -3.0);

	const double positiveDelays[] = {10, 20, 0};
	const double mixedDelays[] = {-10, 0, 20};
	for (int trainIndex = 0; trainIndex < 3; ++trainIndex) {
		defaultRun().trains[trainIndex].StationArrivals[0] = 100;
		defaultRun().trains[trainIndex].StationDelay[0] = positiveDelays[trainIndex];
		defaultRun().trains[trainIndex].StationConsecDelay[0] = trainIndex;
	}
	defaultRun().numTrains = 3;
	calculateDelayStatsAtStation(defaultRun(), statistics);
	// Multiple positive delays retain the delayed-train sample denominator.
	QVERIFY(std::abs(statistics.Av_Arrival_Delay - 15) < 1e-9);
	QVERIFY(std::abs(statistics.Std_Arrival_Delay - std::sqrt(50.0)) < 1e-9);
	QCOMPARE(statistics.N_Stopped_Trains, 3);
	QCOMPARE(statistics.N_Delayed_Arr, 2);
	QVERIFY(std::isfinite(statistics.Perc_Delayed_T));

	for (int trainIndex = 0; trainIndex < 3; ++trainIndex)
		defaultRun().trains[trainIndex].StationDelay[0] = mixedDelays[trainIndex];
	calculatePosAndNegDelayStatsAtStation(defaultRun(), statistics);
	// Mixed early and late arrivals use the all-sample denominator.
	QVERIFY(std::abs(statistics.Av_Arrival_Delay - (10.0 / 3.0)) < 1e-9);
	QVERIFY(std::abs(statistics.Std_Arrival_Delay - std::sqrt(700.0 / 3.0)) < 1e-9);
	QCOMPARE_EQ(statistics.Max_TotalDelay, 20.0);
	QVERIFY(std::isfinite(statistics.totalArrivalDelay));

	const double totalInputs[] = {0, 10, 20};
	const double entranceInputs[] = {0, 4, 8};
	for (int trainIndex = 0; trainIndex < 3; ++trainIndex) {
		defaultRun().trains[trainIndex].TotalInputDelays = totalInputs[trainIndex];
		defaultRun().trains[trainIndex].EntranceDelay = entranceInputs[trainIndex];
	}
	Compute_Input_Delays(defaultRun());
	// Multiple input-delay populations remain finite.
	QVERIFY(std::abs(defaultRun().totalInputDelays.Av_Arrival_Delay - 15) < 1e-9);
	QVERIFY(std::abs(defaultRun().totalInputDelays.Std_Arrival_Delay - std::sqrt(50.0)) < 1e-9);
	QVERIFY(std::abs(defaultRun().entranceInputDelays.Av_Arrival_Delay - 6) < 1e-9);
	QVERIFY(std::abs(defaultRun().disturbanceInput.Av_Arrival_Delay - 9) < 1e-9);
	QVERIFY(std::isfinite(defaultRun().entranceInputDelays.Std_Arrival_Delay));
	QVERIFY(std::isfinite(defaultRun().disturbanceInput.Std_Arrival_Delay));

	defaultRun().numTrains = 1;
	defaultRun().trains[0].TotalInputDelays = 0;
	defaultRun().trains[0].EntranceDelay = 0;
	Compute_Input_Delays(defaultRun());
	// One all-punctual input population reports finite zeros.
	QCOMPARE_EQ(defaultRun().totalInputDelays.Av_Arrival_Delay, 0.0);
	QCOMPARE_EQ(defaultRun().totalInputDelays.Std_Arrival_Delay, 0.0);
	QCOMPARE_EQ(defaultRun().entranceInputDelays.Std_Arrival_Delay, 0.0);
	QCOMPARE_EQ(defaultRun().disturbanceInput.Std_Arrival_Delay, 0.0);

	QTemporaryDir statisticsOutput;
	defaultRun().infra.numStations = 1;
	defaultRun().finalStation = statistics;
	Print_Station_Delay_Stats(defaultRun(), statisticsOutput.path().toStdString(), "pos");
	std::ifstream exported(statisticsOutput.filePath("Stats_Stations.txt").toStdString());
	bool finiteExport = exported.good();
	int finalStationRows = 0;
	for (std::string token; exported >> token;) {
		char* end = nullptr;
		const double value = std::strtod(token.c_str(), &end);
		if (end != token.c_str() && *end == '\0' && !std::isfinite(value))
			finiteExport = false;
		finalStationRows += token == "Final_Station" ? 1 : 0;
	}
	exported.close();
	QVERIFY2(finiteExport, "one-station statistics export contains no non-finite values");
	// The export names the fictitious station of the final-station statistics.
	QCOMPARE(finalStationRows, 1);

	// The statistics take the arrival of the timetable point, the one the timetable results report.
	Train& train = defaultRun().trains[0];
	TrainEvent point;
	point.SuccessorID = train.stationNameForArrivalStats(0);
	point.Time = 94;
	train.TimetablePoints.clear();
	train.TimetablePoints.push_back(point);
	train.StationArrivals[0] = 90; // recorded while the train was still braking into the station
	train.Determine_Actual_Station_Arrivals();
	// The delay statistics take the arrival of the timetable point.
	QCOMPARE_EQ(train.StationArrivals[0], 94.0);
	train.TimetablePoints.front().Time = -10000;
	train.Determine_Actual_Station_Arrivals();
	// A stop whose timetable point has no arrival has no arrival.
	QCOMPARE_EQ(train.StationArrivals[0], -1.0);
	train.TimetablePoints.clear();

	// A station served twice has a timetable point at the place of each call.
	const int singleStop = train.numStations;
	train.numStations = 2;
	train.StationArrivalNames[0] = train.StationArrivalNames[1] = "Probe";
	TrainEvent firstCall;
	firstCall.SuccessorID = "Probe";
	firstCall.Time = 94;
	TrainEvent secondCall = firstCall;
	secondCall.Time = 300;
	secondCall.Position = train.stopRouteMetres(1);
	train.TimetablePoints.push_back(firstCall);
	train.TimetablePoints.push_back(secondCall);
	train.StationArrivals[0] = train.StationArrivals[1] = -1;
	train.Determine_Actual_Station_Arrivals();
	// Each call at a station takes its own timetable point.
	QCOMPARE_EQ(train.StationArrivals[0], 94.0);
	QCOMPARE_EQ(train.StationArrivals[1], 300.0);
	train.TimetablePoints.clear();
	train.StationArrivalNames[0] = train.StationArrivalNames[1] = "None";
	train.numStations = singleStop;

	// A stop without a planned arrival has no arrival delay.
	train.StationArrivals[0] = 100;
	train.ScheduledArrivals[0] = -1;
	train.StationDelay[0] = -1;
	train.computeArrivalDelaysAtStations();
	QCOMPARE_EQ(train.StationDelay[0], -1.0);
	train.Compute_Pos_And_Neg_Arrival_Delays_At_Stations();
	calculatePosAndNegDelayStatsAtStation(defaultRun(), statistics);
	// A stop without a planned arrival is not in the signed statistics.
	QCOMPARE_EQ(train.StationDelay[0], -1.0);
	QCOMPARE(statistics.N_Stopped_Trains, 0);

	// A train that did not arrive has no arrival delay and is not counted as punctual.
	train.StationArrivals[0] = -1;
	train.ScheduledArrivals[0] = 90;
	train.computeArrivalDelaysAtStations();
	// A train that did not arrive has no arrival delay.
	QCOMPARE_EQ(train.StationDelay[0], -1.0);
	QCOMPARE_EQ(train.StationArrivals[0], -1.0);
	train.Compute_Pos_And_Neg_Arrival_Delays_At_Stations();
	calculatePosAndNegDelayStatsAtStation(defaultRun(), statistics);
	// A train that did not arrive is not in the signed statistics.
	QCOMPARE_EQ(train.StationDelay[0], -1.0);
	QCOMPARE(statistics.N_Stopped_Trains, 0);

	train.StationArrivals[0] = 100;
	train.Compute_Pos_And_Neg_Arrival_Delays_At_Stations();
	calculatePosAndNegDelayStatsAtStation(defaultRun(), statistics);
	// A stop with a planned arrival is in the signed statistics.
	QCOMPARE_EQ(train.StationDelay[0], 10.0);
	QCOMPARE(statistics.N_Stopped_Trains, 1);
	QCOMPARE_EQ(statistics.Av_Arrival_Delay, 10.0);
}

void TestOperationsBuilder::passengerRatesAndDwellTerms() {
	QVERIFY2(near(passengerOccupancyRatio(0, 600), 0.0), "occupancy ratio at 0 percent");
	QVERIFY2(near(passengerOccupancyRatio(300, 600), 0.5), "occupancy ratio at 50 percent");
	QVERIFY2(near(passengerOccupancyRatio(480, 600), 0.8), "occupancy ratio at 80 percent");
	QVERIFY2(near(passengerOccupancyRatio(600, 600), 1.0), "occupancy ratio at 100 percent");
	// Occupancy ratio of an unknown capacity is zero.
	QVERIFY(near(passengerOccupancyRatio(7, 0), 0.0));
	QVERIFY(near(passengerOccupancyRatio(7, -1), 0.0));
	// Capacity of a train without wagons.
	QCOMPARE(trainPassengerCapacity(0.0), 300);
	// Capacity of a train with one wagon.
	QCOMPARE(trainPassengerCapacity(1.0), 600);
	// Capacity of a train with three wagons.
	QCOMPARE(trainPassengerCapacity(3.0), 1200);

	Train train;
	train.run_ = &defaultRun();
	train.number_of_wagons = 3.0;
	train.MAX_OnBoard_Passengers = trainPassengerCapacity(train.number_of_wagons);
	const double beta3 = 0.564, beta7 = 0.562;

	train.Current_OnBoard_Passengers = 600; // 50 percent of 1200
	const double lowOnboard = seededDwellTime(train, 0.5);
	QVERIFY2(near(lowOnboard, seededDwellTime(train, 0.5)), "equal seeds give equal dwell times");
	train.Current_OnBoard_Passengers = 960; // 80 percent of 1200
	const double highOnboard = seededDwellTime(train, 0.5);
	QVERIFY2(near(highOnboard - lowOnboard, 3.0 * beta7),
		"on-board congestion above 0.7 adds its term to the dwell time");

	train.Current_OnBoard_Passengers = 0;
	const double lowPlatform = seededDwellTime(train, 0.6);
	const double highPlatform = seededDwellTime(train, 0.7);
	QVERIFY2(near(highPlatform - lowPlatform, 7.0 * beta3),
		"platform congestion above 0.65 adds its terms to the dwell time");
}

// Passengers and platforms are found by ID in list order.
void TestOperationsBuilder::indexesFindPassengersAndPlatforms() {
	std::list<Passenger> passengers(4);
	std::vector<Passenger*> order;
	for (Passenger& passenger : passengers)
		order.push_back(&passenger);
	const char* const passengerIds[] = {"A", "B", "A", "C"};
	for (std::size_t index = 0; index < order.size(); ++index)
		order[index]->ID = passengerIds[index];

	PassengerIndex passengerIndex;
	// A passenger index that was not built describes no list.
	QVERIFY(!passengerIndex.covers(passengers));
	QVERIFY(passengerIndex.find("A").empty());
	passengerIndex.build(passengers);
	QVERIFY2(passengerIndex.covers(passengers), "a passenger index describes the list it was built for");
	QVERIFY2(passengerIndex.find("A") == std::vector<Passenger*>({order[0], order[2]}),
		"a repeated passenger ID is found in list order");
	// A passenger ID is found once and an unknown one not at all.
	QVERIFY(passengerIndex.find("B") == std::vector<Passenger*>({order[1]}));
	QVERIFY(passengerIndex.find("Z").empty());
	const std::list<Passenger> passengerCopy = passengers;
	QVERIFY2(!passengerIndex.covers(passengerCopy), "a passenger index does not describe a copy of its list");
	passengers.emplace_back();
	QVERIFY2(!passengerIndex.covers(passengers), "a passenger index does not describe a list that grew");
	passengerIndex.clear();
	// A cleared passenger index describes no list.
	QVERIFY(!passengerIndex.covers(passengers));
	QVERIFY(passengerIndex.find("A").empty());

	std::list<StationPlatform> platforms(4);
	std::vector<const StationPlatform*> platformOrder;
	for (const StationPlatform& platform : platforms)
		platformOrder.push_back(&platform);
	const char* const platformStations[] = {"S1", "S1", "S1", "S2"};
	const char* const platformIds[] = {"P1", "P2", "P1", "P1"};
	{
		std::size_t index = 0;
		for (StationPlatform& platform : platforms) {
			platform.StationID = platformStations[index];
			platform.ID = platformIds[index];
			++index;
		}
	}
	PlatformIndex platformIndex;
	// A platform index that was not built describes no list.
	QVERIFY(!platformIndex.covers(platforms));
	QVERIFY(platformIndex.find("S1", "P1") == nullptr);
	platformIndex.build(platforms);
	QVERIFY2(platformIndex.covers(platforms), "a platform index describes the list it was built for");
	// A platform is found by station and platform ID, the first one when the IDs repeat.
	QVERIFY(platformIndex.find("S1", "P1") == platformOrder[0]);
	QVERIFY(platformIndex.find("S1", "P2") == platformOrder[1]);
	QVERIFY(platformIndex.find("S2", "P1") == platformOrder[3]);
	// An unknown platform is not found.
	QVERIFY(platformIndex.find("S2", "P2") == nullptr);
	QVERIFY(platformIndex.find("S3", "P1") == nullptr);
	platforms.emplace_back();
	QVERIFY2(!platformIndex.covers(platforms), "a platform index does not describe a list that grew");
	platformIndex.clear();
	// A cleared platform index describes no list.
	QVERIFY(!platformIndex.covers(platforms));
	QVERIFY(platformIndex.find("S1", "P1") == nullptr);
}

// A passenger who waits at platform S1.platform.1 for train T1 to S2 from this time.
static Passenger passengerForT1(const std::string& id, int since) {
	Passenger passenger;
	passenger.ID = id;
	passenger.IsIntheNetwork = true;
	passenger.CurrentStatus = PassengerStatus::OnPlatform;
	passenger.Current_Train_To_Wait = "T1";
	passenger.Current_WaitingStationID = "S1";
	passenger.Current_WaitingStationPlatformID = "S1.platform.1";
	passenger.Current_Arrival_Station = "S2";
	Journey journey;
	journey.ID = id + ".j";
	journey.Dep_Station_ID = "S1";
	journey.Arr_Station_ID = "S2";
	journey.N_Trips = 1;
	journey.IsJourneyStarted = true;
	Trip trip;
	trip.TripID = id + ".t";
	trip.JourneyID = journey.ID;
	trip.Dep_Station_ID = "S1";
	trip.Arr_Station_ID = "S2";
	trip.Dep_Station_Platform_ID = "S1.platform.1";
	trip.TrainServiceDescription = "T1";
	trip.IsTripStarted = true;
	trip.Actual_Departure_Time = since;
	journey.Trips.push_back(trip);
	passenger.Journeys.push_back(journey);
	passenger.current_JourneyID = journey.ID;
	passenger.current_TripID = trip.TripID;
	return passenger;
}

// The passenger step of step t as a run makes it: the passengers whose journey starts enter, then the trains alight and board.
static void passengerStep(SimulationRun& run, int t) {
	enterPassengersAndRefreshPlatforms(run, t);
	simulateTrainPassengerInteractions(run, t);
}

// Boarding follows the waiting list of the platform where the train stands, which the run keeps up to date, and a train at a
// platform that the run does not have boards nobody.
void TestOperationsBuilder::boardingUsesWaitingListOfPlatform() {
	eglog::setSink([](eglog::Category, eglog::Level, const std::string&) {});
	const auto restoreLog = qScopeGuard([] { eglog::setSink({}); });
	PassengerStepScope scope(defaultRun());
	defaultRun().settings.PAX_GUI = true;
	defaultRun().settings.startingSimulationTime = 0;

	const auto boardedIds = [](const std::list<Passenger>& everyone) {
		std::string boarded;
		for (const Passenger& passenger : everyone)
			if (passenger.CurrentStatus == PassengerStatus::OnBoard)
				boarded += passenger.ID + " ";
		return boarded;
	};
	StationPlatform stop;
	stop.StationID = "S1";
	stop.ID = "S1.platform.1";
	// T1 stands at S1 with this room and the passengers wait for it.
	const auto board = [&](int capacity, std::list<Passenger> everyone, const std::string& platformId) {
		Train train = trainCalling("T1", {"S1", "S2"});
		standAtStop(train, 0, 2);
		train.run_ = &defaultRun();
		train.CurrentServiceStopPlatform = platformId;
		train.MAX_OnBoard_Passengers = capacity;
		train.Current_OnBoard_Passengers = 0;
		scope.set({train}, std::move(everyone), {stop});
		passengerStep(defaultRun(), 10);
		return boardedIds(defaultRun().passengers);
	};

	// Pb has waited longest. The passengers board in the order of the waiting list.
	QCOMPARE(board(1, {passengerForT1("Pa", 5), passengerForT1("Pb", 0), passengerForT1("Pa", 5)}, "S1.platform.1"), "Pb ");
	QCOMPARE(defaultRun().trains[0].Current_OnBoard_Passengers, 1);
	// Of two passengers with one ID the first in the list boards.
	QCOMPARE(board(2, {passengerForT1("Pa", 5), passengerForT1("Pb", 0), passengerForT1("Pa", 5)}, "S1.platform.1"), "Pa Pb ");
	// A train at an unknown platform boards nobody.
	QVERIFY(board(2, {passengerForT1("Pa", 5), passengerForT1("Pb", 0)}, "P9").empty());
	QCOMPARE(defaultRun().trains[0].Current_OnBoard_Passengers, 0);
}

// A passenger who waits at a platform for the second trip of a journey, which leaves at this time.
static Passenger passengerWaitingAt(const std::string& id, const std::string& station, const std::string& platform, int departure) {
	Passenger passenger;
	passenger.ID = id;
	passenger.IsIntheNetwork = true;
	passenger.CurrentStatus = PassengerStatus::OnPlatform;
	passenger.Current_WaitingStationID = station;
	passenger.Current_WaitingStationPlatformID = platform;
	passenger.Current_Train_To_Wait = "T1";
	passenger.current_JourneyID = "J1";
	passenger.current_TripID = "A2";
	Journey journey;
	journey.ID = "J1";
	Trip firstTrip;
	firstTrip.TripID = "A1";
	firstTrip.Actual_Departure_Time = departure + 100;
	Trip secondTrip;
	secondTrip.TripID = "A2";
	secondTrip.Actual_Departure_Time = departure;
	journey.Trips = {firstTrip, secondTrip};
	passenger.Journeys.push_back(journey);
	return passenger;
}

static std::string waitingIds(const std::list<std::pair<std::string, double>>& waiting) {
	std::string ids;
	for (const auto& entry : waiting)
		ids += entry.first + " ";
	return ids;
}

// The passenger flow counts and lists the passengers waiting at a platform in the order of their departure times, for one platform and
// for the platforms of the run, and follows a passenger who moves on.
void TestOperationsBuilder::waitingPassengersAreListedByDeparture() {
	std::list<Passenger> passengers;
	passengers.push_back(passengerWaitingAt("a1", "S1", "P1", 30));
	passengers.push_back(passengerWaitingAt("a2", "S1", "P1", 10));
	passengers.push_back(passengerWaitingAt("a3", "S1", "P1", 10));
	passengers.push_back(passengerWaitingAt("b1", "S1", "P2", 5));
	passengers.push_back(passengerWaitingAt("c1", "S2", "P1", 7));
	passengers.push_back(passengerWaitingAt("x1", "S9", "P1", 1)); // at a platform that is not in the list
	Passenger outside = passengerWaitingAt("d1", "S1", "P1", 1);
	outside.IsIntheNetwork = false;
	passengers.push_back(outside);
	Passenger onBoard = passengerWaitingAt("d2", "S1", "P1", 1);
	onBoard.CurrentStatus = PassengerStatus::OnBoard;
	passengers.push_back(onBoard);
	Passenger withoutJourney = passengerWaitingAt("e1", "S1", "P1", 1);
	withoutJourney.Journeys.clear();
	passengers.push_back(withoutJourney);
	Passenger otherTrip = passengerWaitingAt("e2", "S1", "P1", 1);
	otherTrip.current_TripID = "A9";
	passengers.push_back(otherTrip);
	Passenger twoJourneys = passengerWaitingAt("f1", "S1", "P1", 20);
	twoJourneys.Journeys.push_back(twoJourneys.Journeys.front());
	passengers.push_back(twoJourneys);

	const char* const stations[] = {"S1", "S1", "S2", "S3", "S1"};
	const char* const platformIds[] = {"P1", "P2", "P1", "P1", "P1"};
	std::list<StationPlatform> platforms(5);
	{
		std::size_t index = 0;
		for (StationPlatform& platform : platforms) {
			platform.StationID = stations[index];
			platform.ID = platformIds[index];
			platform.Current_N_Passengers = 7;
			platform.Current_List_Pax_On_Platform = {{"old", 1.0}};
			++index;
		}
	}

	PassengerFlow flow;
	flow.build(passengers);
	const WaitingAtPlatform first = flow.waitingAt("S1", "P1");
	// The waiting passengers of a platform are counted and listed by departure time, in list order for equal times.
	QCOMPARE(first.count, 6);
	QCOMPARE(waitingIds(first.passengers), "a2 a3 f1 f1 a1 ");
	const WaitingAtPlatform nobody = flow.waitingAt("S3", "P1");
	// A platform where nobody waits has no waiting passengers.
	QCOMPARE(nobody.count, 0);
	QVERIFY(nobody.passengers.empty());

	flow.refreshPlatformLists(platforms);
	const std::vector<StationPlatform> updated(platforms.begin(), platforms.end());
	// Platforms get the waiting passengers of their station and platform.
	QCOMPARE(updated[0].Current_N_Passengers, 6);
	QCOMPARE(waitingIds(updated[0].Current_List_Pax_On_Platform), "a2 a3 f1 f1 a1 ");
	QCOMPARE(updated[1].Current_N_Passengers, 1);
	QCOMPARE(waitingIds(updated[1].Current_List_Pax_On_Platform), "b1 ");
	QCOMPARE(updated[2].Current_N_Passengers, 1);
	QCOMPARE(waitingIds(updated[2].Current_List_Pax_On_Platform), "c1 ");
	// A platform where nobody waits loses its previous list and count.
	QCOMPARE(updated[3].Current_N_Passengers, 0);
	QVERIFY(updated[3].Current_List_Pax_On_Platform.empty());
	// Platforms with the same IDs get the same waiting passengers.
	QCOMPARE(updated[4].Current_N_Passengers, updated[0].Current_N_Passengers);
	QVERIFY(updated[4].Current_List_Pax_On_Platform == updated[0].Current_List_Pax_On_Platform);
	PassengerFlow other;
	other.build(passengers);
	std::list<StationPlatform> noPlatforms;
	other.refreshPlatformLists(noPlatforms);
	QVERIFY2(noPlatforms.empty(), "no platforms are made for the waiting passengers");

	// The flow follows a passenger who moves on.
	Passenger& boarding = *std::next(passengers.begin());
	boarding.CurrentStatus = PassengerStatus::OnBoard;
	boarding.Current_Train_Boarded = "T1";
	boarding.Current_Arrival_Station = "S2";
	boarding.Current_WaitingStationID = "None";
	boarding.Current_WaitingStationPlatformID = "None";
	flow.placed(1);
	flow.refreshPlatformLists(platforms);
	QCOMPARE(platforms.front().Current_N_Passengers, 5);
	QCOMPARE(waitingIds(platforms.front().Current_List_Pax_On_Platform), "a3 f1 f1 a1 ");
	QCOMPARE(waitingIds(flow.waitingAt("S1", "P1").passengers), "a3 f1 f1 a1 ");
	QCOMPARE(platforms.back().Current_N_Passengers, 5);
	QCOMPARE(waitingIds(std::next(platforms.begin())->Current_List_Pax_On_Platform), "b1 ");
}

// A platform lists only the first kGuiPlatformPassengerIcons waiting passengers but counts all of them, and the flow counts the waiting
// passengers by destination as they come and go.
void TestOperationsBuilder::platformListKeepsTheFirstPassengersAndDestinationsCountAll() {
	std::list<Passenger> passengers;
	for (int i = 0; i < 60; ++i) {
		Passenger passenger = passengerWaitingAt("p" + std::to_string(100 - i), "S1", "P1", 100 - i);
		passenger.Journeys.front().Arr_Station_ID = i % 3 == 0 ? "Z" : "A";
		passengers.push_back(passenger);
	}
	std::list<StationPlatform> platforms(1);
	platforms.front().StationID = "S1";
	platforms.front().ID = "P1";
	PassengerFlow flow;
	flow.build(passengers);
	flow.refreshPlatformLists(platforms);
	const WaitingAtPlatform all = flow.waitingAt("S1", "P1");
	QCOMPARE(platforms.front().Current_N_Passengers, 60);
	QCOMPARE(all.passengers.size(), std::size_t(60));
	QCOMPARE(platforms.front().Current_List_Pax_On_Platform.size(), std::size_t(kGuiPlatformPassengerIcons));
	QVERIFY(std::equal(platforms.front().Current_List_Pax_On_Platform.begin(), platforms.front().Current_List_Pax_On_Platform.end(), all.passengers.begin()));
	using Counts = std::vector<std::pair<std::string, int>>;
	QCOMPARE(flow.destinationCounts("S1", "P1"), (Counts{{"A", 40}, {"Z", 20}}));
	QVERIFY(flow.destinationCounts("S1", "P9").empty());

	// A passenger who boards leaves the counts, and one who waits for another destination moves.
	Passenger& boarding = passengers.front(); // destination Z
	boarding.CurrentStatus = PassengerStatus::OnBoard;
	boarding.Current_Train_Boarded = "T1";
	boarding.Current_Arrival_Station = "Z";
	flow.placed(0);
	Passenger& changed = *std::next(passengers.begin()); // destination A
	changed.Journeys.front().Arr_Station_ID = "Z";
	flow.placed(1);
	QCOMPARE(flow.destinationCounts("S1", "P1"), (Counts{{"A", 39}, {"Z", 20}}));
	for (auto it = std::next(passengers.begin(), 2); it != passengers.end(); ++it)
		if (it->Journeys.front().Arr_Station_ID == "A") {
			it->CurrentStatus = PassengerStatus::OnBoard;
			it->Current_Train_Boarded = "T1";
			it->Current_Arrival_Station = "A";
			flow.placed(static_cast<int>(std::distance(passengers.begin(), it)));
		}
	QCOMPARE(flow.destinationCounts("S1", "P1"), (Counts{{"Z", 20}}));

	// A transfer: the passenger who boarded alights at another station and waits there for the next trip.
	boarding.CurrentStatus = PassengerStatus::OnPlatform;
	boarding.Current_WaitingStationID = "S2";
	boarding.Current_WaitingStationPlatformID = "P1";
	boarding.Current_Train_Boarded = "None";
	flow.alighted(0);
	QCOMPARE(flow.destinationCounts("S2", "P1"), (Counts{{"Z", 1}}));
	QCOMPARE(flow.destinationCounts("S1", "P1"), (Counts{{"Z", 20}}));
	QCOMPARE(flow.waitingCount("S2", "P1"), 1);
}

// Without the passenger GUI a boarding train works from the list of its own platform.
void TestOperationsBuilder::boardingWithoutPassengerGuiKeepsPlatformList() {
	// Without the passenger GUI the shared platform keeps the list it had: the train boards from the passengers waiting for it.
	eglog::setSink([](eglog::Category, eglog::Level, const std::string&) {});
	const auto restoreLog = qScopeGuard([] { eglog::setSink({}); });
	PassengerStepScope scope(defaultRun());
	defaultRun().settings.PAX_GUI = false;
	defaultRun().settings.startingSimulationTime = 0;

	StationPlatform stop;
	stop.StationID = "S1";
	stop.ID = "S1.platform.1";
	stop.Current_N_Passengers = 5;
	stop.Current_List_Pax_On_Platform = {{"Pa", 0.0}, {"Pb", 0.0}};
	Train train = trainCalling("T1", {"S1", "S2"});
	standAtStop(train, 0, 2);
	train.run_ = &defaultRun();
	train.MAX_OnBoard_Passengers = 1;
	train.Current_OnBoard_Passengers = 0;
	scope.set({train}, {passengerForT1("Pa", 30), passengerForT1("Pb", 20)}, {stop});
	// Both passengers are on the platform by step 40.
	passengerStep(defaultRun(), 40);
	std::string boarded;
	for (const Passenger& passenger : defaultRun().passengers)
		if (passenger.CurrentStatus == PassengerStatus::OnBoard)
			boarded += passenger.ID + " ";
	// Without the passenger GUI passengers board in the order of departure times.
	QCOMPARE(boarded, "Pb ");
	// Without the passenger GUI the shared platform is not given the waiting passengers.
	QCOMPARE(defaultRun().platforms.front().Current_N_Passengers, 5);
	QCOMPARE(waitingIds(defaultRun().platforms.front().Current_List_Pax_On_Platform), "Pa Pb ");
}

// Braking-point search. A route of one section with one arc, from startKm to endKm.
static std::vector<Section> brakingRoute(double startKm, double endKm, double gradient) {
	std::vector<Section> route(1);
	Section& section = route[0];
	section.start_node.X = startKm;
	section.end_node.X = endKm;
	section.arcs_in_signalling_block_section.resize(1);
	section.total_arcs = 1;
	section.arcs_in_signalling_block_section[0].startNode.X = startKm;
	section.arcs_in_signalling_block_section[0].endNode.X = endKm;
	section.arcs_in_signalling_block_section[0].gradient = gradient;
	section.arcs_in_signalling_block_section[0].curvature = 0.0;
	return route;
}

static Train brakingTrain(double deceleration) {
	Train train;
	train.run_ = &defaultRun();
	train.g = 9.81;
	train.mass_of_traction_unit = 100000.0;
	train.total_train_mass = 100000.0;
	train.massFactor = 1.09;
	train.max_train_decelaration = deceleration;
	train.Jerk = 0.75;
	return train;
}

// Fills the stack below the caller with a value, so that a local array that is read before it is
// written takes the value of the caller's choice.
static TEST_NOINLINE void poisonStack(double value) {
	volatile double junk[6000];
	for (int index = 0; index < 6000; ++index)
		junk[index] = value;
	(void)junk;
}

static bool brakingTargetAdmissible(Train& train, double head, double speed, double targetSpeed, Section* sections, int count) {
	const Arc* arc = train.brakingArc(head, sections, count);
	if (!arc)
		return false;
	const double maximum = std::max(0.0, speed + (train.tractiveEffort(speed) - train.total_train_resistances(speed, arc->gradient, arc->curvature)) / (train.total_train_mass * train.massFactor) * timestep);
	return std::isfinite(targetSpeed) && targetSpeed >= std::max(0.0, speed - (train.max_train_decelaration + train.total_train_resistances(speed, arc->gradient, arc->curvature) / (train.total_train_mass * train.massFactor)) * timestep) && targetSpeed <= maximum;
}

// The braking targets at the ends of the arcs are the speed of each train, and the nodes of a route, which all its trains
// share, keep what they were given.
void TestOperationsBuilder::brakingTargetsStayPerTrain() {
	std::vector<Section> route = brakingRoute(0.0, 10.0, 0.0);
	Arc& arc = route[0].arcs_in_signalling_block_section[0];
	arc.speedLimit = 30.0;
	arc.speedInBraking = 20.0;
	const auto brakingStart = [&route](double performance) {
		Train train = brakingTrain(1.0);
		train.servicePerformancePercent = performance;
		bool cached = false;
		return train.europeanVitalComputerWithListsImproved(100.0, 25.0, 0, route.data(), 1, cached);
	};
	const double full = brakingStart(100.0);
	const double half = brakingStart(50.0);
	QCOMPARE_EQ(arc.endNode.arcSpeedLimit, 0.0);
	// A train that has to reach a lower speed than the other starts to brake sooner, and each gets the same answer
	// whichever train ran before it.
	QVERIFY(half < full);
	QCOMPARE_EQ(brakingStart(100.0), full);
	QCOMPARE_EQ(brakingStart(50.0), half);
}

// Under moving block an end of authority on the node of a stop ties with the stop at the same braking point. The end of
// authority wins the tie, so that it still holds the train there once the stop ends.
void TestOperationsBuilder::movingBlockEndOfAuthorityWinsTieWithStop() {
	const QString fixture = QDir(QStringLiteral(EGTRAIN_TEST_SOURCE_DIR)).filePath("fixtures/scenes/crossovers");
	const auto loaded = loadScene(fixture.toStdString());
	const SceneRunSelection firstF1{{"F1", 1}};
	if (hasErrors(loaded.diagnostics) || hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), loaded.scene))
		|| hasErrors(buildOperationsFromScene(defaultRun(), loaded.scene, "baseline", firstF1)) || defaultRun().numTrains != 1)
		QFAIL("crossovers fixture prepares native stock");
	Train live = defaultRun().trains[0];
	Route& route = defaultRun().infra.routes[live.indexOfRoute];
	const Route savedRoute = route;
	const auto savedAuthorities = defaultRun().etcsMa;
	const auto restore = qScopeGuard([&] {
		route = savedRoute;
		defaultRun().etcsMa = savedAuthorities;
	});
	// Two sections of 5 km at level 3; the stop is the end node of the first, where the second, closed, one starts.
	std::vector<Section> sections = brakingRoute(0, 5, 0);
	sections.push_back(brakingRoute(5, 10, 0).front());
	for (std::size_t index = 0; index < sections.size(); ++index) {
		Section& section = sections[index];
		section.ID = "tie." + std::to_string(index);
		section.SignallingLevel = 3;
		section.GeoXBegNode = section.start_node.X * 1000;
		Arc& arc = section.arcs_in_signalling_block_section[0];
		arc.speedLimit = arc.signalSpeedLimit = arc.speedInBraking = live.max_train_speed;
	}
	route.sequence_of_block_sections = sections;
	route.N_Block_Sections = 2;
	route.x_of_end_node = 10;
	route.reversed_direction = false;
	live.numStations = 1;
	live.stationBlockSection[0] = 0;
	live.stationArc[0] = 0;
	live.previousXob = live.previousVob = 0;
	MovementAuthority closed;
	closed.BSID = "tie.0";
	closed.type = AuthorityKind::SignalFailure;
	closed.ReversedDirection = false;
	closed.AbsPosEoA = closed.RelativePosEoA = 5000;
	closed.TrainInfo.trainDescription = "track_closure:tie";
	defaultRun().etcsMa = {closed};
	bool cached = false;
	live.europeanVitalComputerWithListsImproved(4000, 20, 0, route.sequence_of_block_sections.data(), 2, cached);
	QCOMPARE_EQ(live.Xobmin, 5000.0);
	QCOMPARE_EQ(live.Vobmin, 0.0);
	QVERIFY2(live.BrakingForEoA, "the end of authority wins the tie with the stop on its node");
}

// A train inside the safety margin of the train ahead keeps the tail of that train as its target, even when another target
// further on asks it to start braking before its head: the front end of the leader at level 3, a failed signal or a stop at
// level 4. With the relative braking margin, a leader that brakes stops no further than its own braking distance beyond the end
// with the minimum margin, also when this train is slower than the leader. A tail that the head has passed sets a target only for
// a train ahead, and not for a coupled train behind a leader that does not brake. A tail reported at the start of its section is
// taken where the front of that train shows it to be.
void TestOperationsBuilder::safetyMarginKeepsTheTailTarget_data() {
	QTest::addColumn<QString>("situation");
	for (const char* const situation : {"front at level 3", "failed signal at level 4", "stop at level 4", "relative braking, slower",
			 "relative braking, inside the margin", "train behind at level 3", "train behind at level 4", "coupled at the end at level 4",
			 "front held back", "standing leader, tail at a section start", "standing leader, tail copied onto a switch section",
			 "time gap slower keeps leader stop at level 4", "fixed margin slower keeps leader speed at level 4",
			 "relative braking candidate margin at level 4", "relative braking projected candidate margin at level 4"})
		QTest::newRow(situation) << QString::fromLatin1(situation);
}

void TestOperationsBuilder::safetyMarginKeepsTheTailTarget() {
	QFETCH(QString, situation);
	const QString fixture = QDir(QStringLiteral(EGTRAIN_TEST_SOURCE_DIR)).filePath("fixtures/scenes/crossovers");
	const auto loaded = loadScene(fixture.toStdString());
	const SceneRunSelection firstF1{{"F1", 1}};
	if (hasErrors(loaded.diagnostics) || hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), loaded.scene))
		|| hasErrors(buildOperationsFromScene(defaultRun(), loaded.scene, "baseline", firstF1)) || defaultRun().numTrains != 1)
		QFAIL("crossovers fixture prepares native stock");
	const Train stock = defaultRun().trains[0];
	Route& route = defaultRun().infra.routes[stock.indexOfRoute];
	const Route savedRoute = route;
	const auto savedAuthorities = defaultRun().etcsMa;
	const auto savedTrains = defaultRun().trains;
	const SafetyMarginRule savedRule = defaultRun().settings.safetyMargin;
	const double savedMinimum = defaultRun().settings.endOfAuthorityMarginM;
	const auto restore = qScopeGuard([&] {
		route = savedRoute;
		defaultRun().etcsMa = savedAuthorities;
		defaultRun().trains = savedTrains;
		defaultRun().settings.safetyMargin = savedRule;
		defaultRun().settings.endOfAuthorityMarginM = savedMinimum;
	});
	constexpr double kMinimum = 50.0;
	defaultRun().settings.endOfAuthorityMarginM = kMinimum;
	// Two sections of 5 km; the stop of the train is the end node of the first.
	std::vector<Section> sections = brakingRoute(0, 5, 0);
	sections.push_back(brakingRoute(5, 10, 0).front());
	const auto useLevel = [&](int level) {
		for (std::size_t index = 0; index < sections.size(); ++index) {
			Section& section = sections[index];
			section.ID = "margin." + std::to_string(index);
			section.SignallingLevel = level;
			section.GeoXBegNode = section.start_node.X * 1000;
			Arc& arc = section.arcs_in_signalling_block_section[0];
			arc.speedLimit = arc.signalSpeedLimit = arc.speedInBraking = stock.max_train_speed;
		}
		route.sequence_of_block_sections = sections;
		route.N_Block_Sections = 2;
		route.x_of_end_node = 10;
		route.reversed_direction = false;
	};
	const auto end = [](AuthorityKind kind, double position, const std::string& train) {
		MovementAuthority authority;
		authority.BSID = "margin.0";
		authority.type = kind;
		authority.typePart = AuthorityTrainEnd::Tale;
		authority.ReversedDirection = false;
		authority.AbsPosEoA = authority.RelativePosEoA = position;
		authority.TrainInfo.trainDescription = train;
		authority.TrainInfo.NextSectionID = kNoneId;
		authority.TrainInfo.TrainSpeed = authority.TrainInfo.Acceleration = 0;
		return authority;
	};
	const auto follower = [&](double speed) {
		Train live = stock;
		live.numStations = 0;
		live.IsTrainInFollowingMode = live.IsTrainCoupling = live.IsInUnintentionalDecoupling = false;
		live.previousXob = live.previousVob = 0;
		live.instant_train_speed[0] = speed;
		return live;
	};
	SafetyMarginRule timeGap;
	timeGap.kind = SafetyMarginKind::TimeGap;
	timeGap.timeGapSeconds = 3.0;
	defaultRun().settings.safetyMargin = timeGap;
	const double deceleration = stock.max_train_decelaration;
	// The speed at which braking for a target that lies `distance` metres ahead of the head starts 20 m behind the head.
	const auto speedFor = [&](double distance) { return std::sqrt(2 * deceleration * (distance + 20)); };

	if (situation == "front at level 3") {
		// Level 3: the leader stands with its tail end at 5000 m and its front end at 5220 m. The train at 4980 m is inside the
		// time gap; its braking point for the front end lies behind its head.
		useLevel(3);
		const double V = speedFor(240);
		Train live = follower(V);
		MovementAuthority front = end(AuthorityKind::TrainEnd, 5220, "LEADER");
		front.typePart = AuthorityTrainEnd::Front;
		defaultRun().etcsMa = {end(AuthorityKind::TrainEnd, 5000, "LEADER"), front};
		Node closest;
		closest.X = 9999999999;
		double closestSpeed = -1;
		bool insideMargin = false;
		live.closestEndOfAuthority(4980, V, V, route.sequence_of_block_sections.data(), 2, 0, 1, closest, closestSpeed, insideMargin);
		QCOMPARE_EQ(closest.X, 5000.0);
		QCOMPARE_EQ(closestSpeed, 0.0);
		QVERIFY(insideMargin);
	}
	if (situation == "failed signal at level 4") {
		// Level 4: the leader stands with its tail end at 5030 m before a failed signal at 5200 m.
		useLevel(4);
		const double V = speedFor(210);
		Train live = follower(V);
		defaultRun().etcsMa = {end(AuthorityKind::TrainEnd, 5030, "LEADER"), end(AuthorityKind::SignalFailure, 5200, "track_closure:margin")};
		Node closest;
		closest.X = 9999999999;
		double closestSpeed = -1;
		bool insideMargin = false;
		live.closestEndOfAuthority(4990, V, V, route.sequence_of_block_sections.data(), 2, 0, 1, closest, closestSpeed, insideMargin);
		QCOMPARE_EQ(closest.X, 5030.0);
		QVERIFY(insideMargin);
	}
	if (situation == "stop at level 4") {
		// Level 4: the leader stands at the stop of this train at 5000 m with its tail end at 4830 m. The stop asks for braking
		// before the head at 4790 m; the tail still wins.
		useLevel(4);
		const double V = speedFor(260);
		Train live = follower(V);
		live.numStations = 1;
		live.stationBlockSection[0] = 0;
		live.stationArc[0] = 0;
		defaultRun().etcsMa = {end(AuthorityKind::TrainEnd, 4830, "LEADER")};
		bool cached = false;
		live.europeanVitalComputerWithListsImproved(4790, V, 0, route.sequence_of_block_sections.data(), 2, cached);
		QCOMPARE_EQ(live.Xobmin, 4830.0);
		QCOMPARE_EQ(live.Vobmin, 0.0);
		QVERIFY(live.BrakingForEoA);
	}
	if (situation == "relative braking, slower" || situation == "relative braking, inside the margin") {
		// Relative braking, this train braking at half the deceleration of the leader, which reports its tail end at 4950 m at
		// 20 m/s and brakes.
		useLevel(4);
		SafetyMarginRule relative;
		relative.kind = SafetyMarginKind::RelativeBraking;
		relative.delaySeconds = 0.5;
		defaultRun().settings.safetyMargin = relative;
		Train leader = stock;
		leader.trainDescription = "LEADER";
		leader.max_train_decelaration = 2 * deceleration;
		defaultRun().trains.push_back(leader);
		MovementAuthority braking = end(AuthorityKind::TrainEnd, 4950, "LEADER");
		braking.TrainInfo.TrainSpeed = 20;
		braking.TrainInfo.Acceleration = -1;
		defaultRun().etcsMa = {braking};
		const double leaderStop = 4950 + safetyBrakingDistanceM(20, leader.max_train_decelaration);
		// Slower than the leader, with the margin ahead of its head at 4910 m, or inside the margin at 4948 m.
		Train slower = follower(11);
		const double head = situation == "relative braking, slower" ? 4910 : 4948;
		const auto target = slower.authorityTarget(braking, route.sequence_of_block_sections.data(), 2, 0, head, 11, 11);
		QCOMPARE_EQ(target.speed, 0.0);
		QCOMPARE_LE(target.position, leaderStop);
	}
	if (situation.startsWith(QLatin1String("train behind"))) {
		// A margin of 500 m. The train of 120 m behind stands from 5010 m to 5130 m; its tail lies within the margin of the start of
		// margin.1, so it reports its tail end there, and its front end at 5630 m. This train, with its head at 5400 m, is ahead
		// of it and does not stop for it, also at level 4, where the tail end within the margin of the head would make the train
		// behind a leader ahead.
		const bool level4 = situation.endsWith(QLatin1String("4"));
		useLevel(level4 ? 4 : 3);
		defaultRun().settings.endOfAuthorityMarginM = 500;
		Train behind = stock;
		behind.trainDescription = "BEHIND";
		behind.train_length = 120;
		defaultRun().trains.push_back(behind);
		MovementAuthority tail = end(AuthorityKind::TrainEnd, 5000, "BEHIND");
		tail.BSID = "margin.1";
		MovementAuthority front = end(AuthorityKind::TrainEnd, 5630, "BEHIND");
		front.BSID = "margin.1";
		front.typePart = AuthorityTrainEnd::Front;
		defaultRun().etcsMa = {tail, front};
		Train live = follower(20);
		const auto target = live.authorityTarget(tail, route.sequence_of_block_sections.data(), 2, 1, 5400, 20, 20);
		QVERIFY(!target.insideMargin);
		if (level4)
			QCOMPARE_EQ(target.speed, -1.0);
	}
	if (situation == "front held back") {
		// A leader reports its front end held back at a single-track zone, 10 m ahead of its head instead of the margin. With its
		// tail reported at 4000 m, within its section, the tail is taken there. With its tail reported at the start of margin.1,
		// where it lies up to the margin further back, it is taken no further back than that margin and not ahead of the start.
		useLevel(4);
		Train leader = stock;
		leader.trainDescription = "LEADER";
		defaultRun().trains.push_back(leader);
		const double length = leader.train_length;
		for (const auto& [tailAt, headAt, index] : {std::tuple{4000.0, 4050.0 + length, 0}, std::tuple{5000.0, 5020.0 + length, 1}}) {
			MovementAuthority tail = end(AuthorityKind::TrainEnd, tailAt, "LEADER");
			tail.BSID = "margin." + std::to_string(index);
			MovementAuthority front = end(AuthorityKind::TrainEnd, headAt + 10, "LEADER");
			front.BSID = tail.BSID;
			front.typePart = AuthorityTrainEnd::Front;
			defaultRun().etcsMa = {tail, front};
			Train live = follower(20);
			const double taken = live.unsnappedTail(tail, tailAt);
			if (index == 0)
				QCOMPARE_EQ(taken, tailAt);
			else {
				QCOMPARE_GE(taken, tailAt - kMinimum);
				QCOMPARE_LT(taken, tailAt);
			}
		}
	}
	if (situation == "standing leader, tail copied onto a switch section") {
		// The same leader on margin.1, whose tail end is copied onto the switch section switch.1 that shares the start of margin.1
		// (elaborateRbcMas). This train runs over switch.1, which is not on the route of the leader, and stops at 4994 m too.
		useLevel(3);
		defaultRun().settings.safetyMargin = SafetyMarginRule{};
		Train leader = stock;
		leader.trainDescription = "LEADER";
		defaultRun().trains.push_back(leader);
		MovementAuthority tail = end(AuthorityKind::TrainEnd, 5000, "LEADER");
		tail.BSID = "switch.1";
		tail.TrainInfo.CurrentSectionID = "margin.1";
		MovementAuthority front = end(AuthorityKind::TrainEnd, 5044 + leader.train_length + kMinimum, "LEADER");
		front.BSID = "margin.1";
		front.typePart = AuthorityTrainEnd::Front;
		defaultRun().etcsMa = {tail, front};
		std::vector<Section> overSwitch = route.sequence_of_block_sections;
		overSwitch[1].ID = "switch.1";
		Train live = follower(10);
		const auto target = live.authorityTarget(tail, overSwitch.data(), 2, 1, 4800, 10, 10);
		QCOMPARE_EQ(target.speed, 0.0);
		QCOMPARE_EQ(target.position, 4994.0);
	}
	if (situation == "standing leader, tail at a section start") {
		// A leader that stands with its tail at 5044 m reports its tail end at the start of margin.1, 6 m ahead of 4994 m, and its
		// front end the margin ahead of its head. A train at level 3 behind it stops at 4994 m.
		useLevel(3);
		defaultRun().settings.safetyMargin = SafetyMarginRule{};
		Train leader = stock;
		leader.trainDescription = "LEADER";
		defaultRun().trains.push_back(leader);
		MovementAuthority tail = end(AuthorityKind::TrainEnd, 5000, "LEADER");
		tail.BSID = "margin.1";
		MovementAuthority front = end(AuthorityKind::TrainEnd, 5044 + leader.train_length + kMinimum, "LEADER");
		front.BSID = "margin.1";
		front.typePart = AuthorityTrainEnd::Front;
		defaultRun().etcsMa = {tail, front};
		Train live = follower(10);
		const auto target = live.authorityTarget(tail, route.sequence_of_block_sections.data(), 2, 1, 4800, 10, 10);
		QCOMPARE_EQ(target.speed, 0.0);
		QCOMPARE_EQ(target.position, 4994.0);
	}
	if (situation == "coupled at the end at level 4") {
		// A coupled train with its head at the end with the minimum margin of a leader that runs at 20 m/s and does not brake, which
		// reports its tail end at 4800 m. The leader is at least the margin ahead; the train keeps following it at its speed.
		useLevel(4);
		defaultRun().settings.safetyMargin = SafetyMarginRule{};
		Train leader = stock;
		leader.trainDescription = "LEADER";
		defaultRun().trains.push_back(leader);
		MovementAuthority tail = end(AuthorityKind::TrainEnd, 4800, "LEADER");
		tail.TrainInfo.TrainSpeed = 20;
		MovementAuthority front = end(AuthorityKind::TrainEnd, 4800 + 2 * kMinimum + leader.train_length, "LEADER");
		front.typePart = AuthorityTrainEnd::Front;
		front.TrainInfo.TrainSpeed = 20;
		defaultRun().etcsMa = {tail, front};
		Train live = follower(20);
		live.IsTrainInFollowingMode = true;
		live.LeadingTrainInFollowingMode = "LEADER";
		const auto target = live.authorityTarget(tail, route.sequence_of_block_sections.data(), 2, 0, 4800, 20, 20);
		QVERIFY(!target.insideMargin);
		QCOMPARE_GT(target.speed, 0.0);
	}
	if (situation == "time gap slower keeps leader stop at level 4"
		|| situation == "fixed margin slower keeps leader speed at level 4") {
		useLevel(4);
		const bool useTimeGap = situation.startsWith(QLatin1String("time gap"));
		defaultRun().settings.safetyMargin = useTimeGap ? timeGap : SafetyMarginRule{};
		Train leader = stock;
		leader.trainDescription = "LEADER";
		defaultRun().trains.push_back(leader);
		MovementAuthority tail = end(AuthorityKind::TrainEnd, 4858, "LEADER");
		tail.TrainInfo.TrainSpeed = 20;
		tail.TrainInfo.Acceleration = 0;
		defaultRun().etcsMa = {tail};
		Train live = follower(19);
		const auto target = live.authorityTarget(tail, route.sequence_of_block_sections.data(), 2, 0, 4800, 19, 19);
		QVERIFY(!target.insideMargin);
		if (useTimeGap) {
			QVERIFY(target.moved);
			QCOMPARE_EQ(target.speed, 0.0);
			QVERIFY(target.growingMargin);
			QCOMPARE_EQ(target.extraMarginApplied, 57.0);
			QCOMPARE_EQ(target.speedMarginFloor, 0.0);
			const double safe = live.marginSafeSpeedLimit(4800, 19.0, 19.5, route.sequence_of_block_sections.data(), 2);
			QCOMPARE_GE(safe, 19.0);
			QCOMPARE_LT(safe, 19.5);
			QCOMPARE_LT(live.extraSafetyMargin(tail, safe, safe), 58.0);
		} else {
			QVERIFY(!target.moved);
			QCOMPARE_EQ(target.speed, 20.0);
			QVERIFY(!target.growingMargin);
			QCOMPARE_EQ(live.marginSafeSpeedLimit(4800, 19.0, 19.5, route.sequence_of_block_sections.data(), 2), 19.5);
		}
	}
	if (situation == "relative braking candidate margin at level 4"
		|| situation == "relative braking projected candidate margin at level 4") {
		useLevel(4);
		SafetyMarginRule relative;
		relative.kind = SafetyMarginKind::RelativeBraking;
		relative.delaySeconds = 3.0;
		defaultRun().settings.safetyMargin = relative;
		Train leader = stock;
		leader.trainDescription = "LEADER";
		leader.max_train_decelaration = 1.0;
		defaultRun().trains.push_back(leader);
		MovementAuthority tail = end(AuthorityKind::TrainEnd, 5000, "LEADER");
		tail.TrainInfo.TrainSpeed = 20;
		const bool projected = situation.contains(QLatin1String("projected"));
		if (!projected)
			tail.TrainInfo.NextSectionID = "other-branch";
		defaultRun().etcsMa = {tail};
		Train live = follower(15);
		live.max_train_decelaration = 0.5;
		Node closest;
		double targetSpeed = -1;
		bool inside = false;
		live.closestEndOfAuthority(4800, 16, 15, route.sequence_of_block_sections.data(), 2, 0, 1, closest, targetSpeed, inside);
		QVERIFY(live.growingMarginTarget);
		QVERIFY(!inside);
		QCOMPARE_EQ(targetSpeed, 0.0);
		// An unprojected tail changes by 31 m of braking plus 3 m of delay; the stop projection fixes its braking part at vL.
		QCOMPARE_EQ(live.planMarginShift(16), projected ? 3.0 : 34.0);
		QCOMPARE_EQ(live.Last_Received_MA.TrainInfo.TrainSpeed, 20.0);
		if (!projected) {
			QCOMPARE_EQ(live.targetExtraMarginApplied, 70.0);
			QCOMPARE_EQ(live.extraSafetyMargin(tail, 14, 14), 42.0);
		}
		QCOMPARE_EQ(live.planMarginShift(14), projected ? -3.0 : -28.0);
	}
}

// The dynamic safety margin of a pair on a level route with a signal every 2 km. At the end of step 20 the head of the leader, which
// is 100 m long and runs at 20 m/s, is at 5000 m and that of the follower, at 25 m/s, at 4500 m. The errors of the positions are 5 m
// at a signal and 5 % of the distance since, the follower brakes at 0.5 m/s2 and the leader at 1.2 m/s2 in an emergency.
void TestOperationsBuilder::dynamicMarginOfAPair() {
	constexpr int kStep = 20;
	constexpr double kTail = 5000.0 - 100.0 - 50.0; // The tail authority of the leader at the end of kStep.
	constexpr double kOwnError = 5.0 + 0.05 * 500.0;
	const auto closeTo = [](double value, double expected) { return std::fabs(value - expected) < 1e-9; };
	SimulationRun run;
	run.settings.endOfAuthorityMarginM = 50.0;
	run.settings.safetyMargin.kind = SafetyMarginKind::Dynamic;
	run.etcsMaStep = kStep;
	Route route;
	for (int index = 0; index < 4; ++index) {
		route.sequence_of_block_sections.push_back(brakingRoute(2.0 * index, 2.0 * index + 2.0, 0.0).front());
		route.sequence_of_block_sections.back().ID = "S" + std::to_string(index);
		route.sequence_of_block_sections.back().GeoXBegNode = 2000.0 * index;
	}
	route.N_Block_Sections = 4;
	route.x_of_end_node = 8.0;
	run.infra.routes = {route, route}; // The route of the follower and that of the leader.
	run.infra.numRoutes = 2;
	run.trains = {brakingTrain(0.75), brakingTrain(0.5)};
	run.numTrains = 2;
	run.trainIndex = {{"L-1", 0}, {"F-1", 1}};
	const auto place = [&run](Train& train, const std::string& service, double head, double speed) {
		train.run_ = &run;
		train.serviceId = service;
		train.trainDescription = service + "-1";
		train.indexOfRoute = service == "L" ? 1 : 0;
		train.train_length = 100.0;
		train.setTrainVectorSizesFromInput(kStep + 10, false);
		train.earliestActiveTrajectoryIndex = 0;
		for (int step = 0; step <= kStep; ++step) {
			train.instant_spatial_position[static_cast<std::size_t>(step)] = head - (kStep - step) * speed;
			train.instant_train_speed[static_cast<std::size_t>(step)] = speed;
		}
	};
	Train& leader = run.trains[0];
	Train& follower = run.trains[1];
	place(leader, "L", 5000.0, 20.0);
	place(follower, "F", 4500.0, 25.0);
	MovementAuthority tail;
	tail.BSID = "S2";
	tail.AbsPosEoA = kTail;
	tail.type = AuthorityKind::TrainEnd;
	tail.typePart = AuthorityTrainEnd::Tale;
	tail.ReversedDirection = false;
	tail.TrainInfo.trainDescription = "L-1";
	tail.TrainInfo.CurrentSectionID = "S2";
	tail.TrainInfo.NextSectionID = "S3";
	tail.TrainInfo.TrainSpeed = 20.0;
	run.etcsMa = {tail};
	Section* const sections = run.infra.routes[0].sequence_of_block_sections.data();
	// The level of the route of the follower. The same sections have the other level on the route of the leader, which does not count.
	const auto useLevel = [&](int level) {
		for (int index = 0; index < 2; ++index)
			for (Section& section : run.infra.routes[static_cast<std::size_t>(index)].sequence_of_block_sections)
				section.SignallingLevel = index == 0 ? level : 7 - level;
	};
	const auto target = [&] { return follower.authorityTarget(tail, sections, 4, 2, 4500.0, 25.0, 25.0); };
	// The place after the last signal (m) where a head with its error reaches this route position.
	const auto headWithError = [](double reach, double signal = 4000.0) { return signal + (reach - 5.0 - signal) / 1.05; };

	// Level 4: the follower took step 20 with the state of the leader at the end of step 19, with its head at 4980 m.
	useLevel(4);
	SafetyMarginParts parts = follower.safetyMarginParts(leader, kStep, 4);
	QVERIFY(closeTo(parts.positionM, kOwnError + 5.0 + 0.05 * 980.0));
	QVERIFY(closeTo(parts.communicationM, 5.0));
	QVERIFY(closeTo(parts.controlM, 5.0));
	QVERIFY(closeTo(parts.emergencyM, 625.0 - 400.0 / 2.4));
	QCOMPARE_EQ(parts.constantM, 50.0);
	// With a communication delay of 3 s that state is of two steps earlier.
	run.settings.safetyMargin.communicationDelaySeconds = 3.0;
	parts = follower.safetyMarginParts(leader, kStep, 4);
	QVERIFY(closeTo(parts.positionM, kOwnError + 5.0 + 0.05 * 940.0));
	QVERIFY(closeTo(parts.communicationM, 15.0));

	// The stop target: the head and its error reach the tail of that state, after an emergency braking of the leader, less the error
	// of its position there and the delays at 25 m/s.
	double stopsAt = 0.0;
	QVERIFY(leader.predictBraking(4960.0, 20.0, 0.0, sections, 4, stopsAt, nullptr, nullptr, nullptr, 1.2));
	Train::AuthorityTarget stop = target();
	QCOMPARE_EQ(stop.speed, 0.0);
	QCOMPARE_EQ(stop.leader.step, kStep - 2);
	QVERIFY(closeTo(stop.leader.tail, kTail - 40.0));
	QVERIFY(closeTo(stop.position, headWithError(kTail - 40.0 + (stopsAt - 4960.0) - (5.0 + 0.05 * (stopsAt - 4000.0)) - 20.0)));
	QVERIFY(stop.growingMargin && stop.canCouple && !stop.insideMargin);
	run.settings.safetyMargin.communicationDelaySeconds = 1.0;
	QVERIFY(leader.predictBraking(5000.0, 20.0, 0.0, sections, 4, stopsAt, nullptr, nullptr, nullptr, 1.2));
	stop = target();
	const double margin = kTail - (5.0 + 0.05 * (stopsAt - 4000.0)) - 10.0;
	QVERIFY(closeTo(stop.position, headWithError(margin + (stopsAt - 5000.0))));

	// A follower that brakes harder in service than the leader in an emergency counts on no more than its own braking distance from
	// the speed of the leader, 100 m at 2 m/s2.
	follower.max_train_decelaration = 2.0;
	QVERIFY(closeTo(follower.safetyMarginParts(leader, kStep, 4).emergencyM, 625.0 / 4.0 - 100.0));
	double ownStop = 0.0;
	QVERIFY(follower.predictBraking(headWithError(margin), 20.0, 0.0, sections, 4, ownStop));
	QVERIFY(closeTo(target().position, headWithError(margin + (ownStop - headWithError(margin)))));
	follower.max_train_decelaration = 0.5;

	// Where the routes split ahead, a follower that is not coupled keeps its whole braking distance to the tail; a coupled one does not.
	const double absolute = headWithError(kTail - 55.0 - 5.0);
	tail.TrainInfo.NextSectionID = "other";
	QVERIFY(closeTo(target().position, absolute));
	QVERIFY(!target().canCouple);
	follower.IsTrainInFollowingMode = true;
	follower.LeadingTrainInFollowingMode = "L-1";
	QCOMPARE_EQ(target().position, stop.position);
	follower.IsTrainInFollowingMode = false;
	tail.TrainInfo.NextSectionID = "S3";

	// The speed limit at level 4: v^2 + 3.05 v = 265 m of room + 166.7 m of emergency braking of the leader + 40 m that it runs in the two
	// delays. A follower that coasts to a lower speed eases further, down to the speed of the leader, to keep room for the next signals.
	const double held = (-3.05 + std::sqrt(3.05 * 3.05 + 4 * (265.0 + 400.0 / 2.4 + 40.0))) / 2;
	QVERIFY(closeTo(follower.marginSafeSpeedLimit(4500.0, 25.0, 26.0, sections, 4, 24.0), held));
	QCOMPARE_EQ(follower.marginSafeSpeedLimit(4500.0, 25.0, 26.0, sections, 4, 0.0), 20.0);

	// Level 3, and level 4 when the pair may not couple: the state of the step before, no communication and no emergency part, and
	// the whole braking distance.
	run.settings.safetyMargin.communicationDelaySeconds = 3.0;
	for (const int level : {3, 4}) {
		useLevel(level);
		if (level == 4)
			run.settings.virtualCouplingServices = {"F"};
		parts = follower.safetyMarginParts(leader, kStep, level);
		QVERIFY(closeTo(parts.positionM, kOwnError + 5.0 + 0.05 * 980.0));
		QCOMPARE_EQ(parts.communicationM, 0.0);
		QVERIFY(closeTo(parts.controlM, 5.0));
		QCOMPARE_EQ(parts.emergencyM, 0.0);
		QVERIFY(closeTo(target().position, absolute));
		QVERIFY(!target().canCouple);
		QCOMPARE_EQ(follower.marginSafeSpeedLimit(4500.0, 25.0, 26.0, sections, 4, 24.0), 24.0);
	}

	// The leader runs on into a block of a fixed-block level. The follower stops at the signal of that block when the margin behind the
	// place where the leader would stop lies beyond it, and does not couple once it has to brake for the signal.
	run.settings.virtualCouplingServices.clear();
	run.settings.safetyMargin.communicationDelaySeconds = 1.0;
	sections[3].SignallingLevel = 0;
	QVERIFY(target().canCouple);
	stop = follower.authorityTarget(tail, sections, 4, 2, 4500.0, 45.0, 45.0);
	QVERIFY(stop.position < 5000.0 && stop.growingMargin && !stop.canCouple);
	place(leader, "L", 5900.0, 40.0);
	tail.AbsPosEoA = kTail + 900.0;
	tail.TrainInfo.TrainSpeed = 40.0;
	stop = follower.authorityTarget(tail, sections, 4, 2, 5500.0, 30.0, 30.0);
	QCOMPARE_EQ(stop.position, 6000.0);
	QVERIFY(!stop.growingMargin && !stop.canCouple);
	// Without that block both trains pass the signal at 6000 m while they brake. The error of each counts there, 5 m and 5 % of 2 km.
	sections[3].SignallingLevel = 4;
	QVERIFY(leader.predictBraking(5900.0, 40.0, 0.0, sections, 4, stopsAt, nullptr, nullptr, nullptr, 1.2));
	stop = follower.authorityTarget(tail, sections, 4, 2, 5500.0, 30.0, 30.0);
	QVERIFY(closeTo(stop.position, kTail + 900.0 - 2 * 105.0 + (stopsAt - 5900.0)));

	// Behind a standing leader the follower stops at the margin of two standing trains, and one that is closer stands where it is.
	tail.AbsPosEoA = kTail;
	place(leader, "L", 5000.0, 0.0);
	place(follower, "F", 4500.0, 0.0);
	tail.TrainInfo.TrainSpeed = 0.0;
	run.etcsMa = {tail};
	stop = follower.authorityTarget(tail, sections, 4, 2, 4500.0, 0.0, 0.0);
	QVERIFY(closeTo(stop.position, headWithError(kTail - 55.0)));
	QVERIFY(!stop.insideMargin);
	stop = follower.authorityTarget(tail, sections, 4, 2, 4780.0, 0.0, 0.0);
	QVERIFY(stop.insideMargin);
	QVERIFY(closeTo(stop.position, 4780.0 + kStopHoldbackM));
	QCOMPARE_EQ(follower.marginSafeSpeedLimit(4780.0, 0.0, 1.0, sections, 4), 0.0);
}

void TestOperationsBuilder::brakingPointSearch() {
	const auto at = [](double value, double expected) { return std::fabs(value - expected) <= 1e-6; };
	Train train = brakingTrain(1.0);
	std::vector<Section> route = brakingRoute(0.0, 10.0, 0.0);

	// Solve the braking point with the declared actual-start forward model.
	for (double targetSpeed : {0.0, 10.0}) {
		const double point = train.BrakDist_Block(30, targetSpeed, 5000, route.data(), 1);
		double end = 0.0, endSpeed = 0.0;
		// Braking point reaches its actual endpoint with admissible terminal force.
		QVERIFY(point > 0);
		QVERIFY(point < 5000);
		if (targetSpeed == 0) {
			QVERIFY(train.predictBraking(point, 30, 0, route.data(), 1, end));
			QVERIFY(at(end, 4999.998));
		} else {
			train.DrawBrakingCurve(30, targetSpeed, 5000, route.data(), 1);
			QVERIFY(train.predictBrakingPrefix(point, 30, train.BrakStep - 1, route.data(), 1, end, endSpeed));
			QVERIFY((4999.998 - end) / timestep <= targetSpeed);
			QVERIFY(brakingTargetAdmissible(train, end, endSpeed, (4999.998 - end) / timestep, route.data(), 1));
		}
		// A cutoff above the braking point keeps it and a cutoff below gives a position not below the cutoff.
		QCOMPARE_EQ(train.BrakDist_Block(30, targetSpeed, 5000, route.data(), 1, point + 50), point);
		QVERIFY(train.BrakDist_Block(30, targetSpeed, 5000, route.data(), 1, point - 50) >= point - 50);
	}

	// No braking is needed below target speed.
	QCOMPARE_EQ(train.BrakDist_Block(10, 10, 5000, route.data(), 1), 5000.0);
	QCOMPARE_EQ(train.BrakDist_Block(10, 30, 5000, route.data(), 1), 5000.0);
	std::vector<Section> later = brakingRoute(2.0, 12.0, 0.0);
	const double beforeOrigin = train.BrakDist_Block(30, 0, 100, route.data(), 1);
	// Inverse leaving route at entry retains its computed upstream coordinate.
	QVERIFY(beforeOrigin < 0);
	QVERIFY(at(train.BrakDist_Block(30, 0, 2100, later.data(), 1), beforeOrigin + 2000));

	// The braking force cannot hold the train on a steep descent: the curve runs forward and
	// leaves the route at its end.
	std::vector<Section> steep = brakingRoute(0.0, 10.0, -0.5);
	// A braking curve that leaves the route at its end gives no braking point.
	QCOMPARE_EQ(train.BrakDist_Block(30.0, 10.0, 5000.0, steep.data(), 1), -1.0);
	// 1,999 steps are not enough on a long, almost balanced slope.
	Train slow = brakingTrain(0.001);
	std::vector<Section> farRoute = brakingRoute(0.0, 100.0, -0.0044);
	// A curve that does not reach the current speed in 1,999 steps gives no braking point.
	QCOMPARE_EQ(slow.BrakDist_Block(30.0, 0.0, 50000.0, farRoute.data(), 1), -1.0);

	// The result does not depend on what the stack held before the call.
	for (const double value : {0.0, 1e30, -1e30, std::numeric_limits<double>::quiet_NaN()}) {
		poisonStack(value);
		const double start = train.BrakDist_Block(30.0, 0.0, 100.0, route.data(), 1);
		poisonStack(value);
		const double end = train.BrakDist_Block(30.0, 10.0, 5000.0, steep.data(), 1);
		// The braking point of a curve that leaves the route does not depend on the stack.
		QVERIFY(at(start, beforeOrigin));
		QCOMPARE_EQ(end, -1.0);
	}
}

// Braking phase. A route of one section with two arcs: the first from 0 km to splitKm with the gradient
// firstGradient, the second from splitKm to endKm with the gradient secondGradient.
static std::vector<Section> brakingRouteOfTwoArcs(double splitKm, double endKm, double firstGradient, double secondGradient) {
	std::vector<Section> route = brakingRoute(0.0, endKm, firstGradient);
	Section& section = route[0];
	section.arcs_in_signalling_block_section.resize(2);
	section.total_arcs = 2;
	section.arcs_in_signalling_block_section[0].endNode.X = splitKm;
	section.arcs_in_signalling_block_section[1].startNode.X = splitKm;
	section.arcs_in_signalling_block_section[1].endNode.X = endKm;
	section.arcs_in_signalling_block_section[1].gradient = secondGradient;
	section.arcs_in_signalling_block_section[1].curvature = 0.0;
	return route;
}

// Where the gradient changes from a fall to a rise just before the target, a braking run that starts earlier can end further on
// than one that starts later. The braking point is still found, for a stop, for a stop at the end of the route and for a lower
// speed, full braking from it meets the target, and a cutoff above an earlier point does not hide that point.
void TestOperationsBuilder::brakingPointAtGradientChange() {
	const double inf = std::numeric_limits<double>::infinity();
	std::vector<std::string> failures;
	int checked = 0;
	for (const double speed : {3.3, 5.0, 8.0, 12.0, 20.0})
		for (const double split : {0.9961, 0.9965, 0.9969, 0.9975, 0.9985, 0.9995})
			for (const auto& [fall, rise] : {std::pair{-0.032, 0.024}, std::pair{-0.04, 0.04}, std::pair{-0.02, 0.03}})
				for (const double endKm : {10.0, 1.0})
					for (const double targetSpeed : {0.0, 1.0}) {
						if (targetSpeed > 0 && endKm < 5)
							continue;
						++checked;
						Train train = brakingTrain(0.75);
						std::vector<Section> route = brakingRouteOfTwoArcs(split, endKm, fall, rise);
						const double target = targetSpeed > 0 ? 1000.002 : 1000.0;
						const double anchor = target - 0.002;
						const std::string where = "speed " + std::to_string(speed) + " to " + std::to_string(targetSpeed) + ", change at "
							+ std::to_string(split * 1000) + " m, " + std::to_string(fall) + "/" + std::to_string(rise) + ", route end "
							+ std::to_string(endKm * 1000) + " m: ";
						const double point = train.uncachedBrakDistBlock(speed, targetSpeed, target, route.data(), 1, inf);
						// The braking point is found and full braking from it meets the target speed by the target.
						double end = 0.0;
						if (point == -1) {
							failures.push_back(where + "no braking point");
							continue;
						}
						if (!train.predictBraking(point, speed, targetSpeed, route.data(), 1, end) || end > anchor + 1e-9) {
							failures.push_back(where + "braking from " + std::to_string(point) + " ends at " + std::to_string(end));
							continue;
						}
						// A cutoff above the braking point does not hide it.
						for (const double above : {0.01, 0.1, 1.0}) {
							const double cut = train.uncachedBrakDistBlock(speed, targetSpeed, target, route.data(), 1, point + above);
							if (cut != point) {
								failures.push_back(where + "cutoff gives " + std::to_string(cut) + " for " + std::to_string(point));
								break;
							}
						}
					}
	for (const std::string& failure : failures)
		qWarning("%s", failure.c_str());
	QCOMPARE(checked, 5 * 6 * 3 * 3);
	QVERIFY2(failures.empty(), (std::to_string(failures.size()) + " cases fail").c_str());
}

// Within a step of a run BrakDist_Block answers from the cache of the train with the result of the computation, for the
// results of that step and of the step before.
void TestOperationsBuilder::brakingStartCacheMatchesComputation() {
	const double inf = std::numeric_limits<double>::infinity();
	const auto same = [](double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; };
	Train train = brakingTrain(1.0);
	std::vector<Section> route = brakingRouteOfTwoArcs(4.9, 10.0, 0.02, -0.01);
	std::vector<Section> flat = brakingRoute(0.0, 10.0, 0.0);
	struct Query {
		double from, to, target, cutoff;
	};
	std::vector<Query> queries;
	for (double from : {0.0, 5.0, 12.5, 30.0, 36.1})
		for (double to : {0.0, 10.0, 20.0})
			for (double target : {100.0, 2500.0, 4900.0, 7000.0})
				for (double cutoff : {inf, 0.0, 3000.0})
					queries.push_back({from, to, target, cutoff});
	// Without braking the target comes back as it is, so 0 and -0 are two queries.
	queries.push_back({10.0, 10.0, 0.0, inf});
	queries.push_back({10.0, 10.0, -0.0, inf});
	const int all = static_cast<int>(queries.size());
	// Every call gives the result of the computation, bit for bit.
	const auto matches = [&](Train& probe, std::vector<Section>& sections) {
		return std::all_of(queries.begin(), queries.end(), [&](const Query& q) {
			const double start = probe.BrakDist_Block(q.from, q.to, q.target, sections.data(), 1, q.cutoff);
			return same(start, probe.uncachedBrakDistBlock(q.from, q.to, q.target, sections.data(), 1, q.cutoff));
		});
	};
	// The number of queries that the cache answers now.
	const auto held = [&](Train& probe, std::vector<Section>& sections) {
		return static_cast<int>(std::count_if(queries.begin(), queries.end(), [&](const Query& q) {
			double start = 0.0;
			return probe.stepCache.findBrakingStart({sections.data(), 1, q.from, q.to, q.target, q.cutoff}, start);
		}));
	};

	// Outside a step every call is computed and nothing is kept.
	QVERIFY(matches(train, route));
	train.stepCache.beginStep(1);
	QCOMPARE(held(train, route), 0);
	// Within a step the calls are kept, and a repeated call is answered from the cache.
	QVERIFY(matches(train, route));
	QCOMPARE(held(train, route), all);
	QVERIFY(matches(train, route));
	// The results belong to the sections of the call.
	QCOMPARE(held(train, flat), 0);
	QVERIFY(matches(train, flat));
	train.stepCache.endStep();
	QCOMPARE(held(train, route), 0);
	QVERIFY(matches(train, route));
	// The next step answers with the results of the step before.
	train.stepCache.beginStep(2);
	QCOMPARE(held(train, route), all);
	QVERIFY(matches(train, route));
	train.stepCache.endStep();
	// A step without calls leaves nothing for the step after it.
	train.stepCache.beginStep(3);
	train.stepCache.endStep();
	train.stepCache.beginStep(4);
	QCOMPARE(held(train, route), 0);
	QVERIFY(matches(train, route));
	train.stepCache.endStep();
	// A run starts at step 0, so a step that does not follow the last one drops the results. A change of the arcs, which only
	// the builders make, is then seen.
	const double before = train.uncachedBrakDistBlock(30.0, 0.0, 7000.0, route.data(), 1, inf);
	route[0].arcs_in_signalling_block_section[1].gradient = 0.03;
	QVERIFY(!same(before, train.uncachedBrakDistBlock(30.0, 0.0, 7000.0, route.data(), 1, inf)));
	train.stepCache.beginStep(0);
	QCOMPARE(held(train, route), 0);
	QVERIFY(matches(train, route));
	train.stepCache.endStep();
	// The result does not depend on the values that the signalling writes on the sections in every step, so the results of the
	// step before still hold after a change of them.
	for (Section& section : route) {
		section.code = 0;
		section.state = SignalState::Red;
		section.Occupied = true;
		section.exit_speed = 2.0;
		for (int k = 0; k < section.total_arcs; ++k) {
			Arc& arc = section.arcs_in_signalling_block_section[k];
			arc.speedInBraking = 3.0;
			arc.signalSpeedLimit = 4.0;
			arc.endNode.arcSpeedLimit = 5.0;
		}
	}
	train.stepCache.beginStep(1);
	QCOMPARE(held(train, route), all);
	QVERIFY(matches(train, route));
	train.stepCache.endStep();
}

// The braking-start cache of one train never answers for another train.
void TestOperationsBuilder::brakingStartCacheBelongsToOneTrain() {
	const double inf = std::numeric_limits<double>::infinity();
	std::vector<Section> route = brakingRoute(0.0, 10.0, 0.0);
	const TrainStepCache::BrakingQuery query{route.data(), 1, 30.0, 0.0, 5000.0, inf};
	Train strong = brakingTrain(1.0), weak = brakingTrain(0.5);
	strong.stepCache.beginStep(1);
	weak.stepCache.beginStep(1);
	const double strongStart = strong.BrakDist_Block(30.0, 0.0, 5000.0, route.data(), 1);
	const double weakStart = weak.BrakDist_Block(30.0, 0.0, 5000.0, route.data(), 1);
	// Two trains with the same query get the results of their own braking.
	QVERIFY(strongStart != weakStart);
	QCOMPARE_EQ(strongStart, strong.uncachedBrakDistBlock(30.0, 0.0, 5000.0, route.data(), 1, inf));
	QCOMPARE_EQ(weakStart, weak.uncachedBrakDistBlock(30.0, 0.0, 5000.0, route.data(), 1, inf));
	// A copy starts empty and outside a step, so a copy with another deceleration computes its own result.
	Train copy = strong;
	double start = 0.0;
	QVERIFY(!copy.stepCache.findBrakingStart(query, start));
	copy.max_train_decelaration = 0.5;
	copy.stepCache.beginStep(2);
	QVERIFY(!copy.stepCache.findBrakingStart(query, start));
	QCOMPARE_EQ(copy.BrakDist_Block(30.0, 0.0, 5000.0, route.data(), 1), weakStart);
	// An assignment empties the cache too.
	weak = strong;
	weak.max_train_decelaration = 0.5;
	weak.stepCache.beginStep(2);
	QVERIFY(!weak.stepCache.findBrakingStart(query, start));
	QCOMPARE_EQ(weak.BrakDist_Block(30.0, 0.0, 5000.0, route.data(), 1), weakStart);
	// Within a step an override of BrakDist_Block still takes the call.
	struct CountingLookup : Train {
		int calls = 0;
		double BrakDist_Block(double, double, double, Section*, int, double) override {
			++calls;
			return -1;
		}
	} counting;
	static_cast<Train&>(counting) = strong;
	counting.max_train_speed = 30.0;
	counting.stepCache.beginStep(1);
	QVERIFY(counting.needsSingleTrackReservation(1000.0, 10.0, 4000.0, route.data(), 1));
	QCOMPARE(counting.calls, 1);
}

struct BrakingRun {
	std::vector<double> position, speed;
	std::vector<int> eq;
	bool gradientExceptionClear = true; // GradientExceptionInBraking was false after every step
};

// Takes `steps` braking steps towards (targetSpeed, targetPosition) of a train that ran at `speed` and is at
// `position`, one second before. The vectors have exactly the size the steps need, with NaN in the entries that
// are not set. GradientExceptionInBraking is set before each step.
static BrakingRun brakingRun(Train& train, std::vector<Section>& route, double position, double speed,
	double targetSpeed, double targetPosition, int steps) {
	const int size = steps + 2;
	BrakingRun run;
	run.position.assign(size, std::numeric_limits<double>::quiet_NaN());
	run.speed.assign(size, std::numeric_limits<double>::quiet_NaN());
	run.eq.assign(size, 0);
	run.position[0] = position - speed * timestep;
	run.position[1] = position;
	run.speed[0] = run.speed[1] = speed;
	train.instant_spatial_position = run.position;
	train.instant_train_speed = run.speed;
	train.Xobmin = targetPosition;
	train.Vobmin = targetSpeed;
	// Every step before kept the same target.
	train.previousXob = targetPosition;
	train.previousVob = targetSpeed;
	for (int t = 2; t < size; ++t) {
		const Section& section = route[0];
		Arc arc = section.arcs_in_signalling_block_section[0];
		for (int j = 0; j < section.total_arcs; ++j) {
			const Arc& candidate = section.arcs_in_signalling_block_section[j];
			if (train.instant_spatial_position[t - 1] >= candidate.startNode.X * 1000
				&& train.instant_spatial_position[t - 1] < candidate.endNode.X * 1000)
				arc = candidate;
		}
		train.GradientExceptionInBraking = true;
		train.brakingStep(t, arc, route.data(), 1);
		run.eq[t] = train.stepBranch;
		run.gradientExceptionClear &= !train.GradientExceptionInBraking;
	}
	run.position = train.instant_spatial_position;
	run.speed = train.instant_train_speed;
	return run;
}

// The braking phase of a train whose braking curve does not reach its speed. The train has the values of
// brakingTrain(1.0) from the braking-point tests, a timestep of one second, a speed of 36.1111 m/s and a target
// speed of 16.67 m/s.
void TestOperationsBuilder::drawsBrakingCurveThatReachesSpeed() {
	const auto at = [](double value, double expected) { return std::fabs(value - expected) <= 1e-6; };
	// A curve that reaches the speed is reported as such and is stored in driving order.
	Train train = brakingTrain(1.0);
	std::vector<Section> flat = brakingRoute(0.0, 10.0, 0.0);
	// A braking curve that reaches the current speed is stored from the first step to the target.
	QVERIFY(train.DrawBrakingCurve(30.0, 0.0, 5000.0, flat.data(), 1));
	QVERIFY(train.BrakStep > 0);
	QVERIFY(train.Vbrak[0] >= 30.0);
	QVERIFY(at(train.Sbrak[train.BrakStep], 4999.998));
	QCOMPARE_EQ(train.Vbrak[train.BrakStep], 0.0);
	// A speed that does not exceed the target speed has no curve either, and the curve before it is not kept.
	// A speed below the target speed gives no braking curve and marks the curve empty.
	QVERIFY(!train.DrawBrakingCurve(10.0, 20.0, 5000.0, flat.data(), 1));
	QCOMPARE(train.BrakStep, -1);
	train.DrawBrakingCurve(30.0, 0.0, 5000.0, flat.data(), 1);
	// A speed equal to the target speed gives no braking curve and marks the curve empty.
	QVERIFY(!train.DrawBrakingCurve(20.0, 20.0, 5000.0, flat.data(), 1));
	QCOMPARE(train.BrakStep, -1);
}

struct BrakingCase {
	const char* name;
	std::vector<Section> route;
	double position, targetPosition;
	int steps;
	bool fallsBelowTarget;
};

// In the first case the target at 1673 m lies on an arc with a gradient of
// -9.62, so the curve runs forward and leaves the route, while the train is on a flat arc before it and runs
// onto the steep arc during the steps. In the second case the target lies 100 m after the start of a flat
// route: the curve needs more than 500 m, so the braking point lies before the route. In the third case the
// train is 673 m before the target and slows down below the target speed on the flat arc.
static std::vector<BrakingCase> brakingCases() {
	return {
		{"a curve that leaves the route at its end", brakingRouteOfTwoArcs(1.594, 2.0, 0.0, -9.62), 1390.28, 1673.0, 8, false},
		{"a curve that leaves the route at its start", brakingRoute(0.0, 10.0, 0.0), 50.0, 100.0, 8, false},
		{"a curve that leaves the route at its end for a train that slows down below the target speed",
			brakingRouteOfTwoArcs(1.594, 2.0, 0.0, -9.62), 1000.0, 1673.0, 22, true},
	};
}

void TestOperationsBuilder::brakingWithoutReachingSpeed_data() {
	QTest::addColumn<int>("index");
	const std::vector<BrakingCase> cases = brakingCases();
	for (int index = 0; index < static_cast<int>(cases.size()); ++index)
		QTest::newRow(cases[index].name) << index;
}

void TestOperationsBuilder::brakingWithoutReachingSpeed() {
	QFETCH(int, index);
	const double speed = 36.1111, targetSpeed = 16.67;
	std::vector<BrakingCase> cases = brakingCases();
	BrakingCase& c = cases[index];
	const int steps = c.steps;
	Train fresh = brakingTrain(1.0);
	// The curve is reported as not reaching the speed and is marked empty.
	QVERIFY(!fresh.DrawBrakingCurve(speed, targetSpeed, c.targetPosition, c.route.data(), 1));
	QCOMPARE(fresh.BrakStep, -1);

	// A reachable curve was drawn before: nothing of it is read, and it is not kept.
	Train earlier = brakingTrain(1.0);
	std::vector<Section> flat = brakingRoute(0.0, 10.0, 0.0);
	// A reachable curve is drawn first.
	QVERIFY(earlier.DrawBrakingCurve(30.0, 0.0, 5000.0, flat.data(), 1));
	QVERIFY(earlier.BrakStep > 0);
	// The curve after it is reported as not reaching the speed and is marked empty.
	QVERIFY(!earlier.DrawBrakingCurve(speed, targetSpeed, c.targetPosition, c.route.data(), 1));
	QCOMPARE(earlier.BrakStep, -1);

	Train withoutCurve = brakingTrain(1.0);
	const BrakingRun reference = brakingRun(withoutCurve, c.route, c.position, speed, targetSpeed, c.targetPosition, steps);
	Train withCurve = brakingTrain(1.0);
	withCurve.DrawBrakingCurve(30.0, 0.0, 5000.0, flat.data(), 1);
	const BrakingRun run = brakingRun(withCurve, c.route, c.position, speed, targetSpeed, c.targetPosition, steps);
	// The steps do not depend on the curve that was drawn before.
	QCOMPARE(run.position, reference.position);
	QCOMPARE(run.speed, reference.speed);

	// Each step is the step of full braking: the deceleration is the full braking force plus the
	// resistances, divided by the mass with its mass factor, and the train moves by the mean speed.
	bool followsFullBraking = true, boundHolds = true, setOnlyWhereComputed = true;
	for (int t = 1; t < steps + 2; ++t) {
		const double moved = run.position[t] - run.position[t - 1];
		boundHolds &= moved >= 0.0 && moved <= std::max(run.speed[t - 1], run.speed[t]) * timestep + 1e-9;
		if (t < 2)
			continue;
		const double mass = withoutCurve.total_train_mass * withoutCurve.massFactor;
		const Arc* arc = nullptr;
		for (int j = 0; j < c.route[0].total_arcs; ++j) {
			const Arc& candidate = c.route[0].arcs_in_signalling_block_section[j];
			if (run.position[t - 1] >= candidate.startNode.X * 1000 && run.position[t - 1] < candidate.endNode.X * 1000)
				arc = &candidate;
		}
		if (arc == nullptr)
			arc = &c.route[0].arcs_in_signalling_block_section[0];
		const double deceleration = (mass * withoutCurve.max_train_decelaration
										+ withoutCurve.total_train_resistances(run.speed[t - 1], arc->gradient, arc->curvature))
			/ mass;
		const double expectedSpeed = std::max(0.0, run.speed[t - 1] - deceleration * timestep);
		followsFullBraking &= std::fabs(run.speed[t] - expectedSpeed) <= 1e-9
			&& std::fabs(run.position[t] - (run.position[t - 1] + (run.speed[t - 1] + expectedSpeed) / 2 * timestep)) <= 1e-9;
		setOnlyWhereComputed &= std::isfinite(run.position[t]) && std::isfinite(run.speed[t]);
	}
	QVERIFY2(followsFullBraking, "position and speed follow the step of full braking");
	// A train moves forward by no more than its larger speed times the step and the step keeps the position before it.
	QVERIFY(boundHolds);
	QCOMPARE_EQ(run.position[1], c.position);
	QCOMPARE_EQ(run.speed[1], speed);
	// Every step is computed.
	QVERIFY(setOnlyWhereComputed);
	QVERIFY(std::isfinite(run.position[0]));
	QVERIFY(std::isfinite(run.position[1]));
	// A step without curve clears the gradient exception, also below the target speed.
	QVERIFY(run.gradientExceptionClear);
	QVERIFY(!c.fallsBelowTarget || run.speed[steps + 1] < targetSpeed);
	// The step is marked as a step without curve.
	QCOMPARE(run.eq[2], 54);
}

// Values of single steps of the two cases, computed with the formula of the step.
void TestOperationsBuilder::brakingStepValues() {
	const auto at = [](double value, double expected) { return std::fabs(value - expected) <= 1e-6; };
	const double speed = 36.1111, targetSpeed = 16.67;
	{
		std::vector<Section> route = brakingRouteOfTwoArcs(1.594, 2.0, 0.0, -9.62);
		Train train = brakingTrain(1.0);
		const BrakingRun run = brakingRun(train, route, 1390.28, speed, targetSpeed, 1673.0, 8);
		// First step of the case with the curve that leaves the route at its end, on the flat arc.
		QVERIFY(at(run.speed[2], 34.934396));
		QVERIFY(at(run.position[2], 1425.802748));
		// Step of the same case on the steep arc, where the train gains speed.
		QVERIFY(at(run.speed[9], 113.485645));
		QVERIFY(at(run.position[9], 1685.336327));
	}
	{
		std::vector<Section> route = brakingRoute(0.0, 10.0, 0.0);
		Train train = brakingTrain(1.0);
		const BrakingRun run = brakingRun(train, route, 50.0, speed, targetSpeed, 100.0, 8);
		// First step of the case with the braking point before the route.
		QVERIFY(at(run.speed[2], 34.934396));
		QVERIFY(at(run.position[2], 85.522748));
		Train search = brakingTrain(1.0);
		QVERIFY2(search.BrakDist_Block(speed, targetSpeed, 100.0, route.data(), 1) < 50.0,
			"the braking-point search gives a braking point before the train for the second case");
	}
}

// No arc ends between two positions inside one arc. The braking distance and the acceleration time then take the gradient and
// curvature of that arc, as over the stretch to its end, and those of a flat and straight track beyond the arcs.
void TestOperationsBuilder::stretchInsideOneArcTakesItsGradient() {
	std::vector<Section> route = brakingRouteOfTwoArcs(1.0, 2.0, 0.002, 0.01);
	route[0].arcs_in_signalling_block_section[1].curvature = 800.0;
	std::vector<Section> flat = brakingRoute(0.0, 1.0, 0.0);
	Train train = brakingTrain(1.0);
	train.velocityIntervals = 1;
	train.Vub[0] = 100.0;
	train.C0[0] = 200000.0;
	const double braking = train.BrakingDistanceFastComputation(20.0, 0.0, 1200.0, 1500.0, route.data(), 1);
	// Inside the second arc the braking distance is that over the stretch to the end of the arc, not that of the first arc.
	QVERIFY(std::isfinite(braking));
	QCOMPARE_EQ(braking, train.BrakingDistanceFastComputation(20.0, 0.0, 1200.0, 2000.0, route.data(), 1));
	QCOMPARE_NE(braking, train.BrakingDistanceFastComputation(20.0, 0.0, 0.0, 1000.0, route.data(), 1));
	// Beyond the arcs it is that of a flat and straight arc.
	QCOMPARE_EQ(train.BrakingDistanceFastComputation(20.0, 0.0, 2500.0, 2600.0, route.data(), 1),
		train.BrakingDistanceFastComputation(20.0, 0.0, 0.0, 1000.0, flat.data(), 1));
	const double accelerating = train.AccelerationTimeFollowingMode(5.0, 10.0, 1200.0, 1500.0, route.data(), 1);
	// The acceleration time follows the same arcs.
	QVERIFY(std::isfinite(accelerating));
	QCOMPARE_GT(accelerating, 0.0);
	QCOMPARE_EQ(accelerating, train.AccelerationTimeFollowingMode(5.0, 10.0, 1200.0, 2000.0, route.data(), 1));
	QCOMPARE_EQ(train.AccelerationTimeFollowingMode(5.0, 10.0, 2500.0, 2600.0, route.data(), 1),
		train.AccelerationTimeFollowingMode(5.0, 10.0, 0.0, 1000.0, flat.data(), 1));
}

// The routes of the inverse braking steps: one arc that is flat, rises or falls, and two arcs that change the gradient
// at 4.99 km, each without and with curvature.
static std::vector<std::vector<Section>> inverseBrakingRoutes() {
	std::vector<std::vector<Section>> routes;
	for (double gradient : {0.0, 0.005, -0.005})
		routes.push_back(brakingRoute(0, 10, gradient));
	for (const auto& gradients : {std::pair<double, double>{0, 0.005}, {0.005, 0}, {0, -0.005}, {-0.005, 0}}) {
		auto route = brakingRouteOfTwoArcs(4.99, 10, gradients.first, gradients.second);
		routes.push_back(route);
		route[0].arcs_in_signalling_block_section[0].curvature = 500;
		route[0].arcs_in_signalling_block_section[1].curvature = 1000;
		routes.push_back(route);
	}
	return routes;
}

void TestOperationsBuilder::inverseStepsSolveForwardModel_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(inverseBrakingRoutes().size()); ++index)
		QTest::newRow(("route " + std::to_string(index)).c_str()) << index;
}

// Fractions shift the entry coordinate, not a linearly interpolated nonlinear flow.
void TestOperationsBuilder::inverseStepsSolveForwardModel() {
	QFETCH(int, index);
	const std::size_t routeIndex = static_cast<std::size_t>(index);
	std::vector<std::vector<Section>> routes = inverseBrakingRoutes();
	auto& route = routes[routeIndex];
	Train native = brakingTrain(1);
	QVERIFY2(native.DrawBrakingCurve(30, 0, 5000, route.data(), 1), "actual-start inverse is drawable");
	if (native.BrakStep < 0)
		return;
	for (int k = 0; k < native.BrakStep; ++k) {
		const double head = native.Sbrak[k], speed = native.Vbrak[k];
		const Arc* arc = native.brakingArc(head, route.data(), 1);
		// Every inverse native step solves the actual-start forward equation.
		if (arc == nullptr)
			QFAIL("every inverse native step solves the actual-start forward equation");
		QVERIFY(near(native.Vbrak[k + 1], native.brakingCurveSpeed(speed, *arc)));
		QVERIFY(near(native.Sbrak[k + 1], head + native.Vbrak[k + 1] * timestep));
	}
	for (double fraction : {0.0, 0.35, 0.8}) {
		Train train = brakingTrain(1);
		train.Sbrak = native.Sbrak;
		train.Vbrak = native.Vbrak;
		train.BrakStep = native.BrakStep;
		train.counter = 1;
		const int k = routeIndex < 3 ? 3 : std::max(0, native.BrakStep - 6);
		const double speed = native.Vbrak[k];
		const double head = native.Sbrak[k] - fraction * speed * timestep;
		train.instant_spatial_position = {head - speed, head, -1};
		train.instant_train_speed = {speed, speed, -1};
		train.Xobmin = 5000;
		train.Vobmin = 0;
		train.previousXob = 5000;
		train.previousVob = 0;
		bool stopped = false;
		for (int step = 0; step < 100; ++step) {
			const double oldHead = train.instant_spatial_position[1], oldSpeed = train.instant_train_speed[1];
			const Arc* arc = train.brakingArc(oldHead, route.data(), 1);
			if (arc == nullptr)
				QFAIL("feasible continuation remains on route");
			const double minimum = train.brakingCurveSpeed(oldSpeed, *arc);
			const double maximum = std::max(0.0, oldSpeed + (train.tractiveEffort(oldSpeed) - train.total_train_resistances(oldSpeed, arc->gradient, arc->curvature)) / (train.total_train_mass * train.massFactor) * timestep);
			train.brakingStep(2, *arc, route.data(), 1);
			const double nextHead = train.instant_spatial_position[2], nextSpeed = train.instant_train_speed[2];
			std::ostringstream context;
			context.precision(17);
			context << "route=" << routeIndex << " fraction=" << fraction << " step=" << step << " head=" << oldHead
					<< " speed=" << oldSpeed << " next=" << nextHead << "/" << nextSpeed << " eq=" << train.stepBranch;
			QVERIFY2(train.stepBranch != 54, ("feasible continuation does not take late fallback: " + context.str()).c_str());
			const std::string bounds = "actual-speed force, full subsequent model steps and right-endpoint distance: " + context.str();
			QVERIFY2(nextSpeed >= minimum - 1e-9, bounds.c_str());
			QVERIFY2(nextSpeed <= maximum + 1e-9, bounds.c_str());
			QVERIFY2(near(nextHead, oldHead + nextSpeed * timestep), bounds.c_str());
			QVERIFY2(nextHead >= oldHead, bounds.c_str());
			QVERIFY2(nextHead <= 5000, bounds.c_str());
			QVERIFY2(step == 0 || near(nextSpeed, minimum), bounds.c_str());
			// Continuation leaves prior samples immutable.
			QCOMPARE_EQ(train.instant_spatial_position[1], oldHead);
			QCOMPARE_EQ(train.instant_train_speed[1], oldSpeed);
			if (nextSpeed == 0) {
				QVERIFY2(near(nextHead, 4999.998), ("native/non-grid complete stop retains real anchor: " + context.str()).c_str());
				stopped = true;
				break;
			}
			train.instant_spatial_position[1] = nextHead;
			train.instant_train_speed[1] = nextSpeed;
		}
		QVERIFY2(stopped, "feasible native/non-grid continuation completes its stop");
	}
}

// The old downstream-sampled state is genuinely late under the corrected flow.
void TestOperationsBuilder::lateNativeStateUsesFallback() {
	auto route = brakingRouteOfTwoArcs(4.99, 10, 0, 0.005);
	Train train = brakingTrain(1);
	const double head = 4989.1453539500844, speed = 5.4322173106653109;
	double end = 0.0;
	// Old native state is late for the actual-start right-endpoint flow.
	QVERIFY(train.predictBraking(head, speed, 0, route.data(), 1, end));
	QVERIFY(end > 4999.998);
	const auto run = brakingRun(train, route, head, speed, 0, 5000, 6);
	// Separate legacy late-target mean-position fallback is unchanged.
	QCOMPARE(run.eq[2], 54);
	QVERIFY(near(run.position.back(), 5002.9173234323098));
	QCOMPARE_EQ(run.speed.back(), 0.0);
}

// A train braking at 0.25 m/s2 gains speed on a fall of 4 % that ends 10.04 m ahead of it, before a rise of 4 %. Its target, the
// end of a train ahead, lies 1 mm short of where its braking curve stops, so that no plan reaches it and every step is a full
// braking step. Advancing by the mean of the old and the new speed on the fall keeps it there longer, where it gains more speed,
// so that it would stop about 11 m further on than its braking curve.
void TestOperationsBuilder::trainAheadFallbackStaysOnCurve() {
	auto route = brakingRouteOfTwoArcs(1.0, 10.0, -0.04, 0.04);
	Train train = brakingTrain(0.25);
	const double head = 989.96, speed = 10.0;
	double end = 0.0;
	QVERIFY(train.predictBraking(head, speed, 0, route.data(), 1, end));
	QVERIFY(end > 1000.0);
	train.stopsForTrainAhead = true;
	const auto run = brakingRun(train, route, head, speed, 0, end + 0.002 - 0.001, 120);
	QCOMPARE(run.eq[2], 54);
	QCOMPARE_EQ(run.speed.back(), 0.0);
	QVERIFY2(run.position.back() <= end + 1e-9,
		("stops at " + std::to_string(run.position.back()) + ", its braking curve at " + std::to_string(end)).c_str());
}

// The terminal vertical step and a duplicate zero-speed state require no geometry snap.
void TestOperationsBuilder::zeroSpeedTerminalsKeepCoordinate() {
	auto route = brakingRoute(0, 10, 0);
	Train train = brakingTrain(1);
	const auto run = brakingRun(train, route, 4999.998, 0.35, 0, 5000, 2);
	// Vertical and degenerate zero-speed terminals retain their coordinate.
	QCOMPARE_EQ(run.speed[2], 0.0);
	QCOMPARE_EQ(run.speed[3], 0.0);
	QCOMPARE_EQ(run.position[2], 4999.998);
	QCOMPARE_EQ(run.position[3], 4999.998);
}

// A changed target is redrawn from the actual state, never from a rewritten past.
void TestOperationsBuilder::changedLateTargetKeepsHistory() {
	auto route = brakingRoute(0, 10, 0);
	Train train = brakingTrain(1);
	train.previousXob = 5000;
	train.previousVob = 0;
	train.Xobmin = 4500;
	train.Vobmin = 0;
	train.counter = 1;
	train.instant_spatial_position = {4780, 4800, -1};
	train.instant_train_speed = {20, 20, -1};
	train.brakingStep(2, route[0].arcs_in_signalling_block_section[0], route.data(), 1);
	// Changed late target preserves immutable history and fallback.
	QCOMPARE(train.stepBranch, 54);
	QCOMPARE_EQ(train.instant_spatial_position[1], 4800.0);
	QCOMPARE_EQ(train.instant_train_speed[1], 20.0);
	QVERIFY(train.instant_spatial_position[2] > 4800);
}

// Fold and nonfinite branches are rejected explicitly, not selected by root order.
void TestOperationsBuilder::rejectsInvalidInverseBranches() {
	auto route = brakingRoute(0, 10, 0);
	Train train = brakingTrain(1);
	double head = 0.0, speed = 0.0;
	QVERIFY2(!train.inverseBrakingStep(5000, std::numeric_limits<double>::quiet_NaN(), route.data(), 1, head, speed),
		"nonfinite inverse is rejected");
	QVERIFY2(!train.inverseBrakingStep(5000, 10000, route.data(), 1, head, speed), "missing inverse branch is rejected");
}

// Exercise the linear inverse independently of aerodynamic quadratic terms.
void TestOperationsBuilder::linearInverseSolvesActualStartStep() {
	struct ConstantResistanceTrain : Train {
		double total_train_resistances(double, double gradient, double curvature) override {
			return gradient_resistances(gradient) + curvature_resistances(curvature);
		}
	};
	ConstantResistanceTrain train;
	static_cast<Train&>(train) = brakingTrain(1);
	auto route = brakingRoute(0, 100, 0);
	double head = 0.0, speed = 0.0;
	// Zero-quadratic inverse solves the linear actual-start step.
	QVERIFY(train.inverseBrakingStep(5000, 10, route.data(), 1, head, speed));
	QCOMPARE_EQ(head, 4990.0);
	QCOMPARE_EQ(speed, 11.0);
	Train quadratic = brakingTrain(1);
	QVERIFY2(!quadratic.inverseBrakingStep(30000, 10000, route.data(), 1, head, speed),
		"quadratic branch beyond its maximum has no admissible inverse");
}

// A real non-monotone inverse branch dips below its positive target speed,
// then recovers on a descent. Reaching the limit early is not sufficient:
// the remaining descent cannot hold it even with full braking.
void TestOperationsBuilder::nonMonotoneInverseRecovers() {
	auto route = brakingRouteOfTwoArcs(4.9, 10, 0.02, -0.2);
	Train train = brakingTrain(1);
	QVERIFY2(train.DrawBrakingCurve(35, 15, 5000, route.data(), 1), "non-monotone native inverse reaches its upstream speed");
	if (train.BrakStep < 0)
		return;
	const double minimum = *std::min_element(train.Vbrak.begin(), train.Vbrak.begin() + train.BrakStep + 1);
	bool exactModel = true, recovers = false;
	for (int k = 0; k < train.BrakStep; ++k) {
		const Arc* arc = train.brakingArc(train.Sbrak[k], route.data(), 1);
		exactModel &= arc && near(train.Vbrak[k + 1], train.brakingCurveSpeed(train.Vbrak[k], *arc))
			&& near(train.Sbrak[k + 1], train.Sbrak[k] + train.Vbrak[k + 1] * timestep);
		recovers |= train.Vbrak[k + 1] > train.Vbrak[k];
	}
	const double point = train.BrakDist_Block(35, 15, 5000, route.data(), 1);
	double firstLimitHead = 0.0;
	const bool early = train.predictBraking(train.Sbrak[0], train.Vbrak[0], 15, route.data(), 1, firstLimitHead);
	const auto& descent = route[0].arcs_in_signalling_block_section[1];
	const double holdingMinimum = train.brakingCurveSpeed(15, descent);
	// Native non-monotone branch obeys actual model, but the remaining descent cannot hold its target speed.
	QVERIFY(exactModel);
	QVERIFY(minimum < 15);
	QVERIFY(recovers);
	QVERIFY(early);
	QVERIFY(firstLimitHead < 4999.998);
	QVERIFY(holdingMinimum > 15);
	// Valid non-monotone target is not silently omitted by the braking-point producer.
	QVERIFY(point >= 0);
	QVERIFY(point <= train.Sbrak[0] + 35 * timestep);
	for (double fraction : {0.0, 0.35, 0.8}) {
		Train live = brakingTrain(1);
		live.Sbrak = train.Sbrak;
		live.Vbrak = train.Vbrak;
		live.BrakStep = train.BrakStep;
		live.counter = 1;
		const double startSpeed = train.Vbrak[0], start = train.Sbrak[0] - fraction * startSpeed * timestep;
		live.instant_spatial_position = {start - startSpeed, start, -1};
		live.instant_train_speed = {startSpeed, startSpeed, -1};
		live.previousXob = 5000;
		live.previousVob = 15;
		live.Xobmin = 5000;
		live.Vobmin = 15;
		bool reached = false, below = false, recovered = false;

		for (int step = 0; step < 100; ++step) {
			const double oldHead = live.instant_spatial_position[1], oldSpeed = live.instant_train_speed[1];
			const Arc* arc = live.brakingArc(oldHead, route.data(), 1);
			if (!arc) break;
			const double lower = live.brakingCurveSpeed(oldSpeed, *arc);
			const double upper = std::max(0.0, oldSpeed + (live.tractiveEffort(oldSpeed) - live.total_train_resistances(oldSpeed, arc->gradient, arc->curvature)) / (live.total_train_mass * live.massFactor) * timestep);
			live.brakingStep(2, *arc, route.data(), 1);
			const double nextHead = live.instant_spatial_position[2], nextSpeed = live.instant_train_speed[2];
			std::ostringstream context;
			context.precision(17);
			context << "fraction=" << fraction << " step=" << step << " old=" << oldHead << "/" << oldSpeed << " next=" << nextHead << "/" << nextSpeed << " eq=" << live.stepBranch;
			const bool terminal = near(nextHead, 4999.998) && nextSpeed > 0 && nextSpeed <= 15;
			const std::string plan = "positive endpoint plan obeys full prefix and admissible terminal force: " + context.str();
			QVERIFY2(live.stepBranch != 54, plan.c_str());
			QVERIFY2(nextSpeed >= lower - 1e-9, plan.c_str());
			QVERIFY2(nextSpeed <= upper + 1e-9, plan.c_str());
			QVERIFY2(nextHead >= oldHead, plan.c_str());
			QVERIFY2(nextHead <= 5000, plan.c_str());
			QVERIFY2(near(nextHead, oldHead + nextSpeed * timestep), plan.c_str());
			QVERIFY2(step == 0 || terminal || near(nextSpeed, lower), plan.c_str());
			// Positive continuation keeps history immutable.
			QCOMPARE_EQ(live.instant_spatial_position[1], oldHead);
			QCOMPARE_EQ(live.instant_train_speed[1], oldSpeed);
			below |= nextSpeed < 15;
			recovered |= below && nextSpeed > oldSpeed;
			if (terminal) {
				reached = true;
				break;
			}
			if (nextHead > 5000 || nextSpeed == 0)
				break;
			live.instant_spatial_position[1] = nextHead;
			live.instant_train_speed[1] = nextSpeed;
		}
		// Native/non-grid non-monotone plan retains target through real recovery.
		QVERIFY(reached);
		QVERIFY(below);
		QVERIFY(recovered);
	}
}

// Native inverse states and non-grid entry must obey actual-start force sampling.
// The pre-reuse linear lookup and predictor bodies are kept as exact differential references.
struct LinearBrakingReference : Train {
	const Arc* brakingArc(double head, Section* sections, int count) const {
		for (int b = 0; b < count; ++b)
			for (int j = 0; j < sections[b].total_arcs; ++j) {
				const Arc& arc = sections[b].arcs_in_signalling_block_section[j];
				if (head >= arc.startNode.X * 1000 && head < arc.endNode.X * 1000)
					return &arc;
			}
		return nullptr;
	}

	bool predictBraking(double head, double speed, double targetSpeed, Section* sections, int count,
		double& end, std::vector<double>* positions = nullptr, std::vector<double>* speeds = nullptr) {
		for (int step = 0; step < 1999; ++step) {
			end = head; // An above-target route exit can reject a shooting bracket, never validate a plan.
			if (!std::isfinite(head) || !std::isfinite(speed) || speed < 0)
				return false;
			if (positions) {
				positions->push_back(head);
				speeds->push_back(speed);
			}
			if (speed <= targetSpeed) {
				end = head;
				return true;
			}
			const Arc* arc = brakingArc(head, sections, count);
			if (!arc)
				return false;
			speed = brakingCurveSpeed(speed, *arc);
			head += speed * timestep;
		}
		return false;
	}

	bool predictBrakingPrefix(double head, double speed, int steps, Section* sections, int count,
		double& end, double& endSpeed, std::vector<double>* positions = nullptr, std::vector<double>* speeds = nullptr) {
		if (steps < 0 || steps >= 1999)
			return false;
		for (int step = 0; step <= steps; ++step) {
			end = head;
			endSpeed = speed;
			if (!std::isfinite(head) || !std::isfinite(speed) || speed < 0)
				return false;
			if (positions) {
				positions->push_back(head);
				speeds->push_back(speed);
			}
			if (step == steps)
				return true;
			const Arc* arc = brakingArc(head, sections, count);
			if (!arc)
				return false;
			speed = brakingCurveSpeed(speed, *arc);
			head += speed * timestep;
		}
		return false;
	}
};

void TestOperationsBuilder::brakingLookupMatchesLinearReference() {
	Train train = brakingTrain(1);
	LinearBrakingReference reference;
	static_cast<Train&>(reference) = train;
	const auto exact = [](double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; };
	const auto exactVector = [](const std::vector<double>& a, const std::vector<double>& b) {
		return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
	};
	// A failed check ends this function only, so each call is followed by QTest::currentTestFailed().
	const auto compare = [&](std::vector<Section>& route, double head, double speed, int steps) {
		Section* sections = route.data();
		const int count = static_cast<int>(route.size());
		double end = -123, oldEnd = end, endSpeed = -456, oldSpeed = endSpeed;
		std::vector<double> positions{-123}, speeds{-456}, oldPositions = positions, oldSpeeds = speeds;
		bool result = train.predictBraking(head, speed, 0, sections, count, end, &positions, &speeds);
		bool oldResult = reference.predictBraking(head, speed, 0, sections, count, oldEnd, &oldPositions, &oldSpeeds);
		// Complete predictor equals old linear reference, including partial arrays and failure endpoint.
		QCOMPARE(result, oldResult);
		QVERIFY(exact(end, oldEnd));
		QVERIFY(exactVector(positions, oldPositions));
		QVERIFY(exactVector(speeds, oldSpeeds));
		end = oldEnd = -123;
		positions = oldPositions = {-123};
		speeds = oldSpeeds = {-456};
		result = train.predictBrakingPrefix(head, speed, steps, sections, count, end, endSpeed, &positions, &speeds);
		oldResult = reference.predictBrakingPrefix(head, speed, steps, sections, count, oldEnd, oldSpeed, &oldPositions, &oldSpeeds);
		// Fixed prefix equals old linear reference, including validation and failure outputs.
		QCOMPARE(result, oldResult);
		QVERIFY(exact(end, oldEnd));
		QVERIFY(exact(endSpeed, oldSpeed));
		QVERIFY(exactVector(positions, oldPositions));
		QVERIFY(exactVector(speeds, oldSpeeds));
		result = train.predictBraking(head, speed, 15, sections, count, end);
		oldResult = reference.predictBraking(head, speed, 15, sections, count, oldEnd);
		// Positive completion without vectors equals linear reference.
		QCOMPARE(result, oldResult);
		QVERIFY(exact(end, oldEnd));
		result = train.predictBrakingPrefix(head, speed, steps, sections, count, end, endSpeed);
		oldResult = reference.predictBrakingPrefix(head, speed, steps, sections, count, oldEnd, oldSpeed);
		// Prefix without vectors equals linear reference.
		QCOMPARE(result, oldResult);
		QVERIFY(exact(end, oldEnd));
		QVERIFY(exact(endSpeed, oldSpeed));
		// Walks from a copy of a cursor that looked up a head before, at or beyond the start equal the linear reference.
		for (double seedHead : {head - 25, head, head + 25}) {
			Train::BrakingArcCursor from;
			from.find(seedHead, sections, count);
			end = oldEnd = -123;
			positions = oldPositions = {-123};
			speeds = oldSpeeds = {-456};
			result = train.predictBraking(head, speed, 0, sections, count, end, &positions, &speeds, &from);
			oldResult = reference.predictBraking(head, speed, 0, sections, count, oldEnd, &oldPositions, &oldSpeeds);
			QCOMPARE(result, oldResult);
			QVERIFY(exact(end, oldEnd));
			QVERIFY(exactVector(positions, oldPositions));
			QVERIFY(exactVector(speeds, oldSpeeds));
			result = train.predictBrakingPrefix(head, speed, steps, sections, count, end, endSpeed, nullptr, nullptr, &from);
			oldResult = reference.predictBrakingPrefix(head, speed, steps, sections, count, oldEnd, oldSpeed);
			QCOMPARE(result, oldResult);
			QVERIFY(exact(end, oldEnd));
			QVERIFY(exact(endSpeed, oldSpeed));
		}
	};
	// An earlier-listed future-start overlap must interrupt reuse of the later-listed arc.
	auto overlap = brakingRouteOfTwoArcs(0.06, 0.1, 0.02, -0.005);
	overlap[0].arcs_in_signalling_block_section[0].startNode.X = 0.03;
	overlap[0].arcs_in_signalling_block_section[1].startNode.X = 0;
	double upper = 0.0;
	// Reuse ends at earlier-listed future start, not selected overlapping arc end.
	QVERIFY(train.brakingArc(10, overlap.data(), 1, &upper) == reference.brakingArc(10, overlap.data(), 1));
	QCOMPARE_EQ(upper, 30.0);
	double lookupHead = 0, safeUpper = 0;
	const Arc* reused = nullptr;
	for (double head : {10.0, std::nextafter(30.0, 0.0), 30.0, 45.0, std::nextafter(60.0, 0.0), 60.0, 80.0, 10.0, 100.0}) {
		if (!reused || head < lookupHead || !(head < safeUpper)) {
			reused = train.brakingArc(head, overlap.data(), 1, &safeUpper);
			lookupHead = head;
		}
		QVERIFY2(reused == reference.brakingArc(head, overlap.data(), 1),
			"safe interval keeps exact first match across overlap, boundary and backward movement");
	}
	// Advance through multiple sections before an earlier-listed future arc takes precedence.
	std::vector<Section> forward{
		brakingRoute(0.10, 0.12, 0.02)[0],
		brakingRoute(0.13, 0.125, 0.02)[0], // Invalid interval still contributes its future start.
		brakingRoute(0, 0.01, -0.005)[0],
		Section{},
		brakingRoute(0.01, 0.02, 0.02)[0],
		brakingRoute(0.02, 0.04, -0.005)[0],
		brakingRoute(0.05, 0.08, 0.02)[0], // A gap forces conservative restart and later recovery.
		brakingRoute(0.08, 0.16, -0.005)[0]};
	forward[3].total_arcs = 0;
	Train::BrakingArcCursor cursor;
	for (double head : {0.0, 10.0, 20.0, 35.0, 40.0, 50.0, 80.0,
			 std::nextafter(100.0, 0.0), 100.0, 119.0, 120.0, 130.0, 150.0, 160.0,
			 50.0, 20.0, 10.0, 0.0, 150.0}) {
		double cursorUpper = 0.0, linearUpper = std::numeric_limits<double>::infinity();
		const Arc* linear = reference.brakingArc(head, forward.data(), static_cast<int>(forward.size()));
		for (const Section& section : forward) {
			bool found = false;
			for (int j = 0; j < section.total_arcs; ++j) {
				const Arc& arc = section.arcs_in_signalling_block_section[j];
				if (&arc == linear) {
					linearUpper = std::min(linearUpper, arc.endNode.X * 1000);
					found = true;
					break;
				}
				if (arc.startNode.X * 1000 > head)
					linearUpper = std::min(linearUpper, arc.startNode.X * 1000);
			}
			if (found) break;
		}
		// Forward cursor and safe upper equal linear lookup across jumps, gaps, invalid arcs and backtracking.
		QVERIFY(cursor.find(head, forward.data(), static_cast<int>(forward.size()), &cursorUpper) == linear);
		QVERIFY(exact(cursorUpper, linearUpper));
		// One-off lookup retains exact safe upper including no match.
		QVERIFY(train.brakingArc(head, forward.data(), static_cast<int>(forward.size()), &upper) == linear);
		QVERIFY(exact(upper, linearUpper));
	}
	std::vector<Section> shortArcs;
	for (int k = 0; k < 80; ++k)
		shortArcs.push_back(brakingRoute(k * 0.002, (k + 1) * 0.002, k % 2 ? -0.005 : 0.02)[0]);
	std::vector<std::vector<Section>> routes{brakingRouteOfTwoArcs(0.03, 0.1, 0.02, -0.005), overlap, forward, shortArcs};
	auto gap = routes[0];
	gap[0].arcs_in_signalling_block_section[1].startNode.X = 0.04;
	routes.push_back(gap);
	// First-match order also holds across sections whose coordinate order differs.
	std::vector<Section> crossSection{brakingRoute(0.03, 0.06, 0.02)[0], brakingRoute(0, 0.1, -0.005)[0]};
	routes.push_back(crossSection);
	for (auto& route : routes)
		for (double head : {-1.0, 0.0, 10.0, std::nextafter(30.0, 0.0), 30.0, 35.0, 40.0, 60.0, 100.0})
			for (int steps : {-1, 0, 1, 12, 1998, 1999}) {
				compare(route, head, 30, steps);
				if (QTest::currentTestFailed())
					return;
			}
	compare(overlap, 10, 0, 12);
	if (QTest::currentTestFailed())
		return;
	compare(overlap, 10, -1, 12);
	if (QTest::currentTestFailed())
		return;
	compare(overlap, std::numeric_limits<double>::quiet_NaN(), 30, 12);
	if (QTest::currentTestFailed())
		return;
	compare(overlap, 10, std::numeric_limits<double>::infinity(), 12);
	if (QTest::currentTestFailed())
		return;
	// The existing positive-target inverse really dips below its ceiling and recovers.
	auto recovery = brakingRouteOfTwoArcs(4.9, 10, 0.02, -0.2);
	QVERIFY2(train.DrawBrakingCurve(35, 15, 5000, recovery.data(), 1), "differential positive prefix uses native recovery fixture");
	if (train.BrakStep < 0)
		return;
	compare(recovery, train.Sbrak[0], train.Vbrak[0], train.BrakStep - 1);
	if (QTest::currentTestFailed())
		return;
	std::vector<double> positions, speeds;
	double end = 0.0, endSpeed = 0.0;
	bool below = false, recovered = false;
	const bool predicted = train.predictBrakingPrefix(train.Sbrak[0], train.Vbrak[0], train.BrakStep - 1,
		recovery.data(), 1, end, endSpeed, &positions, &speeds);
	for (std::size_t k = 1; k < speeds.size(); ++k) {
		below |= speeds[k] < 15;
		recovered |= below && speeds[k] > speeds[k - 1];
	}
	// Exact differential prefix includes below-ceiling gradient recovery.
	QVERIFY(predicted);
	QVERIFY(below);
	QVERIFY(recovered);
}

// The backward cursor of the inverse braking walk finds the arc of brakingArc for every position, on both routes of a scene and
// on routes whose arcs overlap, leave gaps, are listed out of order or hold empty and invalid intervals.
void TestOperationsBuilder::backwardBrakingCursorMatchesLookup() {
	const double inf = std::numeric_limits<double>::infinity(), nan = std::numeric_limits<double>::quiet_NaN();
	const auto same = [](double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; };
	Train train = brakingTrain(1.0);
	// Looks up the heads in their order with cursor; true when every lookup gives the arc of brakingArc.
	const auto walk = [&train](Train::BackwardBrakingArcCursor& cursor, Section* sections, int count, const std::vector<double>& heads) {
		return std::all_of(heads.begin(), heads.end(), [&](double head) {
			return cursor.find(head, sections, count) == train.brakingArc(head, sections, count);
		});
	};
	// Every arc boundary (m) of the sections with its neighbours, and positions `spacing` m apart from 50 m beyond the highest
	// boundary to 50 m before the lowest, from high to low.
	const auto descendingHeads = [inf](const Section* sections, int count, double spacing) {
		std::vector<double> heads;
		for (int i = 0; i < count; ++i)
			for (int k = 0; k < sections[i].total_arcs; ++k) {
				const Arc& arc = sections[i].arcs_in_signalling_block_section[k];
				for (double boundary : {arc.startNode.X * 1000, arc.endNode.X * 1000})
					heads.insert(heads.end(), {std::nextafter(boundary, -inf), boundary, std::nextafter(boundary, inf)});
			}
		const double low = *std::min_element(heads.begin(), heads.end()), high = *std::max_element(heads.begin(), heads.end());
		const int positions = static_cast<int>((high - low + 100) / spacing);
		for (int k = 0; k <= positions; ++k)
			heads.push_back(high + 50 - k * spacing);
		std::sort(heads.begin(), heads.end(), std::greater<>());
		return heads;
	};

	const QString fixture = QDir(QStringLiteral(EGTRAIN_TEST_SOURCE_DIR)).filePath("fixtures/scenes/crossovers");
	const auto loaded = loadScene(fixture.toStdString());
	const SceneRunSelection firstF1{{"F1", 1}};
	if (hasErrors(loaded.diagnostics) || hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), loaded.scene))
		|| hasErrors(buildOperationsFromScene(defaultRun(), loaded.scene, "baseline", firstF1)) || defaultRun().numTrains != 1)
		QFAIL("crossover scene builds");
	Train& native = defaultRun().trains[0];
	// The scene has a route in each direction of travel.
	QCOMPARE(defaultRun().infra.routes.size(), std::size_t{2});
	for (Route& route : defaultRun().infra.routes) {
		Section* sections = route.sequence_of_block_sections.data();
		const int count = route.N_Block_Sections;
		QVERIFY(count > 1);
		Train::BackwardBrakingArcCursor cursor;
		QVERIFY(walk(cursor, sections, count, descendingHeads(sections, count, 0.25)));
		// The arcs of the route are ordered, so the cursor moved back over them.
		QVERIFY(cursor.ordered);
		// The inverse braking walk with a cursor takes the steps of the walk without one, from standstill at the end of the route
		// until it leaves the route. The speed starts again from standstill above 30 m/s.
		Train::BackwardBrakingArcCursor stepCursor;
		double nextHead = route.x_of_end_node * 1000 - 10, nextSpeed = 0;
		int steps = 0;
		for (bool inside = true; inside; ++steps) {
			double head = -1, speed = -1, plainHead = -2, plainSpeed = -2;
			inside = native.inverseBrakingStep(nextHead, nextSpeed, sections, count, head, speed, &stepCursor);
			QCOMPARE(native.inverseBrakingStep(nextHead, nextSpeed, sections, count, plainHead, plainSpeed), inside);
			QVERIFY(same(head, plainHead));
			if (inside) {
				QVERIFY(same(speed, plainSpeed));
				nextHead = head;
				nextSpeed = speed > 30 ? 0 : speed;
			}
			QVERIFY(steps < 100000);
		}
		QVERIFY(steps > 10);
		QVERIFY(nextHead < sections[0].start_node.X * 1000 + 30);
	}

	auto overlap = brakingRouteOfTwoArcs(0.06, 0.1, 0.02, -0.005);
	overlap[0].arcs_in_signalling_block_section[0].startNode.X = 0.03;
	overlap[0].arcs_in_signalling_block_section[1].startNode.X = 0;
	auto gap = brakingRouteOfTwoArcs(0.03, 0.1, 0.02, -0.005);
	gap[0].arcs_in_signalling_block_section[1].startNode.X = 0.04;
	std::vector<Section> unordered{brakingRoute(0.10, 0.12, 0.02)[0], brakingRoute(0.13, 0.125, 0.02)[0],
		brakingRoute(0, 0.01, -0.005)[0], Section{}, brakingRoute(0.01, 0.02, 0.02)[0], brakingRoute(0.02, 0.04, -0.005)[0],
		brakingRoute(0.05, 0.08, 0.02)[0], brakingRoute(0.08, 0.16, -0.005)[0]};
	unordered[3].total_arcs = 0;
	std::vector<Section> crossSection{brakingRoute(0.03, 0.06, 0.02)[0], brakingRoute(0, 0.1, -0.005)[0]};
	// The arc from 60 m back to 40 m holds nothing, but the arc after it overlaps the first one.
	std::vector<Section> inverted{brakingRoute(0, 0.05, 0)[0], brakingRoute(0.06, 0.04, 0)[0], brakingRoute(0.04, 0.07, 0)[0]};
	// Ordered, with an empty section, an arc of no length and gaps.
	std::vector<Section> ordered{brakingRoute(0, 0.01, 0)[0], Section{}, brakingRoute(0.01, 0.02, 0)[0],
		brakingRoute(0.03, 0.03, 0)[0], brakingRoute(0.03, 0.05, 0)[0], brakingRoute(0.06, 0.08, 0)[0]};
	ordered[1].total_arcs = 0;
	// Ordered up to the second arc, with a later arc over the gap before it or before the first arc.
	std::vector<Section> coveredGap{brakingRoute(0, 0.01, 0)[0], brakingRoute(0.02, 0.03, 0)[0], brakingRoute(0.005, 0.025, 0)[0]};
	std::vector<Section> laterStart{brakingRoute(0.01, 0.02, 0)[0], brakingRoute(0.03, 0.04, 0)[0], brakingRoute(0, 0.005, 0)[0]};
	std::vector<Section> shortArcs;
	for (int k = 0; k < 80; ++k)
		shortArcs.push_back(brakingRoute(k * 0.002, (k + 1) * 0.002, 0)[0]);
	for (std::vector<Section>* route :
		{&overlap, &gap, &unordered, &crossSection, &inverted, &ordered, &coveredGap, &laterStart, &shortArcs}) {
		Section* sections = route->data();
		const int count = static_cast<int>(route->size());
		Train::BackwardBrakingArcCursor cursor;
		QVERIFY(walk(cursor, sections, count, descendingHeads(sections, count, 0.5)));
		// Moves forward, NaN and infinities between moves back.
		QVERIFY(walk(cursor, sections, count, {150, 70, 75, 30, nan, 25, 45, 5, 60, -inf, 55, inf, 10, 9, 70, 65, 45, 35, 3}));
	}
}

void TestOperationsBuilder::parkedTrainIsNotShortOfBrakingPoint() {
	const double brakingPoint = 46181.0;
	const double parked = std::nextafter(brakingPoint - kStopHoldbackM, 0.0);
	QVERIFY2(!isShortOfBrakingPoint(parked, brakingPoint),
		"a train parked one ulp below its hold-back position is not short of the braking point");
	QVERIFY2(isShortOfBrakingPoint(brakingPoint - 0.001, brakingPoint), "a train 1 mm short of the braking point still accelerates");
}

// A stop of 20 s at a point whose parked position is exact, one unit in the last place low or one high: the timetable point
// reports the same arrival and departure each time.
void TestOperationsBuilder::timetablePointOfStopIgnoresLastPlace() {
	// The trains take the route of the station statistics fixture.
	SceneModel statisticsScene = completeScene();
	statisticsScene.services[0].hasRepeatCount = true;
	statisticsScene.services[0].repeatCount = 3;
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), statisticsScene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), statisticsScene, "scenario.base")));
	if (defaultRun().trains.empty())
		QFAIL("the station statistics fixture builds a train");
	const double stoppingPoint = 46181.0;
	const double exact = stoppingPoint - kStopHoldbackM;
	const double savedTimes = defaultRun().settings.times;
	const auto restoreTimes = qScopeGuard([savedTimes] { defaultRun().settings.times = savedTimes; });
	defaultRun().settings.times = 60;
	for (const double parked : {exact, std::nextafter(exact, 0.0), std::nextafter(exact, std::numeric_limits<double>::infinity())}) {
		Train stopping;
		stopping.run_ = &defaultRun();
		stopping.indexOfRoute = defaultRun().trains[0].indexOfRoute;
		stopping.departure_time = 1.0;
		stopping.instant_spatial_position.assign(60, stoppingPoint + 500.0);
		for (int second = 0; second < 10; ++second)
			stopping.instant_spatial_position[second] = stoppingPoint - 1000.0 + 100.0 * second;
		for (int second = 10; second < 30; ++second)
			stopping.instant_spatial_position[second] = parked;
		stopping.instant_spatial_position[30] = stoppingPoint + kStopHoldbackM;
		TrainEvent point;
		stopping.computeArrivalAndDepartureAtLocation(stoppingPoint, point);
		// A timetable point reports arrival and departure of a stop whatever the last place of the parked position.
		QCOMPARE_EQ(point.Time, 9.0 * timestep);
		QCOMPARE_EQ(point.Time2, 29.0 * timestep);
		// A parked position is at the stop and the position after the stop is past it.
		QVERIFY(!isShortOfBrakingPoint(parked, stoppingPoint));
		QVERIFY(!isPastStopHoldback(parked, stoppingPoint));
		QVERIFY(isPastStopHoldback(stoppingPoint + kStopHoldbackM, stoppingPoint));
	}
	// A last stop: the train arrives and stays until the end of the run.
	Train terminating;
	terminating.run_ = &defaultRun();
	terminating.indexOfRoute = defaultRun().trains[0].indexOfRoute;
	terminating.departure_time = 1.0;
	terminating.instant_spatial_position.assign(60, exact);
	for (int second = 0; second < 10; ++second)
		terminating.instant_spatial_position[second] = stoppingPoint - 1000.0 + 100.0 * second;
	TrainEvent point;
	terminating.computeArrivalAndDepartureAtLocation(stoppingPoint, point);
	// A timetable point reports the arrival at a last stop and no departure.
	QCOMPARE_EQ(point.Time, 9.0 * timestep);
	QCOMPARE_EQ(point.Time2, TrainEvent().Time2);
	// A point the train does not reach before the end of the run has no times, and its position is in metres like the
	// position of a point that it reaches.
	const Route& route = defaultRun().infra.routes[terminating.indexOfRoute];
	const auto absolute = [&route](double along) { return route.reversed_direction == 1 ? route.OriginalRefReversedRoute - along : along; };
	QCOMPARE_EQ(point.Position, absolute(stoppingPoint));
	TrainEvent unreached;
	terminating.computeArrivalAndDepartureAtLocation(stoppingPoint + 5000.0, unreached);
	QCOMPARE_EQ(unreached.Time, TrainEvent().Time);
	QCOMPARE_EQ(unreached.Position, absolute(stoppingPoint + 5000.0));
}

void TestOperationsBuilder::brakingPhase() {
	SceneModel scene = completeScene();
	scene.settings.durationSeconds = 600;
	scene.services[0].entryTimeSeconds = 0;
	scene.services[0].hasRepeatCount = true;
	scene.services[0].repeatCount = 1;
	scene.services[0].stops.clear();
	scene.passengers.clear();
	for (auto& stock : scene.trainUnits)
		for (auto& band : stock.tractionCurve)
			band[2] = 10000; // Same native stock as the existing performance movement test.
	const auto infrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
	const auto operations = buildOperationsFromScene(defaultRun(), scene, "scenario.base");
	if (hasErrors(infrastructure) || hasErrors(operations) || defaultRun().numTrains != 1)
		QFAIL("phase fixture prepares native train");
	Train& train = defaultRun().trains[0];
	Route& phaseRoute = defaultRun().infra.routes[train.indexOfRoute];
	phaseRoute.sequence_of_block_sections[0].arcs_in_signalling_block_section[0].speedInBraking = 10;
	train.CanEnter = true;
	train.departure_time = 0;
	train.instant_spatial_position[0] = 690;
	train.instant_spatial_position[1] = 700;
	train.instant_train_speed[0] = train.instant_train_speed[1] = 10;
	train.currentXob = 1000;
	train.currentVob = 10;
	train.trajectoryComputationIncludingMovingBlock(2);
	// Reached speed target is retained until its actual boundary.
	QCOMPARE_EQ(train.instant_train_speed[2], 10.0);
	QCOMPARE_EQ(train.instant_spatial_position[2], 710.0);
	QCOMPARE(train.stepBranch, 12);
	// Cruising does not rewrite its prior speed or position.
	QCOMPARE_EQ(train.instant_train_speed[1], 10.0);
	QCOMPARE_EQ(train.instant_spatial_position[1], 700.0);
	// A sudden current-arc restriction cannot be met by rewriting either endpoint speed.
	phaseRoute.sequence_of_block_sections[0].arcs_in_signalling_block_section[0].signalSpeedLimit = 5;
	train.instant_spatial_position[1] = 700;
	train.instant_train_speed[1] = 10;
	train.counter = 0;
	// Step 2 again, after step 1 with its target.
	train.currentXob = 1000;
	train.currentVob = 10;
	const Arc& phaseArc = phaseRoute.sequence_of_block_sections[0].arcs_in_signalling_block_section[0];
	const double minimumSpeed = std::max(0.0, 10 - (train.max_train_decelaration + train.total_train_resistances(10, phaseArc.gradient, phaseArc.curvature) / (train.total_train_mass * train.massFactor)) * timestep);
	train.trajectoryComputationIncludingMovingBlock(2);
	// Late current speed limit uses the model's full-braking step, not a cap or Eq12 history rewrite.
	QCOMPARE_EQ(train.instant_train_speed[1], 10.0);
	QVERIFY(near(train.instant_train_speed[2], minimumSpeed));
	QCOMPARE(train.stepBranch, 54);
	QVERIFY(near(train.instant_spatial_position[2], 700 + (10 + minimumSpeed) / 2 * timestep));
	// Retain the original native stock for the executed steep-descent probe below.
	SceneModel targetScene = scene;
	targetScene.trainUnits = completeScene().trainUnits;
	if (hasErrors(buildOperationsFromScene(defaultRun(), targetScene, "scenario.base")) || defaultRun().numTrains != 1)
		QFAIL("target-selection fixture prepares original native stock");
	const Train targetStock = defaultRun().trains[0];
	// Measure the real native stock's candidate, not an invented acceleration.
	const QString fixture = QDir(QStringLiteral(EGTRAIN_TEST_SOURCE_DIR)).filePath("fixtures/scenes/crossovers");
	const auto loaded = loadScene(fixture.toStdString());
	const SceneRunSelection firstF1{{"F1", 1}};
	if (hasErrors(loaded.diagnostics) || hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), loaded.scene))
		|| hasErrors(buildOperationsFromScene(defaultRun(), loaded.scene, "baseline", firstF1)) || defaultRun().numTrains != 1)
		QFAIL("native crossover stock prepares for crossing detection");
	Train& native = defaultRun().trains[0];
	Route& nativeRoute = defaultRun().infra.routes[native.indexOfRoute];
	// Target-selection cases use real native stock, not the high-traction acceleration fixture.
	{
		Route& route = nativeRoute;
		// A satisfied nearby speed target must not mask the farther stop's last braking opportunity.
		{
			const Route savedRoute = nativeRoute;
			for (double ceiling : {10.0, 11.0}) {
				Train live = native;
				live.numStations = 0;
				live.CanEnter = true;
				live.departure_time = 0;
				nativeRoute.sequence_of_block_sections = brakingRoute(0, 10, 0);
				nativeRoute.N_Block_Sections = 1;
				nativeRoute.x_of_end_node = 10;
				const double speed = 10;
				const double point = live.BrakDist_Block(speed, 0, 5000, nativeRoute.sequence_of_block_sections.data(), 1);
				const double head = point - speed * timestep / 2;
				const double satisfied = point - speed * timestep / 4;
				nativeRoute.sequence_of_block_sections = brakingRouteOfTwoArcs(satisfied / 1000, 10, 0, 0);
				auto& section = nativeRoute.sequence_of_block_sections[0];
				section.code = 270;
				for (int k = 0; k < 2; ++k) {
					section.arcs_in_signalling_block_section[k].speedLimit = speed;
					section.arcs_in_signalling_block_section[k].signalSpeedLimit = speed;
				}
				section.arcs_in_signalling_block_section[0].speedInBraking = ceiling;
				section.arcs_in_signalling_block_section[1].endNode.X = 5;
				section.arcs_in_signalling_block_section[1].speedInBraking = 0;
				live.counter = 0;
				live.instant_spatial_position[0] = head - speed * timestep;
				live.instant_spatial_position[1] = head;
				live.instant_train_speed[0] = live.instant_train_speed[1] = speed;
				live.currentXob = live.currentVob = 0;
				// Satisfied positive target precedes stop BX crossed by this movement.
				QVERIFY(head < satisfied);
				QVERIFY(satisfied < point);
				QVERIFY(head + speed * timestep > point);
				live.trajectoryComputationIncludingMovingBlock(2);
				// Equal/below-ceiling demand selects restrictive stop rather than satisfied target.
				QCOMPARE_EQ(live.currentXob, 5000.0);
				QCOMPARE_EQ(live.currentVob, 0.0);
				QCOMPARE(live.stepBranch, 55);
				bool stopped = false;
				for (int time = 2; time < 100; ++time) {
					if (time > 2)
						live.trajectoryComputationIncludingMovingBlock(time);
					// Satisfied-target stop keeps previously published samples immutable.
					QCOMPARE_EQ(live.instant_spatial_position[0], head - speed * timestep);
					QCOMPARE_EQ(live.instant_spatial_position[1], head);
					QCOMPARE_EQ(live.instant_train_speed[0], speed);
					QCOMPARE_EQ(live.instant_train_speed[1], speed);
					if (live.stepBranch != 55 && live.stepBranch != 52 && live.stepBranch != 53)
						break;
					if (live.instant_train_speed[time] == 0) {
						stopped = true;
						QVERIFY2(near(live.instant_spatial_position[time], 4999.998), "revealed stop reaches its actual zero-speed anchor");
						break;
					}
				}
				QVERIFY2(stopped, "equal/below-ceiling real selector completes the stop without late fallback");
			}
			nativeRoute = savedRoute;
		}
		// On a supported steep descent, even full braking cannot hold the retained ceiling.
		{
			const Route savedRoute = route;
			route.sequence_of_block_sections = brakingRouteOfTwoArcs(4.9, 10, 0.02, -0.2);
			route.N_Block_Sections = 1;
			route.x_of_end_node = 10;
			auto& section = route.sequence_of_block_sections[0];
			section.code = 270;
			for (int k = 0; k < 2; ++k) {
				auto& running = section.arcs_in_signalling_block_section[k];
				running.speedLimit = running.signalSpeedLimit = running.speedInBraking = 40;
			}
			section.arcs_in_signalling_block_section[1].endNode.X = 5;
			section.arcs_in_signalling_block_section[1].speedInBraking = 15;
			Train prepared = targetStock;
			prepared.CanEnter = true;
			prepared.departure_time = 0;
			prepared.g = 9.81;
			prepared.mass_of_traction_unit = prepared.total_train_mass = 100000;
			prepared.massFactor = 1.09;
			prepared.max_train_decelaration = 1;
			prepared.max_train_speed = 40;
			for (double speed : {15.0, 14.9}) {
				Train live = prepared;
				live.counter = 0;
				live.instant_spatial_position[0] = 4999.998 - speed * timestep;
				live.instant_spatial_position[1] = 4999.998;
				live.instant_train_speed[0] = live.instant_train_speed[1] = speed;
				live.currentXob = 5000;
				live.currentVob = 15;
				const Arc& descent = section.arcs_in_signalling_block_section[1];
				const double minimum = live.brakingCurveSpeed(speed, descent);
				const double resistance = live.total_train_resistances(speed, descent.gradient, descent.curvature);
				const double fullEffort = -live.total_train_mass * live.massFactor * live.max_train_decelaration;
				// Retained hold/capped acceleration is below the actual-start full-braking bound.
				QVERIFY(minimum > 15);
				QVERIFY(resistance < fullEffort);
				live.trajectoryComputationIncludingMovingBlock(2);
				// Infeasible retained hold/cap uses force-feasible full-model mean-displacement fallback.
				QCOMPARE(live.stepBranch, 54);
				QCOMPARE(live.counter, 0);
				QCOMPARE_EQ(live.instant_train_speed[2], minimum);
				QVERIFY(near(live.instant_spatial_position[2], 4999.998 + (speed + minimum) / 2 * timestep));
				QVERIFY(near(live.total_train_mass * live.massFactor * (live.instant_train_speed[2] - speed) / timestep + resistance, fullEffort));
				// Infeasible ceiling fallback preserves published history.
				QCOMPARE_EQ(live.instant_spatial_position[0], 4999.998 - speed * timestep);
				QCOMPARE_EQ(live.instant_spatial_position[1], 4999.998);
				QCOMPARE_EQ(live.instant_train_speed[0], speed);
				QCOMPARE_EQ(live.instant_train_speed[1], speed);
			}
			// Start upstream through the real selector; recovery below the ceiling is still an active braking plan.
			Train live = prepared;
			QVERIFY2(live.DrawBrakingCurve(35, 15, 5000, route.sequence_of_block_sections.data(), 1),
				"real recovery fixture has a native nonmonotone curve");
			if (live.BrakStep > 0) {
				const double head = live.Sbrak[0], speed = live.Vbrak[0];
				live.counter = 1;
				live.instant_spatial_position[0] = head - speed * timestep;
				live.instant_spatial_position[1] = head;
				live.instant_train_speed[0] = live.instant_train_speed[1] = speed;
				live.currentXob = 5000;
				live.currentVob = 15;
				bool below = false, recovered = false, reached = false;
				for (int time = 2; time < 100; ++time) {
					const double oldHead = live.instant_spatial_position[time - 1], oldSpeed = live.instant_train_speed[time - 1];
					live.trajectoryComputationIncludingMovingBlock(time);
					const double nextHead = live.instant_spatial_position[time], nextSpeed = live.instant_train_speed[time];
					std::ostringstream context;
					context.precision(17);
					context << " t=" << time << " old=" << oldHead << "/" << oldSpeed << " next=" << nextHead << "/" << nextSpeed
							<< " eq=" << live.stepBranch << " target=" << live.currentXob << "/" << live.currentVob;
					const std::string plan = "real active recovery retains target, right-endpoint plan and immutable history" + context.str();
					QVERIFY2(live.stepBranch != 54, plan.c_str());
					QVERIFY2(live.currentXob == 5000, plan.c_str());
					QVERIFY2(live.currentVob == 15, plan.c_str());
					QVERIFY2(near(nextHead, oldHead + nextSpeed * timestep), plan.c_str());
					QVERIFY2(live.instant_spatial_position[time - 1] == oldHead, plan.c_str());
					QVERIFY2(live.instant_train_speed[time - 1] == oldSpeed, plan.c_str());
					below |= nextSpeed < 15;
					recovered |= below && nextSpeed > oldSpeed;
					if (near(nextHead, 4999.998) && nextSpeed > 0 && nextSpeed <= 15) {
						reached = true;
						break;
					}
					if (nextHead > 5000 || nextSpeed == 0 || live.stepBranch == 54)
						break;
				}
				// Upstream real selector keeps nonmonotone recovery through its positive endpoint.
				QVERIFY(below);
				QVERIFY(recovered);
				QVERIFY(reached);
			}
			route = savedRoute;
		}
	}
	// The phase selector and its current-limit override must agree at a rounded BX.
	{
		struct BoundaryTrain : Train {
			double point = 0;
			double BrakDist_Block(double, double targetSpeed, double target, Section*, int, double) override {
				return target == 2000 && targetSpeed == 0 ? point : -1;
			}
		};
		const Route savedRoute = nativeRoute;
		for (auto& section : nativeRoute.sequence_of_block_sections)
			for (int k = 0; k < section.total_arcs; ++k) {
				auto& running = section.arcs_in_signalling_block_section[k];
				running.signalSpeedLimit = 5;
				running.speedInBraking = running.endNode.X == 2 ? 0 : native.max_train_speed;
			}
		BoundaryTrain cached;
		static_cast<Train&>(cached) = native;
		cached.CanEnter = true;
		cached.departure_time = 0;
		cached.Xobmin = 2000;
		cached.Vobmin = 0;
		std::vector<double> positions, speeds;
		double end = 0;
		const bool drawn = cached.DrawBrakingCurve(10, 0, 2000, nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections);
		const bool predicted = drawn && cached.predictBraking(cached.Sbrak[0], cached.Vbrak[0], 0, nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections, end, &positions, &speeds);
		// Boundary fixture has a complete actual-start cached stop.
		QVERIFY(predicted);
		QVERIFY(near(end, 1999.998));
		QVERIFY(positions.size() > 3);
		std::copy(positions.begin(), positions.end(), cached.Sbrak.begin());
		std::copy(speeds.begin(), speeds.end(), cached.Vbrak.begin());
		cached.BrakStep = static_cast<int>(positions.size()) - 1;
		if (cached.BrakStep > 2) {
			const double head = cached.Sbrak[1], speed = cached.Vbrak[1];
			const Arc& arc = *cached.brakingArc(head, nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections);
			const double nextSpeed = cached.brakingCurveSpeed(speed, arc), nextHead = head + nextSpeed * timestep;
			// Cached boundary continuation is the full-model step.
			QCOMPARE_EQ(nextSpeed, cached.Vbrak[2]);
			QCOMPARE_EQ(nextHead, cached.Sbrak[2]);
			for (double point : {head, std::nextafter(head, 0.0), std::nextafter(head, std::numeric_limits<double>::infinity()), head + 1}) {
				BoundaryTrain live = cached;
				// The braking point of each step is kept, as for detailed trajectories.
				live.BX.assign(live.instant_spatial_position.size(), 0.0);
				live.point = point;
				live.counter = 1;
				live.GradientExceptionInBraking = false;
				live.instant_spatial_position[0] = head - speed * timestep;
				live.instant_spatial_position[1] = head;
				live.instant_train_speed[0] = live.instant_train_speed[1] = speed;
				live.currentXob = 2000;
				live.currentVob = 0;
				live.trajectoryComputationIncludingMovingBlock(2);
				const bool shortOfPoint = isShortOfBrakingPoint(head, point);
				// Boundary dispatch uses the chosen BX and retains published history.
				QCOMPARE_EQ(live.instant_spatial_position[1], head);
				QCOMPARE_EQ(live.instant_train_speed[1], speed);
				QCOMPARE_EQ(live.BX[2], point);
				QVERIFY(speed > arc.signalSpeedLimit);
				// Equivalent rounded BX retains valid full-model cache; genuinely short current-limit state retains fallback.
				if (shortOfPoint) {
					QCOMPARE(live.stepBranch, 54);
					QCOMPARE(live.counter, 0);
					QCOMPARE_EQ(live.instant_train_speed[2], nextSpeed);
					QVERIFY(near(live.instant_spatial_position[2], head + (speed + nextSpeed) / 2 * timestep));
				} else {
					QCOMPARE(live.stepBranch, 52);
					QCOMPARE(live.counter, 1);
					QCOMPARE_EQ(live.instant_train_speed[2], nextSpeed);
					QCOMPARE_EQ(live.instant_spatial_position[2], nextHead);
					QCOMPARE(live.Sbrak, cached.Sbrak);
					QCOMPARE(live.Vbrak, cached.Vbrak);
				}
			}
		}
		nativeRoute = savedRoute;
	}
	// Translation and adjacent representable targets cannot turn a valid ceiling
	// into a rejection merely because subtraction does not invert rounded addition.
	{
		const double speed = 21.189627947945194, ceiling = 11.111000000000001;
		for (double head : {1988.8869999999999, 2488.8870000000002}) {
			const double endSpeed = 11.349688391781495;
			const Arc* arc = native.brakingArc(head, nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections);
			const double minimum = native.brakingCurveSpeed(endSpeed, *arc);
			const double maximum = endSpeed + (native.tractiveEffort(endSpeed) - native.total_train_resistances(endSpeed, arc->gradient, arc->curvature)) / (native.total_train_mass * native.massFactor) * timestep;
			for (double bound : {minimum, ceiling, maximum}) {
				const double anchor = head + bound * timestep;
				for (double adjacent : {head, std::nextafter(head, 0.0), std::nextafter(head, 3000.0)}) {
					double terminal = 0.0;
					const bool constructed = native.constructBrakingTerminal(adjacent, endSpeed, anchor, bound == maximum ? maximum + 1 : ceiling,
						nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections, terminal);
					const double roundoff = 8 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::fabs(anchor));
					// Translated/nextafter terminal controls keep exact actual-state bounds and forward roundoff contract.
					QVERIFY(constructed);
					QVERIFY(terminal >= minimum);
					QVERIFY(terminal <= maximum);
					QVERIFY(bound == maximum || terminal <= ceiling);
					QVERIFY(std::fabs(adjacent + terminal * timestep - anchor) <= roundoff);
				}
			}
			double terminal = 0.0;
			// Materially unreachable, empty-interval and nonfinite terminal controls fail closed.
			QVERIFY(!native.constructBrakingTerminal(head, endSpeed, head + (ceiling + 0.001) * timestep, ceiling,
				nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections, terminal));
			QVERIFY(!native.constructBrakingTerminal(head, endSpeed, head + (minimum - 0.001) * timestep, ceiling,
				nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections, terminal));
			QVERIFY(!native.constructBrakingTerminal(head, endSpeed, head + minimum * timestep, minimum - 0.001,
				nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections, terminal));
			QVERIFY(!native.constructBrakingTerminal(head, endSpeed, std::numeric_limits<double>::quiet_NaN(), ceiling,
				nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections, terminal));
		}

		// Positive comparison has the actual reverse crossover route.
		QCOMPARE(defaultRun().infra.routes.size(), std::size_t(2));
		QVERIFY(defaultRun().infra.routes[1].reversed_direction);
		for (double target : {2000.0, 2500.0, std::nextafter(2000.0, 0.0), std::nextafter(2000.0, 3000.0)}) {
			Route& targetRoute = target == 2500 ? defaultRun().infra.routes[1] : nativeRoute;
			const double point = native.BrakDist_Block(speed, ceiling, target, targetRoute.sequence_of_block_sections.data(), targetRoute.N_Block_Sections);
			Train live = native;
			// Equivalent translated/nextafter positive ceiling produces an upstream braking point.
			QVERIFY(point >= 0);
			QVERIFY(live.DrawBrakingCurve(speed, ceiling, target, targetRoute.sequence_of_block_sections.data(), targetRoute.N_Block_Sections));
			if (live.BrakStep < 0) continue;
			live.Xobmin = target;
			live.Vobmin = ceiling;
			const Arc* startArc = live.brakingArc(point, targetRoute.sequence_of_block_sections.data(), targetRoute.N_Block_Sections);
			if (startArc == nullptr)
				QFAIL("positive producer supports a real admissible endpoint plan");
			QVERIFY2(live.planPositiveBraking(point, speed, *startArc, targetRoute.sequence_of_block_sections.data(), targetRoute.N_Block_Sections, live.BrakStep),
				"positive producer supports a real admissible endpoint plan");
			const int last = live.BrakStep;
			if (last < 1) continue;
			const double end = live.Sbrak[last - 1], endSpeed = live.Vbrak[last - 1], terminal = live.Vbrak[last];
			const double roundoff = 8 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::fabs(target - 0.002));
			// Positive terminal is within exact force/ceiling bounds and forward-computes the anchor within roundoff.
			QVERIFY(terminal <= ceiling);
			QVERIFY(brakingTargetAdmissible(live, end, endSpeed, terminal, targetRoute.sequence_of_block_sections.data(), targetRoute.N_Block_Sections));
			QCOMPARE_EQ(live.Sbrak[last], end + terminal * timestep);
			QVERIFY(std::fabs(live.Sbrak[last] - (target - 0.002)) <= roundoff);
		}
	}

	for (int station = 0; station < native.numStations; ++station) {
		const int block = native.stationBlockSection[station], arc = native.stationArc[station];
		if (block >= 0 && arc >= 0) {
			auto& stopArc = nativeRoute.sequence_of_block_sections[block].arcs_in_signalling_block_section[arc];
			stopArc.endNode.station = 1;
			stopArc.speedInBraking = 0;
		}
	}
	for (bool accelerating : {false, true}) {
		const double speed = 10;
		const double start = native.BrakDist_Block(speed, 0, 2400, nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections);
		const double head = start - (accelerating ? speed * timestep + 1 : speed * timestep / 2);
		Arc running;
		for (const auto& section : nativeRoute.sequence_of_block_sections)
			for (int arc = 0; arc < section.total_arcs; ++arc) {
				const auto& candidate = section.arcs_in_signalling_block_section[arc];
				if (head >= candidate.startNode.X * 1000 && head < candidate.endNode.X * 1000)
					running = candidate;
			}
		const double limit = accelerating ? running.speedLimit : speed;
		for (auto& section : nativeRoute.sequence_of_block_sections)
			for (int arc = 0; arc < section.total_arcs; ++arc)
				section.arcs_in_signalling_block_section[arc].signalSpeedLimit = limit;
		const double acceleration = (native.tractiveEffort(speed) - native.total_train_resistances(speed, running.gradient, running.curvature)) / (native.total_train_mass * native.massFactor);
		const double candidateSpeed = accelerating ? std::min(limit, speed + acceleration * timestep) : speed;
		const double candidateHead = head + (speed + candidateSpeed) / 2 * timestep;
		const double candidateStart = native.BrakDist_Block(candidateSpeed, 0, 2400, nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections);
		// Non-braking candidate crosses envelope; acceleration case needs candidate speed as well as position.
		QVERIFY(head < start);
		QVERIFY(candidateHead >= candidateStart);
		QVERIFY(!accelerating || candidateHead < start);
		native.CanEnter = true;
		native.OutOfSimulation = false;
		native.departure_time = 0;
		native.counter = 0;
		native.instant_spatial_position[0] = head - speed;
		native.instant_spatial_position[1] = head;
		native.instant_train_speed[0] = native.instant_train_speed[1] = speed;
		native.currentXob = native.currentVob = 0;
		native.trajectoryComputationIncludingMovingBlock(2);
		// Accelerating/cruising crossing enters the forward curve before the old braking point.
		QCOMPARE(native.stepBranch, 55);
		QCOMPARE_EQ(native.instant_spatial_position[1], head);
		QCOMPARE_EQ(native.instant_train_speed[1], speed);
	}
	// The obsolete starting-effort bound must not authorize a high-speed phase step.
	{
		Train power = native;
		Arc arc = *power.brakingArc(2350, nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections);
		const double speed = 30, mass = power.total_train_mass * power.massFactor;
		const double resistance = power.total_train_resistances(speed, arc.gradient, arc.curvature);
		const double maximum = speed + (power.tractiveEffort(speed) - resistance) / mass * timestep;
		const double startingMaximum = speed + (power.tractiveEffort(0) - resistance) / mass * timestep;
		QVERIFY2(startingMaximum > maximum, "native high-speed stock has a lower actual-speed effort than starting effort");
		const double invalid = (maximum + startingMaximum) / 2;
		power.instant_spatial_position = {2320, 2350, -1};
		power.instant_train_speed = {speed, speed, -1};
		power.Sbrak[0] = 2350;
		power.Sbrak[1] = 2350 + invalid * timestep;
		power.Vbrak[0] = speed;
		power.Vbrak[1] = invalid;
		power.BrakStep = 1;
		power.counter = 1;
		power.previousXob = 2400;
		power.previousVob = 0;
		power.Xobmin = 2400;
		power.Vobmin = 0;
		power.brakingStep(2, arc, nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections);
		// Actual-speed power-band bound rejects a starting-effort overdraw without rewriting speed.
		QVERIFY(power.instant_train_speed[2] <= maximum + 1e-9);
		QCOMPARE(power.stepBranch, 54);
		QCOMPARE_EQ(power.instant_train_speed[1], speed);
		// Reacceleration in the separate late-target fallback also obeys actual effort.
		arc.gradient = -0.2;
		power.instant_spatial_position = {970, 1000, -1};
		power.instant_train_speed = {speed, speed, -1};
		const double downhillMaximum = speed + (power.tractiveEffort(speed) - power.total_train_resistances(speed, arc.gradient, arc.curvature)) / mass * timestep;
		power.fullBrakingStep(2, arc);
		// Late-target model reacceleration obeys actual-speed power bound and unchanged mean displacement.
		QCOMPARE(power.stepBranch, 54);
		QVERIFY(power.instant_train_speed[2] > speed);
		QVERIFY(power.instant_train_speed[2] <= downhillMaximum + 1e-9);
		QVERIFY(near(power.instant_spatial_position[2], 1000 + (speed + power.instant_train_speed[2]) / 2 * timestep));
	}

	// Start upstream and use the real phase selector, with native crossover stock.
	// The final ten metres change gradient; no fixture file or rolling stock is changed.
	{
		Section& last = nativeRoute.sequence_of_block_sections.back();
		const int index = last.total_arcs - 1;
		const Arc original = last.arcs_in_signalling_block_section[index];
		// Upstream gradient fixture ends at 5000 metres.
		QCOMPARE_EQ(original.endNode.X, 5.0);
		last.arcs_in_signalling_block_section[index].endNode.X = 4.99;
		last.arcs_in_signalling_block_section[index].endNode.station = 0;
		last.arcs_in_signalling_block_section[index].endNode.stationName = "None";
		last.arcs_in_signalling_block_section[index].speedInBraking = native.max_train_speed;
		last.arcs_in_signalling_block_section.push_back(original);
		++last.total_arcs;
		last.arcs_in_signalling_block_section[index + 1].startNode.X = 4.99;
		last.arcs_in_signalling_block_section[index + 1].gradient = 0.005;
		last.arcs_in_signalling_block_section[index + 1].speedInBraking = 0;
		for (int station = 0; station < native.numStations; ++station)
			if (native.stationBlockSection[station] == nativeRoute.N_Block_Sections - 1 && native.stationArc[station] == index)
				native.stationArc[station] = index + 1;
		for (auto& section : nativeRoute.sequence_of_block_sections)
			for (int arc = 0; arc < section.total_arcs; ++arc) {
				auto& running = section.arcs_in_signalling_block_section[arc];
				running.signalSpeedLimit = native.max_train_speed;
				running.speedInBraking = running.endNode.station ? 0 : native.max_train_speed;
			}

		native.CanEnter = true;
		native.OutOfSimulation = false;
		native.departure_time = 0;
		native.counter = 0;
		native.instant_spatial_position[0] = 4170;
		native.instant_spatial_position[1] = 4200;
		native.instant_train_speed[0] = native.instant_train_speed[1] = 30;
		native.currentXob = native.currentVob = 0;
		bool braked = false, stopped = false;
		for (int time = 2; time < 100; ++time) {
			const double oldHead = native.instant_spatial_position[time - 1], oldSpeed = native.instant_train_speed[time - 1];
			native.trajectoryComputationIncludingMovingBlock(time);
			const double nextHead = native.instant_spatial_position[time], nextSpeed = native.instant_train_speed[time];
			if (native.stepBranch == 55 || native.stepBranch == 53 || native.stepBranch == 52) {
				const Arc* running = native.brakingArc(oldHead, nativeRoute.sequence_of_block_sections.data(), nativeRoute.N_Block_Sections);
				const double wheel = native.total_train_mass * native.massFactor * (nextSpeed - oldSpeed) / timestep
					+ native.total_train_resistances(oldSpeed, running->gradient, running->curvature);
				// Feasible curve effort and power use the actual selected speed change.
				QVERIFY(near(native.instant_train_tractive_effort[time], wheel));
				QVERIFY(near(native.instant_train_power_consumption[time], wheel * oldSpeed));
			}

			// Full upstream phase run stays feasible with immutable history.
			QCOMPARE_EQ(native.instant_spatial_position[time - 1], oldHead);
			QCOMPARE_EQ(native.instant_train_speed[time - 1], oldSpeed);
			QVERIFY(nextHead >= oldHead);
			QVERIFY(nextHead <= 5000);
			QVERIFY(native.stepBranch != 54);
			if (!braked && (native.stepBranch == 55 || native.stepBranch == 53 || native.stepBranch == 52)) {
				braked = true;
			}
			if (nextSpeed == 0) {
				stopped = true;
				// Full upstream real phase run stops at gradient anchor.
				QVERIFY(braked);
				QVERIFY(near(nextHead, 4999.998));
				break;
			}
		}
		// Upstream run selects braking early and completes real stop.
		QVERIFY(braked);
		QVERIFY(stopped);
	}

	// First service entry must survive movement until the existing passenger phase initializes dwell.
	{
		Train service = native;
		// Step 1 kept no target.
		service.currentXob = service.currentVob = 0;
		const int station = service.numStations - 1;
		service.Stations[station].StepStopped = 0;
		service.Stations[station].StopTime = 0;
		service.ScheduledDepartures[station] = -1;
		service.stop = 1;
		service.instant_spatial_position[1] = service.stationRoutePositionMeters(station) - 0.002;
		service.instant_train_speed[1] = 0;
		service.trajectoryComputationIncludingMovingBlock(2);
		// Zero-authored dwell retains first service entry for the post-movement passenger initializer.
		QCOMPARE(service.stepBranch, 5);
		QVERIFY(service.StoppedForServiceStop);
		QCOMPARE(service.Stations[station].StepStopped, 1);
		QCOMPARE(service.stop, 2);
		QCOMPARE_EQ(service.instant_train_speed[2], 0.0);
		// One passenger boards, so the passenger phase sets a dwell.
		const Node& stop = service.Stations[station];
		Passenger boarding;
		boarding.ID = "boarding";
		boarding.IsIntheNetwork = true;
		boarding.CurrentStatus = PassengerStatus::OnPlatform;
		boarding.Current_Train_To_Wait = service.trainDescription;
		boarding.Current_WaitingStationID = stop.stationName;
		boarding.Current_WaitingStationPlatformID = stop.stationPlatformId;
		boarding.Current_Arrival_Station = service.Stations[0].stationName;
		Journey boardingJourney;
		boardingJourney.ID = "boarding.j";
		boardingJourney.Dep_Station_ID = stop.stationName;
		boardingJourney.Arr_Station_ID = service.Stations[0].stationName;
		boardingJourney.N_Trips = 1;
		boardingJourney.IsJourneyStarted = true;
		Trip boardingTrip;
		boardingTrip.TripID = "boarding.t";
		boardingTrip.JourneyID = boardingJourney.ID;
		boardingTrip.Dep_Station_ID = stop.stationName;
		boardingTrip.Arr_Station_ID = boardingJourney.Arr_Station_ID;
		boardingTrip.Dep_Station_Platform_ID = stop.stationPlatformId;
		boardingTrip.TrainServiceDescription = service.trainDescription;
		boardingTrip.IsTripStarted = true;
		boardingTrip.Actual_Departure_Time = 0;
		boardingJourney.Trips.push_back(boardingTrip);
		boarding.Journeys.push_back(boardingJourney);
		boarding.current_JourneyID = boardingJourney.ID;
		boarding.current_TripID = boardingTrip.TripID;
		StationPlatform platform;
		platform.StationID = stop.stationName;
		platform.ID = stop.stationPlatformId;
		{
			PassengerStepScope scope(defaultRun());
			scope.set({service}, {boarding}, {platform});
			defaultRun().settings.PAX_GUI = true;
			defaultRun().settings.startingSimulationTime = initial_variables.startingSimulationTime;
			simulateTrainPassengerInteractions(defaultRun(), 2);
			service = defaultRun().trains[0];
		}
		QVERIFY2(service.Stations[station].StopTime > 0, "existing passenger formula initializes dwell on the first active service step");
		service.trajectoryComputationIncludingMovingBlock(3);
		// Initialized service dwell retains its entry clock and stationary state.
		QVERIFY(service.StoppedForServiceStop);
		QCOMPARE_EQ(service.instant_train_speed[3], 0.0);
		QCOMPARE(service.stop, 2);
	}
	// Live-target lifecycle and interruptions share one native, feasible stop plan.
	{
		const Route savedRoute = nativeRoute;
		nativeRoute.sequence_of_block_sections = brakingRoute(0, 10, 0);
		nativeRoute.N_Block_Sections = 1;
		nativeRoute.x_of_end_node = 10;
		auto& section = nativeRoute.sequence_of_block_sections[0];
		section.code = 270;
		section.arcs_in_signalling_block_section[0].endNode.X = 5;
		section.arcs_in_signalling_block_section[0].speedInBraking = 0;
		section.arcs_in_signalling_block_section[0].speedLimit = native.max_train_speed;
		section.arcs_in_signalling_block_section[0].signalSpeedLimit = native.max_train_speed;
		Train cached = native;
		cached.numStations = 0;
		cached.Xobmin = 5000;
		cached.Vobmin = 0;
		const double speed = 10;
		const double head = cached.BrakDist_Block(speed, 0, 5000, nativeRoute.sequence_of_block_sections.data(), 1) - 5;
		const bool planned = cached.planBraking(head, speed, section.arcs_in_signalling_block_section[0], nativeRoute.sequence_of_block_sections.data(), 1);
		// Arbitration lifecycle fixture has a feasible native cached stop.
		QVERIFY(planned);
		QVERIFY(cached.BrakStep > 1);
		cached.counter = 1;
		cached.instant_spatial_position[1] = head;
		cached.instant_train_speed[1] = speed;
		cached.currentXob = 5000;
		cached.currentVob = 0;
		for (int change = 0; change < 4; ++change) {
			Train live = cached;
			section.arcs_in_signalling_block_section[0].speedInBraking = change == 0 ? live.max_train_speed : change == 1 ? 12
																														  : 0;
			if (change == 2)
				live.Sbrak[0] += 1; // Not a matching actual state.
			if (change == 3) {
				live.Vbrak[1] = speed + 100; // Outside the actual-speed traction bound.
				live.Sbrak[1] = head + live.Vbrak[1] * timestep;
			}
			live.trajectoryComputationIncludingMovingBlock(2);
			// Cleared/changed incumbent or mismatched/force-invalid cache cannot retain stale braking.
			if (change < 2) {
				QCOMPARE(live.stepBranch, 1);
				QCOMPARE(live.counter, 0);
			} else {
				QVERIFY(live.stepBranch != 52);
			}
		}
		const Section baseSection = section;
		for (double ceiling : {0.0, 8.0}) {
			double lowerEnd = 0.0, proposalEnd = 0.0;
			const double minimum = cached.brakingCurveSpeed(speed, baseSection.arcs_in_signalling_block_section[0]);
			const bool bracket = cached.predictBraking(head + minimum * timestep, minimum, ceiling, nativeRoute.sequence_of_block_sections.data(), 1, lowerEnd)
				&& cached.predictBraking(cached.Sbrak[1], cached.Vbrak[1], ceiling, nativeRoute.sequence_of_block_sections.data(), 1, proposalEnd);
			// Native continuation leaves a stricter target opportunity at the previous actual state.
			QVERIFY(bracket);
			QVERIFY(lowerEnd < proposalEnd);
			const double target = (lowerEnd + proposalEnd) / 2 + 0.002;
			nativeRoute.sequence_of_block_sections = brakingRouteOfTwoArcs(target / 1000, 5, 0, 0);
			auto& competing = nativeRoute.sequence_of_block_sections[0];
			competing.code = 270;
			for (int arc = 0; arc < competing.total_arcs; ++arc) {
				competing.arcs_in_signalling_block_section[arc].speedLimit = native.max_train_speed;
				competing.arcs_in_signalling_block_section[arc].signalSpeedLimit = native.max_train_speed;
			}
			competing.arcs_in_signalling_block_section[0].speedInBraking = ceiling;
			competing.arcs_in_signalling_block_section[1].speedInBraking = 0;
			Train live = cached;
			live.trajectoryComputationIncludingMovingBlock(2);
			// New stricter stop/positive target interrupts cached proposal from immutable previous actual state.
			QCOMPARE_EQ(live.currentXob, competing.arcs_in_signalling_block_section[0].endNode.X * 1000);
			QCOMPARE_EQ(live.currentVob, ceiling);
			QVERIFY(live.stepBranch != 52);
			QCOMPARE_EQ(live.instant_spatial_position[1], head);
			QCOMPARE_EQ(live.instant_train_speed[1], speed);
			nativeRoute.sequence_of_block_sections = {baseSection};
		}
		// The cached stop stays upstream of a descent where a farther positive inverse fails.
		nativeRoute.sequence_of_block_sections = brakingRouteOfTwoArcs(5, 10, 0, -1);
		auto& downstream = nativeRoute.sequence_of_block_sections[0];
		downstream.code = 270;
		for (int arc = 0; arc < downstream.total_arcs; ++arc) {
			downstream.arcs_in_signalling_block_section[arc].speedLimit = cached.max_train_speed;
			downstream.arcs_in_signalling_block_section[arc].signalSpeedLimit = cached.max_train_speed;
		}
		downstream.arcs_in_signalling_block_section[0].speedInBraking = 0;
		downstream.arcs_in_signalling_block_section[1].speedInBraking = 8;
		Train live = cached;
		// Farther positive inverse is unavailable beyond the feasible cached stop.
		QCOMPARE_EQ(live.BrakDist_Block(live.Vbrak[1], 8, 10000, nativeRoute.sequence_of_block_sections.data(), 1), -1.0);
		live.trajectoryComputationIncludingMovingBlock(2);
		// Unavailable farther target does not discard a cached plan ending at an earlier stop.
		QCOMPARE_EQ(live.currentXob, 5000.0);
		QCOMPARE_EQ(live.currentVob, 0.0);
		QCOMPARE(live.stepBranch, 52);
		QCOMPARE_EQ(live.instant_spatial_position[2], cached.Sbrak[1]);
		QCOMPARE_EQ(live.instant_train_speed[2], cached.Vbrak[1]);
		nativeRoute = savedRoute;
	}
	// Executed Copenhagen geometry: the terminal ceiling recovery loses the farther stop by millimetres.
	{
		const QString path = QDir(QStringLiteral(EGTRAIN_TEST_SOURCE_DIR)).filePath("../Scenes/Copenhagen");
		const auto copenhagen = loadScene(path.toStdString());
		const SceneRunSelection firstService{{"A-Hillerod-Hundige", 1}};
		if (hasErrors(copenhagen.diagnostics) || hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), copenhagen.scene))
			|| hasErrors(buildOperationsFromScene(defaultRun(), copenhagen.scene, "baseline", firstService))
			|| defaultRun().numTrains != 1)
			QFAIL("Copenhagen arbitration fixture prepares committed native stock and route");
		Train live = defaultRun().trains[0];
		Route& route = defaultRun().infra.routes[live.indexOfRoute];
		const double head = 30462.886999999988, speed = 10.616039654442153;
		const double boundary = 30473.999999999989, ceiling = 11.111000000000001, stopTarget = 30544.999999999996;
		// Native builders precede the aspect speed pass; initialize clear runtime targets before imposing this witness.
		for (auto& block : route.sequence_of_block_sections) {
			block.code = 270;
			for (int index = 0; index < block.total_arcs; ++index)
				block.arcs_in_signalling_block_section[index].speedInBraking = live.max_train_speed;
		}
		for (int station = 0; station < live.numStations; ++station)
			route.sequence_of_block_sections[live.stationBlockSection[station]].arcs_in_signalling_block_section[live.stationArc[station]].speedInBraking = 0;
		for (auto& block : route.sequence_of_block_sections)
			for (int index = 0; index < block.total_arcs; ++index)
				if (block.arcs_in_signalling_block_section[index].endNode.X * 1000 == boundary)
					block.arcs_in_signalling_block_section[index].speedInBraking = ceiling;
		live.numStations = 0;
		live.CanEnter = true;
		live.departure_time = 0;
		live.counter = 1;
		live.GradientExceptionInBraking = true;
		live.BrakStep = 1;
		live.Sbrak[0] = head;
		live.Vbrak[0] = speed;
		live.Sbrak[1] = head + ceiling * timestep;
		live.Vbrak[1] = ceiling;
		live.instant_spatial_position[1] = head;
		live.instant_train_speed[1] = speed;
		live.currentXob = boundary;
		live.currentVob = ceiling;
		const Arc* arc = live.brakingArc(head, route.sequence_of_block_sections.data(), route.N_Block_Sections);
		double end = 0.0;
		// Locally force-valid Copenhagen recovery would consume the competing stop's last opportunity.
		if (arc == nullptr)
			QFAIL("locally force-valid Copenhagen recovery would consume the competing stop's last opportunity");
		QVERIFY(brakingTargetAdmissible(live, head, speed, ceiling, route.sequence_of_block_sections.data(), route.N_Block_Sections));
		QVERIFY(live.predictBraking(live.Sbrak[1], ceiling, 0, route.sequence_of_block_sections.data(), route.N_Block_Sections, end));
		QVERIFY(end > stopTarget - 0.002);
		bool stopped = false;
		for (int time = 2; time < 100; ++time) {
			const double oldHead = live.instant_spatial_position[time - 1], oldSpeed = live.instant_train_speed[time - 1];
			live.trajectoryComputationIncludingMovingBlock(time);
			if (time <= 3) {
				std::cout.precision(17);
				std::cout << "Copenhagen arbitration t=" << time << " target=" << live.currentXob << "/" << live.currentVob
						  << " state=" << live.instant_spatial_position[time] << "/" << live.instant_train_speed[time] << " eq=" << live.stepBranch << "\n";
			}
			// Copenhagen stop preempts recovery and retains actual cached continuation despite hypothetical acceleration ceiling.
			QCOMPARE_EQ(live.currentXob, stopTarget);
			QCOMPARE_EQ(live.currentVob, 0.0);
			QVERIFY(live.stepBranch != 54);
			QCOMPARE_EQ(live.instant_spatial_position[time - 1], oldHead);
			QCOMPARE_EQ(live.instant_train_speed[time - 1], oldSpeed);
			QCOMPARE_EQ(live.instant_spatial_position[time], oldHead + live.instant_train_speed[time] * timestep);
			if (live.stepBranch == 54 || live.currentXob != stopTarget)
				break;
			if (live.instant_train_speed[time] == 0) {
				stopped = true;
				QVERIFY2(near(live.instant_spatial_position[time], stopTarget - 0.002), "Copenhagen stop reaches anchored zero without late fallback");
				break;
			}
		}
		// Two-step Copenhagen arbitration finishes the exact stop without rewriting the initial state.
		QVERIFY(stopped);
		QCOMPARE_EQ(live.instant_spatial_position[1], head);
		QCOMPARE_EQ(live.instant_train_speed[1], speed);
	}
}

void TestOperationsBuilder::level4Transitions_data() {
	QTest::addColumn<bool>("reversed");
	QTest::newRow("forward") << false;
	QTest::newRow("reversed") << true;
}

// Real movement calls with native stock and in-memory authority snapshots isolate level-4 transitions.
void TestOperationsBuilder::level4Transitions() {
	QFETCH(bool, reversed);
	const QString fixture = QDir(QStringLiteral(EGTRAIN_TEST_SOURCE_DIR)).filePath("fixtures/scenes/crossovers");
	const auto loaded = loadScene(fixture.toStdString());
	const SceneRunSelection firstF1{{"F1", 1}};
	if (hasErrors(loaded.diagnostics) || hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), loaded.scene))
		|| hasErrors(buildOperationsFromScene(defaultRun(), loaded.scene, "baseline", firstF1)) || defaultRun().numTrains != 1)
		QFAIL("level-4 transition fixture prepares native crossover stock");
	const Train stock = defaultRun().trains[0];
	Route& route = defaultRun().infra.routes[stock.indexOfRoute];
	const Route savedRoute = route;
	const auto savedAuthorities = defaultRun().etcsMa;
	const auto restore = qScopeGuard([&] {
		route = savedRoute;
		defaultRun().etcsMa = savedAuthorities;
	});
	route.sequence_of_block_sections = brakingRoute(0, 10, 0);
	route.N_Block_Sections = 1;
	route.x_of_end_node = 10;
	route.reversed_direction = reversed;
	auto& section = route.sequence_of_block_sections[0];
	section.ID = "level4.block";
	section.GeoXBegNode = reversed ? 10000 : 0;
	section.SignallingLevel = 4;
	section.code = 270;
	auto& arc = section.arcs_in_signalling_block_section[0];
	arc.speedLimit = arc.signalSpeedLimit = arc.speedInBraking = stock.max_train_speed;
	auto authority = [&](double head, const std::string& leader) {
		MovementAuthority ma;
		ma.BSID = section.ID;
		ma.type = AuthorityKind::TrainEnd;
		ma.typePart = AuthorityTrainEnd::Tale;
		ma.ReversedDirection = reversed;
		ma.RelativePosEoA = head;
		ma.AbsPosEoA = reversed ? 10000 - head : head;
		ma.TrainInfo.trainDescription = leader;
		ma.TrainInfo.NextSectionID = "None";
		ma.TrainInfo.TrainSpeed = ma.TrainInfo.Acceleration = 0;
		return ma;
	};
	auto actual = [&](double head, double speed) {
		Train live = stock;
		live.numStations = 0;
		live.CanEnter = true;
		live.OutOfSimulation = false;
		live.departure_time = 0;
		live.counter = live.CounterFollowingMode = 0;
		live.IsTrainInFollowingMode = live.IsTrainCoupling = false;
		live.IsInUnintentionalDecoupling = live.IsTrainStoppedForEoA = live.BrakingForEoA = false;
		live.StoppedForServiceStop = false;
		live.instant_spatial_position[0] = live.instant_spatial_position[1] = head;
		live.instant_train_speed[0] = live.instant_train_speed[1] = speed;
		live.instant_spatial_position[2] = live.instant_train_speed[2] = -123;
		live.stepBranch = -123;
		live.previousXob = live.previousVob = live.currentXob = live.currentVob = 0;
		return live;
	};
	{
		Train live = actual(1000, 20);
		// The tail of a train behind lies at least both train lengths and the margin behind the head of this one.
		auto behind = authority(600, "BEHIND");
		behind.TrainInfo.TrainSpeed = 35;
		behind.TrainInfo.Acceleration = -0.5;
		defaultRun().etcsMa = {behind};
		arc.speedInBraking = 0;
		live.trajectoryComputationIncludingMovingBlock(2);
		// A behind braking Tale cannot project into a forward authority in either direction.
		QCOMPARE_EQ(live.currentXob, 10000.0);
		QVERIFY(!live.BrakingForEoA);
		arc.speedInBraking = stock.max_train_speed;
	}
	{
		// A coupled train keeps its own leader as a target even where the leader goes on to another section, but a third train that
		// goes elsewhere is a stop target for it. Faster than its leader, the train keeps its braking distance to the point where
		// the leader would stop; at the speed of the leader it follows the leader at that speed.
		Train live = actual(1000, 20);
		live.IsTrainInFollowingMode = true;
		live.LeadingTrainInFollowingMode = "LEADER";
		auto diverging = authority(1200, "OTHER");
		diverging.TrainInfo.NextSectionID = "elsewhere";
		diverging.TrainInfo.TrainSpeed = 15;
		const auto other = live.authorityTarget(diverging, route.sequence_of_block_sections.data(), 1, 0, 1000, 20, 20);
		QCOMPARE_EQ(other.speed, 0.0);
		QVERIFY(!other.moved);
		diverging.TrainInfo.trainDescription = "LEADER";
		const auto own = live.authorityTarget(diverging, route.sequence_of_block_sections.data(), 1, 0, 1000, 20, 20);
		QCOMPARE_EQ(own.speed, 0.0);
		QVERIFY(own.moved && own.position > other.position);
		const auto matched = live.authorityTarget(diverging, route.sequence_of_block_sections.data(), 1, 0, 1000, 15, 15);
		QCOMPARE_EQ(matched.speed, 15.0);
	}
	{
		Train live = actual(1000, 10);
		auto front = authority(1020, "FRONT");
		front.typePart = AuthorityTrainEnd::Front;
		front.TrainInfo.TrainSpeed = 10.01;
		defaultRun().etcsMa = {front};
		live.IsTrainCoupling = true;
		live.Predicted_MA_To_CoupleAt = front;
		arc.signalSpeedLimit = 10;
		live.trajectoryComputationIncludingMovingBlock(2);
		QVERIFY2(!live.IsTrainInFollowingMode, "same-direction Front cannot activate stale coupling");
		front.ReversedDirection = !reversed;
		defaultRun().etcsMa = {front};
		live = actual(1000, 10);
		live.trajectoryComputationIncludingMovingBlock(2);
		// Opposing Front remains a stopping authority in either route direction.
		QVERIFY(near(live.currentXob, 1020));
		QCOMPARE_EQ(live.currentVob, 0.0);
		QVERIFY(live.BrakingForEoA);
		arc.signalSpeedLimit = stock.max_train_speed;
	}
	for (double leaderSpeed : {0.2, 0.0}) {
		Train live = actual(1000, 10);
		auto leader = authority(1200, "STOPPING");
		leader.TrainInfo.TrainSpeed = leaderSpeed;
		leader.TrainInfo.Acceleration = -0.5;
		defaultRun().etcsMa = {leader};
		const double raw = live.authorityRoutePosition(leader, section);
		double end = 0;
		// A one-step native stop has no right-endpoint displacement at either leader speed.
		QVERIFY(live.predictBraking(raw, leaderSpeed, 0, &section, 1, end));
		QCOMPARE_EQ(end, raw);
		live.trajectoryComputationIncludingMovingBlock(2);
		// Projected stop excludes the inverse anchor holdback and stays fixed when the leader reaches zero.
		QCOMPARE_EQ(live.currentXob, raw);
		QCOMPARE_EQ(live.currentVob, 0.0);
	}
	{
		const Arc originalArc = arc;
		const Node originalEnd = section.end_node;
		const double originalRouteEnd = route.x_of_end_node;
		arc.endNode.X = section.end_node.X = route.x_of_end_node = 1.001;
		arc.endNode.station = 1;
		arc.endNode.stationName = stock.Stations[stock.numStations - 1].stationName;
		arc.speedInBraking = 0;
		for (bool dwellComplete : {false, true}) {
			Train live = actual(1000, 0);
			live.numStations = 1;
			live.Stations[0] = stock.Stations[stock.numStations - 1];
			live.stationBlockSection[0] = live.stationArc[0] = 0;
			live.Stations[0].StopTime = dwellComplete ? 0 : 3;
			live.Stations[0].StepStopped = 1;
			live.ScheduledDepartures[0] = 0;
			live.stop = 1;
			live.StoppedForServiceStop = true;
			live.Last_MA_StoppedAt = live.Last_Received_MA = authority(1000.002, "OLD");
			live.IsTrainStoppedForEoA = live.BrakingForEoA = true;
			defaultRun().etcsMa = {authority(1000.005, "NEW")};
			live.trajectoryComputationIncludingMovingBlock(2);
			// Station hold and departure cannot cross a replacement authority within the station window.
			QCOMPARE_EQ(live.instant_spatial_position[2], 1000.0);
			QCOMPARE_EQ(live.instant_train_speed[2], 0.0);
			QVERIFY(live.StoppedForServiceStop);
			QCOMPARE(live.stop, 1);
			QVERIFY(near(live.currentXob, 1000.005));
			if (dwellComplete) {
				defaultRun().etcsMa.clear();
				live.trajectoryComputationIncludingMovingBlock(3);
				// Completed station service can depart once the replacement authority clears.
				QVERIFY(!live.StoppedForServiceStop);
				QVERIFY(live.instant_train_speed[3] > 0);
			}
		}
		arc = originalArc;
		section.end_node = originalEnd;
		route.x_of_end_node = originalRouteEnd;
	}
	const auto saved = authority(1000.002, "SAVED");
	{
		Train live = actual(1000, 0);
		live.Last_MA_StoppedAt = live.Last_Received_MA = saved;
		live.IsTrainStoppedForEoA = live.BrakingForEoA = true;
		auto failure = authority(1000.001, "signal_failure:test");
		failure.type = AuthorityKind::SignalFailure; // A synthetic competing snapshot, not a canonical incident position.
		defaultRun().etcsMa = {saved, failure};
		live.trajectoryComputationIncludingMovingBlock(2);
		// Saved Tale holds actual state, not the newly selected failure position.
		QVERIFY(live.IsTrainStoppedForEoA);
		QCOMPARE_EQ(live.instant_spatial_position[2], 1000.0);
		QCOMPARE_EQ(live.instant_train_speed[2], 0.0);
		QCOMPARE(live.Last_Received_MA.type, AuthorityKind::SignalFailure);
	}
	for (bool replacement : {false, true}) {
		Train live = actual(1000, 0);
		live.Last_MA_StoppedAt = live.Last_Received_MA = saved;
		live.IsTrainStoppedForEoA = live.BrakingForEoA = true;
		live.stop = 1;
		defaultRun().etcsMa.clear();
		if (replacement)
			defaultRun().etcsMa.push_back(authority(1000.003, "NEW"));
		live.trajectoryComputationIncludingMovingBlock(2);
		// Removed saved Tale releases to the actual-state successor, retaining new near Tale or open acceleration.
		QVERIFY(!live.IsTrainStoppedForEoA);
		if (replacement) {
			QCOMPARE(live.stepBranch, 54);
			QCOMPARE_EQ(live.instant_spatial_position[2], 1000.0);
			QCOMPARE_EQ(live.instant_train_speed[2], 0.0);
			QVERIFY(near(live.currentXob, 1000.003));
			QVERIFY(live.BrakingForEoA);
			QCOMPARE(live.stop, 1);
		} else {
			QCOMPARE(live.stepBranch, 1);
			QVERIFY(live.instant_spatial_position[2] > 1000);
			QVERIFY(live.instant_train_speed[2] > 0);
		}
	}
	for (int mismatch = 0; mismatch < 6; ++mismatch) {
		Train live = actual(1000, 0);
		live.Last_MA_StoppedAt = saved;
		live.IsTrainStoppedForEoA = live.BrakingForEoA = true;
		auto changed = saved;
		if (mismatch == 0) changed.type = AuthorityKind::SignalFailure;
		if (mismatch == 1) changed.typePart = AuthorityTrainEnd::Front;
		if (mismatch == 2) changed.ReversedDirection = !reversed;
		if (mismatch == 3) changed.AbsPosEoA += 1;
		if (mismatch == 4) live.Last_MA_StoppedAt.RelativePosEoA = 999;
		if (mismatch == 5) live.Last_MA_StoppedAt.RelativePosEoA = 1005;
		defaultRun().etcsMa = {changed};
		live.checkIfMovementAuthorityStillValid(0, 1000, section);
		// Saved hold rejects changed identity, moved authority, behind or out-of-range distance.
		QVERIFY(!live.IsTrainStoppedForEoA);
		QVERIFY(!live.BrakingForEoA);
	}
	{
		Train live = actual(1000, 0);
		auto behind = authority(999, "BEHIND");
		live.Last_Received_MA = behind;
		live.BrakingForEoA = true;
		defaultRun().etcsMa = {behind};
		live.trajectoryComputationIncludingMovingBlock(2);
		// A behind authority cannot be captured as a stationary hold.
		QVERIFY(!live.IsTrainStoppedForEoA);
		QVERIFY(live.instant_spatial_position[2] > 1000);
	}
	{
		// Cache identity uses the same route conversion as the published authority, including mirrored roundoff.
		const double target = reversed ? section.GeoXBegNode - saved.AbsPosEoA + section.start_node.X * 1000 : saved.AbsPosEoA;
		const double terminal = target - 0.002;
		Train live = actual(terminal, 0.1);
		live.IsTrainInFollowingMode = true;
		live.LeadingTrainInFollowingMode = saved.TrainInfo.trainDescription;
		live.CounterFollowingMode = live.counter = 1;
		live.BrakStep = 1;
		live.Sbrak[0] = live.Sbrak[1] = terminal;
		live.Vbrak[0] = 0.1;
		live.Vbrak[1] = 0;
		live.currentXob = target;
		live.currentVob = 0;
		defaultRun().etcsMa = {saved};
		live.trajectoryComputationIncludingMovingBlock(2);
		// Active following cannot replace a native anchored zero-speed terminal.
		QCOMPARE(live.stepBranch, 52);
		QCOMPARE_EQ(live.instant_spatial_position[2], terminal);
		QCOMPARE_EQ(live.instant_train_speed[2], 0.0);
	}
	{
		Train control = actual(1000, 10);
		auto front = authority(1020, "FRONT_ONLY");
		front.typePart = AuthorityTrainEnd::Front;
		front.TrainInfo.TrainSpeed = 10;
		defaultRun().etcsMa = {front};
		arc.signalSpeedLimit = 10;
		Train live = control;
		live.IsTrainInFollowingMode = true;
		live.LeadingTrainInFollowingMode = "FRONT_ONLY";
		live.CounterFollowingMode = 1;
		control.trajectoryComputationIncludingMovingBlock(2);
		live.trajectoryComputationIncludingMovingBlock(2);
		// An ineligible live Front produces no following proposal and preserves the complete normal result.
		QCOMPARE(live.stepBranch, control.stepBranch);
		QCOMPARE_EQ(live.instant_spatial_position[2], control.instant_spatial_position[2]);
		QCOMPARE_EQ(live.instant_train_speed[2], control.instant_train_speed[2]);
		QCOMPARE(live.counter, control.counter);
		QCOMPARE_EQ(live.instant_train_tractive_effort[2], control.instant_train_tractive_effort[2]);
		QCOMPARE_EQ(live.instant_train_energy_consumption[2], control.instant_train_energy_consumption[2]);
		arc.signalSpeedLimit = stock.max_train_speed;
	}
	for (int intent = 0; intent < 3; ++intent) {
		Train live = actual(1000, 10);
		auto leader = authority(1020, "LIVE");
		leader.TrainInfo.TrainSpeed = intent == 0 ? 10 : intent == 1 ? 1
																	 : 9.9;
		leader.TrainInfo.Acceleration = intent == 0 ? 0 : intent == 1 ? -0.5
																	  : -0.9;
		defaultRun().etcsMa = {leader};
		live.IsTrainInFollowingMode = true;
		live.LeadingTrainInFollowingMode = "LIVE";
		live.CounterFollowingMode = 1;
		arc.signalSpeedLimit = 10;
		const double minimum = live.brakingCurveSpeed(10, arc);
		live.trajectoryComputationIncludingMovingBlock(2);
		// Force-invalid leader-relative intent preserves braking; admissible nonbraking following still runs.
		QVERIFY(live.instant_train_speed[2] >= minimum);
		QVERIFY(live.instant_train_speed[2] <= 10);
		if (intent == 1)
			QVERIFY(live.stepBranch != 1002);
		else
			QCOMPARE(live.stepBranch, 1002);
		if (intent != 1) {
			const double effort = live.total_train_mass * live.massFactor * (live.instant_train_speed[2] - 10) / timestep
				+ live.total_train_resistances(10, arc.gradient, arc.curvature);
			// Accepted following effort and power use its own actual speed change and resistance.
			QVERIFY(near(live.instant_train_tractive_effort[2], effort));
			QVERIFY(near(live.instant_train_power_consumption[2], effort * 10));
		}
		arc.signalSpeedLimit = stock.max_train_speed;
	}
}

void TestOperationsBuilder::stationaryBrakingCompletesDwell() {
	const QString fixture = QDir(QStringLiteral(EGTRAIN_TEST_SOURCE_DIR)).filePath("fixtures/scenes/crossovers");
	const auto loaded = loadScene(fixture.toStdString());
	const SceneRunSelection firstF1{{"F1", 1}};
	if (hasErrors(loaded.diagnostics) || hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), loaded.scene))
		|| hasErrors(buildOperationsFromScene(defaultRun(), loaded.scene, "baseline", firstF1)) || defaultRun().numTrains != 1)
		QFAIL("level-4 transition fixture prepares native crossover stock");
	const auto savedAuthorities = defaultRun().etcsMa;
	const auto restoreAuthorities = qScopeGuard([&savedAuthorities] { defaultRun().etcsMa = savedAuthorities; });
	defaultRun().etcsMa.clear();
	Train service = defaultRun().trains[0];
	const int station = service.numStations - 1;
	const double head = service.stationRoutePositionMeters(station) - 0.002;
	service.CanEnter = true;
	service.departure_time = 0;
	service.counter = 0;
	service.Stations[station].StepStopped = 0;
	service.Stations[station].StopTime = 3;
	service.ScheduledDepartures[station] = 7;
	service.instant_spatial_position[1] = head;
	service.instant_train_speed[1] = 0;
	for (int time = 2; time <= 8; ++time) {
		service.trajectoryComputationIncludingMovingBlock(time);
		// Zero-speed braking fallback preserves the first service entry clock throughout dwell.
		QCOMPARE(service.stop, 2);
		QCOMPARE_EQ(service.currentXob, service.stationRoutePositionMeters(station));
		// Real-path stationary braking completes dwell and scheduled departure without resetting the clock.
		if (time <= 7) {
			QVERIFY(service.StoppedForServiceStop);
			QCOMPARE_EQ(service.instant_train_speed[time], 0.0);
		} else {
			QVERIFY(!service.StoppedForServiceStop);
			QVERIFY(service.instant_train_speed[time] > 0);
			QVERIFY(service.instant_spatial_position[time] > service.stationRoutePositionMeters(station));
		}
	}
}

void TestOperationsBuilder::signalFailureEvidence_data() {
	QTest::addColumn<bool>("reversed");
	QTest::newRow("forward") << false;
	QTest::newRow("reversed") << true;
}

// A route of three sections of 1 km with a failed third section. The leading train stands at the red aspect of the second
// section and the train behind it stands at the red aspect of the first, held by the leader.
void TestOperationsBuilder::signalFailureEvidence() {
	QFETCH(bool, reversed);
	const QString fixture = QDir(QStringLiteral(EGTRAIN_TEST_SOURCE_DIR)).filePath("fixtures/scenes/crossovers");
	const auto loaded = loadScene(fixture.toStdString());
	const SceneRunSelection firstF1{{"F1", 1}};
	if (hasErrors(loaded.diagnostics) || hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), loaded.scene))
		|| hasErrors(buildOperationsFromScene(defaultRun(), loaded.scene, "baseline", firstF1)) || defaultRun().numTrains != 1)
		QFAIL("signal failure evidence fixture prepares native crossover stock");
	const Train stock = defaultRun().trains[0];
	Route& route = defaultRun().infra.routes[stock.indexOfRoute];
	const Route savedRoute = route;
	const auto savedAuthorities = defaultRun().etcsMa;
	const auto restore = qScopeGuard([&] {
		route = savedRoute;
		defaultRun().etcsMa = savedAuthorities;
	});
	route.sequence_of_block_sections = {brakingRoute(0, 1, 0)[0], brakingRoute(1, 2, 0)[0], brakingRoute(2, 3, 0)[0]};
	route.N_Block_Sections = 3;
	route.x_of_end_node = 3;
	route.reversed_direction = reversed;
	for (int k = 0; k < 3; ++k) {
		Section& section = route.sequence_of_block_sections[k];
		section.ID = "evidence." + std::to_string(k);
		section.GeoXBegNode = reversed ? 10000 : 0;
		section.SignallingLevel = 0;
		section.code = 270;
		section.state = k < 2 ? SignalState::Red : SignalState::Green;
		Arc& arc = section.arcs_in_signalling_block_section[0];
		arc.speedLimit = arc.signalSpeedLimit = arc.speedInBraking = stock.max_train_speed;
	}
	// The authority a failure of the third section gives, anchored at the end of the second.
	auto failure = [&](const std::string& description) {
		MovementAuthority ma;
		ma.BSID = "evidence.1";
		ma.type = AuthorityKind::SignalFailure;
		ma.typePart = AuthorityTrainEnd::Front;
		ma.ReversedDirection = reversed;
		ma.EoA_Dist_From_BSID_Beg = 1000;
		ma.AbsPosEoA = reversed ? 9000 : 2000;
		ma.TrainInfo.trainDescription = description;
		ma.TrainInfo.NextSectionID = "evidence.2";
		return ma;
	};
	auto standing = [&](double head) {
		Train live = stock;
		live.numStations = 0;
		live.CanEnter = true;
		live.OutOfSimulation = false;
		live.departure_time = 0;
		live.counter = live.CounterFollowingMode = 0;
		live.IsTrainInFollowingMode = live.IsTrainCoupling = false;
		live.IsInUnintentionalDecoupling = live.IsTrainStoppedForEoA = live.BrakingForEoA = false;
		live.StoppedForServiceStop = false;
		live.directIncidentIds.clear();
		live.firstDirectIncidentTime = live.firstDirectIncidentLocation = -1.0;
		live.instant_spatial_position[0] = live.instant_spatial_position[1] = head;
		live.instant_train_speed[0] = live.instant_train_speed[1] = 0;
		live.currentXob = live.currentVob = 0;
		return live;
	};
	const auto runStep = [](Train& train) { train.trajectoryComputationIncludingMovingBlock(2); };
	defaultRun().etcsMa = {failure("signal_failure:incident.test")};
	Train leader = standing(1999.9999);
	Train follower = standing(999.9999);
	runStep(leader);
	runStep(follower);
	// A train held at the red aspect before a failed section records the failure on the first step.
	QVERIFY(leader.directIncidentIds == std::vector<std::string>({"incident.test"}));
	QCOMPARE_EQ(leader.firstDirectIncidentTime, 2 * timestep);
	QCOMPARE_EQ(leader.firstDirectIncidentLocation, defaultRun().etcsMa.front().AbsPosEoA);
	QCOMPARE_EQ(leader.instant_train_speed[2], 0.0);
	// A train held only by the train ahead records no failure.
	QVERIFY(follower.directIncidentIds.empty());
	QCOMPARE_EQ(follower.instant_train_speed[2], 0.0);
	Train shortOfEntry = standing(1950);
	runStep(shortOfEntry);
	QVERIFY2(shortOfEntry.directIncidentIds.empty(), "a train that stands 50 m before the failed section records no failure");
	route.sequence_of_block_sections[1].state = SignalState::Green;
	Train clearAspect = standing(1999.9999);
	runStep(clearAspect);
	QVERIFY2(clearAspect.directIncidentIds.empty(), "a train that stands at an aspect that is not red records no failure");
	route.sequence_of_block_sections[1].state = SignalState::Red;
	MovementAuthority elsewhere = failure("signal_failure:incident.test");
	elsewhere.TrainInfo.NextSectionID = "evidence.9";
	defaultRun().etcsMa = {elsewhere};
	Train otherRoute = standing(1999.9999);
	runStep(otherRoute);
	QVERIFY2(otherRoute.directIncidentIds.empty(), "a failed section that does not follow on the route of the train is not recorded");
	MovementAuthority opposing = failure("signal_failure:incident.test");
	opposing.ReversedDirection = !reversed;
	defaultRun().etcsMa = {opposing};
	Train otherDirection = standing(1999.9999);
	runStep(otherDirection);
	QVERIFY2(otherDirection.directIncidentIds.empty(), "a failure authority of the opposite direction is not recorded");
	defaultRun().etcsMa = {failure("single_track:lock.1")};
	Train singleTrack = standing(1999.9999);
	runStep(singleTrack);
	QVERIFY2(singleTrack.directIncidentIds.empty(), "a held single-track section is not recorded as a signal failure");
}

// Passenger time windows of the fixture after a scene is prepared with a seed.
static std::vector<double> sampledWindows(const SceneModel& scene, unsigned long seed) {
	initial_variables.randomSeed = seed;
	std::vector<double> windows;
	if (hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene))
		|| hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.base")))
		return windows;
	for (const Passenger& passenger : defaultRun().passengers)
		for (const Journey& journey : passenger.Journeys) {
			windows.push_back(journey.Actual_Planned_Departure_Time);
			windows.push_back(journey.Actual_Planned_Arrival_Time);
		}
	return windows;
}

void TestOperationsBuilder::seedsGiveRepeatableDraws() {
	const SceneModel scene = completeScene();
	const unsigned long savedSeed = initial_variables.randomSeed;
	const auto restoreSeed = qScopeGuard([savedSeed] {
		initial_variables.randomSeed = savedSeed;
		defaultRun().numberGenerator = NumberGenerator(kDefaultRandomSeed);
	});
	Train train;
	train.run_ = &defaultRun();
	train.number_of_wagons = 3.0;
	train.MAX_OnBoard_Passengers = trainPassengerCapacity(train.number_of_wagons);
	const double dwellA = seededDwellTime(train, 0.5, 800, 800, kSeedA);
	QVERIFY2(near(dwellA, seededDwellTime(train, 0.5, 800, 800, kSeedA)), "equal seeds give equal dwell times");
	QVERIFY2(!near(dwellA, seededDwellTime(train, 0.5, 800, 800, kSeedB)), "different seeds give different dwell times");

	// Draws continue from the generator state instead of restarting for every car.
	defaultRun().numberGenerator = NumberGenerator(kSeedA);
	const double firstStop = train.computePaxDependentDwellTimeAtStations(800, 800, 0.5, kDefaultPassengerDwellCoefficients);
	const double secondStop = train.computePaxDependentDwellTimeAtStations(800, 800, 0.5, kDefaultPassengerDwellCoefficients);
	// A second stop draws on from the first.
	QVERIFY(near(firstStop, dwellA));
	QVERIFY(!near(firstStop, secondStop));

	const std::vector<double> windowsA = sampledWindows(scene, kSeedA);
	// The fixture has two sampled journeys.
	QCOMPARE(windowsA.size(), std::size_t(4));
	// Equal seeds sample equal passenger windows.
	QCOMPARE(sampledWindows(scene, kSeedA), windowsA);
	QVERIFY2(sampledWindows(scene, kSeedB) != windowsA, "different seeds sample different passenger windows");
	// A run with another seed in between does not change a rerun.
	QCOMPARE(sampledWindows(scene, kSeedA), windowsA);
	// The seed of the run is kept in the run settings.
	QCOMPARE(initial_variables.randomSeed, kSeedA);
}

// Neither the dwell computation nor the scene preparation leaves a file in the working directory.
void TestOperationsBuilder::preparesWithoutFileAccess() {
	const SceneModel scene = completeScene();
	const unsigned long savedSeed = initial_variables.randomSeed;
	const auto restoreSeed = qScopeGuard([savedSeed] {
		initial_variables.randomSeed = savedSeed;
		defaultRun().numberGenerator = NumberGenerator(kDefaultRandomSeed);
	});
	QTemporaryDir workDir;
	const QString previousDir = QDir::currentPath();
	// Temporary working directory.
	QVERIFY(workDir.isValid());
	QVERIFY(QDir::setCurrent(workDir.path()));
	const auto restoreDir = qScopeGuard([&previousDir] { QDir::setCurrent(previousDir); });
	Train train;
	train.run_ = &defaultRun();
	train.number_of_wagons = 3.0;
	train.MAX_OnBoard_Passengers = trainPassengerCapacity(train.number_of_wagons);
	seededDwellTime(train, 0.5, 800, 800);
	QVERIFY2(!sampledWindows(scene, kSeedA).empty(), "the scene is prepared in the temporary directory");
	const QStringList entries = QDir(workDir.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
	QVERIFY2(entries.isEmpty(), ("no file appears in the working directory (found: " + entries.join(",").toStdString() + ")").c_str());
	QVERIFY2(QDir::setCurrent(previousDir), "working directory restored");
}

// Block sections of 2 km on the heap, in an array of exactly n, so that a sanitizer reports an
// access before the first or after the last section. The speed limit and the train length are
// the ones of the characterization line scene.
static std::vector<Section> boundarySections(int n) {
	std::vector<Section> sections(n);
	for (int i = 0; i < n; ++i) {
		Section& section = sections[i];
		section.ID = "@boundary." + std::to_string(i) + "@";
		section.start_node.X = 2.0 * i;
		section.end_node.X = 2.0 * (i + 1);
		section.arcs_in_signalling_block_section.resize(1);
		section.total_arcs = 1;
		section.arcs_in_signalling_block_section[0].speedLimit = 36.111111111111;
	}
	return sections;
}

// Sections 0 to 3 of the level west and 4 to 7 of the level east, after the signalling step has run on them as a route, for a
// train whose tail is in the section tail and whose head is in the next one.
static std::vector<Section> borderAspects(int west, int east, int tail) {
	std::vector<Section> sections = boundarySections(8);
	for (int i = 0; i < 8; ++i) {
		sections[i].SignallingLevel = i < 4 ? west : east;
		sections[i].code = 270;
		sections[i].arcs_in_signalling_block_section[0].signalSpeedLimit = 999;
	}
	std::vector<Route> savedRoutes;
	savedRoutes.swap(defaultRun().infra.routes);
	const int savedRouteCount = defaultRun().infra.numRoutes;
	const auto savedOccupied = defaultRun().blocksOccupied;
	defaultRun().infra.routes.resize(1);
	defaultRun().infra.routes[0].N_Block_Sections = 8;
	defaultRun().infra.routes[0].sequence_of_block_sections = std::move(sections);
	defaultRun().infra.numRoutes = 1;
	defaultRun().infra.numberRouteSections();
	defaultRun().blocksOccupied = {defaultRun().infra.routes[0].sequence_of_block_sections[tail].ID,
		defaultRun().infra.routes[0].sequence_of_block_sections[tail + 1].ID};
	activateMixedSignallingSystem(defaultRun());
	sections = std::move(defaultRun().infra.routes[0].sequence_of_block_sections);
	defaultRun().blocksOccupied = savedOccupied;
	defaultRun().infra.numRoutes = savedRouteCount;
	defaultRun().infra.routes.swap(savedRoutes);
	defaultRun().infra.numberRouteSections();
	return sections;
}

static double borderLimit(const Section& section) {
	return section.arcs_in_signalling_block_section[0].signalSpeedLimit;
}

// The codes of the sections first to last, each followed by a space.
static std::string aspectChain(const std::vector<Section>& sections, int first, int last) {
	std::string codes;
	for (int i = first; i <= last; ++i)
		codes += std::to_string(static_cast<int>(sections[i].code)) + " ";
	return codes;
}

void TestOperationsBuilder::levelBorderAspects_data() {
	QTest::addColumn<int>("level");
	QTest::newRow("level 1") << 1;
	QTest::newRow("level 2") << 2;
}

// At a border between level 0 and level 1 or 2 an occupied section keeps code 0 and the sections behind it get the
// chain of their own level, on both sides of the border.
void TestOperationsBuilder::levelBorderAspects() {
	QFETCH(int, level);
	const std::string name = "level " + std::to_string(level);
	// The tail is in the last section of level 0 and the head in the first section of the other level.
	std::vector<Section> sections = borderAspects(0, level, 3);
	const std::string headInLevel = "a section of level 0 keeps code 0 while the head of its train is in " + name;
	QVERIFY2(aspectChain(sections, 0, 4) == "270 180 75 0 0 ", headInLevel.c_str());
	QVERIFY2(borderLimit(sections[2]) == signalCode1, headInLevel.c_str());
	QVERIFY2(borderLimit(sections[1]) == 999, headInLevel.c_str());
	// The train is two sections past the border, so only the chain behind it crosses the border.
	sections = borderAspects(0, level, 5);
	const std::string behindLevel = "a section of level 0 behind an occupied section of " + name + " keeps the chain of level 0";
	QVERIFY2(aspectChain(sections, 2, 6) == "270 180 75 0 0 ", behindLevel.c_str());
	QVERIFY2(borderLimit(sections[4]) == 999, behindLevel.c_str());
	QVERIFY2(borderLimit(sections[3]) == 999, behindLevel.c_str());
	// The same two positions with the levels the other way round.
	sections = borderAspects(level, 0, 3);
	const std::string headInLevel0 = "a section of " + name + " keeps code 0 while the head of its train is in level 0";
	QVERIFY2(aspectChain(sections, 0, 4) == "270 180 75 0 0 ", headInLevel0.c_str());
	QVERIFY2(borderLimit(sections[2]) == 999, headInLevel0.c_str());
	sections = borderAspects(level, 0, 4);
	QVERIFY2(aspectChain(sections, 1, 5) == "270 180 75 0 0 ",
		("a section of " + name + " before an occupied section of level 0 shows 75").c_str());
	sections = borderAspects(level, 0, 5);
	QVERIFY2(aspectChain(sections, 2, 6) == "270 180 75 0 0 ",
		("the sections of " + name + " continue the chain behind a section of level 0 with code 75").c_str());
	const std::string keepsLimit = "the routine of " + name + " leaves the speed limit of a level 0 section with code 75";
	QVERIFY2(borderLimit(sections[4]) == signalCode1, keepsLimit.c_str());
	QVERIFY2(borderLimit(sections[3]) == 999, keepsLimit.c_str());
	QVERIFY2(borderLimit(sections[2]) == 999, keepsLimit.c_str());
	// A section without a level takes the chain of an occupied section of level 1 or 2 and of no other level.
	sections = borderAspects(kSignallingLevelUnset, level, 4);
	QVERIFY2(aspectChain(sections, 1, 5) == "270 180 75 0 0 ",
		("a section without a level takes the chain behind an occupied section of " + name).c_str());
}

void TestOperationsBuilder::unsetLevelTakesNoChainOfLevel0() {
	const std::vector<Section> sections = borderAspects(kSignallingLevelUnset, 0, 4);
	// A section without a level takes no chain behind an occupied section of level 0.
	QCOMPARE(aspectChain(sections, 1, 5), "270 270 270 0 0 ");
}

// A train whose delayed position at index 1 is headPosition.
static void placeBoundaryTrain(Train& train, double headPosition) {
	train.type = "T";
	train.ID = 1.0;
	train.indexOfRoute = 0;
	train.train_length = 70.0;
	train.departure_time = 0.0;
	train.CanEnter = true;
	train.OutOfSimulation = false;
	train.instant_spatial_position = {headPosition - 100.0, headPosition};
}

// The section before a train that sits on the first section of its route is not read when that
// section starts with a virtual signal.
void TestOperationsBuilder::firstRouteSectionWithVirtualSignal() {
	std::vector<Route> savedRoutes;
	savedRoutes.swap(defaultRun().infra.routes);
	defaultRun().infra.routes.resize(1);
	defaultRun().infra.routes[0].x_of_end_node = 100.0;
	const double savedDelay = defaultRun().signallingDelay;
	const auto savedOccupied = defaultRun().blocksOccupied;
	const auto savedConnected = defaultRun().blocksConnected;
	const auto restore = qScopeGuard([&] {
		defaultRun().signallingDelay = savedDelay;
		defaultRun().blocksOccupied = savedOccupied;
		defaultRun().blocksConnected = savedConnected;
		defaultRun().infra.routes.swap(savedRoutes);
	});
	defaultRun().signallingDelay = 0.0;

	// The tail is in the second section of the route, which follows a first section that starts with a
	// virtual signal. The first section is the second half of a double switch over two sections of the infrastructure.
	// The section before the route is a double switch too and is poisoned for a sanitizer, so that
	// reading it is reported, and it releases visibly when it is read in a plain build.
	const int savedBlocks = defaultRun().infra.numBlocks;
	std::vector<Section> savedSections(2);
	savedSections.swap(defaultRun().infra.sections);
	defaultRun().infra.numBlocks = 2;
	defaultRun().infra.sections[0].ID = "@boundary.a@";
	defaultRun().infra.sections[1].ID = "@boundary.b@";
	std::vector<Section> storage = boundarySections(3);
	Section* sections = storage.data() + 1;
	storage[0].ID = "@boundary.a@-2.0/@boundary.b@-2.0";
	sections[0].ID = "@boundary.a@-1.0/@boundary.b@-1.0";
	sections[0].start_node.virtualSignal = true;
	Train train;
	train.run_ = &defaultRun();
	placeBoundaryTrain(train, 5000.0);
	defaultRun().blocksOccupied.clear();
	defaultRun().blocksConnected.clear();
#ifdef TEST_ADDRESS_SANITIZER
	ASAN_POISON_MEMORY_REGION(&storage[0], sizeof(Section));
#endif
	train.Det_Section_Occupied_By_Train(1, sections, 2);
#ifdef TEST_ADDRESS_SANITIZER
	ASAN_UNPOISON_MEMORY_REGION(&storage[0], sizeof(Section));
#endif
	const bool beforeRouteUntouched = std::find(defaultRun().blocksConnected.begin(), defaultRun().blocksConnected.end(),
										  storage[0].ID)
		== defaultRun().blocksConnected.end();
	savedSections.swap(defaultRun().infra.sections);
	defaultRun().infra.numBlocks = savedBlocks;
	// A first section that starts with a virtual signal has no double switch before it to release.
	QCOMPARE(defaultRun().blocksOccupied.size(), std::size_t(1));
	QCOMPARE(defaultRun().blocksOccupied.front(), sections[1].ID);
	QVERIFY(beforeRouteUntouched);
}

// The trains of the run are exactly those of the last build, and a reset releases them.
void TestOperationsBuilder::trainStorageHoldsLastBuild() {
	const auto clearLists = qScopeGuard([] {
		defaultRun().passengers.clear();
		defaultRun().platforms.clear();
	});
	const auto buildTrains = [](int count) {
		SceneModel scene = completeScene();
		scene.services[0].hasRepeatCount = true;
		scene.services[0].repeatCount = count;
		const auto infrastructure = buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
		return hasErrors(infrastructure) ? infrastructure : buildOperationsFromScene(defaultRun(), scene, "scenario.base");
	};
	for (const int count : {3, 5, 2}) {
		QVERIFY2(!hasErrors(buildTrains(count)), "train storage fixture builds");
		// The train storage holds exactly the trains of the build.
		QCOMPARE(defaultRun().numTrains, count);
		QCOMPARE(defaultRun().trains.size(), static_cast<std::size_t>(count));
		QCOMPARE(defaultRun().trains.capacity(), static_cast<std::size_t>(count));
	}

	// A platform list that an infrastructure build fills again to the same size is not described by the old index.
	const auto platformCountBefore = defaultRun().platforms.size();
	// An infrastructure build clears the platform index.
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), completeScene())));
	QCOMPARE(defaultRun().platforms.size(), platformCountBefore);
	QVERIFY(!defaultRun().platformIndex.covers(defaultRun().platforms));
	QVERIFY2(!hasErrors(buildTrains(2)), "train storage fixture builds again");

	const Regional* const keptStorage = defaultRun().trains.data();
	SceneModel rejected = completeScene();
	// A rejected build leaves the train storage untouched.
	QVERIFY(hasErrors(buildOperationsFromScene(defaultRun(), rejected, "scenario.missing")));
	QVERIFY(defaultRun().trains.data() == keptStorage);
	QCOMPARE(defaultRun().trains.size(), std::size_t(2));
	QVERIFY(!defaultRun().trains[0].Stations.empty());

	// A build indexes the passengers and the platforms.
	QVERIFY(defaultRun().passengerIndex.covers(defaultRun().passengers));
	QVERIFY(defaultRun().platformIndex.covers(defaultRun().platforms));
	const std::size_t passengerCount = defaultRun().passengers.size();
	const std::size_t platformCount = defaultRun().platforms.size();
	resetNativeOperationsState(defaultRun());
	// A reset releases the train storage.
	QCOMPARE(defaultRun().numTrains, 0);
	QVERIFY(defaultRun().trains.empty());
	QCOMPARE(defaultRun().trains.capacity(), std::size_t(0));
	defaultRun().passengers.resize(passengerCount);
	defaultRun().platforms.resize(platformCount);
	// A reset clears the indexes of lists that are filled again to the same size.
	QVERIFY(!defaultRun().passengerIndex.covers(defaultRun().passengers));
	QVERIFY(!defaultRun().platformIndex.covers(defaultRun().platforms));
}

// A single-track section is held by the direction of the trains in it. Trains of the other direction see
// its sections as occupied, trains of the same direction do not, and the sections are released when it
// changes holder or becomes free.
// Puts train k of the default run on route with its head at head (m), at line speed, with the SLT_Sprinter values of the
// unchanged characterization fixture; active false takes it out of the simulation.
static void placeLockTrain(int k, int route, double head, bool active) {
	Regional& train = defaultRun().trains[k];
	train.run_ = &defaultRun();
	train.indexOfRoute = route;
	train.departure_time = 0.0;
	train.CanEnter = true;
	train.OutOfSimulation = !active;
	train.train_length = 70.0;
	train.instant_spatial_position = {head - 100.0, head};
	train.instant_train_speed = {36.111111111111, 36.111111111111};
	// SLT_Sprinter values from the unchanged characterization fixture.
	train.trainDescription = "lock-train-" + std::to_string(k);
	train.Start_Node_X = 0.0;
	train.total_train_mass = train.mass_of_traction_unit = 151000.0;
	train.massFactor = 1.09;
	train.max_train_speed = 36.111111111111;
	train.max_train_decelaration = train.Jerk = 0.75;
	train.frontal_wagon_area = 1.45;
	train.resistanceCoefficient = 0.004;
	train.velocityIntervals = 2;
	train.Vlb[0] = 0.0;
	train.Vub[0] = train.Vlb[1] = 8.611111111111;
	train.Vub[1] = train.max_train_speed;
	train.C0[0] = 209000.0;
	train.C0[1] = 324607.2915;
	train.C1[1] = -17671.4923;
	train.C2[1] = 292.9005;
}

void TestOperationsBuilder::singleTrackLocks() {
	std::vector<Route> savedRoutes;
	savedRoutes.swap(defaultRun().infra.routes);
	const auto savedLimits = defaultRun().infra.singleTrackLimits;
	const auto savedOccupied = defaultRun().blocksOccupied;
	const auto savedConnected = defaultRun().blocksConnected;
	const auto savedHeld = defaultRun().infra.singleTrackHeld;
	const int savedRegions = defaultRun().numTrains;
	// Two trains of its own, whatever the last build left in the storage.
	std::vector<Regional> savedTrains(2);
	savedTrains.swap(defaultRun().trains);
	const double savedDelay = defaultRun().signallingDelay;
	const auto savedAuthorities = defaultRun().etcsMa;
	const int savedRouteCount = defaultRun().infra.numRoutes;
	const auto restore = qScopeGuard([&] {
		defaultRun().signallingDelay = savedDelay;
		defaultRun().numTrains = savedRegions;
		defaultRun().trains.swap(savedTrains);
		defaultRun().infra.singleTrackLimits = savedLimits;
		defaultRun().infra.singleTrackHeld = savedHeld;
		defaultRun().blocksOccupied = savedOccupied;
		defaultRun().blocksConnected = savedConnected;
		defaultRun().etcsMa = savedAuthorities;
		defaultRun().infra.numRoutes = savedRouteCount;
		resetSingleTrackLocks(defaultRun());
		defaultRun().infra.routes.swap(savedRoutes);
		defaultRun().infra.numberRouteSections();
	});
	defaultRun().signallingDelay = 0.0;

	// Two routes over sections lock.0 to lock.5 of 2 km: route 0 forward, route 1 the same sections reversed.
	defaultRun().infra.routes.resize(2);
	for (int r = 0; r < 2; ++r) {
		Route& route = defaultRun().infra.routes[r];
		route.N_Block_Sections = 6;
		route.sequence_of_block_sections.resize(6);
		route.reversed_direction = (r == 1);
		const std::vector<Section> sections = boundarySections(6);
		for (int b = 0; b < 6; ++b) {
			route.sequence_of_block_sections[b] = sections[b];
			route.sequence_of_block_sections[b].ID = "lock." + std::to_string(r == 0 ? b : 5 - b);
			Arc& arc = route.sequence_of_block_sections[b].arcs_in_signalling_block_section[0];
			arc.startNode.X = 2.0 * b;
			arc.endNode.X = 2.0 * (b + 1);
			arc.gradient = arc.curvature = 0.0;
		}
	}
	defaultRun().infra.numberRouteSections();
	defaultRun().infra.singleTrackLimits.clear();
	defaultRun().infra.singleTrackLimits.emplace_back("lock.1", "lock.4", "lock.0", "lock.5");
	resetSingleTrackLocks(defaultRun());

	// The zone of a route is derived once: neighbouring sections form one interval of route position.
	// Neighbouring zone sections merge into one interval.
	QCOMPARE(singleTrackZone(defaultRun(), 0, 0).intervals.size(), std::size_t(1));
	QCOMPARE_EQ(singleTrackZone(defaultRun(), 0, 0).intervals[0].first, 0.0);
	QCOMPARE_EQ(singleTrackZone(defaultRun(), 0, 0).intervals[0].second, 12000.0);
	QCOMPARE(singleTrackZone(defaultRun(), 0, 0).sectionIDs.size(), std::size_t(6));
	// The zone sections of a route are listed in route order.
	QCOMPARE(singleTrackZone(defaultRun(), 0, 1).sectionIDs.size(), std::size_t(6));
	QCOMPARE(singleTrackZone(defaultRun(), 0, 1).sectionIDs.front(), "lock.5");
	// A limit or a route that does not exist has no zone.
	QVERIFY(singleTrackZone(defaultRun(), 1, 0).intervals.empty());
	QVERIFY(singleTrackZone(defaultRun(), 0, 2).intervals.empty());

	const auto place = &placeLockTrain;
	auto has = [](const std::list<std::string>& list, const std::string& id) {
		return std::find(list.begin(), list.end(), id) != list.end();
	};
	defaultRun().numTrains = 2;
	place(0, 0, 3000.0, true);
	place(1, 1, 3000.0, false);
	Train& standby = defaultRun().trains[0];
	standby.CanEnter = false;
	standby.standby = true;
	standby.Start_Node_X = 3.0;
	// A dormant train due inside the zone must neither occupy it nor reserve its entrance.
	updateSingleTrackLocks(defaultRun(), 100);
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	QVERIFY(std::all_of(defaultRun().infra.singleTrackReservations.begin(), defaultRun().infra.singleTrackReservations.end(),
		[](const auto& reservation) { return reservation.empty(); }));
	standby.standby = false;
	updateSingleTrackLocks(defaultRun(), 100);
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	resetSingleTrackLocks(defaultRun());
	place(0, 0, 3000.0, true);	// forward, in lock.1
	place(1, 1, 3000.0, false); // reversed, not in the network
	defaultRun().blocksOccupied.clear();
	defaultRun().blocksConnected.clear();

	updateSingleTrackLocks(defaultRun(), 1);
	// A forward train in the section holds it forward.
	QCOMPARE(defaultRun().infra.singleTrackHeld.size(), std::size_t(1));
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	// The sections are released when the holder changes, so that stale aspects are reset.
	QVERIFY(has(defaultRun().blocksConnected, "lock.0"));
	QVERIFY(has(defaultRun().blocksConnected, "lock.3"));
	QVERIFY(has(defaultRun().blocksConnected, "lock.5"));
	// A route in the direction of the holder is not affected.
	QCOMPARE(occupySingleTrackForRoute(defaultRun(), 0), 0);
	QVERIFY(defaultRun().blocksOccupied.empty());
	// A route against the holder sees the protected and plain sections as occupied.
	QCOMPARE(occupySingleTrackForRoute(defaultRun(), 1), 6);
	QCOMPARE(defaultRun().blocksOccupied.size(), std::size_t(6));
	QVERIFY(has(defaultRun().blocksOccupied, "lock.5"));
	QVERIFY(has(defaultRun().blocksOccupied, "lock.0"));
	defaultRun().blocksOccupied.clear();
	defaultRun().blocksOccupied.push_back("lock.2");
	// A section that is occupied already is not added twice.
	QCOMPARE(occupySingleTrackForRoute(defaultRun(), 1), 5);
	QCOMPARE(defaultRun().blocksOccupied.size(), std::size_t(6));
	defaultRun().blocksOccupied.clear();

	// A second forward train follows: still held forward, nothing new is released, the follower is not affected.
	place(1, 0, 1000.0, true); // forward, in lock.0 (the protected section before the first plain section)
	defaultRun().blocksConnected.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	// A following train in the same direction keeps the holder.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	QVERIFY(defaultRun().blocksConnected.empty());

	// A train against the holder enters while the first one is still inside: it does not take the section.
	place(1, 1, 3000.0, true); // reversed, in lock.4
	updateSingleTrackLocks(defaultRun(), 1);
	// A train of the other direction that enters later does not take the section.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);

	// The forward train leaves: the section passes to the reversed train, and is released on the change.
	place(0, 0, 3000.0, false);
	defaultRun().blocksConnected.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	// The section passes to the remaining direction and is released.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], -1);
	QVERIFY(has(defaultRun().blocksConnected, "lock.2"));
	// Now the forward route is held back and the reversed route is not.
	QCOMPARE(occupySingleTrackForRoute(defaultRun(), 0), 6);
	QCOMPARE(occupySingleTrackForRoute(defaultRun(), 1), 0);
	defaultRun().blocksOccupied.clear();

	// A forward train enters while the reversed holder is still inside: the holder keeps the section.
	place(0, 0, 3000.0, true); // forward, in lock.1
	defaultRun().blocksConnected.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	// The reversed holder keeps the section when a forward train is inside as well.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], -1);
	QVERIFY(defaultRun().blocksConnected.empty());
	place(0, 0, 3000.0, false);

	// Nobody is left: the section is free and is released once.
	place(1, 1, 3000.0, false);
	defaultRun().blocksConnected.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	// A section without trains is free and released.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	QVERIFY(has(defaultRun().blocksConnected, "lock.1"));
	defaultRun().blocksConnected.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	// A free section is not released again and holds nobody back.
	QVERIFY(defaultRun().blocksConnected.empty());
	QCOMPARE(occupySingleTrackForRoute(defaultRun(), 0), 0);
	QCOMPARE(occupySingleTrackForRoute(defaultRun(), 1), 0);

	// A train in the protected section before the first plain section already holds the section.
	place(0, 0, 100.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	// A train in the protected section before the section already holds it.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	place(0, 0, 100.0, false);
	updateSingleTrackLocks(defaultRun(), 1);

	// Reserve before the last braking opportunity; retain the owner through a temporary stop.
	place(0, 0, -50.0, true);
	place(1, 1, -50.0, true);
	defaultRun().blocksConnected.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	// Two running trains about to enter reserve forward and release the zone sections.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	QVERIFY(has(defaultRun().blocksConnected, "lock.0"));
	QVERIFY(has(defaultRun().blocksConnected, "lock.5"));
	place(0, 0, -200.0, true);
	defaultRun().blocksConnected.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	// A reservation survives its owner slowing or stopping before entry.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	QVERIFY(defaultRun().blocksConnected.empty());
	place(0, 0, 50.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	// The forward train keeps the reservation once inside.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);

	for (int runningRoute : {0, 1}) {
		resetSingleTrackLocks(defaultRun());
		place(0, runningRoute, -50.0, true);
		place(1, 1 - runningRoute, 0.0, true);
		defaultRun().trains[1].CanEnter = false;
		defaultRun().trains[1].departure_time = 2.0;
		defaultRun().trains[1].Start_Node_X = 0.0;
		defaultRun().trains[1].train_length = 70.0;
		updateSingleTrackLocks(defaultRun(), 1);
		defaultRun().blocksOccupied.clear();
		// A running train and an opposing entry due next step reserve forward and hold the reversed route.
		QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
		QCOMPARE(occupySingleTrackForRoute(defaultRun(), 1), 6);
		defaultRun().blocksOccupied.clear();
		defaultRun().trains[1].departure_time = 3.0;
		updateSingleTrackLocks(defaultRun(), 1);
		// Retargeting a waiting entry cancels it but does not cancel the running request.
		QCOMPARE(defaultRun().infra.singleTrackHeld[0], runningRoute == 0 ? 1 : -1);
		place(1, 1 - runningRoute, -50.0, false);
		resetSingleTrackLocks(defaultRun());
		updateSingleTrackLocks(defaultRun(), 1);
		// One approaching direction reserves before its braking opportunity.
		QCOMPARE(defaultRun().infra.singleTrackHeld[0], runningRoute == 0 ? 1 : -1);
	}

	// Waiting entries need no previous trajectory sample, even at the first step.
	for (int k = 0; k < 2; ++k) {
		place(k, k, 0.0, true);
		defaultRun().trains[k].CanEnter = false;
		defaultRun().trains[k].departure_time = 1.0;
		defaultRun().trains[k].Start_Node_X = 0.0;
		defaultRun().trains[k].instant_spatial_position.clear();
	}
	updateSingleTrackLocks(defaultRun(), 0);
	// Opposing entries due at the first step reserve without trajectory samples.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);

	// An existing reversed holder is not displaced by two opposing requests.
	const int savedApproachRegions = defaultRun().numTrains;
	defaultRun().trains.resize(3);
	defaultRun().numTrains = 3;
	place(0, 1, 50.0, true);
	place(1, 0, -50.0, true);
	place(2, 1, -50.0, true);
	defaultRun().infra.singleTrackHeld[0] = -1;
	updateSingleTrackLocks(defaultRun(), 1);
	// A reversed holder inside keeps the zone while both directions approach.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], -1);
	defaultRun().trains.resize(2);
	defaultRun().numTrains = savedApproachRegions;
	place(0, 0, -50.0, false);
	place(1, 1, -50.0, false);
	updateSingleTrackLocks(defaultRun(), 1);

	// A held section gives the routes against the holder an End of Authority in front of the zone at level 3 and 4,
	// once per step, and none for the holder's direction.
	defaultRun().infra.singleTrackLimits.clear();
	defaultRun().infra.singleTrackLimits.emplace_back("lock.2", "lock.3", "lock.1", "lock.4");
	resetSingleTrackLocks(defaultRun());
	place(0, 0, 1950.0, true);
	place(1, 1, 1950.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	// Two trains that stand on each other's way out of an interior zone could not both leave it: neither gets it.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	place(1, 1, 1950.0, false);
	updateSingleTrackLocks(defaultRun(), 1);
	// A running train reserves at an interior zone boundary.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	for (double previous : {1950.0, 2000.0}) {
		defaultRun().trains[0].instant_spatial_position[0] = previous;
		updateSingleTrackLocks(defaultRun(), 1);
		// An existing reservation does not depend on the last displacement.
		QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	}
	// A follower already committed to this direction must survive the leader's clearance while it waits outside.
	resetSingleTrackLocks(defaultRun());
	defaultRun().trains.resize(3);
	defaultRun().numTrains = 3;
	place(0, 0, 3500.0, true);
	place(1, 0, 1950.0, true);
	place(2, 1, 1000.0, false);
	updateSingleTrackLocks(defaultRun(), 1);
	place(0, 0, 3500.0, false);
	defaultRun().trains[1].instant_train_speed = {0.0, 0.0};
	place(2, 1, 1950.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	// A committed follower keeps the direction after its leader clears, even while stopped.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	defaultRun().trains[1].OutOfSimulation = true;
	updateSingleTrackLocks(defaultRun(), 1);
	// Termination cancels the last pending owner and gives the opponent its turn.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], -1);
	defaultRun().trains[2].departure_time = 10.0;
	updateSingleTrackLocks(defaultRun(), 1);
	// Changing the owner's entry identity cancels its reservation.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	place(2, 1, 1950.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	defaultRun().trains[2].indexOfRoute = -1;
	updateSingleTrackLocks(defaultRun(), 1);
	// A removed route cancels its pending owner.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	place(2, 1, 1950.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	defaultRun().trains.resize(2);
	defaultRun().numTrains = 2;
	updateSingleTrackLocks(defaultRun(), 1);
	// Removing a pending train releases the zone.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	place(0, 0, 1950.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	defaultRun().infra.routes[0].x_of_end_node += 1.0;
	defaultRun().trains[0].instant_spatial_position[1] = 1000.0;
	defaultRun().trains[0].instant_train_speed[1] = 0.0;
	updateSingleTrackLocks(defaultRun(), 1);
	// A changed destination cancels a pending reservation.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	defaultRun().infra.routes[0].x_of_end_node -= 1.0;
	place(0, 0, 1999.5, true);
	defaultRun().trains[0].instant_train_speed = {0.0, 0.0};
	updateSingleTrackLocks(defaultRun(), 1);
	// A stationary train can consume its braking opportunity by accelerating next step.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	place(0, 0, 10100.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	// Passage of the reserved interval releases its owner.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	struct FailedBrakingLookup : Regional {
		double result = -1, requestedSpeed = 0;
		double BrakDist_Block(double speed, double, double, Section*, int, double) override {
			requestedSpeed = speed;
			return result;
		}
	} probe;
	static_cast<Train&>(probe) = defaultRun().trains[0];
	for (double result : {-1.0, std::numeric_limits<double>::quiet_NaN(), -10.0}) {
		probe.result = result;
		QVERIFY2(probe.needsSingleTrackReservation(1000.0, 0.0, 2000.0,
					 defaultRun().infra.routes[0].sequence_of_block_sections.data(), 6),
			"failed, non-finite or before-origin braking points request conservatively");
		QVERIFY2(probe.requestedSpeed > 0, "reservation braking lookup includes possible next-step acceleration from rest");
	}
	std::vector<std::vector<int>> savedLevels;
	for (const Route& route : defaultRun().infra.routes) {
		savedLevels.emplace_back();
		for (const Section& section : route.sequence_of_block_sections)
			savedLevels.back().push_back(section.SignallingLevel);
	}
	auto setLevel = [](int level) {
		for (Route& route : defaultRun().infra.routes)
			for (Section& section : route.sequence_of_block_sections)
				section.SignallingLevel = level;
	};
	setLevel(3);
	place(0, 0, 3500.0, true); // forward, in lock.1
	place(1, 1, 3000.0, false);
	defaultRun().etcsMa.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	Apply_Single_Track_Authorities_Mixed_Signalling(defaultRun());
	Apply_Single_Track_Authorities_Mixed_Signalling(defaultRun());
	// A forward holder gives the reversed route one authority in front of the zone.
	QCOMPARE(defaultRun().etcsMa.size(), std::size_t(1));
	QCOMPARE(defaultRun().etcsMa.front().BSID, "lock.5");
	QVERIFY(defaultRun().etcsMa.front().ReversedDirection);
	QCOMPARE(defaultRun().etcsMa.front().type, AuthorityKind::SignalFailure);
	QCOMPARE(defaultRun().etcsMa.front().TrainInfo.trainDescription, "single_track:lock.2");
	setLevel(2);
	defaultRun().etcsMa.clear();
	Apply_Single_Track_Authorities_Mixed_Signalling(defaultRun());
	// Fixed-block trains also get a direction-filtered entry authority.
	QCOMPARE(defaultRun().etcsMa.size(), std::size_t(1));
	QVERIFY(defaultRun().etcsMa.front().ReversedDirection);
	setLevel(kSignallingLevelUnset);
	defaultRun().etcsMa.clear();
	Apply_Single_Track_Authorities_Mixed_Signalling(defaultRun());
	QVERIFY2(defaultRun().etcsMa.empty(), "a section without signalling gets no single-track authority");
	setLevel(4);
	place(0, 0, 3500.0, false);
	place(1, 1, 3500.0, true); // reversed, in lock.4
	updateSingleTrackLocks(defaultRun(), 1);
	defaultRun().etcsMa.clear();
	Apply_Single_Track_Authorities_Mixed_Signalling(defaultRun());
	// A reversed holder gives the forward route an authority in front of the zone.
	QCOMPARE(defaultRun().etcsMa.size(), std::size_t(1));
	QCOMPARE(defaultRun().etcsMa.front().BSID, "lock.0");
	QVERIFY(!defaultRun().etcsMa.front().ReversedDirection);
	place(1, 1, 3500.0, false);
	updateSingleTrackLocks(defaultRun(), 1);
	defaultRun().etcsMa.clear();
	Apply_Single_Track_Authorities_Mixed_Signalling(defaultRun());
	// A free section gives no authority.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	QVERIFY(defaultRun().etcsMa.empty());
	defaultRun().etcsMa = savedAuthorities;
	for (std::size_t r = 0; r < defaultRun().infra.routes.size(); ++r)
		for (std::size_t b = 0; b < savedLevels[r].size(); ++b)
			defaultRun().infra.routes[r].sequence_of_block_sections[b].SignallingLevel = savedLevels[r][b];

	// A zone with gaps keeps one interval per run of neighbouring sections, and a train in a gap is not inside.
	defaultRun().infra.singleTrackLimits.clear();
	defaultRun().infra.singleTrackLimits.emplace_back("lock.2", "lock.3", "lock.0", "lock.5");
	resetSingleTrackLocks(defaultRun());
	// Separate zone sections give separate intervals.
	QCOMPARE(singleTrackZone(defaultRun(), 0, 0).intervals.size(), std::size_t(3));
	QCOMPARE(singleTrackZone(defaultRun(), 0, 0).sectionIDs.size(), std::size_t(4));
	place(0, 0, 3000.0, true); // forward, in lock.1, between the protected and the plain sections
	defaultRun().trains[0].instant_train_speed = {0.0, 0.0};
	place(1, 1, 3000.0, false);
	updateSingleTrackLocks(defaultRun(), 1);
	// A train between zone sections does not hold the zone.
	QCOMPARE(defaultRun().infra.singleTrackHeld.size(), std::size_t(1));
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	place(0, 0, 5000.0, true); // forward, in lock.2
	updateSingleTrackLocks(defaultRun(), 1);
	// A train in a zone section holds the zone.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	place(0, 0, 50.0, true); // forward, in lock.0 with the rear before the start of the route
	updateSingleTrackLocks(defaultRun(), 1);
	// A train whose rear is before the start of the route is inside the first section.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	place(0, 0, 5000.0, false);
	updateSingleTrackLocks(defaultRun(), 1);

	// At level 5 the next disconnected interval's approach must already be committed when the tail clears
	// the first interval. Drive the real movement and signalling routines across that clearance and the gap.
	setLevel(5);
	for (Route& route : defaultRun().infra.routes)
		route.x_of_end_node = route.sequence_of_block_sections.back().end_node.X;
	resetSingleTrackLocks(defaultRun());
	place(0, 1, 2000.0, true);
	place(1, 0, 0.0, true);
	defaultRun().trains[1].CanEnter = false;
	constexpr int steps = 65;
	for (Regional& train : defaultRun().trains) {
		const double head = train.instant_spatial_position[1];
		const double speed = train.CanEnter ? train.instant_train_speed[1] : 0.0;
		train.setTrainVectorSizesFromInput(steps, false);
		train.instant_spatial_position[0] = head - speed * timestep;
		train.instant_spatial_position[1] = head;
		train.instant_train_speed[0] = train.instant_train_speed[1] = speed;
	}
	defaultRun().infra.numRoutes = static_cast<int>(defaultRun().infra.routes.size());
	defaultRun().etcsMa.clear();
	auto signalStep = [](int step) {
		defaultRun().blocksOccupied.clear();
		Occupy_Block_Sections_Of_Route(defaultRun(), step);
		defaultRun().etcsMa.clear();
		Apply_Single_Track_Authorities_Mixed_Signalling(defaultRun());
		releaseMixedSignallingSystem(defaultRun());
		activateMixedSignallingSystem(defaultRun());
	};
	signalStep(1);
	// The moving holder commits the next interval before clearing the first, but not the distant third interval.
	QCOMPARE(defaultRun().infra.singleTrackReservations[0].size(), std::size_t(2));
	QVERIFY(defaultRun().infra.singleTrackReservations[0][1].interval == std::make_pair(4000.0, 8000.0));
	bool retainedAcrossGap = true, safeApproach = true, waiterHeld = true, crossedGap = false;
	double largestSpeedDrop = 0.0;
	Regional& holder = defaultRun().trains[0];
	for (int step = 2; step < steps; ++step) {
		const double previousHead = holder.instant_spatial_position[step - 1];
		const double previousSpeed = holder.instant_train_speed[step - 1];
		const double deceleration = holder.max_train_decelaration
			+ holder.total_train_resistances(previousSpeed, 0.0, 0.0) / (holder.total_train_mass * holder.massFactor);
		holder.trajectoryComputationIncludingMovingBlock(step);
		largestSpeedDrop = std::max(largestSpeedDrop, previousSpeed - holder.instant_train_speed[step]);
		safeApproach &= holder.instant_train_speed[step - 1] == previousSpeed
			&& previousSpeed - holder.instant_train_speed[step] <= deceleration * timestep + 1e-9
			&& holder.instant_spatial_position[step] >= previousHead;
		defaultRun().trains[1].trajectoryComputationIncludingMovingBlock(step);
		waiterHeld &= !defaultRun().trains[1].CanEnter;
		signalStep(step);
		const double head = holder.instant_spatial_position[step];
		if (head - holder.train_length >= 2000.0 && head < 4000.0) {
			crossedGap = true;
			retainedAcrossGap &= defaultRun().infra.singleTrackHeld[0] == -1
				&& defaultRun().infra.routes[1].sequence_of_block_sections[1].arcs_in_signalling_block_section[0].signalSpeedLimit
					>= holder.instant_train_speed[step];
		}
	}
	// The moving reversed holder retains direction and its approach speed limit across the gap while the forward opponent waits.
	QVERIFY(crossedGap);
	QVERIFY(retainedAcrossGap);
	QVERIFY(waiterHeld);
	QVERIFY2(safeApproach, ("gap handover neither rewrites the previous speed nor exceeds physical deceleration; largest speed drop=" + std::to_string(largestSpeedDrop)).c_str());
	QVERIFY2(holder.instant_spatial_position.back() - holder.train_length >= 4000.0,
		"the moving holder reaches the next disconnected interval without an instantaneous stop");
	defaultRun().infra.numRoutes = savedRouteCount;
	defaultRun().etcsMa = savedAuthorities;

	// At level 2 the same next interval is still beyond braking lookahead, so clearing the first releases it.
	setLevel(2);
	resetSingleTrackLocks(defaultRun());
	place(0, 1, 2000.0, true);
	place(1, 0, 0.0, true);
	defaultRun().trains[1].CanEnter = false;
	updateSingleTrackLocks(defaultRun(), 1);
	// A distant next stretch outside braking lookahead is not committed.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], -1);
	QCOMPARE(defaultRun().infra.singleTrackReservations[0].size(), std::size_t(1));
	place(0, 1, 2070.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	// Tail clearance releases the direction to a waiting opponent when the distant next stretch is uncommitted.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);

	// New routes are not read through the zones of the old ones.
	defaultRun().infra.routes.resize(1);
	// The zones follow the current routes.
	QVERIFY(singleTrackZone(defaultRun(), 0, 1).intervals.empty());
	QCOMPARE(singleTrackZone(defaultRun(), 0, 0).intervals.size(), std::size_t(3));
	resetSingleTrackLocks(defaultRun());
}

static bool listHas(const std::list<std::string>& ids, const std::string& id) {
	return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// Saves the routes, trains, limits, lists and authorities of the default run that the single-track tests replace, and returns
// a guard that puts them back.
static auto keepSingleTrackState() {
	struct Saved {
		std::vector<Route> routes;
		std::vector<std::tuple<std::string, std::string, std::string, std::string>> limits;
		std::list<std::string> occupied, connected;
		std::list<MovementAuthority> authorities;
		std::vector<Regional> trains;
		int numTrains = 0, numRoutes = 0;
		double delay = 0.0;
	};
	auto saved = std::make_shared<Saved>();
	saved->routes.swap(defaultRun().infra.routes);
	saved->limits = defaultRun().infra.singleTrackLimits;
	saved->occupied = defaultRun().blocksOccupied;
	saved->connected = defaultRun().blocksConnected;
	saved->authorities = defaultRun().etcsMa;
	saved->trains.swap(defaultRun().trains);
	saved->numTrains = defaultRun().numTrains;
	saved->numRoutes = defaultRun().infra.numRoutes;
	saved->delay = defaultRun().signallingDelay;
	return qScopeGuard([saved] {
		defaultRun().signallingDelay = saved->delay;
		defaultRun().numTrains = saved->numTrains;
		defaultRun().trains.swap(saved->trains);
		defaultRun().infra.singleTrackLimits = saved->limits;
		defaultRun().blocksOccupied = saved->occupied;
		defaultRun().blocksConnected = saved->connected;
		defaultRun().etcsMa = saved->authorities;
		defaultRun().infra.numRoutes = saved->numRoutes;
		resetSingleTrackLocks(defaultRun());
		defaultRun().infra.routes.swap(saved->routes);
		defaultRun().infra.numberRouteSections();
	});
}

// Makes the routes of the default run from section IDs: 2 km sections from 0 km, at level 3, with the single-track limit
// z.1 to z.3 and room for trainCount trains.
static void setLockRoutes(const std::vector<std::pair<std::vector<std::string>, bool>>& routes, int trainCount) {
	defaultRun().infra.routes.assign(routes.size(), Route());
	for (std::size_t r = 0; r < routes.size(); ++r) {
		Route& route = defaultRun().infra.routes[r];
		const std::vector<std::string>& ids = routes[r].first;
		route.N_Block_Sections = static_cast<int>(ids.size());
		route.sequence_of_block_sections = boundarySections(route.N_Block_Sections);
		route.reversed_direction = routes[r].second;
		for (int b = 0; b < route.N_Block_Sections; ++b) {
			Section& section = route.sequence_of_block_sections[b];
			section.ID = ids[b];
			section.SignallingLevel = 3;
			Arc& arc = section.arcs_in_signalling_block_section[0];
			arc.startNode.X = 2.0 * b;
			arc.endNode.X = 2.0 * (b + 1);
			arc.gradient = arc.curvature = 0.0;
		}
	}
	defaultRun().infra.numRoutes = static_cast<int>(routes.size());
	defaultRun().infra.numberRouteSections();
	defaultRun().infra.singleTrackLimits.assign(1, {"z.1", "z.3", "z.1", "z.3"});
	resetSingleTrackLocks(defaultRun());
	defaultRun().signallingDelay = 0.0;
	defaultRun().trains.assign(trainCount, Regional());
	defaultRun().numTrains = trainCount;
	for (int k = 0; k < trainCount; ++k)
		placeLockTrain(k, 0, 0.0, false);
	defaultRun().blocksOccupied.clear();
	defaultRun().blocksConnected.clear();
	defaultRun().etcsMa.clear();
}

// True when train k has a reservation of the zone.
static bool reservesZone(int k) {
	const auto& reservations = defaultRun().infra.singleTrackReservations;
	return !reservations.empty() && std::any_of(reservations[0].begin(), reservations[0].end(), [k](const SingleTrackReservation& owner) {
		return owner.trainIndex == k;
	});
}

// A train at a service stop just before a zone asks for it only when it is ready to leave, so an opposing train can cross
// the zone during the dwell (#1498).
void TestOperationsBuilder::singleTrackServiceStops() {
	const auto restore = keepSingleTrackState();
	// The zone z.1 to z.3 lies from 2000 to 8000 m on both routes, which share no other section.
	setLockRoutes({{{"w.0", "z.1", "z.2", "z.3", "e.4"}, false}, {{"e.5", "z.3", "z.2", "z.1", "w.1"}, true}}, 2);
	Regional& stopping = defaultRun().trains[0];
	auto standAtStop = [&stopping](int stepsStood, bool serviceStop, double head = 2000.0 - kStopHoldbackM) {
		placeLockTrain(0, 0, head, true);
		stopping.instant_train_speed = {0.0, 0.0};
		stopping.StoppedForServiceStop = serviceStop;
		stopping.CurrentServiceStop = "W";
		stopping.Stations.assign(1, Node());
		stopping.Stations[0].stationName = "W";
		stopping.Stations[0].StopTime = 60;
		stopping.Stations[0].StepStopped = stepsStood;
		stopping.numStations = 1;
		stopping.StationDepartures[0] = -1;
		stopping.stop = 1 - stepsStood; // the trajectory holds steps 0 and 1
		stopping.ScheduledDepartures[0] = 1;
	};
	standAtStop(10, true);
	placeLockTrain(1, 1, 1950.0, true); // running toward its entry at 2000 m
	updateSingleTrackLocks(defaultRun(), 1);
	// The opposing train gets the zone while the train at the stop dwells.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], -1);
	QVERIFY(stopping.dwellsAtServiceStop(1));
	QVERIFY(!reservesZone(0));
	placeLockTrain(1, 1, 5000.0, true);
	standAtStop(80, true);
	updateSingleTrackLocks(defaultRun(), 1);
	// Once its dwell and its planned departure have passed it asks, and waits at the platform while the zone is held the other way.
	QVERIFY(!stopping.dwellsAtServiceStop(1));
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], -1);
	QVERIFY(!reservesZone(0));
	standAtStop(80, true);
	stopping.ScheduledDepartures[0] = 5;
	// The planned departure alone keeps it at the stop.
	QVERIFY(stopping.dwellsAtServiceStop(1));

	resetSingleTrackLocks(defaultRun());
	placeLockTrain(1, 1, 1950.0, false);
	placeLockTrain(0, 0, 1950.0, true);
	stopping.StoppedForServiceStop = false;
	updateSingleTrackLocks(defaultRun(), 1);
	// A train that runs toward the zone reserves it as before.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	standAtStop(10, false, 1500.0);
	updateSingleTrackLocks(defaultRun(), 1);
	// A stop that is not a service stop, at a red signal for example, keeps the reservation of a train that could still
	// stop before the zone.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	QVERIFY(reservesZone(0));
	standAtStop(10, true, 1500.0);
	updateSingleTrackLocks(defaultRun(), 1);
	// A reservation does not survive a service stop.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	QVERIFY(!reservesZone(0));
}

// A train enters a zone only when no train of the other direction stands on, or is committed to, the track where it leaves
// the zone, and it then waits where it does not block that train (#1499).
void TestOperationsBuilder::singleTrackWaysOut() {
	const auto restore = keepSingleTrackState();
	// The zone z.1 to z.3 lies from 2000 to 8000 m on routes 0 and 1 and from 6000 to 12000 m on route 2. Route 0 leaves it
	// into the loop of station T and route 1 onto the main track main.4, where route 2 enters it after e.5 from far.r.
	setLockRoutes({{{"w.0", "z.1", "z.2", "z.3", "loop.4", "e.5"}, false},
					  {{"w.0", "z.1", "z.2", "z.3", "main.4", "e.5"}, false},
					  {{"far.r", "e.5", "main.4", "z.3", "z.2", "z.1", "w.side"}, true}},
		3);
	// The way out of route 1 toward route 2 is e.5 and main.4, which route 2 passes before the zone. Route 0 has none toward
	// route 2, nor route 2 toward routes 0 and 1.
	QCOMPARE(singleTrackZone(defaultRun(), 0, 2).waitBefore[1], 1);
	QCOMPARE(singleTrackZone(defaultRun(), 0, 2).waitBefore[0], 3);
	QCOMPARE(singleTrackZone(defaultRun(), 0, 1).waitBefore[2], 1);
	QCOMPARE(singleTrackZone(defaultRun(), 0, 1).exitUntil[2], 5);
	QCOMPARE(singleTrackZone(defaultRun(), 0, 0).exitUntil[2], 3);
	QCOMPARE(singleTrackZone(defaultRun(), 0, 0).waitBefore[1], -1);
	const std::vector<int>& closures = defaultRun().infra.singleTrackClosures;
	auto closure = [&closures](int route) { return closures.size() > static_cast<std::size_t>(route) ? closures[route] : -2; };

	// The three trains of #1499: the leader holds the zone toward the loop, the opposing train waits at the zone on main.4 and
	// the follower runs toward the zone on route 1.
	placeLockTrain(0, 0, 5000.0, true);
	placeLockTrain(1, 2, 6000.0 - kStopHoldbackM, true);
	defaultRun().trains[1].instant_train_speed = {0.0, 0.0};
	placeLockTrain(2, 1, 1950.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	// The follower does not get the zone, although the leader holds it in its direction.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	QVERIFY(reservesZone(0));
	QVERIFY(!reservesZone(2));
	// It waits in front of the zone, which is not on the way out of the opposing train; the leader's route is not closed.
	QCOMPARE(closure(1), 1);
	QCOMPARE(closure(0), -1);
	QCOMPARE(occupySingleTrackForRoute(defaultRun(), 1), std::size_t(1));
	QVERIFY(listHas(defaultRun().blocksOccupied, "z.1"));
	defaultRun().blocksOccupied.clear();
	Apply_Single_Track_Authorities_Mixed_Signalling(defaultRun());
	const auto closed = std::find_if(defaultRun().etcsMa.begin(), defaultRun().etcsMa.end(), [](const MovementAuthority& authority) {
		return authority.routeIndex == 1;
	});
	QVERIFY(closed != defaultRun().etcsMa.end());
	QCOMPARE(closed->BSID, "w.0");
	QCOMPARE(closed->TrainInfo.NextSectionID, "z.1");
	// Only the trains of the closed route obey its authority, not those of the leader's route through the same section.
	QVERIFY(defaultRun().trains[2].obeysAuthority(*closed));
	QVERIFY(!defaultRun().trains[0].obeysAuthority(*closed));
	defaultRun().etcsMa.clear();

	placeLockTrain(0, 0, 9000.0, true); // in the loop
	placeLockTrain(2, 1, 2000.0 - kStopHoldbackM, true);
	defaultRun().trains[2].instant_train_speed = {0.0, 0.0};
	updateSingleTrackLocks(defaultRun(), 1);
	// When the leader has left, the opposing train gets the zone, although forward wins simultaneous requests on a free
	// zone: it stands on the way out of the follower.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], -1);
	QVERIFY(reservesZone(1));
	QCOMPARE(closure(1), 1);

	// An opposing train that is still approaching its waiting place, and can no longer stop before it, also keeps the
	// follower out.
	resetSingleTrackLocks(defaultRun());
	placeLockTrain(0, 0, 9000.0, false);
	placeLockTrain(1, 2, 1950.0, true); // on far.r, running toward e.5
	placeLockTrain(2, 1, 1950.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	QVERIFY(!reservesZone(2));
	QCOMPARE(closure(1), 1);
	placeLockTrain(1, 2, 500.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	// One that can still stop before it does not.
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	QVERIFY(reservesZone(2));
	// The holder closes the way of the opposing route in front of e.5, and a committed opposing train behind that closure
	// does not keep a second follower out once the holder is in the zone.
	QCOMPARE(closure(2), 1);
	placeLockTrain(1, 2, 1950.0, true);
	placeLockTrain(2, 1, 2500.0, true);
	placeLockTrain(0, 1, 1960.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);
	QVERIFY(reservesZone(0));
	QVERIFY(reservesZone(2));

	// A train that has left the zone keeps its way out closed until its tail has passed it.
	resetSingleTrackLocks(defaultRun());
	placeLockTrain(0, 1, 9000.0, true); // on main.4
	placeLockTrain(1, 2, 500.0, true);
	placeLockTrain(2, 1, 0.0, false);
	updateSingleTrackLocks(defaultRun(), 1);
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	QCOMPARE(closure(2), 1);
	placeLockTrain(0, 1, 12100.0, true);
	defaultRun().blocksConnected.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	QCOMPARE(closure(2), -1);
	// The section that opens again is released.
	QVERIFY(listHas(defaultRun().blocksConnected, "e.5"));
}


// Of the trains of a direction on their way to a zone, the first on the track gets the zone and the room after it first, and a
// train that stays out of the network keeps no reservation, so that no train holds a zone that it cannot enter (#1505).
void TestOperationsBuilder::singleTrackRoomOrder() {
	const auto restore = keepSingleTrackState();
	// Zone A is a.2 and zone B is b.4, with room for one train on s.3 between them. Route 1 runs the other way and leaves A
	// over w.1, so that is its way out on route 0. Route 2 joins route 0 at u.0 and route 3 starts at the entry of A.
	setLockRoutes({{{"u.0", "w.1", "a.2", "s.3", "b.4", "e.5"}, false},
					  {{"e.5", "b.4", "s.3", "a.2", "w.1", "west.5"}, true},
					  {{"v.0", "u.0", "w.1", "a.2", "s.3", "b.4"}, false},
					  {{"a.2", "s.3", "b.4"}, false}},
		5);
	defaultRun().infra.singleTrackLimits = {{"a.2", "a.2", "a.2", "a.2"}, {"b.4", "b.4", "b.4", "b.4"}};
	resetSingleTrackLocks(defaultRun());
	QCOMPARE(singleTrackZone(defaultRun(), 0, 0).waitBefore[1], 1);
	QCOMPARE(singleTrackZone(defaultRun(), 0, 0).next, 1);
	const std::vector<int>& closures = defaultRun().infra.singleTrackClosures;
	auto closure = [&closures](int route) { return closures.size() > static_cast<std::size_t>(route) ? closures[route] : -2; };
	// A train of route k that waits to enter the network at head, due at departure.
	auto waitToEnter = [](int k, int route, double head, double departure) {
		placeLockTrain(k, route, head, true);
		defaultRun().trains[k].CanEnter = false;
		defaultRun().trains[k].Start_Node_X = head / 1000.0;
		defaultRun().trains[k].departure_time = departure;
	};
	// Train k stands at a service stop in front of A, still dwelling when stood is 10 and ready to leave when it is 80.
	auto standAtStop = [](int k, int stood) {
		Regional& stopping = defaultRun().trains[k];
		placeLockTrain(k, 0, 4000.0 - kStopHoldbackM, true);
		stopping.instant_train_speed = {0.0, 0.0};
		stopping.StoppedForServiceStop = true;
		stopping.CurrentServiceStop = "W";
		stopping.Stations.assign(1, Node());
		stopping.Stations[0].stationName = "W";
		stopping.Stations[0].StopTime = 60;
		stopping.Stations[0].StepStopped = stood;
		stopping.numStations = 1;
		stopping.StationDepartures[0] = -1;
		stopping.stop = 1 - stood;
		stopping.ScheduledDepartures[0] = 1;
	};
	waitToEnter(2, 1, 0.0, 1e6); // keeps route 1 in use

	// A follower on another route behind a train that dwells in front of A does not take A from it.
	standAtStop(0, 10);
	placeLockTrain(1, 2, 5800.0, true); // on w.1, behind the tail of train 0
	updateSingleTrackLocks(defaultRun(), 1);
	QVERIFY(!reservesZone(1));
	standAtStop(0, 80);
	updateSingleTrackLocks(defaultRun(), 1);
	QVERIFY(reservesZone(0));
	QVERIFY(!reservesZone(1));
	QCOMPARE(closure(0), -1);
	// Once the leader is in A, the follower asks, finds the room after A taken and waits in front of A.
	placeLockTrain(0, 0, 5000.0, true);
	defaultRun().trains[0].StoppedForServiceStop = false;
	placeLockTrain(1, 2, 5900.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	QVERIFY(!reservesZone(1));
	QCOMPARE(closure(2), 3);

	// Of a leader and a follower that ask in the same step, the leader gets A, whatever their order.
	resetSingleTrackLocks(defaultRun());
	placeLockTrain(0, 0, 0.0, false);
	placeLockTrain(1, 2, 5700.0, true);
	placeLockTrain(4, 0, 3900.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	QVERIFY(reservesZone(4));
	QVERIFY(!reservesZone(1));
	QCOMPARE(closure(0), -1);

	// The train behind a holder that has passed the way out of route 1 does not close route 0 in front of A, which would stop
	// the holder too.
	resetSingleTrackLocks(defaultRun());
	placeLockTrain(4, 0, 0.0, false);
	placeLockTrain(1, 0, 3500.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	QVERIFY(reservesZone(1));
	placeLockTrain(0, 0, 1990.0, true);
	defaultRun().trains[0].max_train_decelaration = 0.2; // it can no longer stop in front of A
	updateSingleTrackLocks(defaultRun(), 1);
	QVERIFY(reservesZone(1));
	QVERIFY(!reservesZone(0));
	QCOMPARE(closure(0), -1);
	// Once the holder is in A, the train behind it waits in front of the way out of route 1.
	placeLockTrain(1, 0, 5000.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	QVERIFY(!reservesZone(0));
	QCOMPARE(closure(0), 1);

	// A train due at the entry of A that stays out of the network, because a train in the network that has still to reach A
	// takes the room after it, does not reserve A, and so does not keep that train out of A.
	resetSingleTrackLocks(defaultRun());
	placeLockTrain(0, 0, 0.0, false);
	placeLockTrain(1, 0, 1000.0, true);
	waitToEnter(3, 3, 0.0, 0.0);
	updateSingleTrackLocks(defaultRun(), 1);
	QCOMPARE(defaultRun().infra.singleTrackKeptOut[3], char(1));
	QVERIFY(!reservesZone(3));
	placeLockTrain(1, 0, 3900.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	QVERIFY(reservesZone(1));
	QCOMPARE(defaultRun().infra.singleTrackKeptOut[3], char(1));

	// The same for a train that starts at the entry of the second zone of its route: zones A (a.1), B (b.3) and C (c.5), with
	// room for one train on t.4 between B and C. The train in the network between A and B has B first.
	setLockRoutes({{{"u.0", "a.1", "s.2", "b.3", "t.4", "c.5", "e.6"}, false}}, 2);
	defaultRun().infra.singleTrackLimits = {{"b.3", "b.3", "b.3", "b.3"}, {"a.1", "a.1", "a.1", "a.1"}, {"c.5", "c.5", "c.5", "c.5"}};
	resetSingleTrackLocks(defaultRun());
	waitToEnter(0, 0, 6000.0 - kStopHoldbackM, 0.0);
	placeLockTrain(1, 0, 5500.0, true);
	updateSingleTrackLocks(defaultRun(), 1);
	QCOMPARE(defaultRun().infra.singleTrackKeptOut[0], char(1));
	QVERIFY(!reservesZone(0));
	QVERIFY(reservesZone(1));
}

// The room after a zone looks at the zones and stretches of the runs of the trains, not of their routes (#1637). A train whose run
// ends before the next zone does not wait for it, but needs room on the stretch where it ends, and a stretch is on a way out only
// for a train whose run, or the run of a train that it continues as through pending handovers, leaves the next zone, also when it
// starts with its tail in that zone.
void TestOperationsBuilder::singleTrackRoomWithinRun() {
	const auto restore = keepSingleTrackState();
	std::vector<RollingStockHandover> handovers;
	handovers.swap(defaultRun().handovers);
	const auto restoreHandovers = qScopeGuard([&handovers] { defaultRun().handovers.swap(handovers); });
	// Zones A (a.1), B (b.3) and C (c.5), with the stretch p.2 between A and B and the stretch s.4, with room for one train, between
	// B and C. Route 1 runs the other way and leaves A onto w.1, where it crosses route 0, but it uses p.2 after B, so that p.2 is on
	// its way out of B.
	setLockRoutes({{{"u.0", "a.1", "p.2", "b.3", "s.4", "c.5", "e.6"}, false},
					  {{"e.6", "c.5", "s.4", "b.3", "p.2", "a.1", "w.1"}, true}},
		5);
	defaultRun().infra.singleTrackLimits = {{"a.1", "a.1", "a.1", "a.1"}, {"b.3", "b.3", "b.3", "b.3"}, {"c.5", "c.5", "c.5", "c.5"}};
	resetSingleTrackLocks(defaultRun());
	QCOMPARE(singleTrackZone(defaultRun(), 1, 0).waitBefore[1], 1);
	// Whether train 0, on its way to A, gets a new reservation of it.
	auto getsA = [] {
		resetSingleTrackLocks(defaultRun());
		updateSingleTrackLocks(defaultRun(), 1);
		return reservesZone(0);
	};
	// Train 1 has crossed train 0 and runs on to the end of its route, and train 2 stands on s.4, bound for C.
	placeLockTrain(0, 0, 1950.0, true);
	placeLockTrain(1, 1, 13000.0, true);
	placeLockTrain(2, 0, 9500.0, true);
	defaultRun().trains[2].instant_train_speed = {0.0, 0.0};
	// Train 0 would wait on p.2 for B, on the way out of route 1, and has no room after B.
	QVERIFY(!getsA());
	// The run of train 1 starts on p.2, so it never leaves B, although its route does.
	defaultRun().trains[1].Start_Node_X = 9.0;
	QVERIFY(getsA());
	// The run of train 0 ends at the end of p.2, so it does not wait for B, although its route runs on.
	defaultRun().trains[1].Start_Node_X = 0.0;
	Regional& ending = defaultRun().trains[0];
	ending.Stations.assign(1, Node());
	ending.numStations = 1;
	ending.stationBlockSection[0] = 2;
	ending.stationArc[0] = 0;
	ending.runEndStop = 0;
	QCOMPARE(ending.runEndRouteMetres(), 6000.0);
	QVERIFY(getsA());
	// It still needs room on p.2, where its run ends: train 3 stands there, bound for B, which it cannot get while train 2 fills s.4.
	placeLockTrain(3, 0, 5990.0, true);
	defaultRun().trains[3].instant_train_speed = {0.0, 0.0};
	QVERIFY(!getsA());
	// Train 1, due later, waits to enter with its head 50 m past B, so its tail is in B and its run leaves B onto p.2, while
	// train 3 holds B and would wait on s.4 behind train 2.
	ending.runEndStop = -1;
	placeLockTrain(3, 0, 6500.0, true);
	placeLockTrain(1, 1, 8050.0, true);
	defaultRun().trains[1].CanEnter = false;
	defaultRun().trains[1].departure_time = 100.0;
	defaultRun().trains[1].Start_Node_X = 8.05;
	QVERIFY(!getsA());
	// Train 1 waits to enter at the start of its route and ends its run at the end of B, but continues there as train 3, which
	// waits to be formed and runs on out of B onto p.2.
	placeLockTrain(1, 1, 1000.0, true);
	Regional& predecessor = defaultRun().trains[1];
	predecessor.CanEnter = false;
	predecessor.Start_Node_X = 1.0;
	predecessor.Stations.assign(1, Node());
	predecessor.numStations = 1;
	predecessor.stationBlockSection[0] = 3;
	predecessor.stationArc[0] = 0;
	predecessor.runEndStop = 0;
	predecessor.continuesIn = 0;
	QCOMPARE(predecessor.runEndRouteMetres(), 8000.0);
	placeLockTrain(3, 1, 8000.0, true);
	Regional& successor = defaultRun().trains[3];
	successor.CanEnter = false;
	successor.formedIn = 0;
	successor.Start_Node_X = 8.0;
	RollingStockHandover handover;
	handover.predecessors = {1};
	handover.successors = {3};
	handover.predecessorStops = {0};
	defaultRun().handovers = {handover};
	QVERIFY(!getsA());
	// Train 1 ends its run at the end of C instead and continues there as train 3, which ends its run at the end of B and
	// continues there as train 4, which runs on out of B onto p.2.
	predecessor.stationBlockSection[0] = 1;
	QCOMPARE(predecessor.runEndRouteMetres(), 4000.0);
	successor.Start_Node_X = 4.0;
	successor.Stations.assign(1, Node());
	successor.numStations = 1;
	successor.stationBlockSection[0] = 3;
	successor.stationArc[0] = 0;
	successor.runEndStop = 0;
	successor.continuesIn = 1;
	QCOMPARE(successor.runEndRouteMetres(), 8000.0);
	placeLockTrain(4, 1, 8000.0, true);
	Regional& onward = defaultRun().trains[4];
	onward.CanEnter = false;
	onward.formedIn = 1;
	onward.Start_Node_X = 8.0;
	RollingStockHandover second;
	second.predecessors = {3};
	second.successors = {4};
	second.predecessorStops = {0};
	defaultRun().handovers.push_back(second);
	QVERIFY(!getsA());
	// A handover that the chain reaches again ends the walk.
	onward.continuesIn = 1;
	QVERIFY(!getsA());
	// Without the handovers train 1 does not leave B.
	predecessor.continuesIn = -1;
	defaultRun().handovers.clear();
	placeLockTrain(3, 0, 0.0, false);
	placeLockTrain(4, 0, 0.0, false);
	QVERIFY(getsA());
}

// True when every route section has the number of its ID and different IDs have different numbers.
static bool numbersFollowIds(const RunInfrastructure& infra) {
	if (infra.routeSectionNumbers.size() != infra.routes.size())
		return false;
	std::vector<std::string> idOfNumber(infra.sectionIdNumbers.size());
	for (const auto& [id, number] : infra.sectionIdNumbers) {
		const auto index = static_cast<std::size_t>(number);
		if (number < 0 || index >= idOfNumber.size() || !idOfNumber[index].empty())
			return false;
		idOfNumber[index] = id;
	}
	for (std::size_t r = 0; r < infra.routes.size(); ++r) {
		const Route& route = infra.routes[r];
		const std::vector<int>& numbers = infra.routeSectionNumbers[r];
		if (numbers.size() != static_cast<std::size_t>(route.N_Block_Sections))
			return false;
		for (std::size_t h = 0; h < numbers.size(); ++h) {
			const auto index = static_cast<std::size_t>(numbers[h]);
			if (numbers[h] < 0 || index >= idOfNumber.size() || idOfNumber[index] != route.sequence_of_block_sections[h].ID)
				return false;
		}
	}
	return true;
}

// The signalling step finds the occupied and the connected sections of each route by the number of their ID. Two routes share
// a section with a third, and the route against the holder of a single-track limit treats the zone as occupied for itself only.
// Each route sees exactly the sections whose ID is in the lists, as a comparison of the IDs gives them.
void TestOperationsBuilder::signallingFindsSectionsById() {
	// The builder numbers the routes that it builds.
	const auto built = std::make_unique<SimulationRun>();
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(*built, throughScene())));
	QVERIFY(!built->infra.routes.empty());
	QVERIFY(numbersFollowIds(built->infra));

	// Sections of level 3, where the activation gives code 0 to the sections that the route sees as occupied and nothing else.
	const auto makeRoute = [](const std::vector<std::string>& ids, bool reversed) {
		Route route;
		route.N_Block_Sections = static_cast<int>(ids.size());
		route.reversed_direction = reversed;
		route.sequence_of_block_sections = boundarySections(route.N_Block_Sections);
		for (std::size_t b = 0; b < ids.size(); ++b) {
			Section& section = route.sequence_of_block_sections[b];
			section.ID = ids[b];
			section.SignallingLevel = 3;
			section.code = 270;
		}
		return route;
	};
	const auto run = std::make_unique<SimulationRun>();
	RunInfrastructure& infra = run->infra;
	// Route 1 runs against the holder of the limit over z1 and z2, route 2 after it runs with the holder.
	infra.routes = {makeRoute({"a", "shared", "b"}, false), makeRoute({"shared", "z1", "z2", "c"}, true),
		makeRoute({"d", "z1", "z2", "shared", "e"}, false)};
	infra.numRoutes = 3;
	infra.numberRouteSections();
	QVERIFY(numbersFollowIds(infra));
	// One number for an ID that several routes have.
	QCOMPARE(infra.sectionIdNumbers.size(), std::size_t(8));
	QCOMPARE(infra.routeSectionNumbers[1][0], infra.routeSectionNumbers[0][1]);
	QCOMPARE(infra.routeSectionNumbers[2][3], infra.routeSectionNumbers[0][1]);
	infra.singleTrackLimits.emplace_back("z1", "z2", "z1", "z2");
	resetSingleTrackLocks(*run);
	infra.singleTrackHeld = {1};

	// A train of route 0 occupies the shared section. An ID that no route has changes nothing.
	const std::list<std::string> occupied = {"shared", "elsewhere"};
	run->blocksOccupied = occupied;
	activateMixedSignallingSystem(*run);
	// The sections that route 1 added for itself are gone from the list again.
	QVERIFY(run->blocksOccupied == occupied);
	for (int r = 0; r < infra.numRoutes; ++r) {
		const Route& route = infra.routes[r];
		const std::vector<std::string>& zone = singleTrackZone(*run, 0, r).sectionIDs;
		for (int h = 0; h < route.N_Block_Sections; ++h) {
			const std::string& id = route.sequence_of_block_sections[h].ID;
			const bool expected = listHas(occupied, id)
				|| (route.reversed_direction && std::find(zone.begin(), zone.end(), id) != zone.end());
			QVERIFY2((route.sequence_of_block_sections[h].code == 0) == expected,
				("route " + std::to_string(r) + " sees " + id + (expected ? " as occupied" : " as free")).c_str());
		}
	}

	// The release clears a connected section and the four sections before it on every route that has it.
	for (Route& route : infra.routes)
		for (Section& section : route.sequence_of_block_sections)
			section.code = 5;
	const std::list<std::string> connected = {"shared", "elsewhere"};
	run->blocksConnected = connected;
	releaseMixedSignallingSystem(*run);
	QVERIFY(run->blocksConnected == connected);
	for (int r = 0; r < infra.numRoutes; ++r) {
		const Route& route = infra.routes[r];
		for (int h = 0; h < route.N_Block_Sections; ++h) {
			bool expected = false;
			for (int k = h; k < route.N_Block_Sections && k <= h + 4; ++k)
				expected = expected || listHas(connected, route.sequence_of_block_sections[k].ID);
			QVERIFY2((route.sequence_of_block_sections[h].code == 270) == expected,
				("route " + std::to_string(r) + " releases " + route.sequence_of_block_sections[h].ID + ": " + (expected ? "yes" : "no")).c_str());
		}
	}
}

// The signalling step reads the marks of each route by the numbers of its sections, so a route that changed after the numbering
// throws instead of reading past the numbers.
void TestOperationsBuilder::signallingRejectsUnnumberedRoutes() {
	const auto run = std::make_unique<SimulationRun>();
	RunInfrastructure& infra = run->infra;
	Route route;
	route.ID = "R1";
	route.N_Block_Sections = 3;
	route.sequence_of_block_sections = boundarySections(route.N_Block_Sections);
	for (Section& section : route.sequence_of_block_sections) {
		section.SignallingLevel = 3;
		section.code = 270;
	}
	infra.routes = {route};
	infra.numRoutes = 1;
	infra.numberRouteSections();
	resetSingleTrackLocks(*run);
	const auto activationError = [&run] {
		std::string error;
		try {
			activateMixedSignallingSystem(*run);
		} catch (const std::logic_error& thrown) {
			error = thrown.what();
		}
		return error;
	};
	// A numbered route passes.
	QCOMPARE(activationError(), std::string());
	// A route with other sections than numbers throws and names the route and both counts.
	infra.routes[0].N_Block_Sections = 2;
	QCOMPARE(activationError(), std::string("Route R1 (route 0) has 2 sections but 3 section numbers"));
	// A route added after the numbering throws and names the route and how many routes the numbers cover.
	infra.routes[0].N_Block_Sections = 3;
	route.ID = "R2";
	infra.routes.push_back(route);
	infra.numRoutes = 2;
	QCOMPARE(activationError(), std::string("Route R2 (route 1) has no section numbers; the numbers cover 1 of 2 routes"));
}

// The messages of the rolling stock, passenger and run settings code are messages of the logging core. A sink collects them, because
// the console shows neither the category nor the level, and each text is compared with the exact wording, quirks included (two spaces
// where a name is empty, no space after "Train", a number that follows a line end).
void TestOperationsBuilder::rollingStockMessages() {
	using eglog::Category;
	using eglog::Level;
	struct Message {
		Category category;
		Level level;
		std::string text;
	};
	// Collects the messages and puts the default sink and the default rules back on every path out of the function.
	struct Capture {
		std::vector<Message> messages;
		Capture() {
			eglog::setSink([this](Category category, Level level, const std::string& text) { this->messages.push_back(Message{category, level, text}); });
		}
		~Capture() {
			eglog::setSink({});
			eglog::configure("");
		}
		std::vector<Message> take() {
			std::vector<Message> taken;
			taken.swap(messages);
			return taken;
		}
	} capture;
	const auto visible = [](std::string text) {
		for (std::size_t at = 0; (at = text.find_first_of("\r\n", at)) != std::string::npos; at += 2)
			text.replace(at, 1, text[at] == '\r' ? "\\r" : "\\n");
		return text;
	};
	// A failed check ends this function only, so each call is followed by QTest::currentTestFailed().
	const auto shows = [&](const std::vector<Message>& found, const std::vector<Message>& wanted, const std::string& what) {
		bool same = found.size() == wanted.size();
		for (std::size_t index = 0; same && index < found.size(); ++index)
			same = found[index].category == wanted[index].category && found[index].level == wanted[index].level
				&& found[index].text == wanted[index].text;
		std::string described;
		if (!same) {
			const auto describe = [&](const std::string& title, const std::vector<Message>& messages) {
				described += "\n  " + title + ":";
				for (const Message& message : messages)
					described += std::string("\n    ") + eglog::categoryName(message.category) + " " + eglog::levelName(message.level)
						+ " '" + visible(message.text) + "'";
			};
			describe("found", found);
			describe("wanted", wanted);
		}
		QVERIFY2(same, (what + described).c_str());
	};

	// The settings of a run: a case number that selects a case study, and one that selects nothing.
	InitialParameters parameters(0);
	shows(capture.take(), {}, "run settings without a case write nothing");
	if (QTest::currentTestFailed())
		return;
	parameters.set_case(2);
	shows(capture.take(), {{Category::SimSetup, Level::Info, "\nSelected Case study: 2\n"}}, "a selected case study");
	if (QTest::currentTestFailed())
		return;
	QVERIFY2(!parameters.name.empty(), "a selected case study has a name");
	parameters.set_case(6);
	shows(capture.take(), {{Category::SimSetup, Level::Warning, "No case selected\n"}}, "a case number that selects nothing");
	if (QTest::currentTestFailed())
		return;
	QVERIFY2(parameters.name.empty(), "a case number that selects nothing clears the name");

	// A timetable with more stations than the arrays hold is cut to the limit.
	const int limit = Train::kMaxTimetableStations;
	// A station count within the limit is kept.
	QCOMPARE(Train::clampStationCount(limit - 1, "T1"), limit - 1);
	QCOMPARE(Train::clampStationCount(limit, "T1"), limit);
	shows(capture.take(), {}, "a station count within the limit");
	if (QTest::currentTestFailed())
		return;
	// A station count over the limit is cut to the limit.
	QCOMPARE(Train::clampStationCount(limit + 5, "T1"), limit);
	shows(capture.take(),
		{{Category::SimSetup, Level::Warning,
			"Train T1 serves " + std::to_string(limit + 5) + " stations but the timetable arrays hold " + std::to_string(limit)
				+ "; dropping the last 5 stops\n"}},
		"a station count over the limit");
	if (QTest::currentTestFailed())
		return;

	Train train;
	train.run_ = &defaultRun();
	train.trainDescription = "T1";

	// A blocking time with no name and no recorded events writes both errors; with a name only the second.
	BlockingTimes blocking;
	blocking.BlockID.clear();
	blocking.LocationWithSwitch = false;
	blocking.checkIfLastInfraElementStatusIsInLineWithTrainNeeds("T1", {});
	shows(capture.take(),
		{{Category::SimSetup, Level::Error,
			 "ERROR 988: Name of InfraElement has not been assigned in the function to update the status of infrastructure elements "
			 "for Block Section  on Route of Train T1\n"},
			{Category::SimSetup, Level::Error, "Error: Element  Not Found\n"}},
		"a blocking time with no name");
	if (QTest::currentTestFailed())
		return;
	blocking.BlockID = "B1";
	blocking.checkIfLastInfraElementStatusIsInLineWithTrainNeeds("T1", {});
	shows(capture.take(), {{Category::SimSetup, Level::Error, "Error: Element B1 Not Found\n"}}, "a blocking time of an element with no events");
	if (QTest::currentTestFailed())
		return;

	// A train whose leader reports no movement authority any more leaves following mode, whether the message is on or off.
	{
		const auto savedAuthorities = defaultRun().etcsMa;
		const auto savedMessageTimes = defaultRun().vcMsgTimestep;
		const auto savedMessageTrains = defaultRun().vcMsgTrain;
		const auto savedMessageTexts = defaultRun().vcMsgText;
		const auto restoreRun = qScopeGuard([&] {
			defaultRun().etcsMa = savedAuthorities;
			defaultRun().vcMsgTimestep = savedMessageTimes;
			defaultRun().vcMsgTrain = savedMessageTrains;
			defaultRun().vcMsgText = savedMessageTexts;
		});
		defaultRun().etcsMa.clear();
		const auto follow = [&train] {
			train.IsTrainInFollowingMode = true;
			train.LeadingTrainInFollowingMode = "L1";
		};
		follow();
		train.leaveFollowingModeWhenLeaderIsGone(7);
		shows(capture.take(),
			{{Category::SimEvents, Level::Info, "At time instant 7 train T1 is decoupled from train L1, which is no longer available to follow on this route\n"}},
			"a train whose leader reports no position any more");
		if (QTest::currentTestFailed())
			return;
		// A train whose leader is gone leaves following mode.
		QVERIFY(!train.IsTrainInFollowingMode);
		QCOMPARE(train.LeadingTrainInFollowingMode, "None");
		QVERIFY2(eglog::configure("sim.events=false"), "the rule that switches sim.events off is well formed");
		follow();
		train.leaveFollowingModeWhenLeaderIsGone(7);
		shows(capture.take(), {}, "a train whose leader is gone with sim.events off");
		if (QTest::currentTestFailed())
			return;
		QVERIFY2(!train.IsTrainInFollowingMode, "a train whose leader is gone leaves following mode with sim.events off");
		eglog::configure("");
		train.leaveFollowingModeWhenLeaderIsGone(7);
		shows(capture.take(), {}, "a train that is not in following mode");
		if (QTest::currentTestFailed())
			return;
	}

	// A target speed under the starting speed is an error, and the train then cannot accelerate on the section.
	// No acceleration time for a target speed under the starting speed.
	QCOMPARE_EQ(train.AccelerationTimeFollowingMode(10, 5, 0, 100, nullptr, 0), -99999.0);
	shows(capture.take(),
		{{Category::SimEvents, Level::Error,
			 "ERROR: Train T1 is trying to compute an average acceleration distance with a target speed V2 lower than the starting speed V1. "
			 "A braking curve should be computed in this case. Please check the reason why this is happening\n"},
			{Category::SimEvents, Level::Warning,
				"Train T1 has air resistances larger than tractive effort on this section with V1: 10 V2: 5 X1: 0 X2: 100. "
				"The Cruising mode will be applied since trains cannot accelerate\n"}},
		"a target speed under the starting speed");
	if (QTest::currentTestFailed())
		return;

	// A passenger who alights where the next trip of the journey does not start.
	train.StoppedForServiceStop = true;
	train.CurrentServiceStop = "S1";
	train.CurrentServiceStopPlatform = "P1";
	Passenger alighting;
	alighting.ID = "Pax1";
	alighting.CurrentStatus = PassengerStatus::OnBoard;
	alighting.Current_Train_Boarded = "T1";
	alighting.Current_Arrival_Station = "S1";
	alighting.current_TripID = "A1";
	alighting.current_JourneyID = "J1";
	Journey journey;
	journey.ID = "J1";
	Trip firstTrip;
	firstTrip.TripID = "A1";
	firstTrip.Arr_Station_ID = "S1";
	Trip nextTrip;
	nextTrip.TripID = "A2";
	nextTrip.Dep_Station_ID = "S2";
	journey.Trips = {firstTrip, nextTrip};
	alighting.Journeys.push_back(journey);
	{
		PassengerStepScope scope(defaultRun());
		scope.set({train}, {alighting}, {});
		defaultRun().settings.startingSimulationTime = 0;
		simulateTrainPassengerInteractions(defaultRun(), 10);
	}
	shows(capture.take(),
		{{Category::SimPax, Level::Warning,
			"Warning: Passenger Pax1will depart from a station different than the one planned for active trip A2 in journey J1\n"}},
		"a passenger who alights where the next trip does not start");
	if (QTest::currentTestFailed())
		return;

	// A passenger who waits for a train that is full. The waiting list of the platform is the one that the run makes when PAX_GUI is set.
	{
		StationPlatform platform;
		platform.ID = "P1";
		platform.StationID = "S1";
		Passenger waiting = passengerForT1("Pax2", 0);
		waiting.Current_WaitingStationPlatformID = "P1";
		waiting.Journeys.front().Trips.front().Dep_Station_Platform_ID = "P1";
		Train fullTrain = trainCalling("T1", {"S1", "S2"});
		standAtStop(fullTrain, 0, 2);
		fullTrain.Stations[0].stationPlatformId = fullTrain.CurrentServiceStopPlatform = "P1";
		fullTrain.MAX_OnBoard_Passengers = 0;
		fullTrain.Current_OnBoard_Passengers = 0;
		PassengerStepScope scope(defaultRun());
		scope.set({fullTrain}, {waiting}, {platform});
		defaultRun().settings.PAX_GUI = true;
		defaultRun().settings.startingSimulationTime = 0;
		passengerStep(defaultRun(), 10);
		// There is no other train, so the passenger who was refused finds no route and waits on the platform.
		shows(capture.take(),
			{{Category::SimPax, Level::Info, "Passenger Pax2 could not board train T1 as it was full\n"},
				{Category::SimPax, Level::Info, "Passenger Pax2 found no route from S1 to S2 for journey Pax2.j and waits on P1\n"}},
			"a passenger who waits for a train that is full");
		if (QTest::currentTestFailed())
			return;
		// The next step of the same stop does not log the refusal again.
		passengerStep(defaultRun(), 11);
		shows(capture.take(), {}, "a passenger who was refused by a train that stays full");
		if (QTest::currentTestFailed())
			return;
	}

	// A route of one section from 0 to 10 km.
	std::vector<Route> savedRoutes;
	savedRoutes.swap(defaultRun().infra.routes);
	const auto restoreRoutes = qScopeGuard([&savedRoutes] { defaultRun().infra.routes.swap(savedRoutes); });
	defaultRun().infra.routes.resize(1);
	defaultRun().infra.routes[0].N_Block_Sections = 1;
	defaultRun().infra.routes[0].reversed_direction = false;
	defaultRun().infra.routes[0].sequence_of_block_sections.resize(1);
	Section& routeSection = defaultRun().infra.routes[0].sequence_of_block_sections[0];
	routeSection.start_node.X = 0.0;
	routeSection.end_node.X = 10.0;
	routeSection.GeoXBegNode = 0.0;
	train.CanEnter = true;

	// Arrival at the last station and departure from the first: the position of the train is read from the route.
	QTemporaryDir output;
	QVERIFY2(output.isValid(), "temporary output folder");
	const std::string savedOutputFolder = defaultRun().settings.OutputMainFolder;
	const auto restoreOutputFolder = qScopeGuard([&savedOutputFolder] { defaultRun().settings.OutputMainFolder = savedOutputFolder; });
	defaultRun().settings.OutputMainFolder = output.path().toStdString();
	train.Stations.resize(2);
	train.Stations[0].stationName = "A";
	train.Stations[0].X = 1.0;
	train.Stations[1].stationName = "B";
	train.Stations[1].X = 2.0;
	train.numStations = 2;
	train.instant_spatial_position = {500.0, 1000.0, 1500.0, 1750.0, 2000.0};
	train.instant_train_speed = {0.0, 5.0, 5.0, 0.0, 0.0};
	const auto checkAt = [&](int second) {
		train.checkTrainArrDep(second);
		return capture.take();
	};
	shows(checkAt(0), {}, "a train at the start of the route");
	if (QTest::currentTestFailed())
		return;
	shows(checkAt(2), {}, "a train between the stations");
	if (QTest::currentTestFailed())
		return;
	shows(checkAt(1),
		{{Category::SimEvents, Level::Info, "\n>>> T1 DEPARTED from A at t = 1 - " + simulationTime(1, defaultRun().settings.startingSimulationTime) + "\n"}},
		"a train that departs from its first station");
	if (QTest::currentTestFailed())
		return;
	shows(checkAt(4),
		{{Category::SimEvents, Level::Info, "\n<<< T1 ARRIVED at B at t = 4 - " + simulationTime(4, defaultRun().settings.startingSimulationTime) + "\n"}},
		"a train that arrives at its last station");
	if (QTest::currentTestFailed())
		return;
	QVERIFY2(QDir(output.path()).isEmpty(), "an arrival at the last station writes no file");
}

// The aspect of a section is restrictive when it is double red at level 5 and red at every other level.
struct AspectCase {
	const char* name;
	SignalState state;
	bool stopsAtAtb, stopsAtBacc;
};

static const AspectCase kAspectCases[] = {
	{"green", SignalState::Green, false, false},
	{"yellow", SignalState::Yellow, false, false},
	{"red", SignalState::Red, true, false},
	{"double red", SignalState::RedRed, false, true},
};

void TestOperationsBuilder::aspectIsRestrictive_data() {
	QTest::addColumn<int>("index");
	for (int index = 0; index < static_cast<int>(std::size(kAspectCases)); ++index)
		QTest::newRow(kAspectCases[index].name) << index;
}

void TestOperationsBuilder::aspectIsRestrictive() {
	QFETCH(int, index);
	const AspectCase& c = kAspectCases[index];
	Train train;
	train.run_ = &defaultRun();
	Section section;
	section.state = c.state;
	section.SignallingLevel = levelValue(SignallingLevel::Atb);
	QVERIFY2(train.isAspectRestrictive(section) == c.stopsAtAtb, ("stop for the signal state " + std::to_string(index) + " at level 0").c_str());
	section.SignallingLevel = levelValue(SignallingLevel::Bacc);
	QVERIFY2(train.isAspectRestrictive(section) == c.stopsAtBacc, ("stop for the signal state " + std::to_string(index) + " at level 5").c_str());
}

void TestOperationsBuilder::stagesAndSimulatesTrackClosure() {
	// 1. Staging both explicit sections and from_node/to_node closures resolves runtime section IDs.
	SceneModel scene = completeScene();
	SceneIncident bySections;
	bySections.id = "closure.sections";
	bySections.type = IncidentType::TrackClosure;
	bySections.sections = {"block.0", "block.1"};
	bySections.startSeconds = 10.0;
	bySections.endSeconds = 60.0;
	bySections.hasEndSeconds = true;
	SceneIncident byNodes;
	byNodes.id = "closure.nodes";
	byNodes.type = IncidentType::TrackClosure;
	byNodes.fromNodeId = "node.0";
	byNodes.toNodeId = "node.2";
	byNodes.startSeconds = 20.0;
	byNodes.endSeconds = 80.0;
	byNodes.hasEndSeconds = true;
	scene.scenarios[1].incidents = {bySections, byNodes};
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(defaultRun(), scene)));
	QVERIFY(!hasErrors(buildOperationsFromScene(defaultRun(), scene, "scenario.selected")));
	QCOMPARE(defaultRun().incidents.size(), std::size_t(2));
	QCOMPARE(defaultRun().incidents[0].type, IncidentType::TrackClosure);
	QCOMPARE(defaultRun().incidents[0].resolvedSectionIDs, std::vector<std::string>({"@block.0@", "@block.1@"}));
	QCOMPARE(defaultRun().incidents[1].type, IncidentType::TrackClosure);
	QCOMPARE(defaultRun().incidents[1].resolvedSectionIDs, std::vector<std::string>({"@block.0@", "@block.1@"}));

	// 2. Apply_Signal_Failures_Mixed_Signalling blocks every closed section during [start, end]
	// (placing the forward stop authority on the section preceding @block.1@, i.e., @block.0@)
	// and records direct evidence under the "track_closure:" prefix.
	defaultRun().etcsMa.clear();
	Apply_Signal_Failures_Mixed_Signalling(defaultRun(), 25);
	const auto maIt = std::find_if(defaultRun().etcsMa.begin(), defaultRun().etcsMa.end(), [](const MovementAuthority& ma) {
		return ma.TrainInfo.trainDescription == "track_closure:closure.sections" && ma.BSID == "@block.0@";
	});
	QVERIFY(maIt != defaultRun().etcsMa.end());
	Train& probed = defaultRun().trains[0];
	probed.directIncidentIds.clear();
	probed.recordDirectSignalFailure(*maIt, 25.0);
	QCOMPARE(probed.directIncidentIds, std::vector<std::string>{"closure.sections"});

	// 3. Single-track locking interaction (#1505): a train approaching a single-track zone whose
	// section inside or after the zone is closed does not take or hold the single-track lock.
	std::vector<Route> savedRoutes;
	savedRoutes.swap(defaultRun().infra.routes);
	const auto savedLimits = defaultRun().infra.singleTrackLimits;
	const auto savedOccupied = defaultRun().blocksOccupied;
	const auto savedConnected = defaultRun().blocksConnected;
	const auto savedHeld = defaultRun().infra.singleTrackHeld;
	const auto savedIncidents = defaultRun().incidents;
	const int savedTrainCount = defaultRun().numTrains;
	std::vector<Regional> savedTrains(2);
	savedTrains.swap(defaultRun().trains);
	const int savedRouteCount = defaultRun().infra.numRoutes;
	const auto restore = qScopeGuard([&] {
		defaultRun().numTrains = savedTrainCount;
		defaultRun().trains.swap(savedTrains);
		defaultRun().infra.singleTrackLimits = savedLimits;
		defaultRun().infra.singleTrackHeld = savedHeld;
		defaultRun().blocksOccupied = savedOccupied;
		defaultRun().blocksConnected = savedConnected;
		defaultRun().incidents = savedIncidents;
		defaultRun().infra.numRoutes = savedRouteCount;
		resetSingleTrackLocks(defaultRun());
		defaultRun().infra.routes.swap(savedRoutes);
		defaultRun().infra.numberRouteSections();
	});

	// Route 0 (forward): lock.0 -> lock.1 -> lock.2 -> lock.3 -> lock.4 -> lock.5
	// Route 1 (reversed): lock.5 -> lock.4 -> lock.3 -> lock.2 -> lock.1 -> lock.0
	// Single-track zone covers lock.1..lock.3 (protected lock.0..lock.4), leaving lock.5 after route 0's exit.
	defaultRun().infra.routes.resize(2);
	for (int r = 0; r < 2; ++r) {
		Route& route = defaultRun().infra.routes[r];
		route.N_Block_Sections = 6;
		route.sequence_of_block_sections.resize(6);
		route.reversed_direction = (r == 1);
		const std::vector<Section> sections = boundarySections(6);
		for (int b = 0; b < 6; ++b) {
			route.sequence_of_block_sections[b] = sections[b];
			route.sequence_of_block_sections[b].ID = "lock." + std::to_string(r == 0 ? b : 5 - b);
			Arc& arc = route.sequence_of_block_sections[b].arcs_in_signalling_block_section[0];
			arc.startNode.X = 2.0 * b;
			arc.endNode.X = 2.0 * (b + 1);
			arc.gradient = arc.curvature = 0.0;
		}
	}
	defaultRun().infra.numRoutes = 2;
	defaultRun().infra.numberRouteSections();
	defaultRun().infra.singleTrackLimits.clear();
	defaultRun().infra.singleTrackLimits.emplace_back("lock.1", "lock.3", "lock.1", "lock.3");
	resetSingleTrackLocks(defaultRun());

	// Forward train 0 approaches the zone (lock.1..lock.3) from lock.0 at 20 m/s; lock.4 (after the zone) is closed.
	defaultRun().numTrains = 2;
	placeLockTrain(0, 0, 1900.0, true);
	defaultRun().trains[0].instant_train_speed = {20.0, 20.0};
	placeLockTrain(1, 1, 1900.0, false); // reversed train waiting outside
	SimulationIncident closureAhead;
	closureAhead.id = "closure.exit";
	closureAhead.type = IncidentType::TrackClosure;
	closureAhead.startSeconds = 0.0;
	closureAhead.endSeconds = 10.0;
	closureAhead.hasEndSeconds = true;
	closureAhead.resolvedSectionIDs = {"lock.4"};
	defaultRun().incidents = {closureAhead};

	updateSingleTrackLocks(defaultRun(), 1);
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	QVERIFY2(defaultRun().infra.singleTrackReservations[0].empty(),
		"forward train does not take a single-track zone whose exit is closed");

	// Without an active closure, the approaching forward train reserves the zone normally.
	defaultRun().incidents.clear();
	updateSingleTrackLocks(defaultRun(), 1);
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 1);

	// If a closure starts while a standing forward train still holds a reservation before entering the zone,
	// it drops its reservation so the zone is not held while blocked.
	defaultRun().trains[0].instant_train_speed = {0.0, 0.0};
	defaultRun().incidents = {closureAhead};
	updateSingleTrackLocks(defaultRun(), 1);
	QCOMPARE(defaultRun().infra.singleTrackHeld[0], 0);
	QVERIFY2(defaultRun().infra.singleTrackReservations[0].empty(),
		"standing train before zone releases its lock when track ahead closes");
}

void TestOperationsBuilder::trackClosureRoomIgnoresTrainsLeavingBeforeClosure() {
	std::vector<Route> savedRoutes;
	savedRoutes.swap(defaultRun().infra.routes);
	const auto savedLimits = defaultRun().infra.singleTrackLimits;
	const auto savedOccupied = defaultRun().blocksOccupied;
	const auto savedConnected = defaultRun().blocksConnected;
	const auto savedHeld = defaultRun().infra.singleTrackHeld;
	const auto savedIncidents = defaultRun().incidents;
	const int savedTrainCount = defaultRun().numTrains;
	std::vector<Regional> savedTrains(3);
	savedTrains.swap(defaultRun().trains);
	const int savedRouteCount = defaultRun().infra.numRoutes;
	const auto restore = qScopeGuard([&] {
		defaultRun().numTrains = savedTrainCount;
		defaultRun().trains.swap(savedTrains);
		defaultRun().infra.singleTrackLimits = savedLimits;
		defaultRun().infra.singleTrackHeld = savedHeld;
		defaultRun().blocksOccupied = savedOccupied;
		defaultRun().blocksConnected = savedConnected;
		defaultRun().incidents = savedIncidents;
		defaultRun().infra.numRoutes = savedRouteCount;
		resetSingleTrackLocks(defaultRun());
		defaultRun().infra.routes.swap(savedRoutes);
		defaultRun().infra.numberRouteSections();
	});

	// Route 0 (forward): lock.0 -> lock.1 -> lock.2 -> lock.3 -> lock.4 -> lock.5 (lock.5 is closed; 1 block of room in lock.4)
	// Route 1 (reversed): loop.5 -> loop.4 -> lock.3 -> lock.2 -> lock.1 -> lock.0 (does not use lock.4, so exitUntil == zone.last)
	// Route 2 (forward): lock.0 -> lock.1 -> lock.2 -> lock.3 -> branch.4 -> branch.5 (diverges before closed lock.5)
	const std::vector<std::vector<std::string>> routeIds = {
		{"lock.0", "lock.1", "lock.2", "lock.3", "lock.4", "lock.5"},
		{"loop.5", "loop.4", "lock.3", "lock.2", "lock.1", "lock.0"},
		{"lock.0", "lock.1", "lock.2", "lock.3", "branch.4", "branch.5"},
	};
	defaultRun().infra.routes.resize(3);
	for (int r = 0; r < 3; ++r) {
		Route& route = defaultRun().infra.routes[r];
		route.N_Block_Sections = 6;
		route.sequence_of_block_sections.resize(6);
		route.reversed_direction = (r == 1);
		const std::vector<Section> sections = boundarySections(6);
		for (int b = 0; b < 6; ++b) {
			route.sequence_of_block_sections[b] = sections[b];
			route.sequence_of_block_sections[b].ID = routeIds[static_cast<std::size_t>(r)][static_cast<std::size_t>(b)];
			Arc& arc = route.sequence_of_block_sections[b].arcs_in_signalling_block_section[0];
			arc.startNode.X = 2.0 * b;
			arc.endNode.X = 2.0 * (b + 1);
			arc.gradient = arc.curvature = 0.0;
		}
	}
	defaultRun().infra.numRoutes = 3;
	defaultRun().infra.numberRouteSections();
	defaultRun().infra.singleTrackLimits.clear();
	defaultRun().infra.singleTrackLimits.emplace_back("lock.1", "lock.3", "lock.1", "lock.3");
	resetSingleTrackLocks(defaultRun());

	SimulationIncident closure;
	closure.id = "closure.5";
	closure.type = IncidentType::TrackClosure;
	closure.startSeconds = 0.0;
	closure.endSeconds = 10.0;
	closure.hasEndSeconds = true;
	closure.resolvedSectionIDs = {"lock.5"};
	defaultRun().incidents = {closure};

	// 1. Train 0 on diverging route 2 holds the zone; train 1 on route 0 approaches it.
	// Because train 0 leaves route 0 before lock.5, lock.4 stays free for train 1.
	defaultRun().numTrains = 3;
	placeLockTrain(0, 2, 4500.0, true);
	placeLockTrain(1, 0, 1900.0, true);
	defaultRun().trains[1].instant_train_speed = {20.0, 20.0};
	placeLockTrain(2, 1, 1900.0, false);
	updateSingleTrackLocks(defaultRun(), 1);
	const bool train1Reserved = std::any_of(defaultRun().infra.singleTrackReservations[0].begin(),
		defaultRun().infra.singleTrackReservations[0].end(),
		[](const SingleTrackReservation& res) { return res.trainIndex == 1; });
	QVERIFY2(train1Reserved, "train on route toward closure gets room when holder diverges before closure");

	// 2. Contrast: when train 0 is also on route 0 (heading toward lock.5), lock.4 holds only train 0,
	// so train 1 must be refused.
	resetSingleTrackLocks(defaultRun());
	placeLockTrain(0, 0, 4500.0, true);
	placeLockTrain(1, 0, 1900.0, true);
	defaultRun().trains[1].instant_train_speed = {20.0, 20.0};
	placeLockTrain(2, 1, 1900.0, false);
	updateSingleTrackLocks(defaultRun(), 1);
	const bool train1ReservedBehindSame = std::any_of(defaultRun().infra.singleTrackReservations[0].begin(),
		defaultRun().infra.singleTrackReservations[0].end(),
		[](const SingleTrackReservation& res) { return res.trainIndex == 1; });
	QVERIFY2(!train1ReservedBehindSame, "train is refused when train ahead also heads into closed section");

	// 3. Given (let-in) waiting train on diverging route 2 does not keep out a waiting train on route 0.
	resetSingleTrackLocks(defaultRun());
	placeLockTrain(0, 2, 0.0, false);
	defaultRun().trains[0].departure_time = 1.0;
	placeLockTrain(1, 0, 0.0, false);
	defaultRun().trains[1].departure_time = 2.0;
	placeLockTrain(2, 1, 0.0, false);
	defaultRun().trains[2].departure_time = 100.0;
	updateSingleTrackLocks(defaultRun(), 2);
	QCOMPARE(defaultRun().infra.singleTrackKeptOut[1], char(0));

	// 4. Route 2 now runs over lock.4 into the switch section over lock.5. Closing lock.5 closes that switch section too
	// (resolveClosedTrackSections), so train 0 stops in lock.4 at the same spot as a train on route 0 and fills the room.
	Route& overSwitch = defaultRun().infra.routes[2];
	overSwitch.sequence_of_block_sections[4].ID = "lock.4";
	overSwitch.sequence_of_block_sections[5].ID = "@lock.5@-10.000000/@side@-12.000000";
	defaultRun().infra.numberRouteSections();
	defaultRun().incidents.front().resolvedSectionIDs = {"lock.5", "@lock.5@-10.000000/@side@-12.000000"};
	resetSingleTrackLocks(defaultRun());
	placeLockTrain(0, 2, 4500.0, true);
	placeLockTrain(1, 0, 1900.0, true);
	defaultRun().trains[1].instant_train_speed = {20.0, 20.0};
	placeLockTrain(2, 1, 1900.0, false);
	updateSingleTrackLocks(defaultRun(), 1);
	const bool train1ReservedBehindSwitch = std::any_of(defaultRun().infra.singleTrackReservations[0].begin(),
		defaultRun().infra.singleTrackReservations[0].end(),
		[](const SingleTrackReservation& res) { return res.trainIndex == 1; });
	QVERIFY2(!train1ReservedBehindSwitch, "train is refused when the train ahead heads into another closed section");
}

// An already-entered moving-block train, and one that is not yet due, skip entrance checks without querying opposing trains or
// populating their braking caches, while a due waiting train still checks opposing trains and enters once clear.
void TestOperationsBuilder::enteredMovingBlockTrainSkipsEntranceOpposingCheck() {
	const double inf = std::numeric_limits<double>::infinity();
	const auto makeSection = [](const std::string& id, double startKm, double endKm, int level) {
		Section sec = brakingRoute(startKm, endKm, 0.0)[0];
		sec.ID = id;
		sec.SignallingLevel = level;
		sec.code = 270;
		sec.GeoXBegNode = startKm * 1000.0;
		return sec;
	};
	SimulationRun run;
	run.settings.endOfAuthorityMarginM = 30.0;
	Route forward;
	forward.reversed_direction = false;
	forward.sequence_of_block_sections = {makeSection("B0", 0.0, 1.0, 4), makeSection("B1", 1.0, 2.0, 4)};
	forward.N_Block_Sections = 2;
	forward.x_of_end_node = 2.0;
	Route reversed;
	reversed.reversed_direction = true;
	reversed.sequence_of_block_sections = {makeSection("B1", 0.0, 1.0, 4), makeSection("B0", 1.0, 2.0, 4)};
	reversed.N_Block_Sections = 2;
	reversed.x_of_end_node = 2.0;
	run.infra.routes = {forward, reversed};
	run.infra.numRoutes = 2;
	run.infra.numberRouteSections();

	run.trains.resize(2);
	run.numTrains = 2;
	Train& entering = run.trains[0];
	entering = brakingTrain(1.0);
	entering.run_ = &run;
	entering.trainDescription = "F-1";
	entering.indexOfRoute = 0;
	entering.entrySection = 0;
	entering.Start_Node_X = 0.0;
	entering.train_length = 100.0;
	entering.departure_time = 2.0;
	entering.CanEnter = true;
	entering.counter2 = 1;

	Train& opposing = run.trains[1];
	opposing = brakingTrain(1.0);
	opposing.run_ = &run;
	opposing.trainDescription = "O-1";
	opposing.indexOfRoute = 1;
	opposing.entrySection = 0;
	opposing.max_train_speed = 30.0;
	opposing.CanEnter = true;
	opposing.OutOfSimulation = false;
	opposing.instant_spatial_position = {0.0, 900.0, 900.0};
	opposing.instant_train_speed = {25.0, 25.0, 25.0};

	Section* const forwardSections = run.infra.routes[0].sequence_of_block_sections.data();
	Section* const reversedSections = run.infra.routes[1].sequence_of_block_sections.data();
	const TrainStepCache::BrakingQuery opposingQuery{reversedSections, 2, 25.0, 0.0, 970.0, inf};

	// An already-entered train skips entryMeetsOpposingTrain, keeps counter2 at 1 and leaves the opposing cache untouched.
	opposing.stepCache.beginStep(2);
	entering.checkEntrance(2, forwardSections);
	QVERIFY(entering.CanEnter);
	QCOMPARE(entering.counter2, 1);
	double cachedStart = 0.0;
	QVERIFY2(!opposing.stepCache.findBrakingStart(opposingQuery, cachedStart),
		"entered train must not run opposing-train braking queries");

	// A waiting train before departure_time also skips entry checks and leaves the opposing cache untouched.
	entering.CanEnter = false;
	entering.counter2 = 0;
	entering.departure_time = 5.0;
	entering.checkEntrance(2, forwardSections);
	QVERIFY(!entering.CanEnter);
	QCOMPARE(entering.counter2, 0);
	QVERIFY(!opposing.stepCache.findBrakingStart(opposingQuery, cachedStart));

	// Once due, a waiting train checks the opposing train, refuses entry when the opposing train cannot stop, and keeps counter2 0.
	entering.departure_time = 2.0;
	entering.checkEntrance(2, forwardSections);
	QVERIFY(!entering.CanEnter);
	QCOMPARE(entering.counter2, 0);
	QVERIFY2(opposing.stepCache.findBrakingStart(opposingQuery, cachedStart),
		"due waiting train must still check opposing trains");
	opposing.stepCache.endStep();

	// Once the opposing train is stopped with room to spare, the waiting train enters and occupies its entry section.
	opposing.instant_spatial_position[1] = 100.0;
	opposing.instant_train_speed[1] = 0.0;
	entering.checkEntrance(2, forwardSections);
	QVERIFY(entering.CanEnter);
	QCOMPARE(entering.counter2, 1);
	QVERIFY(std::find(run.blocksOccupied.begin(), run.blocksOccupied.end(), "B0") != run.blocksOccupied.end());

	// Fixed-block entry still sets CanEnter once and leaves counter2 at 1 on subsequent steps.
	forwardSections[0].SignallingLevel = 0;
	run.blocksOccupied.clear();
	entering.CanEnter = false;
	entering.counter2 = 0;
	entering.checkEntrance(2, forwardSections);
	QVERIFY(entering.CanEnter);
	QCOMPARE(entering.counter2, 1);
	entering.checkEntrance(3, forwardSections);
	QCOMPARE(entering.counter2, 1);
}

// RunInfrastructure::connectedSectionIdentity serves pre-parsed identities from numberRouteSections(), falls back to
// parseConnectedSectionIdentity for unindexed switch IDs, rejects plain or malformed IDs, and clears on reset().
void TestOperationsBuilder::connectedSectionIdentityTableMatchesParser() {
	RunInfrastructure infra;
	Section plain;
	plain.ID = "B0";
	plain.N_ConnectedBS = 1;
	plain.IDConnectedBS[0] = "@B0@-0.500000/@B1@-0.600000";
	plain.total_arcs = 1;
	plain.arcs_in_signalling_block_section.resize(1);
	plain.arcs_in_signalling_block_section[0].endNode.IDConnectedBlocks.push_back("@B1@-1.250000/@B2@-1.750000");

	Section switchSec;
	switchSec.ID = "@B0@-0.500000/@B1@-0.600000";
	switchSec.withSwitchDiv = true;

	Route route;
	route.sequence_of_block_sections = {plain, switchSec};
	route.N_Block_Sections = 2;
	infra.routes = {route};
	infra.numRoutes = 1;
	infra.numberRouteSections();

	QCOMPARE(infra.connectedSectionIdentities.size(), std::size_t(2));
	const char* const indexedIds[2] = {"@B0@-0.500000/@B1@-0.600000", "@B1@-1.250000/@B2@-1.750000"};
	for (const char* const id : indexedIds) {
		ConnectedSectionIdentity fallback;
		ConnectedSectionIdentity expected;
		QVERIFY(parseConnectedSectionIdentity(id, expected));
		const ConnectedSectionIdentity* const found = infra.connectedSectionIdentity(id, fallback);
		QVERIFY(found != nullptr);
		QVERIFY(found != &fallback);
		QCOMPARE(found->firstBlockId, expected.firstBlockId);
		QCOMPARE(found->secondBlockId, expected.secondBlockId);
		QCOMPARE_EQ(found->firstCoordinate, expected.firstCoordinate);
		QCOMPARE_EQ(found->secondCoordinate, expected.secondCoordinate);
	}

	ConnectedSectionIdentity fallback;
	QVERIFY(infra.connectedSectionIdentity("B0", fallback) == nullptr);
	QVERIFY(infra.connectedSectionIdentity("@B0@-bad/@B1@-1.0", fallback) == nullptr);

	// An unindexed valid switch ID falls back to parsing into fallback.
	const std::string unindexed = "@B3@-2.000000/@B4@-2.500000";
	ConnectedSectionIdentity expectedUnindexed;
	QVERIFY(parseConnectedSectionIdentity(unindexed, expectedUnindexed));
	const ConnectedSectionIdentity* const parsed = infra.connectedSectionIdentity(unindexed, fallback);
	QCOMPARE(parsed, &fallback);
	QCOMPARE(parsed->firstBlockId, expectedUnindexed.firstBlockId);
	QCOMPARE(parsed->secondBlockId, expectedUnindexed.secondBlockId);
	QCOMPARE_EQ(parsed->firstCoordinate, expectedUnindexed.firstCoordinate);
	QCOMPARE_EQ(parsed->secondCoordinate, expectedUnindexed.secondCoordinate);

	infra.reset();
	QVERIFY(infra.connectedSectionIdentities.empty());
}

// TrainStepCache caches leader predictBraking runs across calls and consecutive steps, skips the redundant shifted call on a
// single uniform arc without changing the result, and authorityTarget uses the leader's cached BrakDist_Block.
void TestOperationsBuilder::brakingPredictionCacheMatchesPredictBraking() {
	const double inf = std::numeric_limits<double>::infinity();
	const auto same = [](double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; };

	SimulationRun run;
	run.settings.endOfAuthorityMarginM = 30.0;
	Route graded;
	graded.sequence_of_block_sections = brakingRouteOfTwoArcs(4.9, 10.0, -0.02, 0.03);
	graded.sequence_of_block_sections[0].ID = "S0";
	graded.sequence_of_block_sections[0].SignallingLevel = 4;
	graded.N_Block_Sections = 1;
	graded.x_of_end_node = 10.0;

	Route flat;
	flat.sequence_of_block_sections = brakingRoute(0.0, 10.0, 0.0);
	flat.sequence_of_block_sections[0].ID = "F0";
	flat.sequence_of_block_sections[0].SignallingLevel = 4;
	flat.N_Block_Sections = 1;
	flat.x_of_end_node = 10.0;

	run.infra.routes = {graded, flat};
	run.infra.numRoutes = 2;
	run.infra.numberRouteSections();

	run.trains.resize(2);
	run.numTrains = 2;
	Train& leader = run.trains[0];
	leader = brakingTrain(1.0);
	leader.run_ = &run;
	leader.trainDescription = "L-1";
	leader.indexOfRoute = 0;
	leader.train_length = 100.0;

	Train& follower = run.trains[1];
	follower = brakingTrain(0.5);
	follower.run_ = &run;
	follower.trainDescription = "F-1";
	follower.indexOfRoute = 0;
	follower.train_length = 100.0;
	run.trainIndex = {{"L-1", 0}, {"F-1", 1}};

	MovementAuthority tail;
	tail.BSID = "S0";
	tail.AbsPosEoA = 4500.0;
	tail.type = AuthorityKind::TrainEnd;
	tail.typePart = AuthorityTrainEnd::Tale;
	tail.ReversedDirection = false;
	tail.TrainInfo.trainDescription = "L-1";
	tail.TrainInfo.TrainSpeed = 25.0;
	tail.TrainInfo.Acceleration = 0.0;
	tail.TrainInfo.CurrentSectionID = "S0";
	tail.TrainInfo.NextSectionID = kNoneId;

	Section* const gradedSections = run.infra.routes[0].sequence_of_block_sections.data();
	const double expectedHead = 4500.0 + 30.0 + 100.0;
	const double uncachedRun = follower.leaderBrakingRun(tail, 4500.0, 4500.0, leader, 25.0);
	bool complete = false;
	double end = 0.0;
	const TrainStepCache::BrakingPredictionQuery firstQuery{gradedSections, 1, expectedHead, 25.0, 0.0};
	const TrainStepCache::BrakingPredictionQuery shiftedQuery{gradedSections, 1, expectedHead + 25.0 * timestep, 25.0, 0.0};
	QVERIFY(!leader.stepCache.findBrakingPrediction(firstQuery, complete, end));

	// Across a gradient change, both the current and shifted predictions are stored and match predictBraking bit for bit.
	leader.stepCache.beginStep(1);
	follower.stepCache.beginStep(1);
	const double cachedRun = follower.leaderBrakingRun(tail, 4500.0, 4500.0, leader, 25.0);
	QVERIFY(same(cachedRun, uncachedRun));
	QVERIFY(leader.stepCache.findBrakingPrediction(firstQuery, complete, end));
	QVERIFY(complete);
	double directEnd = 0.0;
	QVERIFY(leader.predictBraking(expectedHead, 25.0, 0.0, gradedSections, 1, directEnd));
	QVERIFY(same(end, directEnd));
	QVERIFY(leader.stepCache.findBrakingPrediction(shiftedQuery, complete, end));
	QVERIFY(complete);
	// A query that differs in any one key field misses.
	QVERIFY(!leader.stepCache.findBrakingPrediction({run.infra.routes[1].sequence_of_block_sections.data(), 1, expectedHead, 25.0, 0.0}, complete, end));
	QVERIFY(!leader.stepCache.findBrakingPrediction({gradedSections, 2, expectedHead, 25.0, 0.0}, complete, end));
	QVERIFY(!leader.stepCache.findBrakingPrediction({gradedSections, 1, expectedHead + 1.0, 25.0, 0.0}, complete, end));
	QVERIFY(!leader.stepCache.findBrakingPrediction({gradedSections, 1, expectedHead, 24.0, 0.0}, complete, end));
	QVERIFY(!leader.stepCache.findBrakingPrediction({gradedSections, 1, expectedHead, 25.0, 1.0}, complete, end));
	QVERIFY(!leader.stepCache.findBrakingPrediction({gradedSections, 1, expectedHead, 25.0, 0.0, 1.2}, complete, end));
	leader.stepCache.endStep();
	follower.stepCache.endStep();

	// The next consecutive step reuses the shifted prediction stored in step 1; a gap or copy drops it.
	leader.stepCache.beginStep(2);
	QVERIFY(leader.stepCache.findBrakingPrediction(shiftedQuery, complete, end));
	leader.stepCache.endStep();
	leader.stepCache.beginStep(5);
	QVERIFY(!leader.stepCache.findBrakingPrediction(shiftedQuery, complete, end));
	leader.stepCache.endStep();
	leader.stepCache.beginStep(6);
	leader.stepCache.storeBrakingPrediction(firstQuery, true, directEnd);
	Train copy = leader;
	copy.stepCache.beginStep(7);
	QVERIFY(!copy.stepCache.findBrakingPrediction(firstQuery, complete, end));
	Train assigned;
	assigned.stepCache.beginStep(6);
	assigned.stepCache.storeBrakingPrediction(firstQuery, true, directEnd);
	assigned = leader;
	assigned.stepCache.beginStep(7);
	QVERIFY(!assigned.stepCache.findBrakingPrediction(firstQuery, complete, end));
	leader.stepCache.endStep();

	// On a uniform single arc, the shifted call is skipped while matching the direct run bit for bit.
	leader.indexOfRoute = 1;
	MovementAuthority flatTail = tail;
	flatTail.BSID = "F0";
	flatTail.AbsPosEoA = 1000.0;
	flatTail.TrainInfo.CurrentSectionID = "F0";
	Section* const flatSections = run.infra.routes[1].sequence_of_block_sections.data();
	const double flatHead = 1000.0 + 30.0 + 100.0;
	double flatDirectEnd = 0.0;
	QVERIFY(leader.predictBraking(flatHead, 25.0, 0.0, flatSections, 1, flatDirectEnd));
	// The skip rests on this: on one arc, the run from the shifted head does not end before the direct one.
	double flatShiftedEnd = 0.0;
	QVERIFY(leader.predictBraking(flatHead + 25.0 * timestep, 25.0, 0.0, flatSections, 1, flatShiftedEnd));
	QVERIFY(flatShiftedEnd >= flatDirectEnd);
	leader.stepCache.beginStep(10);
	const double flatRun = follower.leaderBrakingRun(flatTail, 1000.0, 1000.0, leader, 25.0);
	QVERIFY(same(flatRun, std::max(flatDirectEnd - flatHead, 0.0)));
	QVERIFY(leader.stepCache.findBrakingPrediction({flatSections, 1, flatHead, 25.0, 0.0}, complete, end));
	QVERIFY(!leader.stepCache.findBrakingPrediction({flatSections, 1, flatHead + 25.0 * timestep, 25.0, 0.0}, complete, end));
	leader.stepCache.endStep();

	// A weaker follower calling authorityTarget populates the leader's stepCache via BrakDist_Block instead of bypassing it.
	leader.indexOfRoute = 0;
	leader.stepCache.beginStep(20);
	follower.stepCache.beginStep(20);
	const Train::AuthorityTarget target = follower.authorityTarget(tail, gradedSections, 1, 0, 4000.0, 25.0, 25.0);
	QVERIFY(target.moved);
	double leaderStart = 0.0;
	QVERIFY2(leader.stepCache.findBrakingStart({gradedSections, 1, 25.0, 0.0, 4500.0, inf}, leaderStart),
		"authorityTarget must use leader's cached BrakDist_Block");
	leader.stepCache.endStep();
	follower.stepCache.endStep();
}

// standingTrainStep and serviceStopStep hold a standing train at a closed moving-block to fixed-block border when given BsIndex
// directly, matching the fallback search when BsIndex is omitted or does not match Bs.ID.
void TestOperationsBuilder::standingAtClosedBorderUsesKnownSectionIndex() {
	SimulationRun run;
	Section mb = brakingRoute(0.0, 1.0, 0.0)[0];
	mb.ID = "MB0";
	mb.SignallingLevel = 4;
	mb.code = 270;
	mb.state = SignalState::Green;
	mb.arcs_in_signalling_block_section[0].endNode.stationName = "St1";
	Section fb = brakingRoute(1.0, 2.0, 0.0)[0];
	fb.ID = "FB1";
	fb.SignallingLevel = 0;
	fb.code = 0;
	fb.state = SignalState::Red;
	Route route;
	route.sequence_of_block_sections = {mb, fb};
	route.N_Block_Sections = 2;
	route.x_of_end_node = 2.0;
	run.infra.routes = {route};
	run.infra.numRoutes = 1;
	run.infra.numberRouteSections();

	auto makeStandingTrain = [&]() {
		Train train = brakingTrain(1.0);
		train.run_ = &run;
		train.indexOfRoute = 0;
		train.setTrainVectorSizesFromInput(10, false);
		train.Bs = run.infra.routes[0].sequence_of_block_sections[0];
		train.instant_spatial_position[0] = 999.0;
		train.instant_train_speed[0] = 0.0;
		train.instant_spatial_position[1] = 999.0;
		train.instant_train_speed[1] = 0.0;
		return train;
	};
	const Arc& borderArc = run.infra.routes[0].sequence_of_block_sections[0].arcs_in_signalling_block_section[0];

	// With the fixed-block section occupied (code 0), standingTrainStep holds at the border for BsIndex 0, -1 and mismatched 1.
	for (const int index : {0, -1, 1}) {
		Train train = makeStandingTrain();
		train.standingTrainStep(1, borderArc, 999.0, false, false, 20.0, index);
		QCOMPARE_EQ(train.instant_train_speed[1], 0.0);
	}

	// serviceStopStep likewise holds at a closed border once dwell is over, and departs once the fixed-block section clears.
	auto runStopStep = [&](int code, int index) {
		run.infra.routes[0].sequence_of_block_sections[1].code = code;
		Train train = makeStandingTrain();
		train.Stations.resize(1);
		train.numStations = 1;
		train.Stations[0].stationName = "St1";
		train.Stations[0].StopTime = 0;
		train.Stations[0].StepStopped = 1;
		train.ScheduledDepartures[0] = 0.0;
		train.stop = 0;
		train.serviceStopStep(2, borderArc, 999.0, false, index);
		return train.instant_train_speed[2];
	};
	QCOMPARE_EQ(runStopStep(0, 0), 0.0);
	QCOMPARE_EQ(runStopStep(0, -1), 0.0);
	QVERIFY(runStopStep(270, 0) > 0.0);
	QVERIFY(runStopStep(270, -1) > 0.0);

	// With the fixed-block section clear (code 270), standingTrainStep leaves the border.
	run.infra.routes[0].sequence_of_block_sections[1].code = 270;
	{
		Train train = makeStandingTrain();
		train.standingTrainStep(1, borderArc, 999.0, false, false, 20.0, 0);
		QVERIFY(train.instant_train_speed[1] > 0.0);
	}

	// The last section of the route has no next section and is never a closed border.
	run.infra.routes[0].sequence_of_block_sections[1].SignallingLevel = 4;
	run.infra.routes[0].sequence_of_block_sections[1].code = 0;
	run.infra.routes[0].sequence_of_block_sections[1].state = SignalState::Green;
	{
		Train train = makeStandingTrain();
		train.Bs = run.infra.routes[0].sequence_of_block_sections[1];
		train.instant_spatial_position[0] = 1999.0;
		const Arc& lastArc = run.infra.routes[0].sequence_of_block_sections[1].arcs_in_signalling_block_section[0];
		train.standingTrainStep(1, lastArc, 1999.0, false, false, 20.0, 1);
		QVERIFY(train.instant_train_speed[1] > 0.0);
	}
}

void TestOperationsBuilder::cleanup() {
	m_failed = m_failed || QTest::currentTestFailed();
}

// tools/e2e/route_diagram_smoke.py looks for this line.
void TestOperationsBuilder::cleanupTestCase() {
	if (!m_failed)
		std::cout << "native forward/reverse route diagram coordinates passed\n";
}

QTEST_APPLESS_MAIN(TestOperationsBuilder)
#include "test_operationsbuilder.moc"
