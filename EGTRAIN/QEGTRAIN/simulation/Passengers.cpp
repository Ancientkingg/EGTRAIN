#include "simulation/Passengers.h"
#include "simulation/RunOutputFile.h"
#include <algorithm>
#include <cctype>
#include <limits>

using namespace std;

void PassengerIndex::build(list<Passenger>& passengers) {
	clear();
	source_ = &passengers;
	count_ = passengers.size();
	for (Passenger& passenger : passengers)
		byId_[passenger.ID].push_back(&passenger);
}

void PassengerIndex::clear() {
	source_ = nullptr;
	count_ = 0;
	byId_.clear();
}

bool PassengerIndex::covers(const list<Passenger>& passengers) const {
	return source_ == &passengers && count_ == passengers.size();
}

const vector<Passenger*>& PassengerIndex::find(const string& id) const {
	static const vector<Passenger*> none;
	const auto match = byId_.find(id);
	return match == byId_.end() ? none : match->second;
}

void PlatformIndex::build(const list<StationPlatform>& platforms) {
	clear();
	source_ = &platforms;
	count_ = platforms.size();
	for (const StationPlatform& platform : platforms)
		byId_[platform.StationID].emplace(platform.ID, &platform);
}

void PlatformIndex::clear() {
	source_ = nullptr;
	count_ = 0;
	byId_.clear();
}

bool PlatformIndex::covers(const list<StationPlatform>& platforms) const {
	return source_ == &platforms && count_ == platforms.size();
}

const StationPlatform* PlatformIndex::find(const string& stationId, const string& platformId) const {
	const auto station = byId_.find(stationId);
	if (station == byId_.end())
		return nullptr;
	const auto platform = station->second.find(platformId);
	return platform == station->second.end() ? nullptr : platform->second;
}

void printCurrentPassengerStatus(int t, int StartSimulationTime, const list<Passenger>& ALLPAX, const string& MainFolder) {
	string FileName;

	FileName = FileName + MainFolder + "/PassengerStatus.txt";
	ofstream OutputFile = openRunOutputFile(FileName, ios::binary);

	OutputFile << "Time PaxID IsInNetwork JourneyID TripID CurrentStatus CurrentWaitingStationID CurrentWaitingPlatformID CurrentWaitingTrain CurrentBoardedTrain CurrentArrivalStation\n";

	if (ALLPAX.empty() != 1) {
		for (list<Passenger>::const_iterator p = ALLPAX.begin(); p != ALLPAX.end(); p++) {
			if (p->IsIntheNetwork == 1) {
				OutputFile << (t + StartSimulationTime) << " " << p->ID << " " << p->IsIntheNetwork << " " << p->current_JourneyID << " " << p->current_TripID << " " << passengerStatusName(p->CurrentStatus) << " " << p->Current_WaitingStationID << " " << p->Current_WaitingStationPlatformID << " " << p->Current_Train_To_Wait << " " << p->Current_Train_Boarded << " " << p->Current_Arrival_Station << "\n";
			}
		}
	}
	closeRunOutputFile(OutputFile, FileName);
}

// Function to print the delay of all completed journeys for all passengers.
void printPassengerTotalJourneyDelay(const list<Passenger>& ALLPAX, const string& MainFolder) {
	string FileName;

	FileName = FileName + MainFolder + "/JourneyDelays.txt";
	ofstream OutputFile = openRunOutputFile(FileName, ios::binary);

	OutputFile << "PaxID JourneyID TotalArrivalDelay[s]\n";

	if (ALLPAX.empty() != 1) {
		for (list<Passenger>::const_iterator p = ALLPAX.begin(); p != ALLPAX.end(); p++) {
			for (list<Journey>::const_iterator j = p->Journeys.begin(); j != p->Journeys.end(); j++) {
				if (j->IsJourneyCompleted == 1) {
					OutputFile << p->ID << " " << j->ID << " " << j->totalJourneyArrivalDelay << "\n";
				} else {

					OutputFile << p->ID << " " << j->ID << " " << "Journey_not_yet_completed" << "\n";
				}
			}
		}
	}
	closeRunOutputFile(OutputFile, FileName);
}

const char* journeyOutcomeName(JourneyOutcome outcome) {
	switch (outcome) {
		case JourneyOutcome::Completed:
			return "completed";
		case JourneyOutcome::NoRoute:
			return "no_route";
		case JourneyOutcome::InProgress:
			break;
	}
	return "in_progress";
}

