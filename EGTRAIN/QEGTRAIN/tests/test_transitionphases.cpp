// Tests of the transient phases of a timetable switch (diagrams/TransitionPhases.h). The rows are typed by hand and the test reads
// no file. Every expected figure below was worked out by hand from the rows. Times and delays are in seconds, shares in percent.
// kNone marks a time that does not exist.
//
// The fixture runs from 0 to 2000 s with a switch from S = 400 to E = 1000. Every train calls at A, B and C:
//   F1  old plan, cut short at B: leaves A at 100, arrives at B 520 (planned 500) and ends its run there, at 520 s.
//   S1  suspended by the switch: planned A 450, B 850/910, C 1250; it does not run.
//   V1  the variant service: A 600, B 1010 (planned 1000), C 1360 (planned 1350). The baseline does not run it.
//   R1  A 300, B 900 (planned 700), C 1300 (planned 1050): 200 and 250 s later than the baseline.
//   R2  A 800, B 1200 (planned 1100), C 1450 (planned 1400): 100 and 50 s later than the baseline.
//   R3  A 1200, B 1500, C 1800, on time.
// The baseline runs F1, S1 and R1 to R3 on time. The end of recovery R is the first regular arrival from E on after the last one
// that is more than 180 s later than the baseline, R1 at C (planned 1050): R2 at B, planned 1100.

#include "diagrams/TransitionPhases.h"

#include <QTest>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kNone = -1.0;

bool isValue(const RunResultValue& value, double expected) {
	return value.available && std::abs(value.value - expected) < 1e-9;
}

RunResultValue secondsOrNone(double seconds) {
	return seconds < 0.0 ? RunResultValue() : RunResultValue{true, seconds};
}

TimetableValueStatus statusOf(const RunResultValue& planned, const RunResultValue& simulated) {
	if (planned.available)
		return simulated.available ? TimetableValueStatus::Available : TimetableValueStatus::NotReached;
	return simulated.available ? TimetableValueStatus::NoPlan : TimetableValueStatus::NoPlanAndNotReached;
}

// The planned and simulated times of the calls at A, B and C of one train: A has a departure only and C an arrival only.
struct TrainTimes {
	const char* service;
	double plannedA, plannedB, plannedBDeparture, plannedC;
	double simulatedA, simulatedB, simulatedBDeparture, simulatedC;
};

TimetableResultRow row(const char* service, const char* station, int journey, double plannedArrival, double plannedDeparture,
	double simulatedArrival, double simulatedDeparture) {
	TimetableResultRow result;
	result.trainId = std::string(service) + "-1";
	result.serviceId = service;
	result.occurrence = 1;
	result.stationId = station;
	result.journeyIndex = journey;
	result.callIndex = 1;
	result.plannedArrivalSeconds = secondsOrNone(plannedArrival);
	result.plannedDepartureSeconds = secondsOrNone(plannedDeparture);
	result.simulatedArrivalSeconds = secondsOrNone(simulatedArrival);
	result.simulatedDepartureSeconds = secondsOrNone(simulatedDeparture);
	result.arrivalStatus = statusOf(result.plannedArrivalSeconds, result.simulatedArrivalSeconds);
	result.departureStatus = statusOf(result.plannedDepartureSeconds, result.simulatedDepartureSeconds);
	return result;
}

// Adds three rows and a result for the train to the run; the result ends at its last simulated time.
void addTrain(DelayRunSnapshot& result, const TrainTimes& times) {
	result.timetable.push_back(row(times.service, "A", 1, kNone, times.plannedA, kNone, times.simulatedA));
	result.timetable.push_back(row(times.service, "B", 2, times.plannedB, times.plannedBDeparture, times.simulatedB, times.simulatedBDeparture));
	result.timetable.push_back(row(times.service, "C", 3, times.plannedC, kNone, times.simulatedC, kNone));
	TrainRunResult train;
	train.trainId = std::string(times.service) + "-1";
	train.serviceId = times.service;
	train.occurrence = 1;
	const double end = std::max({times.simulatedA, times.simulatedB, times.simulatedBDeparture, times.simulatedC});
	train.endSeconds = secondsOrNone(end);
	result.run.trains.push_back(train);
}

