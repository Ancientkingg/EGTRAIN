#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/SimulationRun.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

using namespace std;

void Train::startAtStop(int stopIndex, double behindMetres) {
	runStartStop = stopIndex;
	shortCallStop = behindMetres != 0.0 ? stopIndex : -1;
	shortCallMetres = behindMetres;
	partAhead = -1;
	// A short call of a join goes with the partner that it was given for, so that updateJoinApproaches gives both again. A train
	// that has not entered is not committed to its approach.
	joinPartner = -1;
	// Passages recorded while the train waited at the start of its route are not calls.
	for (int s = 0; s < stopIndex && s < kMaxTimetableStations; ++s) {
		StationArrivals[s] = -1;
		StationArrivalNames[s] = kNoneId;
	}
	Start_Node_X = Stations[static_cast<std::size_t>(stopIndex)].X - (kStopHoldbackM + shortCallMetres) / 1000;
	const Route& route = run_->infra.routes[static_cast<std::size_t>(indexOfRoute)];
	for (int section = 0; section < route.N_Block_Sections; ++section)
		if (Start_Node_X >= route.sequence_of_block_sections[static_cast<std::size_t>(section)].start_node.X
			&& Start_Node_X < route.sequence_of_block_sections[static_cast<std::size_t>(section)].end_node.X)
			entrySection = section;
}

void Train::cacheStationPositions() {
	for (int s = 0; s < kMaxTimetableStations; s++) {
		stationBlockSection[s] = -1;
		stationArc[s] = -1;
	}
	for (int s = 0; s < numStations; s++) {
		const Node& stopNode = Stations[s];
		const bool matchNode = !stopNode.sceneNodeId.empty()
			&& ((continuesIn >= 0 && s == runEndStop) || (formedIn >= 0 && s == runStartStop));
		// The route can pass more than one platform of a station, and the stop is at one of them.
		const bool matchPlatform = !stopNode.stationPlatformId.empty() && !isNoneId(stopNode.stationPlatformId);
		const auto isStop = [&stopNode, matchNode, matchPlatform](const Node& node) {
			if (matchNode)
				return node.sceneNodeId == stopNode.sceneNodeId;
			return node.stationName == stopNode.stationName && (!matchPlatform || node.stationPlatformId == stopNode.stationPlatformId);
		};
		for (int h = 0; h < run_->infra.routes[indexOfRoute].N_Block_Sections; h++) {
			for (int k = 0; k < run_->infra.routes[indexOfRoute].sequence_of_block_sections[h].total_arcs; k++) {
				if (isStop(run_->infra.routes[indexOfRoute].sequence_of_block_sections[h].arcs_in_signalling_block_section[k].endNode)) {
					stationBlockSection[s] = h;
					stationArc[s] = k;
				}
			}
		}
	}
}

double Train::stopRouteMetres(int s) const {
	if (s < 0 || s >= numStations || stationBlockSection[s] < 0 || stationArc[s] < 0)
		return -1;
	const Section& section = run_->infra.routes[static_cast<std::size_t>(indexOfRoute)].sequence_of_block_sections[static_cast<std::size_t>(stationBlockSection[s])];
	return section.arcs_in_signalling_block_section[stationArc[s]].endNode.X * 1000 - (s == shortCallStop ? shortCallMetres : 0.0);
}

double Train::stopNodeMetres(int s) const {
	const double place = stopRouteMetres(s);
	return place >= 0 && s == shortCallStop ? place + shortCallMetres : place;
}

bool Train::inJoinApproach(double routeMetres) const {
	return joinPartner >= 0 && joinApproachClear && routeMetres <= joinStandMetres + kJoinGapM;
}

bool Train::joinsBehind(const MovementAuthority& authority) const {
	const Train* const other = joinApproachClear ? run_->trainNamed(authority.TrainInfo.trainDescription) : nullptr;
	return other && joinsOnto(static_cast<int>(other - run_->trains.data()));
}

