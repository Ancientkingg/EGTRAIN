#ifndef Rolling_Stock_hpp
#define Rolling_Stock_hpp

// The member functions of the classes in this header are defined in the RollingStock*.cpp files in this folder. Only these short
// bodies stay inline, with the files that call them:
// - the empty destructor of Train;
// - BlockingTimeList (RollingStockBlockingTimes.cpp, RollingStock.cpp, MainWindow.cpp, test_characterization.cpp);
// - isShortOfBrakingPoint, isPastStopHoldback and their constants (RollingStockStops.cpp, RollingStockTrajectory.cpp,
//   test_operationsbuilder.cpp);
// - Train::brakingCurveSpeed (RollingStockBraking.cpp, RollingStockTrajectory.cpp, test_operationsbuilder.cpp);
// - Train::obeysAuthority (RollingStockBraking.cpp, RollingStockTrajectory.cpp) and Train::authorityRoutePosition
//   (RollingStockBraking.cpp, RollingStockTrajectory.cpp, test_operationsbuilder.cpp), which read the route of the run and so are
//   defined in SimulationRun.h;
// - the trajectory accessors Train::speedKmhAt, positionKmAt, trajectorySize and recordEarliestActiveTrajectoryIndex
//   (DispatchController.cpp, MainWindow.cpp, RollingStockStops.cpp, test_operationsbuilder.cpp).

#ifdef signals
#define EGTRAIN_RESTORE_SIGNALS_KEYWORD
#undef signals
#endif
#include "scene/PassengerDwellModel.h"
#include "scene/SceneModel.h"
#ifdef EGTRAIN_RESTORE_SIGNALS_KEYWORD
#define signals Q_SIGNALS
#undef EGTRAIN_RESTORE_SIGNALS_KEYWORD
#endif
#include "simulation/Signalling.h"
#include "simulation/StepSeries.h"
#include "simulation/TrainSeparation.h"
#include "scene/RuntimeLimits.h"
#include "util/Log.h"
#include "util/TrajectoryUtil.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#include <cmath> // std::fabs

extern InitialParameters initial_variables;

struct SimulationRun;

/// Builds the trains, the timetable, the incidents and entrance delays of the selected scenario, the passenger capacity of
/// the platforms and the passengers of a loaded scene into the run. selectedScenarioId and selectedOccurrences are those of
/// DispatchController::prepareScene. The scene must pass validateRunnableScene: the builder does not repeat its checks of
/// the platforms. The run's random generator is seeded from initial_variables.randomSeed first. When the
/// diagnostics hold an error, nothing else of the run and nothing of initial_variables changes; otherwise initial_variables
/// takes the name, base time, duration, buffer time, running time recovery and the numbers of tracks and routes of the scene.
std::vector<SceneDiagnostic> buildOperationsFromScene(SimulationRun& run, const SceneModel& scene,
	const std::string& selectedScenarioId = {},
	const SceneRunSelection& selectedOccurrences = {});

/// Returns the operations state of the run to that of a new run: the trains and their storage, platforms, passengers,
/// incidents and statistics.
void prepareNativeOperationsState(SimulationRun& run);

/// Derives the seed for demand arrivals from the run seed by mixing with a constant and clamping to 1..kMaxRandomSeed,
/// so demand draws do not alter the sequence of draws of the run.
unsigned long deriveDemandRandomSeed(unsigned long runSeed);

/// The reset between scene runs, which is the same as preparing a new run.
void resetNativeOperationsState(SimulationRun& run);

/// Passenger capacity of a train: 300 for the traction unit and 300 for each wagon.
int trainPassengerCapacity(double numberOfWagons);

/// Occupancy as a ratio of passengers to capacity. An unknown capacity (zero or
/// negative) gives 0, so it never counts as congested.
double passengerOccupancyRatio(int passengers, int capacity);


/// The blocking time of one train at one block section, or at one infrastructure element at levels 3 and 4. Times are
/// seconds from the start of the run (steps) and durations seconds; positions are metres. Times and durations are -1
/// until computed.
class BlockingTimes {
public:
	InternedId BlockID; ///< ID of the block section, or of the infrastructure element.
	/// ID of the location or block section after this one; "None" after the last element of the route. A VirtualTDSB is
	/// skipped, so it is never a VirtualTDSB.
	InternedId NextBlockID;
	InternedId trainDescription; ///< trainDescription of the train.
	double StartRunTime;		  ///< When the head enters the section.
	double EndRunTime;			  ///< When the head leaves the section.
	double StartApproachTime;	  ///< When the approach to the section begins.
	double EndApproachTime;		  ///< End of the approach: StartRunTime.
	double StartClearTime;		  ///< Start of the clearing: EndRunTime.
	double EndClearTime;		  ///< When the tail leaves the section.
	double length;				  ///< Length of the section in kilometres (Section::length); 0 for an infrastructure element.
	double StartOccTime;		  ///< Start of the blocking time: StartApproachTime minus setupTime and sightReacTime.
	/// End of the blocking time: EndClearTime plus ReleaseTime, plus RunTimeMargin for a block section.
	double EndOccTime;
	double setupTime;	  ///< Setup time of the route.
	double sightReacTime; ///< Sight and reaction time.
	double ApproachTime;  ///< EndApproachTime minus StartApproachTime.
	double RunTime;		  ///< EndRunTime minus StartRunTime.
	double clearingTime;  ///< EndClearTime minus StartClearTime.
	double ReleaseTime;	  ///< Release time.
	/// Running time supplement in seconds: added to EndOccTime for a block section and to EndRunTime for an element at
	/// levels 3 and 4; -1 when none applies.
	double RunTimeMargin;
	double PosStart;	///< Route position of the start of the section.
	double PosEnd;		///< Route position of the end of the section.
	double GeoPosStart; ///< Scene position of the start of the section.
	double GeoPosEnd;	///< Scene position of the end of the section.
	/// ID of the other edge of the same diverging switch, whose blocking time is joined with this one; "None" otherwise.
	InternedId ConnectedBlockingTimeID;
	double PosConnectedBlockingTime; ///< Route position of the other edge of the switch; -1 when there is none.
	/// Speed in m/s of the train that passed the element before this one; -1 when there was none. Level 4 uses it for
	/// the approach time.
	double SpeedPreviousTrain;
	InternedId NamePreviousTrain;				 ///< trainDescription of the train that passed the element before; "None" when none.
	InternedId NextBlockIDPreviousTrain;		 ///< NextBlockID of that train; "None" when none.
	int SignallingLevel;						 ///< Signalling level of the block section; kSignallingLevelUnset by default.
	bool IsEndOfDivSwitchBeingStartOfADivSwitch; ///< Copy of InfraElement::isEndOfDivSwitchStartOfADivSwitch.
	/// True when the switch was already in the position the train needs, so no extra setup time is needed. True for other
	/// elements.
	bool InfraElementInPositionForTrain;
	bool LocationWithSwitch;				  ///< True when the element is a switch.
	bool IsAlreadyUniformedToConnectedSwitch; ///< True once the blocking time has been joined with that of the other edge of its switch.
	InternedId SwitchName;					  ///< InfraElement::SwitchName of a switch; "None" otherwise.
	InternedId stationName;				  ///< Name of the station at the element; "None" otherwise.
	bool IsComplete;						  ///< False when a start time is missing or the end comes before the start.

	/// Sets the times, durations and positions to -1, the IDs to "None" and IsComplete to true.
	BlockingTimes();

	/// Check that the last recorded status of the infrastructure element is in line with what the train needs, and sets
	/// InfraElementInPositionForTrain and the data of the previous train.
	void checkIfLastInfraElementStatusIsInLineWithTrainNeeds(const std::string& TrainName, const std::list<InfraEvent>& ListAllInfraEvents);
};

/// The rule that finds the start of the approach to a block section at a fixed-block level.
enum class BlockingTimeMethod {
	Conventional, ///< Level 0: the approach starts when the head enters the section before.
	Etcs2,		  ///< Level 2: the approach starts when the braking distance of the train first reaches the start of the section.
};

/// Blocking times of one train, indexed like an array. Indexing a non-const list
/// past the end grows it with default-constructed entries; growing never moves
/// existing entries. Indexing a const list never grows it.
class BlockingTimeList {
public:
	/// The entry at index, which is added when the list is shorter. A negative index throws std::out_of_range.
	BlockingTimes& operator[](int index) {
		checkIndex(index);
		if (index >= static_cast<int>(entries.size()))
			entries.resize(static_cast<std::size_t>(index) + 1);
		return entries[static_cast<std::size_t>(index)];
	}

	/// The entry at index, or a default entry when the list is shorter. A negative index throws std::out_of_range.
	const BlockingTimes& operator[](int index) const {
		checkIndex(index);
		static const BlockingTimes unset;
		if (index >= static_cast<int>(entries.size()))
			return unset;
		return entries[static_cast<std::size_t>(index)];
	}

private:
	// A run catches the exception and fails with its message.
	void checkIndex(int index) const {
		if (index < 0)
			throw std::out_of_range("Blocking time index " + std::to_string(index) + " is negative; the list has "
				+ std::to_string(entries.size()) + " entries");
	}

	std::deque<BlockingTimes> entries;
};

// Largest number of trains a scene may expand to. It is a validation and editor
// limit, not a storage size: SimulationRun::trains holds exactly the trains of the scene.
inline constexpr int Max_N_Reg = RuntimeLimits::kMaxExpandedTrains;

// A train that has braked into a stop is parked kStopHoldbackM short of the stopping point, as the
// standing-train steps of RollingStockTrajectory.cpp park it. The parked position and a
// stopping point that is compared with it are rounded differently on targets that fuse multiply
// and add, so they can differ by a few units in the last place in either direction. The tolerance
// is far above that error and far below any real distance. A position within the tolerance of the
// hold-back position is at the stop: it is neither short of it nor past it.
inline constexpr double kStopHoldbackM = 0.0001;
inline constexpr double kStopHoldbackToleranceM = 1e-6;
/// True when position (m) is short of the hold-back position before brakingPoint (m), beyond the tolerance.
inline bool isShortOfBrakingPoint(double position, double brakingPoint) {
	return position < brakingPoint - kStopHoldbackM - kStopHoldbackToleranceM;
}
/// True when position (m) is past the hold-back position before stoppingPoint (m), beyond the tolerance.
inline bool isPastStopHoldback(double position, double stoppingPoint) {
	return position > stoppingPoint - kStopHoldbackM + kStopHoldbackToleranceM;
}

/// The branch of Train::trajectoryComputationIncludingMovingBlock, or of the braking step that it calls, that produced the sample
/// of a step. Train::stepBranch holds the number of the value of the current step, and the numbers do not change.
enum class TrajectoryBranch : int {
	None = 0,				///< No branch: a step before the train enters, and from End_Time + 2 on.
	Accelerate = 1,			///< Accelerates towards the speed limit.
	BreakdownHold = 5,		///< Stands still for a breakdown incident.
	ServiceStop = 5,		///< Stands at a service stop, or leaves it; the same number as BreakdownHold.
	AtSignal = 6,			///< Stands at the end of an arc: held by a red signal or an end of authority there, or leaving.
	Cruise = 12,			///< Holds its speed at the speed limit.
	FollowBrakingPlan = 52, ///< Takes the next state of the stored braking plan.
	ReplanBraking = 53,		///< Brakes on a plan made in this step on the braking curve that it already had.
	FullBraking = 54,		///< Brakes with the full braking force.
	NewBrakingCurve = 55,	///< Brakes on a plan made in this step on a new braking curve, for a new target or a first braking step.
	BreakdownBraking = 56,	///< Brakes on its braking curve to a stand for a breakdown incident.
	HoldAtAuthority = 323,	///< Stands at an end of authority.
	LeaveTrainOrder = 532,	///< Leaves a node with a train order.
	HoldAtTrainOrder = 534, ///< Stands at a node with a train order.
	ZeroSpeedLimit = 958,	///< Stands on an arc whose speed limit is 0.
	FollowLeader = 1002,	///< Follows the leader of its virtual coupling, or runs at the highest speed that the dynamic margin allows.
};

/// What one train reuses within the steps of a run: the results of Train::BrakDist_Block and Train::predictBraking of the current
/// step and of the step before, and the route positions of its stops. A braking result depends on the arguments, on the arcs of the
/// sections (their X, gradient and curvature), which only the builders write, and on the rolling stock values of the train, which
/// change in a run only with the mass of its passengers: Train::updatePassengerMass then drops the braking results. A
/// route position depends on the route index and the X of the stop, which are part of its key, and on the route, the stops and the
/// stations of the run, which only the builders write. The cache answers only between beginStep and endStep, which
/// runSimulationStep calls for every train around each step. It keeps the braking results of a step only for the step that follows
/// it, and the route positions while each step follows the one before. A copy starts empty and outside a step, so a result never
/// passes to another train or run.
class TrainStepCache {
public:
	/// The arguments of one Train::BrakDist_Block call. The doubles are compared bit for bit.
	struct BrakingQuery {
		Section* sections = nullptr; ///< The sections of the call, BS.
		int count = 0;				 ///< Their number, Blocks.
		double fromSpeed = 0.0;		 ///< V1 in m/s.
		double toSpeed = 0.0;		 ///< V2 in m/s.
		double target = 0.0;		 ///< X0 in metres.
		double cutoff = 0.0;		 ///< cutoff in metres.
	};