// A run of the trains.
DelayRunSnapshot run(const char* scenarioId, const std::vector<TrainTimes>& trains) {
	DelayRunSnapshot result;
	result.caseRevision = "rev-1";
	result.scenarioId = scenarioId;
	result.durationSeconds = 2000.0;
	result.timestep = 1.0;
	for (const TrainTimes& times : trains)
		addTrain(result, times);
	return result;
}

const TrainTimes kF1 = {"F1", 100, 500, 560, 900, 100, 520, kNone, kNone};
const TrainTimes kS1 = {"S1", 450, 850, 910, 1250, kNone, kNone, kNone, kNone};
const TrainTimes kV1 = {"V1", 600, 1000, 1060, 1350, 600, 1010, 1070, 1360};
const TrainTimes kR1 = {"R1", 300, 700, 760, 1050, 300, 900, 960, 1300};
const TrainTimes kR2 = {"R2", 800, 1100, 1160, 1400, 800, 1200, 1250, 1450};
const TrainTimes kR3 = {"R3", 1200, 1500, 1560, 1800, 1200, 1500, 1560, 1800};

// R4 only runs in twoSwitches.
const TrainTimes kR4 = {"R4", 1250, 1650, 1710, 1950, 1250, 1700, kNone, kNone};

// The baseline: the trains of the old plan on time, or the given trains.
DelayRunSnapshot baselineRun(const std::vector<TrainTimes>& planned = {kF1, kS1, kR1, kR2, kR3}) {
	std::vector<TrainTimes> trains;
	for (TrainTimes times : planned) {
		times.simulatedA = times.plannedA;
		times.simulatedB = times.plannedB;
		times.simulatedBDeparture = times.plannedBDeparture;
		times.simulatedC = times.plannedC;
		trains.push_back(times);
	}
	return run("baseline", trains);
}

// The run with the switch. `r3` replaces R3 and `f1End` is when the run of F1 ended.
DelayRunSnapshot switchRun(const TrainTimes& r3 = kR3, double f1End = 520.0) {
	DelayRunSnapshot result = run("switch", {kF1, kS1, kV1, kR1, kR2, r3});
	result.run.trains[0].endSeconds = {true, f1End};
	result.timetableSwitches = {{"closure-switch", "closure", 400.0, 1000.0, {"V1"}, {"S1-1"}, {"F1-1"}}};
	// Journeys planned to leave at 100, 450, 700 and 1500: on time, 600 s late after a new plan, without a route, and 30 s early.
	// The one planned to leave at 2500, after the end of the run, is in no phase and no bin.
	result.passengerJourneys = {{100, 0, true, false, false}, {450, 600, true, false, true}, {700, 0, false, true, false},
		{1500, -30, true, false, false}, {2500, 0, false, false, false}};
	return result;
}

std::vector<TransitionAnalysis> analyse(const DelayRunSnapshot& scenario) {
	return analyseTransitions(scenario, compareAgainstBaseline(baselineRun(), scenario));
}

bool hasBounds(const TransitionPhaseResult& phase, double from, double to) {
	return isValue(phase.fromSeconds, from) && isValue(phase.toSeconds, to);
}

} // namespace

