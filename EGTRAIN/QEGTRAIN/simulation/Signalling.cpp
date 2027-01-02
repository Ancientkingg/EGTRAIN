#include "simulation/Signalling.h"
#include "scene/SectionInventory.h"
#include "scene/SignallingLevel.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"
#include "util/PlaybackProfiler.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iterator>
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

using namespace std;

namespace {

bool parseConnectedSectionPart(const std::string& part, std::string& blockId, double& coordinate) {
	if (part.empty() || part.front() != '@')
		return false;
	const std::size_t blockEnd = part.rfind('@');
	if (blockEnd == std::string::npos || blockEnd + 2 > part.size() || part[blockEnd + 1] != '-')
		return false;
	const std::string coordinateText = part.substr(blockEnd + 2);
	char* end = nullptr;
	coordinate = std::strtod(coordinateText.c_str(), &end);
	if (end == coordinateText.c_str() || *end != '\0' || !std::isfinite(coordinate))
		return false;
	blockId = part.substr(0, blockEnd + 1);
	return true;
}

// Adds MA to run.etcsMa unless the train already has an end of authority on the same section within 1 mm of it, which rounding
// would otherwise add again.
void addMovementAuthority(SimulationRun& run, const MovementAuthority& MA) {
	for (const MovementAuthority& listed : run.etcsMa)
		if (listed.BSID == MA.BSID && std::abs(listed.AbsPosEoA - MA.AbsPosEoA) < 0.001
			&& listed.TrainInfo.trainDescription == MA.TrainInfo.trainDescription)
			return;
	run.etcsMa.push_back(MA);
}

// The section with this ID in run.infra.sections, or null.
const Section* sectionWithId(const SimulationRun& run, const std::string& id) {
	const auto end = run.infra.sections.begin() + run.infra.numBlocks;
	const auto found = std::find_if(run.infra.sections.begin(), end, [&id](const Section& section) { return section.ID == id; });
	return found == end ? nullptr : &*found;
}

bool resolveDoubleSwitchSections(SimulationRun& run, const Section& current, const Section& previous,
	const Section* sections[2], ConnectedSectionIdentity identities[2],
	Section* branches[2][2]) {
	sections[0] = &current;
	sections[1] = &previous;
	for (int switchIndex = 0; switchIndex < 2; ++switchIndex) {
		const ConnectedSectionIdentity* const parsed = run.infra.connectedSectionIdentity(sections[switchIndex]->ID, identities[switchIndex]);
		if (!parsed)
			return false;
		if (parsed != &identities[switchIndex])
			identities[switchIndex] = *parsed;
		for (int blockIndex = 0; blockIndex < run.infra.numBlocks; ++blockIndex) {
			if (run.infra.sections[blockIndex].ID == identities[switchIndex].firstBlockId)
				branches[switchIndex][0] = &run.infra.sections[blockIndex];
			else if (run.infra.sections[blockIndex].ID == identities[switchIndex].secondBlockId)
				branches[switchIndex][1] = &run.infra.sections[blockIndex];
		}
		if (!branches[switchIndex][0] || !branches[switchIndex][1])
			return false;
	}
	return true;
}

} // namespace

bool parseConnectedSectionIdentity(const std::string& id, ConnectedSectionIdentity& result) {
	const std::size_t separator = id.find('/');
	return separator != std::string::npos
		&& id.find('/', separator + 1) == std::string::npos
		&& parseConnectedSectionPart(id.substr(0, separator), result.firstBlockId,
			result.firstCoordinate)
		&& parseConnectedSectionPart(id.substr(separator + 1), result.secondBlockId,
			result.secondCoordinate);
}


TrainEvent::TrainEvent() {
	Time = Time2 = Position = Acceleration = -10000;
	trainDescription = kNoneId;
	SuccessorID = CurrentSectionID = NextSectionID = kNoneId;
	TrainSpeed = -1;
	InfraElemStatus = SwitchPosition::NotASwitch;
}

// Function to order Trains in a list where time events are also equal
void orderListOfTrainEvents(list<TrainEvent>& OutputList) {
	OutputList.sort([](const TrainEvent& left, const TrainEvent& right) {
		const bool leftFinite = std::isfinite(left.Time);
		const bool rightFinite = std::isfinite(right.Time);
		if (leftFinite != rightFinite)
			return leftFinite;
		return leftFinite && left.Time < right.Time;
	});
}


InfraEvent::InfraEvent() {
	ElementInfo.GeoXCoord = ElementInfo.GeoYCoord = ElementInfo.XCoordinate = ElementInfo.YCoordinate = -1;
	ElementInfo.ID = ElementInfo.SectionID = ElementInfo.stationName = kNoneId;
	ElementInfo.IsSignal = ElementInfo.isStation = ElementInfo.IsSwitch = ElementInfo.IsTrackDetSecBorder = false;
	// The list of Recorded event is empty by default
}

// Function to Update Status and Events of Infrastructure Elements collected in the InfraElementsList
// the function below updates the status of an infrastructure element along a train route given the list of Infrastructure elements on the route of the train, the current time t in the simulation, the train positions at times t and t-1 along the route
// the speed of the train at time t-1 and the description (i.e. the name) of the train service

void UpdateInfrastructureElementStatus(SimulationRun& run, const list<InfraElement>& RouteInfrastructureElements, int t, double Xt_1, double Xt, double Vt_1, const string& TrainName) {
	if (RouteInfrastructureElements.size() > 0) {
		string InfraElementID;
		TrainEvent P;
		double PositionLastRouteInfraElement = -1;

		for (list<InfraElement>::const_iterator i = RouteInfrastructureElements.begin(); i != RouteInfrastructureElements.end(); i++) {
			if (i->XCoordinate > Xt) { // if the Xcoordinate of the Route Infra Element is larger than Xt then you can break the for loop over the RouteInfraElement
				break;
			}

			else if ((i->XCoordinate >= Xt_1) && (i->XCoordinate < Xt)) { // if the position of the train crosses element i
				if (i->XCoordinate > PositionLastRouteInfraElement) {	  // With this condition we avoid recording events for two infraelement having the same exact coordinate as it happens when we have ending edges of diverging switches coinciding with starting edges of another diverging switch. With this condition we avoid recording events for the same infraelement at the same time

					if ((i->IsSwitch == 1) && (i->withSwitchDiv == 1)) {
						if (isNoneId(i->SwitchName)) { // throw a warning if it does not have Switch Name
							EG_LOG(SimSetup, Warning) << "Warning: Diverging Switch: " << i->ID << "at position " << i->XCoordinate << " on Route of Train " << TrainName << " has no SwitchName. Please investigate on it\n";
						} else { // in the case it has a SwitchName, then the Switchname will be the ID of the InfraElement
							InfraElementID = i->SwitchName;
						}

					}

					else {					   // for all the other cases just consider the ID of the element
						if (isNoneId(i->ID)) { // throw a warning in case the infra element does not have a name
							EG_LOG(SimSetup, Warning) << "Warning: Infrastructure Element at position " << i->XCoordinate << " on Route of Train " << TrainName << " has no ID. Please investigate on it\n";
						} else { // in the case it has a regular name then InfraElement ID is the ID of the element itself
							InfraElementID = i->ID;
						}
					}
					// Identify the successor infrastructure element on this route
					list<InfraElement>::const_iterator LastRouteInfraElementOnRoute = RouteInfrastructureElements.end();
					LastRouteInfraElementOnRoute--; // this one is the last infra element on the route
					// ID of the successor InfraElement after i on the RouteInfrastructureElements List
					string SuccessorInfraElement = kNoneId;
					// SuccessorInfraElement shall not be a VirtualTDSB since VirtualTDSB are not considered in the blocking times of trains
					if (i == LastRouteInfraElementOnRoute) { // if i is the last element of Route Infra then put SuccessorInfraElement as None
						SuccessorInfraElement = kNoneId;
					} else { // if i is not the last infra element of the route then put the ID of the successor as SuccessorInfraElement
						list<InfraElement>::const_iterator successor = i;
						successor++; // taking the infrastructure element of the route coming after element i
						SuccessorInfraElement = successor->ID;
						if ((successor->ID == virtualTdsbId) && (successor != LastRouteInfraElementOnRoute)) { // in case the successor of i is a VirtualTDSB then put the element after successor as SuccessorInfraElement
							list<InfraElement>::const_iterator secondsuccessor = successor;
							secondsuccessor++;
							SuccessorInfraElement = secondsuccessor->ID;
						} else if ((successor->ID == virtualTdsbId) && (successor == LastRouteInfraElementOnRoute)) { // in case the successor is a VirtualTDSB and it is also the last element of the route then put SuccessorInfraElement as "None"
							SuccessorInfraElement = kNoneId;
						}
					}

					// Found the infrastructure element set up the event to update its status
					P.trainDescription = TrainName;
					P.Time = t - 1;
					P.TrainSpeed = Vt_1;
					P.SuccessorID = SuccessorInfraElement;
					P.Position = i->XCoordinate; // this is the position that the infrastructure element has along the route of the train TrainName
					if (i->IsSwitch == 1) {		 // In case the element i is a switch

						if (i->withSwitchDiv == 1) { // if the switch connects two different tracklines (so it is diverging)

							if (i->XConnectedPoint != -1) { // and the position of the connected point has been correctly assigned

								if (i->XCoordinate < i->XConnectedPoint) {
									// Then activate the switch only at the starting point of the beam, since at the toe (i.e. the starting point) of the beam there is the point machine while the outer edge remain fixed in straight position

									P.InfraElemStatus = SwitchPosition::Diverging;
								}

								else { // if the infra element is the outer edge of the beam ( i.e. i->XCoordinate> PositionConnectedPoint, so if infra element i is the second point coming in the moving direction of the train) then
									   // if the end of the beam does not concide with any starting edge of diverging beam it is in the straight position since only the starting edge of the beam is moved
									P.InfraElemStatus = SwitchPosition::Straight;

									if (i->isEndOfDivSwitchStartOfADivSwitch == 1) {
										// if the ending edge of the beam coincides with the starting edge of another diverging switch, then of course the position of the infra element is diverging
										P.InfraElemStatus = SwitchPosition::Diverging;
									}
								}
							} else {
								EG_LOG(SimSetup, Warning) << "Warning: Position not found for connected Point of Switch: " << i->ID << " on Route of Train" << TrainName << "\n";
							}
						} else {
							P.InfraElemStatus = SwitchPosition::Straight;
						}
					}

					else {
						// If the InfraElement is not a Switch then its status must always be set to NotASwitch that is the default value of the variable InfraElemStatus
					}

					for (list<InfraEvent>::iterator e = run.infra.infraEvents.begin(); e != run.infra.infraEvents.end(); e++) {
						if (InfraElementID == e->ElementInfo.ID) {
							e->RecordedEvent.push_back(P); // Update the status of element
							break;						   // break the for loop on the InfraElementsList after the right infrastructure element to update has been correctly
						}
					}
				}

				PositionLastRouteInfraElement = i->XCoordinate; // Recording the Position of the LastRouteInfraElement which falls between Xt_1 and Xt
			}
		}
	}
}

// Function to order all the recorded events for the infrastructure elements according to a chronological sequence
void SortRecordedEventsForAllInfrastructureElements(list<InfraEvent>& ListOfAllInfraEvents) {
	if (ListOfAllInfraEvents.size() > 0) {
		for (list<InfraEvent>::iterator it = ListOfAllInfraEvents.begin(); it != ListOfAllInfraEvents.end(); it++) {
			orderListOfTrainEvents(it->RecordedEvent);
		}
	}
}


TDS::TDS() {
	blocksection_ID = "";
	connection_node.X = -1;
	node_on_switch.X = -1;
	length = -1;
	occupied = false;
	this->TracklineID = -1;
}


Section::Section() {

	start_node.ID = end_node.ID = 0; // Class Constructor
	length = 0;
	exit_speed = 0;
	total_nodes = total_arcs = 0;
	code = 270;
	state = SignalState::Green;
	withSwitchDiv = Occupied = false;
	Occup_By_Train = false;
	trackLineId = -1;
	N_ConnectedBS = 0;
	XStartSwitch = XEndSwitch = 0;
	GeoXEndNode = GeoXBegNode = 0;
	SignallingLevel = kSignallingLevelUnset;
	FirstConnectedTrackLineID = SecondConnectedTrackLineID = -1;
}

// Function to cut the block section
//  the variable part can be CutPart::End to eliminate the part from CuttingAbscissa to the End Node or CutPart::Begin to eliminate the part from the Start Node to the CuttingAbscissa
void Section::CutBlockSection(CutPart part, double CuttingAbscissa) {
	list<Arc> listarcs;
	list<Node> listnode;
	Section CutSection;
	bool IsCutValid = false;

	if ((CuttingAbscissa > this->start_node.X) && (CuttingAbscissa < this->end_node.X)) {
		IsCutValid = true;
	} else {
		EG_LOG(SimSetup, Error) << "ERROR: The Block Section " << this->ID << " cannot be cut in the inserted abscissa " << CuttingAbscissa << "\n\n";
	}
	if (IsCutValid == 1) {
		if (part == CutPart::End) {
			// Setting the beginning and end nodes and all the main attributes

			CutSection.ID = this->ID;
			CutSection.trackLineId = this->trackLineId;
			CutSection.FirstConnectedTrackLineID = this->FirstConnectedTrackLineID;
			CutSection.SecondConnectedTrackLineID = this->SecondConnectedTrackLineID;
			CutSection.exit_speed = this->exit_speed;
			CutSection.code = this->code;
			CutSection.SignallingLevel = this->SignallingLevel;
			CutSection.state = this->state;
			CutSection.Occup_By_Train = this->Occup_By_Train;
			CutSection.Occupied = this->Occupied;
			CutSection.N_ConnectedBS = this->N_ConnectedBS;
			CutSection.GeoXBegNode = this->GeoXBegNode;
			CutSection.GeoXEndNode = CuttingAbscissa * 1000;

			for (int i = 0; i < N_ConnectedBS; i++) {
				CutSection.IDConnectedBS[i] = this->IDConnectedBS[i];
			}

			// Setting the switches
			if (this->withSwitchDiv == 1) {
				if (XStartSwitch <= CuttingAbscissa) {
					CutSection.withSwitchDiv = true;
					CutSection.XStartSwitch = this->XStartSwitch;
					if (this->XEndSwitch <= CuttingAbscissa) { // The XEndSwitch can be put only if there is a XStartSwitch
						CutSection.XEndSwitch = this->XEndSwitch;
						if (CuttingAbscissa == this->XEndSwitch) {
							EG_LOG(SimSetup, Info) << "Cutting Block Section: " << this->ID << " at the ending edge of its diverging switch\n\n";
						}
					} else {
						EG_LOG(SimSetup, Warning) << "Warning: Block Section: " << this->ID << " has a diverging switch and it is being cut at a progressive which cuts out the XEndSwitch edge of the switch, please consider repositioning the final edge of this switch or the starting edge of the switch of the next block section in the route\n";
					}
				} else {
					EG_LOG(SimSetup, Warning) << "Warning: Block Section: " << this->ID << " has a diverging switch and it is being cut at a progressive which cuts out the XEndSwitch edge of the switch, please consider repositioning the final edge of this switch or the starting edge of the switch of the next block section in the route\n";
				}
			}
			// Setting The arcs
			for (int i = 0; i < this->total_arcs; i++) {
				if (this->arcs_in_signalling_block_section[i].endNode.X <= CuttingAbscissa) {
					listarcs.push_back(this->arcs_in_signalling_block_section[i]);
				} else if ((this->arcs_in_signalling_block_section[i].endNode.X > CuttingAbscissa) && (this->arcs_in_signalling_block_section[i].startNode.X < CuttingAbscissa)) {
					Arc modArc = arcs_in_signalling_block_section[i];
					Node CutEndingNode;
					CutEndingNode.X = CuttingAbscissa;
					CutEndingNode.Y = arcs_in_signalling_block_section[i].endNode.Y;
					CutEndingNode.tdsbId = virtualTdsbId;
					modArc.endNode = CutEndingNode;
					modArc.length = modArc.endNode.X - modArc.startNode.X;
					listarcs.push_back(modArc);
				}
			}

			// Transferring all the arcs to CutSection
			if (listarcs.empty() != 1) {
				for (list<Arc>::iterator it = listarcs.begin(); it != listarcs.end(); it++) {
					CutSection.arcs_in_signalling_block_section.push_back(*it);
					CutSection.total_arcs++;
				}
			}

			// Setting beginning and end nodes and length
			CutSection.start_node = this->start_node;
			// Setting TDSB features for the end Node of the last Arc
			CutSection.arcs_in_signalling_block_section[CutSection.total_arcs - 1].endNode.tdsbGeoCoordX = CutSection.arcs_in_signalling_block_section[CutSection.total_arcs - 1].endNode.X * 1000;
			CutSection.arcs_in_signalling_block_section[CutSection.total_arcs - 1].endNode.tdsbGeoCoordY = CutSection.arcs_in_signalling_block_section[CutSection.total_arcs - 1].endNode.Y * 1000;
			// Setting Characteristics for the end Node of the block section
			CutSection.end_node = CutSection.arcs_in_signalling_block_section[CutSection.total_arcs - 1].endNode;
			// Setting length of the block Section
			CutSection.length = CutSection.end_node.X - CutSection.start_node.X;

			// Setting the nodes nodelist_of_nodes_in_signalling_section
			CutSection.total_nodes = CutSection.total_arcs + 1;
			std::vector<Node> cutNodes(CutSection.total_nodes);
			// Setting the first Node
			cutNodes[0] = CutSection.start_node;
			for (int i = 0; i < CutSection.total_arcs; i++) { // Every block has at least two nodes
				cutNodes[i + 1] = CutSection.arcs_in_signalling_block_section[i].endNode;
			}
			CutSection.nodelist_of_nodes_in_signalling_section = std::make_shared<const std::vector<Node>>(std::move(cutNodes));

		}

		else if (part == CutPart::Begin) {
			// Setting all the main attributes
			CutSection.ID = this->ID;
			CutSection.trackLineId = this->trackLineId;
			CutSection.FirstConnectedTrackLineID = this->FirstConnectedTrackLineID;
			CutSection.SecondConnectedTrackLineID = this->SecondConnectedTrackLineID;
			CutSection.exit_speed = this->exit_speed;
			CutSection.code = this->code;
			CutSection.SignallingLevel = this->SignallingLevel;
			CutSection.state = this->state;
			CutSection.Occup_By_Train = this->Occup_By_Train;
			CutSection.Occupied = this->Occupied;
			CutSection.N_ConnectedBS = this->N_ConnectedBS;
			CutSection.GeoXBegNode = CuttingAbscissa * 1000;
			CutSection.GeoXEndNode = this->GeoXEndNode;

			for (int i = 0; i < N_ConnectedBS; i++) {
				CutSection.IDConnectedBS[i] = this->IDConnectedBS[i];
			}

			// Setting the switches
			if (this->withSwitchDiv == 1) {
				if (XStartSwitch >= CuttingAbscissa) {
					CutSection.withSwitchDiv = true;
					CutSection.XStartSwitch = this->XStartSwitch;
					if (CuttingAbscissa == XStartSwitch) {
						EG_LOG(SimSetup, Info) << "Cutting Block Section: " << this->ID << "at the starting edge of its diverging switch\n\n";
					}
					if (this->XEndSwitch >= CuttingAbscissa) { // The XEndSwitch can be put only if there is a XStartSwitch
						CutSection.XEndSwitch = this->XEndSwitch;
					} else {
						EG_LOG(SimSetup, Error) << "ERROR: Block Section: " << ID << " has Ending Edge of diverging switch with a progressive inferior to its Starting Egde. Problems in cutting the block section. PLease correct Switch on the infrastructure\n\n";
					}
				} else {
					EG_LOG(SimSetup, Warning) << "Warning: Block Section : " << this->ID << " has a diverging switch and it is being cut at a progressive which cuts out the XStartSwitch edge of the switch, please consider repositioning the starting edge of this switch or the final edge of the switch of the previous block section in the route\n";
				}
			}
			// Setting The arcs
			for (int i = 0; i < this->total_arcs; i++) {
				if (this->arcs_in_signalling_block_section[i].startNode.X >= CuttingAbscissa) {
					// Differently from the part in CutEnd here a further condition needs to be added because in EGTRAIN tdsbId are assigned just to end nodes of arcs. So in the case the cutting abscissa coincides with the starting Node of an Arc, such a starting Node needs to have the tdsbId of the end Node of the previous Arc if there is any previous.
					// In case the Starting Node start_node coincides with the CuttingAbscissa, does not have a TDSB ID while the end Node of the previous Arc (if the Arc is not the first (i>0)) has a tdsbId not empty
					if ((arcs_in_signalling_block_section[i].startNode.X == CuttingAbscissa) && (i > 0) && (arcs_in_signalling_block_section[i].startNode.tdsbId.empty() == 1) && (arcs_in_signalling_block_section[i - 1].endNode.tdsbId.empty() != 1)) {
						arcs_in_signalling_block_section[i].startNode = arcs_in_signalling_block_section[i - 1].endNode; // Then the Starting Node of arcs_in_signalling_block_section[i] must take tdsbId and other characteristics from the end Node of the previous Arc
					}
					listarcs.push_back(this->arcs_in_signalling_block_section[i]);
				} else if ((this->arcs_in_signalling_block_section[i].endNode.X > CuttingAbscissa) && (this->arcs_in_signalling_block_section[i].startNode.X < CuttingAbscissa)) {
					Arc modArc = arcs_in_signalling_block_section[i];
					Node CutStartingNode;
					CutStartingNode.X = CuttingAbscissa;
					CutStartingNode.Y = arcs_in_signalling_block_section[i].startNode.Y;
					CutStartingNode.tdsbId = virtualTdsbId;
					modArc.startNode = CutStartingNode;
					modArc.length = modArc.endNode.X - modArc.startNode.X;
					listarcs.push_back(modArc);
				}
			}

			// Transferring all the arcs to CutSection
			if (listarcs.empty() != 1) {
				for (list<Arc>::iterator it = listarcs.begin(); it != listarcs.end(); it++) {
					CutSection.arcs_in_signalling_block_section.push_back(*it);
					CutSection.total_arcs++;
				}
			}

			// Setting beginning and end nodes and length
			CutSection.end_node = this->end_node;

			// Setting TDSB features for the starting Node of the first Arc
			CutSection.arcs_in_signalling_block_section[0].startNode.tdsbGeoCoordX = CutSection.arcs_in_signalling_block_section[0].startNode.X * 1000;
			CutSection.arcs_in_signalling_block_section[0].startNode.tdsbGeoCoordY = CutSection.arcs_in_signalling_block_section[0].startNode.Y * 1000;
			// Setting Characteristics for the first Node of the block section
			CutSection.start_node = CutSection.arcs_in_signalling_block_section[0].startNode;
			// Setting length of the block Section
			CutSection.length = CutSection.end_node.X - CutSection.start_node.X;

			// Setting the nodes nodelist_of_nodes_in_signalling_section
			CutSection.total_nodes = CutSection.total_arcs + 1;
			std::vector<Node> cutNodes(CutSection.total_nodes);
			// Setting the first Node
			cutNodes[0] = CutSection.start_node;
			for (int i = 0; i < CutSection.total_arcs; i++) { // Every block has at least two nodes
				cutNodes[i + 1] = CutSection.arcs_in_signalling_block_section[i].endNode;
			}
			CutSection.nodelist_of_nodes_in_signalling_section = std::make_shared<const std::vector<Node>>(std::move(cutNodes));
		}
	}
	*this = CutSection;
}