const char* passengerStatusName(PassengerStatus status) {
	switch (status) {
		case PassengerStatus::OnPlatform:
			return "OnPlatform";
		case PassengerStatus::OnBoard:
			return "OnBoard";
		case PassengerStatus::HeldAtEntrance:
			return "HeldAtEntrance";
		case PassengerStatus::Outside:
			break;
	}
	return "None";
}

PassengerActivity passengerActivityFromText(const std::string& text) {
	if (text.empty())
		return PassengerActivity::None;
	std::string lower = text;
	std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	if (lower == "home")
		return PassengerActivity::Home;
	if (lower == "work")
		return PassengerActivity::Work;
	if (lower == "leisure")
		return PassengerActivity::Leisure;
	return PassengerActivity::Other;
}

int platformNumber(const string& platformId) {
	const string prefix = "Platform_";
	string number = platformId;
	const size_t index = number.find(prefix);
	if (index != string::npos)
		number.erase(index, prefix.length());
	const double value = atof(number.c_str());
	// The cast is undefined outside this range, and NaN fails both comparisons.
	const bool fitsInt = value > numeric_limits<int>::min() - 1.0 && value < numeric_limits<int>::max() + 1.0;
	return fitsInt ? static_cast<int>(value) : 0;
}

bool Passenger::waitsWithoutService() const {
	return waitingGroup() == PassengerWait::NoService;
}

PassengerWait::Group Passenger::waitingGroup() const {
	if (IsIntheNetwork && CurrentStatus == PassengerStatus::OnPlatform) {
		for (const Journey& journey : Journeys) {
			if (journey.ID != current_JourneyID || journey.isFinished())
				continue;
			if (journey.waitsWithoutService())
				return PassengerWait::NoService;
			switch (journey.latestPlanReason) {
				case PassengerEventReason::FirstPlan: return PassengerWait::FirstPlan;
				case PassengerEventReason::TrainFull:
				case PassengerEventReason::DwellShortened: return PassengerWait::LeftBehind;
				case PassengerEventReason::MissedTrain: return PassengerWait::MissedTrain;
				default: return PassengerWait::NewRoute;
			}
		}
	}
	return PassengerWait::FirstPlan;
}

// When using this function it is necessary that the list of passengers is ordered by entrance time on the network, i.e. by the starting time of the currently selected journey

void Passenger::checkJourneyStart(int t) {
	if (this->IsIntheNetwork == 0) { // if the passenger is out of the network check whether the one of its journeys is about to start
		if (Journeys.empty() != 1) {
			for (list<Journey>::iterator j = this->Journeys.begin(); j != Journeys.end(); j++) {
				if (!j->isFinished()) {
					// Set the condition for the passenger to enter the network to start a journey
					if (t >= j->Actual_Planned_Departure_Time) {

						j->Actual_Departure_Time = t; // Setting the simulated departure time of the passenger for the journey
						IsIntheNetwork = true;		  // let the passenger enter the network to start its journey
						// Assign all the details of the journey to the passenger and assign the passenger to the departure platform of the the first trip
						j->IsJourneyStarted = true; // if the time of the simulation is larger than the actual start time of the journey it is considered started
						this->CurrentStatus = PassengerStatus::OnPlatform;
						this->current_location_ID = j->Dep_Station_ID;
						this->Current_WaitingStationID = j->Dep_Station_ID;

						this->current_JourneyID = j->ID;
						if (j->N_Trips > 0) {
							for (list<Trip>::iterator trip = j->Trips.begin(); trip != j->Trips.end(); trip++) {
								// if the trip is not completed and has the same ID of the Journey as well as the same Departure station ID
								if ((trip->IsTripCompleted == 0) && (trip->JourneyID == this->current_JourneyID) && (trip->Dep_Station_ID == this->Current_WaitingStationID)) {
									trip->IsTripStarted = true;
									trip->Actual_Departure_Time = t; // assigning the actual departure time of the trip
									this->Current_WaitingStationPlatformID = trip->Dep_Station_Platform_ID;
									this->current_TripID = trip->TripID;
									// Assigning the attributes of the train to be taken, the station and the platform where the passenger will alight after the train_To_Wait will be arrived
									this->Current_Train_To_Wait = trip->TrainServiceDescription;
									this->Current_Arrival_Station = trip->Arr_Station_ID;
									Current_Arrival_Platform = trip->Arr_Station_Platform_ID;
									break; // break the loop over the trips in the journey once the correct trip ID has been identified
								}
							}
						}
						break; // a passenger makes one journey at a time
					}
				}
			}
		}
	}
}