class TestTransitionPhases : public QObject {
	Q_OBJECT

private slots:
	/// The fixture compares with its baseline, which the analysis needs.
	void comparesWithBaseline();
	/// The phases end at S, T_in, E and R, and recovery ends at the first regular arrival after the last that is too late.
	void findsPhaseBoundaries();
	/// Each phase counts the occurrences, arrivals and journeys of its planned times.
	void sumsFiguresPerPhase();
	/// When the last train that the switch cut short ends after E, transition in ends then and the disruption is empty.
	void endsTransitionInAfterTheSwitch();
	/// Without a regular arrival from which every later one is on time again, recovery lasts to the end of the run.
	void reportsRecoveryNotFound();
	/// An arrival that did not run counts as too late only when the run lasted long enough for it to arrive in time.
	void judgesUnreachedArrivalByRunEnd();
	/// The phases end with the run when the switch ends or starts after it.
	void clampsPhasesToRun();
	/// The phases of a switch end where the next one starts, and before of the next one starts at R.
	void boundsPhasesByNextSwitch();
	/// Without a compatible baseline, R and the additional delays are not computed.
	void needsBaselineForRecovery();
	/// A run without a switch has no phases.
	void hasNoPhasesWithoutSwitch();
	/// The bins of 15 minutes and the punctuality of the hour up to the end of each.
	void binsDelaysOverTime();
};

void TestTransitionPhases::comparesWithBaseline() {
	const DelayBaselineComparison comparison = compareAgainstBaseline(baselineRun(), switchRun());
	QVERIFY(comparison.compatible);
	QCOMPARE(comparison.totals.notInBaseline, 1);
	QCOMPARE(comparison.totals.suspended, 1);
}

void TestTransitionPhases::findsPhaseBoundaries() {
	const std::vector<TransitionAnalysis> analyses = analyse(switchRun());
	QCOMPARE(analyses.size(), std::size_t(1));
	const TransitionAnalysis& analysis = analyses[0];
	QCOMPARE(analysis.switchId, std::string("closure-switch"));
	QCOMPARE(analysis.timetable, std::string("closure"));
	QCOMPARE(analysis.startSeconds, 400.0);
	QCOMPARE(analysis.transitionEndSeconds, 520.0);
	QCOMPARE(analysis.endSeconds, 1000.0);
	QCOMPARE(analysis.recovery, TransitionRecovery::Found);
	QVERIFY(isValue(analysis.recoveryEndSeconds, 1100.0));
	QCOMPARE(analysis.phases.size(), std::size_t(5));
	const TransitionPhase order[] = {TransitionPhase::Before, TransitionPhase::TransitionIn, TransitionPhase::Disruption, TransitionPhase::Recovery,
		TransitionPhase::After};
	for (std::size_t index = 0; index < analysis.phases.size(); ++index)
		QCOMPARE(analysis.phases[index].phase, order[index]);
	QVERIFY(hasBounds(analysis.phases[0], 0.0, 400.0));
	QVERIFY(hasBounds(analysis.phases[1], 400.0, 520.0));
	QVERIFY(hasBounds(analysis.phases[2], 520.0, 1000.0));
	QVERIFY(hasBounds(analysis.phases[3], 1000.0, 1100.0));
	QVERIFY(hasBounds(analysis.phases[4], 1100.0, 2000.0));

	// The baseline did not run the variant train V1, so its arrivals have nothing to be compared with: with V1 400 s late at C
	// recovery still ends at 1100.
	DelayRunSnapshot lateVariant = switchRun();
	lateVariant.timetable[8].simulatedArrivalSeconds = {true, 1750.0};
	QVERIFY(isValue(analyse(lateVariant)[0].recoveryEndSeconds, 1100.0));
	// A baseline that ran V1 too, on time, gives its arrival at C 400 s of additional delay, but a variant train is not regular,
	// so recovery still ends at 1100 and not at R2 at C, at 1400.
	const DelayBaselineComparison withVariant = compareAgainstBaseline(baselineRun({kF1, kS1, kR1, kR2, kR3, kV1}), lateVariant);
	QVERIFY(withVariant.compatible);
	QVERIFY(isValue(analyseTransitions(lateVariant, withVariant)[0].recoveryEndSeconds, 1100.0));
	// Nor does an arrival of the cut-short train after E that it no longer reached: with F1 planned at C at 1150, recovery still
	// ends at 1100 and not at 1400.
	DelayRunSnapshot unreachedCutShort = switchRun();
	DelayRunSnapshot cutShortBaseline = baselineRun();
	unreachedCutShort.timetable[2].plannedArrivalSeconds = {true, 1150.0};
	cutShortBaseline.timetable[2].plannedArrivalSeconds = {true, 1150.0};
	cutShortBaseline.timetable[2].simulatedArrivalSeconds = {true, 1150.0};
	const DelayBaselineComparison cutShort = compareAgainstBaseline(cutShortBaseline, unreachedCutShort);
	QVERIFY(cutShort.compatible);
	QVERIFY(isValue(analyseTransitions(unreachedCutShort, cutShort)[0].recoveryEndSeconds, 1100.0));
	// An arrival exactly 180 s later than the baseline counts as recovered: with R1 at C 180 s late, recovery ends at the first
	// regular arrival from E on, R1 at C itself.
	DelayRunSnapshot atThreshold = switchRun();
	atThreshold.timetable[11].simulatedArrivalSeconds = {true, 1230.0};
	QVERIFY(isValue(analyse(atThreshold)[0].recoveryEndSeconds, 1050.0));
}

