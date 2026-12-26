// Tests of the run state of simulation/SimulationRun.h.
//
// reset() and resetInfrastructure() have to return every member to the state of a new run. Runs in this process then show
// that nothing of one run reaches the next. A run that was stopped part way is followed by another scene, a failed preparation
// by a good one, and a scene with passengers runs twice.
// Every run after such a gap has to write the files that the first run of its scene wrote. prepareScene copies the settings
// of the application into the run, and the run goes on with the copy. The scene is built into a run of its own that replaces the
// run of the controller, and the snapshot of a step is made from the run that it is given.
//
// The scenes are the line fixture of tests/fixtures/scenes, Scenes/Paimpol and Scenes/Copenhagen.

#include "app/DispatchController.h"
#include "characterization/SplitJoinScene.h"
#include "scene/SceneModel.h"
#include "simulation/DispatchMeasures.h"
#include "scene/SignallingLevel.h"
#include "simulation/InitialParameters.h"
#include "simulation/Infrastructure.h"
#include "simulation/Passengers.h"
#include "simulation/RollingStock.h"
#include "simulation/Signalling.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"
#include "scene/SectionInventory.h"
#ifdef signals
#undef signals
#endif

#include <QCoreApplication>
#include <QObject>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

class CoutSilencer {
public:
	CoutSilencer() : m_saved(std::cout.rdbuf(m_sink.rdbuf())) {}
	~CoutSilencer() { std::cout.rdbuf(m_saved); }
	/// The run output captured while standard output is silenced.
	std::string text() const { return m_sink.str(); }

private:
	std::ostringstream m_sink;
	std::streambuf* m_saved;
};

// A stream buffer that keeps what had been written when the stream was flushed last.
class FlushedText : public std::stringbuf {
public:
	std::string text;

protected:
	int sync() override {
		text = str();
		return 0;
	}
};

// The members of the run by name, each described by a text that tells a new run from a used one. The structured binding
// names every member, so this file stops compiling when a member is added to the run. The names of the infrastructure start
// with "infra.".
using Description = std::vector<std::pair<std::string, std::string>>;

// The number of elements of an array that differ from a new element, by the test.
template <class Element, class Used>
std::string arrayText(const std::vector<Element>& elements, Used used) {
	return std::to_string(elements.size()) + "/" + std::to_string(std::count_if(elements.begin(), elements.end(), used));
}

Description describeInfrastructure(const RunInfrastructure& infrastructure) {
	const auto& [tracks, links, stationArray, trackCount, linkCount, stationCount, sections, blockCount, detectionSections, infraEvents,
		exceedPlan, limits, held, reservations, zones, zoneLimits, zoneRoutes, routeZone, zonesDerived, closures, keptOut, wayOut, boundaries, routes,
		routeCount,
		sectionIdNumbers, routeSectionNumbers, connectedSectionIdentities] = infrastructure;
	return {{"infra.blockSets", arrayText(tracks, [](const BlockSet& track) { return !track.sceneTrackId.empty() || !track.N.empty(); })},
		{"infra.connections", arrayText(links, [](const Connections& link) { return !link.ID.empty(); })},
		{"infra.stations", arrayText(stationArray, [](const Stations& station) { return !station.stationName.empty(); })},
		{"infra.numTrackLines", std::to_string(trackCount)},
		{"infra.numConnections", std::to_string(linkCount)},
		{"infra.numStations", std::to_string(stationCount)},
		{"infra.sections", std::to_string(sections.size()) + "/" + std::to_string(sections.capacity())},
		{"infra.numBlocks", std::to_string(blockCount)},
		{"infra.detectionSections", std::to_string(detectionSections.size())},
		{"infra.infraEvents", std::to_string(infraEvents.size())},
		{"infra.derivedSectionsExceedPlan", std::to_string(exceedPlan)},
		{"infra.singleTrackLimits", std::to_string(limits.size())},
		{"infra.singleTrackHeld", std::to_string(held.size())},
		{"infra.singleTrackReservations", std::to_string(reservations.size())},
		{"infra.singleTrackZones", std::to_string(zones.size())},
		{"infra.singleTrackZoneLimits", std::to_string(zoneLimits)},
		{"infra.singleTrackZoneRoutes", std::to_string(zoneRoutes)},
		{"infra.singleTrackRouteZone", std::to_string(routeZone.size())},
		{"infra.singleTrackZonesDerived", std::to_string(zonesDerived)},
		{"infra.singleTrackClosures", std::to_string(closures.size())},
		{"infra.singleTrackKeptOut", std::to_string(keptOut.size())},
		{"infra.singleTrackWayOutTrains", std::to_string(wayOut.size())},
		{"infra.stationBoundaries", std::to_string(boundaries.size())},
		{"infra.routes", std::to_string(routes.size())},
		{"infra.numRoutes", std::to_string(routeCount)},
		{"infra.sectionIdNumbers", std::to_string(sectionIdNumbers.size())},
		{"infra.routeSectionNumbers", std::to_string(routeSectionNumbers.size())},
		{"infra.connectedSectionIdentities", std::to_string(connectedSectionIdentities.size())}};
}

Description describe(const SimulationRun& run) {
	const auto& [settings, occupied, connected, authorities, authorityStep, incidents, measures, nextMeasure, appliedMeasures, breakdownRunEnds, handovers, transferConnections, timetableSwitches, vcTimesteps, vcTrains, vcTexts, platforms, numPlatforms, passengers,
		numPassengers, passengerNames, passengerIndex, platformIndex, passengerFlow, passengerJourneys, stopCalls, passengerHistory, stationTotals, totalDelays, entranceDelays, disturbances, finalStation, trains, numTrains, trainIndex, generator, delay,
		egtrainTime, romaTime, infrastructure, lockups, lockupTracker] = run;
	(void)passengerJourneys; // Planning state only; reset() and adopt() empty it like passengerFlow.
	(void)stopCalls;		 // The same for the counts of the calls at stops.
	const auto statistics = [](const DelayStats& s) {
		return std::to_string(s.N_Stopped_Trains) + "/" + std::to_string(s.totalArrivalDelay);
	};
	NumberGenerator draws = generator;
	const std::string draw = std::to_string(draws.getUniformFloat()) + "/" + std::to_string(draws.getGaussianFloat());
	Description description = {{"settings", settings.name + "/" + std::to_string(settings.times) + "/" + settings.OutputMainFolder + "/" + std::to_string(settings.bufferTime) + "/" + std::to_string(settings.recoveryTimePercentage) + "/" + std::to_string(settings.GUI)},
		{"blocksOccupied", std::to_string(occupied.size())},
		{"blocksConnected", std::to_string(connected.size())},
		{"etcsMa", std::to_string(authorities.size())},
		{"etcsMaStep", std::to_string(authorityStep)},
		{"incidents", std::to_string(incidents.size())},
		{"measures", std::to_string(measures.size())},
		{"nextMeasure", std::to_string(nextMeasure)},
		{"appliedMeasures", std::to_string(appliedMeasures.size())},
		{"breakdownRunEnds", std::to_string(breakdownRunEnds.size())},
		{"handovers", std::to_string(handovers.size())},
		{"transferConnections", std::to_string(transferConnections.size())},
		{"timetableSwitches", std::to_string(timetableSwitches.size())},
		{"lockups", std::to_string(lockups.size())},
		{"lockupTracker", std::to_string(lockupTracker.cacheBuilt) + "/" + std::to_string(lockupTracker.candidates.size())},
		{"vcMsgTimestep", std::to_string(vcTimesteps.size())},
		{"vcMsgTrain", std::to_string(vcTrains.size())},
		{"vcMsgText", std::to_string(vcTexts.size())},
		{"platforms", std::to_string(platforms.size())},
		{"numPlatforms", std::to_string(numPlatforms)},
		{"passengers", std::to_string(passengers.size())},
		{"numPassengers", std::to_string(numPassengers)},
		{"passengerNames", std::to_string(passengerNames.seed()) + "/" + passengerNames.of("p")},
		{"passengerIndex", std::to_string(passengerIndex.covers(passengers))},
		{"platformIndex", std::to_string(platformIndex.covers(platforms))},
		{"passengerFlow", std::to_string(passengerFlow.covers(passengers))},
		{"passengerHistory", std::to_string(passengerHistory.enabled()) + "/" + std::to_string(passengerHistory.events().size())},
		{"stationPlanTotals", std::to_string(stationTotals.size())},
		{"totalInputDelays", statistics(totalDelays)},
		{"entranceInputDelays", statistics(entranceDelays)},
		{"disturbanceInput", statistics(disturbances)},
		{"finalStation", statistics(finalStation)},
		{"trains", std::to_string(trains.size()) + "/" + std::to_string(trains.capacity())},
		{"numTrains", std::to_string(numTrains)},
		{"trainIndex", std::to_string(trainIndex.size())},
		{"numberGenerator", draw},
		{"signallingDelay", std::to_string(delay)},
		{"compTimeEgtrain", std::to_string(egtrainTime)},
		{"compTimeRoma", std::to_string(romaTime)}};
	const Description infra = describeInfrastructure(infrastructure);
	description.insert(description.end(), infra.begin(), infra.end());
	return description;
}

bool isInfrastructureMember(const std::string& name) {
	return name.rfind("infra.", 0) == 0;
}

// The names of the members of the run that are as in a new run.
std::vector<std::string> membersOfNewRun(const SimulationRun& run) {
	const auto fresh = std::make_unique<SimulationRun>();
	const Description now = describe(run);
	const Description initial = describe(*fresh);
	std::vector<std::string> names;
	for (std::size_t i = 0; i < now.size(); ++i)
		if (now[i] == initial[i])
			names.push_back(now[i].first);
	return names;
}

bool isNewRun(const SimulationRun& run) {
	return membersOfNewRun(run).size() == describe(run).size();
}

// True when the members of the infrastructure are as in a new run, or when none of them is.
bool infrastructureIs(const SimulationRun& run, bool isNew) {
	const std::vector<std::string> unchanged = membersOfNewRun(run);
	for (const auto& [name, text] : describe(run))
		if (isInfrastructureMember(name) && (std::find(unchanged.begin(), unchanged.end(), name) != unchanged.end()) != isNew)
			return false;
	return true;
}

// True when the run is as a new run in every member that the builders do not fill. A prepared scene has its settings, infrastructure,
// platforms, passengers, incidents, measures, rolling stock handovers, transfer connections, timetable switches and seeded generator.
bool carriesNothingOver(const SimulationRun& run) {
	const std::set<std::string> builderState = {"settings", "incidents", "measures", "handovers", "transferConnections", "timetableSwitches", "platforms", "numPlatforms", "passengers", "numPassengers",
		"passengerNames", "passengerIndex", "platformIndex", "passengerFlow", "trains", "numTrains", "trainIndex", "numberGenerator"};
	const std::vector<std::string> unchanged = membersOfNewRun(run);
	for (const auto& [name, text] : describe(run))
		if (!isInfrastructureMember(name) && builderState.count(name) == 0
			&& std::find(unchanged.begin(), unchanged.end(), name) == unchanged.end())
			return false;
	return true;
}

// Gives every member of the run a value that a new run does not have.
void fill(SimulationRun& run) {
	auto& [settings, occupied, connected, authorities, authorityStep, incidents, measures, nextMeasure, appliedMeasures, breakdownRunEnds, handovers, transferConnections, timetableSwitches, vcTimesteps, vcTrains, vcTexts, platforms, numPlatforms, passengers, numPassengers,
		passengerNames, passengerIndex, platformIndex, passengerFlow, passengerJourneys, stopCalls, passengerHistory, stationTotals, totalDelays, entranceDelays, disturbances, finalStation, trains, numTrains, trainIndex, generator, delay, egtrainTime, romaTime,
		infrastructure, lockups, lockupTracker] = run;
	(void)passengerJourneys;
	stopCalls.at(0, 0).boarded = 1;
	settings.name = "scene";
	settings.times = 90;
	settings.OutputMainFolder = "output";
	settings.bufferTime = 2.5;
	settings.recoveryTimePercentage = 3.5;
	settings.GUI = false;
	occupied.push_back("1-B0");
	connected.push_back("2-B0");
	authorities.emplace_back();
	authorityStep = 3;
	incidents.emplace_back();
	measures.emplace_back();
	nextMeasure = 1;
	appliedMeasures.emplace_back();
	breakdownRunEnds.emplace_back(0, 0);
	handovers.emplace_back();
	transferConnections.emplace_back();
	timetableSwitches.emplace_back();
	lockups.emplace_back();
	lockupTracker.cacheBuilt = true;
	lockupTracker.candidates.emplace_back();
	vcTimesteps.push_back(7);
	vcTrains.push_back("T1-1");
	vcTexts.push_back("Train is now decoupled");
	platforms.emplace_back();
	numPlatforms = 1;
	passengers.emplace_back();
	numPassengers = 1;
	passengerNames = PassengerNames(5);
	passengerNames.give("p", "Ann de Wit");
	passengerIndex.build(passengers);
	platformIndex.build(platforms);
	passengerFlow.build(passengers);
	passengerHistory.start(passengers.size(), true);
	passengerHistory.record(passengers.front(), PassengerEventKind::Entered, PassengerEventReason::None, 60, "Station", "1", -1);
	stationTotals["Station"].leftBehind = 1;
	for (DelayStats* statistics : {&totalDelays, &entranceDelays, &disturbances, &finalStation}) {
		statistics->N_Stopped_Trains = 4;
		statistics->totalArrivalDelay = 30;
	}
	trains.resize(2);
	numTrains = 2;
	trainIndex.emplace("T1", 0);
	generator.getUniformFloat();
	delay = 2;
	egtrainTime = 1.5;
	romaTime = 0.5;

	infrastructure.blockSets.resize(1);
	infrastructure.connections.resize(1);
	infrastructure.stations.resize(1);
	infrastructure.blockSets[0].sceneTrackId = "line";
	infrastructure.blockSets[0].N.resize(2);
	infrastructure.connections[0].ID = "switch";
	infrastructure.stations[0].stationName = "Station";
	infrastructure.numTrackLines = infrastructure.numConnections = infrastructure.numStations = 1;
	infrastructure.sections.resize(2);
	infrastructure.numBlocks = 2;
	infrastructure.detectionSections.emplace_back();
	infrastructure.infraEvents.emplace_back();
	infrastructure.derivedSectionsExceedPlan = true;
	infrastructure.singleTrackLimits.emplace_back("s1", "s2", "s0", "s3");
	infrastructure.singleTrackHeld.push_back(1);
	infrastructure.singleTrackReservations.emplace_back();
	infrastructure.singleTrackZones.emplace_back();
	infrastructure.singleTrackZoneLimits = infrastructure.singleTrackZoneRoutes = 1;
	infrastructure.singleTrackRouteZone.push_back(1);
	infrastructure.singleTrackZonesDerived = true;
	infrastructure.singleTrackClosures.push_back(0);
	infrastructure.singleTrackKeptOut.push_back(1);
	infrastructure.singleTrackWayOutTrains.push_back({0});
	infrastructure.stationBoundaries.emplace_back(&infrastructure.sections[0], false, nullptr);
	infrastructure.routes.resize(1);
	infrastructure.numRoutes = 1;
	infrastructure.sectionIdNumbers.emplace("1-B0", 0);
	infrastructure.routeSectionNumbers.push_back({0});
	infrastructure.connectedSectionIdentities.emplace("@1-B0@-1.0/@2-B0@-2.0", ConnectedSectionIdentity{"1-B0", "2-B0", 1.0, 2.0});
}

// The files a run wrote, by path below its output folder, with their content.
using Files = std::map<std::string, std::string>;

struct Outcome {
	bool prepared = false;
	// Nothing of an earlier run is left when the run starts.
	bool startedClean = false;
	bool completed = false;
	// The trains belong to the run of the process and the indexes describe its lists.
	bool adopted = false;
	// The snapshot of the last step that the controller published.
	std::shared_ptr<const GuiSimulationSnapshot> lastSnapshot;
	// The branch of each step of each train, kept when the snapshot of the step is published; -1 for a step without one.
	std::vector<std::vector<int>> stepBranches;
	Files files;
	std::string stdoutText;
};

// Keeps in branches the branch that each train of run took in step `step`.
void recordStepBranches(const SimulationRun& run, int step, std::vector<std::vector<int>>& branches) {
	branches.resize(run.trains.size());
	for (std::size_t i = 0; i < run.trains.size(); ++i) {
		std::vector<int>& train = branches[i];
		if (train.size() <= static_cast<std::size_t>(step))
			train.resize(static_cast<std::size_t>(step) + 1, -1);
		train[static_cast<std::size_t>(step)] = run.trains[i].stepBranch;
	}
}

// Reads the files below root, except Computing_Times.txt, whose wall-clock timings differ between any two runs.
Files readFiles(const std::filesystem::path& root) {
	Files files;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
		if (!entry.is_regular_file())
			continue;
		const std::string name = std::filesystem::relative(entry.path(), root).generic_string();
		if (name.find("Computing_Times.txt") != std::string::npos)
			continue;
		std::ifstream input(entry.path(), std::ios::binary);
		std::ostringstream content;
		content << input.rdbuf();
		files[name] = content.str();
	}
	return files;
}

struct RunSetup {
	const SceneModel* scene = nullptr;
	SceneRunSelection selection;
	int horizonSeconds = 0;
	bool passengerGui = false;
	bool detailedFiles = false;
	// The step whose snapshot is followed by a stop request; -1 lets the run end.
	int stopAtSnapshot = -1;
	// The settings of the application change after the scene is prepared: another output folder and a shorter horizon.
	bool changeSettingsAfterPreparation = false;
	std::string scenarioId = "baseline";
};

// True when every train of the run belongs to it and the indexes describe the lists of the run.
bool runIsWhole(SimulationRun& run) {
	return !run.trains.empty()
		&& std::all_of(run.trains.begin(), run.trains.end(), [&run](const Regional& train) { return train.run_ == &run; })
		&& run.platformIndex.covers(run.platforms) && run.passengerIndex.covers(run.passengers);
}

// Prepares the scene and runs it, as a run without a window does.
Outcome runScene(const RunSetup& setup) {
	Outcome outcome;
	QTemporaryDir output;
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = setup.passengerGui;
	initial_variables.durationOverride = true;
	initial_variables.times = setup.horizonSeconds;
	initial_variables.exportDetailedTrajectories = setup.detailedFiles;
	initial_variables.OutputMainFolder = output.path().toStdString();
	initial_variables.InputMainFolder.clear();

	CoutSilencer silencer;
	outcome.prepared = !hasErrors(simulation.prepareScene(*setup.scene, setup.scenarioId, setup.selection)) && simulation.run().numTrains > 0;
	if (!outcome.prepared)
		return outcome;
	outcome.startedClean = carriesNothingOver(defaultRun());
	outcome.adopted = runIsWhole(defaultRun()) && &simulation.run() == &defaultRun();
	if (setup.changeSettingsAfterPreparation) {
		initial_variables.OutputMainFolder = (std::filesystem::path(output.path().toStdString()) / "elsewhere").string();
		initial_variables.times = 1;
	}
	int snapshots = 0;
	QObject context;
	QObject::connect(&simulation, &DispatchController::snapshotAvailable, &context, [&] {
		// The mailbox only emits again once the snapshot has been taken.
		if (const auto snapshot = simulation.takeSimulationSnapshot()) {
			outcome.lastSnapshot = snapshot;
			recordStepBranches(simulation.run(), snapshot->timestep, outcome.stepBranches);
		}
		if (++snapshots == setup.stopAtSnapshot)
			simulation.runControl()->requestStop(); }, Qt::DirectConnection);
	simulation.runSimulation();
	outcome.completed = simulation.lastRunCompleted();
	outcome.files = readFiles(output.path().toStdString());
	outcome.stdoutText = silencer.text();
	return outcome;
}

// One network-wide area at ETCS level 3, so that the trains report their positions to the RBC at every step.
SceneModel movingBlockLine(const SceneModel& line) {
	SceneModel scene = line;
	SceneSignallingArea area;
	area.id = "area.all";
	area.startKm = 0.0;
	area.endKm = 16.0;
	area.level = 3;
	scene.signallingAreas = {area};
	return scene;
}

// The line with a service X that copies T1 without its entry time and its first stop, so that its train starts at B, in the
// middle of the route, with a dwell of 30 s and the given planned departure. T1 stands at B from 331 s to 660 s.
SceneModel lineWithStartAtB(const SceneModel& line, int level, double plannedDeparture) {
	SceneModel scene = movingBlockLine(line);
	scene.signallingAreas[0].level = level;
	SceneService starting = *std::find_if(scene.services.begin(), scene.services.end(),
		[](const SceneService& candidate) { return candidate.id == "T1"; });
	starting.id = starting.operatingCode = "X";
	starting.hasEntryTime = false;
	starting.stops.erase(starting.stops.begin());
	starting.stops[0].hasPlannedArrival = false;
	starting.stops[0].plannedDepartureSeconds = plannedDeparture;
	starting.stops[0].dwellSeconds = 30.0;
	scene.services.push_back(starting);
	return scene;
}

