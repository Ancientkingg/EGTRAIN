#include "app/GuiReplayHistory.h"
#include "simulation/PassengerResults.h"
#include "simulation/SimulationRun.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>

namespace {
constexpr std::int32_t kSectionPrepared = 1;
constexpr std::int32_t kSectionBlocked = 2;
// The bits of the value of a train in the slot trainOut: it has left the network, and it has entered.
constexpr std::int32_t kTrainOut = 1;
constexpr std::int32_t kTrainEntered = 2;
// Values that a listed passenger takes: the string numbers of id, status, waiting platform, next train, next destination and
// final destination, the waiting group and the string number of the name.
constexpr std::size_t kStringsPerEntry = 8;
// Entries of the table of handed-out snapshots at which expired ones are removed.
constexpr std::size_t kHandedOutLimit = 32;

// Each comparison below binds every field of its type. Adding or removing a field stops the
// build here: decide whether it is the same for the whole run or changes, then extend the
// comparison, the reset, the slots of GuiReplayHistory and the round-trip test.

// Compares what stays the same for a train during a run.
bool sameStatic(const GuiTrainState& a, const GuiTrainState& b) {
	[[maybe_unused]] const auto& [index, id, type, description, operatingCode, serviceId, occurrence, routeIndex, reversedDirection,
		wagonCount, length, departureTime, entered, outOfSimulation, routeAxisPosition, speedKmh, currentOnboardPassengers, maxOnboardPassengers,
		holdText, wagonHeadPositions, wagonTailPositions, occupiedArcs] = a;
	return index == b.index && id == b.id && type == b.type && description == b.description && operatingCode == b.operatingCode
		&& serviceId == b.serviceId && occurrence == b.occurrence && routeIndex == b.routeIndex && reversedDirection == b.reversedDirection
		&& wagonCount == b.wagonCount && length == b.length && departureTime == b.departureTime
		&& maxOnboardPassengers == b.maxOnboardPassengers;
}

bool sameStatic(const GuiSignalState& a, const GuiSignalState& b) {
	[[maybe_unused]] const auto& [sectionId, code, reversedDirection, level, failed] = a;
	return sectionId == b.sectionId && reversedDirection == b.reversedDirection;
}

bool sameStatic(const GuiSectionState& a, const GuiSectionState& b) {
	[[maybe_unused]] const auto& [sectionId, prepared, blocked] = a;
	return sectionId == b.sectionId;
}

bool sameStatic(const GuiPlatformState& a, const GuiPlatformState& b) {
	[[maybe_unused]] const auto& [stationId, platformId, maxVolume, passengerCount, heldCount, waitingGroups, passengers, destinations] = a;
	return stationId == b.stationId && platformId == b.platformId && maxVolume == b.maxVolume;
}

bool sameStatic(const GuiStationPlanTotals& a, const GuiStationPlanTotals& b) {
	return a.station == b.station;
}

template <class T> bool sameStaticList(const std::vector<T>& a, const std::vector<T>& b) {
	return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const T& x, const T& y) { return sameStatic(x, y); });
}

// Releases the memory of a vector, which clear() keeps.
template <class T> void release(std::vector<T>& values) {
	std::vector<T>().swap(values);
}

// The changing fields of a prototype go back to their defaults.
void resetChanging(GuiTrainState& train) {
	const GuiTrainState defaults;
	train.entered = defaults.entered;
	train.outOfSimulation = defaults.outOfSimulation;
	train.routeAxisPosition = defaults.routeAxisPosition;
	train.speedKmh = defaults.speedKmh;
	train.currentOnboardPassengers = defaults.currentOnboardPassengers;
	std::string().swap(train.holdText);
	release(train.wagonHeadPositions);
	release(train.wagonTailPositions);
	release(train.occupiedArcs);
}

void resetChanging(GuiSignalState& signal) {
	const GuiSignalState defaults;
	signal.code = defaults.code;
	signal.level = defaults.level;
	signal.failed = defaults.failed;
}

void resetChanging(GuiSectionState& section) {
	const GuiSectionState defaults;
	section.prepared = defaults.prepared;
	section.blocked = defaults.blocked;
}

void resetChanging(GuiPlatformState& platform) {
	platform.passengerCount = 0;
	platform.heldCount = 0;
	platform.waitingGroups = {};
	release(platform.passengers);
	release(platform.destinations);
}

void resetChanging(GuiStationPlanTotals& station) {
	station.totals = {};
}

template <class T> std::vector<T> prototypes(const std::vector<T>& states) {
	std::vector<T> result = states;
	for (T& state : result) resetChanging(state);
	return result;
}

template <class T> std::size_t arrayBytes(const std::vector<T>& values) {
	return values.capacity() * sizeof(T);
}

std::size_t textBytes(const std::string& text) {
	return text.capacity() + 1;
}

// Equal bytes, which tells 0.0 from -0.0 and takes no tolerance.
bool sameBits(double a, double b) {
	std::uint64_t x = 0;
	std::uint64_t y = 0;
	static_assert(sizeof(x) == sizeof(a), "a double has 64 bits");
	std::memcpy(&x, &a, sizeof(x));
	std::memcpy(&y, &b, sizeof(y));
	return x == y;
}

