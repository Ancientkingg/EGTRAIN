#ifndef Signalling_hpp
#define Signalling_hpp
#ifndef _CRT_SECURE_NO_WARNINGS // The build defines it for the targets with warning flags.
#define _CRT_SECURE_NO_WARNINGS // NOLINT(bugprone-reserved-identifier): the MSVC macro
#endif

#include <cstddef>
#include <tuple>
#include <map>
#include <memory>
#include <vector>

#include "scene/SceneDiagnostic.h"
#include "scene/SceneModel.h"

#include "simulation/Infrastructure.h"

struct SceneModel;
struct SimulationRun;

/// Builds the infrastructure, signalling and routes of a loaded scene into run.infra and the platforms of the run, and empties
/// its final-station statistics. Reads no file. When the diagnostics hold an error, the run keeps the infrastructure, platforms
/// and final-station statistics that it held before.
std::vector<SceneDiagnostic> buildInfrastructureAndSignallingFromScene(SimulationRun& run, const SceneModel& scene);

/// Empties run.infra, the platforms of the run and its final-station statistics.
void resetNativeInfrastructureState(SimulationRun& run);

/// An incident of the selected scenario, as the scene gives it. Times are seconds from the start of the run, compared
/// with the step index.
struct SimulationIncident {
	IncidentType type = IncidentType::SignalFailure; ///< The kind of incident.
	std::string target;								 ///< Signal or section ID of a signal failure; service ID of a breakdown.
	double startSeconds = 0.0;						 ///< Start of the incident.
	double endSeconds = 0.0;						 ///< End of the incident; meaningful when hasEndSeconds is true.
	std::vector<std::string> resolvedSectionIDs;	 ///< Runtime section IDs that a signal failure, track closure or speed restriction affects.
	std::string id;									 ///< ID of the incident.
	bool hasOccurrence = false;						 ///< True when the breakdown applies to one occurrence of the service only.
	int occurrence = 1;								 ///< 1-based occurrence of the service when hasOccurrence is true.
	bool hasReducedSpeed = false;					 ///< True when the breakdown caps the speed instead of holding the train.
	double reducedSpeedKmh = 0.0;					 ///< Speed cap of the breakdown in km/h.
	bool terminateAtDestination = false;			 ///< True when the broken-down train is marked as terminated at the end of its route.
	bool hasEndSeconds = false;						 ///< True when the incident has an end; without one a speed cap lasts to the end of the route.
	/// True when the breakdown ends the run of the train at a station (Train::runEndStop) instead of holding it: endStation, or the
	/// next station where it calls when endStation is empty. The train stays there until the end of the breakdown.
	bool endsRun = false;
	std::string endStation;	  ///< The station, by its name in the run (Node::stationName), where the breakdown ends the run.
	double maxSpeedKmh = 0.0; ///< Maximum speed in km/h of a speed_restriction; 0 for the other types.
};

/// True while a train_breakdown incident without a reduced speed and without an end of the run (SimulationIncident::endsRun) holds
/// the train trainDesc ("<service>-<occurrence>") in step timestepIndex.
bool Incident_Holds_Train(const SimulationRun& run, const std::string& trainDesc, int timestepIndex);
/// The train_breakdown incident of run.incidents that applies to the train trainDesc in step timestepIndex, from its start second up to
/// its end second, or nullptr. A breakdown that stops the train comes first; of the speed caps the lowest reducedSpeedKmh wins; a
/// breakdown that only ends the run of the train comes last.
const SimulationIncident* Active_Train_Breakdown(const SimulationRun& run, const std::string& trainDesc, int timestepIndex);
/// Every train_breakdown incident of run.incidents that applies to the train trainDesc in step timestepIndex, holds and speed caps,
/// in the order of run.incidents. Active_Train_Breakdown picks one of them.
std::vector<const SimulationIncident*> Active_Train_Breakdowns(const SimulationRun& run, const std::string& trainDesc, int timestepIndex);
/// Applies the signal_failure incidents of step timestepIndex: each failed section joins run.blocksOccupied, and every route that
/// contains it gets an end of authority in front of it. In the step after a failure ends, its sections go to run.blocksConnected to
/// be released. See "Common behaviour" in docs/guides/signalling-levels.md.
void Apply_Signal_Failures_Mixed_Signalling(SimulationRun& run, int timestepIndex);
/// Gives every route against the direction that holds a single-track zone an end of authority in front of each stretch of the zone on
/// that route, at levels 0 to 5. The authorities last for the current step.
void Apply_Single_Track_Authorities_Mixed_Signalling(SimulationRun& run);

/// The position of a switch when a train passes it.
enum class SwitchPosition {
	NotASwitch, ///< The element is not a switch, so it has no position.
	Straight,	///< The switch is set to the straight track.
	Diverging	///< The switch is set to the diverging track.
};

/// The start of TrainEvent::trainDescription of the authority of a held single-track section, before the limit ID.
inline constexpr const char* kSingleTrackAuthorityPrefix = "single_track:";

