#include "simulation/PassengerFlow.h"
#include "simulation/DispatchMeasures.h"
#include "simulation/GuiSimulationSnapshot.h"
#include "simulation/PassengerJourneys.h"
#include "simulation/PassengerRouting.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <optional>
#include <set>

using namespace std;

namespace {
bool isWaitingOnPlatform(const Passenger& p) {
	return p.IsIntheNetwork && p.CurrentStatus == PassengerStatus::OnPlatform;
}

bool isHeldAtEntrance(const Passenger& p) {
	return p.IsIntheNetwork && p.CurrentStatus == PassengerStatus::HeldAtEntrance;
}

// The journey the passenger is currently on, or null.
Journey* activeJourneyOf(Passenger& p) {
	for (Journey& journey : p.Journeys)
		if (journey.ID == p.current_JourneyID && !journey.isFinished())
			return &journey;
	return nullptr;
}

// Calls emit(departureTime) for each trip that the waiting passenger waits for: the active trip of each journey with the ID of the
// active journey. It is the time from which the passenger waits for the train of the trip. For a journey that waits with no train
// to the destination it is the start of that wait.
template <class Emit>
void forEachWaitingTrip(const Passenger& p, Emit&& emit) {
	for (const Journey& journey : p.Journeys) {
		if (journey.ID != p.current_JourneyID)
			continue;
		if (journey.waitsWithoutService()) {
			emit(static_cast<double>(journey.NoServiceSince));
			continue;
		}
		const auto activetrip = std::find_if(journey.Trips.begin(), journey.Trips.end(),
			[&p](const Trip& trip) { return trip.TripID == p.current_TripID; });
		if (activetrip != journey.Trips.end())
			emit(activetrip->Actual_Departure_Time);
	}
}

// The arrival delay of a trip that ended: its arrival less its planned arrival, or 0 when the timetable has no planned arrival at the
// stop where it ended.
int tripArrivalDelay(const Trip& trip) {
	return trip.Planned_Arrival_Time == -9999 ? 0 : trip.Actual_Arrival_Time - trip.Planned_Arrival_Time;
}

// The time of the first journey of the passenger to start that is not completed, or none. The passenger enters the network when
// the time has come.
std::optional<double> nextJourneyStart(const Passenger& p) {
	std::optional<double> earliest;
	for (const Journey& journey : p.Journeys) {
		if (!journey.isFinished() && (!earliest || journey.Actual_Planned_Departure_Time < *earliest))
			earliest = journey.Actual_Planned_Departure_Time;
	}
	return earliest;
}

std::uint64_t pairKey(int first, int second) {
	return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(first)) << 32) | static_cast<std::uint32_t>(second);
}
} // namespace

bool PassengerFlow::Waiter::operator<(const Waiter& other) const {
	if (since < other.since)
		return true;
	if (other.since < since)
		return false;
	return position != other.position ? position < other.position : leg < other.leg;
}

int PassengerFlow::idOf(const string& name) {
	const auto added = ids_.try_emplace(name, static_cast<int>(ids_.size()));
	if (added.second)
		idNames_.push_back(name);
	return added.first->second;
}

// The arrival station of the active journey of the passenger, the first journey with the ID of the active one, or -1.
int PassengerFlow::destinationOf(const Passenger& passenger) {
	const auto journey = std::find_if(passenger.Journeys.begin(), passenger.Journeys.end(),
		[&passenger](const Journey& value) { return value.ID == passenger.current_JourneyID; });
	return journey != passenger.Journeys.end() && !journey->Arr_Station_ID.empty() ? idOf(journey->Arr_Station_ID) : -1;
}

int PassengerFlow::findId(const string& name) const {
	const auto found = ids_.find(name);
	return found == ids_.end() ? -1 : found->second;
}

int PassengerFlow::platformKey(const string& stationId, const string& platformId) {
	const auto added = platformKeys_.try_emplace({stationId, platformId}, static_cast<int>(queues_.size()));
	if (added.second) {
		queues_.emplace_back();
		platformIds_.emplace_back(stationId, platformId);
	}
	return added.first->second;
}

int PassengerFlow::findPlatformKey(const string& stationId, const string& platformId) const {
	const auto found = platformKeys_.find({stationId, platformId});
	return found == platformKeys_.end() ? -1 : found->second;
}

void PassengerFlow::clear() {
	*this = PassengerFlow();
}

void PassengerFlow::build(list<Passenger>& passengers) {
	clear();
	source_ = &passengers;
	count_ = passengers.size();
	passengers_.reserve(count_);
	for (Passenger& passenger : passengers) {
		passenger.ListIndex = static_cast<std::uint32_t>(passengers_.size());
		passengers_.push_back(&passenger);
	}
	registrations_.resize(count_);
	for (int position = 0; position < static_cast<int>(count_); ++position) {
		registerState(position);
		if (!passengers_[static_cast<std::size_t>(position)]->IsIntheNetwork) {
			if (const auto due = nextJourneyStart(*passengers_[static_cast<std::size_t>(position)]))
				journeyStarts_.push_back({*due, position});
		}
	}
	std::make_heap(journeyStarts_.begin(), journeyStarts_.end(), std::greater<JourneyStart>());
}

bool PassengerFlow::covers(const list<Passenger>& passengers) const {
	return source_ == &passengers && count_ == passengers.size();
}

void PassengerFlow::markDirty(int platform) {
	PlatformQueues& queue = queues_[static_cast<std::size_t>(platform)];
	if (!queue.dirty) {
		queue.dirty = true;
		dirtyPlatforms_.push_back(platform);
	}
}

