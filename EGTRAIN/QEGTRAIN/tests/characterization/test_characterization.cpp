// Characterization tests for the simulation core.
//
// A case loads a scene, runs the real DispatchController headless in this
// process and renders what the run did (trajectories, stops, braking points,
// aspect codes, timetable results, delay statistics, blocking times, the
// capacity analysis of two trains, incident boundaries) as text. The text is
// compared with a golden file in tests/characterization/expected. Integers and
// strings must match exactly, floats within an absolute and a relative
// tolerance.
//
// Passenger cases add deterministic journeys and record boarding, transfers,
// platform lists and the passenger files of the real run.
//
//   test_characterization --fixture DIR --expect DIR --case NAME
//   test_characterization --fixture DIR --expect DIR --pair BASELINE_CASE INCIDENT_CASE
//   test_characterization --repeat [--aspects SCENE[#CASE]]... SCENE[#CASE]...
//   test_characterization --repeat-files [--aspects SCENE[#CASE]]... SCENE[#CASE]...
//   test_characterization --single SCENE[#CASE] --output-dir DIR
//   test_characterization --fixture DIR --dynamic-margin
//
// --pair runs two cases of the table in this process and compares the delays of
// the second with those of the first, as the delay analysis does for a baseline
// and an incident run. Its golden file is delay-pair-INCIDENT_CASE.txt.
//
// --repeat runs the steps in one process, in order, and requires that every
// step that appears twice produces exactly the same observations both times.
// SCENE is a scene directory. Without #CASE the scene runs as committed;
// with it, CASE is a name from the case table and sets scenario, services and
// signalling level.
//
// --repeat-files runs the steps the same way and compares the observations in
// the same way, but each run writes its files into a folder of its own. Then it
// runs every distinct step once in a fresh process and requires that every file
// of every run equals the file of the fresh run byte for byte, except the
// timings in Computing_Times.txt.
//
// --aspects STEP, with either of them, requires that at least one route section
// leaves the clear code 270 and returns to it in the first run of STEP, which
// shows that the signalling of the scene changed an aspect during the run. A
// later run of STEP has the same aspects, or its observation differs. STEP must
// be one of the steps.
//
// --single runs one step in this process and keeps its files in DIR, which
// must not exist yet. --repeat-files starts it for the fresh runs.
//
// --dynamic-margin runs every case of the table with a moving-block level once more with the dynamic safety margin in place of its
// own, and checks the invariants of the run: no golden file.
//
// EGTRAIN_UPDATE_EXPECTATIONS=1 rewrites the golden file of --case or --pair instead
// of comparing; it is refused when the CI environment variable is set.

#include "app/DispatchController.h"
#include "diagrams/AreaCapacity.h"
#include "diagrams/CapacityAnalysis.h"
#include "diagrams/DelayAnalysis.h"
#include "diagrams/RunResults.h"
#include "scene/SignallingLevel.h"
#include "simulation/InitialParameters.h"
#include "simulation/Infrastructure.h"
#include "simulation/PassengerResults.h"
#include "simulation/Passengers.h"
#include "simulation/RollingStock.h"
#include "simulation/Signalling.h"
#include "simulation/Simulation.h"
#include "simulation/SimulationRun.h"
#include "SplitJoinScene.h"
#include "VirtualCouplingInvariants.h"
#ifdef signals
#undef signals
#endif

#include <QCoreApplication>
#include <QProcess>
#include <QTemporaryDir>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <tuple>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// Observations: lines of key words and name=value fields.
// ---------------------------------------------------------------------------

constexpr double kFloatAbsTolerance = 1e-4;
constexpr double kFloatRelTolerance = 1e-9;
// Values read back from the 6-significant-digit statistics file.
constexpr double kStatAbsTolerance = 1e-9;
constexpr double kStatRelTolerance = 1e-5;

struct Field {
	enum class Kind { Int,
		Float,
		Stat,
		Text };
	std::string name; // Empty for a bare token.
	Kind kind = Kind::Text;
	long long integer = 0;
	double real = 0.0;
	std::string text;
};

struct Line {
	std::string key; // Space-separated words before the first field.
	std::vector<Field> fields;
};

using Observation = std::vector<Line>;

std::string formatReal(double value) {
	if (std::fabs(value) < 5e-7)
		value = 0.0; // No "-0.000000".
	std::ostringstream out;
	out.imbue(std::locale::classic());
	out.setf(std::ios::fixed);
	out.precision(6);
	out << value;
	return out.str();
}

std::string cleanText(const std::string& value) {
	if (value.empty())
		return "-";
	std::string out = value;
	std::replace(out.begin(), out.end(), ' ', '_');
	return out;
}

Field integerField(const std::string& name, long long value) {
	Field field;
	field.name = name;
	field.kind = Field::Kind::Int;
	field.integer = value;
	field.text = std::to_string(value);
	return field;
}

Field realField(const std::string& name, double value) {
	Field field;
	field.name = name;
	field.kind = Field::Kind::Float;
	field.real = value;
	field.text = formatReal(value);
	return field;
}

Field statField(const std::string& name, double value) {
	Field field = realField(name, value);
	field.kind = Field::Kind::Stat;
	return field;
}

Field textField(const std::string& name, const std::string& value) {
	Field field;
	field.name = name;
	field.kind = Field::Kind::Text;
	field.text = cleanText(value);
	return field;
}

Field resultField(const std::string& name, const RunResultValue& value) {
	return value.available ? realField(name, value.value) : textField(name, "n/a");
}

std::string renderLine(const Line& line) {
	std::string out = line.key;
	for (const Field& field : line.fields) {
		out += ' ';
		if (!field.name.empty())
			out += field.name + "=";
		out += field.text;
	}
	return out;
}

bool sameField(const Field& a, const Field& b) {
	if (a.name != b.name || a.kind != b.kind || a.text != b.text)
		return false;
	if (a.kind == Field::Kind::Int)
		return a.integer == b.integer;
	if (a.kind == Field::Kind::Float || a.kind == Field::Kind::Stat)
		return a.real == b.real || (std::isnan(a.real) && std::isnan(b.real));
	return true;
}

bool sameLine(const Line& a, const Line& b) {
	if (a.key != b.key || a.fields.size() != b.fields.size())
		return false;
	for (size_t i = 0; i < a.fields.size(); ++i)
		if (!sameField(a.fields[i], b.fields[i]))
			return false;
	return true;
}

// ---------------------------------------------------------------------------
// Case table
// ---------------------------------------------------------------------------

constexpr int kNoSignallingArea = -1;
constexpr double kNoBorder = -1.0;
// The fixture is one track of this length. A level is applied by one
// network-wide signalling area, or by two areas that meet at a border.
constexpr double kFixtureLengthKm = 16.0;
// Station B, a section edge of the fixture.
constexpr double kBorderKm = 8.0;
// The edge between 1-B0 and 2-B0. The first section behind the border is the third section of the route.
constexpr double kNearBorderKm = 4.0;

// The diverging switch of the junction cases, from this chainage in km on B0 to kBranchKm on B1.
constexpr double kSwitchKm = 9.5;
constexpr double kBranchKm = 9.55;
// The section of the switch: 4-B0 up to the switch, the connection and 0-B1 after it.
const char* const kSwitchSection = "@4-B0@-9.500000/@0-B1@-9.550000";
// In the single-track junction cases the first block of B1 ends this far along B1, 20 m after the switch, and station E lies 20 m
// further on. A train that starts at E and waits in front of the switch section stands within the safety margin of the switch, as
// a train that starts on the second platform of Guingamp in Paimpol.
constexpr double kShortBranchBlockKm = 9.57;
constexpr double kBranchStationKm = 9.59;
// R2 of the merge cases is due this much later than in the fixture.
constexpr double kMergeDelaySeconds = 80.0;
// The gradient of the vc-downhill-hold cases, and the node of B0 where the line stops falling and starts to rise (km).
constexpr double kDownhillGradient = 0.03;
constexpr double kGradientBreakKm = 4.0;
// The largest gradient (rise per length) of the line of the convoy case.
constexpr double kConvoyGradient = 0.015;
// The end in seconds of the track closure of the closure-past-run-end cases.
constexpr double kClosurePastRunEndSeconds = 700.0;

struct CaseSpec {
	std::string name;
	std::string scenario;
	std::vector<std::string> services;
	int level = kNoSignallingArea;
	// Empty, or "#<issue> <reason>" for behaviour that is pinned but wrong.
	// The golden file carries the same text in its header.
	std::string knownWrong;
	// Declares the single-track restriction given by restriction.
	bool singleTrack = false;
	// The blocks of the restriction: start, end, protected start and protected end. The default is 1-B0 to 4-B0,
	// protected by 0-B0 and 5-B0.
	std::vector<std::string> restriction = {"1-B0", "4-B0", "0-B0", "5-B0"};
	/// Nonempty selects the services that may couple. These two-train cases check every step and notice when only one is selected,
	/// and require F2 to follow F1 when both are selected.
	std::vector<std::string> virtualCouplingServices = {};
	// The restriction lies over a stub track, which a train enters and leaves at one end. The case adds the routes
	// routeStubIn and routeStubOut and the services U1 (runs into the stub) and D1 (runs out of it) to the scene, due
	// at these times in seconds. Each route lies inside the stub.
	bool stub = false;
	// Adds the service E1 to the scene: F1 without its stop at B.
	bool skipStop = false;
	// F1, F2, R1 and R2 do not call at B.
	bool passB = false;
	// Writes a vc_notice line for every virtual coupling notice of the run: its step, its train and the text that the window
	// shows.
	bool couplingLines = false;
	// F2 does not call at B, where F1 calls. The case checks that F2 couples to F1 before B, is not coupled to F1 while F1
	// stands at B or after F1 has left the network, and that both trains reach their last stops.
	bool serviceLifecycle = false;
	// R1 runs on routeBA, from B to A, due at departureEntry, while S1 runs on routeAB from A into B, where its route ends.
	bool opposingEntry = false;
	// With merge, R2 comes from the branch to B while F1 calls at B and runs on to C over the track between B and the switch.
	bool opposingJunction = false;
	// Adds the branch of addBranch. F2 runs on routeSplit, from A over the switch to D, and R1, due 200 s later than in the fixture,
	// from C to A: R1 waits on B0 before the switch while F2 still has to run over it.
	bool opposingSwitch = false;
	// Adds the branch of addBranch, station E at 9.55 km on B1 and the route routeBranchIn from D to E over the plain blocks of B1.
	// F2 runs on routeSplit and R2, due at 600 s, on routeBranchIn: F2 waits on B0 before the switch until R2 has left the network.
	bool opposingBranch = false;
	// Adds the branch of addBranch. F2 runs on routeSplit, from A over the diverging switch to D, behind F1, which stays on the
	// line to C.
	bool split = false;
	// Adds the branch of addBranch. R2 runs on routeMerge, from D over the diverging switch to A, behind R1, which comes from C.
	bool merge = false;
	// With merge, F1 holds the restriction from 1-B0 to 4-B0 and calls at B in it, while R2 starts at station E on B1, 20 m before
	// the switch section, which ends 20 m after the switch (kShortBranchBlockKm), and waits in front of it. F1 has to pass the switch
	// to leave the restriction.
	bool singleTrackJunction = false;
	bool runningConflict = false;
	bool runningThrough = false;
	// F1 stands at B until 1050 s, in front of the restriction, and R1 runs on routeCB from C to B from 650 s.
	bool stopBeforeZone = false;
	// The line in blocks of 1 km, with the stations M at 9 km, N at 10 km and E at 12 km and a restriction from 2-B0 to 9-B0.
	// Lead runs from A to N and stands at M; Oppose runs from C to A and brakes for E, just before the track on which Follow
	// leaves the restriction; Follow runs from A to E behind Lead once Oppose dwells at E.
	bool closureLift = false;
	// The four trains of addConvoy on a line in blocks of 500 to 1500 m.
	bool convoy = false;
	// The line of addLoopLine, with a passing loop at L and three restrictions: East and West, whose routes run beyond their runs,
	// cross at L while Wait stands at S.
	bool loopCross = false;
	// Adds station P at 4 km, where no train of the case calls, and a signal failure on 2-B0 from 150 s to 500 s.
	bool passedStation = false;
	// Adds Platform_4 of B at 6 km, before B.platform.1 where the trains call at B, and a signal failure on 3-B0 from 150 s to
	// 500 s.
	bool otherPlatform = false;
	// When above 0, F1 and R1 run at no more than this speed in km/h, so that F2 or R2 catches up with them.
	double leaderKmh = 0.0;
	double arrivalEntry = 0.0;
	double departureEntry = 0.0;
	// With a border, the area from 0 km to borderKm has the level and the area from borderKm to the end has secondLevel.
	// The border has to lie on a section edge.
	double borderKm = kNoBorder;
	// With a border, the area from returnKm to the end has the level again, and the area of secondLevel ends there.
	double returnKm = kNoBorder;
	int secondLevel = kNoSignallingArea;
	/// Applied by prepareScene to the run, leaving the levels of the scene unchanged.
	SignallingLevelOverride signallingLevelOverride = SignallingLevelOverride::None;
	std::string passengers = "";
	bool paxGui = false;
	int capacity = 0;
	// The transfer penalty in seconds and the crowding weight of the route choice of the passengers.
	double transferPenaltySeconds = kDefaultPassengerTransferPenaltySeconds;
	double crowdingWeight = kDefaultPassengerCrowdingWeight;
	// safety_margin_kind, safety_margin_time_gap_seconds and safety_margin_delay_seconds of the case, and, when above 0, the
	// braking deceleration in m/s2 of F2. A case with a kind other than "fixed", or with a deceleration of F2, slows F1 as
	// vc-breakdown-slow does, except the convoy, which has no F1.
	std::string safetyMarginKind = kDefaultSafetyMarginKind;
	double timeGapSeconds = kDefaultSafetyMarginTimeGapSeconds;
	double delaySeconds = kDefaultSafetyMarginDelaySeconds;
	double followerDecelerationMs2 = 0.0;
	// Runs the case with the dynamic safety margin in place of its own (--dynamic-margin).
	bool replaceWithDynamicMargin = false;
	// When below 1, the tractive effort of F2 is this share of that of the unit of the fixture.
	double followerTractionShare = 1.0;
	// When not 0, B0 falls at this gradient (rise per length) up to kGradientBreakKm and rises at it after that point.
	double gradient = 0.0;
	// The journeys with missed connections that the passenger step counts in the run (Journey::MissedConnections), as
	// "<journey>=<count>" in the order of the passengers, separated by spaces.
	std::string missedConnections = "";
	// Writes the capacity lines of the two trains of the case. They are written only when both trains run on one route
	// and have complete blocking times.
	bool capacityLines = false;
	// Writes the delay lines of the run: the summary of the arrivals and departures of each station and the entrance delay of each train.
	bool delayLines = false;
	/// Adds the timetable variant, the services, the track closure and the timetable switch of addTimetableSwitch.
	bool timetableSwitch = false;
	/// Adds the services and the transition rules of addTimetableTransition: "end", "handover", "handover-off" or "handover-plain" (the
	/// run that "handover-off" is compared with); empty for none.
	std::string timetableTransition = "";
	// Adds the services of addTurnaround, where TA continues as TB at B: "plain", "late" or "occurrences"; empty for none.
	std::string turnaround = "";
	// Adds the services of addShortTurn, where TA turns at B to continue as TB: "plain", "entered" (TB has entered when the
	// measure takes effect) or "breakdown" (TA ends its run before B); empty for none.
	std::string shortTurn = "";
	/// Adds TA, which turns at B to continue as the standby service TS (addStandbyShortTurn): "plain", "single-track", "way-out" (TW
	/// stands on the way out of the zone of TS when TA arrives), "unused" (the measure comes too late and is refused) or
	/// "without-measure" (the run that "unused" is compared with); empty for none.
	std::string standbyShortTurn = "";
	// Adds the services of splitjoin::addSplitJoin: "split", "split-late", "join" or "join-late"; empty for none.
	std::string splitJoin = "";
	// Adds the trains and settings of addCoupledHold, in which a dispatching measure holds a train of the coupled pair F1 and F2 at
	// B: "leader" and "dwell-control" hold F1, "follower" holds F2; empty for none.
	std::string coupledHold = "";
};

// Cases whose current behaviour is wrong, as "#<issue> <reason>" with the open issue that describes it. The table is
// empty while no case is known wrong.
const std::map<std::string, std::string> kKnownWrong = {};

std::string knownWrongMarker(const std::string& name) {
	const auto found = kKnownWrong.find(name);
	return found == kKnownWrong.end() ? "" : found->second;
}

// Whether a passenger set runs D1 to D4: with dwell control "off", "on", or on with lists, which name two of the services and one
// station in "scope", every service and station in "all" and none of the four services in "none".
bool isDwellControlSet(const std::string& set) {
	return set.rfind("dwell-control-", 0) == 0;
}

// Whether the passengers of a set have their default mass. Those of the other sets have none, so that the runs of those sets do not
// depend on how many passengers they need.
bool isMassSet(const std::string& set) {
	return set == "mass" || set == "mass-brakes-adapt";
}