// The selected occurrences of scene in a run of its own, stepped for the given seconds. Empty when the run cannot be built.
std::unique_ptr<SimulationRun> steppedRun(const SceneModel& scene, const SceneRunSelection& selection, int seconds) {
	CoutSilencer silencer;
	// The run takes the duration of the scene, not a -h duration that an earlier test left in initial_variables: the
	// trains keep one sample per second of that duration, and stepping past it writes past their vectors.
	const bool durationOverride = initial_variables.durationOverride;
	initial_variables.durationOverride = false;
	const auto restoreOverride = qScopeGuard([durationOverride] { initial_variables.durationOverride = durationOverride; });
	auto run = std::make_unique<SimulationRun>();
	if (hasErrors(buildInfrastructureAndSignallingFromScene(*run, scene))
		|| hasErrors(buildOperationsFromScene(*run, scene, "baseline", selection)))
		return nullptr;
	if (seconds > scene.settings.durationSeconds)
		return nullptr;
	run->settings = initial_variables;
	run->settings.durationOverride = false;
	run->settings.times = scene.settings.durationSeconds;
	TrainMovementOrder order(*run);
	for (int t = 0; t < seconds; ++t)
		runSimulationStep(*run, t, order);
	return run;
}

// The train of the run with this description.
const Regional& trainOf(const SimulationRun& run, const char* description) {
	return *std::find_if(run.trains.begin(), run.trains.end(),
		[description](const Regional& train) { return train.trainDescription == description; });
}

// The first section of a route that is occupied, such as "section 3 of route0", or an empty text when all are free.
std::string firstOccupiedSection(const SimulationRun& run) {
	for (const Route& route : run.infra.routes)
		for (int section = 0; section < route.N_Block_Sections; ++section)
			if (route.sequence_of_block_sections[static_cast<std::size_t>(section)].code == 0)
				return "section " + std::to_string(section) + " of " + route.ID;
	return "";
}

// The run completes in the place of the earlier run and writes the files of the expected run. A failed check ends this
// function only, so the caller checks QTest::currentTestFailed() when more checks follow.
void checkSameFiles(const std::string& label, const Outcome& expected, const Outcome& actual) {
	// The run completes.
	QVERIFY2(actual.prepared, (label + ": the run completes").c_str());
	QVERIFY2(actual.completed, (label + ": the run completes").c_str());
	QVERIFY2(actual.startedClean, (label + ": nothing of an earlier run is left when the run starts").c_str());
	QVERIFY2(actual.adopted, (label + ": the prepared run is whole in the place of the earlier one").c_str());
	// The run writes the same files.
	QVERIFY2(!expected.files.empty(), (label + ": the run writes the same files").c_str());
	QVERIFY2(actual.files.size() == expected.files.size(), (label + ": the run writes the same files").c_str());
	for (const auto& [name, content] : expected.files) {
		const auto found = actual.files.find(name);
		if (found == actual.files.end())
			QFAIL((label + ": " + name + " is missing").c_str());
		QVERIFY2(found->second == content, (label + ": " + name + " differs").c_str());
	}
}

// The parts of two snapshots that the window draws, compared field by field.
bool sameSnapshot(const GuiSimulationSnapshot& a, const GuiSimulationSnapshot& b) {
	const auto sameTrain = [](const GuiTrainState& x, const GuiTrainState& y) {
		return x.index == y.index && x.id == y.id && x.description == y.description && x.routeIndex == y.routeIndex
			&& x.reversedDirection == y.reversedDirection && x.wagonCount == y.wagonCount && x.departureTime == y.departureTime
			&& x.routeAxisPosition == y.routeAxisPosition && x.speedKmh == y.speedKmh && x.wagonHeadPositions == y.wagonHeadPositions
			&& x.wagonTailPositions == y.wagonTailPositions;
	};
	const auto sameSignal = [](const GuiSignalState& x, const GuiSignalState& y) {
		return x.sectionId == y.sectionId && x.code == y.code && x.reversedDirection == y.reversedDirection && x.level == y.level
			&& x.failed == y.failed;
	};
	const auto sameSection = [](const GuiSectionState& x, const GuiSectionState& y) {
		return x.sectionId == y.sectionId && x.prepared == y.prepared && x.blocked == y.blocked;
	};
	return a.timestep == b.timestep && a.totalTimesteps == b.totalTimesteps
		&& std::equal(a.trains.begin(), a.trains.end(), b.trains.begin(), b.trains.end(), sameTrain)
		&& std::equal(a.signalStates.begin(), a.signalStates.end(), b.signalStates.begin(), b.signalStates.end(), sameSignal)
		&& std::equal(a.sectionStates.begin(), a.sectionStates.end(), b.sectionStates.begin(), b.sectionStates.end(), sameSection)
		&& a.platforms.size() == b.platforms.size();
}

} // namespace

// The slots share the run of the process and run in the order of their declaration.
class TestSimulationRun : public QObject {
	Q_OBJECT

private slots:
	void initTestCase();
	void resetReturnsNewRun();
	void laterRunsWriteFilesOfFirstRun();
	void runKeepsCopyOfSettings();
	/// The services of a timetable variant, and what names them, change no file of a run.
	void variantServicesChangeNoRun();
	/// A split or join with a part of a timetable variant is left out whole, and its other trains run on their own.
	void variantPartsDropTheirSplitOrJoin();
	void byHandMeasureTakesEffectAtTheNextStep();
	void readsSignallingLevelOverride_data();
	void readsSignallingLevelOverride();
	void signallingLevelOverrideChangesRunOnly_data();
	void signallingLevelOverrideChangesRunOnly();
	void scenarioRunsAtItsOwnLevel();
	void secondRunFollowsRunOfProcess();
	void stepsRunWithoutController();
	/// The progress leaves the process in the step that writes it, also when standard output is a pipe.
	void progressIsWrittenAtOnce();
	void trainWithoutEntryTimeLeavesFirstStopOnTime();
	void trainHaltsAtPlatformOfItsTimetable_data();
	void trainHaltsAtPlatformOfItsTimetable();
	void trainsStandAtEveryPlannedStop();
	void coupledTrainStandsAtItsOwnStops();
	void trainWithDynamicMarginStandsAtItsOwnStops();
	void followingTrainKeepsItsSpeedLimit();
	void trainStandsAtStopBeyondSignalThatFailsJustAhead();
	void trainsLookPastShortSections();
	void trainStandsAtSignalBehindShortSection();
	void trainMeetsLowerLimitAtItsStart();
	void trainLeavesStopBeforeFallThatItsBrakesCannotHold();
	void trainStopsBehindLowerLimitAtMovingBlock();
	void trainStopsBehindTrainAheadInDip();
	void trainStopsAtFailedSignal();
	void copenhagenTrainsStandAtOsterport();
	void trainStartingAtStopWaitsForItsSections_data();
	void trainStartingAtStopWaitsForItsSections();
	void trainsWaitForOccupiedSectionWhileAnotherLeaves_data();
	void trainsWaitForOccupiedSectionWhileAnotherLeaves();
	void trainThatLeavesFreesTheSectionsUnderIt_data();
	void trainThatLeavesFreesTheSectionsUnderIt();
	void trainStartingAtStopWaitsForSingleTrack();
	void paimpolTrainsCrossOnSingleTrack();
	void paimpolNarrowRestrictionsCrossOnSingleTrack();
	void paimpolLongDwellsTwiceCrossOnSingleTrack();
	void paimpolMovingBlockCrossesOnSingleTrack_data();
	void paimpolMovingBlockCrossesOnSingleTrack();
	void trainStartingAtStopBlocksPointsUnderIt_data();
	void trainStartingAtStopBlocksPointsUnderIt();
	void trainStartingAtStopBlocksSectionsUnderIt_data();
	void trainStartingAtStopBlocksSectionsUnderIt();
	void blockingTimesTakeAuthorityMarginOfCase_data();
	void blockingTimesTakeAuthorityMarginOfCase();
	void entryWaitsForTrainThatCannotStop_data();
	void entryWaitsForTrainThatCannotStop();
	void platformListsAtMostFiftyPassengers();
	void platformCountsWaitingWithoutPassengerGui();
	void snapshotListsClosedSectionAtEveryStep();
	void level4StopsBeforeSwitchSectionOfClosedPlainBlock();
	void closedTrackWidensFromBlocksToSwitchSectionsOnly();
	void speedRestrictionHoldsFromHeadToTail();
	void speedRestrictionStartingAheadOfTrainBrakesItAsUsual();
	void speedRestrictionStartingBeforeStopBrakesTrainAsUsual();
	void lowestSpeedRestrictionIsRecorded();
	void callStandsStationMinimumDwell();
	void passingTrainKeepsItsTimesAtStationWithMinimumDwell();
	void dwellControlKeepsStationMinimumDwell();
	/// The list of stations goes by their ids: it can name one of two stations with the same name.
	void dwellControlTellsStationsOfOneNameApart();
	/// The levels and restriction of the stub terminal runs.
	void stubTerminalLockup_data();
	/// Reports the unprotected stub at levels 0 to 2, and nothing at level 5 or with a restriction.
	void stubTerminalLockup();
	/// Pins the first stopped step and the exact 300 s threshold.
	void lockupThresholdStartsAtFirstStoppedStep();
	/// Removes a prior warning when a clear run reuses its output folder.
	void clearRunRemovesPreviousLockupFile();
	/// The switch in front of the stub of the switch stub runs.
	void stubBehindSwitchLockup_data();
	/// Reports a stub behind a crossover or a diverging switch at level 0.
	void stubBehindSwitchLockup();
	/// The way over a crossover is free again after a train that turned round or was cancelled on it, or that passed a section in a step.
	void trainFreesTheCrossoverItLeaves_data();
	void trainFreesTheCrossoverItLeaves();
	/// Reports a jam of three trains once, and again only after one of its trains moved.
	void jamReportedOnceUntilATrainMoves();
	/// Does not report a mutual wait cleared before 300 s.
	void briefMutualWaitReportsNoLockup();
	/// Resolves named movement-authority holders at levels 3 and 4.
	void movingBlockStubLockupReported();
	/// Omits unrelated stub hints, also at level 5, and gives no second notice after a breakdown.
	void midLineLockupOmitsStubHintAndBreakdownReportsOnce();

private:
	SceneModel m_line;
	SceneModel m_passengers;
};

void TestSimulationRun::initTestCase() {
	SceneLoadResult line = loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/line");
	SceneLoadResult passengers = loadScene(EGTRAIN_SCENES_DIR "/Paimpol");
	// The scenes load.
	QVERIFY(!hasErrors(line.diagnostics));
	QVERIFY(!hasErrors(passengers.diagnostics));
	m_line = std::move(line.scene);
	m_passengers = std::move(passengers.scene);
}

void TestSimulationRun::resetReturnsNewRun() {
	SimulationRun& run = defaultRun();
	SimulationRun* const address = &run;
	QVERIFY2(isNewRun(run), "the run of the process starts as a new run");

	fill(run);
	QVERIFY2(membersOfNewRun(run).empty(), "the test fills every member");
	RunInfrastructure& infra = run.infra;
	QCOMPARE(infra.blockSets.size(), std::size_t(1));
	// The infrastructure shows the values that the test set.
	QCOMPARE(infra.blockSets[0].sceneTrackId, "line");
	QCOMPARE(infra.connections[0].ID, "switch");
	QCOMPARE(infra.stations[0].stationName, "Station");
	QCOMPARE(infra.numBlocks, 2);
	QCOMPARE(infra.sections.size(), std::size_t(2));
	QCOMPARE(infra.detectionSections.size(), std::size_t(1));
	QCOMPARE(infra.routes.size(), std::size_t(1));
	QCOMPARE(infra.numRoutes, 1);
	// The members show the values that the test set.
	QCOMPARE(run.blocksOccupied.size(), std::size_t(1));
	QCOMPARE(run.etcsMa.size(), std::size_t(1));
	QCOMPARE(run.incidents.size(), std::size_t(1));
	QCOMPARE(run.vcMsgText.size(), std::size_t(1));
	QCOMPARE(run.passengers.size(), std::size_t(1));
	QCOMPARE(run.numPlatforms, 1);
	QCOMPARE(run.finalStation.N_Stopped_Trains, 4);
	QCOMPARE(run.numTrains, 2);
	QCOMPARE(run.trains.size(), std::size_t(2));
	QCOMPARE_EQ(run.signallingDelay, 2.0);

	run.reset();
	// Reset leaves the infrastructure in place, because the scene builder replaces it.
	QVERIFY(infrastructureIs(run, false));
	QCOMPARE(infra.numBlocks, 2);
	QCOMPARE(infra.routes.size(), std::size_t(1));

	run.resetInfrastructure();
	QVERIFY2(isNewRun(run), "reset and resetInfrastructure return every member to the state of a new run");
	// A reset keeps the run at its address.
	QCOMPARE(&defaultRun(), address);
	QVERIFY(run.blocksOccupied.empty());
	QVERIFY(run.etcsMa.empty());
	QVERIFY(run.passengers.empty());
	QVERIFY(run.trains.empty());
	QCOMPARE(run.numTrains, 0);
	QCOMPARE_EQ(run.signallingDelay, 0.0);
	QCOMPARE(infra.numBlocks, 0);
	QVERIFY(infra.routes.empty());
	QCOMPARE(infra.numRoutes, 0);
	QVERIFY(infra.detectionSections.empty());
	QVERIFY(infra.blockSets.empty());

	// The generator of a seeded run starts again from the default seed.
	run.numberGenerator = NumberGenerator(5);
	run.reset();
	QVERIFY2(isNewRun(run), "reset returns the generator to the default seed");
}

void TestSimulationRun::laterRunsWriteFilesOfFirstRun() {
	const SceneModel movingBlock = movingBlockLine(m_line);
	RunSetup lineRun;
	lineRun.scene = &movingBlock;
	lineRun.selection = {{"T1", 1}};
	lineRun.horizonSeconds = 1500;
	lineRun.detailedFiles = true;
	RunSetup passengerRun;
	passengerRun.scene = &m_passengers;
	passengerRun.horizonSeconds = 2400;
	passengerRun.passengerGui = true;

	// The first runs of the process: the files that later runs have to write again.
	const Outcome firstLine = runScene(lineRun);
	// The line scene runs.
	QVERIFY(firstLine.prepared);
	QVERIFY(firstLine.completed);
	QVERIFY(!firstLine.files.empty());
	const Outcome firstPassengers = runScene(passengerRun);
	// The passenger scene runs.
	QVERIFY(firstPassengers.prepared);
	QVERIFY(firstPassengers.completed);
	QVERIFY(!simulation.run().passengers.empty());

	checkSameFiles("passengers, second run", firstPassengers, runScene(passengerRun));
	if (QTest::currentTestFailed())
		return;

	// The routines of the run read its settings, so settings of the application that change after preparation reach no file.
	RunSetup changedRun = lineRun;
	changedRun.changeSettingsAfterPreparation = true;
	checkSameFiles("a change of the settings after preparation", firstLine, runScene(changedRun));
	if (QTest::currentTestFailed())
		return;

	RunSetup stoppedRun = lineRun;
	stoppedRun.stopAtSnapshot = 300;
	const Outcome stopped = runScene(stoppedRun);
	// The line run stops part way.
	QVERIFY(stopped.prepared);
	QVERIFY(!stopped.completed);
	QVERIFY2(!simulation.run().etcsMa.empty(), "the stopped run leaves movement authorities behind");
	checkSameFiles("a scene after a stopped run", firstPassengers, runScene(passengerRun));
	if (QTest::currentTestFailed())
		return;

	// A preparation that fails after the run state was used. The state has to be gone when the next scene prepares.
	fill(defaultRun());
	const std::vector<SceneDiagnostic> rejected = simulation.prepareScene(m_line, "no.such.scenario");
	QVERIFY2(hasErrors(rejected), "a scene with an unknown scenario is rejected");
	QVERIFY2(isNewRun(defaultRun()), "a rejected preparation leaves a new run");
	checkSameFiles("a scene after a failed preparation", firstLine, runScene(lineRun));
}

// The line with T1, R1 and its baseline scenario, run with every occurrence, and the same case with the timetable variant
// "closure": W1, a copy of R1 in the variant that forms T1 at A through a rolling stock connection and has an entrance delay. No
// run builds a variant service, so the run with the variant writes the files of the run without it, byte for byte. If W1 ran,
// or its connection counted, the run would differ.
void TestSimulationRun::variantServicesChangeNoRun() {
	SceneModel regular = m_line;
	regular.services.erase(std::remove_if(regular.services.begin(), regular.services.end(),
							   [](const SceneService& service) { return service.id != "T1" && service.id != "R1"; }),
		regular.services.end());
	QCOMPARE(regular.services.size(), std::size_t(2));
	// The other scenarios name the services that are left out.
	QCOMPARE(regular.scenarios.front().id, std::string("baseline"));
	regular.scenarios.resize(1);
	SceneModel withVariant = regular;
	SceneService replacement = withVariant.services[1];
	QCOMPARE(replacement.id, std::string("R1"));
	replacement.id = replacement.operatingCode = "W1";
	replacement.timetable = "closure";
	withVariant.services.insert(withVariant.services.begin(), replacement);
	withVariant.timetables.push_back({"closure", "Closure", {"R1"}});
	withVariant.rollingStockConnections.push_back({"w1-t1", "W1", "T1", replacement.stops.back().stationId});
	withVariant.scenarios[0].entranceDelays.push_back({"W1", 1, replacement.stops.front().stationId, 30.0});

	RunSetup plainRun;
	plainRun.scene = &regular;
	plainRun.horizonSeconds = 1500;
	const Outcome plain = runScene(plainRun);
	QVERIFY(plain.prepared);
	QVERIFY(plain.completed);
	QCOMPARE(simulation.run().numTrains, 2);
	RunSetup variantRun = plainRun;
	variantRun.scene = &withVariant;
	checkSameFiles("a case with a timetable variant", plain, runScene(variantRun));
	QCOMPARE(simulation.run().numTrains, 2);
}

// The split of SA into SB and SC at B, and the join of JB and JC into JD (splitjoin::addSplitJoin), with the second part, SC or
// JC, in the timetable variant "closure". The run builds neither the split nor the join, so it writes the files of the same case
// without the variant service and its connections, in which every train runs on its own. Before the whole split or join was left
// out, SA continued as SB alone, and JB as JD alone, although their compositions differ.
void TestSimulationRun::variantPartsDropTheirSplitOrJoin() {
	const std::pair<const char*, const char*> cases[] = {{"split", "SC"}, {"join", "JC"}};
	for (const std::pair<const char*, const char*>& testCase : cases) {
		const std::string variant = testCase.first;
		const std::string part = testCase.second;
		SceneModel withVariant = m_line;
		withVariant.services.clear();
		withVariant.scenarios.resize(1);
		splitjoin::addSplitJoin(withVariant, variant);
		SceneModel regular = withVariant;
		regular.rollingStockConnections.clear();
		regular.services.erase(std::remove_if(regular.services.begin(), regular.services.end(),
								   [&part](const SceneService& service) { return service.id == part; }),
			regular.services.end());
		QCOMPARE(regular.services.size(), std::size_t(2));
		for (SceneService& service : withVariant.services)
			if (service.id == part)
				service.timetable = "closure";
		withVariant.timetables.push_back({"closure", "Closure", {}});

		RunSetup plainRun;
		plainRun.scene = &regular;
		plainRun.horizonSeconds = 2400;
		const Outcome plain = runScene(plainRun);
		QVERIFY2(plain.prepared && plain.completed, variant.c_str());
		RunSetup variantRun = plainRun;
		variantRun.scene = &withVariant;
		checkSameFiles("the " + variant + " with a variant part", plain, runScene(variantRun));
		QVERIFY2(simulation.run().handovers.empty(), variant.c_str());
		QCOMPARE(simulation.run().numTrains, 2);
	}
}

// prepareScene copies the settings of the application into the run, and the controller goes on with the copy when the application
// changes its settings. The buffer time, the recovery time and the output folder are the ones that the files of the run show.
void TestSimulationRun::runKeepsCopyOfSettings() {
	QTemporaryDir prepared;
	QTemporaryDir changed;
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.durationOverride = true;
	initial_variables.times = 600;
	initial_variables.exportDetailedTrajectories = false;
	initial_variables.bufferTimeOverride = true;
	initial_variables.bufferTime = 2.5;
	initial_variables.recoveryTimeOverride = true;
	initial_variables.recoveryTimePercentage = 3.5;
	initial_variables.OutputMainFolder = prepared.path().toStdString();
	const auto clearOverrides = qScopeGuard([] {
		initial_variables.bufferTimeOverride = false;
		initial_variables.recoveryTimeOverride = false;
	});

	CoutSilencer silencer;
	// The scene is prepared.
	QVERIFY(!hasErrors(simulation.prepareScene(m_line, "baseline", {{"T1", 1}})));
	QCOMPARE_GT(simulation.run().numTrains, 0);
	const InitialParameters& settings = defaultRun().settings;
	// prepareScene copies the settings, with the buffer time, the recovery time and the output folder.
	QCOMPARE_EQ(settings.times, 600.0);
	QCOMPARE_EQ(settings.bufferTime, 2.5);
	QCOMPARE_EQ(settings.recoveryTimePercentage, 3.5);
	QCOMPARE(settings.OutputMainFolder, prepared.path().toStdString());
	QCOMPARE(settings.name, m_line.name);

	initial_variables.bufferTime = 9;
	initial_variables.recoveryTimePercentage = 9;
	initial_variables.OutputMainFolder = changed.path().toStdString();
	// A change to the settings of the application does not reach the copy.
	QCOMPARE_EQ(settings.bufferTime, 2.5);
	QCOMPARE_EQ(settings.recoveryTimePercentage, 3.5);
	QCOMPARE(settings.OutputMainFolder, prepared.path().toStdString());
	simulation.runSimulation();
	const std::filesystem::path trajectories = std::filesystem::path(prepared.path().toStdString()) / "TrainTrajectories";
	// The run writes to the output folder of the copy.
	QVERIFY(simulation.lastRunCompleted());
	QVERIFY(std::filesystem::exists(trajectories / "Stats_Stations.txt"));
	QVERIFY(!std::filesystem::exists(std::filesystem::path(changed.path().toStdString()) / "TrainTrajectories"));

	simulation.resetState();
	QVERIFY2(isNewRun(defaultRun()), "a reset returns the settings of the run to those of a new run");
}