void PassengerFlow::registerState(int position) {
	const Passenger& p = *passengers_[static_cast<std::size_t>(position)];
	Registration& registration = registrations_[static_cast<std::size_t>(position)];
	if (isWaitingOnPlatform(p)) {
		registration.kind = Kind::Waiting;
		registration.first = platformKey(p.Current_WaitingStationID, p.Current_WaitingStationPlatformID);
		PlatformQueues& queue = queues_[static_cast<std::size_t>(registration.first)];
		registration.group = p.waitingGroup();
		++queue.groups[registration.group];
		if (registration.group == PassengerWait::NoService) {
			registerWithoutService(position, registration, queue);
			return;
		}
		registration.second = idOf(p.Current_Train_To_Wait);
		const auto known = queue.byTrain.find(registration.second);
		registration.refused = p.TrainThatRefusedBoarding == p.Current_Train_To_Wait
			&& p.StopThatRefusedBoarding == (known == queue.byTrain.end() ? -1 : known->second.call);
		queue.count++;
		int leg = 0;
		registration.destination = destinationOf(p);
		forEachWaitingTrip(p, [&](double since) {
			registration.waiters.push_back({since, position, leg++});
			TrainQueue& line = queue.byTrain[registration.second];
			line.all.insert(registration.waiters.back());
			if (!registration.refused)
				line.notRefused.insert(registration.waiters.back());
		});
		if (registration.destination >= 0 && !registration.waiters.empty())
			queue.byDestination[registration.destination] += static_cast<int>(registration.waiters.size());
		markDirty(registration.first);
	} else if (p.CurrentStatus == PassengerStatus::OnBoard) {
		registration.kind = Kind::OnBoard;
		registration.first = idOf(p.Current_Train_Boarded);
		registration.second = idOf(p.Current_Arrival_Station);
		onBoard_[pairKey(registration.first, registration.second)].push_back(position);
	} else if (isHeldAtEntrance(p)) {
		registration.kind = Kind::Held;
		registration.first = platformKey(p.Current_WaitingStationID, p.Current_WaitingStationPlatformID);
		registration.second = idOf(p.Current_Train_To_Wait);
		PlatformQueues& queue = queues_[static_cast<std::size_t>(registration.first)];
		queue.held.push_back(position);
		registration.heldEntry = std::prev(queue.held.end());
		++totalHeld_;
		followHeldWithoutService(position);
		markDirty(registration.first);
	}
}

void PassengerFlow::registerWithoutService(int position, Registration& registration, PlatformQueues& queue) {
	const Passenger& p = *passengers_[static_cast<std::size_t>(position)];
	registration.destination = destinationOf(p);
	int leg = 0;
	forEachWaitingTrip(p, [&](double since) {
		registration.waiters.push_back({since, position, leg++});
		queue.noService.insert(registration.waiters.back());
	});
	queue.count++;
	if (registration.destination >= 0 && !registration.waiters.empty())
		queue.byDestination[registration.destination] += static_cast<int>(registration.waiters.size());
	noService_.insert(position);
	markDirty(registration.first);
}

void PassengerFlow::unregister(int position) {
	Registration& registration = registrations_[static_cast<std::size_t>(position)];
	if (registration.kind == Kind::Waiting) {
		PlatformQueues& queue = queues_[static_cast<std::size_t>(registration.first)];
		queue.count--;
		--queue.groups[registration.group];
		if (registration.destination >= 0 && !registration.waiters.empty()) {
			const auto going = queue.byDestination.find(registration.destination);
			going->second -= static_cast<int>(registration.waiters.size());
			if (going->second <= 0)
				queue.byDestination.erase(going);
		}
		if (registration.group == PassengerWait::NoService) {
			for (const Waiter& waiter : registration.waiters)
				queue.noService.erase(waiter);
			noService_.erase(position);
			markDirty(registration.first);
			registration = Registration();
			return;
		}
		// A passenger whose journey has no trip for the train is counted on the platform but has no place in a queue.
		const auto waiting = queue.byTrain.find(registration.second);
		if (waiting != queue.byTrain.end()) {
			for (const Waiter& waiter : registration.waiters) {
				waiting->second.all.erase(waiter);
				waiting->second.notRefused.erase(waiter);
			}
			if (waiting->second.all.empty())
				queue.byTrain.erase(waiting);
		}
		markDirty(registration.first);
	} else if (registration.kind == Kind::OnBoard) {
		std::vector<int>& bucket = onBoard_[pairKey(registration.first, registration.second)];
		bucket.erase(std::find(bucket.begin(), bucket.end(), position));
	} else if (registration.kind == Kind::Held) {
		PlatformQueues& queue = queues_[static_cast<std::size_t>(registration.first)];
		queue.held.erase(registration.heldEntry);
		--totalHeld_;
		noService_.erase(position);
		markDirty(registration.first);
	}
	registration = Registration();
}

void PassengerFlow::placed(int position) {
	unregister(position);
	registerState(position);
}

void PassengerFlow::scheduleJourneyStart(int position) {
	const Passenger& p = *passengers_[static_cast<std::size_t>(position)];
	if (p.IsIntheNetwork)
		return;
	if (const auto due = nextJourneyStart(p)) {
		journeyStarts_.push_back({*due, position});
		std::push_heap(journeyStarts_.begin(), journeyStarts_.end(), std::greater<JourneyStart>());
	}
}

void PassengerFlow::alighted(int position) {
	placed(position);
	scheduleJourneyStart(position);
}

void PassengerFlow::startDueJourneys(int now, const std::function<void(int position)>& onStarted) {
	lastTime_ = now;
	while (!journeyStarts_.empty() && journeyStarts_.front().due <= now) {
		const int position = journeyStarts_.front().position;
		std::pop_heap(journeyStarts_.begin(), journeyStarts_.end(), std::greater<JourneyStart>());
		journeyStarts_.pop_back();
		Passenger& passenger = *passengers_[static_cast<std::size_t>(position)];
		passenger.checkJourneyStart(now);
		if (onStarted && passenger.IsIntheNetwork)
			onStarted(position);
		placed(position);
		// A passenger whose journey found no route is outside the network again, with the next journey to start.
		if (!passenger.IsIntheNetwork)
			scheduleJourneyStart(position);
	}
}

int PassengerFlow::waitingCount(const string& stationId, const string& platformId) const {
	const int key = findPlatformKey(stationId, platformId);
	return key < 0 ? 0 : queues_[static_cast<std::size_t>(key)].count;
}

int PassengerFlow::heldCount(const string& stationId, const string& platformId) const {
	return heldCount(findPlatformKey(stationId, platformId));
}

int PassengerFlow::heldCount(int platform) const {
	if (platform < 0 || static_cast<std::size_t>(platform) >= queues_.size())
		return 0;
	return static_cast<int>(queues_[static_cast<std::size_t>(platform)].held.size());
}

std::optional<int> PassengerFlow::nextHeld(int platform) const {
	if (platform < 0 || static_cast<std::size_t>(platform) >= queues_.size())
		return std::nullopt;
	const std::list<int>& held = queues_[static_cast<std::size_t>(platform)].held;
	return held.empty() ? std::nullopt : std::optional<int>(held.front());
}

void PassengerFlow::updateHeldTrain(int position) {
	const Passenger& p = *passengers_[static_cast<std::size_t>(position)];
	Registration& registration = registrations_[static_cast<std::size_t>(position)];
	if (registration.kind != Kind::Held)
		return;
	registration.second = idOf(p.Current_Train_To_Wait);
	followHeldWithoutService(position);
}

void PassengerFlow::followHeldWithoutService(int position) {
	// A held passenger with no train to the destination waits at the entrance; it plans again and gives up like those on the platform.
	const Journey* const journey = activeJourneyOf(*passengers_[static_cast<std::size_t>(position)]);
	if (journey != nullptr && journey->waitsWithoutService())
		noService_.insert(position);
	else
		noService_.erase(position);
}

