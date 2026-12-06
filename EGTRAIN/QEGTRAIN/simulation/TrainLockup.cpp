#include "simulation/TrainLockup.h"

#include "scene/SignallingLevel.h"
#include "simulation/RollingStock.h"
#include "simulation/RunOutputFile.h"
#include "simulation/Signalling.h"
#include "simulation/SimulationRun.h"
#include "util/TimeFormat.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

// Matches RollingStockTrajectory.cpp: a standing train is at a signal or EoA when within 4 m of it.
constexpr double kAtPointMetres = 4.0;

/// Returns the existing integer identity of a section, or -1 when the run has none.
int lookupSectionNumber(const RunInfrastructure& infra, const std::string& id) {
	const auto found = infra.sectionIdNumbers.find(id);
	return found == infra.sectionIdNumbers.end() ? -1 : found->second;
}

/// Appends a valid section or train index once.
void appendUnique(std::vector<int>& values, int value) {
	if (value >= 0 && std::find(values.begin(), values.end(), value) == values.end())
		values.push_back(value);
}

using InfraSectionMap = std::unordered_map<std::string_view, const Section*>;

/// Indexes infrastructure sections only when a double-switch lookup needs them.
void ensureInfraSectionMap(const RunInfrastructure& infra, InfraSectionMap& map) {
	if (!map.empty())
		return;
	const int count = std::min(infra.numBlocks, static_cast<int>(infra.sections.size()));
	map.reserve(static_cast<std::size_t>(count));
	for (int i = 0; i < count; ++i) {
		const Section& sec = infra.sections[static_cast<std::size_t>(i)];
		map.try_emplace(sec.ID, &sec);
	}
}

/// Mirrors occupyDoubleSwitch + lockDoubleSwitch in RollingStockOccupation.cpp / Signalling.cpp:
// adds both halves, their connected sections, their two base blocks and their branches' connected sections,
// excluding aheadSecNum if it was not already occupied before this lock.
void appendDoubleSwitchOccupied(const RunInfrastructure& infra, InfraSectionMap& sectionMap,
	const Section& current, const Section& previous, int aheadSecNum, std::vector<int>& out) {
	ensureInfraSectionMap(infra, sectionMap);
	const Section* const pair[2] = {&current, &previous};
	ConnectedSectionIdentity identities[2];
	const Section* branches[2][2] = {};
	for (int idx = 0; idx < 2; ++idx) {
		const ConnectedSectionIdentity* const parsed = infra.connectedSectionIdentity(pair[idx]->ID, identities[idx]);
		if (!parsed)
			return;
		if (parsed != &identities[idx])
			identities[idx] = *parsed;
		const auto firstIt = sectionMap.find(identities[idx].firstBlockId);
		const auto secondIt = sectionMap.find(identities[idx].secondBlockId);
		if (firstIt == sectionMap.end() || secondIt == sectionMap.end())
			return;
		branches[idx][0] = firstIt->second;
		branches[idx][1] = secondIt->second;
	}
	const bool aheadWasPresent = aheadSecNum >= 0 && std::find(out.begin(), out.end(), aheadSecNum) != out.end();
	for (int idx = 0; idx < 2; ++idx) {
		const Section& sec = *pair[idx];
		appendUnique(out, lookupSectionNumber(infra, sec.ID));
		for (int c = 0; c < sec.N_ConnectedBS; ++c)
			appendUnique(out, lookupSectionNumber(infra, sec.IDConnectedBS[c]));
		appendUnique(out, lookupSectionNumber(infra, identities[idx].firstBlockId));
		appendUnique(out, lookupSectionNumber(infra, identities[idx].secondBlockId));
		for (int b = 0; b < 2; ++b) {
			const Section& branch = *branches[idx][b];
			appendUnique(out, lookupSectionNumber(infra, branch.ID));
			for (int c = 0; c < branch.N_ConnectedBS; ++c)
				appendUnique(out, lookupSectionNumber(infra, branch.IDConnectedBS[c]));
		}
	}
	if (aheadSecNum >= 0 && !aheadWasPresent)
		out.erase(std::remove(out.begin(), out.end(), aheadSecNum), out.end());
}

