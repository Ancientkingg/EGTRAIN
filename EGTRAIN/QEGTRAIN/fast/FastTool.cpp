// fast_tool: runs a case with the reference engine or the fast engine and compares the two.
//
//   fast_tool arrivals --engine ref|fast --scene DIR [--scenario ID] [--delays FILE] [--duration S] [--out FILE] [--trace FILE]
//   fast_tool shadow   --scene DIR [--scenario ID] [--delays FILE] [--duration S] [--phase NAME]... [--most N]
//   fast_tool bench    --scene DIR [--scenario ID] [--delays FILE] [--duration S] [--runs N]
//
// A delays file has one "service,occurrence,station,seconds" a line, added to the entrance delays of the scenario.
#include "fast/FastEngine.h"
#include "scene/SceneBundle.h"
#include "scene/SceneModel.h"
#include "scene/SceneValidator.h"
#include "simulation/DispatchMeasures.h"
#include "simulation/PassengerFlow.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/Signalling.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {

struct Options {
	std::string command, engine = "ref", scene, scenario, delays, out, trace;
	std::set<std::string> phases;
	int duration = 0, most = 8, runs = 10;
};

Options readOptions(int argc, char** argv) {
	Options options;
	if (argc < 2)
		throw std::runtime_error("usage: fast_tool arrivals|shadow|bench --scene DIR ... (see the top of FastTool.cpp)");
	options.command = argv[1];
	for (int i = 2; i < argc; i += 2) {
		const std::string name = argv[i];
		if (i + 1 >= argc)
			throw std::runtime_error(name + " needs a value");
		const std::string value = argv[i + 1];
		if (name == "--engine") options.engine = value;
		else if (name == "--scene") options.scene = value;
		else if (name == "--scenario") options.scenario = value;
		else if (name == "--delays") options.delays = value;
		else if (name == "--out") options.out = value;
		else if (name == "--trace") options.trace = value;
		else if (name == "--phase") options.phases.insert(value);
		else if (name == "--duration") options.duration = std::stoi(value);
		else if (name == "--most") options.most = std::stoi(value);
		else if (name == "--runs") options.runs = std::stoi(value);
		else throw std::runtime_error("unknown option " + name);
	}
	return options;
}

void addDelays(SceneModel& scene, const std::string& scenarioId, const std::string& file) {
	const SceneScenario* const chosen = sceneRunScenario(scene, scenarioId);
	if (!chosen)
		throw std::runtime_error("The case has no scenario to add the delays to");
	SceneScenario& scenario = scene.scenarios[static_cast<std::size_t>(chosen - scene.scenarios.data())];
	std::ifstream in(file);
	if (!in)
		throw std::runtime_error("Cannot read " + file);
	for (std::string line; std::getline(in, line);) {
		if (line.empty() || line[0] == '#')
			continue;
		std::istringstream fields(line);
		SceneEntranceDelay delay;
		std::string occurrence, seconds;
		std::getline(fields, delay.serviceId, ',');
		std::getline(fields, occurrence, ',');
		std::getline(fields, delay.stationId, ',');
		std::getline(fields, seconds, ',');
		delay.occurrence = std::stoi(occurrence);
		delay.delaySeconds = std::stod(seconds);
		scenario.entranceDelays.push_back(delay);
	}
}

// The run as DispatchController::prepareScene builds it, without an output folder.
std::unique_ptr<SimulationRun> buildRun(const Options& options) {
	SceneLoadResult loaded = loadScenePath(options.scene);
	const auto stopOnErrors = [](const std::vector<SceneDiagnostic>& diagnostics) {
		if (!hasErrors(diagnostics))
			return;
		for (const SceneDiagnostic& diagnostic : diagnostics)
			if (diagnostic.severity == SceneSeverity::Error)
				std::cerr << diagnostic.code << ": " << diagnostic.message << '\n';
		throw std::runtime_error("The case cannot run");
	};
	stopOnErrors(loaded.diagnostics);
	if (!options.delays.empty())
		addDelays(loaded.scene, options.scenario, options.delays);
	initial_variables.exportDetailedTrajectories = false;
	if (options.duration > 0) {
		initial_variables.durationOverride = true;
		initial_variables.times = options.duration;
	}
	stopOnErrors(validateRunnableScene(loaded.scene, {}, options.duration > 0 ? std::optional<double>(options.duration) : std::nullopt));
	const std::optional<SceneModel> changed = sceneAsRunByScenario(loaded.scene, sceneRunScenario(loaded.scene, options.scenario));
	const SceneModel& scene = changed ? *changed : loaded.scene;
	auto staged = std::make_unique<SimulationRun>();
	stopOnErrors(buildInfrastructureAndSignallingFromScene(*staged, scene));
	stopOnErrors(buildOperationsFromScene(*staged, scene, options.scenario, {}));
	staged->settings = initial_variables;
	auto run = std::make_unique<SimulationRun>();
	run->adopt(std::move(*staged));
	return run;
}