bool sameArcs(const std::vector<GuiOccupiedArc>& a, const std::vector<GuiOccupiedArc>& b) {
	return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const GuiOccupiedArc& x, const GuiOccupiedArc& y) {
		return x.trackId == y.trackId && sameBits(x.startX, y.startX);
	});
}

// One series of a train from its vector `s` and the slice `v` of it that starts at sample `start`. The slice is used only
// when it lies inside the vector and has the same bytes; otherwise the series copies what it needs.
GuiReplaySeries makeSeries(const std::vector<double>& s, const std::shared_ptr<const std::vector<double>>& v, int start) {
	GuiReplaySeries series;
	const std::size_t n = s.size();
	series.size = static_cast<int>(n);
	if (n == 0)
		return series;
	std::size_t a = n;
	std::shared_ptr<const std::vector<double>> slice;
	if (v && !v->empty() && start >= 0 && static_cast<std::size_t>(start) + v->size() <= n
		&& std::equal(v->begin(), v->end(), s.begin() + start, sameBits)) {
		a = static_cast<std::size_t>(start);
		slice = v;
	}
	series.first = s[0];
	std::size_t p = 0;
	while (p < a && sameBits(s[p], series.first)) ++p;
	series.headStart = static_cast<int>(p);
	series.head.assign(s.begin() + static_cast<std::ptrdiff_t>(p), s.begin() + static_cast<std::ptrdiff_t>(a));
	series.sharedStart = static_cast<int>(a);
	series.shared = std::move(slice);
	const std::size_t b = a + (series.shared ? series.shared->size() : 0);
	series.last = s[n - 1];
	std::size_t q = n;
	while (q > b && sameBits(s[q - 1], series.last)) --q;
	series.tail.assign(s.begin() + static_cast<std::ptrdiff_t>(b), s.begin() + static_cast<std::ptrdiff_t>(q));
	return series;
}

std::size_t seriesBytes(const GuiReplaySeries& series) {
	return arrayBytes(series.head) + arrayBytes(series.tail);
}

// The X coordinate of the point `wagon` wagon lengths behind the head of a train whose head is `position` metres along
// its route, in km, or -1. This is trainXPositionOf (simulation/RollingStock.cpp) on the copied route, with the same
// operand types and the same expressions in the same order, so that the result is the same bit for bit.
double wagonXPosition(const GuiReplayTrains::Route& route, const GuiReplayTrains::Train& train, double position, int wagon) {
	double X;
	double portion = 0;

	double total_nW = train.numberOfWagons + 1;

	for (std::size_t i = 0; i < route.startX.size(); i++) {
		if (((position - wagon * (train.trainLength / total_nW)) >= route.startX[i] * 1000) && (position - wagon * (train.trainLength / total_nW)) < (route.endX[i] * 1000)) {
			portion = (position - wagon * (train.trainLength / total_nW)) - route.startX[i] * 1000;

			if (route.reversed) {
				X = (route.geoXBeg[i] - portion) / 1000;
			} else {
				X = (route.geoXBeg[i] + portion) / 1000;
			}
			return X;
		}
	}

	return -1;
}
} // namespace

double GuiReplaySeries::at(int sample) const {
	const int sharedEnd = sharedStart + (shared ? static_cast<int>(shared->size()) : 0);
	const int tailEnd = sharedEnd + static_cast<int>(tail.size());
	if (sample < headStart)
		return first;
	if (sample < sharedStart)
		return head[static_cast<std::size_t>(sample - headStart)];
	if (sample < sharedEnd)
		return (*shared)[static_cast<std::size_t>(sample - sharedStart)];
	if (sample < tailEnd)
		return tail[static_cast<std::size_t>(sample - sharedEnd)];
	return last;
}

std::size_t GuiReplayTrains::ownedBytes() const {
	std::size_t bytes = sizeof(*this) + arrayBytes(routes) + arrayBytes(trains) + arrayBytes(messageSteps) + arrayBytes(messageTrains)
		+ arrayBytes(messageTexts) + arrayBytes(stationCalls) + arrayBytes(trackClosures);
	for (const Route& route : routes) bytes += arrayBytes(route.startX) + arrayBytes(route.endX) + arrayBytes(route.geoXBeg);
	for (const Train& train : trains) bytes += seriesBytes(train.position) + seriesBytes(train.speed);
	for (const std::string& text : messageTrains) bytes += textBytes(text);
	for (const std::string& text : messageTexts) bytes += textBytes(text);
	for (const GuiStationCall& call : stationCalls) bytes += textBytes(call.station) + textBytes(call.train);
	for (const GuiTrackClosure& closure : trackClosures) {
		bytes += textBytes(closure.id) + arrayBytes(closure.sections);
		for (const std::string& section : closure.sections) bytes += textBytes(section);
	}
	return bytes;
}