/// Sizes the per-run tables on first use; reset() and adopt() clear the tracker before each run. False when the infrastructure
// has no numbered routes.
bool ensureBaseCache(LockupTracker& tracker, const SimulationRun& run) {
	if (tracker.cacheBuilt)
		return true;
	const RunInfrastructure& infra = run.infra;
	const std::size_t routeCount = infra.routes.size();
	if (routeCount == 0 || infra.sectionIdNumbers.empty() || infra.routeSectionNumbers.size() != routeCount)
		return false;
	tracker.routeOccupiedBuilt.assign(routeCount, 0);
	tracker.routeSectionOccupied.assign(routeCount, {});
	tracker.holderHead.assign(infra.sectionIdNumbers.size(), -1);
	tracker.waitingPosition.assign(run.trains.size(), -1);
	tracker.cacheBuilt = true;
	return true;
}

/// Lazily builds the occupied-section table for one route the first time a waiting train sits on it.
void ensureRouteOccupied(LockupTracker& tracker, const RunInfrastructure& infra, std::size_t r) {
	if (tracker.routeOccupiedBuilt[r] != 0)
		return;
	const Route& route = infra.routes[r];
	const std::vector<int>& nums = infra.routeSectionNumbers[r];
	const int count = std::min(route.N_Block_Sections, static_cast<int>(nums.size()));
	tracker.routeSectionOccupied[r].resize(static_cast<std::size_t>(count));
	InfraSectionMap sectionMap;
	for (int h = 0; h < count; ++h) {
		const Section& sec = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		std::vector<int>& occ = tracker.routeSectionOccupied[r][static_cast<std::size_t>(h)];
		appendUnique(occ, nums[static_cast<std::size_t>(h)]);
		for (int c = 0; c < sec.N_ConnectedBS; ++c)
			appendUnique(occ, lookupSectionNumber(infra, sec.IDConnectedBS[c]));

		// A diverging switch at a fixed-block level also occupies both blocks it joins (activateBlocksWithSwitchesDivFixedBlock).
		if (sec.withSwitchDiv && !isMovingBlockLevel(sec.SignallingLevel)) {
			ConnectedSectionIdentity fallback;
			if (const ConnectedSectionIdentity* const parsed = infra.connectedSectionIdentity(sec.ID, fallback)) {
				appendUnique(occ, lookupSectionNumber(infra, parsed->firstBlockId));
				appendUnique(occ, lookupSectionNumber(infra, parsed->secondBlockId));
			}
		}

		// Double-switch locks when this section is the 2nd half or 1st half of a double switch.
		if (h > 0 && sec.start_node.virtualSignal) {
			const int aheadNum = h + 1 < count ? nums[static_cast<std::size_t>(h + 1)] : -1;
			appendDoubleSwitchOccupied(infra, sectionMap, sec, route.sequence_of_block_sections[static_cast<std::size_t>(h - 1)], aheadNum, occ);
		}
		if (sec.end_node.virtualSignal && h + 1 < count) {
			const int aheadNum = h + 2 < count ? nums[static_cast<std::size_t>(h + 2)] : -1;
			appendDoubleSwitchOccupied(infra, sectionMap, route.sequence_of_block_sections[static_cast<std::size_t>(h + 1)], sec, aheadNum, occ);
		}
	}
	tracker.routeOccupiedBuilt[r] = 1;
}