// A measure taken by hand while the run goes on reaches the run through the queue of the controller and takes effect at the top
// of the next step, through applyMeasure, which records it. The run refuses a measure once it has no step left. The window submits
// from its own thread; here the measure is submitted right after the snapshot of a step, on the thread of the run.
void TestSimulationRun::byHandMeasureTakesEffectAtTheNextStep() {
	QTemporaryDir output;
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.durationOverride = true;
	initial_variables.times = 600;
	initial_variables.exportDetailedTrajectories = false;
	initial_variables.OutputMainFolder = output.path().toStdString();
	CoutSilencer silencer;
	QVERIFY(!hasErrors(simulation.prepareScene(m_line, "baseline", {{"T1", 1}})));
	QCOMPARE(simulation.run().numTrains, 1);
	// Before the run, the window offers every stop of the train.
	QVERIFY(!simulation.trainStopsAhead(0, -9999.0).empty());
	QVERIFY(simulation.trainStopsAhead(1, -9999.0).empty());
	DispatchMeasure measure;
	measure.id = "by_hand_1";
	measure.serviceId = "T1";
	measure.occurrence = 1;
	// No run goes on yet.
	QVERIFY(!simulation.submitMeasure(measure));

	int submittedAt = -1;
	QObject context;
	QObject::connect(&simulation, &DispatchController::snapshotAvailable, &context, [&] {
		const auto snapshot = simulation.takeSimulationSnapshot();
		if (snapshot && submittedAt < 0 && snapshot->timestep >= 200 && simulation.submitMeasure(measure))
			submittedAt = snapshot->timestep; }, Qt::DirectConnection);
	simulation.runSimulation();
	QVERIFY(simulation.lastRunCompleted());
	QCOMPARE_GE(submittedAt, 200);
	const SimulationRun& run = simulation.run();
	QCOMPARE(run.appliedMeasures.size(), std::size_t{1});
	const AppliedMeasure& applied = run.appliedMeasures.front();
	QCOMPARE(applied.measure.id, std::string("by_hand_1"));
	QVERIFY(applied.measure.source == MeasureSource::ByHand);
	QCOMPARE(applied.step, submittedAt + 1);
	QCOMPARE_EQ(applied.measure.timeSeconds, static_cast<double>(submittedAt + 1));
	QCOMPARE(applied.effects.size(), std::size_t{1});
	QVERIFY2(measureChangedTrain(applied.effects.front()), measureEffectText(applied.effects.front()).c_str());
	QVERIFY(run.trains[0].OutOfSimulation);
	QCOMPARE_LT(run.trains[0].End_Time, 600);
	// After the last step the queue refuses a measure instead of keeping it.
	QVERIFY(!simulation.submitMeasure(measure));

	simulation.resetState();
}

// --signalling-level-override takes 3to4 and 4to3 and nothing else.
void TestSimulationRun::readsSignallingLevelOverride_data() {
	QTest::addColumn<QString>("text");
	QTest::addColumn<bool>("valid");
	QTest::addColumn<int>("expected");
	QTest::newRow("3to4 runs level 3 as 4") << "3to4" << true << static_cast<int>(SignallingLevelOverride::Level3To4);
	QTest::newRow("4to3 runs level 4 as 3") << "4to3" << true << static_cast<int>(SignallingLevelOverride::Level4To3);
	QTest::newRow("none is not a value") << "none" << false << static_cast<int>(SignallingLevelOverride::None);
	QTest::newRow("an empty text is not a value") << "" << false << static_cast<int>(SignallingLevelOverride::None);
	QTest::newRow("capitals are not read") << "3TO4" << false << static_cast<int>(SignallingLevelOverride::None);
	QTest::newRow("another pair of levels is not read") << "0to4" << false << static_cast<int>(SignallingLevelOverride::None);
}

void TestSimulationRun::readsSignallingLevelOverride() {
	QFETCH(QString, text);
	QFETCH(bool, valid);
	QFETCH(int, expected);
	SignallingLevelOverride value = SignallingLevelOverride::None;
	// The text is read, or refused without a change to the value.
	QCOMPARE(parseSignallingLevelOverride(text.toStdString(), value), valid);
	QCOMPARE(static_cast<int>(value), expected);
	// A value that is read is written back as the same text.
	if (valid)
		QCOMPARE(QString::fromLatin1(signallingLevelOverrideName(value)), text);
}

// The override gives the sections of the run the other moving-block level and leaves every other level. The scene keeps the
// level of its area, and the settings of the run record the override.
void TestSimulationRun::signallingLevelOverrideChangesRunOnly_data() {
	QTest::addColumn<int>("areaLevel");
	QTest::addColumn<int>("change");
	QTest::addColumn<int>("runLevel");
	const int threeToFour = static_cast<int>(SignallingLevelOverride::Level3To4);
	const int fourToThree = static_cast<int>(SignallingLevelOverride::Level4To3);
	QTest::newRow("level 3 runs as 4 with 3to4") << 3 << threeToFour << 4;
	QTest::newRow("level 4 runs as 3 with 4to3") << 4 << fourToThree << 3;
	QTest::newRow("level 4 stays with 3to4") << 4 << threeToFour << 4;
	QTest::newRow("level 3 stays with 4to3") << 3 << fourToThree << 3;
	QTest::newRow("level 0 stays with 3to4") << 0 << threeToFour << 0;
	QTest::newRow("level 3 stays without an override") << 3 << static_cast<int>(SignallingLevelOverride::None) << 3;
}

void TestSimulationRun::signallingLevelOverrideChangesRunOnly() {
	QFETCH(int, areaLevel);
	QFETCH(int, change);
	QFETCH(int, runLevel);
	QTemporaryDir output;
	SceneModel scene = movingBlockLine(m_line);
	scene.signallingAreas[0].level = areaLevel;
	initial_variables.GUI = 0;
	initial_variables.OutputMainFolder = output.path().toStdString();
	initial_variables.signallingLevelOverride = static_cast<SignallingLevelOverride>(change);
	const auto restore = qScopeGuard([] {
		initial_variables.signallingLevelOverride = SignallingLevelOverride::None;
		simulation.resetState();
	});

	CoutSilencer silencer;
	// The scene is prepared.
	QVERIFY(!hasErrors(simulation.prepareScene(scene, "baseline", {{"T1", 1}})));
	QCOMPARE_GT(simulation.run().infra.numRoutes, 0);
	for (int r = 0; r < simulation.run().infra.numRoutes; ++r) {
		const Route& route = simulation.run().infra.routes[r];
		for (int b = 0; b < route.N_Block_Sections; ++b)
			// Every section of the run has the level that the override gives the area.
			QCOMPARE(route.sequence_of_block_sections[b].SignallingLevel, runLevel);
	}
	// The scene keeps its level.
	QCOMPARE(scene.signallingAreas[0].level, areaLevel);
	// The settings of the run record the override.
	QCOMPARE(static_cast<int>(defaultRun().settings.signallingLevelOverride), change);
}

// A scenario with a signalling level, a kind of safety margin or both writes the files of a case that has them itself. The
// scenario next to it writes the files of the case without them, and the scene stays as it is. The override of the command line
// applies to the level of the scenario.
void TestSimulationRun::scenarioRunsAtItsOwnLevel() {
	SceneModel ofCase = movingBlockLine(m_line);
	ofCase.settings.safetyMarginKind = "time_gap";
	ofCase.settings.safetyMarginTimeGapSeconds = 5.0;
	SceneModel without = ofCase;
	without.signallingAreas[0].level = 0;
	without.settings.safetyMarginKind = "fixed";
	SceneModel both = without;
	SceneScenario own;
	own.id = "own";
	own.signallingLevel = 3;
	own.safetyMarginKind = "time_gap";
	both.scenarios.push_back(own);
	// A scenario that gives one of the two has the other from the case.
	SceneModel onlyLevel = both;
	onlyLevel.settings.safetyMarginKind = "time_gap";
	onlyLevel.scenarios.back().safetyMarginKind.clear();
	SceneModel onlyMargin = both;
	onlyMargin.signallingAreas[0].level = 3;
	onlyMargin.scenarios.back().signallingLevel.reset();

	RunSetup setup;
	setup.selection = {{"F1", 1}, {"F2", 1}};
	setup.horizonSeconds = 1500;
	setup.scene = &without;
	const Outcome ofBaseline = runScene(setup);
	setup.scene = &both;
	checkSameFiles("the scenario without a level and a margin", ofBaseline, runScene(setup));
	if (QTest::currentTestFailed())
		return;
	setup.scene = &ofCase;
	const Outcome expected = runScene(setup);
	const std::vector<std::pair<std::string, const SceneModel*>> scenes = {
		{"the scenario with a level and a margin", &both}, {"the scenario with a level", &onlyLevel}, {"the scenario with a margin", &onlyMargin}};
	for (const auto& [name, scene] : scenes) {
		setup.scene = scene;
		setup.scenarioId = "own";
		checkSameFiles(name, expected, runScene(setup));
		if (QTest::currentTestFailed())
			return;
		setup.scenarioId = "baseline";
		QVERIFY2(runScene(setup).files != expected.files, (name + " changes the run").c_str());
	}
	QCOMPARE(both.signallingAreas[0].level, 0);
	QCOMPARE(both.settings.safetyMarginKind, std::string("fixed"));

	initial_variables.signallingLevelOverride = SignallingLevelOverride::Level3To4;
	const auto restore = qScopeGuard([] {
		initial_variables.signallingLevelOverride = SignallingLevelOverride::None;
		simulation.resetState();
	});
	CoutSilencer silencer;
	QVERIFY(!hasErrors(simulation.prepareScene(both, "own", setup.selection)));
	QCOMPARE_GT(simulation.run().infra.numRoutes, 0);
	QCOMPARE(simulation.run().infra.routes[0].sequence_of_block_sections[0].SignallingLevel, 4);
	QVERIFY(simulation.run().settings.safetyMargin.kind == SafetyMarginKind::TimeGap);
}

// The builders and the routines of a step work on the run that they are given. A second run, built from the scene and stepped while
// the run of the process is a new run, follows the trajectory that the controller gives the same scene in the run of the process, and
// leaves the run of the process as it was.
void TestSimulationRun::secondRunFollowsRunOfProcess() {
	const SceneModel movingBlock = movingBlockLine(m_line);
	RunSetup setup;
	setup.scene = &movingBlock;
	setup.selection = {{"T1", 1}};
	setup.horizonSeconds = 600;
	const Outcome reference = runScene(setup);
	// The controller runs the scene in the run of the process.
	QVERIFY(reference.prepared);
	QVERIFY(reference.completed);
	QVERIFY(!defaultRun().trains.empty());
	const std::vector<double> positions = defaultRun().trains[0].instant_spatial_position;
	const std::vector<double> speeds = defaultRun().trains[0].instant_train_speed;
	const std::string description = defaultRun().trains[0].trainDescription;

	CoutSilencer silencer;
	simulation.resetState();
	QVERIFY2(isNewRun(defaultRun()), "the run of the process is a new run before the second run is built");
	const auto other = std::make_unique<SimulationRun>();
	QVERIFY2(!hasErrors(buildInfrastructureAndSignallingFromScene(*other, movingBlock)), "the infrastructure is built into a run of its own");
	QVERIFY2(!hasErrors(buildOperationsFromScene(*other, movingBlock, "baseline", setup.selection)), "the operations are built into a run of its own");
	// The second run holds the trains and the infrastructure.
	QCOMPARE(other->numTrains, 1);
	QCOMPARE_GT(other->infra.numBlocks, 0);
	QVERIFY(!other->infra.routes.empty());
	// A train of the second run belongs to it.
	QVERIFY(!other->trains.empty());
	QVERIFY(other->trains[0].run_ == other.get());
	other->settings = initial_variables;
	for (Regional& train : other->trains)
		train.departure_time = train.scheduled_departure_time;
	TrainMovementOrder order(*other);
	for (int t = 0; t < setup.horizonSeconds; ++t)
		runSimulationStep(*other, t, order);
	// The second run follows the trajectory of the same scene in the run of the process.
	QCOMPARE(other->trains[0].trainDescription, description);
	QVERIFY(other->trains[0].instant_spatial_position == positions);
	QVERIFY(other->trains[0].instant_train_speed == speeds);
	QVERIFY2(isNewRun(defaultRun()), "building and stepping another run leaves the run of the process as it was");

	// The snapshot is made from the run that is given: the second run shows its trains and signals, the new run of the process
	// shows none, and the snapshot equals the one that the controller published for the last step of the same scene.
	const int lastStep = setup.horizonSeconds - 1;
	const GuiSimulationSnapshot fromOther = buildGuiSimulationSnapshot(*other, lastStep);
	const GuiSimulationSnapshot fromProcess = buildGuiSimulationSnapshot(defaultRun(), lastStep);
	// The snapshot shows the run that it is made from.
	QCOMPARE(fromOther.trains.size(), std::size_t(1));
	QCOMPARE(fromOther.trains[0].description, description);
	QCOMPARE_EQ(fromOther.trains[0].routeAxisPosition, positions[lastStep]);
	QCOMPARE(fromOther.totalTimesteps, setup.horizonSeconds);
	QVERIFY(!fromOther.signalStates.empty());
	QVERIFY(!fromOther.sectionStates.empty());
	// The snapshot of the new run of the process shows nothing of the second run.
	QVERIFY(fromProcess.trains.empty());
	QVERIFY(fromProcess.signalStates.empty());
	QVERIFY(fromProcess.sectionStates.empty());
	QCOMPARE(fromProcess.totalTimesteps, 0);
	// The snapshot of the second run equals the one that the controller published for the same scene.
	if (reference.lastSnapshot == nullptr)
		QFAIL("the controller published no snapshot");
	QCOMPARE(reference.lastSnapshot->timestep, lastStep);
	QVERIFY(sameSnapshot(*reference.lastSnapshot, fromOther));
}

// The simulation library runs a case without the controller. A run that the builders make and that runSimulationStep steps, from
// the first step to the last, moves the trains and the passengers of the passenger scene as the controller does in the run of the
// process, to the end of the routes. runSimulationPostprocessing then gives it the blocking times and the files of that run.
void TestSimulationRun::stepsRunWithoutController() {
	RunSetup setup;
	setup.scene = &m_passengers;
	// The duration of the scene, in which both trains reach the end of their routes.
	setup.horizonSeconds = 9000;
	setup.passengerGui = true;
	const Outcome reference = runScene(setup);
	// The controller runs the scene in the run of the process.
	QVERIFY(reference.prepared);
	QVERIFY(reference.completed);
	const SimulationRun& controlled = defaultRun();
	QCOMPARE_GT(controlled.numTrains, 1);
	QVERIFY(!controlled.passengers.empty());

	CoutSilencer silencer;
	const auto other = std::make_unique<SimulationRun>();
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(*other, m_passengers)));
	QVERIFY(!hasErrors(buildOperationsFromScene(*other, m_passengers, "baseline", setup.selection)));
	other->settings = initial_variables;
	QCOMPARE_EQ(other->settings.times, controlled.settings.times);
	QVERIFY(other->settings.PAX_GUI);
	TrainMovementOrder order(*other);
	std::vector<std::vector<int>> stepBranches;
	for (int t = 0; t < other->settings.times; ++t) {
		runSimulationStep(*other, t, order);
		recordStepBranches(*other, t, stepBranches);
	}

	// Every train moves as in the run of the controller, and the run ends with the trains out of the network.
	QCOMPARE(other->numTrains, controlled.numTrains);
	int finished = 0;
	for (int i = 0; i < controlled.numTrains; ++i) {
		const Regional& expected = controlled.trains[i];
		const Regional& actual = other->trains[i];
		const std::string label = expected.trainDescription;
		QCOMPARE(actual.trainDescription, expected.trainDescription);
		QVERIFY2(actual.instant_spatial_position == expected.instant_spatial_position, (label + ": positions").c_str());
		QVERIFY2(actual.instant_train_speed == expected.instant_train_speed, (label + ": speeds").c_str());
		QVERIFY2(stepBranches[static_cast<std::size_t>(i)] == reference.stepBranches[static_cast<std::size_t>(i)],
			(label + ": branches of the steps").c_str());
		QCOMPARE(actual.End_Time, expected.End_Time);
		QCOMPARE(actual.OutOfSimulation, expected.OutOfSimulation);
		QCOMPARE(actual.Current_OnBoard_Passengers, expected.Current_OnBoard_Passengers);
		finished += actual.OutOfSimulation ? 1 : 0;
	}
	QCOMPARE_GT(finished, 0);
	// Every passenger ends the run where the passenger ends it in the run of the controller.
	QCOMPARE(other->passengers.size(), controlled.passengers.size());
	int exited = 0;
	auto expectedPassenger = controlled.passengers.begin();
	for (const Passenger& actual : other->passengers) {
		QCOMPARE(actual.ID, expectedPassenger->ID);
		QCOMPARE(actual.CurrentStatus, expectedPassenger->CurrentStatus);
		QCOMPARE(actual.IsIntheNetwork, expectedPassenger->IsIntheNetwork);
		QCOMPARE_EQ(actual.TimeExitedTheNetwork, expectedPassenger->TimeExitedTheNetwork);
		exited += !actual.IsIntheNetwork && actual.TimeExitedTheNetwork > 0 ? 1 : 0;
		++expectedPassenger;
	}
	QCOMPARE_GT(exited, 0);
	// The trains and the signalling of the last step are those of the run of the controller.
	if (reference.lastSnapshot == nullptr)
		QFAIL("the controller published no snapshot");
	const int lastStep = static_cast<int>(other->settings.times) - 1;
	QCOMPARE(reference.lastSnapshot->timestep, lastStep);
	QVERIFY(sameSnapshot(*reference.lastSnapshot, buildGuiSimulationSnapshot(*other, lastStep)));

	// The stages after the steps also need no controller. They give every train the blocking times of the run of the controller and
	// write its files, except PassengerStatus.txt, which the controller writes after the steps. Without detailed files they look for
	// a stop four times.
	QTemporaryDir output;
	const std::filesystem::path outputFolder = output.path().toStdString();
	std::filesystem::create_directories(outputFolder / "TrainTrajectories");
	std::filesystem::create_directories(outputFolder / "PassengerStatus");
	other->settings.OutputMainFolder = outputFolder.string();
	int stopChecks = 0;
	const bool stagesEnded = runSimulationPostprocessing(*other, [&stopChecks] {
		++stopChecks;
		return false;
	});
	QVERIFY(stagesEnded);
	QCOMPARE(stopChecks, 4);
	int blockingTimes = 0;
	for (int i = 0; i < controlled.numTrains; ++i) {
		QCOMPARE(other->trains[i].N_BlockSections, controlled.trains[i].N_BlockSections);
		blockingTimes += other->trains[i].N_BlockSections;
	}
	QCOMPARE_GT(blockingTimes, 0);
	const Files written = readFiles(outputFolder);
	QVERIFY(written.count("TrainTrajectories/TimetablePoints.txt") == 1);
	QVERIFY(written.count("TrainTrajectories/Stats_Stations.txt") == 1);
	QVERIFY(written.count("TrainTrajectories/Pos&Neg_Stats_Stations.txt") == 1);
	QVERIFY(written.count("TrainTrajectories/BlockingTimes.txt") == 1);
	for (const char* const name : {"Events.csv", "Processes.csv", "Processes_And_Connected_Events_Overview.csv"})
		QVERIFY(written.count(std::string("TrainTrajectories/") + name) == 1);
	QVERIFY(written.count("PassengerStatus/JourneyDelays.txt") == 1);
	for (const auto& [name, content] : written) {
		const auto found = reference.files.find(name);
		if (found == reference.files.end())
			QFAIL((name + " is not a file of the run of the controller").c_str());
		QVERIFY2(found->second == content, (name + " differs").c_str());
	}

	// A stop at the first check ends the stages after the energy files.
	QTemporaryDir stoppedOutput;
	other->settings.OutputMainFolder = stoppedOutput.path().toStdString();
	QVERIFY(!runSimulationPostprocessing(*other, [] { return true; }));
	const Files stoppedFiles = readFiles(stoppedOutput.path().toStdString());
	QCOMPARE(stoppedFiles.size(), std::size_t(2));
	QVERIFY(stoppedFiles.count("EnergyConsumptionPerTrain.txt") == 1);
	QVERIFY(stoppedFiles.count("TotalEnergyConsumption.txt") == 1);
}

void TestSimulationRun::progressIsWrittenAtOnce() {
	const std::unique_ptr<SimulationRun> run = steppedRun(m_line, {}, 0);
	QVERIFY(run);
	TrainMovementOrder order(*run);
	FlushedText flushed;
	std::streambuf* const saved = std::cout.rdbuf(&flushed);
	runSimulationStep(*run, 0, order);
	std::cout.rdbuf(saved);
	QVERIFY(flushed.text.find("Time of simulation is 0") != std::string::npos);
}

