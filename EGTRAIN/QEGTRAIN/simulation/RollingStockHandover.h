#ifndef ROLLING_STOCK_HANDOVER_H
#define ROLLING_STOCK_HANDOVER_H

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class Route;
class Section;
class Train;
struct SimulationRun;

/// The gap in metres that a train closing up to another one in a join leaves behind its tail.
inline constexpr double kJoinGapM = 2.0;
/// The highest speed in m/s at which a train closes up to another one in a join, from where it would otherwise stop for it.
inline constexpr double kJoinApproachSpeedMs = 20.0 / 3.6;

/// The trains of a run that run on as other trains at a station (scene rolling stock connections): the predecessors stand on their
/// platform at their last stop, and in one step they leave the network and the successors enter there, on the sections that the
/// predecessors held. Each train is its own Train with its own route and results; the handover links them. A turnaround has one
/// predecessor and one successor, and so does a short turn (applyMeasure), whose predecessor ends its run at a stop that a measure
/// chose and whose successor starts there (Train::runStartStop). A split has several successors, which stand one behind the other
/// from the front, and a join several predecessors, the later ones closing up to those already there (updateJoinApproaches).
struct RollingStockHandover {
	std::vector<int> predecessors;	   ///< Indices in SimulationRun::trains of the trains that arrive, from the front in a join.
	std::vector<int> successors;	   ///< Indices in SimulationRun::trains of the trains that leave, from the front in a split.
	std::vector<int> predecessorStops; ///< For each predecessor, the index in its Stations of the stop where it hands over.
	/// The least seconds from the arrival of the predecessors to the departure of the successors (Train::departureNotBefore).
	int minTurnaroundSeconds = 0;
	/// What became of a handover.
	enum class State {
		Pending,   ///< The predecessors have not handed over yet.
		Done,	   ///< The successors entered in place of the predecessors.
		Dissolved, ///< The trains run apart: a predecessor ends its run elsewhere, or a successor does not run or cannot stand there.
	};
	State state = State::Pending; ///< What became of the handover.
	/// The latest time in seconds of the run at which a predecessor came to a stand at its stop, its arrival in the results, recorded
	/// when the handover was done; -1 before.
	double arrivalSeconds = -1.0;
	int step = -1;		///< The step in which the handover was done or dissolved; -1 while it is pending.
	std::string reason; ///< Why the handover was dissolved; empty otherwise.
	/// True for a split: one train leaves as several.
	bool isSplit() const { return successors.size() > 1; }
	/// True for a join: several trains leave as one.
	bool isJoin() const { return predecessors.size() > 1; }
};

/// True when handover is the index of a handover of run that has neither been done nor dissolved. False for -1.
bool isPendingHandover(const SimulationRun& run, int handover);

/// True when the train has not entered and is dormant or waiting for its pending handover.
bool waitsToBeFormed(const SimulationRun& run, const Train& train);

/// The trains that train runs on as through its pending handover, and those that each of them runs on as in turn. The handover except,
/// with what follows from it, is left out.
std::vector<int> laterTrains(const SimulationRun& run, const Train& train, int except = -1);

/// The IDs of the sections of route under a train whose head is at headMetres on the route and that is lengthMetres long, from the
/// tail to the head.
std::vector<std::string> routeSectionsUnder(const Route& route, double headMetres, double lengthMetres);

/// The IDs of section and every section of run that conflicts with it: section.IDConnectedBS, any section whose IDConnectedBS
/// lists section, and the sections connected to those base sections.
std::vector<std::string> conflictingSectionIds(const SimulationRun& run, const Section& section);

/// True when train stands, after step, at the end of authority of a train for which awaited is true, or of a train that does so itself.
bool waitsFor(const SimulationRun& run, const Train& train, std::size_t step, const std::function<bool(const Train&)>& awaited);

/// True when, after step, other stands on the track that train still has to run over, or over a crossing on it.
bool standsOnWayOf(const SimulationRun& run, const Train& train, const Train& other, std::size_t step);

/// True when section, for step, is occupied only by trains of the pending join of train and by trains that stay behind them, and no
/// train of the other direction can still run over the track where train starts before the join, also not as a later train (laterTrains).
/// That one no longer counts once the approach of train to its partner is clear. At levels 3 and 4 train may start there.
bool heldOnlyByOwnJoin(SimulationRun& run, const Train& train, const Section& section, int step);

/// The position (m) on the route onto of the place at metres on route, through the coordinates of the track in the scene, also when
/// the routes run in opposite directions. Empty when onto does not run over that place on the same section or scene arc.
std::optional<double> placeOnRoute(const Route& route, const Route& onto, double metres);