void TestTransitionPhases::sumsFiguresPerPhase() {
	const std::vector<TransitionPhaseResult> phases = analyse(switchRun())[0].phases;

	// Before: the departures of F1 and R1 from A, no arrival, the journey that leaves at 100.
	const TransitionFigures& before = phases[0].figures;
	QCOMPARE(before.trains, 2);
	QCOMPARE(before.trainsRun, 2);
	QCOMPARE(before.cutShort, 1);
	QCOMPARE(before.suspended, 0);
	QCOMPARE(before.arrivals, 0);
	QVERIFY(!before.meanDelaySeconds.available);
	QVERIFY(!before.maximumDelaySeconds.available);
	QCOMPARE(before.atMostPercent.size(), defaultDelayThresholdsSeconds().size());
	QVERIFY(!before.atMostPercent[0].available);
	QVERIFY(!before.meanAdditionalSeconds.available);
	QCOMPARE(before.journeys, 1);
	QCOMPARE(before.completedJourneys, 1);
	QVERIFY(isValue(before.meanJourneyDelaySeconds, 0.0));
	QCOMPARE(before.passengerHoursLost, 0.0);

	// Transition in, 400 to 520: S1 from A, which did not run, and F1 at B, 20 s late and 20 s later than the baseline. The
	// journey that leaves at 450 is 600 s late after a new plan.
	const TransitionFigures& transitionIn = phases[1].figures;
	QCOMPARE(transitionIn.trains, 2);
	QCOMPARE(transitionIn.trainsRun, 1);
	QCOMPARE(transitionIn.suspended, 1);
	QCOMPARE(transitionIn.cutShort, 1);
	QCOMPARE(transitionIn.arrivals, 1);
	QVERIFY(isValue(transitionIn.meanDelaySeconds, 20.0));
	QVERIFY(isValue(transitionIn.atMostPercent[0], 0.0));
	QVERIFY(isValue(transitionIn.atMostPercent[1], 100.0));
	QVERIFY(isValue(transitionIn.meanAdditionalSeconds, 20.0));
	QCOMPARE(transitionIn.journeys, 1);
	QCOMPARE(transitionIn.replannedJourneys, 1);
	QVERIFY(isValue(transitionIn.meanJourneyDelaySeconds, 600.0));
	QCOMPARE(transitionIn.passengerHoursLost, 600.0 / 3600.0);

	// Disruption, 520 to 1000: F1 from B and at C and S1 at B, which did not run, V1 from A, R1 at B 200 s late, R2 from A. The
	// journey that leaves at 700 found no route.
	const TransitionFigures& disruption = phases[2].figures;
	QCOMPARE(disruption.trains, 5);
	QCOMPARE(disruption.trainsRun, 3);
	QCOMPARE(disruption.suspended, 1);
	QCOMPARE(disruption.cutShort, 1);
	QCOMPARE(disruption.arrivals, 1);
	QVERIFY(isValue(disruption.maximumDelaySeconds, 200.0));
	QVERIFY(isValue(disruption.meanAdditionalSeconds, 200.0));
	QCOMPARE(disruption.journeys, 1);
	QCOMPARE(disruption.completedJourneys, 0);
	QCOMPARE(disruption.noRouteJourneys, 1);
	QVERIFY(!disruption.meanJourneyDelaySeconds.available);

	// Recovery, 1000 to 1100: V1 at B 10 s late, which the baseline did not run, and R1 at C 250 s late.
	const TransitionFigures& recovery = phases[3].figures;
	QCOMPARE(recovery.trains, 2);
	QCOMPARE(recovery.trainsRun, 2);
	QCOMPARE(recovery.arrivals, 2);
	QVERIFY(isValue(recovery.meanDelaySeconds, 130.0));
	QVERIFY(isValue(recovery.maximumDelaySeconds, 250.0));
	QVERIFY(isValue(recovery.atMostPercent[2], 50.0));
	QVERIFY(isValue(recovery.meanAdditionalSeconds, 250.0));
	QCOMPARE(recovery.journeys, 0);

	// After, from 1100: R2 100 and 50 s late, V1 at C 10 s, R3 on time twice, and S1 at C, which did not run. The additional
	// delays are those of R2 and R3: (100 + 50 + 0 + 0) / 4.
	const TransitionFigures& after = phases[4].figures;
	QCOMPARE(after.trains, 4);
	QCOMPARE(after.trainsRun, 3);
	QCOMPARE(after.suspended, 1);
	QCOMPARE(after.arrivals, 5);
	QVERIFY(isValue(after.meanDelaySeconds, 32.0));
	QVERIFY(isValue(after.maximumDelaySeconds, 100.0));
	QVERIFY(isValue(after.atMostPercent[0], 40.0));
	QVERIFY(isValue(after.atMostPercent[1], 80.0));
	QVERIFY(isValue(after.atMostPercent[2], 100.0));
	QVERIFY(isValue(after.atMostPercent[3], 100.0));
	QVERIFY(isValue(after.meanAdditionalSeconds, 37.5));
	QCOMPARE(after.journeys, 1);
	QVERIFY(isValue(after.meanJourneyDelaySeconds, -30.0));
	QCOMPARE(after.passengerHoursLost, 0.0);
}