/// A record of a train at a place and time. It serves as the passage of a train at an infrastructure element
/// (InfraEvent), as a timetable point of a train (Train::TimetablePoints) and as the train data of a movement authority.
/// Times are seconds from the start of the run, positions metres and speeds m/s. Numbers are -10000 and strings "None"
/// until set, and TrainSpeed is -1.
class TrainEvent {
public:
	/// trainDescription of the train; for a signal failure authority "signal_failure:" and the incident ID (its target
	/// when it has none); for a held single-track section "single_track:" and the limit ID.
	std::string trainDescription;
	double Time;  ///< Time of the event: the passage, or the arrival at a timetable point.
	double Time2; ///< Departure from a timetable point; unset when the train did not leave it.
	/// Position in metres: the route position of a passage, the scene position of an authority or a timetable point.
	double Position;
	std::string SuccessorID;		///< ID of the next infrastructure element of the route; for a timetable point the name of its station.
	std::string CurrentSectionID;	///< Section of the train when it made a movement authority.
	std::string NextSectionID;		///< Next section on the route of the train; "None" at the end of the route.
	double TrainSpeed;				///< Train speed at the position given by Position
	double Acceleration;			///< Acceleration of the train in m/s2 when it made a movement authority.
	SwitchPosition InfraElemStatus; ///< Position of a switch at the passage; NotASwitch for other elements.

	/// Sets the times, the position and the acceleration to -10000, the speed to -1 and the IDs to "None" and the status to NotASwitch.
	TrainEvent();
};

/// Sorts the events by Time, earliest first, with non-finite times last. The sort is stable, so events with equal times keep their
/// order.
void orderListOfTrainEvents(std::list<TrainEvent>& OutputList);

/// The passages of trains at one infrastructure element, which the blocking times use to find the switch position a
/// train left behind.
class InfraEvent {
public:
	InfraElement ElementInfo;			 ///< The element.
	std::list<TrainEvent> RecordedEvent; ///< One event per train passage, sorted by time after the run.

	/// Sets the coordinates of the element to -1, its IDs and station name to "None" and its flags to false; no events.
	InfraEvent();
};

/// Records in run.infra.infraEvents a passage of the train TrainName over each element of RouteInfrastructureElements that its head
/// passed in step t, from route position Xt_1 to Xt (m). The event has the time t - 1 (s), the speed Vt_1 (m/s), the next element of
/// the route, and for a switch its position.
void UpdateInfrastructureElementStatus(SimulationRun& run, const std::list<InfraElement>& RouteInfrastructureElements, int t, double Xt_1, double Xt, double Vt_1, const std::string& TrainName);

/// Sorts the recorded events of every element with orderListOfTrainEvents.
void SortRecordedEventsForAllInfrastructureElements(std::list<InfraEvent>& ListOfAllInfraEvents);

/// A track detection section: a part of a block section. createTds makes them, and RunInfrastructure::detectionSections
/// holds them.
class TDS {
public:
	InternedId blocksection_ID; ///< Not set by createTds; empty.
	InternedId ID;				 ///< ID such as `TDS_1@` followed by the block section ID.
	int TracklineID;			 ///< Slot of the track; -1 until set.
	double length;				 ///< Length in kilometres, the difference of the X of the end nodes; -1 until set.
	Node start_node;			 ///< Start node.
	Node end_node;				 ///< End node.
	Node connection_node;		 ///< Switch node of a section with a diverging switch; X is -1 otherwise.
	Node node_on_switch;		 ///< Node halfway along a diverging switch, where its two detection sections meet; X is -1 otherwise.

	bool occupied; ///< Never set to true.

	/// Sets the numbers and the X of connection_node and node_on_switch to -1.
	TDS();
};

/// Main signal aspect of a block section. The codes that go with each state are in docs/guides/signalling-levels.md.
enum class SignalState : unsigned char {
	Green,	///< Code 270; the default.
	Yellow, ///< Code 180.
	Red,	///< Code 75.
	RedRed	///< Code 751, level 5 only.
};

/// The part of a block section that a cut removes.
enum class CutPart : unsigned char {
	End,  ///< From the cutting abscissa to the end node.
	Begin ///< From the start node to the cutting abscissa.
};

