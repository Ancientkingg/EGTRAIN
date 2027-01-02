#include "fast/FastState.h"

#include "simulation/SimulationRun.h"

#include <cmath>
#include <cstring>
#include <sstream>

namespace fast {
namespace {

AuthorityS authorityOf(const FastModel& model, const MovementAuthority& authority) {
	AuthorityS made;
	made.section = model.sectionIds.find(authority.BSID);
	made.kind = authority.type;
	made.part = authority.typePart;
	made.reversed = authority.type != AuthorityKind::None && authority.ReversedDirection; // not set by the constructor
	made.passedOn = authority.passedOn;
	made.absolute = authority.AbsPosEoA;
	made.relative = authority.RelativePosEoA;
	made.fromSection = authority.EoA_Dist_From_BSID_Beg;
	made.who = model.descriptions.find(authority.TrainInfo.trainDescription);
	made.position = authority.TrainInfo.Position;
	made.speed = authority.TrainInfo.TrainSpeed;
	made.acceleration = authority.TrainInfo.Acceleration;
	made.currentSection = model.sectionIds.find(authority.TrainInfo.CurrentSectionID);
	made.nextSection = model.sectionIds.find(authority.TrainInfo.NextSectionID);
	made.route = authority.routeIndex;
	return made;
}

double at(const std::vector<double>& values, int step) {
	return step >= 0 && step < static_cast<int>(values.size()) ? values[static_cast<std::size_t>(step)] : 0.0;
}

void captureTrain(const SimulationRun& run, const FastModel& model, const Train& train, int t, TrainS& state) {
	state.headBefore = at(train.instant_spatial_position, t - 1);
	state.speedBefore = at(train.instant_train_speed, t - 1);
	state.head = at(train.instant_spatial_position, t);
	state.speed = at(train.instant_train_speed, t);
	state.power = at(train.instant_train_power_consumption, t);
	state.powerBefore = at(train.instant_train_power_consumption, t - 1);
	state.effort = at(train.instant_train_tractive_effort, t);
	state.energy = at(train.instant_train_energy_consumption, t);
	state.energyBefore = at(train.instant_train_energy_consumption, t - 1);
	state.sectionUnderHead = t >= 0 && t < static_cast<int>(train.instant_block_section_occupied.size())
		? train.instant_block_section_occupied[static_cast<std::size_t>(t)]
		: Train::kNoBlockSection;
	state.departureTime = train.departure_time;
	state.departureNotBefore = train.departureNotBefore;
	state.startX = train.Start_Node_X;
	state.entrySection = train.entrySection;
	state.entered = train.CanEnter;
	state.out = train.OutOfSimulation;
	state.entries = train.counter2;
	state.endTime = train.End_Time;
	state.firstActive = train.earliestActiveTrajectoryIndex;
	state.massFactor = train.massFactor;
	state.tractionUnitMass = train.mass_of_traction_unit;
	state.wagonMass = train.massPerWagonAxle;
	state.mass = train.total_train_mass;
	state.deceleration = train.max_train_decelaration;
	state.temp = train.temp;
	state.stop = train.stop;
	state.counter = train.counter;
	state.branch = train.stepBranch;
	state.gradientException = train.GradientExceptionInBraking;
	state.targetX = train.Xobmin;
	state.targetV = train.Vobmin;
	state.previousX = train.previousXob;
	state.previousV = train.previousVob;
	state.currentX = train.currentXob;
	state.currentV = train.currentVob;
	state.planSteps = train.BrakStep;
	const auto planned = train.BrakStep >= 0 ? static_cast<std::ptrdiff_t>(train.BrakStep) + 1 : 0;
	state.planHead.assign(train.Sbrak.begin(), train.Sbrak.begin() + planned);
	state.planSpeed.assign(train.Vbrak.begin(), train.Vbrak.begin() + planned);
	state.ownStop = train.ownStop;
	state.ownStopIsAuthority = train.ownStopIsAuthority;
	state.fixedAuthorityEnd = train.fixedAuthorityEnd;
	state.leastBraking = train.leastBraking;
	state.brakingForAuthority = train.BrakingForEoA;
	state.stoppedForAuthority = train.IsTrainStoppedForEoA;
	state.stopsForTrainAhead = train.stopsForTrainAhead;
	state.lastReceived = authorityOf(model, train.Last_Received_MA);
	state.lastStoppedAt = authorityOf(model, train.Last_MA_StoppedAt);
	state.coupleAt = authorityOf(model, train.Predicted_MA_To_CoupleAt);
	state.coupling = train.IsTrainCoupling;
	state.following = train.IsTrainInFollowingMode;
	state.decoupling = train.IsInUnintentionalDecoupling;
	state.followingSteps = train.CounterFollowingMode;
	state.leader = model.descriptions.find(train.LeadingTrainInFollowingMode);
	state.growingMarginTarget = train.growingMarginTarget;
	state.extraMarginApplied = train.targetExtraMarginApplied;
	state.speedMarginFloor = train.targetSpeedMarginFloor;
	state.brakingMarginFloor = train.targetBrakingMarginFloor;
	state.coupledPositionError = train.coupledPositionErrorM;

	state.underSection = -1;
	const Route& route = run.infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
	if (train.Bs.total_arcs > 0)
		for (int h = 0; h < route.N_Block_Sections && state.underSection < 0; ++h)
			if (route.sequence_of_block_sections[static_cast<std::size_t>(h)].ID == train.Bs.ID)
				state.underSection = h;
	state.underCode = train.Bs.code;
	state.underAspect = train.Bs.state;

	state.stops.resize(static_cast<std::size_t>(train.numStations));
	for (int s = 0; s < train.numStations; ++s) {
		StopS& stop = state.stops[static_cast<std::size_t>(s)];
		const Node& node = train.Stations[static_cast<std::size_t>(s)];
		stop.stepStopped = static_cast<int>(node.StepStopped);
		stop.stopTime = node.StopTime;
		stop.scheduledArrival = train.ScheduledArrivals[s];
		stop.scheduledDeparture = train.ScheduledDepartures[s];
		stop.arrival = train.StationArrivals[s];
		stop.standStart = train.StationStandStarts[s];
		stop.departure = train.StationDepartures[s];
		stop.arrivalName = model.stations.find(train.StationArrivalNames[s]);
	}
	state.atServiceStop = train.StoppedForServiceStop;
	state.currentStop = model.stations.find(train.CurrentServiceStop);
	state.currentPlatform = model.platformNames.find(train.CurrentServiceStopPlatform);
	state.currentPlatformNumber = train.currentServiceStopPlatformNumber;

	state.runEndStop = train.runEndStop;
	state.runStartStop = train.runStartStop;
	state.runEndStandUntil = train.runEndStandUntil;
	state.shortCallStop = train.shortCallStop;
	state.shortCallMetres = train.shortCallMetres;
	state.partAhead = train.partAhead;
	state.joinPartner = train.joinPartner;
	state.joinStand = train.joinStandMetres;
	state.joinCapFrom = train.joinCapFromMetres;
	state.joinApproachClear = train.joinApproachClear;
	state.joinApproachLatched = train.joinApproachLatched;
	state.leftAtStop = train.leftNetworkAtStop;
	state.standby = train.standby;
	state.continuesIn = train.continuesIn;
	state.formedIn = train.formedIn;
	state.takeover.clear();
	for (const std::string& id : train.takeoverSectionIds)
		state.takeover.push_back(model.sectionIds.find(id));
	state.connectionHold = train.connectionHold;
	state.connectionHeldStop = train.connectionHeldStop;
	state.connectionReadyStep = train.connectionReadyStep;
	state.terminationRequested = train.destinationTerminationRequested;
	state.terminated = train.destinationTerminated;
	state.onBoard = train.Current_OnBoard_Passengers;
}

void captureList(const FastModel& model, const std::list<std::string>& list, std::vector<int>& numbers, std::vector<std::uint8_t>& marks) {
	numbers.clear();
	marks.assign(static_cast<std::size_t>(model.sectionIds.count()), 0);
	for (const std::string& id : list) {
		const int number = model.sectionIds.find(id);
		numbers.push_back(number);
		if (number >= 0)
			marks[static_cast<std::size_t>(number)] = 1;
	}
}

bool same(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0 || a == b; } // 0.0 and -0.0 act the same
bool same(int a, int b) { return a == b; }
bool same(bool a, bool b) { return a == b; }
bool same(SignalState a, SignalState b) { return a == b; }

class Differences {
public:
	Differences(int most) : most_(most) {}
	bool full() const { return count_ >= most_; }
	template <typename T>
	void check(const std::string& where, const char* field, const T& expected, const T& actual) {
		if (full() || same(expected, actual))
			return;
		++count_;
		text_.precision(17);
		text_ << "  " << where << ' ' << field << ": expected " << print(expected) << ", got " << print(actual) << '\n';
	}
	template <typename T>
	void checkList(const std::string& where, const char* field, const std::vector<T>& expected, const std::vector<T>& actual) {
		check(where, (std::string(field) + " size").c_str(), static_cast<int>(expected.size()), static_cast<int>(actual.size()));
		for (std::size_t i = 0; i < expected.size() && i < actual.size() && !full(); ++i)
			check(where, (std::string(field) + '[' + std::to_string(i) + ']').c_str(), expected[i], actual[i]);
	}
	std::string text() const { return text_.str(); }

private:
	static double print(double value) { return value; }
	static int print(int value) { return value; }
	static int print(bool value) { return value; }
	static int print(std::uint8_t value) { return value; }
	static int print(SignalState value) { return static_cast<int>(value); }
	static bool same(std::uint8_t a, std::uint8_t b) { return a == b; }
	template <typename T>
	static bool same(const T& a, const T& b) { return fast::same(a, b); }
	int most_, count_ = 0;
	std::ostringstream text_;
};

void compareAuthority(Differences& out, const std::string& where, const AuthorityS& a, const AuthorityS& b) {
#define FAST_CHECK(field) out.check(where, #field, a.field, b.field)
	out.check(where, "kind", static_cast<int>(a.kind), static_cast<int>(b.kind));
	out.check(where, "part", static_cast<int>(a.part), static_cast<int>(b.part));
	FAST_CHECK(section);
	FAST_CHECK(reversed);
	FAST_CHECK(passedOn);
	FAST_CHECK(absolute);
	FAST_CHECK(relative);
	FAST_CHECK(fromSection);
	FAST_CHECK(who);
	FAST_CHECK(position);
	FAST_CHECK(speed);
	FAST_CHECK(acceleration);
	FAST_CHECK(currentSection);
	FAST_CHECK(nextSection);
	FAST_CHECK(route);
}

void compareTrain(Differences& out, const std::string& where, const TrainS& a, const TrainS& b) {
	FAST_CHECK(headBefore);
	FAST_CHECK(speedBefore);
	FAST_CHECK(head);
	FAST_CHECK(speed);
	FAST_CHECK(branch);
	FAST_CHECK(power);
	FAST_CHECK(effort);
	FAST_CHECK(energy);
	FAST_CHECK(sectionUnderHead);
	FAST_CHECK(departureTime);
	FAST_CHECK(departureNotBefore);
	FAST_CHECK(startX);
	FAST_CHECK(entrySection);
	FAST_CHECK(entered);
	FAST_CHECK(out);
	FAST_CHECK(entries);
	FAST_CHECK(endTime);
	FAST_CHECK(firstActive);
	FAST_CHECK(massFactor);
	FAST_CHECK(mass);
	FAST_CHECK(deceleration);
	FAST_CHECK(temp);
	FAST_CHECK(stop);
	FAST_CHECK(counter);
	FAST_CHECK(gradientException);
	FAST_CHECK(targetX);
	FAST_CHECK(targetV);
	FAST_CHECK(previousX);
	FAST_CHECK(previousV);
	FAST_CHECK(currentX);
	FAST_CHECK(currentV);
	FAST_CHECK(planSteps);
	out.checkList(where, "planHead", a.planHead, b.planHead);
	out.checkList(where, "planSpeed", a.planSpeed, b.planSpeed);
	FAST_CHECK(ownStop);
	FAST_CHECK(ownStopIsAuthority);
	FAST_CHECK(fixedAuthorityEnd);
	FAST_CHECK(leastBraking);
	FAST_CHECK(brakingForAuthority);
	FAST_CHECK(stoppedForAuthority);
	FAST_CHECK(stopsForTrainAhead);
	compareAuthority(out, where + " lastReceived", a.lastReceived, b.lastReceived);
	compareAuthority(out, where + " lastStoppedAt", a.lastStoppedAt, b.lastStoppedAt);
	compareAuthority(out, where + " coupleAt", a.coupleAt, b.coupleAt);
	FAST_CHECK(coupling);
	FAST_CHECK(following);
	FAST_CHECK(decoupling);
	FAST_CHECK(followingSteps);
	FAST_CHECK(leader);
	FAST_CHECK(growingMarginTarget);
	FAST_CHECK(extraMarginApplied);
	FAST_CHECK(speedMarginFloor);
	FAST_CHECK(brakingMarginFloor);
	FAST_CHECK(coupledPositionError);
	FAST_CHECK(underSection);
	FAST_CHECK(underCode);
	FAST_CHECK(underAspect);
	FAST_CHECK(atServiceStop);
	FAST_CHECK(currentStop);
	FAST_CHECK(currentPlatform);
	FAST_CHECK(currentPlatformNumber);
	FAST_CHECK(runEndStop);
	FAST_CHECK(runStartStop);
	FAST_CHECK(runEndStandUntil);
	FAST_CHECK(shortCallStop);
	FAST_CHECK(shortCallMetres);
	FAST_CHECK(partAhead);
	FAST_CHECK(joinPartner);
	FAST_CHECK(joinStand);
	FAST_CHECK(joinCapFrom);
	FAST_CHECK(joinApproachClear);
	FAST_CHECK(joinApproachLatched);
	FAST_CHECK(leftAtStop);
	FAST_CHECK(standby);
	FAST_CHECK(continuesIn);
	FAST_CHECK(formedIn);
	out.checkList(where, "takeover", a.takeover, b.takeover);
	FAST_CHECK(connectionHold);
	FAST_CHECK(connectionHeldStop);
	FAST_CHECK(connectionReadyStep);
	FAST_CHECK(terminationRequested);
	FAST_CHECK(terminated);
	FAST_CHECK(onBoard);
#undef FAST_CHECK
	for (std::size_t s = 0; s < a.stops.size() && s < b.stops.size(); ++s) {
		const std::string stop = where + " stop " + std::to_string(s);
		out.check(stop, "stepStopped", a.stops[s].stepStopped, b.stops[s].stepStopped);
		out.check(stop, "stopTime", a.stops[s].stopTime, b.stops[s].stopTime);
		out.check(stop, "scheduledArrival", a.stops[s].scheduledArrival, b.stops[s].scheduledArrival);
		out.check(stop, "scheduledDeparture", a.stops[s].scheduledDeparture, b.stops[s].scheduledDeparture);
		out.check(stop, "arrival", a.stops[s].arrival, b.stops[s].arrival);
		out.check(stop, "standStart", a.stops[s].standStart, b.stops[s].standStart);
		out.check(stop, "departure", a.stops[s].departure, b.stops[s].departure);
		out.check(stop, "arrivalName", a.stops[s].arrivalName, b.stops[s].arrivalName);
	}
}

} // namespace

void captureFastState(const SimulationRun& run, const FastModel& model, int t, FastState& state) {
	state.step = t;
	state.trains.resize(run.trains.size());
	for (std::size_t j = 0; j < run.trains.size(); ++j)
		captureTrain(run, model, run.trains[j], t, state.trains[j]);

	const std::size_t count = model.routeSections.size();
	state.code.resize(count);
	state.aspect.resize(count);
	state.signalLimit.resize(count);
	state.endSpeed.resize(count);
	std::size_t at = 0;
	for (const Route& route : run.infra.routes)
		for (int h = 0; h < route.N_Block_Sections; ++h, ++at) {
			const Section& section = route.sequence_of_block_sections[static_cast<std::size_t>(h)];
			state.code[at] = section.code;
			state.aspect[at] = section.state;
			state.signalLimit[at] = section.total_arcs > 0 ? section.arcs_in_signalling_block_section[0].signalSpeedLimit : 999;
			state.endSpeed[at] = section.total_arcs > 0
				? section.arcs_in_signalling_block_section[static_cast<std::size_t>(section.total_arcs - 1)].speedInBraking
				: 0;
		}
	captureList(model, run.blocksOccupied, state.occupied, state.isOccupied);
	captureList(model, run.blocksConnected, state.connected, state.isConnected);

	state.authorities.clear();
	for (const MovementAuthority& authority : run.etcsMa)
		state.authorities.push_back(authorityOf(model, authority));
	state.authoritiesStep = run.etcsMaStep;

	state.held = run.infra.singleTrackHeld;
	state.closures = run.infra.singleTrackClosures;
	state.keptOut.assign(run.infra.singleTrackKeptOut.begin(), run.infra.singleTrackKeptOut.end());
	state.wayOutTrains = run.infra.singleTrackWayOutTrains;
	state.reservations.clear();
	for (const auto& list : run.infra.singleTrackReservations) {
		state.reservations.emplace_back();
		for (const SingleTrackReservation& r : list)
			state.reservations.back().push_back({r.trainIndex, r.routeIndex, r.departureTime, r.origin, r.destination, r.interval.first, r.interval.second});
	}
	state.handoverStates.clear();
	for (const RollingStockHandover& handover : run.handovers)
		state.handoverStates.push_back(static_cast<int>(handover.state));
}

std::string describeDifference(const FastModel& model, const FastState& expected, const FastState& actual, int most) {
	Differences out(most);
	for (std::size_t j = 0; j < expected.trains.size() && j < actual.trains.size() && !out.full(); ++j)
		compareTrain(out, "train " + std::to_string(j) + ' ' + model.descriptions.text(static_cast<int>(j)), expected.trains[j], actual.trains[j]);
	for (std::size_t r = 0; r < model.routes.size() && !out.full(); ++r)
		for (int h = 0; h < model.routes[r].sectionCount && !out.full(); ++h) {
			const auto i = static_cast<std::size_t>(model.routes[r].firstSection + h);
			if (expected.code[i] == actual.code[i] && expected.aspect[i] == actual.aspect[i] && expected.signalLimit[i] == actual.signalLimit[i]
				&& expected.endSpeed[i] == actual.endSpeed[i])
				continue;
			const std::string where = "route " + std::to_string(r) + " section " + std::to_string(h) + ' ' + model.sectionIds.text(model.routeSections[i].id);
			out.check(where, "code", expected.code[i], actual.code[i]);
			out.check(where, "aspect", expected.aspect[i], actual.aspect[i]);
			out.check(where, "signalLimit", expected.signalLimit[i], actual.signalLimit[i]);
			out.check(where, "endSpeed", expected.endSpeed[i], actual.endSpeed[i]);
		}
	// The order of the occupied and connected sections has no effect, so only the marks are compared.
	out.checkList("run", "isOccupied", expected.isOccupied, actual.isOccupied);
	out.checkList("run", "isConnected", expected.isConnected, actual.isConnected);
	out.check("run", "authorities", static_cast<int>(expected.authorities.size()), static_cast<int>(actual.authorities.size()));
	for (std::size_t i = 0; i < expected.authorities.size() && i < actual.authorities.size() && !out.full(); ++i)
		compareAuthority(out, "authority " + std::to_string(i), expected.authorities[i], actual.authorities[i]);
	out.check("run", "authoritiesStep", expected.authoritiesStep, actual.authoritiesStep);
	out.checkList("run", "held", expected.held, actual.held);
	out.checkList("run", "closures", expected.closures, actual.closures);
	out.checkList("run", "keptOut", expected.keptOut, actual.keptOut);
	for (std::size_t l = 0; l < expected.reservations.size() && l < actual.reservations.size(); ++l) {
		const std::string where = "limit " + std::to_string(l);
		out.check(where, "reservations", static_cast<int>(expected.reservations[l].size()), static_cast<int>(actual.reservations[l].size()));
		for (std::size_t i = 0; i < expected.reservations[l].size() && i < actual.reservations[l].size(); ++i) {
			out.check(where, "train", expected.reservations[l][i].train, actual.reservations[l][i].train);
			out.check(where, "from", expected.reservations[l][i].from, actual.reservations[l][i].from);
			out.check(where, "to", expected.reservations[l][i].to, actual.reservations[l][i].to);
		}
	}
	for (std::size_t i = 0; i < expected.wayOutTrains.size() && i < actual.wayOutTrains.size(); ++i)
		out.checkList("slot " + std::to_string(i), "wayOutTrains", expected.wayOutTrains[i], actual.wayOutTrains[i]);
	out.checkList("run", "handoverStates", expected.handoverStates, actual.handoverStates);
	return out.text();
}

} // namespace fast
