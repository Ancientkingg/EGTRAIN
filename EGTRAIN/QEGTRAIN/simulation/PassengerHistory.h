#ifndef PASSENGERHISTORY_H
#define PASSENGERHISTORY_H

#include "simulation/PassengerNames.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

class Passenger;

/// What happened to a passenger during a run.
enum class PassengerEventKind : std::uint8_t {
	Entered,   ///< Entered the network at the origin of a journey.
	Planned,   ///< Made the first plan of the journey; the legs are the plan, or the legs that the scene gives.
	Waiting,   ///< Came to wait on a platform for a train; with reason NoRoute and no train, for any train to the destination.
	Held,	   ///< Kept at the station entrance because the platform is full (simulation_settings.passenger_platform_capacity_limit).
	Admitted,  ///< Let in from the station entrance onto the platform once there was room.
	Refused,   ///< A full train, or a train whose dwell control shortened its dwell, refused the passenger.
	Missed,	   ///< The train that the passenger waited for left without the passenger, or no longer calls at the platform.
	Replanned, ///< Planned again because the plan could not be followed; the reason says why and the legs are the new plan.
	Switched,  ///< Took another plan that reaches the destination earlier, or with route choice weights costs less; the reason says why and the legs are the new plan.
	Boarded,   ///< Boarded a train.
	Alighted,  ///< Left a train before the end of the leg to take an earlier plan.
	Changed,   ///< Left a train at the end of a leg to change to the train of the next leg.
	SetDown,   ///< A train set the passenger down before the end of the leg, because it ended its run there or a measure cut it.
	Arrived,   ///< Reached the destination of the journey.
	GaveUp	   ///< Had no route to the destination at the end of simulation_settings.passenger_no_route_wait_seconds and left the network.
};

/// Why something happened to a passenger. The values can be grouped: the first plan; the train could not be taken (full, dwell
/// shortened, missed, no longer calling, ended or cancelled); a better train (late or slowed train, direct train standing); no route.
enum class PassengerEventReason : std::uint8_t {
	None,			///< The event has no reason.
	FirstPlan,		///< The first plan of the journey.
	TrainFull,		///< The train was full.
	DwellShortened, ///< Dwell control shortened the dwell of the train, and its doors closed before the passenger boarded.
	MissedTrain,	///< The train left the platform without the passenger: a missed train, or a missed connection after a ride.
	TrainLate,		///< The train was late or slowed, and another plan reaches the destination earlier (with route choice weights: costs less).
	TrainEnded,		///< The train ended its run before the stop where the passenger was to leave it, or a breakdown ended it before the boarding stop.
	TrainCancelled, ///< A measure cancelled the train, or ended its run before the stop where the passenger was to board or leave it.
	NoLongerCalls,	///< The train no longer calls at the platform where the passenger waits.
	DirectTrain,	///< A train that stands at the platform goes to the destination directly, no later than the plan (with route choice weights: at no more cost).
	NoRoute,		///< No train can take the passenger to the destination.
	/// A timetable switch was announced, and a plan with the trains of its variant reaches the destination earlier (with route
	/// choice weights: costs less).
	TimetableSwitch
};

/// Why a passenger waits on a platform, by the reason of the latest plan of its journey. Each waiting passenger is in one group.
namespace PassengerWait {
/// A group of waiting passengers; the values index Counts.
enum Group : std::uint8_t {
	FirstPlan,	 ///< Waits for the train of the first plan.
	LeftBehind,	 ///< Planned again after a full train or a shortened dwell left the passenger behind (TrainFull, DwellShortened).
	MissedTrain, ///< Planned again after the train or connection left without the passenger (PassengerEventReason::MissedTrain).
	NewRoute,	 ///< Planned again for another reason, such as a late or cancelled train, or after waiting with no service.
	NoService	 ///< Waits with no train to the destination (Journey::waitsWithoutService).
};
/// A count for each group, indexed by Group.
using Counts = std::array<int, NoService + 1>;
} // namespace PassengerWait

/// Passenger events at one station since the start of the run, for the station card.
struct StationPlanTotals {
	int leftBehind = 0;		   ///< Passengers that a full train or a shortened dwell left behind here, counted once per refusal.
	int missedConnections = 0; ///< Trains missed here by a passenger who had ridden a train of the journey (Journey::MissedConnections).
	int replanned = 0;		   ///< Plans made here other than first plans: planned again or switched.
};

/// The name of a kind as PassengerEvents.txt writes it, such as "boarded" or "set_down".
const char* passengerEventKindName(PassengerEventKind kind);
/// The name of a reason as PassengerEvents.txt writes it, such as "train_full", or "-" for None.
const char* passengerEventReasonName(PassengerEventReason reason);
/// The reason in plain words for the windows, such as "train full", or empty for None.
const char* passengerEventReasonWords(PassengerEventReason reason);