/// A block section. RunInfrastructure::sections holds the sections of the scene and the sections derived at switches, and
/// a Route holds copies of them, reversed for a reversed route. X values are kilometres.
///
/// Each route copy has its own code, state, exit_speed and, on each arc, speedInBraking and signalSpeedLimit, because the
/// activation writes them along that route: the aspects come from the occupied sections ahead on the route, and the speed at
/// the end of a section from its next section on the route. Copies of one section in one direction can therefore differ where
/// their routes part ahead, and the window shows the most restrictive code (GuiSignalStateList).
class Section {
public:
	InternedId ID;					///< ID of the section.
	int trackLineId;				///< Slot of the track the section lies on; -1 for a section derived at a switch.
	int FirstConnectedTrackLineID;	///< First track line connected by diverging switch (when withSwitchDiv=true); -1 otherwise.
	int SecondConnectedTrackLineID; ///< Second track line connected by diverging switch (when withSwitchDiv=true); -1 otherwise.
	/// Arcs of the section, always total_arcs of them. The builders refuse a scene section of more than
	/// RuntimeLimits::kNativeMaxSectionArcs arcs.
	std::vector<Arc> arcs_in_signalling_block_section;
	/// Start node.
	Node start_node, end_node; ///< End node.
	/// Nodes composing the block section, shared by every copy of the section; empty for a default section and a reversed route section
	std::shared_ptr<const std::vector<Node>> nodelist_of_nodes_in_signalling_section;
	int total_nodes;   ///< Number of nodes in the block section
	int total_arcs;	   ///< Number of arcs in the block section
	double length;	   ///< Length in kilometres, the difference of the X of the end nodes.
	double exit_speed; ///< speedInBraking (m/s) of the last arc, set when an aspect pass marks the section occupied; 0 by default. Only copied and compared.
	/// Aspect code: 270 green, 180 yellow, 75 red, 751 red-red, 0 on an occupied or failed section. 270 by default.
	double code;
	double XStartSwitch; ///< X where the diverging switch starts (nonzero only when withSwitchDiv=true)
	double XEndSwitch;	 ///< X where the diverging switch ends (nonzero only when withSwitchDiv=true)
	double GeoXBegNode;	 ///< Position of the start node in metres in scene coordinates, which a reversed copy keeps.
	double GeoXEndNode;	 ///< Position of the end node in metres in scene coordinates, which a reversed copy keeps.
	/// Signalling level 0 to 5 (enum SignallingLevel in scene/SignallingLevel.h); kSignallingLevelUnset (-99999999)
	/// means no level (default)
	int SignallingLevel;
	SignalState state;	 ///< Main signal aspect; Green by default.
	bool Occupied;		 ///< Block section occupied by a train
	bool Occup_By_Train; ///< Set to false by the constructor and never given another value.
	bool withSwitchDiv;	 ///< Block section contains a diverging switch
	/// IDs of the sections that depend on this one, which are occupied and released with it.
	InternedId IDConnectedBS[RuntimeLimits::kNativeMaxDependencies];
	int N_ConnectedBS;			  ///< Number of used entries of IDConnectedBS.
	std::list<TDS*> TDS_in_block; ///< Track detection sections of the section; they point into RunInfrastructure::detectionSections.

	/// An empty section with code 270, state Green and no signalling level (kSignallingLevelUnset). The track line IDs are -1.
	Section();

	/// Copies every member, including every entry of IDConnectedBS.
	Section(const Section&) = default;

	/// Copies the members, but IDConnectedBS only up to N_ConnectedBS: the entries after that keep their values. The copy
	/// constructor copies every entry. The node list stays shared.
	Section& operator=(const Section& ob2) {
		if (this == &ob2)
			return *this;
		ID = ob2.ID;
		start_node = ob2.start_node;
		end_node = ob2.end_node;
		total_nodes = ob2.total_nodes;
		total_arcs = ob2.total_arcs;
		GeoXBegNode = ob2.GeoXBegNode;
		GeoXEndNode = ob2.GeoXEndNode;
		length = ob2.length;
		exit_speed = ob2.exit_speed;
		code = ob2.code;
		SignallingLevel = ob2.SignallingLevel;
		nodelist_of_nodes_in_signalling_section = ob2.nodelist_of_nodes_in_signalling_section;
		FirstConnectedTrackLineID = ob2.FirstConnectedTrackLineID;
		SecondConnectedTrackLineID = ob2.SecondConnectedTrackLineID;
		arcs_in_signalling_block_section = ob2.arcs_in_signalling_block_section;

		state = ob2.state;
		trackLineId = ob2.trackLineId;
		withSwitchDiv = ob2.withSwitchDiv;
		Occupied = ob2.Occupied;
		Occup_By_Train = ob2.Occup_By_Train;
		N_ConnectedBS = ob2.N_ConnectedBS;
		XStartSwitch = ob2.XStartSwitch;
		XEndSwitch = ob2.XEndSwitch;
		for (int i = 0; i < N_ConnectedBS; i++) {
			IDConnectedBS[i] = ob2.IDConnectedBS[i];
		}
		TDS_in_block.clear();

		if (ob2.TDS_in_block.size() > 0) {
			for (auto k = ob2.TDS_in_block.begin(); k != ob2.TDS_in_block.end(); k++) {
				this->TDS_in_block.push_back(*k);
			}
		}

		return *this;
	}