// The train of a service without an entry time starts at its first stop, here B in the middle of the route with a dwell of 60 s
// and a planned departure at 660 s. It stands there from 600 s and leaves at 660 s, and the stop has both times in the results.
// Its timetable entry time stays the planned departure, and the section of the stop has a blocking time from 600 s.
void TestSimulationRun::trainWithoutEntryTimeLeavesFirstStopOnTime() {
	SceneModel scene = movingBlockLine(m_line);
	scene.signallingAreas[0].level = 0;
	const auto service = std::find_if(scene.services.begin(), scene.services.end(),
		[](const SceneService& candidate) { return candidate.id == "T1"; });
	QVERIFY(service != scene.services.end());
	service->hasEntryTime = false;
	service->stops.erase(service->stops.begin());

	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}}, 1500);
	if (run == nullptr || run->numTrains != 1)
		QFAIL("the run is not built");
	Regional& train = run->trains[0];
	const double atStop = 8000.0 - kStopHoldbackM;
	QCOMPARE_EQ(train.departure_time, 600.0);
	QCOMPARE_EQ(train.scheduled_departure_time, 660.0);
	QCOMPARE(train.instant_spatial_position[600], atStop);
	QCOMPARE(train.instant_spatial_position[660], atStop);
	QCOMPARE_GT(train.instant_spatial_position[661], atStop);
	train.ComputeTimetablingPoints();
	const TrainEvent* firstStop = train.timetablePointOfStop(0);
	if (firstStop == nullptr)
		QFAIL("the first stop has no timetable point");
	QCOMPARE_EQ(firstStop->Time, 600.0);
	QCOMPARE_EQ(firstStop->Time2, 660.0);

	train.ComputeBlockingTimesInMixedSignallingAreas(5, 3, 0.5, 0, 0, 0);
	const BlockingTimes* ofStop = nullptr;
	for (int index = 0; index < train.N_BlockSections; ++index)
		if (train.BlockTime[index].BlockID == "@3-B0@")
			ofStop = &train.BlockTime[index];
	if (ofStop == nullptr)
		QFAIL("the section of the stop has no blocking time");
	QVERIFY(ofStop->IsComplete);
	QCOMPARE_EQ(ofStop->StartOccTime, 600.0);
}

void TestSimulationRun::trainHaltsAtPlatformOfItsTimetable_data() {
	QTest::addColumn<bool>("reversed");
	QTest::newRow("forward") << false;
	QTest::newRow("reversed") << true;
}

// The route passes two platforms of B, at 6 and at 8 km. X calls at the one that it reaches last and Y, which follows it, at the
// one before that. Each stands at its own platform, so that both are at B at the same time, one behind the other, and each has the
// timetable point of its own platform.
void TestSimulationRun::trainHaltsAtPlatformOfItsTimetable() {
	QFETCH(bool, reversed);
	SceneModel scene = movingBlockLine(m_line);
	for (SceneStation& station : scene.stations)
		if (station.id == "B")
			station.platforms.push_back({"B.platform.2", {"B0.node.4"}});
	SceneService service = scene.services[0];
	service.id = service.operatingCode = "X";
	service.stops[1].platformId = reversed ? "B.platform.2" : "B.platform.1";
	if (reversed) {
		service.route = "route1";
		std::swap(service.stops[0].stationId, service.stops[2].stationId);
		std::swap(service.stops[0].platformId, service.stops[2].platformId);
	}
	scene.services.push_back(service);
	service.id = service.operatingCode = "Y";
	service.stops[1].platformId = reversed ? "B.platform.1" : "B.platform.2";
	service.entryTimeSeconds += 60.0;
	service.stops[0].plannedDepartureSeconds += 60.0;
	scene.services.push_back(service);

	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"X", 1}, {"Y", 1}}, 1500);
	if (run == nullptr || run->numTrains != 2)
		QFAIL("the run is not built");
	// X leaves B at 660 s. The positions are those along the route, which starts at 16 km when it is reversed.
	const std::map<std::string, double> places = {{"X-1", reversed ? 10000.0 : 8000.0}, {"Y-1", reversed ? 8000.0 : 6000.0}};
	for (Regional& train : run->trains) {
		const double place = places.at(train.trainDescription);
		QCOMPARE(train.instant_spatial_position[600], place - kStopHoldbackM);
		QCOMPARE_GT(train.StationStandStarts[1], 0.0);
		QCOMPARE_LT(train.StationStandStarts[1], 600.0);
		train.ComputeTimetablingPoints();
		const TrainEvent* call = train.timetablePointOfStop(1);
		if (call == nullptr)
			QFAIL("the stop at B has no timetable point");
		QCOMPARE_EQ(call->Position, reversed ? 16000.0 - place : place);
		QCOMPARE_LE(std::abs(call->Time - train.StationStandStarts[1]), 1.0);
	}
}

namespace {
// The track before a stop: a first part and a last part, each with its rise per length and its speed limit (m/s), and any parts
// between them. The last part is lastM + shiftM * k metres long before the k-th stop, so that a train comes to it at another point of
// its braking each time.
struct Approach {
	struct Part {
		double rise;
		double limitMs;
		double metres;
	};
	const char* name;
	double rise;
	double limitMs;
	double lastRise;
	double lastLimitMs;
	double lastM;
	double shiftM;
	std::vector<Part> between = {};
};

// T1, and X that follows it 60 s later, with a stop every 2 km after the first one and this approach to each.
SceneModel lineWithApproach(const SceneModel& line, const Approach& approach) {
	SceneModel scene = movingBlockLine(line);
	scene.settings.durationSeconds = 2000.0;
	SceneService service = scene.services[0];
	SceneStop call = service.stops[0];
	call.dwellSeconds = 20.0;
	service.stops.clear();
	scene.stations.clear();
	scene.arcs.clear();
	for (int stop = 0; stop <= 8; ++stop) {
		const std::string node = "B0.node." + std::to_string(stop + 1);
		SceneStation station;
		station.id = "S" + std::to_string(stop);
		station.platforms = {{station.id + ".platform", {node}}};
		scene.stations.push_back(station);
		call.stationId = station.id;
		call.platformId = station.platforms[0].id;
		service.stops.push_back(call);
		if (stop == 0)
			continue;
		std::vector<Approach::Part> parts = approach.between;
		parts.push_back({approach.lastRise, approach.lastLimitMs, approach.lastM + approach.shiftM * stop});
		double startKm = 2.0 * stop;
		std::string end = node;
		for (std::size_t part = parts.size(); part-- > 0;) {
			const std::string start = node + ".approach" + std::to_string(part);
			startKm -= parts[part].metres / 1000.0;
			scene.nodes.push_back({start, "B0", startKm, 0.0});
			scene.arcs.push_back({start, "B0", start, end, 0.0, parts[part].rise, parts[part].limitMs});
			end = start;
		}
		scene.arcs.push_back({station.id + ".first", "B0", "B0.node." + std::to_string(stop), end, 0.0, approach.rise, approach.limitMs});
	}
	scene.services = {service};
	service.id = service.operatingCode = "X";
	service.entryTimeSeconds += 60.0;
	scene.services.push_back(service);
	return scene;
}

// The stops after the first where a train of run has not stood, each as " <train> at <station>".
std::string missedStops(const SimulationRun& run) {
	std::string missed;
	for (const Regional& train : run.trains)
		for (std::size_t stop = 1; stop < static_cast<std::size_t>(train.numStations); ++stop)
			if (train.StationStandStarts[stop] <= 0.0)
				missed += " " + train.trainDescription + " at " + train.Stations[stop].stationName;
	return missed;
}
} // namespace

// Trains of several masses and decelerations stand at every planned stop where the gradient or the speed limit changes while they
// brake for it. At levels 3 and 4 they do so behind another train as well, with each kind of safety margin.
void TestSimulationRun::trainsStandAtEveryPlannedStop() {
	const Approach approaches[] = {
		// Over a top there can be no braking plan that ends exactly at the stop. The train then brakes with full force.
		{"rise, then fall", 0.03, 25.0, -0.03, 25.0, 50.0, 20.0},
		// Through a dip full braking from before the braking point can end further on than from the braking point.
		{"fall, then rise", -0.03, 25.0, 0.03, 25.0, 150.0, 10.0},
		// Where the brakes only just hold the train on the fall, that can happen long before the braking point.
		{"steep fall, then rise", -0.058, 25.0, 0.03, 25.0, 280.0, 10.0},
		// A plan that slows the train down to the lower limit just in time can leave too little track for the stop after it.
		{"limit just before the stop", 0.0, 16.0, 0.0, 8.0, 15.0, 6.0},
	};
	std::string missed;
	for (const Approach& approach : approaches) {
		SceneModel scene = lineWithApproach(m_line, approach);
		SceneTrainPhysical& physical = scene.trainUnits[0].physical;
		const auto check = [&scene, &missed, &approach](const SceneRunSelection& trains, const std::string& label) {
			const std::unique_ptr<SimulationRun> run = steppedRun(scene, trains, 2000);
			const std::string stops = run == nullptr ? " the run is not built" : missedStops(*run);
			if (!stops.empty())
				missed += std::string("\n") + approach.name + ", " + label + ":" + stops;
		};
		scene.signallingAreas[0].level = 0;
		for (const double deceleration : {0.45, 0.6, 0.9, 1.2, 1.5})
			for (int tonnes = 150; tonnes <= 300; tonnes += 25) {
				physical.max_deceleration_ms2 = deceleration;
				physical.mass_of_traction_unit_kg = 1000.0 * tonnes;
				check({{"T1", 1}}, "level 0, " + std::to_string(deceleration) + " m/s2, " + std::to_string(tonnes) + " t");
			}
		physical = m_line.trainUnits[0].physical;
		physical.max_deceleration_ms2 = 0.6;
		for (const int level : {3, 4})
			for (const char* const margin : {"fixed", "time_gap", "relative_braking"}) {
				scene.signallingAreas[0].level = level;
				scene.settings.safetyMarginKind = margin;
				check({{"T1", 1}, {"X", 1}}, "level " + std::to_string(level) + ", " + margin);
			}
	}
	QVERIFY2(missed.empty(), missed.c_str());
}

// X waits behind T1 at each stop, and follows it as a coupled train when it leaves. A step at the pace of T1 ends a little further
// back than the step that it replaces, which can keep X on the fall for one more step when it brakes for its own stop after it.
void TestSimulationRun::coupledTrainStandsAtItsOwnStops() {
	SceneModel scene = lineWithApproach(m_line, {"fall, then rise", -0.035, 25.0, 0.02, 25.0, 64.8, 0.05});
	scene.signallingAreas[0].level = 4;
	for (SceneService& service : scene.services)
		for (SceneStop& stop : service.stops)
			stop.dwellSeconds = 90.0;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}, {"X", 1}}, 2000);
	if (run == nullptr)
		QFAIL("the run is not built");
	const std::string missed = missedStops(*run);
	QVERIFY2(missed.empty(), missed.c_str());
}

// The dynamic margin can ask a train for a lower speed than its braking plan. On a fall the slower train stands further on, which must
// not take it past its next stop.
void TestSimulationRun::trainWithDynamicMarginStandsAtItsOwnStops() {
	struct Case {
		Approach approach;
		double braking;
		double margin;
		double delay;
		double dwell;
	};
	std::string missed;
	for (const Case& row : {Case{{"steep fall", 0.030, 36.0, 0.030, 36.0, 200.0, 13.0, {{-0.038, 36.0, 600.0}}}, 0.40, 10.0, 30.0, 20.0},
			 // Here the last digit of the speed decides on which gradient a later step of full braking starts.
			 Case{{"short rise", -0.015, 36.0, -0.030, 36.0, 105.0, 13.0, {{0.020, 36.0, 10.0}}}, 0.65, 5.0, 50.0, 40.0}}) {
		SceneModel scene = lineWithApproach(m_line, row.approach);
		scene.signallingAreas[0].level = 3;
		scene.trainUnits[0].physical.max_deceleration_ms2 = row.braking;
		scene.settings.safetyMarginKind = "dynamic";
		scene.settings.endOfAuthorityMarginM = row.margin;
		scene.services[1].entryTimeSeconds += row.delay;
		for (SceneService& service : scene.services)
			for (SceneStop& stop : service.stops)
				stop.dwellSeconds = row.dwell;
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}, {"X", 1}}, 2000);
		if (run == nullptr)
			QFAIL("the run is not built");
		const std::string stops = missedStops(*run);
		if (!stops.empty())
			missed += std::string("\n") + row.approach.name + ":" + stops;
	}
	QVERIFY2(missed.empty(), missed.c_str());
}

// With a margin that grows with speed, a train keeps its speed limit while the train ahead of it runs away.
void TestSimulationRun::followingTrainKeepsItsSpeedLimit() {
	constexpr double kLimitMs = 5.556;
	SceneModel scene = lineWithApproach(m_line, {"slow approach", 0.0, 36.0, 0.0, kLimitMs, 1000.0, 0.0});
	scene.signallingAreas[0].level = 3;
	scene.trainUnits[0].physical.max_deceleration_ms2 = 0.6;
	scene.settings.safetyMarginKind = "time_gap";
	scene.settings.safetyMarginTimeGapSeconds = 10.0;
	for (SceneService& service : scene.services)
		for (SceneStop& stop : service.stops)
			stop.dwellSeconds = 90.0;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}, {"X", 1}}, 600);
	if (run == nullptr)
		QFAIL("the run is not built");
	const Train& train = trainOf(*run, "X-1");
	double fastest = 0.0;
	for (std::size_t step = 1; step < 600; ++step)
		if (std::fmod(train.instant_spatial_position[step - 1], 2000.0) >= 1000.0)
			fastest = std::max(fastest, train.instant_train_speed[step]);
	QCOMPARE_GT(fastest, kLimitMs - 0.001);
	QCOMPARE_LT(fastest, kLimitMs + 0.001);
}

// The signal 300 m before B fails while T1 brakes for B and is too close to that signal to stop at it. T1 passes the signal and
// stands at B.
void TestSimulationRun::trainStandsAtStopBeyondSignalThatFailsJustAhead() {
	SceneModel scene = movingBlockLine(m_line);
	scene.services = {scene.services[0]};
	scene.blocks[3].lengthKm = 1.7;
	scene.blocks[4].lengthKm = 2.3;
	for (const int level : {0, 1, 2, 5})
		for (const int start : {288, 292, 296, 300}) {
			scene.signallingAreas[0].level = level;
			scene.scenarios[0].incidents = {{"failure", IncidentType::SignalFailure, "4-B0", 1.0 * start, start + 20.0}};
			const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}}, 400);
			if (run == nullptr)
				QFAIL("the run is not built");
			const Regional& train = trainOf(*run, "T1-1");
			QCOMPARE_LT(train.instant_spatial_position[start], 7700.0);
			QCOMPARE_GT(train.instant_spatial_position[start + 20], 7700.0);
			QVERIFY2(train.StationStandStarts[1] > 0.0, ("level " + std::to_string(level) + ", failure at " + std::to_string(start) + " s").c_str());
		}
}

// Eight sections of 50 m are shorter than the braking distance of 869 m. T1 stops at B as on sections of 2 km, and X, which does not
// call at B, stops behind T1. At levels 3 and 4 X runs as on sections of 2 km too.
void TestSimulationRun::trainsLookPastShortSections() {
	SceneModel scene = movingBlockLine(m_line);
	scene.settings.endOfAuthorityMarginM = 150.0;
	scene.settings.safetyMarginKind = "time_gap";
	scene.settings.safetyMarginTimeGapSeconds = 20.0;
	SceneService passing = scene.services[0];
	passing.id = passing.operatingCode = "X";
	passing.entryTimeSeconds += 120.0;
	passing.stops.erase(passing.stops.begin() + 1);
	scene.services = {scene.services[0], passing};
	SceneModel shortSections = scene;
	shortSections.blocks.clear();
	shortSections.routes[0].blocks.clear();
	for (int block = 0; block < 320; ++block) {
		shortSections.blocks.push_back({std::to_string(block) + "-B0", "B0", 0.05});
		shortSections.routes[0].blocks.push_back(shortSections.blocks.back().id);
	}
	for (const int level : {0, 1, 2, 3, 4, 5}) {
		scene.signallingAreas[0].level = shortSections.signallingAreas[0].level = level;
		const std::unique_ptr<SimulationRun> expected = steppedRun(scene, {{"T1", 1}, {"X", 1}}, 650);
		const std::unique_ptr<SimulationRun> run = steppedRun(shortSections, {{"T1", 1}, {"X", 1}}, 650);
		if (expected == nullptr || run == nullptr)
			QFAIL("a run is not built");
		const auto largestDifference = [&expected, &run](const char* train) {
			double largest = 0.0;
			for (int t = 0; t < 650; ++t)
				largest = std::max(largest,
					std::abs(trainOf(*run, train).instant_spatial_position[t] - trainOf(*expected, train).instant_spatial_position[t]));
			return largest;
		};
		const std::string label = "level " + std::to_string(level);
		QVERIFY2(largestDifference("T1-1") < 0.001, label.c_str());
		// The tail of T1 is at 7930 m.
		const double head = trainOf(*run, "X-1").instant_spatial_position[649];
		QVERIFY2(level == 3 || level == 4 ? largestDifference("X-1") < 2.0 : head > 7800.0 && head < 7930.0, label.c_str());
	}
}

// T1 stands at B with its tail 30 m past a signal, and the section before this signal is short. X, which does not call at B, stands at
// the signal, also with a speed and brakes for which no braking plan ends exactly there.
void TestSimulationRun::trainStandsAtSignalBehindShortSection() {
	SceneModel scene = movingBlockLine(m_line);
	scene.signallingAreas[0].level = 0;
	SceneService passing = scene.services[0];
	passing.id = passing.operatingCode = "X";
	passing.entryTimeSeconds += 120.0;
	passing.stops.erase(passing.stops.begin() + 1);
	passing.hasMaximumSpeed = true;
	scene.services = {scene.services[0], passing};
	for (const auto& [lengthKm, speedKmh, braking] : {std::array{0.06, 90.0, 0.8}, std::array{0.08, 120.0, 0.6}, std::array{0.1, 140.0, 0.5}}) {
		scene.blocks.clear();
		scene.routes[0].blocks.clear();
		for (const double km : {1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 0.9 - lengthKm, lengthKm, 1.1, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0}) {
			scene.blocks.push_back({std::to_string(scene.blocks.size()) + "-B0", "B0", km});
			scene.routes[0].blocks.push_back(scene.blocks.back().id);
		}
		scene.services[1].maximumSpeedKmh = speedKmh;
		scene.trainUnits[0].physical.max_deceleration_ms2 = braking;
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}, {"X", 1}}, 650);
		if (run == nullptr)
			QFAIL("the run is not built");
		const double head = trainOf(*run, "X-1").instant_spatial_position[649];
		QVERIFY2(head > 7899.0 && head < 7900.001, std::to_string(head).c_str());
	}
}

// A train runs no faster than a lower speed limit from its start on, also where the gradient changes there, and stands at its stops.
void TestSimulationRun::trainMeetsLowerLimitAtItsStart() {
	const std::pair<Approach, double> approaches[] = {
		// Over a top there can be no braking plan that ends exactly at the limit. The train then brakes with full force.
		{{"rise, then fall", 0.02, 36.0, -0.02, 5.0, 100.0, 1.0}, 1.15},
		{{"rise, then fall", 0.02, 36.0, -0.02, 5.0, 130.0, 1.0}, 1.35},
		// Through a dip the braking plan for the stop behind the limit can speed the train up in its first step.
		{{"fall, then rise", -0.02, 36.0, 0.02, 8.0, 32.0, 1.0}, 0.6},
		// A step that speeds up before a dip can leave less room than full braking to the limit needs.
		{{"dip before the limit", 0.02, 36.0, 0.025, 4.167, 50.0, 1.0, {{-0.025, 36.0, 30.0}, {0.025, 36.0, 285.0}}}, 0.55},
		// The plan for the first of two limits can leave less room than full braking to the second needs.
		{{"two limits", 0.0, 36.0, 0.0, 8.333, 421.0, 1.0, {{0.0, 16.667, 80.0}}}, 1.15},
		// The plan for the stop is cut to the limit in its first step. On a steep fall the slower train could run past the stop.
		{{"steep fall before the limit", 0.02, 36.0, 0.0, 12.0, 150.0, 1.0, {{-0.037, 36.0, 1100.0}}}, 0.42},
	};
	std::string faults;
	for (const auto& [approach, braking] : approaches) {
		SceneModel scene = lineWithApproach(m_line, approach);
		scene.trainUnits[0].physical.max_deceleration_ms2 = braking;
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}}, 2000);
		if (run == nullptr)
			QFAIL("the run is not built");
		const Regional& train = trainOf(*run, "T1-1");
		QVERIFY(train.OutOfSimulation);
		// The positions rise up to the step in which the train leaves the network.
		const auto first = train.instant_spatial_position.begin();
		const auto last = first + train.End_Time + 1;
		for (int stop = 1; stop <= 8; ++stop) {
			const double metres = approach.lastM + approach.shiftM * stop;
			const auto step = std::lower_bound(first, last, 2000.0 * stop - metres);
			QVERIFY(step != last);
			const double speed = train.instant_train_speed[static_cast<std::size_t>(step - first)];
			if (speed > approach.lastLimitMs)
				faults += std::string("\n") + approach.name + ", " + std::to_string(braking) + " m/s2, limit from " + std::to_string(metres)
					+ " m before the stop: " + std::to_string(speed) + " m/s";
		}
		const std::string stops = missedStops(*run);
		if (!stops.empty())
			faults += std::string("\n") + approach.name + ", " + std::to_string(braking) + " m/s2, runs past:" + stops;
	}
	QVERIFY2(faults.empty(), faults.c_str());
}