std::vector<int> PassengerFlow::platformsWithHeld() const {
	std::vector<int> result;
	if (totalHeld_ <= 0)
		return result;
	for (std::size_t i = 0; i < queues_.size(); ++i)
		if (!queues_[i].held.empty())
			result.push_back(static_cast<int>(i));
	return result;
}

PassengerWait::Counts PassengerFlow::waitingGroups(const string& stationId, const string& platformId) const {
	const int key = findPlatformKey(stationId, platformId);
	return key < 0 ? PassengerWait::Counts{} : queues_[static_cast<std::size_t>(key)].groups;
}

std::vector<int> PassengerFlow::waitingWithoutService() const {
	return std::vector<int>(noService_.begin(), noService_.end());
}

std::vector<int> PassengerFlow::waitingWithoutServiceAt(const string& stationId) const {
	std::vector<int> positions;
	for (std::size_t i = 0; i < queues_.size(); ++i) {
		if (platformIds_[i].first != stationId)
			continue;
		for (const Waiter& waiter : queues_[i].noService)
			positions.push_back(waiter.position);
		for (const int position : queues_[i].held)
			if (noService_.count(position) > 0)
				positions.push_back(position);
	}
	std::sort(positions.begin(), positions.end());
	positions.erase(std::unique(positions.begin(), positions.end()), positions.end());
	return positions;
}

std::optional<PassengerFlow::Waiter> PassengerFlow::nextWaiter(int platform, int train, const std::optional<Waiter>& after, bool onlyNotRefused) const {
	if (platform < 0 || train < 0)
		return std::nullopt;
	const PlatformQueues& queue = queues_[static_cast<std::size_t>(platform)];
	const auto line = queue.byTrain.find(train);
	if (line == queue.byTrain.end())
		return std::nullopt;
	const std::set<Waiter>& waiting = onlyNotRefused ? line->second.notRefused : line->second.all;
	const auto next = after ? waiting.upper_bound(*after) : waiting.begin();
	return next == waiting.end() ? std::nullopt : std::optional<Waiter>(*next);
}

void PassengerFlow::refused(int position) {
	Registration& registration = registrations_[static_cast<std::size_t>(position)];
	registration.refused = true;
	if (registration.kind != Kind::Waiting)
		return;
	const auto line = queues_[static_cast<std::size_t>(registration.first)].byTrain.find(registration.second);
	for (const Waiter& waiter : registration.waiters)
		line->second.notRefused.erase(waiter);
}

void PassengerFlow::beginCall(int platform, int train, int call) {
	if (platform < 0 || train < 0)
		return;
	const auto line = queues_[static_cast<std::size_t>(platform)].byTrain.find(train);
	if (line == queues_[static_cast<std::size_t>(platform)].byTrain.end() || line->second.call == call)
		return;
	line->second.call = call;
	for (const Waiter& waiter : line->second.all) {
		registrations_[static_cast<std::size_t>(waiter.position)].refused = false;
		line->second.notRefused.insert(waiter);
	}
}

std::vector<int> PassengerFlow::waitingFor(int platform, int train) const {
	std::vector<int> positions;
	if (platform < 0 || train < 0 || static_cast<std::size_t>(platform) >= queues_.size())
		return positions;
	const PlatformQueues& queue = queues_[static_cast<std::size_t>(platform)];
	std::set<int> seen;
	const auto line = queue.byTrain.find(train);
	if (line != queue.byTrain.end()) {
		for (const Waiter& waiter : line->second.all)
			if (seen.insert(waiter.position).second)
				positions.push_back(waiter.position);
	}
	for (const int position : queue.held)
		if (registrations_[static_cast<std::size_t>(position)].second == train && seen.insert(position).second)
			positions.push_back(position);
	return positions;
}

std::vector<int> PassengerFlow::waitingAt(int platform) const {
	std::vector<int> positions;
	if (platform < 0 || static_cast<std::size_t>(platform) >= queues_.size())
		return positions;
	std::set<int> seen;
	for (const auto& [train, line] : queues_[static_cast<std::size_t>(platform)].byTrain)
		for (const Waiter& waiter : line.all)
			if (seen.insert(waiter.position).second)
				positions.push_back(waiter.position);
	return positions;
}

std::vector<int> PassengerFlow::waitingForTrainsAt(const string& stationId) const {
	std::vector<int> positions;
	for (std::size_t i = 0; i < queues_.size(); ++i)
		if (platformIds_[i].first == stationId) {
			const std::vector<int> waiting = waitingAt(static_cast<int>(i));
			positions.insert(positions.end(), waiting.begin(), waiting.end());
		}
	std::sort(positions.begin(), positions.end());
	positions.erase(std::unique(positions.begin(), positions.end()), positions.end());
	return positions;
}

std::vector<int> PassengerFlow::onBoard(const string& train) const {
	std::vector<int> positions;
	const int trainId = findId(train);
	if (trainId < 0)
		return positions;
	for (const auto& [key, bucket] : onBoard_)
		if (static_cast<std::uint32_t>(key >> 32) == static_cast<std::uint32_t>(trainId))
			positions.insert(positions.end(), bucket.begin(), bucket.end());
	std::sort(positions.begin(), positions.end());
	return positions;
}

std::vector<int> PassengerFlow::onBoardArrivingAt(const string& train, const string& station) const {
	const auto found = onBoard_.find(pairKey(findId(train), findId(station)));
	return found == onBoard_.end() ? std::vector<int>{} : found->second;
}

std::vector<int> PassengerFlow::takeAllOnBoard(const string& train) {
	std::vector<int> positions;
	const int trainId = findId(train);
	if (trainId < 0)
		return positions;
	for (auto bucket = onBoard_.begin(); bucket != onBoard_.end();) {
		if (static_cast<std::uint32_t>(bucket->first >> 32) != static_cast<std::uint32_t>(trainId)) {
			++bucket;
			continue;
		}
		positions.insert(positions.end(), bucket->second.begin(), bucket->second.end());
		bucket = onBoard_.erase(bucket);
	}
	for (const int position : positions)
		registrations_[static_cast<std::size_t>(position)] = Registration();
	std::sort(positions.begin(), positions.end());
	return positions;
}

std::vector<int> PassengerFlow::takeOnBoardArrivingAt(const string& train, const string& station) {
	const int trainId = findId(train);
	const int stationId = findId(station);
	if (trainId < 0 || stationId < 0)
		return {};
	const auto found = onBoard_.find(pairKey(trainId, stationId));
	if (found == onBoard_.end())
		return {};
	std::vector<int> positions = std::move(found->second);
	onBoard_.erase(found);
	for (const int position : positions)
		registrations_[static_cast<std::size_t>(position)] = Registration();
	std::sort(positions.begin(), positions.end());
	return positions;
}