/// Lazily marks stubs (last section of one route and first section of an opposing route) and sections directly in front of them.
void ensureStubRelated(LockupTracker& tracker, const RunInfrastructure& infra) {
	if (!tracker.stubRelated.empty())
		return;
	const std::size_t routeCount = infra.routes.size();
	const std::size_t sectionCount = infra.sectionIdNumbers.size();
	tracker.stubRelated.assign(sectionCount, 0);

	std::vector<char> fwdFirst(sectionCount, 0), fwdLast(sectionCount, 0);
	std::vector<char> revFirst(sectionCount, 0), revLast(sectionCount, 0);
	for (std::size_t r = 0; r < routeCount; ++r) {
		const Route& route = infra.routes[r];
		const std::vector<int>& nums = infra.routeSectionNumbers[r];
		if (route.N_Block_Sections <= 0 || nums.size() < static_cast<std::size_t>(route.N_Block_Sections))
			continue;
		const int firstNum = nums[0];
		const int lastNum = nums[static_cast<std::size_t>(route.N_Block_Sections - 1)];
		if (route.reversed_direction) {
			revFirst[static_cast<std::size_t>(firstNum)] = 1;
			revLast[static_cast<std::size_t>(lastNum)] = 1;
		} else {
			fwdFirst[static_cast<std::size_t>(firstNum)] = 1;
			fwdLast[static_cast<std::size_t>(lastNum)] = 1;
		}
	}
	for (std::size_t r = 0; r < routeCount; ++r) {
		const Route& route = infra.routes[r];
		const std::vector<int>& nums = infra.routeSectionNumbers[r];
		if (route.N_Block_Sections <= 0 || nums.size() < static_cast<std::size_t>(route.N_Block_Sections))
			continue;
		const int firstNum = nums[0];
		const int lastNum = nums[static_cast<std::size_t>(route.N_Block_Sections - 1)];
		const bool endsAtStub = route.reversed_direction
			? (fwdFirst[static_cast<std::size_t>(lastNum)] != 0)
			: (revFirst[static_cast<std::size_t>(lastNum)] != 0);
		if (endsAtStub) {
			tracker.stubRelated[static_cast<std::size_t>(lastNum)] = 1;
			if (route.N_Block_Sections >= 2)
				tracker.stubRelated[static_cast<std::size_t>(nums[static_cast<std::size_t>(route.N_Block_Sections - 2)])] = 1;
		}
		const bool startsAtStub = route.reversed_direction
			? (fwdLast[static_cast<std::size_t>(firstNum)] != 0)
			: (revLast[static_cast<std::size_t>(firstNum)] != 0);
		if (startsAtStub) {
			tracker.stubRelated[static_cast<std::size_t>(firstNum)] = 1;
			if (route.N_Block_Sections >= 2)
				tracker.stubRelated[static_cast<std::size_t>(nums[1])] = 1;
		}
	}
}

/// True when a standing train in the network wants to move after step: past its departure time and not held by a dwell, a planned
// departure or a connection (Train::dwellsAtServiceStop), the part ahead of a split, the end of its run, or an incident.
bool trainWantsToMove(const SimulationRun& run, const Train& train, int step) {
	if (step < train.departure_time || train.dwellsAtServiceStop(step))
		return false;
	if (train.StoppedForServiceStop) {
		const int stop = train.serviceStopOf(train.CurrentServiceStop);
		if (stop >= 0 && (stop == train.runEndStop || (stop == train.runStartStop && train.partInTheWay(step) >= 0)))
			return false;
	}
	return run.incidents.empty() || !Incident_Holds_Train(run, train.trainDescription, step);
}

/// Finds the route section index covering head (m), using instant_block_section_occupied[step] as a fast hint.
int findHeadSection(const Route& route, const Train& train, int step, double head) {
	if (step >= 0 && step < static_cast<int>(train.instant_block_section_occupied.size())) {
		const int hint = train.instant_block_section_occupied[static_cast<std::size_t>(step)];
		if (hint >= 0 && hint < route.N_Block_Sections) {
			const Section& sec = route.sequence_of_block_sections[static_cast<std::size_t>(hint)];
			if (head >= sec.start_node.X * 1000.0 && head < sec.end_node.X * 1000.0)
				return hint;
		}
	}
	for (int h = 0; h < route.N_Block_Sections; ++h) {
		const Section& sec = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		if (head >= sec.start_node.X * 1000.0 && head < sec.end_node.X * 1000.0)
			return h;
	}
	return -1;
}

/// Finds the first route section still covered by the delayed tail.
int findTailSection(const Route& route, int hHead, double tail) {
	int hTail = hHead;
	while (hTail > 0 && route.sequence_of_block_sections[static_cast<std::size_t>(hTail - 1)].end_node.X * 1000.0 > tail)
		--hTail;
	return hTail;
}

/// True when sectionId is blocked by an active signal_failure or track_closure incident at step.
bool sectionBlockedByIncident(const SimulationRun& run, const std::string& sectionId, int step) {
	for (const SimulationIncident& inc : run.incidents) {
		if ((inc.type != IncidentType::SignalFailure && inc.type != IncidentType::TrackClosure) || step < inc.startSeconds)
			continue;
		const bool hasEnd = inc.hasEndSeconds || inc.endSeconds != 0.0;
		if (hasEnd && step > inc.endSeconds)
			continue;
		if (std::find(inc.resolvedSectionIDs.begin(), inc.resolvedSectionIDs.end(), sectionId) != inc.resolvedSectionIDs.end())
			return true;
	}
	return false;
}

