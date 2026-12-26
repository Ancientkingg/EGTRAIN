#pragma once

// The invariants of the moving block levels and of virtual coupling, checked in every step of a run. The characterization
// cases at levels 3 and 4 and the runs of test_virtual_coupling call check() once per step and finish() after the run.

#include "scene/SignallingLevel.h"
#include "simulation/RollingStock.h"
#include "simulation/Signalling.h"
#include "simulation/SimulationRun.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>

/// Checks in every step of a run that
/// - no two trains overlap on a section;
/// - on sections at levels 3 and 4 no train's head is closer to the tail of the train ahead in its direction than the minimum
///   safety margin, the end of authority that the train ahead reports, less the 2 mm before it where a braking curve ends. A rear
///   part of a split that has not left its first stop, behind the part ahead of it, and a train on its clear join approach behind
///   its partner are the exceptions;
/// - with the dynamic margin, there, a running train that is closer than the margin that applied in the step brakes with its full
///   service brake;
/// - a train in following mode follows a train that was in the network at the start of the step and runs ahead of it on its route,
///   on a section of its route or on one that overlaps it, and its head is on a section at level 4. Both hold at the end of the step,
///   or held at the end of the step before: the run sees positions with a delay of one step. When the train couples, the leader runs
///   on to the same next section, or is on the last section of its own route;
/// - a train is in following mode exactly when its last virtual coupling notice is Virtually coupled or Unintentional decoupling,
///   so that every coupling has a matching Decoupled notice, or the follower leaves the network, or the run ends with the pair
///   coupled.
class VirtualCouplingInvariants {
public:
	/// Checks the state of `run` at the end of `step`. Call it for every step, in order.
	void check(const SimulationRun& run, int step) {
		std::vector<Placement> placed;
		for (int index = 0; index < run.numTrains; ++index) {
			const Train& train = run.trains[static_cast<std::size_t>(index)];
			if (Placement placement; place(run, train, step, placement))
				placed.push_back(placement);
		}
		for (std::size_t a = 0; a < placed.size(); ++a)
			for (std::size_t b = a + 1; b < placed.size(); ++b)
				checkOverlap(placed[a], placed[b], step);
		for (const Placement& follower : placed)
			for (const Placement& ahead : placed)
				if (&follower != &ahead)
					checkMargin(run, follower, ahead, step);
		readNotices(run);
		std::map<std::string, std::string> leaders;
		std::set<std::string> following;
		for (const Placement& follower : placed)
			checkFollowing(run, follower, placed, step, leaders, following);
		m_leaders = std::move(leaders);
		m_following = std::move(following);
		m_inNetwork.clear();
		for (const Placement& placement : placed)
			m_inNetwork.insert(placement.train->trainDescription);
	}

	/// Checks the notices that the last step of the run added.
	void finish(const SimulationRun& run) { readNotices(run); }

	/// What went wrong, at most one line for each kind of problem and train or pair of trains.
	const std::vector<std::string>& problems() const { return m_problems; }

private:
	/// The part of a section that a train covers, between two places in the scene.
	struct Cover {
		std::string section; ///< ID of the section.
		double from = 0.0;	 ///< The lower of the two places (m).
		double to = 0.0;	 ///< The higher of the two places (m).
	};

	/// Where a train in the network is at the end of a step.
	struct Placement {
		const Train* train = nullptr; ///< The train.
		const Route* route = nullptr; ///< Its route.
		double head = 0.0;			  ///< Route position of its head (m).
		int headSection = 0;		  ///< Index on the route of the section of its head.
		std::vector<Cover> covers;	  ///< The sections under it, from the tail to the head.
	};

	/// Stop tolerance (m): a braking curve ends this far before the end of authority.
	static constexpr double kStopToleranceM = 0.002;
	/// Speeds (m/s) that differ by no more than this are equal.
	static constexpr double kSpeedToleranceMs = 1e-9;
	/// A train that settles at a stop moves back by millimetres, so overlaps up to this (m) are not counted.
	static constexpr double kOverlapToleranceM = 0.01;