WaitingAtPlatform PassengerFlow::listFor(int platform, std::size_t limit) const {
	const PlatformQueues& queue = queues_[static_cast<std::size_t>(platform)];
	WaitingAtPlatform waiting;
	waiting.count = queue.count;
	// The first `limit` of all are among the first `limit` of each train.
	std::vector<Waiter> everyone;
	const auto takeFirst = [&everyone, limit](const std::set<Waiter>& line) {
		const std::size_t take = std::min(limit, line.size());
		everyone.insert(everyone.end(), line.begin(), std::next(line.begin(), static_cast<std::ptrdiff_t>(take)));
	};
	for (const auto& train : queue.byTrain)
		takeFirst(train.second.all);
	takeFirst(queue.noService);
	std::sort(everyone.begin(), everyone.end());
	if (everyone.size() > limit)
		everyone.resize(limit);
	for (const Waiter& waiter : everyone)
		waiting.passengers.emplace_back(passengers_[static_cast<std::size_t>(waiter.position)]->ID, waiter.since);
	return waiting;
}

WaitingAtPlatform PassengerFlow::waitingAt(const string& stationId, const string& platformId) const {
	const int key = findPlatformKey(stationId, platformId);
	return key < 0 ? WaitingAtPlatform() : listFor(key);
}

std::vector<std::pair<string, int>> PassengerFlow::destinationCounts(const string& stationId, const string& platformId) const {
	std::vector<std::pair<string, int>> counts;
	const int key = findPlatformKey(stationId, platformId);
	if (key < 0)
		return counts;
	for (const auto& [destination, count] : queues_[static_cast<std::size_t>(key)].byDestination)
		counts.emplace_back(idNames_[static_cast<std::size_t>(destination)], count);
	std::sort(counts.begin(), counts.end());
	return counts;
}

void PassengerFlow::attachPlatforms(list<StationPlatform>& platforms) {
	platformsSource_ = &platforms;
	platformsCount_ = platforms.size();
	allPlatforms_.clear();
	platformsByKey_.clear();
	for (StationPlatform& platform : platforms) {
		allPlatforms_.push_back(&platform);
		const int key = platformKey(platform.StationID, platform.ID);
		if (static_cast<std::size_t>(key) >= platformsByKey_.size())
			platformsByKey_.resize(static_cast<std::size_t>(key) + 1);
		platformsByKey_[static_cast<std::size_t>(key)].push_back(&platform);
	}
	allPlatformsStale_ = true;
}

void PassengerFlow::refreshPlatformLists(list<StationPlatform>& platforms) {
	if (platformsSource_ != &platforms || platformsCount_ != platforms.size())
		attachPlatforms(platforms);
	const auto assign = [this](StationPlatform& platform, int key) {
		WaitingAtPlatform waiting = listFor(key, static_cast<std::size_t>(kGuiPlatformPassengerIcons));
		platform.Current_N_Passengers = waiting.count;
		platform.Current_N_Held = heldCount(key);
		platform.Current_List_Pax_On_Platform = std::move(waiting.passengers);
	};
	if (allPlatformsStale_) {
		for (StationPlatform* platform : allPlatforms_)
			assign(*platform, findPlatformKey(platform->StationID, platform->ID));
		allPlatformsStale_ = false;
	} else {
		for (const int key : dirtyPlatforms_) {
			if (static_cast<std::size_t>(key) < platformsByKey_.size())
				for (StationPlatform* platform : platformsByKey_[static_cast<std::size_t>(key)])
					assign(*platform, key);
		}
	}
	for (const int key : dirtyPlatforms_)
		queues_[static_cast<std::size_t>(key)].dirty = false;
	dirtyPlatforms_.clear();
}

