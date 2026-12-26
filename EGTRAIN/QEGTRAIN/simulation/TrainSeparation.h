#ifndef TRAINSEPARATION_H
#define TRAINSEPARATION_H

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

struct SimulationRun;
class Train;

/// \file
/// The separation of the trains that follow each other at levels 3 and 4, and the safety margin that they kept.
///
/// The train ahead of a train in a step is the train whose rear end it takes as the end of its movement authority on a section of
/// level 3 or 4, whether or not something nearer (a stop, a signal, a speed limit) decides its speed in that step. For a train in
/// following mode it is the leader, unless another train has come between the two. There is none when the train finds no such rear
/// end on the sections that it looks ahead.
///
/// The separation is the distance along the route of the train from its front to the rear of the train ahead, both at the end of
/// the step, and not the reported position that the train works with.

/// A step in which a train had a train ahead at level 3 or 4. The train records it at the end of that step
/// (Train::recordTrainAhead) with the margin that then applied, because the state that the margin depends on changes during the
/// run. trainSeparations adds the separation afterwards.
struct SeparationSample {
	std::int32_t step = 0;			  ///< The step, in seconds from the start of the run.
	std::int32_t trainAhead = 0;	  ///< The index of the train ahead in SimulationRun::trains.
	std::int32_t signallingLevel = 0; ///< The level of the section where the train ahead reported its rear end: 3 or 4.
	float constantM = 0.0F;			  ///< The minimum margin (m), InitialParameters::endOfAuthorityMarginM.
	float positionErrorM = 0.0F;	  ///< The part of the margin (m) for the errors of the positions of both trains.
	float communicationDelayM = 0.0F; ///< The part of the margin (m) for the communication delay.
	float controlDelayM = 0.0F;		  ///< The part of the margin (m) for the control delays of both trains.
	float brakingM = 0.0F;			  ///< The part of the margin (m) for the braking distance beyond that of the train ahead.
	float speedDependentM = 0.0F;	  ///< The part of the margin (m) that is run in the time gap, or in the delay of relative braking.
	/// The separation (m). NaN while the train records it, and when the train ahead has no position at the end of the step because it
	/// left the network.
	float separationM = std::numeric_limits<float>::quiet_NaN();

	/// The safety margin (m), which is the sum of its parts.
	float marginM() const { return constantM + positionErrorM + communicationDelayM + controlDelayM + brakingM + speedDependentM; }
};

/// The recorded samples of train (Train::separationSamples) with their separations, from the recorded positions of both trains of run.
std::vector<SeparationSample> trainSeparations(const SimulationRun& run, const Train& train);

/// The header row of separationCsvRow, without a line ending.
std::string separationCsvHeader();
/// The row of sample in TrainSeparation.csv and in the CSV of the window Train separation, without a line ending. trainFields is
/// the CSV text of the train, its operating code, its service and its occurrence, positionM the position (m) of its front on its
/// route in the step, and trainAhead the name of the train ahead.
std::string separationCsvRow(const std::string& trainFields, double positionM, const std::string& trainAhead, const SeparationSample& sample);

/// Writes TrainSeparation.csv in folder: a row for each step in which a train had a train ahead at level 3 or 4, by train in the
/// order of the run and then by step. A run without such a step writes no file. Throws std::runtime_error when the file cannot be
/// written (simulation/RunOutputFile.h).
void printTrainSeparations(const SimulationRun& run, const std::string& folder);

#endif // TRAINSEPARATION_H