std::vector<CaseSpec> buildCaseTable() {
	std::vector<CaseSpec> cases;
	cases.push_back({"single-train", "baseline", {"T1"}, kNoSignallingArea, ""});
	const struct {
		const char* prefix;
		const char* scenario;
		std::vector<std::string> services;
		int lastLevel; // The last level run besides "none"; -1 runs "none" only.
		// The cases of the levels 0 and 2 write the capacity lines.
		bool capacityLines = false;
	} groups[] = {
		{"follow", "baseline", {"F1", "F2"}, 5, true},
		{"sf-forward", "signal-failure-forward", {"F1", "F2"}, 5, true},
		{"sf-reverse", "signal-failure-reverse", {"R1", "R2"}, 5, true},
		{"sf-adjacent", "signal-failure-adjacent", {"F1", "F2"}, 2, true},
		{"sf-staggered", "signal-failure-staggered", {"F1", "F2"}, 2, true},
		{"sf-last", "signal-failure-last", {"F1", "F2"}, 2, true},
		{"sf-first", "signal-failure-first", {"F1", "F2"}, 2, true},
		{"sf-entered", "signal-failure-entered", {"F1", "F2"}, -1},
		{"same-entry", "baseline", {"T1", "F1"}, 5},
	};
	for (const auto& group : groups) {
		const std::string none = std::string(group.prefix) + "-level-none";
		cases.push_back({none, group.scenario, group.services, kNoSignallingArea, knownWrongMarker(none)});
		for (int level = 0; level <= group.lastLevel; ++level) {
			const std::string name = std::string(group.prefix) + "-level-" + std::to_string(level);
			CaseSpec spec{name, group.scenario, group.services, level, knownWrongMarker(name)};
			spec.capacityLines = group.capacityLines && (level == 0 || level == 2);
			cases.push_back(spec);
		}
	}
	// F2 is listed before L1 in the scene but L1 is due first (60 s against 120 s); both wait while the first section is
	// blocked, so L1 has to enter first.
	for (int level = 0; level <= 2; ++level)
		cases.push_back({"entry-order-level-" + std::to_string(level), "signal-failure-first", {"F2", "L1"}, level, ""});
	// The failure starts when F1 is 316 m before the failed section at top speed, closer than its braking distance of
	// 767 m, so F1 cannot stop in front of it and has to brake with full force from where it is.
	cases.push_back({"sf-late-level-none", "signal-failure-late", {"F1"}, kNoSignallingArea, ""});
	for (int level : {0, 3})
		cases.push_back({"sf-late-level-" + std::to_string(level), "signal-failure-late", {"F1"}, level, ""});
	// F1 brakes to 11.1 m/s at the end of 4-B0 for the failure of 6-B0. At 752 s, 23 m before that point, the failure of 5-B0
	// turns the target into a stop, which F1 cannot reach.
	cases.push_back({"sf-retarget-level-0", "signal-failure-retarget", {"F1"}, 0, ""});
	// The failure of 2-B0 stops F1 at the platform of P, where it does not call: at the end of authority without a level, at
	// the red signal at level 0. It leaves when the failure has ended.
	for (int level : {kNoSignallingArea, 0}) {
		const std::string name = "sf-passed-station-level-" + (level == kNoSignallingArea ? std::string("none") : std::to_string(level));
		CaseSpec passedStation{name, "baseline", {"F1", "F2"}, level, knownWrongMarker(name)};
		passedStation.passedStation = true;
		cases.push_back(passedStation);
	}
	// The failure of 3-B0 stops F1 and F2 at Platform_4 of B, a platform where they do not call. They leave when the failure has
	// ended and call at B.platform.1.
	const std::string otherPlatformName = "sf-other-platform-level-none";
	CaseSpec otherPlatform{otherPlatformName, "baseline", {"F1", "F2"}, kNoSignallingArea, knownWrongMarker(otherPlatformName)};
	otherPlatform.otherPlatform = true;
	cases.push_back(otherPlatform);
	// L1 stays 100 s at C, so F2 is held behind it at C.
	for (int level = 3; level <= 4; ++level)
		cases.push_back({"late-leader-level-" + std::to_string(level), "baseline", {"L1", "F2"}, level, ""});
	// F1 runs at 90 km/h and F2 at line speed. F2 waits behind F1 at B and calls there after F1 has left. At level 4 that ends
	// its coupling. F2 then catches up with F1 at line speed and has to brake behind it when F1 brakes for C.
	for (int level = 3; level <= 4; ++level) {
		CaseSpec catchUp{"catch-up-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, ""};
		catchUp.leaderKmh = 90.0;
		cases.push_back(catchUp);
	}
	// E1 does not stop at B. F2 stops there and moves first in every step, while E1 runs ahead of it towards B.
	CaseSpec skipStop{"skip-stop-level-0", "baseline", {"F2", "E1"}, 0, ""};
	skipStop.skipStop = true;
	cases.push_back(skipStop);
	// S1 runs from A to B and R1 from C to A over the restricted section: R1 has to wait in front of it.
	const std::string singleTrackNone = "single-track-level-none";
	cases.push_back({singleTrackNone, "baseline", {"S1", "R1"}, kNoSignallingArea, knownWrongMarker(singleTrackNone), true});
	for (int level = 0; level <= 5; ++level) {
		const std::string name = "single-track-level-" + std::to_string(level);
		cases.push_back({name, "baseline", {"S1", "R1"}, level, knownWrongMarker(name), true});
	}
	// F1 holds the restricted section and F2 follows it in the same direction: the restriction does not delay F2.
	for (int level = 3; level <= 4; ++level)
		cases.push_back({"single-track-follow-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, "", true});
	// The stub is the line from station B (8 km) to its closed end at station C. U1 runs into it and D1 out of it, so
	// they meet head to head. The stub has no passing loop, so the protected end block repeats the end block. The
	// first train of the ordering cases is due 100 s before the second. In the tie cases both are due at 60 s.
	// Without the restriction the two trains can meet at a block edge and stand until the end of the run.
	const struct {
		const char* name;
		std::vector<std::string> services;
		double arrivalEntry, departureEntry;
		int level;
	} stubs[] = {
		{"stub-departure-first-level-0", {"D1", "U1"}, 160.0, 60.0, 0},
		{"stub-arrival-first-level-0", {"U1", "D1"}, 60.0, 160.0, 0},
		{"stub-tie-level-0", {"U1", "D1"}, 60.0, 60.0, 0},
		{"stub-tie-level-1", {"U1", "D1"}, 60.0, 60.0, 1},
		{"stub-tie-level-2", {"U1", "D1"}, 60.0, 60.0, 2},
		{"stub-tie-level-3", {"U1", "D1"}, 60.0, 60.0, 3},
		{"stub-tie-level-4", {"U1", "D1"}, 60.0, 60.0, 4},
		{"stub-tie-level-5", {"U1", "D1"}, 60.0, 60.0, 5},
	};
	for (const auto& stub : stubs) {
		CaseSpec spec{stub.name, "baseline", stub.services, stub.level, knownWrongMarker(stub.name), true};
		spec.restriction = {"5-B0", "7-B0", "4-B0", "7-B0"};
		spec.stub = true;
		spec.arrivalEntry = stub.arrivalEntry;
		spec.departureEntry = stub.departureEntry;
		cases.push_back(spec);
	}
	// Both trains approach an interior restriction at line speed. Asymmetric entries exercise each winner and a
	// follower that commits while its leader still holds the stretch.
	for (int level = 0; level <= 5; ++level) {
		for (const std::string variant : {"tie", "forward-first", "reverse-first", "follower"}) {
			CaseSpec spec{"running-" + variant + "-level-" + std::to_string(level), "baseline",
				variant == "follower" ? std::vector<std::string>{"S1", "F2", "R1"} : std::vector<std::string>{"S1", "R1"}, level, "", true};
			spec.restriction = {"3-B0", "4-B0", "2-B0", "5-B0"};
			spec.runningConflict = true;
			spec.arrivalEntry = variant == "reverse-first" ? 63.0 : 60.0;
			spec.departureEntry = variant == "forward-first" ? 63.0 : variant == "follower" ? 120.0
																							: 60.0;
			cases.push_back(spec);
		}
		CaseSpec through{"running-through-level-" + std::to_string(level), "baseline", {"F1", "R1"}, level, "", true};
		through.restriction = {"3-B0", "4-B0", "2-B0", "5-B0"};
		through.runningConflict = through.runningThrough = true;
		cases.push_back(through);
		CaseSpec zero{"stub-zero-level-" + std::to_string(level), "baseline", {"U1", "D1"}, level, "", true};
		zero.restriction = {"5-B0", "7-B0", "4-B0", "7-B0"};
		zero.stub = true;
		cases.push_back(zero);
		if (level == 0 || level == 4) {
			CaseSpec held = zero;
			held.name = "stub-breakdown-level-" + std::to_string(level);
			held.arrivalEntry = held.departureEntry = 60.0;
			cases.push_back(held);
		}
	}
	// F1 stands at B, just before a restriction from B to C, while R1 runs from C to B: R1 crosses the restriction during
	// the dwell, because a train at a service stop asks for the restriction only when it is ready to leave.
	CaseSpec stopBefore{"stop-before-zone-level-0", "baseline", {"F1", "R1"}, 0, "", true};
	stopBefore.restriction = {"5-B0", "6-B0", "4-B0", "7-B0"};
	stopBefore.stopBeforeZone = true;
	cases.push_back(stopBefore);
	// Oppose, braking for E, closes the route of Follow in front of the restriction while Lead holds it. The closure lifts when
	// Oppose dwells, and Follow, due later, runs into the restriction behind Lead: the closure leaves no aspect behind at its
	// entry (#1499).
	for (int level = 0; level <= 2; ++level) {
		CaseSpec lift{"closure-lift-level-" + std::to_string(level), "baseline", {"Lead", "Follow", "Oppose"}, level, "", true};
		lift.restriction = {"2-B0", "9-B0", "2-B0", "9-B0"};
		lift.closureLift = true;
		cases.push_back(lift);
	}
	// East, whose run ends at P, and West, whose run starts at P, cross at the loop of L, although the route of East runs on to C
	// and that of West starts at C (addLoopLine). West does not run out of the restriction beyond P, and East does not wait for the
	// one beyond P, so Wait, which stands in front of the third restriction, does not keep East in front of the first one until West
	// has left the network.
	CaseSpec loopCross{"loop-cross-beyond-runs-level-0", "baseline", {"East", "West", "Wait"}, 0, "", true};
	loopCross.loopCross = true;
	cases.push_back(loopCross);
	// Two following services over a border between two levels, at station B (8 km) unless the entry gives another
	// position. The names give the level on the A side and on the C side; fwd runs from A to C, rev from C to A.
	const struct {
		int west, east;
		bool reverse;
		double borderKm = kBorderKm;
	} borders[] = {
		{0, 2, false},
		{0, 2, true},
		{2, 0, false},
		{2, 0, true},
		{0, 3, false},
		{0, 3, true},
		{0, 1, false},
		{0, 2, false, kNearBorderKm},
		{0, 1, false, kNearBorderKm},
	};
	for (const auto& border : borders) {
		const std::string name = "border-" + std::to_string(border.west) + "-" + std::to_string(border.east)
			+ (border.borderKm == kBorderKm ? "" : "-near") + (border.reverse ? "-rev" : "-fwd");
		CaseSpec spec{name, "baseline", border.reverse ? std::vector<std::string>{"R1", "R2"} : std::vector<std::string>{"F1", "F2"},
			border.west, knownWrongMarker(name)};
		spec.borderKm = border.borderKm;
		spec.secondLevel = border.east;
		cases.push_back(spec);
	}
	for (const std::string set : {"board", "full", "transfer"}) {
		for (bool gui : {false, true}) {
			CaseSpec spec{"pax-" + set + "-gui" + (gui ? "1" : "0"), "baseline",
				set == "transfer" ? std::vector<std::string>{"Q1", "Q2", "Q3"} : std::vector<std::string>{"Q1"}, kNoSignallingArea, ""};
			spec.passengers = set;
			spec.paxGui = gui;
			spec.capacity = set == "full" ? 3 : 0;
			cases.push_back(spec);
		}
	}
	// Journeys without legs are planned on the timetable when the passenger appears, and again when a train is missed or full.
	// Only t1 of live-missed misses a connection. m1 of fixed-missed plans again at its origin, the fourth passenger of live-full
	// after a refusal and c2 of signal-failure-change for a standing train, and none of them has missed a connection. Nor have
	// b1 of live-breakdown and w1 and w2 of breakdown-wait, who leave the late Q1 at their origin B for Q2, or l1 of live-late,
	// who keeps Q1.
	const struct {
		const char* set;
		std::vector<std::string> services;
		int capacity;
		const char* missedConnections = "";
	} livePassengers[] = {
		{"live-direct", {"Q1"}, 0},
		{"closure-at-b", {"Q1"}, 0},
		{"live-transfer", {"Q1", "Q2", "Q3"}, 0},
		{"live-full", {"Q1", "Q2", "Q3"}, 3},
		{"fixed-missed", {"Q1", "Q2", "Q3"}, 0},
		{"live-noroute", {"Q1"}, 0},
		{"noroute-wait", {"Q1"}, 0},
		{"noroute-opens", {"Q1", "Q2"}, 0},
		{"live-missed", {"Q1", "Q3", "Q4"}, 0, "t1.1=1"},
		{"live-slowed", {"Q1", "Q2"}, 0},
		{"live-breakdown", {"Q1", "Q2"}, 0},
		{"live-late", {"Q1", "Q4"}, 0},
		{"live-onboard", {"Q1", "Q2"}, 0},
		{"breakdown-wait", {"Q1", "Q2"}, 0},
		{"breakdown-terminate", {"Q1", "Q2"}, 0},
		{"signal-failure-change", {"Q1", "Q3", "Q4"}, 0},
		{"cancel-from-b", {"Q1", "Q2"}, 0},
		{"cancel-complete", {"Q1", "Q2"}, 0},
		{"switch-suspended", {"Q1", "Q2"}, 0},
		{"switch-announce", {"Q1", "Q2", "QV"}, 0},
		{"switch-announce-start", {"Q1", "Q2", "QV"}, 0},
		{"switch-announce-default", {"Q1", "Q2", "QV"}, 0},
		{"platform-limit", {"Q1"}, 0},
		{"hold-connection", {"Q1", "Q3", "Q4"}, 0},
		{"hold-late-feeder", {"Q1", "Q3", "Q4"}, 0},
		{"hold-feeder-only", {"Q1", "Q3", "Q4"}, 0},
		{"hold-late-threshold", {"Q1", "Q3", "Q4"}, 0},
		{"hold-late-train", {"Q1", "Q3", "Q4"}, 0},
		{"breakdown-end-at-b", {"Q1", "Q2"}, 0},
		{"dwell-control-off", {"D1", "D2", "D3", "D4"}, 0},
		{"dwell-control-on", {"D1", "D2", "D3", "D4"}, 0},
		{"dwell-control-scope", {"D1", "D2", "D3", "D4"}, 0},
		{"hold-weighted", {"Q1", "Q3", "Q4"}, 0},
		{"live-transfer-penalty", {"Q1", "Q2"}, 0},
		{"live-crowded", {"Q1", "Q2"}, 4},
		{"mass", {"Q1"}, 0},
		{"mass-brakes-adapt", {"Q1"}, 0},
	};
	for (const auto& live : livePassengers) {
		const bool dwellCase = isDwellControlSet(live.set);
		CaseSpec spec{std::string("pax-") + live.set, "baseline", live.services, dwellCase ? 0 : kNoSignallingArea, ""};
		spec.passengers = live.set;
		spec.capacity = live.capacity;
		spec.missedConnections = live.missedConnections;
		if (spec.name == "pax-platform-limit")
			spec.paxGui = true;
		// The route choice cases weigh transfers or crowding.
		if (spec.passengers == "live-transfer-penalty")
			spec.transferPenaltySeconds = 300.0;
		if (spec.passengers == "live-crowded")
			spec.crowdingWeight = 2.0;
		if (spec.passengers == "hold-weighted")
			spec.transferPenaltySeconds = 60.0;
		cases.push_back(spec);
		// The passenger GUI boards from platform lists: replanned passengers must board in the same step there too.
		if (spec.name == "pax-live-full" || spec.name == "pax-live-missed") {
			spec.name += "-gui1";
			spec.paxGui = true;
			cases.push_back(spec);
		}
	}
	// The line at level 0 with F2 delayed at its entrance, and with F1 slowed by a breakdown. Both write the delay lines.
	for (const char* scenario : {"entrance-delay-f2", "breakdown-f1"}) {
		CaseSpec spec{std::string(scenario) + "-level-0", scenario, {"F1", "F2"}, 0, ""};
		spec.delayLines = true;
		cases.push_back(spec);
	}
	// F1 breaks down at line speed from 240 s to 600 s, 475 m before the end of 2-B0: it brakes to a stand 273 m past the
	// signal at 6 km, and F2 is held behind it. At level 4 F2 follows F1 coupled from there, loses its coupling while both
	// speed up and brakes behind F1 when F1 brakes for B.
	for (int level : {0, 3, 4})
		cases.push_back({"breakdown-line-speed-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, ""});
	// E1 breaks down at line speed from 300 s to 600 s, 308 m before B, where it does not stop: it brakes to a stand 440 m
	// past B.
	CaseSpec passStation{"breakdown-pass-station-level-0", "baseline", {"E1"}, 0, ""};
	passStation.skipStop = true;
	cases.push_back(passStation);
	// F1 breaks down from 320 s to 700 s while it brakes for B, 46 m before it: the braking of the breakdown ends where the
	// braking for the stop would, and its stop at B starts then. The breakdown outlasts the dwell and the planned departure,
	// so F1 leaves when it ends.
	cases.push_back({"breakdown-stop-approach-level-0", "baseline", {"F1"}, 0, ""});
	// A measure cancels F1 from B at 200 s, while it runs from A to B: it dwells at B and leaves the network there, and F2 runs
	// through behind it. At level 4 F2 follows F1 until then.
	for (int level : {0, 4})
		cases.push_back({"cancel-from-b-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, ""});
	// A planned track closure holds F1 and F2 before 4-B0..5-B0 from 400 s to 1000 s, and both recover with delays recorded.
	for (int level : {0, 4}) {
		CaseSpec trackClosure{"track-closure-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, ""};
		trackClosure.delayLines = true;
		cases.push_back(trackClosure);
	}
	// The same closure from 200 s to 800 s, before F1 brakes for B, where 4-B0 starts: F1 stops at the end of authority of the
	// closure, which lies at its stop. It calls at B as at any stop, with its arrival, and leaves when the closure ends.
	for (int level : {0, 4}) {
		CaseSpec closureAtStop{"track-closure-at-b-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, ""};
		closureAtStop.delayLines = true;
		cases.push_back(closureAtStop);
	}
	// A speed restriction of 40 km/h on 4-B0..5-B0, just past B, for the whole run: F1 and F2 keep to it until their tails have
	// left 5-B0 and reach C later, with the restriction recorded on F1 and F2 delayed behind it.
	CaseSpec speedRestriction{"speed-restriction-level-0", "baseline", {"F1", "F2"}, 0, ""};
	speedRestriction.delayLines = true;
	cases.push_back(speedRestriction);
	// A measure cancels F1 completely at 30 s, before it is due to enter at 60 s: it never enters, and F2 runs alone.
	cases.push_back({"cancel-before-entry-level-0", "baseline", {"F1", "F2"}, 0, ""});
	// The scenario switches to the timetable variant "closure" from 400 s to 1000 s, while the track closure close-mid closes 4-B0
	// and 5-B0 (addTimetableSwitch). F1 and F2, which would run into the closure, end at B, and so does S1, whose route ends at B,
	// where route0 runs on into the closure: it leaves at once instead of standing in front of the closure, so F2 and V1 do not
	// wait behind it. F3 and F4, whose first departures lie in the window, do not enter, F4 although it is due to enter before the
	// switch. Of the variant services only V1 runs, and it ends at B, its last stop, short of the end of its route.
	{
		CaseSpec timetableSwitch{"timetable-switch-level-0", "baseline", {"F1", "F2", "S1", "F3", "F4", "V0", "V1", "V2"}, 0, ""};
		timetableSwitch.timetableSwitch = true;
		cases.push_back(timetableSwitch);
	}
	// The switch of timetable-switch with the transition rule by which F5, which has left A before the switch, ends its run at P, before
	// B, where the default transition would end it in front of the closure (addTimetableTransition).
	{
		CaseSpec transitionEnd{"timetable-transition-end-level-0", "baseline", {"F5"}, 0, ""};
		transitionEnd.timetableSwitch = true;
		transitionEnd.timetableTransition = "end";
		cases.push_back(transitionEnd);
	}
	// At the start of the switch switch-short, F1 stands at B, where its transition rule ends its run and lets it continue as the variant
	// train VB after the turnaround of the case, later than VB is planned to leave. Later the variant train VA continues as the regular
	// train TB through a rolling stock connection (addTimetableTransition). Without the switch, VA and VB do not run and the connection
	// is dropped, so the run equals that of F1 and TB alone.
	for (const char* const variant : {"handover", "handover-off"}) {
		CaseSpec handover{std::string("timetable-") + variant + "-level-0", "baseline", {"F1", "TB", "VA", "VB"}, 0, ""};
		handover.timetableTransition = variant;
		handover.delayLines = true;
		cases.push_back(handover);
	}
	// F1 runs at 72 km/h and neither train calls at B, so F2 catches up with F1 and couples to it at level 4. Then F1 breaks down
	// and is held, F1 breaks down and runs at no more than 40 km/h, or a signal failure stops both trains in front of 5-B0. Level 3
	// is the control.
	for (const char* incident : {"breakdown-hold", "breakdown-slow", "signal-failure"})
		for (int level = 3; level <= 4; ++level) {
			CaseSpec disrupted{"vc-" + std::string(incident) + "-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, ""};
			disrupted.leaderKmh = 72.0;
			disrupted.passB = true;
			disrupted.couplingLines = true;
			cases.push_back(disrupted);
		}
	// F2 catches F1 without a stop at B. Both services must be selected before either train may couple, including after an
	// override or a transition from level 3 into level 4.
	for (const char* const selectionName : {"leader-only", "follower-only", "both"}) {
		const std::string selection = selectionName;
		for (const char* const signallingName : {"level-4", "override-3to4", "border-3-4"}) {
			const std::string signalling = signallingName;
			CaseSpec spec{"vc-services-" + selection + "-" + signalling, "baseline", {"F1", "F2"}, signalling == "level-4" ? 4 : 3, ""};
			spec.leaderKmh = 72.0;
			spec.passB = true;
			spec.couplingLines = true;
			spec.virtualCouplingServices = selection == "leader-only" ? std::vector<std::string>{"F1"}
				: selection == "follower-only"						  ? std::vector<std::string>{"F2"}
																	  : std::vector<std::string>{"F1", "F2"};
			if (signalling == "override-3to4")
				spec.signallingLevelOverride = SignallingLevelOverride::Level3To4;
			if (signalling == "border-3-4") {
				spec.borderKm = kBorderKm;
				spec.secondLevel = 4;
			}
			cases.push_back(spec);
		}
	}
	// The pair of vc-breakdown-slow under a safety margin that grows with speed: a time gap of 3 s, and the relative braking margin
	// of F2 braking at 0.5 m/s2 behind F1 at 0.75 m/s2. F2 keeps a longer distance at 72 km/h than at 40 km/h. The time gap at
	// level 3 is the control.
	for (int level = 3; level <= 4; ++level) {
		CaseSpec timeGap{"vc-time-gap-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, ""};
		timeGap.leaderKmh = 72.0;
		timeGap.passB = true;
		timeGap.couplingLines = true;
		timeGap.safetyMarginKind = "time_gap";
		timeGap.timeGapSeconds = 3.0;
		cases.push_back(timeGap);
	}
	CaseSpec relativeBraking{"vc-relative-braking-level-4", "baseline", {"F1", "F2"}, 4, ""};
	relativeBraking.leaderKmh = 72.0;
	relativeBraking.passB = true;
	relativeBraking.couplingLines = true;
	relativeBraking.safetyMarginKind = "relative_braking";
	relativeBraking.followerDecelerationMs2 = 0.5;
	cases.push_back(relativeBraking);
	// The same pair under the dynamic margin, at levels 3 and 4. At level 4 F2 counts on the emergency braking distance of F1 and runs
	// closer behind it than at level 3.
	for (int level = 3; level <= 4; ++level) {
		CaseSpec dynamicMargin = relativeBraking;
		dynamicMargin.name = "vc-dynamic-margin-level-" + std::to_string(level);
		dynamicMargin.level = level;
		dynamicMargin.safetyMarginKind = "dynamic";
		cases.push_back(dynamicMargin);
	}
	// Four trains with the data of three train types close up behind a first train that runs at 65 km/h at first, and then run
	// as a convoy over gradients of up to 1.5 %, under the dynamic margin.
	CaseSpec convoy{"vc-dynamic-convoy-level-4", "baseline", {"V1", "V2", "V3", "V4"}, 4, ""};
	convoy.couplingLines = true;
	convoy.safetyMarginKind = "dynamic";
	convoy.convoy = true;
	cases.push_back(convoy);
	// The same pair under the fixed margin and the time gap of 1 s: F2 predicts where F1 would stop with the braking of F1, which
	// brakes harder, and keeps its braking distance to that point. Before, it predicted the stop with its own braking and ran
	// into F1 when F1 braked.
	for (const char* const kind : {"fixed", "time_gap"}) {
		CaseSpec weakBrake{"vc-weak-brake-" + std::string(kind == std::string("fixed") ? "fixed" : "time-gap") + "-level-4", "baseline",
			{"F1", "F2"}, 4, ""};
		weakBrake.leaderKmh = 72.0;
		weakBrake.passB = true;
		weakBrake.couplingLines = true;
		weakBrake.safetyMarginKind = kind;
		weakBrake.followerDecelerationMs2 = 0.5;
		cases.push_back(weakBrake);
	}
	// F1 runs at 72 km/h and calls at B, where F2 does not call: F2 couples to F1 before B and is decoupled when F1 stops there.
	// In the second case a measure cancels F1 from B at 420 s, so that it leaves the network at B and F2 runs on alone to C.
	for (const char* name : {"vc-service-dwell-level-4", "vc-end-at-b-level-4"}) {
		CaseSpec spec{name, "baseline", {"F1", "F2"}, 4, ""};
		spec.leaderKmh = 72.0;
		spec.couplingLines = true;
		spec.serviceLifecycle = true;
		cases.push_back(spec);
	}
	// R1 is due at B, on the track on which S1 runs into B, while S1 is on 3-B0: it enters after S1 has left the network at B.
	for (int level = 3; level <= 4; ++level) {
		CaseSpec spec{"opposing-entry-level-" + std::to_string(level), "baseline", {"S1", "R1"}, level, ""};
		spec.opposingEntry = true;
		spec.departureEntry = 300.0;
		cases.push_back(spec);
	}
	// R1 is due at B when S1, on 2-B0, can no longer stop before 3-B0: it enters after S1 has left the network at B.
	for (int level = 3; level <= 4; ++level) {
		CaseSpec spec{"opposing-approach-level-" + std::to_string(level), "baseline", {"S1", "R1"}, level, ""};
		spec.opposingEntry = true;
		spec.departureEntry = 240.0;
		cases.push_back(spec);
	}
	// R2 comes from D towards B while F1 stands at B, on the track from B to the switch that R2 runs over: R2 waits on the branch
	// until F1 has passed the switch.
	for (int level = 3; level <= 4; ++level) {
		CaseSpec spec{"opposing-junction-level-" + std::to_string(level), "baseline", {"F1", "R2"}, level, ""};
		spec.merge = true;
		spec.opposingJunction = true;
		cases.push_back(spec);
	}
	// F1 holds the restriction from 1-B0 to 4-B0 and calls at B in it. R2 starts at E on the branch and waits in front of the switch
	// section, 20 m before the switch, until F1 has passed the switch and left the restriction; then it crosses the restriction to A.
	for (int level : {0, 3, 4}) {
		CaseSpec spec{"single-track-junction-level-" + std::to_string(level), "baseline", {"F1", "R2"}, level, "", true};
		spec.merge = true;
		spec.singleTrackJunction = true;
		cases.push_back(spec);
	}
	// Two holds of the train that comes towards a switch: R1 on the plain block before the switch, and F2 on the switch section, of
	// which R2 runs over the branch part.
	for (const char* const holding : {"switch", "branch"})
		for (int level = 3; level <= 4; ++level) {
			const bool onBlock = std::string(holding) == "switch";
			CaseSpec spec{"opposing-" + std::string(holding) + "-level-" + std::to_string(level), "baseline",
				{"F2", onBlock ? "R1" : "R2"}, level, ""};
			spec.opposingSwitch = onBlock;
			spec.opposingBranch = !onBlock;
			cases.push_back(spec);
		}
	// The junction of addBranch. F2 couples to F1, which runs at 72 km/h, before their routes split at the diverging switch; R2
	// comes from the branch behind R1, which runs at 72 km/h, and couples to it after the switch. Level 3 is the control.
	for (const char* junction : {"split", "merge"})
		for (int level = 3; level <= 4; ++level) {
			const bool split = std::string(junction) == "split";
			const std::string name = "vc-" + std::string(junction) + "-level-" + std::to_string(level);
			CaseSpec spec{name, "baseline", split ? std::vector<std::string>{"F1", "F2"} : std::vector<std::string>{"R1", "R2"}, level, ""};
			spec.split = split;
			spec.merge = !split;
			spec.leaderKmh = 72.0;
			spec.passB = true;
			spec.couplingLines = true;
			cases.push_back(spec);
		}
	// The pair of the vc-* cases, F1 at 72 km/h and F2 coupled behind it, without B stops, meets a disruption ahead, which ends
	// while the pair stands or runs: a track closure of 5-B0 from 420 s to 600 s, or a speed restriction of 40 km/h on 5-B0 from 420 s
	// to 650 s. Or it runs through a single-track restriction from 5-B0 to 6-B0, protected by 4-B0 and 7-B0, which F1 holds and which
	// does not hold F2 (#1546). Level 3 is the control.
	for (const char* const disruption : {"track-closure", "speed-restriction", "single-track"})
		for (int level = 3; level <= 4; ++level) {
			const bool singleTrack = std::string(disruption) == "single-track";
			CaseSpec spec{"vc-" + std::string(disruption) + "-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, "", singleTrack};
			if (singleTrack)
				spec.restriction = {"5-B0", "6-B0", "4-B0", "7-B0"};
			spec.leaderKmh = 72.0;
			spec.passB = true;
			spec.couplingLines = true;
			cases.push_back(spec);
		}
	// The pair of vc-track-closure-level-4 with a closure that lasts until the end of the run: F1 stands in front of it and F2 behind
	// F1, coupled, until the end.
	CaseSpec closedForever{"vc-track-closure-forever-level-4", "baseline", {"F1", "F2"}, 4, ""};
	closedForever.leaderKmh = 72.0;
	closedForever.passB = true;
	closedForever.couplingLines = true;
	cases.push_back(closedForever);
	// The pair of vc-breakdown-hold on a line that falls at 3 % up to 4 km and rises at 3 % after it. A breakdown holds F1 from 266 s
	// to 326 s just after the change, so that F2 brakes on the downhill towards F1, which stops on the uphill. Level 0 is the control.
	for (int level : {0, 3, 4}) {
		CaseSpec spec{"vc-downhill-hold-level-" + std::to_string(level), "baseline", {"F1", "F2"}, level, ""};
		spec.leaderKmh = 72.0;
		spec.passB = true;
		spec.couplingLines = true;
		spec.gradient = kDownhillGradient;
		cases.push_back(spec);
	}
	// The pair of vc-breakdown-hold with F2 at half the tractive effort: it couples later, falls behind F1 when both start again, and
	// couples again when it has caught up.
	CaseSpec weakFollower{"vc-weak-follower-level-4", "baseline", {"F1", "F2"}, 4, ""};
	weakFollower.leaderKmh = 72.0;
	weakFollower.passB = true;
	weakFollower.couplingLines = true;
	weakFollower.followerTractionShare = 0.5;
	cases.push_back(weakFollower);
	// The pair of the vc-* cases runs from level 4 into level 3 at B. F2 is decoupled when its head has passed B, and keeps its
	// braking distance to F1 from there.
	CaseSpec intoLevel3{"vc-border-4-3", "baseline", {"F1", "F2"}, 4, ""};
	intoLevel3.borderKm = kBorderKm;
	intoLevel3.secondLevel = 3;
	intoLevel3.leaderKmh = 72.0;
	intoLevel3.passB = true;
	intoLevel3.couplingLines = true;
	cases.push_back(intoLevel3);
	// The same pair runs into level 0 at B, back to level 4 at 12 km. F2 falls back before B, where F1 occupies the block beyond
	// the signal, so that it can stop at the signal. In vc-border-4-0-4-free F1 runs at line speed, without the B stop, and has left
	// the level 0 block when F2 reaches B: F2 runs on without stopping. In vc-border-4-0-4-stop-b F2 calls at B, on the border, and
	// waits there after its dwell of 60 s, without planned times at B, while a breakdown holds F1 in the level 0 block.
	for (const char* const name : {"vc-border-4-0-4", "vc-border-4-0-4-free", "vc-border-4-0-4-stop-b"}) {
		CaseSpec spec{name, "baseline", {"F1", "F2"}, 4, ""};
		spec.borderKm = kBorderKm;
		spec.secondLevel = 0;
		spec.returnKm = 12.0;
		spec.leaderKmh = std::string(name) == "vc-border-4-0-4-free" ? 0.0 : 72.0;
		spec.passB = std::string(name) != "vc-border-4-0-4-stop-b";
		spec.couplingLines = true;
		cases.push_back(spec);
	}
	// The coupled pair of vc-service-dwell-level-4 at the end of a run at B: a breakdown of F1 from 420 s to 700 s ends its run at its
	// next station, B (#1494), or a measure cancels F2, which does not call at B in the other cases, from B at 420 s (#1474).
	for (const char* const name : {"vc-breakdown-end-at-b-level-4", "vc-follower-ends-at-b-level-4"}) {
		CaseSpec spec{name, "baseline", {"F1", "F2"}, 4, ""};
		spec.leaderKmh = 72.0;
		spec.couplingLines = true;
		spec.serviceLifecycle = std::string(name) == "vc-breakdown-end-at-b-level-4";
		cases.push_back(spec);
	}
	// The coupled pair of vc-service-dwell-level-4 meets a dispatching measure at B (addCoupledHold): a transfer connection keeps F1
	// there for Q1, dwell control keeps F1 there behind H1, or a transfer connection keeps F2 there for Q1 while F1 passes.
	const struct {
		const char* name;
		const char* hold;
		std::vector<std::string> services;
	} coupledHolds[] = {
		{"vc-hold-connection-level-4", "leader", {"F1", "F2", "Q1"}},
		{"vc-dwell-control-level-4", "dwell-control", {"H1", "F1", "F2"}},
		{"vc-hold-follower-level-4", "follower", {"F1", "F2", "Q1"}},
	};
	for (const auto& coupledHold : coupledHolds) {
		CaseSpec spec{coupledHold.name, "baseline", coupledHold.services, 4, ""};
		spec.leaderKmh = 72.0;
		spec.couplingLines = true;
		spec.serviceLifecycle = std::string(coupledHold.hold) != "follower";
		spec.coupledHold = coupledHold.hold;
		cases.push_back(spec);
	}
	// A breakdown from 200 s to 700 s ends the run of F1 at its next station, B, while it runs from A to B: F1 stops at B and stands
	// there until 700 s, when it leaves the network, and F2 waits behind it until then.
	cases.push_back({"breakdown-end-at-b-level-0", "baseline", {"F1", "F2"}, 0, ""});
	// F1 repeats every 350 s, three times, and a breakdown of every occurrence from 200 s to 700 s ends the run at the next
	// station: F1-1, which runs then, and F1-2, which enters at 410 s, end their runs at B, and F1-3, which enters at 760 s,
	// after the breakdown, calls at B and runs on to C.
	cases.push_back({"breakdown-end-repeat-level-0", "baseline", {"F1"}, 0, ""});
	// A breakdown from 200 s to 1300 s ends the run of F1 at B, just before a restriction from B to C, while R1 runs from C to B
	// from 800 s: F1 stands at B past its timetabled departure, but does not ask for the restriction, so R1 crosses it before F1
	// leaves the network.
	CaseSpec runEndBefore{"breakdown-end-before-zone-level-0", "baseline", {"F1", "R1"}, 0, "", true};
	runEndBefore.restriction = {"5-B0", "6-B0", "4-B0", "7-B0"};
	cases.push_back(runEndBefore);
	// A measure at 30 s ends the run of F1 at B, where the track closure of 4-B0 and 5-B0 from 90 s to 700 s starts, so the closure
	// lies past the end of its run; F2 runs on to C through it. In the first case a restriction from 2-B0 to 3-B0 ends at B, and a
	// train that runs into the closure could not leave it: F1, which asks for it after 90 s, crosses it without waiting, while F2 is
	// kept out until the closure ends. In the queue case the restriction is 2-B0 alone, and 3-B0 has room for one train before the
	// closure: F1, which leaves the network at B, does not take it, so F2 enters behind F1 at 200 s and reaches B after the closure.
	for (const bool queue : {false, true}) {
		CaseSpec spec{std::string("closure-past-run-end-") + (queue ? "queue-" : "") + "level-0", "baseline", {"F1", "F2"}, 0, "", true};
		spec.restriction = queue ? std::vector<std::string>{"2-B0", "2-B0", "2-B0", "2-B0"} : std::vector<std::string>{"2-B0", "3-B0", "2-B0", "3-B0"};
		cases.push_back(spec);
	}
	// TA runs from A to B, where its train continues as TB back to A after a turnaround of 420 s (addTurnaround). TB leaves at its
	// planned departure, with the slack of the turnaround left over. Late, TA runs at 60 km/h and arrives late, and TB leaves late
	// by what the slack of 40 s does not take up. With the occurrences only TA-2 continues, as TB-2; TA-1 leaves the network at B and TB-1 enters there on its
	// own. At level 4 the train takes over the authorities of TA. Shared, the two stand on the same section, 4-B0, which stays
	// occupied through the handover. With the switch, a timetable switch suspends TB, so the run drops the turnaround: TA leaves the
	// network at B and frees the platform, and TB does not enter.
	const struct {
		const char* name;
		const char* variant;
		int level;
	} turnarounds[] = {
		{"turnaround-level-0", "plain", 0},
		{"turnaround-late-level-0", "late", 0},
		{"turnaround-occurrences-level-0", "occurrences", 0},
		{"turnaround-level-4", "plain", 4},
		{"turnaround-shared-level-0", "shared", 0},
		{"turnaround-shared-level-4", "shared", 4},
		{"turnaround-switch-level-0", "switch", 0},
	};
	for (const auto& turnaround : turnarounds) {
		CaseSpec spec{turnaround.name, "baseline", {"TA", "TB"}, turnaround.level, ""};
		spec.turnaround = turnaround.variant;
		spec.delayLines = true;
		cases.push_back(spec);
	}
	// SA splits at B into SB, with the front unit, and SC, which stands 70 m behind it and leaves once SB has cleared it. JB stands at
	// B, and JC closes up behind it and calls 2 m behind its tail; they join as JD (SplitJoinScene.h). Late, a breakdown holds SA,
	// or JC, on its way to B, which delays the parts, or JD.
	for (const char* variant : {"split", "split-late", "join", "join-late"})
		for (const int level : {0, 4}) {
			const bool split = variant[0] == 's';
			CaseSpec spec{std::string(variant) + "-level-" + std::to_string(level), "baseline",
				split ? std::vector<std::string>{"SA", "SB", "SC"} : std::vector<std::string>{"JB", "JC", "JD"}, level, ""};
			spec.splitJoin = variant;
			spec.delayLines = true;
			cases.push_back(spec);
		}
	for (const auto& entry : std::vector<std::pair<std::string, int>>{
			 {"plain", 0}, {"plain", 4}, {"entered", 0}, {"breakdown", 0}, {"single-track", 0}, {"single-track", 4}}) {
		const std::string variant = entry.first == "plain" ? "" : entry.first + "-";
		CaseSpec spec{"short-turn-" + variant + "level-" + std::to_string(entry.second), "baseline", {"TA", "TB"}, entry.second, ""};
		spec.shortTurn = entry.first;
		spec.delayLines = true;
		// TA runs through the single track 2-B0 to 3-B0 and turns at B, at its end; TB starts on 4-B0, outside the track that TA
		// stands on, into the single track that TA holds.
		if (entry.first == "single-track") {
			spec.singleTrack = true;
			spec.restriction = {"2-B0", "3-B0", "1-B0", "4-B0"};
		}
		cases.push_back(spec);
	}
	for (const int level : {0, 1, 2, 3, 4, 5}) {
		CaseSpec spec{"short-turn-standby-level-" + std::to_string(level), "baseline", {"TA", "TS"}, level, ""};
		spec.standbyShortTurn = "plain";
		spec.delayLines = true;
		cases.push_back(spec);
	}
	for (const auto& entry : std::vector<std::pair<std::string, int>>{
			 {"unused", 0}, {"single-track", 0}, {"single-track", 4}, {"way-out", 0}, {"way-out", 3}, {"way-out", 4}}) {
		const bool wayOut = entry.first == "way-out";
		CaseSpec spec{"short-turn-standby-" + entry.first + "-level-" + std::to_string(entry.second), "baseline",
			wayOut ? std::vector<std::string>{"TA", "TS", "TW"} : std::vector<std::string>{"TA", "TS"}, entry.second, ""};
		spec.standbyShortTurn = entry.first;
		spec.delayLines = true;
		if (entry.first == "single-track") {
			spec.singleTrack = true;
			spec.restriction = {"2-B0", "3-B0", "1-B0", "4-B0"};
		}
		// The zone runs from 2-B0 to 4-B0, from 4 km to 10 km: TA stands in it at B and TS starts in it on 4-B0. TS leaves it toward
		// A over 1-B0 and 0-B0, where TW runs from A to P, at 4 km just before the zone, and ends its run.
		if (wayOut) {
			spec.singleTrack = true;
			spec.restriction = {"3-B0", "3-B0", "2-B0", "4-B0"};
		}
		cases.push_back(spec);
	}
	return cases;
}

const CaseSpec* findCase(const std::vector<CaseSpec>& cases, const std::string& name) {
	for (const CaseSpec& spec : cases)
		if (spec.name == name)
			return &spec;
	return nullptr;
}

// ---------------------------------------------------------------------------
// Running one case
// ---------------------------------------------------------------------------

class CoutSilencer {
public:
	CoutSilencer() : saved_(std::cout.rdbuf(sink_.rdbuf())) {}
	~CoutSilencer() { std::cout.rdbuf(saved_); }

private:
	std::ostringstream sink_;
	std::streambuf* saved_;
};

// Checks the signal states of every snapshot against the section codes of all
// routes, which is what the canvas is given: one entry per section and
// direction, the most restrictive code of the route copies, the level of the
// section, and the failure flag exactly inside the incident window. The blocked
// flag of the sections has to follow the same window.
class SnapshotSignalChecker {
public:
	void check(const GuiSimulationSnapshot& snapshot) {
		struct Expected {
			int code = 0;
			int level = kGuiSignalNoLevel;
		};
		std::map<std::pair<std::string, bool>, Expected> expected;
		const int routeCount = std::min(simulation.run().infra.numRoutes, static_cast<int>(simulation.run().infra.routes.size()));
		for (int r = 0; r < routeCount; ++r) {
			const Route& route = simulation.run().infra.routes[r];
			for (int b = 0; b < route.N_Block_Sections; ++b) {
				const Section& section = route.sequence_of_block_sections[b];
				const int code = static_cast<int>(section.code);
				const int level = guiSignalHasLevel(section.SignallingLevel) ? section.SignallingLevel : kGuiSignalNoLevel;
				for (const std::string& id : signalIds(section.ID)) {
					const auto inserted = expected.try_emplace({id, route.reversed_direction}, Expected{code, level});
					if (inserted.second || level == kGuiSignalNoLevel)
						continue;
					Expected& entry = inserted.first->second;
					if (entry.level == kGuiSignalNoLevel) {
						entry = {code, level};
						continue;
					}
					if (entry.level != level)
						fail(snapshot.timestep,
							"route copies of " + describe({id, route.reversed_direction}) + " have levels "
								+ std::to_string(entry.level) + " and " + std::to_string(level));
					if (guiSignalRestriction(code) < guiSignalRestriction(entry.code))
						entry.code = code;
				}
			}
		}
		std::set<std::string> failedIds;
		std::set<std::string> expectedBlockedIds;
		for (const SimulationIncident& incident : simulation.run().incidents) {
			const bool hasEnd = incident.hasEndSeconds || incident.endSeconds != 0.0;
			const bool active = snapshot.timestep >= incident.startSeconds
				&& (!hasEnd || snapshot.timestep <= incident.endSeconds);
			if (!active)
				continue;
			if (incident.type == IncidentType::SignalFailure) {
				failedIds.insert(incident.resolvedSectionIDs.begin(), incident.resolvedSectionIDs.end());
				expectedBlockedIds.insert(incident.resolvedSectionIDs.begin(), incident.resolvedSectionIDs.end());
			} else if (incident.type == IncidentType::TrackClosure) {
				expectedBlockedIds.insert(incident.resolvedSectionIDs.begin(), incident.resolvedSectionIDs.end());
			}
		}
		failedIds.erase("");
		expectedBlockedIds.erase("");
		// The sections of an active signal failure or track closure are drawn as blocked, and no other section is.
		std::set<std::string> blockedIds;
		for (const GuiSectionState& section : snapshot.sectionStates)
			if (section.blocked)
				blockedIds.insert(section.sectionId);
		if (blockedIds != expectedBlockedIds)
			fail(snapshot.timestep,
				"the blocked sections are [" + joined(blockedIds) + "], the active section incidents have [" + joined(expectedBlockedIds) + "]");
		std::set<std::pair<std::string, bool>> seen;
		for (const GuiSignalState& state : snapshot.signalStates) {
			const auto key = std::make_pair(state.sectionId, state.reversedDirection);
			if (!seen.insert(key).second) {
				fail(snapshot.timestep, "two entries for " + describe(key));
				continue;
			}
			const auto found = expected.find(key);
			if (found == expected.end()) {
				fail(snapshot.timestep, "an entry for " + describe(key) + " that no route has");
				continue;
			}
			if (state.code != found->second.code || state.level != found->second.level)
				fail(snapshot.timestep,
					describe(key) + " has code " + std::to_string(state.code) + " level " + std::to_string(state.level)
						+ ", the route copies give code " + std::to_string(found->second.code) + " level "
						+ std::to_string(found->second.level));
			if (state.failed != (failedIds.count(state.sectionId) > 0))
				fail(snapshot.timestep, describe(key) + " has failed=" + (state.failed ? "1" : "0"));
		}
		for (const auto& entry : expected)
			if (!seen.count(entry.first))
				fail(snapshot.timestep, "no entry for " + describe(entry.first));
	}

	const std::vector<std::string>& problems() const { return problems_; }

private:
	// The block IDs a section signals for. A section made at a switch has the
	// form "@a-B0@-1.5/@b-B1@-2.5" and signals for both blocks.
	static std::vector<std::string> signalIds(const std::string& id) {
		if (id.empty())
			return {};
		if (id.find('/') == std::string::npos)
			return {id};
		const std::size_t first = id.find("@-");
		const std::size_t middle = id.find("/@", first == std::string::npos ? 0 : first + 1);
		const std::size_t last = id.find("@-", middle == std::string::npos ? 0 : middle + 1);
		if (first == std::string::npos || middle == std::string::npos || last == std::string::npos)
			return {};
		return {id.substr(0, first + 1), id.substr(middle + 1, last - middle)};
	}

	static std::string describe(const std::pair<std::string, bool>& key) {
		return key.first + (key.second ? " (reversed)" : " (forward)");
	}

	static std::string joined(const std::set<std::string>& ids) {
		std::string text;
		for (const std::string& id : ids)
			text += (text.empty() ? "" : ",") + id;
		return text;
	}

	void fail(int step, const std::string& text) {
		if (problems_.size() < 10)
			problems_.push_back("step " + std::to_string(step) + ": " + text);
	}

	std::vector<std::string> problems_;
};

// Stores the first snapshot, then records only changes in passenger state.
class PassengerTrace {
public:
	void record(const GuiSimulationSnapshot& snapshot) {
		const auto observe = [this, &snapshot](Line line) {
			const auto previous = previous_.find(line.key);
			if (initialized_ && (previous == previous_.end() || !sameLine(previous->second, line))) {
				Line changed = line;
				changed.fields.insert(changed.fields.begin(), integerField("t", snapshot.timestep));
				lines_.push_back(std::move(changed));
			}
			previous_[line.key] = std::move(line);
		};
		for (const Passenger& p : simulation.run().passengers)
			observe({"pax " + p.ID + " state",
				{integerField("in", p.IsIntheNetwork), textField("status", passengerStatusName(p.CurrentStatus)),
					textField("journey", p.current_JourneyID), textField("trip", p.current_TripID),
					textField("waiting", p.Current_WaitingStationID + "/" + p.Current_WaitingStationPlatformID),
					textField("to_wait", p.Current_Train_To_Wait), textField("boarded", p.Current_Train_Boarded),
					textField("arrival", p.Current_Arrival_Station)}});
		std::map<std::string, const GuiPassengerState*> listed;
		for (const GuiPlatformState& platform : snapshot.platforms) {
			std::string ids;
			for (const GuiPassengerState& p : platform.passengers) {
				ids += (ids.empty() ? "" : ",") + p.id;
				listed.emplace(p.id, &p);
			}
			Line line{"gui_platform " + platform.stationId + " " + platform.platformId, {textField("ids", ids)}};
			if (platform.passengerCount != static_cast<int>(platform.passengers.size()))
				line.fields.push_back(integerField("count", platform.passengerCount));
			if (platform.heldCount > 0)
				line.fields.push_back(integerField("held", platform.heldCount));
			const std::pair<PassengerWait::Group, const char*> groups[] = {{PassengerWait::LeftBehind, "left_behind"},
				{PassengerWait::MissedTrain, "missed_train"}, {PassengerWait::NewRoute, "new_route"}, {PassengerWait::NoService, "no_service"}};
			for (const auto& [group, name] : groups)
				if (platform.waitingGroups[group] > 0)
					line.fields.push_back(integerField(name, platform.waitingGroups[group]));
			observe(std::move(line));
		}
		// The passengers that a platform lists, in the order of the run.
		for (const Passenger& run : simulation.run().passengers) {
			const auto found = listed.find(run.ID);
			if (found == listed.end())
				continue;
			const GuiPassengerState& p = *found->second;
			Line line{"gui_passenger " + p.id,
				{textField("status", p.status), textField("platform", p.waitingPlatform), textField("next_train", p.nextTrain),
					textField("next_destination", p.nextDestination)}};
			if (p.group == PassengerWait::NoService)
				line.fields.push_back(integerField("no_service", 1));
			observe(std::move(line));
		}
		for (const GuiTrainState& train : snapshot.trains)
			observe({"onboard " + train.description,
				{integerField("n", train.currentOnboardPassengers), integerField("max", train.maxOnboardPassengers)}});
		initialized_ = true;
	}

	const Observation& lines() const { return lines_; }

private:
	bool initialized_ = false;
	std::map<std::string, Line> previous_;
	Observation lines_;
};

// Reads the signalling state after every simulated second through the same
// signal the GUI uses.
class StepRecorder : public QObject {
public:
	struct Authority {
		std::string part, section;
		double position = 0.0;
		bool reversed = false;
	};

	struct Boundary {
		int step = 0;
		std::vector<Authority> authorities; // The SignalFailure movement authorities.
		std::vector<std::string> blocked;
	};

	struct RouteCodes {
		int routeIndex = 0;
		std::vector<std::string> sectionIds;
		// Per section: (step, code) at every change, starting with step 0.
		std::vector<std::vector<std::pair<int, double>>> changes;
	};

	StepRecorder(const std::vector<int>& routes, const std::set<int>& boundarySteps, PassengerTrace* passengers)
		: boundarySteps_(boundarySteps), passengers_(passengers) {
		for (int routeIndex : routes) {
			RouteCodes route;
			route.routeIndex = routeIndex;
			const Route& source = simulation.run().infra.routes[routeIndex];
			route.sectionIds.reserve(source.N_Block_Sections);
			for (int b = 0; b < source.N_Block_Sections; ++b)
				route.sectionIds.push_back(source.sequence_of_block_sections[b].ID);
			route.changes.resize(source.N_Block_Sections);
			routes_.push_back(std::move(route));
		}
	}

	void onSnapshotAvailable() {
		const auto snapshot = simulation.takeSimulationSnapshot();
		if (!snapshot)
			return;
		const int step = snapshot->timestep;
		++callbacks_;
		signalChecker_.check(*snapshot);
		if (passengers_)
			passengers_->record(*snapshot);
		for (RouteCodes& route : routes_) {
			const Route& source = simulation.run().infra.routes[route.routeIndex];
			for (int b = 0; b < source.N_Block_Sections; ++b) {
				auto& changes = route.changes[b];
				const double code = source.sequence_of_block_sections[b].code;
				if (changes.empty() || changes.back().second != code)
					changes.emplace_back(step, code);
			}
		}
		if (boundarySteps_.count(step)) {
			Boundary boundary;
			boundary.step = step;
			for (const MovementAuthority& authority : simulation.run().etcsMa) {
				if (authority.type != AuthorityKind::SignalFailure)
					continue;
				boundary.authorities.push_back(
					{authorityTrainEndName(authority.typePart), authority.BSID, authority.AbsPosEoA, authority.ReversedDirection});
			}
			for (const GuiSectionState& section : snapshot->sectionStates)
				if (section.blocked)
					boundary.blocked.push_back(section.sectionId);
			boundaries_.push_back(std::move(boundary));
		}
	}

	int callbacks() const { return callbacks_; }
	const SnapshotSignalChecker& signalChecker() const { return signalChecker_; }
	const std::vector<RouteCodes>& routes() const { return routes_; }
	const std::vector<Boundary>& boundaries() const { return boundaries_; }

private:
	std::set<int> boundarySteps_;
	std::vector<RouteCodes> routes_;
	std::vector<Boundary> boundaries_;
	int callbacks_ = 0;
	SnapshotSignalChecker signalChecker_;
	PassengerTrace* passengers_;
};

struct TrainTrack {
	std::string name;
	int routeIndex = 0;
	double length = 0.0;
	double entry = 0.0;
	int first = 0; // First and last active step; first > last when never active.
	int last = -1;
	const std::vector<double>* position = nullptr;
	const std::vector<double>* speed = nullptr;
};

struct Stop {
	int first = 0;
	int last = 0;
	double position = 0.0;
};

struct Separation {
	std::string leader, follower;
	bool overlap = false; // False when the two trains are never in the network together.
	int step = 0;
	double gap = 0.0; // Rear of the leader minus head of the follower, at its smallest.
};

struct RunOutcome {
	Observation observation;
	std::vector<std::string> invariantFailures;
	std::string error;
	int steps = 0;
	int aspectCycles = 0; // Route sections whose code left the clear code and returned to it.
	// What the delay analysis reads of the run.
	std::vector<TimetableResultRow> timetable;
	RunResults results;
	double baseTimeSeconds = 0.0;
	bool hasIncidents = false;
	bool hasEntranceDelays = false;
};

// The code of a section that holds no train and no reservation.
constexpr double kClearCode = 270.0;

// True when a section leaves the clear code and returns to it, as it does when a train passes and releases it.
bool leavesClearAndReturns(const std::vector<std::pair<int, double>>& changes) {
	bool wasClear = false;
	bool leftClear = false;
	for (const auto& change : changes) {
		if (change.second == kClearCode) {
			if (leftClear)
				return true;
			wasClear = true;
		} else if (wasClear) {
			leftClear = true;
		}
	}
	return false;
}

std::vector<std::string> splitWords(const std::string& text) {
	std::istringstream in(text);
	std::vector<std::string> words;
	std::string word;
	while (in >> word)
		words.push_back(word);
	return words;
}

bool parseReal(const std::string& text, double& value) {
	std::istringstream in(text);
	in.imbue(std::locale::classic());
	in >> value;
	return !in.fail() && in.eof();
}

// Rows of a station statistics file (Stats_Stations.txt, or Pos&Neg_Stats_Stations.txt
// with the early arrivals as negative delays) whose name starts with a letter, keyed
// by the header names. The files have six significant digits.
bool readStationStats(const std::string& path, const std::string& keyPrefix, Observation& lines) {
	std::ifstream in(path);
	if (!in)
		return false;
	std::string text;
	std::vector<std::string> header;
	while (std::getline(in, text)) {
		const std::vector<std::string> words = splitWords(text);
		if (words.empty())
			continue;
		if (header.empty()) {
			header = words;
			continue;
		}
		if (!std::isalpha(static_cast<unsigned char>(words[0][0])))
			continue;
		Line line;
		line.key = keyPrefix + " " + words[0];
		for (size_t i = 1; i < words.size(); ++i) {
			const std::string name = i < header.size() ? header[i] : "col" + std::to_string(i);
			double value = 0.0;
			if (parseReal(words[i], value))
				line.fields.push_back(statField(name, value));
			else
				line.fields.push_back(textField(name, words[i]));
		}
		lines.push_back(std::move(line));
	}
	return true;
}

std::vector<Stop> findStops(const TrainTrack& train) {
	constexpr double kStandstill = 1e-3;
	constexpr int kMinimumStopSteps = 5;
	std::vector<Stop> stops;
	const auto& speed = *train.speed;
	const auto& position = *train.position;
	int t = train.first;
	while (t <= train.last) {
		if (speed[t] >= kStandstill) {
			++t;
			continue;
		}
		int end = t;
		while (end + 1 <= train.last && speed[end + 1] < kStandstill)
			++end;
		if (end - t + 1 >= kMinimumStopSteps)
			stops.push_back({t, end, position[t]});
		t = end + 1;
	}
	return stops;
}

std::string joinSet(const std::vector<std::string>& values) {
	if (values.empty())
		return "-";
	std::string out;
	for (const std::string& value : values) {
		if (!out.empty())
			out += ',';
		out += value;
	}
	return out;
}

std::vector<TrainTrack> collectTracks() {
	std::vector<TrainTrack> tracks;
	for (int i = 0; i < simulation.run().numTrains; ++i) {
		const Train& train = simulation.run().trains[i];
		TrainTrack track;
		track.name = train.trainDescription;
		track.routeIndex = train.indexOfRoute;
		track.length = train.train_length;
		track.entry = train.departure_time;
		const int available = static_cast<int>(std::min(train.instant_spatial_position.size(),
			train.instant_train_speed.size()));
		track.first = std::max(static_cast<int>(train.departure_time), train.earliestActiveTrajectoryIndex);
		track.last = std::min(train.End_Time, available - 1);
		// A train that never entered, such as one that a measure cancelled before its entry, has no active steps.
		if (train.earliestActiveTrajectoryIndex < 0)
			track.last = track.first - 1;
		track.position = &train.instant_spatial_position;
		track.speed = &train.instant_train_speed;
		tracks.push_back(track);
	}
	return tracks;
}

// True when a train of a junction case with its head at route position head (m) is on the part of B0 that both routes share:
// up to the switch on routeSplit and route0, from the switch on routeMerge and route1, which start at 16 km.
bool onSharedLine(const CaseSpec& spec, double head) {
	return spec.split ? head <= kSwitchKm * 1000.0 : head >= (kFixtureLengthKm - kSwitchKm) * 1000.0;
}

// True when the trains named follower and leader make one train in step t: the rear part of a split that has not left its first stop
// behind a part ahead of it, or a train on its join approach behind its partner once it may come closer than the safety margin.
bool oneTrainAt(const std::string& follower, const std::string& leader, int t) {
	const SimulationRun& run = simulation.run();
	const auto named = [&run](const std::string& name) {
		return std::find_if(run.trains.begin(), run.trains.end(), [&name](const Train& train) { return train.trainDescription == name; });
	};
	const auto rear = named(follower);
	const auto ahead = named(leader);
	if (rear == run.trains.end() || ahead == run.trains.end())
		return false;
	const int aheadIndex = static_cast<int>(ahead - run.trains.begin());
	if (rear->isPartAhead(aheadIndex)) {
		const double left = rear->StationDepartures[rear->runStartStop];
		return left < 0.0 || t <= left / timestep;
	}
	return rear->joinPartner == aheadIndex && rear->instant_spatial_position[static_cast<std::size_t>(t)] >= rear->joinCapFromMetres;
}

// Each train with the train that entered before it on the same route. In the junction cases the two trains run on different
// routes, and they share only B0: the gap is measured in the steps in which the head of the later train is on B0, from the
// tail of the train ahead to the head of the train behind, whichever of the two is ahead.
std::vector<Separation> measureSeparations(const std::vector<TrainTrack>& tracks, const CaseSpec& spec) {
	const bool junction = spec.split || spec.merge;
	std::vector<size_t> byEntry(tracks.size());
	for (size_t i = 0; i < tracks.size(); ++i)
		byEntry[i] = i;
	std::stable_sort(byEntry.begin(), byEntry.end(), [&tracks](size_t a, size_t b) {
		return tracks[a].entry < tracks[b].entry;
	});
	std::vector<Separation> separations;
	for (size_t i = 0; i < byEntry.size(); ++i) {
		const TrainTrack& follower = tracks[byEntry[i]];
		const TrainTrack* leader = nullptr;
		for (size_t j = i; j-- > 0;) {
			if (junction || tracks[byEntry[j]].routeIndex == follower.routeIndex) {
				leader = &tracks[byEntry[j]];
				break;
			}
		}
		if (!leader)
			continue;
		Separation separation;
		separation.leader = leader->name;
		separation.follower = follower.name;
		separation.gap = std::numeric_limits<double>::infinity();
		for (int t = std::max(leader->first, follower.first); t <= std::min(leader->last, follower.last); ++t) {
			const double leaderHead = (*leader->position)[t];
			const double followerHead = (*follower.position)[t];
			if (junction && !onSharedLine(spec, followerHead))
				continue;
			const double gap = junction && followerHead > leaderHead ? followerHead - follower.length - leaderHead
																	 : leaderHead - leader->length - followerHead;
			// The parts of a split, and a joining train behind its partner, may stand right behind each other but never overlap.
			constexpr double kOneTrainTolerance = 1e-6;
			if (!spec.splitJoin.empty() && gap >= -kOneTrainTolerance && oneTrainAt(follower.name, leader->name, t))
				continue;
			if (gap < separation.gap) {
				separation.gap = gap;
				separation.step = t;
				separation.overlap = true;
			}
		}
		separations.push_back(separation);
	}
	return separations;
}

// A run reports one arrival delay per train and station, whichever output is read.
// The total of a station in Stats_Stations.txt is the sum of the late arrivals the
// timetable results report there, the total in Pos&Neg_Stats_Stations.txt the sum of
// all of them, and N_StopTrains counts the arrival delays. A train that did not arrive,
// or has no planned arrival, has no delay in the results and is not counted.
std::vector<std::string> findStatisticsViolations(const Observation& obs, const std::vector<TimetableResultRow>& rows) {
	std::vector<std::string> failures;
	int comparedLate = 0;
	int comparedSigned = 0;
	for (const Line& line : obs) {
		const bool late = line.key.rfind("stats ", 0) == 0;
		if (!late && line.key.rfind("signed_stats ", 0) != 0)
			continue;
		const std::string station = line.key.substr(line.key.find(' ') + 1);
		if (station.rfind("Ent_", 0) == 0 || station == "DwT_Dist" || station == "TOTALS" || station == "Final_Station")
			continue;
		double expectedTotal = 0.0;
		int expectedCount = 0;
		for (const TimetableResultRow& row : rows) {
			if (row.stationId != station || !row.arrivalDelaySeconds.available)
				continue;
			expectedTotal += late ? std::max(0.0, row.arrivalDelaySeconds.value) : row.arrivalDelaySeconds.value;
			++expectedCount;
		}
		const std::string file = late ? "Stats_Stations.txt" : "Pos&Neg_Stats_Stations.txt";
		for (const Field& field : line.fields) {
			if (field.name == "Total_Delay" || field.name == "N_StopTrains")
				++(late ? comparedLate : comparedSigned);
			if (field.name == "Total_Delay" && std::fabs(field.real - expectedTotal) > std::max(0.5, 1e-5 * std::fabs(expectedTotal)))
				failures.push_back(file + " reports a total delay of " + formatReal(field.real) + " s at " + station
					+ ", the timetable results give " + formatReal(expectedTotal) + " s");
			if (field.name == "N_StopTrains" && std::fabs(field.real - expectedCount) > 0.5)
				failures.push_back(file + " counts " + formatReal(field.real) + " trains at " + station
					+ ", the timetable results give an arrival delay for " + std::to_string(expectedCount));
		}
	}
	const bool anyDelay = std::any_of(rows.begin(), rows.end(), [](const TimetableResultRow& row) { return row.arrivalDelaySeconds.available; });
	if (anyDelay && comparedLate == 0)
		failures.push_back("Stats_Stations.txt holds no station row to compare with the timetable results");
	if (anyDelay && comparedSigned == 0)
		failures.push_back("Pos&Neg_Stats_Stations.txt holds no station row to compare with the timetable results");
	return failures;
}

// The journeys of the run with missed connections, as "<journey>=<count>" separated by spaces.
std::string missedConnections(const SimulationRun& run) {
	std::string missed;
	for (const Passenger& passenger : run.passengers)
		for (const Journey& journey : passenger.Journeys)
			if (journey.MissedConnections > 0)
				missed += (missed.empty() ? "" : " ") + journey.ID + "=" + std::to_string(journey.MissedConnections);
	return missed;
}

// At level 4 a follower that is coupled when the first incident starts is coupled again at some time after the last incident
// has ended, before its leader leaves it at the end of the run. A case in which the leader ends its run at B has no leader then.
std::vector<std::string> findRecouplingViolations(const CaseSpec& spec, const SimulationRun& run, const std::vector<SceneIncident>& incidents) {
	if (!spec.couplingLines || spec.level != 4 || incidents.empty() || spec.serviceLifecycle)
		return {};
	double firstStart = std::numeric_limits<double>::infinity();
	double lastEnd = 0.0;
	for (const SceneIncident& incident : incidents) {
		firstStart = std::min(firstStart, incident.startSeconds);
		lastEnd = std::max(lastEnd, incident.endSeconds);
	}
	std::map<std::string, bool> coupled;
	std::map<std::string, bool> coupledAtStart;
	std::map<std::string, bool> coupledAfterEnd;
	const std::size_t notices = std::min({run.vcMsgTimestep.size(), run.vcMsgTrain.size(), run.vcMsgText.size()});
	for (std::size_t i = 0; i < notices; ++i) {
		const std::string& train = run.vcMsgTrain[i];
		const double t = run.vcMsgTimestep[i];
		if (t >= firstStart && coupledAtStart.count(train) == 0)
			coupledAtStart[train] = coupled[train];
		if (t >= lastEnd && coupled[train])
			coupledAfterEnd[train] = true;
		coupled[train] = run.vcMsgText[i] == "Virtually coupled";
		if (t >= lastEnd && coupled[train])
			coupledAfterEnd[train] = true;
	}
	// A train keeps the state of its last notice until the end of the run, which lasts beyond the incidents. A train without a
	// notice after the start of the incident had that state when it started.
	for (const auto& [train, state] : coupled) {
		if (coupledAtStart.count(train) == 0)
			coupledAtStart[train] = state;
		coupledAfterEnd[train] = coupledAfterEnd[train] || state;
	}
	std::vector<std::string> failures;
	for (const auto& [train, atStart] : coupledAtStart)
		if (atStart && !coupledAfterEnd[train])
			failures.push_back(train + " is not coupled again after the incidents end at " + std::to_string(lastEnd) + " s");
	return failures;
}

// The journeys for which the passenger history records another number of missed trains after a ride than Journey::MissedConnections
// counts, as journey=events/counted, or empty. Both come from PassengerJourneys::missedTrain; a train whose call a measure or a
// breakdown cut is not a missed connection.
// What is wrong in step with the train that a rolling stock handover hands over at its station: from the stop of the
// predecessor there to the departure of the successor exactly one of them stands there, and at a fixed-block level every section under
// it has the code of an occupied section, 0, on its route. Empty when nothing is wrong.
// With the switch of addTurnaround "switch", which suspends TB-1 after TA-1 has arrived at B, the run has no handover: TB-1 does
// not enter, and TA-1 leaves the network at B before the switch starts, so that the platform is free. Empty when that holds.
std::string suspendedTurnaroundProblem(const SimulationRun& run) {
	const Train* arriving = run.trainNamed("TA-1");
	const Train* returning = run.trainNamed("TB-1");
	if (arriving == nullptr || returning == nullptr)
		return "TA-1 or TB-1 is missing";
	if (!run.handovers.empty())
		return "the run has a handover";
	if (returning->CanEnter || !returning->OutOfSimulation)
		return "TB-1 entered";
	if (!arriving->OutOfSimulation || arriving->StationArrivals[arriving->numStations - 1] < 0.0 || arriving->End_Time >= 600.0)
		return "TA-1 did not leave the network at B before 600 s";
	return {};
}

// What the run of a short-turn-* case (addShortTurn, variant) did wrong, or empty: in "plain" TA ends at B, where TB, formed from
// it, starts and leaves no earlier than 120 s after the arrival and runs to A; in "entered" the measure is refused and TA runs to
// C; in "breakdown" the handover is dissolved, TA ends before B and TB enters at B on its own and runs to A.
std::string shortTurnProblem(const SimulationRun& run, const std::string& variant) {
	const auto trainOf = [&run](const char* id) -> const Train* {
		const auto found = std::find_if(run.trains.begin(), run.trains.end(), [id](const Train& train) { return train.serviceId == id; });
		return found == run.trains.end() ? nullptr : &*found;
	};
	const Train* arriving = trainOf("TA");
	const Train* returning = trainOf("TB");
	if (arriving == nullptr || returning == nullptr)
		return "TA or TB is missing";
	const int start = returning->runStartStop;
	const bool reachedA = returning->StationArrivals[returning->numStations - 1] >= 0.0;
	const bool reachedC = arriving->StationArrivals[arriving->numStations - 1] >= 0.0;
	if (variant == "entered") {
		const bool refused = run.appliedMeasures.size() == 1 && run.appliedMeasures.front().effects.size() == 1
			&& run.appliedMeasures.front().effects.front().refusal == "scene.measure.short_turn.return_entered";
		if (!refused || !run.handovers.empty() || start != 0)
			return "the measure was not refused with scene.measure.short_turn.return_entered";
		return reachedC && reachedA ? std::string() : "TA or TB did not run to its last stop";
	}
	if (run.handovers.size() != 1 || start != 1)
		return "TB does not start at B through one handover";
	const RollingStockHandover& handover = run.handovers.front();
	if (returning->StationArrivals[0] >= 0.0)
		return "TB called at C at " + std::to_string(returning->StationArrivals[0]) + " s";
	if (reachedC)
		return "TA reached C";
	if (!reachedA)
		return "TB did not run to A";
	if (variant == "breakdown")
		return handover.state == RollingStockHandover::State::Dissolved && returning->formedFrom.empty()
				&& returning->StationDepartures[start] >= 0.0
			? std::string()
			: "the handover was not dissolved, or TB did not leave B on its own";
	if (handover.state != RollingStockHandover::State::Done || returning->formedFrom != arriving->trainDescription)
		return "the handover was not done";
	if (returning->StationDepartures[start] < handover.arrivalSeconds + 120.0)
		return "TB left B " + std::to_string(returning->StationDepartures[start]) + " s, within 120 s of the arrival at "
			+ std::to_string(handover.arrivalSeconds) + " s";
	return {};
}

/// What the run of a short-turn-standby-* case (addStandbyShortTurn) did wrong, or empty. TS was formed in step formedAt, or -1. With
/// unused, TS stays dormant, never enters, and TA runs to C; in "unused" the measure is refused because TA has passed B. Otherwise
/// the measure forms TS in step 100, TS has no position sample before it, enters by taking over TA at B, leaves no earlier than its
/// planned departure and 120 s after the arrival of TA, and runs to A, and TA does not reach C; in "way-out" TS enters only after TW
/// has left the way out of the zone of TS at P.
std::string standbyShortTurnProblem(const SimulationRun& run, const std::string& variant, int formedAt) {
	const Train* arriving = run.trainNamed("TA-1");
	const Train* returning = run.trainNamed("TS-1");
	if (arriving == nullptr || returning == nullptr || !returning->standby || returning->runStartStop != 0)
		return "TA or standby TS starting at its first stop is missing";
	const bool reachedC = arriving->StationArrivals[arriving->numStations - 1] >= 0.0;
	if (variant == "unused" || variant == "without-measure") {
		const bool refused = variant == "without-measure"
			|| (run.appliedMeasures.size() == 1 && run.appliedMeasures.front().effects.size() == 1
				&& run.appliedMeasures.front().effects.front().refusal == "scene.measure.short_turn.passed");
		if (!refused)
			return "the measure was not refused with scene.measure.short_turn.passed";
		return returning->dormant() && formedAt < 0 && !returning->CanEnter && returning->earliestActiveTrajectoryIndex < 0
				&& run.handovers.empty() && reachedC
			? std::string()
			: "unused TS entered or was formed, or TA did not reach C";
	}
	if (formedAt != 100 || returning->dormant() || returning->earliestActiveTrajectoryIndex < formedAt)
		return "TS was formed in step " + std::to_string(formedAt) + ", not at the measure in step 100, or has a position sample from step "
			+ std::to_string(returning->earliestActiveTrajectoryIndex);
	if (run.handovers.size() != 1 || run.handovers.front().state != RollingStockHandover::State::Done
		|| returning->formedFrom != arriving->trainDescription)
		return "TS did not enter through the handover from TA";
	if (reachedC || returning->StationArrivals[returning->numStations - 1] < 0.0)
		return "TA reached C or TS did not reach A";
	if (returning->StationDepartures[0] < std::max(1560.0, run.handovers.front().arrivalSeconds + 120.0))
		return "TS left B before its planned departure or turnaround was ready";
	// TS enters only once TW has left the way out of its zone: TW ends its run at P and leaves the network there.
	if (variant == "way-out") {
		const Train* wayOut = run.trainNamed("TW-1");
		if (wayOut == nullptr)
			return "TW is missing";
		if (wayOut->End_Time <= 0)
			return "TW did not leave the network";
		const double left = wayOut->End_Time;
		if (returning->earliestActiveTrajectoryIndex <= left)
			return "TS entered at step " + std::to_string(returning->earliestActiveTrajectoryIndex)
				+ " while TW was on its way out of the zone, which TW left at P at " + formatReal(left) + " s";
	}
	return {};
}

std::string handoverGap(const SimulationRun& run, int step) {
	for (const RollingStockHandover& handover : run.handovers) {
		const Train& predecessor = run.trains[static_cast<std::size_t>(handover.predecessors.front())];
		const Train& successor = run.trains[static_cast<std::size_t>(handover.successors.front())];
		const int stop = handover.predecessorStops.front();
		if (handover.state == RollingStockHandover::State::Dissolved || predecessor.Stations[static_cast<std::size_t>(stop)].StepStopped == 0
			|| successor.StationDepartures[successor.runStartStop] >= 0)
			continue;
		const bool predecessorStands = !predecessor.OutOfSimulation && predecessor.StoppedForServiceStop
			&& predecessor.serviceStopOf(predecessor.CurrentServiceStop) == stop;
		const bool successorStands = successor.CanEnter && !successor.OutOfSimulation;
		if (predecessorStands == successorStands)
			return "at step " + std::to_string(step) + " " + (predecessorStands ? "both " : "neither ") + predecessor.trainDescription
				+ " and " + successor.trainDescription + " stand at the station (" + predecessor.trainDescription + " at "
				+ formatReal(predecessor.instant_spatial_position[static_cast<std::size_t>(step)]) + " m, arrived at "
				+ formatReal(predecessor.StationArrivals[stop]) + " s)";
		const Train& standing = predecessorStands ? predecessor : successor;
		const Route& route = run.infra.routes[static_cast<std::size_t>(standing.indexOfRoute)];
		const double head = standing.instant_spatial_position[static_cast<std::size_t>(step)];
		for (const Section& section : route.sequence_of_block_sections)
			if (section.end_node.X * 1000 > head - standing.train_length && section.start_node.X * 1000 <= head
				&& isFixedBlockLevel(section.SignallingLevel) && section.code != 0)
				return "at step " + std::to_string(step) + " section " + section.ID + " under " + standing.trainDescription + " is not occupied";
	}
	return {};
}

std::string missedEventMismatches(const SimulationRun& run) {
	std::string mismatches;
	if (!run.passengerHistory.enabled())
		return mismatches;
	for (const Passenger& passenger : run.passengers) {
		const std::vector<PassengerEvent> events = run.passengerHistory.eventsOf(passenger.ListIndex, std::numeric_limits<int>::max());
		std::uint16_t number = 0;
		for (const Journey& journey : passenger.Journeys) {
			int missed = 0;
			bool rode = false;
			for (const PassengerEvent& event : events) {
				if (event.journey != number)
					continue;
				rode = rode || event.kind == PassengerEventKind::Boarded;
				const bool cut = event.reason == PassengerEventReason::TrainCancelled || event.reason == PassengerEventReason::TrainEnded;
				if (rode && event.kind == PassengerEventKind::Missed && !cut)
					++missed;
			}
			if (missed != journey.MissedConnections)
				mismatches += (mismatches.empty() ? "" : " ") + journey.ID + "=" + std::to_string(missed) + "/" + std::to_string(journey.MissedConnections);
			++number;
		}
	}
	return mismatches;
}

// Checks that hold for the fixture whatever the golden file says.
std::vector<std::string> findInvariantViolations(const CaseSpec& spec, const std::vector<TrainTrack>& tracks,
	const std::vector<Separation>& separations, const std::vector<TimetableResultRow>& rows) {
	// The limits are the fixture's rolling stock: top speed 36.111111111111 m/s,
	// starting force 209000 N on 151000 kg, braking limit 0.75 m/s2 plus
	// running resistance. A case with a known-wrong marker is exempt from
	// the checks on stops, separation and the timetable. A case without a
	// signalling area is exempt from the check for overlapping trains: a
	// scene without a signalling level does not separate trains. At level 3
	// and 4 a train also keeps the safety margin behind the train ahead. A
	// train may stop anywhere when a breakdown holds it there. A gradient of the case adds its share of gravity to both limits.
	constexpr double kTopSpeed = 36.111111111111 + 1e-6;
	constexpr double kMaxAcceleration = 209000.0 / 151000.0 + 1e-3;
	constexpr double kMaxDeceleration = 0.95;
	constexpr double kBlockLength = 2000.0;
	constexpr double kStopTolerance = 0.01;	   // Stops at a platform or block boundary are this exact.
	constexpr double kPositionSettling = 0.01; // A train settling at a stop moves back by millimetres.
	constexpr double kStationBegin = 8000.0;   // Station B, midway on the route axis.
	constexpr double kFollowMargin = 200.0;	   // A stop behind another train is within this of its rear.
	std::vector<std::string> failures;
	auto fail = [&failures](const std::string& message) { failures.push_back(message); };
	const bool waived = !spec.knownWrong.empty();
	const double gravity = 9.81 * (spec.convoy ? kConvoyGradient : std::fabs(spec.gradient));
	// With the dynamic margin a train stands further back by the largest errors of the two positions.
	const SafetyMarginRule& rule = simulation.run().settings.safetyMargin;
	const double followMargin = kFollowMargin + (rule.kind == SafetyMarginKind::Dynamic ? 2 * rule.positionErrorM(kBlockLength) : 0.0);
	for (const TrainTrack& track : tracks) {
		if (track.first > track.last)
			continue;
		const auto& x = *track.position;
		const auto& v = *track.speed;
		double reachedStation = -1.0;
		for (int t = track.first; t <= track.last; ++t) {
			const std::string at = track.name + " at t=" + std::to_string(t);
			if (v[t] > kTopSpeed)
				fail(at + ": speed " + formatReal(v[t]) + " above the top speed");
			if (v[t] < -1e-9)
				fail(at + ": negative speed");
			if (t > track.first) {
				if (x[t] < x[t - 1] - kPositionSettling)
					fail(at + ": position goes backwards by " + formatReal(x[t - 1] - x[t]) + " m");
				if (v[t] - v[t - 1] > kMaxAcceleration + gravity)
					fail(at + ": acceleration " + formatReal(v[t] - v[t - 1]) + " m/s2 above the starting effort");
				if (v[t - 1] - v[t] > kMaxDeceleration + gravity)
					fail(at + ": deceleration " + formatReal(v[t - 1] - v[t]) + " m/s2 above the braking limit");
			}
			if (reachedStation < 0.0 && x[t] >= kStationBegin - 1.0)
				reachedStation = t;
		}
		// A train runs to station B from where it starts: at B in a stub case, and at E in the single-track junction cases.
		if (reachedStation >= 0.0 && reachedStation - track.first < (kStationBegin - 1.0 - x[track.first]) / kTopSpeed)
			fail(track.name + ": reaches station B faster than the top speed allows");
		if (waived)
			continue;
		for (const Stop& stop : findStops(track)) {
			// The shorter blocks of the closure lift and the loop line, and station T of the shared turnaround at 9 km, put stops on
			// whole kilometres.
			const double blockLength = spec.closureLift || spec.loopCross || spec.turnaround == "shared" ? 1000.0 : kBlockLength;
			const double offset = std::fmod(stop.position, blockLength);
			const bool onBoundary = offset < kStopTolerance || blockLength - offset < kStopTolerance;
			bool behindTrain = false;
			for (const TrainTrack& other : tracks) {
				if (&other == &track || stop.first < other.first || stop.first > other.last)
					continue;
				// The two trains of a junction case run in the same direction, with the same route positions on B0, where a train can
				// stop behind the other.
				const bool sharedLine = (spec.split || spec.merge) && onSharedLine(spec, stop.position);
				if (other.routeIndex != track.routeIndex && !sharedLine) {
					// On the through line there is no passing loop. A winner can stop 50 m before the opposing head
					// outside the zone; this is a stop behind a real train, not an arbitrary mid-block stop.
					const std::vector<Route>& routes = simulation.run().infra.routes;
					if (spec.runningThrough && routes[other.routeIndex].reversed_direction != routes[track.routeIndex].reversed_direction) {
						const double opposingHead = kFixtureLengthKm * 1000 - (*other.position)[stop.first];
						behindTrain = behindTrain || (opposingHead >= stop.position && opposingHead - stop.position <= followMargin);
					}
					continue;
				}
				const double rear = (*other.position)[stop.first] - other.length;
				behindTrain = behindTrain || (rear >= stop.position - kStopTolerance && rear - stop.position <= followMargin);
			}
			// A breakdown stops a train wherever its braking ends.
			const bool brokenDown = Incident_Holds_Train(simulation.run(), track.name, stop.first);
			// The train that waits for the other at the switch stands the safety margin before it: R2 on the branch, R1 on B0 and F2 on
			// its switch section.
			const double margin = simulation.run().settings.endOfAuthorityMarginM;
			const double hold = spec.opposingJunction ? (kFixtureLengthKm - kBranchKm) * 1000 - margin
				: spec.opposingSwitch				  ? (kFixtureLengthKm - kSwitchKm) * 1000 - margin
				: spec.opposingBranch				  ? kSwitchKm * 1000 - margin
													  : -1.0;
			const bool junctionHold = hold >= 0.0 && std::abs(stop.position - hold) < kStopTolerance;
			// R2 of the single-track junction waits at E until F1, which comes the other way, has passed the switch less than the safety
			// margin ahead, and then for the restriction at the end of the short first block of the branch, 20 m after E.
			const auto standsAt = [&stop](double km) { return std::abs(stop.position - (kFixtureLengthKm - km) * 1000) < kStopTolerance; };
			const bool zoneEntry = spec.singleTrackJunction && (standsAt(kBranchStationKm) || standsAt(kShortBranchBlockKm));
			if (!onBoundary && !behindTrain && !brokenDown && !junctionHold && !zoneEntry)
				fail(track.name + ": stops mid-block at x=" + formatReal(stop.position) + " from t="
					+ std::to_string(stop.first));
		}
	}
	if (!waived && spec.level != kNoSignallingArea)
		for (const Separation& separation : separations)
			if (separation.overlap && separation.gap < 0.0)
				fail(separation.follower + " overlaps " + separation.leader + " by "
					+ formatReal(-separation.gap) + " m at t=" + std::to_string(separation.step));
	// On the moving block levels a train stops the safety margin behind the tail of the train ahead, and never comes closer.
	if (!waived && isMovingBlockLevel(spec.level)) {
		const double margin = simulation.run().settings.endOfAuthorityMarginM;
		for (const Separation& separation : separations)
			if (separation.overlap && separation.gap >= 0.0 && separation.gap < margin)
				fail(separation.follower + " comes within " + formatReal(separation.gap) + " m of the tail of " + separation.leader
					+ " at t=" + std::to_string(separation.step) + ", inside the safety margin of " + formatReal(margin) + " m");
	}
	if (spec.singleTrack && !spec.stub && !spec.runningConflict && !waived && spec.level != kNoSignallingArea) {
		// S1 runs on routeAB and R1 on route1, so the check above does not pair them. The restricted section with its
		// protected sections is 0-B0 to 5-B0: the whole of routeAB (0 to 8000 m) for S1 and 4000 to 16000 m for R1.
		const TrainTrack* forward = nullptr;
		const TrainTrack* reversed = nullptr;
		for (const TrainTrack& track : tracks) {
			if (track.name == "S1-1")
				forward = &track;
			if (track.name == "R1-1")
				reversed = &track;
		}
		if (forward && reversed)
			for (int t = std::max(forward->first, reversed->first); t <= std::min(forward->last, reversed->last); ++t) {
				const double s = (*forward->position)[t];
				const double r = (*reversed->position)[t];
				if (s >= 0.0 && s - forward->length < 6 * kBlockLength
					&& r >= 2 * kBlockLength && r - reversed->length < 8 * kBlockLength) {
					fail("S1 and R1 are inside the single-track section together at t=" + std::to_string(t));
					break;
				}
			}
	}
	if ((spec.stub || spec.stopBeforeZone || spec.closureLift || spec.passedStation || spec.otherPlatform || !spec.virtualCouplingServices.empty()
			|| spec.opposingEntry || spec.opposingJunction || spec.opposingSwitch
			|| spec.opposingBranch || spec.singleTrackJunction
			|| (spec.runningConflict && !spec.runningThrough))
		&& !waived)
		for (const TrainTrack& track : tracks) {
			const TimetableResultRow* last = nullptr;
			for (const TimetableResultRow& row : rows)
				if (row.trainId == track.name)
					last = &row;
			if (!last || !last->simulatedArrivalSeconds.available)
				fail(track.name + " does not reach its last stop");
		}
	if (spec.opposingEntry && !waived) {
		// routeBA runs back over the track of routeAB, so R1 may only enter once S1 has left the network at B.
		const auto trackOf = [&](const std::string& name) {
			return std::find_if(tracks.begin(), tracks.end(), [&](const TrainTrack& track) { return track.name == name; });
		};
		const auto forward = trackOf("S1-1");
		const auto reversed = trackOf("R1-1");
		if (forward != tracks.end() && reversed != tracks.end() && reversed->first <= forward->last)
			fail("R1 enters at t=" + std::to_string(reversed->first) + " while S1 is on its track until t=" + std::to_string(forward->last));
	}
	if (spec.singleTrackJunction && !waived) {
		// The restriction runs from 2 km to 10 km on route0, and to the end of the switch section, 20 m after the switch on B1, on
		// routeMerge, which runs from 16 km.
		const auto trackOf = [&](const std::string& name) {
			return std::find_if(tracks.begin(), tracks.end(), [&](const TrainTrack& track) { return track.name == name; });
		};
		const auto forward = trackOf("F1-1");
		const auto reversed = trackOf("R2-1");
		if (forward != tracks.end() && reversed != tracks.end())
			for (int t = std::max(forward->first, reversed->first); t <= std::min(forward->last, reversed->last); ++t) {
				const double f = (*forward->position)[t];
				const double r = kFixtureLengthKm * 1000 - (*reversed->position)[t];
				if (f > 2000.0 && f - forward->length < 10000.0 && r < kShortBranchBlockKm * 1000 && r + reversed->length > 2000.0) {
					fail("F1 and R2 are inside the single-track section together at t=" + std::to_string(t));
					break;
				}
			}
	}
	if (spec.runningConflict && !waived) {
		// Full through routes have no passing loop. They must stay out of the opposing zone, but cannot both finish.
		for (size_t i = 0; i < tracks.size(); ++i)
			for (size_t j = i + 1; j < tracks.size(); ++j) {
				const TrainTrack& a = tracks[i];
				const TrainTrack& b = tracks[j];
				if (simulation.run().infra.routes[a.routeIndex].reversed_direction == simulation.run().infra.routes[b.routeIndex].reversed_direction)
					continue;
				for (int t = std::max(a.first, b.first); t <= std::min(a.last, b.last); ++t) {
					const double ah = (*a.position)[t], bh = (*b.position)[t];
					if (ah >= 4000.0 && ah - a.length < (spec.runningThrough ? 12000.0 : 8000.0) && bh >= 4000.0 && bh - b.length < (spec.runningThrough ? 12000.0 : 8000.0)) {
						fail(a.name + " and " + b.name + " are inside the single-track section together at t=" + std::to_string(t));
						break;
					}
				}
			}
	}
	if (spec.closureLift && !waived) {
		// The routes of the case share one track, on which no two trains may overlap. A reversed route runs from 16 km.
		auto span = [](const TrainTrack& track, int t) {
			const double head = (*track.position)[t];
			return simulation.run().infra.routes[track.routeIndex].reversed_direction
				? std::make_pair(kFixtureLengthKm * 1000 - head, kFixtureLengthKm * 1000 - head + track.length)
				: std::make_pair(head - track.length, head);
		};
		for (size_t i = 0; i < tracks.size(); ++i)
			for (size_t j = i + 1; j < tracks.size(); ++j)
				for (int t = std::max(tracks[i].first, tracks[j].first); t <= std::min(tracks[i].last, tracks[j].last); ++t) {
					const auto a = span(tracks[i], t), b = span(tracks[j], t);
					if (std::min(a.second, b.second) - std::max(a.first, b.first) > kStopTolerance) {
						fail(tracks[i].name + " and " + tracks[j].name + " overlap at t=" + std::to_string(t));
						break;
					}
				}
	}
	if (spec.stopBeforeZone && !waived) {
		double crossed = -1.0, left = -1.0;
		for (const TimetableResultRow& row : rows) {
			if (row.trainId == "R1-1" && row.stationId == "B" && row.simulatedArrivalSeconds.available)
				crossed = row.simulatedArrivalSeconds.value;
			if (row.trainId == "F1-1" && row.stationId == "B" && row.simulatedDepartureSeconds.available)
				left = row.simulatedDepartureSeconds.value;
		}
		if (crossed < 0.0 || left < 0.0 || crossed >= left)
			fail("R1 does not cross the restriction while F1 stands at B");
	}
	if (spec.name == "breakdown-end-before-zone-level-0") {
		double crossed = -1.0;
		for (const TimetableResultRow& row : rows)
			if (row.trainId == "R1-1" && row.stationId == "B" && row.simulatedArrivalSeconds.available)
				crossed = row.simulatedArrivalSeconds.value;
		if (crossed < 0.0 || crossed >= 1300.0)
			fail("R1 does not cross the restriction while F1 stands at B at the end of its run");
	}
	if (spec.name.find("closure-past-run-end-") == 0) {
		const auto trackOf = [&tracks](const std::string& name) {
			return std::find_if(tracks.begin(), tracks.end(), [&name](const TrainTrack& track) { return track.name == name; });
		};
		const auto ending = trackOf("F1-1");
		const auto continuing = trackOf("F2-1");
		double arrived = -1.0;
		for (const TimetableResultRow& row : rows)
			if (row.trainId == "F1-1" && row.stationId == "B" && row.simulatedArrivalSeconds.available)
				arrived = row.simulatedArrivalSeconds.value;
		if (arrived < 0.0 || arrived >= kClosurePastRunEndSeconds)
			fail("F1 waits for the closure past the end of its run");
		const bool queue = spec.name.find("-queue-") != std::string::npos;
		if (ending != tracks.end() && continuing != tracks.end()) {
			if (queue && continuing->first >= ending->last)
				fail("F2 waits until F1 has left the network at B, as if F1 were queued before the closure");
			if (!queue && continuing->first <= kClosurePastRunEndSeconds)
				fail("F2 enters at t=" + std::to_string(continuing->first) + ", before the closure that it cannot pass has ended");
		}
	}
	if (spec.loopCross && !waived) {
		// East and West cross at L: East reaches P, where its run ends, while West still stands on the loop.
		double eastEnds = -1.0, westLeaves = -1.0;
		for (const TimetableResultRow& row : rows) {
			if (row.trainId == "East-1" && row.stationId == "P" && row.simulatedArrivalSeconds.available)
				eastEnds = row.simulatedArrivalSeconds.value;
			if (row.trainId == "West-1" && row.stationId == "L" && row.simulatedDepartureSeconds.available)
				westLeaves = row.simulatedDepartureSeconds.value;
		}
		if (eastEnds < 0.0 || westLeaves < 0.0 || eastEnds >= westLeaves)
			fail("East does not cross West at L: it reaches P at t=" + formatReal(eastEnds) + ", after West has left L at t="
				+ formatReal(westLeaves) + ", as if it waited for the restriction beyond P");
		// East and West are never in the first restriction, from 5 km to 9 km, together. West runs from 16 km.
		const auto trackOf = [&tracks](const std::string& name) {
			return std::find_if(tracks.begin(), tracks.end(), [&name](const TrainTrack& track) { return track.name == name; });
		};
		const auto east = trackOf("East-1");
		const auto west = trackOf("West-1");
		if (east != tracks.end() && west != tracks.end())
			for (int t = std::max(east->first, west->first); t <= std::min(east->last, west->last); ++t) {
				const double e = (*east->position)[t];
				const double w = kFixtureLengthKm * 1000 - (*west->position)[t];
				if (e > 5000.0 && e - east->length < 9000.0 && w < 9000.0 && w + west->length > 5000.0) {
					fail("East and West are inside the first restriction together at t=" + std::to_string(t));
					break;
				}
			}
	}
	if (spec.stub && !waived) {
		// Each route lies completely inside the stub, so opposing trains are never active together.
		for (size_t i = 0; i < tracks.size(); ++i)
			for (size_t j = i + 1; j < tracks.size(); ++j) {
				const int together = std::max(tracks[i].first, tracks[j].first);
				if (together <= std::min(tracks[i].last, tracks[j].last))
					fail(tracks[i].name + " and " + tracks[j].name + " are inside the stub together at t=" + std::to_string(together));
			}
	}
	for (const TimetableResultRow& row : rows) {
		if (!waived && row.plannedArrivalSeconds.available && row.plannedDepartureSeconds.available
			&& row.simulatedArrivalSeconds.available && row.simulatedDepartureSeconds.available) {
			const double planned = row.plannedDepartureSeconds.value - row.plannedArrivalSeconds.value;
			const double simulated = row.simulatedDepartureSeconds.value - row.simulatedArrivalSeconds.value;
			if (simulated < planned - 1e-9)
				fail(row.trainId + " at " + row.stationId + ": dwell " + formatReal(simulated)
					+ " s is shorter than planned " + formatReal(planned) + " s");
			if (row.simulatedDepartureSeconds.value < row.plannedDepartureSeconds.value - 1e-9)
				fail(row.trainId + " at " + row.stationId + ": leaves before the planned departure");
		}
	}

	return failures;
}

constexpr int kPassengerBaseTime = 7 * 60 * 60;

// Adds the node id on B0 at km, where a switch leaves the line, and splits there the arc of B0 that starts at node from.
void addSwitchNode(SceneModel& scene, const std::string& id, const std::string& from, double km) {
	scene.nodes.push_back({id, "B0", km, 0.0});
	for (SceneArc& arc : scene.arcs)
		if (arc.trackId == "B0" && arc.fromNodeId == from) {
			SceneArc rest = arc;
			rest.id = arc.id + ".switch";
			rest.fromNodeId = id;
			arc.toNodeId = id;
			scene.arcs.push_back(rest);
			break;
		}
}

// Adds the track B1 next to B0, with the nodes B1.node.1, B1.node.2 and so on at positions (km) and an arc at the line speed between
// each two of them.
void addTrackB1(SceneModel& scene, const std::vector<double>& positions) {
	scene.tracks.push_back({"B1"});
	for (std::size_t index = 0; index < positions.size(); ++index) {
		scene.nodes.push_back({"B1.node." + std::to_string(index + 1), "B1", positions[index], 1.0});
		if (index == 0)
			continue;
		SceneArc arc;
		arc.id = "B1.arc." + std::to_string(index);
		arc.trackId = "B1";
		arc.fromNodeId = "B1.node." + std::to_string(index);
		arc.toNodeId = "B1.node." + std::to_string(index + 1);
		arc.curvatureRadiusM = 10000.0;
		arc.speedLimitMs = 36.111111111111;
		scene.arcs.push_back(arc);
	}
}

// Adds the track B1, which leaves B0 at a diverging switch in 4-B0 and runs next to it to station D at 16 km, and the routes
// routeSplit from A to D and routeMerge from D to A over the switch. The connection has the line speed, so that no train brakes
// for the switch. With shortBlock the first block of B1 ends at kShortBranchBlockKm instead of 12 km, one more block follows, and
// station E lies at kBranchStationKm.
void addBranch(SceneModel& scene, bool shortBlock = false) {
	const std::string switchNode = "B0.node.switch";
	addSwitchNode(scene, switchNode, "B0.node.5", kSwitchKm);
	std::vector<double> positions = {kSwitchKm, kBranchKm, 12.0, 14.0, kFixtureLengthKm};
	std::vector<double> blockEnds = {12.0, 14.0, kFixtureLengthKm};
	if (shortBlock) {
		positions.insert(positions.begin() + 2, {kShortBranchBlockKm, kBranchStationKm});
		blockEnds.insert(blockEnds.begin(), kShortBranchBlockKm);
		SceneStation e;
		e.id = e.name = "E";
		e.hasPosition = true;
		e.positionKm = kBranchStationKm;
		e.platforms = {{"E.platform.1", {"B1.node.4"}}};
		scene.stations.push_back(e);
	}
	addTrackB1(scene, positions);
	SceneRoute split;
	split.id = "routeSplit";
	split.blocks = {"0-B0", "1-B0", "2-B0", "3-B0", kSwitchSection};
	// The first block of B1 starts at the switch and lies in the switch section.
	for (std::size_t index = 0; index < blockEnds.size(); ++index) {
		const std::string id = std::to_string(index) + "-B1";
		scene.blocks.push_back({id, "B1", blockEnds[index] - (index == 0 ? kSwitchKm : blockEnds[index - 1])});
		if (index > 0)
			split.blocks.push_back(id);
	}
	scene.connections.push_back({"connection.junction", switchNode, "B1.node.2", true, 36.111111111111});
	SceneStation d;
	d.id = d.name = "D";
	d.hasPosition = true;
	d.positionKm = kFixtureLengthKm;
	d.platforms = {{"D.platform.1", {"B1.node." + std::to_string(positions.size())}}};
	scene.stations.push_back(d);
	SceneRoute merge;
	merge.id = "routeMerge";
	merge.blocks = {split.blocks.rbegin(), split.blocks.rend()};
	scene.routes.push_back(split);
	scene.routes.push_back(merge);
}

// Station P at 4 km, the edge between 1-B0 and 2-B0, with its platform on the node there.
void addStationP(SceneModel& scene) {
	SceneStation station;
	station.id = station.name = "P";
	station.hasPosition = true;
	station.positionKm = 4.0;
	station.platforms = {{"P.platform.1", {"B0.node.3"}}};
	scene.stations.push_back(station);
}

// The node of the track of useKilometreBlocks at km.
std::string kilometreNode(int km) {
	return "B0.km." + std::to_string(km);
}

// Replaces the track of the fixture by the same track in blocks of the given lengths (km), block k-B0 between kilometreNode(k) and
// kilometreNode(k + 1), and puts the platform of each station on the node at its position. The routes and services of the
// fixture do not fit these blocks, so it drops them and keeps only the baseline scenario, which names none of them.
void useBlocks(SceneModel& scene, const std::vector<double>& lengthsKm) {
	const SceneArc arc = scene.arcs.front();
	scene.nodes.clear();
	scene.arcs.clear();
	scene.blocks.clear();
	scene.routes.clear();
	scene.services.clear();
	scene.scenarios.erase(std::remove_if(scene.scenarios.begin(), scene.scenarios.end(), [](const SceneScenario& scenario) {
		return scenario.id != "baseline";
	}),
		scene.scenarios.end());
	scene.nodes.push_back({kilometreNode(0), "B0", 0.0, 0.0});
	for (int k = 1; k <= static_cast<int>(lengthsKm.size()); ++k) {
		const double length = lengthsKm[static_cast<std::size_t>(k - 1)];
		scene.nodes.push_back({kilometreNode(k), "B0", std::round((scene.nodes.back().xKm + length) * 1000) / 1000, 0.0});
		SceneArc piece = arc;
		piece.id = "B0.arc." + std::to_string(k);
		piece.fromNodeId = kilometreNode(k - 1);
		piece.toNodeId = kilometreNode(k);
		scene.arcs.push_back(piece);
		scene.blocks.push_back({std::to_string(k - 1) + "-B0", "B0", length});
	}
	for (SceneStation& station : scene.stations)
		for (const SceneNode& node : scene.nodes)
			if (node.xKm == station.positionKm)
				station.platforms.front().nodeIds = {node.id};
}

// The track of useBlocks in blocks of 1 km: block k-B0 runs from k km to k + 1 km.
void useKilometreBlocks(SceneModel& scene) {
	useBlocks(scene, std::vector<double>(static_cast<std::size_t>(kFixtureLengthKm), 1.0));
}

// Adds station id at km on the track of useKilometreBlocks, with its platform id.platform.1 on the node there.
void addKilometreStation(SceneModel& scene, const std::string& id, int km) {
	SceneStation station;
	station.id = station.name = id;
	station.hasPosition = true;
	station.positionKm = km;
	ScenePlatform platform;
	platform.id = id + ".platform.1";
	platform.nodeIds = {kilometreNode(km)};
	station.platforms = {platform};
	scene.stations.push_back(station);
}

// Adds the route id over the blocks of useKilometreBlocks from the node at from (km) to the node at to, in either direction.
void addKilometreRoute(SceneModel& scene, const std::string& id, int from, int to) {
	SceneRoute made;
	made.id = id;
	for (int b = from; b != to; b += from < to ? 1 : -1)
		made.blocks.push_back(std::to_string(from < to ? b : b - 1) + "-B0");
	scene.routes.push_back(made);
}

// Adds the service id with the composition SLT_Sprinter on route. Without an entry time (entry below 0) the train starts at its
// first stop. A stop is {station, planned arrival, planned departure} at the platform station.platform.1; a negative time is not
// given.
void addPlainService(SceneModel& scene, const std::string& id, const std::string& route, double entry,
	const std::vector<std::tuple<std::string, double, double>>& stops) {
	SceneService made;
	made.id = made.operatingCode = id;
	made.composition = "SLT_Sprinter";
	made.route = route;
	made.hasEntryTime = entry >= 0.0;
	made.entryTimeSeconds = std::max(entry, 0.0);
	for (const auto& [station, arrival, departure] : stops) {
		SceneStop stop;
		stop.stationId = station;
		stop.platformId = station + ".platform.1";
		stop.hasPlannedArrival = arrival >= 0.0;
		stop.plannedArrivalSeconds = std::max(arrival, 0.0);
		stop.hasPlannedDeparture = departure >= 0.0;
		stop.plannedDepartureSeconds = std::max(departure, 0.0);
		made.stops.push_back(stop);
	}
	scene.services.push_back(made);
}

// The line and the trains of the convoy case (CaseSpec::convoy): the track of useBlocks in blocks of 500 to 1500 m, level up to 6.5
// km and with gradients of up to kConvoyGradient after it, with a speed limit of 26.8 m/s. V1 to V4 leave A 50 s apart for C. They
// are of three types, with the data of Quaglietta et al. (2022), Table 1, https://doi.org/10.1016/j.jrtpm.2022.100313, and
// Spartalis (2021), MSc thesis, TU Delft, Appendix C: a suburban train, a regional train, an intercity train and a regional train.
// Until 343 s V1 runs at no more than 65 km/h.
void addConvoy(SceneModel& scene) {
	useBlocks(scene, {0.6, 0.9, 1.2, 0.5, 0.8, 1.5, 1.0, 0.7, 0.8, 1.3, 0.5, 1.1, 0.9, 1.4, 0.6, 1.0, 1.2});
	constexpr std::array<double, 10> kGradients = {0.005, -0.010, kConvoyGradient, -kConvoyGradient, 0.010, -0.005, kConvoyGradient, -kConvoyGradient, 0.012, -0.008};
	for (std::size_t index = 0; index < kGradients.size(); ++index)
		scene.arcs[scene.arcs.size() - kGradients.size() + index].gradientPercent = kGradients[index];
	for (SceneArc& arc : scene.arcs)
		arc.speedLimitMs = 26.8;
	const auto addUnit = [&scene](const std::string& id, const SceneTrainPhysical& physical, const std::vector<std::array<double, 5>>& curve) {
		SceneTrainUnit unit = scene.trainUnits.front();
		unit.id = id;
		unit.physical = physical;
		unit.tractionCurve = curve;
		scene.trainUnits.push_back(unit);
		scene.compositions.push_back({id, {id}});
	};
	addUnit("suburban", {33988, 33988, 3, 33.61111, 0.6, 1.45, 0.004, 0.75, 161.84},
		{{0, 4.828056, 94302, 0, 0}, {4.828056, 5.185556, 310572, -44794, 0}, {5.185556, 11.31, 78288, 0, 0},
			{11.31, 24.58722, 243834, -17894, 351.22}, {24.58722, 33.61111, 75856, -3472.9, 42.479}});
	addUnit("regional", {42500, 42500, 3, 44.72222, 0.7, 1.45, 0.004, 0.75, 163.2},
		{{0, 4.1575, 199991, 0, 0}, {4.1575, 8.315, 362656, -47502, 2153.8}, {8.315, 22.21778, 187680, -11304, 222.94},
			{22.21778, 44.72222, 93739, -2779, 26.762}});
	addUnit("intercity", {46400, 46400, 3, 55.83333, 0.8, 1.45, 0.004, 0.75, 93.34},
		{{0, 8.627778, 160002, 0, 0}, {8.627778, 24.98944, 266279, -14943, 278.07}, {24.98944, 55.83333, 121945, -2923, 22.651}});
	addKilometreRoute(scene, "route0", 0, static_cast<int>(scene.blocks.size()));
	double entry = 60.0;
	for (const auto& [id, unit] : {std::pair{"V1", "suburban"}, std::pair{"V2", "regional"}, std::pair{"V3", "intercity"}, std::pair{"V4", "regional"}}) {
		addPlainService(scene, id, "route0", entry, {{"A", -1.0, entry}, {"C", 1200.0, -1.0}});
		scene.services.back().composition = unit;
		entry += 50.0;
	}
	SceneIncident slow{"slow-v1", IncidentType::TrainBreakdown, "V1", 0.0, 343.0};
	slow.hasReducedSpeed = true;
	slow.reducedSpeedKmh = 65.0;
	scene.scenarios[0].incidents.push_back(slow);
}

// The line of the loop-cross case (CaseSpec::loopCross): the track of useKilometreBlocks with a passing loop at station L (4 km),
// the track B1 from 2.5 km to 5.5 km in the blocks 0-B1 to 3-B1, which leaves B0 at a switch in 2-B0 and joins it again at a switch
// in 5-B0. L has L.platform.1 on B0 and L.platform.2 on the loop. Three restrictions, 5-B0 to 8-B0 with the switch section of the
// loop over 5-B0, 11-B0, and 13-B0 to 15-B0, leave the stretches 9-B0 to 10-B0 with station P (10 km) and 12-B0 with station S
// (13 km) between them. routeEast runs from A on B0 to C, and routeWest from C over the loop to A.
// - East runs on routeEast from A over L, where it crosses West, to C, but a measure ends its run at P.
// - West starts at P on routeWest, which starts at C: its route starts before its run. It crosses the first restriction to the loop,
//   stands at L until 900 s and runs to A.
// - Wait runs on routeWait from 12 km to S, where it stands in front of the third restriction until 1500 s, and then to C.
void addLoopLine(SceneModel& scene) {
	useKilometreBlocks(scene);
	addSwitchNode(scene, "B0.loop.west", kilometreNode(2), 2.5);
	addSwitchNode(scene, "B0.loop.east", kilometreNode(5), 5.5);
	addTrackB1(scene, {2.5, 2.55, 3.0, 4.0, 5.0, 5.45, 5.5});
	scene.blocks.push_back({"0-B1", "B1", 0.5});
	scene.blocks.push_back({"1-B1", "B1", 1.0});
	scene.blocks.push_back({"2-B1", "B1", 1.0});
	scene.blocks.push_back({"3-B1", "B1", 0.5});
	scene.connections.push_back({"connection.loop.west", "B0.loop.west", "B1.node.2", true, 36.111111111111});
	scene.connections.push_back({"connection.loop.east", "B1.node.6", "B0.loop.east", true, 36.111111111111});
	SceneStation loop;
	loop.id = loop.name = "L";
	loop.hasPosition = true;
	loop.positionKm = 4.0;
	loop.platforms = {{"L.platform.1", {kilometreNode(4)}}, {"L.platform.2", {"B1.node.4"}}};
	scene.stations.push_back(loop);
	addKilometreStation(scene, "P", 10);
	addKilometreStation(scene, "S", 13);
	addKilometreRoute(scene, "routeEast", 0, 16);
	addKilometreRoute(scene, "routeWest", 16, 6);
	SceneRoute& west = scene.routes.back();
	for (const char* const block : {"@3-B1@-5.450000/@5-B0@-5.500000", "2-B1", "1-B1", "@2-B0@-2.500000/@0-B1@-2.550000", "1-B0", "0-B0"})
		west.blocks.emplace_back(block);
	addKilometreRoute(scene, "routeWait", 12, 16);
	addPlainService(scene, "East", "routeEast", 60.0, {{"A", -1.0, 120.0}, {"L", 300.0, 360.0}, {"P", 700.0, 730.0}, {"C", 1000.0, -1.0}});
	addPlainService(scene, "West", "routeWest", -1.0, {{"P", -1.0, 200.0}, {"L", 500.0, 900.0}, {"A", 1200.0, -1.0}});
	scene.services.back().stops[1].platformId = "L.platform.2";
	addPlainService(scene, "Wait", "routeWait", 100.0, {{"S", 200.0, 1500.0}, {"C", 1700.0, -1.0}});
	scene.scenarios[0].measures.push_back({"end-east", MeasureType::CancelService, "East", false, 1, 30.0, "P"});
	scene.singleTrackRestrictions = {{"5-B0", "8-B0", "5-B0", "8-B0"}, {"11-B0", "11-B0", "11-B0", "11-B0"}, {"13-B0", "15-B0", "13-B0", "15-B0"}};
	scene.settings.durationSeconds = 1800.0;
}

// The scene of the vc-hold-connection, vc-dwell-control and vc-hold-follower cases, after the stops of the case are set. F1 runs at
// 72 km/h and F2 couples to it before B, as in vc-service-dwell-level-4. The train that the measure holds, F1 ("leader",
// "dwell-control") or F2 ("follower"), calls at B without a dwell and arrives there after its planned departure of 440 s, so that the
// measure is taken in the step in which it comes to a stand; the other one does not call at B. Only F1 and F2 may couple.
// - "leader" and "follower": the held train waits at B for Q1 up to 300 s (transfer connection q1-F1 or q1-F2). The branch of
//   addBranch carries station E at 14 km and a second platform of B at 12 km, B.platform.2. Q1 runs on routeBranchIn from D over
//   E, where t1 (E to C) boards it, to B.platform.2, where its route ends, and a breakdown holds it at E until 460 s. t1 changes at
//   B to the held train; neither platform has a number, so the change needs no walk.
// - "dwell-control": dwell control is on. H1 runs ahead of the pair at line speed and calls at B, where a breakdown holds it until
//   400 s, so that it leaves B shortly before F1 arrives there.
void addCoupledHold(SceneModel& scene, const std::string& variant) {
	const std::string held = variant == "follower" ? "F2" : "F1";
	scene.settings.virtualCouplingServices = {"F1", "F2"};
	for (SceneService& service : scene.services) {
		if (service.id != "F1" && service.id != "F2")
			continue;
		const auto b = std::find_if(service.stops.begin(), service.stops.end(), [](const SceneStop& stop) { return stop.stationId == "B"; });
		if (b == service.stops.end())
			continue;
		if (service.id != held) {
			service.stops.erase(b);
			continue;
		}
		b->plannedArrivalSeconds = b->plannedDepartureSeconds = 440.0;
		b->dwellSeconds = 0.0;
	}
	const auto addService = [&scene](const std::string& id, const std::string& route, double entry, const std::vector<SceneStop>& stops) {
		SceneService service;
		service.id = service.operatingCode = id;
		service.composition = "SLT_Sprinter";
		service.route = route;
		service.hasEntryTime = true;
		service.entryTimeSeconds = entry;
		service.stops = stops;
		scene.services.push_back(service);
	};
	SceneScenario& scenario = scene.scenarios[0];
	if (variant == "dwell-control") {
		scene.settings.dwellControl = true;
		addService("H1", "route0", 0.0,
			{{"A", "A.platform.1", false, true, 0.0, 10.0, 0.0}, {"B", "B.platform.1", true, true, 260.0, 280.0, 20.0},
				{"C", "C.platform.1", true, false, 700.0, 0.0, 0.0}});
		scenario.incidents.push_back({"hold-h1", IncidentType::TrainBreakdown, "H1", 290.0, 400.0});
		return;
	}
	addBranch(scene);
	SceneStation e;
	e.id = e.name = "E";
	e.hasPosition = true;
	e.positionKm = 14.0;
	e.platforms = {{"E.platform.1", {"B1.node.4"}}};
	scene.stations.push_back(e);
	for (SceneStation& station : scene.stations)
		if (station.id == "B")
			station.platforms.push_back({"B.platform.2", {"B1.node.3"}});
	SceneRoute in;
	in.id = "routeBranchIn";
	in.blocks = {"2-B1", "1-B1"};
	scene.routes.push_back(in);
	scene.transferConnections = {{"q1-" + held, "Q1", held, "B"}};
	scene.settings.connectionHoldMaxSeconds = 300;
	addService("Q1", in.id, 190.0,
		{{"D", "D.platform.1", false, true, 0.0, 200.0, 0.0}, {"E", "E.platform.1", true, true, 280.0, 300.0, 20.0},
			{"B", "B.platform.2", true, false, 380.0, 0.0, 20.0}});
	scenario.incidents.push_back({"hold-q1", IncidentType::TrainBreakdown, "Q1", 290.0, 460.0});
	ScenePassengerJourney journey;
	journey.id = "t1.1";
	journey.activity = "test";
	journey.originStationId = "E";
	journey.destinationStationId = "C";
	journey.plannedDepartureStartSeconds = journey.plannedDepartureEndSeconds = kPassengerBaseTime + 250;
	journey.plannedArrivalStartSeconds = journey.plannedArrivalEndSeconds = kPassengerBaseTime + 1100;
	journey.legs = {{"t1.1.leg.1", "E", "B", "Q1", 1}, {"t1.1.leg.2", "B", "C", held, 1}};
	scene.passengers.push_back({"t1", {journey}});
}

// TA runs from A to B on routeAB, which ends at B, and TB from B to A on routeBA, which runs from 10 km over B to A, so that TB
// can stand at B before it leaves. TA arrives at B at about 331 s, 9 s before its plan; TB is planned to leave at 800 s. The
// connection turn-b lets the train of TA continue as TB after the default turnaround of 420 s, so it is ready at about 751 s.
// "late" lets TA run at no more than 60 km/h, so that it arrives late. "occurrences" runs TA and TB twice, 1100 s apart in a run of 2400 s, and
// connects only the second occurrence of TA, which leaves A after TB-1 has arrived there. "shared" moves the turn to station T at
// 9 km, in the middle of 4-B0: TA runs on route0 and ends its run at T, and TB starts there, so both stand on 4-B0. "switch" adds
// the timetable variant tb-off, which replaces TB and has no services of its own, and the switch switch-tb to it from 600 s to
// 1000 s, which suspends TB, due to leave B at 800 s, after TA has arrived there.
void addTurnaround(SceneModel& scene, const std::string& variant) {
	SceneRoute back;
	back.id = "routeBA";
	back.blocks = {"4-B0", "3-B0", "2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(back);
	const auto stop = [](const std::string& station, double arrival, double departure, double dwell) {
		SceneStop call;
		call.stationId = station;
		call.platformId = station + ".platform.1";
		call.hasPlannedArrival = arrival >= 0.0;
		call.plannedArrivalSeconds = std::max(arrival, 0.0);
		call.hasPlannedDeparture = departure >= 0.0;
		call.plannedDepartureSeconds = std::max(departure, 0.0);
		call.dwellSeconds = dwell;
		return call;
	};
	SceneService arriving;
	arriving.id = arriving.operatingCode = "TA";
	arriving.composition = "SLT_Sprinter";
	arriving.route = "routeAB";
	arriving.hasEntryTime = true;
	arriving.entryTimeSeconds = 60.0;
	arriving.stops = {stop("A", -1.0, 120.0, 0.0), stop("B", 340.0, -1.0, 30.0)};
	SceneService leaving;
	leaving.id = leaving.operatingCode = "TB";
	leaving.composition = "SLT_Sprinter";
	leaving.route = back.id;
	leaving.stops = {stop("B", -1.0, 800.0, 30.0), stop("A", 1100.0, -1.0, 0.0)};
	SceneRollingStockConnection connection{"turn-b", "TA", "TB", "B"};
	if (variant == "occurrences") {
		scene.settings.durationSeconds = 2400.0;
		for (SceneService* service : {&arriving, &leaving}) {
			service->hasRepeat = true;
			service->headwaySeconds = 1100.0;
			service->hasRepeatCount = true;
			service->repeatCount = 2;
		}
		connection.occurrences = {2};
	}
	if (variant == "late") {
		arriving.hasMaximumSpeed = true;
		arriving.maximumSpeedKmh = 60.0;
	}
	if (variant == "switch") {
		scene.timetables.push_back({"tb-off", "Without TB", {"TB"}});
		scene.scenarios[0].timetableSwitches.push_back({"switch-tb", "tb-off", 600.0, 1000.0});
	}
	if (variant == "shared") {
		constexpr double kTurnKm = 9.0;
		const std::string turnNode = "B0.node.turn";
		scene.nodes.push_back({turnNode, "B0", kTurnKm, 0.0});
		for (SceneArc& arc : scene.arcs)
			if (arc.fromNodeId == "B0.node.5" && arc.toNodeId == "B0.node.6") {
				SceneArc rest = arc;
				rest.id = arc.id + ".turn";
				rest.fromNodeId = turnNode;
				arc.toNodeId = turnNode;
				scene.arcs.push_back(rest);
				break;
			}
		SceneStation turn;
		turn.id = turn.name = "T";
		turn.hasPosition = true;
		turn.positionKm = kTurnKm;
		turn.platforms = {{"T.platform.1", {turnNode}}};
		scene.stations.push_back(turn);
		arriving.route = "route0";
		arriving.stops.back() = stop("T", 370.0, -1.0, 30.0);
		leaving.stops.front() = stop("T", -1.0, 800.0, 30.0);
		connection.stationId = "T";
	}
	scene.services.push_back(arriving);
	scene.services.push_back(leaving);
	scene.rollingStockConnections.push_back(connection);
}

// Adds TA, a copy of F1, and TB, a copy of R1, which run A, B, C and C, B, A, and the measure short-turn-b by which TA turns at B
// to continue as TB with a turnaround of 120 s. B is a stop in the middle of both. The variant "entered" lets TB enter before the
// measure takes effect, and "breakdown" ends the run of TA at P, a new stop before B, by a breakdown after the measure.
void addShortTurn(SceneModel& scene, const std::string& variant) {
	scene.settings.durationSeconds = 2400.0;
	SceneService arriving = *std::find_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "F1"; });
	SceneService returning = *std::find_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "R1"; });
	arriving.id = arriving.operatingCode = "TA";
	returning.id = returning.operatingCode = "TB";
	const auto shift = [](SceneService& service, double offset) {
		service.entryTimeSeconds += offset;
		for (SceneStop& stop : service.stops) {
			stop.plannedArrivalSeconds += offset;
			stop.plannedDepartureSeconds += offset;
		}
	};
	if (variant == "entered")
		shift(arriving, 1200.0);
	else
		shift(returning, 900.0);
	if (variant == "breakdown") {
		addStationP(scene);
		SceneStop stop;
		stop.stationId = "P";
		stop.platformId = "P.platform.1";
		stop.hasPlannedArrival = true;
		stop.plannedArrivalSeconds = 300.0;
		stop.dwellSeconds = 30.0;
		arriving.stops.insert(arriving.stops.begin() + 1, stop);
		SceneIncident incident{"break-before-turn", IncidentType::TrainBreakdown, "TA", 150.0, 400.0};
		incident.hasEndSeconds = true;
		incident.endAtStation = "P";
		scene.scenarios[0].incidents.push_back(incident);
	}
	scene.services.push_back(arriving);
	scene.services.push_back(returning);
	SceneMeasure measure;
	measure.id = "short-turn-b";
	measure.type = MeasureType::ShortTurn;
	measure.serviceId = "TA";
	measure.hasOccurrence = true;
	measure.occurrence = 1;
	measure.timeSeconds = variant == "entered" ? 1300.0 : 100.0;
	measure.fromStationId = "B";
	measure.returnServiceId = "TB";
	measure.hasTurnaroundSeconds = true;
	measure.turnaroundSeconds = 120;
	scene.scenarios[0].measures.push_back(measure);
}

/// Adds the services and the measure of addShortTurn, with the return TB replaced by the standby service TS: TB from B on, on its own
/// route from 4-B0 to A, so that its first stop is B, with a planned departure at 1560 s. variant is that of CaseSpec::standbyShortTurn.
void addStandbyShortTurn(SceneModel& scene, const std::string& variant) {
	addShortTurn(scene, "plain");
	SceneRoute back;
	back.id = "routeStandbyBA";
	back.blocks = {"4-B0", "3-B0", "2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(back);
	SceneService& returning = scene.services.back();
	returning.id = returning.operatingCode = "TS";
	returning.route = "routeStandbyBA";
	returning.standby = true;
	returning.stops.erase(returning.stops.begin());
	returning.stops.front().hasPlannedArrival = false;
	SceneMeasure& measure = scene.scenarios[0].measures.back();
	measure.returnServiceId = returning.id;
	// The last second before the end of the run, the latest that the validator allows, after TA has reached C.
	if (variant == "unused")
		measure.timeSeconds = scene.settings.durationSeconds - 1.0;
	else if (variant == "without-measure")
		scene.scenarios[0].measures.clear();
	// TW, a copy of TA, leaves A at 390 s and ends its run at P, where the measure end-tw ends it, so that it stands on the way out of
	// the zone of TS when TA has arrived at B. A train that ran on into the zone would stop behind TA, which stands in it at B.
	if (variant == "way-out") {
		addStationP(scene);
		SceneService wayOut = *std::find_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "TA"; });
		wayOut.id = wayOut.operatingCode = "TW";
		wayOut.entryTimeSeconds = 330.0;
		wayOut.stops.resize(1);
		wayOut.stops.front().plannedDepartureSeconds = 390.0;
		SceneStop end;
		end.stationId = "P";
		end.platformId = "P.platform.1";
		end.hasPlannedArrival = true;
		end.plannedArrivalSeconds = 520.0;
		end.dwellSeconds = 30.0;
		wayOut.stops.push_back(end);
		scene.services.push_back(wayOut);
		scene.scenarios[0].measures.push_back({"end-tw", MeasureType::CancelService, "TW", false, 1, 100.0, "P"});
	}
}

/// Adds the timetable variant "closure", which replaces every regular service, the track closure close-mid of 4-B0 and 5-B0 from
/// 400 s to 1000 s and the switch switch-closure to the variant over the same window. The added services are copies of F1: F3, 400 s
/// later, and F4, 330 s later, which enters at 390 s, before the switch, and leaves A at 450 s, in its window; and the variant
/// services V0, V1 and V2, which end at B and leave A at 120 s, before the window, at 600 s, in it, and at 1120 s, after it.
void addTimetableSwitch(SceneModel& scene) {
	const SceneService f1 = *std::find_if(scene.services.begin(), scene.services.end(), [](const SceneService& service) { return service.id == "F1"; });
	const auto copy = [&f1](const std::string& id, double offset, bool variant) {
		SceneService service = f1;
		service.id = service.operatingCode = id;
		service.entryTimeSeconds += offset;
		for (SceneStop& stop : service.stops) {
			stop.plannedArrivalSeconds += offset;
			stop.plannedDepartureSeconds += offset;
		}
		if (variant) {
			service.timetable = "closure";
			service.stops.pop_back();
			service.stops.back().hasPlannedDeparture = false;
			service.stops.back().plannedDepartureSeconds = 0.0;
		}
		return service;
	};
	scene.services.push_back(copy("F3", 400.0, false));
	scene.services.push_back(copy("F4", 330.0, false));
	scene.services.push_back(copy("V0", 0.0, true));
	scene.services.push_back(copy("V1", 480.0, true));
	scene.services.push_back(copy("V2", 1000.0, true));
	scene.timetables.push_back({"closure", "Closure", {}});
	SceneIncident closure;
	closure.id = "close-mid";
	closure.type = IncidentType::TrackClosure;
	closure.sections = {"4-B0", "5-B0"};
	closure.startSeconds = 400.0;
	closure.endSeconds = 1000.0;
	closure.hasEndSeconds = true;
	scene.scenarios[0].incidents.push_back(closure);
	scene.scenarios[0].timetableSwitches.push_back({"switch-closure", "closure", 400.0, 1000.0});
}

/// The transition rules of a timetable switch, on the line, with variant that of CaseSpec::timetableTransition:
/// - "end" (after addTimetableSwitch): F5, a copy of F1 200 s later that also calls at P (addStationP), leaves A at 320 s, before the
///   switch switch-closure, and its transition rule ends its run at P instead of at B.
/// - "handover": the timetable variant "short", which replaces F1 and TB, and the switch switch-short to it from 400 s to 1300 s. TB is
///   a regular service from B, where it is planned to leave at 1800 s, to A on routeBA, which runs from 10 km over B to A. Of the
///   variant, VB runs from B, where it is planned to leave at 700 s, to A on routeBA, and VA from A, which it leaves at 1100 s, to B on
///   routeAB. The transition rule of F1, which stands at B from about 331 s, ends its run there at 400 s and lets it continue as VB,
///   which may leave after the default turnaround of 420 s, at about 751 s. The rolling stock connection back-b lets the train of VA
///   continue as TB at B. The run lasts 2400 s.
/// - "handover-off": "handover" without the switch, so that VA and VB do not run and back-b is dropped.
/// - "handover-plain": TB alone, the run that "handover-off" is compared with.
void addTimetableTransition(SceneModel& scene, const std::string& variant) {
	const auto stop = [](const std::string& station, double arrival, double departure, double dwell) {
		SceneStop call;
		call.stationId = station;
		call.platformId = station + ".platform.1";
		call.hasPlannedArrival = arrival >= 0.0;
		call.plannedArrivalSeconds = std::max(arrival, 0.0);
		call.hasPlannedDeparture = departure >= 0.0;
		call.plannedDepartureSeconds = std::max(departure, 0.0);
		call.dwellSeconds = dwell;
		return call;
	};
	const auto service = [&scene](const std::string& id, const std::string& route, const std::string& timetable, std::vector<SceneStop> stops) {
		SceneService added;
		added.id = added.operatingCode = id;
		added.composition = "SLT_Sprinter";
		added.route = route;
		added.timetable = timetable;
		added.stops = std::move(stops);
		scene.services.push_back(std::move(added));
		return &scene.services.back();
	};
	if (variant == "end") {
		addStationP(scene);
		SceneService* f5 = service("F5", "route0", "", {stop("A", -1.0, 320.0, 0.0), stop("P", 480.0, 510.0, 30.0), stop("B", 800.0, 860.0, 60.0), stop("C", 1300.0, -1.0, 0.0)});
		f5->hasEntryTime = true;
		f5->entryTimeSeconds = 260.0;
		SceneTimetableSwitch& timetableSwitch = scene.scenarios[0].timetableSwitches.back();
		timetableSwitch.transitions.push_back({"F5", 1, "P", "", 1});
		return;
	}
	scene.settings.durationSeconds = 2400.0;
	SceneRoute back;
	back.id = "routeBA";
	back.blocks = {"4-B0", "3-B0", "2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(back);
	service("TB", back.id, "", {stop("B", -1.0, 1800.0, 30.0), stop("A", 2100.0, -1.0, 0.0)});
	if (variant == "handover-plain")
		return;
	scene.timetables.push_back({"short", "Short", {"F1", "TB"}});
	service("VB", back.id, "short", {stop("B", -1.0, 700.0, 30.0), stop("A", 1000.0, -1.0, 0.0)});
	SceneService* va = service("VA", "routeAB", "short", {stop("A", -1.0, 1100.0, 0.0), stop("B", 1380.0, -1.0, 30.0)});
	va->hasEntryTime = true;
	va->entryTimeSeconds = 1040.0;
	scene.rollingStockConnections.push_back({"back-b", "VA", "TB", "B"});
	if (variant == "handover") {
		SceneTimetableSwitch timetableSwitch{"switch-short", "short", 400.0, 1300.0};
		timetableSwitch.transitions.push_back({"F1", 1, "B", "VB", 1});
		scene.scenarios[0].timetableSwitches.push_back(timetableSwitch);
	}
}

void addPassengerSet(SceneModel& scene, const std::string& set) {
	addStationP(scene);
	// The delays of the trains in these sets are chosen for this threshold.
	scene.settings.passengerLateThresholdSeconds = 300;
	// The hold sets run the trains and the passenger of live-missed with transfer connection q1-q3.
	const bool holdSet = set == "hold-connection" || set == "hold-late-feeder" || set == "hold-feeder-only" || set == "hold-late-threshold"
		|| set == "hold-late-train" || set == "hold-weighted";
	const bool liveMissed = set == "live-missed" || holdSet;
	const bool transfer = set == "transfer" || set == "live-transfer" || set == "live-full" || set == "fixed-missed" || liveMissed
		|| set == "signal-failure-change";
	// Q1 ends at B, so that a passenger from P reaches C only by changing to Q2 or Q3.
	const bool shortQ1 = set == "live-transfer" || liveMissed || set == "signal-failure-change" || set == "noroute-opens";
	// B.platform.1 has no platform number, so a change from or to it needs no walk. Platform_4 is at 6 km, before B.platform.1 on the
	// same track, which adds a second timetable point at B. live-missed also moves Q1 to Platform_1 at 10 km, so that the change to
	// Platform_4 is a walk of 120 s that the plan and the run both use.
	const bool numberedPlatforms = liveMissed;
	const std::string platformB1 = numberedPlatforms ? "Platform_1" : "B.platform.1";
	const std::string platformB2 = "Platform_4";
	if (transfer) {
		for (SceneStation& b : scene.stations)
			if (b.id == "B") {
				if (numberedPlatforms)
					b.platforms.push_back({platformB1, {"B0.node.6"}});
				b.platforms.push_back({platformB2, {"B0.node.4"}});
			}
	}
	const auto service = [shortQ1](const std::string& id, double entry, double departureB, double arrivalC,
							 bool stopP, const std::string& platformB, double arrivalB, bool omitArrivalB) {
		SceneService train;
		train.id = train.operatingCode = id;
		train.composition = "SLT_Sprinter";
		train.route = "route0";
		train.hasEntryTime = true;
		train.entryTimeSeconds = entry;
		train.stops.push_back({"A", "A.platform.1", false, true, 0, entry + 60, 0});
		if (stopP)
			train.stops.push_back({"P", "P.platform.1", true, true, 400, 460, 60});
		const bool endsAtB = shortQ1 && id == "Q1";
		train.stops.push_back({"B", platformB, !omitArrivalB, !endsAtB, arrivalB, endsAtB ? 0 : departureB, 60});
		if (!endsAtB)
			train.stops.push_back({"C", "C.platform.1", true, false, arrivalC, 0, 60});
		return train;
	};
	// live-transfer-penalty has Q1 stand at B until 1100 and reach C at 1550, after Q2.
	if (set == "live-transfer-penalty")
		scene.services.push_back(service("Q1", 60, 1100, 1550, true, platformB1, 760, false));
	else
		scene.services.push_back(service("Q1", 60, 820, 1250, true, platformB1, 760, transfer && !shortQ1));
	// live-onboard adds station M at 12 km, where Q1 calls and Q2 does not.
	if (set == "live-onboard") {
		SceneStation m;
		m.id = m.name = "M";
		m.hasPosition = true;
		m.positionKm = 12.0;
		m.platforms = {{"M.platform.1", {"B0.node.7"}}};
		scene.stations.push_back(m);
		std::vector<SceneStop>& stops = scene.services.back().stops;
		stops.insert(stops.end() - 1, {"M", "M.platform.1", true, true, 1020, 1050, 30});
	}
	// live-slowed, live-breakdown, live-onboard, the breakdown sets and the cancel sets have Q2 on the platform of Q1 at B, without
	// Platform_4, so that Q1 keeps its planned arrival at B.
	if (transfer || set == "live-slowed" || set == "live-breakdown" || set == "live-onboard" || set == "breakdown-wait"
		|| set == "breakdown-terminate" || set == "cancel-from-b" || set == "cancel-complete" || set == "switch-suspended"
		|| set.rfind("switch-announce", 0) == 0 || set == "breakdown-end-at-b"
		|| set == "noroute-opens" || set == "live-transfer-penalty" || set == "live-crowded")
		scene.services.push_back(service("Q2", 20, 1000, 1400, false, platformB1, 760, true));
	// The switch-announce sets add QV, the train of the timetable variant q1-early in place of Q1, 20 s earlier than Q1 throughout.
	if (set.rfind("switch-announce", 0) == 0) {
		scene.services.push_back(service("QV", 40, 800, 1230, true, platformB1, 740, false));
		scene.services.back().timetable = "q1-early";
	}
	// live-late has Q4 on the platform of Q1 at B, where it arrives while Q1 is less than the late threshold late, so that the
	// passengers who wait there for Q1 do not take it as a standing train that goes direct.
	if (set == "live-late")
		scene.services.push_back(service("Q4", 400, 1100, 1550, false, platformB1, 920, true));
	if (transfer) {
		scene.services.push_back(service("Q3", 500, 960, 1450, false, platformB2, 900, true));
		// A train behind Q3 on the same platform: the passenger of live-missed plans it after missing Q3.
		if (liveMissed || set == "signal-failure-change")
			scene.services.push_back(service("Q4", 540, 1100, 1550, false, platformB2, 920, true));
	}
	const auto journey = [](const std::string& id, int entry, int arrival, const std::string& from,
							 const std::string& to, const std::vector<std::string>& services) {
		ScenePassengerJourney j;
		j.id = id;
		j.activity = "test";
		j.originStationId = from;
		j.destinationStationId = to;
		j.plannedDepartureStartSeconds = j.plannedDepartureEndSeconds = kPassengerBaseTime + entry;
		j.plannedArrivalStartSeconds = j.plannedArrivalEndSeconds = kPassengerBaseTime + arrival;
		for (size_t i = 0; i < services.size(); ++i)
			j.legs.push_back({id + ".leg." + std::to_string(i + 1), i == 0 ? from : "B",
				i + 1 == services.size() ? to : "B", services[i], 1});
		return j;
	};
	if (set == "board") {
		// Equal entry times pin ties; b5 boards during the stop and b6 stays stranded.
		const int entries[] = {100, 150, 100, 200, 300, 480};
		for (int i = 0; i < 6; ++i) {
			const std::string id = "b" + std::to_string(i + 1);
			scene.passengers.push_back({id, {journey(id + ".1", entries[i], 760, "P", "B", {"Q1"})}});
		}
	} else if (set == "full") {
		// Three seats cut the f1/f3 tie; f5 enters while the train is full.
		const int entriesP[] = {180, 120, 180, 150, 300};
		for (int i = 0; i < 5; ++i) {
			const std::string id = "f" + std::to_string(i + 1);
			scene.passengers.push_back({id, {journey(id + ".1", entriesP[i], 760, "P", "B", {"Q1"})}});
		}
		// Alighting frees three seats at B and cuts the f6/f8 tie.
		const int entriesB[] = {600, 560, 600, 580};
		for (int i = 0; i < 4; ++i) {
			const std::string id = "f" + std::to_string(i + 6);
			scene.passengers.push_back({id, {journey(id + ".1", entriesB[i], 1250, "B", "C", {"Q1"})}});
		}
	} else if (set == "live-direct" || set == "closure-at-b") {
		// Journeys without legs: the passengers plan Q1 when they appear. d1 and d2 wait at P and d3 at B for Q1. In closure-at-b
		// a track closure holds Q1 at B (see the incident of the case), where d1 alights and d3 boards.
		for (const auto& d : {std::make_tuple("d1", 150, "P", "B"), std::make_tuple("d2", 90, "P", "C"),
				 std::make_tuple("d3", 600, "B", "C")}) {
			const std::string id = std::get<0>(d);
			scene.passengers.push_back({id, {journey(id + ".1", std::get<1>(d), 1250, std::get<2>(d), std::get<3>(d), {})}});
		}
	} else if (set == "live-missed") {
		// As t1 of live-transfer, but Q1 is held at P (see the incident of the case) and there is no Q2, so t1 plans the change to Q3 on Platform_4. Q1 reaches B so late
		// that the walk of 90 s ends after Q3 has left: the change is missed and t1 plans Q4, behind Q3 on the same platform.
		scene.passengers.push_back({"t1", {journey("t1.1", 150, 1400, "P", "C", {})}});
	} else if (holdSet) {
		// As live-missed, with Q3 waiting at B for Q1 up to 300 s (transfer connection q1-q3). In hold-connection Q1
		// reaches B at 954 s, before Q3 is due to leave at 961 s, and t1 still walks to Platform_4 until 1045 s: Q3 holds the
		// connection from 961 s, t1 boards it at 1045 s and Q3 leaves at 1046 s. In hold-late-feeder Q1 is held at P until 800 s
		// (see the incident of the case) and is still on its way when Q3 is due to leave: Q3 holds for it, t1 alights at B and
		// boards Q3 after the walk, and Q3 leaves with the delay of the hold.
		scene.transferConnections = {{"q1-q3", "Q1", "Q3", "B"}};
		scene.settings.connectionHoldMaxSeconds = 300;
		// hold-weighted is hold-late-threshold with a transfer penalty of 60 s, so that passengers compare plans by their cost.
		// hold-late-threshold is hold-connection with a late threshold of 60 s, which Q3 passes while it holds and t1 still walks.
		// In hold-late-train the threshold is 30 s and Q1 is held at P until 784 s: Q3 holds from 961 s and is late from 991 s,
		// before t1 alights at B at 1001 s.
		if (set == "hold-late-threshold" || set == "hold-weighted")
			scene.settings.passengerLateThresholdSeconds = 60;
		if (set == "hold-late-train")
			scene.settings.passengerLateThresholdSeconds = 30;
		// hold-feeder-only is hold-connection without t1: Q3 holds as long as passengers from Q1 would need to walk to it.
		if (set != "hold-feeder-only")
			scene.passengers.push_back({"t1", {journey("t1.1", 150, 1400, "P", "C", {})}});
	} else if (set == "live-slowed") {
		// Q1 runs at 40 km/h from 130 s (see the incident of the case), so it is predicted at C long after Q2. s1 rides Q1 to B and
		// leaves it there for Q2. s2 rides Q1 to B, where it still arrives first. s3 appears at B while Q1 stands there, and waits
		// for Q2.
		scene.passengers.push_back({"s1", {journey("s1.1", 300, 1400, "P", "C", {})}});
		scene.passengers.push_back({"s2", {journey("s2.1", 300, 760, "P", "B", {})}});
		scene.passengers.push_back({"s3", {journey("s3.1", 840, 1400, "B", "C", {})}});
	} else if (set == "live-breakdown") {
		// Q1 is held at P (see the incident of the case). b1 plans Q1 from B to C, and once Q1 is predicted at C more than the margin
		// after Q2, which stands at B, b1 takes Q2.
		scene.passengers.push_back({"b1", {journey("b1.1", 600, 1400, "B", "C", {})}});
	} else if (set == "live-onboard") {
		// o1 and o2 (P to C) and o3 (P to M) plan Q1 direct and board it at P. From 470 s, after Q1 has left P, it runs at 40 km/h
		// (see the incident of the case). When it comes to a stand at B it is predicted at C long after Q2, which stands there: o1 and
		// o2 alight and take Q2. Q2 does not call at M, so o3 stays on board of the slowed Q1 and alights at M.
		scene.passengers.push_back({"o1", {journey("o1.1", 300, 1250, "P", "C", {})}});
		scene.passengers.push_back({"o2", {journey("o2.1", 300, 1250, "P", "C", {})}});
		scene.passengers.push_back({"o3", {journey("o3.1", 300, 1020, "P", "M", {})}});
	} else if (set == "live-late") {
		// Q1 is held at P for a short time (see the incident of the case). l1 plans Q1 from B to C and keeps it, as Q4 does not reach C
		// more than the margin before it.
		scene.passengers.push_back({"l1", {journey("l1.1", 600, 1550, "B", "C", {})}});
	} else if (set == "breakdown-wait") {
		// Q1 stands at P from 220 s and is held there from 400 to 800 s (see the incident of the case), so it leaves P 339 s late.
		// Q2 stands on the platform of Q1 at B until 1000 s and reaches C later than Q1 on the timetable. All three go from B to C.
		// w1 appears while Q1 is on time and plans it. w2 appears while Q1 stands at P 140 s after its planned departure: Q1 is
		// predicted to leave now, which still reaches C before Q2. Both wait for Q1 until 761 s, when it has stood at P 301 s past
		// its planned departure, more than the late threshold: it is then predicted at C more than the margin after Q2, so both
		// plan again and take Q2, which stands on their platform. w3 appears after Q1 has left P late by more than the late
		// threshold and before the planned departure of Q1 from B: it plans on the predicted times and takes Q2. Below the
		// threshold it would have planned Q1.
		scene.passengers.push_back({"w1", {journey("w1.1", 300, 1400, "B", "C", {})}});
		scene.passengers.push_back({"w2", {journey("w2.1", 600, 1400, "B", "C", {})}});
		scene.passengers.push_back({"w3", {journey("w3.1", 810, 1400, "B", "C", {})}});
	} else if (set == "breakdown-terminate") {
		// Q1 stands at B from 622 s and is held there from 700 to 1100 s by a breakdown that also asks it to end its run at its
		// destination (see the incident of the case). That ends nothing early: Q1 runs on to C, the end of its route, and only
		// its result is marked. e1 rides Q1 from P to C and stays on board through the hold, although Q2 leaves the same
		// platform for C at 1000 s. e2 appears at B while Q1 is held there 80 s after its planned departure: Q1 is predicted to
		// leave now and to reach C before Q2, so e2 boards the held train.
		scene.passengers.push_back({"e1", {journey("e1.1", 150, 1400, "P", "C", {})}});
		scene.passengers.push_back({"e2", {journey("e2.1", 900, 1400, "B", "C", {})}});
	} else if (set == "cancel-from-b") {
		// A measure cancels Q1 from B at 500 s, while it runs from P to B (see the measure of the case): Q1 dwells at B from 622 s and
		// leaves the network there. x1 rides Q1 from P to C, is set down at B when Q1 leaves and takes Q2. x2 waits at B for Q1 to C
		// and plans Q2 when the measure takes effect. x3 appears at B while Q1 dwells there and plans Q2 at once. x4 rides Q1 from
		// P to B as planned.
		scene.passengers.push_back({"x1", {journey("x1.1", 150, 1400, "P", "C", {})}});
		scene.passengers.push_back({"x2", {journey("x2.1", 400, 1400, "B", "C", {})}});
		scene.passengers.push_back({"x3", {journey("x3.1", 640, 1400, "B", "C", {})}});
		scene.passengers.push_back({"x4", {journey("x4.1", 150, 760, "P", "B", {})}});
	} else if (set == "breakdown-end-at-b") {
		// A breakdown at 500 s, while Q1 runs from P to B, slows Q1 to 40 km/h and ends its run at its next station, B, where it
		// stands until 1100 s (see the incident of the case). y1 rides Q1 from P to C, alights at B when Q1 arrives there and takes
		// Q2. y2 waits at B for Q1 to C and plans Q2 when the breakdown starts. y3 rides Q1 from P to B as planned.
		scene.passengers.push_back({"y1", {journey("y1.1", 150, 1400, "P", "C", {})}});
		scene.passengers.push_back({"y2", {journey("y2.1", 400, 1400, "B", "C", {})}});
		scene.passengers.push_back({"y3", {journey("y3.1", 150, 760, "P", "B", {})}});
	} else if (set == "cancel-complete") {
		// A measure cancels Q1 completely at 300 s, while it stands at P after its dwell (see the measure of the case): Q1 ends its
		// run there at once. z1 boards Q1 at P for B, is set down at P with no trip ridden and finds no route, as Q2 does not call at P. z2 waits at B
		// for Q1 to C and plans Q2 when Q1 has left the network.
		scene.passengers.push_back({"z1", {journey("z1.1", 150, 760, "P", "B", {})}});
		scene.passengers.push_back({"z2", {journey("z2.1", 200, 1400, "B", "C", {})}});
	} else if (set == "switch-suspended" || set.rfind("switch-announce", 0) == 0) {
		// The timetable switch switch-q1 suspends Q1, whose first departure lies in its window, and cancels it at 60 s, when it is
		// due to enter (see the switch of the case). s1 appears at B at 30 s, plans Q1 to C, and plans Q2 when Q1 is cancelled.
		// The switch-announce sets run the variant train QV in place of Q1 and announce the switch at 40 s, at its start (100 s), or
		// without announce_seconds: s1 sees QV only from the announcement.
		scene.passengers.push_back({"s1", {journey("s1.1", 30, 1400, "B", "C", {})}});
	} else if (set == "signal-failure-change") {
		// As t1 of live-transfer, but without Q2: c1 rides Q1 from P to B and changes there to Q3 on Platform_4. A signal failure
		// on 1-B0 from 560 to 860 s (see the incident of the case), after Q1 has passed, stops Q3 and Q4 in front of it at 2 km,
		// so Q3 reaches B after its planned departure; c1 keeps waiting for it and rides it. c2 appears at B after that planned
		// departure, while Q3 is still on its way. Q3 is not as late as the late threshold: it counts as on time and gone, and c2
		// plans Q4. When Q3 arrives, it reaches C before Q4 is planned to, and c2 takes it.
		scene.passengers.push_back({"c1", {journey("c1.1", 150, 1450, "P", "C", {})}});
		scene.passengers.push_back({"c2", {journey("c2.1", 980, 1450, "B", "C", {})}});
	} else if (set == "live-transfer-penalty") {
		// Q1 runs from P to C direct and is planned to reach C at 1550. Changing at B to Q2, which leaves B at 1000 on the same
		// platform, reaches C at 1400. p1 takes the change on the earliest arrival, but with a transfer penalty of 300 s the
		// change costs 150 s more than the direct train on the timetable, and p1 stays on Q1.
		scene.passengers.push_back({"p1", {journey("p1.1", 150, 1550, "P", "C", {})}});
	} else if (set == "live-crowded") {
		// Every train has 4 seats. r1 to r3 ride Q1 from P to C on their legs, so Q1 has 3 passengers on board when it leaves P,
		// above the on-board crowding threshold of 0.7. k1 appears at B at 600 and goes to C: Q1 leaves B at 820 and reaches C at
		// 1250, Q2 stands at the same platform until 1000 and reaches C at 1400. On the earliest arrival k1 waits for Q1, which
		// has a seat left; with a crowding weight of 2 the ride on Q1 costs 860 s and the wait for it 220 s, against 400 s of
		// waiting and 400 s of riding on Q2, so k1 boards Q2 at once.
		for (const char* id : {"r1", "r2", "r3"})
			scene.passengers.push_back({id, {journey(std::string(id) + ".1", 150, 1250, "P", "C", {"Q1"})}});
		scene.passengers.push_back({"k1", {journey("k1.1", 600, 1400, "B", "C", {})}});
	} else if (isMassSet(set)) {
		// Q1 is a railcar of 19 t with a trailer of 19 t, which runs at 90 km/h and has the tractive effort per tonne of the unit of the
		// fixture. m1 to m30, 2.25 t together, ride it from P to B, and it runs from B to C empty.
		SceneTrainUnit& railcar = scene.trainUnits.front();
		for (std::array<double, 5>& row : railcar.tractionCurve)
			for (std::size_t coefficient = 2; coefficient < row.size(); ++coefficient)
				row[coefficient] *= 38000.0 / railcar.physical.mass_of_traction_unit_kg;
		railcar.physical.mass_of_traction_unit_kg = railcar.physical.mass_of_a_wagon_kg = 19000.0;
		railcar.physical.number_of_wagons = 1.0;
		railcar.physical.max_speed_ms = 25.0;
		railcar.physical.max_deceleration_ms2 = 0.6;
		scene.settings.passengerBrakesAdaptToLoad = set == "mass-brakes-adapt";
		for (int i = 1; i <= 30; ++i) {
			const std::string id = "m" + std::to_string(i);
			scene.passengers.push_back({id, {journey(id + ".1", 150, 760, "P", "B", {"Q1"})}});
		}
	} else if (set == "live-transfer") {
		// P to C is only possible by changing at B: Q1 to B, then Q2 on the same platform. t2 starts at B and takes Q2 direct.
		scene.passengers.push_back({"t1", {journey("t1.1", 150, 1400, "P", "C", {})}});
		scene.passengers.push_back({"t2", {journey("t2.1", 600, 1400, "B", "C", {})}});
	} else if (set == "live-full") {
		// Three seats on every train: the fourth passenger at B is refused by Q1 and plans Q2.
		for (int i = 1; i <= 4; ++i) {
			const std::string id = "f" + std::to_string(i);
			scene.passengers.push_back({id, {journey(id + ".1", 600, 1400, "B", "C", {})}});
		}
	} else if (set == "fixed-missed") {
		// m1 is told to take Q1 from B but appears after it left: it plans Q2 from B. m2 follows its legs.
		scene.passengers.push_back({"m1", {journey("m1.1", 900, 1250, "B", "C", {"Q1"})}});
		scene.passengers.push_back({"m2", {journey("m2.1", 150, 1400, "P", "C", {"Q1", "Q2"})}});
	} else if (set == "live-noroute" || set == "noroute-wait") {
		// No train runs from C to A, and Q1 left P before n2 appears. In live-noroute they leave at once, in noroute-wait they wait
		// on a platform with no train and give up after 300 s (see the settings of the case).
		scene.passengers.push_back({"n1", {journey("n1.1", 100, 1250, "C", "A", {})}});
		scene.passengers.push_back({"n2", {journey("n2.1", 480, 1250, "P", "B", {})}});
	} else if (set == "platform-limit") {
		// Station P gets a small platform of capacity 2 (3 m by 2 m) with the platform capacity limit on.
		// Five passengers appear before Q1 arrives: h1 and h2 enter the platform; h3, h4 and h5 wait at the entrance
		// in FIFO order and are admitted as room opens while Q1 boards.
		scene.settings.passengerPlatformCapacityLimit = true;
		for (SceneStation& station : scene.stations) {
			if (station.id == "P" && !station.platforms.empty()) {
				station.platforms.front().hasLength = true;
				station.platforms.front().lengthM = 3.0;
				station.platforms.front().hasWidth = true;
				station.platforms.front().widthM = 2.0;
			}
		}
		for (int i = 0; i < 5; ++i) {
			const std::string id = "h" + std::to_string(i + 1);
			scene.passengers.push_back({id, {journey(id + ".1", 100 + i * 20, 760, "P", "B", {})}});
		}
	} else if (set == "noroute-opens") {
		// Q1 ends at B, so that r1 reaches C from P only by changing there to Q2. Q1 runs at 10 km/h from 100 to 250 s (see the
		// incident of the case), on its way to P, so it is predicted at B long after Q2 has left and r1, who appears at P at 150 s,
		// has no route. r1 waits there with no train until the limit ends. Q1 is then not late, so its prediction is the
		// timetable again, r1 plans again, rides Q1 to B and changes to Q2.
		scene.passengers.push_back({"r1", {journey("r1.1", 150, 1400, "P", "C", {})}});
	} else if (isDwellControlSet(set)) {
		scene.settings.durationSeconds = 2200.0;
		scene.settings.dwellControl = set != "dwell-control-off";
		if (set == "dwell-control-scope") {
			// Dwell control acts on D2 and D4, and only at P. D1, the train ahead of D2, is not listed. The list of stations holds
			// the id of P and not its name.
			scene.settings.dwellControlServices = {"D4", "D2"};
			scene.settings.dwellControlStations = {"P"};
			for (SceneStation& station : scene.stations)
				if (station.id == "P")
					station.name = "Pier";
		}
		// Boarding takes 2 s per passenger instead of 0.815 s, so that the late D1 needs more than its planned dwell at B.
		std::vector<double> coefficients(kDefaultPassengerDwellCoefficients.begin(), kDefaultPassengerDwellCoefficients.end());
		coefficients[2] = 2.0;
		scene.settings.passengerDwellCoefficients = coefficients;
		for (int k = 0; k < 4; ++k) {
			const double offset = k * 300.0;
			SceneService train;
			train.id = train.operatingCode = "D" + std::to_string(k + 1);
			train.composition = "SLT_Sprinter";
			train.route = "route0";
			train.hasEntryTime = true;
			train.entryTimeSeconds = 60.0 + offset;
			train.stops.push_back({"A", "A.platform.1", false, true, 0.0, 120.0 + offset, 0.0});
			train.stops.push_back({"P", "P.platform.1", true, true, 220.0 + offset, 240.0 + offset, 20.0});
			train.stops.push_back({"B", "B.platform.1", true, true, 400.0 + offset, 420.0 + offset, 20.0});
			train.stops.push_back({"C", "C.platform.1", true, false, 700.0 + offset, 0.0, 20.0});
			scene.services.push_back(std::move(train));
		}
		if (set == "dwell-control-all") {
			for (const SceneService& listed : scene.services)
				scene.settings.dwellControlServices.push_back(listed.id);
			for (const SceneStation& station : scene.stations)
				scene.settings.dwellControlStations.push_back(station.id);
		} else if (set == "dwell-control-none") {
			scene.settings.dwellControlServices = {"F1"};
		}
		int paxIndex = 0;
		const auto addPax = [&](int entrySec) {
			const std::string id = "p" + std::to_string(++paxIndex);
			scene.passengers.push_back({id, {journey(id + ".1", entrySec, entrySec + 400, "B", "C", {})}});
		};
		for (int s = 300; s <= 530; s += 10)
			addPax(s);
		for (int s = 560; s <= 710; s += 30)
			addPax(s);
		for (int s = 730; s <= 760; s += 10)
			addPax(s);
		for (int s = 850; s <= 1000; s += 50)
			addPax(s);
		// Twenty passengers board D1 at P for C, planned to arrive with it at 700 s; they gain what a shortened dwell at B wins.
		for (int i = 0; i < 20; ++i) {
			const std::string id = "r" + std::to_string(i + 1);
			scene.passengers.push_back({id, {journey(id + ".1", 140 + i * 4, 700, "P", "C", {})}});
		}
	} else {
		// x1 transfers to Q2; x2 boards Q3 on Platform_4; the change from B.platform.1 has no walk, as that platform has no number.
		scene.passengers.push_back({"x1", {journey("x1.1", 150, 1400, "P", "C", {"Q1", "Q2"})}});
		scene.passengers.push_back({"x2", {journey("x2.1", 160, 1450, "P", "C", {"Q1", "Q3"})}});
		// Waiting time is accumulated for both journeys; y1.2 starts at Platform_4.
		scene.passengers.push_back({"y1", {journey("y1.1", 170, 760, "P", "B", {"Q1"}), journey("y1.2", 650, 1450, "B", "C", {"Q3"})}});
	}
}

// The period of the capacity lines: the default of the capacity analysis dialog.
constexpr double kCapacityPeriodSeconds = 3600.0;

bool hasCompleteBlockTimes(const Train& train) {
	return train.N_BlockSections > 0 && train.N_BlockTimeComplete == train.N_BlockSections;
}

// The occupations of a train as the capacity analysis takes them: the complete blocking times, and the start of the
// run on the first section of the route as profile reference.
CapacityAnalysisTrain capacityTrain(const Train& train, const std::string& firstSectionId) {
	CapacityAnalysisTrain result;
	result.runtimeId = train.trainDescription;
	result.operatingCode = train.operatingCode;
	for (int b = 0; b < train.N_BlockSections; ++b) {
		const BlockingTimes& block = train.BlockTime[b];
		BlockingTimeDiagramInput occupation;
		occupation.blockId = block.BlockID;
		occupation.startOccTime = block.StartOccTime;
		occupation.endOccTime = block.EndOccTime;
		occupation.posStart = block.PosStart;
		occupation.posEnd = block.PosEnd;
		occupation.isComplete = block.IsComplete;
		if (!validBlockingTimeDiagramInput(occupation))
			continue;
		if (result.profileReferenceTime < 0.0 && shareBlockingTimeResource(occupation.blockId, firstSectionId))
			result.profileReferenceTime = block.StartRunTime;
		result.occupations.push_back(occupation);
	}
	return result;
}

// The capacity analysis of two trains that run on one route and have complete blocking times, over all sections of
// the route: the headway of the pair and the cycle of the chain that ends with the second train, then the occupation
// of each section. Empty when the trains do not fit.
Observation capacityObservation(const std::vector<const Train*>& trains) {
	Observation lines;
	if (trains.size() != 2 || !hasCompleteBlockTimes(*trains[0]) || !hasCompleteBlockTimes(*trains[1])
		|| trains[0]->indexOfRoute != trains[1]->indexOfRoute)
		return lines;
	const int routeIndex = trains[0]->indexOfRoute;
	if (routeIndex < 0 || routeIndex >= static_cast<int>(simulation.run().infra.routes.size()))
		return lines;
	const Route& route = simulation.run().infra.routes[routeIndex];
	std::vector<std::string> sectionIds;
	for (int b = 0; b < route.N_Block_Sections; ++b)
		sectionIds.push_back(route.sequence_of_block_sections[b].ID);
	if (sectionIds.empty())
		return lines;

	std::vector<CapacityAnalysisTrain> chain;
	for (const Train* train : trains)
		chain.push_back(capacityTrain(*train, sectionIds.front()));
	const std::string& lastTrain = chain.back().runtimeId;
	const CapacityAnalysisResult analysis = analyzeCapacity(chain, kCapacityPeriodSeconds, lastTrain);
	// Two trains give exactly one adjacent pair.
	const CapacityPairRow& adjacent = analysis.pairs.front();
	std::vector<std::string> leaderBlocks, followerBlocks, criticalBlocks;
	for (const CapacityHeadwayEvidence& evidence : adjacent.governingEvidence) {
		leaderBlocks.push_back(evidence.leaderBlockId);
		followerBlocks.push_back(evidence.followerBlockId);
	}
	for (const CapacityCriticalBlock& critical : analysis.criticalBlocks)
		criticalBlocks.push_back(critical.leaderBlockId);
	lines.push_back({"capacity_pair " + adjacent.leaderIdentity + " " + adjacent.followerIdentity,
		{integerField("shared", adjacent.hasSharedConstraint ? 1 : 0), realField("min_headway", adjacent.minimumHeadway),
			textField("leader_block", joinSet(leaderBlocks)), textField("follower_block", joinSet(followerBlocks)),
			realField("period", analysis.periodSeconds), realField("cycle", analysis.cycleTime),
			realField("cycle_pct", analysis.cyclePercentage), integerField("conflict_free", analysis.conflictFree ? 1 : 0),
			integerField("analyzable", analysis.analyzable ? 1 : 0), textField("critical", joinSet(criticalBlocks))}});

	AreaCapacityInput input;
	input.resourceIds = sectionIds;
	input.periodSeconds = kCapacityPeriodSeconds;
	input.cycleEndIdentity = lastTrain;
	for (const CapacityAnalysisTrain& selected : chain)
		input.selected.push_back({selected, route.reversed_direction});
	for (const AreaCapacityResource& row : analyzeAreaCapacity(input).resources)
		lines.push_back({"capacity_resource " + row.resourceId,
			{integerField("trains", row.trainCount), integerField("occupations", row.occupationCount),
				realField("occupation", row.occupationSeconds), realField("union", row.unionSeconds),
				realField("occupation_pct", row.occupationPercentage), integerField("governing", row.governing ? 1 : 0)}});
	return lines;
}

// The delay analysis of a run, as lines. A label ("baseline", "incident") goes in front of the kind when two runs
// share a file.
void addDelayStatistics(Observation& lines, const std::string& key, const DelayStatistics& statistics) {
	std::vector<Field> fields = {integerField("calls", statistics.calls), integerField("available", statistics.available),
		integerField("no_plan", statistics.noPlan), integerField("not_reached", statistics.notReached),
		integerField("no_plan_not_reached", statistics.noPlanAndNotReached), integerField("early", statistics.early),
		integerField("on_time", statistics.onTime), integerField("late", statistics.late), resultField("sum", statistics.sumSeconds),
		resultField("mean", statistics.meanSeconds), resultField("min", statistics.minimumSeconds),
		resultField("max", statistics.maximumSeconds)};
	for (const DelayShare& share : statistics.shares)
		fields.push_back(integerField("later_" + std::to_string(static_cast<long long>(share.thresholdSeconds)), share.later));
	fields.push_back(integerField("of", statistics.available));
	for (const DelayShare& share : statistics.shares)
		fields.push_back(resultField("pct_" + std::to_string(static_cast<long long>(share.thresholdSeconds)), share.percent));
	lines.push_back({key, std::move(fields)});
}

Observation delayObservation(const std::string& label, const std::vector<TimetableResultRow>& rows, const RunResults& results) {
	Observation lines;
	const std::string prefix = label.empty() ? "" : label + " ";
	const std::vector<DelayEvent> events = buildDelayEvents(rows, results);
	for (const DelayEventKind kind : {DelayEventKind::Arrival, DelayEventKind::Departure}) {
		DelayFilter filter;
		filter.kind = kind;
		const DelaySummary summary = summarizeDelays(events, filter);
		const std::string key = "delay_summary " + prefix + (kind == DelayEventKind::Arrival ? "arrival " : "departure ");
		for (const StationDelaySummary& station : summary.stations)
			addDelayStatistics(lines, key + station.stationId, station.statistics);
		addDelayStatistics(lines, key + "network", summary.network);
	}
	for (const TrainRunResult& train : results.trains)
		lines.push_back({"delay_input " + prefix + train.trainId,
			{realField("entrance_delay", train.entranceDelaySeconds), textField("station", train.entranceDelayStationId)}});
	return lines;
}

const char* delayChangeName(DelayChange change) {
	switch (change) {
		case DelayChange::Earlier:
			return "earlier";
		case DelayChange::Same:
			return "same";
		case DelayChange::Later:
			return "later";
		case DelayChange::NotInBaseline:
			return "not_in_baseline";
		case DelayChange::Suspended:
			return "suspended";
		case DelayChange::NotAvailable:
			break;
	}
	return "not_available";
}

std::vector<Field> delayDifferenceFields(const std::string& prefix, const DelayDifference& difference) {
	return {resultField(prefix + "baseline", difference.baselineSeconds), resultField(prefix + "scenario", difference.scenarioSeconds),
		resultField(prefix + "additional", difference.additionalSeconds), textField(prefix + "change", delayChangeName(difference.change))};
}

Observation delayCompareLines(const DelayBaselineComparison& comparison) {
	Observation lines;
	lines.push_back({"delay_compare status",
		{integerField("compatible", comparison.compatible ? 1 : 0), integerField("diagnostics", static_cast<long long>(comparison.diagnostics.size()))}});
	for (const DelayDiagnostic& diagnostic : comparison.diagnostics)
		lines.push_back({std::string("delay_compare diagnostic ") + delayDiagnosticCode(diagnostic.kind),
			{textField("service", diagnostic.serviceId), integerField("occurrence", diagnostic.occurrence)}});
	for (const BaselineOccurrence& occurrence : comparison.occurrences) {
		std::vector<Field> fields = {realField("input_delay", occurrence.inputDelaySeconds), textField("input_station", occurrence.inputDelayStationId),
			integerField("evidence", occurrence.hasDirectEvidence ? 1 : 0), textField("incidents", joinSet(occurrence.incidentIds)),
			textField("final_station", occurrence.finalStationId), integerField("final_journey", occurrence.finalJourneyIndex),
			integerField("final_call", occurrence.finalCallIndex)};
		const std::vector<Field> finalFields = delayDifferenceFields("final_", occurrence.finalArrival);
		fields.insert(fields.end(), finalFields.begin(), finalFields.end());
		fields.push_back(resultField("secondary", occurrence.secondarySeconds));
		lines.push_back({"delay_compare occurrence " + occurrence.trainId, std::move(fields)});
	}
	for (const BaselineCall& call : comparison.calls) {
		std::vector<Field> fields = {integerField("final", call.finalCall ? 1 : 0)};
		const std::vector<Field> arrival = delayDifferenceFields("arr_", call.arrival);
		const std::vector<Field> departure = delayDifferenceFields("dep_", call.departure);
		fields.insert(fields.end(), arrival.begin(), arrival.end());
		fields.insert(fields.end(), departure.begin(), departure.end());
		lines.push_back({"delay_compare call " + call.trainId + " " + call.stationId + " " + std::to_string(call.callIndex), std::move(fields)});
	}
	const BaselineTotals& totals = comparison.totals;
	lines.push_back({"delay_compare total",
		{integerField("occurrences", totals.occurrences), integerField("later", totals.later), integerField("same", totals.same),
			integerField("earlier", totals.earlier), integerField("not_available", totals.notAvailable),
			resultField("positive", totals.positiveSeconds), resultField("net", totals.netSeconds), integerField("complete", totals.complete ? 1 : 0)}});
	return lines;
}

// Driver for one run. Everything read from the run happens
// here, so the next run starts from whatever prepareScene resets. The files of
// the run go to a temporary folder that is removed when the run ends, or, with
// keptOutputDir, into that folder, which is kept and gets the file that the
// headless application writes after the run and the detailed trajectory files as well.
RunOutcome runCase(const std::string& sceneDir, const CaseSpec& spec, bool checkInvariants, const std::string& keptOutputDir = std::string()) {
	RunOutcome outcome;
	SceneLoadResult loaded = loadScene(sceneDir);
	if (hasErrors(loaded.diagnostics)) {
		for (const SceneDiagnostic& diagnostic : loaded.diagnostics)
			outcome.error += toDisplayText(diagnostic) + "\n";
		return outcome;
	}
	if (spec.level != kNoSignallingArea) {
		SceneSignallingArea area;
		area.id = "area.all";
		area.startKm = 0.0;
		area.endKm = kFixtureLengthKm;
		area.level = spec.level;
		loaded.scene.signallingAreas = {area};
		if (spec.borderKm != kNoBorder) {
			SceneSignallingArea east = area;
			east.id = "area.east";
			east.startKm = spec.borderKm;
			east.level = spec.secondLevel;
			loaded.scene.signallingAreas[0].id = "area.west";
			loaded.scene.signallingAreas[0].endKm = spec.borderKm;
			if (spec.returnKm != kNoBorder) {
				east.endKm = spec.returnKm;
				SceneSignallingArea back = area;
				back.id = "area.back";
				back.startKm = spec.returnKm;
				loaded.scene.signallingAreas.push_back(east);
				loaded.scene.signallingAreas.push_back(back);
			} else
				loaded.scene.signallingAreas.push_back(east);
		}
	}
	if (spec.stub) {
		// The routes and services are made here and not in the fixture: a route with 4-B0 or 5-B0 in the fixture would add
		// a movement authority to the cases with a signal failure on those sections.
		auto stubService = [](const std::string& id, const std::string& route, double entry, const std::string& from, const std::string& to) {
			SceneService service;
			service.id = id;
			service.operatingCode = id;
			service.composition = "SLT_Sprinter";
			service.route = route;
			service.hasEntryTime = true;
			service.entryTimeSeconds = entry;
			SceneStop first;
			first.stationId = from;
			first.platformId = from + ".platform.1";
			first.hasPlannedDeparture = true;
			first.plannedDepartureSeconds = entry + 60.0;
			SceneStop last;
			last.stationId = to;
			last.platformId = to + ".platform.1";
			last.hasPlannedArrival = true;
			last.plannedArrivalSeconds = entry + 310.0;
			service.stops = {first, last};
			return service;
		};
		SceneRoute in;
		in.id = "routeStubIn";
		in.blocks = {"4-B0", "5-B0", "6-B0", "7-B0"};
		SceneRoute out;
		out.id = "routeStubOut";
		out.blocks = {in.blocks.rbegin(), in.blocks.rend()};
		loaded.scene.routes.push_back(in);
		loaded.scene.routes.push_back(out);
		loaded.scene.services.push_back(stubService("U1", in.id, spec.arrivalEntry, "B", "C"));
		loaded.scene.services.push_back(stubService("D1", out.id, spec.departureEntry, "C", "B"));
	}
	if (spec.opposingEntry) {
		SceneRoute reverse;
		reverse.id = "routeBA";
		reverse.blocks = {"3-B0", "2-B0", "1-B0", "0-B0"};
		loaded.scene.routes.push_back(reverse);
		for (SceneService& service : loaded.scene.services)
			if (service.id == "R1") {
				service.route = reverse.id;
				service.stops.erase(service.stops.begin());
				const double offset = spec.departureEntry - service.entryTimeSeconds;
				service.entryTimeSeconds = spec.departureEntry;
				for (SceneStop& stop : service.stops) {
					if (stop.hasPlannedArrival)
						stop.plannedArrivalSeconds += offset;
					if (stop.hasPlannedDeparture)
						stop.plannedDepartureSeconds += offset;
				}
				service.stops.front().hasPlannedArrival = false;
			}
	}
	if (!spec.turnaround.empty())
		addTurnaround(loaded.scene, spec.turnaround);
	if (!spec.shortTurn.empty())
		addShortTurn(loaded.scene, spec.shortTurn);
	if (spec.timetableSwitch)
		addTimetableSwitch(loaded.scene);
	if (!spec.timetableTransition.empty())
		addTimetableTransition(loaded.scene, spec.timetableTransition);
	if (!spec.standbyShortTurn.empty())
		addStandbyShortTurn(loaded.scene, spec.standbyShortTurn);
	if (!spec.splitJoin.empty())
		splitjoin::addSplitJoin(loaded.scene, spec.splitJoin);
	if (spec.gradient != 0.0)
		for (SceneArc& arc : loaded.scene.arcs) {
			const auto from = std::find_if(loaded.scene.nodes.begin(), loaded.scene.nodes.end(), [&](const SceneNode& node) {
				return node.id == arc.fromNodeId;
			});
			if (arc.trackId == "B0" && from != loaded.scene.nodes.end())
				arc.gradientPercent = from->xKm < kGradientBreakKm ? -spec.gradient : spec.gradient;
		}
	if (spec.leaderKmh > 0.0)
		for (SceneService& service : loaded.scene.services)
			if (service.id == "F1" || service.id == "R1") {
				service.hasMaximumSpeed = true;
				service.maximumSpeedKmh = spec.leaderKmh;
			}
	if (spec.split || spec.merge) {
		addBranch(loaded.scene, spec.singleTrackJunction);
		// The train on the branch ends or starts at D instead of C.
		for (SceneService& service : loaded.scene.services) {
			if (service.id != (spec.split ? "F2" : "R2"))
				continue;
			service.route = spec.split ? "routeSplit" : "routeMerge";
			// R2 is due later than in the fixture, so that it reaches the switch just after R1 has passed it.
			const double delay = spec.merge ? kMergeDelaySeconds : 0.0;
			service.entryTimeSeconds += delay;
			// Without an entry time R2 starts at its first stop, E, and not at the start of its route.
			service.hasEntryTime = !spec.singleTrackJunction;
			for (SceneStop& stop : service.stops) {
				if (stop.stationId == "C") {
					stop.stationId = spec.singleTrackJunction ? "E" : "D";
					stop.platformId = spec.singleTrackJunction ? "E.platform.1" : "D.platform.1";
				}
				if (stop.hasPlannedArrival)
					stop.plannedArrivalSeconds += delay;
				if (stop.hasPlannedDeparture)
					stop.plannedDepartureSeconds += delay;
			}
		}
	}
	if (spec.opposingSwitch || spec.opposingBranch) {
		addBranch(loaded.scene);
		const auto shift = [](SceneService& service, double entry) {
			const double offset = entry - service.entryTimeSeconds;
			service.entryTimeSeconds = entry;
			for (SceneStop& stop : service.stops) {
				if (stop.hasPlannedArrival)
					stop.plannedArrivalSeconds += offset;
				if (stop.hasPlannedDeparture)
					stop.plannedDepartureSeconds += offset;
			}
		};
		const auto rename = [](SceneStop& stop, const std::string& station, const std::string& platform) {
			stop.stationId = station;
			stop.platformId = platform;
		};
		if (spec.opposingBranch) {
			SceneStation e;
			e.id = e.name = "E";
			e.hasPosition = true;
			e.positionKm = kBranchKm;
			e.platforms = {{"E.platform.1", {"B1.node.2"}}};
			loaded.scene.stations.push_back(e);
			SceneRoute in;
			in.id = "routeBranchIn";
			in.blocks = {"2-B1", "1-B1", "0-B1"};
			loaded.scene.routes.push_back(in);
		}
		for (SceneService& service : loaded.scene.services) {
			if (service.id == "F2") {
				service.route = "routeSplit";
				rename(service.stops.back(), "D", "D.platform.1");
			}
			if (spec.opposingSwitch && service.id == "R1")
				shift(service, service.entryTimeSeconds + 200.0);
			if (spec.opposingBranch && service.id == "R2") {
				service.route = "routeBranchIn";
				service.stops = {service.stops.front(), service.stops.back()};
				rename(service.stops.front(), "D", "D.platform.1");
				rename(service.stops.back(), "E", "E.platform.1");
				shift(service, 600.0);
			}
		}
	}
	if (spec.passB)
		for (SceneService& service : loaded.scene.services)
			if (service.id == "F1" || service.id == "F2" || service.id == "R1" || service.id == "R2")
				service.stops.erase(std::remove_if(service.stops.begin(), service.stops.end(), [](const SceneStop& stop) {
					return stop.stationId == "B";
				}),
					service.stops.end());
	if (spec.serviceLifecycle)
		for (SceneService& service : loaded.scene.services)
			if (service.id == "F2")
				service.stops.erase(std::remove_if(service.stops.begin(), service.stops.end(), [](const SceneStop& stop) {
					return stop.stationId == "B";
				}),
					service.stops.end());
	if (!spec.coupledHold.empty())
		addCoupledHold(loaded.scene, spec.coupledHold);
	if (spec.skipStop) {
		const auto f1 = std::find_if(loaded.scene.services.begin(), loaded.scene.services.end(), [](const SceneService& service) {
			return service.id == "F1";
		});
		if (f1 != loaded.scene.services.end()) {
			SceneService express = *f1;
			express.id = express.operatingCode = "E1";
			express.stops.erase(std::remove_if(express.stops.begin(), express.stops.end(), [](const SceneStop& stop) {
				return stop.stationId == "B";
			}),
				express.stops.end());
			loaded.scene.services.push_back(express);
		}
	}
	if (spec.runningConflict && !spec.runningThrough) {
		SceneRoute reverse;
		reverse.id = "routeCB";
		reverse.blocks = {"7-B0", "6-B0", "5-B0", "4-B0"};
		loaded.scene.routes.push_back(reverse);
	}
	if (spec.runningConflict && !spec.runningThrough)
		for (SceneService& service : loaded.scene.services) {
			if (service.id != "S1" && service.id != "R1" && service.id != "F2")
				continue;
			service.route = service.id == "R1" ? "routeCB" : "routeAB";
			service.stops.erase(std::remove_if(service.stops.begin(), service.stops.end(), [&](const SceneStop& stop) {
				return stop.stationId == (service.id == "R1" ? "A" : "C");
			}),
				service.stops.end());
			const double entry = service.id == "S1" ? spec.arrivalEntry : service.id == "R1" ? spec.departureEntry
																							 : service.entryTimeSeconds;
			const double offset = entry - service.entryTimeSeconds;
			if (entry == 63.0) {
				service.hasMaximumSpeed = true;
				service.maximumSpeedKmh = signalCode1 * 3.6; // the existing 40 km/h approach speed
			}
			service.entryTimeSeconds = entry;
			for (SceneStop& stop : service.stops) {
				if (stop.hasPlannedArrival)
					stop.plannedArrivalSeconds += offset;
				if (stop.hasPlannedDeparture)
					stop.plannedDepartureSeconds += offset;
			}
		}
	if (spec.stopBeforeZone) {
		SceneRoute reverse;
		reverse.id = "routeCB";
		reverse.blocks = {"7-B0", "6-B0", "5-B0", "4-B0"};
		loaded.scene.routes.push_back(reverse);
		for (SceneService& service : loaded.scene.services) {
			if (service.id == "F1")
				for (SceneStop& stop : service.stops) {
					if (stop.stationId == "B")
						stop.plannedDepartureSeconds = 1050.0;
					if (stop.stationId == "C")
						stop.plannedArrivalSeconds = 1350.0;
				}
			if (service.id != "R1")
				continue;
			service.route = reverse.id;
			service.stops.erase(std::remove_if(service.stops.begin(), service.stops.end(), [](const SceneStop& stop) {
				return stop.stationId == "A";
			}),
				service.stops.end());
			service.entryTimeSeconds = 650.0;
			for (SceneStop& stop : service.stops) {
				stop.plannedArrivalSeconds = stop.stationId == "B" ? 950.0 : stop.plannedArrivalSeconds;
				stop.plannedDepartureSeconds = stop.stationId == "B" ? 1000.0 : 660.0;
			}
		}
	}
	if (spec.closureLift) {
		SceneModel& scene = loaded.scene;
		useKilometreBlocks(scene);
		for (const auto& [id, km] : {std::pair<std::string, int>{"M", 9}, {"N", 10}, {"E", 12}})
			addKilometreStation(scene, id, km);
		addKilometreRoute(scene, "routeLead", 0, 10);
		addKilometreRoute(scene, "routeFollow", 0, 12);
		addKilometreRoute(scene, "routeOppose", 16, 0);
		// When Oppose dwells, Lead stands at M with its rear six sections into the restriction, so the sections that its own
		// signalling releases do not reach the entry.
		addPlainService(scene, "Lead", "routeLead", 60.0, {{"A", -1.0, 120.0}, {"M", 360.0, 700.0}, {"N", 760.0, -1.0}});
		addPlainService(scene, "Follow", "routeFollow", 500.0, {{"A", -1.0, 510.0}, {"E", 1000.0, -1.0}});
		addPlainService(scene, "Oppose", "routeOppose", 260.0, {{"C", -1.0, 270.0}, {"E", 460.0, 900.0}, {"A", 1300.0, -1.0}});
		scene.settings.durationSeconds = 2000.0;
	}
	if (spec.loopCross)
		addLoopLine(loaded.scene);
	if (spec.convoy)
		addConvoy(loaded.scene);
	if (spec.passengers == "live-missed" || spec.passengers == "hold-connection" || spec.passengers == "hold-feeder-only"
		|| spec.passengers == "hold-late-threshold" || spec.passengers == "hold-weighted")
		loaded.scene.scenarios[0].incidents.push_back({"hold-q1", IncidentType::TrainBreakdown, "Q1", 250.0, 738.0});
	if (spec.passengers == "hold-late-feeder")
		loaded.scene.scenarios[0].incidents.push_back({"hold-q1", IncidentType::TrainBreakdown, "Q1", 250.0, 800.0});
	if (spec.passengers == "hold-late-train")
		loaded.scene.scenarios[0].incidents.push_back({"hold-q1", IncidentType::TrainBreakdown, "Q1", 250.0, 784.0});
	// The passengers with no route leave at once in live-noroute, which keeps the output of the runs before they could wait, and
	// wait 300 s in noroute-wait.
	if (spec.passengers == "live-noroute")
		loaded.scene.settings.passengerNoRouteWaitSeconds = 0;
	if (spec.passengers == "noroute-wait")
		loaded.scene.settings.passengerNoRouteWaitSeconds = 300;
	// The limit starts and ends while Q1 runs from A to P.
	if (spec.passengers == "noroute-opens") {
		SceneIncident slow{"slow-q1", IncidentType::TrainBreakdown, "Q1", 100.0, 250.0};
		slow.hasReducedSpeed = true;
		slow.reducedSpeedKmh = 10.0;
		loaded.scene.scenarios[0].incidents.push_back(slow);
	}
	// Q1 stands at P from 220 s, so the hold starts while it stands there.
	if (spec.passengers == "live-breakdown")
		loaded.scene.scenarios[0].incidents.push_back({"hold-q1", IncidentType::TrainBreakdown, "Q1", 250.0, 1300.0});
	if (spec.passengers == "live-late")
		loaded.scene.scenarios[0].incidents.push_back({"hold-q1", IncidentType::TrainBreakdown, "Q1", 250.0, 790.0});
	if (spec.passengers == "live-slowed" || spec.passengers == "live-onboard") {
		SceneIncident slow{"slow-q1", IncidentType::TrainBreakdown, "Q1", spec.passengers == "live-onboard" ? 470.0 : 130.0, 0.0};
		slow.hasReducedSpeed = true;
		slow.reducedSpeedKmh = 40.0;
		loaded.scene.scenarios[0].incidents.push_back(slow);
	}
	// These holds start while Q1 stands at a stop.
	if (spec.passengers == "breakdown-wait")
		loaded.scene.scenarios[0].incidents.push_back({"hold-q1", IncidentType::TrainBreakdown, "Q1", 400.0, 800.0});
	if (spec.passengers == "breakdown-terminate") {
		SceneIncident hold{"end-q1", IncidentType::TrainBreakdown, "Q1", 700.0, 1100.0};
		hold.terminateAtDestination = true;
		loaded.scene.scenarios[0].incidents.push_back(hold);
	}
	// The failure on 1-B0 stops Q3 and Q4 at 2 km, before P. The sf-passed-station cases cover a train stopped at P itself.
	if (spec.passengers == "signal-failure-change")
		loaded.scene.scenarios[0].incidents.push_back({"fail-1", IncidentType::SignalFailure, "1-B0", 560.0, 860.0});
	if (spec.name.find("stub-breakdown-") == 0)
		loaded.scene.scenarios[0].incidents.push_back({"hold-owner", IncidentType::TrainBreakdown, "U1", 60.0, 120.0});
	if (spec.passedStation) {
		addStationP(loaded.scene);
		loaded.scene.scenarios[0].incidents.push_back({"inc.passed", IncidentType::SignalFailure, "2-B0", 150.0, 500.0});
	}
	if (spec.otherPlatform) {
		for (SceneStation& station : loaded.scene.stations)
			if (station.id == "B")
				station.platforms.push_back({"Platform_4", {"B0.node.4"}});
		loaded.scene.scenarios[0].incidents.push_back({"inc.other", IncidentType::SignalFailure, "3-B0", 150.0, 500.0});
	}
	if (spec.name.find("breakdown-line-speed-") == 0)
		loaded.scene.scenarios[0].incidents.push_back({"stop-f1", IncidentType::TrainBreakdown, "F1", 240.0, 600.0});
	if (spec.name == "breakdown-pass-station-level-0")
		loaded.scene.scenarios[0].incidents.push_back({"stop-e1", IncidentType::TrainBreakdown, "E1", 300.0, 600.0});
	if (spec.name == "breakdown-stop-approach-level-0")
		loaded.scene.scenarios[0].incidents.push_back({"stop-f1", IncidentType::TrainBreakdown, "F1", 320.0, 700.0});
	if (spec.name.find("cancel-from-b-level-") == 0)
		loaded.scene.scenarios[0].measures.push_back({"cancel-f1", MeasureType::CancelService, "F1", false, 1, 200.0, "B"});
	if (spec.name == "vc-end-at-b-level-4")
		loaded.scene.scenarios[0].measures.push_back({"end-f1", MeasureType::CancelService, "F1", false, 1, 420.0, "B"});
	if (spec.name == "cancel-before-entry-level-0")
		loaded.scene.scenarios[0].measures.push_back({"cancel-f1", MeasureType::CancelService, "F1", false, 1, 30.0, ""});
	if (spec.name.find("closure-past-run-end-") == 0) {
		loaded.scene.scenarios[0].measures.push_back({"end-f1", MeasureType::CancelService, "F1", false, 1, 30.0, "B"});
		SceneIncident closure;
		closure.id = "close-mid";
		closure.type = IncidentType::TrackClosure;
		closure.sections = {"4-B0", "5-B0"};
		closure.startSeconds = 90.0;
		closure.endSeconds = kClosurePastRunEndSeconds;
		closure.hasEndSeconds = true;
		loaded.scene.scenarios[0].incidents.push_back(closure);
	}
	// The closure of track-closure-at-b and closure-at-b starts before F1 or Q1 brakes for B, where its first section starts.
	if (spec.name.find("track-closure-") == 0 || spec.passengers == "closure-at-b") {
		SceneIncident closure;
		closure.id = "close-mid";
		closure.type = IncidentType::TrackClosure;
		closure.sections = {"4-B0", "5-B0"};
		closure.startSeconds = 400.0;
		closure.endSeconds = 1000.0;
		if (spec.name.find("track-closure-at-b-") == 0) {
			closure.startSeconds = 200.0;
			closure.endSeconds = 800.0;
		} else if (spec.passengers == "closure-at-b") {
			closure.startSeconds = 500.0;
		}
		closure.hasEndSeconds = true;
		loaded.scene.scenarios[0].incidents.push_back(closure);
	}
	if (spec.name == "speed-restriction-level-0") {
		SceneIncident restriction;
		restriction.id = "slow-mid";
		restriction.type = IncidentType::SpeedRestriction;
		restriction.sections = {"4-B0", "5-B0"};
		restriction.startSeconds = 0.0;
		restriction.endSeconds = 1500.0;
		restriction.hasEndSeconds = true;
		restriction.maxSpeedKmh = 40.0;
		loaded.scene.scenarios[0].incidents.push_back(restriction);
	}
	if (spec.passengers == "cancel-from-b")
		loaded.scene.scenarios[0].measures.push_back({"cancel-q1", MeasureType::CancelService, "Q1", false, 1, 500.0, "B"});
	if (spec.passengers == "cancel-complete")
		loaded.scene.scenarios[0].measures.push_back({"cancel-q1", MeasureType::CancelService, "Q1", true, 1, 300.0, ""});
	// The timetable variant q1-off replaces Q1 and runs no service of its own, so the switch to it suspends Q1, which leaves A at
	// 120 s, in the window from 100 s to 200 s.
	if (spec.passengers == "switch-suspended") {
		loaded.scene.timetables.push_back({"q1-off", "Without Q1", {"Q1"}});
		loaded.scene.scenarios[0].timetableSwitches.push_back({"switch-q1", "q1-off", 100.0, 200.0});
	}
	// The timetable variant q1-early replaces Q1 by QV (addPassengerSet), which leaves A at 100 s, at the start of the window of
	// switch-q1 from 100 s to 200 s. "switch-announce" announces the switch at 40 s, before Q1 is
	// due to enter, "switch-announce-start" at its start and "switch-announce-default" leaves announce_seconds out.
	if (spec.passengers.rfind("switch-announce", 0) == 0) {
		loaded.scene.timetables.push_back({"q1-early", "Q1 earlier", {"Q1"}});
		SceneTimetableSwitch timetableSwitch{"switch-q1", "q1-early", 100.0, 200.0};
		if (spec.passengers == "switch-announce")
			timetableSwitch.announceSeconds = 40.0;
		else if (spec.passengers == "switch-announce-start")
			timetableSwitch.announceSeconds = 100.0;
		loaded.scene.scenarios[0].timetableSwitches.push_back(timetableSwitch);
	}
	if (spec.name.find("vc-breakdown-hold-") == 0)
		loaded.scene.scenarios[0].incidents.push_back({"hold-f1", IncidentType::TrainBreakdown, "F1", 420.0, 540.0});
	if (spec.name.find("vc-downhill-hold-") == 0)
		loaded.scene.scenarios[0].incidents.push_back({"hold-f1", IncidentType::TrainBreakdown, "F1", 266.0, 326.0});
	if (spec.name.find("vc-breakdown-slow-") == 0 || (spec.safetyMarginKind != kDefaultSafetyMarginKind && !spec.convoy)
		|| spec.followerDecelerationMs2 > 0.0) {
		SceneIncident slow{"slow-f1", IncidentType::TrainBreakdown, "F1", 420.0, 600.0};
		slow.hasReducedSpeed = true;
		slow.reducedSpeedKmh = 40.0;
		loaded.scene.scenarios[0].incidents.push_back(slow);
	}
	if (spec.name.find("vc-signal-failure-") == 0)
		loaded.scene.scenarios[0].incidents.push_back({"fail-5", IncidentType::SignalFailure, "5-B0", 420.0, 600.0});
	if (spec.name.find("vc-track-closure-") == 0 || spec.name.find("vc-speed-restriction-") == 0) {
		SceneIncident disruption;
		disruption.id = "disrupt-5";
		disruption.type = spec.name.find("vc-track-closure-") == 0 ? IncidentType::TrackClosure : IncidentType::SpeedRestriction;
		disruption.sections = {"5-B0"};
		disruption.startSeconds = 420.0;
		// vc-track-closure-forever-level-4 closes the section until after the end of the run at 1500 s.
		disruption.endSeconds = spec.name.find("-forever-") != std::string::npos ? 3600.0
			: disruption.type == IncidentType::TrackClosure						 ? 600.0
																				 : 650.0;
		disruption.hasEndSeconds = true;
		if (disruption.type == IncidentType::SpeedRestriction)
			disruption.maxSpeedKmh = 40.0;
		loaded.scene.scenarios[0].incidents.push_back(disruption);
	}
	if (spec.name == "vc-weak-follower-level-4")
		loaded.scene.scenarios[0].incidents.push_back({"hold-f1", IncidentType::TrainBreakdown, "F1", 420.0, 540.0});
	if (spec.name == "vc-breakdown-end-at-b-level-4") {
		SceneIncident end{"end-f1", IncidentType::TrainBreakdown, "F1", 420.0, 700.0};
		end.endAtStation = kEndAtNextStation;
		loaded.scene.scenarios[0].incidents.push_back(end);
	}
	if (spec.name == "vc-follower-ends-at-b-level-4" || spec.name == "vc-border-4-0-4-stop-b")
		for (SceneService& service : loaded.scene.services)
			if (service.id == "F1")
				service.stops.erase(std::remove_if(service.stops.begin(), service.stops.end(), [](const SceneStop& stop) {
					return stop.stationId == "B";
				}),
					service.stops.end());
	if (spec.name == "vc-follower-ends-at-b-level-4")
		loaded.scene.scenarios[0].measures.push_back({"end-f2", MeasureType::CancelService, "F2", false, 1, 420.0, "B"});
	// F2 ends its dwell of 60 s at B, without its planned times there, while a breakdown from 500 s to 650 s holds F1 in the level 0
	// block beyond.
	if (spec.name == "vc-border-4-0-4-stop-b") {
		for (SceneService& service : loaded.scene.services)
			for (SceneStop& stop : service.stops)
				if (service.id == "F2" && stop.stationId == "B")
					stop.hasPlannedArrival = stop.hasPlannedDeparture = false;
		loaded.scene.scenarios[0].incidents.push_back({"hold-f1", IncidentType::TrainBreakdown, "F1", 500.0, 650.0});
	}
	if (spec.name == "breakdown-end-at-b-level-0") {
		SceneIncident end{"end-f1", IncidentType::TrainBreakdown, "F1", 200.0, 700.0};
		end.endAtStation = kEndAtNextStation;
		loaded.scene.scenarios[0].incidents.push_back(end);
	}
	if (spec.passengers == "breakdown-end-at-b") {
		SceneIncident end{"end-q1", IncidentType::TrainBreakdown, "Q1", 500.0, 1100.0};
		end.hasReducedSpeed = true;
		end.reducedSpeedKmh = 40.0;
		end.endAtStation = kEndAtNextStation;
		loaded.scene.scenarios[0].incidents.push_back(end);
	}
	if (spec.name == "breakdown-end-repeat-level-0") {
		for (SceneService& service : loaded.scene.services)
			if (service.id == "F1") {
				service.hasRepeat = true;
				service.headwaySeconds = 350.0;
				service.hasRepeatCount = true;
				service.repeatCount = 3;
			}
		loaded.scene.scenarios[0].incidents.push_back({"end-all", IncidentType::TrainBreakdown, "F1", 200.0, 700.0});
		loaded.scene.scenarios[0].incidents.back().endAtStation = kEndAtNextStation;
	}
	if (spec.name == "breakdown-end-before-zone-level-0") {
		SceneRoute route;
		route.id = "routeCB";
		route.blocks = {"7-B0", "6-B0", "5-B0", "4-B0"};
		loaded.scene.routes.push_back(route);
		SceneService r1;
		r1.id = r1.operatingCode = "R1";
		r1.composition = "SLT_Sprinter";
		r1.route = route.id;
		r1.hasEntryTime = true;
		r1.entryTimeSeconds = 800.0;
		SceneStop c;
		c.stationId = "C";
		c.platformId = "C.platform.1";
		c.hasPlannedDeparture = true;
		c.plannedDepartureSeconds = 810.0;
		SceneStop b;
		b.stationId = "B";
		b.platformId = "B.platform.1";
		b.hasPlannedArrival = true;
		b.plannedArrivalSeconds = 1100.0;
		r1.stops = {c, b};
		for (SceneService& service : loaded.scene.services)
			if (service.id == "R1")
				service = r1;
		loaded.scene.scenarios[0].incidents.push_back({"end-f1", IncidentType::TrainBreakdown, "F1", 200.0, 1300.0});
		loaded.scene.scenarios[0].incidents.back().endAtStation = kEndAtNextStation;
	}
	if (isDwellControlSet(spec.passengers))
		loaded.scene.scenarios[0].incidents.push_back({"hold-d1", IncidentType::TrainBreakdown, "D1", 230.0, 370.0});
	if (spec.singleTrack && !spec.loopCross)
		loaded.scene.singleTrackRestrictions = {{spec.restriction[0], spec.restriction[1], spec.restriction[2], spec.restriction[3]}};
	if (!spec.passengers.empty())
		addPassengerSet(loaded.scene, spec.passengers);
	if (!isMassSet(spec.passengers))
		loaded.scene.settings.passengerMassKg = 0.0;
	loaded.scene.settings.passengerTransferPenaltySeconds = spec.transferPenaltySeconds;
	loaded.scene.settings.passengerCrowdingWeight = spec.crowdingWeight;
	if (!spec.virtualCouplingServices.empty())
		loaded.scene.settings.virtualCouplingServices = spec.virtualCouplingServices;
	loaded.scene.settings.safetyMarginKind = spec.replaceWithDynamicMargin ? "dynamic" : spec.safetyMarginKind;
	loaded.scene.settings.safetyMarginTimeGapSeconds = spec.timeGapSeconds;
	loaded.scene.settings.safetyMarginDelaySeconds = spec.delaySeconds;
	if (spec.followerDecelerationMs2 > 0.0 || spec.followerTractionShare < 1.0) {
		SceneTrainUnit unit = loaded.scene.trainUnits.front();
		unit.id = "followerUnit";
		if (spec.followerDecelerationMs2 > 0.0)
			unit.physical.max_deceleration_ms2 = spec.followerDecelerationMs2;
		for (std::array<double, 5>& row : unit.tractionCurve)
			for (std::size_t coefficient = 2; coefficient < row.size(); ++coefficient)
				row[coefficient] *= spec.followerTractionShare;
		loaded.scene.trainUnits.push_back(unit);
		loaded.scene.compositions.push_back({"followerComposition", {"followerUnit"}});
		for (SceneService& service : loaded.scene.services)
			if (service.id == "F2")
				service.composition = "followerComposition";
	}
	SceneRunSelection selection;
	for (const std::string& service : spec.services)
		selection.insert({service, 1});
	if (spec.name == "breakdown-end-repeat-level-0")
		for (int occurrence = 2; occurrence <= 3; ++occurrence)
			selection.insert({"F1", occurrence});
	if (spec.turnaround == "occurrences")
		for (const std::string& service : spec.services)
			selection.insert({service, 2});

	std::unique_ptr<QTemporaryDir> temporaryDir;
	std::string outputDir = keptOutputDir;
	if (outputDir.empty()) {
		temporaryDir = std::make_unique<QTemporaryDir>();
		if (!temporaryDir->isValid()) {
			outcome.error = "cannot create a temporary output directory\n";
			return outcome;
		}
		outputDir = temporaryDir->path().toStdString();
	}
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = spec.paxGui;
	// --repeat-files compares every file of the kept folders, so these runs write the detailed files too.
	initial_variables.exportDetailedTrajectories = !keptOutputDir.empty();
	initial_variables.OutputMainFolder = outputDir;
	initial_variables.InputMainFolder.clear();
	initial_variables.signallingLevelOverride = spec.signallingLevelOverride;

	CoutSilencer silencer;
	const std::vector<SceneDiagnostic> diagnostics =
		simulation.prepareScene(loaded.scene, spec.scenario, selection);
	if (hasErrors(diagnostics)) {
		for (const SceneDiagnostic& diagnostic : diagnostics)
			outcome.error += toDisplayText(diagnostic) + "\n";
		return outcome;
	}
	if (timestep != 1.0) {
		outcome.error = "the harness indexes trajectories by whole seconds; timestep is " + formatReal(timestep) + "\n";
		return outcome;
	}

	if (!spec.passengers.empty() && initial_variables.startingSimulationTime != kPassengerBaseTime) {
		outcome.error = "passenger windows require a base time of 07:00:00\n";
		return outcome;
	}
	if (spec.capacity > 0)
		for (int i = 0; i < simulation.run().numTrains; ++i)
			simulation.mutableRun().trains[i].MAX_OnBoard_Passengers = spec.capacity;

	std::vector<int> routesInUse;
	for (int i = 0; i < simulation.run().numTrains; ++i) {
		const int routeIndex = simulation.run().trains[i].indexOfRoute;
		if (routeIndex >= 0 && routeIndex < simulation.run().infra.numRoutes
			&& std::find(routesInUse.begin(), routesInUse.end(), routeIndex) == routesInUse.end())
			routesInUse.push_back(routeIndex);
	}
	std::sort(routesInUse.begin(), routesInUse.end());

	std::set<int> boundarySteps;
	for (const SimulationIncident& incident : simulation.run().incidents) {
		boundarySteps.insert(static_cast<int>(incident.startSeconds) - 1);
		boundarySteps.insert(static_cast<int>(incident.startSeconds));
		if (incident.hasEndSeconds) {
			boundarySteps.insert(static_cast<int>(incident.endSeconds));
			boundarySteps.insert(static_cast<int>(incident.endSeconds) + 1);
		}
	}

	PassengerTrace passengers;
	StepRecorder recorder(routesInUse, boundarySteps, spec.passengers.empty() ? nullptr : &passengers);
	bool coupledBeforeDwell = false, observedServiceDwell = false, observedLeaderExit = false;
	int followsDwellingAt = -1, followsExitedAt = -1;
	const bool bothServicesSelected = std::all_of(spec.services.begin(), spec.services.end(), [&](const std::string& service) {
		return std::find(spec.virtualCouplingServices.begin(), spec.virtualCouplingServices.end(), service) != spec.virtualCouplingServices.end();
	});
	bool selectedPairCoupled = false;
	// The state of F2 at the end of the step before the one in which each record of SimulationRun::appliedMeasures appeared, and at
	// the end of that step, in the order of the records: "free", or "coupled:" or "unintentional:" and the leader. A measure that
	// holds a train in the next step is recorded in this step.
	struct FollowerAtMeasure {
		int step = 0;
		std::string before;
		std::string after;
	};
	std::vector<FollowerAtMeasure> followerAtMeasures;
	std::string followerState = "free";
	std::string ineligibleCoupling;
	std::string misplacedSwitchLock;
	int reservationStep = -1;
	bool movingTie = false;
	int reservationDirection = 0, movingApproaches = 0;
	std::vector<double> approachSpeeds;
	std::string handoverProblem;
	int standbyFormedAt = -1;
	std::string dormantProblem;
	// The cases with an area at level 3 or 4, or run at level 4 by the override, check the invariants of the moving block levels.
	// So do the splits and joins at every level, for which the checker knows the exceptions.
	const bool movingBlock = isMovingBlockLevel(spec.level) || isMovingBlockLevel(spec.secondLevel)
		|| spec.signallingLevelOverride == SignallingLevelOverride::Level3To4 || !spec.splitJoin.empty() || !spec.standbyShortTurn.empty();
	VirtualCouplingInvariants movingBlockInvariants;
	QObject::connect(&simulation, &DispatchController::snapshotAvailable, &recorder, [&]() {
		recorder.onSnapshotAvailable();
		if (checkInvariants && movingBlock)
			movingBlockInvariants.check(simulation.run(), recorder.callbacks() - 1);
		if (!spec.standbyShortTurn.empty()) {
			const SimulationRun& run = simulation.run();
			const Train* returning = run.trainNamed("TS-1");
			if (returning != nullptr && !returning->dormant() && standbyFormedAt < 0)
				standbyFormedAt = recorder.callbacks() - 1;
			// A dormant TS holds nothing. It has not entered, so it occupies no section, locks no switch and reports no position
			// (every step skips a train with CanEnter false); it has no movement authority and takes no part in single-track
			// locking. TS is the only train of the case that runs from B to A, so a zone held in that direction would be its.
			if (checkInvariants && returning != nullptr && returning->dormant() && dormantProblem.empty()) {
				if (returning->CanEnter || returning->earliestActiveTrajectoryIndex >= 0)
					dormantProblem = "dormant TS entered or has a position sample";
				for (const MovementAuthority& authority : run.etcsMa)
					if (authority.TrainInfo.trainDescription == returning->trainDescription)
						dormantProblem = "dormant TS has a movement authority";
				for (const auto& reservations : run.infra.singleTrackReservations)
					for (const SingleTrackReservation& reservation : reservations)
						if (reservation.trainDescription == returning->trainDescription)
							dormantProblem = "dormant TS reserves a single-track zone";
				if (std::find(run.infra.singleTrackHeld.begin(), run.infra.singleTrackHeld.end(), -1) != run.infra.singleTrackHeld.end())
					dormantProblem = "dormant TS holds a single-track zone";
				if (!dormantProblem.empty())
					dormantProblem += " at step " + std::to_string(recorder.callbacks() - 1);
			}
		}
		if (!spec.virtualCouplingServices.empty())
			for (int i = 0; i < simulation.run().numTrains; ++i) {
				const Train& train = simulation.run().trains[i];
				if (!bothServicesSelected && ineligibleCoupling.empty()
					&& (train.IsTrainCoupling || train.IsTrainInFollowingMode || train.IsInUnintentionalDecoupling))
					ineligibleCoupling = train.trainDescription + " enters virtual coupling with an unselected service at t="
						+ std::to_string(recorder.callbacks() - 1);
				selectedPairCoupled = selectedPairCoupled || (train.trainDescription == "F2-1" && train.IsTrainInFollowingMode
					&& train.LeadingTrainInFollowingMode == "F1-1");
			}
		// A train that runs over the diverging switch locks it at the switch, on both blocks.
		if (spec.split || spec.merge || spec.opposingSwitch || spec.opposingBranch)
			for (const MovementAuthority& authority : simulation.run().etcsMa)
				if (authority.type == AuthorityKind::DivergingSwitchOccupied && misplacedSwitchLock.empty()
					&& std::abs(authority.AbsPosEoA - kSwitchKm * 1000) > 0.001 && std::abs(authority.AbsPosEoA - kBranchKm * 1000) > 0.001)
					misplacedSwitchLock = authority.TrainInfo.trainDescription + " locks the switch at x=" + formatReal(authority.AbsPosEoA) + " on "
						+ authority.BSID + " at t=" + std::to_string(recorder.callbacks() - 1);
		if (spec.serviceLifecycle) {
			const Train* leader = nullptr;
			const Train* follower = nullptr;
			for (int i = 0; i < simulation.run().numTrains; ++i) {
				const Train& train = simulation.run().trains[i];
				if (train.trainDescription == "F1-1")
					leader = &train;
				if (train.trainDescription == "F2-1")
					follower = &train;
			}
			if (leader && follower && follower->CanEnter && !follower->OutOfSimulation) {
				const int step = recorder.callbacks() - 1;
				const bool following = follower->IsTrainInFollowingMode && follower->LeadingTrainInFollowingMode == leader->trainDescription;
				const bool dwelling = leader->dwellsAtServiceStop(step);
				coupledBeforeDwell = coupledBeforeDwell || (following && !observedServiceDwell && leader->instant_train_speed[step] > 0.001);
				observedServiceDwell = observedServiceDwell || dwelling;
				observedLeaderExit = observedLeaderExit || leader->OutOfSimulation;
				if (following && dwelling && followsDwellingAt < 0)
					followsDwellingAt = step;
				if (following && leader->OutOfSimulation && followsExitedAt < 0)
					followsExitedAt = step;
			}
		}
		if (const Train* follower = simulation.run().trainNamed("F2-1"); follower && !spec.coupledHold.empty()) {
			const std::string state = !follower->IsTrainInFollowingMode ? std::string("free")
				: (follower->IsInUnintentionalDecoupling ? "unintentional:" : "coupled:") + follower->LeadingTrainInFollowingMode;
			while (followerAtMeasures.size() < simulation.run().appliedMeasures.size())
				followerAtMeasures.push_back({recorder.callbacks() - 1, followerState, state});
			followerState = state;
		}
		if (checkInvariants && handoverProblem.empty())
			handoverProblem = handoverGap(simulation.run(), recorder.callbacks() - 1);
		if (!spec.runningConflict || reservationStep >= 0 || simulation.run().infra.singleTrackHeld.empty()
			|| simulation.run().infra.singleTrackHeld[0] == 0)
			return;
		reservationStep = recorder.callbacks() - 1;
		reservationDirection = simulation.run().infra.singleTrackHeld[0];
		int movingRequests = 0;
		for (Train& train : simulation.mutableRun().trains) {
			if (train.trainDescription != (spec.runningThrough ? "F1-1" : "S1-1") && train.trainDescription != "R1-1")
				continue;
			Route& route = simulation.mutableRun().infra.routes[train.indexOfRoute];
			const double head = train.instant_spatial_position[reservationStep];
			const double speed = train.instant_train_speed[reservationStep];
			if (train.CanEnter && speed > 0 && head < 4000.0) {
				++movingApproaches;
				approachSpeeds.push_back(speed);
			}
			if (train.CanEnter && speed > 0 && head < 4000.0
				&& train.needsSingleTrackReservation(head, speed, 4000.0, route.sequence_of_block_sections.data(), route.N_Block_Sections))
				++movingRequests;
		}
		movingTie = movingRequests == 2; }, Qt::DirectConnection);
	const int horizon = static_cast<int>(initial_variables.times);
	simulation.runSimulation();
	QObject::disconnect(&simulation, &DispatchController::snapshotAvailable, &recorder, nullptr);
	outcome.steps = recorder.callbacks();
	if (recorder.callbacks() != horizon) {
		outcome.error = "expected " + std::to_string(horizon) + " step notifications, got "
			+ std::to_string(recorder.callbacks()) + "\n";
		return outcome;
	}

	if (checkInvariants && !spec.shortTurn.empty()) {
		if (const std::string problem = shortTurnProblem(simulation.run(), spec.shortTurn); !problem.empty()) {
			outcome.error = "short turn: " + problem + "\n";
			return outcome;
		}
	}
	if (checkInvariants && spec.turnaround == "switch") {
		if (const std::string problem = suspendedTurnaroundProblem(simulation.run()); !problem.empty()) {
			outcome.error = "suspended turnaround: " + problem + "\n";
			return outcome;
		}
	}
	if (!handoverProblem.empty()) {
		outcome.error = "the train of a rolling stock handover left its station free: " + handoverProblem + "\n";
		return outcome;
	}
	if (checkInvariants && !spec.standbyShortTurn.empty()) {
		const std::string problem = standbyShortTurnProblem(simulation.run(), spec.standbyShortTurn, standbyFormedAt);
		if (!dormantProblem.empty() || !problem.empty()) {
			outcome.error = "standby short turn: " + (dormantProblem.empty() ? problem : dormantProblem) + "\n";
			return outcome;
		}
	}
	if (!recorder.signalChecker().problems().empty()) {
		outcome.error = "the signal states of the snapshot differ from the route sections:\n";
		for (const std::string& problem : recorder.signalChecker().problems())
			outcome.error += "  " + problem + "\n";
		return outcome;
	}

	Observation& obs = outcome.observation;
	auto add = [&obs](const std::string& key, std::vector<Field> fields = {}) {
		obs.push_back({key, std::move(fields)});
	};

	add("run", {integerField("steps", horizon), integerField("trains", simulation.run().numTrains)});
	if (!spec.standbyShortTurn.empty())
		add("standby TS-1", {textField("formed_at", standbyFormedAt < 0 ? "never" : std::to_string(standbyFormedAt))});
	if (spec.runningConflict) {
		add("reservation", {integerField("first_step", reservationStep), integerField("moving_tie", movingTie), integerField("direction", reservationDirection)});
		if (checkInvariants && (spec.name.find("running-forward-first-") == 0 || spec.name.find("running-reverse-first-") == 0)
			&& (reservationDirection != (spec.name.find("running-forward-first-") == 0 ? 1 : -1)
				|| movingApproaches != 2 || std::abs(approachSpeeds[0] - approachSpeeds[1]) < 0.001)) {
			outcome.error = "asymmetric moving approaches did not retain their requesting direction\n";
			return outcome;
		}
		if (checkInvariants && spec.name.find("running-tie-") == 0 && !movingTie) {
			outcome.error = "opposing entry requests did not coincide while both trains were moving\n";
			return outcome;
		}
	}

	std::vector<const Train*> trains;
	for (int i = 0; i < simulation.run().numTrains; ++i)
		trains.push_back(&simulation.run().trains[i]);
	const std::vector<TrainTrack> tracks = collectTracks();

	for (const TrainTrack& track : tracks) {
		const std::string prefix = "train " + track.name;
		if (track.first > track.last) {
			add(prefix + " active", {textField("", "never")});
			continue;
		}
		const auto& x = *track.position;
		const auto& v = *track.speed;
		add(prefix + " active", {integerField("start", track.first), integerField("end", track.last)});
		std::vector<int> sampleSteps;
		for (int t = track.first; t <= track.last; t += 60)
			sampleSteps.push_back(t);
		if (sampleSteps.back() != track.last)
			sampleSteps.push_back(track.last);
		for (int t : sampleSteps)
			add(prefix + " sample", {integerField("t", t), realField("x", x[t]), realField("v", v[t])});
		for (const Stop& stop : findStops(track)) {
			add(prefix + " stop",
				{integerField("t_first", stop.first), integerField("t_last", stop.last), realField("x", stop.position),
					integerField("dwell", stop.last - stop.first)});
			int t = stop.first;
			while (t > track.first && v[t - 1] > v[t] + 1e-9)
				--t;
			if (t != stop.first)
				add(prefix + " braking", {integerField("t", t), realField("x", x[t]), realField("v", v[t]), integerField("stop_t", stop.first)});
		}
	}

	const std::vector<Separation> separations = measureSeparations(tracks, spec);
	for (const Separation& separation : separations) {
		const std::string key = "separation " + separation.leader + ">" + separation.follower;
		if (separation.overlap)
			add(key, {integerField("min_gap_t", separation.step), realField("min_gap", separation.gap)});
		else
			add(key, {textField("", "never_together")});
	}

	for (const StepRecorder::RouteCodes& route : recorder.routes()) {
		for (size_t b = 0; b < route.sectionIds.size(); ++b) {
			Line line;
			line.key = "aspect " + simulation.run().infra.routes[route.routeIndex].ID + " " + route.sectionIds[b];
			for (const auto& change : route.changes[b]) {
				Field field;
				field.kind = Field::Kind::Text;
				const double code = change.second;
				field.text = std::to_string(change.first) + ":"
					+ (code == std::floor(code) ? std::to_string(static_cast<long long>(code)) : formatReal(code));
				line.fields.push_back(field);
			}
			obs.push_back(std::move(line));
			if (leavesClearAndReturns(route.changes[b]))
				++outcome.aspectCycles;
		}
	}

	const std::vector<TimetableResultRow> rows = buildTimetableResults(trains);
	for (const TimetableResultRow& row : rows)
		add("result " + row.trainId + " " + row.stationId,
			{resultField("planned_arr", row.plannedArrivalSeconds),
				resultField("planned_dep", row.plannedDepartureSeconds),
				resultField("sim_arr", row.simulatedArrivalSeconds),
				resultField("sim_dep", row.simulatedDepartureSeconds),
				resultField("arr_delay", row.arrivalDelaySeconds),
				resultField("dep_delay", row.departureDelaySeconds)});

	if (isDwellControlSet(spec.passengers)) {
		std::vector<double> gaps;
		for (size_t i = 1; i < trains.size(); ++i)
			gaps.push_back(trains[i]->StationDepartures[2] - trains[i - 1]->StationDepartures[2]);
		const auto bounds = std::minmax_element(gaps.begin(), gaps.end());
		// The departures from B: the spread of the headways, and the delays, travel times and refusals of the passengers. The
		// delay of a journey that was planned again counts from its new plan, so the travel time from appearance to arrival
		// compares the runs better.
		const PassengerRunSummary paxSummary = summarisePassengerRun(simulation.run());
		double travelSum = 0.0;
		int travelCount = 0;
		for (const Passenger& p : simulation.run().passengers)
			for (const Journey& j : p.Journeys)
				if (j.IsJourneyCompleted) {
					travelSum += j.Actual_Arrival_Time - j.Actual_Departure_Time;
					++travelCount;
				}
		add("departures B",
			{realField("min_gap", *bounds.first), realField("max_gap", *bounds.second), realField("spread", *bounds.second - *bounds.first),
				realField("mean_passenger_delay", paxSummary.meanDelaySeconds),
				realField("mean_travel", travelCount > 0 ? travelSum / travelCount : 0.0), integerField("completed", paxSummary.completedJourneys),
				integerField("refusals", paxSummary.leftBehindEvents), integerField("refused_passengers", paxSummary.refusedPassengers)});
	}
	const RunResults results = buildRunResults(trains, timestep);
	if (checkInvariants && !spec.standbyShortTurn.empty() && standbyFormedAt < 0
		&& (std::any_of(rows.begin(), rows.end(), [](const TimetableResultRow& row) { return row.trainId == "TS-1"; }) || std::any_of(results.trains.begin(), results.trains.end(), [](const TrainRunResult& result) { return result.trainId == "TS-1"; }))) {
		outcome.error = "unused standby TS has a timetable or run result\n";
		return outcome;
	}
	for (const TrainRunResult& result : results.trains)
		add("run_result " + result.trainId,
			{resultField("start", result.startSeconds), resultField("end", result.endSeconds),
				resultField("travel", result.travelSeconds)});
	add("network",
		{resultField("start", results.networkStartSeconds), resultField("end", results.networkEndSeconds),
			resultField("travel", results.networkTravelSeconds)});

	for (const Train* train : trains) {
		const std::string prefix = "train " + train->trainDescription;
		add(prefix + " direct_incident",
			{integerField("count", static_cast<long long>(train->directIncidentIds.size())),
				textField("ids", joinSet(train->directIncidentIds)), realField("first_time", train->firstDirectIncidentTime),
				realField("first_location", train->firstDirectIncidentLocation)});
		// Only a train that a breakdown asks to end its run at its destination has this line.
		if (train->destinationTerminationRequested)
			add(prefix + " destination_termination", {integerField("terminated", train->destinationTerminated ? 1 : 0)});
		const int blockTimes = std::min(train->N_BlockSections, 1000);
		add("blocktime " + train->trainDescription, {integerField("n", blockTimes), integerField("complete", train->N_BlockTimeComplete)});
		for (int b = 0; b < blockTimes; ++b) {
			const BlockingTimes& block = train->BlockTime[b];
			add("blocktime " + train->trainDescription + " " + block.BlockID,
				{integerField("level", block.SignallingLevel), integerField("complete", block.IsComplete ? 1 : 0),
					realField("start_occ", block.StartOccTime), realField("end_occ", block.EndOccTime),
					realField("start_run", block.StartRunTime), realField("end_run", block.EndRunTime),
					realField("end_clear", block.EndClearTime)});
		}
	}
	if (spec.capacityLines) {
		const Observation capacity = capacityObservation(trains);
		obs.insert(obs.end(), capacity.begin(), capacity.end());
	}
	if (spec.delayLines) {
		const Observation delays = delayObservation("", rows, results);
		obs.insert(obs.end(), delays.begin(), delays.end());
	}
	if (spec.couplingLines) {
		const SimulationRun& run = simulation.run();
		const std::size_t notices = std::min({run.vcMsgTimestep.size(), run.vcMsgTrain.size(), run.vcMsgText.size()});
		for (std::size_t i = 0; i < notices; ++i) {
			std::string text = run.vcMsgText[i];
			std::replace(text.begin(), text.end(), '\n', ' ');
			add("vc_notice", {integerField("t", run.vcMsgTimestep[i]), textField("train", run.vcMsgTrain[i]), textField("text", text)});
		}
	}

	for (const SimulationIncident& incident : simulation.run().incidents)
		add("incident " + incident.id,
			{textField("type", incidentTypeName(incident.type)), textField("target", incident.target),
				realField("start", incident.startSeconds), integerField("has_end", incident.hasEndSeconds ? 1 : 0),
				realField("end", incident.endSeconds), textField("sections", joinSet(incident.resolvedSectionIDs))});
	// Only a run with measures has these lines, with the virtual coupling notices that a train that ends its run gives. A case with
	// couplingLines has the notices already.
	// A timetable switch records its cancellations as measures of its own source.
	for (const AppliedMeasure& applied : simulation.run().appliedMeasures)
		for (const MeasureEffect& effect : applied.effects) {
			std::vector<Field> fields = {integerField("t", applied.step), textField("effect", measureEffectText(effect))};
			if (applied.measure.source == MeasureSource::TimetableSwitch)
				fields.push_back(textField("source", "timetable_switch"));
			add("measure " + applied.measure.id + " " + effect.trainDescription, std::move(fields));
		}
	// In the coupledHold cases, the state of F2 at the end of the step before each measure was taken and at the end of that step.
	for (std::size_t record = 0; record < followerAtMeasures.size(); ++record) {
		const FollowerAtMeasure& state = followerAtMeasures[record];
		add("measure_follower " + simulation.run().appliedMeasures[record].measure.id,
			{integerField("t", state.step), textField("before", state.before), textField("after", state.after)});
	}
	// Only a run with rolling stock connections has these lines.
	// A split has one line per part, and a join names its trains with "+".
	for (const RollingStockHandover& handover : simulation.run().handovers) {
		std::string predecessors;
		for (const int index : handover.predecessors)
			predecessors += (predecessors.empty() ? "" : "+") + simulation.run().trains[static_cast<std::size_t>(index)].trainDescription;
		const char* state = handover.state == RollingStockHandover::State::Done ? "done"
			: handover.state == RollingStockHandover::State::Pending			? "pending"
																				: "dissolved";
		for (std::size_t k = 0; k < handover.successors.size(); ++k) {
			const Train& successor = simulation.run().trains[static_cast<std::size_t>(handover.successors[k])];
			add("handover " + predecessors + " " + successor.trainDescription,
				{textField("state", state), integerField("t", handover.step), realField("arrival", handover.arrivalSeconds),
					realField("ready", successor.departureNotBefore), realField("departure", firstDepartureSeconds(successor)),
					realField("passed_on", handoverPassedOnDelay(simulation.run(), handover, k))});
		}
	}
	// The place where a train stops short of a stop node: a rear part of a split at its first stop, or a joining train behind its
	// partner.
	for (const Train& train : simulation.run().trains)
		if (train.shortCallStop >= 0)
			add("short_call " + train.trainDescription,
				{integerField("stop", train.shortCallStop), realField("x", train.stopRouteMetres(train.shortCallStop)),
					textField("behind", train.partAhead >= 0 ? simulation.run().trains[static_cast<std::size_t>(train.partAhead)].trainDescription : train.joinPartner >= 0 ? simulation.run().trains[static_cast<std::size_t>(train.joinPartner)].trainDescription
																																											: std::string())});
	if (const ConnectionHoldCount holds = countConnectionHolds(simulation.run().appliedMeasures); holds.held > 0)
		add("connection_holds", {integerField("held", holds.held), integerField("passengers", holds.passengers)});
	if (!simulation.run().appliedMeasures.empty() && !spec.couplingLines)
		for (std::size_t notice = 0; notice < simulation.run().vcMsgText.size(); ++notice)
			add("vc_notice " + simulation.run().vcMsgTrain[notice],
				{integerField("t", simulation.run().vcMsgTimestep[notice]), textField("text", simulation.run().vcMsgText[notice])});
	for (const StepRecorder::Boundary& boundary : recorder.boundaries()) {
		add("boundary",
			{integerField("t", boundary.step), integerField("authorities", static_cast<long long>(boundary.authorities.size())),
				textField("blocked", joinSet(boundary.blocked))});
		for (const StepRecorder::Authority& authority : boundary.authorities)
			add("authority",
				{integerField("t", boundary.step), textField("part", authority.part), textField("section", authority.section),
					realField("pos", authority.position), integerField("reversed", authority.reversed ? 1 : 0)});
	}

	if (!readStationStats(outputDir + "/TrainTrajectories/Stats_Stations.txt", "stats", obs)) {
		outcome.error = "the run wrote no TrainTrajectories/Stats_Stations.txt\n";
		return outcome;
	}
	if (!readStationStats(outputDir + "/TrainTrajectories/Pos&Neg_Stats_Stations.txt", "signed_stats", obs)) {
		outcome.error = "the run wrote no TrainTrajectories/Pos&Neg_Stats_Stations.txt\n";
		return outcome;
	}

	if (!spec.passengers.empty()) {
		obs.insert(obs.end(), passengers.lines().begin(), passengers.lines().end());
		for (const Passenger& p : simulation.run().passengers) {
			for (const Journey& j : p.Journeys) {
				std::vector<Field> journeyFields = {integerField("started", j.IsJourneyStarted),
					integerField("completed", j.IsJourneyCompleted), realField("dep", j.Actual_Departure_Time),
					realField("arr", j.Actual_Arrival_Time), realField("walking", j.Walkingtime),
					realField("waiting", j.Waitingtime), integerField("delay", j.totalJourneyArrivalDelay)};
				// How the journey was planned again or ended, only when it was, so that other cases read as before.
				if (j.IsReplanned)
					journeyFields.push_back(integerField("replanned", 1));
				if (j.Heldtime > 0.0)
					journeyFields.push_back(realField("held", j.Heldtime));
				if (j.Outcome == JourneyOutcome::NoRoute)
					journeyFields.push_back(textField("outcome", journeyOutcomeName(j.Outcome)));
				add("journey " + p.ID + " " + j.ID, std::move(journeyFields));
				for (const Trip& trip : j.Trips)
					add("trip " + p.ID + " " + trip.TripID,
						{integerField("started", trip.IsTripStarted), integerField("completed", trip.IsTripCompleted),
							integerField("dep", trip.Actual_Departure_Time), integerField("arr", trip.Actual_Arrival_Time),
							integerField("delay", trip.totalArrivalDelay)});
			}
		}
		for (const std::string name : {"PassengerStatus.txt", "JourneyDelays.txt", "PassengerJourneys.txt", "StationStops.txt", "ODSummary.txt"}) {
			std::ifstream in(outputDir + "/PassengerStatus/" + name);
			if (!in) {
				outcome.error = "the run wrote no PassengerStatus/" + name + "\n";
				return outcome;
			}
			std::string text;
			while (std::getline(in, text)) {
				if (!text.empty() && text.back() == '\r')
					text.pop_back();
				std::vector<Field> fields;
				for (const std::string& word : splitWords(text))
					fields.push_back(textField("", word));
				add("file " + name, std::move(fields));
			}
			if (in.bad()) {
				outcome.error = "cannot read PassengerStatus/" + name + "\n";
				return outcome;
			}
		}
	}

	if (checkInvariants) {
		outcome.invariantFailures = findInvariantViolations(spec, tracks, separations, rows);
		if (!spec.virtualCouplingServices.empty()) {
			if (!ineligibleCoupling.empty())
				outcome.invariantFailures.push_back(ineligibleCoupling);
			const SimulationRun& run = simulation.run();
			if (!bothServicesSelected && (!run.vcMsgTimestep.empty() || !run.vcMsgTrain.empty() || !run.vcMsgText.empty()))
				outcome.invariantFailures.push_back("an ineligible pair produces virtual coupling notices");
			if (bothServicesSelected && !selectedPairCoupled)
				outcome.invariantFailures.push_back("selected F2 does not follow selected F1");
			if (bothServicesSelected && std::find(run.vcMsgText.begin(), run.vcMsgText.end(), "Virtually coupled") == run.vcMsgText.end())
				outcome.invariantFailures.push_back("the selected pair produces no Virtually coupled notice");
		}
		if (!misplacedSwitchLock.empty())
			outcome.invariantFailures.push_back(misplacedSwitchLock);
		if (movingBlock && spec.knownWrong.empty()) {
			movingBlockInvariants.finish(simulation.run());
			outcome.invariantFailures.insert(outcome.invariantFailures.end(), movingBlockInvariants.problems().begin(),
				movingBlockInvariants.problems().end());
		}
		if (spec.serviceLifecycle) {
			if (!coupledBeforeDwell)
				outcome.invariantFailures.push_back("F2 does not couple to moving F1 before its service dwell");
			if (!observedServiceDwell)
				outcome.invariantFailures.push_back("F1 has no service dwell while F2 is active");
			if (!observedLeaderExit)
				outcome.invariantFailures.push_back("F1 does not leave the simulation while F2 is active");
			if (followsDwellingAt >= 0)
				outcome.invariantFailures.push_back("F2 follows F1 during service dwell at t=" + std::to_string(followsDwellingAt));
			if (followsExitedAt >= 0)
				outcome.invariantFailures.push_back("F2 follows OutOfSimulation F1 at t=" + std::to_string(followsExitedAt));
			bool followerFinished = false, leaderFinished = false;
			const bool endsAtB = spec.name == "vc-end-at-b-level-4" || spec.name == "vc-breakdown-end-at-b-level-4";
			for (const TimetableResultRow& row : rows) {
				if (row.trainId == "F2-1" && row.stationId == "C" && row.simulatedArrivalSeconds.available)
					followerFinished = true;
				if (row.trainId == "F1-1" && row.stationId == (endsAtB ? "B" : "C") && row.simulatedArrivalSeconds.available)
					leaderFinished = true;
				if (endsAtB && row.trainId == "F1-1" && row.stationId == "C" && row.simulatedArrivalSeconds.available)
					outcome.invariantFailures.push_back("F1 continues to C after its run ends at B");
			}
			if (!leaderFinished || !followerFinished)
				outcome.invariantFailures.push_back("F1 and F2 do not both reach their final service stops");
		}
		if (!spec.coupledHold.empty()) {
			// At the end of the step before the measure that holds F1 or F2 at B is taken, F2 is coupled to F1 when F1 is held, or
			// follows it after an unintentional decoupling while it brakes for its own stop when F2 is held. F2 couples to F1 again,
			// and only after the held train has left B.
			const std::string held = spec.coupledHold == "follower" ? "F2-1" : "F1-1";
			const std::string expectedBefore = spec.coupledHold == "follower" ? "unintentional:F1-1" : "coupled:F1-1";
			int measureStep = -1;
			for (std::size_t record = 0; record < followerAtMeasures.size() && measureStep < 0; ++record)
				for (const MeasureEffect& effect : simulation.run().appliedMeasures[record].effects)
					if (effect.trainDescription == held && effect.endStation == "B") {
						const FollowerAtMeasure& state = followerAtMeasures[record];
						measureStep = state.step;
						if (state.before != expectedBefore)
							outcome.invariantFailures.push_back("F2 is " + state.before + " and not " + expectedBefore + " in the step before the measure on "
								+ held + " is taken at t=" + std::to_string(state.step));
					}
			if (measureStep < 0)
				outcome.invariantFailures.push_back("no measure holds " + held + " at B");
			double departure = -1.0;
			for (const TimetableResultRow& row : rows)
				if (row.trainId == held && row.stationId == "B" && row.simulatedDepartureSeconds.available)
					departure = row.simulatedDepartureSeconds.value;
			bool recoupled = false;
			const SimulationRun& run = simulation.run();
			for (std::size_t notice = 0; notice < run.vcMsgText.size(); ++notice) {
				const int t = run.vcMsgTimestep[notice];
				if (measureStep < 0 || run.vcMsgTrain[notice] != "F2-1" || run.vcMsgText[notice] != "Virtually coupled" || t <= measureStep)
					continue;
				if (departure < 0.0 || t < departure)
					outcome.invariantFailures.push_back("F2 couples to F1 at t=" + std::to_string(t) + " while " + held + " stands at B");
				recoupled = true;
			}
			if (!recoupled)
				outcome.invariantFailures.push_back("F2 does not couple to F1 again after " + held + " has left B");
		}
		const std::vector<std::string> statisticsFailures = findStatisticsViolations(obs, rows);
		outcome.invariantFailures.insert(outcome.invariantFailures.end(), statisticsFailures.begin(), statisticsFailures.end());
		if (const std::string missed = missedConnections(simulation.run()); missed != spec.missedConnections)
			outcome.invariantFailures.push_back("missed connections \"" + missed + "\", expected \"" + spec.missedConnections + "\"");
		for (const SceneScenario& scenario : loaded.scene.scenarios)
			if (scenario.id == spec.scenario)
				for (const std::string& failure : findRecouplingViolations(spec, simulation.run(), scenario.incidents))
					outcome.invariantFailures.push_back(failure);
		if (const std::string mismatches = missedEventMismatches(simulation.run()); !mismatches.empty())
			outcome.invariantFailures.push_back("missed trains after a ride in the passenger history differ from the counter: " + mismatches);
	}
	if (!keptOutputDir.empty())
		simulation.printLastTrainServicePathDiagram();
	outcome.timetable = rows;
	outcome.results = results;
	outcome.baseTimeSeconds = initial_variables.startingSimulationTime;
	for (const SceneScenario& scenario : loaded.scene.scenarios) {
		if (scenario.id != spec.scenario)
			continue;
		outcome.hasIncidents = !scenario.incidents.empty();
		outcome.hasEntranceDelays = !scenario.entranceDelays.empty();
	}
	// Without the switch, the variant services and the connection from VA leave the run of F1 and TB as it is without them.
	if (checkInvariants && spec.timetableTransition == "handover-off") {
		CaseSpec plainSpec = spec;
		plainSpec.timetableTransition = "handover-plain";
		plainSpec.services = {"F1", "TB"};
		const RunOutcome plain = runCase(sceneDir, plainSpec, true);
		if (!plain.error.empty() || !plain.invariantFailures.empty())
			outcome.error = "the run without the variant failed: " + plain.error + "\n";
		else if (outcome.observation.size() != plain.observation.size())
			outcome.error = "the variant without a switch changed the number of lines\n";
		else
			for (std::size_t line = 0; line < plain.observation.size(); ++line)
				if (renderLine(plain.observation[line]) != renderLine(outcome.observation[line])) {
					outcome.error = "the variant without a switch changed: " + renderLine(outcome.observation[line]) + "\n";
					break;
				}
	}
	// A short turn that is refused leaves the run as it is without the measure, except for the line of the measure itself.
	if (checkInvariants && spec.standbyShortTurn == "unused") {
		CaseSpec withoutMeasure = spec;
		withoutMeasure.standbyShortTurn = "without-measure";
		const RunOutcome plain = runCase(sceneDir, withoutMeasure, true);
		Observation measured;
		std::copy_if(outcome.observation.begin(), outcome.observation.end(), std::back_inserter(measured),
			[](const Line& line) { return line.key.rfind("measure ", 0) != 0; });
		if (!plain.error.empty() || !plain.invariantFailures.empty())
			outcome.error = "the run without the measure failed: " + plain.error + "\n";
		else if (measured.size() != plain.observation.size())
			outcome.error = "the refused measure changed the number of lines\n";
		else
			for (std::size_t line = 0; line < measured.size(); ++line)
				if (renderLine(plain.observation[line]) != renderLine(measured[line])) {
					outcome.error = "the refused measure changed: " + renderLine(measured[line]) + "\n";
					break;
				}
	}
	// Dwell control with lists of every service and station runs as with empty lists. With a list that names no train of the run it
	// runs as if it were off, except for the last two columns of StationStops.txt.
	if (checkInvariants && (spec.passengers == "dwell-control-on" || spec.passengers == "dwell-control-off")) {
		CaseSpec listedSpec = spec;
		listedSpec.passengers = spec.passengers == "dwell-control-on" ? "dwell-control-all" : "dwell-control-none";
		RunOutcome listed = runCase(sceneDir, listedSpec, true);
		if (listedSpec.passengers == "dwell-control-none")
			for (Line& line : listed.observation)
				if (line.key == "file StationStops.txt" && line.fields.size() > 2)
					line.fields.resize(line.fields.size() - 2);
		const auto changed = std::mismatch(outcome.observation.begin(), outcome.observation.end(), listed.observation.begin(),
			listed.observation.end(), [](const Line& one, const Line& other) { return renderLine(one) == renderLine(other); });
		if (!listed.error.empty() || !listed.invariantFailures.empty())
			outcome.error = "the run of " + listedSpec.passengers + " failed: " + listed.error + "\n";
		else if (changed.second != listed.observation.end())
			outcome.error = "the lists of " + listedSpec.passengers + " changed: " + renderLine(*changed.second) + "\n";
		else if (changed.first != outcome.observation.end())
			outcome.error = "the lists of " + listedSpec.passengers + " removed: " + renderLine(*changed.first) + "\n";
	}
	return outcome;
}

// ---------------------------------------------------------------------------
// Golden files
// ---------------------------------------------------------------------------

// The words of the run description that name the restriction of the case.
std::string describeRestriction(const CaseSpec& spec) {
	if (spec.stub)
		return " stub=" + joinSet(spec.restriction) + " arrival_entry=" + formatReal(spec.arrivalEntry)
			+ " departure_entry=" + formatReal(spec.departureEntry);
	return spec.singleTrack ? " single_track=1" : "";
}

std::string describeRun(const CaseSpec& spec, int horizon) {
	return "scenario=" + spec.scenario + " services=" + joinSet(spec.services)
		+ " level=" + (spec.level == kNoSignallingArea ? std::string("none") : std::to_string(spec.level))
		+ describeRestriction(spec)
		+ (spec.borderKm == kNoBorder ? std::string()
									  : " border_km=" + formatReal(spec.borderKm) + " level_after=" + std::to_string(spec.secondLevel))
		+ (spec.returnKm == kNoBorder ? std::string() : " return_km=" + formatReal(spec.returnKm))
		+ (spec.virtualCouplingServices.empty() ? std::string() : " virtual_coupling_services=" + joinSet(spec.virtualCouplingServices))
		+ (spec.signallingLevelOverride == SignallingLevelOverride::None ? std::string()
																		 : " signalling_level_override=" + std::string(signallingLevelOverrideName(spec.signallingLevelOverride)))
		+ (spec.passengers.empty() ? std::string() : " passengers=" + spec.passengers + " pax_gui=" + (spec.paxGui ? "1" : "0") + " capacity=" + (spec.capacity > 0 ? std::to_string(spec.capacity) : "built"))
		+ (spec.transferPenaltySeconds == kDefaultPassengerTransferPenaltySeconds ? std::string() : " transfer_penalty=" + formatReal(spec.transferPenaltySeconds))
		+ (spec.crowdingWeight == kDefaultPassengerCrowdingWeight ? std::string() : " crowding_weight=" + formatReal(spec.crowdingWeight))
		+ (spec.safetyMarginKind == kDefaultSafetyMarginKind ? std::string() : " safety_margin=" + spec.safetyMarginKind)
		+ (spec.safetyMarginKind == "time_gap" ? " time_gap=" + formatReal(spec.timeGapSeconds) : std::string())
		+ (spec.safetyMarginKind == "relative_braking" ? " delay=" + formatReal(spec.delaySeconds) : std::string())
		+ (spec.followerDecelerationMs2 > 0.0 ? " f2_deceleration=" + formatReal(spec.followerDecelerationMs2) : std::string())
		+ (spec.followerTractionShare < 1.0 ? " f2_traction=" + formatReal(spec.followerTractionShare) : std::string())
		+ " horizon=" + std::to_string(horizon);
}

std::string knownWrongText(const CaseSpec& spec) {
	return spec.knownWrong.empty() ? "none" : spec.knownWrong;
}

// The header lines of a golden file.
struct GoldenHeader {
	std::string name;
	std::string run;
	std::string knownWrong;
};

GoldenHeader headerOf(const CaseSpec& spec, int horizon) {
	return {spec.name, describeRun(spec, horizon), knownWrongText(spec)};
}

std::string renderGolden(const GoldenHeader& header, const Observation& observation) {
	std::string text = "# egtrain-characterization 1\n# case: " + header.name + "\n# run: " + header.run
		+ "\n# known-wrong: " + header.knownWrong + "\n";
	for (const Line& line : observation)
		text += renderLine(line) + "\n";
	return text;
}

std::string trim(const std::string& text) {
	const size_t begin = text.find_first_not_of(" \t\r\n");
	if (begin == std::string::npos)
		return "";
	return text.substr(begin, text.find_last_not_of(" \t\r\n") - begin + 1);
}

struct Golden {
	bool found = false;
	std::string caseName;
	std::string run;
	std::string knownWrong;
	std::vector<std::string> lines;
};

Golden readGolden(const std::string& path) {
	Golden golden;
	std::ifstream in(path);
	if (!in)
		return golden;
	golden.found = true;
	std::string text;
	while (std::getline(in, text)) {
		if (!text.empty() && text.back() == '\r')
			text.pop_back();
		if (text.rfind("# case:", 0) == 0)
			golden.caseName = trim(text.substr(7));
		else if (text.rfind("# run:", 0) == 0)
			golden.run = trim(text.substr(6));
		else if (text.rfind("# known-wrong:", 0) == 0)
			golden.knownWrong = trim(text.substr(14));
		if (trim(text).empty() || trim(text)[0] == '#')
			continue;
		golden.lines.push_back(text);
	}
	return golden;
}

// Empty when equal, otherwise a description of the first difference.
std::string compareLine(const Line& actual, const std::string& expectedText) {
	const std::vector<std::string> expected = splitWords(expectedText);
	const std::vector<std::string> keyWords = splitWords(actual.key);
	std::vector<std::string> actualWords = keyWords;
	for (const Field& field : actual.fields)
		actualWords.push_back(field.name.empty() ? field.text : field.name + "=" + field.text);
	if (expected.size() != actualWords.size())
		return "number of tokens differs (" + std::to_string(expected.size()) + " expected, "
			+ std::to_string(actualWords.size()) + " actual)";
	for (size_t i = 0; i < keyWords.size(); ++i)
		if (expected[i] != keyWords[i])
			return "token " + std::to_string(i + 1) + " is " + expected[i] + ", actual " + keyWords[i];
	for (size_t i = 0; i < actual.fields.size(); ++i) {
		const Field& field = actual.fields[i];
		const std::string& token = expected[keyWords.size() + i];
		const std::string name = field.name.empty() ? "" : field.name + "=";
		if (token.compare(0, name.size(), name) != 0)
			return "field " + (field.name.empty() ? std::to_string(i + 1) : field.name) + ": expected " + token
				+ ", actual " + name + field.text;
		const std::string value = token.substr(name.size());
		const std::string label = field.name.empty() ? "token " + std::to_string(keyWords.size() + i + 1) : field.name;
		if (field.kind == Field::Kind::Float || field.kind == Field::Kind::Stat) {
			double expectedValue = 0.0;
			if (parseReal(value, expectedValue) && std::isfinite(field.real)) {
				const bool stat = field.kind == Field::Kind::Stat;
				const double tolerance = (stat ? kStatAbsTolerance : kFloatAbsTolerance)
					+ (stat ? kStatRelTolerance : kFloatRelTolerance) * std::fabs(expectedValue);
				if (std::fabs(field.real - expectedValue) <= tolerance)
					continue;
				return label + ": expected " + value + ", actual " + field.text + " (difference "
					+ formatReal(field.real - expectedValue) + ", tolerance " + std::to_string(tolerance) + ")";
			}
		}
		if (value != field.text)
			return label + ": expected " + value + ", actual " + field.text;
	}
	return "";
}

bool compareWithGolden(const GoldenHeader& header, const Golden& golden, const Observation& observation) {
	std::vector<std::string> problems;
	if (golden.caseName != header.name)
		problems.push_back("golden file is for case '" + golden.caseName + "', not '" + header.name + "'");
	if (golden.run != header.run)
		problems.push_back("golden file was recorded for '" + golden.run + "', the case runs '" + header.run + "'");
	if (golden.knownWrong != header.knownWrong)
		problems.push_back("known-wrong marker differs: golden says '" + golden.knownWrong
			+ "', case table says '" + header.knownWrong + "'");
	const size_t common = std::min(golden.lines.size(), observation.size());
	size_t mismatches = 0;
	for (size_t i = 0; i < common; ++i) {
		const std::string difference = compareLine(observation[i], golden.lines[i]);
		if (difference.empty())
			continue;
		++mismatches;
		if (mismatches <= 20)
			problems.push_back("line " + std::to_string(i + 1) + ": " + difference + "\n    expected: "
				+ golden.lines[i] + "\n    actual:   " + renderLine(observation[i]));
	}
	if (mismatches > 20)
		problems.push_back("... and " + std::to_string(mismatches - 20) + " more differing lines");
	if (golden.lines.size() != observation.size())
		problems.push_back("expected " + std::to_string(golden.lines.size()) + " lines, actual "
			+ std::to_string(observation.size()));
	for (const std::string& problem : problems)
		std::cerr << "  " << problem << "\n";
	return problems.empty();
}

bool writeText(const std::string& path, const std::string& text) {
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	out << text;
	return static_cast<bool>(out);
}

// ---------------------------------------------------------------------------
// Files of repeated runs
// ---------------------------------------------------------------------------

// Wall-clock timings and the computation time accumulated over the process.
const std::string kTimingFile = "TrainTrajectories/Computing_Times.txt";
constexpr size_t kMaxProblems = 20;
constexpr size_t kMaxExcerpt = 160;
// Characters of a differing line shown before the first difference.
constexpr size_t kExcerptLead = 40;
// How long the fresh process of one step may run. CTest passes EGTRAIN_FRESH_PROCESS_SECONDS, which follows the
// time limit of the test, so an instrumented build gets more time.
int freshProcessTimeoutMs() {
	int seconds = 250;
	if (const char* text = std::getenv("EGTRAIN_FRESH_PROCESS_SECONDS")) {
		const int value = std::atoi(text);
		if (value > 0)
			seconds = value;
	}
	return seconds * 1000;
}

// The regular files below root by relative path, with '/' as separator. Empty
// folders do not count.
bool listFiles(const std::filesystem::path& root, std::set<std::string>& names, std::string& problem) {
	std::error_code error;
	std::filesystem::recursive_directory_iterator entry(root, error);
	const std::filesystem::recursive_directory_iterator end;
	while (!error && entry != end) {
		if (entry->is_regular_file(error))
			names.insert(entry->path().lexically_relative(root).generic_string());
		if (!error)
			entry.increment(error);
	}
	if (error)
		problem = "cannot list " + root.generic_string() + ": " + error.message();
	return !error;
}

bool readBytes(const std::filesystem::path& path, std::string& bytes) {
	std::error_code error;
	const std::uintmax_t size = std::filesystem::file_size(path, error);
	std::ifstream in(path, std::ios::binary);
	if (error || !in)
		return false;
	bytes.assign(static_cast<size_t>(size), '\0');
	in.read(&bytes[0], static_cast<std::streamsize>(size));
	return in.gcount() == static_cast<std::streamsize>(size);
}

// The line of bytes that holds position, cut to kMaxExcerpt characters. A long
// line is cut at its start, so that the excerpt begins shortly before position.
std::string excerptOfLine(const std::string& bytes, size_t lineStart, size_t position) {
	size_t lineEnd = bytes.find('\n', position);
	if (lineEnd == std::string::npos)
		lineEnd = bytes.size();
	const size_t from = position - lineStart > kExcerptLead ? position - kExcerptLead : lineStart;
	const size_t length = std::min(kMaxExcerpt, lineEnd - from);
	return (from > lineStart ? "..." : "") + bytes.substr(from, length) + (from + length < lineEnd ? "..." : "");
}

// Where two files first differ, or an empty string when they are equal.
std::string describeDifference(const std::string& left, const std::string& right) {
	const auto mismatch = std::mismatch(left.begin(), left.end(), right.begin(), right.end());
	const size_t position = static_cast<size_t>(mismatch.first - left.begin());
	if (position == left.size() || position == right.size()) {
		if (left.size() == right.size())
			return "";
		return "differs in size: " + std::to_string(left.size()) + " and " + std::to_string(right.size()) + " bytes";
	}
	const size_t previousBreak = position > 0 ? left.rfind('\n', position - 1) : std::string::npos;
	const size_t lineStart = previousBreak == std::string::npos ? 0 : previousBreak + 1;
	const size_t line = 1 + static_cast<size_t>(std::count(left.begin(), left.begin() + static_cast<std::ptrdiff_t>(position), '\n'));
	return "differs at line " + std::to_string(line) + ", column " + std::to_string(position - lineStart + 1)
		+ "\n    in-process: " + excerptOfLine(left, lineStart, position) + "\n    fresh:      " + excerptOfLine(right, lineStart, position);
}

// Compares the files of an in-process run with those of a fresh process: the
// same set of files with the same bytes, apart from the content of the timing
// file. The problems are labelled with label; fileCount is the number of files
// in runDir.
std::vector<std::string> compareRunFolders(const std::string& label, const std::filesystem::path& runDir,
	const std::filesystem::path& freshDir, size_t& fileCount) {
	std::vector<std::string> problems;
	std::set<std::string> runFiles, freshFiles;
	std::string problem;
	if (!listFiles(runDir, runFiles, problem))
		problems.push_back(label + ": " + problem);
	if (!listFiles(freshDir, freshFiles, problem))
		problems.push_back(label + ": " + problem);
	if (!problems.empty())
		return problems;
	fileCount = runFiles.size();

	for (const std::string& name : runFiles)
		if (!freshFiles.count(name))
			problems.push_back(label + ": " + name + " exists only in the in-process run");
	for (const std::string& name : freshFiles)
		if (!runFiles.count(name))
			problems.push_back(label + ": " + name + " exists only in the fresh process");
	const size_t timingFiles = runFiles.count(kTimingFile);
	if (timingFiles == 0 && !freshFiles.count(kTimingFile))
		problems.push_back(label + ": no run wrote " + kTimingFile);
	if (runFiles.size() == timingFiles)
		problems.push_back(label + ": the run wrote no file besides " + kTimingFile);

	for (const std::string& name : runFiles) {
		if (name == kTimingFile || !freshFiles.count(name))
			continue;
		std::string left, right;
		if (!readBytes(runDir / name, left) || !readBytes(freshDir / name, right)) {
			problems.push_back(label + ": cannot read " + name);
			continue;
		}
		const std::string difference = describeDifference(left, right);
		if (!difference.empty())
			problems.push_back(label + ": " + name + " " + difference);
	}
	return problems;
}

std::string numberedFolder(const std::string& base, const std::string& prefix, size_t number) {
	return base + "/" + prefix + "-" + (number < 10 ? "0" : "") + std::to_string(number);
}

// Runs one step with --single in a fresh process of this executable, in the
// working directory and with the environment of this process. Returns an empty
// string, or what went wrong.
std::string runInFreshProcess(const std::string& step, const std::string& outputDir) {
	QProcess child;
	child.setProcessChannelMode(QProcess::MergedChannels);
	child.start(QCoreApplication::applicationFilePath(),
		QStringList{"--single", QString::fromStdString(step), "--output-dir", QString::fromStdString(outputDir)});
	if (!child.waitForStarted())
		return "the fresh process did not start: " + child.errorString().toStdString() + "\n";
	std::string failure;
	if (!child.waitForFinished(freshProcessTimeoutMs())) {
		if (child.state() != QProcess::NotRunning) {
			child.kill();
			child.waitForFinished();
			failure = "was still running after " + std::to_string(freshProcessTimeoutMs() / 1000) + " seconds";
		} else {
			failure = "failed: " + child.errorString().toStdString();
		}
	} else if (child.exitStatus() != QProcess::NormalExit) {
		failure = "crashed";
	} else if (child.exitCode() != 0) {
		failure = "exited with code " + std::to_string(child.exitCode());
	}
	if (failure.empty())
		return "";
	return "the fresh process " + failure + "\n" + child.readAll().toStdString();
}

// ---------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------

// A step is SCENE_DIR, or SCENE_DIR#CASE with a name from the case table.
// Prints the reason and returns false when the case is unknown.
bool parseStep(const std::vector<CaseSpec>& cases, const std::string& step, std::string& sceneDir, CaseSpec& spec) {
	const size_t split = step.rfind('#');
	sceneDir = step.substr(0, split);
	spec = CaseSpec();
	spec.name = "committed";
	if (split == std::string::npos)
		return true;
	const CaseSpec* known = findCase(cases, step.substr(split + 1));
	if (!known) {
		std::cerr << "unknown case in step '" << step << "'\n";
		return false;
	}
	spec = *known;
	return true;
}

// True when EGTRAIN_UPDATE_EXPECTATIONS=1 asks for the golden file to be rewritten. Prints the reason and sets refused
// when the CI environment variable is set as well.
bool updateRequested(bool& refused) {
	const char* updateValue = std::getenv("EGTRAIN_UPDATE_EXPECTATIONS");
	const bool update = updateValue && std::string(updateValue) == "1";
	const char* ci = std::getenv("CI");
	refused = update && ci && *ci;
	if (refused)
		std::cerr << "EGTRAIN_UPDATE_EXPECTATIONS=1 is refused when CI is set\n";
	return update;
}

// Writes the golden file when update is set, else compares the observation with it. Returns the exit code.
int finishGolden(const std::string& caseName, const std::string& goldenPath, bool update, const GoldenHeader& header, const Observation& observation) {
	const std::string rendered = renderGolden(header, observation);
	if (update) {
		if (!writeText(goldenPath, rendered)) {
			std::cerr << "cannot write " << goldenPath << "\n";
			return 1;
		}
		std::cout << "UPDATED " << goldenPath << "\n";
		return 0;
	}
	const Golden golden = readGolden(goldenPath);
	if (!golden.found) {
		std::cerr << "FAIL " << caseName << ": missing golden file " << goldenPath
				  << "\n  run with EGTRAIN_UPDATE_EXPECTATIONS=1 to create it\n";
		return 1;
	}
	std::cerr.flush();
	if (!compareWithGolden(header, golden, observation)) {
		const std::string actualPath = caseName + ".actual.txt";
		writeText(actualPath, rendered);
		std::cerr << "FAIL " << caseName << ": output differs from " << goldenPath << "\n  actual output written to "
				  << actualPath << "\n";
		return 1;
	}
	std::cout << "PASS " << caseName << "\n";
	return 0;
}

// Runs the case with the invariant checks. Prints the reason and returns false when it fails.
bool runCheckedCase(const std::string& fixture, const CaseSpec& spec, RunOutcome& outcome) {
	outcome = runCase(fixture, spec, true);
	if (!outcome.error.empty()) {
		std::cerr << "FAIL " << spec.name << ": " << outcome.error;
		return false;
	}
	for (const std::string& failure : outcome.invariantFailures)
		std::cerr << "FAIL " << spec.name << " invariant: " << failure << "\n";
	return outcome.invariantFailures.empty();
}

int runGoldenMode(const std::string& fixture, const std::string& expectDir, const std::string& caseName) {
	const std::vector<CaseSpec> cases = buildCaseTable();
	const CaseSpec* spec = findCase(cases, caseName);
	if (!spec) {
		std::cerr << "unknown case '" << caseName << "'\n";
		return 2;
	}
	bool refused = false;
	const bool update = updateRequested(refused);
	if (refused)
		return 1;
	if (!spec->knownWrong.empty())
		std::cout << "KNOWN-WRONG " << spec->knownWrong << "\n";

	RunOutcome outcome;
	if (!runCheckedCase(fixture, *spec, outcome))
		return 1;
	return finishGolden(caseName, expectDir + "/" + caseName + ".txt", update, headerOf(*spec, outcome.steps), outcome.observation);
}

// Runs every case with a section at level 3 or 4 with the dynamic safety margin in place of its own and checks the invariants of the
// run: at borders, splits, merges and joins, on reversed routes, and with incidents and measures.
int runDynamicMarginMode(const std::string& fixture) {
	int runs = 0;
	int failed = 0;
	for (CaseSpec spec : buildCaseTable()) {
		if (!isMovingBlockLevel(spec.level) && !isMovingBlockLevel(spec.secondLevel) && spec.signallingLevelOverride == SignallingLevelOverride::None)
			continue;
		spec.replaceWithDynamicMargin = true;
		RunOutcome outcome;
		++runs;
		if (!runCheckedCase(fixture, spec, outcome))
			++failed;
	}
	std::cout << (failed == 0 ? "PASS " : "FAIL ") << runs << " cases with the dynamic margin, " << failed << " failed\n";
	return failed == 0 ? 0 : 1;
}

DelayRunSnapshot delaySnapshotOf(const std::string& fixture, const CaseSpec& spec, const RunOutcome& outcome) {
	DelayRunSnapshot snapshot;
	snapshot.caseRevision = fixture;
	snapshot.scenarioId = spec.scenario;
	snapshot.baseTimeSeconds = outcome.baseTimeSeconds;
	snapshot.durationSeconds = outcome.steps;
	snapshot.timestep = timestep;
	snapshot.hasIncidents = outcome.hasIncidents;
	snapshot.hasEntranceDelays = outcome.hasEntranceDelays;
	snapshot.run = outcome.results;
	snapshot.timetable = outcome.timetable;
	return snapshot;
}

// Runs the baseline case and then the incident case in this process and pins the delay analysis of both and the
// comparison of the incident run with the baseline. The golden file is named after the incident case.
int runPairMode(const std::string& fixture, const std::string& expectDir, const std::string& baselineName, const std::string& incidentName) {
	const std::vector<CaseSpec> cases = buildCaseTable();
	const CaseSpec* baselineSpec = findCase(cases, baselineName);
	const CaseSpec* incidentSpec = findCase(cases, incidentName);
	if (!baselineSpec || !incidentSpec) {
		std::cerr << "unknown case '" << (baselineSpec ? incidentName : baselineName) << "'\n";
		return 2;
	}
	bool refused = false;
	const bool update = updateRequested(refused);
	if (refused)
		return 1;
	const std::string pairName = "delay-pair-" + incidentName;
	for (const CaseSpec* spec : {baselineSpec, incidentSpec})
		if (!spec->knownWrong.empty())
			std::cout << "KNOWN-WRONG " << spec->name << " " << spec->knownWrong << "\n";

	RunOutcome baseline, incident;
	if (!runCheckedCase(fixture, *baselineSpec, baseline) || !runCheckedCase(fixture, *incidentSpec, incident))
		return 1;

	Observation observation = delayObservation("baseline", baseline.timetable, baseline.results);
	const Observation incidentLines = delayObservation("incident", incident.timetable, incident.results);
	observation.insert(observation.end(), incidentLines.begin(), incidentLines.end());
	const DelayBaselineComparison comparison =
		compareAgainstBaseline(delaySnapshotOf(fixture, *baselineSpec, baseline), delaySnapshotOf(fixture, *incidentSpec, incident));
	const Observation compareLines = delayCompareLines(comparison);
	observation.insert(observation.end(), compareLines.begin(), compareLines.end());
	GoldenHeader header;
	header.name = pairName;
	header.run = "baseline: " + describeRun(*baselineSpec, baseline.steps) + "; incident: " + describeRun(*incidentSpec, incident.steps);
	header.knownWrong = incidentSpec->knownWrong.empty() ? knownWrongText(*baselineSpec) : knownWrongText(*incidentSpec);
	return finishGolden(pairName, expectDir + "/" + pairName + ".txt", update, header, observation);
}

// What both repeat modes check after a run of step. The first run of a step keeps its observation in first and, when
// aspectSteps holds the step, must have a route section that left the code 270 and returned to it. A later run must give
// the observation of the first run. Prints the differing lines and returns what is wrong, or an empty string.
std::string checkRepeatedRun(const std::string& step, RunOutcome& outcome, const std::set<std::string>& aspectSteps,
	std::map<std::string, Observation>& first) {
	const auto previous = first.find(step);
	if (previous == first.end()) {
		if (aspectSteps.count(step)) {
			if (outcome.aspectCycles == 0)
				return "no route section left the code 270 and returned to it\n";
			std::cout << step << ": " << outcome.aspectCycles << " route sections left the code 270 and returned to it\n";
		}
		first[step] = std::move(outcome.observation);
		return std::string();
	}
	const Observation& before = previous->second;
	const Observation& after = outcome.observation;
	size_t differences = 0;
	for (size_t i = 0; i < std::max(before.size(), after.size()); ++i) {
		if (i < before.size() && i < after.size() && sameLine(before[i], after[i]))
			continue;
		if (++differences <= 20)
			std::cerr << "  line " << i + 1 << "\n    first run:  "
					  << (i < before.size() ? renderLine(before[i]) : "(missing)") << "\n    second run: "
					  << (i < after.size() ? renderLine(after[i]) : "(missing)") << "\n";
	}
	if (differences == 0)
		return std::string();
	return "the second run differs from the first in " + std::to_string(differences) + " lines\n";
}

int runRepeatMode(const std::vector<std::string>& steps, const std::set<std::string>& aspectSteps) {
	const std::vector<CaseSpec> cases = buildCaseTable();
	std::map<std::string, Observation> first;
	for (const std::string& step : steps) {
		std::string sceneDir;
		CaseSpec spec;
		if (!parseStep(cases, step, sceneDir, spec))
			return 2;
		RunOutcome outcome = runCase(sceneDir, spec, false);
		if (outcome.error.empty())
			outcome.error = checkRepeatedRun(step, outcome, aspectSteps, first);
		if (!outcome.error.empty()) {
			std::cerr << "FAIL " << step << ": " << outcome.error;
			return 1;
		}
	}
	const size_t repeats = steps.size() - first.size();
	if (repeats == 0) {
		std::cerr << "FAIL no step appears twice, nothing was compared\n";
		return 1;
	}
	std::cout << "PASS " << repeats << " repeated runs identical\n";
	return 0;
}

int runSingleMode(const std::string& step, const std::string& outputDir) {
	const std::vector<CaseSpec> cases = buildCaseTable();
	std::string sceneDir;
	CaseSpec spec;
	if (!parseStep(cases, step, sceneDir, spec))
		return 2;
	const RunOutcome outcome = runCase(sceneDir, spec, false, outputDir);
	if (!outcome.error.empty()) {
		std::cerr << "FAIL " << step << ": " << outcome.error;
		return 1;
	}
	return 0;
}

int runRepeatFilesMode(const std::vector<std::string>& steps, const std::set<std::string>& aspectSteps) {
	// The distinct steps, numbered in order of first appearance.
	std::vector<std::string> distinct;
	std::map<std::string, size_t> freshNumber;
	for (const std::string& step : steps) {
		if (freshNumber.count(step))
			continue;
		distinct.push_back(step);
		freshNumber[step] = distinct.size();
	}
	if (distinct.size() == steps.size()) {
		std::cerr << "FAIL no step appears twice, nothing was compared\n";
		return 1;
	}

	QTemporaryDir root;
	if (!root.isValid()) {
		std::cerr << "FAIL cannot create a temporary output directory\n";
		return 1;
	}
	const std::string base = root.path().toStdString();
	// The folders of a failed test stay for inspection.
	const auto fail = [&root](const std::string& text) {
		root.setAutoRemove(false);
		std::cerr << "FAIL " << text << (!text.empty() && text.back() == '\n' ? "" : "\n")
				  << "the output of the runs is kept in " << root.path().toStdString() << "\n";
		return 1;
	};

	const std::vector<CaseSpec> cases = buildCaseTable();
	std::map<std::string, Observation> first;
	for (size_t i = 0; i < steps.size(); ++i) {
		std::string sceneDir;
		CaseSpec spec;
		if (!parseStep(cases, steps[i], sceneDir, spec))
			return 2;
		RunOutcome outcome = runCase(sceneDir, spec, false, numberedFolder(base, "run", i + 1));
		if (outcome.error.empty())
			outcome.error = checkRepeatedRun(steps[i], outcome, aspectSteps, first);
		if (!outcome.error.empty())
			return fail(steps[i] + ": " + outcome.error);
	}
	for (const std::string& step : distinct) {
		const std::string error = runInFreshProcess(step, numberedFolder(base, "fresh", freshNumber[step]));
		if (!error.empty())
			return fail(step + ": " + error);
	}

	std::vector<std::string> problems;
	std::vector<size_t> fileCounts;
	for (size_t i = 0; i < steps.size(); ++i) {
		size_t fileCount = 0;
		const std::vector<std::string> found = compareRunFolders("run " + std::to_string(i + 1) + " of " + steps[i],
			numberedFolder(base, "run", i + 1), numberedFolder(base, "fresh", freshNumber[steps[i]]), fileCount);
		problems.insert(problems.end(), found.begin(), found.end());
		fileCounts.push_back(fileCount);
	}
	if (!problems.empty()) {
		for (size_t i = 0; i < problems.size() && i < kMaxProblems; ++i)
			std::cerr << "  " << problems[i] << "\n";
		if (problems.size() > kMaxProblems)
			std::cerr << "  and " << problems.size() - kMaxProblems << " more\n";
		return fail(std::to_string(problems.size()) + " differences between the in-process runs and a fresh process\n");
	}

	const auto range = std::minmax_element(fileCounts.begin(), fileCounts.end());
	std::cout << "PASS " << steps.size() << " in-process runs, ";
	if (*range.first == *range.second)
		std::cout << *range.first << " files each";
	else
		std::cout << *range.first << " to " << *range.second << " files per run";
	std::cout << ", identical to a fresh process; " << steps.size() - distinct.size() << " repeated runs identical\n";
	return 0;
}

} // namespace

// ---------------------------------------------------------------------------
// Passenger events
// ---------------------------------------------------------------------------

// An event of the passenger history in one line: the clock time, the event, the reason, the station, the train and the legs of a plan.
std::string eventLine(const PassengerEventView& event) {
	const auto orDash = [](const std::string& value) { return value.empty() ? std::string("-") : value; };
	return passengerClockText(event.time) + " " + passengerEventKindName(event.kind) + " " + passengerEventReasonName(event.reason) + " "
		+ orDash(event.station) + " " + orDash(event.train) + " " + passengerLegsText(event.legs);
}

// The events of chosen passengers of the passenger cases, through a refusal, a missed train and a missed connection, a change of
// trains, the switches to an earlier plan, a cancelled train, a breakdown that ends the run at a station, a full platform, a held
// connection and a wait with no route, must be these.
int runPassengerEventsMode(const std::string& fixture) {
	struct Expected {
		const char* caseName;
		const char* passenger;
		std::vector<std::string> events;
	};
	const std::vector<Expected> expectations = {
		// A full train refuses the passenger, and no other train reaches the destination: the passenger waits with no train until
		// the run ends.
		{"pax-full-gui0", "f5",
			{
				"07:05:00 entered - P - -",
				"07:05:00 planned first_plan P - Q1-1:P>B 07:07:40-07:12:40",
				"07:05:00 waiting - P Q1-1 -",
				"07:05:00 refused train_full P Q1-1 -",
				"07:05:00 waiting no_route P - -",
			}},
		// A full train refuses the passenger, who plans again and takes the next train.
		{"pax-live-full", "f4",
			{
				"07:10:00 entered - B - -",
				"07:10:00 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:10:00 waiting - B Q1-1 -",
				"07:10:23 refused train_full B Q1-1 -",
				"07:10:23 replanned train_full B - Q2-1:B>C 07:16:40-07:23:20",
				"07:10:23 waiting - B Q2-1 -",
				"07:10:23 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// The train of the given leg has left: a missed train before any ride, not a missed connection.
		{"pax-fixed-missed", "m1",
			{
				"07:15:00 entered - B - -",
				"07:15:00 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:15:00 waiting - B Q1-1 -",
				"07:15:00 missed missed_train B Q1-1 -",
				"07:15:00 replanned missed_train B - Q2-1:B>C 07:16:40-07:23:20",
				"07:15:00 waiting - B Q2-1 -",
				"07:15:00 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// A change of trains whose connection leaves first: a missed connection, planned again.
		{"pax-live-missed", "t1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>B 07:07:40-07:12:40|Q3-1:B>C 07:16:00-07:24:10",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:15:55 changed - B Q1-1 -",
				"07:15:55 waiting - B Q3-1 -",
				"07:16:01 missed missed_train B Q3-1 -",
				"07:16:01 replanned missed_train B - Q4-1:B>C 07:18:20-07:25:50",
				"07:16:01 waiting - B Q4-1 -",
				"07:17:25 boarded - B Q4-1 -",
				"07:23:49 arrived - C Q4-1 -",
			}},
		// The connection is held: the passenger walks to the held train and boards it. A hold adds no event of its own.
		{"pax-hold-connection", "t1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>B 07:07:40-07:12:40|Q3-1:B>C 07:16:00-07:24:10",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:15:55 changed - B Q1-1 -",
				"07:15:55 waiting - B Q3-1 -",
				"07:17:25 boarded - B Q3-1 -",
				"07:22:54 arrived - C Q3-1 -",
			}},
		// The held train passes the late threshold while the passenger still walks to it, and the passenger keeps the plan.
		{"pax-hold-late-threshold", "t1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>B 07:07:40-07:12:40|Q3-1:B>C 07:16:00-07:24:10",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:15:55 changed - B Q1-1 -",
				"07:15:55 waiting - B Q3-1 -",
				"07:17:25 boarded - B Q3-1 -",
				"07:22:54 arrived - C Q3-1 -",
			}},
		// The held train is late when the passenger alights from the feeder, and the passenger keeps the plan.
		{"pax-hold-late-train", "t1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>B 07:07:40-07:12:40|Q3-1:B>C 07:16:00-07:24:10",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:16:41 changed - B Q1-1 -",
				"07:16:41 waiting - B Q3-1 -",
				"07:18:11 boarded - B Q3-1 -",
				"07:23:40 arrived - C Q3-1 -",
			}},
		// As pax-hold-late-threshold, with a transfer penalty: the passenger keeps the plan by cost, whose connection the train may
		// still hold, and then the held train, which is late.
		{"pax-hold-weighted", "t1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>B 07:07:40-07:12:40|Q3-1:B>C 07:16:00-07:24:10",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:15:55 changed - B Q1-1 -",
				"07:15:55 waiting - B Q3-1 -",
				"07:17:25 boarded - B Q3-1 -",
				"07:22:54 arrived - C Q3-1 -",
			}},
		// The plan by cost takes the direct train instead of the change that arrives first.
		{"pax-live-transfer-penalty", "p1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>C 07:07:40-07:25:50",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:22:54 arrived - C Q1-1 -",
			}},
		// The plan by cost takes the train that stands at the platform instead of waiting for the crowded one.
		{"pax-live-crowded", "k1",
			{
				"07:10:00 entered - B - -",
				"07:10:00 planned first_plan B - Q2-1:B>C 07:16:40-07:23:20",
				"07:10:00 waiting - B Q2-1 -",
				"07:10:00 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// A change of trains on the given legs. The transfer cases give Q1 no arrival time at B, so the first leg has none.
		{"pax-transfer-gui0", "x1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>B 07:07:40--|Q2-1:B>C 07:16:40-07:23:20",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:10:23 changed - B Q1-1 -",
				"07:10:23 waiting - B Q2-1 -",
				"07:10:23 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// The train is late, and the passenger leaves it for an earlier plan.
		{"pax-live-onboard", "o1",
			{
				"07:05:00 entered - P - -",
				"07:05:00 planned first_plan P - Q1-1:P>C 07:07:40-07:20:50",
				"07:05:00 waiting - P Q1-1 -",
				"07:05:00 boarded - P Q1-1 -",
				"07:13:55 alighted train_late B Q1-1 -",
				"07:13:55 switched train_late B - Q2-1:B>C 07:16:40-07:23:20",
				"07:13:55 waiting - B Q2-1 -",
				"07:13:55 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// The awaited train breaks down, and the passenger switches to another train.
		{"pax-breakdown-wait", "w1",
			{
				"07:05:00 entered - B - -",
				"07:05:00 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:05:00 waiting - B Q1-1 -",
				"07:12:41 switched train_late B - Q2-1:B>C 07:16:40-07:23:20",
				"07:12:41 waiting - B Q2-1 -",
				"07:12:41 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// A measure ends the run of the train before the destination of the passenger: set down there, planned again.
		{"pax-cancel-from-b", "x1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>C 07:07:40-07:20:50",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:11:23 set_down train_cancelled B Q1-1 -",
				"07:11:23 replanned train_cancelled B - Q2-1:B>C 07:16:40-07:23:20",
				"07:11:23 waiting - B Q2-1 -",
				"07:11:23 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// A measure cuts the call of the awaited train: planned again.
		{"pax-cancel-from-b", "x2",
			{
				"07:06:40 entered - B - -",
				"07:06:40 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:06:40 waiting - B Q1-1 -",
				"07:08:20 missed train_cancelled B Q1-1 -",
				"07:08:20 replanned train_cancelled B - Q2-1:B>C 07:16:40-07:23:20",
				"07:08:20 waiting - B Q2-1 -",
				"07:08:20 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// A measure cancels the train while the passenger is on board: set down with no trip ridden and no route left, the
		// passenger waits with no train until the run ends.
		{"pax-cancel-complete", "z1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>B 07:07:40-07:12:40",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:05:00 set_down train_cancelled P Q1-1 -",
				"07:05:00 waiting no_route P - -",
			}},
		// The awaited train is cancelled before it reaches the platform: planned again.
		{"pax-cancel-complete", "z2",
			{
				"07:03:20 entered - B - -",
				"07:03:20 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:03:20 waiting - B Q1-1 -",
				"07:05:00 missed train_cancelled B Q1-1 -",
				"07:05:00 replanned train_cancelled B - Q2-1:B>C 07:16:40-07:23:20",
				"07:05:00 waiting - B Q2-1 -",
				"07:05:00 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// A timetable switch suspends the planned train before it enters: the passenger plans again as for a cancelled train.
		{"pax-switch-suspended", "s1",
			{
				"07:00:30 entered - B - -",
				"07:00:30 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:00:30 waiting - B Q1-1 -",
				"07:01:00 missed train_cancelled B Q1-1 -",
				"07:01:00 replanned train_cancelled B - Q2-1:B>C 07:16:40-07:23:20",
				"07:01:00 waiting - B Q2-1 -",
				"07:04:52 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// The switch is announced at 40 s, before Q1 is due to enter: Q1 is cancelled then, and the passenger plans again with QV, the
		// train of the variant, which the router shows from the announcement.
		{"pax-switch-announce", "s1",
			{
				"07:00:30 entered - B - -",
				"07:00:30 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:00:30 waiting - B Q1-1 -",
				"07:00:40 missed train_cancelled B Q1-1 -",
				"07:00:40 replanned train_cancelled B - QV-1:B>C 07:13:20-07:20:30",
				"07:00:40 waiting - B QV-1 -",
				"07:10:23 boarded - B QV-1 -",
				"07:17:54 arrived - C QV-1 -",
			}},
		// Announced at its start, 100 s, the switch cancels Q1 when it is due to enter at 60 s. QV is not known yet, so the passenger
		// plans again with Q2 as in pax-switch-suspended, and switches to QV, which reaches C earlier, at the announcement. Without
		// announce_seconds the events are the same.
		{"pax-switch-announce-start", "s1",
			{
				"07:00:30 entered - B - -",
				"07:00:30 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:00:30 waiting - B Q1-1 -",
				"07:01:00 missed train_cancelled B Q1-1 -",
				"07:01:00 replanned train_cancelled B - Q2-1:B>C 07:16:40-07:23:20",
				"07:01:00 waiting - B Q2-1 -",
				"07:01:40 switched timetable_switch B - QV-1:B>C 07:13:20-07:20:30",
				"07:01:40 waiting - B QV-1 -",
				"07:10:23 boarded - B QV-1 -",
				"07:17:54 arrived - C QV-1 -",
			}},
		{"pax-switch-announce-default", "s1",
			{
				"07:00:30 entered - B - -",
				"07:00:30 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:00:30 waiting - B Q1-1 -",
				"07:01:00 missed train_cancelled B Q1-1 -",
				"07:01:00 replanned train_cancelled B - Q2-1:B>C 07:16:40-07:23:20",
				"07:01:00 waiting - B Q2-1 -",
				"07:01:40 switched timetable_switch B - QV-1:B>C 07:13:20-07:20:30",
				"07:01:40 waiting - B QV-1 -",
				"07:10:23 boarded - B QV-1 -",
				"07:17:54 arrived - C QV-1 -",
			}},
		// A breakdown ends the run of the train at its next station before the destination of the passenger: set down there when the
		// train arrives, planned again.
		{"pax-breakdown-end-at-b", "y1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 planned first_plan P - Q1-1:P>C 07:07:40-07:20:50",
				"07:02:30 waiting - P Q1-1 -",
				"07:03:41 boarded - P Q1-1 -",
				"07:13:21 set_down train_ended B Q1-1 -",
				"07:13:21 replanned train_ended B - Q2-1:B>C 07:16:40-07:23:20",
				"07:13:21 waiting - B Q2-1 -",
				"07:13:21 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// A breakdown ends the run of the awaited train before it reaches the platform: planned again when the breakdown starts.
		{"pax-breakdown-end-at-b", "y2",
			{
				"07:06:40 entered - B - -",
				"07:06:40 planned first_plan B - Q1-1:B>C 07:13:40-07:20:50",
				"07:06:40 waiting - B Q1-1 -",
				"07:08:20 missed train_ended B Q1-1 -",
				"07:08:20 replanned train_ended B - Q2-1:B>C 07:16:40-07:23:20",
				"07:08:20 waiting - B Q2-1 -",
				"07:08:20 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
		// The platform is full: the passenger waits at the station entrance and is let in once there is room.
		{"pax-platform-limit", "h3",
			{
				"07:02:20 entered - P - -",
				"07:02:20 planned first_plan P - Q1-1:P>B 07:07:40-07:12:40",
				"07:02:20 waiting - P Q1-1 -",
				"07:02:20 held - P - -",
				"07:03:41 admitted - P - -",
				"07:03:42 boarded - P Q1-1 -",
				"07:10:23 arrived - B Q1-1 -",
			}},
		// No train reaches the destination, and the case lets the passenger leave at once.
		{"pax-live-noroute", "n1",
			{
				"07:01:40 entered - C - -",
				"07:01:40 gave_up no_route C - -",
			}},
		// No train reaches the destination: the passenger waits with no train and gives up when the wait of the case ends.
		{"pax-noroute-wait", "n1",
			{
				"07:01:40 entered - C - -",
				"07:01:40 waiting no_route C - -",
				"07:06:40 gave_up no_route C - -",
			}},
		// No route while Q1 is slowed: the passenger waits with no train, plans again when the limit ends and changes at B.
		{"pax-noroute-opens", "r1",
			{
				"07:02:30 entered - P - -",
				"07:02:30 waiting no_route P - -",
				"07:04:10 replanned no_route P - Q1-1:P>B 07:07:40-07:12:40|Q2-1:B>C 07:16:40-07:23:20",
				"07:04:10 waiting - P Q1-1 -",
				"07:06:10 boarded - P Q1-1 -",
				"07:10:23 changed - B Q1-1 -",
				"07:10:23 waiting - B Q2-1 -",
				"07:10:23 boarded - B Q2-1 -",
				"07:21:14 arrived - C Q2-1 -",
			}},
	};
	const std::vector<CaseSpec> cases = buildCaseTable();
	int failures = 0;
	std::string ran;
	for (const Expected& expected : expectations) {
		if (ran != expected.caseName) {
			const CaseSpec* spec = findCase(cases, expected.caseName);
			RunOutcome outcome;
			if (spec == nullptr || !runCheckedCase(fixture, *spec, outcome)) {
				std::cerr << "FAIL " << expected.caseName << ": the case did not run\n";
				return 1;
			}
			ran = expected.caseName;
		}
		const SimulationRun& run = simulation.run();
		std::vector<std::string> trainNames;
		for (int n = 0; n < run.numTrains; ++n)
			trainNames.push_back(run.trains[static_cast<size_t>(n)].trainDescription);
		std::vector<std::string> actual;
		for (const Passenger& passenger : run.passengers)
			if (passenger.ID == expected.passenger) {
				for (const PassengerEvent& event : run.passengerHistory.eventsOf(passenger.ListIndex, std::numeric_limits<int>::max()))
					actual.push_back(eventLine(run.passengerHistory.view(event, trainNames)));
				break;
			}
		if (actual == expected.events)
			continue;
		++failures;
		std::cerr << "FAIL " << expected.caseName << " " << expected.passenger << ": the events are\n";
		for (const std::string& line : actual)
			std::cerr << "\t\t\t\"" << line << "\",\n";
	}
	if (failures == 0)
		std::cout << "PASS passenger events of " << expectations.size() << " passengers\n";
	return failures == 0 ? 0 : 1;
}

int main(int argc, char** argv) {
	QCoreApplication application(argc, argv);

	std::string fixture, expect, caseName, singleStep, outputDir, pairBaseline, pairIncident;
	std::vector<std::string> steps;
	std::set<std::string> aspectSteps;
	bool repeat = false;
	bool repeatFiles = false;
	bool passengerEvents = false;
	bool dynamicMargin = false;
	for (int i = 1; i < argc; ++i) {
		const std::string arg = argv[i];
		auto value = [&]() -> std::string { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
		if (arg == "--fixture")
			fixture = value();
		else if (arg == "--expect")
			expect = value();
		else if (arg == "--case")
			caseName = value();
		else if (arg == "--pair") {
			pairBaseline = value();
			pairIncident = value();
		} else if (arg == "--single")
			singleStep = value();
		else if (arg == "--output-dir")
			outputDir = value();
		else if (arg == "--repeat")
			repeat = true;
		else if (arg == "--repeat-files")
			repeatFiles = true;
		else if (arg == "--passenger-events")
			passengerEvents = true;
		else if (arg == "--dynamic-margin")
			dynamicMargin = true;
		else if (arg == "--aspects")
			aspectSteps.insert(value());
		else if (repeat || repeatFiles)
			steps.push_back(arg);
		else {
			std::cerr << "unknown argument '" << arg << "'\n";
			return 2;
		}
	}
	if ((repeat || repeatFiles) && !steps.empty()) {
		for (const std::string& step : aspectSteps)
			if (std::find(steps.begin(), steps.end(), step) == steps.end()) {
				std::cerr << "--aspects names '" << step << "', which is not one of the steps\n";
				return 2;
			}
		return repeat ? runRepeatMode(steps, aspectSteps) : runRepeatFilesMode(steps, aspectSteps);
	}
	if (passengerEvents && !fixture.empty())
		return runPassengerEventsMode(fixture);
	if (dynamicMargin && !fixture.empty())
		return runDynamicMarginMode(fixture);
	if (!singleStep.empty() && !outputDir.empty())
		return runSingleMode(singleStep, outputDir);
	if (!repeat && !repeatFiles && aspectSteps.empty() && !fixture.empty() && !expect.empty() && !caseName.empty())
		return runGoldenMode(fixture, expect, caseName);
	if (!repeat && !repeatFiles && aspectSteps.empty() && !fixture.empty() && !expect.empty() && !pairBaseline.empty() && !pairIncident.empty())
		return runPairMode(fixture, expect, pairBaseline, pairIncident);
	std::cerr << "usage: test_characterization --fixture DIR --expect DIR --case NAME\n"
				 "       test_characterization --fixture DIR --expect DIR --pair BASELINE_CASE INCIDENT_CASE\n"
				 "       test_characterization --repeat [--aspects SCENE[#CASE]]... SCENE[#CASE]...\n"
				 "       test_characterization --repeat-files [--aspects SCENE[#CASE]]... SCENE[#CASE]...\n"
				 "       test_characterization --single SCENE[#CASE] --output-dir DIR\n"
				 "       test_characterization --fixture DIR --passenger-events\n"
				 "       test_characterization --fixture DIR --dynamic-margin\n";
	return 2;
}
