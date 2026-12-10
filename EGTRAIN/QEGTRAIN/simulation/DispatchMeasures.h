#ifndef DISPATCHMEASURES_H
#define DISPATCHMEASURES_H

#include "scene/SceneModel.h"

#include <list>
#include <mutex>
#include <string>
#include <vector>

class Route;
class StationPlatform;
struct SimulationRun;
class Train;

/// Where a dispatching measure comes from.
enum class MeasureSource {
	Scenario, ///< The measures of the scenario of the run.
	ByHand,	  ///< A dispatcher took it during the run.
	/// A dispatching strategy of the run took it, such as a hold for a transfer connection (holdConnections).
	Automatic,
	DwellControl, ///< Automatic dwell control shortened or extended a dwell.
	/// A timetable switch of the scenario (applyTimetableSwitches) cancelled a suspended occurrence or ended an old-plan train;
	/// DispatchMeasure::id is the id of the switch.
	TimetableSwitch,
};

/// A dispatching measure as the run applies it. The operations builder makes one of each measure of the scenario; a dispatcher, or
/// a dispatching strategy, makes one during the run and passes it to applyMeasure.
struct DispatchMeasure {
	std::string id;								   ///< The id of the measure; for a connection hold, the id of its transfer connection.
	MeasureType type = MeasureType::CancelService; ///< What the measure does.
	std::string serviceId;						   ///< The scene service that it cancels.
	int occurrence = 0;							   ///< The 1-based occurrence of the service that it cancels; 0 for every occurrence.
	/// The station, by its name in the run (Node::stationName), from which the service is cancelled; empty to cancel it completely.
	/// For a connection hold, the station where the train waits.
	std::string fromStation;
	/// A connection hold: the train (Train::trainDescription) whose transferring passengers the train waits for.
	std::string feederTrain;
	/// A connection hold: the longest that the train waits, in seconds from the step at which the measure takes effect.
	int holdSeconds = 0;
	/// Places in PassengerFlow of the passengers for whom the train waits.
	std::vector<int> transferringPassengers;
	double timeSeconds = 0.0;						///< When the measure takes effect, in seconds from the start of the run.
	MeasureSource source = MeasureSource::Scenario; ///< Where the measure comes from.
	/// A short turn: the service and occurrence of the train that the train of serviceId and occurrence continues as at fromStation.
	std::string returnServiceId = {};
	int returnOccurrence = 1; ///< A short turn: the 1-based occurrence of returnServiceId.
	/// A short turn: the least seconds from the arrival at fromStation to the departure of the return, or -1 for the default
	/// turnaround of the case (InitialParameters::defaultTurnaroundSeconds).
	int turnaroundSeconds = -1;
};

/// What a measure did to one train.
enum class MeasureOutcome {
	NotEntered,			///< The train had not entered the network and does not enter it.
	EndsAtStop,			///< The train ends its run at the station of the measure.
	EndsAtNextStop,		///< A complete cancellation of a train that runs: it ends its run at its next stop.
	StationBehind,		///< The station of the measure was behind the train, so it ends its run at its next stop.
	CannotEndThere,		///< The train calls at the station of the measure but cannot end its run there, so it ends at its next stop.
	NoStopLeft,			///< The train has no stop left where it could end its run, so it runs on to the end of its route.
	AlreadyLeft,		///< The train had already left the network.
	AlreadyEndsEarlier, ///< An earlier measure already ends the run of the train at or before this station.
	Held,				///< A connection hold keeps the train at the station.
	NotStanding,		///< The train did not stand at the station of a connection hold, so nothing held it.
	DwellShortened,		///< Automatic dwell control shortened the dwell of a late train at a stop.
	DwellExtended,		///< Automatic dwell control extended the dwell of a train to widen its headway.
	ShortTurned,		///< A short turn ends the run of the train at the station, where it continues as the return train.
	ShortTurnRefused,	///< A short turn could not be done, so the train runs on as before (MeasureEffect::refusal).
};

