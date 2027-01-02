#include "fast/FastModel.h"

#include "simulation/NoneId.h"
#include "simulation/SimulationRun.h"

#include <algorithm>
#include <stdexcept>

namespace fast {

int Names::add(const std::string& text) {
	if (isNoneId(text))
		return -1;
	const auto added = numbers_.emplace(text, static_cast<int>(texts_.size()));
	if (added.second)
		texts_.push_back(text);
	return added.first->second;
}

int Names::find(const std::string& text) const {
	const auto found = numbers_.find(text);
	return found == numbers_.end() ? -1 : found->second;
}

const std::string& Names::text(int number) const {
	static const std::string none = kNoneId;
	return number < 0 ? none : texts_[static_cast<std::size_t>(number)];
}

namespace {

int addConnected(FastModel& model, const Section& section) {
	const int begin = static_cast<int>(model.connected.size());
	for (int c = 0; c < section.N_ConnectedBS; ++c)
		model.connected.push_back(model.sectionIds.add(section.IDConnectedBS[c]));
	return begin;
}

ArcM arcOf(FastModel& model, const Arc& arc) {
	ArcM made;
	made.startX = arc.startNode.X;
	made.endX = arc.endNode.X;
	made.startM = arc.startNode.X * 1000;
	made.endM = arc.endNode.X * 1000;
	made.gradient = arc.gradient;
	made.curvature = arc.curvature;
	made.speedLimit = arc.speedLimit;
	made.station = model.stations.add(arc.endNode.stationName);
	made.respectOrder = arc.endNode.respectOrder;
	return made;
}

void addRoute(FastModel& model, const Route& route) {
	RouteM made;
	made.firstSection = static_cast<int>(model.routeSections.size());
	made.sectionCount = route.N_Block_Sections;
	made.reversed = route.reversed_direction;
	made.startX = route.x_of_start_node;
	made.endX = route.x_of_end_node;
	made.endM = route.x_of_end_node * 1000;
	made.originalReference = route.OriginalRefReversedRoute;
	made.restrictions = route.speedRestrictions;
	for (int h = 0; h < route.N_Block_Sections; ++h) {
		const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
		RouteSectionM made2;
		made2.id = model.sectionIds.add(section.ID);
		made2.firstArc = static_cast<int>(model.arcs.size());
		made2.arcCount = section.total_arcs;
		made2.startX = section.start_node.X;
		made2.endX = section.end_node.X;
		made2.startM = section.start_node.X * 1000;
		made2.endM = section.end_node.X * 1000;
		made2.geoBegin = section.GeoXBegNode;
		made2.geoEnd = section.GeoXEndNode;
		made2.switchStart = section.XStartSwitch;
		made2.switchEnd = section.XEndSwitch;
		made2.level = section.SignallingLevel;
		made2.trackLine = section.trackLineId;
		made2.diverging = section.withSwitchDiv;
		made2.startVirtual = section.start_node.virtualSignal;
		made2.endVirtual = section.end_node.virtualSignal;
		made2.connectedBegin = addConnected(model, section);
		made2.connectedCount = section.N_ConnectedBS;
		for (int a = 0; a < section.total_arcs; ++a) {
			model.arcs.push_back(arcOf(model, section.arcs_in_signalling_block_section[static_cast<std::size_t>(a)]));
			if (a > 0)
				model.arcs[model.arcs.size() - 2].innerTarget = model.arcs.back().speedLimit;
		}
		if (section.SignallingLevel >= 0 && section.SignallingLevel < 32)
			made.levels |= 1U << static_cast<unsigned>(section.SignallingLevel);
		model.routeSections.push_back(made2);
	}
	model.routes.push_back(std::move(made));
}

TrainM trainOf(FastModel& model, const Train& train) {
	TrainM made;
	made.route = train.indexOfRoute;
	made.length = train.train_length;
	made.wagons = train.number_of_wagons;
	made.tractionUnitMass = train.emptyTrain.tractionUnitMass;
	made.wagonMass = train.emptyTrain.wagonMass;
	made.emptyMassFactor = train.emptyTrain.massFactor;
	made.emptyDeceleration = train.emptyTrain.deceleration;
	made.emergencyDeceleration = train.emergencyDeceleration;
	made.controlDelay = train.controlDelaySeconds;
	made.maxSpeed = train.max_train_speed;
	made.gravity = train.g;
	made.frontalArea = train.frontal_wagon_area;
	made.resistance = train.resistanceCoefficient;
	made.jerk = train.Jerk;
	made.performance = train.servicePerformancePercent;
	made.bands = train.velocityIntervals;
	std::copy(std::begin(train.Vlb), std::end(train.Vlb), made.bandLow);
	std::copy(std::begin(train.Vub), std::end(train.Vub), made.bandHigh);
	std::copy(std::begin(train.C0), std::end(train.C0), made.c0);
	std::copy(std::begin(train.C1), std::end(train.C1), made.c1);
	std::copy(std::begin(train.C2), std::end(train.C2), made.c2);
	made.startX = train.Start_Node_X;
	made.service = model.services.add(train.serviceId);
	made.occurrence = train.serviceOccurrence;
	made.capacity = train.MAX_OnBoard_Passengers;
	for (int s = 0; s < train.numStations; ++s) {
		const Node& node = train.Stations[static_cast<std::size_t>(s)];
		StopM stop;
		stop.station = model.stations.add(node.stationName);
		stop.platform = model.platformNames.add(node.stationPlatformId);
		stop.platformNumber = train.stationPlatformNumber[s];
		stop.section = train.stationBlockSection[s];
		stop.arc = train.stationArc[s];
		stop.x = node.X;
		made.stops.push_back(stop);
	}
	return made;
}

} // namespace

FastModel buildFastModel(SimulationRun& run) {
	FastModel model;
	model.settings = run.settings;
	model.steps = static_cast<int>(run.settings.times);
	model.signallingDelay = run.signallingDelay;
	model.incidents = run.incidents;

	for (const Train& train : run.trains)
		model.descriptions.add(train.trainDescription);
	if (model.descriptions.count() != run.numTrains)
		throw std::runtime_error("The trains of the run do not have different descriptions");

	for (const Route& route : run.infra.routes)
		addRoute(model, route);
	for (const Train& train : run.trains)
		model.trains.push_back(trainOf(model, train));
	for (const SimulationIncident& incident : run.incidents)
		for (const std::string& id : incident.resolvedSectionIDs)
			model.sectionIds.add(id);

	// Every ID that an occupied section can bring in: the infrastructure sections, those connected to them and the blocks that a
	// diverging switch section names.
	std::vector<std::pair<int, int>> connectedOf; // by infrastructure section: begin and count
	for (const Section& section : run.infra.sections) {
		model.sectionIds.add(section.ID);
		const int begin = addConnected(model, section);
		connectedOf.emplace_back(begin, section.N_ConnectedBS);
	}
	for (int id = 0; id < model.sectionIds.count(); ++id) { // the count grows while the named blocks are added
		ConnectedSectionIdentity fallback;
		const std::string text = model.sectionIds.text(id);
		SectionIdM made;
		if (const ConnectedSectionIdentity* const identity = run.infra.connectedSectionIdentity(text, fallback)) {
			made.parsed = true;
			made.firstBlock = model.sectionIds.add(identity->firstBlockId);
			made.secondBlock = model.sectionIds.add(identity->secondBlockId);
			made.firstCoordinate = identity->firstCoordinate;
			made.secondCoordinate = identity->secondCoordinate;
		}
		model.ids.push_back(made);
	}
	for (std::size_t i = run.infra.sections.size(); i-- > 0;) { // backwards, so that the first section of an ID stays
		const Section& section = run.infra.sections[i];
		const int id = model.sectionIds.find(section.ID);
		if (id < 0)
			continue;
		SectionIdM& made = model.ids[static_cast<std::size_t>(id)];
		made.infraSection = static_cast<int>(i);
		made.level = section.SignallingLevel;
		made.diverging = section.withSwitchDiv;
		made.connectedBegin = connectedOf[i].first;
		made.connectedCount = connectedOf[i].second;
	}

	std::vector<std::vector<PlaceM>> places(model.ids.size());
	for (std::size_t r = 0; r < model.routes.size(); ++r)
		for (int h = 0; h < model.routes[r].sectionCount; ++h) {
			const int id = model.sectionsOf(model.routes[r])[h].id;
			if (id >= 0)
				places[static_cast<std::size_t>(id)].push_back({static_cast<int>(r), h});
		}
	for (std::size_t id = 0; id < places.size(); ++id) {
		model.ids[id].placesBegin = static_cast<int>(model.places.size());
		model.ids[id].placesCount = static_cast<int>(places[id].size());
		model.places.insert(model.places.end(), places[id].begin(), places[id].end());
	}

	// The other descriptions that an authority can carry
	for (const SimulationIncident& incident : run.incidents)
		if (incident.type == IncidentType::SignalFailure || incident.type == IncidentType::TrackClosure)
			model.descriptions.add((incident.type == IncidentType::TrackClosure ? "track_closure:" : "signal_failure:")
				+ (incident.id.empty() ? incident.target : incident.id));
	for (const auto& limit : run.infra.singleTrackLimits)
		model.descriptions.add(kSingleTrackAuthorityPrefix + std::get<0>(limit));
	return model;
}

} // namespace fast
