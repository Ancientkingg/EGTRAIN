#ifndef PASSENGERMONITOR_H
#define PASSENGERMONITOR_H

#include "simulation/PassengerHistory.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class Passenger;
struct SimulationRun;
enum class PassengerActivity;

/// The activity at the destination of a journey in words: "home", "work", "leisure", "other", or empty for none.
const char* passengerActivityWords(PassengerActivity activity);

/// Where a passenger is at one time, as the Passenger Monitor says it.
enum class PassengerWhere : std::uint8_t {
	Unknown,	///< The run does not know the passenger.
	NotEntered, ///< The passenger has not entered the network yet.
	Waiting,	///< Waits on a platform.
	Held,		///< Waits at the station entrance because the platform is full.
	OnBoard,	///< Rides a train.
	Arrived,	///< Reached the destination of the journey.
	GaveUp		///< Found no route to the destination and left the network.
};

/// The place in words, such as "waiting" or "on board".
const char* passengerWhereWords(PassengerWhere where);

/// What the Passenger Monitor shows of one passenger at one time: the journey of the moment, where the passenger is, its plan
/// and its events. Station names are as the run names them; times are seconds of the day, -1 where none is known.
struct MonitoredPassenger {
	std::string id;									///< The ID of the passenger.
	std::string name;								///< The name of the passenger, or empty for a passenger that the run does not know.
	PassengerWhere where = PassengerWhere::Unknown; ///< Where the passenger is.
	std::string origin;								///< The origin of the journey of the moment.
	std::string destination;						///< The destination of the journey of the moment.
	std::string activity;							///< The activity at the destination in words, such as "work", or empty.
	std::string station;							///< Where the passenger waits, boarded, arrived or gave up; empty when not known.
	std::string platform;							///< The platform at that station, or empty.
	std::string train;								///< The train that the passenger waits for or rides, or empty.
	int entered = -1;								///< When the passenger entered the network for the journey.
	/// Planned arrival of the last leg of the first plan of the journey: from the first plan in the events, else from the run.
	int firstPlanArrival = -1;
	int arrived = -1;						///< When the passenger reached the destination of the journey, or -1.
	bool leftBehind = false;				///< A full train refused the passenger on this journey.
	bool historyKept = false;				///< The run records events, so events and the planned and predicted times are known.
	std::vector<PassengerLegView> legs;		///< The legs of the plan of the moment: those of the latest plan, else those that the run holds.
	std::vector<PassengerEventView> events; ///< Every event of the passenger up to the time, oldest first.
};

/// What a passenger looks at after the time `clock` (seconds of the day): its state from the run and its events from the history
/// of the run. The thread of the run calls it while it builds a snapshot.
MonitoredPassenger monitoredPassenger(const SimulationRun& run, const Passenger& passenger, int clock,
	const std::vector<std::string>& trainNames);
/// The same from the history of a finished run, at the time `clock`: where the passenger was then, from its events. A passenger
/// that the run does not know is Unknown.
MonitoredPassenger monitoredPassenger(const CompletedPassengerHistory& completed, const std::string& id, int clock);

/// The expected arrival of a passenger at the destination of the journey of the moment.
struct PassengerArrivalForecast {
	int planned = -1;	 ///< Planned arrival of the last leg of the first plan, or -1.
	int predicted = -1;	 ///< Predicted arrival of the last leg of the current plan, or the time of arrival once arrived; -1 when not known.
	bool actual = false; ///< The passenger has arrived, so `predicted` is the time of arrival.
	/// True when both times are known.
	bool known() const { return planned >= 0 && predicted >= 0; }
	/// The predicted arrival less the planned one in seconds, positive when later; 0 unless both are known.
	int difference() const { return known() ? predicted - planned : 0; }
};

/// The expected arrival of the passenger (see MonitoredPassenger::firstPlanArrival and MonitoredPassenger::legs).
PassengerArrivalForecast passengerArrivalForecast(const MonitoredPassenger& passenger);
/// A number of seconds with its sign as minutes and seconds, such as "+3:20", "-0:45" or "0:00", with hours in front from an hour
/// on, such as "+1:02:03".
std::string signedDurationText(int seconds);

/// The legs of the plan before the plan that the event at index `planEvent` of `events` made: those of the plan event before it of
/// the same journey, or none for the first plan.
std::vector<PassengerLegView> legsBefore(const std::vector<PassengerEventView>& events, std::size_t planEvent);

/// The events of the passenger as CSV, one row per event: the ID and the name of the passenger, time, kind, reason, station,
/// platform, train, the legs of a plan (passengerLegsText) and, for a plan that replaced another, the legs before it. The header
/// names the columns.
std::string passengerHistoryCsv(const MonitoredPassenger& passenger);
/// The name that the export of the history suggests, "passenger_<id>_history.csv", with each character that a file name
/// cannot hold on Windows or macOS (backslash, / : * ? " < > |) as "_": the IDs of passengers of demand hold ":" and ">".
std::string passengerHistoryFileName(const std::string& id);

/// What a search of the Passenger Monitor asks for.
struct PassengerQuery {
	/// What the search looks at.
	enum class Kind : std::uint8_t {
		Text,	 ///< `text` is a state, such as "left behind" (passengerStateWords), or else part of a name, an ID, an origin or a destination.
		Station, ///< The passengers who wait at the station `text`.
		Train	 ///< The passengers on board the train with index `train`.
	};
	Kind kind = Kind::Text; ///< What the search looks at.
	std::string text;		///< The words of a Text search, or the station of a Station search.
	int train = -1;			///< The index of the train of a Train search.
};

/// The states that a Text search knows, as their words: "waiting", "held", "on board", "arrived", "gave up", "no route", "no service",
/// "left behind" and "not entered".
std::vector<std::string> passengerStateWords();

/// One passenger that a search found.
struct PassengerMatch {
	std::string id;									///< The ID of the passenger.
	std::string name;								///< The name of the passenger.
	PassengerWhere where = PassengerWhere::Unknown; ///< Where the passenger is.
	std::string station;							///< The station where the passenger waits, boarded, arrived or gave up, or empty.
	std::string train;								///< The train that the passenger waits for or rides, or empty.
	std::string origin;								///< The origin of the journey of the moment.
	std::string destination;						///< The destination of the journey of the moment.
};

/// The most passengers that a search returns.
constexpr std::size_t kPassengerSearchLimit = 200;

/// What a search found: the first kPassengerSearchLimit passengers in the order of the passenger list, and how many match in all.
struct PassengerSearchResult {
	int request = 0;					 ///< The number of the request that the window gave the search.
	PassengerQuery query;				 ///< What was searched for.
	std::vector<PassengerMatch> matches; ///< The passengers found, at most kPassengerSearchLimit.
	std::size_t total = 0;				 ///< How many passengers match, also beyond the limit.
	bool historyMissing = false;		 ///< A finished run without a history: nothing can be found.
};

/// Searches the passengers of the run as they are now. It reads every passenger once, so the thread of the run calls it on
/// request, never for each step.
PassengerSearchResult findPassengers(const SimulationRun& run, const PassengerQuery& query, std::size_t limit = kPassengerSearchLimit);
/// Searches the passengers of a finished run as they were at the time `clock` (seconds of the day), from their events.
PassengerSearchResult findPassengers(const CompletedPassengerHistory& completed, const PassengerQuery& query, int clock,
	std::size_t limit = kPassengerSearchLimit);

#endif // PASSENGERMONITOR_H