/// Records a waiting train holding a numbered section in the reused linked-list pool.
void recordHolder(LockupTracker& tracker, int secNum, int trainIdx) {
	if (secNum < 0 || static_cast<std::size_t>(secNum) >= tracker.holderHead.size())
		return;
	const auto slot = static_cast<std::size_t>(secNum);
	const int head = tracker.holderHead[slot];
	if (head < 0)
		tracker.touchedSections.push_back(secNum);
	else if (tracker.holderEntries[static_cast<std::size_t>(head)].trainIndex == trainIdx)
		return;
	const int entryIndex = static_cast<int>(tracker.holderEntries.size());
	tracker.holderEntries.push_back({trainIdx, head});
	tracker.holderHead[slot] = entryIndex;
}

/// Appends other waiting trains holding a numbered section.
void addHoldersOfSection(const LockupTracker& tracker, int secNum, int selfTrain, std::vector<int>& blockers) {
	if (secNum < 0 || static_cast<std::size_t>(secNum) >= tracker.holderHead.size())
		return;
	for (int entry = tracker.holderHead[static_cast<std::size_t>(secNum)]; entry >= 0;
		entry = tracker.holderEntries[static_cast<std::size_t>(entry)].next) {
		const int holder = tracker.holderEntries[static_cast<std::size_t>(entry)].trainIndex;
		if (holder != selfTrain)
			appendUnique(blockers, holder);
	}
}

/// Puts in blockers, ascending, the waiting trains that hold the way of waiting train trainIdx, whose head is on section hHead of
// its route, and returns the ID of the section it waits for; nullptr, with blockers empty, when no waiting train holds it.
const std::string* resolveWaitingTrain(const SimulationRun& run, const LockupTracker& tracker, int trainIdx, int hHead, int step,
	std::vector<int>& blockers) {
	blockers.clear();
	const Train& train = run.trains[static_cast<std::size_t>(trainIdx)];
	const RunInfrastructure& infra = run.infra;
	const int routeIdx = train.indexOfRoute;
	const Route& route = infra.routes[static_cast<std::size_t>(routeIdx)];
	const Section& cur = route.sequence_of_block_sections[static_cast<std::size_t>(hHead)];
	const double head = train.instant_spatial_position[static_cast<std::size_t>(step)];
	const bool atSectionEnd = (cur.end_node.X * 1000.0 - head) < kAtPointMetres;
	const bool hasNext = hHead + 1 < route.N_Block_Sections;
	const bool closedBorder = hasNext && isMovingBlockLevel(cur.SignallingLevel)
		&& !isMovingBlockLevel(route.sequence_of_block_sections[static_cast<std::size_t>(hHead + 1)].SignallingLevel)
		&& route.sequence_of_block_sections[static_cast<std::size_t>(hHead + 1)].code == 0.0;

	// Moving block: the movement authority that holds the train names the train ahead (TrainEnd, DivergingSwitchOccupied).
	const MovementAuthority* activeMa = nullptr;
	if (train.IsTrainStoppedForEoA) {
		activeMa = &train.Last_MA_StoppedAt;
	} else if (train.BrakingForEoA && train.Last_Received_MA.type != AuthorityKind::None
		&& train.currentVob == 0.0
		&& train.stepBranch != static_cast<int>(TrajectoryBranch::Accelerate)
		&& train.stepBranch != static_cast<int>(TrajectoryBranch::Cruise)) {
		const double limitMetres = isMovingBlockLevel(cur.SignallingLevel) && !(atSectionEnd && closedBorder)
			? (run.settings.endOfAuthorityMarginM + kAtPointMetres)
			: kAtPointMetres;
		if ((train.currentXob - head) < limitMetres)
			activeMa = &train.Last_Received_MA;
	}
	if (activeMa != nullptr) {
		// A signal failure, a track closure or a single-track restriction holds the train, not another train.
		if (activeMa->type == AuthorityKind::SignalFailure)
			return nullptr;
		if (activeMa->type == AuthorityKind::TrainEnd || activeMa->type == AuthorityKind::DivergingSwitchOccupied) {
			const Train* const holder = run.trainNamed(activeMa->TrainInfo.trainDescription);
			const int holderIdx = holder ? static_cast<int>(holder - run.trains.data()) : -1;
			if (holderIdx >= 0 && holderIdx != trainIdx && tracker.waitingPosition[static_cast<std::size_t>(holderIdx)] >= 0) {
				blockers.push_back(holderIdx);
				return !activeMa->BSID.empty() && !isNoneId(activeMa->BSID)
					? &activeMa->BSID
					: &activeMa->TrainInfo.CurrentSectionID;
			}
		}
	}

	// Fixed block, or a closed border from moving block into fixed block: the first section ahead that the train may not enter.
	if (!hasNext)
		return nullptr;
	const int nextIdx = hHead + 1;
	const Section& next = route.sequence_of_block_sections[static_cast<std::size_t>(nextIdx)];
	const bool baccRedRedOnCur = cur.SignallingLevel == levelValue(SignallingLevel::Bacc) && cur.state == SignalState::RedRed;
	if (next.code != 0.0 || !(atSectionEnd || cur.state == SignalState::Red || baccRedRedOnCur || closedBorder)
		|| (!run.incidents.empty() && sectionBlockedByIncident(run, next.ID, step)))
		return nullptr;

	const std::vector<int>& routeNums = infra.routeSectionNumbers[static_cast<std::size_t>(routeIdx)];
	addHoldersOfSection(tracker, routeNums[static_cast<std::size_t>(nextIdx)], trainIdx, blockers);
	// A crossover counts as occupied while the section after it is (activateMixedSignallingSystem).
	if (nextIdx + 2 < route.N_Block_Sections && isFixedBlockLevel(next.SignallingLevel) && next.end_node.virtualSignal
		&& route.sequence_of_block_sections[static_cast<std::size_t>(nextIdx + 1)].start_node.virtualSignal) {
		addHoldersOfSection(tracker, routeNums[static_cast<std::size_t>(nextIdx + 2)], trainIdx, blockers);
	}
	if (blockers.empty())
		return nullptr;
	std::sort(blockers.begin(), blockers.end());
	return &next.ID;
}