/// One leg of a plan that an event records: a ride on one train between two places of the history. Times are seconds of the day,
/// -1 where the timetable has none.
struct PassengerLegRecord {
	std::int32_t train = -1;			  ///< Index of the train in the trains of the run.
	std::int32_t board = -1;			  ///< Place (PassengerHistory::place) where the passenger boards.
	std::int32_t alight = -1;			  ///< Place where the passenger alights.
	std::int32_t plannedDeparture = -1;	  ///< Departure of the train at the boarding stop in its timetable.
	std::int32_t plannedArrival = -1;	  ///< Arrival of the train at the alighting stop in its timetable.
	std::int32_t predictedDeparture = -1; ///< Departure at the boarding stop as the passenger planned it.
	std::int32_t predictedArrival = -1;	  ///< Arrival at the alighting stop as the passenger planned it.
};

/// One event of a passenger, as compact as the history keeps it: indices and times, no text.
struct PassengerEvent {
	std::int32_t time = 0;		   ///< Seconds of the day.
	std::uint32_t passenger = 0;   ///< Place of the passenger in the passenger list of the run (Passenger::ListIndex).
	std::int32_t place = -1;	   ///< Station and platform (PassengerHistory::place), or -1.
	std::int32_t train = -1;	   ///< Index of the train in the trains of the run, or -1.
	std::uint32_t firstLeg = 0;	   ///< First leg of the plan in PassengerHistory::legs.
	std::uint32_t previous = 0;	   ///< The event before it of the same passenger, or PassengerHistory::kNoEvent.
	std::uint16_t journey = 0;	   ///< Index of the journey in Passenger::Journeys.
	std::uint8_t legCount = 0;	   ///< Number of legs of the plan; 0 for an event without a plan.
	PassengerEventKind kind{};	   ///< What happened.
	PassengerEventReason reason{}; ///< Why it happened.
};

/// A station and one of its platforms, as the passenger step names them. The platform is "None" where it does not apply.
struct PassengerPlace {
	std::string station;  ///< Station ID or name.
	std::string platform; ///< Platform ID.
};

/// A leg in words, for the windows.
struct PassengerLegView {
	std::string train;			 ///< trainDescription of the train.
	std::string from;			 ///< Station where the passenger boards.
	std::string to;				 ///< Station where the passenger alights.
	int plannedDeparture = -1;	 ///< As PassengerLegRecord::plannedDeparture.
	int plannedArrival = -1;	 ///< As PassengerLegRecord::plannedArrival.
	int predictedDeparture = -1; ///< As PassengerLegRecord::predictedDeparture.
	int predictedArrival = -1;	 ///< As PassengerLegRecord::predictedArrival.
};

/// An event in words, for the windows.
struct PassengerEventView {
	int time = 0;						///< Seconds of the day.
	int journey = 0;					///< Index of the journey in Passenger::Journeys.
	PassengerEventKind kind{};			///< What happened.
	PassengerEventReason reason{};		///< Why it happened.
	std::string station;				///< Station, or empty.
	std::string platform;				///< Platform, or empty.
	std::string train;					///< trainDescription of the train, or empty.
	std::vector<PassengerLegView> legs; ///< The legs of a plan.
};

/// What the events of a passenger say about the journey of the moment: the train that the passenger waits for or rides, where it
/// leaves that train, and the latest event. Empty strings where nothing is known.
struct PassengerJourneyNote {
	std::string nextTrain;		 ///< The train that the passenger waits for or rides.
	std::string nextDestination; ///< Where the passenger leaves that train, from the latest plan.
	std::string lastEvent;		 ///< The latest event in words (describePassengerEvent), such as "08:07:40 Boarded Q1 at P".
};

/// The events of the passengers of a run, in the order in which they happened. The passenger step records them where the state
/// of a passenger changes (PassengerJourneys and PassengerFlow), one call for each event. The history is off until start() turns
/// it on, and then records nothing for a run whose setting is off.
///
/// It keeps fixed-size records: an event has its time, the passenger as its place in the passenger list, the journey, the kind
/// and the reason, the station and platform as an index into a table of places, and the train as its index in the run. The legs
/// of a plan go into a pool that the event refers to. Each event names the event before it of the same passenger, so that the
/// events of one passenger are found without reading the others. Events and legs are kept in blocks (std::deque), so the history
/// grows without copying what it holds and without reserving room for twice the records, as a vector would.
class PassengerHistory {
public:
	/// The `previous` of the first event of a passenger.
	static constexpr std::uint32_t kNoEvent = UINT32_MAX;

	/// Empties the history and turns it off.
	void clear();
	/// Empties the history and turns it on when `on` is true, for a passenger list with `passengers` passengers.
	void start(std::size_t passengers, bool on);
	/// True while the history records.
	bool enabled() const { return enabled_; }

	/// Records that `kind` happened to the passenger at `time` (seconds of the day), for `reason`, at the station and platform
	/// (empty station for none), with the train of index `train` (-1 for none) and the legs of a plan. The journey is the first one
	/// with the ID of the journey that the passenger is on. Does nothing while the history is off.
	void record(const Passenger& passenger, PassengerEventKind kind, PassengerEventReason reason, int time, const std::string& station,
		const std::string& platform, int train, const std::vector<PassengerLegRecord>& legs = {});
	/// The index of the place with this station and platform, added when it is new.
	int placeIndex(const std::string& station, const std::string& platform);

