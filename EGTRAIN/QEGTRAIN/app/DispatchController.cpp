#include <QElapsedTimer>
#include "app/DispatchController.h"
#include "io/LiveFrame.h"
#include "io/LiveServer.h"
#include "scene/SceneValidator.h"
#include "scene/SignallingLevel.h"
#include "scene/Utf8Path.h"
#include "simulation/Simulation.h"
#include "simulation/PassengerResults.h"
#include "simulation/SimulationRun.h"
#include "simulation/SimulationWorker.h"
#include "simulation/TrainLockup.h"
#include "util/Log.h"
#include "util/portability.h" // localtime_r shim on MSVC
#include "util/PlaybackProfiler.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <regex>
#include <chrono>
#include <memory>
#include <map>
#include <string_view>
#include <utility>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

using namespace std;

namespace {
// Makes the folder at the UTF-8 path and the folders above it. Returns the reason when that fails.
std::error_code ensureDirectory(const string& path) {
	std::error_code error;
	std::filesystem::create_directories(pathFromUtf8(path), error);
	return error;
}

// Removes the file at the UTF-8 path when it exists. Returns the reason when that fails.
std::error_code removeRunOutput(const string& path) {
	std::error_code error;
	std::filesystem::remove(pathFromUtf8(path), error);
	return error;
}

// Makes the output folder of a run and its subfolders. Returns the error when one of them cannot be made.
std::optional<SceneDiagnostic> makeRunOutputFolders(const string& outputFolder) {
	for (const char* subfolder : {"", "/TrainTrajectories", "/PassengerStatus", "/TrainTrajectories/RoutesGenerated"}) {
		const std::string folder = outputFolder + subfolder;
		if (const std::error_code error = ensureDirectory(folder)) {
			SceneDiagnostic diagnostic;
			diagnostic.code = "run.output.folder";
			diagnostic.message = "Cannot create the output folder " + folder + ": " + error.message();
			return diagnostic;
		}
	}
	return std::nullopt;
}

// Makes the output folder of a run and its subfolders, and removes the file that Train::printTrainServicePathDiagram
// appends to, so each run starts without it. A run without a passenger history also removes the PassengerEvents.txt of an
// earlier run, which it does not write. Lock-up notices and train separations belong to this run only. Returns the error when
// one of them fails.
std::optional<SceneDiagnostic> prepareRunOutput(const string& outputFolder, bool passengerHistory) {
	if (std::optional<SceneDiagnostic> failure = makeRunOutputFolders(outputFolder))
		return failure;
	std::vector<std::string> stale = {outputFolder + "/TrainTrajectories/TrainServicePathDiagram.txt", outputFolder + "/Lockups.txt",
		outputFolder + "/TrainTrajectories/TrainSeparation.csv"};
	if (!passengerHistory)
		stale.push_back(outputFolder + "/PassengerStatus/PassengerEvents.txt");
	for (const std::string& path : stale)
		if (const std::error_code error = removeRunOutput(path)) {
			SceneDiagnostic diagnostic;
			diagnostic.code = "run.output.file";
			diagnostic.message = "Cannot write " + path + ": " + error.message();
			return diagnostic;
		}
	return std::nullopt;
}

// The step range of a signal failure or track closure in the simulation (see
// Apply_Signal_Failures_Mixed_Signalling): from the start, and to the end when
// the incident has one.
bool sectionIncidentActive(const SimulationIncident& incident, int step) {
	if ((incident.type != IncidentType::SignalFailure && incident.type != IncidentType::TrackClosure)
		|| step < incident.startSeconds)
		return false;
	const bool hasEnd = incident.hasEndSeconds || incident.endSeconds != 0.0;
	return !hasEnd || step <= incident.endSeconds;
}

// What names a train in a snapshot and does not change during a run.
GuiTrainState trainIdentity(int index, const Train& train) {
	GuiTrainState state;
	state.index = index;
	state.id = train.ID;
	state.type = train.type;
	state.description = train.trainDescription;
	state.operatingCode = train.operatingCode;
	state.serviceId = train.serviceId;
	state.occurrence = train.serviceOccurrence;
	state.routeIndex = train.indexOfRoute;
	return state;
}

// The arcs of every block section from the rear of a train to its head, which is at this place (m) on the route.
std::vector<GuiOccupiedArc> arcsUnderTrain(const Route& route, double head, double length) {
	std::vector<GuiOccupiedArc> arcs;
	for (const Section& section : route.sequence_of_block_sections)
		if (section.start_node.X * 1000 <= head && section.end_node.X * 1000 > head - length)
			for (const Arc& arc : section.arcs_in_signalling_block_section)
				arcs.push_back({section.trackLineId, arc.startNode.X});
	return arcs;
}
} // namespace