/// The effect of a measure on one train.
struct MeasureEffect {
	std::string trainDescription;						  ///< The train (Train::trainDescription).
	MeasureOutcome outcome = MeasureOutcome::AlreadyLeft; ///< What the measure did to it.
	/// The station (Node::stationName) where the train ends its run; empty when it does not enter or nothing changed. For a
	/// connection hold, the station where the train waits, for dwell control the station where it acted, and for a short turn the
	/// station where it turns or would have turned.
	std::string endStation;
	/// A short turn: the train that the train continues as (Train::trainDescription of DispatchMeasure::returnServiceId and
	/// returnOccurrence). Empty for other measures.
	std::string returnTrain = {};
	/// A refused short turn: the code of the reason, such as "scene.measure.short_turn.return_entered". Empty otherwise.
	std::string refusal = {};
	/// A connection hold: the seconds for which it kept the train, from the step at which it took effect to the step at which the
	/// train could leave; -1 while it holds.
	int heldSeconds = -1;
	/// A connection hold: the transferring passengers of the feeder train who boarded the train at the station while it waited.
	int boardedPassengers = 0;
	/// Dwell time change in seconds: negative when shortened (won), positive when extended (added), 0 for other measures.
	double dwellDeltaSeconds = 0.0;
};

/// A measure that the run applied.
struct AppliedMeasure {
	DispatchMeasure measure;			///< The measure.
	int step = 0;						///< The step in which it took effect.
	std::vector<MeasureEffect> effects; ///< What it did to each train of the service, in the order of the trains of the run.
};

/// Applies measure in step t of run, before the trains move, and records it in SimulationRun::appliedMeasures with its effect on
/// every train that it names. Every measure goes through here, whatever its source.
///
/// A cancellation ends the run of each train of the service (of the occurrence, when it names one) at a stop (Train::runEndStop):
/// the train runs there as timetabled, dwells and leaves the network, and it does not call at the later stops. A train that has
/// not entered the network does not enter when the service is cancelled completely or from its first stop. A complete
/// cancellation of a train that runs ends it at its next stop, the one where it stands included; so does a cancellation from a
/// station that is behind the train. A train that already ends its run earlier keeps that end. A connection hold keeps the train of
/// the service and occurrence at the station where it stands (Train::connectionHold) until holdConnections releases it; a train
/// that does not stand at that station is not held.
///
/// A short turn names one occurrence and its return train, another train of the run that has not entered. It ends the run of the
/// train at its call at fromStation that shortTurnStop gives, as a cancellation from there does, and appends a pending rolling
/// stock handover (RollingStockHandover)
/// there to the return train, which starts at its call there (Train::startAtStop) and does not call at its stops before it. The
/// return train enters only through the handover and leaves no earlier than the turnaround after the arrival. A pending handover
/// that formed the return train, or in which the train continued, is dissolved first. A short turn is refused, and changes
/// nothing, when shortTurnLayoutRefusal refuses it, when the train has passed the station or ends its run before it
/// ("scene.measure.short_turn.passed"), when the return train has entered or does not run ("scene.measure.short_turn.return_entered"),
/// or when the return train forms the train through pending handovers ("scene.measure.short_turn.cycle"). The record that it
/// returns is valid until the next measure is applied.
const AppliedMeasure& applyMeasure(SimulationRun& run, const DispatchMeasure& measure, int t);

/// The call of train at station where a short turn ends its run: the first that it has not left, after the stop where it starts
/// (Train::runStartStop); -1 when there is none.
int shortTurnStop(const Train& train, const std::string& station);

/// Why the train cannot turn at its stop `stop` and continue as returning from the first call of returning at the same station
/// (from Train::runStartStop on), as a short turn (applyMeasure): the code of the reason, or empty when it can. Only the timetables
/// of the two trains, the platforms and the routes of the run count, which a run does not change, so a run can be checked before it
/// starts, also before its trains and platforms are in the run. The codes are, in the order in which they are checked:
/// - "scene.measure.short_turn.self": the two are the same train;
/// - "scene.measure.short_turn.composition": the two trains have different compositions;
/// - "scene.measure.short_turn.station": train cannot end its run at the stop: it is its first, or one where it does not halt;
/// - "scene.measure.short_turn.return_station": returning does not leave from the station: it has no call there,
///   or it is its last or has no planned departure;
/// - "scene.measure.short_turn.return_start": returning is a standby train that does not start at the station;
/// - "scene.measure.short_turn.platform": returning calls at another platform there, or the platform is shorter than the train;
/// - "scene.measure.short_turn.turn": no route turns there: the route of returning runs in the same direction as that of train,
///   or the station is at the start of the route of returning or not on it.
std::string shortTurnLayoutRefusal(const std::vector<Route>& routes, const std::list<StationPlatform>& platforms, const Train& train, int stop,
	const Train& returning);