// Function to reverse the block section
void Section::reverseBlockSection(const Section& blockSets, double RouteLength) {

	code = blockSets.code;
	exit_speed = blockSets.exit_speed;
	state = blockSets.state;
	withSwitchDiv = blockSets.withSwitchDiv;
	if (withSwitchDiv == 1) {
		XStartSwitch = RouteLength - blockSets.XEndSwitch; // The beginning of the switch becomes the end for A
		XEndSwitch = RouteLength - blockSets.XStartSwitch; // The end of the Switch blockSets becomes the start of Switch A
	} else {
		XStartSwitch = 0; // The beginning of the switch becomes the end for A
		XEndSwitch = 0;	  // The end of the Switch blockSets becomes the start of Switch A
	}
	ID = blockSets.ID;
	length = blockSets.length;
	total_arcs = blockSets.total_arcs;
	// Each arc below gets every member from blockSets.
	arcs_in_signalling_block_section.resize(blockSets.arcs_in_signalling_block_section.size());
	total_nodes = blockSets.total_nodes;
	N_ConnectedBS = blockSets.N_ConnectedBS;
	// The GeoCoordinate will be reversed
	GeoXBegNode = blockSets.GeoXEndNode;
	GeoXEndNode = blockSets.GeoXBegNode;
	// The trackLineId remains the same if the Block Section does not have a diverging Switch
	trackLineId = blockSets.trackLineId;
	// If instead it has a diverging switch the First and the second Connected Tracklines swap
	FirstConnectedTrackLineID = blockSets.SecondConnectedTrackLineID;
	SecondConnectedTrackLineID = blockSets.FirstConnectedTrackLineID;

	// The signalling system will remain the same
	SignallingLevel = blockSets.SignallingLevel;

	start_node = blockSets.end_node;		   // Inverting Ending Node with starting Node
	start_node.X = RouteLength - start_node.X; // Changing the position of the Node with respect to the length of the route
	end_node = blockSets.start_node;
	end_node.X = RouteLength - end_node.X; // Changing the position of the Node with respect to the length of the route
										   // Inverting the nodes of the Arc and changing the sign to the gradient
	int k = 0;
	for (int j = blockSets.total_arcs - 1; j >= 0; j--) {
		arcs_in_signalling_block_section[k].gradient = -blockSets.arcs_in_signalling_block_section[j].gradient;
		arcs_in_signalling_block_section[k].startNode = blockSets.arcs_in_signalling_block_section[j].endNode;
		arcs_in_signalling_block_section[k].startNode.X = RouteLength - arcs_in_signalling_block_section[k].startNode.X;
		arcs_in_signalling_block_section[k].endNode = blockSets.arcs_in_signalling_block_section[j].startNode;
		arcs_in_signalling_block_section[k].endNode.X = RouteLength - arcs_in_signalling_block_section[k].endNode.X;
		arcs_in_signalling_block_section[k].ID = blockSets.arcs_in_signalling_block_section[j].ID;
		arcs_in_signalling_block_section[k].sceneArcId = blockSets.arcs_in_signalling_block_section[j].sceneArcId;
		arcs_in_signalling_block_section[k].length = blockSets.arcs_in_signalling_block_section[j].length;
		arcs_in_signalling_block_section[k].curvature = blockSets.arcs_in_signalling_block_section[j].curvature;
		arcs_in_signalling_block_section[k].speedLimit = blockSets.arcs_in_signalling_block_section[j].speedLimit;
		arcs_in_signalling_block_section[k].fs = blockSets.arcs_in_signalling_block_section[j].fs;
		arcs_in_signalling_block_section[k].brakingDistance = blockSets.arcs_in_signalling_block_section[j].brakingDistance;
		arcs_in_signalling_block_section[k].speedInBraking = blockSets.arcs_in_signalling_block_section[j].speedInBraking;
		arcs_in_signalling_block_section[k].signalSpeedLimit = blockSets.arcs_in_signalling_block_section[j].signalSpeedLimit;
		k++;
	}
	// Transferring the connected signalling_block_sections
	for (int i = 0; i < N_ConnectedBS; i++) {
		IDConnectedBS[i] = blockSets.IDConnectedBS[i];
	}

	// reversing the order of the TDS in the block section
	int N_TDS = static_cast<int>(blockSets.TDS_in_block.size());
	if (N_TDS > 0) {
		list<TDS*>::const_iterator td = blockSets.TDS_in_block.end();
		td--; // pointer to the last element of the list of TDS in the block section
		for (int p = N_TDS - 1; p >= 0; p--) {
			this->TDS_in_block.push_back(*td);
			if (p > 0) {
				td--;
			}
		}
	}
}


// Function to Generate Block Sections connected by switches (it must be used in createBlockConn)
void generateConnectBlock(SimulationRun& run, const Section& BS1, const Section& BS2, const Node& N1, Node N2, Section& BS3) {
	if (N1.X < N2.X) {
		list<Node> listnode;
		list<Arc> listarc;
		// Setting initial and final nodes
		BS3.start_node = BS1.start_node;
		BS3.end_node = BS2.end_node;
		// Setting the connected TrackLines
		BS3.FirstConnectedTrackLineID = BS1.trackLineId;
		BS3.SecondConnectedTrackLineID = BS2.trackLineId;

		//
		double speed_lim_on_switch_arc = 0;

		// Identifying the speed limit to be set on the switch connection in the block section BS3
		for (int c = 0; c < run.infra.numConnections; c++) {
			const Connections& connection = run.infra.connections[c];
			if ((connection.idFirstTrackLine == BS3.FirstConnectedTrackLineID) && (connection.idSecondTrackLine == BS3.SecondConnectedTrackLineID)
				&& (connection.xFirstNode == N1.X) && (connection.xSecondNode == N2.X)) {
				speed_lim_on_switch_arc = connection.speedlimit;
				break;
			}
		}

		// Setting the first part of Block arcs
		for (int i = 0; i < BS1.total_arcs; i++) {
			if (BS1.arcs_in_signalling_block_section[i].endNode.X <= N1.X) {
				BS3.total_arcs++;
				// filling in the list of arcs belonging to BS3
				listarc.push_back(BS1.arcs_in_signalling_block_section[i]);
			}
		}
		// Setting the first part of Block nodes
		for (int i = 0; i < BS1.total_nodes; i++) {
			if ((*BS1.nodelist_of_nodes_in_signalling_section)[i].X <= N1.X) {
				BS3.total_nodes++;
				// filling in the list of nodes belonging to BS3
				listnode.push_back((*BS1.nodelist_of_nodes_in_signalling_section)[i]);
			}
		}

		// Creating the connection
		Arc Connection;
		BS3.total_arcs++;
		Connection.startNode = N1;
		Connection.endNode = N2;
		list<Arc>::iterator it;
		if (listarc.empty() != 1) { // if the Node N1 is not the first Node of the Block Section BS1
			it = listarc.end();
			it--;
			// Defining connection properties
			Connection.gradient = it->gradient;
			Connection.curvature = it->curvature;
			Connection.speedLimit = speed_lim_on_switch_arc;
			Connection.length = N2.X - N1.X;
			Connection.ID = N2.X + N1.X;
		} else { // else if the Node N1 is the first Node of the Block Section BS1
			// A section without arcs leaves the gradient and curvature of a default arc.
			if (!BS1.arcs_in_signalling_block_section.empty()) {
				Connection.gradient = BS1.arcs_in_signalling_block_section[0].gradient;
				Connection.curvature = BS1.arcs_in_signalling_block_section[0].curvature;
			}
			Connection.speedLimit = speed_lim_on_switch_arc;
			Connection.length = N2.X - N1.X;
			Connection.ID = N2.X + N1.X;
		}

		// Looking if there is any station Node of BS1 which falls in the middle between N1 and N2 which would risk not to be considered
		for (int k = 0; k < BS1.total_arcs; k++) {
			if (BS1.arcs_in_signalling_block_section[k].endNode.stationName.empty() != 1) { // if among the nodes of BS1 there is a station falling within N1.X and N2.X
				if ((BS1.arcs_in_signalling_block_section[k].endNode.X > N1.X) && (BS1.arcs_in_signalling_block_section[k].endNode.X <= N2.X)) {
					if (N2.stationName.empty() == 1) {												  // then if Node N2 is not already a station
						N2.stationName = BS1.arcs_in_signalling_block_section[k].endNode.stationName; // Push the station Node to Node N2 so that we do not lose the station point
					}
				}
			}
		}

		// adding connection to the listarc
		listarc.push_back(Connection);
		Node NConn;
		BS3.total_nodes++;
		NConn = N2;
		listnode.push_back(NConn);

		// Setting the Second part of arcs of BS3
		for (int i = 0; i < BS2.total_arcs; i++) {
			if (BS2.arcs_in_signalling_block_section[i].endNode.X > N2.X) {
				BS3.total_arcs++;
				listarc.push_back(BS2.arcs_in_signalling_block_section[i]);
			}
		}
		// Setting the second part of nodes of BS3
		for (int i = 0; i < BS2.total_nodes; i++) {
			if ((*BS2.nodelist_of_nodes_in_signalling_section)[i].X > N2.X) {
				BS3.total_nodes++;
				// filling in the list of nodes belonging to BS3
				listnode.push_back((*BS2.nodelist_of_nodes_in_signalling_section)[i]);
			}
		}

		// Defining BS3 features
		std::vector<Node> connectNodes(BS3.total_nodes);
		list<Node>::iterator itn = listnode.begin();
		for (int i = 0; i < BS3.total_nodes; i++) {
			connectNodes[i] = *itn;
			itn++;
		}
		BS3.nodelist_of_nodes_in_signalling_section = std::make_shared<const std::vector<Node>>(std::move(connectNodes));

		// BS3.total_arcs has counted these arcs.
		for (const Arc& arc : listarc)
			BS3.arcs_in_signalling_block_section.push_back(arc);
		BS3.withSwitchDiv = true; // This block contains a switch in a diverged position
		BS3.XStartSwitch = N1.X;  // The begin of the switch is the abscissa N1.X
		BS3.XEndSwitch = N2.X;	  // The end of the switch is in the abscissa N2.X
		BS3.ID = BS3.ID + BS1.ID + "-" + formatSceneSectionCoordinate(N1.X)
			+ "/" + BS2.ID + "-" + formatSceneSectionCoordinate(N2.X);
		BS3.length = BS3.end_node.X - BS3.start_node.X;
	}

	// Setting tdsbId for stations which are in BS3
	// Taking the name of Block Section BS1
	istringstream Line(BS1.ID);
	istringstream Line2(BS2.ID);
	list<string> TokenA, TokenB;
	string tok1, tok2;
	// Splitting its name in tokens separated by the charachter "@"
	int N_validTokInA = 0;
	int N_validTokInB = 0; // Number of valid tok in TokenA
	while (getline(Line, tok1, '@')) {
		if (tok1.size() > 0) {
			if ((N_validTokInA == 0) || (N_validTokInA == 2)) {
				TokenA.push_back(tok1);
			}
			N_validTokInA++; // Block Section names in list A
		}
	}

	while (getline(Line2, tok2, '@')) {
		if (tok2.size() > 0) {
			if ((N_validTokInB == 0) || (N_validTokInB == 2)) {
				TokenB.push_back(tok2);
			}
			N_validTokInB++; // Block Section names in list blockSets
		}
	}

	list<string>::iterator it = TokenA.begin(); /*pointer at the name of BS1*/
	list<string>::iterator u = TokenB.begin();	// pointer at the name of BS2
	if (BS3.total_arcs > 0) {
		for (int k = 0; k < BS3.total_arcs; k++) {
			if (BS3.arcs_in_signalling_block_section[k].endNode.stationName.empty() != 1) { // if the Node is a station so the stationName is not empty
				// Assign GeoCoordinates
				BS3.arcs_in_signalling_block_section[k].endNode.tdsbGeoCoordX = BS3.arcs_in_signalling_block_section[k].endNode.X * 1000;
				BS3.arcs_in_signalling_block_section[k].endNode.tdsbGeoCoordY = BS3.arcs_in_signalling_block_section[k].endNode.Y * 1000;
				// Assign TDSB ID, in case it does not have one already
				if (BS3.arcs_in_signalling_block_section[k].endNode.X <= N1.X) { // if the station is before or at N1, so this one will belong to BS1
					if (BS3.arcs_in_signalling_block_section[k].endNode.tdsbId.empty() == 1) {
						BS3.arcs_in_signalling_block_section[k].endNode.tdsbId = BS3.arcs_in_signalling_block_section[k].endNode.tdsbId + "@" + BS3.arcs_in_signalling_block_section[k].endNode.stationName + "-" + *it + "@";
					} else { // if the tdsbId is not empty then leave it as it is
					}
					if (BS3.arcs_in_signalling_block_section[k].endNode.X == BS3.end_node.X) { // if such a station Node coincides with the last Node of BS3 then change also the tdsbId to last Node of BS3
						BS3.end_node.tdsbId = BS3.arcs_in_signalling_block_section[k].endNode.tdsbId;
					}
				} else {																	   // if instead the Station Node has a progressive higher than N1.X then it belongs to BS2
					if (BS3.arcs_in_signalling_block_section[k].endNode.tdsbId.empty() == 1) { // if the tdsbId is empty then assign it as a TDSB on BS2
						BS3.arcs_in_signalling_block_section[k].endNode.tdsbId = BS3.arcs_in_signalling_block_section[k].endNode.tdsbId + "@" + BS3.arcs_in_signalling_block_section[k].endNode.stationName + "-" + *u + "@";
					} else { // if the tdsbId is not empty then leave as it is
					}

					if (BS3.arcs_in_signalling_block_section[k].endNode.X == BS3.end_node.X) { // if such a station Node coincides with the last Node of BS3 then change also the tdsbId to last Node of BS3
						BS3.end_node.tdsbId = BS3.arcs_in_signalling_block_section[k].endNode.tdsbId;
					}
				}
			}
		}
	}
}

// Function to Create connected block sections each time that a connection Node comes out (it must be used in setAllConnections)
void createBlockConn(SimulationRun& run, const Node& Nb, const Section& BS1, int Temp_Blocks, int n_conn) {
	int CheckBlockPresence = 0;

	if (Nb.X < Nb.connectXNode[n_conn]) {		// if the connection Node has a X higher than its X
		for (int i = 0; i < Temp_Blocks; i++) { // Search for the connected Node in the Block Section belonging to the indicated connectIdBlockSet
			if (run.infra.sections[i].trackLineId == Nb.connectIdBlockSet[n_conn]) {
				for (int j = 0; j < run.infra.sections[i].total_nodes; j++) { // Search for the connected Node
					if ((*run.infra.sections[i].nodelist_of_nodes_in_signalling_section)[j].X == Nb.connectXNode[n_conn]) {
						string BSID, OppBSID;
						const std::string N1ID = formatSceneSectionCoordinate(Nb.X);
						const std::string N2ID = formatSceneSectionCoordinate(
							(*run.infra.sections[i].nodelist_of_nodes_in_signalling_section)[j].X);
						BSID = BSID + BS1.ID + "-" + N1ID + "/" + run.infra.sections[i].ID + "-" + N2ID;
						OppBSID = OppBSID + run.infra.sections[i].ID + "-" + N2ID + "/" + BS1.ID + "-" + N1ID;

						for (int k = 0; k < Temp_Blocks; k++) {												   // search if a block section with the same ID or opposite ID is already present in the database of Block Sections
							if ((run.infra.sections[k].ID == BSID) || (run.infra.sections[k].ID == OppBSID)) { // if it is present CheckBlockPresence increases
								CheckBlockPresence++;
							}
						}
						if (CheckBlockPresence == 0) // if there is not a similar block section the new connecting block section is created
						{
							if (run.infra.numBlocks >= static_cast<int>(run.infra.sections.size())) {
								run.infra.derivedSectionsExceedPlan = true;
								return;
							}
							run.infra.numBlocks++;
							generateConnectBlock(run, BS1, run.infra.sections[i], Nb,
								(*run.infra.sections[i].nodelist_of_nodes_in_signalling_section)[j], run.infra.sections[run.infra.numBlocks - 1]);
						}
					}
				}
			}
		}
	}
}

// Function to automatically create block sections connected by switches
void setAllConnections(SimulationRun& run) {

	int Temp_Blocks = run.infra.numBlocks; // Temporary variable which takes the total number of Block without connections
	for (int i = 0; i < Temp_Blocks; i++) {
		for (int j = 0; j < run.infra.sections[i].total_nodes; j++) {
			if ((*run.infra.sections[i].nodelist_of_nodes_in_signalling_section)[j].numConnections > 0) {
				for (int n = 0; n < (*run.infra.sections[i].nodelist_of_nodes_in_signalling_section)[j].numConnections; n++) {
					createBlockConn(run, (*run.infra.sections[i].nodelist_of_nodes_in_signalling_section)[j], run.infra.sections[i], Temp_Blocks, n);
				}
			}
		}
	}
}

// This function create a list of section which have the string "input" in their ID
void setList(SimulationRun& run, const string& input, list<Section>& BSConnected) {
	for (int i = 0; i < run.infra.numBlocks; i++) {
		if (run.infra.sections[i].ID.find(input, 0) != string::npos) {
			BSConnected.push_back(run.infra.sections[i]);
		}
	}
}

// Sets the dependencies between block sections connected by switches.
void setDependenciesBetweenBlocks(SimulationRun& run) {
	for (int i = 0; i < run.infra.numBlocks; i++) {
		auto& section = run.infra.sections[i];
		const auto maxConnectedBlocks = static_cast<int>(std::size(section.IDConnectedBS));
		auto addConnection = [&](const string& id) {
			if (section.N_ConnectedBS >= maxConnectedBlocks) {
				EG_LOG(SimSetup, Error) << "ERROR: Block section " << section.ID << " has more than "
										<< maxConnectedBlocks << " connected block sections\n";
				return false;
			}
			section.IDConnectedBS[section.N_ConnectedBS++] = id;
			return true;
		};
		list<Section> BSConn_i;
		setList(run, section.ID, BSConn_i);
		list<Section>::iterator it;
		for (it = BSConn_i.begin(); it != BSConn_i.end(); it++) {
			if (it->ID != section.ID && !addConnection(it->ID))
				break;
		}
	}
}

// Function to recognize if two block sections are overlapping
bool areBlocksConnected(const Section& A, const Section& blockSets) {
	return sceneSectionsOverlap(A.ID, A.start_node.X, A.end_node.X,
		blockSets.ID, blockSets.start_node.X, blockSets.end_node.X);
}