	/// The arguments of one Train::predictBraking call without trajectory vectors. The doubles are compared bit for bit.
	struct BrakingPredictionQuery {
		Section* sections = nullptr; ///< The sections of the call.
		int count = 0;				 ///< Their number.
		double head = 0.0;			 ///< Starting head position in metres.
		double speed = 0.0;			 ///< Starting speed in m/s.
		double targetSpeed = 0.0;	 ///< Target speed in m/s.
		double deceleration = 0.0;	 ///< Deceleration in m/s2, or 0 for the service deceleration.
	};

	/// The states of one braking curve, walked back from its target step by step (Train::inverseBrakingStep). They do not depend on
	/// the speed of the train, so a train that nears the same target goes on with them in every step.
	struct BackwardCurve {
		Section* sections = nullptr;						 ///< The sections of the curve.
		int count = 0;										 ///< Their number.
		double target = 0.0, toSpeed = 0.0;					 ///< Target in metres and speed there in m/s.
		std::vector<double> heads, speeds;					 ///< Head (m) and speed (m/s) 1, 2, ... steps before the target.
		/// Section and arc of each head; exact holds 1 when a forward lookup there is known to have met no arc that starts further on.
		std::vector<int> headSections, headArcs;
		std::vector<char> exact;
		bool ended = false;									 ///< True when no step leads to the last state.
		double endedAt = 0.0;								 ///< The head (m) of the failed step.
		const Arc* arc = nullptr;							 ///< Cursor of the walk, as Train::BackwardBrakingArcCursor.
		int section = 0, arcIndex = 0;						 ///< Cursor of the walk.
		bool ordered = false, rising = true;				 ///< Cursor of the walk; true while every speed is above the one before it.
		int usedIn = 0;										 ///< The step that used it last.
	};
	/// The kept curve to this target, or an empty one to fill; nullptr outside a step. Valid until the next call.
	BackwardCurve* backwardCurve(Section* sections, int count, double target, double toSpeed);

	/// An empty cache outside a step.
	TrainStepCache() = default;
	/// An empty cache outside a step, whatever the other one holds.
	TrainStepCache(const TrainStepCache&);
	/// Empties the cache and leaves the step, whatever the other one holds.
	TrainStepCache& operator=(const TrainStepCache&);

	/// Starts step `step` of the run. The results of the step that ended become those of the step before when `step` follows it,
	/// and are dropped otherwise.
	void beginStep(int step);
	/// Ends the step. Until the next beginStep the cache finds nothing and keeps nothing.
	void endStep();
	/// Drops the braking results of this step and of the step before. The step and the route positions stay.
	void dropBrakingResults();
	/// True when query was answered in this step or in the step before; start receives that answer.
	bool findBrakingStart(const BrakingQuery& query, double& start);
	/// Keeps start as the answer to query in this step. Does nothing outside a step.
	void storeBrakingStart(const BrakingQuery& query, double start);
	/// True when query was answered in this step or in the step before; complete and end receive that answer.
	bool findBrakingPrediction(const BrakingPredictionQuery& query, bool& complete, double& end);
	/// Keeps complete and end as the answer to query in this step. Does nothing outside a step.
	void storeBrakingPrediction(const BrakingPredictionQuery& query, bool complete, double end);
	/// True when a route position (m) of stop `stop` was kept for the route index route and the stop X x (km); position receives it.
	bool findStationPosition(int stop, int route, double x, double& position) const;
	/// Keeps position (m) as the route position of stop `stop` for the route index route and the stop X x (km). Does nothing outside
	/// a step.
	void storeStationPosition(int stop, int route, double x, double position);

private:
	struct BrakingEntry {
		BrakingQuery query;
		double start = 0.0;
	};
	struct BrakingPredictionEntry {
		BrakingPredictionQuery query;
		bool complete = false;
		double end = 0.0;
	};
	struct StationEntry {
		bool kept = false;
		int route = 0;
		double x = 0.0;
		double position = 0.0;
	};
	std::vector<BrakingEntry> m_brakingStarts, m_previousBrakingStarts;
	std::vector<BrakingPredictionEntry> m_brakingPredictions, m_previousBrakingPredictions;
	std::vector<StationEntry> m_stationPositions; // by stop
	std::vector<BackwardCurve> m_curves;		  // the first m_curveCount are in use, the others keep their memory
	std::size_t m_curveCount = 0;
	int m_step = 0;
	bool m_inStep = false, m_hasStep = false;
};

/// A train: one occurrence of a service, with its rolling stock, its timetable, and its state and results during the run.
/// The vectors such as instant_train_speed hold one sample per step and are indexed by the step t, which is seconds from
/// the start of the run (see timestep). Positions on the route are metres, speeds m/s, forces N, power W and energy MJ.
/// Arrays indexed by stop hold kMaxTimetableStations entries.
class Train { // NOLINT(clang-analyzer-optin.performance.Padding): reordering the members is out of scope
public:
	/// The run that the train is part of, which the operations builder sets. The train does not own it.
	SimulationRun* run_ = nullptr;
	double number_of_wagons = 0.0; ///< Number of wagons, without the traction unit.
	/// Factor on total_train_mass in the equation of motion: sceneTrainMassFactor on the empty train and 1 on its passengers, who do
	/// not rotate.
	double massFactor = 0.0;
	/// Mass of the traction unit in kg, with that of the passengers on board when the train has no wagons.
	double mass_of_traction_unit = 0.0, mass_of_a_wagon = 0.0, total_train_mass = 0.0, max_train_decelaration = 0.0, max_train_speed = 0.0, g = 0.0, frontal_wagon_area = 0.0, massPerWagonAxle = 0.0, Jerk = 0.0, train_length = 0.0;
	/// \var Train::mass_of_a_wagon
	/// Mass of one wagon in kg.
	/// \var Train::total_train_mass
	/// Mass of the train in kg: the traction unit plus massPerWagonAxle, so with the passengers on board.
	/// \var Train::max_train_decelaration
	/// Deceleration of full braking in m/s2 with the passengers on board (setPassengerMass).
	/// \var Train::max_train_speed
	/// Speed limit of the train in m/s, appliedMaximumSpeedMs.
	/// \var Train::g
	/// Gravity acceleration in m/s2.
	/// \var Train::frontal_wagon_area
	/// Frontal area of a wagon in m2, used in the wagon resistance.
	/// \var Train::massPerWagonAxle
	/// Mass of all wagons together in kg (mass_of_a_wagon times number_of_wagons), not a mass per axle, with that of the passengers on
	/// board.
	/// \var Train::Jerk
	/// Rate at which the braking deceleration builds up, in m/s3.
	/// \var Train::train_length
	/// Length of the train in metres.

	/// The values of a train without passengers that the mass of its passengers changes.
	struct EmptyTrain {
		double tractionUnitMass = 0.0; ///< Mass of the traction unit in kg.
		double wagonMass = 0.0;		   ///< Mass of all wagons together in kg.
		double massFactor = 0.0;	   ///< Factor on the mass in the equation of motion (sceneTrainMassFactor).
		double deceleration = 0.0;	   ///< Deceleration of full braking in m/s2.
	};
	EmptyTrain emptyTrain; ///< The values of this train without passengers, which the builder gives and the run keeps.
	/// A number of passengers whose mass the train carries from a step on.
	struct PassengerLoad {
		int firstStep = 0;	///< The first step that the train moves with them.
		int passengers = 0; ///< The passengers on board.
	};
	/// The changes of the passengers in the mass of the train during the run, in the order of their steps; the train starts empty.
	std::vector<PassengerLoad> passengerLoads;
	/// Sets the masses, massFactor and max_train_decelaration to those of emptyTrain with passengers on board, each of
	/// InitialParameters::passengerMassKg. Nothing else writes them after the builder. The mass of the passengers counts with the
	/// wagons, or with the traction unit of a train without wagons. The brake force stays that of the empty train, so that the
	/// deceleration drops as the mass grows, unless the brakes adapt to the load (InitialParameters::passengerBrakesAdaptToLoad).
	void setPassengerMass(int passengers);
	/// Takes the passengers on board at the end of step into the mass of the train, from the movement of the next step on, and drops
	/// what was worked out with the mass before: the braking results of stepCache, also those that the train behind asked for, and
	/// the stored braking plan. Does nothing when they are as many as before or passengers have no mass.
	void updatePassengerMass(int step);
	/// Sets the masses and the deceleration to those with which the train moved in step, for a result that is worked out from the
	/// trajectory after the run.
	void recallPassengerMass(int step);

	/// Deceleration of an emergency braking in m/s2, for the dynamic safety margin of the train behind (SafetyMarginParts). It is that
	/// of the empty train, whatever the passengers on board: the train behind counts on the hardest braking of this one.
	double emergencyDeceleration = kDefaultEmergencyDecelerationMs2;
	/// Time in seconds from receiving data to a change of the traction or brakes, for the dynamic safety margin.
	double controlDelaySeconds = kDefaultSafetyMarginControlDelaySeconds;

	StepSeries<double> instant_train_speed; ///< Speed at each step in m/s.
	int velocityIntervals;					 ///< Number of speed bands of the traction curve, the used entries of Vlb to C2; at most 20.
	/// Lower speed bound of each band of the traction curve; the code compares it with the speed in m/s.
	double Vlb[20] = {}, Vub[20] = {}; ///< Upper speed bound of each band, which the band does not include.
	/// Coefficients of the tractive effort c0 + c1 v + c2 v^2 of each band, which give N for v in m/s.
	double C0[20] = {}, C1[20] = {}, C2[20] = {}; ///< See C0.
	/// \var Train::C1
	/// See C0.

	double resistanceCoefficient = 0.0; ///< Coefficient of the wagon resistance (Sauthoff formula) that multiplies the speed in km/h.
	/// Head position on the route in metres at each step; -9999 at the step after End_Time and 0 after that.
	StepSeries<double> instant_spatial_position;
	/// Section of the head at each step, as its index in the sections of the route indexOfRoute; kOutsideRoute before the train
	/// enters and from End_Time + 2 on; kNoBlockSection at End_Time + 1 and on a step held by a breakdown. blockSectionIdAt gives
	/// its ID.
	StepSeries<std::int32_t> instant_block_section_occupied;
	/// instant_block_section_occupied of a step that found no section, whose ID is empty.
	static constexpr std::int32_t kNoBlockSection = -1;
	/// instant_block_section_occupied of a step before the train enters or after it has left the route, whose ID is "-".
	static constexpr std::int32_t kOutsideRoute = -2;
	/// The ID of the section of the head at step t, a step of the run: "-" for kOutsideRoute and empty for kNoBlockSection. The
	/// route must still be that of the run that made the step.
	const std::string& blockSectionIdAt(int t) const;
	StepSeries<double> instant_train_power_consumption; ///< Power at each step in W; -9999 at the step after End_Time and 0 after that.
	/// Branch-applied wheel effort [N], aligned with trajectory samples; -9999 at the step after End_Time and 0 after that.
	StepSeries<double> instant_train_tractive_effort;
	StepSeries<double> instant_train_energy_consumption; ///< Energy used up to each step in MJ; negative power counts as zero.
	/// Energy in MJ used without regenerative braking, including EnergyForAuxiliaries.
	double TotalEnergyConsumed, TotalEnergySubstationRequest, TotalEnergyConsWithRegBrak, TotalEnergySubstRequestWithRegBrak;
	/// \var Train::TotalEnergySubstationRequest
	/// TotalEnergyConsumed divided by the substation efficiency, in MJ.
	/// \var Train::TotalEnergyConsWithRegBrak
	/// Energy in MJ with regenerative braking: negative power counts, scaled by the regenerative efficiency, plus
	/// EnergyForAuxiliaries.
	/// \var Train::TotalEnergySubstRequestWithRegBrak
	/// TotalEnergyConsWithRegBrak divided by the substation efficiency, in MJ.

	double EnergyForAuxiliaries = 0.0; ///< Energy for auxiliaries in MJ: 10 % of the traction energy.
	/// Step from which the train may enter, in seconds from the start of the run. The builder sets it to
	/// scheduled_departure_time, or earlier for a train that stands at its first stop before it leaves.
	double departure_time = 0.0;
	double scheduled_departure_time = 0.0; ///< Entry time of the train in the timetable, in seconds from the start of the run.
	/// Last accelerating, cruising or following step, from which brakingEffort counts the braking time (temp + 1 is the
	/// first braking step).
	int temp, stop, counter; ///< 1 while the train follows the stored braking plan (Sbrak, Vbrak), 0 otherwise.
	/// \var Train::stop
	/// Step from which the dwell at a stop counts. Accelerating, cruising and following steps set it, some braking steps
	/// set it while the train moves, and the first standing step at a stop sets it.