// Just after each stop begins a fall that is too steep for the brakes, with a lower speed limit on it. T1 cannot keep to that limit, but
// it leaves every stop and stands at the next one.
void TestSimulationRun::trainLeavesStopBeforeFallThatItsBrakesCannotHold() {
	std::string missed;
	for (const auto& [braking, metres, shift] :
		{std::array{0.30, 560.0, 3.0}, std::array{0.30, 590.0, 7.0}, std::array{0.32, 560.0, 7.0}, std::array{0.32, 620.0, 3.0}}) {
		SceneModel scene = lineWithApproach(m_line, {"", -0.02, 36.0, 0.0, 5.556, metres, shift, {{-0.045, 36.0, 536.0}, {-0.045, 5.556, 780.0}}});
		scene.trainUnits[0].physical.max_deceleration_ms2 = braking;
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}}, 2000);
		if (run == nullptr)
			QFAIL("the run is not built");
		const std::string stops = missedStops(*run);
		if (!stops.empty())
			missed += "\n" + std::to_string(braking) + " m/s2, level track from " + std::to_string(metres) + " m before the stop:" + stops;
	}
	QVERIFY2(missed.empty(), missed.c_str());
}

// At levels 3 and 4 a train stops at the end of its authority just behind the start of a lower speed limit, whether that end lies
// at a failed signal or at the margin behind a standing train, which can grow with speed.
void TestSimulationRun::trainStopsBehindLowerLimitAtMovingBlock() {
	std::string passed;
	for (const auto& [margin, timeGap] : {std::pair{0.0, 0.0}, {5.0, 0.0}, {50.0, 0.0}, {50.0, 0.2}})
		for (const auto& [braking, metres] : {std::pair{1.0, 43}, {1.0, 45}, {1.0, 47}, {1.0, 51}, {0.6, 80}, {0.6, 82}, {0.6, 83}}) {
			// Without a margin X runs alone and the signal at 8 km fails. With one, T1 stands there.
			const double end = margin > 0.0 ? 7930.0 - margin : 8000.0;
			SceneModel scene = lineWithApproach(m_line, {"", 0.0, 36.0, 0.0, 11.111, 8000.0 - end + metres, 0.0});
			scene.trainUnits[0].physical.max_deceleration_ms2 = braking;
			std::vector<SceneStop>& calls = scene.services[0].stops;
			calls = {calls[0], calls[4], calls[8]};
			calls[1].dwellSeconds = 900.0;
			scene.services[1].stops = {calls[0], calls[2]};
			scene.services[1].entryTimeSeconds += 60.0;
			SceneRunSelection trains{{"X", 1}};
			if (margin > 0.0) {
				scene.settings.endOfAuthorityMarginM = margin;
				scene.settings.safetyMarginKind = timeGap > 0.0 ? "time_gap" : "fixed";
				scene.settings.safetyMarginTimeGapSeconds = timeGap;
				trains.insert({"T1", 1});
			} else {
				scene.scenarios[0].incidents = {{"failure", IncidentType::SignalFailure, "4-B0", 10.0, 790.0}};
			}
			for (const int level : {3, 4}) {
				scene.signallingAreas[0].level = level;
				const std::unique_ptr<SimulationRun> run = steppedRun(scene, trains, 780);
				if (run == nullptr)
					QFAIL("the run is not built");
				const double head = trainOf(*run, "X-1").instant_spatial_position[779];
				if (head < end - 0.1 || head > end)
					passed += "\nlevel " + std::to_string(level) + ", " + std::to_string(braking) + " m/s2, limit from " + std::to_string(metres)
						+ " m before the end at " + std::to_string(end) + " m, time gap " + std::to_string(timeGap) + " s: head at "
						+ std::to_string(head) + " m";
			}
		}
	QVERIFY2(passed.empty(), passed.c_str());
}

// X runs at its speed limit through a dip behind which T1 stands at B. The first step of its braking plan speeds it up on the fall and is
// cut to the limit, so that X stays on the fall for longer. It stops at the margin behind T1 all the same.
void TestSimulationRun::trainStopsBehindTrainAheadInDip() {
	std::string passed;
	for (const auto& [braking, gradient, margin, metres] :
		{std::array{0.6, 0.0236, 50.0, 121.0}, std::array{0.6, 0.03, 50.0, 177.0}, std::array{0.6, 0.03, 100.0, 135.0}, std::array{0.816, 0.02, 100.0, 156.0}})
		for (const int level : {3, 4}) {
			const double end = 7930.0 - margin;
			SceneModel scene = lineWithApproach(m_line, {"", -gradient, 22.017, gradient, 22.017, 8000.0 - end + metres, 0.0});
			scene.signallingAreas[0].level = level;
			scene.settings.endOfAuthorityMarginM = margin;
			scene.trainUnits[0].physical.max_deceleration_ms2 = braking;
			std::vector<SceneStop>& calls = scene.services[0].stops;
			calls = {calls[0], calls[4], calls[8]};
			calls[1].dwellSeconds = 900.0;
			scene.services[1].stops = {calls[0], calls[2]};
			scene.services[1].entryTimeSeconds += 60.0;
			const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}, {"X", 1}}, 780);
			if (run == nullptr)
				QFAIL("the run is not built");
			const double head = trainOf(*run, "X-1").instant_spatial_position[779];
			if (head < end - 0.1 || head > end)
				passed += "\nlevel " + std::to_string(level) + ", " + std::to_string(braking) + " m/s2, rise from " + std::to_string(metres)
					+ " m before the end at " + std::to_string(end) + " m: head at " + std::to_string(head) + " m";
		}
	QVERIFY2(passed.empty(), passed.c_str());
}

// At levels 3 and 4 a train stops at a failed signal.
void TestSimulationRun::trainStopsAtFailedSignal() {
	// Over a top no braking plan ends exactly at the signal at 8 km, and the train brakes with full force.
	SceneModel top = lineWithApproach(m_line, {"", 0.03, 36.0, -0.03, 36.0, 45.0, 0.0});
	top.trainUnits[0].physical.max_deceleration_ms2 = 0.8;
	top.scenarios[0].incidents = {{"failure", IncidentType::SignalFailure, "4-B0", 10.0, 640.0}};
	std::vector<SceneStop>& calls = top.services[1].stops;
	calls = {calls[0], calls[8]};
	// T1 stands with its tail 30 m beyond the signal at 7.9 km. With a margin that grows with speed, its end of authority seems nearer
	// than the signal while X brakes.
	SceneModel standing = movingBlockLine(m_line);
	standing.blocks[3].lengthKm = 1.9;
	standing.blocks[4].lengthKm = 2.1;
	standing.settings.endOfAuthorityMarginM = 5.0;
	standing.settings.safetyMarginKind = "time_gap";
	standing.settings.safetyMarginTimeGapSeconds = 1.0;
	standing.scenarios[0].incidents = {{"failure", IncidentType::SignalFailure, "4-B0", 340.0, 640.0}};
	SceneService passing = standing.services[0];
	passing.id = passing.operatingCode = "X";
	passing.entryTimeSeconds += 120.0;
	passing.stops.erase(passing.stops.begin() + 1);
	standing.services = {standing.services[0], passing};
	for (const int level : {3, 4}) {
		top.signallingAreas[0].level = standing.signallingAreas[0].level = level;
		const std::unique_ptr<SimulationRun> alone = steppedRun(top, {{"X", 1}}, 640);
		const std::unique_ptr<SimulationRun> behind = steppedRun(standing, {{"T1", 1}, {"X", 1}}, 640);
		if (alone == nullptr || behind == nullptr)
			QFAIL("a run is not built");
		QCOMPARE_EQ(trainOf(*behind, "T1-1").instant_spatial_position[639], 8000.0 - kStopHoldbackM);
		for (const auto& [run, signal] : {std::pair{alone.get(), 8000.0}, {behind.get(), 7900.0}}) {
			const double head = trainOf(*run, "X-1").instant_spatial_position[639];
			QCOMPARE_GT(head, signal - 1.0);
			QCOMPARE_LE(head, signal);
		}
	}
}

// While a train of B-Farum-HojeTaastrup_2 brakes for Osterport, a train of H-Osterport-Ballerup runs onto its track ahead, and the
// signal 91 m before the stop changes from clear to caution. The train stands at Osterport all the same.
void TestSimulationRun::copenhagenTrainsStandAtOsterport() {
	const SceneLoadResult copenhagen = loadScene(EGTRAIN_SCENES_DIR "/Copenhagen");
	QVERIFY(!hasErrors(copenhagen.diagnostics));
	SceneRunSelection selection;
	for (int occurrence = 1; occurrence <= 5; ++occurrence) {
		selection.insert({"B-Farum-HojeTaastrup_2", occurrence});
		selection.insert({"H-Osterport-Ballerup", occurrence + 2});
	}
	const std::unique_ptr<SimulationRun> run = steppedRun(copenhagen.scene, selection, 7500);
	if (run == nullptr)
		QFAIL("the run is not built");
	int stood = 0;
	for (const Regional& train : run->trains) {
		if (train.serviceId != "B-Farum-HojeTaastrup_2")
			continue;
		for (std::size_t stop = 0; stop < static_cast<std::size_t>(train.numStations); ++stop)
			if (train.Stations[stop].stationName == "Osterport" && train.StationStandStarts[stop] > 0.0)
				++stood;
	}
	QCOMPARE(stood, 5);
}

void TestSimulationRun::trainStartingAtStopWaitsForItsSections_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("plannedDeparture");
	QTest::addColumn<double>("trainLength");
	// T1 stands at B when X is due there. At level 3 no authority of T1 is at the start of the section.
	QTest::newRow("level 3, a train at the stop") << 3 << 400.0 << 70.0;
	// T1 is in the section before that of B when X is due. The section of B is free, but the tail of X lies on the one before.
	QTest::newRow("level 0, a train under the tail") << 0 << 250.0 << 2500.0;
}

void TestSimulationRun::trainStartingAtStopWaitsForItsSections() {
	QFETCH(int, level);
	QFETCH(double, plannedDeparture);
	QFETCH(double, trainLength);
	SceneModel scene = lineWithStartAtB(m_line, level, plannedDeparture);
	for (SceneTrainUnit& unit : scene.trainUnits)
		unit.physical.length_m = trainLength;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}, {"X", 1}}, 1500);
	if (run == nullptr || run->numTrains != 2)
		QFAIL("the run is not built");
	// X starts when T1 has left B, at 660 s, and not when it is due.
	QCOMPARE_EQ(trainOf(*run, "X-1").departure_time, plannedDeparture - 30.0);
	QCOMPARE_GT(trainOf(*run, "X-1").earliestActiveTrajectoryIndex, 660);
}

// S1 ends its route at B while T1 waits in the section behind it, F1 waits at the start of that section, where the level changes,
// and X is due to start at B with its tail on that section. In the step in which S1 leaves the network, the section of T1 stays
// occupied: F1 waits until T1 has left it, and X until no train is on the sections that it starts on.
void TestSimulationRun::trainsWaitForOccupiedSectionWhileAnotherLeaves_data() {
	QTest::addColumn<int>("level");
	for (const int level : {0, 1, 2})
		QTest::addRow("level %d", level) << level;
}

void TestSimulationRun::trainsWaitForOccupiedSectionWhileAnotherLeaves() {
	QFETCH(int, level);
	SceneModel scene = lineWithStartAtB(m_line, 3, 400.0);
	scene.signallingAreas.push_back(scene.signallingAreas[0]);
	scene.signallingAreas[0].endKm = scene.signallingAreas[1].startKm = 4.0;
	scene.signallingAreas[1].id = "area.blocks";
	scene.signallingAreas[1].level = level;
	scene.trainUnits.push_back(scene.trainUnits[0]);
	scene.trainUnits.back().id = "Long";
	scene.trainUnits.back().physical.length_m = 2500.0;
	scene.compositions.push_back({"Long", {"Long"}});
	std::vector<SceneService> services;
	for (const char* id : {"S1", "T1", "F1", "X"})
		services.push_back(*std::find_if(scene.services.begin(), scene.services.end(), [id](const SceneService& candidate) { return candidate.id == id; }));
	services[0].stops[1].dwellSeconds = 600.0;
	services[1].stops[0].plannedDepartureSeconds += 100.0;
	services[2].stops[0].plannedDepartureSeconds += 200.0;
	services[3].composition = "Long";
	scene.services = services;
	scene.settings.durationSeconds = 2000.0;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"S1", 1}, {"T1", 1}, {"F1", 1}, {"X", 1}}, 2000);
	if (run == nullptr || run->numTrains != 4)
		QFAIL("the run is not built");
	const Regional& ahead = trainOf(*run, "T1-1");
	const Regional& behind = trainOf(*run, "F1-1");
	const auto headAt = [](const Regional& train, int step) { return train.instant_spatial_position[static_cast<std::size_t>(step)]; };
	const int leaves = static_cast<int>(trainOf(*run, "S1-1").End_Time) + 1;
	QVERIFY(leaves > 900 && leaves < 1000);
	QCOMPARE_GT(headAt(ahead, leaves), 5990.0);
	QCOMPARE_GT(headAt(behind, leaves), 3990.0);
	for (int step = leaves; step < 2000 && headAt(ahead, step) - ahead.train_length < 6000.0; ++step)
		QVERIFY2(headAt(behind, step) < 4000.0, ("F1 enters the section of T1 at step " + std::to_string(step)).c_str());
	const int starts = trainOf(*run, "X-1").earliestActiveTrajectoryIndex;
	QCOMPARE_GT(starts, leaves);
	for (const Regional* train : {&ahead, &behind})
		QVERIFY2(headAt(*train, starts) < 5500.0 || headAt(*train, starts) - train->train_length >= 8000.0,
			("X starts on the sections of " + train->trainDescription).c_str());
}

// S1 ends its route at B with its tail on the section before that of B, or runs on from B and at full speed over the end of its route,
// whose last section is 100 m long. Once it has left the network all sections are free, also on a route that ends one section earlier.
void TestSimulationRun::trainThatLeavesFreesTheSectionsUnderIt_data() {
	QTest::addColumn<bool>("runsThrough");
	QTest::addColumn<double>("trainLength");
	QTest::newRow("stands at the end") << false << 2500.0;
	QTest::newRow("runs over the end, its tail past it") << true << 5.0;
	QTest::newRow("runs over the end, its tail before it") << true << 100.0;
	QTest::newRow("runs over the end, without a length") << true << 0.0;
}

void TestSimulationRun::trainThatLeavesFreesTheSectionsUnderIt() {
	QFETCH(bool, runsThrough);
	QFETCH(double, trainLength);
	SceneModel scene = movingBlockLine(m_line);
	for (SceneTrainUnit& unit : scene.trainUnits)
		unit.physical.length_m = trainLength;
	SceneService& leaving = *std::find_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "S1"; });
	if (runsThrough) {
		leaving.route = "route0";
		scene.blocks[6].lengthKm = 3.9;
		scene.blocks[7].lengthKm = 0.1;
	}
	scene.routes.push_back(
		*std::find_if(scene.routes.begin(), scene.routes.end(), [&leaving](const SceneRoute& route) { return route.id == leaving.route; }));
	scene.routes.back().id = "routeShort";
	scene.routes.back().blocks.pop_back();
	for (const int level : {0, 1, 2, 3, 4, 5}) {
		scene.signallingAreas[0].level = level;
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"S1", 1}}, 1000);
		if (run == nullptr || !trainOf(*run, "S1-1").OutOfSimulation)
			QFAIL("S1 does not leave the network");
		QCOMPARE(firstOccupiedSection(*run), std::string());
	}
}

// A train that starts at Brelidy-Plouec, a halt inside a single-track stretch of Paimpol, is due while a train of the other
// direction runs towards it in that stretch. It starts when that train has passed the halt and reached Pontrieaux_Halte, its
// next stop, and it reaches the end of its route.
void TestSimulationRun::trainStartingAtStopWaitsForSingleTrack() {
	SceneModel scene = m_passengers;
	// The demand of Paimpol lengthens the dwell of the other train at Guingamp; this test is about the single track.
	scene.passengerDemand.clear();
	SceneService reverse = *std::find_if(scene.services.begin(), scene.services.end(),
		[](const SceneService& candidate) { return candidate.id == "Guin-Paim-ALL-STOPS-1"; });
	reverse.id = reverse.operatingCode = "REV";
	reverse.route = "route1";
	reverse.hasEntryTime = false;
	reverse.stops = {{"Brelidy-Plouec", "Brelidy-Plouec.platform.1", false, true, 0.0, 2600.0, 30.0},
		{"Guingamp", "Guingamp.platform.1", false, false, 0.0, 0.0, 0.0}};
	scene.services.push_back(reverse);
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"Guin-Paim-ALL-STOPS-1", 1}, {"REV", 1}}, 4600);
	if (run == nullptr || run->numTrains != 2)
		QFAIL("the run is not built");
	const Regional& train = trainOf(*run, "REV-1");
	const double otherAtNextStop = trainOf(*run, "Guin-Paim-ALL-STOPS-1-1").StationArrivals[4];
	QCOMPARE_EQ(train.departure_time, 2570.0);
	QCOMPARE_GT(otherAtNextStop, 2570.0);
	QCOMPARE_GT(static_cast<double>(train.earliestActiveTrajectoryIndex), otherAtNextStop);
	QVERIFY(train.OutOfSimulation);
}

// The eight trains of the Paimpol timetable cross on the single track at the loops of Tregonneau_Squiffiec, Pontrieaux and
// Lancerf. The first two express trains stand at Pontrieaux together, which the timetable plans from 1570 s to 1627 s. The
// passengers lengthen the dwells of the all-stops trains, so Paim-Guin-EXPRESS-2 reaches Tregonneau_Squiffiec while
// Guin-Paim-ALL-STOPS-1 still runs towards the loop there. The express waits on the main track clear of the points of the
// loop, and every train reaches the end of its route, the last ones after the 9000 s of the case.
void TestSimulationRun::paimpolTrainsCrossOnSingleTrack() {
	SceneModel scene = m_passengers;
	scene.settings.passengerMassKg = 0.0; // keeps the times at which the trains meet
	scene.settings.durationSeconds = 11000.0;
	SceneRunSelection firstRuns;
	for (const SceneService& service : scene.services)
		firstRuns.insert({service.id, 1});
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, firstRuns, 11000);
	if (run == nullptr || run->numTrains != 8)
		QFAIL("the run is not built");
	int expressAtPontrieaux = 0;
	for (Regional& train : run->trains) {
		QVERIFY2(train.OutOfSimulation, train.trainDescription.c_str());
		const bool firstExpress = train.trainDescription == "Guin-Paim-EXPRESS-1-1" || train.trainDescription == "Paim-Guin-EXPRESS-2-1";
		// Pontrieaux lies at km 21.584.
		if (firstExpress && std::abs(train.trainXPosition(1600) - 21.584) < 0.3)
			++expressAtPontrieaux;
	}
	QCOMPARE(expressAtPontrieaux, 2);
}

// The single-track restrictions of Paimpol one block shorter at each end, as they were before they reached the switch sections
// at their ends. Such a switch section shares track with the main-track block next to it, so the zones still take that block in,
// and the eight trains reach the end of their routes. Before, Paim-Guin-EXPRESS-2 entered 32-B0 while Guin-Paim-ALL-STOPS-1
// still needed the switch section over it, and both stood there from about 2500 s to the end of the run.
void TestSimulationRun::paimpolNarrowRestrictionsCrossOnSingleTrack() {
	SceneModel scene = m_passengers;
	scene.settings.passengerMassKg = 0.0; // keeps the times at which the trains meet
	scene.settings.durationSeconds = 11000.0;
	auto shifted = [](const std::string& block, int by) {
		const std::size_t dash = block.find('-');
		return std::to_string(std::stoi(block.substr(0, dash)) + by) + block.substr(dash);
	};
	for (SceneSingleTrackRestriction& restriction : scene.singleTrackRestrictions) {
		restriction.startBlock = shifted(restriction.startBlock, 1);
		restriction.endBlock = shifted(restriction.endBlock, -1);
	}
	SceneRunSelection firstRuns;
	for (const SceneService& service : scene.services)
		firstRuns.insert({service.id, 1});
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, firstRuns, 11000);
	if (run == nullptr || run->numTrains != 8)
		QFAIL("the run is not built");
	for (const Regional& train : run->trains)
		QVERIFY2(train.OutOfSimulation, train.trainDescription.c_str());
}

// The first two runs of the eight Paimpol services, with 18.23 s per boarding and 22.24 s per alighting passenger and no
// crowding terms, so that the all-stops trains dwell long. Trains of one direction wait at a loop for the next zone while more trains
// of that direction come up behind them, and the trains that are due when the line ahead of them is full wait to enter. All
// sixteen trains reach the end of their routes. Before, trains of both directions stood in the zones on either side of
// Pontrieaux, behind the trains that waited on its loop and main track, from about 15000 s to the end of the run.
void TestSimulationRun::paimpolLongDwellsTwiceCrossOnSingleTrack() {
	SceneModel scene = m_passengers;
	scene.settings.passengerMassKg = 0.0; // keeps the times at which the trains meet
	scene.settings.durationSeconds = 30000.0;
	scene.settings.passengerDwellCoefficients = std::vector<double>{7.0, 0.32, 18.23, 0.0, 0.0, 22.24, 0.04, 0.0};
	SceneRunSelection twoRuns;
	for (const SceneService& service : scene.services) {
		twoRuns.insert({service.id, 1});
		twoRuns.insert({service.id, 2});
	}
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, twoRuns, 30000);
	if (run == nullptr || run->numTrains != 16)
		QFAIL("the run is not built");
	for (const Regional& train : run->trains)
		QVERIFY2(train.OutOfSimulation, train.trainDescription.c_str());
}

void TestSimulationRun::paimpolMovingBlockCrossesOnSingleTrack_data() {
	QTest::addColumn<int>("level");
	QTest::newRow("level 3") << 3;
	QTest::newRow("level 4") << 4;
}

