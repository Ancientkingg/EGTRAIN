#ifndef FAST_MODEL_H
#define FAST_MODEL_H

#include "simulation/InitialParameters.h"
#include "simulation/Signalling.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct SimulationRun;

/// The fast engine: the step rules of simulation/ on numbers instead of strings and lists.
///
/// A FastModel is what does not change while a run goes on, a FastState what does. Both are made from a SimulationRun that
/// the scene builders filled, so the fast engine reads no scene itself. Each phase of runSimulationStep has one function in
/// FastEngine.h that gives the same values to the last bit, and fast_tool shadow compares the two after every phase.
namespace fast {

/// Strings that the engine compares get a number. -1 stands for kNoneId.
class Names {
public:
	int add(const std::string& text);
	/// The number of text, or -1 when it has none.
	int find(const std::string& text) const;
	const std::string& text(int number) const;
	int count() const { return static_cast<int>(texts_.size()); }

private:
	std::unordered_map<std::string, int> numbers_;
	std::vector<std::string> texts_;
};

/// An arc of a section of a route. Positions are route positions.
struct ArcM {
	double startX = 0, endX = 0; ///< In kilometres, as in Node::X.
	double startM = 0, endM = 0; ///< X * 1000, as the reference computes it in each comparison.
	double gradient = 0, curvature = 0, speedLimit = 0;
	double innerTarget = 0; ///< speedInBraking of an arc that is not the last of its section: the limit of the next arc.
	int station = -1;		///< FastModel::stations number of endNode.stationName.
	bool respectOrder = false;
};

/// A section on a route. What the signalling writes on it is in FastState (code, aspect, signalLimit, endSpeed), at the same index.
struct RouteSectionM {
	int id = -1; ///< FastModel::sectionIds number.
	int firstArc = 0, arcCount = 0;
	double startX = 0, endX = 0, startM = 0, endM = 0;
	double geoBegin = 0, geoEnd = 0; ///< GeoXBegNode and GeoXEndNode.
	double switchStart = 0, switchEnd = 0; ///< XStartSwitch and XEndSwitch.
	int level = 0;
	int trackLine = -1;
	bool diverging = false;					  ///< withSwitchDiv.
	bool startVirtual = false, endVirtual = false; ///< virtualSignal of the end nodes.
	int connectedBegin = 0, connectedCount = 0;	   ///< IDConnectedBS, in FastModel::connected.
};

/// What a section ID means wherever it is used, on a route or not.
struct SectionIdM {
	int infraSection = -1;			  ///< Index in RunInfrastructure::sections, or -1.
	int level = 0;					  ///< Of that section.
	bool diverging = false;			  ///< Of that section.
	bool parsed = false;			  ///< The ID is that of a diverging switch section, so the next four are set.
	int firstBlock = -1, secondBlock = -1;		///< Section numbers of ConnectedSectionIdentity.
	double firstCoordinate = 0, secondCoordinate = 0; ///< In kilometres.
	int connectedBegin = 0, connectedCount = 0; ///< IDConnectedBS of the infrastructure section, in FastModel::connected.
	/// The places of this ID on the routes, in FastModel::places.
	int placesBegin = 0, placesCount = 0;
};

struct PlaceM {
	int route = 0, section = 0; ///< section counts from the start of the route.
};

struct RouteM {
	int firstSection = 0, sectionCount = 0; ///< In FastModel::routeSections.
	bool reversed = false;
	double startX = 0, endX = 0; ///< x_of_start_node and x_of_end_node, in kilometres.
	double endM = 0;
	double originalReference = -1; ///< OriginalRefReversedRoute.
	unsigned levels = 0;		   ///< Bit n is set when the route has a section of level n.
	std::vector<RouteSpeedRestriction> restrictions;
};

struct StopM {
	int station = -1;  ///< FastModel::stations number of the name.
	int platform = -1; ///< FastModel::platformNames number of stationPlatformId.
	int platformNumber = 0;
	int section = -1, arc = -1; ///< stationBlockSection and stationArc.
	double x = 0;				///< Stations[s].X, in kilometres.
};

struct TrainM {
	int route = 0;
	double length = 0, wagons = 0;
	double tractionUnitMass = 0, wagonMass = 0, emptyMassFactor = 0, emptyDeceleration = 0; ///< emptyTrain.
	double emergencyDeceleration = 0, controlDelay = 0;
	double maxSpeed = 0, gravity = 0, frontalArea = 0, resistance = 0, jerk = 0;
	double performance = 100;
	int bands = 0;
	double bandLow[20] = {}, bandHigh[20] = {}, c0[20] = {}, c1[20] = {}, c2[20] = {};
	double startX = 0; ///< Start_Node_X when the run starts.
	int service = -1;  ///< FastModel::services number.
	int occurrence = 1;
	int capacity = 0;
	std::vector<StopM> stops;
};

/// Everything that stays the same during a run.
struct FastModel {
	InitialParameters settings{0};
	int steps = 0;
	double signallingDelay = 0;

	Names sectionIds;
	Names stations;
	Names platformNames;
	Names services;
	/// The descriptions that authorities carry. The trains come first, so that a number below trains.size() is a train index.
	Names descriptions;

	std::vector<RouteM> routes;
	std::vector<RouteSectionM> routeSections;
	std::vector<ArcM> arcs;
	std::vector<SectionIdM> ids;
	std::vector<int> connected;
	std::vector<PlaceM> places;
	std::vector<TrainM> trains;
	std::vector<SimulationIncident> incidents;

	const RouteSectionM* sectionsOf(const RouteM& route) const { return routeSections.data() + route.firstSection; }
};

/// Reads the model from a run that the builders filled and that has not been stepped.
FastModel buildFastModel(SimulationRun& run);

} // namespace fast

#endif // FAST_MODEL_H