	double ID = 0.0;		   ///< Occurrence number of the service, from 1.
	std::string type;		   ///< ID of the service.
	std::string operatingCode; ///< Operating code of this occurrence of the service.
	std::string serviceId;	   ///< ID of the scene service.
	int serviceOccurrence = 1; ///< 1-based occurrence of the service.
	/// Performance of the service in percent; it scales the tractive effort, the maximum speed and the track speed limits, not
	/// the signal speed limits.
	double servicePerformancePercent = 100.0;
	bool hasConfiguredMaximumSpeed = false; ///< True when the service sets its own maximum speed.
	double configuredMaximumSpeedKmh = 0.0; ///< Maximum speed of the service in km/h.
	double compositionMaximumSpeedMs = 0.0; ///< Maximum speed of the composition in m/s.
	/// Maximum speed in m/s the train runs at: the lower of the two above, scaled by servicePerformancePercent.
	double appliedMaximumSpeedMs = 0.0;
	double appliedMaximumSpeedKmh = 0.0;		  ///< appliedMaximumSpeedMs in km/h.
	std::vector<std::string> directIncidentIds;	  ///< IDs of the incidents that acted on this train directly, in order of first effect.
	double firstDirectIncidentTime = -1.0;		  ///< Time in seconds of the first direct incident; -1 when there is none.
	double firstDirectIncidentLocation = -1.0;	  ///< Position in metres where the first direct incident acted; -1 when there is none.
	bool destinationTerminationRequested = false; ///< True when a breakdown asks to mark the train terminated at the end of its route.
	bool destinationTerminated = false;			  ///< True once such a train has reached the end of its route.
	/// The stop at which a dispatching measure (applyMeasure) or a breakdown (applyBreakdownRunEnds) ends the run of the train, or -1
	/// while it runs its whole route. The train calls there, dwells, stands until runEndStandUntil and leaves the network
	/// (leaveNetworkAtStop); it does not call at the later stops.
	int runEndStop = -1;
	/// The stop at which the train starts its run: 0, or the stop where a short turn forms it from another train (applyMeasure). The
	/// train does not call at the stops before it.
	int runStartStop = 0;
	std::string compositionId; ///< The ID of the scene composition of the service, which a short turn checks.
	/// Makes the train start at stopIndex: it enters standing just before it (kStopHoldbackM), on the section of that place
	/// (entrySection), and does not call at the stops before it (runStartStop). With behindMetres above 0 it stands that much
	/// further back, with a short call there (shortCallStop), as the rear part of a split does. A negative offset places the
	/// stop beyond the node after a reversal; zero uses the node itself.
	/// It no longer starts behind another part (partAhead), and loses its partner in a join (joinPartner) with the short call of
	/// that join, which updateJoinApproaches gives it again.
	void startAtStop(int stopIndex, double behindMetres = 0.0);
	/// The stop at which the train calls away from its stop node, or -1: a part of a split, a joining train, or a train formed
	/// after reversal. Its head stands shortCallMetres (plus kStopHoldbackM) before the node; a negative offset is beyond it.
	/// The node itself is no stop of the train (isStopArc).
	int shortCallStop = -1;
	/// Signed distance in metres before the stop node of shortCallStop where the train calls; 0 without an offset.
	double shortCallMetres = 0.0;
	/// The index in SimulationRun::trains of the part of its split that stands directly ahead of this rear part at its first stop,
	/// or -1. The train does not leave that stop while the part ahead stands in its way (heldBehindPartAhead).
	int partAhead = -1;
	/// The index in SimulationRun::trains of the part ahead of this train (partAhead, its partAhead and so on) that stands in the
	/// way of this train leaving its first stop in step: at the end of the step before, its tail had not left the section of this
	/// train's head at a fixed-block level, or was not more than the safety margin of the run (InitialParameters::endOfAuthorityMarginM)
	/// ahead of the head at levels 3 and 4. A part that is not in the network, such as one cancelled after the split, is passed over
	/// for the parts ahead of it. -1 when none is in the way, and for a train without a part ahead.
	int partInTheWay(int step) const;
	/// True when the train with index other is one of the parts ahead of this train at their split: partAhead, its partAhead and so on.
	bool isPartAhead(int other) const;
	/// True when the train with index other is one that this train joins on a clear join approach: joinPartner, the partner of that
	/// one and so on, the trains that stand for the join ahead of it.
	bool joinsOnto(int other) const;
	/// The index in SimulationRun::trains of the train of the same pending join that this train closes up to at its last stop: the
	/// rearmost one that stands there (updateJoinApproaches); -1 for none. It moves to a train that comes to stand behind it until this
	/// train is committed to its approach (joinApproachLatched), and then stays set.
	int joinPartner = -1;
	/// The route position (m) where the head of this train stops behind joinPartner: kJoinGapM short of its tail, or where this
	/// train was already closer to it, as when it starts right behind it. It is the short call of this train at its last stop.
	double joinStandMetres = 0.0;
	/// The route position (m) from which this train runs at no more than kJoinApproachSpeedMs toward joinPartner: the start of
	/// the section of the partner's tail at a fixed-block level, the safety margin of the run before joinStandMetres at levels 3
	/// and 4.
	double joinCapFromMetres = 0.0;
	/// True in a step in which this train may close up to joinPartner (updateJoinApproaches): no other train is in its way or closing
	/// up to that partner, and nothing but the partner closes it. While the train waits to enter, it may then start behind a
	/// restrictive aspect (checkEntrance).
	bool joinApproachClear = false;
	/// True once this train, on a clear approach, could pass in its next step the last point where it can still stop before
	/// joinCapFromMetres (mayPassStopPoint). The approach then stays clear while joinPartner is in the network, so that the train does
	/// not lose it when it can no longer stop for a zero aspect.
	bool joinApproachLatched = false;
	/// True when the join approach of this train is clear and routeMetres is not beyond the tail of joinPartner, so that a zero
	/// aspect there does not stop it.
	bool inJoinApproach(double routeMetres) const;
	/// True when authority belongs to one of the trains that this train joins on a clear join approach (joinsOnto): the train closes
	/// up to joinPartner, so the authority does not hold it. With a long safety margin the end of a train ahead of joinPartner would.
	bool joinsBehind(const MovementAuthority& authority) const;
	/// The route position (m) of the place where the head of the train stops at stop s: the node of the stop, or shortCallMetres
	/// before it at shortCallStop. -1 for a stop that is not on the route.
	double stopRouteMetres(int s) const;
	/// The route position (m) of the node of stop s: stopRouteMetres without the short call. -1 for a stop that is not on the route.
	double stopNodeMetres(int s) const;
	/// A copy of arc that ends at the short call of shortCallStop instead (stopRouteMetres), as a stop without a train order, for
	/// serviceStopStep.
	Arc shortCallArc(const Arc& arc) const;
	/// The step before which the train does not leave the network at runEndStop, even once it has dwelt there: the end of a
	/// breakdown that ends its run there (applyBreakdownRunEnds), or infinity for one without an end. 0 for a train whose run only a
	/// measure ends, which leaves once it has dwelt. Above 0 the passengers on board alight when the train arrives at runEndStop.
	double runEndStandUntil = 0.0;
	/// True once the train has left the network at runEndStop (leaveNetworkAtStop). Its blocking times then end when it left.
	bool leftNetworkAtStop = false;
	/// The index in SimulationRun::handovers of the rolling stock handover (RollingStockHandover) in which the train continues as
	/// another one at runEndStop, or -1. While that handover is pending the train stands there.
	int continuesIn = -1;
	/// The index in SimulationRun::handovers of the rolling stock handover that forms the train from another one, or -1, also for a
	/// standby train whose handover was dissolved. While that handover is pending the train enters only through it.
	int formedIn = -1;
	/// True for a train of a standby service, which runs only when a short turn forms it.
	bool standby = false;
	/// True until a short turn forms this standby train, and again once the handover of that short turn is dissolved
	/// (dissolveRollingStockHandover): it cannot enter, reserve track or carry planned passengers.
	bool dormant() const { return standby && formedIn < 0; }
	/// The trains that this train is formed from, as "A-1, B-2", while it waits for its handover or once that was done; empty for a
	/// train that is not formed from another one or whose handover was dissolved.
	std::string formedFrom;
	/// The trainDescription of each train in formedFrom, from the front, set and cleared with it.
	std::vector<std::string> formedFromTrains;
	/// The earliest time in seconds of the run at which the train may leave its first stop (runStartStop): the arrival of the train it
	/// is formed from plus the turnaround, set by the handover; -1 when nothing but the timetable holds it (earliestDepartureAt).
	double departureNotBefore = -1.0;
	/// While the handover lets the train enter: the IDs of the sections that the trains it is formed from hold, which checkEntrance
	/// takes as free for this train. Empty otherwise.
	std::vector<std::string> takeoverSectionIds;
	/// The record in SimulationRun::appliedMeasures of the connection hold that keeps the train at the stop where it stands
	/// (holdConnections), or -1 while none does. The train does not leave the stop while it is set.
	int connectionHold = -1;
	/// The stop (an index of Stations) at which a connection hold (connectionHold) keeps the train, or last kept it; -1 before
	/// the first hold.
	int connectionHeldStop = -1;
	/// First step at which dwell and timetable allow departure at this call, or -1 before then. The wait of a transfer connection
	/// counts from it (holdConnections).
	int connectionReadyStep = -1;
	Section Bs;					  ///< Copy of the section of the head in the current step.
	const Section* bsSource = nullptr; ///< The section of the route that Bs copies.
	mutable int sectionHint = 0;	   ///< Index of the section that the last lookup of sectionUnder found.
	/// Index of the first of the N sections BS of the route of this train that holds head (m), or -1.
	int sectionUnder(double head, const Section* BS, int N) const;
	double Start_Node_X = 0.0;	  ///< X in kilometres where the train enters: the start of its route, or its first stop (startAtStop).
	int entrySection = 0;		  ///< Index in the route of the section of Start_Node_X.
	std::string TrainRouteID;	  ///< ID of the route of the train.
	int indexOfRoute;			  ///< Index of the route in RunInfrastructure::routes, from 0.
	std::string trainDescription; ///< Service ID and occurrence joined by "-", which names the train everywhere.
	/// True while the stored braking plan is below its target speed before its last point.
	bool GradientExceptionInBraking;
	/// Route position in metres, at each step, where braking for the current target begins. Only PrintTrajectory reads it, so it
	/// is kept only for a run that exports detailed trajectories and is empty otherwise.
	std::vector<double> BX;
	/// Stop nodes of the train in service order. Node::dwellTime, StopTime and StepStopped hold the dwell of each stop.
	std::vector<Node> Stations;
	/// Number of stops in use; equals Stations.size() for a train built from a scene
	int numStations;
	/// Capacity of the station-indexed arrays below; stations beyond this cap have no timetable slot
	static constexpr int kMaxTimetableStations = RuntimeLimits::kMaxTimetableStops;
	/// Clamps a served-station count to kMaxTimetableStations and logs a warning when it does.
	static int clampStationCount(int requested, const std::string& trainId);
	/// Index on the route of the section of each stop; -1 when the stop is not on the route.
	int stationBlockSection[kMaxTimetableStations];
	/// Index of the arc of each stop within its section; -1 when not on the route.
	int stationArc[kMaxTimetableStations];
	/// platformNumber of the platform of each stop, which the operations builder sets.
	int stationPlatformNumber[kMaxTimetableStations] = {};
	bool StoppedForServiceStop = false; ///< True while the train stands at a stop for its dwell.
	/// Name of the station of the stop while StoppedForServiceStop is true; empty before the first stop and "None" after
	/// the train has left a stop.
	std::string CurrentServiceStop;
	/// Platform ID of that stop; "None" before the first stop and after the train has left a stop, except at a node with
	/// respectOrder, where it keeps the last platform.
	std::string CurrentServiceStopPlatform;
	/// platformNumber of that platform; 0 when CurrentServiceStopPlatform is "None".
	int currentServiceStopPlatformNumber = 0;