	/// True when the ID, the size, the length, the start node, the shared node list, the arcs, exit_speed, code and state are equal.
	bool operator==(const Section& ob2) const {
		const bool AreArcsEqual = arcs_in_signalling_block_section == ob2.arcs_in_signalling_block_section;
		if ((ID == ob2.ID) && (total_nodes == ob2.total_nodes)
			&& (total_arcs == ob2.total_arcs)
			&& (length == ob2.length)
			&& (start_node == ob2.start_node)
			&& (nodelist_of_nodes_in_signalling_section == ob2.nodelist_of_nodes_in_signalling_section)
			&& AreArcsEqual
			&& (exit_speed == ob2.exit_speed)
			&& (code == ob2.code)
			&& (state == ob2.state))
			return true;
		else
			return false;
	}

	/// Cut block section: CutPart::End removes from CuttingAbscissa to end;
	/// CutPart::Begin removes from start to CuttingAbscissa. CuttingAbscissa is an X in kilometres.
	void CutBlockSection(CutPart part, double CuttingAbscissa);

	/// Makes this section the reverse of the section passed as blockSets, with X measured back from RouteLength in kilometres.
	void reverseBlockSection(const Section& blockSets, double RouteLength);

	/// How far (m) a route in the original direction has moved this section from its place in the scene, because the kilometre reference
	/// jumps on that route (Route::adjustRouteAcrossDiffRegions); 0 on other routes.
	double movedMetres() const { return start_node.X * 1000 - GeoXBegNode; }
};

/// When N1 lies before N2, makes BS3 the section over a switch: BS1 up to node N1, a switch arc from N1 to N2 with the speed limit of
/// the matching connection, and BS2 after N2. Its ID is "<BS1>-<N1>/<BS2>-<N2>" with the node coordinates in km.
void generateConnectBlock(SimulationRun& run, const Section& BS1, const Section& BS2, const Node& N1, Node N2, Section& BS3);

/// Appends to run.infra.sections the section over connection n_conn of node Nb of BS1 (generateConnectBlock), when the connection
/// leads to a higher coordinate and none of the first Temp_Blocks sections has that ID in either direction. When the planned array is
/// full it sets run.infra.derivedSectionsExceedPlan instead.
void createBlockConn(SimulationRun& run, const Node& Nb, const Section& BS1, int Temp_Blocks, int n_conn);

/// Makes the section over every connection of every node of the sections in run.infra.sections (createBlockConn).
void setAllConnections(SimulationRun& run);

/// Appends to BSConnected a copy of every section of run.infra.sections whose ID contains input.
void setList(SimulationRun& run, const std::string& input, std::list<Section>& BSConnected);

/// The two blocks of a diverging switch section, from its ID "<first block>-<km>/<second block>-<km>": the section starts on
/// the first block, leaves it at the switch and ends on the second block.
struct ConnectedSectionIdentity {
	std::string firstBlockId;	   ///< ID of the block that the section starts on.
	std::string secondBlockId;	   ///< ID of the block that the section ends on.
	double firstCoordinate = 0.0;  ///< Position (km) of the switch on the first block.
	double secondCoordinate = 0.0; ///< Position (km) of the switch on the second block.
};

/// Reads the blocks and switch positions of a diverging switch section from its ID into result; false when id has another form.
bool parseConnectedSectionIdentity(const std::string& id, ConnectedSectionIdentity& result);

/// Gives every section the IDs of the other sections whose ID contains its own (IDConnectedBS, at most
/// RuntimeLimits::kNativeMaxDependencies).
void setDependenciesBetweenBlocks(SimulationRun& run);

/// True when the two sections overlap (not connect): their coordinate ranges overlap and their IDs share a block.
bool areBlocksConnected(const Section& A, const Section& blockSets);

/// Gives the switch and station nodes of the N_BlockSections sections of BS a track detection border ID (tdsbId) and geographic
/// coordinates in metres (tdsbGeoCoordX and tdsbGeoCoordY, the node X and Y times 1000).
void setTrackDetectionSectionBoundariesAndGeoCoordAtSwitchesAndStations(Section* BS, int N_BlockSections);

/// Splits each of the N_Blocks sections of Blocks into track detection sections and appends them to ALL_TDS, which owns them; the
/// TDS_in_block list of the section points into ALL_TDS. A section without a diverging switch gets N_TDS_On_Straight_Blocks of equal
/// length (at most 20).
void createTds(Section* Blocks, int N_Blocks, int N_TDS_On_Straight_Blocks, std::list<TDS>& ALL_TDS);

/// Sets GeoXBegNode and GeoXEndNode of the N_BS sections of BS to the X of their start and end node in metres.
void setGeoCoordinates(Section* BS, int N_BS);


/// A speed_restriction incident on one section of a route, in the positions of the route.
struct RouteSpeedRestriction {
	std::size_t incident = 0;  ///< Index of the incident in SimulationRun::incidents.
	int section = 0;		   ///< Index of the section in Route::sequence_of_block_sections.
	double entryM = 0.0;	   ///< Route position in metres of the start of the section.
	double exitM = 0.0;		   ///< Route position in metres of the end of the section.
	double startSeconds = 0.0; ///< First step of the restriction.
	double endSeconds = 0.0;   ///< First step after the restriction.
	double speedMs = 0.0;	   ///< Maximum speed in m/s.