// The runs of paimpolLongDwellsTwiceCrossOnSingleTrack at levels 3 and 4. All sixteen trains reach the end of their routes. Before,
// a train that waited at Guingamp on the second platform, in front of the single-track zone, reported its front the safety margin
// ahead, which locked the switch to the main track. The train that held the zone stopped at that switch, and both stood there
// from about 19500 s to the end of the run.
void TestSimulationRun::paimpolMovingBlockCrossesOnSingleTrack() {
	QFETCH(int, level);
	SceneModel scene = m_passengers;
	scene.settings.passengerMassKg = 0.0; // keeps the times at which the trains meet
	scene.settings.durationSeconds = 30000.0;
	scene.settings.passengerDwellCoefficients = std::vector<double>{7.0, 0.32, 18.23, 0.0, 0.0, 22.24, 0.04, 0.0};
	for (SceneSignallingArea& area : scene.signallingAreas)
		area.level = level;
	SceneRunSelection twoRuns;
	for (const SceneService& service : scene.services) {
		twoRuns.insert({service.id, 1});
		twoRuns.insert({service.id, 2});
	}
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, twoRuns, 30000);
	if (run == nullptr || run->numTrains != 16)
		QFAIL("the run is not built");
	for (const Regional& train : run->trains)
		QVERIFY2(train.OutOfSimulation, train.trainDescription.c_str());
}

void TestSimulationRun::trainStartingAtStopBlocksPointsUnderIt_data() {
	QTest::addColumn<int>("level");
	QTest::newRow("level 3") << 3;
	QTest::newRow("level 4") << 4;
}

// A train of 400 m that starts at Pontrieaux on route0 of Paimpol stands over the points of the loop about 340 m behind the
// platform. At levels 3 and 4 their blocking times are complete and start in the step in which the train enters.
void TestSimulationRun::trainStartingAtStopBlocksPointsUnderIt() {
	QFETCH(int, level);
	SceneModel scene = m_passengers;
	for (SceneSignallingArea& area : scene.signallingAreas)
		area.level = level;
	SceneService starting = *std::find_if(scene.services.begin(), scene.services.end(),
		[](const SceneService& candidate) { return candidate.id == "Guin-Paim-ALL-STOPS-1"; });
	starting.id = starting.operatingCode = "START";
	starting.route = "route0";
	starting.hasEntryTime = false;
	starting.stops = {{"Pontrieaux", "Pontrieaux.platform.2", false, true, 0.0, 600.0, 60.0},
		{"Paimpol", "", false, false, 0.0, 0.0, 0.0}};
	scene.services.push_back(starting);
	for (SceneTrainUnit& unit : scene.trainUnits)
		unit.physical.length_m = 400.0;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"START", 1}}, 2500);
	if (run == nullptr || run->numTrains != 1)
		QFAIL("the run is not built");
	Regional& train = run->trains[0];
	QCOMPARE_EQ(train.earliestActiveTrajectoryIndex, 540);
	train.ComputeBlockingTimesInMixedSignallingAreas(5, 3, 0.5, 50, 0, 0);
	const double head = train.Start_Node_X * 1000;
	int under = 0;
	for (int index = 0; index < train.N_BlockSections; ++index) {
		const BlockingTimes& time = train.BlockTime[index];
		if (time.PosStart <= head - train.train_length || time.PosStart > head)
			continue;
		++under;
		QVERIFY2(time.IsComplete, time.BlockID.c_str());
		QCOMPARE_EQ(time.StartOccTime, 540.0);
	}
	QCOMPARE_EQ(under, 2);
}

void TestSimulationRun::trainStartingAtStopBlocksSectionsUnderIt_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<double>("trainLength");
	QTest::addColumn<int>("sectionsUnder");
	QTest::newRow("level 0, tail one section behind") << 0 << 2500.0 << 1;
	QTest::newRow("level 2, tail one section behind") << 2 << 2500.0 << 1;
	QTest::newRow("level 0, tail in the section of the stop") << 0 << 1500.0 << 0;
}

// The line has sections of 2 km and B ends the section 3-B0. A train of 2500 m that starts at B has its tail in the section
// 2-B0 behind that of the stop, which it occupies from the step of entry until the tail has left it. A train of 1500 m
// has nothing behind the section of the stop. The sections that the train never touches stay incomplete.
void TestSimulationRun::trainStartingAtStopBlocksSectionsUnderIt() {
	QFETCH(int, level);
	QFETCH(double, trainLength);
	QFETCH(int, sectionsUnder);
	SceneModel scene = lineWithStartAtB(m_line, level, 400.0);
	for (SceneTrainUnit& unit : scene.trainUnits)
		unit.physical.length_m = trainLength;
	scene.settings.durationSeconds = 2500.0;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"X", 1}}, 2500);
	if (run == nullptr || run->numTrains != 1)
		QFAIL("the run is not built");
	Regional& train = run->trains[0];
	QCOMPARE_EQ(train.earliestActiveTrajectoryIndex, 370);
	train.ComputeBlockingTimesInMixedSignallingAreas(5, 3, 0.5, 50, 0, 0);
	const double head = train.Start_Node_X * 1000;
	int under = 0;
	for (int index = 0; index < train.N_BlockSections; ++index) {
		const BlockingTimes& time = train.BlockTime[index];
		if (time.PosEnd > head || time.PosEnd <= head - train.train_length || time.PosStart > head)
			continue;
		if (time.BlockID == "@3-B0@")
			continue;
		++under;
		QVERIFY2(time.IsComplete, time.BlockID.c_str());
		QCOMPARE_EQ(time.StartOccTime, 370.0);
		QCOMPARE_EQ(time.StartRunTime, 370);
		QCOMPARE_EQ(time.EndRunTime, 370);
		QCOMPARE_GT(time.EndOccTime, time.EndClearTime);
		QCOMPARE_GT(time.EndClearTime, 370);
	}
	QCOMPARE_EQ(under, sectionsUnder);
	QVERIFY(train.N_BlockTimeComplete == 5 + sectionsUnder);
}

void TestSimulationRun::blockingTimesTakeAuthorityMarginOfCase_data() {
	QTest::addColumn<int>("level");
	QTest::newRow("level 3") << 3;
	QTest::newRow("level 4") << 4;
}

// A train that runs alone runs in the same way whatever the authority margin of the case is. With a larger margin it has to brake
// earlier for the points and platforms ahead, so their blocking times start earlier and none starts later.
void TestSimulationRun::blockingTimesTakeAuthorityMarginOfCase() {
	QFETCH(int, level);
	SceneModel scene = m_passengers;
	for (SceneSignallingArea& area : scene.signallingAreas)
		area.level = level;
	std::vector<std::vector<double>> starts;
	for (const double margin : {50.0, 450.0}) {
		scene.settings.endOfAuthorityMarginM = margin;
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"Guin-Paim-ALL-STOPS-1", 1}}, 3000);
		if (run == nullptr || run->numTrains != 1)
			QFAIL("the run is not built");
		QTemporaryDir output;
		const std::filesystem::path outputFolder = output.path().toStdString();
		std::filesystem::create_directories(outputFolder / "TrainTrajectories");
		std::filesystem::create_directories(outputFolder / "PassengerStatus");
		run->settings.OutputMainFolder = outputFolder.string();
		CoutSilencer silencer;
		QVERIFY(runSimulationPostprocessing(*run, [] { return false; }));
		const Regional& train = run->trains[0];
		starts.emplace_back();
		for (int index = 0; index < train.N_BlockSections; ++index)
			if (train.BlockTime[index].IsComplete)
				starts.back().push_back(train.BlockTime[index].StartOccTime);
	}
	QCOMPARE_GT(starts[0].size(), std::size_t(1));
	QCOMPARE(starts[1].size(), starts[0].size());
	int earlier = 0;
	for (std::size_t index = 0; index < starts[0].size(); ++index) {
		QCOMPARE_LE(starts[1][index], starts[0][index]);
		earlier += starts[1][index] < starts[0][index] ? 1 : 0;
	}
	QCOMPARE_GT(earlier, 0);
}

// The first step in which the two trains overlap, or -1 when they never do.
int firstOverlap(const Regional& one, const Regional& two, int steps) {
	for (int t = std::max({one.earliestActiveTrajectoryIndex, two.earliestActiveTrajectoryIndex, 0}); t < steps; ++t) {
		if (one.earliestActiveTrajectoryIndex < 0 || two.earliestActiveTrajectoryIndex < 0 || (one.OutOfSimulation && t > one.End_Time)
			|| (two.OutOfSimulation && t > two.End_Time))
			continue;
		const double a = one.instant_spatial_position[t], b = two.instant_spatial_position[t];
		if ((a >= b ? a - one.train_length - b : b - two.train_length - a) < 0)
			return t;
	}
	return -1;
}

void TestSimulationRun::entryWaitsForTrainThatCannotStop_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<QString>("start");
	QTest::addColumn<double>("due");
	QTest::addColumn<bool>("onTime");
	// T1 runs at 130 km/h and is 800 m before 6 km at 230 s and 440 m at 240 s. X starts at B (8 km) or enters at 6 km where its
	// route starts, so T1 has to stop before 6 km at the fixed-block levels and behind the tail of X at level 3.
	QTest::newRow("level 0, at B, T1 can stop") << 0 << "B" << 230.0 << true;
	QTest::newRow("level 0, at B, T1 cannot stop") << 0 << "B" << 240.0 << false;
	QTest::newRow("level 5, at B, T1 cannot stop") << 5 << "B" << 240.0 << false;
	QTest::newRow("level 3, at B, T1 stops behind X") << 3 << "B" << 240.0 << true;
	QTest::newRow("level 0, route at 6 km, T1 cannot stop") << 0 << "3-B0" << 240.0 << false;
	QTest::newRow("level 3, route at 6 km, T1 cannot stop") << 3 << "3-B0" << 240.0 << false;
	// T1 stands at B, at the end of the section before 8 km, from 331 s to 660 s, and leaves it in step 661. A train of a route
	// that starts at 8 km would stand on it. A train that starts at D, at 10 km, waits for it at level 0, because T1 can leave
	// B in the step in which that train would enter. At level 3 its tail is far enough ahead of B.
	QTest::newRow("level 0, route at 8 km, T1 under X") << 0 << "4-B0" << 400.0 << false;
	QTest::newRow("level 0, at D, T1 stands") << 0 << "D" << 400.0 << false;
	QTest::newRow("level 0, at D, T1 leaves B") << 0 << "D" << 661.0 << false;
	QTest::newRow("level 3, at D, T1 leaves B") << 3 << "D" << 661.0 << true;
}

// X, a copy of T1, starts at a stop (B or D) or enters where its route starts (at the start of a block). It waits while T1 is
// under it, or runs and is too close to stop in front of it, and enters on time otherwise. The two trains never overlap.
void TestSimulationRun::entryWaitsForTrainThatCannotStop() {
	QFETCH(int, level);
	QFETCH(QString, start);
	QFETCH(double, due);
	QFETCH(bool, onTime);
	SceneModel scene = lineWithStartAtB(m_line, level, due + 300.0);
	SceneService& entering = scene.services.back();
	entering.stops[0].dwellSeconds = 300.0;
	if (start == "D") {
		SceneStation station;
		station.id = station.name = "D";
		station.platforms = {{"D.platform.1", {"B0.node.6"}}};
		scene.stations.push_back(station);
		entering.stops[0].stationId = "D";
		entering.stops[0].platformId = "D.platform.1";
	} else if (start != "B") {
		SceneRoute midway;
		midway.id = "routeMidway";
		for (int block = start.left(1).toInt(); block < 8; ++block)
			midway.blocks.push_back(std::to_string(block) + "-B0");
		scene.routes.push_back(midway);
		entering.route = midway.id;
		entering.hasEntryTime = true;
		entering.entryTimeSeconds = due;
		entering.stops.erase(entering.stops.begin());
	}
	const int steps = 1500;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}, {"X", 1}}, steps);
	if (run == nullptr || run->numTrains != 2)
		QFAIL("the run is not built");
	const Regional& train = trainOf(*run, "X-1");
	QCOMPARE_EQ(train.departure_time, due);
	if (onTime)
		QCOMPARE_EQ(train.earliestActiveTrajectoryIndex, static_cast<int>(due));
	else
		QCOMPARE_GT(train.earliestActiveTrajectoryIndex, static_cast<int>(due));
	QCOMPARE_EQ(firstOverlap(train, trainOf(*run, "T1-1"), steps), -1);
}

namespace {
// The line with T1 standing at B for its dwell of 30 s and no planned departure, and with a minimum dwell of `minimum` seconds
// at B for a crew change; 0 gives B no minimum dwell. Nobody boards or alights: the line has no passengers.
SceneModel lineWithMinimumDwellAtB(const SceneModel& line, int minimum) {
	SceneModel scene = line;
	SceneStation& station = *std::find_if(scene.stations.begin(), scene.stations.end(),
		[](const SceneStation& candidate) { return candidate.id == "B"; });
	station.hasMinimumDwell = minimum > 0;
	station.minimumDwellSeconds = minimum;
	station.minimumDwellReason = "crew change";
	SceneStop& stop = scene.services[0].stops[1];
	stop.dwellSeconds = 30.0;
	stop.hasPlannedDeparture = false;
	return scene;
}

// The seconds that T1 stood at B.
double standAtB(const SimulationRun& run) {
	const Regional& train = trainOf(run, "T1-1");
	return train.StationDepartures[1] - train.StationStandStarts[1];
}
} // namespace

// A train that calls at a station with a minimum dwell of 300 s stands there at least 300 s, although its stop has a dwell of
// 30 s and nobody boards or alights. Without the minimum it stands the 30 s of its stop.
void TestSimulationRun::callStandsStationMinimumDwell() {
	const std::unique_ptr<SimulationRun> plain = steppedRun(lineWithMinimumDwellAtB(m_line, 0), {{"T1", 1}}, 1500);
	const std::unique_ptr<SimulationRun> run = steppedRun(lineWithMinimumDwellAtB(m_line, 300), {{"T1", 1}}, 1500);
	if (plain == nullptr || run == nullptr)
		QFAIL("the runs are not built");
	QVERIFY2(trainOf(*run, "T1-1").StationDepartures[1] > 0.0, "T1 leaves B within the run");
	QCOMPARE_LT(standAtB(*plain), 60.0);
	QCOMPARE_GE(standAtB(*run), 300.0);
	QCOMPARE_LT(standAtB(*run), 302.0);
}

// A train that passes the station without calling there is not affected: P1, T1 without its stop at B, reaches C at the same time
// with and without the minimum dwell at B.
void TestSimulationRun::passingTrainKeepsItsTimesAtStationWithMinimumDwell() {
	const auto passing = [this](int minimum) {
		SceneModel scene = lineWithMinimumDwellAtB(m_line, minimum);
		SceneService service = scene.services[0];
		service.id = service.operatingCode = "P1";
		service.stops.erase(service.stops.begin() + 1);
		scene.services.push_back(service);
		return steppedRun(scene, {{"P1", 1}}, 1500);
	};
	const std::unique_ptr<SimulationRun> plain = passing(0);
	const std::unique_ptr<SimulationRun> run = passing(300);
	if (plain == nullptr || run == nullptr)
		QFAIL("the runs are not built");
	const Regional& passed = trainOf(*run, "P1-1");
	QCOMPARE(passed.numStations, 2);
	QVERIFY2(passed.StationArrivals[1] > 0.0, "P1 reaches C within the run");
	QCOMPARE_EQ(passed.StationArrivals[1], trainOf(*plain, "P1-1").StationArrivals[1]);
}

// Dwell control does not shorten the dwell of a late train below the minimum dwell of the station: T1 arrives at B about 130 s
// later than planned, beyond the late threshold of 60 s, and still stands 300 s.
void TestSimulationRun::dwellControlKeepsStationMinimumDwell() {
	SceneModel scene = lineWithMinimumDwellAtB(m_line, 300);
	scene.settings.dwellControl = true;
	SceneStop& stop = scene.services[0].stops[1];
	stop.plannedArrivalSeconds = 200.0;
	stop.hasPlannedDeparture = true;
	stop.plannedDepartureSeconds = 230.0;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}}, 1500);
	if (run == nullptr)
		QFAIL("the run is not built");
	QVERIFY(run->settings.dwellControl);
	QCOMPARE_GT(trainOf(*run, "T1-1").StationStandStarts[1] - stop.plannedArrivalSeconds, 60.0);
	QCOMPARE_GE(standAtB(*run), 300.0);
}

// F2 is ready to leave B 60 s after T1, less than the 160 s that dwell control keeps of the 200 s planned between them. With B in
// the list it is held there for the longest hold of 60 s, which its planned departure does not cover because it is late. With C in
// the list, which has the same name as B, it is not held at B.
void TestSimulationRun::dwellControlTellsStationsOfOneNameApart() {
	SceneModel scene = m_line;
	scene.settings.dwellControl = true;
	scene.stations[1].name = scene.stations[2].name = "Central";
	SceneStop& ahead = scene.services[0].stops[1];
	ahead.plannedArrivalSeconds = 140.0;
	ahead.plannedDepartureSeconds = 200.0;
	SceneStop& behind = scene.services[2].stops[1];
	behind.plannedArrivalSeconds = 340.0;
	behind.plannedDepartureSeconds = 400.0;
	const auto heldAtB = [&scene](const char* station) {
		scene.settings.dwellControlStations = {station};
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}, {"F2", 1}}, 1000);
		return run == nullptr ? -1.0 : trainOf(*run, "F2-1").StationDwellControlSeconds[1];
	};
	QCOMPARE_EQ(heldAtB("B"), 60.0);
	QCOMPARE_EQ(heldAtB("C"), 0.0);
}

QTEST_GUILESS_MAIN(TestSimulationRun)
// A platform counts the passengers who wait on it and lists the first kGuiPlatformPassengerIcons of them. A passenger who
// has left the network there is no longer on the platform, at whatever time the run starts.
void TestSimulationRun::platformListsAtMostFiftyPassengers() {
	const auto make = [](int waiting, int exited, int exitedElsewhere, int start = 0) {
		auto run = std::make_unique<SimulationRun>();
		run->settings.startingSimulationTime = start;
		run->platforms.resize(2);
		for (int i = 0; i < 2; ++i) {
			StationPlatform& platform = *std::next(run->platforms.begin(), i);
			platform.StationID = "S";
			platform.ID = i == 0 ? "P0" : "P1";
		}
		const int total = waiting + exited + exitedElsewhere;
		for (int i = 0; i < total; ++i) {
			Passenger passenger;
			passenger.ID = "p" + std::to_string(i);
			if (i < waiting) {
				passenger.IsIntheNetwork = true;
				passenger.CurrentStatus = PassengerStatus::OnPlatform;
				passenger.Current_Train_To_Wait = "T" + std::to_string(i % 3);
				Journey journey;
				journey.ID = "J1";
				journey.Arr_Station_ID = i % 4 == 0 ? "North" : "South";
				passenger.Journeys.push_back(journey);
				passenger.current_JourneyID = journey.ID;
				run->platforms.front().Current_List_Pax_On_Platform.push_back({passenger.ID, 0.0});
			} else {
				passenger.TimeExitedTheNetwork = start + 100;
				passenger.StationExitedTheNetworkID = "S";
				passenger.PlatformExitedTheNetworkID = i < waiting + exited ? "P0" : "P1";
			}
			run->passengers.push_back(passenger);
		}
		run->numPassengers = total;
		run->passengerIndex.build(run->passengers);
		return run;
	};
	const auto ids = [](const GuiPlatformState& platform) {
		std::vector<std::string> result;
		for (const GuiPassengerState& passenger : platform.passengers) result.push_back(passenger.id);
		return result;
	};
	const auto range = [](int from, int to) {
		std::vector<std::string> result;
		for (int i = from; i < to; ++i) result.push_back("p" + std::to_string(i));
		return result;
	};

	// More waiting passengers than the list holds: the first 50 in order, all counted.
	auto crowded = make(60, 3, 2);
	GuiSimulationSnapshot snapshot = buildGuiSimulationSnapshot(*crowded, 102);
	QCOMPARE(snapshot.platforms.size(), std::size_t(2));
	QCOMPARE(snapshot.platforms[0].passengerCount, 60);
	QCOMPARE(ids(snapshot.platforms[0]), range(0, 50));
	QCOMPARE(snapshot.platforms[0].passengers[7].status, std::string("OnPlatform"));
	QCOMPARE(snapshot.platforms[0].passengers[7].nextTrain, std::string("T1"));
	// The destinations count all 60 who wait, not only the 50 listed: 15 go north, 45 south.
	QCOMPARE(snapshot.platforms[0].destinations.size(), std::size_t(2));
	QCOMPARE(snapshot.platforms[0].destinations[0].destination, std::string("South"));
	QCOMPARE(snapshot.platforms[0].destinations[0].count, 45);
	QCOMPARE(snapshot.platforms[0].destinations[1].destination, std::string("North"));
	QCOMPARE(snapshot.platforms[0].destinations[1].count, 15);
	QVERIFY(snapshot.platforms[1].destinations.empty());
	// Nobody waits on the other platform: the two who left the network there two seconds ago are gone.
	QCOMPARE(snapshot.platforms[1].passengerCount, 0);
	QVERIFY(snapshot.platforms[1].passengers.empty());

	// Fewer than the list holds: all of them, without the five who left there.
	auto fewer = make(48, 5, 0);
	snapshot = buildGuiSimulationSnapshot(*fewer, 100);
	QCOMPARE(snapshot.platforms[0].passengerCount, 48);
	QCOMPARE(ids(snapshot.platforms[0]), range(0, 48));

	// The same in a run that starts at 07:00, at the step in which they left and at the step with the number of that time.
	constexpr int kStart = 7 * 3600;
	auto morning = make(48, 5, 0, kStart);
	for (const int step : {100, 102, kStart + 100, kStart + 102}) {
		snapshot = buildGuiSimulationSnapshot(*morning, step);
		QCOMPARE(snapshot.platforms[0].passengerCount, 48);
		QCOMPARE(ids(snapshot.platforms[0]), range(0, 48));
	}
}