	/// Arrival at each stop in seconds from the start of the run; -1 when the train did not arrive there.
	double StationArrivals[kMaxTimetableStations];
	/// First step in seconds from the start of the run in which the train stood at each stop for its service stop; -1 when it never
	/// did. This is later than StationArrivals, which is the passage of the timetable point of the stop.
	double StationStandStarts[kMaxTimetableStations];
	/// Last step in seconds from the start of the run in which the train stood at each stop, the one in which it left; -1 when it
	/// never stood there or had not left by the end of the run.
	double StationDepartures[kMaxTimetableStations];
	std::string StationArrivalNames[kMaxTimetableStations]; ///< Preserves served station names for post-run arrival analysis.
	/// Arrival delay at each stop in seconds: StationArrivals minus ScheduledArrivals; -1 when there is none.
	/// computeArrivalDelaysAtStations makes a negative delay 0.
	double StationDelay[kMaxTimetableStations];
	/// Delay at each stop in seconds without the entrance delay and the dwell disturbances of the earlier stops; -1 when
	/// there is none.
	double StationConsecDelay[kMaxTimetableStations];
	double StationDisturbance[kMaxTimetableStations]; ///< Disturbance of the dwell at each stop in seconds; 0, since nothing sets it.
	/// Whether dwell control acts on the call at each stop, which the operations builder sets: it is on, and its lists hold the id of
	/// the service and the id of the station. An empty list stands for all.
	bool stationDwellControlled[kMaxTimetableStations] = {};
	/// Dwell change applied by dwell control at each stop in seconds: negative when shortened (won), positive when extended (added), 0 when unchanged.
	double StationDwellControlSeconds[kMaxTimetableStations] = {};
	double ScheduledArrivals[kMaxTimetableStations] = {}; ///< Planned arrival at each stop in seconds from the start of the run; -1 when the stop has none.
	/// Planned departure at each stop in seconds from the start of the run, moved by an entrance delay at that stop; -1 when
	/// the stop has none. The train does not leave a stop before it.
	double ScheduledDepartures[kMaxTimetableStations] = {};
	double TotalInputDelays = 0.0; ///< Sum of the Entrance Delays +stochastic disturbances to dwell times, in seconds.
	double EntranceDelay;		   ///< Entrance delay of the train in seconds from the scenario; 0 when there is none.
	/// Station ID (runtime station name) of the first stop whose planned departure the entrance delay shifted; empty
	/// when none was applied
	std::string entranceDelayStationId;
	bool CanEnter;				 ///< True once checkEntrance let the train enter: the step reached departure_time and the first section allowed it.
	bool OutOfSimulation;		 ///< True once the train has passed the end of its route.
	int counter2;				 ///< 0 until checkEntrance lets the train enter, then 1.
	bool IsTrainCoupling;		 ///< True when the braking target is a point where the train can couple virtually to the train ahead (level 4).
	bool IsTrainInFollowingMode; ///< This boolean is true when the train is following another one in VC mode
	/// True when a train in following mode falls behind its leader because of speed limits, gradient or curvature, not
	/// because their routes split.
	bool IsInUnintentionalDecoupling;
	int CounterFollowingMode;				 ///< Number of steps the train has been in following mode.
	std::string LeadingTrainInFollowingMode; ///< trainDescription of the leader in following mode; "None" otherwise.
	/// Route position in metres of the current braking target.
	double Xobmin, Vobmin; ///< Speed in m/s to reach at the current braking target.
	/// Xobmin that the step before kept when it accelerated, braked or cruised; 0 when it kept none.
	double previousXob = 0.0;
	double previousVob = 0.0; ///< Vobmin that the step before kept; 0 when it kept none.
	/// Xobmin that this step keeps when it accelerates, brakes or cruises; 0 until it does. Each step starts by moving currentXob
	/// and currentVob to previousXob and previousVob.
	double currentXob = 0.0;
	double currentVob = 0.0; ///< Vobmin that this step keeps; 0 until it keeps one.

	/// Route positions in metres of the stored braking plan, 2,000 entries.
	std::vector<double> Sbrak = std::vector<double>(2000, 0.0), Vbrak = std::vector<double>(2000, 0.0);
	/// \var Train::Vbrak
	/// Speeds in m/s of the stored braking plan.

	/// Index of the last entry of the stored braking plan; -1 when there is none.
	int BrakStep;
	bool BrakingForEoA = false; ///< True while the train brakes for an ETCS end of authority on the route.
	/// True when the braking target of this step (europeanVitalComputerWithListsImproved) is a stop at the end of a train ahead.
	bool stopsForTrainAhead = false;
	/// True when the stop target is a level 4 tail, or with the dynamic margin also a level 3 tail, with a margin that grows with
	/// speed, evaluated at the candidate speed by the braking planner.
	bool growingMarginTarget = false;
	/// Extra safety margin (m) already subtracted from Xobmin for this step's target.
	double targetExtraMarginApplied = 0.0;
	/// Lower bound (m/s) on the speed passed to SafetyMarginRule::speedMarginM for the current step's target (leader speed while
	/// coupled, 0 otherwise).
	double targetSpeedMarginFloor = 0.0;
	/// Leader speed (m/s) for a relative-braking stop projection, whose braking part is fixed; 0 for an unprojected tail.
	double targetBrakingMarginFloor = 0.0;
	/// What a train knows of the train that reported a tail authority, for the dynamic kind of safety margin.
	struct KnownLeader {
		double tail = 0.0;			  ///< The tail authority at the step that is known, a route position (m) of the train behind.
		double acceleration = 0.0;	  ///< The acceleration (m/s2) of the train ahead in that step.
		bool relativeBraking = false; ///< True when the train behind counts on the braking distance of the train ahead.
		SafetyMarginTrain train;	  ///< The train ahead in that step, with its emergency deceleration.
		int step = -1;				  ///< The step that is known; -1 when the train ahead has no samples of it.
		double errorGrowthM = 0.0;	  ///< How much the error of its position (m) still grows before its next signal.
	};
	/// The train ahead that set the stop target of this step with the dynamic kind of safety margin.
	KnownLeader targetLeader;
	/// The largest positionErrorsAtNextSignals (m) with the train ahead since the train is in following mode; 0 outside it. It drops
	/// where a longer block section ends, and that is not a lead that ends the coupling.
	double coupledPositionErrorM = 0.0;
	/// Route position (m) of the nearest place ahead where this train has to stop and still can, by full braking from the start of the
	/// step; 0 when there is none. It is a stop or signal of its own, or fixedAuthorityEnd. While the train brakes for another target,
	/// the end of authority behind a train ahead counts too, where it lies for a train that stands, also beyond a switch that was
	/// locked too late for this train to stop before it.
	double ownStop = 0.0;
	bool ownStopIsAuthority = false; ///< True when ownStop is the end of authority of Last_Received_MA.
	/// Route position (m) of the nearest end of authority ahead that is no end of a train, which closestEndOfAuthority found in this
	/// step: a failed signal, a held track or an occupied switch; 0 when there is none.
	double fixedAuthorityEnd = 0.0;
	/// A place on the route (m) from where this train may run no faster than speed (m/s).
	struct LowerLimit {
		double position = 0.0; ///< Route position (m) where the limit starts.
		double speed = 0.0;	   ///< The limit (m/s).
	};
	/// The speed limits ahead in this step, without those that are no lower than a nearer one.
	std::vector<LowerLimit> lowerLimits;
	/// The least deceleration (m/s2) that full braking gives this train, at any speed, on the sections where it looks for targets in
	/// this step (lastSectionAhead); not above zero where a fall is steeper than its brakes hold.
	double leastBraking = 0.0;
	MovementAuthority Predicted_MA_To_CoupleAt; ///< Authority where the train is predicted to couple virtually to the train ahead.
	MovementAuthority Last_Received_MA;			///< Last movement authority applied to the train.
	MovementAuthority Last_MA_StoppedAt;		///< Last movement authority the train has stopped at.
	/// The branch that the current step took, as the number of its TrajectoryBranch; 0 (TrajectoryBranch::None) until it takes one.
	/// Each step starts at 0.
	int stepBranch = 0;
	/// Sets stepBranch to the number of branch.
	void setStepBranch(TrajectoryBranch branch) { stepBranch = static_cast<int>(branch); }
	int RunStartTime;			///< Step before the first step with a speed above 0 (Det_Run_Start_Time); 0 until computed.
	BlockingTimeList BlockTime; ///< Blocking times of the train, N_BlockSections of them, which the stage after the steps computes.
	int N_BlockSections;		///< Number of entries of BlockTime.
	int N_BlockTimeComplete;	///< Number of entries of BlockTime that are complete.
	/// Last step of the train: the first step at which its head is at or past the end of its route, or the last step of the
	/// run while it has not reached it.
	int End_Time;
	int earliestActiveTrajectoryIndex = -1; ///< First simulation sample in the active run; -1 until the train enters.
	bool IsTrainStoppedForEoA;				///< True while the train stands at an end of authority (Last_MA_StoppedAt).
	/// Arrival and departure at each station node on the route, where the train stops or not (ComputeTimetablingPoints).
	std::list<TrainEvent> TimetablePoints;

	/// Passenger capacity of the train (trainPassengerCapacity).
	int MAX_OnBoard_Passengers, Current_OnBoard_Passengers; ///< Passengers on board now; the train starts empty.
	/// Most passengers on board after any step of the run in which the train was in service; 0 until the first such step.
	int peakOnBoardPassengers = 0;
	/// Sum, over the steps in which the train was in service, of the passengers on board after the step.
	long long onBoardPassengerStepSum = 0;
	/// Number of steps counted in onBoardPassengerStepSum; stays 0 for a run without passengers or a train that never ran.
	int onBoardPassengerSteps = 0;
	/// Counts the passengers on board now into peakOnBoardPassengers, onBoardPassengerStepSum and onBoardPassengerSteps. Call it
	/// once per step, after the passenger step, for a train in service: one that has entered and is not out of the simulation.
	void recordOnBoardPassengers();

	/// Sets the default values. The vectors stay empty until setTrainVectorSizesFromInput.
	Train();
	/// Fills stationBlockSection and stationArc: for each stop, the index of the route section and of the arc whose end node is the
	/// stop's platform (the station when the stop has no platform, and the resolved scene node at a handover stop), or -1. The last
	/// such node counts, the far end of a platform with a stop node for each direction. Called after Stations, handover endpoints,
	/// or the route change, so that a step does not search the route for the stations.
	void cacheStationPositions();
	/// True when the end node of arc arc of route section section is a stop of this train (stationBlockSection and stationArc).
	/// The route is shared by the trains that run on it, so a stop is a property of the train and not of the route. False when
	/// section or arc is -1, the index of a stop that is not the end of an arc of the route, and for the node of shortCallStop.
	bool isStopArc(int section, int arc) const {
		if (section < 0 || arc < 0)
			return false;
		for (int s = 0; s < numStations; s++)
			if (s != shortCallStop && stationBlockSection[s] == section && stationArc[s] == arc)
				return true;
		return false;
	}


	/// Tractive effort in N at speed V in m/s, from the band of the traction curve that holds V, scaled by
	/// servicePerformancePercent. 0 outside every band.
	double tractiveEffort(double V);

	/// Track speed limit of arc in m/s for this train: speedLimit scaled by servicePerformancePercent.
	double trackSpeedLimit(const Arc& arc) const;

	/// Speed in m/s this train has to reach at the end of arc arc of route section section of the Blocks sections BS: the
	/// speedInBraking of the arc, at most the track speed limit of the next arc for this train, and at most the speed of a
	/// speed restriction of the route of the train that applies to the section of the next arc in step step
	/// (Route::speedRestrictions). The last arc of the route is its own next arc, as in setInfraSpeedLimits.
	double arcEndTargetSpeed(const Section* BS, int Blocks, int section, int arc, int step) const;

	/// Braking force in N after T seconds of braking: it grows with Jerk until the deceleration reaches max_train_decelaration.
	double brakingEffort(double T);


	/// Resistance in N of the traction unit at speed V in m/s
	/// (Modified Strahl Formulae_Italian FS Formulation)
	double traction_unit_resistences(double V) {
		return 4.2 * (mass_of_traction_unit * g / 1000) + 0.72 * pow(((V + 4.17) * 3.6), 2);
	}

	/// Resistance in N of the wagons at speed V in m/s, using the Sauthoff Formula
	double wagons_resistances(double V) {
		return (1.9 + resistanceCoefficient * (V * 3.6)) * (massPerWagonAxle * g / 1000) + 4.8 * (number_of_wagons + 2.7) * frontal_wagon_area * pow(((V + 4.17) * 3.6 / 10), 2); // Sauthoff Formulae for Passenger Trains
	}

	/// Resistance in N of the gradient G, as rise per length (Arc::gradient).
	double gradient_resistances(double G) { return g * (total_train_mass)*G; }

	/// Resistance in N of a curve of radius R in metres; 0 for a straight track (R = 0).
	double curvature_resistances(double R) { return R == 0.0 ? 0.0 : g * (total_train_mass) * 700 / (R * 1000); }

	/// Sum in N of all resistances at speed V in m/s on gradient G and curve radius R in metres.
	/// Virtual so that a test can replace the resistances.
	virtual double total_train_resistances(double V, double G, double R);

	/// Adds the energy of step t to instant_train_energy_consumption and returns the total in MJ.
	double train_energy_consumption(int t);

	/// A completed trajectory can leave a non-finite power sample at End_Time;
	/// treat that boundary sample and its aligned effort as zero, matching
	/// train_energy_consumption().
	void sanitizeTerminalPowerSample();

	/// Sets the energy totals of the train (MJ) from its samples between departure_time and End_Time: the energy consumed plus 10 % for
	/// auxiliaries, the energy requested from the substation (divided by EtaSubst), and both again with the braking power regenerated
	/// at the factor EtaRegBrak.
	void TotalEnergyConsumptionWithAndWithoutRegBraking(double EtaSubst, double EtaRegBrak);

	/// True when letting a train enter at origin in this step could close a crossover ahead of a train that can no longer
	/// brake for it.
	bool entryConflictsWithCrossover(int step, const Section& origin) const;

	/// True when this train, entering its route BS in this step, would stand on or in front of a train of its own direction: one
	/// that overlaps it, or that can no longer stop at the start of the first section under it at a fixed-block level, or behind its
	/// tail at levels 3 and 4, where that train can also be on another switch section over the same track, or come over a switch that
	/// this one stands over or right before to the track beyond it. A train that stands right at that point counts, as it can leave,
	/// but not when it waits there for a train whose place this one takes or that this one joins.
	bool entryCutsOffTrain(int step, const Section* BS) const;

