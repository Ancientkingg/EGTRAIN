#ifndef PASSENGERJOURNEYS_H
#define PASSENGERJOURNEYS_H

#include "simulation/PassengerFlow.h"
#include "simulation/PassengerHistory.h"
#include "simulation/PassengerRouting.h"
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

struct RouteSpeedRestriction;
struct SimulationRun;
class Train;

/// How far a train has come in its stops: the index of the first stop that it has not left. A train that stands at a stop is
/// at that stop; a train that has left the last stop, or that left its route, is at the number of its stops. A stop that the
/// train passed without standing at it is left behind, and so are the stops before the one where it starts (Train::runStartStop).
/// `from` is the value the earlier call returned, or 0.
int advanceFirstStop(const Train& train, int from);

/// True when the train halts at the stop, so that passengers can board and leave there. A train halts at the end of a stop arc
/// only; a train that enters exactly at the stop (at the start of its route) never does. Of the trains built standing just before
/// their first stop (kStopHoldbackM), only one that a rolling stock connection or a short turn forms (Train::formedIn) halts there. A
/// train does not halt at the stops before the one where it starts (Train::runStartStop).
bool haltsAtStop(const Train& train, int stop);

/// Seconds that the train needs under a speed limit of limitMs (m/s) from the first of positions, route positions in metres in
/// ascending order, to each of them; 0 for the first. Each arc of the route runs at the lower of its track speed limit for the train
/// (Train::trackSpeedLimit), the maximum speed of the train and the limit, and a stretch that no arc covers at the limit
/// (passenger_routing::limitedStretchSeconds). Each of restrictions, speed restrictions of the route of the train, lowers the limit
/// from where the head reaches its section to where the tail leaves it. One pass over the arcs of the route gives every time.
std::vector<double> limitedRunningSeconds(const SimulationRun& run, const Train& train, const std::vector<double>& positions, double limitMs,
	const std::vector<const RouteSpeedRestriction*>& restrictions = {});

/// What the routing knows about the train at `elapsed` seconds from the start of the run, with firstStop from advanceFirstStop
/// (passenger_routing::TrainProgress, with times on the clock of the day: SimulationRun::settings.startingSimulationTime plus the
/// seconds of the run).
///
/// The delay is the departure delay (Train::StationDepartures) at the latest stop the train reached once it left that stop, else
/// the arrival delay there, and never negative: a train that arrived late can make up the time while it stands. Before the train arrived anywhere
/// it is the lateness of its entry (the step of entering minus Train::departure_time) when it has entered, and 0 when it has not.
/// A train that still stands at its stop after the planned departure plus that delay is at least as late as the time it has stood
/// there, so that a passenger who comes to the platform now can still board it. A train that does not stand at a stop
/// (Train::StoppedForServiceStop, also while it is held at the start of its dwell with its head short of the platform) is at least
/// as late as the time since it was due at its next stop (TrainProgress::nextStop: the first stop on its route at or ahead of where
/// its head was at the step before, and after firstStop and after the last stop where the train stood): due at the planned arrival
/// there, or at the planned departure of a stop without a planned arrival, and at the next stop that has one of them when that stop
/// has neither. So a train that is held between two stops, or that cannot enter its route, gets later while it waits.
///
/// A speed cap of a breakdown that applies to the train now (Active_Train_Breakdown) limits it until the end of the incident. The
/// caps that apply now (Active_Train_Breakdowns) give the limit over time: between two of their ends the lowest of those that still
/// apply, as the simulator takes the lowest cap at every step. A cap that starts later is not foreseen. The running times under a
/// limit (limitedRunningSeconds) are the one to the stop ahead
/// from where the head of the train was at the step before (passengers who enter the network plan before the trains move), or
/// from where it enters when it has not run a step yet, under the cap that applies when it sets off, and those between two later
/// stops on the route of the train that follow each other, as far as the stops come in order along the route.
///
/// A speed restriction on the route of the train (Route::speedRestrictions) that has not ended and that the tail of the train has
/// not left gives a passenger_routing::RestrictionPassage for each of those runs, up to the last stop that the train serves, on
/// which the head reaches the restricted stretch before the tail leaves it: when that happens from the start of the run, and the
/// seconds the restriction adds to it, under the cap that applies now. The prediction counts a passage only when the train passes
/// the stretch while the restriction is in effect (passenger_routing::predictTrainState).
passenger_routing::TrainProgress liveTrainProgress(const SimulationRun& run, const Train& train, int firstStop, int elapsed);

