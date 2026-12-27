#include "simulation/TrainSeparation.h"

#include "simulation/RunOutputFile.h"
#include "simulation/SimulationRun.h"
#include "util/CsvWriter.h"

#include <algorithm>
#include <cstddef>

namespace {

// True when the two sections share track: they are the same section, or one is a diverging switch section over the block of the
// other (Section::IDConnectedBS).
bool sharesTrack(const Section& a, const Section& b) {
	const auto liesOver = [](const Section& over, const std::string& id) {
		return std::find(over.IDConnectedBS, over.IDConnectedBS + over.N_ConnectedBS, id) != over.IDConnectedBS + over.N_ConnectedBS;
	};
	return a.ID == b.ID || liesOver(a, b.ID) || liesOver(b, a.ID);
}

// What to add to a position (m) on route ahead for the same place on route behind, which runs in the same direction. The two can
// count from other points: a reversed route counts from its own end, and a jump in the coordinates moves the sections after it
// (Route::adjustRouteAcrossDiffRegions). The scene coordinates of the sections do not move, so they connect the two. Taken from
// section of ahead, or when the routes have split before it, from the last section before it that they share; NaN without one.
double routeOffsetM(const Route& behind, const Route& ahead, int section) {
	for (; section >= 0; --section) {
		const Section& there = ahead.sequence_of_block_sections[static_cast<std::size_t>(section)];
		for (int index = 0; index < behind.N_Block_Sections; ++index) {
			const Section& here = behind.sequence_of_block_sections[static_cast<std::size_t>(index)];
			if (!sharesTrack(here, there))
				continue;
			const double sceneM = here.GeoXBegNode - there.GeoXBegNode;
			return (here.start_node.X - there.start_node.X) * 1000 + (behind.reversed_direction ? sceneM : -sceneM);
		}
	}
	return std::numeric_limits<double>::quiet_NaN();
}

} // namespace

std::vector<SeparationSample> trainSeparations(const SimulationRun& run, const Train& train) {
	std::vector<SeparationSample> samples = train.separationSamples;
	// The section of the route of the train ahead that holds its rear end, and routeOffsetM there. Both stay for many steps.
	int trainAhead = -1;
	int section = 0;
	double offset = 0;
	for (SeparationSample& sample : samples) {
		const Train& ahead = run.trains[static_cast<std::size_t>(sample.trainAhead)];
		const auto step = static_cast<std::size_t>(sample.step);
		const double front = ahead.instant_spatial_position[step];
		if (!isValidTrajectorySample(sample.step, ahead.earliestActiveTrajectoryIndex, ahead.End_Time,
				static_cast<int>(ahead.instant_spatial_position.size()), front))
			continue;
		const Route& route = run.infra.routes[static_cast<std::size_t>(ahead.indexOfRoute)];
		const auto sectionAt = [&route](int index) -> const Section& { return route.sequence_of_block_sections[static_cast<std::size_t>(index)]; };
		// The part of a train that has not entered yet is not on the track.
		const double rear = std::max(front - ahead.train_length, sectionAt(0).start_node.X * 1000);
		const bool sameTrain = sample.trainAhead == trainAhead;
		int under = sameTrain ? section : 0;
		while (under + 1 < route.N_Block_Sections && rear >= sectionAt(under).end_node.X * 1000)
			++under;
		if (!sameTrain || under != section) {
			trainAhead = sample.trainAhead;
			section = under;
			offset = routeOffsetM(run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)], route, section);
		}
		sample.separationM = static_cast<float>(rear + offset - train.instant_spatial_position[step]);
	}
	return samples;
}

std::string separationCsvHeader() {
	return csv::makeRow({"Train", "Operating code", "Service ID", "Occurrence", "Time[s]", "Position[m]", "Signalling level", "Train ahead",
		"Separation[m]", "Margin[m]", "Constant part[m]", "Position error part[m]", "Communication delay part[m]", "Control delay part[m]",
		"Braking part[m]", "Speed-dependent part[m]"});
}

std::string separationCsvRow(const std::string& trainFields, double positionM, const std::string& trainAhead, const SeparationSample& sample) {
	return trainFields + ','
		+ csv::makeRow({csv::formatDouble(sample.step * timestep), csv::formatDouble(positionM), std::to_string(sample.signallingLevel), trainAhead,
			csv::formatFloat(sample.separationM), csv::formatFloat(sample.marginM()), csv::formatFloat(sample.constantM),
			csv::formatFloat(sample.positionErrorM), csv::formatFloat(sample.communicationDelayM), csv::formatFloat(sample.controlDelayM),
			csv::formatFloat(sample.brakingM), csv::formatFloat(sample.speedDependentM)});
}

void printTrainSeparations(const SimulationRun& run, const std::string& folder) {
	if (std::all_of(run.trains.begin(), run.trains.end(), [](const Train& train) { return train.separationSamples.empty(); }))
		return;
	const std::string path = folder + "/TrainSeparation.csv";
	std::ofstream output = openRunOutputFile(path, std::ios::binary);
	output << separationCsvHeader() << '\n';
	for (const Train& train : run.trains) {
		const std::string trainFields =
			csv::makeRow({train.trainDescription, train.operatingCode, train.serviceId, std::to_string(train.serviceOccurrence)});
		for (const SeparationSample& sample : trainSeparations(run, train))
			output << separationCsvRow(trainFields, train.instant_spatial_position[static_cast<std::size_t>(sample.step)],
				run.trains[static_cast<std::size_t>(sample.trainAhead)].trainDescription, sample)
				   << '\n';
	}
	closeRunOutputFile(output, path);
}