/// The reason of a short turn refused with this code (shortTurnLayoutRefusal, applyMeasure) in words, such as "the return train has
/// entered or does not run"; empty for another code.
std::string shortTurnRefusalText(const std::string& code);

/// A transfer connection of the scene for one pair of trains of the run: the connecting train waits at the station for the feeder
/// (holdConnections).
struct RunTransferConnection {
	std::string id;			///< The id of the transfer connection in the scene.
	int feeder = -1;		///< The index in SimulationRun::trains of the feeder.
	int connecting = -1;	///< The index in SimulationRun::trains of the train that waits.
	std::string station;	///< The station, by its name in the run (Node::stationName).
	int maxWaitSeconds = 0; ///< The longest wait, in seconds from the first step at which the connecting train could leave.
};

/// A transition rule of a timetable switch as the run applies it (SceneTimetableTransition), with its trains as indices in
/// SimulationRun::trains.
struct RunTimetableTransition {
	int train = -1; ///< The old-plan train whose run the rule ends.
	/// The station (Node::stationName) where the train ends its run; empty for its next stop, the one where it stands included.
	std::string station = {};
	/// The variant train that the train continues as at the station through a short turn, or -1 when it only ends its run there.
	int continueAs = -1;
};

/// A timetable switch of the scenario as the run applies it (applyTimetableSwitches). The operations builder makes one of each switch
/// of the scenario, with its trains as indices in SimulationRun::trains in the order of the trains.
struct RunTimetableSwitch {
	std::string id;			   ///< The id of the switch in the scene.
	std::string timetable;	   ///< The id of the timetable variant that the run switches to.
	double startSeconds = 0.0; ///< The start of the window, S, in seconds from the start of the run.
	double endSeconds = 0.0;   ///< The end of the window, E.
	/// The suspended occurrences: the trains of the regular services that the variant replaces whose first planned departure lies in
	/// the window. They are built so that they keep their rows in the results, and cancelled before they enter.
	std::vector<int> suspendedTrains = {};
	/// The old-plan trains: those of the regular services that the variant replaces whose first planned departure is before S.
	std::vector<int> oldPlanTrains = {};
	/// The trains of the services of the variant that the switch builds. Each ends its run at its last stop (Train::runEndStop).
	std::vector<int> variantTrains = {};
	/// The announcement A, at or before S (SceneTimetableSwitch::announceSeconds): from it passengers see the variant trains
	/// (PassengerJourneys), and the run cancels the suspended occurrences that have not entered.
	double announceSeconds = 0.0;
	/// The transition rules of the switch, each for an old-plan train, in the order of the scene.
	std::vector<RunTimetableTransition> transitions = {};
	/// The suspended occurrences that the run has not cancelled yet.
	std::vector<int> pendingSuspended = {};
	/// True once applyTimetableSwitches has applied the transition at S to the old-plan trains.
	bool transitionApplied = false;
};

/// Applies the timetable switches of the run (SimulationRun::timetableSwitches) at step t. Each change ends the run of a train as a
/// cancellation does and is recorded in SimulationRun::appliedMeasures with MeasureSource::TimetableSwitch. A suspended occurrence is
/// cancelled completely in the first step at or after the announcement A (RunTimetableSwitch::announceSeconds), or in the step in
/// which it is due to enter when that comes first, so it does not enter. Once, in the first step at or after S, the transition rules (RunTimetableSwitch::transitions) apply first: each ends
/// the run of its train as a cancellation from its station does (endTrainRun), and one with a variant train ends it there through a
/// short turn (applyMeasure), so that the train continues as the variant train after the turnaround of the case. A short turn that
/// is refused leaves the cancellation from the station. Then an old-plan train without a rule that has not left the network, and whose
/// remaining route crosses a section that a track closure of the scenario closes in that step, ends its run at the last stop before
/// the first such section where it can end its run. A run that ends at the end of the route also counts a closed section into which
/// another route leads on from the last section of the route in the same direction, since the closure stops the train there.
/// Without such a stop the train runs on, as the other old-plan trains, which finish their service. The run calls it at the start of
/// every step, after applyDueMeasures. A run without timetable switches does nothing here.
void applyTimetableSwitches(SimulationRun& run, int t);