void TestTransitionPhases::endsTransitionInAfterTheSwitch() {
	// F1 ends its run at 1168, after E. Recovery starts then, and the first regular arrival from 1168 on is R2 at C, at 1400; no
	// later one is too late.
	const TransitionAnalysis analysis = analyse(switchRun(kR3, 1168.0))[0];
	QCOMPARE(analysis.transitionEndSeconds, 1168.0);
	QCOMPARE(analysis.recovery, TransitionRecovery::Found);
	QVERIFY(hasBounds(analysis.phases[1], 400.0, 1168.0));
	QVERIFY(hasBounds(analysis.phases[2], 1168.0, 1168.0));
	QCOMPARE(analysis.phases[2].figures.trains, 0);
	QCOMPARE(analysis.phases[2].figures.arrivals, 0);
	QVERIFY(hasBounds(analysis.phases[3], 1168.0, 1400.0));
	QVERIFY(hasBounds(analysis.phases[4], 1400.0, 2000.0));
	// Transition in now holds V1 at B, R1 at B and C and R2 at B too.
	QCOMPARE(analysis.phases[1].figures.arrivals, 5);
}

void TestTransitionPhases::reportsRecoveryNotFound() {
	// R3 arrives at C 200 s late, the last regular arrival of the run.
	TrainTimes lateR3 = kR3;
	lateR3.simulatedC = 2000.0;
	TransitionAnalysis analysis = analyse(switchRun(lateR3))[0];
	QCOMPARE(analysis.recovery, TransitionRecovery::NotFound);
	QVERIFY(!analysis.recoveryEndSeconds.available);
	QVERIFY(hasBounds(analysis.phases[3], 1000.0, 2000.0));
	QVERIFY(!analysis.phases[4].fromSeconds.available);
	QVERIFY(!analysis.phases[4].toSeconds.available);
	QCOMPARE(analysis.phases[4].figures.trains, 0);
	QCOMPARE(analysis.phases[3].figures.arrivals, 7);

	// An arrival that does not run counts as too late, so R3 not reaching C has the same result.
	TrainTimes stoppedR3 = kR3;
	stoppedR3.simulatedC = kNone;
	analysis = analyse(switchRun(stoppedR3))[0];
	QCOMPARE(analysis.recovery, TransitionRecovery::NotFound);
}