std::size_t GuiReplayTrains::sharedBytes() const {
	std::size_t bytes = 0;
	for (const Train& train : trains) {
		if (train.position.shared)
			bytes += arrayBytes(*train.position.shared);
		if (train.speed.shared)
			bytes += arrayBytes(*train.speed.shared);
	}
	return bytes;
}

std::shared_ptr<const GuiReplayTrains> makeGuiReplayTrains(const SimulationRun& run, const std::vector<GuiReplayTrajectory>& shared) {
	auto source = std::make_shared<GuiReplayTrains>();
	source->routes.reserve(run.infra.routes.size());
	for (const Route& route : run.infra.routes) {
		GuiReplayTrains::Route copy;
		copy.reversed = route.reversed_direction;
		const std::size_t count = static_cast<std::size_t>(std::max(0, route.N_Block_Sections));
		const std::size_t sections = std::min(count, route.sequence_of_block_sections.size());
		copy.startX.reserve(sections);
		copy.endX.reserve(sections);
		copy.geoXBeg.reserve(sections);
		for (std::size_t i = 0; i < sections; ++i) {
			const Section& section = route.sequence_of_block_sections[i];
			copy.startX.push_back(section.start_node.X);
			copy.endX.push_back(section.end_node.X);
			copy.geoXBeg.push_back(section.GeoXBegNode);
		}
		source->routes.push_back(std::move(copy));
	}

	const std::size_t trainCount = static_cast<std::size_t>(std::max(0, std::min(run.numTrains, static_cast<int>(run.trains.size()))));
	source->trains.reserve(trainCount);
	for (std::size_t i = 0; i < trainCount; ++i) {
		const ::Train& train = run.trains[i];
		GuiReplayTrains::Train copy;
		copy.validRoute = train.indexOfRoute >= 0 && train.indexOfRoute < static_cast<int>(run.infra.routes.size());
		copy.routeIndex = train.indexOfRoute;
		copy.numberOfWagons = train.number_of_wagons;
		copy.trainLength = train.train_length;
		const GuiReplayTrajectory* slice = i < shared.size() ? &shared[i] : nullptr;
		copy.position = makeSeries(train.instant_spatial_position, slice ? slice->position : nullptr, slice ? slice->firstSample : 0);
		copy.speed = makeSeries(train.instant_train_speed, slice ? slice->speed : nullptr, slice ? slice->firstSample : 0);
		source->trains.push_back(std::move(copy));
	}

	const std::size_t messages = std::min({run.vcMsgTimestep.size(), run.vcMsgTrain.size(), run.vcMsgText.size()});
	source->messageSteps.assign(run.vcMsgTimestep.begin(), run.vcMsgTimestep.begin() + static_cast<std::ptrdiff_t>(messages));
	source->messageTrains.assign(run.vcMsgTrain.begin(), run.vcMsgTrain.begin() + static_cast<std::ptrdiff_t>(messages));
	source->messageTexts.assign(run.vcMsgText.begin(), run.vcMsgText.begin() + static_cast<std::ptrdiff_t>(messages));
	// As in the snapshots of the run, the calls are listed only when the run has passengers.
	if (!run.passengers.empty())
		source->stationCalls = stationCalls(run);
	for (const SimulationIncident& incident : run.incidents)
		if (isTrackIncident(incident.type))
			source->trackClosures.push_back({incident.id, incident.startSeconds, incident.endSeconds, incident.resolvedSectionIDs, incident.maxSpeedKmh});
	return source;
}

void GuiReplayHistory::clear() {
	resetRecording();
	trains_.reset();
	trainsBytes_ = 0;
	sharedBytes_ = 0;
	truncated_ = false;
	oversize_ = false;
}

void GuiReplayHistory::resetRecording() {
	intervals_.clear();
	layout_ = Layout();
	slots_ = Slots();
	release(current_);
	release(currentArcs_);
	release(currentPlatforms_);
	release(currentDestinations_);
	stringNumbers_.clear();
	strings_.clear();
	layoutBytes_ = 0;
	stringBytes_ = 0;
	intervalBytes_ = 0;
	stateBytes_ = 0;
	cached_.reset();
	handedOut_.clear();
}

void GuiReplayHistory::setTrains(std::shared_ptr<const GuiReplayTrains> trains) {
	trains_ = std::move(trains);
	trainsBytes_ = trains_ ? trains_->ownedBytes() : 0;
	sharedBytes_ = trains_ ? trains_->sharedBytes() : 0;
	cached_.reset();
	handedOut_.clear();
}

int GuiReplayHistory::lastTime() const {
	return intervals_.empty() ? 0 : intervals_.back().startTime + static_cast<int>(intervals_.back().secondEnds.size());
}

bool GuiReplayHistory::sameCounts(const Layout& layout, const GuiSimulationSnapshot& snapshot) {
	return layout.trains.size() == snapshot.trains.size() && layout.signalStates.size() == snapshot.signalStates.size()
		&& layout.sectionStates.size() == snapshot.sectionStates.size() && layout.platforms.size() == snapshot.platforms.size() && layout.stations.size() == snapshot.stationPlanTotals.size();
}