	/// True from the start of the restriction up to, but not including, its end.
	bool activeAt(double step) const { return step >= startSeconds && step < endSeconds; }
};

/// The route of a train: a sequence of copies of block sections. Positions on a route are X in kilometres along the
/// sections of the route; a train position in metres is X * 1000.
class Route {
public:
	std::string ID;		  ///< ID of the scene route; "None" until built.
	int N_Block_Sections; ///< Number of block sections composing the route
	/// The copies belong to this route: the activation writes their signal state along it, and a train reads the copies of its
	/// own route. The copies of a section on two routes can differ (see Section).
	std::vector<Section> sequence_of_block_sections; ///< Sequence of block sections, N_Block_Sections elements once the route is built
	double x_of_start_node;							 ///< X in kilometres of the start node of the route.
	double x_of_end_node;							 ///< X in kilometres of the end node of the route.
	/// True when the train runs against the direction in which the route is defined. The sections are then reversed copies,
	/// and positions are measured from the other end: an output position is OriginalRefReversedRoute minus the route position.
	bool reversed_direction;
	double OriginalRefReversedRoute;				///< For a reversed route, the scene X in metres from which route positions are measured back; -1 otherwise.
	std::list<InfraElement> InfrastructureElements; ///< Infrastructure elements along the route (switches, station stop boards, TDS borders)
	std::string corridor;							///< Corridor of the scene route; "A" when it has none.
	/// Where the route jumps between display regions, which have different kilometre references: the length of the jump in
	/// kilometres, and the X at which it happens. {0, 0} when there is no jump.
	std::pair<double, double> diffRegionsJumpX;
	std::pair<double, double> diffRegionsJumpX2; ///< Set to {0, 0} and never given another value.
	/// The speed_restriction incidents of the run on the sections of this route, one per incident and section, in the order of
	/// the incidents. Built with the operations (buildOperationsFromScene); empty without such incidents.
	std::vector<RouteSpeedRestriction> speedRestrictions;
	/// True once the activation has set Arc::speedInBraking of every arc; after that only the last arc of a section changes.
	bool arcSpeedsSet = false;
	/// Set with arcSpeedsSet: true when every section starts at or after the end of the one before, so that one holds a position.
	bool sectionsInOrder = false;

	/// An empty route with ID "None" on corridor "A"; OriginalRefReversedRoute is -1.
	Route();

	/// Appends the infrastructure elements of section BS to InfrastructureElements: its TDS borders, stations and switches, with their
	/// route position in metres and the ID of BS. An element with the ID or position of one already listed is left out; a
	/// diverging switch edge only when its ID, switch name and connected point all match.
	void setListInfrastructureElementsForRoute(const Section& BS);

	/// Marks with isEndOfDivSwitchStartOfADivSwitch each diverging switch edge of the list that has the position and switch name of
	/// another edge with a different connected point: the end of one diverging switch that is the start of the next.
	void identifyEndingEdgeOfDivSwitchesWhichAreStartingOfADivSwitch(std::list<InfraElement>& RouteInfrastructureElements);

	/// Build route from canonical scene block ids. A positive direction keeps their order, a negative one reverses the
	/// route, and 0 reverses it when the first section lies after the last.
	void createRouteFromBlockIds(SimulationRun& run, const std::vector<std::string>& blockIds, int direction = 0);

	/// Moves the sections after a jump between display regions, with their switches and infrastructure elements, onto the kilometre
	/// reference of the sections before it and records the jump in diffRegionsJumpX.
	void adjustRouteAcrossDiffRegions();
};

/// Replaces run.infra.routes by the routes of the scene, built from their block IDs. routeDirections[i] above 0 builds route i
/// forward, below 0 reversed (Route::reversed_direction), and 0 or a missing entry builds it forward when it has one block or
/// its first block starts at a lower X than its last. A route that the scene marks as reversed also gets reversed_direction. Then
/// numbers the section IDs of the routes (RunInfrastructure::numberRouteSections).
void setUpRoutesFromScene(SimulationRun& run, const SceneModel& scene, const std::vector<int>& routeDirections = {});


/// Fills run.infra.infraEvents with one entry for each distinct infrastructure element of all routes, without the "VirtualTDSB"
/// borders. A diverging switch edge is listed under its switch name.
void setListAllInfrastructureElementsFromRoutes(SimulationRun& run);

/// What a movement authority stands for.
enum class AuthorityKind {
	None,					 ///< No authority; the default.
	TrainEnd,				 ///< An end of a train.
	DivergingSwitchOccupied, ///< A diverging switch a train is on.
	SignalFailure			 ///< A failed signal or a held single-track section.
};