	/// The index on `route` of the section that holds the route position `position` (m), or -1.
	static int sectionAt(const Route& route, double position) {
		for (int index = 0; index < route.N_Block_Sections; ++index) {
			const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(index)];
			if (position >= section.start_node.X * 1000 && position < section.end_node.X * 1000)
				return index;
		}
		return -1;
	}

	/// The index of the first section with the ID `id` on `route` from index `from` on, or -1.
	static int findSection(const Route& route, const std::string& id, int from) {
		for (int index = std::max(from, 0); index < route.N_Block_Sections; ++index)
			if (route.sequence_of_block_sections[static_cast<std::size_t>(index)].ID == id)
				return index;
		return -1;
	}

	/// Fills `placement` for `train` at the end of `step`; false when the train is not in the network then.
	static bool place(const SimulationRun& run, const Train& train, int step, Placement& placement) {
		if (!train.CanEnter || train.OutOfSimulation || train.indexOfRoute < 0 || train.indexOfRoute >= run.infra.numRoutes
			|| step < 0 || static_cast<std::size_t>(step) >= train.instant_spatial_position.size())
			return false;
		const Route& route = run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
		const double head = train.instant_spatial_position[static_cast<std::size_t>(step)];
		const int headSection = sectionAt(route, head);
		if (headSection < 0)
			return false;
		placement.train = &train;
		placement.route = &route;
		placement.head = head;
		placement.headSection = headSection;
		const double tail = head - train.train_length;
		for (int index = 0; index <= headSection; ++index) {
			const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(index)];
			const double end = section.end_node.X * 1000;
			if (end <= tail)
				continue;
			const double from = inScene(route, section, std::max(tail, section.start_node.X * 1000));
			const double to = inScene(route, section, std::min(head, end));
			placement.covers.push_back({section.ID, std::min(from, to), std::max(from, to)});
		}
		return true;
	}

	/// The place in the scene (m) of the route position `position` (m) on `section` of `route`. A section over a switch can begin at another
	/// place on one route than on another, where the route comes over a second switch in the same block.
	static double inScene(const Route& route, const Section& section, double position) {
		const double along = position - section.start_node.X * 1000;
		return section.GeoXBegNode + (route.reversed_direction ? -along : along);
	}

	/// The route position (m) on `route` of the route position `position` (m) on `section` of `other`, a route of the same direction, where
	/// `own` is that section on `route`.
	static double onRoute(const Route& route, const Section& own, const Route& other, const Section& section, double position) {
		const double along = inScene(other, section, position) - own.GeoXBegNode;
		return own.start_node.X * 1000 + (route.reversed_direction ? -along : along);
	}

	/// Records `text` once for each key.
	void report(const std::string& key, const std::string& text) {
		if (m_reported.insert(key).second)
			m_problems.push_back(text);
	}

	/// Two trains never cover the same stretch of a section.
	void checkOverlap(const Placement& a, const Placement& b, int step) {
		for (const Cover& first : a.covers)
			for (const Cover& second : b.covers) {
				const double overlap = std::min(first.to, second.to) - std::max(first.from, second.from);
				if (first.section == second.section && overlap > kOverlapToleranceM)
					report("overlap " + a.train->trainDescription + " " + b.train->trainDescription,
						a.train->trainDescription + " and " + b.train->trainDescription + " overlap by " + std::to_string(overlap) + " m on "
							+ first.section + " at step " + std::to_string(step));
			}
	}

	/// On sections at levels 3 and 4 the head of `follower` stays the minimum safety margin behind the tail of `ahead`, a train in the
	/// same direction whose tail is on the route of the follower at or after the section of its head.
	void checkMargin(const SimulationRun& run, const Placement& follower, const Placement& ahead, int step) {
		if (follower.route->reversed_direction != ahead.route->reversed_direction)
			return;
		// A rear part of a split stands right behind the parts ahead of it until it leaves its first stop (Train::isPartAhead), and a
		// train on its join approach closes up to its partner (Train::joinPartner): the two make one train.
		const Train& train = *follower.train;
		const int aheadIndex = static_cast<int>(ahead.train - run.trains.data());
		if ((train.isPartAhead(aheadIndex) && train.StationDepartures[train.runStartStop] < 0)
			|| train.joinsOnto(aheadIndex))
			return;
		const double tail = ahead.head - ahead.train->train_length;
		const int ownTail = sectionAt(*ahead.route, tail);
		if (ownTail < 0)
			return;
		const Section& tailSection = ahead.route->sequence_of_block_sections[static_cast<std::size_t>(ownTail)];
		const int routeTail = findSection(*follower.route, tailSection.ID, follower.headSection);
		if (routeTail < 0)
			return;
		const Section& followerTailSection = follower.route->sequence_of_block_sections[static_cast<std::size_t>(routeTail)];
		const Section& headSection = follower.route->sequence_of_block_sections[static_cast<std::size_t>(follower.headSection)];
		if (!isMovingBlockLevel(followerTailSection.SignallingLevel) || !isMovingBlockLevel(headSection.SignallingLevel))
			return;
		const double tailOnRoute = onRoute(*follower.route, followerTailSection, *ahead.route, tailSection, tail);
		if (tailOnRoute < followerTailSection.start_node.X * 1000)
			return; // The route of the follower does not come over that part of the section.
		// The train ahead is ahead when its head is ahead of the head of the follower, or off the route of the follower.
		const Section& aheadHeadSection = ahead.route->sequence_of_block_sections[static_cast<std::size_t>(ahead.headSection)];
		const int routeHead = findSection(*follower.route, aheadHeadSection.ID, routeTail);
		if (routeHead >= 0) {
			const Section& own = follower.route->sequence_of_block_sections[static_cast<std::size_t>(routeHead)];
			if (onRoute(*follower.route, own, *ahead.route, aheadHeadSection, ahead.head) <= follower.head)
				return;
		}
		const double gap = tailOnRoute - follower.head;
		const double margin = run.settings.endOfAuthorityMarginM;
		if (gap < margin - kStopToleranceM)
			report("margin " + follower.train->trainDescription + " " + ahead.train->trainDescription,
				follower.train->trainDescription + " is " + std::to_string(gap) + " m behind the tail of " + ahead.train->trainDescription
					+ " at step " + std::to_string(step) + ", inside the safety margin of " + std::to_string(margin) + " m");
		if (run.settings.safetyMargin.kind == SafetyMarginKind::Dynamic && m_inNetwork.count(train.trainDescription) > 0
			&& m_inNetwork.count(ahead.train->trainDescription) > 0) {
			// The follower took the step with the level of the section on its route where the tail was reported, at the end of the step before.
			const int before = sectionAt(*ahead.route, ahead.train->instant_spatial_position[static_cast<std::size_t>(step - 1)] - ahead.train->train_length);
			const int reported = before < 0 ? -1 : findSection(*follower.route, ahead.route->sequence_of_block_sections[static_cast<std::size_t>(before)].ID, 0);
			checkDynamicMargin(follower, *ahead.train, gap, step,
				follower.route->sequence_of_block_sections[static_cast<std::size_t>(reported < 0 ? routeTail : reported)].SignallingLevel);
		}
	}

	/// With the dynamic margin `follower` keeps the margin that applied in the step behind `leader` (Train::safetyMarginParts), whose
	/// tail was reported at `level`, or stands, or brakes with its full service brake. That margin counts with braking on a level
	/// track, so a train can come inside it on a gradient, but only while it brakes that hard.
	void checkDynamicMargin(const Placement& follower, const Train& leader, double gap, int step, int level) {
		const Train& train = *follower.train;
		const auto at = static_cast<std::size_t>(step);
		const double margin = train.safetyMarginParts(leader, step, level).totalM();
		if (gap >= margin - kStopToleranceM || train.instant_train_speed[at] == 0)
			return;
		const double head = train.instant_spatial_position[at - 1] / 1000;
		Train probe = train;
		double hardest = 0;
		for (const Section& section : follower.route->sequence_of_block_sections)
			for (int index = 0; index < section.total_arcs; ++index) {
				const Arc& arc = section.arcs_in_signalling_block_section[static_cast<std::size_t>(index)];
				if (arc.startNode.X <= head && head <= arc.endNode.X)
					hardest = std::max(hardest, probe.brakingCurveSpeed(train.instant_train_speed[at - 1], arc));
			}
		if (train.instant_train_speed[at] > hardest + kSpeedToleranceMs)
			report("dynamic margin " + train.trainDescription + " " + leader.trainDescription,
				train.trainDescription + " is " + std::to_string(gap) + " m behind the tail of " + leader.trainDescription + " at step "
					+ std::to_string(step) + ", inside the dynamic margin of " + std::to_string(margin) + " m, and does not brake with full force");
	}

	/// Whether `placement` covers the section `id`, or a section that overlaps it.
	static bool covers(const Placement& placement, const std::string& id) {
		for (const Cover& cover : placement.covers) {
			if (cover.section == id)
				return true;
			const int index = findSection(*placement.route, cover.section, 0);
			const Section& section = placement.route->sequence_of_block_sections[static_cast<std::size_t>(index)];
			for (int connected = 0; connected < section.N_ConnectedBS; ++connected)
				if (section.IDConnectedBS[connected] == id)
					return true;
		}
		return false;
	}

	/// A train in following mode follows a train that was in the network at the start of the step and that runs ahead on its route
	/// while its head is at level 4, now or in the step before. In the step in which it couples, the leader runs on to the next section
	/// of the follower's route after the section of its head, or it is on the last section of its route. Adds the follower to
	/// `following` when it follows the leader ahead at level 4 now.
	void checkFollowing(const SimulationRun& run, const Placement& follower, const std::vector<Placement>& placed, int step,
		std::map<std::string, std::string>& leaders, std::set<std::string>& following) {
		const Train& train = *follower.train;
		if (!train.IsTrainInFollowingMode)
			return;
		const std::string& name = train.trainDescription;
		const std::string& leader = train.LeadingTrainInFollowingMode;
		leaders[name] = leader;
		if (leader == name || !run.trainNamed(leader)) {
			report("leader " + name, name + " follows " + leader + ", which is no other train of the run, at step " + std::to_string(step));
			return;
		}
		if (m_inNetwork.count(leader) == 0) {
			report("gone " + name, name + " follows " + leader + ", which was not in the network at the start of step " + std::to_string(step));
			return;
		}
		const auto ahead = std::find_if(placed.begin(), placed.end(), [&](const Placement& placement) { return placement.train->trainDescription == leader; });
		if (ahead == placed.end())
			return; // The leader left the network in this step; the follower is decoupled in the next.
		bool onRoute = false;
		for (int index = follower.headSection; index < follower.route->N_Block_Sections && !onRoute; ++index)
			onRoute = covers(*ahead, follower.route->sequence_of_block_sections[static_cast<std::size_t>(index)].ID);
		const bool levelFour = follower.route->sequence_of_block_sections[static_cast<std::size_t>(follower.headSection)].SignallingLevel
			== levelValue(SignallingLevel::VirtualCoupling);
		if (onRoute && levelFour)
			following.insert(name);
		else if (m_following.count(name) == 0)
			report("route " + name, name + " follows " + leader + (onRoute ? " with its head off level 4" : ", which is not ahead of it on its route") + ", at step " + std::to_string(step) + " and the step before");
		const auto previous = m_leaders.find(name);
		if (previous != m_leaders.end() && previous->second == leader)
			return;
		// The leader runs on to the same next section as the follower would after the section of the leader's head.
		const Route& leaderRoute = *ahead->route;
		const int last = leaderRoute.N_Block_Sections - 1;
		if (ahead->headSection == last)
			return;
		const std::string& leaderHead = leaderRoute.sequence_of_block_sections[static_cast<std::size_t>(ahead->headSection)].ID;
		const std::string& leaderNext = leaderRoute.sequence_of_block_sections[static_cast<std::size_t>(ahead->headSection + 1)].ID;
		const int onFollowerRoute = findSection(*follower.route, leaderHead, follower.headSection);
		const bool sameNext = onFollowerRoute >= 0 && onFollowerRoute < follower.route->N_Block_Sections - 1
			&& follower.route->sequence_of_block_sections[static_cast<std::size_t>(onFollowerRoute + 1)].ID == leaderNext;
		if (!sameNext)
			report("next " + name, name + " couples to " + leader + " at step " + std::to_string(step) + ", which runs on to " + leaderNext + " from " + leaderHead + ", another next section than that of " + name);
	}

	/// Reads the notices that the run added since the last call, and checks that a train in the network is in following mode exactly
	/// when its last notice is Virtually coupled or Unintentional decoupling.
	void readNotices(const SimulationRun& run) {
		const std::size_t notices = std::min({run.vcMsgTimestep.size(), run.vcMsgTrain.size(), run.vcMsgText.size()});
		for (; m_notices < notices; ++m_notices)
			m_lastNotice[run.vcMsgTrain[m_notices]] = run.vcMsgText[m_notices];
		for (int index = 0; index < run.numTrains; ++index) {
			const Train& train = run.trains[static_cast<std::size_t>(index)];
			if (!train.CanEnter || train.OutOfSimulation)
				continue;
			const auto notice = m_lastNotice.find(train.trainDescription);
			const bool coupled = notice != m_lastNotice.end() && notice->second != "Decoupled";
			if (coupled != train.IsTrainInFollowingMode)
				report("notice " + train.trainDescription,
					train.trainDescription + (train.IsTrainInFollowingMode ? " is in following mode after the notice " : " is not in following mode after the notice ")
						+ (notice == m_lastNotice.end() ? std::string("(none)") : notice->second));
		}
	}

	std::vector<std::string> m_problems;			 ///< What went wrong, in the order found.
	std::set<std::string> m_reported;				 ///< The keys of the problems already recorded.
	std::set<std::string> m_inNetwork;				 ///< The trains in the network at the end of the last step checked.
	std::map<std::string, std::string> m_leaders;	 ///< The leader of every train in following mode at the end of that step.
	std::set<std::string> m_following;				 ///< The trains that followed the leader ahead at level 4 then.
	std::map<std::string, std::string> m_lastNotice; ///< The text of the last virtual coupling notice of every train.
	std::size_t m_notices = 0;						 ///< The notices of the run read so far.
};