struct Output {
	std::ofstream file;
	std::ostream* stream = &std::cout;
	explicit Output(const std::string& path) {
		if (path.empty())
			return;
		file.open(path, std::ios::binary);
		stream = &file;
	}
};

void writeArrivals(const fast::FastModel& model, const fast::FastState& state, const std::string& path) {
	Output out(path);
	*out.stream << "train,stop,station,planned_arrival,arrival,departure\n";
	for (std::size_t j = 0; j < state.trains.size(); ++j)
		for (std::size_t s = 0; s < state.trains[j].stops.size(); ++s) {
			const fast::StopS& stop = state.trains[j].stops[s];
			*out.stream << model.descriptions.text(static_cast<int>(j)) << ',' << s << ','
						<< model.stations.text(model.trains[j].stops[s].station) << ',' << stop.scheduledArrival << ',' << stop.arrival << ','
						<< stop.departure << '\n';
		}
}

// Binary trace: for each step and train in the network int32 step, int32 train, double head, double speed.
void writeTrace(std::ofstream& trace, const fast::FastState& state, int t) {
	for (std::size_t j = 0; j < state.trains.size(); ++j) {
		const fast::TrainS& train = state.trains[j];
		if (!train.entered || train.out)
			continue;
		const std::int32_t head[2] = {t, static_cast<std::int32_t>(j)};
		const double values[2] = {train.head, train.speed};
		trace.write(reinterpret_cast<const char*>(head), sizeof head);
		trace.write(reinterpret_cast<const char*>(values), sizeof values);
	}
}

