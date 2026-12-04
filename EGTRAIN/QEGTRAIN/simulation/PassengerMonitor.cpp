#include "simulation/PassengerMonitor.h"
#include "simulation/Passengers.h"
#include "simulation/SimulationRun.h"
#include "util/CsvWriter.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace std;

namespace {

bool isPlan(PassengerEventKind kind) {
	return kind == PassengerEventKind::Planned || kind == PassengerEventKind::Replanned || kind == PassengerEventKind::Switched;
}

// Where an event leaves the passenger.
PassengerWhere whereAfter(PassengerEventKind kind) {
	switch (kind) {
		case PassengerEventKind::Held:
			return PassengerWhere::Held;
		case PassengerEventKind::Boarded:
			return PassengerWhere::OnBoard;
		case PassengerEventKind::Arrived:
			return PassengerWhere::Arrived;
		case PassengerEventKind::GaveUp:
			return PassengerWhere::GaveUp;
		default:
			break;
	}
	return PassengerWhere::Waiting;
}

// An event after which the passenger still waits for the train of the Waiting event before it, as passengerJourneyNote reads it.
bool keepsTrain(PassengerEventKind kind) {
	return kind == PassengerEventKind::Refused || kind == PassengerEventKind::Entered || kind == PassengerEventKind::Held
		|| kind == PassengerEventKind::Admitted || isPlan(kind);
}

// What the events of a passenger up to a time say about the journey of the moment, the journey of its latest event.
struct EventState {
	PassengerWhere where = PassengerWhere::NotEntered;
	int place = -1;
	int train = -1;
	int journey = -1;
	int entered = -1;
	int arrived = -1;
	bool leftBehind = false;
};

EventState stateFromEvents(const PassengerHistory& history, uint32_t passenger, int clock) {
	EventState state;
	bool first = true;
	bool trainOpen = true;
	history.visitEventsOf(passenger, clock, [&](const PassengerEvent& event) {
		if (first) {
			first = false;
			state.journey = event.journey;
			state.place = event.place;
			state.where = whereAfter(event.kind);
			if (event.kind == PassengerEventKind::Arrived)
				state.arrived = event.time;
		}
		if (event.journey != state.journey)
			return false;
		// An event without a place, such as Waiting, leaves the passenger where the event before it was.
		if (state.place < 0)
			state.place = event.place;
		if (trainOpen) {
			if (event.kind == PassengerEventKind::Waiting || event.kind == PassengerEventKind::Boarded) {
				state.train = event.train;
				trainOpen = false;
			} else if (!keepsTrain(event.kind)) {
				trainOpen = false;
			}
		}
		if (event.kind == PassengerEventKind::Refused)
			state.leftBehind = true;
		if (event.kind == PassengerEventKind::Entered) {
			state.entered = event.time;
			return false;
		}
		return true;
	});
	return state;
}

// The text of a field of the run, empty for "None".
string_view known(const string& value) {
	return isNoneId(value) ? string_view() : string_view(value);
}

// The journey of the moment of a passenger of a run and its index: the journey in progress, else the last that started, else the
// first. Null for a passenger without journeys.
pair<const Journey*, int> journeyOfTheMoment(const Passenger& passenger) {
	const Journey* found = nullptr;
	int index = -1;
	int at = 0;
	for (const Journey& journey : passenger.Journeys) {
		if (journey.ID == passenger.current_JourneyID && !isNoneId(passenger.current_JourneyID))
			return {&journey, at};
		if (journey.IsJourneyStarted || found == nullptr) {
			found = &journey;
			index = at;
		}
		++at;
	}
	return {found, index};
}

// Where a passenger of a run is, as a search compares it; the strings stay in the passenger.
struct Summary {
	PassengerWhere where = PassengerWhere::Unknown;
	string_view station;
	string_view train;
	string_view origin;
	string_view destination;
	bool leftBehind = false;
};

Summary liveSummary(const Passenger& passenger) {
	Summary summary;
	const pair<const Journey*, int> journey = journeyOfTheMoment(passenger);
	if (journey.first != nullptr) {
		summary.origin = known(journey.first->Dep_Station_ID);
		summary.destination = known(journey.first->Arr_Station_ID);
		summary.leftBehind = !journey.first->RefusedBy.empty();
	}
	switch (passenger.CurrentStatus) {
		case PassengerStatus::OnPlatform:
		case PassengerStatus::HeldAtEntrance:
			summary.where = passenger.CurrentStatus == PassengerStatus::OnPlatform ? PassengerWhere::Waiting : PassengerWhere::Held;
			summary.station = known(passenger.Current_WaitingStationID);
			summary.train = known(passenger.Current_Train_To_Wait);
			break;
		case PassengerStatus::OnBoard:
			summary.where = PassengerWhere::OnBoard;
			summary.station = known(passenger.current_location_ID);
			summary.train = known(passenger.Current_Train_Boarded);
			break;
		case PassengerStatus::Outside:
			if (journey.first != nullptr && journey.first->Outcome == JourneyOutcome::NoRoute)
				summary.where = PassengerWhere::GaveUp;
			else if (journey.first != nullptr && journey.first->IsJourneyCompleted)
				summary.where = PassengerWhere::Arrived;
			else
				summary.where = PassengerWhere::NotEntered;
			if (summary.where != PassengerWhere::NotEntered)
				summary.station = known(passenger.StationExitedTheNetworkID);
			break;
	}
	return summary;
}

// The first and the latest plan of the journey in the events: the planned arrival of the first, and the legs of the latest.
void fillPlan(MonitoredPassenger& passenger, int journey) {
	const PassengerEventView* first = nullptr;
	const PassengerEventView* latest = nullptr;
	for (const PassengerEventView& event : passenger.events)
		if (event.journey == journey && isPlan(event.kind)) {
			if (first == nullptr)
				first = &event;
			latest = &event;
		}
	if (first != nullptr && !first->legs.empty())
		passenger.firstPlanArrival = first->legs.back().plannedArrival;
	if (latest != nullptr)
		passenger.legs = latest->legs;
}

// The words of a search in lower case, with the spaces at the ends cut and those between words made one.
string normalised(const string& text) {
	string out;
	bool space = false;
	for (const char c : text) {
		if (isspace(static_cast<unsigned char>(c)) != 0) {
			space = !out.empty();
			continue;
		}
		if (space)
			out += ' ';
		space = false;
		out += static_cast<char>(tolower(static_cast<unsigned char>(c)));
	}
	return out;
}

bool containsLowered(string_view text, const string& lowerNeedle) {
	if (lowerNeedle.empty())
		return true;
	return search(text.begin(), text.end(), lowerNeedle.begin(), lowerNeedle.end(), [](char a, char b) {
		return tolower(static_cast<unsigned char>(a)) == static_cast<unsigned char>(b);
	}) != text.end();
}

// What a query compares: a state, a station, a train or a part of a name.
class Matcher {
public:
	explicit Matcher(const PassengerQuery& query) : m_query(query), m_text(normalised(query.text)) {
		if (query.kind != PassengerQuery::Kind::Text)
			return;
		if (m_text == "waiting")
			m_state = State::Waiting;
		else if (m_text == "held")
			m_state = State::Held;
		else if (m_text == "on board" || m_text == "onboard")
			m_state = State::OnBoard;
		else if (m_text == "arrived")
			m_state = State::Arrived;
		else if (m_text == "gave up" || m_text == "given up" || m_text == "no route" || m_text == "no service")
			m_state = State::GaveUp;
		else if (m_text == "left behind")
			m_state = State::LeftBehind;
		else if (m_text == "not entered")
			m_state = State::NotEntered;
	}