// Function to set all Track Detection Section Boundaries and Geo Coordinates
void setTrackDetectionSectionBoundariesAndGeoCoordAtSwitchesAndStations(Section* BS, int N_BlockSections) {
	std::string name_start, name_end;
	if (N_BlockSections > 0) {
		for (int i = 0; i < N_BlockSections; i++) {
			// Taking the name of the Block Section
			istringstream Line(BS[i].ID);
			list<string> TokenA;
			string tok;
			// Splitting its name in tokens separated by the charachter "@"
			int N_validTokInA = 0; // Number of valid tok in TokenA
			while (getline(Line, tok, '@')) {
				if (tok.size() > 0) {
					if ((N_validTokInA == 0) || (N_validTokInA == 2)) {
						TokenA.push_back(tok);
					}
					N_validTokInA++; // Block Sections with A diverging Switch should have two elements in the list tok in A
				}
			}
			// if Block Section has WithDivSwitch = 0, so if it is a Block Section with no diverging switch
			if (BS[i].withSwitchDiv == 0) {
				list<string>::iterator it = TokenA.begin();

				for (int j = 0; j < BS[i].total_arcs; j++) {
					// See if the first member of the block has the initial Node to be a switch
					if (j == 0) {
						if (BS[i].arcs_in_signalling_block_section[j].startNode.numConnections > 0) {
							if (BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId.empty() != 1)
								BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId + "Point"; // Allocating the name to start_node of arcs_in_signalling_block_section
							else {
								BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId + "@Beg-" + *it + "@Point";
							}
							// Then change also the ID of the first point of the block section
							BS[i].start_node.tdsbId = BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId; // changing the name of start_node of signalling_block_sections[i]
							// Setting absolute coordinates to Node start_node of arcs_in_signalling_block_section
							BS[i].arcs_in_signalling_block_section[j].startNode.tdsbGeoCoordX = BS[i].arcs_in_signalling_block_section[j].startNode.X * 1000;
							BS[i].arcs_in_signalling_block_section[j].startNode.tdsbGeoCoordY = BS[i].arcs_in_signalling_block_section[j].startNode.Y * 1000;
							name_start = BS[i].start_node.tdsbId;
						}
						if (BS[i].arcs_in_signalling_block_section[j].endNode.numConnections > 0) {
							string NameTDSB; // Define name variables
							// In case this Node coincides with the last Node of the Block Section, then change also the ID of the last Node of the block section itself
							if (BS[i].arcs_in_signalling_block_section[j].endNode.X == BS[i].end_node.X) {
								if (BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId.empty() != 1)
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "Point"; // Changing the name of Node end_node of member
								else {
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].end_node.tdsbId + "@End-" + *it + "@Point";
								}
								BS[i].end_node.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId; // Changing also the name of Node end_node of signalling_block_sections[i]
							} else {
								const std::string pointcoord = formatSceneSectionCoordinate(BS[i].arcs_in_signalling_block_section[j].endNode.X);
								if (BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId.empty() != 1)
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "Point"; // Keep the same name if the Node already has a name and add that is a Point
								else {
									NameTDSB = NameTDSB + "@" + pointcoord + "-" + *it + "@Point";
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = NameTDSB;
								}
								name_end = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId;
							}
							// Setting Absolute Coordinates of the member Node
							BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordX = BS[i].arcs_in_signalling_block_section[j].endNode.X * 1000;
							BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordY = BS[i].arcs_in_signalling_block_section[j].endNode.Y * 1000;
						}

					} else { // if it is not the initial member of the block section
						if (BS[i].arcs_in_signalling_block_section[j].endNode.numConnections > 0) {
							string NameTDSB; // Define name variables
							// In case this Node coincides with the last Node of the Block Section, then change also the ID of the last Node of the block section itself
							if (BS[i].arcs_in_signalling_block_section[j].endNode.X == BS[i].end_node.X) {
								if (BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId.empty() != 1)
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "Point"; // Changing the name of Node end_node of member
								else {
									EG_LOG(SimSetup, Warning) << "Warning: Block " << BS[i].ID << " has End Node with no name, a name will be automatically assigned to it and need to manually check congruency in case of timetable compression\n";
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "@End-" + *it + "@Point";
								}
								BS[i].end_node.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId; // Changing also the name of Node end_node of signalling_block_sections[i]
							} else {
								const std::string pointcoord = formatSceneSectionCoordinate(BS[i].arcs_in_signalling_block_section[j].endNode.X);
								if (BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId.empty() != 1)
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "Point";
								else {
									NameTDSB = NameTDSB + "@" + pointcoord + "-" + *it + "@Point";
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = NameTDSB;
								}
							}
							// Setting Absolute Coordinates of the member Node
							BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordX = BS[i].arcs_in_signalling_block_section[j].endNode.X * 1000;
							BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordY = BS[i].arcs_in_signalling_block_section[j].endNode.Y * 1000;
						}
					}
				}
			}

			else { // if instead the block section has withSwitchDiv = true, i.e. if the block section has a diverging switch we need to set 2 TDSBs: one at the start and the other at the end of the switch
				list<string>::iterator it = TokenA.begin();
				list<string>::iterator u = TokenA.end();
				advance(u, -1);
				for (int j = 0; j < BS[i].total_arcs; j++) {
					if (j == 0) { // if the start of switch is the first Node of the Arc
						if (BS[i].arcs_in_signalling_block_section[j].startNode.X == BS[i].XStartSwitch) {
							string NameTDSB;
							const std::string pointcoord2 = formatSceneSectionCoordinate(BS[i].XEndSwitch);
							// Setting ID for start_node of arcs_in_signalling_block_section[j]
							if (BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId.empty() != 1) {
								NameTDSB = NameTDSB + BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId + "/@" + pointcoord2 + "-" + *u + "@Point-Start";
								BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId = NameTDSB;
							} else {
								EG_LOG(SimSetup, Warning) << "Warning: Block " << BS[i].ID << " has Beginning Node with no name. A name will be automatically assigned to it and need to manually check congruency in case of timetable compression\n";
								NameTDSB = NameTDSB + "@Beg-" + *it + "@/@" + pointcoord2 + "-" + *u + "@Point-Start";
								BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId = NameTDSB;
							}
							// Changing the name of signalling_block_sections[i].start_node
							BS[i].start_node.tdsbId = BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId;

							// Setting Coordinates for start_node of arcs_in_signalling_block_section [j]
							BS[i].arcs_in_signalling_block_section[j].startNode.tdsbGeoCoordX = BS[i].arcs_in_signalling_block_section[j].startNode.X * 1000;
							BS[i].arcs_in_signalling_block_section[j].startNode.tdsbGeoCoordY = BS[i].arcs_in_signalling_block_section[j].startNode.Y * 1000;
						}
						if (BS[i].arcs_in_signalling_block_section[j].startNode.numConnections > 0) {
							if ((BS[i].arcs_in_signalling_block_section[j].startNode.X != BS[i].XStartSwitch) && (BS[i].arcs_in_signalling_block_section[j].startNode.X != BS[i].XEndSwitch)) {

								if (BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId.empty() != 1) {
									BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId + "Point"; // Allocating the name to start_node of arcs_in_signalling_block_section
									EG_LOG(SimSetup, Warning) << "Warning: The initial Node of Block Section: " << BS[i].ID << "is also a switch: Changing its TDSB ID accordingly in: "
															  << BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId << "\n";
								} else {
									EG_LOG(SimSetup, Warning) << "Warning: Block " << BS[i].ID << " has Beginning Node with no name. A name will be automatically assigned to it and need to manually check congruency in case of timetable compression\n";
									if (BS[i].arcs_in_signalling_block_section[j].startNode.X < BS[i].XStartSwitch) {
										BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId + "@Beg-" + *it + "@Point"; // for nodes different from the starting one this one should have as a name @end_node.X-BlockSectionID(of *it)@Point
									} else if (BS[i].arcs_in_signalling_block_section[j].startNode.X > BS[i].XEndSwitch) {
										EG_LOG(SimSetup, Error) << "ERROR: in Block Section" << BS[i].ID << " the starting Node has a position that goes after the end of the Switch\n"; // for nodes different from the starting one this one should have as a name @end_node.X-BlockSectionID(of *u)@Point

									} else if ((BS[i].arcs_in_signalling_block_section[j].startNode.X > BS[i].XStartSwitch) && (BS[i].arcs_in_signalling_block_section[j].startNode.X < BS[i].XEndSwitch)) {
										EG_LOG(SimSetup, Error) << "ERROR: in Block Section" << BS[i].ID << " the starting Node has a position in between the start and the end of the switch\n"; // for nodes different from the starting one this one should have as a name @end_node.X-BlockSectionID(of *u)@Point
									}
								}
								// Then change also the ID of the first point of the block section
								BS[i].start_node.tdsbId = BS[i].arcs_in_signalling_block_section[j].startNode.tdsbId; // changing the name of start_node of signalling_block_sections[i]
																													  // Setting absolute coordinates to Node start_node of arcs_in_signalling_block_section
								BS[i].arcs_in_signalling_block_section[j].startNode.tdsbGeoCoordX = BS[i].arcs_in_signalling_block_section[j].startNode.X * 1000;
								BS[i].arcs_in_signalling_block_section[j].startNode.tdsbGeoCoordY = BS[i].arcs_in_signalling_block_section[j].startNode.Y * 1000;
							}
						}
					}
					// Now look just at the end nodes of the arcs
					if (BS[i].arcs_in_signalling_block_section[j].endNode.X == BS[i].XStartSwitch) {
						string NameTDSB;
						bool NoNameOfNode = false; // NoNameOfNode becomes true when the Node has not already a name
						const std::string pointcoord1 = formatSceneSectionCoordinate(BS[i].XStartSwitch);
						const std::string pointcoord2 = formatSceneSectionCoordinate(BS[i].XEndSwitch);
						// Setting ID for end_node of arcs_in_signalling_block_section[j]
						if (BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId.empty() != 1)
							NameTDSB = NameTDSB + BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "/@" + pointcoord2 + "-" + *u + "@Point-Start";
						else {
							NoNameOfNode = true;
							NameTDSB = NameTDSB + "@" + pointcoord1 + "-" + *it + "@/@" + pointcoord2 + "-" + *u + "@Point-Start";
						}
						BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = NameTDSB;
						// if this corresponds to the last Node of signalling_block_sections[i]
						if (BS[i].arcs_in_signalling_block_section[j].endNode.X == BS[i].end_node.X) { // change also the name of the last Node
							EG_LOG(SimSetup, Warning) << "Warning: Check correctness of Block Section:" << BS[i].ID << " its ending Node is the start of the switch on the same block section\n\n";
							if (NoNameOfNode == 1) {
								NameTDSB = NameTDSB + "@End-" + *it + "@/@" + pointcoord2 + "-" + *u + "@Point-Start";
								BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = NameTDSB;
							} else { // the name of the block section is one of the names given in the else condition just above this
							}

							BS[i].end_node.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId; // Change the name of the TDSB of the last Node end_node of signalling_block_sections[i]: signalling_block_sections[i].end_node.tdsbId
						}

						// Setting Coordinates
						BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordX = BS[i].arcs_in_signalling_block_section[j].endNode.X * 1000;
						BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordY = BS[i].arcs_in_signalling_block_section[j].endNode.Y * 1000;

					}

					else if (BS[i].arcs_in_signalling_block_section[j].endNode.X == BS[i].XEndSwitch) {
						string NameTDSB;
						bool NoNameOfNode = false; // NoNameOfNode becomes true when the Node has not already a name
						const std::string pointcoord1 = formatSceneSectionCoordinate(BS[i].XStartSwitch);
						const std::string pointcoord2 = formatSceneSectionCoordinate(BS[i].XEndSwitch);
						// Setting ID for end_node of arcs_in_signalling_block_section[j]
						if (BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId.empty() != 1) {
							NameTDSB = NameTDSB + "@" + pointcoord1 + "-" + *it + "@/" + BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "Point-End";
						} else {
							NoNameOfNode = true;
							NameTDSB = NameTDSB + "@" + pointcoord1 + "-" + *it + "@/@" + pointcoord2 + "-" + *u + "@Point-End";
						}
						BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = NameTDSB;
						// if this corresponds to the last Node of signalling_block_sections[i]
						if (BS[i].arcs_in_signalling_block_section[j].endNode.X == BS[i].end_node.X) { // change also the name of the last Node
							if (NoNameOfNode == 1) {
								NameTDSB = NameTDSB + "@" + pointcoord1 + "-" + *it + "@/@End-" + *u + "@Point-End";
								BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = NameTDSB;
							} else { // the name of the block section is one of the names given in the else condition just above this
							}

							BS[i].end_node.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId;
						}

						// Setting Coordinates
						BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordX = BS[i].arcs_in_signalling_block_section[j].endNode.X * 1000;
						BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordY = BS[i].arcs_in_signalling_block_section[j].endNode.Y * 1000;
					}

					if (BS[i].arcs_in_signalling_block_section[j].endNode.numConnections > 0) {
						if ((BS[i].arcs_in_signalling_block_section[j].endNode.X != BS[i].XStartSwitch) && (BS[i].arcs_in_signalling_block_section[j].endNode.X != BS[i].XEndSwitch)) {
							string NameTDSB;
							bool NoNameOfNode = false; // NoNameOfNode becomes true when the Node has not already a name

							const std::string pointcoord = formatSceneSectionCoordinate(BS[i].arcs_in_signalling_block_section[j].endNode.X);

							if (BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId.empty() != 1)
								BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "Point"; // Allocating the name to start_node of arcs_in_signalling_block_section
							else {
								NoNameOfNode = true; // Setting NoName to true since the Node does not have any name of the TDSB ID

								if (BS[i].arcs_in_signalling_block_section[j].endNode.X < BS[i].XStartSwitch) {
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "@" + pointcoord + "-" + *it + "@Point"; // Assigning TDSB ID as @end_node.X-BlockSectionID(of *it)@Point
								} else if (BS[i].arcs_in_signalling_block_section[j].endNode.X > BS[i].XEndSwitch) {
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "@" + pointcoord + "-" + *u + "@Point"; // Assigning TDSB ID as @end_node.X-BlockSectionID(of *u)@Point

								} else if ((BS[i].arcs_in_signalling_block_section[j].endNode.X > BS[i].XStartSwitch) && (BS[i].arcs_in_signalling_block_section[j].endNode.X < BS[i].XEndSwitch)) {
									EG_LOG(SimSetup, Warning) << "WARNING: in Block Section" << BS[i].ID << " Node at position: " << BS[i].arcs_in_signalling_block_section[j].endNode.X << " is a switch defined in between the start (XStartSwitch) and the end (XEndSwitch) of the diverging switch. A name will be automatically assigned to it\n"; // for nodes different from the starting one this one should have as a name @end_node.X-BlockSectionID(of *u)@Point
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId + "@" + pointcoord + "-" + *u + "@Point";																																						// here it is assumed that the Node is part of the second block section *u connected by the diverging switch of block Section signalling_block_sections[i]
								}
							}
							// if this corresponds to the last Node of signalling_block_sections[i]
							if (BS[i].arcs_in_signalling_block_section[j].endNode.X == BS[i].end_node.X) { // change also the name of the last Node
								if (NoNameOfNode == 1) {
									NameTDSB = "@End-" + *u + "@Point";
									BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId = NameTDSB;
								} else { // the name of the block section is one of the names given in the else condition just above this
								}

								BS[i].end_node.tdsbId = BS[i].arcs_in_signalling_block_section[j].endNode.tdsbId;
							}
							// Setting Coordinates
							BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordX = BS[i].arcs_in_signalling_block_section[j].endNode.X * 1000;
							BS[i].arcs_in_signalling_block_section[j].endNode.tdsbGeoCoordY = BS[i].arcs_in_signalling_block_section[j].endNode.Y * 1000;
						}
					}
				}
			}
		}
	}
}

// Function to create TDSs
// the function takes as input the list of block sections, their numbers, the number of TDS in which the straight blocks (i.e. those not connected to any diverging switch) will be split into and the list of TDS in the infrastructure
void createTds(Section* Blocks, int N_Blocks, int N_TDS_On_Straight_Blocks, list<TDS>& ALL_TDS) {
	for (int i = 0; i < N_Blocks; i++) {
		// Defining TDS first for all the block sections having connection with a Diverging switch. Those block sections will by default split into two parts
		// with a TDS joint set in the middle of the switch
		if (Blocks[i].withSwitchDiv == 1) {
			// Tokenize the name of the block section
			// You should use teh name of teh first block section to give the name to TDS
			string BlockName;
			BlockName = Blocks[i].ID;
			istringstream Line(BlockName);
			list<string> TokenA;
			string tok;

			string IDFirstBlock, IDSecondBlock;

			while (getline(Line, tok, '@')) {
				if (tok.size() > 0)
					TokenA.push_back(tok);
			}

			list<string>::iterator t = TokenA.begin();
			IDFirstBlock = *t;
			// Introducing TDS in the Block sections with switches
			TDS TDS1, TDS2;
			list<TDS>::iterator TDS1Pointer, TDS2Pointer;

			TDS1.ID = "TDS_1@" + IDFirstBlock;
			// Defining the name of second TDS for the second part of the block section with the diverging switch
			advance(t, 2); // Advancing the iterator t to get the ID of teh second block section connected
			IDSecondBlock = *t;
			TDS2.ID = "TDS_2@" + IDSecondBlock;

			// Defining nodes for TDS1 on the first part of the block section
			TDS1.start_node = Blocks[i].start_node;
			for (int k = 0; k < Blocks[i].total_arcs; k++) {
				if (Blocks[i].arcs_in_signalling_block_section[k].endNode.X == Blocks[i].XStartSwitch) {
					TDS1.connection_node = Blocks[i].arcs_in_signalling_block_section[k].endNode;
					break;
				}
			}
			// Defining end of first TDS on the mid point of the switch
			TDS1.node_on_switch.X = Blocks[i].XStartSwitch + (Blocks[i].XEndSwitch - Blocks[i].XStartSwitch) / 2;
			TDS1.node_on_switch.tdsbId = "Mid_Switch_" + TDS1.ID + "/" + TDS2.ID;
			TDS1.node_on_switch.tdsbGeoCoordX = TDS1.node_on_switch.X * 1000;

			// Defining the nodes for the second TDS on the second part of the block with diverging switch
			TDS2.end_node = Blocks[i].end_node;
			// Putting as connection Node of the TDS the end of the switch
			for (int k = 0; k < Blocks[i].total_arcs; k++) {
				if (Blocks[i].arcs_in_signalling_block_section[k].endNode.X == Blocks[i].XEndSwitch) {
					TDS2.connection_node = Blocks[i].arcs_in_signalling_block_section[k].endNode;
					break;
				}
			}
			// Defining Node on switch for the second TDS on the mid point of the switch
			// That Node is equal to the Node on switch of TDS1
			TDS2.node_on_switch = TDS1.node_on_switch;

			// Defining other two TD sections on the straight blocks which are connected in this block with diverging switch
			TDS TDS3, TDS4;
			list<TDS>::iterator TDS3Pointer, TDS4Pointer;

			bool IsFirstBlockFound = false, IsSecondBlockFound = false;

			// Redefining IDFirstBlock and IDSecondBlock to add "@" at teh beginning and the end of the name
			string FullIDFirstBlock, FullIDSecondBlock;
			FullIDFirstBlock = "@" + IDFirstBlock + "@";
			FullIDSecondBlock = "@" + IDSecondBlock + "@";

			// Defining the Node of the TDS on the straight block sections which are connected by the diverging switch
			for (int z = 0; z < N_Blocks; z++) {
				// Defining the second TDS on the first connected straight block section
				if (Blocks[z].ID == FullIDFirstBlock) {
					TDS1.end_node.X = TDS1.node_on_switch.X;

					TDS1.end_node.tdsbId = "End_" + TDS1.ID;
					TDS1.end_node.tdsbGeoCoordX = TDS1.end_node.X * 1000;
					TDS1.TracklineID = Blocks[z].trackLineId;
					TDS1.length = TDS1.end_node.X - TDS1.start_node.X;

					// Defining TDS3 which is the end TDS of the first connected straight block section
					TDS3.ID = "TDS_2@" + IDFirstBlock;
					TDS3.start_node = TDS1.end_node;
					TDS3.end_node = Blocks[z].end_node;

					TDS3.TracklineID = Blocks[z].trackLineId;
					TDS3.length = TDS3.end_node.X - TDS3.start_node.X;

					// Allocate the produced TDS in the list of ALL_TDS
					ALL_TDS.push_back(TDS1);

					TDS1Pointer = ALL_TDS.end();
					TDS1Pointer--;
					Blocks[z].TDS_in_block.push_back(&(*TDS1Pointer));

					ALL_TDS.push_back(TDS3);

					TDS3Pointer = ALL_TDS.end();
					TDS3Pointer--;

					// Specifying belonging of TDS to first connected straight block section

					Blocks[z].TDS_in_block.push_back(&(*TDS3Pointer));

					IsFirstBlockFound = true;
				}

				if (Blocks[z].ID == FullIDSecondBlock) {
					// Defining TDS4 which is the first TDS of the second connected straight block section
					TDS4.ID = "TDS_1@" + IDSecondBlock;
					TDS4.start_node = Blocks[z].start_node;
					TDS4.end_node.X = TDS2.node_on_switch.X;
					TDS4.end_node.tdsbId = "End_" + TDS4.ID;
					TDS4.end_node.tdsbGeoCoordX = TDS4.end_node.X * 1000;

					TDS4.TracklineID = Blocks[z].trackLineId;
					TDS4.length = TDS4.end_node.X - TDS4.start_node.X;

					// Defining the start Node of the second TDS on the second cnnected straight block section
					TDS2.start_node = TDS4.end_node;

					TDS2.TracklineID = Blocks[z].trackLineId;
					TDS2.length = TDS2.end_node.X - TDS2.start_node.X;

					// Allocate the produced TDS in the list of ALL_TDS
					ALL_TDS.push_back(TDS4);

					TDS4Pointer = ALL_TDS.end();
					TDS4Pointer--;
					Blocks[z].TDS_in_block.push_back(&(*TDS4Pointer));

					ALL_TDS.push_back(TDS2);

					TDS2Pointer = ALL_TDS.end();
					TDS2Pointer--;

					// Specifying belonging of TDS to first connected straight block section
					Blocks[z].TDS_in_block.push_back(&(*TDS2Pointer));

					IsSecondBlockFound = true;
				}

				if ((IsFirstBlockFound == 1) && (IsSecondBlockFound == 1)) {
					break; // if both the firdt and the second straight block sections are found then break the for loop on the block sections
				}
			}

			// Specifying belonging of TDS to block section with diverging switch
			if (IsFirstBlockFound)
				Blocks[i].TDS_in_block.push_back(&(*TDS1Pointer));
			if (IsSecondBlockFound)
				Blocks[i].TDS_in_block.push_back(&(*TDS2Pointer));
		}
	}
	// Now setting the TDS for all the block sections which are left, i.e. those which are not connected to any diverging switch

	for (int i = 0; i < N_Blocks; i++) {
		// If the block section has not a diverging switch or not one of those sections connected by a switch (which in this part of the code means those sections for which a list of TDS is still empty)
		// Then we can divide the section in as many TDS that are desired / necessary
		// The number of TDS in which we would like to split the block section should be given as an input to the function
		// The edge/border of a TDS should not overlap with switches or stopping boards at stations or other infrastructure elements different than simple edges of arcs denoting changes in speed limit or gradient or curvature radii
		if ((Blocks[i].withSwitchDiv == 0) && (Blocks[i].TDS_in_block.empty() == 1)) {

			// Getting the name of the block section
			string BlockName;
			BlockName = Blocks[i].ID;
			istringstream Line(BlockName);
			list<string> TokenA;
			string tok;

			string IDBlock;

			while (getline(Line, tok, '@')) {
				if (tok.size() > 0)
					TokenA.push_back(tok);
			}

			list<string>::iterator t = TokenA.begin();
			IDBlock = *t;

			TDS TDSset[20]; // Creating an array of 20 TDS. The number 20 should suffice for any case study as a block sction could at max have 4 to 5 TDS sections

			// Defining an equal length for each TDS in the block
			double TDS_Equi_Length = Blocks[i].length / N_TDS_On_Straight_Blocks;

			// defining the first TDS on the block
			TDSset[0].ID = "TDS_1@" + IDBlock;
			TDSset[0].start_node = Blocks[i].start_node;
			TDSset[0].end_node.X = TDSset[0].start_node.X + TDS_Equi_Length;
			TDSset[0].end_node.tdsbGeoCoordX = TDSset[0].end_node.X * 1000;
			TDSset[0].end_node.tdsbId = "End_" + TDSset[0].ID;
			TDSset[0].TracklineID = Blocks[i].trackLineId;
			TDSset[0].length = TDSset[0].end_node.X - TDSset[0].start_node.X;

			// if N_TDS_On_Straight_Blocks =1 then we need to put that the last Node of the TDS is actually the last Node of the block section
			if (N_TDS_On_Straight_Blocks == 1) {
				TDSset[0].end_node = Blocks[i].end_node;
				TDSset[0].length = TDSset[0].end_node.X - TDSset[0].start_node.X;

			}

			// If there are more than 1 TDS in a block then initialise all the TDS
			else if (N_TDS_On_Straight_Blocks > 1) {

				for (int d = 1; d < N_TDS_On_Straight_Blocks; d++) {
					TDSset[d].ID = "TDS_" + to_string((d + 1)) + "@" + IDBlock;

					TDSset[d].start_node = TDSset[d - 1].end_node;

					TDSset[d].end_node.X = TDSset[d].start_node.X + TDS_Equi_Length;
					TDSset[d].end_node.tdsbGeoCoordX = TDSset[d].end_node.X * 1000;
					TDSset[d].end_node.tdsbId = "End_" + TDSset[d].ID;

					// in case the TDS is the last of the block section then its end Node should coincide with the end Node of the block section.
					if (d == N_TDS_On_Straight_Blocks - 1) {
						TDSset[d].end_node = Blocks[i].end_node;
					}

					TDSset[d].TracklineID = Blocks[i].trackLineId;
					TDSset[d].length = TDSset[d].end_node.X - TDSset[d].start_node.X;
				}
			}

			// Allocating the TDS in the block section and in the list of all TDS
			for (int k = 0; k < N_TDS_On_Straight_Blocks; k++) {

				ALL_TDS.push_back(TDSset[k]);

				list<TDS>::iterator P = ALL_TDS.end();
				P--;

				Blocks[i].TDS_in_block.push_back(&(*P));
			}
		}
	}
}