/// Keeps in tracker.waiting the noted trains that still stand in the network after step and want to move. The holds are checked
// here, after passenger interaction and connection updates, which can release a train in this step.
void keepTrainsThatWantToMove(const SimulationRun& run, LockupTracker& tracker, int step) {
	const auto stepIndex = static_cast<std::size_t>(step);
	const int routeCount = static_cast<int>(run.infra.routes.size());
	std::size_t kept = 0;
	for (const int i : tracker.waiting) {
		const Train& train = run.trains[static_cast<std::size_t>(i)];
		if (!train.CanEnter || train.OutOfSimulation || train.instant_train_speed[stepIndex] != 0.0
			|| train.indexOfRoute < 0 || train.indexOfRoute >= routeCount)
			continue;
		const Route& route = run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
		const double head = train.instant_spatial_position[stepIndex];
		if (!std::isfinite(head) || head >= route.x_of_end_node * 1000.0)
			continue;
		if (trainWantsToMove(run, train, step))
			tracker.waiting[kept++] = i;
	}
	tracker.waiting.resize(kept);
}

/// Builds the wait graph of the trains in tracker.waiting and returns its strongly connected components of two or more trains, each
// as slots in tracker.waiting ordered by train index. The edges, sections and component IDs stay in the tracker for describeLockup.
std::vector<std::vector<int>> waitComponents(const SimulationRun& run, LockupTracker& tracker, int step) {
	const RunInfrastructure& infra = run.infra;
	const int delayedIndex = step - static_cast<int>(run.signallingDelay / timestep);
	if (tracker.waiting.size() < 2 || delayedIndex < 0 || !ensureBaseCache(tracker, run))
		return {};
	const auto stepIndex = static_cast<std::size_t>(step);

	// Keep the trains on a section of their route, and record the sections that each of them holds.
	tracker.waitingHeadSection.clear();
	std::size_t writePos = 0;
	for (std::size_t readPos = 0; readPos < tracker.waiting.size(); ++readPos) {
		const int trainIdx = tracker.waiting[readPos];
		const Train& train = run.trains[static_cast<std::size_t>(trainIdx)];
		const auto r = static_cast<std::size_t>(train.indexOfRoute);
		const Route& route = infra.routes[r];
		const double head = train.instant_spatial_position[stepIndex];
		const int hHead = findHeadSection(route, train, step, head);
		if (hHead < 0)
			continue;
		const double delayedHead = delayedIndex < static_cast<int>(train.instant_spatial_position.size())
			? train.instant_spatial_position[static_cast<std::size_t>(delayedIndex)]
			: head;
		const int hTail = findTailSection(route, hHead, delayedHead - train.train_length);
		ensureRouteOccupied(tracker, infra, r);
		for (int h = hTail; h <= hHead; ++h)
			for (const int secNum : tracker.routeSectionOccupied[r][static_cast<std::size_t>(h)])
				recordHolder(tracker, secNum, trainIdx);
		tracker.waitingPosition[static_cast<std::size_t>(trainIdx)] = static_cast<int>(writePos);
		tracker.waiting[writePos++] = trainIdx;
		tracker.waitingHeadSection.push_back(hHead);
	}
	tracker.waiting.resize(writePos);

	// Resolve wait-for edges among waiting trains into reused flat buffers.
	const std::size_t wCount = tracker.waiting.size();
	tracker.edgeStart.resize(wCount + 1);
	tracker.edgeDst.clear();
	tracker.waitingSectionPtr.resize(wCount);
	int nodesWithEdges = 0;
	for (std::size_t w = 0; w < wCount; ++w) {
		tracker.edgeStart[w] = tracker.edgeDst.size();
		tracker.waitingSectionPtr[w] =
			resolveWaitingTrain(run, tracker, tracker.waiting[w], tracker.waitingHeadSection[w], step, tracker.scratchBlockers);
		for (const int blockerTrain : tracker.scratchBlockers) {
			const int localDst = tracker.waitingPosition[static_cast<std::size_t>(blockerTrain)];
			if (localDst >= 0)
				tracker.edgeDst.push_back(localDst);
		}
		if (tracker.edgeDst.size() > tracker.edgeStart[w])
			++nodesWithEdges;
	}
	tracker.edgeStart[wCount] = tracker.edgeDst.size();

	for (const int trainIdx : tracker.waiting)
		tracker.waitingPosition[static_cast<std::size_t>(trainIdx)] = -1;
	for (const int secNum : tracker.touchedSections)
		tracker.holderHead[static_cast<std::size_t>(secNum)] = -1;
	tracker.touchedSections.clear();
	tracker.holderEntries.clear();

	// A component of two or more trains needs at least two trains that wait for other waiting trains.
	std::vector<std::vector<int>> components;
	if (nodesWithEdges < 2)
		return components;

	// Tarjan strongly connected components on 0 .. wCount - 1 using reused scratch arrays.
	tracker.tarjanIndex.assign(wCount, -1);
	tracker.tarjanLow.assign(wCount, 0);
	tracker.tarjanOnStack.assign(wCount, 0);
	tracker.tarjanStack.clear();
	tracker.tarjanSccId.assign(wCount, -1);
	tracker.tarjanFrames.clear();
	int nextIndex = 0;
	int nextCompId = 0;

	for (std::size_t start = 0; start < wCount; ++start) {
		if (tracker.tarjanIndex[start] != -1 || tracker.edgeStart[start] == tracker.edgeStart[start + 1])
			continue;
		tracker.tarjanIndex[start] = tracker.tarjanLow[start] = nextIndex++;
		tracker.tarjanStack.push_back(static_cast<int>(start));
		tracker.tarjanOnStack[start] = 1;
		tracker.tarjanFrames.push_back({static_cast<int>(start), tracker.edgeStart[start]});

		while (!tracker.tarjanFrames.empty()) {
			LockupTracker::TarjanFrame& frame = tracker.tarjanFrames.back();
			const int u = frame.node;
			const std::size_t edgeEnd = tracker.edgeStart[static_cast<std::size_t>(u) + 1];
			if (frame.edgePos < edgeEnd) {
				const int v = tracker.edgeDst[frame.edgePos++];
				const auto vSlot = static_cast<std::size_t>(v);
				if (tracker.tarjanIndex[vSlot] == -1) {
					tracker.tarjanIndex[vSlot] = tracker.tarjanLow[vSlot] = nextIndex++;
					tracker.tarjanStack.push_back(v);
					tracker.tarjanOnStack[vSlot] = 1;
					tracker.tarjanFrames.push_back({v, tracker.edgeStart[vSlot]});
				} else if (tracker.tarjanOnStack[vSlot] != 0) {
					tracker.tarjanLow[static_cast<std::size_t>(u)] =
						std::min(tracker.tarjanLow[static_cast<std::size_t>(u)], tracker.tarjanIndex[vSlot]);
				}
			} else {
				const auto uSlot = static_cast<std::size_t>(u);
				if (tracker.tarjanLow[uSlot] == tracker.tarjanIndex[uSlot]) {
					const int compId = nextCompId++;
					if (tracker.tarjanStack.back() == u) {
						tracker.tarjanStack.pop_back();
						tracker.tarjanOnStack[uSlot] = 0;
						tracker.tarjanSccId[uSlot] = compId;
					} else {
						std::vector<int>& comp = components.emplace_back();
						while (true) {
							const int member = tracker.tarjanStack.back();
							tracker.tarjanStack.pop_back();
							tracker.tarjanOnStack[static_cast<std::size_t>(member)] = 0;
							tracker.tarjanSccId[static_cast<std::size_t>(member)] = compId;
							comp.push_back(member);
							if (member == u)
								break;
						}
						std::sort(comp.begin(), comp.end(), [&tracker](int a, int b) {
							return tracker.waiting[static_cast<std::size_t>(a)] < tracker.waiting[static_cast<std::size_t>(b)];
						});
					}
				}
				tracker.tarjanFrames.pop_back();
				if (!tracker.tarjanFrames.empty()) {
					const auto parent = static_cast<std::size_t>(tracker.tarjanFrames.back().node);
					tracker.tarjanLow[parent] = std::min(tracker.tarjanLow[parent], tracker.tarjanLow[uSlot]);
				}
			}
		}
	}
	return components;
}