/// After boarding at step t, holds each train that is due to leave a stop (it stands there, its dwell is over, its planned
/// departure has come and the stop is not its last) for its transfer connections at that station (SimulationRun::transferConnections).
/// A connection needs the hold while the passengers of its feeder are not ready to board: until the feeder has stood at the station
/// for the walk from its platform to that of the train (passenger_routing::walkingSeconds, at least one step), or, before it
/// arrives, until its predicted arrival there plus that walk. It needs no hold when that time falls at or after the end of its wait,
/// the max wait after the first step at which the train could leave, or when the feeder is not predicted at the station: a measure
/// ends its run before the station, it does not run or it has no planned arrival there. Of the connections that need the hold, the
/// train holds for the one whose passengers are ready last, the first of them on a tie. A held train keeps its hold while that
/// connection needs it or, in a run with passengers, while a transferring passenger that the hold names still walks to the train
/// and reaches it before the hold ends; it is released at the end of the wait at the latest, and then holds for another connection
/// of the departure that needs it. A run without transfer connections does nothing here.
void holdConnections(SimulationRun& run, int t);

/// The longest wait of the transfer connection of the run in which the train with index `connecting` in SimulationRun::trains waits
/// at station (by its name in the run) for the train with index `feeder`, or -1 when no transfer connection pairs them there.
int transferConnectionMaxWait(const SimulationRun& run, int feeder, int connecting, const std::string& station);

/// The latest time of day at which the passenger at `passenger` in SimulationRun::passengerFlow can reach the platform of the
/// train at its stop `stop` and still board it because the train holds a connection there for that passenger
/// (DispatchMeasure::transferringPassengers): the last step of the hold. Below 0 when the train holds no connection there for the
/// passenger.
double connectionHoldBoardingDeadline(const SimulationRun& run, const Train& train, int stop, int passenger);

/// The connections that the holds of a run kept and the transferring passengers who made them: the measures whose effect was
/// MeasureOutcome::Held, and the sum of their MeasureEffect::boardedPassengers. A train that is held again at the station where its
/// last hold was, for the same or another transfer connection, counts as one connection held.
struct ConnectionHoldCount {
	int held = 0;		///< The departures held, each counted once.
	int passengers = 0; ///< The transferring passengers who boarded a held train.
};

/// Counts the connection holds of the applied measures of a run.
ConnectionHoldCount countConnectionHolds(const std::vector<AppliedMeasure>& applied);

/// The text that the status and the train shown on the canvas give a train that the record holds, such as
/// "Holding for Q1-1 (5 transferring passengers)", or "Holding for Q1-1" when the hold names no transferring passenger.
std::string connectionHoldText(const AppliedMeasure& applied);

/// Applies the measures of SimulationRun::measures that take effect at step t and have not been applied: those whose time is t
/// seconds or less, in the order of their times. The run calls it at the start of every step.
void applyDueMeasures(SimulationRun& run, int t);

/// Ends the run of the train at a stop, as a cancellation from fromStation does (applyMeasure), and says what it did: at its first
/// call at fromStation from the stop that it has not left on, or, when fromStation is empty or behind the train, at its next stop,
/// the one where it stands included. A train that has not entered does not enter when it would end its run at its first stop.
MeasureEffect endTrainRun(Train& train, const std::string& fromStation);

/// Applies the breakdowns of SimulationRun::incidents that end the run of a train at a station (SimulationIncident::endsRun) to the
/// trains that they target and that are in the network while they are active: in their first step to the trains that run then,
/// and later to a train in the step after it enters. Each ends the run of such a train once, as endTrainRun does, from the station
/// of the breakdown or at the next stop, and keeps it there until the end of the breakdown, or to the end of the run without one
/// (Train::runEndStandUntil). A train that enters after the breakdown has ended, or has left before it begins, runs as it would
/// without it. The run calls it at the start of every step, after applyDueMeasures.
void applyBreakdownRunEnds(SimulationRun& run, int t);

