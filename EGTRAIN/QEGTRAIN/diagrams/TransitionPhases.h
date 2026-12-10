#pragma once

#include "diagrams/DelayAnalysis.h"

#include <string>
#include <vector>

// The transient phases of a run with a timetable switch (docs/architecture/timetable-transitions.md, section 5), computed from the
// values of DelayRunSnapshot and of its comparison with a baseline run (compareAgainstBaseline). Times are in seconds of the run and
// shares in percent. A value that does not exist is an unavailable RunResultValue and never 0. The functions read no other state.
//
// Definitions:
//  - A switch from S to E has five phases of planned time: before, up to S; transition in, from S to T_in, when the last old-plan
//    train that the switch cut short ended its run (S when it cut none short); disruption, from T_in to E, empty when T_in is at or
//    after E; recovery, from the later of E and T_in to R; after, from R on.
//  - The phases of a switch end with the run, or where the next switch of the run starts when that is earlier, and S, T_in and E
//    are clamped to them. Before starts with the run, and for a later switch where after of the previous switch starts, at its R;
//    without that R, before is empty.
//  - A regular arrival is the planned arrival of a call of an occurrence of a service of no timetable variant that no switch of the
//    run suspended or cut short. R is the planned time of the first regular arrival from the start of recovery up to the end
//    of the phases from which every later regular arrival there that the baseline run reaches also runs in this run and is at most
//    kRecoveryThresholdSeconds later than in the baseline. An arrival that did not run is left out when the run ended before its time
//    in the baseline plus kRecoveryThresholdSeconds. Without a compatible baseline R is not computed; without such an arrival the
//    timetable did not recover before the phases ended. In both cases recovery lasts to the end of the phases and after is empty.
//  - An arrival event belongs to the phase or bin of its planned arrival and a departure event to that of its authored planned
//    departure (buildDelayEvents). An occurrence counts in every phase or bin in which it has an event; it ran there when one of
//    those events has a simulated time. A passenger journey belongs to the phase or bin of its planned departure. An event or a
//    journey whose planned time lies outside the run is in no phase and no bin.

/// The end of recovery needs every later regular arrival to be at most this much later than in the baseline: 180 s, a threshold of
/// defaultDelayThresholdsSeconds.
constexpr double kRecoveryThresholdSeconds = 180.0;
/// The length of a bin of delayOverTime: 15 minutes.
constexpr double kDelayBinSeconds = 900.0;
/// The rolling punctuality of a bin covers the arrivals of the bins in this length up to its end: one hour.
constexpr double kRollingPunctualitySeconds = 3600.0;

/// A phase of a run with a timetable switch.
enum class TransitionPhase {
	Before,		  ///< Up to the start of the switch, S
	TransitionIn, ///< From S to T_in
	Disruption,	  ///< From T_in to the end of the switch, E
	Recovery,	  ///< From the later of E and T_in to the end of recovery, R
	After		  ///< From R on
};

/// Whether the timetable recovered after a switch.
enum class TransitionRecovery {
	Found,	   ///< The end of recovery R exists.
	NotFound,  ///< No regular arrival qualifies: the timetable did not recover before the run ended or the next switch started.
	NoBaseline ///< There is no compatible baseline, so R is not computed.
};