void TestTransitionPhases::judgesUnreachedArrivalByRunEnd() {
	// R3 is planned at C at 1820 and does not reach it. On time it would arrive in the baseline at 1820, and 180 s later at 2000,
	// the end of the run, so the run cannot tell whether it recovered: the arrival is left out and recovery ends at 1100.
	TrainTimes stoppedR3 = kR3;
	stoppedR3.plannedC = 1820.0;
	stoppedR3.simulatedC = kNone;
	TrainTimes baselineR3 = kR3;
	baselineR3.plannedC = 1820.0;
	const DelayRunSnapshot scenario = switchRun(stoppedR3);
	const TransitionAnalysis analysis =
		analyseTransitions(scenario, compareAgainstBaseline(baselineRun({kF1, kS1, kR1, kR2, baselineR3}), scenario))[0];
	QCOMPARE(analysis.recovery, TransitionRecovery::Found);
	QVERIFY(isValue(analysis.recoveryEndSeconds, 1100.0));
}

void TestTransitionPhases::clampsPhasesToRun() {
	// The switch ends at 2500, after the run: recovery starts and ends with the run, and the timetable did not recover.
	DelayRunSnapshot longSwitch = switchRun();
	longSwitch.timetableSwitches[0].endSeconds = 2500.0;
	TransitionAnalysis analysis = analyse(longSwitch)[0];
	QCOMPARE(analysis.endSeconds, 2500.0);
	QCOMPARE(analysis.recovery, TransitionRecovery::NotFound);
	QVERIFY(!analysis.nextStartSeconds.available);
	QVERIFY(hasBounds(analysis.phases[2], 520.0, 2000.0));
	QVERIFY(hasBounds(analysis.phases[3], 2000.0, 2000.0));
	QVERIFY(!analysis.phases[4].fromSeconds.available);

	// A switch from 2500 to 3000 starts after the run: before covers the whole run and the other phases are empty at its end.
	DelayRunSnapshot lateSwitch = switchRun();
	lateSwitch.timetableSwitches[0].startSeconds = 2500.0;
	lateSwitch.timetableSwitches[0].endSeconds = 3000.0;
	lateSwitch.timetableSwitches[0].cutShortTrainIds.clear();
	analysis = analyse(lateSwitch)[0];
	QCOMPARE(analysis.transitionEndSeconds, 2500.0);
	QVERIFY(hasBounds(analysis.phases[0], 0.0, 2000.0));
	for (std::size_t phase = 1; phase < 4; ++phase)
		QVERIFY(hasBounds(analysis.phases[phase], 2000.0, 2000.0));
	QCOMPARE(analysis.phases[0].figures.arrivals, 9);
}