GuiSimulationSnapshot buildGuiSimulationSnapshot(const SimulationRun& run, int step, const std::vector<std::string>& watchedPassengers) {
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = step;
	snapshot.totalTimesteps = run.settings.times;

	snapshot.trains.reserve(static_cast<std::size_t>(run.numTrains));
	for (int i = 0; i < run.numTrains; ++i) {
		const Train& train = run.trains[i];
		GuiTrainState state = trainIdentity(i, train);
		const bool validRoute = train.indexOfRoute >= 0 && train.indexOfRoute < static_cast<int>(run.infra.routes.size());
		state.reversedDirection = validRoute ? run.infra.routes[train.indexOfRoute].reversed_direction : false;
		state.wagonCount = static_cast<int>(train.number_of_wagons);
		state.length = train.train_length;
		state.departureTime = static_cast<int>(train.departure_time);
		state.outOfSimulation = train.OutOfSimulation;
		state.entered = train.CanEnter;
		state.speedKmh = train.speedKmhAt(step);
		state.currentOnboardPassengers = train.Current_OnBoard_Passengers;
		state.maxOnboardPassengers = train.MAX_OnBoard_Passengers;
		if (train.connectionHold >= 0 && static_cast<std::size_t>(train.connectionHold) < run.appliedMeasures.size())
			state.holdText = connectionHoldText(run.appliedMeasures[static_cast<std::size_t>(train.connectionHold)]);
		else
			state.holdText = rollingStockHoldText(run, train, step);

		if (validRoute && step >= 0 && step < static_cast<int>(train.instant_spatial_position.size())) {
			state.routeAxisPosition = train.instant_spatial_position[static_cast<std::size_t>(step)];
			state.wagonHeadPositions.reserve(static_cast<std::size_t>(state.wagonCount + 1));
			state.wagonTailPositions.reserve(static_cast<std::size_t>(state.wagonCount + 1));
			for (int wagon = 0; wagon <= state.wagonCount; ++wagon) {
				state.wagonHeadPositions.push_back(trainXPositionOf(train, step, wagon));
				state.wagonTailPositions.push_back(trainXPositionOf(train, step, wagon + 1));
			}
		}

		if (guiTrainPublishesOccupiedArcs(state) && validRoute && state.entered && step >= state.departureTime)
			state.occupiedArcs = arcsUnderTrain(run.infra.routes[train.indexOfRoute], state.routeAxisPosition, train.train_length);
		snapshot.trains.push_back(std::move(state));
	}

	// One entry per section ID and direction: a section that several routes
	// share has a copy, and a code, in each of them.
	GuiSignalStateList signalStates;
	const auto appendSignal = [&signalStates](std::string_view id, const Section& section, bool reversed) {
		if (!id.empty())
			signalStates.merge(id, reversed, static_cast<int>(section.code), section.SignallingLevel);
	};
	std::map<std::string, GuiSectionState> sectionStates;
	const int routeCount = std::min(run.infra.numRoutes, static_cast<int>(run.infra.routes.size()));
	for (int routeIndex = 0; routeIndex < routeCount; ++routeIndex) {
		const Route& route = run.infra.routes[routeIndex];
		for (int sectionIndex = 0; sectionIndex < route.N_Block_Sections; ++sectionIndex) {
			const Section& section = route.sequence_of_block_sections[sectionIndex];
			const std::string& id = section.ID;
			if (!id.empty()) {
				auto& state = sectionStates[id];
				state.sectionId = id;
				// Route copies intentionally merge by section ID. Any nonzero
				// signalling code, including an approach aspect, reports the
				// permissive-signalling cue. It is not a reservation or a
				// guarantee for the selected route direction.
				state.prepared = state.prepared || guiSectionReportsPermissiveSignalling(section.code);
			}
			if (id.find('/') == std::string::npos) {
				appendSignal(id, section, route.reversed_direction);
				continue;
			}
			const std::size_t first = id.find("@-");
			const std::size_t middle = id.find("/@", first == std::string::npos ? 0 : first + 1);
			const std::size_t last = id.find("@-", middle == std::string::npos ? 0 : middle + 1);
			if (first != std::string::npos && middle != std::string::npos && last != std::string::npos) {
				appendSignal(std::string_view(id).substr(0, first + 1), section, route.reversed_direction);
				appendSignal(std::string_view(id).substr(middle + 1, last - middle), section, route.reversed_direction);
			}
		}
	}
	// A failed or closed section is blocked for as long as the incident is active;
	// only a signal_failure marks signal heads as failed. A speed restriction blocks nothing and is drawn from its start up
	// to its end, as long as the trains keep to it.
	for (const SimulationIncident& incident : run.incidents) {
		if (incident.type == IncidentType::SpeedRestriction) {
			if (step >= incident.startSeconds && step < incident.endSeconds)
				snapshot.trackClosures.push_back({incident.id, incident.startSeconds, incident.endSeconds, incident.resolvedSectionIDs, incident.maxSpeedKmh});
			continue;
		}
		if (!sectionIncidentActive(incident, step))
			continue;
		if (incident.type == IncidentType::TrackClosure)
			snapshot.trackClosures.push_back({incident.id, incident.startSeconds, incident.endSeconds, incident.resolvedSectionIDs});
		for (const std::string& id : incident.resolvedSectionIDs) {
			if (id.empty())
				continue;
			auto& state = sectionStates[id];
			state.sectionId = id;
			state.blocked = true;
			if (incident.type == IncidentType::SignalFailure)
				signalStates.fail(id);
		}
	}
	snapshot.signalStates = signalStates.take();
	snapshot.sectionStates.reserve(sectionStates.size());
	for (auto& entry : sectionStates)
		snapshot.sectionStates.push_back(std::move(entry.second));

	// The passenger of a waiting ID, the first of the list when an ID repeats, or null.
	const bool indexed = run.passengerIndex.covers(run.passengers);
	const auto passengerOf = [&run, indexed](const std::string& id) -> const Passenger* {
		if (!indexed)
			return nullptr;
		const std::vector<Passenger*>& found = run.passengerIndex.find(id);
		return found.empty() ? nullptr : found.front();
	};

	const auto listPassenger = [&run](const Passenger& passenger) {
		GuiPassengerState state;
		state.id = passenger.ID;
		state.name = run.passengerNames.of(passenger.ID);
		state.status = passengerStatusName(passenger.CurrentStatus);
		state.waitingPlatform = passenger.Current_WaitingStationPlatformID;
		state.nextTrain = passenger.Current_Train_To_Wait;
		const auto journey = std::find_if(passenger.Journeys.begin(), passenger.Journeys.end(),
			[&passenger](const Journey& value) { return value.ID == passenger.current_JourneyID; });
		if (journey != passenger.Journeys.end()) {
			const auto trip = std::find_if(journey->Trips.begin(), journey->Trips.end(),
				[&passenger](const Trip& value) { return value.TripID == passenger.current_TripID; });
			if (trip != journey->Trips.end())
				state.nextDestination = trip->Arr_Station_ID;
			state.finalDestination = journey->Arr_Station_ID;
		}
		state.group = passenger.waitingGroup();
		return state;
	};

	for (const StationPlatform& platform : run.platforms) {
		GuiPlatformState state;
		state.stationId = platform.StationID;
		state.platformId = platform.ID;
		state.maxVolume = platform.Max_Passenger_Volume;
		// Without the passenger GUI the run keeps no platform lists, but its passenger flow counts who waits where.
		// With it the lists hold only the first passengers, so the flow counts the rest too.
		const bool flowCounts = run.passengerFlow.covers(run.passengers);
		const std::size_t waitingCount = flowCounts
			? static_cast<std::size_t>(run.passengerFlow.waitingCount(platform.StationID, platform.ID))
			: platform.Current_List_Pax_On_Platform.size();
		state.passengerCount = static_cast<int>(waitingCount);
		state.heldCount = flowCounts
			? run.passengerFlow.heldCount(platform.StationID, platform.ID)
			: platform.Current_N_Held;
		if (flowCounts)
			state.waitingGroups = run.passengerFlow.waitingGroups(platform.StationID, platform.ID);
		const std::size_t listed = std::min(waitingCount, static_cast<std::size_t>(kGuiPlatformPassengerIcons));
		state.passengers.reserve(listed);
		for (const auto& waiting : platform.Current_List_Pax_On_Platform) {
			if (state.passengers.size() == listed)
				break;
			const Passenger* passenger = passengerOf(waiting.first);
			if (passenger)
				state.passengers.push_back(listPassenger(*passenger));
			else
				state.passengers.push_back(GuiPassengerState{waiting.first, {}, {}, {}, {}, {}});
		}
		// every passenger who waits, by the destination of the journey, for the card of the station
		if (run.settings.PAX_GUI && flowCounts) {
			for (auto& entry : run.passengerFlow.destinationCounts(platform.StationID, platform.ID))
				state.destinations.push_back({std::move(entry.first), entry.second});
		} else {
			std::map<std::string_view, int> byDestination;
			for (const auto& waiting : platform.Current_List_Pax_On_Platform) {
				const Passenger* passenger = passengerOf(waiting.first);
				// without a passenger flow the list holds every waiting passenger
				if (!flowCounts)
					++state.waitingGroups[passenger ? passenger->waitingGroup() : PassengerWait::FirstPlan];
				if (!passenger)
					continue;
				const auto journey = std::find_if(passenger->Journeys.begin(), passenger->Journeys.end(),
					[passenger](const Journey& value) { return value.ID == passenger->current_JourneyID; });
				if (journey != passenger->Journeys.end() && !journey->Arr_Station_ID.empty())
					++byDestination[journey->Arr_Station_ID];
			}
			state.destinations.reserve(byDestination.size());
			for (const auto& entry : byDestination)
				state.destinations.push_back({std::string(entry.first), entry.second});
		}
		std::stable_sort(state.destinations.begin(), state.destinations.end(),
			[](const GuiDestinationCount& x, const GuiDestinationCount& y) { return x.count > y.count; });
		snapshot.platforms.push_back(std::move(state));
	}

	if (!run.passengers.empty()) {
		snapshot.stationCalls = latestStationCalls(run, step);
		for (const Stations& station : run.infra.stations) {
			const auto found = run.stationPlanTotals.find(station.stationName);
			snapshot.stationPlanTotals.push_back({station.stationName, found == run.stationPlanTotals.end() ? StationPlanTotals{} : found->second});
		}
	}

	if (!watchedPassengers.empty()) {
		std::vector<std::string> trainNames;
		trainNames.reserve(static_cast<std::size_t>(run.numTrains));
		for (int n = 0; n < run.numTrains; ++n)
			trainNames.push_back(run.trains[static_cast<std::size_t>(n)].trainDescription);
		const int clock = step + run.settings.startingSimulationTime;
		snapshot.watchedPassengers.reserve(watchedPassengers.size());
		for (const std::string& id : watchedPassengers) {
			const Passenger* passenger = passengerOf(id);
			if (passenger != nullptr) {
				snapshot.watchedPassengers.push_back(monitoredPassenger(run, *passenger, clock, trainNames));
			} else {
				snapshot.watchedPassengers.emplace_back();
				snapshot.watchedPassengers.back().id = id;
			}
		}
	}

	const std::size_t messageCount = std::min({run.vcMsgTimestep.size(), run.vcMsgTrain.size(), run.vcMsgText.size()});
	for (std::size_t i = 0; i < messageCount; ++i) {
		if (guiVirtualCouplingMessageShown(run.vcMsgTimestep[i], step))
			snapshot.virtualCouplingMessages.push_back({run.vcMsgTimestep[i], run.vcMsgTrain[i], run.vcMsgText[i]});
	}
	return snapshot;
}