void Train::computeArrivalAndDepartureAtLocation(double LocationPosition, TrainEvent& PassingPoint) {
	const int TrainEntryTime = std::max(1, static_cast<int>(departure_time));
	double ArrivalTime = -1, DepartureTime = -1;
	bool IsArrivalFound = false;
	bool IsDepartureFound = false;
	// A train that starts at the location stands there from the step in which it enters. One that starts at a later stop of its
	// service, the station of a short turn (runStartStop), did not run there, so that stop has a departure but no arrival. Nor has the
	// first stop of a standby train, which a short turn forms there.
	const bool startsHere = earliestActiveTrajectoryIndex >= 0 && !isShortOfBrakingPoint(Start_Node_X * 1000, LocationPosition)
		&& !isPastStopHoldback(Start_Node_X * 1000, LocationPosition);
	if (startsHere) {
		IsArrivalFound = true;
		ArrivalTime = runStartStop > 0 || standby ? -1 : earliestActiveTrajectoryIndex * timestep;
	}
	for (int t = TrainEntryTime; t < run_->settings.times; t++) {
		if (IsArrivalFound == 0) {
			if (isShortOfBrakingPoint(instant_spatial_position[t - 1], LocationPosition) && !isShortOfBrakingPoint(instant_spatial_position[t], LocationPosition)) {
				IsArrivalFound = true;
				ArrivalTime = (t - 1) * timestep;
			}
		}
		if (IsDepartureFound == 0) {
			if (!isPastStopHoldback(instant_spatial_position[t - 1], LocationPosition) && isPastStopHoldback(instant_spatial_position[t], LocationPosition)) {
				IsDepartureFound = true;
				DepartureTime = (t - 1) * timestep;
			}
		}
		if ((IsArrivalFound == 1) && (IsDepartureFound == 1))
			break; // if both arrival and depature of the train have been found we can break the for loop over the time t
	}
	// A train that reached the location is reported. It has no departure when it stays there
	// until the end of the run, as at its last stop.
	if (IsArrivalFound == 1) {
		PassingPoint.Time = ArrivalTime;
		if (IsDepartureFound == 1)
			PassingPoint.Time2 = DepartureTime;
	}
	// Also for a location that the train does not reach.
	PassingPoint.Position = absoluteMetres(LocationPosition);
}

double Train::absoluteMetres(double routeMetres) const {
	const Route& route = run_->infra.routes[static_cast<std::size_t>(indexOfRoute)];
	return route.reversed_direction == 1 ? route.OriginalRefReversedRoute - routeMetres : routeMetres;
}

void Train::ComputeTimetablingPoints() {
	if (TimetablePoints.empty() == 1) {
		for (int i = 0; i < run_->infra.routes[indexOfRoute].N_Block_Sections; i++) {
			for (int j = 0; j < run_->infra.routes[indexOfRoute].sequence_of_block_sections[i].total_arcs; j++) {
				if (run_->infra.routes[indexOfRoute].sequence_of_block_sections[i].arcs_in_signalling_block_section[j].endNode.stationName.empty() != 1) { // if the Node on the route is a station or junction area
					TrainEvent TTPoint;
					TTPoint.SuccessorID = run_->infra.routes[indexOfRoute].sequence_of_block_sections[i].arcs_in_signalling_block_section[j].endNode.stationName; // this is the name of the location of the timetable point
					TTPoint.trainDescription = this->trainDescription;																							  // Assigning the trainDescription to the Train Event
																																								  // In this case we compute the arrival and departure of the train from the location and we assign these to the TrainEvent
					// At its short call the train stands, and is timed, before the node.
					const bool shortCall = shortCallStop >= 0 && stationBlockSection[shortCallStop] == i && stationArc[shortCallStop] == j;
					computeArrivalAndDepartureAtLocation(shortCall ? stopRouteMetres(shortCallStop)
																   : run_->infra.routes[indexOfRoute].sequence_of_block_sections[i].arcs_in_signalling_block_section[j].endNode.X * 1000,
						TTPoint);
					// Compute the arrival and departure times of the train from the location and push it back into the TimeTablePoints List
					this->TimetablePoints.push_back(TTPoint);
				}
			}
		}
	}
}

double Train::Det_Run_Start_Time() {
	for (int t = 0; t < End_Time; t++) {
		if (instant_train_speed[t] > 0) {
			RunStartTime = t - 1;
			break;
		}
	}
	return RunStartTime * timestep;
}

string Train::stationNameForArrivalStats(int stationIndex) const {
	if (stationIndex < 0 || stationIndex >= numStations)
		return kNoneId;
	if (!isNoneId(StationArrivalNames[stationIndex]))
		return StationArrivalNames[stationIndex];
	return Stations[stationIndex].stationName;
}