	/// True when this train takes over from the trains that stand on the section entry, and the train other, of the other direction,
	/// stands before step ahead of the track that it shares with entry and lets this train go first: it waits there for one of those
	/// trains, also behind others, or its way leads past the whole of them.
	bool waitsForTakeover(const Train& other, int step, const Section& entry) const;

	/// True when a train of the other direction, at its position and speed of step - 1, could pass in its next step the last point
	/// where it can still stop the safety margin (InitialParameters::endOfAuthorityMarginM) before the track of entry, the first
	/// section of this train's route: it would stop there once this train has entered. The trains that this train takes over from
	/// (takesOverFrom) do not count, nor do those that wait for it (waitsForTakeover, waitsForJoin).
	bool entryMeetsOpposingTrain(int step, const Section& entry) const;

	/// True while this train enters through its handover (takeoverSectionIds) and other is a train of that handover: a predecessor,
	/// which leaves the network in the step in which this train enters, or another successor of a split, which enters with it right
	/// ahead of or behind it. The entry checks do not look at it.
	bool takesOverFrom(const Train& other) const;

	/// Lets the waiting train enter its route BS in step i (s): CanEnter becomes true once i >= departure_time and the section where
	/// it enters (entrySection) allows it. Where that section has a level, the entering train occupies it at once. The rules are
	/// under "Route entry" in docs/guides/signalling-levels.md.
	void checkEntrance(int i, Section* BS);

	/// Passenger-dependent dwell time (s) of Gibson et al. (1989) as used by Fernandez et al. (2007), with the coefficients beta0 to
	/// beta7 in beta and passengers spread over the doors at random: beta0 + beta1 * delta1 plus the longest door time
	/// B * (beta2 + beta3 * delta1 + beta4 * delta2) + A * (beta5 * exp(-beta6 * As) + beta7 * delta3), for B boarding and A alighting
	/// at the door, where As = min(A, 1 / beta6) for beta6 > 0 and As = A otherwise; 0 when nobody boards or alights. The three crowding thresholds are those of run_->settings
	/// (passengerPlatformCrowdingThreshold, passengerOnboardCrowdingThreshold and passengerCarBoardingThreshold).
	/// Before boarding, pass places to count how many of the N_BoardPax passengers fit within boardingWindow seconds; the on-board
	/// load then counts them as on board already, as it does after boarding when places is null.
	double computePaxDependentDwellTimeAtStations(int N_BoardPax, int N_AlightPax, double PlatformOccupancyRate,
		const std::array<double, kPassengerDwellCoefficientCount>& beta, double boardingWindow = 0.0, int* places = nullptr);

	/// True when the aspect of the block section is restrictive: red, or red-red at level 5.
	bool isAspectRestrictive(const Section& BS) const;

	/// A signal failure makes an End of Authority for every route copy of the failed section, and a held single-track
	/// section makes one of the same type for the routes against its holder. Its position is expressed for the
	/// direction of its route, so only trains of that direction obey it, and of its route only when it names one.
	inline bool obeysAuthority(const MovementAuthority& authority) const;

	/// Whether the train has to stop at authority when it lies ahead: a locked switch, a failed signal or held single-track section
	/// that it obeys, the rear end of a train of its direction, or the front end of a train of the other direction.
	inline bool isInTheWay(const MovementAuthority& authority) const;

	/// True while a signal failure of section, where this train enters its route, holds it at its entry in step, or a single-track
	/// zone held against its route does, unless handedOver: it enters through its handover, and the trains it is formed from alone
	/// hold the zone (singleTrackHeldOnlyByPredecessors).
	bool isEntrySectionFailed(const Section& section, int step, bool handedOver) const;

	/// Position in metres of the authority on the route of this train, for an authority on section.
	inline double authorityRoutePosition(const MovementAuthority& authority, const Section& section) const;

	/// The place (m) on the route of this train, with its head at head (m), where the track begins that it shares with other, a train of
	/// the other direction that reported authority; infinity when they share none.
	double sharedTrackStart(const Train& other, const MovementAuthority& authority, double head) const;

	/// True when other stands, after step, at the end of authority of a train that this one joins (joinsOnto), or of a train that does so
	/// itself: it cannot move before this train has closed up.
	bool waitsForJoin(const Train& other, std::size_t step) const;

	/// True when authority is an end of a train of the other direction that stands, and this train goes first, or they would wait for
	/// good. That train waits, before the track that both use, for a train of this direction and sees an end of this one ahead too.
	/// Or it does not stand on the way of this one (standsOnWayOf), and it waits for the join of this one (waitsForJoin), or the
	/// trains wait in a circle that ends at this one, which stands. Of two trains that wait for each other so, only the first to move
	/// goes on: it then no longer waits for the other.
	bool goesBefore(const MovementAuthority& authority) const;

	/// True when the tail of a train ahead is still ahead of head (m), given the route position of the "Tale" authority it reported.
	/// This holds while head is less than the margin of the run (InitialParameters::endOfAuthorityMarginM) past the authority: the
	/// reported tail lags the real tail by at least the margin plus the reporting delay, so the real tail is still ahead of a train
	/// that has come inside the margin.
	bool leaderTailAhead(double authorityPosition, double head) const;

	/// False when the train named leader cannot be followed: it is not in the network, stands at a service stop or has reached its
	/// last stop, after which its run ends.
	bool canFollowLeader(const std::string& leader) const;

	/// The safety margin (InitialParameters::safetyMargin) that this train at speed (m/s) keeps behind the tail of the train that
	/// reported tail, a "TrainEnd" "Tale" authority, beyond the minimum margin (InitialParameters::endOfAuthorityMarginM) that the
	/// authority already lies behind that tail: 0 for the fixed kind. The braking part (SafetyMarginRule::brakingMarginM) compares
	/// the braking distances at speed, but at no more than the leader's speed, which tail carries; the time gap or the delay
	/// (SafetyMarginRule::speedMarginM) is run at runningSpeed (m/s). Both braking distances use max_train_decelaration, the
	/// deceleration of the braking curves.
	double extraSafetyMargin(const MovementAuthority& tail, double speed, double runningSpeed) const;

	/// This train as the dynamic kind of safety margin counts it at the end of step, with the deceleration (m/s2) that applies to
	/// its part in the pair. The error of its position grows from the start of the section that holds its head on its route.
	SafetyMarginTrain safetyMarginState(int step, double deceleration) const;

	/// The parts of the dynamic margin that applied between this train at the end of step and leader, the train ahead. leader
	/// counts as this train knew it when it took that step: with its state one step earlier, or the communication delay earlier at
	/// level 4. level is the level of the section of the route of this train on which the tail of leader was reported for that step,
	/// and a pair that may not couple (InitialParameters::virtualCouplingServices) counts as at level 3. This train counts with its
	/// speed at the end of step, or with minimumSpeed (m/s) when that is higher. For the other kinds only the minimum margin.
	SafetyMarginParts safetyMarginParts(const Train& leader, int step, int level, double minimumSpeed = 0.0) const;

	/// The steps in which this train had a train ahead at level 3 or 4 (simulation/TrainSeparation.h), without their separations.
	/// Empty for a train that never had one. The window releases them once it has captured the run.
	std::vector<SeparationSample> separationSamples;
	/// The tail authority of the train ahead in this step, in run.etcsMa, which closestEndOfAuthority finds; null without one.
	const MovementAuthority* tailAhead = nullptr;
	/// The level of the section that tailAhead was found on.
	int tailAheadLevel = 0;
	/// The route position (m) of tailAhead as reported.
	double tailAheadEnd = 0.0;
	/// Adds a sample for the train of tailAhead to separationSamples and clears tailAhead. Called at the end of step, whose speed
	/// and position give the margin: safetyMarginParts with the dynamic kind, and with the others the minimum, the braking part of
	/// extraSafetyMargin and the time gap or the delay (SafetyMarginRule::speedMarginM), which a coupled train counts at no less
	/// than the speed of its leader.
	void recordTrainAhead(int step);
	/// recordTrainAhead for a step in which a breakdown holds this train at a stand. Such a step does not look for the end of
	/// authority, so this does, for tailAhead alone: Last_Received_MA and Predicted_MA_To_CoupleAt stay as they were. A train that
	/// has not entered yet records nothing.
	void recordTrainAheadWhileHeld(int step);

	/// The route position (m) from which the coupling window of the dynamic kind of safety margin counts: where the head of this
	/// train would be at the last reported step with that margin behind leader, whose tail authority lies at reported (m,
	/// unsnappedTail) on a level 4 section, at no less than the speed of leader. A train settles between the margin with the errors of
	/// the positions of now and the one with their size at the next signals, in following mode with the largest so far
	/// (coupledPositionErrorM); of these places it is the nearest to the head.
	double dynamicMarginEnd(const Train& leader, double reported) const;

	/// The errors (m) of the positions of this train and of leader at the end of step, each as large as it gets before the next signal.
	double positionErrorsAtNextSignals(const Train& leader, int step) const;

	/// The "TrainEnd" "Tale" authority of this step of the train ahead (the leader in following mode, else the train to couple at),
	/// on a level 4 section from the one at head (m) to lastSectionAhead at speed (m/s), that lies ahead of head by leaderTailAhead;
	/// nullptr when there is none. leaderHead receives its route position (m) where the tail lies (unsnappedTail), less
	/// extraSafetyMargin at the speed of the train ahead, or dynamicMarginEnd with the dynamic margin, from which coupling and
	/// decoupling are measured.
	const MovementAuthority* currentFollowingAuthority(double head, double speed, double& leaderHead);

	/// The movement authority that keeps the train, with its head at head (m) on its route, where it stands: the one that it stopped at,
	/// or the one that it brakes for once its end lies less than 4 m past margin (m) ahead. nullptr when there is none.
	const MovementAuthority* authorityWaitedAt(double head, double margin) const;

	/// When IsTrainStoppedForEoA is set, keeps it only while the train stands (speed 0) on section, the section of the authority it
	/// stopped at, with its head (m) less than 4 m before it, and that authority still applies to this train and is still in
	/// run.etcsMa; otherwise clears it and BrakingForEoA. Does nothing when IsTrainStoppedForEoA is false. Called before a new
	/// target is chosen, so that an old hold cannot clear the new one.
	void checkIfMovementAuthorityStillValid(double speed, double head, const Section& section);

	/// A leader that dwells at a service stop or has left the network ends following mode, as does one that reports
	/// none on a section of this train's route, because the routes have split and its tail has passed the split. Its last
	/// authority would keep this train in following mode, with the leader's last speed and acceleration as its target.
	/// Following mode also ends when the head of this train is on a section of another level than 4: the train then keeps the
	/// separation of that level, which the speed of the leader would override. It ends too when the leader runs on into a
	/// fixed-block section ahead that this train has to brake for now (fixedBlockBorder), where this train stops at the signal.
	void leaveFollowingModeWhenLeaderIsGone(int time_seconds);

	/// Braking distance (m) from V1 to V2 (m/s) by the closed formula, on the mean gradient and curvature of the arcs of BS that end in
	/// (X1, X2] (m). When no arc ends there, it takes those of the arc that holds X1, or a flat and straight track when no arc holds it.
	double BrakingDistanceFastComputation(double V1, double V2, double X1, double X2, Section* BS, int N_BS);

	/// Time (s) to accelerate from V1 to V2 (m/s, V2 above V1) on the mean gradient and curvature of the arcs of BS that end in
	/// (X1, X2] (m), summed over 200 speed steps. When no arc ends there, it takes those of the arc that holds X1, or a flat and
	/// straight track when no arc holds it. When the train cannot accelerate there it is taken on a flat gradient, and when it
	/// cannot accelerate on that either the result is -99999.
	double AccelerationTimeFollowingMode(double V1, double V2, double X1, double X2, Section* BS, int N_BS);

	/// Finds the arc of the route under a head position in metres, continuing from the previous lookup.
	///
	/// First-match lookup on one list of sections, with the result of a fresh scan. Earlier future starts invalidate forward
	/// progress, so unordered and overlapping routes retain the linear scan's precedence. A copy goes on from the last lookup of
	/// the cursor that it copies, so walks that all start at or beyond one head can each start from a copy of a cursor that found
	/// that head, on the same sections, and skip the arcs before it.
	struct BrakingArcCursor {
		const Arc* arc = nullptr; ///< Arc of the last lookup; null when there is none.
		/// Index of the section of the last lookup.
		int section = 0, arcIndex = 0; ///< Index of the arc within that section.
		double lookupHead = 0;		   ///< Head position in metres of the last lookup.
		/// Lowest start in metres of an arc beyond the head seen by the scan; infinity when there is none.
		double earlierFuture = std::numeric_limits<double>::infinity();

		/// The arc under head, or null. safeUpper, when given, receives the position up to which the result holds.
		const Arc* find(double head, Section* sections, int count, double* safeUpper = nullptr);
	};

	/// The arc under head in metres on the given sections, or null; a fresh BrakingArcCursor lookup.
	const Arc* brakingArc(double head, Section* sections, int count, double* safeUpper = nullptr) const;