int arrivals(const Options& options) {
	const std::unique_ptr<SimulationRun> run = buildRun(options);
	const fast::FastModel model = fast::buildFastModel(*run);
	fast::FastState state;
	fast::captureFastState(*run, model, -1, state);
	std::ofstream trace;
	if (!options.trace.empty())
		trace.open(options.trace, std::ios::binary);
	const auto started = std::chrono::steady_clock::now();
	if (options.engine == "fast") {
		for (int t = 0; t < model.steps; ++t) {
			fast::fastStep(model, state, t);
			if (trace.is_open())
				writeTrace(trace, state, t);
		}
	} else if (options.engine == "ref") {
		TrainMovementOrder order(*run);
		for (int t = 0; t < model.steps; ++t) {
			runSimulationStep(*run, t, order);
			if (trace.is_open()) {
				fast::captureFastState(*run, model, t, state);
				writeTrace(trace, state, t);
			}
		}
		fast::captureFastState(*run, model, model.steps - 1, state);
	} else {
		throw std::runtime_error("--engine takes ref or fast");
	}
	std::fprintf(stderr, "%s engine: %d steps, %zu trains, %.3f s\n", options.engine.c_str(), model.steps, state.trains.size(),
		std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
	writeArrivals(model, state, options.out);
	return 0;
}

// The movement loop of runSimulationStep.
void moveReferenceTrains(SimulationRun& run, int t, TrainMovementOrder& order) {
	std::vector<int>& movementOrder = order.movementOrder;
	movementOrder.resize(static_cast<std::size_t>(run.numTrains));
	std::iota(movementOrder.begin(), movementOrder.end(), 0);
	const auto dueAndWaiting = [&](int j) { return !run.trains[static_cast<std::size_t>(j)].CanEnter && t >= run.trains[static_cast<std::size_t>(j)].departure_time; };
	auto nextDue = order.dueOrder.begin();
	for (int& place : movementOrder) {
		if (!dueAndWaiting(place))
			continue;
		while (!dueAndWaiting(*nextDue))
			++nextDue;
		place = *nextDue++;
	}
	run.lockupTracker.beginStep(t);
	for (const int j : movementOrder) {
		Train& train = run.trains[static_cast<std::size_t>(j)];
		train.trajectoryComputationIncludingMovingBlock(t);
		train.recordEarliestActiveTrajectoryIndex(t);
		train.recordStationPassagesAtTime(t);
		train.checkTrainArrDep(t);
	}
}

// Steps the reference phase by phase. Before each chosen phase the fast engine gets the state of the reference, and after it the two
// states must be equal. So every phase is tested apart from the others.
int shadow(const Options& options) {
	const std::unique_ptr<SimulationRun> owned = buildRun(options);
	SimulationRun& run = *owned;
	const fast::FastModel model = fast::buildFastModel(run);
	TrainMovementOrder order(run);
	const std::function<void(int)> reference[] = {
		[&](int t) {
			applyDueMeasures(run, t);
			applyTimetableSwitches(run, t);
			applyBreakdownRunEnds(run, t);
			applyRollingStockHandovers(run, t);
			updateJoinApproaches(run, t);
		},
		[&](int t) { enterPassengersAndRefreshPlatforms(run, t); },
		[&](int t) { moveReferenceTrains(run, t, order); },
		[&](int t) { simulateTrainPassengerInteractions(run, t); },
		[&](int t) { holdConnections(run, t); },
		[&](int t) {
			run.etcsMa.clear();
			Occupy_Block_Sections_Of_Route(run, t);
		},
		[&](int t) { Apply_Signal_Failures_Mixed_Signalling(run, t); },
		[&](int) { Apply_Single_Track_Authorities_Mixed_Signalling(run); },
		[&](int t) { ReportAllTrainPositionsToRBC(run, t, run.settings.endOfAuthorityMarginM); },
		[&](int t) { protectStationAreas(run, t); },
		[&](int) { releaseMixedSignallingSystem(run); },
		[&](int) { activateMixedSignallingSystem(run); },
		[&](int) {
			unlockDoubleSwitches(run);
			run.blocksOccupied.clear();
			run.blocksConnected.clear();
		},
	};
	constexpr int count = static_cast<int>(fast::Phase::Count);
	static_assert(sizeof reference / sizeof *reference == static_cast<std::size_t>(count), "one reference for each phase");
	std::vector<int> failures(static_cast<std::size_t>(count), 0);
	fast::FastState before, expected;
	for (int t = 0; t < model.steps; ++t) {
		for (Train& train : run.trains)
			train.stepCache.beginStep(t);
		for (int p = 0; p < count; ++p) {
			const char* const name = fast::phaseName(static_cast<fast::Phase>(p));
			const bool chosen = (options.phases.empty() || options.phases.count(name) != 0) && failures[static_cast<std::size_t>(p)] < 3;
			if (chosen)
				fast::captureFastState(run, model, t, before);
			reference[p](t);
			if (!chosen)
				continue;
			fast::captureFastState(run, model, t, expected);
			fast::runPhase(static_cast<fast::Phase>(p), model, before, t);
			const std::string difference = fast::describeDifference(model, expected, before, options.most);
			if (!difference.empty()) {
				++failures[static_cast<std::size_t>(p)];
				std::cout << "step " << t << " phase " << name << '\n' << difference << std::flush;
			}
		}
		detectLockups(run, t);
		for (Train& train : run.trains)
			train.stepCache.endStep();
	}
	int failed = 0;
	for (int p = 0; p < count; ++p)
		if (options.phases.empty() || options.phases.count(fast::phaseName(static_cast<fast::Phase>(p))) != 0) {
			const bool ok = failures[static_cast<std::size_t>(p)] == 0;
			std::cout << (ok ? "ok    " : "WRONG ") << fast::phaseName(static_cast<fast::Phase>(p)) << '\n';
			failed += !ok;
		}
	return failed == 0 ? 0 : 1;
}

int bench(const Options& options) {
	const std::unique_ptr<SimulationRun> run = buildRun(options);
	const fast::FastModel model = fast::buildFastModel(*run);
	fast::FastState initial;
	fast::captureFastState(*run, model, -1, initial);
	double best = 1e9, total = 0;
	for (int r = 0; r < options.runs; ++r) {
		const auto started = std::chrono::steady_clock::now();
		fast::FastState state = initial;
		for (int t = 0; t < model.steps; ++t)
			fast::fastStep(model, state, t);
		const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
		best = std::min(best, took);
		total += took;
	}
	std::printf("%d runs of %d steps: best %.3f ms, mean %.3f ms\n", options.runs, model.steps, best * 1e3, total / options.runs * 1e3);
	return 0;
}

} // namespace

int main(int argc, char** argv) {
	try {
		eglog::configure("*=false");
		const Options options = readOptions(argc, argv);
		if (options.command == "arrivals")
			return arrivals(options);
		if (options.command == "shadow")
			return shadow(options);
		if (options.command == "bench")
			return bench(options);
		throw std::runtime_error("unknown command " + options.command);
	} catch (const std::exception& error) {
		std::cerr << "fast_tool: " << error.what() << '\n';
		return 2;
	}
}