/// The train and passenger figures of a phase or of a bin.
struct TransitionFigures {
	int trains = 0;	   ///< Occurrences with an event in the period
	int trainsRun = 0; ///< Of them, those with a simulated time at one of those events
	int suspended = 0; ///< Of them, those that the switch suspended; in a bin, any switch of the run
	int cutShort = 0;  ///< Of them, those whose run the switch ended at its S; in a bin, any switch of the run
	/// Of them, those that a rolling stock connection or a short turn formed (TrainRunResult::formedFromTrainId).
	int formed = 0;
	/// Arrival events in the period with a delay (TimetableValueStatus::Available). The four values below are over them and
	/// unavailable without one.
	int arrivals = 0;
	RunResultValue meanDelaySeconds;	///< Mean arrival delay against the plan
	RunResultValue maximumDelaySeconds; ///< Largest arrival delay against the plan
	/// For each threshold of defaultDelayThresholdsSeconds, the share of the arrivals that are at most that late.
	std::vector<RunResultValue> atMostPercent = {};
	/// The mean additional arrival delay against the baseline over the calls in the period that have one (BaselineCall::arrival).
	/// Only occurrences of regular services that ran in both runs have one. Unavailable without a compatible baseline.
	RunResultValue meanAdditionalSeconds;
	int journeys = 0;		   ///< Passenger journeys whose planned departure lies in the period
	int completedJourneys = 0; ///< Of them, those that reached their destination
	int noRouteJourneys = 0;   ///< Of them, those that found no route and left the network
	int replannedJourneys = 0; ///< Of them, those planned again after their first plan
	/// Mean arrival delay of the completed journeys against the arrival of their first plan; unavailable without one.
	RunResultValue meanJourneyDelaySeconds;
	/// Sum of the positive arrival delays of the completed journeys, divided by 3600.
	double passengerHoursLost = 0.0;
};

/// One phase of a switch with its figures.
struct TransitionPhaseResult {
	TransitionPhase phase = TransitionPhase::Before; ///< Which phase
	/// The start of the phase in planned time; unavailable for after when R is not available.
	RunResultValue fromSeconds;
	/// The end of the phase in planned time: the end of the phases of the switch for after, and for recovery when R is not
	/// available; unavailable for after when R is not available.
	RunResultValue toSeconds;
	TransitionFigures figures; ///< Over the events and journeys of the phase
};

/// The phases of one timetable switch of a run.
struct TransitionAnalysis {
	std::string switchId;										  ///< TimetableSwitchResult::id
	std::string timetable;										  ///< TimetableSwitchResult::timetable
	double startSeconds = 0.0;									  ///< S, as the switch gives it, also after the end of the run
	double transitionEndSeconds = 0.0;							  ///< T_in, at or after S
	double endSeconds = 0.0;									  ///< E, as the switch gives it, also after the end of the run
	TransitionRecovery recovery = TransitionRecovery::NoBaseline; ///< Whether R was found
	RunResultValue recoveryEndSeconds;							  ///< R; available with TransitionRecovery::Found only
	/// S of the next switch of the run, where the phases of this one end; unavailable for the last switch and for a next switch
	/// that starts at or after the end of the run.
	RunResultValue nextStartSeconds;
	/// The five phases in the order of TransitionPhase.
	std::vector<TransitionPhaseResult> phases = {};
};

/// One bin of kDelayBinSeconds of planned time.
struct DelayOverTimeBin {
	double fromSeconds = 0.0;  ///< Start of the bin
	double toSeconds = 0.0;	   ///< End of the bin; the last bin ends with the run
	TransitionFigures figures; ///< Over the events and journeys of the bin
	/// The share of the arrivals with a delay in the bins of the kRollingPunctualitySeconds up to the end of this one that are at
	/// most kRecoveryThresholdSeconds late; unavailable without such an arrival.
	RunResultValue rollingAtMostPercent;
};

/// The phases of each timetable switch of `scenario` (DelayRunSnapshot::timetableSwitches), in the order of their start; empty for a
/// run without a switch. `comparison` is the comparison of `scenario` with the baseline; when it is not compatible, R and the
/// additional delays are not available.
std::vector<TransitionAnalysis> analyseTransitions(const DelayRunSnapshot& scenario, const DelayBaselineComparison& comparison);

/// The bins of kDelayBinSeconds from the start of `scenario` to its end, with `comparison` as for analyseTransitions.
std::vector<DelayOverTimeBin> delayOverTime(const DelayRunSnapshot& scenario, const DelayBaselineComparison& comparison);