	/// Finds the arc of the route under a head position in metres for a walk against the direction of travel, continuing from
	/// the previous lookup, with the result of brakingArc.
	///
	/// The scan of brakingArc returns the first arc that holds the head. While the arcs up to the arc of the last lookup are
	/// ordered (each starts at or after the end of the one before it and does not end before it starts), that is the only arc of
	/// them that holds the head, so the cursor moves back over them. Otherwise, and when none of them holds the head, it scans
	/// from the first section again.
	struct BackwardBrakingArcCursor {
		const Arc* arc = nullptr; ///< Arc of the last lookup; null when there is none.
		int section = 0;		  ///< Index of the section of the last lookup.
		int arcIndex = 0;		  ///< Index of the arc within that section.
		bool ordered = false;	  ///< True when the arcs up to and including arc are ordered.

		/// The arc under head, or null.
		const Arc* find(double head, Section* sections, int count);
	};

	/// Speed (m/s) after one full braking step from speed (m/s) on arc. Every curve step samples force at the actual start and uses
	/// the right endpoint for distance.
	double brakingCurveSpeed(double speed, const Arc& arc) { return brakingCurveSpeed(speed, arc, max_train_decelaration); }
	/// The same with the deceleration (m/s2) of the brakes, such as emergencyDeceleration.
	double brakingCurveSpeed(double speed, const Arc& arc, double deceleration) {
		return std::max(0.0, speed - (deceleration + total_train_resistances(speed, arc.gradient, arc.curvature) / (total_train_mass * massFactor)) * timestep);
	}

	/// The state one full braking step before nextHead (m) and nextSpeed (m/s); head and speed receive it. The resistance is
	/// quadratic in speed, and only the root on the increasing branch of v - dt a(v) counts, so false when there is no unique one.
	/// For nextSpeed == 0, q(v) == 0 selects the stopping threshold, not the entire saturated preimage of max(0, q(v)); smaller terminal
	/// speeds are valid forward states. cursor, when given, finds the arc in place of brakingArc.
	bool inverseBrakingStep(double nextHead, double nextSpeed, Section* sections, int count, double& head, double& speed,
		BackwardBrakingArcCursor* cursor = nullptr);

	/// Runs full braking steps from head (m) and speed (m/s) until the speed is at most targetSpeed; end receives the last head (m).
	/// False when that takes 1999 steps or more or leaves the arcs of the sections. positions and speeds, when given, receive every
	/// state in driving order. from, when given, is a cursor that looked up arcs of the same sections, and the lookups go on from a
	/// copy of it. deceleration (m/s2) is that of the brakes, or 0 for the service deceleration.
	bool predictBraking(double head, double speed, double targetSpeed, Section* sections, int count,
		double& end, std::vector<double>* positions = nullptr, std::vector<double>* speeds = nullptr, const BrakingArcCursor* from = nullptr,
		double deceleration = 0.0);

	/// Runs steps full braking steps from head (m) and speed (m/s), even below a positive target; end and endSpeed receive the last
	/// state. False when the steps leave the arcs of the sections. positions, speeds and from as for predictBraking.
	bool predictBrakingPrefix(double head, double speed, int steps, Section* sections, int count,
		double& end, double& endSpeed, std::vector<double>* positions = nullptr, std::vector<double>* speeds = nullptr,
		const BrakingArcCursor* from = nullptr);

	/// The furthest head (m) that one step from head and speed (m/s) reaches with at most full traction and a speed capped at ceiling
	/// (m/s); upper receives it. False when no arc holds head. from as for predictBraking.
	bool brakingTerminalUpper(double head, double speed, double ceiling, Section* sections, int count, double& upper,
		const BrakingArcCursor* from = nullptr);

	/// The speed (m/s) of one step from head and speed that ends at anchor (m), between full braking and full traction and not above
	/// ceiling; terminal receives it. False when the step cannot end at anchor up to rounding. Rounded addition need not be exactly
	/// inverted by subtraction and division. from as for predictBraking.
	bool constructBrakingTerminal(double head, double speed, double anchor, double ceiling, Section* sections, int count, double& terminal,
		const BrakingArcCursor* from = nullptr);

	/// Plans braking to a positive target speed Vobmin at Xobmin into Sbrak and Vbrak, trying plan lengths around suggested.
	bool planPositiveBraking(double head, double speed, const Arc& arc, Section* sections, int count, int suggested);

	/// The route position (m) where a train at speed V1 (m/s) has to start full braking to reach V2 (m/s) 0.002 m before X0 (m).
	/// X0 when V1 is not above V2, a position before the route when braking has to start there, and -1 when no position is found.
	/// Linear interpolation of inverse X/V samples is not a solution of the nonlinear forward flow.
	/// When that result is -1 or not below cutoff (m), a position not below cutoff can come back instead. Where the gradient
	/// changes the step-wise run is not monotonic in its start. Where the exact search finds no point there, the result is the last
	/// position found from which full braking meets V2 no further than 0.002 m before X0, also for a target at the end of the
	/// route, at most one step of the curve early. A result not below cutoff is one from which full braking meets V2 in time.
	/// Within a step the result can come from stepCache. Virtual so that a test can make the lookup fail.
	virtual double BrakDist_Block(double V1, double V2, double X0, Section* BS, int Blocks,
		double cutoff = std::numeric_limits<double>::infinity());

	/// BrakDist_Block without stepCache.
	double uncachedBrakDistBlock(double V1, double V2, double X0, Section* BS, int Blocks, double cutoff);
	/// For V2 > 0 (m/s), the braking point of uncachedBrakDistBlock between head and nextHead (m), the positions of step and of
	/// step - 1 of the curve back from anchor (m): the first position from which step - 1 steps of full braking from V1 (m/s) and a
	/// last step at no more than V2 end at anchor. -1 when there is none in that interval, as where the gradient changes there.
	double refinedPositiveBrakingStart(double V1, double V2, double anchor, double head, double nextHead, int step, Section* BS, int Blocks,
		const BrakingArcCursor& fromHead);

	/// The results that the train reuses within the steps of a run.
	mutable TrainStepCache stepCache;

	/// True when the train at head (m) and speed (m/s) must request the single-track zone starting at entry (m) now, because its next
	/// movement could pass the last point where it can still brake for the entry.
	bool needsSingleTrackReservation(double head, double speed, double entry, Section* sections, int count);

	/// True while the train stands at a service stop that it will not leave in step step + 1, because its dwell or its planned
	/// departure there has not passed or it holds a connection there (connectionHold). Signals and authorities that may hold it
	/// longer are not looked at.
	bool dwellsAtServiceStop(int step) const;

	/// The earliest time in seconds of the run at which the train may leave stop s: its planned departure, or at its first stop
	/// (runStartStop) departureNotBefore when that is later.
	double earliestDepartureAt(int s) const;

	/// The position along the route, in metres, of the stop runEndStop where the train ends its run; infinity while it runs its
	/// whole route. The train does not run past it.
	double runEndRouteMetres() const;

	/// True when the train at head (m) and speed (m/s) could pass in its next step the last point where it can still stop at entry
	/// (m). With approachTargets it must also still meet the lower speed or the stop that fixed-block levels 0 and 5 ask at the
	/// sections before entry, as needsSingleTrackReservation does.
	bool mayPassStopPoint(double head, double speed, double entry, Section* sections, int count, bool approachTargets = false);

	/// The index in Sbrak and Vbrak of the next state of the stored braking plan, when the train is exactly at a state of it in
	/// step previousInstant, the step before, which kept the same target (previousXob and previousVob equal to target m and
	/// targetSpeed m/s), and that next step is feasible on arc; -1 otherwise.
	int cachedBrakingSuccessor(int previousInstant, const Arc& arc, double target, double targetSpeed);

	/// The index of the last of the Blocks sections of BS on which this train, with its head at head (m) on BS[section] and at speed
	/// (m/s), looks for braking targets and ends of authority: eight sections further, and further still until the sections hold a
	/// step at speed, the full braking after it and the safety margin behind a standing train. braking receives the least
	/// deceleration (m/s2) that full braking gives the train on these sections (leastBraking).
	int lastSectionAhead(double head, double speed, Section* BS, int Blocks, int section, double* braking = nullptr);

	/// The route position (m) where the train at S (m) and V (m/s) has to start braking for the most restrictive target ahead, or a very
	/// large value when there is none. Sets Xobmin, Vobmin, ownStop, ownStopIsAuthority, lowerLimits and leastBraking; continueCached is
	/// true when the stored braking plan goes on.
	/// PreviousInstant is the step before, whose target previousXob and previousVob hold.
	double europeanVitalComputerWithListsImproved(double S, double V, int PreviousInstant, Section* BS, int Blocks, bool& continueCached);

	/// The start (route metres) of the first section of a fixed-block level on BS after section endSection, where the train
	/// leader has an end of authority, when the route of leader runs into that section and this train, at S (m) and V (m/s), has
	/// to brake now to stop there; NaN otherwise. The leader will occupy the block beyond that signal, so a train at level 4
	/// stops at it instead of following the leader into the block.
	double fixedBlockBorder(const std::string& leader, int endSection, Section* BS, int Blocks, double S, double V);

	/// The lowest route position (m) on the Blocks sections of BS of the front authority reported by the train that reports the tail
	/// authority tail; NaN when there is none on them. That front lies the safety margin ahead of the head of the train.
	double reportedFrontOnRoute(const MovementAuthority& tail, const Section* BS, int Blocks) const;

	/// The route position (m) of the tail authority tail of a train ahead, reported at reported (m, a route position of this train),
	/// at the safety margin behind the tail of that train. A tail within the margin of the start of its section is reported at that
	/// start (ReportPositionToRBC), up to the margin ahead. For a tail reported there on the route of the train ahead, also when it
	/// is a copy on a diverging switch section that this train runs over (by TrainInfo.CurrentSectionID), the position is the front
	/// authority of that train on its route (reportedFrontOnRoute) less twice the margin and its length, kept from the margin
	/// behind the start up to the start, moved onto the route of this train by the offset of that section. A front held back at a
	/// single-track zone lies closer to the head, so the position then lies no further on than it should. A train reports no front
	/// beyond the end of its route or on a fixed-block section; it then lies the margin ahead of its head at the last reported step
	/// (SimulationRun::etcsMaStep). For every other tail the position is reported.
	double unsnappedTail(const MovementAuthority& tail, double reported) const;

	/// The front authority (m) on its own route, as in unsnappedTail, of leader, which reports the tail authority tail at reported (m,
	/// a route position of this train), as a route position of this train by the offset of the section of tail between the two
	/// routes (for a copy on a switch section the block it was reported for), also where the front lies on track that this train
	/// does not run over; NaN when that section is not on the route of leader.
	double leaderFrontOnRoute(const MovementAuthority& tail, double reported, const Train& leader) const;

	/// How far (m) leader, which reports the tail authority tail at raw (m, a route position of this train) and runs at speed (m/s),
	/// runs when it brakes in full from its head on its own route, where it may leave the route of this train; NaN when that run
	/// leaves its route or the section of tail is not on it. The head lies the safety margin and the length of leader ahead of
	/// reported (m, the position of the tail authority on the route of this train, unsnappedTail), moved onto the route of leader
	/// by the offset of the section of tail between the two routes. A leader that does not brake (the acceleration of tail is not
	/// below 0) may also brake one step later at speed, and the run ends where the shorter of the two stops.
	double leaderBrakingRun(const MovementAuthority& tail, double raw, double reported, Train& leader, double speed) const;

	/// An end of authority as a braking target: where the train has to meet which speed.
	struct AuthorityTarget {
		double position = 0; ///< Route position (m) of the target.
		double speed = -1;	 ///< Speed (m/s) to meet at position; -1 when the authority sets no target.
		/// True when position lies distance (m) ahead of the authority: at the point where the leader would stop if it braked from
		/// its speed.
		bool moved = false;
		double distance = 0;	///< The distance (m) by which a moved position lies ahead of the authority.
		bool canCouple = false; ///< True when the train can start to couple virtually to the train ahead.
		/// True when the train is inside the safety margin of the train ahead, which lies at position, and has to brake now.
		bool insideMargin = false;
		/// The route position (m) of the end of the safety margin at the speed of the train ahead, where a train couples; NaN with the
		/// fixed margin, where it couples at the authority.
		double couplingPosition = std::numeric_limits<double>::quiet_NaN();
		/// True when this level 4 same-direction tail target includes a margin that grows with speed.
		bool growingMargin = false;
		/// Extra safety margin (m) already subtracted from position when growingMargin is true.
		double extraMarginApplied = 0.0;
		/// Lower bound (m/s) on the speed passed to SafetyMarginRule::speedMarginM when growingMargin is true.
		double speedMarginFloor = 0.0;
		/// Leader speed (m/s) for a relative-braking stop projection; 0 for an unprojected tail.
		double brakingMarginFloor = 0.0;
		/// The train ahead with the dynamic margin, whose parts for the two delays growingMargin then stands for.
		KnownLeader leader;
	};