namespace {
// The index of the train in the trains of the run.
int indexOfTrain(const SimulationRun& run, const Train& T) {
	return static_cast<int>(&T - run.trains.data());
}

// The passenger p, who is on board of train T, alights at the service stop of T: the trip ends, and the passenger leaves the
// network or waits for the next trip.
void alightPassenger(SimulationRun& run, Passenger& passenger, Train& T, int t, int SimulationStartingTime) {
	Passenger* p = &passenger;
	const double walkingSecondsPerPlatform = run.settings.passengerWalkingSecondsPerPlatform;

	// Update travel information of the alighted passenger
	if (p->Journeys.empty() != 1) {

		for (list<Journey>::iterator j = p->Journeys.begin(); j != p->Journeys.end(); j++) {
			if ((j->ID == p->current_JourneyID) && (j->IsJourneyCompleted == 0)) { // Select the current journey of the passenger if it is not yet completed

				// Defining iterator of the current, the next trip and the last trips of the active journey

				list<Trip>::iterator currenttrip = j->Trips.begin();
				list<Trip>::iterator nexttrip = j->Trips.begin();
				nexttrip++; // if the journey is composed of one signle trip then next trip will concide with Trips.end() iterator
				list<Trip>::iterator LasttripOfJourney = j->Trips.end();
				LasttripOfJourney--; // Selecting the last trip of the active journey list

				// iterate throught the active trips
				while (currenttrip != j->Trips.end()) {
					// if the active trip is found and has the arrival stop where the train T is stopping at
					if ((currenttrip->TripID == p->current_TripID) && (currenttrip->Arr_Station_ID == T.CurrentServiceStop)) {
						// then set the trip as complete and let the passenger get on the platform
						p->current_location_ID = T.CurrentServiceStop;
						currenttrip->Actual_Arrival_Time = t + SimulationStartingTime;
						currenttrip->totalArrivalDelay = tripArrivalDelay(*currenttrip);
						currenttrip->IsTripCompleted = true;

						// if the selected trip is the last trip of the active journey then set that journey j will be completed
						if ((currenttrip->TripID == LasttripOfJourney->TripID) && (currenttrip->Arr_Station_ID == j->Arr_Station_ID)) {
							j->Actual_Arrival_Time = currenttrip->Actual_Arrival_Time;
							// The delay of the last leg, unless the journey was planned again: then it is measured against the arrival
							// of its first plan, because the planned arrival of the last leg is that of the replacement train.
							j->totalJourneyArrivalDelay = j->arrivalDelay(currenttrip->Actual_Arrival_Time, currenttrip->totalArrivalDelay);

							j->IsJourneyCompleted = true;
							j->Outcome = JourneyOutcome::Completed;
							run.passengerHistory.record(*p, PassengerEventKind::Arrived, PassengerEventReason::None, t + SimulationStartingTime, T.CurrentServiceStop, T.CurrentServiceStopPlatform, indexOfTrain(run, T));
							p->current_location_ID = T.CurrentServiceStop;
							p->IsIntheNetwork = false; // The passenger is selected and sent out of the simulation as the journey is ended
							p->TimeExitedTheNetwork = currenttrip->Actual_Arrival_Time;
							p->StationExitedTheNetworkID = currenttrip->Arr_Station_ID;
							p->PlatformExitedTheNetworkID = currenttrip->Arr_Station_Platform_ID;
							p->CurrentStatus = PassengerStatus::Outside;
							p->current_TripID = kNoneId;
							p->current_JourneyID = kNoneId;
							p->Current_Train_Boarded = kNoneId;
							p->Current_Arrival_Station = kNoneId;
							p->Current_Arrival_Platform = kNoneId;

						}

						else { // else if the selected trip is not the last trip of the journey then it means that the passenger will need to transfer and take another trip to complete its journey
							// computing the actual and planned arrival times of the current trip as well as its Total arrival delay
							currenttrip->Actual_Arrival_Time = t + SimulationStartingTime;
							currenttrip->totalArrivalDelay = tripArrivalDelay(*currenttrip);
							currenttrip->IsTripCompleted = true;
							run.passengerHistory.record(*p, PassengerEventKind::Changed, PassengerEventReason::None, t + SimulationStartingTime, T.CurrentServiceStop, T.CurrentServiceStopPlatform, indexOfTrain(run, T));

							p->current_TripID = nexttrip->TripID;
							p->CurrentStatus = PassengerStatus::OnPlatform;
							p->Current_WaitingStationID = T.CurrentServiceStop;
							p->current_location_ID = T.CurrentServiceStop;
							// The passenger waits for the next train on the platform where that train stops, or on the
							// arrival platform when the next trip has none.
							p->Current_WaitingStationPlatformID = !isNoneId(nexttrip->Dep_Station_Platform_ID)
								? nexttrip->Dep_Station_Platform_ID.str()
								: T.CurrentServiceStopPlatform;
							p->Current_Train_Boarded = kNoneId;
							p->Current_Train_To_Wait = nexttrip->TrainServiceDescription;
							p->Current_Arrival_Station = nexttrip->Arr_Station_ID;
							p->Current_Arrival_Platform = nexttrip->Arr_Station_Platform_ID;

							// check that the waiting station of the trip is the same as the one departure station of teh nexttripID
							if (p->Current_WaitingStationID != nexttrip->Dep_Station_ID) {
								EG_LOG(SimPax, Warning) << "Warning: Passenger " << p->ID << "will depart from a station different than the one planned for active trip " << p->current_TripID << " in journey " << p->current_JourneyID << "\n";
							} else {
								// if the arrival station of teh previous trip is the same as the departure station of the next trip then check whether the passenger is waiting at the scheduled platform
								// Set first of all that the next trip has started
								nexttrip->IsTripStarted = true;
								// The walk between the platforms is the one the routing plans (an unknown platform number needs none).
								const double Walkingtime = passenger_routing::walkingSeconds(T.currentServiceStopPlatformNumber, nexttrip->depPlatformNumber, walkingSecondsPerPlatform);
								nexttrip->Actual_Departure_Time = static_cast<int>(t + SimulationStartingTime + Walkingtime);
								j->Walkingtime = j->Walkingtime + Walkingtime;
							}
						}
						break; // break the while loop on trips
					}
					currenttrip++;
					// Advance the iterator nexttrip only if the next current trip is not the last trip of the journey, otherwise an exeption is thrown because of exceeding elements in the trip list
					if (currenttrip != LasttripOfJourney) {
						nexttrip++;
					}
				}
				break; // break the for loop over the journeys once the active one has been identified
			}
		}
	}
}

// Lets the passengers on board of T whose trip ends at its service stop alight, in the order of the passenger list. Returns their number.
int alightPassengers(PassengerFlow& flow, SimulationRun& run, Train& T, int t, int SimulationStartingTime) {
	const std::vector<int> alighting = flow.takeOnBoardArrivingAt(T.trainDescription, T.CurrentServiceStop);
	for (const int position : alighting) {
		T.Current_OnBoard_Passengers--; // the passenger leaves the train
		alightPassenger(run, flow.passenger(position), T, t, SimulationStartingTime);
		// A passenger who transfers plans again when the train of the next trip is already gone, from the platform of this train.
		run.passengerJourneys.checkWaiting(run, flow.passenger(position), t, T.currentServiceStopPlatformNumber);
		flow.alighted(position);
	}
	return static_cast<int>(alighting.size());
}

// What happened when a passenger tried to board.
enum class Boarding { Nothing,
	Boarded,
	Refused };

// Lets the passenger p board the train T when the passenger waits for it, the train has room and boarding is not closed early.
// N_BoardedPax counts the passengers who boarded at the current service stop, the call at stop `call` of T.
Boarding boardPassenger(Passenger* p, Train& T, int call, int t, int SimulationStartingTime, int& N_BoardedPax, bool boardingClosed) {
	Boarding result = Boarding::Nothing;
	if ((p->CurrentStatus == PassengerStatus::OnPlatform) && (p->Current_Train_To_Wait == T.trainDescription) && (p->Current_WaitingStationID == T.CurrentServiceStop)) {
		// Let the passenger having as train to wait the current train T and Waiting station the currentService Stop board the train
		// passengers can board only if the number of onboard passengers is lower than the max capacity and boarding is open
		if (!boardingClosed && T.Current_OnBoard_Passengers < T.MAX_OnBoard_Passengers) {
			N_BoardedPax++;
			result = Boarding::Boarded;
			T.Current_OnBoard_Passengers++;
			p->CurrentStatus = PassengerStatus::OnBoard;
			p->Current_Train_Boarded = T.trainDescription;
			p->Current_WaitingStationID = kNoneId;
			p->Current_WaitingStationPlatformID = kNoneId;
			p->Current_Train_To_Wait = kNoneId;

			if (p->Journeys.empty() != 1) {
				for (list<Journey>::iterator j = p->Journeys.begin(); j != p->Journeys.end(); j++) {
					if ((j->ID == p->current_JourneyID) && (j->IsJourneyCompleted == 0)) {
						list<Trip>::iterator currenttrip = j->Trips.begin();
						while (currenttrip != j->Trips.end()) {
							if (currenttrip->TripID == p->current_TripID) {

								currenttrip->Actual_Boarding_Time = t + SimulationStartingTime;
								int Waiting_Time = t + SimulationStartingTime - currenttrip->Actual_Departure_Time;
								j->Waitingtime = j->Waitingtime + Waiting_Time;
								break; // when the waiting time has been set for the correct journey and trip it is possible to break the while loop over the trips in the active journey
							}
							currenttrip++; // advance the current trip iterator by one.
						}
						break; // the active journey has been found
					}
				}
			}

		}

		else if (p->TrainThatRefusedBoarding != T.trainDescription || p->StopThatRefusedBoarding != call) {
			// The train is full or its shortened dwell closed boarding early. The refusal is logged once per call of the train.
			const bool fullTrain = T.Current_OnBoard_Passengers >= T.MAX_OnBoard_Passengers;
			p->TrainThatRefusedBoarding = T.trainDescription;
			p->StopThatRefusedBoarding = call;
			result = Boarding::Refused;
			if (fullTrain)
				EG_LOG(SimPax, Info) << "Passenger " << p->ID << " could not board train " << T.trainDescription << " as it was full\n";
			else
				EG_LOG(SimPax, Info) << "Passenger " << p->ID << " could not board train " << T.trainDescription << " before its shortened dwell ended\n";
		}
	}
	return result;
}

// Registers what the attempt to board did to the passenger at this place.
// A passenger who was refused plans again from this station without the train.
void settleBoarding(PassengerFlow& flow, SimulationRun& run, Train& T, int t, int position, Boarding result, StopCallCounts* counts) {
	if (result == Boarding::Boarded) {
		run.passengerHistory.record(flow.passenger(position), PassengerEventKind::Boarded, PassengerEventReason::None, t + run.settings.startingSimulationTime, T.CurrentServiceStop, T.CurrentServiceStopPlatform, indexOfTrain(run, T));
		flow.placed(position);
	} else if (result == Boarding::Refused) {
		if (counts != nullptr)
			++counts->leftBehind;
		flow.refused(position);
		run.passengerJourneys.replanRefused(run, flow.passenger(position), T, t);
		flow.alighted(position);
	}
}

// The platform where the train stops, or null.
const StationPlatform* platformOfStop(const SimulationRun& run, const Train& T) {
	return run.platformIndex.find(T.CurrentServiceStop, T.CurrentServiceStopPlatform);
}

// The counts of the call that train number `train` of the run makes at its current stop, or null when the stop is not found.
// The stop is the call that the train has stood at and not left (Train::serviceStopOf).
StopCallCounts* currentCall(SimulationRun& run, int train) {
	const Train& T = run.trains[static_cast<size_t>(train)];
	const int stop = T.serviceStopOf(T.CurrentServiceStop);
	if (stop >= 0 && stop < Train::kMaxTimetableStations && T.Stations[static_cast<size_t>(stop)].StepStopped > 0 && T.StationDepartures[stop] < 0)
		return &run.stopCalls.at(train, stop);
	return nullptr;
}

// The boarding procedure follows the order at which passengers arrived at the platform where the train stops.
// When boardingLimit is 0 or more, at most that many passengers may board in this call; the rest are refused.
int boardPassengers(PassengerFlow& flow, SimulationRun& run, Train& T, const StationPlatform& stop, int t, int SimulationStartingTime,
	StopCallCounts* counts, int boardingLimit) {
	int N_BoardedPax = 0;
	const int now = t + SimulationStartingTime;
	const int call = T.serviceStopOf(T.CurrentServiceStop);
	// The passengers waiting for this train are taken from the flow, with or without the passenger GUI, and the platform is
	// not modified.
	const int platform = flow.platformNumber(stop.StationID, stop.ID);
	const int train = flow.trainNumber(T.trainDescription);
	flow.beginCall(platform, train, call);
	std::optional<PassengerFlow::Waiter> last;
	while (true) {
		// Once the train is full or boarding is closed, only passengers who were not refused yet are visited.
		const bool closed = boardingLimit >= 0 && N_BoardedPax >= boardingLimit;
		if (closed && T.Current_OnBoard_Passengers < T.MAX_OnBoard_Passengers && t + 1 < T.StationStandStarts[call] + T.Stations[call].StopTime)
			break;
		const bool full = closed || T.Current_OnBoard_Passengers >= T.MAX_OnBoard_Passengers;
		last = flow.nextWaiter(platform, train, last, full);
		if (!last || last->since > now)
			break; // the waiters are in order of time, so the rest still walk
		settleBoarding(flow, run, T, t, last->position,
			boardPassenger(&flow.passenger(last->position), T, call, t, SimulationStartingTime, N_BoardedPax, closed), counts);
	}
	return N_BoardedPax;
}

// Changing the dwell time of the train at the station based on the number of alighted and boarded passengers
void applyPassengerDependentDwellTime(const SimulationRun& run, Train& T, int N_BoardedPax, int N_AlightPax, double CurrentPlatformOccupationRate) {
	for (int s = 0; s < T.numStations; s++) {
		// Change the Stopping Time of the train at the platform as it arrives based on the Gibson dwell time function
		// The stopTime is changed only when the train first approaches the station (i.e. when StepStopped is = 1) and not later than that
		// This means that the stopping time is not changes if an additional passenger arrives last minute as it is assumed that the platform will be less crowded and the passenger can enter with no additional dwell time required with respect to that necessary to alight / board all passengers when the train approached the platform
		if ((T.Stations[s].stationName == T.CurrentServiceStop) && (T.Stations[s].StepStopped == 1)) {
			const double passengerDependentDwellTime = T.computePaxDependentDwellTimeAtStations(N_BoardedPax, N_AlightPax, CurrentPlatformOccupationRate, run.settings.passengerDwellCoefficients);
			// Change the Stop Time of the train at the stopping station only if the Passenger dependent dwell time is larger than the pre-set minimum dwell time at that station / stop
			// In case the passenger dependent well time is lower than the pre-set minimum dwell time, then the minimum dwell time is considered.
			if (passengerDependentDwellTime > T.Stations[s].StopTime) {

				T.Stations[s].StopTime = passengerDependentDwellTime;
			}
		}
	}
}

// Arrival lateness in seconds at stop `stop` when the train comes to a stand at step standStart.
double stopArrivalLateness(const Train& train, int stop, int standStart) {
	if (stop < 0 || stop >= Train::kMaxTimetableStations || stop >= static_cast<int>(train.Stations.size()))
		return 0.0;
	if (train.ScheduledArrivals[stop] >= 0.0)
		return standStart * timestep - train.ScheduledArrivals[stop];
	if (train.ScheduledDepartures[stop] >= 0.0)
		return standStart * timestep - (train.ScheduledDepartures[stop] - train.Stations[static_cast<size_t>(stop)].dwellTime);
	return 0.0;
}

// The seconds that dwell control held the train at its stops before `stop`.
double heldBefore(const Train& train, int stop) {
	double held = 0.0;
	for (int s = 0; s < stop && s < Train::kMaxTimetableStations; ++s)
		held += max(0.0, train.StationDwellControlSeconds[s]);
	return held;
}

// Earliest departure meeting the target gap to the last train that departed this station on the same route.
double headwayDeparture(const SimulationRun& run, const Train& train, int call, int t) {
	const double planned = train.ScheduledDepartures[call];
	if (planned < 0 || call + 1 == train.numStations || call == train.runEndStop || run.settings.dwellControlHeadwayFraction == 0)
		return 0.0;
	double latest = -1.0;
	double target = 0.0;
	for (const Train& other : run.trains) {
		if (&other == &train || other.indexOfRoute != train.indexOfRoute)
			continue;
		for (int i = 0; i + 1 < other.numStations && i != other.runEndStop; ++i) {
			const double departed = other.StationDepartures[i];
			if (departed < 0 || departed > t || departed <= latest || other.Stations[i].stationName != train.Stations[call].stationName)
				continue;
			latest = departed;
			const double priorPlan = other.ScheduledDepartures[i];
			target = priorPlan >= 0 && priorPlan < planned ? ceil(departed + run.settings.dwellControlHeadwayFraction * (planned - priorPlan)) : 0.0;
		}
	}
	return target;
}

// Movement counts whole steps and departs strictly after the scheduled departure.
double departureStep(const Train& train, int call, double dwell) {
	const double earliest = train.StationStandStarts[call] + max(1.0, floor(dwell));
	return call == train.runEndStop ? earliest : max(earliest, floor(train.earliestDepartureAt(call)) + 1.0);
}

// Counts passengers currently on `stop` waiting for `train` who are ready to board by `now` (seconds since midnight).
int countReadyWaiters(const PassengerFlow& flow, const StationPlatform& stop, const Train& train, int now) {
	const int platform = flow.platformNumber(stop.StationID, stop.ID);
	const int trainId = flow.trainNumber(train.trainDescription);
	const int room = train.MAX_OnBoard_Passengers - train.Current_OnBoard_Passengers;
	std::set<int> passengers;
	std::optional<PassengerFlow::Waiter> cursor;
	while (static_cast<int>(passengers.size()) < room) {
		cursor = flow.nextWaiter(platform, trainId, cursor, false);
		if (!cursor || cursor->since > now)
			break;
		passengers.insert(cursor->position);
	}
	return static_cast<int>(passengers.size());
}

// Dwell control for the call at stop `call`. When the train arrives it sets the model dwell from the passengers ready to board,
// as the model does after boarding without dwell control. It then holds the train after that dwell, by up to the maximum hold,
// while its departure would come less than the headway fraction of the planned headway after the train ahead left; a train
// that did not hold on arrival is checked once more in the last step of its dwell. A train later than the late threshold that
// need not hold closes its doors after max(minimum dwell, planned dwell) instead, when that is shorter and does not bring it
// closer than the target to the train ahead. Its lateness leaves out the time that dwell control held it at earlier stops, so
// a hold never leads to a shortened dwell. Each change is recorded once per call. Returns the number of passengers who can
// board a shortened call, 0 in its later steps, or -1 for ordinary boarding. The call is one that Train::stationDwellControlled
// marks. The train ahead counts whether or not dwell control acts on it.
int controlledBoardingLimit(PassengerFlow& flow, SimulationRun& run, Train& train, int call, const StationPlatform* platform,
	int t, int now, int alighting, double occupancy) {
	Node& node = train.Stations[call];
	const double start = train.StationStandStarts[call];
	const bool arriving = t == start;
	const double previous = train.StationDwellControlSeconds[call];
	if (previous != 0.0)
		return previous < 0 ? 0 : -1;
	// A leader can depart during this dwell. Check again just before the follower would leave.
	if (!arriving && t + 1 != departureStep(train, call, node.StopTime))
		return -1;
	// The planned dwell rounds down to whole steps as in the model; a fractional minimum dwell rounds up, so the dwell never
	// falls below it.
	const double minimum = max(node.StopTime, ceil(run.settings.dwellControlMinSeconds));
	const double shortened = departureStep(train, call, minimum);
	int places = 0;
	if (arriving) {
		const int ready = platform ? countReadyWaiters(flow, *platform, train, now) : 0;
		const double model = train.computePaxDependentDwellTimeAtStations(ready, alighting, occupancy, run.settings.passengerDwellCoefficients,
			shortened - start, &places);
		node.StopTime = max(node.StopTime, model);
	}
	const double baseline = departureStep(train, call, node.StopTime);
	const double target = headwayDeparture(run, train, call, t);
	double delta = 0.0;
	if (baseline < target) {
		const double lastHoldStep = start + max(1.0, floor(node.StopTime)) + floor(run.settings.dwellControlMaxHoldSeconds);
		delta = max(0.0, min(target, lastHoldStep) - baseline);
	} else if (arriving && call + 1 < train.numStations && call != train.runEndStop && shortened >= target && shortened < baseline
		&& stopArrivalLateness(train, call, t) - heldBefore(train, call) > run.settings.dwellControlLateThresholdSeconds)
		delta = shortened - baseline;
	if (delta != 0.0) {
		node.StopTime = baseline + delta - start;
		train.StationDwellControlSeconds[call] = delta;
		recordDwellControlMeasure(run, train, call, t, delta);
	}
	return delta < 0 ? places : -1;
}

// The passenger step of train number `train` of the run in step t, for the passengers that the flow describes.
void interactAtServiceStop(PassengerFlow& flow, SimulationRun& run, int t, int SimulationStartingTime, int train) {
	Train& T = run.trains[static_cast<size_t>(train)];
	if (T.StoppedForServiceStop != 1)
		return;
	StopCallCounts* counts = currentCall(run, train);
	const StationPlatform* stop = platformOfStop(run, T);
	// A train that has just arrived is offered to the passengers who wait on its platform for another train.
	const int call = T.serviceStopOf(T.CurrentServiceStop);
	if (call >= 0 && T.Stations[static_cast<size_t>(call)].StepStopped == 1)
		run.passengerJourneys.offerStandingTrain(run, flow, train, t);
	// The occupation rate of the platform counts the passengers who waited there before the train let anyone off and those who
	// alight. A passenger who alights and waits there for another train is among the second and not among the first.
	const int waitingBefore = stop != nullptr ? flow.waitingCount(stop->StationID, stop->ID) : 0;
	int N_AlightPax = alightPassengers(flow, run, T, t, SimulationStartingTime);
	// Passengers on board of a late or slowed train may alight here for an earlier plan.
	N_AlightPax += run.passengerJourneys.offerEarlierPlansOnBoard(run, flow, train, t);
	// At the stop where a breakdown ends the run of the train, everyone else alights too.
	N_AlightPax += run.passengerJourneys.setDownAtRunEnd(run, flow, train, t);
	const double CurrentPlatformOccupationRate = stop != nullptr ? passengerOccupancyRatio(waitingBefore + N_AlightPax, stop->Max_Passenger_Volume) : 0.0;
	const bool controlled = call >= 0 && T.stationDwellControlled[call];
	const int limit = controlled
		? controlledBoardingLimit(flow, run, T, call, stop, t, t + SimulationStartingTime, N_AlightPax, CurrentPlatformOccupationRate)
		: -1;
	const int N_BoardedPax = stop ? boardPassengers(flow, run, T, *stop, t, SimulationStartingTime, counts, limit) : 0;
	if (counts != nullptr) {
		counts->alighted += N_AlightPax;
		counts->boarded += N_BoardedPax;
		counts->loadAfter = T.Current_OnBoard_Passengers;
	}
	if (!controlled)
		applyPassengerDependentDwellTime(run, T, N_BoardedPax, N_AlightPax, CurrentPlatformOccupationRate);
}

// The flow of the run, built again when it does not describe the passengers of the run or the time went back.
PassengerFlow& flowOfRun(SimulationRun& run, int now) {
	if (!run.platformIndex.covers(run.platforms))
		run.platformIndex.build(run.platforms);
	if (!run.passengerFlow.covers(run.passengers) || now < run.passengerFlow.lastTime()) {
		run.passengerFlow.build(run.passengers);
		run.passengerJourneys.clear();
		run.stopCalls.clear();
		run.stationPlanTotals.clear();
		run.passengerHistory.start(run.passengers.size(), run.settings.passengerHistory);
	}
	return run.passengerFlow;
}
} // namespace

