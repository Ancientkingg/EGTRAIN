#include "scene/SceneReferences.h"

#include "scene/SectionInventory.h"
#include "scene/SectionReference.h"

#include <algorithm>

namespace {

std::string quoted(const std::string& text) {
	return "'" + text + "'";
}

void replaceId(std::string& value, const std::string& oldId, const std::string& newId) {
	if (value == oldId)
		value = newId;
}

} // namespace

std::vector<std::string> sceneBlockReferenceComponents(const std::string& reference) {
	std::vector<std::string> components;
	for (const std::string& part : sectionReferenceParts(reference))
		if (const std::optional<SectionReferencePart> parsed = parseSectionReferencePart(part))
			components.push_back(parsed->blockId);
	return components;
}

std::string sceneRewriteBlockReference(const std::string& reference, const std::string& oldId,
	const std::string& newId) {
	if (reference == oldId)
		return newId;

	std::string rewritten;
	for (std::string part : sectionReferenceParts(reference)) {
		const std::optional<SectionReferencePart> parsed = parseSectionReferencePart(part);
		// The block id starts after the '@' of a wrapped part.
		if (parsed && parsed->blockId == oldId)
			part.replace(part.front() == '@' ? 1 : 0, oldId.size(), newId);
		if (!rewritten.empty())
			rewritten += '/';
		rewritten += part;
	}
	return rewritten;
}

