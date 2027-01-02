#include "simulation/RollingStock.h"
#include "scene/SignallingLevel.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"

#include <algorithm>
#include <limits>
#include <list>
#include <string>

using namespace std;

bool Train::isAspectRestrictive(const Section& BS) const {
	// red-red is the restrictive aspect of level 5 (BACC), red that of the other levels
	return ((BS.SignallingLevel == levelValue(SignallingLevel::Bacc)) && (BS.state == SignalState::RedRed))
		|| ((BS.SignallingLevel != levelValue(SignallingLevel::Bacc)) && (BS.state == SignalState::Red));
}

void Train::Det_Section_Occupied_By_Train(int i, Section* BS, int Blocks) {
	if (OutOfSimulation == 0) {
		if ((i >= departure_time) && (CanEnter == 1)) {
			if (BS == nullptr || Blocks <= 0 || timestep <= 0)
				return;
			const int delayedIndex = i - static_cast<int>(run_->signallingDelay / timestep);
			if (delayedIndex < 1 || delayedIndex >= static_cast<int>(instant_spatial_position.size()))
				return;

			// collect all signalling_block_sections from head to tail; past the end of the route, as in the last step of a train, they are on
			// the last section
			const double routeEnd = BS[Blocks - 1].end_node.X * 1000;
			int hTail = instant_spatial_position[delayedIndex] - train_length >= routeEnd ? Blocks - 1 : 0;
			int hHead = instant_spatial_position[delayedIndex] >= routeEnd ? Blocks - 1 : 0;
			for (int h = 0; h < Blocks; h++) {
				if (((instant_spatial_position[delayedIndex] - train_length) < BS[h].end_node.X * 1000) && ((instant_spatial_position[delayedIndex] - train_length) >= BS[h].start_node.X * 1000)) {
					hTail = h;
				}
				if ((instant_spatial_position[delayedIndex] < BS[h].end_node.X * 1000) && (instant_spatial_position[delayedIndex] >= BS[h].start_node.X * 1000)) {
					hHead = h;
					break;
				}
			}

			// release every section that the tail left in this step; a fast train can pass a whole short section in one step
			const double tailBefore = instant_spatial_position[delayedIndex - 1] - train_length;
			for (int h = hTail - 1; h >= 0 && BS[h].end_node.X * 1000 > tailBefore; h--)
				releaseSectionLeft(*run_, BS, Blocks, h);
			// The lock of a double switch does not hold the section after it, which this train enters next: when the lock alone puts it in
			// BlocksOccupied, it is taken out again.
			auto lockDoubleSwitch = [this](const Section& current, const Section& previous, const Section* ahead) {
				const bool wasOccupied = ahead != nullptr
					&& std::find(run_->blocksOccupied.begin(), run_->blocksOccupied.end(), ahead->ID) != run_->blocksOccupied.end();
				occupyDoubleSwitch(*run_, current, previous);
				if (ahead != nullptr && !wasOccupied)
					run_->blocksOccupied.remove(ahead->ID);
			};
			// check if train is crossing a double switch
			for (int h = hTail; h <= hHead; h++) {
				// 2nd half of double switch occupied
				if (h > 0 && BS[h].start_node.virtualSignal) {
					lockDoubleSwitch(BS[h], BS[h - 1], h + 1 < Blocks ? &BS[h + 1] : nullptr);
				}
				// only 1st half of double switch occupied
				if (BS[h].end_node.virtualSignal && h < (Blocks - 1)) {
					lockDoubleSwitch(BS[h + 1], BS[h], h + 2 < Blocks ? &BS[h + 2] : nullptr);
				}
			}

			// occupy all signalling_block_sections from head to tail
			for (int h = hTail; h <= hHead; h++) {
				int Prev_Block = h - 1;
				if (h == 0)
					Prev_Block = 0;
				occupyBlockAndConnected(*run_, BS[h], BS[Prev_Block], (instant_spatial_position[delayedIndex] - train_length), (instant_spatial_position[delayedIndex - 1] - train_length));
				// if the Block Section has a switch in diverging position

				if (BS[h].withSwitchDiv == true) {
					if (isMovingBlockLevel(BS[h].SignallingLevel)) {
						activateBlocksWithSwitchesDiv(*run_, BS[h], run_->infra.routes[static_cast<std::size_t>(indexOfRoute)].reversed_direction, instant_spatial_position[delayedIndex] - train_length, instant_spatial_position[delayedIndex]);
					} else {
						activateBlocksWithSwitchesDivFixedBlock(*run_, BS[h], BS[Prev_Block].trackLineId);
					}
				}
			}
		}
	}
}