/// Records an automatic dwell control action in SimulationRun::appliedMeasures for train at stop in step t.
/// deltaSeconds is negative when the dwell was shortened (won) and positive when it was extended (added).
const AppliedMeasure& recordDwellControlMeasure(SimulationRun& run, const Train& train, int stop, int t, double deltaSeconds);

/// The effect as the results show it, after the name of the train, such as "ends at its next stop, B".
std::string measureEffectText(const MeasureEffect& effect);

/// True when the effect changed the run of the train: it does not enter or ends at another stop than before. A train that had left,
/// already ended earlier, had no stop left to end at or whose short turn was refused runs as it would have without the measure.
bool measureChangedTrain(const MeasureEffect& effect);

/// The line of the results about an applied measure: the clock time at which it took effect, with second 0 of the run at
/// startOffsetSeconds after midnight, its id, where it came from and its effect on each train, such as
/// "08:10:00 cancel-q1 (scenario): Q1-1 ends at B", for a short turn "08:10:00 turn-q1 (by hand): Q1-1 ends at B and continues as
/// Q2-1", or for a connection hold of transfer connection q1-q3
/// "08:16:01 q1-q3 (automatic): Q3-1 holds the connection from Q1-1 (1 transferring passenger): waited at B for 84 s, 1 boarded",
/// without the transferring passengers in brackets when the hold names none.
std::string appliedMeasureText(const AppliedMeasure& applied, long long startOffsetSeconds);

/// Measures that a dispatcher takes by hand while a run goes on, which the thread of the run applies at the top of its next step
/// (applyQueuedMeasures). The queue takes measures only while it is open: the run opens it before its first step and closes it
/// when it takes the measures of its last step, so a measure is either applied or refused. Every function may be called from any
/// thread.
class MeasureQueue {
public:
	/// Empties the queue and opens it.
	void open();
	/// Queues the measure for the top of the next step of the run. False, and nothing is queued, while the queue is closed.
	bool submit(DispatchMeasure measure);
	/// Takes the queued measures, in the order in which they were submitted, and leaves the queue empty. With close, the queue
	/// refuses the measures that follow.
	std::vector<DispatchMeasure> take(bool close = false);

private:
	std::mutex mutex_;						///< Guards measures_ and open_.
	std::vector<DispatchMeasure> measures_; ///< The measures that wait for the next step, in the order of their submits.
	bool open_ = false;						///< The queue takes measures.
};

/// Applies the measures of the queue in step t, in the order of their submits, as measures by hand that take effect at t
/// (MeasureSource::ByHand, timeSeconds t). The run calls it at the top of every step, before the step moves anything, with
/// lastStep at its last step, which closes the queue.
void applyQueuedMeasures(SimulationRun& run, MeasureQueue& queue, int t, bool lastStep = false);

/// A stop of a train: the station by its name in the run and its position along the route of the train.
struct RunStop {
	std::string station;	  ///< The name of the station (Node::stationName).
	double routeMetres = 0.0; ///< The position of the stop along the route, in metres.
};

/// The stops of the train in the order of its timetable. Read them before the run starts: a run fills in the position of the
/// first and the last stop when it starts, which this function does in the same way, from the station of that name.
std::vector<RunStop> runStops(const SimulationRun& run, const Train& train);

/// The stops that are not behind a head at headMetres along the route, by their names, in the order of the timetable; every stop
/// while the train has not entered (a negative head). They are the stations from which a dispatcher can still cancel the train.
std::vector<std::string> stopsAhead(const std::vector<RunStop>& stops, double headMetres);

/// The measures that the run applied by hand, as measures of a scenario of the scene, so that a run of that scenario repeats them:
/// each takes effect at the step at which it was applied, names the station by its id in the scene and gets an id that the scene
/// does not use yet. The measures of the scenario of the run are left out.
std::vector<SceneMeasure> byHandSceneMeasures(const SceneModel& model, const std::vector<AppliedMeasure>& applied);

#endif // DISPATCHMEASURES_H