const TrainEvent* Train::timetablePointOfStop(int stopIndex) const {
	const string stationName = stationNameForArrivalStats(stopIndex);
	// A station has a point at each of its platforms on the route, and the stop has the one where the train stands.
	const double place = stopRouteMetres(stopIndex);
	int call = 1;
	for (int previous = 0; previous < stopIndex; previous++) {
		if (stationNameForArrivalStats(previous) == stationName && stopRouteMetres(previous) == place)
			call++;
	}
	int seen = 0;
	for (const TrainEvent& event : TimetablePoints) {
		if (event.SuccessorID == stationName && (place < 0 || event.Position == absoluteMetres(place)) && ++seen == call)
			return &event;
	}
	return nullptr;
}

void Train::Determine_Actual_Station_Arrivals() {
	// The train enters at runStartStop, beyond its stops before it, which it never reaches; a passage recorded while it waited to
	// enter at the start of its route does not count.
	const int first = std::max(runStartStop, 0);
	for (int s = 0; s < first; s++)
		StationArrivals[s] = -1;
	for (int s = first; s < numStations; s++) {
		if (const TrainEvent* point = timetablePointOfStop(s)) {
			StationArrivals[s] = point->Time >= 0 ? point->Time : -1;
			if (point->Time >= 0)
				StationArrivalNames[s] = point->SuccessorID;
		}
	}

	const double toleranceMeters = 5.0;
	const int sampleCount = trajectorySize();
	for (int s = first; s < numStations; s++) {
		if (StationArrivals[s] >= 0 || timetablePointOfStop(s))
			continue;

		const double stationMeters = stationRoutePositionMeters(s);
		if (stationMeters < 0)
			continue;
		for (int t = 1; t < sampleCount; t++) {
			if (instant_spatial_position[t - 1] == -9999 || instant_spatial_position[t] == -9999)
				continue;

			const double previous = trainXPosition(t - 1) * 1000.0;
			const double current = trainXPosition(t) * 1000.0;

			const double low = std::min(previous, current) - toleranceMeters;
			const double high = std::max(previous, current) + toleranceMeters;
			if (stationMeters >= low && stationMeters <= high) {
				StationArrivals[s] = t * timestep;
				if (isNoneId(StationArrivalNames[s]))
					StationArrivalNames[s] = Stations[s].stationName;
				break;
			}
		}
	}
}

void Train::computeArrivalDelaysAtStations() {
	TotalInputDelays = EntranceDelay;
	for (int s = 0; s < numStations; s++) {
		// Calculate Total Delay in input
		TotalInputDelays = TotalInputDelays + StationDisturbance[s];
		// a train that did not arrive at station s has no arrival delay; a stop without a planned arrival has none either
		if (StationArrivals[s] >= 0 && ScheduledArrivals[s] >= 0) {
			// Compute StationDelay
			StationDelay[s] = StationArrivals[s] - ScheduledArrivals[s];
			// Compute ConsecutiveDelay
			double Cum_Disturbance = 0; // Cumulated disturbances to dwell times of the previous stations
			for (int k = 0; k < s; k++) {
				Cum_Disturbance = Cum_Disturbance + StationDisturbance[k];
			}
			StationConsecDelay[s] = StationDelay[s] - EntranceDelay - Cum_Disturbance;
			// The threshold is 30 sec, that is why if the train has a delay or a consecutive delay less or equal than 30 s is not considered delayed
			if (StationDelay[s] <= 0)
				StationDelay[s] = 0;
			if (StationConsecDelay[s] <= 0)
				StationConsecDelay[s] = 0;
		}
	}
}

void Train::Compute_Pos_And_Neg_Arrival_Delays_At_Stations() {
	for (int s = 0; s < numStations; s++) {
		// if the train is arrived at station s and has a planned arrival there
		if (StationArrivals[s] >= 0 && ScheduledArrivals[s] >= 0) {
			// Compute StationDelay
			StationDelay[s] = StationArrivals[s] - ScheduledArrivals[s];
			// Compute ConsecutiveDelay
			double Cum_Disturbance = 0; // Cumulated disturbances to dwell times of the previous stations
			for (int k = 0; k < s; k++) {
				Cum_Disturbance = Cum_Disturbance + StationDisturbance[k];
			}
			StationConsecDelay[s] = StationDelay[s] - EntranceDelay - Cum_Disturbance;
		}
	}
}