/// The times on which passengers plan the train at `elapsed`: passenger_routing::predictTrainState of timetable, the timetable of the
/// train in the router, and liveTrainProgress, with SimulationRun::settings.passengerLateThresholdSeconds. The state also says whether
/// the train is late or slowed.
passenger_routing::TrainState liveTrainState(const SimulationRun& run, const Train& train, const passenger_routing::TrainTimetable& timetable,
	int firstStop, int elapsed);

/// What passengers see of the prediction of a train with this timetable (PassengerJourneys::trainsWithNewPrediction compares it from
/// step to step): empty while the train is neither late nor slowed, so that passengers plan it on its planned times. Otherwise it
/// holds whether the train is late, whether it is slowed, the lateness (predicted minus planned time) at the first arrival or
/// departure from TrainState::firstStop on that has both times, in whole minutes rounded down, and for each arrival and departure
/// from TrainState::firstStop on how much later than that first one it is predicted, in whole minutes rounded down (a millisecond
/// less counts as equal), with -1 where it has no planned or no predicted time. While a train is held, at a stop or between two,
/// with or without a speed limit, all its times move by the same second at each step: the first lateness then changes once a
/// minute and the others stay the same, whatever the seconds of the planned times and of the running times under the limit. A
/// change in how the lateness grows along the stops changes it at once. A lateness beyond the range of an int is held to that range,
/// and one that is not a number counts as the largest int.
std::vector<int> predictionSignature(const passenger_routing::TrainTimetable& timetable, const passenger_routing::TrainState& state);