/// True when, in step, no train is in the single-track zone of limit l (SimulationRun::singleTrackLimits), has reserved it, or stands
/// on or is committed to the way out of it toward the route of train (RunInfrastructure::singleTrackWayOutTrains), but those that
/// train is formed from by its pending handover, and the other trains that the handover forms (a split). They take the place of the
/// predecessors in the zone at the handover, so such a zone does not keep them out.
bool singleTrackHeldOnlyByPredecessors(SimulationRun& run, const Train& train, std::size_t l, int step);
/// singleTrackHeldOnlyByPredecessors for the zone that the authority with authorityDescription closes; false for an authority that
/// does not close a single-track zone (kSingleTrackAuthorityPrefix).
bool singleTrackHeldOnlyByPredecessors(SimulationRun& run, const Train& train, const std::string& authorityDescription, int step);

/// Does the pending handovers of run that are due in step t, before the trains move: once every predecessor has dwelt at its stop,
/// the successors enter on the sections of the predecessors, however late their own entry (Train::departure_time), and stand at
/// their first stop (Train::runStartStop) until they may leave. The predecessors leave the network in the same step, at the end of
/// which the successors occupy the sections under them, so that those are never free in between, and the train holds its place in a
/// single-track zone throughout. A handover whose successors cannot enter yet waits, and its predecessors keep standing. A handover
/// whose predecessor no longer ends its run at its stop, or whose successor will not run, is dissolved first
/// (dissolveRollingStockHandover), and so is a split or join that reverses when a successor cannot stand on its route where the
/// predecessors actually stand (placeOnRoute).
void applyRollingStockHandovers(SimulationRun& run, int t);

/// For each join in step t, after applyRollingStockHandovers: once a predecessor of a pending join stands at its stop, gives each
/// other predecessor that has not stood at its own stop yet a short call kJoinGapM behind the tail of the rearmost one standing,
/// or where it already is when that is closer (Train::shortCallStop), and names that one its partner (Train::joinPartner). Then
/// decides, from the positions of step t - 1, whether the join approach of each train with a partner is clear in step t
/// (Train::joinApproachClear): while the join is pending, no other train is on its way up to that partner or in its way
/// (joinApproachClear in the source file), and no signal failure, closure, single-track zone held the other way or reservation of
/// the other direction is on the sections from the head of the train to the tail of the partner or on a section that conflicts
/// with one. Once the train, on a clear approach, could pass in its next step the last point where it can still stop before
/// Train::joinCapFromMetres, the approach stays clear while the partner is in the network. The approach of a train that waits to
/// enter counts from the step in which it is due, with its head where it starts.
void updateJoinApproaches(SimulationRun& run, int t);

/// Ends the pending handover number handover of run in step t without a handover, and logs reason: the predecessors leave the
/// network at the end of their run as other trains do, and the successors enter on their own at their departure time. A standby
/// successor is dormant again instead (Train::dormant) and stays out of the network until another short turn forms it.
void dissolveRollingStockHandover(SimulationRun& run, int handover, int t, const std::string& reason);

/// The delay in seconds at a departure planned at plannedSeconds and made at departedSeconds that a train ready to leave at readySeconds
/// (Train::departureNotBefore) owes to its turnaround: readySeconds - plannedSeconds, but no less than 0 and no more than the departure
/// was late. 0 when one of the times is missing (below 0).
double turnaroundDelaySeconds(double readySeconds, double plannedSeconds, double departedSeconds);

/// The departure of train from its first stop (Train::runStartStop) in seconds of the run, as the timetable results give it (one step
/// before Train::StationDepartures); -1 before it left.
double firstDepartureSeconds(const Train& train);

/// The delay in seconds at the departure of successor k (counted from 0) of handover that the turnaround, split or join passed on:
/// how much later than its planned departure the train was ready (Train::departureNotBefore), but no more than it left late. 0 for a
/// handover that was not done or a successor that has not left.
double handoverPassedOnDelay(const SimulationRun& run, const RollingStockHandover& handover, std::size_t k = 0);

/// The text that the status and the train shown on the canvas give train in step while a handover holds it, empty otherwise. At its
/// last stop, while the handover is pending: "Continues as B-1", "Splits into B-1, C-1" or, for a join, "Waits to join C-1 as D-1".
/// While it closes up to the partner of its join (Train::joinApproachClear): "Joining B-1". At its first stop, after a planned departure that has passed, until Train::departureNotBefore: "Turnaround after A-1, ready at
/// 06:12:00", "Split from A-1, ready at ..." or "Joined from B-1, C-1, ready at ..."; once it could leave, a rear part of a split
/// that the part ahead holds (Train::partInTheWay): "Waits for B-1 to clear".
std::string rollingStockHoldText(const SimulationRun& run, const Train& train, int step);

/// Writes TrainTrajectories/RollingStockHandovers.txt in folder: one row per successor of each handover, so one per handover but
/// for a split, with its trains, station, the latest arrival, the handover, ready and departure times in seconds of the run, the
/// delay passed on and the state. Nothing for a run without handovers.
void printRollingStockHandovers(const SimulationRun& run, const std::string& folder);

#endif // ROLLING_STOCK_HANDOVER_H