// Function to set GeoCoordinates to all the Block Sections
void setGeoCoordinates(Section* BS, int N_BS) {
	for (int i = 0; i < N_BS; i++) {
		BS[i].GeoXBegNode = BS[i].start_node.X * 1000;
		BS[i].GeoXEndNode = BS[i].end_node.X * 1000;
	}
}


Route::Route() {
	ID = kNoneId;
	N_Block_Sections = 0;
	x_of_start_node = 0;
	x_of_end_node = 0;
	reversed_direction = false;
	OriginalRefReversedRoute = -1;
	// The list of Infrastructure Elements is empty by default.

	corridor = 'A'; // default corridor
	diffRegionsJumpX = {0, 0};
}

namespace {

// The infrastructure element of section BS at node, at the position of node and of its track detection section border, and
// at its station.
InfraElement infraElementAtNode(const Section& BS, const Node& node) {
	InfraElement element;
	element.ID = node.tdsbId;
	element.SectionID = BS.ID;
	element.XCoordinate = node.X * 1000;
	element.YCoordinate = node.Y * 1000;
	element.GeoXCoord = node.tdsbGeoCoordX;
	element.GeoYCoord = node.tdsbGeoCoordY;
	if (node.stationName.empty() != 1) {
		element.isStation = true;
		element.stationName = node.stationName;
	}
	return element;
}

// Marks element, at node of BS with connections, as a switch. Its name is its ID, or at an edge of the diverging switch of BS
// "@<edge>@Point" with the edge that the tdsbId of node names. False when such a tdsbId does not have the four parts of the
// name of a diverging switch edge.
bool setSwitchOfInfraElement(const Section& BS, const Node& node, InfraElement& element) {
	element.IsSwitch = true;
	if (BS.withSwitchDiv == 1) {
		if ((node.X == BS.XStartSwitch) || (node.X == BS.XEndSwitch)) {
			element.withSwitchDiv = true;

			// Setting the name of the Switch
			istringstream Line(node.tdsbId);
			list<string> TokenA;
			string tok;
			// Splitting its name in tokens separated by the charachter "@"
			while (getline(Line, tok, '@')) {
				if (tok.size() > 0) {
					TokenA.push_back(tok);
				}
			}
			if (TokenA.size() == 4) { // if the name of the deviating switch has at least for characters divided by the symbol @
				list<string>::iterator FirstSwitchName, SecondSwitchName, SwitchPosition;
				SwitchPosition = TokenA.end();
				SwitchPosition--; // SwitchPosition identifies if the edge of the diverging switch is a Point-Start or a Poiunt-End
				SecondSwitchName = TokenA.end();
				advance(SecondSwitchName, -2);	  // This one represents the name of the second edge of the diverging switch
				FirstSwitchName = TokenA.begin(); // This is the name of the first edge of the diverging switch
				if (*SwitchPosition == "Point-End") {
					string SWName;
					SWName = SWName + "@" + *SecondSwitchName + "@Point";
					element.SwitchName = SWName;
				} else if (*SwitchPosition == "Point-Start") {
					string SWName;
					SWName = SWName + "@" + *FirstSwitchName + "@Point";
					element.SwitchName = SWName;
				}
			} else {
				return false;
			}
		} else {
			element.SwitchName = element.ID; // if the switch is on a Block Section with a Diverging Switch but theis switch is different from the diverging switch then assign its ID to its SwitchName
		}
	} else {
		element.SwitchName = element.ID; // if the switch is not diverging its ID coincides with the SwitchName
	}
	return true;
}

// Appends element to elements unless one with the same ID or at the same position is there.
void addInfraElementOnce(list<InfraElement>& elements, const InfraElement& element) {
	for (const InfraElement& other : elements)
		if ((element.ID == other.ID) || (element.GeoXCoord == other.GeoXCoord)) // if they have the same ID or the same position
			return;
	elements.push_back(element);
}

// Connects the two edges of the diverging switch among elements to each other.
void connectDivergingSwitchEdges(list<InfraElement>& elements) {
	for (list<InfraElement>::iterator t = elements.begin(); t != elements.end(); t++) {
		if (t->withSwitchDiv == 1) { // if this is an edge of a diverging switch find the other one and connect their name reciprocally
			for (list<InfraElement>::iterator u = elements.begin(); u != elements.end(); u++) {
				if ((u->withSwitchDiv == 1) && (u->ID != t->ID)) { // if u is the edge of a diverging switch and it is different from the other edge t, then assign the connect point of t to u and of u to t
					t->ConnectedPoint = u->ID;
					t->XConnectedPoint = u->XCoordinate;
				}
			}
		}
	}
}

} // namespace

//  Here I need to define the function to initialise the list of InfraElements the function will be called Set_ListOFInfrastructureElements(Section signalling_block_sections)
// It is important that in such a function any infrastructure element has also the name of the block section ID the element belongs to, this is useful then when computing train blocking times block by block
void Route::setListInfrastructureElementsForRoute(const Section& BS) {
	list<InfraElement> TEMP_ElementList; // TEMP_ElementList is a temporary List where we collect all the infrastructure elements within a given block section

	if (BS.start_node.tdsbId.empty() != 1) { // if the TDSB of the starting Node of signalling_block_sections is not empty then use it as infra element
		InfraElement TEMP_Elem = infraElementAtNode(BS, BS.start_node);
		TEMP_Elem.IsTrackDetSecBorder = true;
		if (BS.start_node.numConnections > 0) {
			TEMP_Elem.SwitchName = BS.start_node.tdsbId;
			if (!setSwitchOfInfraElement(BS, BS.start_node, TEMP_Elem)) {
				EG_LOG(SimSetup, Warning) << "Warning: Switch at starting Node: " << BS.start_node.tdsbId << " on Block Section " << BS.ID << "for Route " << this->ID << " that has reversed = " << this->reversed_direction << " is a diverging switch with less than 4 characters in its name. Please check why...\n";
			}
		}

		// Increase the locations of 1 element if it is not already in the list
		addInfraElementOnce(TEMP_ElementList, TEMP_Elem);
	}

	// Now Add other TDSB at station platforms and switches
	for (int m = 0; m < BS.total_arcs; m++) {
		const Arc& arc = BS.arcs_in_signalling_block_section[m];
		if (this->reversed_direction == 0) {
			// The arcs of block sections belonging to Routes that are not reversed have the stationName and points in the end_node of some of their Arc
			if ((arc.endNode.tdsbId.empty() != 1) && (arc.endNode.tdsbGeoCoordX != -1)) {
				InfraElement TEMP_Elem = infraElementAtNode(BS, arc.endNode);

				// Setting the infra Element as a Track Detection Section Border is this if the last Node of the Block Section
				if (arc.endNode.X == BS.end_node.X) {
					TEMP_Elem.IsTrackDetSecBorder = true;
				}

				if ((arc.endNode.numConnections > 0) && !setSwitchOfInfraElement(BS, arc.endNode, TEMP_Elem)) {
					EG_LOG(SimSetup, Warning) << "Warning: Switch at end of one of the arcs: " << arc.endNode.tdsbId << " on Block Section " << BS.ID << "for Route" << this->ID << "that has reversed = " << this->reversed_direction << " is a diverging switch with less than 4 characters in its name. Please check why...\n";
				}

				// Increase the locations of 1 element if it is not already in the list
				addInfraElementOnce(TEMP_ElementList, TEMP_Elem);
			}
		}

		if (this->reversed_direction == 1) {
			// The arcs of block sections belonging to Routes that are reversed have the stationName in the start_node of some of their Arc
			if ((arc.startNode.tdsbId.empty() != 1) && (arc.startNode.tdsbGeoCoordX != -1)) {
				InfraElement TEMP_Elem = infraElementAtNode(BS, arc.startNode);

				// Setting the infra Element as a Track Detection Section Border is this if the last Node of the Block Section
				if (arc.startNode.X == BS.start_node.X) {
					TEMP_Elem.IsTrackDetSecBorder = true;
				}

				if ((arc.startNode.numConnections > 0) && !setSwitchOfInfraElement(BS, arc.startNode, TEMP_Elem)) {
					EG_LOG(SimSetup, Warning) << "Warning: Switch at one of the beginning nodes: " << arc.startNode.tdsbId << " on Block Section " << BS.ID << "for Route" << this->ID << "that has reversed = " << this->reversed_direction << " is a diverging switch with less than 4 characters in its name. Please check why...\n";
				}

				// Increase the locations of 1 element if it is not already in the list
				addInfraElementOnce(TEMP_ElementList, TEMP_Elem);
			}
		}
	}

	// Do the same thing for the end TDSB
	if (BS.end_node.tdsbId.empty() != 1) {
		InfraElement TEMP_Elem = infraElementAtNode(BS, BS.end_node);
		TEMP_Elem.IsTrackDetSecBorder = true;
		if ((BS.end_node.numConnections > 0) && !setSwitchOfInfraElement(BS, BS.end_node, TEMP_Elem)) {
			EG_LOG(SimSetup, Warning) << "Warning: Switch at ending Node: " << BS.end_node.tdsbId << " on Block Section " << BS.ID << "for Route" << this->ID << "that has reversed = " << this->reversed_direction << " is a diverging switch with less than 4 characters in its name. Please check why...\n";
		}

		// Increase the locations of 1 element if it is not already in the list
		addInfraElementOnce(TEMP_ElementList, TEMP_Elem);
	}

	// Defining connected points to InfraElement which are the start and End Point of the same diverging switch
	if (BS.withSwitchDiv == 1) { // if block Section signalling_block_sections has a diverging switch
		connectDivergingSwitchEdges(TEMP_ElementList);
	}
	// Defining the FinalLocationList
	for (list<InfraElement>::iterator y = TEMP_ElementList.begin(); y != TEMP_ElementList.end(); y++) {
		bool IsAlreadyInRouteInfaElem = false;
		if (this->InfrastructureElements.size() > 0) {
			for (list<InfraElement>::iterator h = this->InfrastructureElements.begin(); h != this->InfrastructureElements.end(); h++) {
				if ((y->IsSwitch == 1) && (y->withSwitchDiv == 1)) { // if y in the list of TEMP Elem is a diverging switch
																	 // IsAlready There becomes true only if two switches have the same ID, switch name, geopositionX and if they are connected to the same switch edge. In case even one of this conditions is not true then the Node shall be included
					if ((y->ID == h->ID) && (y->SwitchName == h->SwitchName) && (y->ConnectedPoint == h->ConnectedPoint) && (y->GeoXCoord == h->GeoXCoord)) {
						IsAlreadyInRouteInfaElem = true;
						break;
					}
				} else { // For all the other elements which are not diverging switches IsAlreadyInRouteInfraElement becoems true when the elements have the same ID or the same position
					if ((y->ID == h->ID) || (y->GeoXCoord == h->GeoXCoord)) {
						IsAlreadyInRouteInfaElem = true;
						break; // break the for loop over the infrastructure elements
					}
				}
			}
		} else { // if the Infrastructure elements is empty then leave the bool IsAlreadyInBlockTime to its false value
		}

		// Only if the element y is not already in the Infrastructure Elements List of this Route then add it to the InfrastructureElements list
		if (IsAlreadyInRouteInfaElem == 0) {
			this->InfrastructureElements.push_back(*y);
		}
	}
}

// Function to identify ending edges of diverging switches which concide with the beginning of other diverging switches on the same route, so if it happens something like in the picture  o-----oo----o (where dotted lines represent diverging switches)
void Route::identifyEndingEdgeOfDivSwitchesWhichAreStartingOfADivSwitch(list<InfraElement>& RouteInfrastructureElements) {
	for (list<InfraElement>::iterator it = RouteInfrastructureElements.begin(); it != RouteInfrastructureElements.end(); it++) {
		if ((it->IsSwitch == 1) && (it->withSwitchDiv == 1)) {
			for (list<InfraElement>::iterator u = RouteInfrastructureElements.begin(); u != RouteInfrastructureElements.end(); u++) {
				if ((u->IsSwitch == 1) && (u->withSwitchDiv == 1)) {
					if ((u->XCoordinate == it->XCoordinate) && (u->SwitchName == it->SwitchName) && (u->ConnectedPoint != it->ConnectedPoint)) { // if it and u are the same Diverging Switch Point but they are connected to two different Points in the infrastructure, then this means that the End of Switch "it" is the beginning of another diverging switch
						it->isEndOfDivSwitchStartOfADivSwitch = true;
						break; // you can then break the for loop of u over the RouteInfrastructureElements
					}
				}
			}
		}
	}
}

void Route::createRouteFromBlockIds(SimulationRun& run, const std::vector<std::string>& blockIds, int direction) {
	// Reset scalar/list state in place.
	ID = kNoneId;
	N_Block_Sections = 0;
	sequence_of_block_sections.clear();
	x_of_start_node = 0;
	x_of_end_node = 0;
	reversed_direction = false;
	OriginalRefReversedRoute = -1;
	InfrastructureElements.clear();
	corridor = 'A';
	diffRegionsJumpX = {0, 0};
	diffRegionsJumpX2 = {0, 0};

	list<Section> BlockList;
	for (const std::string& blockId : blockIds) {
		for (int i = 0; i < run.infra.numBlocks; i++) {
			if (run.infra.sections[i].ID == blockId
				|| (blockId.find('/') == std::string::npos
					&& run.infra.sections[i].ID == "@" + blockId + "@")) {
				BlockList.push_back(run.infra.sections[i]);
				break;
			}
		}
	}

	// The builder refuses a route of more than RuntimeLimits::kNativeMaxRouteBlocks sections before it creates the routes, so a
	// longer route is an error of the caller.
	if (BlockList.size() > RuntimeLimits::kNativeMaxRouteBlocks)
		throw std::logic_error("Route " + BlockList.front().ID + "->" + BlockList.back().ID + " has "
			+ std::to_string(BlockList.size()) + " sections, more than the "
			+ std::to_string(RuntimeLimits::kNativeMaxRouteBlocks) + " a route holds");
	N_Block_Sections = (int)BlockList.size();
	if (N_Block_Sections == 0)
		return;
	// The reversed list below has the same length, so the vector keeps N_Block_Sections elements.
	sequence_of_block_sections.resize(N_Block_Sections);

	// Checking if Blocks must be ordered progressively or in reverse order.
	list<Section>::iterator start, final;
	start = BlockList.begin();
	final = BlockList.end();
	final--;

	const bool forward = direction > 0
		|| (direction == 0 && (BlockList.size() == 1 || start->start_node.X < final->start_node.X));
	if (forward) {
		list<Section>::iterator it = BlockList.begin();

		if (BlockList.empty() != 1) {
			for (int i = 0; i < N_Block_Sections; i++) {
				if (i < N_Block_Sections - 1) {
					list<Section>::iterator p = it;
					p++;
					bool AreBlocksOverlapped = areBlocksConnected(*it, *p);
					if ((AreBlocksOverlapped == 1) && (it->withSwitchDiv == 1) && (p->withSwitchDiv == 1)) {
						double CuttingPosition = 0;
						CuttingPosition = (p->XStartSwitch - it->XEndSwitch) / 2 + it->XEndSwitch;
						it->CutBlockSection(CutPart::End, CuttingPosition);
						p->CutBlockSection(CutPart::Begin, CuttingPosition);
					}
				}
				sequence_of_block_sections[i] = *it;
				this->setListInfrastructureElementsForRoute(sequence_of_block_sections[i]);

				it++;
			}
		}
	} else {
		reversed_direction = true;
		list<Section> TEMPBlockList;
		list<Section>::iterator q = BlockList.begin();
		OriginalRefReversedRoute = q->end_node.X * 1000;
		list<Section>::iterator LastElement = BlockList.end();
		LastElement--;
		double TotalRouteLength = q->end_node.X;

		while (q != BlockList.end()) {
			if (q != LastElement) {
				list<Section>::iterator p = q;
				p++;
				bool AreBlocksOverlapped = areBlocksConnected(*q, *p);
				if ((AreBlocksOverlapped == 1) && (q->withSwitchDiv == 1) && (p->withSwitchDiv == 1)) {
					double CuttingPosition = 0;
					CuttingPosition = (q->XStartSwitch - p->XEndSwitch) / 2 + p->XEndSwitch;
					q->CutBlockSection(CutPart::Begin, CuttingPosition);
					p->CutBlockSection(CutPart::End, CuttingPosition);
				}
			}

			Section ReversedBlock;
			ReversedBlock.reverseBlockSection(*q, TotalRouteLength);
			TEMPBlockList.push_back(ReversedBlock);
			q++;
		}
		BlockList.clear();
		BlockList = TEMPBlockList;
		N_Block_Sections = (int)BlockList.size();

		list<Section>::iterator it = BlockList.begin();
		if (BlockList.empty() != 1) {
			for (int i = 0; i < N_Block_Sections; i++) {
				sequence_of_block_sections[i] = *it;
				this->setListInfrastructureElementsForRoute(sequence_of_block_sections[i]);
				it++;
			}
		}
	}

	identifyEndingEdgeOfDivSwitchesWhichAreStartingOfADivSwitch(this->InfrastructureElements);
	ID = sequence_of_block_sections[0].ID + "->" + sequence_of_block_sections[N_Block_Sections - 1].ID;
	x_of_start_node = sequence_of_block_sections[0].start_node.X;
	x_of_end_node = sequence_of_block_sections[N_Block_Sections - 1].end_node.X;
}

// function to adjust route across different regions (different km references)
void Route::adjustRouteAcrossDiffRegions() {
	list<Section> tempSections;

	for (int i = 0; i < N_Block_Sections; i++) {
		tempSections.push_back(sequence_of_block_sections[i]);

		// transition to different region
		if (i > 0 && sequence_of_block_sections[i].start_node.X != sequence_of_block_sections[i - 1].end_node.X) {
			// save jump on X (only once) - assuming one jump only
			if (diffRegionsJumpX.first == 0) {
				diffRegionsJumpX.first = sequence_of_block_sections[i].start_node.X - sequence_of_block_sections[i - 1].end_node.X; // jump length

				if (!reversed_direction) {
					diffRegionsJumpX.second = sequence_of_block_sections[i - 1].end_node.X; // jump lower bound location
				} else {
					diffRegionsJumpX.second = (OriginalRefReversedRoute / 1000) - sequence_of_block_sections[i].start_node.X; // jump lower bound location
				}
			}

			// adjust section to common km reference
			Section& section = sequence_of_block_sections[i];
			const double switchStart = section.XStartSwitch, switchEnd = section.XEndSwitch;
			section.start_node.X = sequence_of_block_sections[i - 1].end_node.X;
			section.end_node.X = section.start_node.X + section.length;
			// Each arc starts where the one before it ends, the first at the start of the section. The diverging switch is one of them.
			for (int j = 0; j < section.total_arcs; j++) {
				Arc& arc = section.arcs_in_signalling_block_section[j];
				const bool startsSwitch = section.withSwitchDiv && arc.startNode.X == switchStart;
				const bool endsSwitch = section.withSwitchDiv && arc.endNode.X == switchEnd;
				arc.startNode.X = j == 0 ? section.start_node.X : section.arcs_in_signalling_block_section[j - 1].endNode.X;
				arc.endNode.X = arc.startNode.X + arc.length;
				if (startsSwitch)
					section.XStartSwitch = arc.startNode.X;
				if (endsSwitch)
					section.XEndSwitch = arc.endNode.X;
			}
		}
	}

	// The infrastructure elements lie at the nodes that moved.
	if (diffRegionsJumpX.first != 0) {
		InfrastructureElements.clear();
		for (int i = 0; i < N_Block_Sections; i++)
			setListInfrastructureElementsForRoute(sequence_of_block_sections[i]);
		identifyEndingEdgeOfDivSwitchesWhichAreStartingOfADivSwitch(InfrastructureElements);
	}

	// The first section does not move, so only the end of the route follows the sections that did.
	if (N_Block_Sections > 0)
		x_of_end_node = sequence_of_block_sections[N_Block_Sections - 1].end_node.X;
}

void setListAllInfrastructureElementsFromRoutes(SimulationRun& run) {
	if (run.infra.numRoutes > 0) {
		for (int i = 0; i < run.infra.numRoutes; i++) {
			if (run.infra.routes[i].InfrastructureElements.size() > 0) {
				for (list<InfraElement>::iterator b = run.infra.routes[i].InfrastructureElements.begin();
					b != run.infra.routes[i].InfrastructureElements.end(); b++) {
					if (b->ID != virtualTdsbId) { // The element can be inserted only if it is not a Virtual TDSB (which has been created to separate two adjacent diverging switches) but a real infrastructure element
						InfraEvent TEMP_InfraEvent;
						TEMP_InfraEvent.ElementInfo = *b;
						// Changing the ID of the of TEMP_InfraEvent with the SwitchName of b in case b is a Diverging Switch
						if ((b->IsSwitch == 1) && (b->withSwitchDiv == 1)) {
							TEMP_InfraEvent.ElementInfo.ID = b->SwitchName;
						}

						// if the list of infraEvents is empty then insert the TEMP_InfraEvent
						if (run.infra.infraEvents.size() == 0) {
							run.infra.infraEvents.push_back(TEMP_InfraEvent);
						}
						// If it has instead already elements, check if the Infrastructure Element b is already present in the list
						else {
							bool IsAlreadyThere = false;
							for (list<InfraEvent>::iterator e = run.infra.infraEvents.begin(); e != run.infra.infraEvents.end(); e++) {
								if (TEMP_InfraEvent.ElementInfo.ID == e->ElementInfo.ID) {
									IsAlreadyThere = true;
									break; // break the for loop on InfraElements list
								}
							}
							if (IsAlreadyThere == 0) {
								run.infra.infraEvents.push_back(TEMP_InfraEvent);
							}
						}
					}
				}
			}
		}
	}
}

