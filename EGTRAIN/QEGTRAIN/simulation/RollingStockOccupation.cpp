#include "simulation/RollingStock.h"
#include "scene/SignallingLevel.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"

#include <algorithm>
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

			// release double switch when train leaves it (its first half is the section before the one that starts with the virtual signal)
			if (hTail > 1 && BS[hTail - 1].start_node.virtualSignal) {
				releaseDoubleSwitch(*run_, BS[hTail - 1], BS[hTail - 2]);
			}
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
						activateBlocksWithSwitchesDiv(*run_, BS[h], BS[Prev_Block].trackLineId, (instant_spatial_position[i - (int)(run_->signallingDelay / timestep)] - train_length));
					} else {
						activateBlocksWithSwitchesDivFixedBlock(*run_, BS[h], BS[Prev_Block].trackLineId);
					}
				}
			}
		}
		// Release signalling system when train exits simulation(this operation must be done without signalling delay because the train dies as soon as it overcomes the last Node of its route)
		if ((i > 0) && (instant_spatial_position[i - 1] >= run_->infra.routes[indexOfRoute].x_of_end_node * 1000)) {
			releaseLastBlockAndConnected(*run_, Bs);
			OutOfSimulation = true;
		}
	}
}

double Train::reportedFront(double head, double margin, const Section* BS, int N_BS) const {
	// The front stays this far (m) behind the stop: a train that brakes for an end of authority stops 2 mm before it.
	constexpr double kBeforeStopM = 0.001;
	double front = head + margin;
	for (const MovementAuthority& authority : run_->etcsMa) {
		if (authority.type != AuthorityKind::SignalFailure || authority.TrainInfo.trainDescription.rfind(kSingleTrackAuthorityPrefix, 0) != 0
			|| !obeysAuthority(authority))
			continue;
		const Section* const end = BS + N_BS;
		const Section* const section = std::find_if(BS, end, [&authority](const Section& candidate) { return candidate.ID == authority.BSID; });
		if (section == end)
			continue;
		const double stopAt = authorityRoutePosition(authority, *section);
		if (stopAt > head)
			front = std::min(front, std::max(head, stopAt - kBeforeStopM));
	}
	return front;
}

void Train::ReportPositionToRBC(int i, Section* BS, int N_BS, double ETCS3SafetyMargin) {
	if (BS == nullptr || N_BS <= 0 || timestep <= 0)
		return;
	if (OutOfSimulation == 0) {
		if ((i >= departure_time) && (CanEnter == 1)) {
			const int delayedIndex = i - static_cast<int>(run_->signallingDelay / timestep);
			if (delayedIndex < 0
				|| delayedIndex >= static_cast<int>(instant_spatial_position.size())
				|| delayedIndex >= static_cast<int>(instant_train_speed.size()))
				return;

			const double front = reportedFront(instant_spatial_position[delayedIndex], ETCS3SafetyMargin, BS, N_BS);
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
							lockSwitchesOnAllConnectedSections(*run_, front, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], CurrentSectionID, NextSectionID, trainDescription, run_->infra.routes[this->indexOfRoute].reversed_direction, kNoneId);
						} else { // if instead the block section has a diverging switch
							elaborateMaOnBlockSectionsWithSwitchDiv(*run_, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Tale);
							lockSwitchesWhileTrainTraverses(*run_, front, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Tale);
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
							lockSwitchesOnAllConnectedSections(*run_, front, (BS[h].start_node.X * 1000), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], CurrentSectionID, NextSectionID, trainDescription, run_->infra.routes[this->indexOfRoute].reversed_direction, kNoneId);
						} else { // if instead the block section has a diverging switch
							elaborateMaOnBlockSectionsWithSwitchDiv(*run_, (BS[h].start_node.X * 1000), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Tale);
							lockSwitchesWhileTrainTraverses(*run_, front, (BS[h].start_node.X * 1000), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Tale);
						}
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
							lockSwitchesOnAllConnectedSections(*run_, front, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], CurrentSectionID, NextSectionID, trainDescription, run_->infra.routes[this->indexOfRoute].reversed_direction, kNoneId);
						} else { // if instead the block section has a diverging switch
							elaborateMaOnBlockSectionsWithSwitchDiv(*run_, front, instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Front);
							lockSwitchesWhileTrainTraverses(*run_, front, (instant_spatial_position[delayedIndex] - train_length - ETCS3SafetyMargin), instant_train_speed[delayedIndex], LastTrainAcceleration, BS[h], trainDescription, run_->infra.routes[indexOfRoute], AuthorityTrainEnd::Front);
						}
						break;
					}
				}
			}
		}
	}
}