	/// Every event, oldest first.
	const std::deque<PassengerEvent>& events() const { return events_; }
	/// The legs that the events refer to.
	const std::deque<PassengerLegRecord>& legs() const { return legs_; }
	/// The place with this index.
	const PassengerPlace& place(int index) const { return places_[static_cast<std::size_t>(index)]; }
	/// The number of places.
	std::size_t placeCount() const { return places_.size(); }
	/// The events of the passenger at this place in the passenger list that happened at or before `upTo` (seconds of the day),
	/// oldest first. It reads the events of that passenger only.
	std::vector<PassengerEvent> eventsOf(std::uint32_t passenger, int upTo) const;
	/// Calls `visit(event)` for the events of the passenger at this place in the passenger list that happened at or before `upTo`
	/// (seconds of the day), newest first, until `visit` returns false. It reads the events of that passenger only and copies none.
	template <typename Visit>
	void visitEventsOf(std::uint32_t passenger, int upTo, Visit visit) const {
		if (passenger >= lastOf_.size())
			return;
		for (std::uint32_t at = lastOf_[passenger]; at != kNoEvent; at = events_[at].previous)
			if (events_[at].time <= upTo && !visit(events_[at]))
				return;
	}
	/// The event in words; trainNames gives the trainDescription of each train index.
	PassengerEventView view(const PassengerEvent& event, const std::vector<std::string>& trainNames) const;
	/// The bytes that the records take: the events, the legs, the per-passenger array and the places, without the block tables.
	std::size_t bytes() const;

private:
	bool enabled_ = false;								///< True while the history records.
	std::deque<PassengerEvent> events_;					///< Every event, oldest first.
	std::deque<PassengerLegRecord> legs_;				///< The legs of the plans, which the events refer to.
	std::vector<std::uint32_t> lastOf_;					///< The latest event of each passenger, or kNoEvent.
	std::vector<PassengerPlace> places_;				///< The places, by index.
	std::unordered_map<std::string, int> placeIndices_; ///< The index of each place, by station, a zero byte and platform.
};

/// The origin, destination and activity of one journey of a finished run, each as an index into CompletedPassengerHistory::names,
/// or -1 for none.
struct CompletedJourneyFacts {
	std::int32_t origin = -1;	   ///< The origin station.
	std::int32_t destination = -1; ///< The destination station.
	std::int32_t activity = -1;	   ///< The activity at the destination in words, such as "work".
};

/// The history of a finished run with the names that it refers to, so that it outlives the run: what a completed run and its
/// replay show of the passengers.
struct CompletedPassengerHistory {
	PassengerHistory history;					 ///< The events.
	std::vector<std::string> passengerIds;		 ///< The ID of each passenger, by place in the passenger list.
	PassengerNames passengerNames;				 ///< The names of the passengers (SimulationRun::passengerNames).
	std::vector<std::string> trainNames;		 ///< The trainDescription of each train, by index.
	std::vector<std::uint32_t> byId;			 ///< The places of the passengers in the order of their IDs.
	std::vector<std::string> names;				 ///< The stations and activities that journeys refers to, each once.
	std::vector<CompletedJourneyFacts> journeys; ///< The journeys of every passenger, in the order of the passenger list.
	/// The index in journeys of the first journey of each passenger, by place in the passenger list, and the size of journeys
	/// at the end. Empty when the journeys were not kept.
	std::vector<std::uint32_t> firstJourney;

	/// Sorts byId. Call it once passengerIds is filled.
	void index();
	/// The place in the passenger list of the passenger with this ID (the first one in list order when an ID repeats), or -1.
	std::int64_t placeOf(const std::string& id) const;
	/// The facts of the journey of this index of the passenger at this place in the passenger list, or null.
	const CompletedJourneyFacts* journeyOf(std::uint32_t passenger, int journey) const;
	/// The name with this index, or an empty string for an index that names none.
	const std::string& name(std::int32_t index) const;
	/// The events of the passenger with this ID (the first one in list order when an ID repeats) that happened at or before `upTo`
	/// (seconds of the day), oldest first, in words. Empty for an unknown passenger.
	std::vector<PassengerEventView> eventsOf(const std::string& id, int upTo) const;
};

/// What the events of a passenger, oldest first, say about the journey of the moment. The latest event is written with
/// describePassengerEvent.
PassengerJourneyNote passengerJourneyNote(const std::vector<PassengerEventView>& events);
/// The event in plain words: its time, what happened, the train, the station and the reason, such as
/// "08:12:00 Planned again at B (train full)". The first plan has no reason in words, and a wait with no train reads
/// "08:12:00 Waiting at B (no route)".
std::string describePassengerEvent(const PassengerEventView& event);
/// Seconds of the day as hh:mm:ss, or "-" for a negative time.
std::string passengerClockText(int seconds);
/// The legs as PassengerEvents.txt writes them: train:from>to departure-arrival for each leg, joined by "|", with the predicted
/// times in brackets where they differ from the timetable. "-" for no legs.
std::string passengerLegsText(const std::vector<PassengerLegView>& legs);

#endif // PASSENGERHISTORY_H