//-------

// simulation object (global variable)
DispatchController simulation;

// The controller hands out the run of the process, defaultRun(), which the window, the canvas and the tests share.
SimulationRun& DispatchController::mutableRun() {
	return defaultRun();
}

const SimulationRun& DispatchController::run() const {
	return defaultRun();
}

std::vector<SceneDiagnostic> DispatchController::prepareScene(const SceneModel& scene,
	const std::string& selectedScenarioId, const SceneRunSelection& selectedOccurrences) {
	using DetailClock = std::chrono::steady_clock;
	// A new run starts without a passenger that the window asked about, and without a search.
	watchPassengers({});
	watchChanged_ = false;
	{
		const std::lock_guard<std::mutex> lock(watchMutex_);
		searchQuery_.reset();
		searchDone_.reset();
		searchWaiting_ = false;
	}
	const char* detailGate = std::getenv("QEGTRAIN_STARTUP_NATIVE_DETAIL");
	const char* timingGate = std::getenv("QEGTRAIN_STARTUP_TIMING");
	const bool detailEnabled = detailGate && std::strcmp(detailGate, "1") == 0
		&& timingGate && std::strcmp(timingGate, "1") == 0;
	static unsigned long long detailInvocation = 0;
	const unsigned long long invocation = detailEnabled ? ++detailInvocation : 0;
	const auto now = [detailEnabled] {
		return detailEnabled ? DetailClock::now() : DetailClock::time_point{};
	};
	const auto started = now();
	std::chrono::nanoseconds resetSetupTime{};
	std::chrono::nanoseconds validationTime{};
	std::chrono::nanoseconds infrastructureTime{};
	std::chrono::nanoseconds operationsTime{};
	std::chrono::nanoseconds outputTime{};
	const auto elapsed = [](DetailClock::time_point from, DetailClock::time_point to) {
		return std::chrono::duration_cast<std::chrono::nanoseconds>(to - from);
	};
	const auto reportDetail = [&](const char* stage) {
		if (!detailEnabled)
			return;
		const auto total = resetSetupTime + validationTime + infrastructureTime + operationsTime + outputTime;
		const auto milliseconds = [](std::chrono::nanoseconds duration) {
			return std::chrono::duration<double, std::milli>(duration).count();
		};
		// A marker line of the startup timing, written as it is and not through the logging core.
		std::fprintf(stdout, "QEGTRAIN_NATIVE_DETAIL invocation=%llu total_ms=%.6f reset_setup_ms=%.6f runnable_validation_ms=%.6f infrastructure_signalling_ms=%.6f operations_ms=%.6f output_directory_setup_ms=%.6f stage=%s\n",
			invocation, milliseconds(total), milliseconds(resetSetupTime), milliseconds(validationTime),
			milliseconds(infrastructureTime), milliseconds(operationsTime), milliseconds(outputTime), stage);
		std::fflush(stdout);
	};

	beginScenePreparation();
	if (live_) {
		liveSceneName_ = scene.name;
		liveSceneHasPassengers_ = scene.hasPassengers();
	}
	const std::optional<double> effectiveDurationOverride = initial_variables.durationOverride
		? std::optional<double>(initial_variables.times)
		: std::nullopt;
	auto checkpoint = now();
	resetSetupTime = elapsed(started, checkpoint);
	std::vector<SceneDiagnostic> diagnostics = validateRunnableScene(scene, selectedOccurrences,
		effectiveDurationOverride);
	auto next = now();
	validationTime = elapsed(checkpoint, next);
	checkpoint = next;
	if (hasErrors(diagnostics)) {
		resetState();
		reportDetail("runnable_validation_failure");
		return diagnostics;
	}

	// The scenario and then --signalling-level-override change the levels of the signalling areas of the run, not those of the scene.
	std::optional<SceneModel> changed = sceneAsRunByScenario(scene, sceneRunScenario(scene, selectedScenarioId));
	if (initial_variables.signallingLevelOverride != SignallingLevelOverride::None) {
		if (!changed)
			changed = scene;
		for (SceneSignallingArea& area : changed->signallingAreas)
			area.level = overriddenSignallingLevel(area.level, initial_variables.signallingLevelOverride);
	}
	const SceneModel& runScene = changed ? *changed : scene;

	// The run is built apart from the run of the controller, which a failed scene must not leave half built.
	const auto staged = std::make_unique<SimulationRun>();
	const std::vector<SceneDiagnostic> infrastructure =
		buildInfrastructureAndSignallingFromScene(*staged, runScene);
	diagnostics.insert(diagnostics.end(), infrastructure.begin(), infrastructure.end());
	const bool infrastructureFailed = hasErrors(diagnostics);
	if (infrastructureFailed)
		resetState();
	next = now();
	infrastructureTime = elapsed(checkpoint, next);
	checkpoint = next;
	if (infrastructureFailed) {
		reportDetail("infrastructure_signalling_failure");
		return diagnostics;
	}

	const std::vector<SceneDiagnostic> operations =
		buildOperationsFromScene(*staged, runScene, selectedScenarioId, selectedOccurrences);
	diagnostics.insert(diagnostics.end(), operations.begin(), operations.end());
	if (hasErrors(diagnostics)) {
		resetState();
		next = now();
		operationsTime = elapsed(checkpoint, next);
		reportDetail("operations_failure");
		return diagnostics;
	}
	next = now();
	operationsTime = elapsed(checkpoint, next);
	checkpoint = next;

	initial_variables.OutputMainFolder = resolvedNextRunOutputFolder();
	if (std::optional<SceneDiagnostic> failure = prepareRunOutput(initial_variables.OutputMainFolder, initial_variables.passengerHistory)) {
		diagnostics.push_back(std::move(*failure));
		resetState();
		reportDetail("output_directory_failure");
		return diagnostics;
	}
	// The run reads its settings from this copy.
	staged->settings = initial_variables;
	mutableRun().adopt(std::move(*staged));
	trainStops_.clear();
	shortTurns_.clear();
	for (int index = 0; index < run().numTrains; ++index)
		trainStops_.push_back(runStops(run(), run().trains[static_cast<std::size_t>(index)]));
	// The short turns that the layout allows, found once: the run does not change the timetables, platforms or routes. Only a train of
	// the same composition whose route runs the other way can be the return (shortTurnLayoutRefusal), so only those are checked.
	std::map<std::pair<std::string, std::string>, std::vector<int>> callers; // the trains by the stations they call at and composition
	for (int index = 0; index < run().numTrains; ++index)
		for (const RunStop& stop : trainStops_[static_cast<std::size_t>(index)])
			if (std::vector<int>& trains = callers[{stop.station, run().trains[static_cast<std::size_t>(index)].compositionId}];
				trains.empty() || trains.back() != index)
				trains.push_back(index);
	const auto reversed = [this](const Train& train) {
		return run().infra.routes[static_cast<std::size_t>(train.indexOfRoute)].reversed_direction;
	};
	shortTurns_.resize(static_cast<std::size_t>(run().numTrains));
	for (int index = 0; index < run().numTrains; ++index) {
		const Train& train = run().trains[static_cast<std::size_t>(index)];
		for (int stop = 1; stop < static_cast<int>(trainStops_[static_cast<std::size_t>(index)].size()); ++stop) {
			const auto found = callers.find({train.Stations[static_cast<std::size_t>(stop)].stationName, train.compositionId});
			if (found == callers.end())
				continue;
			for (const int returning : found->second) {
				const Train& candidate = run().trains[static_cast<std::size_t>(returning)];
				if (reversed(candidate) != reversed(train)
					&& shortTurnLayoutRefusal(run().infra.routes, run().platforms, train, stop, candidate).empty())
					shortTurns_[static_cast<std::size_t>(index)].push_back({stop, returning});
			}
		}
	}
	outputTime = elapsed(checkpoint, now());
	reportDetail("success");
	return diagnostics;
}

