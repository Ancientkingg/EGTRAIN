#ifndef MACROSCOPICMODELFILES_H
#define MACROSCOPICMODELFILES_H

#include "simulation/MacroscopicModel.h"

#include <string>
#include <vector>

struct RunInfrastructure;
struct SimulationRun;

/// \file
/// The files of the macroscopic model of a run. Each writer throws std::runtime_error when a file cannot be written
/// (simulation/RunOutputFile.h).

/// Builds the station areas for `computeMacroscopicModel` from `infrastructure`: explicit station areas in metres when
/// set, otherwise an optional default interlocking extent inferred from tracks exclusive to the station and their
/// connected switch clusters.
std::vector<MacroscopicStationArea> macroscopicStationAreas(const RunInfrastructure& infrastructure);

/// Writes Events.csv, Processes.csv and, when `writeOverview` is true, Processes_And_Connected_Events_Overview.csv of
/// `model`, computed for `trains`, to `folder`: comma-separated with a header line, a fixed number of fields per row
/// and C locale numbers, streamed row by row.
void writeMacroscopicModelFiles(const std::vector<MacroscopicTrain>& trains, const MacroscopicModel& model,
	const std::string& folder, bool writeOverview = false);

/// Computes the macroscopic model of a finished run, from the timetable points and blocking times of its trains and the
/// areas of its stations, and writes its files to `folder` (writeMacroscopicModelFiles). The overview file is written
/// only when `run.settings.exportDetailedTrajectories` is true.
void writeMacroscopicModel(const SimulationRun& run, const std::string& folder);

#endif // MACROSCOPICMODELFILES_H