bool GuiReplayHistory::sameStatic(const Layout& layout, const GuiSimulationSnapshot& snapshot) {
	return layout.totalTimesteps == snapshot.totalTimesteps && sameStaticList(layout.trains, snapshot.trains)
		&& sameStaticList(layout.signalStates, snapshot.signalStates) && sameStaticList(layout.sectionStates, snapshot.sectionStates)
		&& sameStaticList(layout.platforms, snapshot.platforms) && sameStaticList(layout.stations, snapshot.stationPlanTotals);
}

std::size_t GuiReplayHistory::layoutPayload(const Layout& layout) {
	std::size_t bytes = sizeof(layout);
	bytes += arrayBytes(layout.trains) + arrayBytes(layout.signalStates) + arrayBytes(layout.sectionStates) + arrayBytes(layout.platforms) + arrayBytes(layout.stations);
	for (const auto& station : layout.stations) bytes += textBytes(station.station);
	for (const GuiTrainState& train : layout.trains)
		bytes += textBytes(train.type) + textBytes(train.description) + textBytes(train.operatingCode) + textBytes(train.serviceId);
	for (const GuiSignalState& signal : layout.signalStates) bytes += textBytes(signal.sectionId);
	for (const GuiSectionState& section : layout.sectionStates) bytes += textBytes(section.sectionId);
	for (const GuiPlatformState& platform : layout.platforms) bytes += textBytes(platform.stationId) + textBytes(platform.platformId);
	return bytes;
}

std::size_t GuiReplayHistory::intervalPayload(const Interval& interval) {
	return sizeof(interval) + arrayBytes(interval.keyframe) + arrayBytes(interval.changes) + arrayBytes(interval.secondEnds)
		+ arrayBytes(interval.arcs) + arrayBytes(interval.arcEnds) + arrayBytes(interval.platformEntries) + arrayBytes(interval.platformEnds)
		+ arrayBytes(interval.destinationEntries) + arrayBytes(interval.destinationEnds);
}

std::size_t GuiReplayHistory::statePayload() const {
	std::size_t bytes = arrayBytes(current_) + arrayBytes(currentArcs_) + arrayBytes(currentPlatforms_) + arrayBytes(currentDestinations_);
	for (const auto& arcs : currentArcs_) bytes += arrayBytes(arcs);
	for (const auto& ids : currentPlatforms_) bytes += arrayBytes(ids);
	for (const auto& counts : currentDestinations_) bytes += arrayBytes(counts);
	return bytes;
}

std::uint32_t GuiReplayHistory::intern(const std::string& text) {
	const auto found = stringNumbers_.find(std::string_view(text));
	if (found != stringNumbers_.end())
		return found->second;
	const auto number = static_cast<std::uint32_t>(strings_.size());
	strings_.push_back(text);
	stringNumbers_.emplace(std::string_view(strings_.back()), number);
	stringBytes_ += sizeof(std::string) + textBytes(strings_.back()) + sizeof(std::string_view) + sizeof(std::uint32_t);
	return number;
}

// The values of the passengers that a platform lists, kStringsPerEntry for each.
void GuiReplayHistory::internEntries(const std::vector<GuiPassengerState>& listed, std::vector<std::uint32_t>& entries) {
	entries.clear();
	entries.reserve(listed.size() * kStringsPerEntry);
	for (const GuiPassengerState& passenger : listed) {
		entries.push_back(intern(passenger.id));
		entries.push_back(intern(passenger.status));
		entries.push_back(intern(passenger.waitingPlatform));
		entries.push_back(intern(passenger.nextTrain));
		entries.push_back(intern(passenger.nextDestination));
		entries.push_back(intern(passenger.finalDestination));
		entries.push_back(passenger.group);
		entries.push_back(intern(passenger.name));
	}
}

// The string number and the count of each destination that a platform lists, two values for each.
void GuiReplayHistory::internDestinations(const std::vector<GuiDestinationCount>& listed, std::vector<std::uint32_t>& entries) {
	entries.clear();
	entries.reserve(listed.size() * 2);
	for (const GuiDestinationCount& destination : listed) {
		entries.push_back(intern(destination.destination));
		entries.push_back(static_cast<std::uint32_t>(destination.count));
	}
}

// Whether the values `entries` stand for the destinations `listed`.
bool GuiReplayHistory::sameDestinations(const std::vector<GuiDestinationCount>& listed, const std::vector<std::uint32_t>& entries) const {
	if (entries.size() != listed.size() * 2)
		return false;
	for (std::size_t i = 0; i < listed.size(); ++i)
		if (strings_[entries[2 * i]] != listed[i].destination || entries[2 * i + 1] != static_cast<std::uint32_t>(listed[i].count))
			return false;
	return true;
}

