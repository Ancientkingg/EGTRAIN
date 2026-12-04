#include "simulation/MacroscopicModelFiles.h"

#include "simulation/RunOutputFile.h"
#include "simulation/SimulationRun.h"
#include "util/CsvWriter.h"

#include <cstddef>
#include <fstream>
#include <ios>
#include <string>
#include <utility>
#include <vector>

namespace {

/// The timetable points, blocking times and route sections of a train of a finished run.
MacroscopicTrain macroscopicTrain(const SimulationRun& run, const Train& source) {
	const Route& route = run.infra.routes[static_cast<std::size_t>(source.indexOfRoute)];
	MacroscopicTrain train;
	train.description = source.trainDescription;
	train.number = static_cast<int>(source.ID);
	train.reversed = route.reversed_direction;
	for (const TrainEvent& point : source.TimetablePoints)
		train.points.push_back({point.SuccessorID, point.Time, point.Time2, point.Position});
	for (int index = 0; index < source.N_BlockSections; ++index) {
		const BlockingTimes& blockingTime = source.BlockTime[index];
		MacroscopicOccupation occupation;
		occupation.times.blockId = blockingTime.BlockID;
		occupation.times.startOccTime = blockingTime.StartOccTime;
		occupation.times.endOccTime = blockingTime.EndOccTime;
		occupation.times.posStart = blockingTime.PosStart;
		occupation.times.posEnd = blockingTime.PosEnd;
		occupation.times.isComplete = blockingTime.IsComplete;
		occupation.geoStartM = blockingTime.GeoPosStart;
		occupation.geoEndM = blockingTime.GeoPosEnd;
		train.occupations.push_back(occupation);
	}
	for (int index = 0; index < route.N_Block_Sections; ++index) {
		const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(index)];
		train.routeSections.push_back({section.GeoXBegNode, section.GeoXEndNode});
	}
	return train;
}

/// Writes a CSV file with a header line.
void writeRows(const std::string& path, const std::vector<std::string>& header,
	const std::vector<std::vector<std::string>>& rows) {
	std::ofstream file = openRunOutputFile(path, std::ios::binary);
	file << csv::makeDocument(header, rows);
	closeRunOutputFile(file, path);
}

/// A time as a whole number of seconds.
std::string wholeSeconds(double time) {
	return std::to_string(static_cast<long long>(time));
}

/// 1 for a train that runs its route reversed, otherwise 0.
std::string direction(const MacroscopicTrain& train) {
	return train.reversed ? "1" : "0";
}

/// The maximum duration of a process, or an empty field when it has none.
std::string maximumText(const MacroscopicProcess& process) {
	return process.maximum ? csv::formatDouble(*process.maximum) : csv::kMissingValue;
}

} // namespace

void writeMacroscopicModelFiles(const std::vector<MacroscopicTrain>& trains, const MacroscopicModel& model,
	const std::string& folder) {
	std::vector<std::vector<std::string>> rows;
	rows.reserve(model.events.size());
	for (const MacroscopicEvent& event : model.events) {
		const MacroscopicTrain& train = trains[event.train];
		rows.push_back({std::to_string(event.id), train.description, std::to_string(train.number), direction(train),
			event.station, event.farStation, macroscopicEventTypeName(event.type), wholeSeconds(event.time)});
	}
	writeRows(folder + "/MacroEvents.csv",
		{"event_id", "train", "train_number", "direction", "station", "far_station", "event_type", "time"}, rows);

	rows.clear();
	rows.reserve(model.processes.size());
	for (const MacroscopicProcess& process : model.processes)
		rows.push_back({std::to_string(process.fromEvent), std::to_string(process.toEvent), csv::formatDouble(process.minimum),
			csv::kMissingValue, maximumText(process), macroscopicProcessTypeName(process.type)});
	writeRows(folder + "/MacroProcesses.csv",
		{"from_event_id", "to_event_id", "min_duration", "scheduled_duration", "max_duration", "process_type"}, rows);

	rows.clear();
	int processId = 0;
	for (const MacroscopicProcess& process : model.processes) {
		std::vector<std::string> row = {std::to_string(++processId), macroscopicProcessTypeName(process.type)};
		for (const int eventId : {process.fromEvent, process.toEvent}) {
			const MacroscopicEvent& event = model.events[static_cast<std::size_t>(eventId - 1)];
			const MacroscopicTrain& train = trains[event.train];
			row.insert(row.end(), {macroscopicEventTypeName(event.type), train.description, direction(train), event.station, wholeSeconds(event.time)});
		}
		row.insert(row.end(), {csv::formatDouble(process.minimum), maximumText(process), csv::kMissingValue});
		rows.push_back(std::move(row));
	}
	writeRows(folder + "/MacroProcessesOverview.csv",
		{"process_id", "process_type", "event1_type", "train1", "direction1", "station1", "time1", "event2_type", "train2",
			"direction2", "station2", "time2", "min_duration", "max_duration", "scheduled_duration"},
		rows);
}

void writeMacroscopicModel(const SimulationRun& run, const std::string& folder) {
	std::vector<MacroscopicTrain> trains;
	trains.reserve(static_cast<std::size_t>(run.numTrains));
	for (int index = 0; index < run.numTrains; ++index)
		trains.push_back(macroscopicTrain(run, run.trains[static_cast<std::size_t>(index)]));
	std::vector<MacroscopicStationArea> areas;
	areas.reserve(static_cast<std::size_t>(run.infra.numStations));
	for (int index = 0; index < run.infra.numStations; ++index) {
		const Stations& station = run.infra.stations[static_cast<std::size_t>(index)];
		MacroscopicStationArea area;
		area.station = station.stationName;
		if (station.hasArea)
			area.extentM = std::make_pair(station.areaStartKm * 1000.0, station.areaEndKm * 1000.0);
		areas.push_back(std::move(area));
	}
	writeMacroscopicModelFiles(trains, computeMacroscopicModel(trains, areas), folder);
}