	// The summary matches; trainMatches says whether the passenger rides the train of a Train query. nameOf() gives the name of the
	// passenger, which a Text query that is not a state compares when the ID, the origin and the destination do not match.
	template <typename NameOf>
	bool matches(string_view id, const Summary& summary, bool trainMatches, NameOf nameOf) const {
		switch (m_query.kind) {
			case PassengerQuery::Kind::Station:
				return (summary.where == PassengerWhere::Waiting || summary.where == PassengerWhere::Held) && summary.station == m_query.text;
			case PassengerQuery::Kind::Train:
				return summary.where == PassengerWhere::OnBoard && trainMatches;
			case PassengerQuery::Kind::Text:
				break;
		}
		switch (m_state) {
			case State::Waiting:
				return summary.where == PassengerWhere::Waiting || summary.where == PassengerWhere::Held;
			case State::Held:
				return summary.where == PassengerWhere::Held;
			case State::OnBoard:
				return summary.where == PassengerWhere::OnBoard;
			case State::Arrived:
				return summary.where == PassengerWhere::Arrived;
			case State::GaveUp:
				return summary.where == PassengerWhere::GaveUp;
			case State::LeftBehind:
				return summary.leftBehind;
			case State::NotEntered:
				return summary.where == PassengerWhere::NotEntered;
			case State::None:
				break;
		}
		return !m_text.empty()
			&& (containsLowered(id, m_text) || containsLowered(summary.origin, m_text) || containsLowered(summary.destination, m_text)
				|| containsLowered(nameOf(), m_text));
	}

private:
	enum class State : uint8_t { None,
		Waiting,
		Held,
		OnBoard,
		Arrived,
		GaveUp,
		LeftBehind,
		NotEntered };
	const PassengerQuery& m_query;
	string m_text;
	State m_state = State::None;
};

void addMatch(PassengerSearchResult& result, size_t limit, string_view id, string name, const Summary& summary) {
	++result.total;
	if (result.matches.size() >= limit)
		return;
	PassengerMatch match;
	match.id = string(id);
	match.name = std::move(name);
	match.where = summary.where;
	match.station = string(summary.station);
	match.train = string(summary.train);
	match.origin = string(summary.origin);
	match.destination = string(summary.destination);
	result.matches.push_back(std::move(match));
}

} // namespace