std::vector<std::string> DispatchController::trainStopsAhead(int trainIndex, double headMetres) const {
	if (trainIndex < 0 || trainIndex >= static_cast<int>(trainStops_.size()))
		return {};
	return stopsAhead(trainStops_[static_cast<std::size_t>(trainIndex)], headMetres);
}

std::vector<ShortTurnOption> DispatchController::trainShortTurns(int trainIndex, double headMetres) const {
	std::vector<ShortTurnOption> options;
	if (trainIndex < 0 || trainIndex >= static_cast<int>(shortTurns_.size()))
		return options;
	const std::vector<RunStop>& stops = trainStops_[static_cast<std::size_t>(trainIndex)];
	for (const auto& [stop, returning] : shortTurns_[static_cast<std::size_t>(trainIndex)])
		if (!stopsAhead({stops[static_cast<std::size_t>(stop)]}, headMetres).empty())
			options.push_back({stops[static_cast<std::size_t>(stop)].station, returning});
	return options;
}

std::optional<SceneDiagnostic> DispatchController::makeNextRunOutputFolders() const {
	return makeRunOutputFolders(resolvedNextRunOutputFolder());
}

std::string DispatchController::resolvedNextRunOutputFolder() const {
	if (!nextRunOutputFolder_.empty())
		return nextRunOutputFolder_;
	return initial_variables.OutputMainFolder.empty() ? std::string("Output") : initial_variables.OutputMainFolder;
}