void TestTransitionPhases::boundsPhasesByNextSwitch() {
	// A second switch from 1300 to 1700, listed first, cuts R4 short: R4 leaves A at 1250 and ends its run at B at 1700. R3
	// arrives at C 200 s late. Alone, the first switch would not recover (reportsRecoveryNotFound).
	TrainTimes lateR3 = kR3;
	lateR3.simulatedC = 2000.0;
	DelayRunSnapshot scenario = switchRun(lateR3);
	addTrain(scenario, kR4);
	const TimetableSwitchResult second = {"second-switch", "closure", 1300.0, 1700.0, {}, {}, {"R4-1"}};
	scenario.timetableSwitches.insert(scenario.timetableSwitches.begin(), second);
	const DelayBaselineComparison comparison = compareAgainstBaseline(baselineRun({kF1, kS1, kR1, kR2, kR3, kR4}), scenario);
	QVERIFY(comparison.compatible);
	std::vector<TransitionAnalysis> analyses = analyseTransitions(scenario, comparison);
	QCOMPARE(analyses.size(), std::size_t(2));

	// The first switch: R is searched up to 1300, where its phases end.
	const TransitionAnalysis& first = analyses[0];
	QCOMPARE(first.switchId, std::string("closure-switch"));
	QVERIFY(isValue(first.nextStartSeconds, 1300.0));
	QCOMPARE(first.recovery, TransitionRecovery::Found);
	QVERIFY(isValue(first.recoveryEndSeconds, 1100.0));
	QVERIFY(hasBounds(first.phases[4], 1100.0, 1300.0));
	// After, 1100 to 1300: R2 at and from B, R3 and R4 from A, and S1 at C. S1 is suspended by this switch; R4 is cut short by
	// the next one, which this switch does not count.
	const TransitionFigures& after = first.phases[4].figures;
	QCOMPARE(after.trains, 4);
	QCOMPARE(after.trainsRun, 3);
	QCOMPARE(after.suspended, 1);
	QCOMPARE(after.cutShort, 0);
	QCOMPARE(after.arrivals, 1);

	// The second switch: before covers the same time as after of the first, and counts its own trains. Transition in ends with
	// R4 at 1700, and R3 at C keeps the timetable from recovering before the run ends.
	const TransitionAnalysis& next = analyses[1];
	QCOMPARE(next.switchId, std::string("second-switch"));
	QVERIFY(!next.nextStartSeconds.available);
	QVERIFY(hasBounds(next.phases[0], 1100.0, 1300.0));
	QCOMPARE(next.phases[0].figures.trains, 4);
	QCOMPARE(next.phases[0].figures.suspended, 0);
	QCOMPARE(next.phases[0].figures.cutShort, 1);
	QCOMPARE(next.transitionEndSeconds, 1700.0);
	QVERIFY(hasBounds(next.phases[1], 1300.0, 1700.0));
	QCOMPARE(next.recovery, TransitionRecovery::NotFound);
	QVERIFY(hasBounds(next.phases[3], 1700.0, 2000.0));

	// When the second switch starts at 1000, where the first ends, the first has an empty recovery and no R, and before of the
	// second is empty.
	scenario.timetableSwitches[0].startSeconds = 1000.0;
	analyses = analyseTransitions(scenario, compareAgainstBaseline(baselineRun({kF1, kS1, kR1, kR2, kR3, kR4}), scenario));
	QCOMPARE(analyses[0].recovery, TransitionRecovery::NotFound);
	QVERIFY(isValue(analyses[0].nextStartSeconds, 1000.0));
	QVERIFY(hasBounds(analyses[0].phases[3], 1000.0, 1000.0));
	QVERIFY(hasBounds(analyses[1].phases[0], 1000.0, 1000.0));
	QCOMPARE(analyses[1].phases[0].figures.trains, 0);
}

void TestTransitionPhases::needsBaselineForRecovery() {
	const std::vector<TransitionAnalysis> analyses = analyseTransitions(switchRun(), DelayBaselineComparison());
	QCOMPARE(analyses.size(), std::size_t(1));
	const TransitionAnalysis& analysis = analyses[0];
	QCOMPARE(analysis.recovery, TransitionRecovery::NoBaseline);
	QVERIFY(!analysis.recoveryEndSeconds.available);
	QCOMPARE(analysis.transitionEndSeconds, 520.0);
	QVERIFY(hasBounds(analysis.phases[3], 1000.0, 2000.0));
	QVERIFY(!analysis.phases[4].fromSeconds.available);
	for (const TransitionPhaseResult& phase : analysis.phases)
		QVERIFY(!phase.figures.meanAdditionalSeconds.available);
	QVERIFY(isValue(analysis.phases[1].figures.meanDelaySeconds, 20.0));
}

