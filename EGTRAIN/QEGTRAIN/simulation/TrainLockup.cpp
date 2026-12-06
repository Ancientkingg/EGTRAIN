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

/// Lazily initializes per-infrastructure tables once (O(routes + sections + boundaries)); per-route occupation
// and stub markers are populated on demand only when needed.
bool ensureBaseCache(LockupTracker& tracker, const RunInfrastructure& infra) {
	const std::size_t routeCount = infra.routes.size();
	const std::size_t sectionCount = infra.sectionIdNumbers.size();
	if (routeCount == 0 || sectionCount == 0 || infra.routeSectionNumbers.size() != routeCount)
		return false;
	if (tracker.cacheBuilt && tracker.cachedRouteCount == routeCount && tracker.cachedSectionCount == sectionCount)
		return true;

	tracker.routeOccupiedBuilt.assign(routeCount, 0);
	tracker.routeSectionOccupied.assign(routeCount, {});
	tracker.movingDivBaseBlocks.assign(routeCount, {});
	tracker.hasStationBoundary.assign(sectionCount, 0);
	for (const StationBoundarySection& boundary : infra.stationBoundaries) {
		if (!boundary.entrance)
			continue;
		const int secNum = lookupSectionNumber(infra, boundary.entrance->ID);
		if (secNum >= 0 && static_cast<std::size_t>(secNum) < sectionCount)
			tracker.hasStationBoundary[static_cast<std::size_t>(secNum)] = 1;
	}
	tracker.stubRelated.clear();
	tracker.stubRelatedBuilt = false;
	tracker.holderHead.assign(sectionCount, -1);
	tracker.cacheBuilt = true;
	tracker.cachedRouteCount = routeCount;
	tracker.cachedSectionCount = sectionCount;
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
	tracker.movingDivBaseBlocks[r].resize(static_cast<std::size_t>(count));
	InfraSectionMap sectionMap;
	for (int h = 0; h < count; ++h) {
		const Section& sec = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		std::vector<int>& occ = tracker.routeSectionOccupied[r][static_cast<std::size_t>(h)];
		appendUnique(occ, nums[static_cast<std::size_t>(h)]);
		for (int c = 0; c < sec.N_ConnectedBS; ++c)
			appendUnique(occ, lookupSectionNumber(infra, sec.IDConnectedBS[c]));

		if (sec.withSwitchDiv) {
			ConnectedSectionIdentity fallback;
			if (const ConnectedSectionIdentity* const parsed = infra.connectedSectionIdentity(sec.ID, fallback)) {
				int num1 = lookupSectionNumber(infra, parsed->firstBlockId);
				int num2 = lookupSectionNumber(infra, parsed->secondBlockId);
				if (isMovingBlockLevel(sec.SignallingLevel)) {
					const int prevTrack = route.sequence_of_block_sections[static_cast<std::size_t>(h > 0 ? h - 1 : 0)].trackLineId;
					if (sec.SecondConnectedTrackLineID == prevTrack)
						std::swap(num1, num2);
					tracker.movingDivBaseBlocks[r][static_cast<std::size_t>(h)] = {num1, num2};
				} else {
					appendUnique(occ, num1);
					appendUnique(occ, num2);
				}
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
	if (tracker.stubRelatedBuilt)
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
	tracker.stubRelatedBuilt = true;
}

/// True when a standing train in the network wants to move at step: past its departure time and not held by dwell,
// schedule, connection hold, split wait, run end (cancellation, handover, breakdown run-end), or breakdown hold.
bool trainWantsToMove(const SimulationRun& run, LockupTracker& tracker, const Train& train, int trainIdx, int step) {
	if (step < train.departure_time || train.connectionHold >= 0)
		return false;
	if (train.StoppedForServiceStop) {
		if (step == train.stop)
			return false;
		const auto slot = static_cast<std::size_t>(trainIdx);
		int stopIdx = -1;
		if (slot < tracker.cachedStopStart.size() && tracker.cachedStopStart[slot] == train.stop) {
			stopIdx = tracker.cachedStopIndex[slot];
		} else {
			stopIdx = train.serviceStopOf(train.CurrentServiceStop);
			if (slot < tracker.cachedStopStart.size()) {
				tracker.cachedStopStart[slot] = train.stop;
				tracker.cachedStopIndex[slot] = stopIdx;
			}
		}
		if (stopIdx >= 0 && stopIdx < static_cast<int>(train.Stations.size())) {
			if (stopIdx == train.runEndStop)
				return false;
			const Node& station = train.Stations[static_cast<std::size_t>(stopIdx)];
			const double stopTimeNow = station.StepStopped > station.StopTime ? 0.0 : station.StopTime;
			if ((step - train.stop) <= stopTimeNow || step <= train.earliestDepartureAt(stopIdx))
				return false;
			if (stopIdx == train.runStartStop && train.partInTheWay(step) >= 0)
				return false;
		}
	}
	if (!run.incidents.empty() && Incident_Holds_Train(run, train.trainDescription, step))
		return false;
	return true;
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

/// Resolves the train named by a movement authority using the run index.
int trainIndexByDescription(const SimulationRun& run, const std::string& description) {
	const auto found = run.trainIndex.find(description);
	if (found != run.trainIndex.end() && found->second >= 0 && found->second < run.numTrains
		&& run.trains[static_cast<std::size_t>(found->second)].trainDescription == description)
		return found->second;
	for (int i = 0; i < run.numTrains; ++i) {
		if (run.trains[static_cast<std::size_t>(i)].trainDescription == description)
			return i;
	}
	return -1;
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

/// Appends waiting trains of the opposite direction that hold, reserve or block the way out of single-track limit limitIdx for routeIdx.
void addSingleTrackBlockers(SimulationRun& run, const LockupTracker& tracker, std::size_t limitIdx, int routeIdx, int selfTrain,
	int step, std::vector<int>& blockers) {
	const RunInfrastructure& infra = run.infra;
	const std::size_t routeCount = infra.routes.size();
	if (limitIdx >= infra.singleTrackLimits.size() || routeIdx < 0 || static_cast<std::size_t>(routeIdx) >= routeCount)
		return;
	const bool selfReversed = infra.routes[static_cast<std::size_t>(routeIdx)].reversed_direction;

	const std::size_t slot = limitIdx * routeCount + static_cast<std::size_t>(routeIdx);
	if (slot < infra.singleTrackWayOutTrains.size()) {
		for (const int other : infra.singleTrackWayOutTrains[slot]) {
			if (other != selfTrain && other >= 0 && static_cast<std::size_t>(other) < tracker.isWaiting.size()
				&& tracker.isWaiting[static_cast<std::size_t>(other)] != 0)
				appendUnique(blockers, other);
		}
	}
	if (limitIdx < infra.singleTrackReservations.size()) {
		for (const SingleTrackReservation& reservation : infra.singleTrackReservations[limitIdx]) {
			const int other = reservation.trainIndex;
			if (other != selfTrain && other >= 0 && static_cast<std::size_t>(other) < tracker.isWaiting.size()
				&& tracker.isWaiting[static_cast<std::size_t>(other)] != 0
				&& reservation.routeIndex >= 0 && static_cast<std::size_t>(reservation.routeIndex) < routeCount
				&& infra.routes[static_cast<std::size_t>(reservation.routeIndex)].reversed_direction != selfReversed)
				appendUnique(blockers, other);
		}
	}
	const int delayedIndex = step - static_cast<int>(run.signallingDelay / timestep);
	for (const int other : tracker.waiting) {
		if (other == selfTrain)
			continue;
		const Train& otherTrain = run.trains[static_cast<std::size_t>(other)];
		if (otherTrain.indexOfRoute < 0 || static_cast<std::size_t>(otherTrain.indexOfRoute) >= routeCount)
			continue;
		if (infra.routes[static_cast<std::size_t>(otherTrain.indexOfRoute)].reversed_direction == selfReversed)
			continue;
		if (!singleTrackRouteHasZone(run, otherTrain.indexOfRoute))
			continue;
		if (delayedIndex < 0 || delayedIndex >= static_cast<int>(otherTrain.instant_spatial_position.size()))
			continue;
		const double otherHead = otherTrain.instant_spatial_position[static_cast<std::size_t>(delayedIndex)];
		const double otherTail = otherHead - otherTrain.train_length;
		const SingleTrackZone& zone = singleTrackZone(run, limitIdx, otherTrain.indexOfRoute);
		for (const auto& interval : zone.intervals) {
			if (interval.first <= otherHead && otherTail < interval.second) {
				appendUnique(blockers, other);
				break;
			}
		}
	}
}

/// Resolves which waiting train(s) hold trainIdx into blockers and returns a pointer to the blocked section ID string,
// or nullptr when trainIdx has no waiting-train blocker. Reuses the blocker buffer.
const std::string* resolveWaitingTrain(SimulationRun& run, const LockupTracker& tracker, int trainIdx, int hHead, int step,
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

	// Step A: active movement authority hold (moving-block TrainEnd / DivergingSwitchOccupied, or single-track / failure EoA).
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
		if (activeMa->type == AuthorityKind::SignalFailure) {
			const std::string& desc = activeMa->TrainInfo.trainDescription;
			const std::string_view stPrefix(kSingleTrackAuthorityPrefix);
			if (desc.size() >= stPrefix.size() && desc.compare(0, stPrefix.size(), stPrefix) == 0) {
				const std::string_view limitBlock = std::string_view(desc).substr(stPrefix.size());
				for (std::size_t l = 0; l < infra.singleTrackLimits.size(); ++l) {
					if (std::get<0>(infra.singleTrackLimits[l]) == limitBlock) {
						addSingleTrackBlockers(run, tracker, l, routeIdx, trainIdx, step, blockers);
						break;
					}
				}
				if (!blockers.empty()) {
					std::sort(blockers.begin(), blockers.end());
					return !activeMa->TrainInfo.NextSectionID.empty() && !isNoneId(activeMa->TrainInfo.NextSectionID)
						? &activeMa->TrainInfo.NextSectionID
						: &activeMa->BSID;
				}
			} else {
				// Signal failure or track closure incident holds the train, not another train.
				return nullptr;
			}
		} else if (activeMa->type == AuthorityKind::TrainEnd || activeMa->type == AuthorityKind::DivergingSwitchOccupied) {
			const int holder = trainIndexByDescription(run, activeMa->TrainInfo.trainDescription);
			if (holder >= 0 && holder != trainIdx && static_cast<std::size_t>(holder) < tracker.isWaiting.size()
				&& tracker.isWaiting[static_cast<std::size_t>(holder)] != 0) {
				blockers.push_back(holder);
				return !activeMa->BSID.empty() && !isNoneId(activeMa->BSID)
					? &activeMa->BSID
					: &activeMa->TrainInfo.CurrentSectionID;
			}
		}
	}

	// Step B: fixed-block aspect or closed moving-block-to-fixed-block border.
	if (!hasNext)
		return nullptr;
	const Section& next = route.sequence_of_block_sections[static_cast<std::size_t>(hHead + 1)];
	const bool baccRedRedOnCur = cur.SignallingLevel == levelValue(SignallingLevel::Bacc) && cur.state == SignalState::RedRed;
	const bool redOnCur = cur.state == SignalState::Red;
	const bool nextBlockedDirectly = next.code == 0.0 && (atSectionEnd || redOnCur || baccRedRedOnCur || closedBorder);
	const bool nextBlockedByBaccBuffer = !nextBlockedDirectly
		&& next.SignallingLevel == levelValue(SignallingLevel::Bacc)
		&& next.state == SignalState::RedRed
		&& hHead + 2 < route.N_Block_Sections
		&& route.sequence_of_block_sections[static_cast<std::size_t>(hHead + 2)].code == 0.0
		&& (atSectionEnd || redOnCur);

	if (!nextBlockedDirectly && !nextBlockedByBaccBuffer)
		return nullptr;

	const int occIdx = nextBlockedDirectly ? (hHead + 1) : (hHead + 2);
	const Section& occSec = route.sequence_of_block_sections[static_cast<std::size_t>(occIdx)];
	if (!run.incidents.empty() && sectionBlockedByIncident(run, occSec.ID, step))
		return nullptr;

	const std::vector<int>& routeNums = infra.routeSectionNumbers[static_cast<std::size_t>(routeIdx)];
	const int occSecNum = routeNums[static_cast<std::size_t>(occIdx)];
	// 1. Direct and connected-section holders.
	addHoldersOfSection(tracker, occSecNum, trainIdx, blockers);

	// 2. Double-switch exit lookahead (activateMixedSignallingSystem marks first half occupied when exit is occupied).
	if (occIdx + 2 < route.N_Block_Sections && isFixedBlockLevel(occSec.SignallingLevel)
		&& occSec.end_node.virtualSignal
		&& route.sequence_of_block_sections[static_cast<std::size_t>(occIdx + 1)].start_node.virtualSignal) {
		addHoldersOfSection(tracker, routeNums[static_cast<std::size_t>(occIdx + 2)], trainIdx, blockers);
	}

	// 3. Station boundary entrance protection (checked only when occSecNum is a configured boundary entrance).
	if (occSecNum >= 0 && static_cast<std::size_t>(occSecNum) < tracker.hasStationBoundary.size()
		&& tracker.hasStationBoundary[static_cast<std::size_t>(occSecNum)] != 0) {
		for (const StationBoundarySection& boundary : infra.stationBoundaries) {
			if (!boundary.entrance || boundary.entrance->ID != occSec.ID || boundary.direction != route.reversed_direction)
				continue;
			for (int b = occIdx + 1; b < route.N_Block_Sections; ++b) {
				addHoldersOfSection(tracker, routeNums[static_cast<std::size_t>(b)], trainIdx, blockers);
				if (boundary.exit && boundary.exit->ID == route.sequence_of_block_sections[static_cast<std::size_t>(b)].ID)
					break;
			}
		}
	}

	// 4. Single-track closures and opposing holds affecting occIdx on this route.
	if (!infra.singleTrackLimits.empty() && singleTrackRouteHasZone(run, routeIdx)) {
		const std::size_t routeCount = infra.routes.size();
		const int direction = route.reversed_direction ? -1 : 1;
		for (std::size_t l = 0; l < infra.singleTrackLimits.size(); ++l) {
			const SingleTrackZone& zone = singleTrackZone(run, l, routeIdx);
			const std::size_t slot = l * routeCount + static_cast<std::size_t>(routeIdx);
			const bool closedHere = slot < infra.singleTrackClosures.size() && infra.singleTrackClosures[slot] >= 0
				&& (infra.singleTrackClosures[slot] == occIdx || zone.first == occIdx);
			const bool heldHere = l < infra.singleTrackHeld.size() && infra.singleTrackHeld[l] != 0
				&& infra.singleTrackHeld[l] != direction
				&& std::find(zone.sectionIDs.begin(), zone.sectionIDs.end(), occSec.ID) != zone.sectionIDs.end();
			if (closedHere || heldHere)
				addSingleTrackBlockers(run, tracker, l, routeIdx, trainIdx, step, blockers);
		}
	}

	if (blockers.empty())
		return nullptr;
	std::sort(blockers.begin(), blockers.end());
	return &next.ID;
}

/// Enumerates simple cycles once each, starting at their smallest train index, within one strongly connected component.
std::vector<std::vector<int>> extractCyclesFromScc(const std::vector<int>& nodes, LockupTracker& tracker, int component) {
	std::vector<std::vector<int>> cycles;
	for (const int start : nodes) {
		tracker.tarjanStack = {start};
		tracker.tarjanOnStack[static_cast<std::size_t>(start)] = 1;
		tracker.tarjanFrames = {{start, tracker.edgeStart[static_cast<std::size_t>(start)]}};
		while (!tracker.tarjanFrames.empty()) {
			LockupTracker::TarjanFrame& frame = tracker.tarjanFrames.back();
			if (frame.edgePos == tracker.edgeStart[static_cast<std::size_t>(frame.node) + 1]) {
				tracker.tarjanOnStack[static_cast<std::size_t>(frame.node)] = 0;
				tracker.tarjanFrames.pop_back();
				tracker.tarjanStack.pop_back();
				continue;
			}
			const int next = tracker.edgeDst[frame.edgePos++];
			const auto slot = static_cast<std::size_t>(next);
			if (next == start) {
				if (tracker.tarjanStack.size() >= 2)
					cycles.push_back(tracker.tarjanStack);
			} else if (tracker.tarjanSccId[slot] == component && tracker.tarjanOnStack[slot] == 0
				&& tracker.waiting[slot] > tracker.waiting[static_cast<std::size_t>(start)]) {
				tracker.tarjanStack.push_back(next);
				tracker.tarjanOnStack[slot] = 1;
				tracker.tarjanFrames.push_back({next, tracker.edgeStart[slot]});
			}
		}
	}
	return cycles;
}

/// Lists the trains of a cycle in traversal order.
std::string joinTrainList(const std::vector<LockupWait>& waits) {
	std::string text;
	for (std::size_t i = 0; i < waits.size(); ++i) {
		if (i > 0)
			text += ", ";
		text += waits[i].trainId;
	}
	return text;
}

/// Formats the blocked sections and holders in traversal order.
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

void LockupTracker::clear() {
	cacheBuilt = false;
	stubRelatedBuilt = false;
	cachedRouteCount = 0;
	cachedSectionCount = 0;
	routeOccupiedBuilt.clear();
	routeSectionOccupied.clear();
	movingDivBaseBlocks.clear();
	hasStationBoundary.clear();
	stubRelated.clear();
	activeCycles.clear();
	candidatesStep = -1;
	waiting.clear();
	waitingHeadSection.clear();
	waitingTailSection.clear();
	waitingSectionPtr.clear();
	isWaiting.clear();
	waitingPosition.clear();
	cachedStopIndex.clear();
	cachedStopStart.clear();
	holderHead.clear();
	touchedSections.clear();
	holderEntries.clear();
	edgeStart.clear();
	edgeDst.clear();
	scratchBlockers.clear();
	tarjanIndex.clear();
	tarjanLow.clear();
	tarjanOnStack.clear();
	tarjanStack.clear();
	tarjanSccId.clear();
	tarjanFrames.clear();
}

void noteStandingTrainForLockups(SimulationRun& run, const Train& train, int step) {
	LockupTracker& tracker = run.lockupTracker;
	if (tracker.candidatesStep != step || run.numTrains < 2)
		return;
	const Train* const first = run.trains.data();
	if (std::less<const Train*>()(&train, first) || !std::less<const Train*>()(&train, first + run.trains.size()))
		return;
	const int trainIndex = static_cast<int>(&train - first);
	tracker.waiting.push_back(trainIndex);
}

void detectLockups(SimulationRun& run, int step) {
	if (step <= 0 || timestep <= 0.0 || run.numTrains < 2)
		return;

	LockupTracker& tracker = run.lockupTracker;
	const int trainCount = std::min(run.numTrains, static_cast<int>(run.trains.size()));
	const int routeCount = static_cast<int>(run.infra.routes.size());
	const auto stepIndex = static_cast<std::size_t>(step);

	if (tracker.waiting.size() < 2) {
		tracker.activeCycles.clear();
		return;
	}
	if (tracker.cachedStopStart.size() < run.trains.size()) {
		tracker.cachedStopIndex.assign(run.trains.size(), -1);
		tracker.cachedStopStart.assign(run.trains.size(), -1);
	}
	// Holds are checked after passenger interaction and connection updates, which can release a train in this step.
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
		if (trainWantsToMove(run, tracker, train, i, step))
			tracker.waiting[kept++] = i;
	}
	tracker.waiting.resize(kept);

	if (tracker.waiting.size() < 2) {
		tracker.activeCycles.clear();
		return;
	}

	const RunInfrastructure& infra = run.infra;
	if (!ensureBaseCache(tracker, infra)) {
		tracker.activeCycles.clear();
		return;
	}

	if (tracker.isWaiting.size() < static_cast<std::size_t>(trainCount)) {
		tracker.isWaiting.assign(static_cast<std::size_t>(trainCount), 0);
		tracker.waitingPosition.assign(static_cast<std::size_t>(trainCount), -1);
	}

	const int delayedIndex = step - static_cast<int>(run.signallingDelay / timestep);
	if (delayedIndex < 0) {
		tracker.activeCycles.clear();
		return;
	}

	tracker.waitingHeadSection.clear();
	tracker.waitingTailSection.clear();

	// Compact waiting in place to trains on a valid section of their route and mark them in the lookup tables.
	std::size_t writePos = 0;
	for (std::size_t readPos = 0; readPos < tracker.waiting.size(); ++readPos) {
		const int trainIdx = tracker.waiting[readPos];
		const Train& train = run.trains[static_cast<std::size_t>(trainIdx)];
		const Route& route = infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
		const double head = train.instant_spatial_position[stepIndex];
		const int hHead = findHeadSection(route, train, step, head);
		if (hHead < 0)
			continue;
		const double delayedHead = delayedIndex < static_cast<int>(train.instant_spatial_position.size())
			? train.instant_spatial_position[static_cast<std::size_t>(delayedIndex)]
			: head;
		const int hTail = findTailSection(route, hHead, delayedHead - train.train_length);
		const int localPos = static_cast<int>(writePos);
		tracker.waiting[writePos++] = trainIdx;
		tracker.waitingHeadSection.push_back(hHead);
		tracker.waitingTailSection.push_back(hTail);
		tracker.isWaiting[static_cast<std::size_t>(trainIdx)] = 1;
		tracker.waitingPosition[static_cast<std::size_t>(trainIdx)] = localPos;
	}
	tracker.waiting.resize(writePos);

	const auto cleanupScratch = [&tracker]() {
		for (const int trainIdx : tracker.waiting) {
			tracker.isWaiting[static_cast<std::size_t>(trainIdx)] = 0;
			tracker.waitingPosition[static_cast<std::size_t>(trainIdx)] = -1;
		}
		for (const int secNum : tracker.touchedSections)
			tracker.holderHead[static_cast<std::size_t>(secNum)] = -1;
		tracker.touchedSections.clear();
		tracker.holderEntries.clear();
	};

	if (tracker.waiting.size() < 2) {
		cleanupScratch();
		tracker.activeCycles.clear();
		return;
	}

	// Build section-to-waiting-train occupation map using lazily populated per-route integer section numbers.
	for (std::size_t w = 0; w < tracker.waiting.size(); ++w) {
		const int trainIdx = tracker.waiting[w];
		const Train& train = run.trains[static_cast<std::size_t>(trainIdx)];
		const auto r = static_cast<std::size_t>(train.indexOfRoute);
		ensureRouteOccupied(tracker, infra, r);
		const Route& route = infra.routes[r];
		const double tail = (delayedIndex < static_cast<int>(train.instant_spatial_position.size())
									? train.instant_spatial_position[static_cast<std::size_t>(delayedIndex)]
									: train.instant_spatial_position[stepIndex])
			- train.train_length;
		const int hTail = tracker.waitingTailSection[w];
		const int hHead = tracker.waitingHeadSection[w];
		for (int h = hTail; h <= hHead; ++h) {
			for (const int secNum : tracker.routeSectionOccupied[r][static_cast<std::size_t>(h)])
				recordHolder(tracker, secNum, trainIdx);
			const Section& sec = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
			if (sec.withSwitchDiv && isMovingBlockLevel(sec.SignallingLevel)) {
				const LockupTracker::MovingDivBaseBlocks base = tracker.movingDivBaseBlocks[r][static_cast<std::size_t>(h)];
				if (tail < sec.XStartSwitch * 1000.0) {
					recordHolder(tracker, base.firstNumber, trainIdx);
				} else if (tail < sec.XEndSwitch * 1000.0) {
					recordHolder(tracker, base.firstNumber, trainIdx);
					recordHolder(tracker, base.secondNumber, trainIdx);
				} else {
					recordHolder(tracker, base.secondNumber, trainIdx);
				}
			}
		}
	}

	// Resolve wait-for edges among waiting trains into reused flat buffers.
	const std::size_t wCount = tracker.waiting.size();
	tracker.edgeStart.resize(wCount + 1);
	tracker.edgeDst.clear();
	tracker.waitingSectionPtr.resize(wCount);
	int nodesWithEdges = 0;
	for (std::size_t w = 0; w < wCount; ++w) {
		tracker.edgeStart[w] = tracker.edgeDst.size();
		const std::string* const secPtr =
			resolveWaitingTrain(run, tracker, tracker.waiting[w], tracker.waitingHeadSection[w], step, tracker.scratchBlockers);
		tracker.waitingSectionPtr[w] = secPtr;
		for (const int blockerTrain : tracker.scratchBlockers) {
			const int localDst = tracker.waitingPosition[static_cast<std::size_t>(blockerTrain)];
			if (localDst >= 0)
				tracker.edgeDst.push_back(localDst);
		}
		if (tracker.edgeDst.size() > tracker.edgeStart[w])
			++nodesWithEdges;
	}
	tracker.edgeStart[wCount] = tracker.edgeDst.size();

	// A cycle of >= 2 trains requires at least 2 waiting trains to be blocked by other waiting trains.
	if (nodesWithEdges < 2) {
		cleanupScratch();
		tracker.activeCycles.clear();
		return;
	}

	// Tarjan strongly connected components on 0 .. wCount - 1 using reused scratch arrays.
	tracker.tarjanIndex.assign(wCount, -1);
	tracker.tarjanLow.assign(wCount, 0);
	tracker.tarjanOnStack.assign(wCount, 0);
	tracker.tarjanStack.clear();
	tracker.tarjanSccId.assign(wCount, -1);
	tracker.tarjanFrames.clear();
	std::vector<std::vector<int>> multiNodeSccs;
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
						multiNodeSccs.emplace_back();
						std::vector<int>& comp = multiNodeSccs.back();
						while (true) {
							const int member = tracker.tarjanStack.back();
							tracker.tarjanStack.pop_back();
							tracker.tarjanOnStack[static_cast<std::size_t>(member)] = 0;
							tracker.tarjanSccId[static_cast<std::size_t>(member)] = compId;
							comp.push_back(member);
							if (member == u)
								break;
						}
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

	if (multiNodeSccs.empty()) {
		cleanupScratch();
		tracker.activeCycles.clear();
		return;
	}

	ensureStubRelated(tracker, infra);

	// Collect current step's canonical cycles.
	std::vector<LockupTracker::ActiveCycle> currentCycles;
	currentCycles.reserve(multiNodeSccs.size());
	for (const std::vector<int>& compNodes : multiNodeSccs) {
		const int compId = tracker.tarjanSccId[static_cast<std::size_t>(compNodes.front())];
		for (const std::vector<int>& cycleLocal : extractCyclesFromScc(compNodes, tracker, compId)) {
			LockupTracker::ActiveCycle cycle;
			cycle.startStep = step;
			cycle.trainIndices.reserve(cycleLocal.size());
			cycle.waits.reserve(cycleLocal.size());
			for (std::size_t k = 0; k < cycleLocal.size(); ++k) {
				const int localCur = cycleLocal[k];
				const int localNext = cycleLocal[(k + 1) % cycleLocal.size()];
				const int curTrain = tracker.waiting[static_cast<std::size_t>(localCur)];
				const int nextTrain = tracker.waiting[static_cast<std::size_t>(localNext)];
				cycle.trainIndices.push_back(curTrain);
				const std::string* const secPtr = tracker.waitingSectionPtr[static_cast<std::size_t>(localCur)];
				const std::string secId = secPtr ? *secPtr : std::string();
				const int secNum = lookupSectionNumber(infra, secId);
				if (secNum >= 0 && static_cast<std::size_t>(secNum) < tracker.stubRelated.size()
					&& tracker.stubRelated[static_cast<std::size_t>(secNum)] != 0)
					cycle.stubHint = true;
				cycle.waits.push_back({run.trains[static_cast<std::size_t>(curTrain)].trainDescription,
					secId, run.trains[static_cast<std::size_t>(nextTrain)].trainDescription});
			}
			currentCycles.push_back(std::move(cycle));
		}
	}

	std::sort(currentCycles.begin(), currentCycles.end(),
		[](const LockupTracker::ActiveCycle& a, const LockupTracker::ActiveCycle& b) {
			return a.trainIndices < b.trainIndices;
		});

	std::vector<LockupTracker::ActiveCycle> nextActive;
	nextActive.reserve(currentCycles.size());
	for (LockupTracker::ActiveCycle& detected : currentCycles) {
		const auto existing = std::find_if(tracker.activeCycles.begin(), tracker.activeCycles.end(),
			[&detected](const LockupTracker::ActiveCycle& prev) { return prev.trainIndices == detected.trainIndices; });
		if (existing != tracker.activeCycles.end()) {
			nextActive.push_back(std::move(*existing));
		} else {
			nextActive.push_back(std::move(detected));
		}
		LockupTracker::ActiveCycle& active = nextActive.back();
		if (!active.reported && (step - active.startStep) * timestep >= kLockupThresholdSeconds) {
			active.reported = true;
			run.lockups.push_back(TrainLockup{active.startStep, active.waits, active.stubHint});
		}
	}
	tracker.activeCycles = std::move(nextActive);

	cleanupScratch();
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