/// Which end of a train a movement authority belongs to.
enum class AuthorityTrainEnd {
	None,  ///< No train end; the default.
	Front, ///< The head of the train.
	Tale   ///< The rear of the train (the code spells it this way).
};

/// The name of a train end as the test records write it: "None", "Front" or "Tale".
const char* authorityTrainEndName(AuthorityTrainEnd end);

/// An end of authority for levels 3 and 4, and for a failed signal at every level. SimulationRun::etcsMa holds the
/// authorities of the current step. Positions are metres.
class MovementAuthority {
public:
	std::string BSID;						  ///< ID of the block section of the end of authority; "None" by default.
	AuthorityKind type = AuthorityKind::None; ///< What the authority stands for.
	/// Which end of the train it is. A signal failure has Front.
	AuthorityTrainEnd typePart = AuthorityTrainEnd::None;
	bool ReversedDirection; ///< True when the route of the train that made it runs against the direction of the sections.
	/// Position of the end of authority in scene coordinates, which do not depend on the direction of the route; -1 by default.
	double AbsPosEoA;
	/// Position of the end of authority on the route of the train that received it, which the braking routine sets; -1 by default.
	double RelativePosEoA;
	/// Distance of EoA from BSID start node in train's direction of travel.
	/// If reversed: measured from BSID end node. If forward: from BSID start node. -1 by default.
	double EoA_Dist_From_BSID_Beg;
	TrainEvent TrainInfo; ///< Train info for this EoA: position, speed, description
	/// For a signal failure type: the index of the only route whose trains obey it, or -1 for every route of its direction.
	int routeIndex = -1;
	/// True for the copy of an end on another diverging switch section over the same track (elaborateRbcMas). The section that the train
	/// reported it for is TrainInfo.CurrentSectionID.
	bool passedOn = false;

	/// Sets BSID to "None" and the positions to -1.
	MovementAuthority();
};

// --- Signalling System Functions ---

/// Adds BLS and its connected sections to run.blocksOccupied, and puts BLSPrev and its connected sections in run.blocksConnected
/// (releaseLastBlockAndConnected). S_i and S_i_1 are the tail positions (route, m) of this step and the step before.
void occupyBlockAndConnected(SimulationRun& run, const Section& BLS, const Section& BLSPrev, double S_i, double S_i_1);

/// Occupies the two halves section and previous of a double switch: each half with its connected sections, and the two block sections
/// named in its ID with theirs, go to run.blocksOccupied; the two block sections also go to run.blocksConnected. Does nothing when an
/// ID does not name two sections of run.infra.sections.
void occupyDoubleSwitch(SimulationRun& run, const Section& section, const Section& previous);

/// Releases the two halves section and previous of a double switch: each half and its connected sections go to run.blocksConnected, and
/// for a half with a diverging switch also the two block sections named in its ID with theirs. Does nothing when an ID does not name
/// two sections of run.infra.sections.
void releaseDoubleSwitch(SimulationRun& run, const Section& section, const Section& previous);

/// Frees the double switches that would hold a train in their middle; see "Double switches" under "Common behaviour" in
/// docs/guides/signalling-levels.md.
void unlockDoubleSwitches(SimulationRun& run);

/// For a train from tail to head (m) on its route, on the level 3 or 4 section BS with a diverging switch: puts the block sections
/// named in the ID of BS in run.blocksOccupied: the first while the head is before the switch, both while the train is over it, and the
/// second once the tail has left it, when both also go to run.blocksConnected. A train on a reversed route comes to the second one first.
void activateBlocksWithSwitchesDiv(SimulationRun& run, const Section& BS, bool reversed, double tail, double head);

/// The fixed-block form of activateBlocksWithSwitchesDiv: both block sections named in the ID of BS go to run.blocksOccupied and
/// run.blocksConnected.
void activateBlocksWithSwitchesDivFixedBlock(SimulationRun& run, const Section& BS, int TrackLineIDPrevBS);

/// Puts BLS, its connected sections and, for a section with a diverging switch, the two block sections named in its ID in
/// run.blocksConnected, so that releaseMixedSignallingSystem clears them.
void releaseLastBlockAndConnected(SimulationRun& run, const Section& BLS);

/// Puts what a train held on section index of its route, which it has left, in run.blocksConnected: the section with those connected to
/// it (releaseLastBlockAndConnected) and, for half of a double switch, the other branches of that switch (releaseDoubleSwitch). The end
/// of the step clears the ones that no other train holds. See "Codes and what they do to a following train" in
/// docs/guides/signalling-levels.md. sections holds the count sections of the route.
void releaseSectionLeft(SimulationRun& run, const Section* sections, int count, int index);