void holdIfPlatformFull(SimulationRun& run, const PassengerFlow& flow, Passenger& passenger, int now) {
	if (!run.settings.passengerPlatformCapacityLimit || !passenger.IsIntheNetwork || passenger.CurrentStatus != PassengerStatus::OnPlatform)
		return;
	if (!run.platformIndex.covers(run.platforms))
		run.platformIndex.build(run.platforms);
	const StationPlatform* platform = run.platformIndex.find(passenger.Current_WaitingStationID, passenger.Current_WaitingStationPlatformID);
	if (platform == nullptr || platform->Max_Passenger_Volume <= 0)
		return;
	if (flow.waitingCount(platform->StationID, platform->ID) >= platform->Max_Passenger_Volume
		|| flow.heldCount(platform->StationID, platform->ID) > 0) {
		passenger.CurrentStatus = PassengerStatus::HeldAtEntrance;
		run.passengerHistory.record(passenger, PassengerEventKind::Held, PassengerEventReason::None, now, passenger.Current_WaitingStationID, passenger.Current_WaitingStationPlatformID, -1);
		int holdStart = now;
		if (const Journey* const journey = activeJourneyOf(passenger)) {
			const auto trip = std::find_if(journey->Trips.begin(), journey->Trips.end(),
				[&passenger](const Trip& candidate) { return candidate.TripID == passenger.current_TripID; });
			if (trip != journey->Trips.end() && trip->Actual_Departure_Time >= 0)
				holdStart = std::max(now, static_cast<int>(std::ceil(trip->Actual_Departure_Time)));
		}
		passenger.HeldSince = holdStart;
	}
}

