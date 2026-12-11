#include "simulation/PassengerHistory.h"
#include "simulation/Passengers.h"
#include <algorithm>
#include <cstdio>
#include <limits>

using namespace std;

const char* passengerEventKindName(PassengerEventKind kind) {
	switch (kind) {
		case PassengerEventKind::Entered:
			return "entered";
		case PassengerEventKind::Planned:
			return "planned";
		case PassengerEventKind::Waiting:
			return "waiting";
		case PassengerEventKind::Held:
			return "held";
		case PassengerEventKind::Admitted:
			return "admitted";
		case PassengerEventKind::Refused:
			return "refused";
		case PassengerEventKind::Missed:
			return "missed";
		case PassengerEventKind::Replanned:
			return "replanned";
		case PassengerEventKind::Switched:
			return "switched";
		case PassengerEventKind::Boarded:
			return "boarded";
		case PassengerEventKind::Alighted:
			return "alighted";
		case PassengerEventKind::Changed:
			return "changed";
		case PassengerEventKind::SetDown:
			return "set_down";
		case PassengerEventKind::Arrived:
			return "arrived";
		case PassengerEventKind::GaveUp:
			break;
	}
	return "gave_up";
}

const char* passengerEventReasonName(PassengerEventReason reason) {
	switch (reason) {
		case PassengerEventReason::FirstPlan:
			return "first_plan";
		case PassengerEventReason::TrainFull:
			return "train_full";
		case PassengerEventReason::DwellShortened:
			return "dwell_shortened";
		case PassengerEventReason::MissedTrain:
			return "missed_train";
		case PassengerEventReason::TrainLate:
			return "train_late";
		case PassengerEventReason::TrainEnded:
			return "train_ended";
		case PassengerEventReason::TrainCancelled:
			return "train_cancelled";
		case PassengerEventReason::NoLongerCalls:
			return "no_longer_calls";
		case PassengerEventReason::DirectTrain:
			return "direct_train";
		case PassengerEventReason::NoRoute:
			return "no_route";
		case PassengerEventReason::TimetableSwitch:
			return "timetable_switch";
		case PassengerEventReason::None:
			break;
	}
	return "-";
}

const char* passengerEventReasonWords(PassengerEventReason reason) {
	switch (reason) {
		case PassengerEventReason::FirstPlan:
			return "first plan";
		case PassengerEventReason::TrainFull:
			return "train full";
		case PassengerEventReason::DwellShortened:
			return "dwell shortened";
		case PassengerEventReason::MissedTrain:
			return "missed train";
		case PassengerEventReason::TrainLate:
			return "train late or slowed";
		case PassengerEventReason::TrainEnded:
			return "train ended its run";
		case PassengerEventReason::TrainCancelled:
			return "train cancelled";
		case PassengerEventReason::NoLongerCalls:
			return "train no longer calls here";
		case PassengerEventReason::DirectTrain:
			return "direct train standing";
		case PassengerEventReason::NoRoute:
			return "no route";
		case PassengerEventReason::TimetableSwitch:
			return "timetable switch announced";
		case PassengerEventReason::None:
			break;
	}
	return "";
}

void PassengerHistory::clear() {
	*this = PassengerHistory();
}

void PassengerHistory::start(size_t passengers, bool on) {
	clear();
	enabled_ = on;
	if (on)
		lastOf_.assign(passengers, kNoEvent);
}

int PassengerHistory::placeIndex(const string& station, const string& platform) {
	string key = station;
	key += '\0';
	key += platform;
	const auto added = placeIndices_.try_emplace(std::move(key), static_cast<int>(places_.size()));
	if (added.second)
		places_.push_back({station, platform});
	return added.first->second;
}