namespace {
// front (m), but short of hold (m), a place ahead of head (m) where the train is held. It ends 1 mm before that place: a train that
// brakes for an end of authority stops 2 mm before it.
double shortOfHold(double front, double head, double hold) {
	return hold > head ? std::min(front, std::max(head, hold - 0.001)) : front;
}

// The route position (m) of authority on the count sections from BS on, which lie on the route of train; negative infinity when it lies on
// none of them.
double authorityPlace(const Train& train, const MovementAuthority& authority, const Section* BS, int count) {
	const Section* const end = BS + count;
	const Section* const section = std::find_if(BS, end, [&authority](const Section& candidate) { return candidate.ID == authority.BSID; });
	return section == end ? -std::numeric_limits<double>::infinity() : train.authorityRoutePosition(authority, *section);
}
} // namespace

double Train::reportedFront(double head, double margin, const Section* BS, int N_BS) const {
	double front = head + margin;
	for (const MovementAuthority& authority : run_->etcsMa)
		if (authority.type == AuthorityKind::SignalFailure && authority.TrainInfo.trainDescription.rfind(kSingleTrackAuthorityPrefix, 0) == 0
			&& obeysAuthority(authority))
			front = shortOfHold(front, head, authorityPlace(*this, authority, BS, N_BS));
	return front;
}

double Train::claimedFront(double head, double front, Section* BS, int N_BS) {
	int section = 0;
	while (section < N_BS - 1 && head >= BS[section].end_node.X * 1000)
		++section;
	const int sectionsAhead = lastSectionAhead(head, 0, BS, N_BS, section) - section + 1;
	const bool reversed = run_->infra.routes[static_cast<std::size_t>(indexOfRoute)].reversed_direction;
	for (const MovementAuthority& authority : run_->etcsMa) {
		if (authority.TrainInfo.trainDescription == trainDescription || !obeysAuthority(authority))
			continue;
		const bool isTrainEnd = authority.type == AuthorityKind::TrainEnd;
		const Train* const opposing = isTrainEnd && authority.ReversedDirection != reversed ? run_->trainNamed(authority.TrainInfo.trainDescription) : nullptr;
		double place = authorityPlace(*this, authority, BS + section, sectionsAhead);
		if (opposing && std::isfinite(place) && !goesBefore(authority))
			place = std::min(place, sharedTrackStart(*opposing, authority, head));
		else if (!isInTheWay(authority))
			continue;
		else if (isTrainEnd && place <= head)
			place = unsnappedTail(authority, place) + run_->settings.endOfAuthorityMarginM; // the rear end itself, which is nearer than the margin
		front = shortOfHold(front, head, place);
	}
	return front;
}

