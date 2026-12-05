#include "simulation/SimulationRun.h"
#include "simulation/RollingStock.h"
#include "simulation/Simulation.h"

#include <algorithm>

using namespace std;

void RunInfrastructure::reset() {
	blockSets.clear();
	connections.clear();
	stations.clear();
	numTrackLines = 0;
	numConnections = 0;
	numStations = 0;
	// A node list is freed with the last section that holds it
	std::vector<Section>().swap(sections);
	numBlocks = 0;
	detectionSections.clear();
	infraEvents.clear();
	derivedSectionsExceedPlan = false;
	singleTrackLimits.clear();
	singleTrackHeld.clear();
	singleTrackReservations.clear();
	singleTrackZones.clear();
	singleTrackZoneLimits = 0;
	singleTrackZoneRoutes = 0;
	singleTrackRouteZone.clear();
	singleTrackZonesDerived = false;
	singleTrackClosures.clear();
	singleTrackKeptOut.clear();
	singleTrackWayOutTrains.clear();
	stationBoundaries.clear();
	routes.clear();
	numRoutes = 0;
	sectionIdNumbers.clear();
	routeSectionNumbers.clear();
}

void RunInfrastructure::numberRouteSections() {
	sectionIdNumbers.clear();
	routeSectionNumbers.assign(routes.size(), {});
	for (std::size_t r = 0; r < routes.size(); ++r) {
		const Route& route = routes[r];
		std::vector<int>& numbers = routeSectionNumbers[r];
		numbers.reserve(static_cast<std::size_t>(route.N_Block_Sections));
		for (int h = 0; h < route.N_Block_Sections; ++h) {
			const int next = static_cast<int>(sectionIdNumbers.size());
			numbers.push_back(sectionIdNumbers.try_emplace(route.sequence_of_block_sections[h].ID, next).first->second);
		}
	}
}

void SimulationRun::reset() {
	settings = InitialParameters(0);
	blocksOccupied.clear();
	blocksConnected.clear();
	etcsMa.clear();
	incidents.clear();
	measures.clear();
	nextMeasure = 0;
	appliedMeasures.clear();
	breakdownRunEnds.clear();
	handovers.clear();
	vcMsgTimestep.clear();
	vcMsgTrain.clear();
	vcMsgText.clear();
	platforms.clear();
	numPlatforms = 0;
	passengers.clear();
	numPassengers = 0;
	passengerNames = PassengerNames();
	passengerIndex.clear();
	platformIndex.clear();
	passengerFlow.clear();
	passengerJourneys.clear();
	stopCalls.clear();
	passengerHistory.clear();
	stationPlanTotals.clear();
	totalInputDelays = DelayStats();
	entranceInputDelays = DelayStats();
	disturbanceInput = DelayStats();
	finalStation = DelayStats();
	std::vector<Train>().swap(trains);
	numTrains = 0;
	trainIndex.clear();
	numberGenerator = NumberGenerator(kDefaultRandomSeed);
	signallingDelay = 0;
	compTimeEgtrain = 0;
	compTimeRoma = 0;
}

const Train* SimulationRun::trainNamed(const std::string& description) const {
	const auto indexed = trainIndex.find(description);
	if (indexed != trainIndex.end() && indexed->second >= 0 && static_cast<std::size_t>(indexed->second) < trains.size()
		&& trains[static_cast<std::size_t>(indexed->second)].trainDescription == description)
		return &trains[static_cast<std::size_t>(indexed->second)];
	const auto found = std::find_if(trains.begin(), trains.end(), [&](const Train& train) { return train.trainDescription == description; });
	return found == trains.end() ? nullptr : &*found;
}

void SimulationRun::resetInfrastructure() {
	infra.reset();
}

void SimulationRun::adopt(SimulationRun&& staged) {
	*this = std::move(staged);
	for (Train& train : trains)
		train.run_ = this;
	// An index remembers the list it was built for, and the lists are now those of this run.
	platformIndex.build(platforms);
	passengerIndex.build(passengers);
	passengerFlow.clear();
	passengerJourneys.clear();
	stopCalls.clear();
	passengerHistory.clear();
	stationPlanTotals.clear();
}

namespace {
SimulationRun theRun;
} // namespace

SimulationRun& defaultRun() {
	return theRun;
}