/// While the train spans a switch node of BS (FrontEndPos at or past it and BackEndPos at or before it, m), adds to run.etcsMa
/// "DivergingSwitchOccupied" ends of authority at the switch on BS and at both edges of every section over that switch, except
/// IDSectionToExclude ("None" excludes nothing). V_i (m/s) and Acc_i (m/s2) are the speed and acceleration of the train.
void lockSwitchesOnAllConnectedSections(SimulationRun& run, double FrontEndPos, double BackEndPos, double V_i, double Acc_i, const Section& BS, const std::string& CurrentSectionID, const std::string& NextSectionID, const std::string& trainDescription, bool IsRouteReversed, const std::string& IDSectionToExclude);

/// Adds to run.etcsMa an end of authority of the given type and typePart for the train at route position S_i (m) on BLS, with its
/// speed V_i (m/s) and acceleration Acc_i (m/s2), unless the train has one on the same section within 1 mm. The end of a train before
/// the route is moved to the start of its first section; on a reversed route AbsPosEoA is in the coordinates of the original direction.
/// With passOn, an end on a block section without a diverging switch is also added on each diverging switch section of the
/// IDConnectedBS of the block that covers its position, the part of the block before or after the switch. That goes as well for an end
/// that a train on a switch section over the block reports there, unless it lies inside the connection, on neither block.
void elaborateRbcMas(SimulationRun& run, double S_i, double V_i, double Acc_i, const Section& BLS, const std::string& CurrentSectionID, const std::string& NextSectionID, const std::string& trainDescription, const Route& TrainRoute, bool IsRouteReversed, AuthorityKind type, AuthorityTrainEnd typePart, bool passOn = true);

/// The form of elaborateRbcMas for the section BS with a diverging switch: adds "TrainEnd" ends of authority at S_i (m) on BS and on
/// the block sections named in its ID that S_i covers, the first before the switch, both on it and the second after it.
void elaborateMaOnBlockSectionsWithSwitchDiv(SimulationRun& run, double S_i, double V_i, double Acc_i, const Section& BS, const std::string& trainDescription, const Route& TrainRoute, AuthorityTrainEnd typePart);

/// While the train spans the diverging switch of BLS (FrontEndPos at or past its start and BackEndPos at or before its end, m), adds
/// "DivergingSwitchOccupied" ends of authority at both switch edges, on BLS and on the two block sections named in its ID, and locks
/// the switches that connect to those (lockSwitchesOnAllConnectedSections, 10 m on either side of each edge). The ends on the two block
/// sections are passed on (elaborateRbcMas) unless the train stands before its switch, with its head at HeadPos (m). It also locks the
/// other switches on the two block sections between BackEndPos and FrontEndPos.
void lockSwitchesWhileTrainTraverses(SimulationRun& run, double FrontEndPos, double HeadPos, double BackEndPos, double V_i, double Acc_i, const Section& BLS, const std::string& trainDescription, const Route& TrainRoute, AuthorityTrainEnd typePart);

// --- Mixed Signalling: multi-system signalling areas ---
/// Sets speedInBraking of every arc of the Blocks route sections BS to the speed limit of the next arc (m/s). The last arc of the
/// route takes its own limit.
void setInfraSpeedLimits(Section* BS, int Blocks);

// --- ETCS L3 Mixed Signalling (levels 3 and 4) ---
/// Gives the occupied sections of levels 3 and 4 code 0 and the end speed of their last arc as exit speed, so that the routines of the
/// other levels see them. occupied has one flag per section of the route, nonzero when the section is in BlocksOccupied.
void rbcSendsMasToRouteMixedSignalling(Route& R, const char* occupied);

/// Sets the end speed (speedInBraking of the last arc, m/s) of every level 3 and 4 section of the route: 0 before an occupied section
/// of another level, otherwise the lower of the speed limit and the signal speed limit at the start of the next section.
void manageEtcs3TransitionsToOtherSignalling(Section* BS, int Blocks);

// --- Release Blocks in Mixed Signalling ---
/// Clears each route section flagged in connected (one flag per route section, nonzero when in BlocksConnected) and the sections
/// behind it. See "Codes and what they do to a following train" in docs/guides/signalling-levels.md.
void releaseBlocksMixedSignalling(Section* BS, int Blocks, const char* connected);

/// Bit n of the result is set when a section of the route has signalling level n (0 to 5). A section without a level, or
/// with a number that is no level, sets no bit.
unsigned routeLevelMask(const Route& route);

/// Writes the codes, states and speed limits of every route for the next step from run.blocksOccupied, with the routine of each level
/// the route has. See "What happens in a step" in docs/guides/signalling-levels.md.
void activateMixedSignallingSystem(SimulationRun& run);
/// The same with other red speeds (m/s), the limits that the fixed-block levels write behind an occupied section: redSpeed1 on the red
/// section of levels 0 and 5, redSpeed2 on the double red section of level 5. The call above passes signalCode1 and signalCode2.
void activateMixedSignallingSystem(SimulationRun& run, double redSpeed1, double redSpeed2);

/// Clears every route behind the sections in run.blocksConnected (releaseBlocksMixedSignalling), so that the activation can write the
/// aspects again.
void releaseMixedSignallingSystem(SimulationRun& run);