/// The journeys of the passengers that the timetable of the run plans: journeys without legs, and journeys whose legs can no
/// longer be followed. It keeps the router of the run and what the planning needs of the trains, next to the PassengerFlow
/// state in SimulationRun, and is emptied with it.
///
/// A plan is the earliest arrival at the destination from the station where the passenger is now, with at most
/// SimulationRun::settings.passengerMaxTransfers transfers in the whole journey (below), on the times of the trains that liveTrainState gives: the planned times
/// of a train that is at most SimulationRun::settings.passengerLateThresholdSeconds late and has no speed limit, and the predicted
/// times of any other. When the cost weights of the settings (passengerInVehicleWeight, passengerWaitingWeight,
/// passengerWalkingWeight, passengerTransferPenaltySeconds and passengerCrowdingWeight) are not the defaults, a plan is the one of
/// least generalised cost instead (passenger_routing::CostWeights), and every rule below that compares arrivals compares that
/// cost from where the passenger plans from (planValue). A train is crowded when its passengers on board are above
/// SimulationRun::settings.passengerOnboardCrowdingThreshold of its capacity when the states of the trains are brought up to date,
/// once in each phase (below). Its rides become the trips of the journey, named <journey>.live<n>, with the
/// stations and platforms exactly as the stops of the train name them, so that boarding and alighting treat them like trips from
/// the scene. A passenger plans again from the station where it is when it misses its train (the train left, or cannot call
/// there any more), after a boarding refusal, when the train ends its service before the stop where the passenger leaves it, when a
/// dispatching measure ends the run of the train it waits for before the stop where it would leave the train (the plans of the router
/// then end there too, passenger_routing::TrainState::servedStops), and when the train it waits for, or rides, runs late (below).
/// A missed train after the passenger has ridden a train of the journey is a missed connection (Journey::MissedConnections), unless
/// a measure or a breakdown cut the call of the train.
///
/// A passenger who has a plan boards another train that stands at the platform where the passenger waits and reaches the
/// destination without a change no later than the plan does (on the times that liveTrainState gives for both trains, and
/// when it has room), or with cost weights at no more cost than the plan; the plan becomes that train. A standing train wins a
/// tie with the plan, and of standing trains that tie the one that arrives first wins. It is looked at when the passenger comes to wait there (the start of a journey
/// with legs, or a transfer) for the trains that stand then, and when a train arrives for the passengers who wait there. The
/// train that the passenger has just left is not another train. With cost weights, a passenger whose plan can no longer be
/// followed (planFails) plans again at those moments instead, and that search sees the trains that stand there. The history
/// records that new plan as replanned for a missed train (PassengerEventReason::MissedTrain), since the plan can no longer make
/// one of its connections in time; it is not a missed train of the history and does not count in Journey::MissedConnections.
///
/// A passenger who waits for a train that is late or slowed (passenger_routing::TrainState::late and slowed) plans again from where
/// it is each time the prediction of that train changes (predictionSignature): when the train becomes late or slowed, and then
/// whenever its predicted lateness ahead moves to another whole minute, as a departure board shows a delay. A
/// passenger who comes to wait for such a train (the start of a journey with legs, or a transfer) plans again then. The passenger
/// takes the new plan only when it reaches the destination more than kSwitchMarginSeconds before the plan the passenger has, on the
/// same times and boarding and leaving the trains as a search would (tripsPlan); a plan with a train that can no longer be
/// boarded in time does not reach it, and a plan whose times are not known is kept. Otherwise the passenger keeps waiting. A
/// passenger who waits for a train that is at most the late threshold late and not slowed is not planned again, because the plans
/// use the planned times of that train. The passengers whose train changed in a step plan in the order of the passenger list.
///
/// A passenger on board of a train that is late or slowed looks for an earlier plan at each stop where the train stands and that
/// is not its last (nor the stop where a dispatching measure ends its run): once when the train comes to a stand there, and again whenever its prediction changes while it stands there,
/// also while a breakdown or a signal holds it. The plan the passenger has is to stay on board to where the trip leaves the train
/// and then follow the rest of the plan (tripsPlan), which a train that a measure ends before that stop does not make; the new plan starts on the platform of the train now and counts the train
/// as ridden. The rule is that of a waiting passenger: the passenger takes the new plan only when it reaches the destination more
/// than kSwitchMarginSeconds earlier, and then alights at this call, counted with the passengers who alight there, and waits for
/// the new plan (switchOnBoard). A new plan that rides the same train on from here is not taken: the passenger stays on board
/// and looks again at the next stop. Nor is one whose first train has no room for the passenger: its passengers on board and
/// those who wait for it at the platform where the plan boards it fill its capacity. A passenger who boarded at this stop does
/// not look here, since the rule for waiting passengers covered the stop. A passenger whose trip ends at this stop alights as
/// usual, and nobody looks between stops.
/// A train that ends its run sets everyone down whatever the prediction.
///
/// A passenger whose journey has no route from the station where it is waits there with no train (Journey::NoServiceSince), on
/// the platform of the next call of a train that goes on to the destination (noServicePlatform), and counts there like any
/// waiting passenger. It plans again from that platform whenever the network changes: in a step in which the prediction of a
/// train changes (trainsWithNewPrediction, including a train that is again on time enough to plan on its timetable), an incident
/// begins or ends or a dispatching measure ends the run of a train early, all of them in the order of the passenger list, and
/// when a train arrives at a platform of their station, those of that station; never more than once in a step. A route found then is followed
/// as a journey planned again. Once the journey has waited SimulationRun::settings.passengerNoRouteWaitSeconds in all with no
/// train, the journey ends with JourneyOutcome::NoRoute and the passenger leaves the network at the station; with a setting of 0
/// it does so at once.
///
/// The transfers count over the whole journey: a plan from where the passenger is now counts the trains the journey has ridden, so
/// that the journey has at most passengerMaxTransfers + 1 trains. A passenger who has used them up, such as one set down by a train
/// that ended its service early, may still take one train. A passenger whose new plan boards the same train at the same platform as
/// before keeps the place in the line of that train (Trip::Actual_Departure_Time); a passenger who leaves the line counts the time
/// waited in it and goes to the back of the next one.
///
/// The searches of one phase of a step are shared: passengers who plan from one station at one time use one search. The
/// planning and the settling of the trains each start a phase, because the trains move between them.
///
/// Each change of a passenger is recorded in SimulationRun::passengerHistory where it happens, with one call: entering, a plan and
/// why it was made, coming to wait, a refusal, a missed train (missedTrain, the same helper that counts Journey::MissedConnections),
/// leaving a train early and arriving or giving up. PassengerFlow records boarding, changing trains and arriving by train.
class PassengerJourneys {
public:
	/// Seconds by which a new plan has to reach the destination before the plan of a passenger who waits for a late or slowed train
	/// for the passenger to take it, so that passengers do not switch back and forth on small changes of a prediction.
	static constexpr double kSwitchMarginSeconds = 60.0;