void PassengerHistory::record(const Passenger& passenger, PassengerEventKind kind, PassengerEventReason reason, int time, const string& station,
	const string& platform, int train, const vector<PassengerLegRecord>& legs) {
	if (!enabled_ || events_.size() >= kNoEvent)
		return;
	PassengerEvent event;
	event.time = time;
	event.passenger = passenger.ListIndex;
	event.kind = kind;
	event.reason = reason;
	event.train = train;
	event.place = station.empty() || isNoneId(station) ? -1 : placeIndex(station, platform);
	uint16_t journey = 0;
	for (const Journey& candidate : passenger.Journeys) {
		if (candidate.ID == passenger.current_JourneyID || journey == numeric_limits<uint16_t>::max())
			break;
		++journey;
	}
	event.journey = journey;
	event.firstLeg = static_cast<uint32_t>(legs_.size());
	event.legCount = static_cast<uint8_t>(min<size_t>(legs.size(), numeric_limits<uint8_t>::max()));
	legs_.insert(legs_.end(), legs.begin(), next(legs.begin(), event.legCount));
	if (event.passenger >= lastOf_.size())
		lastOf_.resize(static_cast<size_t>(event.passenger) + 1, kNoEvent);
	event.previous = lastOf_[event.passenger];
	lastOf_[event.passenger] = static_cast<uint32_t>(events_.size());
	events_.push_back(event);
}

vector<PassengerEvent> PassengerHistory::eventsOf(uint32_t passenger, int upTo) const {
	vector<PassengerEvent> found;
	if (passenger >= lastOf_.size())
		return found;
	for (uint32_t at = lastOf_[passenger]; at != kNoEvent; at = events_[at].previous)
		if (events_[at].time <= upTo)
			found.push_back(events_[at]);
	reverse(found.begin(), found.end());
	return found;
}

PassengerEventView PassengerHistory::view(const PassengerEvent& event, const vector<string>& trainNames) const {
	const auto trainName = [&trainNames](int train) {
		return train >= 0 && static_cast<size_t>(train) < trainNames.size() ? trainNames[static_cast<size_t>(train)] : string();
	};
	const auto stationOf = [this](int index) { return index >= 0 && static_cast<size_t>(index) < places_.size() ? place(index).station : string(); };
	PassengerEventView text;
	text.time = event.time;
	text.journey = event.journey;
	text.kind = event.kind;
	text.reason = event.reason;
	if (event.place >= 0 && static_cast<size_t>(event.place) < places_.size()) {
		text.station = place(event.place).station;
		text.platform = isNoneId(place(event.place).platform) ? string() : place(event.place).platform;
	}
	text.train = trainName(event.train);
	for (uint32_t leg = event.firstLeg; leg < event.firstLeg + event.legCount && leg < legs_.size(); ++leg) {
		const PassengerLegRecord& record = legs_[leg];
		text.legs.push_back({trainName(record.train), stationOf(record.board), stationOf(record.alight), record.plannedDeparture, record.plannedArrival,
			record.predictedDeparture, record.predictedArrival});
	}
	return text;
}

size_t PassengerHistory::bytes() const {
	size_t total = events_.size() * sizeof(PassengerEvent) + legs_.size() * sizeof(PassengerLegRecord) + lastOf_.capacity() * sizeof(uint32_t);
	for (const PassengerPlace& place : places_)
		total += sizeof(PassengerPlace) + place.station.capacity() + place.platform.capacity();
	return total;
}

void CompletedPassengerHistory::index() {
	byId.resize(passengerIds.size());
	for (size_t i = 0; i < byId.size(); ++i)
		byId[i] = static_cast<uint32_t>(i);
	stable_sort(byId.begin(), byId.end(), [this](uint32_t a, uint32_t b) { return passengerIds[a] < passengerIds[b]; });
}

int64_t CompletedPassengerHistory::placeOf(const string& id) const {
	const auto at = lower_bound(byId.begin(), byId.end(), id, [this](uint32_t place, const string& value) { return passengerIds[place] < value; });
	return at == byId.end() || passengerIds[*at] != id ? -1 : static_cast<int64_t>(*at);
}

const CompletedJourneyFacts* CompletedPassengerHistory::journeyOf(uint32_t passenger, int journey) const {
	if (journey < 0 || static_cast<size_t>(passenger) + 1 >= firstJourney.size())
		return nullptr;
	const size_t at = firstJourney[passenger] + static_cast<size_t>(journey);
	return at < firstJourney[static_cast<size_t>(passenger) + 1] && at < journeys.size() ? &journeys[at] : nullptr;
}

const string& CompletedPassengerHistory::name(int32_t index) const {
	static const string none;
	return index >= 0 && static_cast<size_t>(index) < names.size() ? names[static_cast<size_t>(index)] : none;
}