void Train::ReportPositionToRBC(int i, Section* BS, int N_BS, double ETCS3SafetyMargin, bool locksAhead) {
	if (BS == nullptr || N_BS <= 0 || timestep <= 0)
		return;
	if (OutOfSimulation == 0) {
		if ((i >= departure_time) && (CanEnter == 1)) {
			const int delayedIndex = i - static_cast<int>(run_->signallingDelay / timestep);
			if (delayedIndex < 0
				|| delayedIndex >= static_cast<int>(instant_spatial_position.size())
				|| delayedIndex >= static_cast<int>(instant_train_speed.size()))
				return;

			const bool stands = !(instant_train_speed[delayedIndex] > 0);
			if (locksAhead && !stands)
				return;

			const double head = instant_spatial_position[delayedIndex];
			const double front = reportedFront(head, ETCS3SafetyMargin, BS, N_BS);
			// The train locks the switches up to this place.
			double claimed = front;
			if (stands)
				claimed = locksAhead ? claimedFront(head, front, BS, N_BS) : head;
			double LastTrainAcceleration = 0;
			if (delayedIndex >= 1) {
				LastTrainAcceleration = (instant_train_speed[delayedIndex] - instant_train_speed[delayedIndex - 1]) / timestep;
			}

			for (int h = 0; h < N_BS; h++) {
				if (isMovingBlockLevel(BS[h].SignallingLevel)) {

					// Report the position of the max safe rear end

					// Case if the train-based detection of the rear is more permissive (i.e the position of the rear & the (rear - ETCS3SafetyMargin) are in the same block)
					if (((instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin) < BS[h].end_node.X * 1000) && ((instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin) >= BS[h].start_node.X * 1000) && ((instant_spatial_position[delayedIndex] - train_length) < BS[h].end_node.X * 1000)) {
						// Defining veriables for the ID of the previous, Current and Next Section of the edge of the train
						string CurrentSectionID, NextSectionID;
						CurrentSectionID = BS[h].ID;
						if (h == N_BS - 1) { // this is the pointer to the next block section of the MA
							NextSectionID = kNoneId;
						} else {
							NextSectionID = BS[h + 1].ID;
						}

						if (BS[h].withSwitchDiv == 0) {
							elaborateRbcMas(*run_, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], CurrentSectionID, NextSectionID, trainDescription, run_->infra.routes[this->indexOfRoute], run_->infra.routes[this->indexOfRoute].reversed_direction, AuthorityKind::TrainEnd, AuthorityTrainEnd::Tale);
							lockSwitchesOnAllConnectedSections(*run_, claimed, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], CurrentSectionID, NextSectionID, trainDescription, run_->infra.routes[this->indexOfRoute].reversed_direction, kNoneId);
						} else { // if instead the block section has a diverging switch
							elaborateMaOnBlockSectionsWithSwitchDiv(*run_, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Tale);
							lockSwitchesWhileTrainTraverses(*run_, claimed, instant_spatial_position[delayedIndex], (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Tale);
						}
					}

					// Case if the track-based vacancy detection is more permissive than the train-based method
					else if (((instant_spatial_position[delayedIndex] - train_length) < BS[h].end_node.X * 1000) && ((instant_spatial_position[delayedIndex] - train_length) >= BS[h].start_node.X * 1000) && (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin) < BS[h].start_node.X * 1000) {
						// Defining veriables for the ID of the previous, Current and Next Section of the edge of the train
						string CurrentSectionID, NextSectionID;
						CurrentSectionID = BS[h].ID;
						if (h == N_BS - 1) { // this is the pointer to the next block section of the MA
							NextSectionID = kNoneId;
						} else {
							NextSectionID = BS[h + 1].ID;
						}

						if (BS[h].withSwitchDiv == 0) {
							elaborateRbcMas(*run_, (BS[h].start_node.X * 1000), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], CurrentSectionID, NextSectionID, trainDescription, run_->infra.routes[this->indexOfRoute], run_->infra.routes[this->indexOfRoute].reversed_direction, AuthorityKind::TrainEnd, AuthorityTrainEnd::Tale);
							lockSwitchesOnAllConnectedSections(*run_, claimed, (BS[h].start_node.X * 1000), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], CurrentSectionID, NextSectionID, trainDescription, run_->infra.routes[this->indexOfRoute].reversed_direction, kNoneId);
						} else { // if instead the block section has a diverging switch
							elaborateMaOnBlockSectionsWithSwitchDiv(*run_, (BS[h].start_node.X * 1000), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Tale);
							lockSwitchesWhileTrainTraverses(*run_, claimed, instant_spatial_position[delayedIndex], (BS[h].start_node.X * 1000), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Tale);
						}
					}

					// The rear end lies before this section and the front end beyond it: only its switches are locked.
					else if (instant_spatial_position[delayedIndex] - train_length < BS[h].start_node.X * 1000 && front >= BS[h].end_node.X * 1000) {
						const double back = instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin;
						const Route& route = run_->infra.routes[indexOfRoute];
						const string NextSectionID = h == N_BS - 1 ? string(kNoneId) : BS[h + 1].ID.str();
						if (BS[h].withSwitchDiv)
							lockSwitchesWhileTrainTraverses(*run_, claimed, head, back, instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, route, AuthorityTrainEnd::Tale);
						else
							lockSwitchesOnAllConnectedSections(*run_, claimed, back, instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], BS[h].ID, NextSectionID, trainDescription, route.reversed_direction, kNoneId);
					}

					// if the train is in the simulation but its tale is still outside of the network (so the position of the tale is lower than the beginning of the first block section) then the MA should refer to the beginning Node of the first block section of the route
					if ((instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin) < BS[0].start_node.X * 1000) {

						elaborateRbcMas(*run_, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[0], BS[0].ID, N_BS > 1 ? BS[1].ID : kNoneId, trainDescription, run_->infra.routes[this->indexOfRoute], run_->infra.routes[this->indexOfRoute].reversed_direction, AuthorityKind::TrainEnd, AuthorityTrainEnd::Tale);
					}

					// Detecting the MA related to the front of the train
					if ((front < BS[h].end_node.X * 1000) && (front >= BS[h].start_node.X * 1000)) {
						// Defining veriables for the ID of the previous, Current and Next Section of the edge of the train
						string CurrentSectionID, NextSectionID;
						CurrentSectionID = BS[h].ID;
						if (h == N_BS - 1) { // this is the pointer to the next block section of the MA
							NextSectionID = kNoneId;
						} else {
							NextSectionID = BS[h + 1].ID;
						}

						if (BS[h].withSwitchDiv == 0) {
							elaborateRbcMas(*run_, front, instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], CurrentSectionID, NextSectionID, trainDescription, run_->infra.routes[this->indexOfRoute], run_->infra.routes[this->indexOfRoute].reversed_direction, AuthorityKind::TrainEnd, AuthorityTrainEnd::Front);
							lockSwitchesOnAllConnectedSections(*run_, claimed, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], CurrentSectionID, NextSectionID, trainDescription, run_->infra.routes[this->indexOfRoute].reversed_direction, kNoneId);
						} else { // if instead the block section has a diverging switch
							elaborateMaOnBlockSectionsWithSwitchDiv(*run_, front, instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Front);
							lockSwitchesWhileTrainTraverses(*run_, claimed, instant_spatial_position[delayedIndex], (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Front);
						}
						break;
					}
				}
			}
		}
	}
}