	/// Empties everything, including the router.
	void clear();

	/// The trains whose prediction (predictionSignature) changed since the last call and that are late or slowed now, in the order
	/// of the trains of the run: the passengers who wait for them, or ride them, have something new to plan on. Brings the states
	/// of the trains up to date for `t`. settleTrains calls it once a step, so a second caller in the same step gets nothing new.
	/// Sets predictionsMoved_ when the prediction of any train changed, also to that of a train that is neither late nor slowed.
	std::vector<int> trainsWithNewPrediction(const SimulationRun& run, int t);

	/// Starts a phase: the next plan sees the trains as they are now.
	void beginPhase();

	/// The journey of the passenger has just started at `t` (seconds from the start of the run): a journey without legs is
	/// planned, and a journey with legs is planned again when the train of its first leg is already gone. Changes the
	/// passenger only; the caller registers it with the flow.
	void startJourney(SimulationRun& run, Passenger& passenger, int t);

	/// After a passenger came to wait for a trip, such as after a transfer: plans again when the train of the trip cannot be
	/// boarded any more, and takes an earlier plan when the train is late or slowed (see the rule above). For a passenger who has just alighted, alightedAtPlatform is the number of the platform of the
	/// train that the passenger left (0 for a platform without a number), and the new plan starts there. The caller registers
	/// the passenger with the flow afterwards.
	void checkWaiting(SimulationRun& run, Passenger& passenger, int t, std::optional<int> alightedAtPlatform = std::nullopt);

	/// After a boarding refusal, because the train was full or dwell control shortened its dwell (PassengerEventReason), the
	/// passenger plans again from this station without the train. The caller registers the passenger with the flow afterwards.
	void replanRefused(SimulationRun& run, Passenger& passenger, const Train& train, int t);


	/// The train has just arrived at its stop at `t`: the passengers who wait at that station with no train, on any platform or held
	/// at its entrance, plan again, unless all of them or those of the station did in this step, and the passengers who wait on it for another train board it when it reaches their destination
	/// without a change no later than their plan does (see the rules above).
	void offerStandingTrain(SimulationRun& run, PassengerFlow& flow, int train, int t);

	/// Settles the trains at the start of the passenger step at `t`: the passengers who wait for a train that has left a stop,
	/// or cannot call there any more, plan again, and the passengers on a train that ended its service are set down at its last
	/// stop and plan again from there. The passengers who wait for a train whose run a dispatching measure has just ended early plan
	/// again when it no longer takes them where their trip goes, and those who wait for a standby train that has become dormant
	/// again (Train::dormant), as when its short turn was dissolved, plan again as for a train cancelled before it entered. Then the passengers who wait for a train whose prediction changed look for an earlier
	/// plan (see the rule above), and so do those who wait at a station where a train of a timetable switch has just been announced
	/// (offerAnnouncedTrains). The trains whose prediction changed are kept for offerEarlierPlansOnBoard in the same step. Last,
	/// the passengers who wait with no train plan again when a prediction changed, an incident began or ended, a dispatching
	/// measure was applied or a standby train became dormant or was formed again, and those who have waited long enough give up.
	void settleTrains(SimulationRun& run, PassengerFlow& flow, int t);

	/// The train stands at its stop at `t`, after settleTrains of this step and after the passengers whose trip ends there have
	/// alighted: when the train is late or slowed and has just come to a stand, or its prediction changed in this step, the
	/// passengers on board look for an earlier plan from this station (see the rule above). Returns the number who alighted to take
	/// one; the caller counts them with the passengers who alight at this call.
	int offerEarlierPlansOnBoard(SimulationRun& run, PassengerFlow& flow, int train, int t);

	/// Predicted arrival in seconds since midnight at the next served call at this station, using all known delay.
	/// Returns a negative time when the train has no timed arrival there. With `call`, it also gives the stop of that call, or -1
	/// when there is none.
	double predictedArrival(const SimulationRun& run, int train, const std::string& station, int elapsed, int* call = nullptr);

