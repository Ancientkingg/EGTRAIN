#ifndef MACROSCOPICMODELFILES_H
#define MACROSCOPICMODELFILES_H

#include "simulation/MacroscopicModel.h"

#include <string>
#include <vector>

struct SimulationRun;

/// \file
/// The files of the macroscopic model of a run. Each writer throws std::runtime_error when a file cannot be written
/// (simulation/RunOutputFile.h).

/// Writes MacroEvents.csv, MacroProcesses.csv and MacroProcessesOverview.csv of `model`, computed for `trains`, to
/// `folder`: comma-separated with a header line, a fixed number of fields per row and C locale numbers.
void writeMacroscopicModelFiles(const std::vector<MacroscopicTrain>& trains, const MacroscopicModel& model,
	const std::string& folder);

/// Computes the macroscopic model of a finished run, from the timetable points and blocking times of its trains and the
/// areas of its stations, and writes its files to `folder` (writeMacroscopicModelFiles).
void writeMacroscopicModel(const SimulationRun& run, const std::string& folder);

#endif // MACROSCOPICMODELFILES_H