// Whether the values `entries` stand for the passengers `listed`.
bool GuiReplayHistory::sameEntries(const std::vector<GuiPassengerState>& listed, const std::vector<std::uint32_t>& entries) const {
	if (entries.size() != listed.size() * kStringsPerEntry)
		return false;
	for (std::size_t i = 0; i < listed.size(); ++i) {
		const GuiPassengerState& passenger = listed[i];
		const std::uint32_t* at = &entries[i * kStringsPerEntry];
		if (strings_[at[0]] != passenger.id || strings_[at[1]] != passenger.status || strings_[at[2]] != passenger.waitingPlatform
			|| strings_[at[3]] != passenger.nextTrain || strings_[at[4]] != passenger.nextDestination
			|| strings_[at[5]] != passenger.finalDestination || at[6] != passenger.group || strings_[at[7]] != passenger.name)
			return false;
	}
	return true;
}

void GuiReplayHistory::makeLayout(const GuiSimulationSnapshot& snapshot) {
	layout_.trains = prototypes(snapshot.trains);
	layout_.signalStates = prototypes(snapshot.signalStates);
	layout_.sectionStates = prototypes(snapshot.sectionStates);
	layout_.platforms = prototypes(snapshot.platforms);
	layout_.stations = prototypes(snapshot.stationPlanTotals);
	layout_.totalTimesteps = snapshot.totalTimesteps;
	layoutBytes_ = layoutPayload(layout_);
	const std::size_t signals = layout_.signalStates.size();
	const std::size_t trains = layout_.trains.size();
	slots_.signalCode = 0;
	slots_.signalLevel = slots_.signalCode + signals;
	slots_.signalFailed = slots_.signalLevel + signals;
	slots_.sectionFlags = slots_.signalFailed + signals;
	slots_.trainOut = slots_.sectionFlags + layout_.sectionStates.size();
	slots_.trainOnboard = slots_.trainOut + trains;
	slots_.trainArcs = slots_.trainOnboard + trains;
	slots_.trainHold = slots_.trainArcs + trains;
	slots_.platformList = slots_.trainHold + trains;
	slots_.platformCount = slots_.platformList + layout_.platforms.size();
	slots_.platformHeld = slots_.platformCount + layout_.platforms.size();
	slots_.platformDestinations = slots_.platformHeld + layout_.platforms.size();
	slots_.platformGroups = slots_.platformDestinations + layout_.platforms.size();
	slots_.stationTotals = slots_.platformGroups + PassengerWait::Counts{}.size() * layout_.platforms.size();
	slots_.total = slots_.stationTotals + 3 * layout_.stations.size();
}

std::int32_t GuiReplayHistory::addArcList(Interval& interval, const std::vector<GuiOccupiedArc>& arcs) {
	interval.arcs.insert(interval.arcs.end(), arcs.begin(), arcs.end());
	interval.arcEnds.push_back(static_cast<std::uint32_t>(interval.arcs.size()));
	return static_cast<std::int32_t>(interval.arcEnds.size() - 1);
}

std::int32_t GuiReplayHistory::addPlatformList(Interval& interval, const std::vector<std::uint32_t>& entries) {
	interval.platformEntries.insert(interval.platformEntries.end(), entries.begin(), entries.end());
	interval.platformEnds.push_back(static_cast<std::uint32_t>(interval.platformEntries.size()));
	return static_cast<std::int32_t>(interval.platformEnds.size() - 1);
}

std::int32_t GuiReplayHistory::addDestinationList(Interval& interval, const std::vector<std::uint32_t>& entries) {
	interval.destinationEntries.insert(interval.destinationEntries.end(), entries.begin(), entries.end());
	interval.destinationEnds.push_back(static_cast<std::uint32_t>(interval.destinationEntries.size()));
	return static_cast<std::int32_t>(interval.destinationEnds.size() - 1);
}

// Starts an interval at the second of `snapshot`: its values become the state, the keyframe, and the lists that they
// refer to are added to the new interval, so that an interval never refers to another one.
void GuiReplayHistory::startInterval(const GuiSimulationSnapshot& snapshot) {
	if (!intervals_.empty()) {
		// The interval before is complete: give back what its vectors did not use.
		Interval& done = intervals_.back();
		done.changes.shrink_to_fit();
		done.secondEnds.shrink_to_fit();
		done.arcs.shrink_to_fit();
		done.arcEnds.shrink_to_fit();
		done.platformEntries.shrink_to_fit();
		done.platformEnds.shrink_to_fit();
		done.destinationEntries.shrink_to_fit();
		done.destinationEnds.shrink_to_fit();
		refreshBytes();
	}
	Interval interval;
	interval.startTime = snapshot.timestep;
	current_.assign(slots_.total, 0);
	for (std::size_t i = 0; i < snapshot.signalStates.size(); ++i) {
		const GuiSignalState& signal = snapshot.signalStates[i];
		current_[slots_.signalCode + i] = signal.code;
		current_[slots_.signalLevel + i] = signal.level;
		current_[slots_.signalFailed + i] = signal.failed ? 1 : 0;
	}
	for (std::size_t i = 0; i < snapshot.sectionStates.size(); ++i) {
		const GuiSectionState& section = snapshot.sectionStates[i];
		current_[slots_.sectionFlags + i] = (section.prepared ? kSectionPrepared : 0) | (section.blocked ? kSectionBlocked : 0);
	}
	currentArcs_.assign(snapshot.trains.size(), {});
	for (std::size_t i = 0; i < snapshot.trains.size(); ++i) {
		const GuiTrainState& train = snapshot.trains[i];
		current_[slots_.trainOut + i] = (train.outOfSimulation ? kTrainOut : 0) | (train.entered ? kTrainEntered : 0);
		current_[slots_.trainOnboard + i] = train.currentOnboardPassengers;
		currentArcs_[i] = train.occupiedArcs;
		current_[slots_.trainArcs + i] = addArcList(interval, currentArcs_[i]);
		current_[slots_.trainHold + i] = static_cast<std::int32_t>(intern(train.holdText));
	}
	currentPlatforms_.assign(snapshot.platforms.size(), {});
	currentDestinations_.assign(snapshot.platforms.size(), {});
	for (std::size_t i = 0; i < snapshot.platforms.size(); ++i) {
		internDestinations(snapshot.platforms[i].destinations, currentDestinations_[i]);
		current_[slots_.platformDestinations + i] = addDestinationList(interval, currentDestinations_[i]);
		internEntries(snapshot.platforms[i].passengers, currentPlatforms_[i]);
		current_[slots_.platformList + i] = addPlatformList(interval, currentPlatforms_[i]);
		current_[slots_.platformCount + i] = snapshot.platforms[i].passengerCount;
		current_[slots_.platformHeld + i] = snapshot.platforms[i].heldCount;
	}
	recordPlanCounts(snapshot, true);
	interval.keyframe = current_;
	intervals_.push_back(std::move(interval));
	refreshBytes();
}