// Without the passenger GUI the run keeps no platform lists. The count of a platform then comes from the passenger flow,
// which counts the waiting passengers in every mode, as a headless run with the live stream needs.
void TestSimulationRun::platformCountsWaitingWithoutPassengerGui() {
	auto run = std::make_unique<SimulationRun>();
	run->platforms.resize(1);
	run->platforms.front().StationID = "S";
	run->platforms.front().ID = "P0";
	for (int i = 0; i < 7; ++i) {
		Passenger passenger;
		passenger.ID = "p" + std::to_string(i);
		passenger.IsIntheNetwork = true;
		passenger.CurrentStatus = PassengerStatus::OnPlatform;
		passenger.Current_WaitingStationID = "S";
		passenger.Current_WaitingStationPlatformID = "P0";
		passenger.Current_Train_To_Wait = "T0";
		run->passengers.push_back(passenger);
	}
	run->numPassengers = 7;
	run->passengerIndex.build(run->passengers);
	run->passengerFlow.build(run->passengers);
	QVERIFY(!run->settings.PAX_GUI);
	QVERIFY(run->platforms.front().Current_List_Pax_On_Platform.empty());
	const GuiSimulationSnapshot snapshot = buildGuiSimulationSnapshot(*run, 10);
	QCOMPARE(snapshot.platforms.size(), std::size_t(1));
	QCOMPARE(snapshot.platforms[0].passengerCount, 7);
}

// Routes can use a section only as a part of a section at a switch. When such a section is closed, a snapshot lists it at
// every step of the run, because the replay starts again at a step with another number of sections.
void TestSimulationRun::snapshotListsClosedSectionAtEveryStep() {
	SimulationIncident closure;
	closure.id = "close";
	closure.type = IncidentType::TrackClosure;
	closure.startSeconds = 3.0;
	closure.endSeconds = 8.0;
	closure.hasEndSeconds = true;
	closure.resolvedSectionIDs = {"8-T0"};
	auto run = std::make_unique<SimulationRun>();
	run->incidents = {closure};
	for (int step = 0; step < 12; ++step) {
		const GuiSimulationSnapshot snapshot = buildGuiSimulationSnapshot(*run, step);
		QCOMPARE(snapshot.sectionStates.size(), std::size_t(1));
		QCOMPARE(snapshot.sectionStates[0].sectionId, std::string("8-T0"));
		QCOMPARE(snapshot.sectionStates[0].blocked, step >= 3 && step <= 8);
	}
}

// Closing plain block 8-T0 at level 4 must also close the switch section over it so a train on route0
// (which traverses @8-T0@-2.100000/@0-T1@-2.135000 rather than plain 8-T0) stops before the switch
// during the closure and continues after it ends.
void TestSimulationRun::level4StopsBeforeSwitchSectionOfClosedPlainBlock() {
	SceneLoadResult loaded = loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/crossovers");
	QVERIFY2(!hasErrors(loaded.diagnostics), "crossovers fixture loads");
	SceneModel scene = std::move(loaded.scene);
	scene.settings.durationSeconds = 1200.0;
	SceneSignallingArea area;
	area.id = "area.l4";
	area.startKm = 0.0;
	area.endKm = 20.0;
	area.level = 4;
	scene.signallingAreas = {area};

	SceneIncident closure;
	closure.id = "close-8-t0";
	closure.type = IncidentType::TrackClosure;
	closure.sections = {"8-T0"};
	closure.startSeconds = 0.0;
	closure.endSeconds = 400.0;
	closure.hasEndSeconds = true;
	if (scene.scenarios.empty()) {
		SceneScenario baseline;
		baseline.id = "baseline";
		baseline.name = "Baseline";
		scene.scenarios.push_back(std::move(baseline));
	}
	scene.defaultScenarioId = scene.scenarios.front().id;
	scene.scenarios.front().incidents = {closure};

	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"F1", 1}}, 1200);
	if (run == nullptr || run->numTrains != 1)
		QFAIL("the run is not built");
	const Regional& train = run->trains[0];
	const Route& route = run->infra.routes[train.indexOfRoute];
	int switchIndex = -1;
	for (int b = 0; b < route.N_Block_Sections; ++b) {
		if (route.sequence_of_block_sections[b].ID.find("@8-T0@-") != std::string::npos) {
			switchIndex = b;
			break;
		}
	}
	QVERIFY2(switchIndex > 0, "route0 contains the switch section over 8-T0");
	const double switchEntryM = route.sequence_of_block_sections[switchIndex].start_node.X * 1000.0;
	QVERIFY2(train.earliestActiveTrajectoryIndex >= 0, "F1 entered the network");
	for (int t = train.earliestActiveTrajectoryIndex; t <= 400 && t < static_cast<int>(train.instant_spatial_position.size()); ++t) {
		QVERIFY2(train.instant_spatial_position[t] <= switchEntryM + 1.0,
			("F1 entered closed switch section at t=" + std::to_string(t) + " pos="
				+ std::to_string(train.instant_spatial_position[t]) + " > " + std::to_string(switchEntryM))
				.c_str());
	}
	QVERIFY2(train.OutOfSimulation, "F1 completes its run after the closure ends");
	QVERIFY2(std::find(train.directIncidentIds.begin(), train.directIncidentIds.end(), "close-8-t0")
			!= train.directIncidentIds.end(),
		"F1 records direct evidence of the track closure");
}

// A closed block closes the switch sections over it, a closed switch section closes only itself, and the run stages the
// same set as the editor preview resolves.
void TestSimulationRun::closedTrackWidensFromBlocksToSwitchSectionsOnly() {
	SceneLoadResult loaded = loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/crossovers");
	QVERIFY2(!hasErrors(loaded.diagnostics), "crossovers fixture loads");
	SceneModel scene = std::move(loaded.scene);
	const SceneSectionInventory inventory = buildSceneSectionInventory(scene);
	std::string switchId;
	for (const SceneSectionDescriptor& section : inventory.sections)
		if (section.connectionDerived && section.sourceConnectionId == "connection.1")
			switchId = section.id;
	QVERIFY2(!switchId.empty(), "connection.1 has a switch section");

	SceneIncident closure;
	closure.id = "close";
	closure.type = IncidentType::TrackClosure;
	closure.startSeconds = 0.0;
	closure.endSeconds = 400.0;
	closure.hasEndSeconds = true;
	if (scene.scenarios.empty()) {
		SceneScenario baseline;
		baseline.id = "baseline";
		baseline.name = "Baseline";
		scene.scenarios.push_back(std::move(baseline));
	}
	scene.defaultScenarioId = scene.scenarios.front().id;
	const auto stagedSections = [&scene](const SceneIncident& incident) {
		scene.scenarios.front().incidents = {incident};
		SimulationRun run;
		if (hasErrors(buildInfrastructureAndSignallingFromScene(run, scene))
			|| hasErrors(buildOperationsFromScene(run, scene, scene.defaultScenarioId)) || run.incidents.size() != 1)
			return std::vector<std::string>{"not staged"};
		return run.incidents.front().resolvedSectionIDs;
	};

	closure.sections = {"8-T0"};
	const SceneTrackClosureResolution block = resolveClosedTrackSections(scene, inventory, closure);
	QCOMPARE(block.status, SceneTrackClosureStatus::Resolved);
	QCOMPARE(block.sectionIds, std::vector<std::string>({"@8-T0@", switchId}));
	QCOMPARE(stagedSections(closure), block.sectionIds);

	closure.sections = {switchId};
	const SceneTrackClosureResolution crossover = resolveClosedTrackSections(scene, inventory, closure);
	QCOMPARE(crossover.status, SceneTrackClosureStatus::Resolved);
	QCOMPARE(crossover.sectionIds, std::vector<std::string>({switchId}));
	QCOMPARE(stagedSections(closure), crossover.sectionIds);
}

namespace {
// The line with a speed restriction "slow-6" of 40 km/h on 6-B0, from 12 to 14 km, from start to end.
SceneModel lineWithSpeedRestriction(const SceneModel& line, double start, double end) {
	SceneModel scene = movingBlockLine(line);
	scene.signallingAreas[0].level = 0;
	SceneIncident restriction;
	restriction.id = "slow-6";
	restriction.type = IncidentType::SpeedRestriction;
	restriction.sections = {"6-B0"};
	restriction.startSeconds = start;
	restriction.endSeconds = end;
	restriction.hasEndSeconds = true;
	restriction.maxSpeedKmh = 40.0;
	scene.scenarios.front().incidents = {restriction};
	return scene;
}
} // namespace

// T1 runs from B at 660 s at up to 130 km/h. Under a restriction of 40 km/h on 6-B0 for the whole run it brakes to 40 km/h
// before its head enters the section, keeps to it until its tail has left it, then speeds up again, and reaches C later.
void TestSimulationRun::speedRestrictionHoldsFromHeadToTail() {
	const std::unique_ptr<SimulationRun> unrestricted = steppedRun(lineWithSpeedRestriction(m_line, 0.0, 1.0), {{"T1", 1}}, 1500);
	const std::unique_ptr<SimulationRun> run = steppedRun(lineWithSpeedRestriction(m_line, 0.0, 1500.0), {{"T1", 1}}, 1500);
	if (unrestricted == nullptr || run == nullptr || run->numTrains != 1)
		QFAIL("the runs are not built");
	const Regional& train = run->trains[0];
	const Route& route = run->infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
	QCOMPARE(route.speedRestrictions.size(), std::size_t(1));
	const RouteSpeedRestriction& restriction = route.speedRestrictions.front();
	QCOMPARE(route.sequence_of_block_sections[static_cast<std::size_t>(restriction.section)].ID, std::string("@6-B0@"));
	QCOMPARE(restriction.entryM, 12000.0);
	QCOMPARE(restriction.exitM, 14000.0);

	const double limit = 40.0 / 3.6;
	double fastestInside = 0.0;
	double fastestAfter = 0.0;
	bool heldPastExit = false;
	for (int t = 661; t < 1500; ++t) {
		const double head = train.instant_spatial_position[t];
		const double speed = train.instant_train_speed[t];
		if (head >= restriction.entryM && head - train.train_length < restriction.exitM) {
			fastestInside = std::max(fastestInside, speed);
			heldPastExit = heldPastExit || head > restriction.exitM;
		} else if (head >= restriction.exitM) {
			fastestAfter = std::max(fastestAfter, speed);
		}
	}
	QVERIFY2(fastestInside <= limit + 1e-9, std::to_string(fastestInside).c_str());
	QVERIFY2(fastestInside > limit - 0.01, "T1 runs at the limit in the section");
	QVERIFY2(heldPastExit, "T1 keeps the limit while its tail is in the section");
	QVERIFY2(fastestAfter > limit + 5.0, "T1 speeds up once its tail has left the section");
	QVERIFY(train.StationArrivals[2] > unrestricted->trains[0].StationArrivals[2] + 60.0);
	QCOMPARE(train.directIncidentIds, std::vector<std::string>({"slow-6"}));
	QVERIFY(unrestricted->trains[0].directIncidentIds.empty());
}

// A restriction that starts while T1 runs through 6-B0 at line speed applies from that step: T1 cannot reach 40 km/h before it
// is in the section, so it brakes there at its usual deceleration, without a jump in speed, and keeps to the limit once it has
// reached it.
void TestSimulationRun::speedRestrictionStartingAheadOfTrainBrakesItAsUsual() {
	const std::unique_ptr<SimulationRun> unrestricted = steppedRun(lineWithSpeedRestriction(m_line, 0.0, 1.0), {{"T1", 1}}, 1500);
	if (unrestricted == nullptr)
		QFAIL("the run is not built");
	const Regional& baseline = unrestricted->trains[0];
	int start = 661;
	while (start < 1500 && baseline.instant_spatial_position[start] < 12400.0)
		++start;
	QVERIFY(start < 1500);
	QVERIFY(baseline.instant_train_speed[start] > 35.0);
	const std::unique_ptr<SimulationRun> run = steppedRun(lineWithSpeedRestriction(m_line, start, 1500.0), {{"T1", 1}}, 1500);
	if (run == nullptr)
		QFAIL("the run is not built");
	const Regional& train = run->trains[0];
	QCOMPARE(train.instant_spatial_position[start - 1], baseline.instant_spatial_position[start - 1]);
	const double limit = 40.0 / 3.6;
	bool reached = false;
	for (int t = start; t < 1500; ++t) {
		const double head = train.instant_spatial_position[t];
		if (head - train.train_length >= 14000.0)
			break;
		const double speed = train.instant_train_speed[t];
		QVERIFY2(train.instant_train_speed[t - 1] - speed <= 1.0, ("T1 brakes too hard at t=" + std::to_string(t)).c_str());
		if (reached)
			QVERIFY2(speed <= limit + 1e-9, ("T1 runs above the limit at t=" + std::to_string(t)).c_str());
		reached = reached || speed <= limit;
	}
	QVERIFY2(reached, "T1 reaches the limit before its tail leaves the section");
	QVERIFY(train.instant_train_speed[start + 5] < baseline.instant_train_speed[start + 5] - 2.0);
}

// A restriction starts on the last 300 m before B while T1 brakes for B, too late to run in at 28 km/h. T1 brakes no harder than its
// brakes allow, also in the step in which it comes into the section and brakes for B again, and stands at B.
void TestSimulationRun::speedRestrictionStartingBeforeStopBrakesTrainAsUsual() {
	SceneModel scene = lineWithSpeedRestriction(m_line, 300.0, 600.0);
	scene.services = {scene.services[0]};
	scene.blocks[3].lengthKm = 1.7;
	scene.blocks[4].lengthKm = 2.3;
	SceneIncident& restriction = scene.scenarios.front().incidents.front();
	restriction.sections = {"4-B0"};
	restriction.maxSpeedKmh = 28.0;
	const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}}, 400);
	if (run == nullptr)
		QFAIL("the run is not built");
	const Regional& train = run->trains[0];
	const int start = 300;
	double fastestInside = 0.0;
	for (int t = start; t < 400; ++t) {
		if (train.instant_spatial_position[t] > 7700.0)
			fastestInside = std::max(fastestInside, train.instant_train_speed[t]);
		QVERIFY2(train.instant_train_speed[t - 1] - train.instant_train_speed[t] <= 1.0, ("T1 brakes too hard at t=" + std::to_string(t)).c_str());
	}
	QCOMPARE_LT(train.instant_spatial_position[start], 7700.0);
	QCOMPARE_GT(fastestInside, 28.0 / 3.6 + 1.0);
	QVERIFY(train.StationStandStarts[1] > 0.0);
}

// Two restrictions on 6-B0, of 80 km/h and then 40 km/h: the lower one governs T1 and is its only direct incident, in either order.
void TestSimulationRun::lowestSpeedRestrictionIsRecorded() {
	for (const bool lowerFirst : {false, true}) {
		SceneModel scene = lineWithSpeedRestriction(m_line, 0.0, 1500.0);
		SceneIncident looser = scene.scenarios.front().incidents.front();
		looser.id = "slow-80";
		looser.maxSpeedKmh = 80.0;
		std::vector<SceneIncident>& incidents = scene.scenarios.front().incidents;
		incidents.insert(lowerFirst ? incidents.end() : incidents.begin(), looser);
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {{"T1", 1}}, 1500);
		if (run == nullptr)
			QFAIL("the run is not built");
		QCOMPARE(run->trains[0].directIncidentIds, std::vector<std::string>({"slow-6"}));
	}
}

namespace {
/// A service on routeId that enters at entrySeconds, leaves fromStation at depSeconds and ends at toStation, without dwell times.
SceneService stubService(const std::string& id, const std::string& routeId, double entrySeconds, const std::string& fromStation,
	double depSeconds, const std::string& toStation, double arrSeconds) {
	SceneService service;
	service.id = id;
	service.operatingCode = id;
	service.composition = "SLT_Sprinter";
	service.route = routeId;
	service.hasEntryTime = true;
	service.entryTimeSeconds = entrySeconds;
	SceneStop start;
	start.stationId = fromStation;
	start.platformId = fromStation + ".platform.1";
	start.dwellSeconds = 0.0;
	start.hasPlannedDeparture = true;
	start.plannedDepartureSeconds = depSeconds;
	SceneStop end;
	end.stationId = toStation;
	end.platformId = toStation + ".platform.1";
	end.dwellSeconds = 0.0;
	end.hasPlannedArrival = true;
	end.plannedArrivalSeconds = arrSeconds;
	service.stops = {start, end};
	return service;
}

/// Gives scene one network-wide signalling area of level up to endKm and only a baseline scenario.
void setStubLevelAndBaseline(SceneModel& scene, int level, double endKm) {
	scene.settings.durationSeconds = 1500.0;
	SceneSignallingArea area;
	area.id = "area-stub";
	area.startKm = 0.0;
	area.endKm = endKm;
	area.level = level;
	scene.signallingAreas = {area};
	SceneScenario baseline;
	baseline.id = "baseline";
	baseline.name = "Baseline";
	scene.scenarios = {baseline};
	scene.defaultScenarioId = "baseline";
}

/// Builds a stub terminal scene from fixtures/scenes/line at the given signalling level:
// routeStubIn runs 4-B0 -> 5-B0 -> 6-B0 -> 7-B0 into stub 7-B0 (C), and routeStubOut runs 7-B0 -> 6-B0 -> 5-B0 -> 4-B0 out.
SceneModel stubTerminalScene(const SceneModel& line, int level, bool withRestriction) {
	SceneModel scene = line;
	setStubLevelAndBaseline(scene, level, 16.0);
	SceneRoute inRoute;
	inRoute.id = "routeStubIn";
	inRoute.blocks = {"4-B0", "5-B0", "6-B0", "7-B0"};
	SceneRoute outRoute;
	outRoute.id = "routeStubOut";
	outRoute.blocks = {"7-B0", "6-B0", "5-B0", "4-B0"};
	scene.routes = {inRoute, outRoute};
	scene.signals.clear();
	scene.singleTrackRestrictions.clear();
	if (withRestriction) {
		SceneSingleTrackRestriction restriction;
		restriction.startBlock = "6-B0";
		restriction.endBlock = "7-B0";
		restriction.protectedStartBlock = "5-B0";
		restriction.protectedEndBlock = "7-B0";
		scene.singleTrackRestrictions.push_back(restriction);
	}
	scene.services = {
		stubService("Arr", "routeStubIn", 60.0, "B", 120.0, "C", 370.0),
		stubService("Dep", "routeStubOut", 180.0, "C", 240.0, "B", 490.0),
	};
	return scene;
}
} // namespace

void TestSimulationRun::stubTerminalLockup_data() {
	QTest::addColumn<int>("level");
	QTest::addColumn<bool>("restricted");
	QTest::addColumn<bool>("locked");
	QTest::addColumn<int>("startStep");
	QTest::newRow("level 0") << 0 << false << true << 390;
	QTest::newRow("level 1") << 1 << false << true << 283;
	QTest::newRow("level 2") << 2 << false << true << 283;
	QTest::newRow("level 5") << 5 << false << false << 0;
	QTest::newRow("level 0 with restriction") << 0 << true << false << 0;
}

// Without a single-track restriction at levels 0, 1 and 2, an arriving train enters the section in front of an occupied stub and
// stops at its end while the departing train inside the stub needs that section to leave. Exactly one lock-up is reported with
// both train names, their sections, the start step and the stub hint, written to Lockups.txt and printed to the run output. At
// level 5 the double red keeps the arriving train one block further back, and a single-track restriction keeps it out of the
// stub's approach: neither reports a lock-up or writes Lockups.txt, and both trains complete.
void TestSimulationRun::stubTerminalLockup() {
	QFETCH(int, level);
	QFETCH(bool, restricted);
	QFETCH(bool, locked);
	QFETCH(int, startStep);
	const SceneModel scene = stubTerminalScene(m_line, level, restricted);
	const Outcome outcome = runScene({&scene, {}, 1500, false, false});
	QVERIFY(outcome.prepared);
	QVERIFY(outcome.completed);
	const SimulationRun& run = defaultRun();
	if (!locked) {
		QVERIFY(run.lockups.empty());
		QCOMPARE(outcome.files.count("Lockups.txt"), std::size_t(0));
		QVERIFY(outcome.stdoutText.find("Lock-up from") == std::string::npos);
		QVERIFY(trainOf(run, "Arr-1").OutOfSimulation);
		QVERIFY(trainOf(run, "Dep-1").OutOfSimulation);
		return;
	}

	QCOMPARE(run.lockups.size(), std::size_t(1));
	const TrainLockup& lockup = run.lockups.front();
	QCOMPARE(lockup.waits.size(), std::size_t(2));
	QVERIFY(lockup.stubHint);
	QCOMPARE(lockup.waits[0].trainId, std::string("Arr-1"));
	QCOMPARE(lockup.waits[0].sectionId, std::string("@7-B0@"));
	QCOMPARE(lockup.waits[0].heldById, std::string("Dep-1"));
	QCOMPARE(lockup.waits[1].trainId, std::string("Dep-1"));
	QCOMPARE(lockup.waits[1].sectionId, std::string("@6-B0@"));
	QCOMPARE(lockup.waits[1].heldById, std::string("Arr-1"));
	QCOMPARE(lockup.startStep, startStep);

	const auto fileIt = outcome.files.find("Lockups.txt");
	QVERIFY2(fileIt != outcome.files.end(), "Lockups.txt is written in the output folder");
	QVERIFY(fileIt->second.find("StartTime\tStartStep[s]\tTrains\tWaiting\tHint\n") == 0);
	QVERIFY(fileIt->second.find("Arr-1, Dep-1") != std::string::npos);
	QVERIFY(fileIt->second.find("Arr-1 waits for @7-B0@ held by Dep-1; Dep-1 waits for @6-B0@ held by Arr-1") != std::string::npos);
	QVERIFY(fileIt->second.find(kLockupStubHint) != std::string::npos);

	const std::string expectedNotice = formatLockupNotice(lockup, run.settings.startingSimulationTime);
	QVERIFY2(outcome.stdoutText.find(expectedNotice) != std::string::npos, outcome.stdoutText.c_str());
}