// The trains and passengers of the run that the scene replaces are released before the new ones are built.
void DispatchController::beginScenePreparation() {
	snapshotMailbox_.take();
	byHandMeasures_.take(true);
	trainStops_.clear();
	shortTurns_.clear();
	prepareNativeOperationsState(mutableRun());
}

// Reset all native runtime state before loading another canonical scene.
void DispatchController::resetState() {
	snapshotMailbox_.take();
	trainStops_.clear();
	shortTurns_.clear();
	resetNativeInfrastructureState(mutableRun());
	resetNativeOperationsState(mutableRun());
}

std::shared_ptr<const GuiSimulationSnapshot> DispatchController::takeSimulationSnapshot() {
	return snapshotMailbox_.take();
}

// The live stream of the process and the state of the run that publishes to it. Only the thread that runs
// the steps uses the members other than the server, and startLive and stopLive are called while no run goes on.
struct DispatchLive {
	LiveServer server;
	// A state frame for every every-th step.
	int every = 1;
	// The server takes commands, which the run fetches at the top of each step.
	bool commands = false;
	// True from the hello frame of a run to its last event.
	bool inRun = false;
	LiveRunInfo run;
	// Position of the next frame in the run.
	std::uint64_t seq = 0;
	// Number of steps that have run.
	int steps = 0;
	// The snapshot of the last state frame that held the signals.
	std::shared_ptr<const GuiSimulationSnapshot> signalsFrom;
};