void GuiReplayHistory::putValue(std::size_t slot, std::int32_t value) {
	if (current_[slot] == value)
		return;
	current_[slot] = value;
	intervals_.back().changes.push_back({static_cast<std::uint32_t>(slot), value});
}

void GuiReplayHistory::recordPlanCounts(const GuiSimulationSnapshot& snapshot, bool keyframe) {
	const auto write = [this, keyframe](std::size_t slot, int value) {
		if (keyframe)
			current_[slot] = value;
		else
			putValue(slot, value);
	};
	std::size_t slot = slots_.platformGroups;
	for (const auto& platform : snapshot.platforms)
		for (int count : platform.waitingGroups)
			write(slot++, count);
	for (const auto& station : snapshot.stationPlanTotals) {
		write(slot++, station.totals.leftBehind);
		write(slot++, station.totals.missedConnections);
		write(slot++, station.totals.replanned);
	}
}

// Appends the difference between `snapshot` and the state of the second before to the last interval.
void GuiReplayHistory::addChanges(const GuiSimulationSnapshot& snapshot) {
	Interval& interval = intervals_.back();
	// A second that was not recorded shows the state of the second before it.
	while (lastTime() + 1 < snapshot.timestep) interval.secondEnds.push_back(static_cast<std::uint32_t>(interval.changes.size()));
	for (std::size_t i = 0; i < snapshot.signalStates.size(); ++i) {
		const GuiSignalState& signal = snapshot.signalStates[i];
		putValue(slots_.signalCode + i, signal.code);
		putValue(slots_.signalLevel + i, signal.level);
		putValue(slots_.signalFailed + i, signal.failed ? 1 : 0);
	}
	for (std::size_t i = 0; i < snapshot.sectionStates.size(); ++i) {
		const GuiSectionState& section = snapshot.sectionStates[i];
		putValue(slots_.sectionFlags + i, (section.prepared ? kSectionPrepared : 0) | (section.blocked ? kSectionBlocked : 0));
	}
	for (std::size_t i = 0; i < snapshot.trains.size(); ++i) {
		const GuiTrainState& train = snapshot.trains[i];
		putValue(slots_.trainOut + i, (train.outOfSimulation ? kTrainOut : 0) | (train.entered ? kTrainEntered : 0));
		putValue(slots_.trainOnboard + i, train.currentOnboardPassengers);
		if (!sameArcs(currentArcs_[i], train.occupiedArcs)) {
			currentArcs_[i] = train.occupiedArcs;
			putValue(slots_.trainArcs + i, addArcList(interval, currentArcs_[i]));
		}
		putValue(slots_.trainHold + i, static_cast<std::int32_t>(intern(train.holdText)));
	}
	for (std::size_t i = 0; i < snapshot.platforms.size(); ++i) {
		const std::vector<GuiPassengerState>& listed = snapshot.platforms[i].passengers;
		std::vector<std::uint32_t>& known = currentPlatforms_[i];
		if (!sameEntries(listed, known)) {
			internEntries(listed, known);
			putValue(slots_.platformList + i, addPlatformList(interval, known));
		}
		putValue(slots_.platformCount + i, snapshot.platforms[i].passengerCount);
		putValue(slots_.platformHeld + i, snapshot.platforms[i].heldCount);
		std::vector<std::uint32_t>& counts = currentDestinations_[i];
		if (!sameDestinations(snapshot.platforms[i].destinations, counts)) {
			internDestinations(snapshot.platforms[i].destinations, counts);
			putValue(slots_.platformDestinations + i, addDestinationList(interval, counts));
		}
	}
	recordPlanCounts(snapshot, false);
	interval.secondEnds.push_back(static_cast<std::uint32_t>(interval.changes.size()));
	refreshBytes();
}