void TestSimulationRun::clearRunRemovesPreviousLockupFile() {
	QTemporaryDir output;
	CoutSilencer silencer;
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.durationOverride = false;
	initial_variables.exportDetailedTrajectories = false;
	initial_variables.InputMainFolder.clear();
	for (const bool restricted : {false, true}) {
		initial_variables.OutputMainFolder = output.path().toStdString();
		const SceneModel scene = stubTerminalScene(m_line, 0, restricted);
		QVERIFY(!hasErrors(simulation.prepareScene(scene, "baseline", {})));
		QVERIFY(!std::filesystem::exists(std::filesystem::path(output.path().toStdString()) / "Lockups.txt"));
		simulation.runSimulation();
		QVERIFY(simulation.lastRunCompleted());
		QCOMPARE(std::filesystem::exists(std::filesystem::path(output.path().toStdString()) / "Lockups.txt"), !restricted);
	}
}

/// The first zero-speed sample starts the lock-up, which matures after exactly 300 s, not one step later.
void TestSimulationRun::lockupThresholdStartsAtFirstStoppedStep() {
	const SceneModel scene = stubTerminalScene(m_line, 0, false);
	const Outcome before = runScene({&scene, {}, 690, false, false});
	QVERIFY(before.completed);
	QVERIFY(defaultRun().lockups.empty());
	QCOMPARE(before.files.count("Lockups.txt"), std::size_t(0));
	const Outcome atThreshold = runScene({&scene, {}, 691, false, false});
	QVERIFY(atThreshold.completed);
	QCOMPARE(defaultRun().lockups.size(), std::size_t(1));
	QCOMPARE(defaultRun().lockups.front().startStep, 390);
	const Train& arriving = trainOf(defaultRun(), "Arr-1");
	QVERIFY(arriving.instant_train_speed[389] > 0);
	QCOMPARE(arriving.instant_train_speed[390], 0.0);
	QVERIFY(atThreshold.files.at("Lockups.txt").find("07:06:30\t390\t") != std::string::npos);
}

void TestSimulationRun::stubBehindSwitchLockup_data() {
	QTest::addColumn<bool>("singleSwitch");
	QTest::addColumn<QString>("arrivingWaitsFor");
	QTest::addColumn<QString>("departingWaitsFor");
	QTest::newRow("crossover") << false << "@0-T2@-2.175000/@0-T3@-2.210000" << "@1-T3@-2.220000/@0-T4@-2.250000";
	QTest::newRow("diverging switch") << true << "@1-T4@" << "@0-T4@";
}

// A stub terminal at level 0 on T4 of fixtures/scenes/crossovers. The departing train starts in stub 1-T4 and waits at platform S2
// at its end until 400 s. With the fixture's two crossovers, the arriving train runs from A over both into the stub and stops at
// the end of the first crossover, as the second one counts as occupied while the stub after it is; the departing train, which runs
// back to A, may not enter the second crossover while the arriving train holds the section after it. With a single diverging switch
// from T0 to T4 instead, the arriving train stops at the end of the switch, which also occupies 0-T4, the block that the departing
// train needs to run to W at the other end of T4. Either way one lock-up is reported from 400 s with the stub hint.
void TestSimulationRun::stubBehindSwitchLockup() {
	QFETCH(bool, singleSwitch);
	QFETCH(QString, arrivingWaitsFor);
	QFETCH(QString, departingWaitsFor);
	SceneLoadResult loaded = loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/crossovers");
	QVERIFY2(!hasErrors(loaded.diagnostics), "crossovers fixture loads");
	SceneModel scene = std::move(loaded.scene);
	setStubLevelAndBaseline(scene, 0, 6.0);
	const auto addStation = [&scene](const std::string& id, const std::string& node, double km) {
		SceneStation station;
		station.id = station.name = id;
		station.hasPosition = true;
		station.positionKm = km;
		station.platforms = {{id + ".platform.1", {node}}};
		scene.stations.push_back(station);
	};
	addStation("S", "T4.node.5", 3.0);
	addStation("S2", "T4.node.4", 2.5);
	SceneRoute inRoute;
	inRoute.id = "routeStubIn";
	inRoute.blocks = {"0-T0", "1-T0", "2-T0", "3-T0", "4-T0", "5-T0", "6-T0", "7-T0"};
	SceneRoute outRoute;
	outRoute.id = "routeStubOut";
	std::string departingTo = "A";
	if (singleSwitch) {
		SceneConnection connection;
		connection.id = "connection.1";
		connection.fromNodeId = "T0.node.10";
		connection.toNodeId = "T4.node.2";
		scene.connections = {connection};
		inRoute.blocks.insert(inRoute.blocks.end(), {"@8-T0@-2.100000/@0-T4@-2.250000", "1-T4"});
		outRoute.blocks = {"1-T4", "0-T4"};
		addStation("W", "T4.node.1", 2.0);
		departingTo = "W";
	} else {
		inRoute.blocks.insert(inRoute.blocks.end(), {"@8-T0@-2.100000/@0-T1@-2.135000", "@1-T1@-2.145000/@0-T2@-2.159000", "@0-T2@-2.175000/@0-T3@-2.210000", "@1-T3@-2.220000/@0-T4@-2.250000", "1-T4"});
		outRoute.blocks.assign(inRoute.blocks.rbegin(), inRoute.blocks.rend());
	}
	scene.routes = {inRoute, outRoute};
	SceneService departing = stubService("Dep", "routeStubOut", 60.0, "S", 60.0, departingTo, 800.0);
	SceneStop stubEnd;
	stubEnd.stationId = "S2";
	stubEnd.platformId = "S2.platform.1";
	stubEnd.dwellSeconds = 0.0;
	stubEnd.hasPlannedArrival = true;
	stubEnd.plannedArrivalSeconds = 100.0;
	stubEnd.hasPlannedDeparture = true;
	stubEnd.plannedDepartureSeconds = 400.0;
	departing.stops.insert(departing.stops.begin() + 1, stubEnd);
	scene.services = {stubService("Arr", "routeStubIn", 60.0, "A", 60.0, "S", 600.0), departing};

	const Outcome outcome = runScene({&scene, {}, 1500, false, false});
	QVERIFY(outcome.prepared);
	QVERIFY(outcome.completed);
	const SimulationRun& run = defaultRun();
	QCOMPARE(run.lockups.size(), std::size_t(1));
	const TrainLockup& lockup = run.lockups.front();
	QCOMPARE(lockup.startStep, 400);
	QCOMPARE(lockup.waits.size(), std::size_t(2));
	QVERIFY(lockup.stubHint);
	QCOMPARE(lockup.waits[0].trainId, std::string("Arr-1"));
	QCOMPARE(lockup.waits[0].sectionId, arrivingWaitsFor.toStdString());
	QCOMPARE(lockup.waits[0].heldById, std::string("Dep-1"));
	QCOMPARE(lockup.waits[1].trainId, std::string("Dep-1"));
	QCOMPARE(lockup.waits[1].sectionId, departingWaitsFor.toStdString());
	QCOMPARE(lockup.waits[1].heldById, std::string("Arr-1"));
}

// F1 leaves while it stands on the second crossover, as the train that turns round there or because it is cancelled. Or it runs on, and
// its tail passes the 15 m long section behind that crossover in one step. All sections are free after it, and R1, which comes later from
// the other side, reaches A.
void TestSimulationRun::trainFreesTheCrossoverItLeaves_data() {
	QTest::addColumn<QString>("leaves");
	QTest::addColumn<QString>("lastStop");
	QTest::addColumn<double>("trainLength");
	QTest::newRow("turns round on the second half") << "turns" << "B" << 70.0;
	QTest::newRow("is cancelled on the second half") << "cancelled" << "B" << 70.0;
	QTest::newRow("is cancelled on the first half") << "cancelled" << "S" << 20.0;
	QTest::newRow("passes a short section") << "runs on" << "C" << 74.0;
}
void TestSimulationRun::trainFreesTheCrossoverItLeaves() {
	QFETCH(QString, leaves);
	QFETCH(QString, lastStop);
	QFETCH(double, trainLength);
	SceneLoadResult loaded = loadScene(EGTRAIN_TEST_SOURCE_DIR "/fixtures/scenes/crossovers");
	QVERIFY2(!hasErrors(loaded.diagnostics), "crossovers fixture loads");
	SceneModel scene = std::move(loaded.scene);
	SceneStation onFirstHalf;
	onFirstHalf.id = onFirstHalf.name = "S";
	onFirstHalf.platforms = {{"S.platform.1", {"T3.node.2"}}};
	scene.stations.push_back(onFirstHalf);
	scene.trainUnits[0].physical.length_m = trainLength;
	for (SceneBlock& block : scene.blocks)
		if (leaves == "runs on" && (block.id == "1-T4" || block.id == "2-T4"))
			block.lengthKm = block.id == "1-T4" ? 0.015 : 0.985;
	scene.services = {stubService("F1", "route0", 60.0, "A", 120.0, lastStop.toStdString(), 400.0),
		stubService("R1", "route1", 400.0, leaves == "turns" ? "B" : "C", 460.0, "A", 1000.0)};
	if (leaves == "turns") {
		scene.services[1].hasEntryTime = false;
		SceneRollingStockConnection turn;
		turn.id = "turn";
		turn.fromServiceId = "F1";
		turn.toServiceId = "R1";
		turn.stationId = "B";
		scene.rollingStockConnections = {turn};
	}
	for (const int level : {0, 1, 2, 3, 4, 5}) {
		setStubLevelAndBaseline(scene, level, 6.0);
		if (leaves == "cancelled") {
			SceneMeasure cancel;
			cancel.id = "cancel";
			cancel.type = MeasureType::CancelService;
			cancel.serviceId = "F1";
			cancel.hasOccurrence = true;
			cancel.occurrence = 1;
			cancel.fromStationId = lastStop.toStdString();
			scene.scenarios.front().measures = {cancel};
		}
		if (leaves != "turns") {
			const std::unique_ptr<SimulationRun> alone = steppedRun(scene, {{"F1", 1}}, 400);
			if (alone == nullptr || !alone->trains.front().OutOfSimulation)
				QFAIL("F1 does not leave the network");
			QCOMPARE(firstOccupiedSection(*alone), std::string());
		}
		const std::unique_ptr<SimulationRun> run = steppedRun(scene, {}, 1200);
		if (run == nullptr)
			QFAIL("the run is not built");
		for (const Regional& train : run->trains)
			QVERIFY2(train.OutOfSimulation, ("level " + std::to_string(level) + ": " + train.trainDescription + " does not leave the network").c_str());
	}
}

/// Three trains around a connected section form one jam: A waits for @shared@, which B and C hold through their connected sections,
/// and B and C wait for @0-B0@, which A holds. The jam is reported once with every train. Taking B out of the jam for a while, as a
/// breakdown does, reports nothing new; once B has moved, the jam that forms again is a new lock-up.
void TestSimulationRun::jamReportedOnceUntilATrainMoves() {
	constexpr int kSteps = 1200;
	SimulationRun run;
	run.numTrains = 3;
	run.trains.resize(3);
	run.infra.routes.resize(3);
	for (int i = 0; i < 3; ++i) {
		Route& route = run.infra.routes[static_cast<std::size_t>(i)];
		route.N_Block_Sections = 2;
		route.x_of_end_node = 2;
		route.sequence_of_block_sections.resize(2);
		for (int section = 0; section < 2; ++section) {
			Section& block = route.sequence_of_block_sections[static_cast<std::size_t>(section)];
			block.ID = section == 0 ? "@" + std::to_string(i) + "-B0@" : (i == 0 ? "@shared@" : "@0-B0@");
			block.start_node.X = section;
			block.end_node.X = section + 1;
			block.SignallingLevel = 0;
			block.state = SignalState::Red;
			block.code = 0;
			if (i > 0 && section == 0) {
				block.N_ConnectedBS = 1;
				block.IDConnectedBS[0] = "@shared@";
			}
		}
		Train& train = run.trains[static_cast<std::size_t>(i)];
		train.trainDescription = std::string(1, static_cast<char>('A' + i));
		train.indexOfRoute = i;
		train.CanEnter = true;
		train.departure_time = 0;
		train.instant_train_speed.assign(kSteps, 0);
		train.instant_spatial_position.assign(kSteps, 999.999);
		train.instant_block_section_occupied.assign(kSteps, 0);
	}
	run.infra.numberRouteSections();
	std::vector<char> held(3, 0);
	const auto step = [&run, &held](int time) {
		run.lockupTracker.beginStep(time);
		for (std::size_t i = 0; i < run.trains.size(); ++i) {
			if (held[i] == 0 && run.trains[i].instant_train_speed[static_cast<std::size_t>(time)] == 0.0)
				noteStandingTrainForLockups(run, run.trains[i], time);
		}
		detectLockups(run, time);
	};
	for (int time = 100; time < 400; ++time)
		step(time);
	QVERIFY(run.lockups.empty());
	step(400);
	QCOMPARE(run.lockups.size(), std::size_t(1));
	const TrainLockup& jam = run.lockups.front();
	QCOMPARE(jam.startStep, 100);
	QCOMPARE(jam.waits.size(), std::size_t(3));
	QCOMPARE(jam.waits[0].trainId, std::string("A"));
	QCOMPARE(jam.waits[0].sectionId, std::string("@shared@"));
	QCOMPARE(jam.waits[0].heldById, std::string("B"));
	QCOMPARE(jam.waits[1].trainId, std::string("B"));
	QCOMPARE(jam.waits[1].sectionId, std::string("@0-B0@"));
	QCOMPARE(jam.waits[1].heldById, std::string("A"));
	QCOMPARE(jam.waits[2].trainId, std::string("C"));
	QCOMPARE(jam.waits[2].heldById, std::string("A"));

	held[1] = 1;
	for (int time = 401; time < 450; ++time)
		step(time);
	held[1] = 0;
	for (int time = 450; time <= 800; ++time)
		step(time);
	QCOMPARE(run.lockups.size(), std::size_t(1));

	run.trains[1].instant_train_speed[801] = 1.0;
	for (int time = 801; time < 1101; ++time)
		step(time);
	QCOMPARE(run.lockups.size(), std::size_t(1));
	step(1101);
	QCOMPARE(run.lockups.size(), std::size_t(2));
	QCOMPARE(run.lockups.back().startStep, 801);
	QCOMPARE(run.lockups.back().waits.size(), std::size_t(3));
}

// When two trains wait for each other for less than kLockupThresholdSeconds (a dispatching measure clears one before 300 s
// elapse), no lock-up is reported and the remaining train completes. When the same measure arrives after 300 s, the lock-up is
// reported once.
void TestSimulationRun::briefMutualWaitReportsNoLockup() {
	auto makeBreakableScene = [this](double cancelTimeSeconds) {
		SceneModel scene = stubTerminalScene(m_line, 0, false);
		SceneStation mid;
		mid.id = "Mid";
		mid.name = "Mid";
		mid.hasPosition = true;
		mid.positionKm = 14.0;
		mid.platforms = {{"Mid.platform.1", {"B0.node.8"}}};
		scene.stations.push_back(mid);

		SceneStop midStop;
		midStop.stationId = "Mid";
		midStop.platformId = "Mid.platform.1";
		midStop.dwellSeconds = 0.0;
		midStop.hasPlannedDeparture = true;
		midStop.plannedDepartureSeconds = 250.0;
		scene.services[1].stops.insert(scene.services[1].stops.begin() + 1, midStop);

		SceneMeasure cancel;
		cancel.id = "clear-dep";
		cancel.type = MeasureType::CancelService;
		cancel.serviceId = "Dep";
		cancel.hasOccurrence = true;
		cancel.occurrence = 1;
		cancel.fromStationId = "Mid";
		cancel.timeSeconds = cancelTimeSeconds;
		scene.scenarios.front().measures = {cancel};
		return scene;
	};

	const SceneModel brief = makeBreakableScene(500.0);
	const Outcome briefOut = runScene({&brief, {}, 1500, false, false});
	QVERIFY(briefOut.prepared);
	QVERIFY(briefOut.completed);
	QVERIFY(defaultRun().lockups.empty());
	QCOMPARE(briefOut.files.count("Lockups.txt"), std::size_t(0));
	QVERIFY(trainOf(defaultRun(), "Arr-1").OutOfSimulation);

	const SceneModel prolonged = makeBreakableScene(750.0);
	const Outcome prolongedOut = runScene({&prolonged, {}, 1500, false, false});
	QVERIFY(prolongedOut.prepared);
	QVERIFY(prolongedOut.completed);
	QCOMPARE(defaultRun().lockups.size(), std::size_t(1));
	QCOMPARE(prolongedOut.files.count("Lockups.txt"), std::size_t(1));
	QVERIFY(trainOf(defaultRun(), "Arr-1").OutOfSimulation);
}

// On an unguarded stub terminal at moving-block levels 3 and 4, a standing departing train whose planned departure has passed
// and an arriving train stopped at its movement authority lock up and are reported once with the stub hint.
void TestSimulationRun::movingBlockStubLockupReported() {
	for (const int level : {3, 4}) {
		SceneModel scene = stubTerminalScene(m_line, level, false);
		SceneStation mid;
		mid.id = "Mid";
		mid.name = "Mid";
		mid.hasPosition = true;
		mid.positionKm = 14.0;
		mid.platforms = {{"Mid.platform.1", {"B0.node.8"}}};
		scene.stations.push_back(mid);

		SceneService& dep = scene.services[1];
		dep.entryTimeSeconds = 60.0;
		dep.stops[0].plannedDepartureSeconds = 60.0;
		SceneStop midStop;
		midStop.stationId = "Mid";
		midStop.platformId = "Mid.platform.1";
		midStop.dwellSeconds = 0.0;
		midStop.hasPlannedDeparture = true;
		midStop.plannedDepartureSeconds = 400.0;
		dep.stops.insert(dep.stops.begin() + 1, midStop);
		dep.stops.back().plannedArrivalSeconds = 700.0;

		const Outcome locked = runScene({&scene, {}, 1500, false, false});
		QVERIFY(locked.prepared);
		QVERIFY(locked.completed);

		const SimulationRun& run = defaultRun();
		QCOMPARE(run.lockups.size(), std::size_t(1));
		const TrainLockup& lockup = run.lockups.front();
		QCOMPARE(lockup.waits.size(), std::size_t(2));
		QVERIFY(lockup.stubHint);
		QVERIFY(lockup.startStep > 400);
		QCOMPARE(lockup.waits[0].trainId, std::string("Arr-1"));
		QCOMPARE(lockup.waits[0].heldById, std::string("Dep-1"));
		QCOMPARE(lockup.waits[1].trainId, std::string("Dep-1"));
		QCOMPARE(lockup.waits[1].heldById, std::string("Arr-1"));
	}
}

// Two trains that meet head to head on the open line lock up at level 0, and at level 5, where the double red stops each of them
// one block before the other. No section of a stub is involved, so the notice has no stub hint. A breakdown that holds a train of
// a reported lock-up for a while, after which it still cannot move, gives no second notice.
void TestSimulationRun::midLineLockupOmitsStubHintAndBreakdownReportsOnce() {
	for (const int level : {0, 5}) {
		SceneModel midLine = movingBlockLine(m_line);
		midLine.signallingAreas[0].level = level;
		const Outcome midOut = runScene({&midLine, {{"F1", 1}, {"R1", 1}}, 1500, false, false});
		QVERIFY(midOut.prepared);
		QVERIFY(midOut.completed);
		QCOMPARE(defaultRun().lockups.size(), std::size_t(1));
		QVERIFY(!defaultRun().lockups.front().stubHint);
		const auto midFile = midOut.files.find("Lockups.txt");
		QVERIFY(midFile != midOut.files.end());
		QVERIFY(midFile->second.find(kLockupStubHint) == std::string::npos);
	}

	SceneModel heldScene = stubTerminalScene(m_line, 0, false);
	SceneIncident breakdown;
	breakdown.id = "hold-dep";
	breakdown.type = IncidentType::TrainBreakdown;
	breakdown.target = "Dep";
	breakdown.hasOccurrence = true;
	breakdown.occurrence = 1;
	breakdown.startSeconds = 720.0;
	breakdown.endSeconds = 760.0;
	breakdown.hasEndSeconds = true;
	heldScene.scenarios.front().incidents = {breakdown};
	const Outcome heldOut = runScene({&heldScene, {}, 1500, false, false});
	QVERIFY(heldOut.prepared);
	QVERIFY(heldOut.completed);
	QCOMPARE(defaultRun().lockups.size(), std::size_t(1));
	QCOMPARE(defaultRun().lockups.front().startStep, 390);
}

#include "test_simulationrun.moc"