const char* authorityTrainEndName(AuthorityTrainEnd end) {
	switch (end) {
		case AuthorityTrainEnd::Front:
			return "Front";
		case AuthorityTrainEnd::Tale:
			return "Tale";
		case AuthorityTrainEnd::None:
			break;
	}
	return "None";
}

// Class constructor
MovementAuthority::MovementAuthority() {
	BSID = kNoneId;
	ReversedDirection = false;
	AbsPosEoA = RelativePosEoA = EoA_Dist_From_BSID_Beg = -1;
}

// Function to Occupy a Block Section and all the Block sections connected with it
void occupyBlockAndConnected(SimulationRun& run, const Section& BLS, const Section& BLSPrev, double S_i, double S_i_1) {
	int NumBlocksToFind = BLS.N_ConnectedBS + 1;
	// The section and the sections connected to it, to add to BlocksOccupied
	std::vector<string> IDToAdd(NumBlocksToFind);
	string IDToFree[20];
	bool IsInBlocksConnected[20]; // These variables are relative to the signalling_block_sections connected to the BLSPrev that have to be freed
	IDToAdd[0] = BLS.ID;
	for (int i = 1; i < NumBlocksToFind; i++) {
		IDToAdd[i] = BLS.IDConnectedBS[i - 1];
	}
	// Filling in the BlocksOccupied list
	for (int i = 0; i < NumBlocksToFind; i++) {
		bool IsThere = false;
		for (list<string>::iterator it = run.blocksOccupied.begin(); it != run.blocksOccupied.end(); it++) {
			if (*it == IDToAdd[i])
				IsThere = true;
		}
		if (IsThere == 0) {
			run.blocksOccupied.push_back(IDToAdd[i]);
		}
	}

	// Clear all the connected block sections when the tale of the train exits the previous block section
	// Filling in the BlocksConnected list
	if (BLSPrev.N_ConnectedBS > 0) {
		if ((S_i_1 <= BLSPrev.end_node.X * 1000) && (S_i > BLSPrev.end_node.X * 1000)) {
			int N_BLSPrev_Conn = BLSPrev.N_ConnectedBS;

			for (int h = 0; h < N_BLSPrev_Conn; h++) {
				IDToFree[h] = BLSPrev.IDConnectedBS[h];
				IsInBlocksConnected[h] = false;
			}

			// Load BSConnected to free to the BlocksConnected list
			for (int i = 0; i < N_BLSPrev_Conn; i++) {
				for (list<string>::iterator it = run.blocksConnected.begin(); it != run.blocksConnected.end(); it++) {
					if (*it == IDToFree[i]) {
						IsInBlocksConnected[i] = true;
						break;
					}
				}
				if (IsInBlocksConnected[i] == 0)
					run.blocksConnected.push_back(IDToFree[i]);
			}
		}
	}

	// release previously occupied signalling_block_sections TESTE!!!
	releaseLastBlockAndConnected(run, BLSPrev);
}

// Function to occupy a double switch
void occupyDoubleSwitch(SimulationRun& run, const Section& section, const Section& previous) {
	const Section* doubleSwitchBS[2] = {};
	ConnectedSectionIdentity identities[2];
	Section* branchSections[2][2] = {};
	if (!resolveDoubleSwitchSections(run, section, previous, doubleSwitchBS, identities, branchSections))
		return;

	for (int switchIndex = 0; switchIndex < 2; ++switchIndex) {
		const auto& BLS = *doubleSwitchBS[switchIndex];

		// occupy compound signalling_block_sections
		{
			int NumBlocksToFind = BLS.N_ConnectedBS + 1;
			// The section and the sections connected to it, to add to BlocksOccupied
			std::vector<string> IDToAdd(NumBlocksToFind);
			IDToAdd[0] = BLS.ID;
			for (int i = 1; i < NumBlocksToFind; i++) {
				IDToAdd[i] = BLS.IDConnectedBS[i - 1];
			}
			// Filling in the BlocksOccupied list
			for (int i = 0; i < NumBlocksToFind; i++) {
				bool IsThere = false;
				for (list<string>::iterator it = run.blocksOccupied.begin(); it != run.blocksOccupied.end(); it++) {
					if (*it == IDToAdd[i])
						IsThere = true;
				}
				if (IsThere == 0)
					run.blocksOccupied.push_back(IDToAdd[i]);
			}
		}

		{
			// occupy connected single signalling_block_sections
			const ConnectedSectionIdentity& identity = identities[switchIndex];
			const string& BlockID1 = identity.firstBlockId;
			const string& BlockID2 = identity.secondBlockId;

			// Adding ID of Connected Block Sections to the lists BlocksOccupied and BlocksConnected
			string IDToAdd[2];
			IDToAdd[0] = BlockID1;
			IDToAdd[1] = BlockID2;
			bool IsInBlocksOccupied[2], IsInBlocksConnected[2];
			for (int i = 0; i < 2; i++) {
				IsInBlocksOccupied[i] = IsInBlocksConnected[i] = false;
			}

			// Filling in the BlocksOccupied list
			for (int h = 0; h < 2; h++) {
				for (list<string>::iterator it = run.blocksOccupied.begin(); it != run.blocksOccupied.end(); it++) {
					if (*it == IDToAdd[h])
						IsInBlocksOccupied[h] = true;
				}
				if (IsInBlocksOccupied[h] == 0)
					run.blocksOccupied.push_back(IDToAdd[h]);
			}

			// Filling in the BlocksConnected list
			for (int h = 0; h < 2; h++) {
				for (list<string>::iterator it = run.blocksConnected.begin(); it != run.blocksConnected.end(); it++) {
					if (*it == IDToAdd[h])
						IsInBlocksConnected[h] = true;
				}
				if (IsInBlocksConnected[h] == 0)
					run.blocksConnected.push_back(IDToAdd[h]);
			}

			// occupy compound signalling_block_sections connected to single signalling_block_sections (other branches of double switch)
			std::list<Section*> branchBS = {
				branchSections[switchIndex][0], branchSections[switchIndex][1]};
			for (auto itb = branchBS.begin(); itb != branchBS.end(); ++itb) {
				const auto& branch = **itb;

				// occupy compound signalling_block_sections
				int NumBlocksToFind = branch.N_ConnectedBS + 1;
				// The section and the sections connected to it, to add to BlocksOccupied
				std::vector<string> branchIDs(NumBlocksToFind);
				branchIDs[0] = branch.ID;
				for (int i = 1; i < NumBlocksToFind; i++) {
					branchIDs[i] = branch.IDConnectedBS[i - 1];
				}
				// Filling in the BlocksOccupied list
				for (int i = 0; i < NumBlocksToFind; i++) {
					bool IsThere = false;
					for (list<string>::iterator it = run.blocksOccupied.begin(); it != run.blocksOccupied.end(); it++) {
						if (*it == branchIDs[i])
							IsThere = true;
					}
					if (IsThere == 0)
						run.blocksOccupied.push_back(branchIDs[i]);
				}
			}
		}
	}
}

// Function to release a double switch
void releaseDoubleSwitch(SimulationRun& run, const Section& section, const Section& previous) {
	const Section* doubleSwitchBS[2] = {};
	ConnectedSectionIdentity identities[2];
	Section* branchSections[2][2] = {};
	if (!resolveDoubleSwitchSections(run, section, previous, doubleSwitchBS, identities, branchSections))
		return;

	for (int switchIndex = 0; switchIndex < 2; ++switchIndex) {
		const auto& BLS = *doubleSwitchBS[switchIndex];

		// Load the BLS ID and the ones of the connected Blocks in the BlocksConnected list when the former has not a diverging switch
		if (BLS.withSwitchDiv == 0) {
			int NumBlocksToFind = BLS.N_ConnectedBS + 1;
			// The section and the sections connected to it, to add to BlocksConnected
			std::vector<string> IDToAdd(NumBlocksToFind);
			bool IsInBlocksConnected[40]; // The test to see if that ID is present in the BlocksConnected
			IDToAdd[0] = BLS.ID;
			IsInBlocksConnected[0] = false;
			for (int i = 0; i < BLS.N_ConnectedBS; i++) {
				IDToAdd[i + 1] = BLS.IDConnectedBS[i];
				IsInBlocksConnected[i + 1] = false;
			}
			// Filling in the BlocksConnected
			for (int i = 0; i < NumBlocksToFind; i++) {
				for (list<string>::iterator it = run.blocksConnected.begin(); it != run.blocksConnected.end(); it++) {
					if (*it == IDToAdd[i])
						IsInBlocksConnected[i] = true;
				}
				if (IsInBlocksConnected[i] == 0)
					run.blocksConnected.push_back(IDToAdd[i]);
			}

		}
		// if instead BLS has a diverging switch not only its ID and the one of the connected blocks must be put, but also the ones of the BlockID1 and BlockID2(see ActivateSwitch function above) in the BlocksConnected list
		else {
			int NumBlocksToFind = BLS.N_ConnectedBS + 3;
			// The section, the two blocks of its name and the sections connected to it, to add to BlocksConnected
			std::vector<string> IDToAdd(NumBlocksToFind);
			bool IsInBlocksConnected[40]; // The test to see if that ID is present in the BlocksConnected
			IDToAdd[0] = BLS.ID;
			IsInBlocksConnected[0] = false; // The first element of the array is the ID of BLS
			const ConnectedSectionIdentity& identity = identities[switchIndex];
			// Adding ID of Connected Block Sections to the lists BlocksOccupied and BlocksConnected
			IDToAdd[1] = identity.firstBlockId;
			IsInBlocksConnected[1] = false;
			IDToAdd[2] = identity.secondBlockId;
			IsInBlocksConnected[2] = false;
			for (int i = 0; i < BLS.N_ConnectedBS; i++) {
				IDToAdd[i + 3] = BLS.IDConnectedBS[i];
				IsInBlocksConnected[i + 3] = false;
			}
			// Filling in the BlocksConnected
			for (int i = 0; i < NumBlocksToFind; i++) {
				for (list<string>::iterator it = run.blocksConnected.begin(); it != run.blocksConnected.end(); it++) {
					if (*it == IDToAdd[i])
						IsInBlocksConnected[i] = true;
				}
				if (IsInBlocksConnected[i] == 0)
					run.blocksConnected.push_back(IDToAdd[i]);
			}

			// release compound signalling_block_sections connected to single signalling_block_sections (other branches of double switch)
			releaseLastBlockAndConnected(run, *branchSections[switchIndex][0]);
			releaseLastBlockAndConnected(run, *branchSections[switchIndex][1]);
		}
	}
}

// unlock double switches (otherwise train gets stuck in the middle)
void unlockDoubleSwitches(SimulationRun& run) {
	for (int r = 0; r < run.infra.numRoutes; r++) {
		for (int b = run.infra.routes[r].N_Block_Sections - 1; b >= 0; b--) {
			// double switch locked
			if (run.infra.routes[r].sequence_of_block_sections[b].start_node.virtualSignal && run.infra.routes[r].sequence_of_block_sections[b].code == 0) {
				// changes on previous signalling_block_sections
				if (b > 0) {
					run.infra.routes[r].sequence_of_block_sections[b - 1].state = SignalState::Green;
					for (int k = 0; k < run.infra.routes[r].sequence_of_block_sections[b - 1].total_arcs; k++) {
						run.infra.routes[r].sequence_of_block_sections[b - 1].arcs_in_signalling_block_section[k].signalSpeedLimit = 999;
					}

					// revert changes to speeds
					double MinSpeedLim = run.infra.routes[r].sequence_of_block_sections[b].arcs_in_signalling_block_section[0].speedLimit;
					if (run.infra.routes[r].sequence_of_block_sections[b].arcs_in_signalling_block_section[0].signalSpeedLimit < MinSpeedLim) {
						MinSpeedLim = run.infra.routes[r].sequence_of_block_sections[b].arcs_in_signalling_block_section[0].signalSpeedLimit;
					}

					// the speed limit at the end of block section BLS[h] is MinSpeedLim
					run.infra.routes[r].sequence_of_block_sections[b - 1].arcs_in_signalling_block_section[run.infra.routes[r].sequence_of_block_sections[b - 1].total_arcs - 1].speedInBraking = MinSpeedLim;
				}

				// changes on signalling_block_sections itself
				run.infra.routes[r].sequence_of_block_sections[b].code = 270;
				run.infra.routes[r].sequence_of_block_sections[b].exit_speed = 0;
			}
		}
	}
}

// Function to Activate blocks connected with block sections having switches in diverging position
void activateBlocksWithSwitchesDiv(SimulationRun& run, const Section& BS, bool reversed, double tail, double head) {
	ConnectedSectionIdentity fallback;
	const ConnectedSectionIdentity* const identity = run.infra.connectedSectionIdentity(BS.ID, fallback);
	if (!identity)
		return;
	const string& BlockID1 = reversed ? identity->secondBlockId : identity->firstBlockId;
	const string& BlockID2 = reversed ? identity->firstBlockId : identity->secondBlockId;

	// Adding ID of Connected Block Sections to the lists BlocksOccupied and BlocksConnected
	string IDToAdd[2];
	IDToAdd[0] = BlockID1;
	IDToAdd[1] = BlockID2;
	bool IsInBlocksOccupied[2], IsInBlocksConnected[2];
	for (int i = 0; i < 2; i++) {
		IsInBlocksOccupied[i] = IsInBlocksConnected[i] = false;
	}
	// while the head of the train has not reached the initial point of the diverging switch only BlockID1 will result as occupied while BlocksID2 is still free
	if (head < BS.XStartSwitch * 1000) {
		for (list<string>::iterator it = run.blocksOccupied.begin(); it != run.blocksOccupied.end(); it++) {
			if (*it == IDToAdd[0])
				IsInBlocksOccupied[0] = true;
		}
		if (IsInBlocksOccupied[0] == 0)
			run.blocksOccupied.push_back(IDToAdd[0]);

	}
	// until its tail has passed the XEndSwitch all the Block Sections are occupied: Block1 and Block2 and of course the one with the Switch diverging
	else if (tail < BS.XEndSwitch * 1000) {
		for (int h = 0; h < 2; h++) {
			for (list<string>::iterator it = run.blocksOccupied.begin(); it != run.blocksOccupied.end(); it++) {
				if (*it == IDToAdd[h])
					IsInBlocksOccupied[h] = true;
			}
			if (IsInBlocksOccupied[h] == 0)
				run.blocksOccupied.push_back(IDToAdd[h]);
		}
	}
	// When instead the train has passed the XEndSwitch
	else {
		for (list<string>::iterator it = run.blocksOccupied.begin(); it != run.blocksOccupied.end(); it++) {
			if (*it == IDToAdd[1])
				IsInBlocksOccupied[1] = true;
		}
		if (IsInBlocksOccupied[1] == 0)
			run.blocksOccupied.push_back(IDToAdd[1]);

		// Filling in the BlocksConnected list
		for (int h = 0; h < 2; h++) {
			for (list<string>::iterator it = run.blocksConnected.begin(); it != run.blocksConnected.end(); it++) {
				if (*it == IDToAdd[h])
					IsInBlocksConnected[h] = true;
			}
			if (IsInBlocksConnected[h] == 0)
				run.blocksConnected.push_back(IDToAdd[h]);
		}
	}
}

// Function to Activate blocks connected with block sections having switches in diverging position
void activateBlocksWithSwitchesDivFixedBlock(SimulationRun& run, const Section& BS, int TrackLineIDPrevBS) {
	ConnectedSectionIdentity fallback;
	const ConnectedSectionIdentity* const identity = run.infra.connectedSectionIdentity(BS.ID, fallback);
	if (!identity)
		return;
	string BlockID1 = identity->firstBlockId;
	string BlockID2 = identity->secondBlockId;

	// if TrackLineIDPrevBS is -1 or is equal to the trackLineId of the previous block section leave everything as it is otherwise
	if (BS.SecondConnectedTrackLineID == TrackLineIDPrevBS) { // if the trackLineId of the second block section is equal to the one of the previous block section then invert BlockID1 and BlockID2
		string TEMPBlockID;
		TEMPBlockID = BlockID2;
		BlockID2 = BlockID1;
		BlockID1 = TEMPBlockID;
	}

	// Adding ID of Connected Block Sections to the lists BlocksOccupied and BlocksConnected
	string IDToAdd[2];
	IDToAdd[0] = BlockID1;
	IDToAdd[1] = BlockID2;
	bool IsInBlocksOccupied[2], IsInBlocksConnected[2];
	for (int i = 0; i < 2; i++) {
		IsInBlocksOccupied[i] = IsInBlocksConnected[i] = false;
	}

	// Filling in the BlocksOccupied list
	for (int h = 0; h < 2; h++) {
		for (list<string>::iterator it = run.blocksOccupied.begin(); it != run.blocksOccupied.end(); it++) {
			if (*it == IDToAdd[h])
				IsInBlocksOccupied[h] = true;
		}
		if (IsInBlocksOccupied[h] == 0)
			run.blocksOccupied.push_back(IDToAdd[h]);
	}

	// Filling in the BlocksConnected list
	for (int h = 0; h < 2; h++) {
		for (list<string>::iterator it = run.blocksConnected.begin(); it != run.blocksConnected.end(); it++) {
			if (*it == IDToAdd[h])
				IsInBlocksConnected[h] = true;
		}
		if (IsInBlocksConnected[h] == 0)
			run.blocksConnected.push_back(IDToAdd[h]);
	}
}

// Function to Release the Last Block Section and the other connected Blocks when the train exits simulation
void releaseLastBlockAndConnected(SimulationRun& run, const Section& BLS) {
	// Load the BLS ID and the ones of the connected Blocks in the BlocksConnected list when the former has not a diverging switch
	if (BLS.withSwitchDiv == 0) {
		int NumBlocksToFind = BLS.N_ConnectedBS + 1;
		// The section and the sections connected to it, to add to BlocksConnected
		std::vector<string> IDToAdd(NumBlocksToFind);
		bool IsInBlocksConnected[40]; // The test to see if that ID is present in the BlocksConnected
		IDToAdd[0] = BLS.ID;
		IsInBlocksConnected[0] = false;
		for (int i = 0; i < BLS.N_ConnectedBS; i++) {
			IDToAdd[i + 1] = BLS.IDConnectedBS[i];
			IsInBlocksConnected[i + 1] = false;
		}
		// Filling in the BlocksConnected
		for (int i = 0; i < NumBlocksToFind; i++) {
			for (list<string>::iterator it = run.blocksConnected.begin(); it != run.blocksConnected.end(); it++) {
				if (*it == IDToAdd[i])
					IsInBlocksConnected[i] = true;
			}
			if (IsInBlocksConnected[i] == 0)
				run.blocksConnected.push_back(IDToAdd[i]);
		}

	}
	// if instead BLS has a diverging switch not only its ID and the one of the connected blocks must be put, but also the ones of the BlockID1 and BlockID2(see ActivateSwitch function above) in the BlocksConnected list
	else {
		int NumBlocksToFind = BLS.N_ConnectedBS + 3;
		// The section, the two blocks of its name and the sections connected to it, to add to BlocksConnected
		std::vector<string> IDToAdd(NumBlocksToFind);
		bool IsInBlocksConnected[40]; // The test to see if that ID is present in the BlocksConnected
		IDToAdd[0] = BLS.ID;
		IsInBlocksConnected[0] = false; // The first element of the array is the ID of BLS
		ConnectedSectionIdentity fallback;
		const ConnectedSectionIdentity* const identity = run.infra.connectedSectionIdentity(BLS.ID, fallback);
		if (!identity) {
			return;
		}
		// Adding ID of Connected Block Sections to the lists BlocksOccupied and BlocksConnected
		IDToAdd[1] = identity->firstBlockId;
		IsInBlocksConnected[1] = false;
		IDToAdd[2] = identity->secondBlockId;
		IsInBlocksConnected[2] = false;
		for (int i = 0; i < BLS.N_ConnectedBS; i++) {
			IDToAdd[i + 3] = BLS.IDConnectedBS[i];
			IsInBlocksConnected[i + 3] = false;
		}
		// Filling in the BlocksConnected
		for (int i = 0; i < NumBlocksToFind; i++) {
			for (list<string>::iterator it = run.blocksConnected.begin(); it != run.blocksConnected.end(); it++) {
				if (*it == IDToAdd[i])
					IsInBlocksConnected[i] = true;
			}
			if (IsInBlocksConnected[i] == 0)
				run.blocksConnected.push_back(IDToAdd[i]);
		}
	}
}

void releaseSectionLeft(SimulationRun& run, const Section* sections, int count, int index) {
	const Section& section = sections[index];
	releaseLastBlockAndConnected(run, section);
	if (index > 0 && section.start_node.virtualSignal)
		releaseDoubleSwitch(run, section, sections[index - 1]);
	if (index + 1 < count && section.end_node.virtualSignal)
		releaseDoubleSwitch(run, sections[index + 1], section);
}