vector<PassengerEventView> CompletedPassengerHistory::eventsOf(const string& id, int upTo) const {
	vector<PassengerEventView> found;
	const int64_t place = placeOf(id);
	if (place < 0)
		return found;
	for (const PassengerEvent& event : history.eventsOf(static_cast<uint32_t>(place), upTo))
		found.push_back(history.view(event, trainNames));
	return found;
}

string passengerClockText(int seconds) {
	if (seconds < 0)
		return "-";
	char text[32];
	snprintf(text, sizeof text, "%02d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
	return text;
}

namespace {
// The opening words of an event.
const char* verbOf(PassengerEventKind kind) {
	switch (kind) {
		case PassengerEventKind::Entered:
			return "Entered";
		case PassengerEventKind::Planned:
			return "Planned";
		case PassengerEventKind::Waiting:
			return "Waiting for";
		case PassengerEventKind::Held:
			return "Kept off the full platform";
		case PassengerEventKind::Admitted:
			return "Let onto the platform";
		case PassengerEventKind::Refused:
			return "Refused by";
		case PassengerEventKind::Missed:
			return "Missed";
		case PassengerEventKind::Replanned:
			return "Planned again";
		case PassengerEventKind::Switched:
			return "Switched plan";
		case PassengerEventKind::Boarded:
			return "Boarded";
		case PassengerEventKind::Alighted:
			return "Left";
		case PassengerEventKind::Changed:
			return "Changed from";
		case PassengerEventKind::SetDown:
			return "Set down by";
		case PassengerEventKind::Arrived:
			return "Arrived";
		case PassengerEventKind::GaveUp:
			break;
	}
	return "Gave up";
}

bool isPlan(PassengerEventKind kind) {
	return kind == PassengerEventKind::Planned || kind == PassengerEventKind::Replanned || kind == PassengerEventKind::Switched;
}
} // namespace

string describePassengerEvent(const PassengerEventView& event) {
	// A passenger with no train to the destination waits for none.
	const bool forNone = event.kind == PassengerEventKind::Waiting && event.train.empty();
	string text = passengerClockText(event.time) + " " + (forNone ? "Waiting" : verbOf(event.kind));
	if (!event.train.empty())
		text += " " + event.train;
	if (!event.station.empty())
		text += " at " + event.station;
	if (event.reason != PassengerEventReason::None && event.reason != PassengerEventReason::FirstPlan)
		text += string(" (") + passengerEventReasonWords(event.reason) + ")";
	return text;
}

PassengerJourneyNote passengerJourneyNote(const vector<PassengerEventView>& events) {
	PassengerJourneyNote note;
	const vector<PassengerLegView>* plan = nullptr;
	for (const PassengerEventView& event : events) {
		if (isPlan(event.kind))
			plan = &event.legs;
		if (event.kind == PassengerEventKind::Waiting || event.kind == PassengerEventKind::Boarded)
			note.nextTrain = event.train;
		else if (event.kind != PassengerEventKind::Refused && event.kind != PassengerEventKind::Entered && event.kind != PassengerEventKind::Held
			&& event.kind != PassengerEventKind::Admitted && !isPlan(event.kind))
			note.nextTrain.clear();
	}
	if (plan != nullptr && !note.nextTrain.empty()) {
		const auto leg = find_if(plan->begin(), plan->end(), [&note](const PassengerLegView& value) { return value.train == note.nextTrain; });
		if (leg != plan->end())
			note.nextDestination = leg->to;
	}
	if (!events.empty())
		note.lastEvent = describePassengerEvent(events.back());
	return note;
}

string passengerLegsText(const vector<PassengerLegView>& legs) {
	if (legs.empty())
		return "-";
	string text;
	for (const PassengerLegView& leg : legs) {
		if (!text.empty())
			text += "|";
		text += leg.train + ":" + leg.from + ">" + leg.to + " " + passengerClockText(leg.plannedDeparture) + "-" + passengerClockText(leg.plannedArrival);
		if (leg.predictedDeparture != leg.plannedDeparture || leg.predictedArrival != leg.plannedArrival)
			text += " (" + passengerClockText(leg.predictedDeparture) + "-" + passengerClockText(leg.predictedArrival) + ")";
	}
	return text;
}