void GuiReplayHistory::refreshBytes() {
	Interval& last = intervals_.back();
	intervalBytes_ -= last.bytes;
	last.bytes = intervalPayload(last);
	intervalBytes_ += last.bytes;
	stateBytes_ = statePayload();
}

void GuiReplayHistory::evictOldest() {
	intervalBytes_ -= intervals_.front().bytes;
	intervals_.pop_front();
	truncated_ = true;
	const int first = firstTime();
	if (cached_ && cachedTime_ < first)
		cached_.reset();
	for (auto entry = handedOut_.begin(); entry != handedOut_.end();)
		entry = entry->first < first ? handedOut_.erase(entry) : std::next(entry);
}

void GuiReplayHistory::enforceBudget() {
	while (payloadBytes() > budget_ && intervals_.size() > 1) evictOldest();
	if (payloadBytes() > budget_) {
		clear();
		oversize_ = true;
	}
}

void GuiReplayHistory::record(const std::shared_ptr<const GuiSimulationSnapshot>& snapshot) {
	if (!snapshot || oversize_)
		return;
	const GuiSimulationSnapshot& now = *snapshot;
	bool newInterval = false;
	if (!intervals_.empty()) {
		if (now.timestep <= lastTime())
			return;
		newInterval = now.timestep >= intervals_.back().startTime + keyframeInterval_;
		const bool finalStep = now.timestep >= now.totalTimesteps - 1;
		// The counts are compared at every step, the static fields at the first second of an interval and at the last step
		// of the run. A change is detected late, and the seconds before the detection are dropped with the old layout.
		if (!sameCounts(layout_, now) || ((newInterval || finalStep) && !sameStatic(layout_, now))) {
			resetRecording();
			truncated_ = true;
		}
	}
	if (intervals_.empty()) {
		makeLayout(now);
		startInterval(now);
	} else if (newInterval) {
		startInterval(now);
	} else {
		addChanges(now);
	}
	enforceBudget();
}

std::shared_ptr<const GuiSimulationSnapshot> GuiReplayHistory::at(int time) const {
	if (intervals_.empty())
		return {};
	const int second = std::clamp(time, firstTime(), lastTime());
	if (cached_ && cachedTime_ == second)
		return cached_;
	std::shared_ptr<const GuiSimulationSnapshot> snapshot;
	const auto known = handedOut_.find(second);
	if (known != handedOut_.end())
		snapshot = known->second.lock();
	if (!snapshot) {
		const auto after = std::upper_bound(intervals_.begin(), intervals_.end(), second, [](int value, const Interval& entry) { return value < entry.startTime; });
		const Interval& interval = *std::prev(after);
		std::vector<std::int32_t> values = interval.keyframe;
		const std::size_t seconds = std::min(static_cast<std::size_t>(second - interval.startTime), interval.secondEnds.size());
		const std::size_t end = seconds == 0 ? 0 : interval.secondEnds[seconds - 1];
		for (std::size_t i = 0; i < end; ++i) values[interval.changes[i].slot] = interval.changes[i].value;
		snapshot = expand(interval, values, second);
		if (handedOut_.size() >= kHandedOutLimit) {
			for (auto entry = handedOut_.begin(); entry != handedOut_.end();)
				entry = entry->second.expired() ? handedOut_.erase(entry) : std::next(entry);
		}
		handedOut_[second] = snapshot;
	}
	cached_ = std::move(snapshot);
	cachedTime_ = second;
	return cached_;
}