/// Describes a component (slots in tracker.waiting ordered by train index) as a lock-up from startStep: each train with the
// section it waits for and the first train of the component that holds it.
TrainLockup describeLockup(const SimulationRun& run, LockupTracker& tracker, int startStep, const std::vector<int>& members) {
	ensureStubRelated(tracker, run.infra);
	const auto trainName = [&run, &tracker](int slot) -> const std::string& {
		return run.trains[static_cast<std::size_t>(tracker.waiting[static_cast<std::size_t>(slot)])].trainDescription;
	};
	TrainLockup lockup;
	lockup.startStep = startStep;
	const int component = tracker.tarjanSccId[static_cast<std::size_t>(members.front())];
	for (const int member : members) {
		const auto slot = static_cast<std::size_t>(member);
		// Every train of a component waits for another one of it, and the edges keep the ascending train order of the blockers.
		int blocker = -1;
		for (std::size_t e = tracker.edgeStart[slot]; blocker < 0 && e < tracker.edgeStart[slot + 1]; ++e) {
			if (tracker.tarjanSccId[static_cast<std::size_t>(tracker.edgeDst[e])] == component)
				blocker = tracker.edgeDst[e];
		}
		const std::string& section = *tracker.waitingSectionPtr[slot];
		const int secNum = lookupSectionNumber(run.infra, section);
		if (secNum >= 0 && tracker.stubRelated[static_cast<std::size_t>(secNum)] != 0)
			lockup.stubHint = true;
		lockup.waits.push_back({trainName(member), section, trainName(blocker)});
	}
	return lockup;
}