const char* passengerActivityWords(PassengerActivity activity) {
	switch (activity) {
		case PassengerActivity::Home:
			return "home";
		case PassengerActivity::Work:
			return "work";
		case PassengerActivity::Leisure:
			return "leisure";
		case PassengerActivity::Other:
			return "other";
		case PassengerActivity::None:
			break;
	}
	return "";
}

const char* passengerWhereWords(PassengerWhere where) {
	switch (where) {
		case PassengerWhere::NotEntered:
			return "not entered";
		case PassengerWhere::Waiting:
			return "waiting";
		case PassengerWhere::Held:
			return "held at the entrance";
		case PassengerWhere::OnBoard:
			return "on board";
		case PassengerWhere::Arrived:
			return "arrived";
		case PassengerWhere::GaveUp:
			return "gave up";
		case PassengerWhere::Unknown:
			break;
	}
	return "unknown";
}

MonitoredPassenger monitoredPassenger(const SimulationRun& run, const Passenger& passenger, int clock, const vector<string>& trainNames) {
	MonitoredPassenger monitored;
	monitored.id = passenger.ID;
	monitored.name = run.passengerNames.of(passenger.ID);
	monitored.historyKept = run.passengerHistory.enabled();
	const Summary summary = liveSummary(passenger);
	monitored.where = summary.where;
	monitored.origin = string(summary.origin);
	monitored.destination = string(summary.destination);
	monitored.station = string(summary.station);
	monitored.train = string(summary.train);
	monitored.leftBehind = summary.leftBehind;
	if (summary.where == PassengerWhere::Waiting || summary.where == PassengerWhere::Held)
		monitored.platform = string(known(passenger.Current_WaitingStationPlatformID));
	else if (summary.where == PassengerWhere::Arrived || summary.where == PassengerWhere::GaveUp)
		monitored.platform = string(known(passenger.PlatformExitedTheNetworkID));
	const pair<const Journey*, int> journey = journeyOfTheMoment(passenger);
	if (journey.first != nullptr) {
		monitored.activity = passengerActivityWords(journey.first->Activity);
		if (journey.first->IsJourneyStarted && journey.first->Actual_Departure_Time >= 0)
			monitored.entered = static_cast<int>(journey.first->Actual_Departure_Time);
		if (journey.first->IsJourneyCompleted && journey.first->Actual_Arrival_Time >= 0)
			monitored.arrived = static_cast<int>(journey.first->Actual_Arrival_Time);
	}
	for (const PassengerEvent& event : run.passengerHistory.eventsOf(passenger.ListIndex, clock))
		monitored.events.push_back(run.passengerHistory.view(event, trainNames));
	if (journey.first == nullptr)
		return monitored;
	fillPlan(monitored, journey.second);
	if (monitored.firstPlanArrival < 0 && journey.first->FirstPlanArrival >= 0)
		monitored.firstPlanArrival = journey.first->FirstPlanArrival;
	// Without a history, the legs that the run holds, with the times that the scene gives them.
	if (monitored.legs.empty())
		for (const Trip& trip : journey.first->Trips)
			monitored.legs.push_back({string(known(trip.TrainServiceDescription)), string(known(trip.Dep_Station_ID)), string(known(trip.Arr_Station_ID)),
				trip.Planned_Departure_Time >= 0 ? trip.Planned_Departure_Time : -1, trip.Planned_Arrival_Time >= 0 ? trip.Planned_Arrival_Time : -1, -1, -1});
	return monitored;
}