	/// The train stands at `t` at the stop where a breakdown ends its run and keeps it (Train::runEndStandUntil above 0): everyone
	/// still on board alights there and plans again from its platform, as when a train leaves the network before their stop.
	/// Returns the number who alighted; the caller counts them with the passengers who alight at this call. 0 for any other train.
	int setDownAtRunEnd(SimulationRun& run, PassengerFlow& flow, int train, int t);

private:
	struct Watch {
		int firstStop = 0; ///< advanceFirstStop of the train.
		int handled = 0;   ///< The stops before this one have had their waiting passengers planned again.
		bool ended = false;
		int runEndStop = -1;  ///< Train::runEndStop when the passengers who wait for the train were last checked against it.
		bool dormant = false; ///< Train::dormant() when the passengers who wait for the train were last checked against it.
		/// The announcement of the timetable switch that runs the train (RunTimetableSwitch::announceSeconds), before which it has
		/// no boardable stop; -1 for any other train and once announceTrains has opened its stops.
		double announcement = -1.0;
	};
	void ensureBuilt(const SimulationRun& run);
	void ensureStates(const SimulationRun& run, int t);
	/// Opens to boarding the stops of each variant train whose announcement has come by step t, from the stop where it starts to its
	/// last but one, as a short turn opens those of a standby train.
	void announceTrains(const SimulationRun& run, int t);
	int stationIndex(const std::string& name) const;
	int trainIndex(const std::string& description) const;
	bool callsAt(const SimulationRun& run, int train, const std::string& station, const std::string& platformId) const;
	/// The earliest arrival at the destination of the journey from origin, for a passenger ready at readyAt (seconds of the day) on the
	/// platform with platformNumber, with the transfers that the journey has left after riding `ridden` trains (see the rule above).
	passenger_routing::Plan planFrom(const SimulationRun& run, const Journey& journey, const std::string& origin, int t, int readyAt, int platformNumber,
		std::size_t ridden);
	/// Plans the rest of the journey after keptTrips trips: with `given` that plan, otherwise the earliest arrival from the station.
	/// The reason is FirstPlan for the first plan of a journey and why the passenger plans again otherwise; the history records the
	/// plan with it, and then that the passenger waits for the first train or arrived. Without a route the passenger waits with no
	/// train (waitWithoutService).
	void planInto(SimulationRun& run, Passenger& passenger, Journey& journey, std::size_t keptTrips, int t, int readyAt, int platformNumber,
		PassengerEventReason reason, const passenger_routing::Plan* given = nullptr);
	/// Plans again, for the reason, for a passenger who waits for a train (see planInto).
	void replanWaiting(SimulationRun& run, Passenger& passenger, int t, PassengerEventReason reason, std::optional<int> alightedAtPlatform = std::nullopt,
		const passenger_routing::Plan* given = nullptr);
	/// The train of the leg that the passenger waits for left the stop without the passenger (reason MissedTrain), no longer calls
	/// at the platform (NoLongerCalls), or a measure or a breakdown cut its call there (TrainCancelled, TrainEnded): counts a missed
	/// connection when the train was not cut and the passenger has ridden a train of the journey (Journey::MissedConnections),
	/// records the missed train in the history, and plans again. The one place where a missed train
	/// is handled.
	void missedTrain(SimulationRun& run, Passenger& passenger, int t, PassengerEventReason reason, std::optional<int> alightedAtPlatform = std::nullopt);
	/// Why the train no longer calls at the platform: MissedTrain when it halted there at a stop that it has left where it could be
	/// boarded, the reason of the end of its run (TrainCancelled or TrainEnded) when a measure or a breakdown ended its run before
	/// a call there (Train::runEndStop) or a measure cancelled it before it entered, NoLongerCalls otherwise.
	PassengerEventReason missedReason(const SimulationRun& run, int train, const std::string& station, const std::string& platformId) const;
	/// A leg of the train from boardStop to alightStop for the history, with its times in the timetable and the predicted ones.
	PassengerLegRecord historyLeg(SimulationRun& run, int train, int boardStop, int alightStop, double predictedDeparture, double predictedArrival);
	/// The legs of the plan for the history; none while the history is off.
	std::vector<PassengerLegRecord> historyLegs(SimulationRun& run, const passenger_routing::Plan& plan);
	/// The legs of the trips of the journey from index `from` on for the history, at `t`: each boards at the first call of its train
	/// from TrainState::firstStop on that halts at the station and platform of the trip and leaves at the first later call at the
	/// arrival station, or is the trip as given when its train makes no such calls. None while the history is off.
	std::vector<PassengerLegRecord> historyLegs(SimulationRun& run, const Journey& journey, std::size_t from, int t);
	/// The direct ride of the earliest train that stands at the platform of the passenger and beats the plan (see the rule above),
	/// or none; with onlyTrain at least 0, only that train. A passenger who alighted just now is ready after the walk from the
	/// platform of the train that was left. With cost weights, the cheapest such ride that costs no more than the plan (planValue
	/// of both from where replanWaiting would start a new plan), and none when the plan cannot be followed (planFails) or its times
	/// are not known. A ride wins a tie with the plan, and of rides that tie the earliest arrival wins.
	std::optional<passenger_routing::Plan> standingDirectPlan(const SimulationRun& run, const Passenger& passenger, const Journey& journey,
		const Trip& current, int t, std::optional<int> alightedAtPlatform, int onlyTrain = -1) const;
	/// With cost weights, whether the plan of the passenger from the trip `current` on can no longer be followed (tripsPlan reaches
	/// nothing from where replanWaiting would start a new plan, even when every train that the passenger changes to holds the
	/// connection as long as the run allows). Such a plan is planned again rather than compared with a train that stands at the
	/// platform: a plan that reaches nothing would lose to any standing train, however crowded or slow. A connection that a train
	/// may still hold is kept until the train holds it or leaves, as with the default weights.
	bool planFails(const SimulationRun& run, const Passenger& passenger, const Journey& journey, const Trip& current, int t,
		std::optional<int> alightedAtPlatform) const;
	void flushLeftStops(SimulationRun& run, PassengerFlow& flow, int train, int t);
	/// True when the train still takes the passenger, who waits for it, from the station and platform where the passenger waits to the
	/// arrival station of the trip: always for a train that runs its whole route, otherwise only from a stop before the one where a
	/// dispatching measure ends its run (Train::runEndStop) to that stop or one before it.
	bool takesToTripEnd(const SimulationRun& run, int train, const Passenger& passenger, const Trip& trip) const;
	/// A dispatching measure or a breakdown has just ended the run of the train early, or the train has become dormant again: the
	/// passengers who wait for it at its stops and whose trip it no longer makes (callsAt, takesToTripEnd) plan again, in the order
	/// of the passenger list.
	void replanCutTrips(SimulationRun& run, PassengerFlow& flow, int train, int t);
	void setDownEndedTrain(SimulationRun& run, PassengerFlow& flow, int train, int t);
	/// Everyone on board of the train alights at `stop` now and plans the rest of the journey from there (setDownEarly), recorded
	/// as set down for the reason. Returns the number who alighted; the counts of the call are left to the caller.
	int setDownAll(SimulationRun& run, PassengerFlow& flow, int train, int stop, int t, PassengerEventReason reason);
	/// The passenger leaves the train at `stop` now, before the end of the trip, and plans the rest of the journey from its platform:
	/// with `given` that plan, otherwise the earliest arrival from the station. The history records it as a set-down for the reason,
	/// or as an alighting for TrainLate, the passenger's own choice.
	void setDownEarly(SimulationRun& run, Passenger& passenger, const Train& train, int stop, int t, PassengerEventReason reason,
		const passenger_routing::Plan* given = nullptr);
	/// The passengers who wait for one of these trains at a stop that it still makes look for an earlier plan
	/// (switchToEarlierPlan), in the order of the passenger list.
	void offerEarlierPlans(SimulationRun& run, PassengerFlow& flow, const std::vector<int>& trains, int t);
	/// The passengers who wait for a train at a station where a train that announceTrains made known since the last call halts
	/// look for an earlier plan (switchToEarlierPlan), in the order of the passenger list, so that they can take the trains of a
	/// timetable switch from its announcement.
	void offerAnnouncedTrains(SimulationRun& run, PassengerFlow& flow, int t);
	/// The passengers at these places in the flow look for an earlier plan (switchToEarlierPlan) for the reason, once each, in
	/// the order of the passenger list.
	void offerEarlierPlansTo(SimulationRun& run, PassengerFlow& flow, std::vector<int> waiting, int t, PassengerEventReason reason);
	/// Plans again for a passenger who waits and takes the new plan when it reaches the destination more than kSwitchMarginSeconds
	/// before the plan the passenger has (see the rule above), recorded as switched for the reason: TrainLate, or TimetableSwitch.
	/// True when it took the new plan; the caller then registers the passenger with the flow. alightedAtPlatform as for
	/// checkWaiting.
	bool switchToEarlierPlan(
		SimulationRun& run, Passenger& passenger, int t, std::optional<int> alightedAtPlatform, PassengerEventReason reason);
	/// For a passenger on board of the train, which stands at `stop` and is late or slowed, and who did not board at this stop:
	/// plans again from this station and, when the new plan reaches the destination more than kSwitchMarginSeconds before
	/// staying on board does, does not ride this train on, and its first train has room (hasRoomToBoard), lets the passenger
	/// alight here and take it (see the rule above). True when the passenger alighted; the caller then registers the passenger
	/// with the flow.
	bool switchOnBoard(SimulationRun& run, PassengerFlow& flow, Passenger& passenger, int train, int stop, int t);
	/// True when the train of the leg can take one more passenger at its boarding call as the run knows it now: the passengers on
	/// board of it and those who wait for it on the platform of that call (PassengerFlow::waitingFor) are fewer than its capacity
	/// (Train::MAX_OnBoard_Passengers).
	bool hasRoomToBoard(const SimulationRun& run, const PassengerFlow& flow, const passenger_routing::Leg& leg) const;
	/// The plan from origin, for a passenger ready at readyAt on the platform with platformNumber after riding `ridden` trains
	/// (planFrom), when it reaches the destination more than kSwitchMarginSeconds before `planned`, the plan the passenger has
	/// (tripsPlan), or with cost weights costs more than kSwitchMarginSeconds less than it, both from readyAt on that platform
	/// (planValue; with plannedOnBoard the passenger rides the first train of `planned` on from there); none otherwise, and none
	/// when the arrival of `planned` is below 0, a plan whose times are not known. The one comparison of the switching rule.
	std::optional<passenger_routing::Plan> earlierPlan(const SimulationRun& run, const Journey& journey, const std::string& origin, int t, int readyAt,
		int platformNumber, std::size_t ridden, const passenger_routing::Plan& planned, bool plannedOnBoard);
	/// The value by which plans are compared: the arrival of plan with the default cost weights, otherwise its cost
	/// (passenger_routing::Router::cost) for a passenger ready at readyAt on the platform with platformNumber after riding `ridden`
	/// trains, on states_, and with onBoard on board of its first train.
	double planValue(const passenger_routing::Plan& plan, double readyAt, int platformNumber, std::size_t ridden, bool onBoard) const;
	/// The rides of the trips of the journey from index `from` on and when they reach its destination on the times of states_, for a passenger who is
	/// ready at readyAt (seconds of the day) on the platform with platformNumber, and who boards the first of them at platformId.
	/// Each trip boards at the first call of its train at its station and platform, from TrainState::firstStop on, that the passenger
	/// reaches by TrainState::boardingDeadline (a call without times is reached), and leaves the train at the first later call at its
	/// arrival station that has an arrival, at TrainState::alightingTime: the rules of a search, which also cover a trip that boards
	/// where the timetable has no departure. Each leg departs at its boarding deadline. The arrival is
	/// passenger_routing::kUnreached, with no legs, when a train cannot be boarded in time or does not call where the trip says;
	/// below 0, with no legs, when the trip leaves the train only where it has no arrival, so that the time is not known.
	/// `passenger` is the place of the passenger in SimulationRun::passengerFlow (Passenger::ListIndex): a train that holds a
	/// connection for the passenger at a call can be boarded there until the hold ends (connectionHoldBoardingDeadline), whatever
	/// its predicted departure, and the leg then departs when the hold ends. With possibleHolds, a train of any trip but the first
	/// of the journey that a transfer connection of the run makes wait at the station of the trip for the train of the trip before
	/// can be boarded up to the max wait of that connection (transferConnectionMaxWait) after its boarding deadline, as a hold might
	/// allow. With onBoardAt at least 0 the passenger is on board of the train of the
	/// first trip, which stands at that stop, and stays on it from there.
	passenger_routing::Plan tripsPlan(const SimulationRun& run, const Journey& journey, std::size_t from, double readyAt, int platformNumber,
		const std::string& platformId, int passenger, int onBoardAt = -1, bool possibleHolds = false) const;
	/// True when an incident of the run began or ended in step t, that is when the incidents that apply (from the start second up
	/// to the end second; a signal failure or a track closure also in its end second) differ from those of the step of the call before.
	bool incidentsChanged(const SimulationRun& run, int t);
	/// The platform of `station` where a passenger with no train to the destination of the journey waits at `t`: that of the
	/// earliest call from now on, by its planned time, of a train that calls at the destination after it; without one, that of the
	/// latest such call before now; without any, the first platform of the station in the platforms of the run, else "None".
	std::string noServicePlatform(const SimulationRun& run, const Journey& journey, const std::string& station, int t) const;
	/// The journey has no route from the station where the passenger is: the passenger waits there on noServicePlatform with no
	/// train (Journey::NoServiceSince), or gives up at once when the journey has waited the setting already. The history records
	/// the wait as Waiting with reason NoRoute and no train. The one place where such a wait begins.
	void waitWithoutService(SimulationRun& run, Passenger& passenger, Journey& journey, int t);
	/// The journey ends with JourneyOutcome::NoRoute and the passenger leaves the network where it is; the wait it ends counts in
	/// Journey::NoServiceWaited and Journey::Waitingtime, and the history records GaveUp with reason NoRoute. The one place where a
	/// passenger gives up.
	void giveUpNoRoute(SimulationRun& run, Passenger& passenger, Journey& journey, int t);
	/// Plans again for a passenger who waits with no train, from its platform now, with the transfers the journey has left. When a
	/// route is found the wait ends and the journey follows it as a journey planned again (planInto), which the history records as
	/// Replanned with reason NoRoute: the one place where that happens. True when the passenger took a route; the caller then
	/// registers the passenger with the flow.
	bool retryWithoutService(SimulationRun& run, Passenger& passenger, int t);
	/// retryWithoutService for the passengers at these places, in this order, registering those who took a route.
	void retryWithoutService(SimulationRun& run, PassengerFlow& flow, const std::vector<int>& positions, int t);
	/// The passengers who have waited with no train for SimulationRun::settings.passengerNoRouteWaitSeconds in all during their
	/// journey give up (giveUpNoRoute), in list order.
	void giveUpWithoutService(SimulationRun& run, PassengerFlow& flow, int t);