	/// The target that authority, on section BS[section] of the Blocks sections of the route, sets for the train at S (m) and V
	/// (m/s). The tail of a train ahead in the same direction is taken where it lies (unsnappedTail). The speed is 0 for a signal
	/// failure and on ETCS Level 3. With virtual coupling it is 0 for an occupied diverging
	/// switch the train does not share and for a train ahead that runs the other way or does not go on to the next section of this
	/// route, and otherwise the speed of the train ahead. A train that is faster than the train ahead, or whose train ahead brakes,
	/// stops instead at the point where the train ahead would stop from its speed. The tail of a train ahead in the same direction lies
	/// extraSafetyMargin further back at speed, the speed of the train at the start of the step (m/s), or at the speed of the leader
	/// for a coupled train. When that point is not ahead of S but the tail authority is, the target is the authority (less the
	/// braking part of the margin at level 4 when that is ahead of S), insideMargin,
	/// except for a coupled train at level 4 behind a leader that does not brake, whose target lies only the braking part of the
	/// margin back while that is ahead of S. When the tail authority is not ahead of S either, the train ahead is still ahead (leaderTailAhead)
	/// and its front authority on its own route (leaderFrontOnRoute) less the margin and its length lies ahead of S, the target is that tail,
	/// insideMargin, except for a coupled train at level 4 behind a leader that runs and does not brake. With a margin that grows with speed
	/// (time gap or relative braking) a train slower than its leader keeps the point where the leader would stop as its target while
	/// the leader runs; with the relative braking margin that point lies the leader's own braking distance beyond the end with the
	/// minimum margin, less the delay. With the other margins a leader that brakes harder than this train stops where its own
	/// braking curve from its speed ends, or where its full braking from its head ends, when that comes before the end of the curve
	/// of this train; this train keeps its braking distance to that point at every speed. With every margin and brake the point where
	/// the train ahead would stop lies no further than where the run of its full braking from its head over the
	/// track ahead ends, on its own route (leaderBrakingRun), less the minimum margin and the time gap or the delay, where that is more than 2 mm earlier (the distance
	/// by which a braking curve ends short of its target), as on an uphill stretch after a downhill one. A leader that runs on into a
	/// fixed-block section that this train has to brake for now (fixedBlockBorder) makes the start of that section a stop target,
	/// and the train may not couple to it. An end of a train in the same direction that is not its tail ahead of S sets no target.
	/// Two trains whose services may not couple (InitialParameters::virtualCouplingServices) count as on ETCS Level 3.
	/// With the dynamic margin the target for a tail in the same direction ahead of S is, at both levels, the first place where the
	/// head plus the error of its position reaches the tail less the error of the position of the train ahead and the parts for the
	/// two delays at speed, or, with insideMargin, just ahead of S when no room is left at speed 0. The train counts with what it
	/// knows of the train ahead (KnownLeader). At level 4 that train first runs on over the track ahead of it with its emergency
	/// deceleration, but no further than this train would run from the same speed (countedLeaderBrakingM). The error of each train
	/// is the largest on the way to its stop. Where the routes split ahead of a train that is not coupled, the train ahead does not
	/// run on.
	AuthorityTarget authorityTarget(const MovementAuthority& authority, Section* BS, int Blocks, int section, double S, double V, double speed);

	/// The highest speed (m/s), between speed and candidateSpeed, that keeps head (m) outside the safety margin, which grows with
	/// speed, of every level 4 same-direction tail authority on BS (Blocks sections) whose margin does not already cover head at
	/// speed. Returns candidateSpeed with the fixed margin or when no such authority restricts the step. The dynamic margin counts at
	/// level 3 as well and can give a speed below speed: at level 4 that margin holds at the end of the step, at level 3 it only
	/// keeps the train from speeding up beyond that, and at both levels a train behind a running one keeps room for the errors of
	/// the positions at the next signals, for which it slows down no further than to coasting (m/s) or to the speed of that train.
	double marginSafeSpeedLimit(double head, double speed, double candidateSpeed, Section* BS, int Blocks, double coasting = 0.0);

	/// Finds, on the sections BS[first] to BS[last] of the Blocks sections of the route, the end of authority where the train at S
	/// (m) and V (m/s), with speed (m/s) at the start of the step, has to start braking the earliest. closest receives it as a
	/// signalled braking target and closestSpeed its speed (m/s); both keep their values when there is none. insideMargin tells whether
	/// that target is AuthorityTarget::insideMargin. Sets Last_Received_MA and, for a target where the train can couple while its head,
	/// on BS[first], is at level 4, Predicted_MA_To_CoupleAt. In any case it sets tailAhead: the nearest tail ahead that is an end of
	/// authority on a section of level 3 or 4, whether or not it is the target. In following mode that is the tail of the leader, unless
	/// another train has come between the two. It also sets fixedAuthorityEnd.
	void closestEndOfAuthority(double S, double V, double speed, Section* BS, int Blocks, int first, int last, Node& closest, double& closestSpeed,
		bool& insideMargin);

	/// Stores in Sbrak, Vbrak and BrakStep the full braking curve from V1 down to V2 (m/s) that ends 0.002 m before X0 (m), built
	/// backwards with inverseBrakingStep. False, with BrakStep -1, when V1 is not above V2 or no curve is found in 2000 steps.
	bool DrawBrakingCurve(double V1, double V2, double X0, Section* BS, int Blocks);

	/// Plans braking from head (m) and speed (m/s) to Vobmin 0.002 m before Xobmin (m): a first speed within the actual force range,
	/// then full braking steps. On success Sbrak, Vbrak and BrakStep hold the plan. With the dynamic margin a plan that ends short of
	/// that place does when none ends there.
	bool planBraking(double head, double speed, const Arc& arc, Section* sections, int count);

	/// Change in extra safety margin (m) from targetExtraMarginApplied to that at firstSpeed (m/s), keeping the coupled speed floor
	/// and the fixed braking part of a relative-braking stop projection. With the dynamic margin it is the change of the parts for the
	/// two delays. Returns 0 for targets without a margin that grows with speed.
	double planMarginShift(double firstSpeed) const;

	/// True when the train stops for the end of a train ahead in this step (stopsForTrainAhead) and its full braking from head (m)
	/// and speed (m/s) ends beyond the end of its braking curve, 2 mm before Xobmin. Each braking step takes the gradient where it
	/// starts, so where the gradient changes, full braking from a state before the braking point can end further on than from the
	/// braking point. The train then brakes now instead of taking the step to that state.
	bool overrunsTrainAhead(double head, double speed);

	/// True when full braking from head (m) and speed (m/s) takes this train past stopAt (m), a stop among the targets of this step.
	bool overrunsStop(double stopAt, double head, double speed);

	/// True when full braking from head (m) and speed (m/s) takes this train past ownStop, so that a step to that state would give up
	/// the stop. False when there is none.
	bool overrunsOwnStop(double head, double speed) { return ownStop > 0 && overrunsStop(ownStop, head, speed); }

	/// True when full braking from head (m) and speed (m/s) leaves this train above limit.speed in the first step in which it is at or
	/// past limit.position.
	bool passesTooFast(const LowerLimit& limit, double head, double speed);

	/// True when a step to head (m) and speed (m/s) gives up one of the lowerLimits: full braking holds that limit from the state
	/// before step time_seconds, but not from the state after it.
	bool givesUpLimit(int time_seconds, double head, double speed);

	/// One braking step at time_seconds on arc As: follows the stored plan, makes a new one, or brakes with full force. The target
	/// is new when Xobmin and Vobmin differ from previousXob and previousVob, the target of step time_seconds - 1. A plan whose first
	/// step overruns ownStop gives way to one for that stop, one whose first step speeds the train up above V_lim (m/s), its speed limit,
	/// is cut to that limit, and one whose first step gives up a lower limit gives way to full braking. A train that brakes with full
	/// force for the end of a train ahead (stopsForTrainAhead) advances as on its braking curve, so that it stops no further on than
	/// that curve from the same state.
	void brakingStep(int time_seconds, const Arc& As, Section* BS, int Blocks, double V_lim = std::numeric_limits<double>::infinity());

	/// One step of braking with the full braking force, for a train that has no braking curve to follow.
	/// The deceleration is the one of the braking curve: the full braking force plus the resistances at the speed of the train and the gradient and
	/// curvature of the arc As, divided by the mass with its mass factor. On a descent steeper than the braking force
	/// holds it is negative and the train gains speed.
	/// The new speed is not below zero and the train advances by the mean of the old and the new speed. It advances by the new speed,
	/// as on its braking curve, when onCurve is true or when the mean speed would make it overrun ownStop or give up a lower limit.
	void fullBrakingStep(int time_seconds, const Arc& As, bool onCurve = false);

	/// Writes Traj_Train_<trainDescription>.txt to the TEMP folder of the output: for every valid step the time (s), speed (m/s), head
	/// and tail position (m), power (kW), braking point (m), energy (kWh) and section. A reversed route writes original coordinates.
	/// The train must keep BX: setTrainVectorSizesFromInput sized it for detailed trajectories.
	/// A character of trainDescription that a file name cannot hold becomes '_' in the name (runOutputFileName). Throws
	/// std::runtime_error when the file cannot be written (simulation/RunOutputFile.h).
	void PrintTrajectory();

	/// Does nothing.
	virtual ~Train() {}

	/// Adds incidentId to directIncidentIds, and records time in seconds and location in metres when it is the first.
	void recordDirectIncidentId(const std::string& incidentId, double timeSeconds,
		double locationMeters);

	/// recordDirectIncidentId with the ID of the incident, or its target when it has none.
	void recordDirectIncident(const SimulationIncident& incident, double timeSeconds,
		double locationMeters);

	/// Records the incident behind a signal failure authority.
	void recordDirectSignalFailure(const MovementAuthority& authority, double timeSeconds);

	/// The lower of candidate (m/s) and the reduced speed of an active breakdown of this train in step timestepIndex. A cap that applies
	/// is recorded as a direct incident.
	double effectiveIncidentSpeedLimit(double candidate, int timestepIndex);
	/// The lower of candidate (m/s) and the speed of every speed restriction of the route of this train that applies in step
	/// timestepIndex to a section that the train covers from its head at head (metres) back to its tail. A restriction that
	/// lowers the speed is recorded as a direct incident.
	double speedRestrictionLimit(double candidate, int timestepIndex, double head);

	/// Computes step time_seconds of the train from step time_seconds - 1; stepBranch labels the branch taken. It first moves the target that the call before kept (currentXob and currentVob) to
	/// previousXob and previousVob, so each call is for the step after that of the call before.
	void trajectoryComputationIncludingMovingBlock(int time_seconds);

	/// Finds where the head of the train was at the end of step time_seconds - 1: Bs and its index BsIndex on the route, and As and
	/// its index AsIndex in Bs, which keep their values when nothing is found. Sets instant_block_section_occupied[time_seconds] to
	/// BsIndex when it finds Bs.
	void locateHead(int time_seconds, Arc& As, int& BsIndex, int& AsIndex);

	/// The speed (m/s) and head (m) after step time_seconds of a train that accelerates on arc As with the surplus of its traction
	/// over the resistances, its speed capped at V_lim (m/s); candidateSpeed and candidateHead receive them.
	void accelerationCandidate(int time_seconds, const Arc& As, double V_lim, double& candidateSpeed, double& candidateHead);

	/// Releases the sections under the train (releaseSectionLeft), whose head is at head (m), as it leaves the network.
	void releaseSectionsUnder(double head);
	/// Takes the train off its route in step time_seconds, once its head was at the end of the route in the step before: sets
	/// End_Time and OutOfSimulation, writes -9999 as its position and power, and releases the sections under it.
	void leaveRouteAtEnd(int time_seconds);
	/// Takes the train off the network in step time_seconds at runEndStop, where it has stood for its dwell time and up to
	/// runEndStandUntil: sets End_Time and OutOfSimulation, writes -9999 as its position and power, releases the sections under it,
	/// and ends a virtual coupling to the train ahead.
	void leaveNetworkAtStop(int time_seconds);

	/// The virtual coupling of step time_seconds, once the speed and position of the step are set. The train couples to liveLeader,
	/// the leader that currentFollowingAuthority found, when it is within the coupling distance of the run
	/// (InitialParameters::virtualCouplingDistanceM) of the predicted coupling point and its speed differs from that of the leader
	/// by less than the speed tolerance (InitialParameters::virtualCouplingSpeedToleranceMs); and in following mode the step is
	/// counted, and an unintentional decoupling starts (IsInUnintentionalDecoupling) when the leader at leaderHead (m) is more than
	/// the coupling distance ahead of head (m). Returns true when the train was in following mode
	/// with no unintentional decoupling under way, the case in which the step may follow the leader; that holds for the step in
	/// which the unintentional decoupling starts too.
	bool updateVirtualCoupling(int time_seconds, const MovementAuthority* liveLeader, double leaderHead, double head);

	/// Step time_seconds of a train that stood still in the step before, with its head at head (m) on arc As. It stays at, or
	/// leaves, a stop (serviceStopStep), a node with a train order, a signal or an end of authority, and it stays on an arc whose
	/// speed limit V_lim is 0. mustBrake is the braking decision of the step, and stopAtEndOfAs is true when As ends at a stop of
	/// this train (isStopArc); a platform where it does not call is an ordinary node. BsIndex is the index of Bs on the route when
	/// known, or -1 to search the route by Bs.ID.
	void standingTrainStep(int time_seconds, const Arc& As, double head, bool mustBrake, bool stopAtEndOfAs, double V_lim, int BsIndex = -1);