MonitoredPassenger monitoredPassenger(const CompletedPassengerHistory& completed, const string& id, int clock) {
	MonitoredPassenger monitored;
	monitored.id = id;
	const int64_t found = completed.placeOf(id);
	if (found < 0)
		return monitored;
	const auto place = static_cast<uint32_t>(found);
	monitored.name = completed.passengerNames.of(id);
	const PassengerHistory& history = completed.history;
	monitored.historyKept = history.enabled();
	const EventState state = stateFromEvents(history, place, clock);
	monitored.where = state.where;
	if (state.place >= 0 && static_cast<size_t>(state.place) < history.placeCount()) {
		monitored.station = string(known(history.place(state.place).station));
		monitored.platform = string(known(history.place(state.place).platform));
	}
	if (state.train >= 0 && static_cast<size_t>(state.train) < completed.trainNames.size())
		monitored.train = completed.trainNames[static_cast<size_t>(state.train)];
	monitored.entered = state.entered;
	monitored.arrived = state.arrived;
	monitored.leftBehind = state.leftBehind;
	const int journey = max(state.journey, 0);
	if (const CompletedJourneyFacts* facts = completed.journeyOf(place, journey)) {
		monitored.origin = completed.name(facts->origin);
		monitored.destination = completed.name(facts->destination);
		monitored.activity = completed.name(facts->activity);
	}
	for (const PassengerEvent& event : history.eventsOf(place, clock))
		monitored.events.push_back(history.view(event, completed.trainNames));
	fillPlan(monitored, journey);
	return monitored;
}

PassengerArrivalForecast passengerArrivalForecast(const MonitoredPassenger& passenger) {
	PassengerArrivalForecast forecast;
	forecast.planned = passenger.firstPlanArrival;
	if (passenger.where == PassengerWhere::Arrived && passenger.arrived >= 0) {
		forecast.predicted = passenger.arrived;
		forecast.actual = true;
	} else if (passenger.where != PassengerWhere::GaveUp && !passenger.legs.empty()) {
		forecast.predicted = passenger.legs.back().predictedArrival;
	}
	return forecast;
}

string signedDurationText(int seconds) {
	if (seconds == 0)
		return "0:00";
	const int magnitude = abs(seconds);
	char text[32];
	if (magnitude >= 3600)
		snprintf(text, sizeof text, "%c%d:%02d:%02d", seconds > 0 ? '+' : '-', magnitude / 3600, magnitude / 60 % 60, magnitude % 60);
	else
		snprintf(text, sizeof text, "%c%d:%02d", seconds > 0 ? '+' : '-', magnitude / 60, magnitude % 60);
	return text;
}