void TestTransitionPhases::hasNoPhasesWithoutSwitch() {
	DelayRunSnapshot plain = switchRun();
	plain.timetableSwitches.clear();
	QVERIFY(analyseTransitions(plain, DelayBaselineComparison()).empty());
	// The bins do not need a switch.
	QCOMPARE(delayOverTime(plain, DelayBaselineComparison()).size(), std::size_t(3));
}

void TestTransitionPhases::binsDelaysOverTime() {
	const DelayRunSnapshot scenario = switchRun();
	const std::vector<DelayOverTimeBin> bins = delayOverTime(scenario, compareAgainstBaseline(baselineRun(), scenario));
	QCOMPARE(bins.size(), std::size_t(3));
	QCOMPARE(bins[0].fromSeconds, 0.0);
	QCOMPARE(bins[0].toSeconds, 900.0);
	QCOMPARE(bins[1].fromSeconds, 900.0);
	QCOMPARE(bins[1].toSeconds, 1800.0);
	// The last bin ends with the run.
	QCOMPARE(bins[2].fromSeconds, 1800.0);
	QCOMPARE(bins[2].toSeconds, 2000.0);

	// Up to 900: F1 at B 20 s late and R1 at B 200 s late; F1, R1, S1, V1 and R2 have an event, all but S1 ran. Three journeys.
	QCOMPARE(bins[0].figures.trains, 5);
	QCOMPARE(bins[0].figures.trainsRun, 4);
	QCOMPARE(bins[0].figures.arrivals, 2);
	QVERIFY(isValue(bins[0].figures.meanDelaySeconds, 110.0));
	QVERIFY(isValue(bins[0].figures.meanAdditionalSeconds, 110.0));
	QCOMPARE(bins[0].figures.journeys, 3);
	QVERIFY(isValue(bins[0].rollingAtMostPercent, 50.0));
	// From 900 to 1800: V1 10 and 10, R1 250, R2 100 and 50, R3 0. The hour up to 1800 holds these and the two of the first bin,
	// 6 of 8 at most 180 s late.
	QCOMPARE(bins[1].figures.arrivals, 6);
	QVERIFY(isValue(bins[1].figures.meanDelaySeconds, 70.0));
	QVERIFY(isValue(bins[1].figures.maximumDelaySeconds, 250.0));
	QVERIFY(isValue(bins[1].rollingAtMostPercent, 75.0));
	// From 1800: R3 at C on time.
	QCOMPARE(bins[2].figures.arrivals, 1);
	QVERIFY(isValue(bins[2].figures.meanDelaySeconds, 0.0));
	QVERIFY(isValue(bins[2].rollingAtMostPercent, 700.0 / 9.0));

	// The rolling share covers four bins: in a run of 6000 s, the fifth bin no longer has the first, the sixth has only R3 at C
	// and the seventh no arrival.
	DelayRunSnapshot longer = scenario;
	longer.durationSeconds = 6000.0;
	const std::vector<DelayOverTimeBin> longerBins = delayOverTime(longer, DelayBaselineComparison());
	QCOMPARE(longerBins.size(), std::size_t(7));
	QCOMPARE(longerBins[6].toSeconds, 6000.0);
	QVERIFY(isValue(longerBins[3].rollingAtMostPercent, 700.0 / 9.0));
	QVERIFY(isValue(longerBins[4].rollingAtMostPercent, 600.0 / 7.0));
	QVERIFY(isValue(longerBins[5].rollingAtMostPercent, 100.0));
	QVERIFY(!longerBins[6].rollingAtMostPercent.available);
	QVERIFY(!longerBins[0].figures.meanAdditionalSeconds.available);
}

QTEST_APPLESS_MAIN(TestTransitionPhases)
#include "test_transitionphases.moc"