std::shared_ptr<const GuiSimulationSnapshot> GuiReplayHistory::expand(const Interval& interval, const std::vector<std::int32_t>& values,
	int time) const {
	auto snapshot = std::make_shared<GuiSimulationSnapshot>();
	snapshot->timestep = time;
	snapshot->totalTimesteps = layout_.totalTimesteps;

	snapshot->trains = layout_.trains;
	for (std::size_t i = 0; i < snapshot->trains.size(); ++i) {
		GuiTrainState& train = snapshot->trains[i];
		train.entered = (values[slots_.trainOut + i] & kTrainEntered) != 0;
		train.outOfSimulation = (values[slots_.trainOut + i] & kTrainOut) != 0;
		train.currentOnboardPassengers = values[slots_.trainOnboard + i];
		train.holdText = strings_[static_cast<std::size_t>(values[slots_.trainHold + i])];
		const auto list = static_cast<std::size_t>(values[slots_.trainArcs + i]);
		const std::size_t from = list == 0 ? 0 : interval.arcEnds[list - 1];
		train.occupiedArcs.assign(interval.arcs.begin() + static_cast<std::ptrdiff_t>(from),
			interval.arcs.begin() + static_cast<std::ptrdiff_t>(interval.arcEnds[list]));
	}
	deriveTrains(*snapshot);

	snapshot->signalStates = layout_.signalStates;
	for (std::size_t i = 0; i < snapshot->signalStates.size(); ++i) {
		GuiSignalState& signal = snapshot->signalStates[i];
		signal.code = values[slots_.signalCode + i];
		signal.level = values[slots_.signalLevel + i];
		signal.failed = values[slots_.signalFailed + i] != 0;
	}

	snapshot->sectionStates = layout_.sectionStates;
	for (std::size_t i = 0; i < snapshot->sectionStates.size(); ++i) {
		GuiSectionState& section = snapshot->sectionStates[i];
		section.prepared = (values[slots_.sectionFlags + i] & kSectionPrepared) != 0;
		section.blocked = (values[slots_.sectionFlags + i] & kSectionBlocked) != 0;
	}

	snapshot->stationPlanTotals = layout_.stations;
	std::size_t stationSlot = slots_.stationTotals;
	for (auto& station : snapshot->stationPlanTotals) {
		station.totals.leftBehind = values[stationSlot++];
		station.totals.missedConnections = values[stationSlot++];
		station.totals.replanned = values[stationSlot++];
	}
	snapshot->platforms = layout_.platforms;
	for (std::size_t i = 0; i < snapshot->platforms.size(); ++i) {
		const auto list = static_cast<std::size_t>(values[slots_.platformList + i]);
		const std::size_t from = list == 0 ? 0 : interval.platformEnds[list - 1];
		GuiPlatformState& platform = snapshot->platforms[i];
		platform.passengerCount = values[slots_.platformCount + i];
		platform.heldCount = values[slots_.platformHeld + i];
		for (std::size_t group = 0; group < platform.waitingGroups.size(); ++group)
			platform.waitingGroups[group] = values[slots_.platformGroups + i * platform.waitingGroups.size() + group];
		const auto counts = static_cast<std::size_t>(values[slots_.platformDestinations + i]);
		const std::size_t countsFrom = counts == 0 ? 0 : interval.destinationEnds[counts - 1];
		for (std::size_t k = countsFrom; k < interval.destinationEnds[counts]; k += 2)
			platform.destinations.push_back({strings_[interval.destinationEntries[k]], static_cast<int>(interval.destinationEntries[k + 1])});
		const std::size_t to = interval.platformEnds[list];
		platform.passengers.reserve((to - from) / kStringsPerEntry);
		for (std::size_t k = from; k < to; k += kStringsPerEntry) {
			const std::uint32_t* at = &interval.platformEntries[k];
			platform.passengers.push_back({strings_[at[0]], strings_[at[1]], strings_[at[2]], strings_[at[3]], strings_[at[4]], strings_[at[5]], static_cast<PassengerWait::Group>(at[6]), strings_[at[7]]});
		}
	}

	if (trains_) {
		for (std::size_t i = 0; i < trains_->messageSteps.size(); ++i)
			if (guiVirtualCouplingMessageShown(trains_->messageSteps[i], time))
				snapshot->virtualCouplingMessages.push_back({trains_->messageSteps[i], trains_->messageTrains[i], trains_->messageTexts[i]});
		appendLatestStationCalls(trains_->stationCalls, time, snapshot->stationCalls);
		for (const GuiTrackClosure& closure : trains_->trackClosures)
			// A speed restriction ends at its end second, a closure after it, as in buildGuiSimulationSnapshot.
			if (time >= closure.startSeconds && (closure.maxSpeedKmh > 0.0 ? time < closure.endSeconds : time <= closure.endSeconds))
				snapshot->trackClosures.push_back(closure);
	}
	return snapshot;
}

// Sets the position, the speed and the wagon positions of the trains the way buildGuiSimulationSnapshot does, from the
// train source. Without one they keep their defaults.
void GuiReplayHistory::deriveTrains(GuiSimulationSnapshot& snapshot) const {
	if (!trains_)
		return;
	const int time = snapshot.timestep;
	const std::size_t count = std::min(snapshot.trains.size(), trains_->trains.size());
	for (std::size_t i = 0; i < count; ++i) {
		const GuiReplayTrains::Train& source = trains_->trains[i];
		GuiTrainState& train = snapshot.trains[i];
		if (time >= 0 && time < source.speed.size)
			train.speedKmh = source.speed.at(time) * 3.6;
		if (!source.validRoute || static_cast<std::size_t>(source.routeIndex) >= trains_->routes.size() || time < 0 || time >= source.position.size)
			continue;
		const GuiReplayTrains::Route& route = trains_->routes[static_cast<std::size_t>(source.routeIndex)];
		const double position = source.position.at(time);
		train.routeAxisPosition = position;
		train.wagonHeadPositions.reserve(static_cast<std::size_t>(train.wagonCount + 1));
		train.wagonTailPositions.reserve(static_cast<std::size_t>(train.wagonCount + 1));
		for (int wagon = 0; wagon <= train.wagonCount; ++wagon) {
			train.wagonHeadPositions.push_back(wagonXPosition(route, source, position, wagon));
			train.wagonTailPositions.push_back(wagonXPosition(route, source, position, wagon + 1));
		}
	}
}