// Function to generate MA on Connected Block Sections when a train crosses a connected Node on a block section,
void lockSwitchesOnAllConnectedSections(SimulationRun& run, double FrontEndPos, double BackEndPos, double V_i, double Acc_i, const Section& BS, const string& CurrentSectionID, const string& NextSectionID, const string& trainDescription, bool IsRouteReversed, const string& IDSectionToExclude) {
	// the parameter IDSectionToExclude is something that we put to exclude the connection with a particular block section. If we put IDSectionToExclude = "None", that means that we consider all connected block sections with signalling_block_sections. If IDSectionToExclude  is different from "None" then we will take all the connected blocks of signalling_block_sections apart from the one that we have excluded. In this way we limit listing redundant MAs if MAs relative to IDSectionToExclude have been already provided and/or listed somewhere else
	for (int i = 0; i < BS.total_arcs; i++) {

		list<string> ListBlocksConnected;

		if (IsRouteReversed == 0) {
			if (BS.arcs_in_signalling_block_section[i].endNode.numConnections > 0) {
				if ((FrontEndPos >= BS.arcs_in_signalling_block_section[i].endNode.X * 1000) && (BackEndPos <= BS.arcs_in_signalling_block_section[i].endNode.X * 1000)) { // if a train is crossing a Node corresponding to a switch edge
					// then create MA which blocks the accessto that switch on all connected block sections
					if (BS.arcs_in_signalling_block_section[i].endNode.IDConnectedBlocks.size() > 0) {
						for (list<string>::const_iterator j = BS.arcs_in_signalling_block_section[i].endNode.IDConnectedBlocks.begin(); j != BS.arcs_in_signalling_block_section[i].endNode.IDConnectedBlocks.end(); j++) {
							if (*j != IDSectionToExclude) {
								ListBlocksConnected.push_back(*j);
							}
						}
					}
				}
			}

		}

		else {
			if (BS.arcs_in_signalling_block_section[i].startNode.numConnections > 0) {
				if ((FrontEndPos >= BS.arcs_in_signalling_block_section[i].startNode.X * 1000) && (BackEndPos <= BS.arcs_in_signalling_block_section[i].startNode.X * 1000)) { // if a train is crossing a Node corresponding to a switch edge
					// then create MA which blocks the access to that switch on all connected block sections
					if (BS.arcs_in_signalling_block_section[i].startNode.IDConnectedBlocks.size() > 0) {
						for (list<string>::const_iterator j = BS.arcs_in_signalling_block_section[i].startNode.IDConnectedBlocks.begin(); j != BS.arcs_in_signalling_block_section[i].startNode.IDConnectedBlocks.end(); j++) {
							if (*j != IDSectionToExclude) {
								ListBlocksConnected.push_back(*j);
							}
						}
					}
				}
			}
		}

		if (ListBlocksConnected.size() > 0) {
			for (list<string>::iterator h = ListBlocksConnected.begin(); h != ListBlocksConnected.end(); h++) {
				MovementAuthority MA1, MA2, MA3;
				const string& ConnectedBlockName = *h;
				ConnectedSectionIdentity fallback;
				const ConnectedSectionIdentity* const identity = run.infra.connectedSectionIdentity(ConnectedBlockName, fallback);
				if (!identity)
					continue;
				const string& BlockID1 = identity->firstBlockId;
				const string& BlockID2 = identity->secondBlockId;
				const double SwitchStartPos = identity->firstCoordinate;
				const double SwitchEndPos = identity->secondCoordinate;
				// We do not need to block the switch edge connected to a non-diverging block connected with Block signalling_block_sections, but just the switch edge on Block signalling_block_sections and the switch edges on the connected Blocks with Switch Div=true. In this way we allow trains on non-diverging block connected with signalling_block_sections to go ahead flawlessly
				string RightSectionToConsider;
				double RightSwitchEdgeToConsider = 0.0;
				if (BlockID1 == BS.ID) {
					RightSectionToConsider = BlockID1;
					RightSwitchEdgeToConsider = SwitchStartPos;
				} else if (BlockID2 == BS.ID) {
					RightSectionToConsider = BlockID2;
					RightSwitchEdgeToConsider = SwitchEndPos;
				} else {
					EG_LOG(SimSetup, Error) << "\n\nError: there is not Block ahving the same ID of Block signalling_block_sections in Function: lockSwitchesOnAllConnectedSections...Please investigate on that\n\n";
				}
				// Defining MA1 on BlockID1
				MA1.BSID = RightSectionToConsider;
				MA1.AbsPosEoA = RightSwitchEdgeToConsider * 1000;
				MA1.ReversedDirection = false;
				MA1.TrainInfo.trainDescription = trainDescription;
				MA1.TrainInfo.TrainSpeed = V_i;
				MA1.TrainInfo.CurrentSectionID = CurrentSectionID;
				MA1.TrainInfo.NextSectionID = NextSectionID;
				MA1.type = AuthorityKind::DivergingSwitchOccupied;
				MA1.TrainInfo.Acceleration = Acc_i;
				// Defining MA3 on Connected Block With Switch Div
				MA2.BSID = *h;
				MA2.AbsPosEoA = SwitchStartPos * 1000;
				MA2.ReversedDirection = false;
				MA2.TrainInfo.trainDescription = trainDescription;
				MA2.TrainInfo.TrainSpeed = V_i;
				MA2.TrainInfo.CurrentSectionID = CurrentSectionID;
				MA2.TrainInfo.NextSectionID = NextSectionID;
				MA2.type = AuthorityKind::DivergingSwitchOccupied;
				MA2.TrainInfo.Acceleration = Acc_i;
				// Defining MA4 on Connected Block With Switch Div
				MA3.BSID = *h;
				MA3.AbsPosEoA = SwitchEndPos * 1000;
				MA3.ReversedDirection = false;
				MA3.TrainInfo.trainDescription = trainDescription;
				MA3.TrainInfo.TrainSpeed = V_i;
				MA3.TrainInfo.CurrentSectionID = CurrentSectionID;
				MA3.TrainInfo.NextSectionID = NextSectionID;
				MA3.type = AuthorityKind::DivergingSwitchOccupied;
				MA3.TrainInfo.Acceleration = Acc_i;
				// Send these MAs to the ETCS List of MAs
				list<MovementAuthority> ListofMA;
				ListofMA.push_back(MA1);
				ListofMA.push_back(MA2);
				ListofMA.push_back(MA3);
				for (list<MovementAuthority>::iterator k = ListofMA.begin(); k != ListofMA.end(); k++) {
					if (run.etcsMa.empty() == 1) {
						// Create a movement authority if the list is empty
						run.etcsMa.push_back(*k); // add the MA to the list
					} else {					  // if the list of ETCS MAs is not empty then check is this MA has been already reported
						bool IsMA_BSID_AlreadyThere = false;
						for (list<MovementAuthority>::iterator it = run.etcsMa.begin(); it != run.etcsMa.end(); it++) {
							if ((it->BSID == k->BSID) && (std::abs(it->AbsPosEoA - k->AbsPosEoA) < 0.001) && (it->TrainInfo.trainDescription == k->TrainInfo.trainDescription)) { // Because of rounding issues we consider that two MAs are the same if they belong to the same block section, they relate to the same train and their absolute position differs for less than 1 mm (i.e. 0.001 m)
								IsMA_BSID_AlreadyThere = true;
								break; // break the for loop over the EoAs
							}
						}
						// if the MA is already in ETCS MA then do not add it otherwise add it
						if (IsMA_BSID_AlreadyThere == 0) { // if the Movement authority was not there yet then add it to the ETCS_MA list
							run.etcsMa.push_back(*k);	   // add the MA to the list
						}
					}
				}
			}
		}
	}
}

// Function to Process Train Position and compute Movement Authorities
void elaborateRbcMas(SimulationRun& run, double S_i, double V_i, double Acc_i, const Section& BLS, const string& CurrentSectionID, const string& NextSectionID, const string& trainDescription, const Route& TrainRoute, bool IsRouteReversed, AuthorityKind type, AuthorityTrainEnd typePart, bool passOn) {
	MovementAuthority MA;
	// Only the tail of a train can lie before its route. A switch after a jump to lower kilometres can have a place below the start of the route.
	const bool outside = type == AuthorityKind::TrainEnd && S_i < TrainRoute.sequence_of_block_sections[0].start_node.X * 1000;
	if (IsRouteReversed == 0) { // if the train route is not reversed
		MA.ReversedDirection = false;
		if (outside) { // With this we ensure that if the tale of the train is still out of the simulation the first Node of the block section is protected
			MA.BSID = TrainRoute.sequence_of_block_sections[0].ID;
			MA.AbsPosEoA = TrainRoute.sequence_of_block_sections[0].GeoXBegNode;
			MA.EoA_Dist_From_BSID_Beg = 0;
		}

		else {
			MA.BSID = BLS.ID;
			MA.AbsPosEoA = S_i - BLS.movedMetres();
			MA.EoA_Dist_From_BSID_Beg = S_i - BLS.start_node.X * 1000;
		}
		MA.TrainInfo.trainDescription = trainDescription;
		MA.TrainInfo.Position = MA.AbsPosEoA;
		MA.TrainInfo.TrainSpeed = V_i;
		MA.TrainInfo.Acceleration = Acc_i;

	} else { // if instead the route is reversed
		MA.ReversedDirection = true;
		if (outside) { // With this we ensure that if the tale of the train is still out of the simulation the first Node of the block section is protected
			MA.BSID = TrainRoute.sequence_of_block_sections[0].ID;
			MA.AbsPosEoA = TrainRoute.sequence_of_block_sections[0].GeoXBegNode;
			MA.EoA_Dist_From_BSID_Beg = 0;
		}

		else {
			MA.BSID = BLS.ID;
			MA.EoA_Dist_From_BSID_Beg = S_i - BLS.start_node.X * 1000;
			MA.AbsPosEoA = BLS.GeoXBegNode - MA.EoA_Dist_From_BSID_Beg;
		}
		MA.TrainInfo.trainDescription = trainDescription;
		MA.TrainInfo.Position = MA.AbsPosEoA;
		MA.TrainInfo.TrainSpeed = V_i;
		MA.TrainInfo.Acceleration = Acc_i;
	}

	// assigning the type of MA
	MA.type = type;
	MA.typePart = typePart;
	MA.TrainInfo.CurrentSectionID = CurrentSectionID;
	MA.TrainInfo.NextSectionID = NextSectionID;

	// Reporting the train position to the list of movement authorities
	addMovementAuthority(run, MA);

	// A diverging switch section shares the part of this block before or after its switch. An end that lies on that part is also an end
	// on the switch section, so that a train there sees it. That holds for a train on another switch section over this block as well:
	// BLS is then a copy of that section (BLS.withSwitchDiv is set) with the ID of the block, and the block lists the sections over it.
	// A place inside the connection of BLS lies on neither block.
	if (!passOn || MA.BSID != BLS.ID
		|| (BLS.withSwitchDiv && (BLS.ID == CurrentSectionID || (S_i >= BLS.XStartSwitch * 1000 && S_i < BLS.XEndSwitch * 1000))))
		return;
	const Section* const block = BLS.withSwitchDiv ? sectionWithId(run, BLS.ID) : &BLS;
	for (int i = 0; block && i < block->N_ConnectedBS; i++) {
		ConnectedSectionIdentity fallback;
		const ConnectedSectionIdentity* const identity = run.infra.connectedSectionIdentity(block->IDConnectedBS[i], fallback);
		if (!identity)
			continue;
		const bool beforeSwitch = identity->firstBlockId == BLS.ID && MA.AbsPosEoA <= identity->firstCoordinate * 1000;
		const bool afterSwitch = identity->secondBlockId == BLS.ID && MA.AbsPosEoA >= identity->secondCoordinate * 1000;
		if (!beforeSwitch && !afterSwitch)
			continue;
		MovementAuthority shared = MA;
		shared.BSID = block->IDConnectedBS[i];
		shared.passedOn = shared.BSID != CurrentSectionID;
		addMovementAuthority(run, shared);
	}
}

// Function to Elaborate the MA on block sections with switches in diverging position
void elaborateMaOnBlockSectionsWithSwitchDiv(SimulationRun& run, double S_i, double V_i, double Acc_i, const Section& BS, const string& trainDescription, const Route& TrainRoute, AuthorityTrainEnd typePart) {
	// the string of the next block section ID
	string NextSectionID;
	ConnectedSectionIdentity fallback;
	const ConnectedSectionIdentity* const identity = run.infra.connectedSectionIdentity(BS.ID, fallback);
	if (!identity)
		return;
	string BlockID1 = identity->firstBlockId;
	string BlockID2 = identity->secondBlockId;

	// Identifying the next section ID
	for (int b = 0; b < TrainRoute.N_Block_Sections; b++) {
		if (TrainRoute.sequence_of_block_sections[b].ID == BS.ID) {
			if (b == TrainRoute.N_Block_Sections - 1) {
				NextSectionID = kNoneId;
			} else {
				NextSectionID = TrainRoute.sequence_of_block_sections[b + 1].ID;
			}
			break; // When you have found the block section then you can break the for loop over the block sections
		}
	}

	// if TrackLineIDPrevBS is -1 or is equal to the trackLineId of the previous block section leave everything as it is otherwise
	if (TrainRoute.reversed_direction == 1) { // if the trackLineId of the second block section is equal to the one of the previous block section then invert BlockID1 and BlockID2, because this means that the Route of the train is reversed and the train is traversing the block section in the opposite direction to how the block section has been originally specified
		string TEMPBlockID;
		TEMPBlockID = BlockID2;
		BlockID2 = BlockID1;
		BlockID1 = TEMPBlockID;
	}

	// Conditions to occupy the blocks
	if (S_i < BS.XStartSwitch * 1000) { // if the abscissa S_i is on the first block section before entrying the switch then point out the first block section as occupied
		Section Block1;
		Block1 = BS;
		Block1.ID = BlockID1;
		elaborateRbcMas(run, S_i, V_i, Acc_i, Block1, BS.ID, NextSectionID, trainDescription, TrainRoute, TrainRoute.reversed_direction, AuthorityKind::TrainEnd, typePart); // Occupying the first block section
		elaborateRbcMas(run, S_i, V_i, Acc_i, BS, BS.ID, NextSectionID, trainDescription, TrainRoute, TrainRoute.reversed_direction, AuthorityKind::TrainEnd, typePart);	 // Occupying the block section with the diverging switch
	}
	// if the abscissa S_i is on the diverging switch then occupy all of the three block sections
	else if ((S_i >= BS.XStartSwitch * 1000) && (S_i < BS.XEndSwitch * 1000)) {
		// the first block section to occupy
		Section Block1;
		Block1 = BS;
		Block1.ID = BlockID1;
		// the second block section to occupy
		Section Block2;
		Block2 = BS;
		Block2.ID = BlockID2;

		elaborateRbcMas(run, S_i, V_i, Acc_i, Block1, BS.ID, NextSectionID, trainDescription, TrainRoute, TrainRoute.reversed_direction, AuthorityKind::TrainEnd, typePart); // Occupying the first block section
		elaborateRbcMas(run, S_i, V_i, Acc_i, BS, BS.ID, NextSectionID, trainDescription, TrainRoute, TrainRoute.reversed_direction, AuthorityKind::TrainEnd, typePart);	 // Occupying the block section with the diverging switch
		elaborateRbcMas(run, S_i, V_i, Acc_i, Block2, BS.ID, NextSectionID, trainDescription, TrainRoute, TrainRoute.reversed_direction, AuthorityKind::TrainEnd, typePart); // Occupying the second block section

	}
	// else if the abscissa S is after the XEnd of the switch occupy the section with the diverging switch and the second block section
	else {
		Section Block2;
		Block2 = BS;
		Block2.ID = BlockID2;
		elaborateRbcMas(run, S_i, V_i, Acc_i, Block2, BS.ID, NextSectionID, trainDescription, TrainRoute, TrainRoute.reversed_direction, AuthorityKind::TrainEnd, typePart); // Occupying the Second block section
		elaborateRbcMas(run, S_i, V_i, Acc_i, BS, BS.ID, NextSectionID, trainDescription, TrainRoute, TrainRoute.reversed_direction, AuthorityKind::TrainEnd, typePart);	 // Occupying the block section with the diverging switch
	}
}

// Function to Block Switches when trains traverse them in the diverging position
void lockSwitchesWhileTrainTraverses(SimulationRun& run, double FrontEndPos, double HeadPos, double BackEndPos, double V_i, double Acc_i, const Section& BLS, const string& trainDescription, const Route& TrainRoute, AuthorityTrainEnd typePart) {
	// Defining the next block section ID on the route of the train after BLS
	string NextSectionID;
	ConnectedSectionIdentity fallback;
	const ConnectedSectionIdentity* const identity = run.infra.connectedSectionIdentity(BLS.ID, fallback);
	if (!identity)
		return;
	string BlockID1 = identity->firstBlockId;
	string BlockID2 = identity->secondBlockId;

	// Identifying the next section ID
	for (int b = 0; b < TrainRoute.N_Block_Sections; b++) {
		if (TrainRoute.sequence_of_block_sections[b].ID == BLS.ID) {
			if (b == TrainRoute.N_Block_Sections - 1) {
				NextSectionID = kNoneId;
			} else {
				NextSectionID = TrainRoute.sequence_of_block_sections[b + 1].ID;
			}
			break; // When you have found the block section then you can break the for loop over the block sections
		}
	}

	// if TrackLineIDPrevBS is -1 or is equal to the trackLineId of the previous block section leave everything as it is otherwise
	if (TrainRoute.reversed_direction == 1) { // if the trackLineId of the second block section is equal to the one of the previous block section then invert BlockID1 and BlockID2, because this means that the Route of the train is reversed and the train is traversing the block section in the opposite direction to how the block section has been originally specified
		string TEMPBlockID;
		TEMPBlockID = BlockID2;
		BlockID2 = BlockID1;
		BlockID1 = TEMPBlockID;
	}

	const Section* const Block1 = sectionWithId(run, BlockID1);
	const Section* const Block2 = sectionWithId(run, BlockID2);
	if (!Block1 || !Block2)
		return;
	// A place on the route (km) as a place in the scene (m).
	const auto inScene = [&](double km) {
		return TrainRoute.reversed_direction ? BLS.GeoXBegNode - (km - BLS.start_node.X) * 1000 : km * 1000 - BLS.movedMetres();
	};

	// The other switches on the two blocks from the rear end of the train to its front end, as for a train on a plain block. A train on
	// the section of such a switch sees only the ends of this train that lie on its own way. The hair at both ends takes in a switch at the
	// end of BLS, whose place in the scene can be off by a rounding.
	const auto lockBetween = [&](const Section& block, double from, double to) {
		if (from <= to)
			lockSwitchesOnAllConnectedSections(run, std::max(inScene(from), inScene(to)) + 1e-6, std::min(inScene(from), inScene(to)) - 1e-6, V_i, Acc_i, block, BLS.ID, NextSectionID, trainDescription, false, BLS.ID);
	};
	lockBetween(*Block1, std::max(BackEndPos / 1000, BLS.start_node.X), std::min(FrontEndPos / 1000, BLS.XStartSwitch));
	lockBetween(*Block2, std::max(BackEndPos / 1000, BLS.XEndSwitch), std::min(FrontEndPos / 1000, BLS.end_node.X));

	// Condition to lock the Switch and make it unaccessible to other trains by putting a MA in correspondence of the beginning edge and the ending edge of the Switch
	if ((FrontEndPos >= BLS.XStartSwitch * 1000) && (BackEndPos <= BLS.XEndSwitch * 1000)) {
		const double AbsStartSwitchPos = inScene(BLS.XStartSwitch);
		const double AbsEndSwitchPos = inScene(BLS.XEndSwitch);
		// A train on another switch section over one of the blocks runs past a train that stands before its switch.
		const bool passOn = V_i > 0 || HeadPos >= BLS.XStartSwitch * 1000;

		// locking start and end of the switch on the signalling_block_sections with SwitchDiv
		elaborateRbcMas(run, BLS.XStartSwitch * 1000, V_i, Acc_i, BLS, BLS.ID, NextSectionID, trainDescription, TrainRoute, TrainRoute.reversed_direction, AuthorityKind::DivergingSwitchOccupied, typePart);
		elaborateRbcMas(run, BLS.XEndSwitch * 1000, V_i, Acc_i, BLS, BLS.ID, NextSectionID, trainDescription, TrainRoute, TrainRoute.reversed_direction, AuthorityKind::DivergingSwitchOccupied, typePart);
		// Blocking the access to the beginning of the switch on Block 1 and connected to Block 1 apart from the BLS itself which has already been considered. We use the convention that the FrontEnd is 10m after and the BackEnd is 10m before the Switching Node
		elaborateRbcMas(run, AbsStartSwitchPos, V_i, Acc_i, *Block1, BLS.ID, NextSectionID, trainDescription, TrainRoute, 0, AuthorityKind::DivergingSwitchOccupied, typePart, passOn); // IsRouteReversed=0: blocks from AllBlocks list are not reversed
		lockSwitchesOnAllConnectedSections(run, (AbsStartSwitchPos + 10), (AbsStartSwitchPos - 10), V_i, Acc_i, *Block1, BLS.ID, NextSectionID, trainDescription, 0, BLS.ID);			// The 0 here for IsRouteReversed means that Block1 is not reversed since we are taking it directly from the AllBlockSections
		// Blocking the access to the beginning of the switch on Block 2 and connected to Block 2 apart from the BLS itself which has already been considered. We use the convention that the FrontEnd is 10m after and the BackEnd is 10m before the Switching Node
		elaborateRbcMas(run, AbsEndSwitchPos, V_i, Acc_i, *Block2, BLS.ID, NextSectionID, trainDescription, TrainRoute, 0, AuthorityKind::DivergingSwitchOccupied, typePart, passOn);
		lockSwitchesOnAllConnectedSections(run, (AbsEndSwitchPos + 10), (AbsEndSwitchPos - 10), V_i, Acc_i, *Block2, BLS.ID, NextSectionID, trainDescription, 0, BLS.ID); // The 0 here for IsRouteReversed means that Block2 is not reversed since we are taking it directly from the AllBlockSections
	}
}

// Function to Set the infrastructure speed limits (i.e. the speed limits of the Arc that derive from the infrastructure and not from the signalling system)
void setInfraSpeedLimits(Section* BS, int Blocks) {
	for (int h = Blocks - 2; h >= 0; h--) {
		BS[h].arcs_in_signalling_block_section[BS[h].total_arcs - 1].speedInBraking = BS[h + 1].arcs_in_signalling_block_section[0].speedLimit;
		if (BS[h].total_arcs >= 2) {
			for (int j = (BS[h].total_arcs - 2); j >= 0; j--) {
				BS[h].arcs_in_signalling_block_section[j].speedInBraking = BS[h].arcs_in_signalling_block_section[j + 1].speedLimit;
			}
		}
	}
	BS[Blocks - 1].arcs_in_signalling_block_section[BS[Blocks - 1].total_arcs - 1].speedInBraking = BS[Blocks - 1].arcs_in_signalling_block_section[BS[Blocks - 1].total_arcs - 1].speedLimit;
	if (BS[Blocks - 1].total_arcs >= 2) {
		for (int j = (BS[Blocks - 1].total_arcs - 2); j >= 0; j--) {
			BS[Blocks - 1].arcs_in_signalling_block_section[j].speedInBraking = BS[Blocks - 1].arcs_in_signalling_block_section[j + 1].speedLimit;
		}
	}
}