	std::unique_ptr<passenger_routing::Router> router_;
	std::unordered_map<std::string, int> stationIndices_;
	std::unordered_map<std::string, int> trainIndices_;
	std::vector<Watch> watches_;
	std::vector<passenger_routing::TrainState> states_;
	/// What passengers have seen of the prediction of each train (predictionSignature) at the last call of trainsWithNewPrediction.
	std::vector<std::vector<int>> predictions_;
	/// The trains that trainsWithNewPrediction returned in the settleTrains of this step, in ascending order.
	std::vector<int> newPredictions_;
	/// Whether each incident of the run applied at the last call of incidentsChanged.
	std::vector<char> incidentsActive_;
	/// The step in which every passenger with no train to the destination planned again; the smallest int before the first.
	int retriedAt_ = std::numeric_limits<int>::min();
	/// The stations whose passengers with no train planned again in this step when a train arrived.
	std::set<std::string> retriedStations_;
	/// Whether the prediction of any train changed at the last call of trainsWithNewPrediction, to one that passengers plan on or
	/// back to the timetable.
	bool predictionsMoved_ = false;
	/// Whether ensureStates opened a stop of a train to boarding (Router::allowBoarding) since the passengers with no train last
	/// planned again in settleTrains.
	bool boardingOpened_ = false;
	/// The stations where the trains that announceTrains made known halt, until offerAnnouncedTrains offers them to the passengers
	/// who wait there.
	std::set<std::string> announcedStations_;
	/// The earliest time, in seconds since midnight, at which a passenger with no train may give up; giveUpWithoutService looks
	/// at none of them before it. The smallest int until the first look.
	int nextGiveUp_ = std::numeric_limits<int>::min();
	bool statesFresh_ = false;
	int statesTime_ = 0;
	/// The searches of this phase by origin station, ready time, platform number and transfers.
	std::map<std::tuple<int, int, int, int>, passenger_routing::Search> searches_;
};

#endif // PASSENGERJOURNEYS_H