/// Follows the candidates with this step's components: a component continues every candidate that shares a train with it, keeping
// the earliest start, and is reported once it has lasted kLockupThresholdSeconds. A reported lock-up ends only when one of its
// trains moves or leaves the network; any other candidate ends with the step that has no component for it.
void trackCandidates(SimulationRun& run, LockupTracker& tracker, int step, const std::vector<std::vector<int>>& components) {
	std::vector<LockupTracker::Candidate>& candidates = tracker.candidates;
	const auto stepIndex = static_cast<std::size_t>(step);
	const auto moved = [&run, stepIndex](int index) {
		const Train& train = run.trains[static_cast<std::size_t>(index)];
		return !train.CanEnter || train.OutOfSimulation || train.instant_train_speed[stepIndex] > 0.0;
	};
	candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
						 [&moved](const LockupTracker::Candidate& candidate) {
							 return candidate.reported && std::any_of(candidate.trains.begin(), candidate.trains.end(), moved);
						 }),
		candidates.end());

	std::vector<LockupTracker::Candidate> next;
	std::vector<char> continued(candidates.size(), 0);
	for (const std::vector<int>& members : components) {
		LockupTracker::Candidate current;
		current.startStep = step;
		for (const int member : members)
			current.trains.push_back(tracker.waiting[static_cast<std::size_t>(member)]);
		for (std::size_t c = 0; c < candidates.size(); ++c) {
			const std::vector<int>& earlier = candidates[c].trains;
			if (std::none_of(current.trains.begin(), current.trains.end(),
					[&earlier](int index) { return std::binary_search(earlier.begin(), earlier.end(), index); }))
				continue;
			continued[c] = 1;
			current.startStep = std::min(current.startStep, candidates[c].startStep);
			current.reported = current.reported || candidates[c].reported;
		}
		if (!current.reported && (step - current.startStep) * timestep >= kLockupThresholdSeconds) {
			current.reported = true;
			run.lockups.push_back(describeLockup(run, tracker, current.startStep, members));
		}
		next.push_back(std::move(current));
	}
	// A reported lock-up stays while its trains stand without a wait cycle, for example during a breakdown.
	for (std::size_t c = 0; c < candidates.size(); ++c) {
		if (candidates[c].reported && continued[c] == 0)
			next.push_back(std::move(candidates[c]));
	}
	candidates = std::move(next);
}