namespace {
// Text that is not UTF-8 becomes U+FFFD, so a frame is always made.
std::shared_ptr<const std::string> frameText(const nlohmann::json& frame) {
	return std::make_shared<const std::string>(frame.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

// Reports the outcome of a command that a client sent: applied, or turned down for the reason.
void pushLiveCommandEvent(DispatchLive& live, const LiveCommand& command, const char* rejectedBecause) {
	live.server.pushEvent(frameText(makeCommandEventFrame(live.run, live.seq++, command, live.steps, rejectedBecause)));
}

// Turns down the commands that wait for the run, which will not take them.
void rejectLiveCommands(DispatchLive& live, const char* reason) {
	while (const std::optional<LiveCommand> command = live.server.tryPopCommand())
		pushLiveCommandEvent(live, *command, reason);
}

// Opens the run in the stream: new run id, the time axis of the run and the hello frame with its trains.
void beginLiveRun(DispatchLive& live, const std::string& sceneName, bool hasPassengers, const SimulationRun& run) {
	live.run.runId = randomHex(2);
	live.run.hasPassengers = hasPassengers;
	live.run.sceneName = sceneName;
	const InitialParameters& settings = run.settings;
	live.run.baseTimeSeconds = settings.startingSimulationTime;
	live.run.horizonSteps = static_cast<int>(settings.times);
	live.run.stepSeconds = timestep;
	live.seq = 0;
	live.steps = 0;
	live.signalsFrom.reset();
	live.inRun = true;
	GuiSimulationSnapshot identities;
	identities.trains.reserve(static_cast<std::size_t>(run.numTrains));
	for (int i = 0; i < run.numTrains; ++i)
		identities.trains.push_back(trainIdentity(i, run.trains[i]));
	live.server.pushHello(live.run.runId, frameText(makeHelloFrame(live.run, live.seq++, identities)));
	rejectLiveCommands(live, "no_active_run");
}

// The signal list goes into the first state frame of a run and into each frame in which it differs from the last that held it.
void publishLiveState(DispatchLive& live, const std::shared_ptr<const GuiSimulationSnapshot>& snapshot) {
	const bool withSignals = !live.signalsFrom || liveSignalsChanged(live.signalsFrom->signalStates, snapshot->signalStates);
	if (withSignals)
		live.signalsFrom = snapshot;
	live.server.pushState(frameText(makeStateFrame(live.run, live.seq++, *snapshot, withSignals)));
}

RunCommand toRunCommand(const LiveCommand& command) {
	RunCommand result;
	result.delayMs = command.delayMs;
	switch (command.kind) {
		case LiveCommandKind::Pause:
			result.kind = RunCommandKind::Pause;
			break;
		case LiveCommandKind::Resume:
			result.kind = RunCommandKind::Resume;
			break;
		case LiveCommandKind::Stop:
			result.kind = RunCommandKind::Stop;
			break;
		case LiveCommandKind::SetDelayMs:
			result.kind = RunCommandKind::SetDelayMs;
			break;
	}
	return result;
}

// Hands the commands that clients have sent to the control of the run, which applies them before the
// next step, and reports each in the stream. steps is the number of steps that have run.
void takeLiveCommands(DispatchLive& live, RunControl& control, int steps) {
	live.steps = steps;
	while (const std::optional<LiveCommand> command = live.server.tryPopCommand())
		pushLiveCommandEvent(live, *command, control.submit(toRunCommand(*command)) ? nullptr : "queue_full");
}

// Reports a change in the life of the run, and ends the run in the stream when the event is its last.
// Once the steps have ended the run takes no command, so the ones that wait are turned down first.
void pushLiveEvent(DispatchLive& live, LiveEvent event) {
	if (!live.inRun)
		return;
	rejectLiveCommands(live, "run_ended");
	live.server.pushEvent(frameText(makeEventFrame(live.run, live.seq++, event, live.steps)));
	if (event != LiveEvent::StepsFinished) {
		live.inRun = false;
		live.signalsFrom.reset();
	}
}
} // namespace

DispatchController::DispatchController(QObject* parent) : QObject(parent) {}

DispatchController::~DispatchController() = default;

bool DispatchController::startLive(int port, int every, bool commands, const std::filesystem::path& endpointDirectory, std::string* error) {
	if (live_) {
		if (error)
			*error = "the live stream is running already";
		return false;
	}
	auto live = std::make_unique<DispatchLive>();
	if (!live->server.start(port, commands, endpointDirectory, error))
		return false;
	live->every = std::max(every, 1);
	live->commands = commands;
	live_ = std::move(live);
	return true;
}

void DispatchController::stopLive() {
	live_.reset();
}

void DispatchController::watchPassengers(const std::vector<std::string>& ids) {
	const std::lock_guard<std::mutex> lock(watchMutex_);
	if (watchedPassengers_ != ids)
		watchChanged_ = true;
	watchedPassengers_ = ids;
}

void DispatchController::republishForWatchedPassengers(int step) {
	if (step < 0 || !snapshotsEnabled_ || !watchChanged_.exchange(false))
		return;
	// Only the window gets it: the live stream and the replay already have this step.
	if (snapshotMailbox_.publish(std::make_shared<const GuiSimulationSnapshot>(buildGuiSimulationSnapshot(run(), step, watchedPassengers()))))
		emit snapshotAvailable();
}

std::vector<std::string> DispatchController::watchedPassengers() const {
	const std::lock_guard<std::mutex> lock(watchMutex_);
	return watchedPassengers_;
}

void DispatchController::requestPassengerSearch(const PassengerQuery& query, int request) {
	const std::lock_guard<std::mutex> lock(watchMutex_);
	searchQuery_ = query;
	searchRequest_ = request;
	searchWaiting_ = true;
}

std::optional<PassengerSearchResult> DispatchController::takePassengerSearch() {
	const std::lock_guard<std::mutex> lock(watchMutex_);
	return std::exchange(searchDone_, std::nullopt);
}

void DispatchController::answerPassengerSearch() {
	if (!searchWaiting_.exchange(false))
		return;
	PassengerQuery query;
	int request = 0;
	{
		const std::lock_guard<std::mutex> lock(watchMutex_);
		if (!searchQuery_)
			return;
		query = *searchQuery_;
		request = searchRequest_;
		searchQuery_.reset();
	}
	PassengerSearchResult result = findPassengers(run(), query);
	result.request = request;
	{
		const std::lock_guard<std::mutex> lock(watchMutex_);
		searchDone_ = std::move(result);
	}
	emit passengerSearchReady();
}

std::string DispatchController::liveEndpoint() const {
	return live_ ? live_->server.stateEndpoint() : std::string();
}

void DispatchController::publishSimulationSnapshot(int step) {
	// A run that nothing draws still builds the snapshot of a step for which the live stream has a frame due.
	const bool liveDue = live_ && live_->inRun && step % live_->every == 0;
	if (!snapshotsEnabled_ && !liveDue) {
		PlaybackProfiler::instance().noteTimestep(step);
		return;
	}
	QEGTRAIN_PROFILE_SCOPE("worker/playback_step/snapshot_build_publish", "worker", "");
	std::shared_ptr<const GuiSimulationSnapshot> snapshot;
	{
		QEGTRAIN_PROFILE_SCOPE("worker/playback_step/snapshot_build_publish/build_gui_snapshot", "worker",
			"worker/playback_step/snapshot_build_publish");
		snapshot = std::make_shared<const GuiSimulationSnapshot>(buildGuiSimulationSnapshot(run(), step, watchedPassengers()));
	}
	if (liveDue)
		publishLiveState(*live_, snapshot);
	if (snapshotsEnabled_) {
		replayCandidate_.record(snapshot);
		{
			QEGTRAIN_PROFILE_SCOPE("worker/playback_step/snapshot_build_publish/mailbox_publish", "worker",
				"worker/playback_step/snapshot_build_publish");
			if (snapshotMailbox_.publish(std::move(snapshot)))
				emit snapshotAvailable();
		}
	}
	PlaybackProfiler::instance().noteTimestep(step);
}

void DispatchController::runSimulation() {
	runError_.clear();
	QElapsedTimer timer;
	timer.start();
	try {
		runSimulationStages();
		return;
	} catch (const std::exception& error) {
		runError_ = error.what();
	} catch (...) {
		runError_ = "unknown error";
	}
	EG_LOG(AppRun, Error) << "The run stopped because of an error: " << runError_ << '\n';
	// The live stream has no event for a failed run.
	if (live_)
		pushLiveEvent(*live_, LiveEvent::RunCancelled);
	emit executionFailed(timer.elapsed());
}

void DispatchController::runSimulationStages() {
	runCompleted_ = false;

	SimulationRun& run = mutableRun();
	if (run.numTrains <= 0) {
		emit executionRejected();
		EG_LOG(AppRun, Error) << "ERROR: Cannot run simulation because zero trains were loaded.\n";
		return;
	}

	// The worker of a run in the window made its control before the run, so a stop requested earlier is
	// kept. A run without a worker, as with -g 0, makes one for itself.
	const SimulationWorker* worker = SimulationWorker::active();
	runControl_ = worker ? worker->control() : std::make_shared<RunControl>();

	QElapsedTimer observationTimer;
	observationTimer.start();
	emit executionBegan();
	if (live_)
		beginLiveRun(*live_, liveSceneName_, liveSceneHasPassengers_, run);

	// A stopped run reports its cancellation here and skips the remaining stages.
	const auto stoppedHere = [&] {
		if (!runControl_->isStopRequested())
			return false;
		if (live_)
			pushLiveEvent(*live_, LiveEvent::RunCancelled);
		emit executionReturned(observationTimer.elapsed(), true);
		return true;
	};

	EG_LOG(AppRun, Info) << "\n\nSimulating Train Runs...\n\n";

	Train_Simulation_Mixed_Signalling_With_Passengers(); // Function to Launch EGTRAIN considering passenger flow simulation

	if (stoppedHere())
		return;

	emit executionPostprocessing();
	if (!runSimulationPostprocessing(run, stoppedHere))
		return;
	for (std::size_t index = 0; index < run.lockups.size(); ++index) {
		EG_LOG(AppRun, Warning) << (index == 0 ? "\n" : "")
								<< formatLockupNotice(run.lockups[index], run.settings.startingSimulationTime) << '\n';
	}
	// The window reports the end of the run here. A run without a window leaves it to main.
	if (worker) {
		EG_LOG(AppRun, Info) << "\n End of Simulation";
	}
	runCompleted_ = true;
	if (live_)
		pushLiveEvent(*live_, LiveEvent::RunCompleted);
	emit executionReturned(observationTimer.elapsed(), false);
}

void DispatchController::Train_Simulation_Mixed_Signalling_With_Passengers() {
	SimulationRun& run = mutableRun();
	const InitialParameters& settings = run.settings;
	TrainMovementOrder order(run);
	int lastStep = -1;

	RunControl& control = *runControl_;
	// The commands of live clients are passed to the control at the top of each step and while a pause waits. A paused run also
	// sends the window the step it stands at again when the window asks about other passengers, so that their details show. A
	// search of the passengers that the window asked for is done here too, between two steps.
	const std::function<void()> fetchCommands = [this, &control, &lastStep] {
		if (live_ && live_->commands)
			takeLiveCommands(*live_, control, lastStep + 1);
		answerPassengerSearch();
		if (control.isPauseRequested())
			republishForWatchedPassengers(lastStep);
	};
	byHandMeasures_.open();
	for (int t = 0; t < settings.times; t++) {
		// Queued commands, pause, stop and the step delay take effect here, before the step moves anything.
		if (!control.beginStep(fetchCommands))
			break;
		lastStep = t;
		// The measures that a dispatcher took by hand since the step before take effect now, as a step begins. The last step
		// closes the queue, so that a later measure is refused instead of lost.
		applyQueuedMeasures(run, byHandMeasures_, t, t + 1 == settings.times);
		runSimulationStep(run, t, order);
		publishSimulationSnapshot(t);
	}
	// A stopped run takes no measure either; one that came after the last step it ran is not applied.
	if (const std::size_t dropped = byHandMeasures_.take(true).size()) {
		EG_LOG(AppRun, Info) << dropped << " measure(s) taken by hand came after the last step of the run and were not applied\n";
	}
	if (live_) {
		live_->steps = lastStep + 1;
		pushLiveEvent(*live_, LiveEvent::StepsFinished);
	}
	// The file holds passengers in the network at the last step that ran, including a stopped run.
	// Write it once because each write replaces the file.
	if (lastStep >= 0)
		printCurrentPassengerStatus(lastStep, settings.startingSimulationTime, run.passengers, settings.OutputMainFolder + "/PassengerStatus");
}

std::string DispatchController::printLastTrainServicePathDiagram() {
	SimulationRun& run = mutableRun();
	const InitialParameters& settings = run.settings;
	try {
		// print last services
		for (int i = 0; i < run.numTrains; i++) {
			// print only trains running during simulation (departure_time >= settings.times indicate that trains were not used, e.g. if only sprinters were used, IC are not printed)
			if (run.trains[i].departure_time < settings.times) {
				if (!run.trains[i].OutOfSimulation) {
					TrajectoryEndTimeOverride temporaryEnd(run.trains[i].End_Time, settings.times - 1);
					run.trains[i].printTrainServicePathDiagram(settings.OutputMainFolder + "/TrainTrajectories", -1); // -1 indicates no next service
				} else {
					run.trains[i].printTrainServicePathDiagram(settings.OutputMainFolder + "/TrainTrajectories", -1);
				}
			}
		}
	} catch (const std::exception& error) {
		EG_LOG(AppRun, Error) << error.what() << '\n';
		return error.what();
	}
	return {};
}