std::vector<std::string> sceneDirectDeleteConsumers(const SceneModel& model, const std::string& facet,
	const std::string& id, const std::string& scope) {
	std::vector<std::string> consumers;
	const auto add = [&consumers](const std::string& description) {
		if (!description.empty() && std::find(consumers.begin(), consumers.end(), description) == consumers.end())
			consumers.push_back(description);
	};
	const auto sectionUsesBlock = [&id](const SceneSectionInventory& inventory, const std::string& reference) {
		const std::vector<std::string> components = sceneBlockReferenceComponents(reference);
		if (std::find(components.begin(), components.end(), id) != components.end())
			return true;
		const SceneSectionDescriptor* section = inventory.resolve(reference);
		return section && (section->sourceBlockId == id || section->firstBlockId == id || section->secondBlockId == id);
	};
	// The words that name a track closure or speed restriction before its id.
	const auto trackIncident = [](const SceneIncident& incident) {
		return std::string(incident.type == IncidentType::TrackClosure ? "track-closure incident " : "speed-restriction incident ");
	};
	const auto sectionUsesConnection = [](const SceneSectionInventory& inventory, const std::string& connectionId,
										   const std::string& reference) {
		const SceneSectionDescriptor* section = inventory.resolve(reference);
		return section && section->sourceConnectionId == connectionId;
	};

	if (facet == "tracks") {
		for (const auto& node : model.nodes)
			if (node.trackId == id)
				add("node " + quoted(node.id));
		for (const auto& arc : model.arcs)
			if (arc.trackId == id)
				add("arc " + quoted(arc.id));
		for (const auto& block : model.blocks)
			if (block.trackId == id)
				add("block " + quoted(block.id));
		for (const auto& area : model.signallingAreas)
			if (area.trackId == id)
				add("signalling area " + quoted(area.id));
	} else if (facet == "nodes") {
		for (const auto& arc : model.arcs)
			if (arc.fromNodeId == id || arc.toNodeId == id)
				add("arc " + quoted(arc.id) + " endpoint");
		for (const auto& connection : model.connections)
			if (connection.fromNodeId == id || connection.toNodeId == id)
				add("connection " + quoted(connection.id) + " endpoint");
		for (const auto& station : model.stations)
			for (const auto& platform : station.platforms)
				if (std::find(platform.nodeIds.begin(), platform.nodeIds.end(), id) != platform.nodeIds.end())
					add("platform " + quoted(platform.id) + " at station " + quoted(station.id));
		for (const auto& scenario : model.scenarios)
			for (const auto& incident : scenario.incidents)
				if (isTrackIncident(incident.type)
					&& (incident.fromNodeId == id || incident.toNodeId == id))
					add(trackIncident(incident) + quoted(incident.id) + " in scenario " + quoted(scenario.id));
	} else if (facet == "blocks" || facet == "connections") {
		const SceneSectionInventory inventory = buildSceneSectionInventory(model);
		const auto usesSection = [&](const std::string& reference) {
			return facet == "blocks" ? sectionUsesBlock(inventory, reference)
									 : sectionUsesConnection(inventory, id, reference);
		};
		for (const auto& route : model.routes)
			for (const auto& token : route.blocks)
				if (usesSection(token)) {
					add("route " + quoted(route.id) + " section " + quoted(token));
					break;
				}
		for (const auto& signal : model.signals)
			if (usesSection(signal.protectedSection))
				add("signal " + quoted(signal.id) + " protected section " + quoted(signal.protectedSection));
		for (const auto& scenario : model.scenarios)
			for (const auto& incident : scenario.incidents) {
				if (incident.type == IncidentType::SignalFailure && usesSection(incident.target))
					add("signal-failure incident " + quoted(incident.id) + " in scenario " + quoted(scenario.id));
				if (isTrackIncident(incident.type)
					&& std::any_of(incident.sections.begin(), incident.sections.end(), usesSection))
					add(trackIncident(incident) + quoted(incident.id) + " in scenario " + quoted(scenario.id));
			}
		for (const auto& dependency : model.blockDependencies)
			if (usesSection(dependency.block) || usesSection(dependency.dependsOn))
				add("block dependency " + quoted(dependency.block) + " -> " + quoted(dependency.dependsOn));
		for (const auto& restriction : model.singleTrackRestrictions)
			if (usesSection(restriction.startBlock) || usesSection(restriction.endBlock)
				|| usesSection(restriction.protectedStartBlock) || usesSection(restriction.protectedEndBlock))
				add("single-track restriction " + quoted(restriction.startBlock) + " -> " + quoted(restriction.endBlock));
		for (const auto& boundary : model.stationBoundaries)
			if (usesSection(boundary.entranceBlock) || (boundary.hasExitBlock && usesSection(boundary.exitBlock)))
				add("station boundary " + quoted(boundary.entranceBlock) + " -> " + quoted(boundary.exitBlock));
	} else if (facet == "stations") {
		for (const auto& service : model.services)
			for (const auto& stop : service.stops)
				if (stop.stationId == id)
					add("service " + quoted(service.id) + " stop");
		for (const auto& scenario : model.scenarios)
			for (const auto& delay : scenario.entranceDelays)
				if (delay.stationId == id)
					add("entrance delay for service " + quoted(delay.serviceId) + " in scenario " + quoted(scenario.id));
		for (const auto& scenario : model.scenarios)
			for (const auto& measure : scenario.measures)
				if (measure.fromStationId == id)
					add("measure " + quoted(measure.id) + " in scenario " + quoted(scenario.id));
		for (const auto& scenario : model.scenarios)
			for (const auto& incident : scenario.incidents)
				if (incident.endAtStation == id && incident.endAtStation != kEndAtNextStation)
					add("breakdown incident " + quoted(incident.id) + " in scenario " + quoted(scenario.id));
		for (const auto& scenario : model.scenarios)
			for (const auto& timetableSwitch : scenario.timetableSwitches)
				if (std::any_of(timetableSwitch.transitions.begin(), timetableSwitch.transitions.end(),
						[&id](const SceneTimetableTransition& transition) {
							return transition.endAtStation == id && transition.endAtStation != kEndAtNextStation;
						}))
					add("timetable switch " + quoted(timetableSwitch.id) + " in scenario " + quoted(scenario.id));
		for (const auto& connection : model.rollingStockConnections)
			if (connection.stationId == id)
				add("rolling stock connection " + quoted(connection.id));
		for (const auto& connection : model.transferConnections)
			if (connection.stationId == id)
				add("transfer connection " + quoted(connection.id));
		for (const auto& passenger : model.passengers)
			for (const auto& journey : passenger.journeys) {
				if (journey.originStationId == id || journey.destinationStationId == id)
					add("passenger " + quoted(passenger.id) + " journey " + quoted(journey.id));
				for (const auto& leg : journey.legs)
					if (leg.originStationId == id || leg.destinationStationId == id)
						add("passenger " + quoted(passenger.id) + " leg " + quoted(leg.id));
			}
		for (const auto& slice : model.passengerDemand)
			if (std::any_of(slice.cells.begin(), slice.cells.end(), [&id](const ScenePassengerDemandCell& cell) {
					return cell.originStationId == id || cell.destinationStationId == id;
				}))
				add("demand slice " + quoted(slice.id));
		const std::vector<std::string>& controlled = model.settings.dwellControlStations;
		if (std::find(controlled.begin(), controlled.end(), id) != controlled.end())
			add("the stations of dwell time control in Traffic Management");
	} else if (facet == "platforms") {
		for (const auto& service : model.services)
			for (const auto& stop : service.stops)
				if (stop.stationId == scope && stop.platformId == id)
					add("service " + quoted(service.id) + " stop at station " + quoted(scope));
	} else if (facet == "signals") {
		for (const auto& scenario : model.scenarios)
			for (const auto& incident : scenario.incidents)
				if (incident.type == IncidentType::SignalFailure && incident.target == id)
					add("signal-failure incident " + quoted(incident.id) + " in scenario " + quoted(scenario.id));
	} else if (facet == "routes") {
		for (const auto& service : model.services)
			if (service.route == id)
				add("service " + quoted(service.id));
	} else if (facet == "train_unit") {
		for (const auto& composition : model.compositions)
			if (std::find(composition.units.begin(), composition.units.end(), id) != composition.units.end())
				add("composition " + quoted(composition.id));
	} else if (facet == "composition") {
		for (const auto& service : model.services)
			if (service.composition == id)
				add("service " + quoted(service.id));
	} else if (facet == "service") {
		for (const auto& scenario : model.scenarios) {
			for (const auto& incident : scenario.incidents)
				if (incident.type == IncidentType::TrainBreakdown && incident.target == id)
					add("breakdown incident " + quoted(incident.id) + " in scenario " + quoted(scenario.id));
			for (const auto& delay : scenario.entranceDelays)
				if (delay.serviceId == id)
					add("entrance delay in scenario " + quoted(scenario.id));
			for (const auto& measure : scenario.measures)
				if (measure.serviceId == id || measure.returnServiceId == id)
					add("measure " + quoted(measure.id) + " in scenario " + quoted(scenario.id));
			for (const auto& timetableSwitch : scenario.timetableSwitches)
				if (std::any_of(timetableSwitch.transitions.begin(), timetableSwitch.transitions.end(),
						[&id](const SceneTimetableTransition& transition) {
							return transition.serviceId == id || transition.continueAsServiceId == id;
						}))
					add("timetable switch " + quoted(timetableSwitch.id) + " in scenario " + quoted(scenario.id));
		}
		for (const auto& passenger : model.passengers)
			for (const auto& journey : passenger.journeys)
				for (const auto& leg : journey.legs)
					if (leg.serviceId == id)
						add("passenger " + quoted(passenger.id) + " leg " + quoted(leg.id));
		for (const auto& connection : model.rollingStockConnections)
			if (connection.fromServiceId == id || connection.toServiceId == id)
				add("rolling stock connection " + quoted(connection.id));
		for (const auto& connection : model.transferConnections)
			if (connection.fromServiceId == id || connection.toServiceId == id)
				add("transfer connection " + quoted(connection.id));
		const std::vector<std::string>& coupling = model.settings.virtualCouplingServices;
		if (std::find(coupling.begin(), coupling.end(), id) != coupling.end())
			add("the services that couple in Case Settings");
		const std::vector<std::string>& controlled = model.settings.dwellControlServices;
		if (std::find(controlled.begin(), controlled.end(), id) != controlled.end())
			add("the services of dwell time control in Traffic Management");
		for (const auto& station : model.stations) {
			const std::vector<std::string>& excepted = station.minimumDwellExceptServices;
			if (std::find(excepted.begin(), excepted.end(), id) != excepted.end())
				add("the minimum dwell exceptions of station " + quoted(station.id));
		}
		for (const auto& variant : model.timetables)
			if (std::find(variant.replaces.begin(), variant.replaces.end(), id) != variant.replaces.end())
				add("timetable variant " + quoted(variant.id));
	} else if (facet == "timetable") {
		for (const auto& service : model.services)
			if (service.timetable == id)
				add("service " + quoted(service.id));
		for (const auto& scenario : model.scenarios)
			for (const auto& timetableSwitch : scenario.timetableSwitches)
				if (timetableSwitch.timetable == id)
					add("timetable switch " + quoted(timetableSwitch.id) + " in scenario " + quoted(scenario.id));
	}
	return consumers;
}

void sceneRewriteTrackReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	for (auto& node : model.nodes)
		replaceId(node.trackId, oldId, newId);
	for (auto& arc : model.arcs)
		replaceId(arc.trackId, oldId, newId);
	for (auto& block : model.blocks)
		replaceId(block.trackId, oldId, newId);
	for (auto& area : model.signallingAreas)
		replaceId(area.trackId, oldId, newId);
	for (auto& view : model.trackViews)
		replaceId(view.trackId, oldId, newId);
}

void sceneRewriteNodeReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	for (auto& arc : model.arcs) {
		replaceId(arc.fromNodeId, oldId, newId);
		replaceId(arc.toNodeId, oldId, newId);
	}
	for (auto& connection : model.connections) {
		replaceId(connection.fromNodeId, oldId, newId);
		replaceId(connection.toNodeId, oldId, newId);
	}
	for (auto& station : model.stations)
		for (auto& platform : station.platforms)
			for (auto& nodeId : platform.nodeIds)
				replaceId(nodeId, oldId, newId);
	for (auto& scenario : model.scenarios)
		for (auto& incident : scenario.incidents)
			if (isTrackIncident(incident.type)) {
				replaceId(incident.fromNodeId, oldId, newId);
				replaceId(incident.toNodeId, oldId, newId);
			}
}

void sceneRewriteBlockReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	const auto rewrite = [&oldId, &newId](std::string& reference) {
		reference = sceneRewriteBlockReference(reference, oldId, newId);
	};
	for (auto& route : model.routes)
		for (auto& reference : route.blocks)
			rewrite(reference);
	for (auto& dependency : model.blockDependencies) {
		rewrite(dependency.block);
		rewrite(dependency.dependsOn);
	}
	for (auto& restriction : model.singleTrackRestrictions) {
		rewrite(restriction.startBlock);
		rewrite(restriction.endBlock);
		rewrite(restriction.protectedStartBlock);
		rewrite(restriction.protectedEndBlock);
	}
	for (auto& boundary : model.stationBoundaries) {
		rewrite(boundary.entranceBlock);
		if (boundary.hasExitBlock)
			rewrite(boundary.exitBlock);
	}
	for (auto& scenario : model.scenarios)
		for (auto& incident : scenario.incidents) {
			if (incident.type == IncidentType::SignalFailure)
				rewrite(incident.target);
			else if (isTrackIncident(incident.type))
				for (auto& sectionRef : incident.sections)
					rewrite(sectionRef);
		}
	for (auto& signal : model.signals)
		if (!signal.protectedSection.empty())
			rewrite(signal.protectedSection);
}

void sceneRewriteStationReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	for (auto& service : model.services)
		for (auto& stop : service.stops)
			replaceId(stop.stationId, oldId, newId);
	for (auto& scenario : model.scenarios) {
		for (auto& delay : scenario.entranceDelays)
			replaceId(delay.stationId, oldId, newId);
		for (auto& measure : scenario.measures)
			replaceId(measure.fromStationId, oldId, newId);
		// A named end never becomes next, which names the next station; the validator reports the station instead.
		for (auto& incident : scenario.incidents)
			if (incident.endAtStation != kEndAtNextStation && newId != kEndAtNextStation)
				replaceId(incident.endAtStation, oldId, newId);
		for (auto& timetableSwitch : scenario.timetableSwitches)
			for (auto& transition : timetableSwitch.transitions)
				if (transition.endAtStation != kEndAtNextStation && newId != kEndAtNextStation)
					replaceId(transition.endAtStation, oldId, newId);
	}
	for (auto& station : model.settings.dwellControlStations)
		replaceId(station, oldId, newId);
	for (auto& connection : model.rollingStockConnections)
		replaceId(connection.stationId, oldId, newId);
	for (auto& connection : model.transferConnections)
		replaceId(connection.stationId, oldId, newId);
	for (auto& passenger : model.passengers)
		for (auto& journey : passenger.journeys) {
			replaceId(journey.originStationId, oldId, newId);
			replaceId(journey.destinationStationId, oldId, newId);
			for (auto& leg : journey.legs) {
				replaceId(leg.originStationId, oldId, newId);
				replaceId(leg.destinationStationId, oldId, newId);
			}
		}
	for (auto& slice : model.passengerDemand)
		for (auto& cell : slice.cells) {
			replaceId(cell.originStationId, oldId, newId);
			replaceId(cell.destinationStationId, oldId, newId);
		}
}