/// Lists the trains of a lock-up in order.
std::string joinTrainList(const std::vector<LockupWait>& waits) {
	std::string text;
	for (std::size_t i = 0; i < waits.size(); ++i) {
		if (i > 0)
			text += ", ";
		text += waits[i].trainId;
	}
	return text;
}

/// Formats the blocked sections and holders in order.
std::string joinWaitPairs(const std::vector<LockupWait>& waits) {
	std::string text;
	for (std::size_t i = 0; i < waits.size(); ++i) {
		if (i > 0)
			text += "; ";
		text += waits[i].trainId + " waits for " + waits[i].sectionId + " held by " + waits[i].heldById;
	}
	return text;
}

} // namespace

void noteStandingTrainForLockups(SimulationRun& run, const Train& train, int step) {
	LockupTracker& tracker = run.lockupTracker;
	if (tracker.candidatesStep != step || run.numTrains < 2)
		return;
	const Train* const first = run.trains.data();
	if (std::less<const Train*>()(&train, first) || !std::less<const Train*>()(&train, first + run.trains.size()))
		return;
	tracker.waiting.push_back(static_cast<int>(&train - first));
}

void detectLockups(SimulationRun& run, int step) {
	LockupTracker& tracker = run.lockupTracker;
	if (step <= 0 || (tracker.waiting.size() < 2 && tracker.candidates.empty()))
		return;
	keepTrainsThatWantToMove(run, tracker, step);
	trackCandidates(run, tracker, step, waitComponents(run, tracker, step));
}

std::string formatLockupNotice(const TrainLockup& lockup, long long startOffsetSeconds) {
	const long long simSeconds = static_cast<long long>(std::llround(lockup.startStep * timestep));
	std::string text = "Lock-up from " + formatSimTime(simSeconds, startOffsetSeconds)
		+ " (" + joinTrainList(lockup.waits) + "): " + joinWaitPairs(lockup.waits) + ".";
	if (lockup.stubHint)
		text += std::string(" ") + kLockupStubHint;
	return text;
}

void printLockups(const SimulationRun& run, const std::string& outputFolder) {
	if (run.lockups.empty())
		return;
	const std::string path = outputFolder + "/Lockups.txt";
	std::ofstream output = openRunOutputFile(path, std::ios::binary);
	output << "StartTime\tStartStep[s]\tTrains\tWaiting\tHint\n";
	for (const TrainLockup& lockup : run.lockups) {
		const double startSeconds = lockup.startStep * timestep;
		const long long simSeconds = static_cast<long long>(std::llround(startSeconds));
		output << formatSimTime(simSeconds, run.settings.startingSimulationTime) << "\t"
			   << startSeconds << "\t"
			   << joinTrainList(lockup.waits) << "\t"
			   << joinWaitPairs(lockup.waits) << "\t"
			   << (lockup.stubHint ? kLockupStubHint : "-") << "\n";
	}
	closeRunOutputFile(output, path);
}