namespace {
// The signal speed limit that a row writes. The red speeds are the arguments of the activation, so a row names the one it takes.
enum class SpeedSelector {
	Unlimited,
	V75,
	V751
};

// The aspect of the section that is k blocks behind an occupied section. Row 0 is the occupied section itself: it gets code 0 and its exit
// speed, and keeps its state and signal speed limits. The state of row 0 is not read.
struct AspectRow {
	int code;
	SignalState state;
	SpeedSelector speed;
};

// Which sections behind an occupied section a row writes.
enum class AspectGate {
	// The sections that have the level of the system.
	Level,
	// The sections that have the level of the system, and the sections without a level when the occupied section has the level of the
	// system. The second section of a route is the exception: its first row behind writes the first section only when that has the level.
	LevelOrUnsetBehindOccupied
};

// The rows of a fixed-block system, from the occupied section back. With clearFirst, every section of the level is first set to the aspect
// of the last row.
struct FixedBlockSystem {
	int level;
	bool clearFirst;
	int rowCount;
	AspectRow rows[5];
	AspectGate gate;
};

// Level 0, ATB: the section behind an occupied one is red with a speed limit, then yellow, then green.
constexpr FixedBlockSystem kAtb = {levelValue(SignallingLevel::Atb), false, 4,
	{{0, SignalState::Green, SpeedSelector::Unlimited}, {75, SignalState::Red, SpeedSelector::V75},
		{180, SignalState::Yellow, SpeedSelector::Unlimited}, {270, SignalState::Green, SpeedSelector::Unlimited}},
	AspectGate::Level};

// Level 5, BACC: one more row than ATB. The first row behind an occupied section is double red, with a speed limit that stops the train.
constexpr FixedBlockSystem kBacc = {levelValue(SignallingLevel::Bacc), true, 5,
	{{0, SignalState::Green, SpeedSelector::Unlimited}, {751, SignalState::RedRed, SpeedSelector::V751},
		{75, SignalState::Red, SpeedSelector::V75}, {180, SignalState::Yellow, SpeedSelector::Unlimited},
		{270, SignalState::Green, SpeedSelector::Unlimited}},
	AspectGate::Level};

// Levels 1 and 2, ETCS fixed block: the rows of level 0 with no speed limit on the red section. The two levels differ in their number only.
constexpr FixedBlockSystem etcsFixedBlock(SignallingLevel level) {
	return {levelValue(level), false, 4,
		{{0, SignalState::Green, SpeedSelector::Unlimited}, {75, SignalState::Red, SpeedSelector::Unlimited},
			{180, SignalState::Yellow, SpeedSelector::Unlimited}, {270, SignalState::Green, SpeedSelector::Unlimited}},
		AspectGate::LevelOrUnsetBehindOccupied};
}

// ETCS Level 1 Signalling System - Italian Version (SCMT)
constexpr FixedBlockSystem kEtcs1 = etcsFixedBlock(SignallingLevel::EtcsLevel1);
constexpr FixedBlockSystem kEtcs2 = etcsFixedBlock(SignallingLevel::EtcsLevel2);

// Gives the section the code, state and signal speed limit of the row.
void writeAspect(Section& section, const AspectRow& row, double v75, double v751) {
	section.code = row.code;
	section.state = row.state;
	double limit = 999;
	if (row.speed == SpeedSelector::V75)
		limit = v75;
	else if (row.speed == SpeedSelector::V751)
		limit = v751;
	for (int a = 0; a < section.total_arcs; a++) {
		section.arcs_in_signalling_block_section[a].signalSpeedLimit = limit;
	}
}

// Whether the ETCS 1 and 2 rows of a level write the aspect of a section behind an occupied one: when the section
// has that level, or when it has no level and the occupied section has that level.
bool levelWritesAspectBehind(int level, const Section& occupied, const Section& behind) {
	return behind.SignallingLevel == level || (behind.SignallingLevel == kSignallingLevelUnset && occupied.SignallingLevel == level);
}

// Whether row k of the system writes the section k blocks behind the occupied section h (k = 0 is the occupied section itself).
bool rowWritesSection(const FixedBlockSystem& rules, const Section* BS, int h, int k) {
	const bool onlyLevel = rules.gate == AspectGate::Level || (h == 1 && k == 1);
	if (onlyLevel)
		return BS[h - k].SignallingLevel == rules.level;
	return levelWritesAspectBehind(rules.level, BS[h], BS[h - k]);
}

// Writes the aspects of a fixed-block system behind every occupied section of the route, from the last section to the first. Near the start of
// the route the rows that would fall before it are left out.
void applyFixedBlockAspects(const FixedBlockSystem& rules, Section* BS, int blocks, const char* occupied, double v75, double v751) {
	if (rules.clearFirst) {
		// The aspects are rebuilt from the occupied sections on every step, so start from clear.
		// Otherwise a restriction stays on a section that nothing rewrites afterwards: the last
		// sections of the route once the last train has left, and the sections around a failed
		// section once the failure has ended.
		for (int h = 0; h < blocks; h++) {
			if (BS[h].SignallingLevel == rules.level)
				writeAspect(BS[h], rules.rows[rules.rowCount - 1], v75, v751);
		}
	}
	for (int h = blocks - 1; h >= 0; h--) {
		if (occupied[h] == 0)
			continue;
		for (int k = 0; k < rules.rowCount && k <= h; k++) {
			if (!rowWritesSection(rules, BS, h, k))
				continue;
			Section& section = BS[h - k];
			if (k == 0) {
				section.code = rules.rows[0].code;
				section.exit_speed = section.arcs_in_signalling_block_section[section.total_arcs - 1].speedInBraking;
			} else {
				writeAspect(section, rules.rows[k], v75, v751);
			}
		}
	}
}

// Sets the speed at the end of every section of the given level from the next section of the route. Levels 3 and 4 have their own
// pass in manageEtcs3TransitionsToOtherSignalling.
void applyBlockSpeedForLevel(Section* BS, int Blocks, int level) {
	// Setting signal speeds
	for (int h = Blocks - 2; h >= 0; h--) {
		if (BS[h].SignallingLevel == level) {
			// if the block section in front of BS[h] is occupied by a train then the speed limit at the end of the section must be 0
			if (BS[h + 1].code == 0) {
				BS[h].arcs_in_signalling_block_section[BS[h].total_arcs - 1].speedInBraking = 0;
			} else {
				double MinSpeedLim = BS[h + 1].arcs_in_signalling_block_section[0].speedLimit;
				if (BS[h + 1].arcs_in_signalling_block_section[0].signalSpeedLimit < MinSpeedLim)
					MinSpeedLim = BS[h + 1].arcs_in_signalling_block_section[0].signalSpeedLimit;
				// the speed limit at the end of block section BS[h] is MinSpeedLim
				BS[h].arcs_in_signalling_block_section[BS[h].total_arcs - 1].speedInBraking = MinSpeedLim;
			}
		}
	}
}
} // namespace

// Marks the occupied sections of levels 3 and 4 with code 0, so that the routines of the other levels see them. The movement authorities are made by ReportPositionToRBC.
void rbcSendsMasToRouteMixedSignalling(Route& R, const char* occupied) {
	// Occupying the block section in order to be seen by the other signalling system as well
	for (int h = R.N_Block_Sections - 1; h >= 0; h--) {
		if (occupied[h] != 0) {
			if ((R.sequence_of_block_sections[h].SignallingLevel == 3) || (R.sequence_of_block_sections[h].SignallingLevel == 4)) {
				R.sequence_of_block_sections[h].code = 0;
				R.sequence_of_block_sections[h].exit_speed = R.sequence_of_block_sections[h].arcs_in_signalling_block_section[R.sequence_of_block_sections[h].total_arcs - 1].speedInBraking;
			}
		}
	}
}

void manageEtcs3TransitionsToOtherSignalling(Section* BS, int Blocks) {
	// Setting signal limit speeds
	for (int h = Blocks - 2; h >= 0; h--) {

		if ((BS[h].SignallingLevel == 3) || (BS[h].SignallingLevel == 4)) {
			// if the block section in front of BLS[h] is occupied by a train and is not equipped with ETCS 3 then the train must stop at the end of signalling_block_sections[h]
			if ((BS[h + 1].code == 0) && (BS[h + 1].SignallingLevel != 3) && (BS[h + 1].SignallingLevel != 4)) {
				BS[h].arcs_in_signalling_block_section[BS[h].total_arcs - 1].speedInBraking = 0;
			} else { // In all the other cases instead the speed at the end of the block is the minimum between the infra speed and the signal speed limit of teh next block
				double MinSpeedLim = BS[h + 1].arcs_in_signalling_block_section[0].speedLimit;
				if (BS[h + 1].arcs_in_signalling_block_section[0].signalSpeedLimit < MinSpeedLim)
					MinSpeedLim = BS[h + 1].arcs_in_signalling_block_section[0].signalSpeedLimit;
				// the speed limit at the end of block section BLS[h] is MinSpeedLim
				BS[h].arcs_in_signalling_block_section[BS[h].total_arcs - 1].speedInBraking = MinSpeedLim;
			}
		}
	}
}

// Function to Release Block Sections when a train has passed over. This function must be applied especially for the block connected which are contained in the list BlocksConnected and when a train exits simulation
// connected has one flag per section of the route, nonzero when the section is in BlocksConnected. A connected section and the four sections
// before it get the code 270, the state green and no signal speed limit. The activation then writes the aspects behind the occupied sections
// again.
void releaseBlocksMixedSignalling(Section* BS, int Blocks, const char* connected) {
	for (int j = 0; j < Blocks; j++) {
		const int lastBehind = std::min(j + 4, Blocks - 1);
		const bool isBeforeConnected = std::any_of(connected + j + 1, connected + lastBehind + 1, [](char flag) { return flag != 0; });
		if (connected[j] == 0 && !isBeforeConnected)
			continue;
		BS[j].code = 270;
		BS[j].state = SignalState::Green;

		// clear signalSpeedLimit restrictions
		for (int k = 0; k < BS[j].total_arcs; k++) {
			BS[j].arcs_in_signalling_block_section[k].signalSpeedLimit = 999;
		}
	}
}

/***********************************************************************************************************************************************************************************************************/

namespace {
// Sets marks[n] to value for the number n of each ID in [first, last) (RunInfrastructure::sectionIdNumbers). An ID that no route
// section has gets no mark.
void markSectionIds(const RunInfrastructure& infra, std::list<std::string>::const_iterator first,
	std::list<std::string>::const_iterator last, std::vector<char>& marks, char value) {
	for (; first != last; ++first) {
		const auto number = infra.sectionIdNumbers.find(*first);
		if (number != infra.sectionIdNumbers.end())
			marks[static_cast<std::size_t>(number->second)] = value;
	}
}

// Sets flags[h] to the mark of the ID of section h of route routeIndex. The routes must be numbered since they last changed: a route
// without numbers, or with another number of them than of sections, throws std::logic_error.
void setRouteFlags(const RunInfrastructure& infra, int routeIndex, const std::vector<char>& marks, std::vector<char>& flags) {
	const auto r = static_cast<std::size_t>(routeIndex);
	const Route& route = infra.routes[r];
	if (r >= infra.routeSectionNumbers.size())
		throw std::logic_error("Route " + route.ID + " (route " + std::to_string(routeIndex) + ") has no section numbers; the numbers cover "
			+ std::to_string(infra.routeSectionNumbers.size()) + " of " + std::to_string(infra.routes.size()) + " routes");
	const std::vector<int>& numbers = infra.routeSectionNumbers[r];
	if (numbers.size() != static_cast<std::size_t>(route.N_Block_Sections))
		throw std::logic_error("Route " + route.ID + " (route " + std::to_string(routeIndex) + ") has "
			+ std::to_string(route.N_Block_Sections) + " sections but " + std::to_string(numbers.size()) + " section numbers");
	flags.resize(numbers.size());
	for (std::size_t h = 0; h < numbers.size(); ++h)
		flags[h] = marks[static_cast<std::size_t>(numbers[h])];
}

// The bit of routeLevelMask for a level.
constexpr unsigned levelBit(SignallingLevel level) {
	return 1u << levelValue(level);
}
} // namespace

unsigned routeLevelMask(const Route& route) {
	unsigned levels = 0;
	for (int h = 0; h < route.N_Block_Sections; h++) {
		const int level = route.sequence_of_block_sections[h].SignallingLevel;
		if (isValidSignallingLevel(level))
			levels |= 1u << level;
	}
	return levels;
}

// Function to activate mixed signalling areas
void activateMixedSignallingSystem(SimulationRun& run) {
	QEGTRAIN_PROFILE_SCOPE("worker/playback_step/compute/infrastructure_signalling_cleanup/activate_mixed_signalling", "worker",
		"worker/playback_step/compute/infrastructure_signalling_cleanup");
	activateMixedSignallingSystem(run, signalCode1, signalCode2);
}

void activateMixedSignallingSystem(SimulationRun& run, double redSpeed1, double redSpeed2) {
	// One mark for each numbered section ID, set while the ID is in BlocksOccupied. The entries that a route adds are marked
	// for that route only.
	std::vector<char> occupiedIds(run.infra.sectionIdNumbers.size(), 0);
	markSectionIds(run.infra, run.blocksOccupied.begin(), run.blocksOccupied.end(), occupiedIds, 1);
	std::vector<char> occupied;
	for (int i = 0; i < run.infra.numRoutes; i++) {
		// the sections of a single-track section held by a train of the other direction are occupied for this route only
		std::size_t singleTrackAdded = occupySingleTrackForRoute(run, i);
		Route& route = run.infra.routes[i];
		const auto firstAdded = std::prev(run.blocksOccupied.end(), static_cast<std::ptrdiff_t>(singleTrackAdded));
		// Bit n of levels is set when the route has a section of level n. The routine of a level writes only on sections of that level, or
		// behind an occupied section of that level, so a route without a section of the level skips it.
		const unsigned levels = routeLevelMask(route);
		if (levels != 0) {
			markSectionIds(run.infra, firstAdded, run.blocksOccupied.end(), occupiedIds, 1);
			setRouteFlags(run.infra, i, occupiedIds, occupied);
			// A train must be able to leave both halves before it enters a crossover. Walk forwards so this
			// route-local occupancy does not propagate recursively through adjacent crossover chains.
			for (int b = 0; b + 2 < route.N_Block_Sections; ++b) {
				const Section& first = route.sequence_of_block_sections[b];
				const Section& second = route.sequence_of_block_sections[b + 1];
				if ((first.SignallingLevel == 0 || first.SignallingLevel == 1 || first.SignallingLevel == 2 || first.SignallingLevel == 5)
					&& first.end_node.virtualSignal && second.start_node.virtualSignal && occupied[b + 2])
					occupied[b] = 1;
			}
			markSectionIds(run.infra, firstAdded, run.blocksOccupied.end(), occupiedIds, 0);
		}
		// Set all the speed limits coming from the Infrastructure
		if (!route.arcSpeedsSet) {
			setInfraSpeedLimits(route.sequence_of_block_sections.data(), route.N_Block_Sections);
			route.arcSpeedsSet = route.sectionsInOrder = true;
			for (int h = 0; h < route.N_Block_Sections; ++h) {
				const Section& section = route.sequence_of_block_sections[h];
				route.sectionsInOrder = route.sectionsInOrder && section.start_node.X <= section.end_node.X
					&& (h == 0 || route.sequence_of_block_sections[h - 1].end_node.X <= section.start_node.X);
			}
		} else {
			// The signals write only the last arc of a section, and the track speed limits stay as they are during a run.
			Section* const sections = route.sequence_of_block_sections.data();
			for (int h = 0; h < route.N_Block_Sections; ++h) {
				Arc& last = sections[h].arcs_in_signalling_block_section[sections[h].total_arcs - 1];
				last.speedInBraking = h + 1 < route.N_Block_Sections ? sections[h + 1].arcs_in_signalling_block_section[0].speedLimit : last.speedLimit;
			}
		}

		if ((levels & levelBit(SignallingLevel::Bacc)) != 0) {
			// Set the aspect of signals and Signal Speed Limits for BACC
			applyFixedBlockAspects(kBacc, route.sequence_of_block_sections.data(), route.N_Block_Sections, occupied.data(), redSpeed1,
				redSpeed2);
			applyBlockSpeedForLevel(route.sequence_of_block_sections.data(), route.N_Block_Sections, levelValue(SignallingLevel::Bacc));
		}

		if ((levels & levelBit(SignallingLevel::Atb)) != 0) {
			// Set the aspect of signals and signal speed limits for ATB
			applyFixedBlockAspects(kAtb, route.sequence_of_block_sections.data(), route.N_Block_Sections, occupied.data(), redSpeed1,
				redSpeed2);
			applyBlockSpeedForLevel(route.sequence_of_block_sections.data(), route.N_Block_Sections, levelValue(SignallingLevel::Atb));
		}

		if ((levels & levelBit(SignallingLevel::EtcsLevel1)) != 0) {
			// Set the aspect of signals and signal speed limits for ETCS Level 1
			applyFixedBlockAspects(kEtcs1, route.sequence_of_block_sections.data(), route.N_Block_Sections, occupied.data(), redSpeed1,
				redSpeed2);
			applyBlockSpeedForLevel(route.sequence_of_block_sections.data(), route.N_Block_Sections, levelValue(SignallingLevel::EtcsLevel1));
		}

		if ((levels & levelBit(SignallingLevel::EtcsLevel2)) != 0) {
			// Set the aspect of signals and signal speed limits for ETCS Level 2
			applyFixedBlockAspects(kEtcs2, route.sequence_of_block_sections.data(), route.N_Block_Sections, occupied.data(), redSpeed1,
				redSpeed2);
			applyBlockSpeedForLevel(route.sequence_of_block_sections.data(), route.N_Block_Sections, levelValue(SignallingLevel::EtcsLevel2));
		}

		if ((levels & (levelBit(SignallingLevel::EtcsLevel3) | levelBit(SignallingLevel::VirtualCoupling))) != 0) {
			// Mark the occupied sections of levels 3 and 4 and set their end speeds (the movement authorities come from ReportPositionToRBC)
			rbcSendsMasToRouteMixedSignalling(route, occupied.data());
			manageEtcs3TransitionsToOtherSignalling(route.sequence_of_block_sections.data(), route.N_Block_Sections);
		}

		for (; singleTrackAdded > 0; --singleTrackAdded)
			run.blocksOccupied.pop_back();
	}
}

// Function to Release all block sections in mixed signalling areas
void releaseMixedSignallingSystem(SimulationRun& run) {
	QEGTRAIN_PROFILE_SCOPE("worker/playback_step/compute/infrastructure_signalling_cleanup/release_mixed_signalling", "worker",
		"worker/playback_step/compute/infrastructure_signalling_cleanup");
	if (run.blocksConnected.empty())
		return;
	// One mark for each numbered section ID that is in BlocksConnected.
	std::vector<char> connectedIds(run.infra.sectionIdNumbers.size(), 0);
	markSectionIds(run.infra, run.blocksConnected.begin(), run.blocksConnected.end(), connectedIds, 1);
	std::vector<char> connected;
	for (int t = 0; t < run.infra.numRoutes; t++) {
		setRouteFlags(run.infra, t, connectedIds, connected);
		releaseBlocksMixedSignalling(run.infra.routes[t].sequence_of_block_sections.data(), run.infra.routes[t].N_Block_Sections, connected.data());
	}
}

// function to set mid-signals of double switches as virtual signals
void setVirtualSignals(SimulationRun& run) {
	for (int i = 0; i < run.infra.numBlocks; i++) {
		// 'virtual' signals (in the middle of double switches)
		if (run.infra.sections[i].trackLineId != -1 && run.infra.blockSets[run.infra.sections[i].trackLineId].len == 3 && fabs(run.infra.blockSets[run.infra.sections[i].trackLineId].member[run.infra.blockSets[run.infra.sections[i].trackLineId].len - 1].endNode.X - run.infra.blockSets[run.infra.sections[i].trackLineId].member[0].startNode.X - 0.030) < 0.0001) {
			// end_node is virtual
			if (run.infra.sections[i].start_node.X == run.infra.blockSets[run.infra.sections[i].trackLineId].member[0].startNode.X) {
				run.infra.sections[i].end_node.virtualSignal = true;
				// do the same for its connected signalling_block_sections (compound signalling_block_sections)
				for (int c = 0; c < run.infra.sections[i].N_ConnectedBS; c++) {
					for (int j = 0; j < run.infra.numBlocks; j++) {
						if (run.infra.sections[j].ID == run.infra.sections[i].IDConnectedBS[c]) {
							run.infra.sections[j].end_node.virtualSignal = true;
							break;
						}
					}
				}
			}
			// start_node is virtual
			else {
				run.infra.sections[i].start_node.virtualSignal = true;
				// do the same for its connected signalling_block_sections (compound signalling_block_sections)
				for (int c = 0; c < run.infra.sections[i].N_ConnectedBS; c++) {
					for (int j = 0; j < run.infra.numBlocks; j++) {
						if (run.infra.sections[j].ID == run.infra.sections[i].IDConnectedBS[c]) {
							run.infra.sections[j].start_node.virtualSignal = true;
							break;
						}
					}
				}
			}
		}
	}
}

// set virtual signals on routes from original signalling_block_sections (information is missed when creating routes)
void setRouteVirtualSignals(SimulationRun& run) {
	for (int r = 0; r < run.infra.numRoutes; r++) {
		for (int b = 0; b < run.infra.routes[r].N_Block_Sections; b++) {
			for (int i = 0; i < run.infra.numBlocks; i++) {
				if (run.infra.routes[r].sequence_of_block_sections[b].ID == run.infra.sections[i].ID) {
					// rev route
					if (run.infra.routes[r].reversed_direction) {
						if (run.infra.sections[i].start_node.virtualSignal) {
							run.infra.routes[r].sequence_of_block_sections[b].end_node.virtualSignal = true;
						}
						if (run.infra.sections[i].end_node.virtualSignal) {
							run.infra.routes[r].sequence_of_block_sections[b].start_node.virtualSignal = true;
						}
					}
					// non-rev route
					else {
						if (run.infra.sections[i].start_node.virtualSignal) {
							run.infra.routes[r].sequence_of_block_sections[b].start_node.virtualSignal = true;
						}
						if (run.infra.sections[i].end_node.virtualSignal) {
							run.infra.routes[r].sequence_of_block_sections[b].end_node.virtualSignal = true;
						}
					}
					break;
				}
			}
		}
	}
}