/// Marks the middle of each double switch as a virtual signal: in a track line of three arcs that is 30 m long, the section that
/// starts at the start of the track line gets a virtual signal at its end node, any other at its start node, and so do the sections
/// connected to it.
void setVirtualSignals(SimulationRun& run);

/// Copies the virtual signals of run.infra.sections to the section copies of every route, with start and end swapped on a reversed
/// route.
void setRouteVirtualSignals(SimulationRun& run);

/// A train that holds or waits for the direction of a single-track limit.
///
/// Pending entries keep a direction reserved through temporary stops. The identity prevents a removed or retargeted
/// train from leaving a phantom reservation. Several same-direction trains may have committed before a leader clears.
struct SingleTrackReservation {
	/// Index of the train in SimulationRun::trains.
	int trainIndex, routeIndex;	  ///< Index of the route of the train.
	std::string trainDescription; ///< trainDescription of the train.
	/// departure_time of the train in seconds.
	double departureTime, origin, destination; ///< X in kilometres of the end of the route.
	/// \var SingleTrackReservation::origin
	/// X in kilometres of the start of the route, Train::Start_Node_X.

	std::pair<double, double> interval; ///< The zone interval [from, to) in metres on the route that the reservation is for.
};

/// Where the zone of one limit lies on one route: the intervals of route position [from, to) in metres, with
/// neighbouring sections merged, and the IDs of its sections in route order. The zone of a limit is every section
/// between its first and last plain section on a route that has both, plus the two protected sections, plus every section
/// that shares track with one of these (Section::IDConnectedBS, in either direction).
///
/// The way out of the zone for a route toward a route of the other direction is the stretch just before the zone on the
/// other route whose sections share track with sections that the first route uses after the zone, or which belong to a
/// further zone that it passes after this one. A train of the other route waits in front of that stretch, and not on it,
/// so that a train leaving the zone onto it is not blocked.
struct SingleTrackZone {
	std::vector<std::pair<double, double>> intervals; ///< Intervals [from, to) of route position in metres.
	std::vector<std::string> sectionIDs;			  ///< IDs of the zone sections in route order.
	int first = -1;									  ///< Index on the route of the first zone section; -1 when the route has none.
	int last = -1;									  ///< Index on the route of the last zone section; -1 when the route has none.
	/// By route index, for each route of the other direction that passes the zone: the index on this route of the first
	/// section of the way out of that route toward this one, or first when it has none. -1 for the other routes.
	std::vector<int> waitBefore;
	/// By route index, for each route of the other direction that passes the zone: the index on this route of the last
	/// section after the zone on its way out toward that route, or last when it has none. -1 for the other routes.
	std::vector<int> exitUntil;
	/// The limit whose zone the route passes next after this one, or -1 when it passes none. The sections between the two
	/// zones are where a train of the route waits for the next zone.
	int next = -1;
	/// By route index, for each route of the same direction: the index on that route of its first section on the stretch
	/// between this zone and next on this route, before it reaches its own zone of next, or -1 when it has none there. Empty
	/// when next is -1.
	std::vector<int> nextStretchFrom;
};
/// Forgets the held directions and the derived zones. Call it whenever the limits or the routes change.
void resetSingleTrackLocks(SimulationRun& run);
/// The zone of limit l on route routeIndex, or an empty zone for an index out of range. The zones of all limits and routes are
/// derived on first use.
const SingleTrackZone& singleTrackZone(SimulationRun& run, std::size_t l, int routeIndex);
/// True when the zone of any limit has a section on the route.
bool singleTrackRouteHasZone(SimulationRun& run, int routeIndex);
/// Appends the zone sections that the route has to treat as occupied, and the first sections of the ways out and of the zones
/// that it must not enter (RunInfrastructure::singleTrackClosures), to BlocksOccupied and returns how many were added.
std::size_t occupySingleTrackForRoute(SimulationRun& run, int routeIndex);
/// Updates occupancy, pending entry reservations and the closed ways out from the positions of step `step`. Every changed zone and
/// closure is released (RollingStock.cpp).
void updateSingleTrackLocks(SimulationRun& run, int step);

/// The entrance of a station area, which is held while a section of the area ahead is occupied. The pointers point into
/// RunInfrastructure::sections and are not owned.
class StationBoundarySection {
public:
	/// Stores the three values.
	StationBoundarySection(Section* entrance, bool direction, Section* exit);

	/// Protect station interlocking area: marks section sectionIndex of route routeIndex occupied when it is the entrance, the
	/// route has the protected direction and a section ahead up to the exit is occupied. Otherwise releases it.
	void protectEntrance(SimulationRun& run, int sectionIndex, int routeIndex);

	Section* entrance; ///< Entrance section
	bool direction;	   ///< Routes whose reversed_direction equals this value are protected.
	Section* exit;	   ///< Exit section; null at the end of a line, where the area runs to the end of the route.
};

#endif