vector<PassengerLegView> legsBefore(const vector<PassengerEventView>& events, size_t planEvent) {
	if (planEvent >= events.size())
		return {};
	for (size_t at = planEvent; at-- > 0;)
		if (events[at].journey == events[planEvent].journey && isPlan(events[at].kind))
			return events[at].legs;
	return {};
}

string passengerHistoryFileName(const string& id) {
	string name = "passenger_" + id + "_history.csv";
	for (char& c : name)
		if (string_view("\\/:*?\"<>|").find(c) != string_view::npos)
			c = '_';
	return name;
}

string passengerHistoryCsv(const MonitoredPassenger& passenger) {
	vector<vector<string>> rows;
	rows.reserve(passenger.events.size());
	for (size_t at = 0; at < passenger.events.size(); ++at) {
		const PassengerEventView& event = passenger.events[at];
		const bool plan = isPlan(event.kind);
		const vector<PassengerLegView> before = plan ? legsBefore(passenger.events, at) : vector<PassengerLegView>();
		rows.push_back({passenger.id, passenger.name, passengerClockText(event.time), passengerEventKindName(event.kind),
			event.reason == PassengerEventReason::None ? string() : passengerEventReasonName(event.reason), event.station, event.platform, event.train,
			plan ? passengerLegsText(event.legs) : string(), before.empty() ? string() : passengerLegsText(before)});
	}
	return csv::makeDocument({"passenger", "name", "time", "event", "reason", "station", "platform", "train", "legs", "legs_before"}, rows);
}

vector<string> passengerStateWords() {
	return {"waiting", "held", "on board", "arrived", "gave up", "no route", "no service", "left behind", "not entered"};
}

PassengerSearchResult findPassengers(const SimulationRun& run, const PassengerQuery& query, size_t limit) {
	PassengerSearchResult result;
	result.query = query;
	const Matcher matcher(query);
	const string* train = query.kind == PassengerQuery::Kind::Train && query.train >= 0 && query.train < static_cast<int>(run.trains.size())
		? &run.trains[static_cast<size_t>(query.train)].trainDescription
		: nullptr;
	if (query.kind == PassengerQuery::Kind::Train && train == nullptr)
		return result;
	for (const Passenger& passenger : run.passengers) {
		const Summary summary = liveSummary(passenger);
		const auto nameOf = [&run, &passenger] { return run.passengerNames.of(passenger.ID); };
		if (matcher.matches(passenger.ID, summary, train != nullptr && summary.train == *train, nameOf))
			addMatch(result, limit, passenger.ID, nameOf(), summary);
	}
	return result;
}

PassengerSearchResult findPassengers(const CompletedPassengerHistory& completed, const PassengerQuery& query, int clock, size_t limit) {
	PassengerSearchResult result;
	result.query = query;
	const PassengerHistory& history = completed.history;
	if (!history.enabled()) {
		result.historyMissing = true;
		return result;
	}
	// As for a run, a train query names a train of the run.
	if (query.kind == PassengerQuery::Kind::Train && (query.train < 0 || static_cast<size_t>(query.train) >= completed.trainNames.size()))
		return result;
	const Matcher matcher(query);
	for (size_t at = 0; at < completed.passengerIds.size(); ++at) {
		const auto place = static_cast<uint32_t>(at);
		const EventState state = stateFromEvents(history, place, clock);
		Summary summary;
		summary.where = state.where;
		summary.leftBehind = state.leftBehind;
		if (state.place >= 0 && static_cast<size_t>(state.place) < history.placeCount())
			summary.station = known(history.place(state.place).station);
		if (state.train >= 0 && static_cast<size_t>(state.train) < completed.trainNames.size())
			summary.train = completed.trainNames[static_cast<size_t>(state.train)];
		if (const CompletedJourneyFacts* facts = completed.journeyOf(place, max(state.journey, 0))) {
			summary.origin = completed.name(facts->origin);
			summary.destination = completed.name(facts->destination);
		}
		const string& id = completed.passengerIds[at];
		const auto nameOf = [&completed, &id] { return completed.passengerNames.of(id); };
		if (matcher.matches(id, summary, state.train == query.train, nameOf))
			addMatch(result, limit, id, nameOf(), summary);
	}
	return result;
}