void admitHeldPassengers(SimulationRun& run, PassengerFlow& flow, int now) {
	if (!run.settings.passengerPlatformCapacityLimit || !flow.hasHeld())
		return;
	if (!run.platformIndex.covers(run.platforms))
		run.platformIndex.build(run.platforms);
	for (const int platform : flow.platformsWithHeld()) {
		const auto& id = flow.platformIdOf(platform);
		const StationPlatform* stop = run.platformIndex.find(id.first, id.second);
		const int capacity = stop != nullptr ? stop->Max_Passenger_Volume : 0;
		while (const std::optional<int> next = flow.nextHeld(platform)) {
			if (capacity > 0 && flow.waitingCount(id.first, id.second) >= capacity)
				break;
			Passenger& passenger = flow.passenger(*next);
			if (passenger.HeldSince > now)
				break;
			if (passenger.HeldSince >= 0) {
				if (Journey* const journey = activeJourneyOf(passenger))
					if (now > passenger.HeldSince)
						journey->Heldtime += now - passenger.HeldSince;
				passenger.HeldSince = -1;
			}
			passenger.CurrentStatus = PassengerStatus::OnPlatform;
			run.passengerHistory.record(passenger, PassengerEventKind::Admitted, PassengerEventReason::None, now, id.first, id.second, -1);
			flow.placed(*next);
		}
	}
}

