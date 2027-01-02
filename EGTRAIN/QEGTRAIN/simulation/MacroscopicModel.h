#ifndef MACROSCOPICMODEL_H
#define MACROSCOPICMODEL_H

#include "util/BlockingTimeCore.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/// \file
/// The macroscopic events and processes of a finished run, with the headways at the stations, for a macroscopic
/// timetabling model. computeMacroscopicModel reads nothing but its arguments. Times are seconds of the run and
/// positions are scene positions in metres.

/// Where a train passes a station on its route: a timetable point of the run (Train::TimetablePoints).
struct MacroscopicTimetablePoint {
	std::string station;					///< Name of the station, as the run names it
	double arrival = -1.0;					///< When the train reached the station; below 0 when it did not
	double departure = -1.0;				///< When it left the station; below 0 when it did not
	double positionM = 0.0;					///< Scene position of the point
	std::optional<double> plannedArrival;	///< Planned arrival in seconds when known
	std::optional<double> plannedDeparture; ///< Planned departure in seconds when known
};

/// A blocking time of a train with the scene positions of its section.
struct MacroscopicOccupation {
	BlockingTimeDiagramInput times; ///< The occupation as the Capacity window reads it
	double geoStartM = 0.0;			///< Scene position of the start of the section, or of the element at levels 3 and 4
	double geoEndM = 0.0;			///< Scene position of the end of the section, or of the element at levels 3 and 4
};

/// The extent of a section of a route, in scene positions; the end can lie below the start.
struct MacroscopicSection {
	double geoStartM = 0.0; ///< Scene position of the start of the section
	double geoEndM = 0.0;	///< Scene position of the end of the section
	/// Outer switch positions in scene metres when the section holds a switch, for extending default station areas.
	std::optional<std::pair<double, double>> switchExtentM;
	/// Station names located in this section, so default interlocking walks stop before another station.
	std::vector<std::string> stations;
};

/// A train of the run.
struct MacroscopicTrain {
	std::string description;						///< trainDescription, which names the train
	int number = 0;									///< Occurrence number of the service (Train::ID)
	bool reversed = false;							///< True when the train runs its route in the reverse direction
	std::vector<MacroscopicTimetablePoint> points;	///< Its timetable points in route order
	std::vector<MacroscopicOccupation> occupations; ///< Its blocking times
	std::vector<MacroscopicSection> routeSections;	///< The sections of its route, for the default station area
};

/// The area of a station whose blocks give its headways.
struct MacroscopicStationArea {
	std::string station; ///< Name of the station, as the timetable points name it
	/// Explicit area extent in metres, start below end; when set, overrides any default interlocking area. The default
	/// area of another station takes in no switch inside it.
	std::optional<std::pair<double, double>> extentM;
	/// Optional interlocking extent inferred from station-local tracks and switches, combined with route sections by
	/// default. Without an explicit extent, the default area of another station takes in no switch inside it.
	std::optional<std::pair<double, double>> defaultExtentM;
};

/// The kind of an event, in the order of the numbers that the export writes before its name ("3-arr").
enum class MacroscopicEventType {
	Departure,	   ///< "0-dep": the train leaves a station where it stood
	PassDeparture, ///< "1-depthru": the train passes a station without standing, as it leaves
	PassArrival,   ///< "2-arrthru": the train passes a station without standing, as it comes
	Arrival		   ///< "3-arr": the train arrives at a station and stands there
};

/// The name of an event type in the export: "0-dep", "1-depthru", "2-arrthru" or "3-arr".
const char* macroscopicEventTypeName(MacroscopicEventType type);

/// An arrival or a departure of a train at a station. Its 1-based file id is its index in MacroscopicModel::events plus 1.
struct MacroscopicEvent {
	std::size_t train = 0;									   ///< Index of the train in the trains of the call
	std::size_t point = 0;									   ///< Index of the timetable point in the points of the train
	std::string station;									   ///< Station of the event
	std::string farStation;									   ///< The previous station of the train for an arrival, the next one for a departure
	MacroscopicEventType type = MacroscopicEventType::Arrival; ///< Kind of event
	double time = 0.0;										   ///< Whole seconds of the run
	std::optional<double> plannedTime;						   ///< Planned event time in seconds when known
};

/// The kind of a process: between two events of a train, or a headway between events of two trains.
enum class MacroscopicProcessType {
	Run,   ///< "run": from the departure at a station to the arrival at the next
	Dwell, ///< "dwell": from the arrival at a station to the departure, with a stop
	Thru,  ///< "thru": from the arrival at a station to the departure, without a stop
	Infra  ///< "infra": the minimum headway between an event of one train and one of another at a station
};

/// The name of a process type in the export: "run", "dwell", "thru" or "infra".
const char* macroscopicProcessTypeName(MacroscopicProcessType type);

/// A process between two events.
struct MacroscopicProcess {
	std::size_t fromEvent = 0;								   ///< Index of the first event in MacroscopicModel::events
	std::size_t toEvent = 0;								   ///< Index of the second event in MacroscopicModel::events
	MacroscopicProcessType type = MacroscopicProcessType::Run; ///< Kind of process
	/// The realised duration of a train process; the minimum headway of an infra process.
	double minimum = 0.0;
	/// For an infra process whose headway, or that of the reverse process, is 0 or less: the headway minus the occupation
	/// time of the critical block (criticalOccupation).
	std::optional<double> maximum;
	/// For an infra process: end minus start of occupation of the first train on the block that gives the headway.
	std::optional<double> criticalOccupation;
	/// Planned time of the to event minus planned time of the from event when both planned times are present.
	std::optional<double> scheduled;
};

/// The events and processes of a run.
struct MacroscopicModel {
	std::vector<MacroscopicEvent> events;	   ///< The events, train by train, in the order of their timetable points
	std::vector<MacroscopicProcess> processes; ///< The train processes in event order, then the infra processes
};

/// The events, train processes and station headways of the trains.
///
/// A train has an arrival at each realised point after its first where it arrived, and a departure at each point that it
/// left before the last point of its timetable (so a train starting mid-route with no arrival keeps its departure).
/// Between consecutive events of a train lies a run, a dwell or a pass through (thru). At each station of `areas`, every
/// ordered pair of calls of different trains that occupy its area has a headway on each side of the station, where the
/// side before is the one at lower scene positions: between the arrivals of trains in the forward direction and the
/// departures of trains in the reverse direction before the station, and the other way round after it. The headway is
/// blockingTimePairHeadway of the occupations of the two calls on that side, with the times of the two events as
/// references.
MacroscopicModel computeMacroscopicModel(const std::vector<MacroscopicTrain>& trains,
	const std::vector<MacroscopicStationArea>& areas);

/// As above, but hands the processes over in parts, in the same order: first those of the trains, then the headways of each station.
/// takeProcesses is called with the events of the run and the processes of the part, which the call may not keep.
void computeMacroscopicModel(const std::vector<MacroscopicTrain>& trains, const std::vector<MacroscopicStationArea>& areas,
	const std::function<void(MacroscopicModel&)>& takeProcesses);

#endif // MACROSCOPICMODEL_H