void sceneRewritePlatformReferences(SceneModel& model, const std::string& stationId, const std::string& oldId,
	const std::string& newId) {
	for (auto& service : model.services)
		for (auto& stop : service.stops)
			if (stop.stationId == stationId)
				replaceId(stop.platformId, oldId, newId);
}

void sceneMovePlatformReferences(SceneModel& model, const std::string& platformId,
	const std::string& fromStationId, const std::string& toStationId) {
	for (auto& service : model.services)
		for (auto& stop : service.stops)
			if (stop.stationId == fromStationId && stop.platformId == platformId)
				stop.stationId = toStationId;
}

void sceneRewriteSignalReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	for (auto& scenario : model.scenarios)
		for (auto& incident : scenario.incidents)
			if (incident.type == IncidentType::SignalFailure)
				replaceId(incident.target, oldId, newId);
}

void sceneRewriteRouteReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	for (auto& service : model.services)
		replaceId(service.route, oldId, newId);
}

void sceneRewriteTrainUnitReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	for (auto& composition : model.compositions)
		for (auto& unitId : composition.units)
			replaceId(unitId, oldId, newId);
}

void sceneRewriteCompositionReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	for (auto& service : model.services)
		replaceId(service.composition, oldId, newId);
}

void sceneRewriteServiceReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	for (auto& scenario : model.scenarios) {
		for (auto& delay : scenario.entranceDelays)
			replaceId(delay.serviceId, oldId, newId);
		for (auto& incident : scenario.incidents)
			if (incident.type == IncidentType::TrainBreakdown)
				replaceId(incident.target, oldId, newId);
		for (auto& measure : scenario.measures) {
			replaceId(measure.serviceId, oldId, newId);
			replaceId(measure.returnServiceId, oldId, newId);
		}
		for (auto& timetableSwitch : scenario.timetableSwitches)
			for (auto& transition : timetableSwitch.transitions) {
				replaceId(transition.serviceId, oldId, newId);
				replaceId(transition.continueAsServiceId, oldId, newId);
			}
	}
	for (auto& passenger : model.passengers)
		for (auto& journey : passenger.journeys)
			for (auto& leg : journey.legs)
				replaceId(leg.serviceId, oldId, newId);
	for (auto& service : model.settings.virtualCouplingServices)
		replaceId(service, oldId, newId);
	for (auto& service : model.settings.dwellControlServices)
		replaceId(service, oldId, newId);
	for (auto& station : model.stations)
		for (auto& service : station.minimumDwellExceptServices)
			replaceId(service, oldId, newId);
	for (auto& connection : model.rollingStockConnections) {
		replaceId(connection.fromServiceId, oldId, newId);
		replaceId(connection.toServiceId, oldId, newId);
	}
	for (auto& connection : model.transferConnections) {
		replaceId(connection.fromServiceId, oldId, newId);
		replaceId(connection.toServiceId, oldId, newId);
	}
	for (auto& variant : model.timetables)
		for (auto& service : variant.replaces)
			replaceId(service, oldId, newId);
}

void sceneRewriteTimetableReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	for (auto& service : model.services)
		replaceId(service.timetable, oldId, newId);
	for (auto& scenario : model.scenarios)
		for (auto& timetableSwitch : scenario.timetableSwitches)
			replaceId(timetableSwitch.timetable, oldId, newId);
}

void sceneRewriteScenarioReferences(SceneModel& model, const std::string& oldId, const std::string& newId) {
	replaceId(model.defaultScenarioId, oldId, newId);
}

const SceneTrainUnit* sceneTrainUnitById(const SceneModel& model, const std::string& id) {
	for (const SceneTrainUnit& unit : model.trainUnits) {
		if (unit.id == id)
			return &unit;
	}
	return nullptr;
}