	/// Step time_seconds of a train that stands at the stop at the end of arc As with its head at head (m). It records the arrival
	/// and counts the dwell, and it leaves once the dwell time and the planned departure have passed and no restrictive aspect or
	/// red signal holds it there. It stands kStopHoldbackM before the node, also when authorityHold, an end of authority, holds it
	/// there; only one short of that place keeps it at head. BsIndex is the index of Bs on the route when known, or -1 to search the
	/// route by Bs.ID.
	void serviceStopStep(int time_seconds, const Arc& As, double head, bool authorityHold, int BsIndex = -1);

	/// Finds the steps in which the head reaches and leaves the route position LocationPosition (m) and writes them to PassingPoint as
	/// Time and Time2 (s), with Position in the coordinates of the original direction. Nothing is written when the train never gets
	/// there, and Time2 is left when it does not leave.
	void computeArrivalAndDepartureAtLocation(double LocationPosition, TrainEvent& PassingPoint);
	/// A route position (m) in the coordinates of the original direction.
	double absoluteMetres(double routeMetres) const;

	/// Fills TimetablePoints, when it is empty, with the arrival and departure at every arc end node of the route that has a station
	/// name (stations and junctions), in route order. The first node of the route is not included.
	void ComputeTimetablingPoints();

	/// Adds the sections that the train covers from tail to head in step i to run.blocksOccupied, with its double switches and
	/// diverging switches, and releases the sections that its tail left in this step. BS holds the Blocks sections of its route.
	void Det_Section_Occupied_By_Train(int i, Section* BS, int Blocks);

	/// Adds the ends of authority of the train in step i on the level 3 and 4 sections of its route to run.etcsMa: the tail less
	/// ETCS3SafetyMargin (m) as "Tale", the head plus the margin as "Front", and the locks of the switches it covers. A train that moves
	/// covers those up to its front end, one that stands those under it, with locksAhead also those up to claimedFront.
	void ReportPositionToRBC(int i, Section* BS, int N_BS, double ETCS3SafetyMargin, bool locksAhead = false);

	/// The front end (m on its route) that the train reports with its head at head: the head plus margin, but not past an end of
	/// authority of a single-track zone ahead (Apply_Single_Track_Authorities_Mixed_Signalling), where it stops. A train held in
	/// front of a zone so does not claim, or lock the switches of, the zone or the way out that a train of the other direction
	/// takes to leave it. BS holds the N_BS sections of its route.
	double reportedFront(double head, double margin, const Section* BS, int N_BS) const;

	/// The place (m on its route) up to which the train, which stands with its head at head, locks the switches ahead of it: front, the
	/// front end that it reports, but not past an end of authority of another train there that is in its way, nor past the rear end of
	/// one that stands nearer than the margin, nor onto the track that it shares with a train of the other direction unless it goes
	/// before that train (goesBefore). It would otherwise hold a switch that the other train needs to make way, and both would wait for
	/// good. BS holds the N_BS sections of its route.
	double claimedFront(double head, double front, Section* BS, int N_BS);

	/// Appends the blocking time of route section IndexCurrentBS at a fixed-block level; method picks the approach rule. Times are
	/// simulation steps (s) found by searching from step EntryTime + 1; setup, release and sight and reaction times are seconds.
	/// AbsoluteRTSupplement (s) or PercentageRTSupplement (%) is the running time supplement.
	void ComputeBlockingTimeForSingleLocation(int IndexCurrentBS, BlockingTimeMethod method, int EntryTime, double SetupTime, double ReleaseTime, double SightReacTime, double AbsoluteRTSupplement, double PercentageRTSupplement);

	/// For a train that left the network at a stop: ends the blocking time of a section that it occupied or approached when it
	/// left, so that the section is held until then. A section that it never approached stays as it is. margin is added to the
	/// clearing time, as the run time margin of the calling method requires.
	void closeBlockingTimeAtStopEnd(BlockingTimes& block, double margin) const;

	/// True when the train starts at its first stop and position (m) lies under it there, between its tail and its head.
	bool standsOverAtEntry(double position) const;

	/// Function to Compute the Blocking Times in ETCS level 3 (EntryTime is the time the train actually enters the network in the simulation)
	void ComputeBlockTime_ETCSLevel_3_ForSection(int IndexCurrentBS, int EntryTime, double SetupTime, double ReleaseTime, double SightReacTime, double SafetyMargin, double AbsoluteRTSupplement, double PercentRTSupplement);

	/// Appends a level 4 (virtual coupling) blocking time for each infrastructure element of section IndexCurrentBS, with trains at the
	/// minimum safety distance SafetyMargin (m) except at diverging or converging junctions; the other arguments are those of
	/// ComputeBlockingTimeForSingleLocation. A follower whose speed differs from that of the train ahead by no more than
	/// InitialParameters::virtualCouplingSpeedToleranceMs counts as running at its speed.
	void ComputeBlockTime_ETCSLevel4_ForSection_MaxCapacity_Improved(int IndexCurrentBS, int EntryTime, double SetupTime, double ReleaseTime, double SightReacTime, double SafetyMargin, double AbsoluteRTSupplement, double PercentRTSupplement);

	/// Gives the two edges of each diverging switch at level 3 or 4 one blocking time, from the start of occupation of the first edge to
	/// the end of the second, so that the switch counts as one block section.
	void ConnectBlockTimesOfSwitchesForTrainCentricSignalling();

	/// Computes the blocking times of the route section by section with the rule of the section's level: per section at levels 0
	/// (BlockingTimeMethod::Conventional) and 2 (BlockingTimeMethod::Etcs2), per infrastructure element at levels 3 and 4. Sections at level 1, level 5 or no level get
	/// none. The search starts at Det_Run_Start_Time; the arguments are those of ComputeBlockingTimeForSingleLocation, SafetyMargin in m.
	void ComputeBlockingTimesInMixedSignallingAreas(double SetupTime, double ReleaseTime, double SightReacTime, double SafetyMargin, double AbsRTSupp, double PercRTSupp);

	/// Sets RunStartTime to the step before the first nonzero speed and returns it in seconds. When the train does not move before
	/// End_Time, RunStartTime keeps its value.
	double Det_Run_Start_Time();

	/// The timetable point of a stop of this train, or nullptr if there is none: the one at the place where the train stands
	/// (stopRouteMetres). Calls at one place, and those of a stop without a place, have their points in the order of the stops.
	const TrainEvent* timetablePointOfStop(int stopIndex) const;

	/// Sets the station arrivals from the arrivals at the timetable points.
	/// That is the arrival the timetable results report, so the delay statistics use the same event. A stop
	/// whose timetable point has no arrival (the train did not get there) has no arrival. The positions
	/// recorded during the run only serve a stop that has no timetable point at all.
	void Determine_Actual_Station_Arrivals();

	/// Sets StationDelay, the arrival less the planned arrival, and StationConsecDelay, that delay less the entrance delay and the dwell
	/// disturbances of the earlier stops, for every stop with an arrival and a planned arrival (s); negative values become 0. Also sums
	/// TotalInputDelays.
	void computeArrivalDelaysAtStations();

	/// Like computeArrivalDelaysAtStations, but an early arrival keeps its negative delay, and TotalInputDelays is not changed.
	void Compute_Pos_And_Neg_Arrival_Delays_At_Stations();

	/// The index of the call at the station called name that the train halts at now, or -1 when no stop has that name. A halt belongs to
	/// one call: the stop that the train stands at, or else the first stop of that name after the latest stop it has stood at. When
	/// the train has stood at every stop of that name, the last one. Stops before runStartStop do not count.
	int serviceStopOf(const std::string& name) const;
	/// Records time_seconds * timestep as the arrival (s) at the call of CurrentServiceStop (serviceStopOf) when it has none yet.
	void recordCurrentServiceStopArrival(int time_seconds);
	/// Records time_seconds * timestep as the departure (s) from the call of CurrentServiceStop (serviceStopOf) when the train has
	/// stood there and not yet left.
	void recordCurrentServiceStopDeparture(int time_seconds);

	/// True when stop stationIndex lies on the route, on one of allowedBlockIds when that list is not empty.
	bool stationIsOnRoute(int stationIndex, const std::vector<std::string>& allowedBlockIds = {}) const;

	/// The route position (m) of stop stationIndex from its geographic position, or -1 when the stop is not on the route. When no
	/// section holds that position, the geographic position in metres. Within a step the result can come from stepCache, except
	/// for a stop at X 0, whose position comes from its arrival name.
	double stationRoutePositionMeters(int stationIndex) const;

	/// stationRoutePositionMeters without stepCache.
	double uncachedStationRoutePositionMeters(int stationIndex) const;

	/// Records time_seconds * timestep as the arrival (s) at each stop without an arrival whose route position lies within 5 m of the
	/// head's movement in this step.
	void recordStationPassagesAtTime(int time_seconds);

	/// Name of stop stationIndex for the arrival statistics; "None" for an index outside the stops.
	std::string stationNameForArrivalStats(int stationIndex) const;

	/// In step t, logs the arrival of the train at its last stop and its departure from its first stop. A first or last stop with X 0
	/// takes its X from run.infra.stations.
	void checkTrainArrDep(int t);

	/// Appends a row to FolderName/TrainServicePathDiagram.txt: the train, -1 (the column of a line ID that nothing sets),
	/// direction, corridor and its head position (m, original coordinates) in every step, empty where it does not run.
	/// nextServiceRouteID is a route index or -1. Throws std::runtime_error when the file cannot be written
	/// (simulation/RunOutputFile.h).
	void printTrainServicePathDiagram(const std::string& FolderName, int nextServiceRouteID);

	/// The geographic position (km) in step t of the head, or of the point wagon * train_length / (number_of_wagons + 1) behind it;
	/// -1 when it is on no section of the route. Works on routes that cross regions.
	double trainXPosition(int t, int wagon = 0);

	/// instantaneous speed in km/h at GUI time t, mirroring trainXPosition index mapping; 0 outside the samples
	double speedKmhAt(int t) const {
		if (t < 0 || t >= static_cast<int>(instant_train_speed.size()))
			return 0.0;
		return instant_train_speed[t] * 3.6; // m/s to km/h
	}

	/// Route position of the head in step t in km; 0 outside the samples.
	double positionKmAt(int t) const {
		if (t < 0 || t >= static_cast<int>(instant_spatial_position.size()))
			return 0.0;
		return instant_spatial_position[t] / 1000.0;
	}

	/// Number of trajectory samples, one per step.
	int trajectorySize() const {
		return static_cast<int>(instant_train_speed.size());
	}

	/// Sets earliestActiveTrajectoryIndex to index when it is unset and the train has entered.
	void recordEarliestActiveTrajectoryIndex(int index) {
		earliestActiveTrajectoryIndex = recordEarliestTrajectoryIndex(earliestActiveTrajectoryIndex, index, CanEnter);
	}

	/// Sizes every per-step vector to vec_size samples of 0 (kNoBlockSection for instant_block_section_occupied), empties
	/// separationSamples, sets the kept targets and stepBranch to 0 and sets End_Time to the last step.
	/// BX is sized only with detailedTrajectory, for a run that exports detailed trajectories, and is empty otherwise.
	void setTrainVectorSizesFromInput(int vec_size, bool detailedTrajectory);
};

/// Another name for Train, which the tests use.
using Regional = Train;

/// Fills run.blocksOccupied and run.blocksConnected for step i with the sections that every train covers
/// (Det_Section_Occupied_By_Train), then updates the single-track locks. See "What happens in a step" in
/// docs/guides/signalling-levels.md.
void Occupy_Block_Sections_Of_Route(SimulationRun& run, int i);

/// Adds the ends of authority of every train in step i to run.etcsMa (ReportPositionToRBC), with the margin ETCS3SafetyMargin (m). The
/// trains that stand lock the switches ahead of them last, one after the other: of two trains that wait before one switch, the first
/// holds it.
void ReportAllTrainPositionsToRBC(SimulationRun& run, int i, double ETCS3SafetyMargin);

/// Writes MainFolder/BlockingTimes.txt: per train, its description and its first N_BlockTimeComplete blocking times (positions m,
/// times s). Throws std::runtime_error when the file cannot be written (simulation/RunOutputFile.h).
void PrintTrainBlockingTimes(SimulationRun& run, const std::string& MainFolder);

/// Writes MainFolder/TimetablePoints.txt: for each train its description and type, then rows of the location names, the positions
/// (twice), the arrival times and the departure times of its timetable points. Throws std::runtime_error when the file cannot
/// be written (simulation/RunOutputFile.h).
void PrintTimetablePoints(SimulationRun& run, const std::string& MainFolder);

/// Computes the blocking times of every train (Train::ComputeBlockingTimesInMixedSignallingAreas, same arguments) and writes
/// BlockingTimes.txt to OutputFolder.
void ComputeBlockingTimesInMixedSignallingForAllTrains(SimulationRun& run, double SetupTime, double ReleaseTime, double SightReacTime, double SafetyMargin, const std::string& OutputFolder, double AbsRTSupplement, double PercRTSupplement);

/// Lets every running train protect the station area ahead in step i: when the entrance of a station boundary is one or two sections
/// ahead of its head, StationBoundarySection::protectEntrance runs for it. It does not run when the entrance is two sections ahead
/// and the section between is occupied.
void protectStationAreas(SimulationRun& run, int i);

#endif