void enterPassengersAndRefreshPlatforms(SimulationRun& run, int t) {
	const int now = t + run.settings.startingSimulationTime;
	PassengerFlow& flow = flowOfRun(run, now);
	// Simulate entrance process of passengers on the railway network according to route choice
	run.passengerJourneys.beginPhase();
	flow.startDueJourneys(now, [&run, &flow, t, now](int position) {
		Passenger& passenger = flow.passenger(position);
		run.passengerJourneys.startJourney(run, passenger, t);
		if (run.settings.passengerPlatformCapacityLimit)
			holdIfPlatformFull(run, flow, passenger, now);
	});
	// With the passenger GUI the waiting lists of all platforms of the network are updated at every instant
	if (run.settings.PAX_GUI)
		flow.refreshPlatformLists(run.platforms);
}

void simulateTrainPassengerInteractions(SimulationRun& run, int t) {
	const int now = t + run.settings.startingSimulationTime;
	PassengerFlow& flow = flowOfRun(run, now);
	run.passengerJourneys.settleTrains(run, flow, t);
	for (int n = 0; n < run.numTrains; n++)
		interactAtServiceStop(flow, run, t, run.settings.startingSimulationTime, n);
	admitHeldPassengers(run, flow, now);
	// With the passenger GUI the waiting lists of the platforms that this step changed are brought up to date for the window.
	// The trains do not read them.
	if (run.settings.PAX_GUI)
		flow.refreshPlatformLists(run.platforms);
	if (run.passengers.empty())
		return;
	for (int n = 0; n < run.numTrains; n++) {
		Train& train = run.trains[n];
		// Every change of the passengers on board happens above, while the train stands or after its run has ended, so this is the
		// one place that takes them into its mass.
		train.updatePassengerMass(t);
		// The load of each train in service after this step, for the peak and average of the run results. It reads the counts
		// of the passenger step above, which runs in every mode, and it changes nothing of the run.
		if (train.CanEnter && !train.OutOfSimulation)
			train.recordOnBoardPassengers();
	}
}