void resetSingleTrackLocks(SimulationRun& run) {
	RunInfrastructure& infra = run.infra;
	infra.singleTrackHeld.clear();
	infra.singleTrackReservations.clear();
	infra.singleTrackZones.clear();
	infra.singleTrackRouteZone.clear();
	infra.singleTrackZonesDerived = false;
	infra.singleTrackClosures.clear();
	infra.singleTrackKeptOut.clear();
	infra.singleTrackWayOutTrains.clear();
}

namespace {
// By section ID, the IDs of the sections that share track with it: itself and every section connected to it
// (Section::IDConnectedBS), in either direction, such as a main-track block and the switch section that overlaps it.
using SharedSections = std::unordered_map<std::string, std::unordered_set<std::string>>;

SharedSections sharedSectionsOfRoutes(const RunInfrastructure& infra) {
	SharedSections shared;
	for (const Route& route : infra.routes)
		for (int b = 0; b < route.N_Block_Sections; ++b) {
			const Section& section = route.sequence_of_block_sections[b];
			shared[section.ID].insert(section.ID);
			for (int c = 0; c < section.N_ConnectedBS; ++c) {
				shared[section.ID].insert(section.IDConnectedBS[c]);
				shared[section.IDConnectedBS[c]].insert(section.ID);
			}
		}
	return shared;
}

// Adds id and every section that shares track with it to ids.
void insertShared(std::unordered_set<std::string>& ids, const SharedSections& shared, const std::string& id) {
	const auto found = shared.find(id);
	if (found == shared.end())
		ids.insert(id);
	else
		ids.insert(found->second.begin(), found->second.end());
}

// Derives SingleTrackZone::waitBefore and exitUntil of every limit and route from the zones and their section IDs.
void deriveSingleTrackWaysOut(RunInfrastructure& infra, const std::vector<std::unordered_set<std::string>>& zones, const SharedSections& shared) {
	const std::size_t routeCount = infra.singleTrackZoneRoutes;
	for (std::size_t k = 0; k < infra.singleTrackZoneLimits; ++k) {
		auto zoneOf = [&](std::size_t limit, std::size_t r) -> SingleTrackZone& { return infra.singleTrackZones[limit * routeCount + r]; };
		for (std::size_t r = 0; r < routeCount; ++r) {
			zoneOf(k, r).waitBefore.assign(routeCount, -1);
			zoneOf(k, r).exitUntil.assign(routeCount, -1);
		}
		for (std::size_t out = 0; out < routeCount; ++out) {
			const SingleTrackZone& leaving = zoneOf(k, out);
			if (leaving.last < 0)
				continue;
			// The sections that route out uses after the zone, with the further zones that it passes.
			const Route& outRoute = infra.routes[out];
			std::unordered_set<std::string> after;
			for (int b = leaving.last + 1; b < outRoute.N_Block_Sections; ++b)
				insertShared(after, shared, outRoute.sequence_of_block_sections[b].ID);
			for (std::size_t m = 0; m < infra.singleTrackZoneLimits; ++m)
				if (m != k && zoneOf(m, out).last > leaving.last)
					after.insert(zones[m].begin(), zones[m].end());
			for (std::size_t in = 0; in < routeCount; ++in) {
				SingleTrackZone& entering = zoneOf(k, in);
				const Route& inRoute = infra.routes[in];
				if (entering.first < 0 || inRoute.reversed_direction == outRoute.reversed_direction)
					continue;
				int start = entering.first;
				while (start > 0 && after.count(inRoute.sequence_of_block_sections[start - 1].ID) != 0)
					--start;
				entering.waitBefore[out] = start;
				std::unordered_set<std::string> stretch;
				for (int b = start; b < entering.first; ++b)
					insertShared(stretch, shared, inRoute.sequence_of_block_sections[b].ID);
				int until = leaving.last;
				while (until + 1 < outRoute.N_Block_Sections && stretch.count(outRoute.sequence_of_block_sections[until + 1].ID) != 0)
					++until;
				zoneOf(k, out).exitUntil[in] = until;
			}
		}
	}
}
} // namespace

const SingleTrackZone& singleTrackZone(SimulationRun& run, std::size_t l, int routeIndex) {
	static const SingleTrackZone none;
	RunInfrastructure& infra = run.infra;
	if (!infra.singleTrackZonesDerived || infra.singleTrackZoneLimits != infra.singleTrackLimits.size() || infra.singleTrackZoneRoutes != infra.routes.size()) {
		infra.singleTrackZoneLimits = infra.singleTrackLimits.size();
		infra.singleTrackZoneRoutes = infra.routes.size();
		infra.singleTrackZones.assign(infra.singleTrackZoneLimits * infra.singleTrackZoneRoutes, SingleTrackZone());
		infra.singleTrackRouteZone.assign(infra.singleTrackZoneRoutes, 0);
		std::vector<std::unordered_set<std::string>> zones(infra.singleTrackZoneLimits);
		const SharedSections shared = sharedSectionsOfRoutes(infra);
		for (std::size_t k = 0; k < infra.singleTrackZoneLimits; ++k) {
			const auto& limit = infra.singleTrackLimits[k];
			std::unordered_set<std::string>& zone = zones[k];
			zone = {std::get<0>(limit), std::get<1>(limit), std::get<2>(limit), std::get<3>(limit)};
			for (const Route& route : infra.routes) {
				int first = -1, last = -1;
				for (int b = 0; b < route.N_Block_Sections; ++b) {
					const std::string& id = route.sequence_of_block_sections[b].ID;
					if (id == std::get<0>(limit) || id == std::get<1>(limit)) {
						if (first < 0)
							first = b;
						last = b;
					}
				}
				if (first >= 0 && last > first)
					for (int b = first; b <= last; ++b)
						zone.insert(route.sequence_of_block_sections[b].ID);
			}
			// A section that shares track with a zone section belongs to the zone too: a train on the main-track block of an
			// end switch blocks the switch section, so it waits in front of that block.
			const std::unordered_set<std::string> plain = zone;
			for (const std::string& id : plain)
				insertShared(zone, shared, id);
			for (std::size_t r = 0; r < infra.singleTrackZoneRoutes; ++r) {
				SingleTrackZone& onRoute = infra.singleTrackZones[k * infra.singleTrackZoneRoutes + r];
				const Route& route = infra.routes[r];
				for (int b = 0; b < route.N_Block_Sections; ++b) {
					const Section& section = route.sequence_of_block_sections[b];
					if (zone.count(section.ID) == 0)
						continue;
					if (onRoute.first < 0)
						onRoute.first = b;
					onRoute.last = b;
					onRoute.sectionIDs.push_back(section.ID);
					infra.singleTrackRouteZone[r] = 1;
					const double from = section.start_node.X * 1000, to = section.end_node.X * 1000;
					auto& intervals = onRoute.intervals;
					if (!intervals.empty() && intervals.back().first < intervals.back().second && from < to && intervals.back().second == from)
						intervals.back().second = to;
					else
						intervals.emplace_back(from, to);
				}
			}
		}
		deriveSingleTrackWaysOut(infra, zones, shared);
		// The zone that each route passes next after each zone.
		for (std::size_t r = 0; r < infra.singleTrackZoneRoutes; ++r)
			for (std::size_t k = 0; k < infra.singleTrackZoneLimits; ++k) {
				SingleTrackZone& onRoute = infra.singleTrackZones[k * infra.singleTrackZoneRoutes + r];
				for (std::size_t m = 0; m < infra.singleTrackZoneLimits && onRoute.last >= 0; ++m) {
					const int first = infra.singleTrackZones[m * infra.singleTrackZoneRoutes + r].first;
					if (m != k && first > onRoute.last
						&& (onRoute.next < 0 || first < infra.singleTrackZones[static_cast<std::size_t>(onRoute.next) * infra.singleTrackZoneRoutes + r].first))
						onRoute.next = static_cast<int>(m);
				}
			}
		// Where each route of the same direction joins the stretch between each zone and the next one.
		for (std::size_t r = 0; r < infra.singleTrackZoneRoutes; ++r)
			for (std::size_t k = 0; k < infra.singleTrackZoneLimits; ++k) {
				SingleTrackZone& onRoute = infra.singleTrackZones[k * infra.singleTrackZoneRoutes + r];
				if (onRoute.next < 0)
					continue;
				const std::size_t next = static_cast<std::size_t>(onRoute.next) * infra.singleTrackZoneRoutes;
				const Route& route = infra.routes[r];
				std::unordered_set<std::string> stretch;
				for (int b = onRoute.last + 1; b < infra.singleTrackZones[next + r].first; ++b)
					stretch.insert(route.sequence_of_block_sections[b].ID);
				onRoute.nextStretchFrom.assign(infra.singleTrackZoneRoutes, -1);
				for (std::size_t q = 0; q < infra.singleTrackZoneRoutes; ++q) {
					const Route& other = infra.routes[q];
					for (int b = 0; other.reversed_direction == route.reversed_direction && b < infra.singleTrackZones[next + q].first; ++b)
						if (stretch.count(other.sequence_of_block_sections[b].ID) != 0) {
							onRoute.nextStretchFrom[q] = b;
							break;
						}
				}
			}
		infra.singleTrackZonesDerived = true;
	}
	if (l >= infra.singleTrackZoneLimits || routeIndex < 0 || static_cast<std::size_t>(routeIndex) >= infra.singleTrackZoneRoutes)
		return none;
	return infra.singleTrackZones[l * infra.singleTrackZoneRoutes + routeIndex];
}

bool singleTrackRouteHasZone(SimulationRun& run, int routeIndex) {
	singleTrackZone(run, 0, routeIndex);
	const std::vector<char>& routeZone = run.infra.singleTrackRouteZone;
	return routeIndex >= 0 && static_cast<std::size_t>(routeIndex) < routeZone.size() && routeZone[routeIndex] != 0;
}

std::size_t occupySingleTrackForRoute(SimulationRun& run, int routeIndex) {
	std::size_t added = 0;
	if (routeIndex < 0 || routeIndex >= static_cast<int>(run.infra.routes.size()))
		return added;
	const int direction = run.infra.routes[routeIndex].reversed_direction ? -1 : 1;
	for (std::size_t l = 0; l < run.infra.singleTrackHeld.size(); ++l) {
		if (run.infra.singleTrackHeld[l] == 0 || run.infra.singleTrackHeld[l] == direction)
			continue;
		for (const std::string& id : singleTrackZone(run, l, routeIndex).sectionIDs) {
			if (std::find(run.blocksOccupied.begin(), run.blocksOccupied.end(), id) != run.blocksOccupied.end())
				continue;
			run.blocksOccupied.push_back(id);
			++added;
		}
	}
	// A closed way out closes the zone to the route as well, for a train that is already past the way out.
	const std::vector<int>& closures = run.infra.singleTrackClosures;
	const Route& route = run.infra.routes[routeIndex];
	for (std::size_t l = 0; l < run.infra.singleTrackLimits.size(); ++l) {
		const std::size_t slot = l * run.infra.routes.size() + routeIndex;
		if (slot >= closures.size() || closures[slot] < 0 || closures[slot] >= route.N_Block_Sections)
			continue;
		for (int b : {closures[slot], singleTrackZone(run, l, routeIndex).first}) {
			const std::string& id = route.sequence_of_block_sections[b].ID;
			if (std::find(run.blocksOccupied.begin(), run.blocksOccupied.end(), id) != run.blocksOccupied.end())
				continue;
			run.blocksOccupied.push_back(id);
			++added;
		}
	}
	return added;
}

// constructor
StationBoundarySection::StationBoundarySection(Section* entrance, bool direction, Section* exit)
	: entrance(entrance), direction(direction), exit(exit) {}

// function to protect station interlocking area
void StationBoundarySection::protectEntrance(SimulationRun& run, int sectionIndex, int routeIndex) {
	bool needToBlock = false;

	if (run.infra.routes[routeIndex].sequence_of_block_sections[sectionIndex].ID == entrance->ID && direction == run.infra.routes[routeIndex].reversed_direction) {
		std::vector<std::string> sectionsAhead;

		// collect sections ahead
		for (int i = sectionIndex + 1; i < run.infra.routes[routeIndex].N_Block_Sections; i++) {
			sectionsAhead.push_back(run.infra.routes[routeIndex].sequence_of_block_sections[i].ID);

			// reached exit of station protected area
			if (exit && exit->ID == run.infra.routes[routeIndex].sequence_of_block_sections[i].ID) {
				break;
			}
		}

		// block entrance if any signalling_block_sections ahead is occupied
		for (int i = 0; i < static_cast<int>(sectionsAhead.size()); i++) {
			for (auto occ = run.blocksOccupied.begin(); occ != run.blocksOccupied.end(); ++occ) {
				if (sectionsAhead[i] == *occ) {
					needToBlock = true;
					break;
				}
			}
			if (needToBlock) {
				break;
			}
		}
	}

	if (needToBlock == true) {
		// block section ahead in route of train
		int h = sectionIndex, Prev_Block = h - 1;
		if (h == 0)
			Prev_Block = 0;

		occupyBlockAndConnected(run, run.infra.routes[routeIndex].sequence_of_block_sections[h],
			run.infra.routes[routeIndex].sequence_of_block_sections[Prev_Block], -1, -1);

		return;
	}

	// release section ahead if still occupied because of protection on previous timestep
	releaseLastBlockAndConnected(run, run.infra.routes[routeIndex].sequence_of_block_sections[sectionIndex]);
}

namespace {
bool runtimeIncidentHasEnd(const SimulationIncident& incident) {
	return incident.hasEndSeconds || incident.endSeconds != 0.0;
}

bool trainOccurrence(const std::string& trainDesc, std::string& serviceId, int& occurrence) {
	const std::size_t separator = trainDesc.rfind('-');
	if (separator == std::string::npos || separator == 0 || separator + 1 >= trainDesc.size())
		return false;
	try {
		std::size_t parsed = 0;
		occurrence = std::stoi(trainDesc.substr(separator + 1), &parsed);
		if (parsed != trainDesc.size() - separator - 1 || occurrence < 1)
			return false;
	} catch (const std::exception&) {
		return false;
	}
	serviceId = trainDesc.substr(0, separator);
	return true;
}

bool breakdownMatchesTrain(const SimulationIncident& incident, const std::string& trainDesc) {
	std::string serviceId;
	int occurrence = 0;
	if (!trainOccurrence(trainDesc, serviceId, occurrence) || serviceId != incident.target)
		return false;
	return !incident.hasOccurrence || occurrence == incident.occurrence;
}

bool breakdownActive(const SimulationIncident& incident, const std::string& trainDesc,
	int timestepIndex) {
	if (incident.type != IncidentType::TrainBreakdown || !breakdownMatchesTrain(incident, trainDesc)
		|| timestepIndex < incident.startSeconds)
		return false;
	return !runtimeIncidentHasEnd(incident) || timestepIndex < incident.endSeconds;
}
} // namespace

const SimulationIncident* Active_Train_Breakdown(const SimulationRun& run, const std::string& trainDesc, int timestepIndex) {
	const SimulationIncident* strictestCap = nullptr;
	const SimulationIncident* runEnd = nullptr;
	for (const auto& incident : run.incidents) {
		if (!breakdownActive(incident, trainDesc, timestepIndex))
			continue;
		if (incident.hasReducedSpeed) {
			if (!strictestCap || incident.reducedSpeedKmh < strictestCap->reducedSpeedKmh)
				strictestCap = &incident;
		} else if (incident.endsRun) {
			if (!runEnd)
				runEnd = &incident;
		} else {
			return &incident;
		}
	}
	return strictestCap ? strictestCap : runEnd;
}

std::vector<const SimulationIncident*> Active_Train_Breakdowns(const SimulationRun& run, const std::string& trainDesc, int timestepIndex) {
	std::vector<const SimulationIncident*> active;
	for (const auto& incident : run.incidents)
		if (breakdownActive(incident, trainDesc, timestepIndex))
			active.push_back(&incident);
	return active;
}

bool Incident_Holds_Train(const SimulationRun& run, const std::string& trainDesc, int timestepIndex) {
	const SimulationIncident* incident = Active_Train_Breakdown(run, trainDesc, timestepIndex);
	return incident != nullptr && !incident->hasReducedSpeed && !incident->endsRun;
}

// Gives the route an End of Authority in front of its section b, for the trains of the direction of the route.
// The authority is anchored on the section before b, at its end node: a train braking for it stops inside that
// section, and the stopped-at-EoA release check only fires when the train's current section matches the MA's BSID.
// description names what the authority stands for. With routeIndex only the trains of that route obey it. The authority
// lasts for the current step only: the list is cleared at the start of every step.
static void addEndOfAuthorityBeforeSection(SimulationRun& run, const Route& route, int b, const std::string& description, int routeIndex = -1) {
	const Section& section = route.sequence_of_block_sections[b];
	const int anchorIndex = (b > 0) ? b - 1 : b;
	const Section& anchor = route.sequence_of_block_sections[anchorIndex];
	const double anchorDist = (b > 0)
		? (anchor.end_node.X - anchor.start_node.X) * 1000
		: 0;
	MovementAuthority MA;
	MA.BSID = anchor.ID;
	MA.type = AuthorityKind::SignalFailure;
	MA.typePart = AuthorityTrainEnd::Front;
	MA.ReversedDirection = route.reversed_direction;
	MA.EoA_Dist_From_BSID_Beg = anchorDist;
	// The place in the scene of the entry of section b, which every train maps back onto its own route.
	MA.AbsPosEoA = anchor.GeoXBegNode + (route.reversed_direction ? -anchorDist : anchorDist);
	MA.TrainInfo.trainDescription = description;
	MA.TrainInfo.Position = MA.AbsPosEoA;
	MA.TrainInfo.TrainSpeed = 0;
	MA.TrainInfo.Acceleration = 0;
	MA.TrainInfo.CurrentSectionID = anchor.ID;
	MA.TrainInfo.NextSectionID = section.ID;
	MA.routeIndex = routeIndex;
	for (const auto& existing : run.etcsMa)
		if (existing.BSID == MA.BSID && std::abs(existing.AbsPosEoA - MA.AbsPosEoA) < 0.001
			&& existing.TrainInfo.trainDescription == MA.TrainInfo.trainDescription && existing.routeIndex == MA.routeIndex)
			return;
	run.etcsMa.push_back(MA);
}

// Apply active signal_failure and track_closure incidents to the mixed signalling state.
// The affected sections join BlocksOccupied so aspect-driven levels turn red, and
// each one gets an End-of-Authority at its entry so moving-block trains brake
// for it; occupancy alone never reaches the EVC of ETCS level 3 and 4 trains.
void Apply_Signal_Failures_Mixed_Signalling(SimulationRun& run, int timestepIndex) {
	for (const auto& inc : run.incidents) {
		if ((inc.type != IncidentType::SignalFailure && inc.type != IncidentType::TrackClosure)
			|| timestepIndex < inc.startSeconds)
			continue;
		if (runtimeIncidentHasEnd(inc) && timestepIndex > inc.endSeconds) {
			// The aspects a failure set are only cleared for sections in BlocksConnected,
			// which a train puts there when it leaves a section. Nothing enters a failed
			// section, so hand it over for release on the first step after the failure.
			if (timestepIndex - 1 <= inc.endSeconds)
				for (const auto& secID : inc.resolvedSectionIDs)
					if (std::find(run.blocksConnected.begin(), run.blocksConnected.end(), secID) == run.blocksConnected.end())
						run.blocksConnected.push_back(secID);
			continue;
		}
		const std::string description = (inc.type == IncidentType::TrackClosure ? "track_closure:" : "signal_failure:")
			+ (inc.id.empty() ? inc.target : inc.id);
		for (const auto& secID : inc.resolvedSectionIDs) {
			bool occupied = false;
			for (const auto& occ : run.blocksOccupied) {
				if (occ == secID) {
					occupied = true;
					break;
				}
			}
			if (!occupied)
				run.blocksOccupied.push_back(secID);

			for (int r = 0; r < run.infra.numRoutes; r++) {
				for (int b = 0; b < run.infra.routes[r].N_Block_Sections; b++) {
					if (run.infra.routes[r].sequence_of_block_sections[b].ID != secID)
						continue;
					addEndOfAuthorityBeforeSection(run, run.infra.routes[r], b, description);
					break;
				}
			}
		}
	}
}

// Each signalled stretch on a route against the holder gets a direction-filtered entry stop authority. Fixed-block
// aspects alone may become restrictive after a train has passed their braking point, so levels 0..5 all obey it.
// A closed way out gets an authority in front of its first section and in front of the zone, for the trains of its route only.
void Apply_Single_Track_Authorities_Mixed_Signalling(SimulationRun& run) {
	const std::vector<int>& closures = run.infra.singleTrackClosures;
	for (std::size_t slot = 0; slot < closures.size() && !run.infra.routes.empty(); ++slot) {
		const std::size_t l = slot / run.infra.routes.size();
		const int r = static_cast<int>(slot % run.infra.routes.size());
		const Route& route = run.infra.routes[r];
		if (closures[slot] < 0 || closures[slot] >= route.N_Block_Sections || l >= run.infra.singleTrackLimits.size())
			continue;
		for (int b : {closures[slot], singleTrackZone(run, l, r).first}) {
			const int level = route.sequence_of_block_sections[b].SignallingLevel;
			if (level >= 0 && level <= 5)
				addEndOfAuthorityBeforeSection(run, route, b, kSingleTrackAuthorityPrefix + std::get<0>(run.infra.singleTrackLimits[l]), r);
		}
	}
	for (std::size_t l = 0; l < run.infra.singleTrackHeld.size() && l < run.infra.singleTrackLimits.size(); ++l) {
		if (run.infra.singleTrackHeld[l] == 0)
			continue;
		const std::string description = kSingleTrackAuthorityPrefix + std::get<0>(run.infra.singleTrackLimits[l]);
		for (int r = 0; r < static_cast<int>(run.infra.routes.size()); r++) {
			const Route& route = run.infra.routes[r];
			if ((route.reversed_direction ? -1 : 1) == run.infra.singleTrackHeld[l])
				continue;
			// the zone lists its sections of this route in route order
			const std::vector<std::string>& zone = singleTrackZone(run, l, r).sectionIDs;
			std::size_t next = 0;
			bool previousInZone = false;
			for (int b = 0; b < route.N_Block_Sections && next < zone.size(); b++) {
				const Section& section = route.sequence_of_block_sections[b];
				const bool inZone = section.ID == zone[next];
				if (inZone) {
					++next;
					if (!previousInZone && section.SignallingLevel >= 0 && section.SignallingLevel <= 5)
						addEndOfAuthorityBeforeSection(run, route, b, description);
				}
				previousInZone = inZone;
			}
		}
	}
}