bool Train::stationIsOnRoute(int stationIndex, const vector<string>& allowedBlockIds) const {
	if (Stations.empty() || stationIndex < 0 || stationIndex >= numStations || indexOfRoute < 0 || indexOfRoute >= static_cast<int>(run_->infra.routes.size()))
		return false;
	const string& stationName = Stations[stationIndex].stationName;
	if (stationName.empty() || isNoneId(stationName))
		return false;
	const auto matches = [&stationName](const Node& node) {
		return node.station && node.stationName == stationName;
	};
	const Route& route = run_->infra.routes[indexOfRoute];
	for (int h = 0; h < route.N_Block_Sections; ++h) {
		const Section& section = route.sequence_of_block_sections[h];
		if (!allowedBlockIds.empty() && std::find(allowedBlockIds.begin(), allowedBlockIds.end(), section.ID) == allowedBlockIds.end())
			continue;
		if (matches(section.start_node) || matches(section.end_node))
			return true;
		for (int arcIndex = 0; arcIndex < section.total_arcs; ++arcIndex) {
			if (matches(section.arcs_in_signalling_block_section[arcIndex].endNode))
				return true;
		}
	}
	return false;
}

bool TrainStepCache::findStationPosition(int stop, int route, double x, double& position) const {
	if (!m_inStep || stop < 0 || stop >= static_cast<int>(m_stationPositions.size()))
		return false;
	const StationEntry& entry = m_stationPositions[stop];
	if (!entry.kept || entry.route != route || entry.x != x)
		return false;
	position = entry.position;
	return true;
}

void TrainStepCache::storeStationPosition(int stop, int route, double x, double position) {
	if (!m_inStep || stop < 0)
		return;
	if (stop >= static_cast<int>(m_stationPositions.size()))
		m_stationPositions.resize(static_cast<std::size_t>(stop) + 1);
	m_stationPositions[stop] = {true, route, x, position};
}

double Train::stationRoutePositionMeters(int stationIndex) const {
	// A stop at X 0 takes its position from run.infra.stations by its arrival name, which an arrival can change. Other stops are
	// kept by their X, which is never 0, so equal values have equal bits.
	if (stationIndex < 0 || stationIndex >= numStations || stationIndex >= static_cast<int>(Stations.size()) || Stations[stationIndex].X == 0)
		return uncachedStationRoutePositionMeters(stationIndex);
	const double x = Stations[stationIndex].X;
	double position = 0.0;
	if (stepCache.findStationPosition(stationIndex, indexOfRoute, x, position))
		return position;
	position = uncachedStationRoutePositionMeters(stationIndex);
	stepCache.storeStationPosition(stationIndex, indexOfRoute, x, position);
	return position;
}

double Train::uncachedStationRoutePositionMeters(int stationIndex) const {
	if (!stationIsOnRoute(stationIndex))
		return -1;
	const string stationName = stationNameForArrivalStats(stationIndex);
	double stationX = Stations[stationIndex].X;
	if (stationX == 0) {
		for (int h = 0; h < run_->infra.numStations; h++) {
			if (run_->infra.stations[h].stationName == stationName) {
				stationX = run_->infra.stations[h].X;
				break;
			}
		}
	}
	const double stationMeters = stationX * 1000.0;
	for (int h = 0; h < run_->infra.routes[indexOfRoute].N_Block_Sections; h++) {
		const Section& section = run_->infra.routes[indexOfRoute].sequence_of_block_sections[h];
		const double low = std::min(section.GeoXBegNode, section.GeoXEndNode) - 5.0;
		const double high = std::max(section.GeoXBegNode, section.GeoXEndNode) + 5.0;
		if (stationMeters >= low && stationMeters <= high) {
			const double portion = run_->infra.routes[indexOfRoute].reversed_direction
				? section.GeoXBegNode - stationMeters
				: stationMeters - section.GeoXBegNode;
			return section.start_node.X * 1000.0 + portion - (stationIndex == shortCallStop ? shortCallMetres : 0.0);
		}
	}

	return stationMeters;
}

void Train::recordStationPassagesAtTime(int time_seconds) {
	if (time_seconds <= 0 || time_seconds >= trajectorySize())
		return;

	const double previous = instant_spatial_position[time_seconds - 1];
	const double current = instant_spatial_position[time_seconds];
	if (previous == -9999 || current == -9999)
		return;

	const double toleranceMeters = 5.0;
	const double low = std::min(previous, current) - toleranceMeters;
	const double high = std::max(previous, current) + toleranceMeters;
	for (int s = runStartStop; s < numStations; s++) {
		if (StationArrivals[s] >= 0)
			continue;

		const double stationMeters = stationRoutePositionMeters(s);
		if (stationMeters < 0)
			continue;
		if (stationMeters >= low && stationMeters <= high) {
			StationArrivals[s] = time_seconds * timestep;
			if (isNoneId(StationArrivalNames[s]))
				StationArrivalNames[s] = Stations[s].stationName;
		}
	}
}
