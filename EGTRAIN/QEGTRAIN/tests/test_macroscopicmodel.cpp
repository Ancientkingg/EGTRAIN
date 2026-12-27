#include "diagrams/CapacityAnalysis.h"
#include "simulation/MacroscopicModel.h"
#include "simulation/MacroscopicModelFiles.h"
#include "simulation/SimulationRun.h"

#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

// Station S lies at 8000 m, between the sections 3 (6000 to 8000 m) and 4 (8000 to 10000 m). Section 2 lies before 3
// and section 5 after 4. A forward train runs A (0 m), S, C (16000 m); a reverse train C, S, A.
constexpr double kStationM = 8000.0;

MacroscopicTimetablePoint timetablePoint(const char* station, double arrival, double departure, double positionM,
	std::optional<double> plannedArrival = std::nullopt, std::optional<double> plannedDeparture = std::nullopt) {
	return {station, arrival, departure, positionM, plannedArrival, plannedDeparture};
}

MacroscopicOccupation occupation(const char* block, double geoStart, double geoEnd, double start, double end) {
	MacroscopicOccupation value;
	value.times.blockId = block;
	value.times.startOccTime = start;
	value.times.endOccTime = end;
	value.times.posStart = 0.0;
	value.times.posEnd = 2000.0;
	value.times.isComplete = true;
	value.geoStartM = geoStart;
	value.geoEndM = geoEnd;
	return value;
}

// A train through A, S and C (or C, S and A when reversed), with the arrival and departure at each.
MacroscopicTrain train(const char* name, int number, bool reversed, std::vector<MacroscopicTimetablePoint> points,
	std::vector<MacroscopicOccupation> occupations) {
	MacroscopicTrain value;
	value.description = name;
	value.number = number;
	value.reversed = reversed;
	value.points = std::move(points);
	value.occupations = std::move(occupations);
	for (const double start : {4000.0, 6000.0, 8000.0, 10000.0})
		value.routeSections.push_back(reversed ? MacroscopicSection{start + 2000.0, start, std::nullopt, {}}
											   : MacroscopicSection{start, start + 2000.0, std::nullopt, {}});
	return value;
}

// A forward train with its blocking times on the sections 2 to 5.
MacroscopicTrain forward(const char* name, int number, std::vector<MacroscopicTimetablePoint> points,
	const std::vector<double>& times, const char* platformBlock = "3-B0", const char* exitBlock = "4-B0") {
	return train(name, number, false, std::move(points),
		{occupation("2-B0", 4000, 6000, times[0], times[1]), occupation(platformBlock, 6000, 8000, times[2], times[3]),
			occupation(exitBlock, 8000, 10000, times[4], times[5]), occupation("5-B0", 10000, 12000, times[6], times[7])});
}

// A reverse train with its blocking times on the sections 5 to 2, whose start lies at the higher position.
MacroscopicTrain reverse(const char* name, int number, std::vector<MacroscopicTimetablePoint> points,
	const std::vector<double>& times, const char* entryBlock = "4-B0", const char* platformBlock = "3-B0") {
	return train(name, number, true, std::move(points),
		{occupation("5-B0", 12000, 10000, times[0], times[1]), occupation(entryBlock, 10000, 8000, times[2], times[3]),
			occupation(platformBlock, 8000, 6000, times[4], times[5]), occupation("2-B0", 6000, 4000, times[6], times[7])});
}

constexpr double kNotReached = -10000.0;

// The forward trains F1 and F2 and the reverse trains R1 and R2 through S, which has no area of its own.
std::vector<MacroscopicTrain> twoEachWay() {
	return {
		// F1 stands at S from 300 s to 360 s.
		forward("F1", 1,
			{timetablePoint("A", 40, 100, 0), timetablePoint("S", 300, 360, kStationM),
				timetablePoint("C", 600, kNotReached, 16000)},
			{150, 260, 220, 330, 340, 420, 380, 470}),
		// F2 passes S at 600 s without stopping.
		forward("F2", 2,
			{timetablePoint("A", 340, 400, 0), timetablePoint("S", 600, 600, kStationM),
				timetablePoint("C", 840, kNotReached, 16000)},
			{450, 560, 520, 610, 580, 650, 620, 700}),
		reverse("R1", 1,
			{timetablePoint("C", 840, 900, 16000), timetablePoint("S", 1100, 1160, kStationM),
				timetablePoint("A", 1400, kNotReached, 0)},
			{950, 1050, 1020, 1110, 1140, 1220, 1180, 1270}),
		reverse("R2", 2,
			{timetablePoint("C", 1140, 1200, 16000), timetablePoint("S", 1400, 1460, kStationM),
				timetablePoint("A", 1700, kNotReached, 0)},
			{1250, 1350, 1320, 1410, 1440, 1520, 1480, 1570}),
	};
}

struct ExpectedProcess {
	std::size_t from;
	std::size_t to;
	MacroscopicProcessType type;
	double minimum;
	std::optional<double> criticalOccupation;
};

std::string readText(const QString& path) {
	std::ifstream file(path.toStdString(), std::ios::binary);
	return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::vector<std::string> splitLines(const std::string& text) {
	std::vector<std::string> lines;
	std::istringstream input(text);
	std::string line;
	while (std::getline(input, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		lines.push_back(line);
	}
	return lines;
}

Section makeRouteSection(const char* id, double startRouteKm, double endRouteKm, double geoStartM, double geoEndM,
	bool hasSwitch = false, double switchStartKm = 0.0, double switchEndKm = 0.0, const char* stationAtEnd = "") {
	Section section;
	section.ID = id;
	section.start_node.X = startRouteKm;
	section.end_node.X = endRouteKm;
	section.GeoXBegNode = geoStartM;
	section.GeoXEndNode = geoEndM;
	section.withSwitchDiv = hasSwitch;
	section.XStartSwitch = switchStartKm;
	section.XEndSwitch = switchEndKm;
	section.total_arcs = 1;
	Arc arc;
	arc.startNode = section.start_node;
	arc.endNode = section.end_node;
	if (stationAtEnd[0] != '\0') {
		section.end_node.station = true;
		section.end_node.stationName = stationAtEnd;
		arc.endNode.station = true;
		arc.endNode.stationName = stationAtEnd;
	}
	section.arcs_in_signalling_block_section.push_back(arc);
	return section;
}

BlockingTimes makeBlockingTime(const char* blockId, double geoStartM, double geoEndM, double startOcc, double endOcc) {
	BlockingTimes value;
	value.BlockID = blockId;
	value.StartOccTime = startOcc;
	value.EndOccTime = endOcc;
	value.PosStart = 0.0;
	value.PosEnd = 200.0;
	value.GeoPosStart = geoStartM;
	value.GeoPosEnd = geoEndM;
	value.IsComplete = true;
	return value;
}

TrainEvent makeTimetablePoint(const char* station, double arrival, double departure, double positionM) {
	TrainEvent point;
	point.SuccessorID = station;
	point.Time = arrival;
	point.Time2 = departure;
	point.Position = positionM;
	return point;
}

} // namespace

class TestMacroscopicModel : public QObject {
	Q_OBJECT

private slots:
	void twoTrainsEachWayThroughOneStation();
	void headwaysEqualCapacityPairHeadways();
	void areaAndMaximumDurations();
	void defaultInterlockingArea();
	void neighbouringStationsShareNoSwitches();
	void repeatedCallsAtStation();
	void callsAtTwoPlatformsOfOneVisit();
	void scheduledDurations();
	void midRouteStartKeepsDepartureAndHeadways();
	void writesResearchFormatAndOverviewSwitch();
	void matchesIndependentResearchFormula();
	void writeMacroscopicModelFromSimulationRun();
};

void TestMacroscopicModel::twoTrainsEachWayThroughOneStation() {
	const MacroscopicModel model = computeMacroscopicModel(twoEachWay(), {{"S", std::nullopt, std::nullopt}});

	// Each train departs from its first station, arrives at and departs from S, and arrives at its last station. F2
	// passes S, so its events there are a pass-through arrival and departure at the same time.
	struct ExpectedEvent {
		std::size_t train;
		const char* station;
		const char* far;
		MacroscopicEventType type;
		double time;
	};
	using Type = MacroscopicEventType;
	const ExpectedEvent expectedEvents[] = {
		{0, "A", "S", Type::Departure, 100}, {0, "S", "A", Type::Arrival, 300}, {0, "S", "C", Type::Departure, 360},
		{0, "C", "S", Type::Arrival, 600}, {1, "A", "S", Type::Departure, 400}, {1, "S", "A", Type::PassArrival, 600},
		{1, "S", "C", Type::PassDeparture, 600}, {1, "C", "S", Type::Arrival, 840}, {2, "C", "S", Type::Departure, 900},
		{2, "S", "C", Type::Arrival, 1100}, {2, "S", "A", Type::Departure, 1160}, {2, "A", "S", Type::Arrival, 1400},
		{3, "C", "S", Type::Departure, 1200}, {3, "S", "C", Type::Arrival, 1400}, {3, "S", "A", Type::Departure, 1460},
		{3, "A", "S", Type::Arrival, 1700}};
	QCOMPARE(model.events.size(), std::size(expectedEvents));
	for (std::size_t index = 0; index < model.events.size(); ++index) {
		const MacroscopicEvent& event = model.events[index];
		QCOMPARE(event.train, expectedEvents[index].train);
		QCOMPARE(event.station, expectedEvents[index].station);
		QCOMPARE(event.farStation, expectedEvents[index].far);
		QCOMPARE(event.type, expectedEvents[index].type);
		QCOMPARE(event.time, expectedEvents[index].time);
	}

	// Events at S (0-based indices): F1 arrives (1) at 300 s and departs (2) at 360 s, F2 passes (5, 6) at 600 s,
	// R1 arrives (9) at 1100 s and departs (10) at 1160 s, R2 arrives (13) at 1400 s and departs (14) at 1460 s.
	// The area of S is the sections that contain S, 3 and 4, so 2 and 5 do not count. Before S lies section 3, after it
	// section 4. The trains enter the area in the order F1 (220 s), F2 (520 s), R1 (1020 s), R2 (1320 s).
	using Process = MacroscopicProcessType;
	const ExpectedProcess expected[] = {
		// Runs and dwells: the differences of the event times.
		{0, 1, Process::Run, 200, std::nullopt},
		{1, 2, Process::Dwell, 60, std::nullopt},
		{2, 3, Process::Run, 240, std::nullopt},
		{4, 5, Process::Run, 200, std::nullopt},
		{5, 6, Process::Thru, 0, std::nullopt},
		{6, 7, Process::Run, 240, std::nullopt},
		{8, 9, Process::Run, 200, std::nullopt},
		{9, 10, Process::Dwell, 60, std::nullopt},
		{10, 11, Process::Run, 240, std::nullopt},
		{12, 13, Process::Run, 200, std::nullopt},
		{13, 14, Process::Dwell, 60, std::nullopt},
		{14, 15, Process::Run, 240, std::nullopt},
		// F1 first. After: F1 420 - 360 = 60. Before: F1 330 - 300 = 30.
		{2, 6, Process::Infra, 80, 80},	  // F2 dep 580 - 600 = -20: 60 + 20; 420 - 340
		{1, 5, Process::Infra, 110, 110}, // F2 arr 520 - 600 = -80: 30 + 80; 330 - 220
		{2, 9, Process::Infra, 140, 80},  // R1 arr 1020 - 1100 = -80: 60 + 80
		{1, 10, Process::Infra, 50, 110}, // R1 dep 1140 - 1160 = -20: 30 + 20
		{2, 13, Process::Infra, 140, 80}, // R2 arr 1320 - 1400 = -80
		{1, 14, Process::Infra, 50, 110}, // R2 dep 1440 - 1460 = -20
		// F2 first. After: 650 - 600 = 50, 650 - 580 = 70. Before: 610 - 600 = 10, 610 - 520 = 90.
		{6, 2, Process::Infra, 70, 70},	 // F1 dep 340 - 360 = -20: 50 + 20
		{5, 1, Process::Infra, 90, 90},	 // F1 arr 220 - 300 = -80: 10 + 80
		{6, 9, Process::Infra, 130, 70}, // 50 + 80
		{5, 10, Process::Infra, 30, 90}, // 10 + 20
		{6, 13, Process::Infra, 130, 70},
		{5, 14, Process::Infra, 30, 90},
		// R1 first. After (arrival): 1110 - 1100 = 10, 1110 - 1020 = 90. Before (departure): 1220 - 1160 = 60, 1220 - 1140 = 80.
		{9, 2, Process::Infra, 30, 90},
		{10, 1, Process::Infra, 140, 80},
		{9, 6, Process::Infra, 30, 90},
		{10, 5, Process::Infra, 140, 80},
		{9, 13, Process::Infra, 90, 90},
		{10, 14, Process::Infra, 80, 80},
		// R2 first. After: 1410 - 1400 = 10, 1410 - 1320 = 90. Before: 1520 - 1460 = 60, 1520 - 1440 = 80.
		{13, 2, Process::Infra, 30, 90},
		{14, 1, Process::Infra, 140, 80},
		{13, 6, Process::Infra, 30, 90},
		{14, 5, Process::Infra, 140, 80},
		{13, 9, Process::Infra, 90, 90},
		{14, 10, Process::Infra, 80, 80},
	};
	QCOMPARE(model.processes.size(), std::size(expected));
	for (std::size_t index = 0; index < model.processes.size(); ++index) {
		const MacroscopicProcess& process = model.processes[index];
		const QByteArray row = QByteArray::number(static_cast<qulonglong>(index));
		QVERIFY2(process.fromEvent == expected[index].from && process.toEvent == expected[index].to, row);
		QVERIFY2(process.type == expected[index].type, row);
		QVERIFY2(process.minimum == expected[index].minimum, row);
		QVERIFY2(process.criticalOccupation == expected[index].criticalOccupation, row);
		// Every headway is above 0, so no process has a maximum.
		QVERIFY2(!process.maximum, row);
		QVERIFY2(!process.scheduled, row);
	}
}

void TestMacroscopicModel::headwaysEqualCapacityPairHeadways() {
	const std::vector<MacroscopicTrain> trains = twoEachWay();
	const MacroscopicModel model = computeMacroscopicModel(trains, {{"S", std::nullopt, std::nullopt}});
	// The Capacity window's pair headway of two trains, each with its occupation of the section on one side of S and
	// the time of its event there as the profile reference.
	const auto occupationOf = [&trains](std::size_t trainIndex, const char* block) {
		for (const MacroscopicOccupation& value : trains[trainIndex].occupations)
			if (value.times.blockId == block)
				return value.times;
		return BlockingTimeDiagramInput();
	};
	int compared = 0;
	for (const MacroscopicProcess& process : model.processes) {
		if (process.type != MacroscopicProcessType::Infra)
			continue;
		const MacroscopicEvent& first = model.events[process.fromEvent];
		const MacroscopicEvent& second = model.events[process.toEvent];
		// After S a forward train departs and a reverse train arrives.
		const bool after = (first.type == MacroscopicEventType::Departure || first.type == MacroscopicEventType::PassDeparture)
			!= trains[first.train].reversed;
		const char* block = after ? "4-B0" : "3-B0";
		CapacityAnalysisTrain leader;
		leader.runtimeId = trains[first.train].description;
		leader.profileReferenceTime = first.time;
		leader.occupations = {occupationOf(first.train, block)};
		CapacityAnalysisTrain follower;
		follower.runtimeId = trains[second.train].description;
		follower.profileReferenceTime = second.time;
		follower.occupations = {occupationOf(second.train, block)};
		const CapacityAnalysisResult result = analyzeCapacity({leader, follower});
		QCOMPARE(result.allPairs.size(), std::size_t(1));
		QVERIFY(result.allPairs[0].hasSharedConstraint);
		QCOMPARE(process.minimum, result.allPairs[0].minimumHeadway);
		++compared;
	}
	QCOMPARE(compared, 24);
}

void TestMacroscopicModel::areaAndMaximumDurations() {
	// F stands at S on section 3-B0 and leaves over 4-B0; R comes over 4-B1 and stands on 3-B1. They share only the
	// sections 2-B0 and 5-B0, which the area of S, 4000 m to 12000 m, holds. F has a timetable point D that it never
	// reached, which has no event.
	const std::vector<MacroscopicTrain> trains = {
		forward("F", 1,
			{timetablePoint("A", 40, 100, 0), timetablePoint("S", 300, 360, kStationM),
				timetablePoint("C", 600, kNotReached, 16000), timetablePoint("D", kNotReached, kNotReached, 20000)},
			{150, 260, 220, 330, 340, 420, 380, 470}),
		reverse("R", 1,
			{timetablePoint("C", 160, 200, 16000), timetablePoint("S", 290, 330, kStationM),
				timetablePoint("A", 500, kNotReached, 0)},
			{230, 280, 250, 300, 320, 380, 340, 420}, "4-B1", "3-B1"),
	};
	const MacroscopicModel model = computeMacroscopicModel(trains, {{"S", std::make_pair(4000.0, 12000.0), std::nullopt}});
	// F: 0 departs from A at 100 s, 1 arrives at S at 300 s, 2 departs at 360 s, 3 arrives at C at 600 s.
	// R: 4 departs from C at 200 s, 5 arrives at S at 290 s, 6 departs at 330 s, 7 arrives at A at 500 s.
	QCOMPARE(model.events.size(), std::size_t(8));
	QCOMPARE(model.events[3].station, "C");
	QCOMPARE(model.events[4].train, std::size_t(1));
	QCOMPARE(model.processes.size(), std::size_t(10));
	// F enters the area first, at 150 s, and R at 230 s.
	struct Expected {
		std::size_t from;
		std::size_t to;
		double minimum;
		double maximum;
	};
	const Expected expected[] = {
		// After S, on 5-B0: (F end 470 - dep 360) - (R start 230 - arr 290) = 110 + 60 = 170; its reverse below is -30,
		// so it gets 170 - (470 - 380) = 80.
		{2, 5, 170, 80},
		// Before S, on 2-B0: (F end 260 - arr 300) - (R start 340 - dep 330) = -40 - 10 = -50; -50 - (260 - 150) = -160.
		{1, 6, -50, -160},
		// After S: (R end 280 - arr 290) - (F start 380 - dep 360) = -10 - 20 = -30; -30 - (280 - 230) = -80.
		{5, 2, -30, -80},
		// Before S: (R end 420 - dep 330) - (F start 150 - arr 300) = 90 + 150 = 240; its reverse is -50, so
		// 240 - (420 - 340) = 160.
		{6, 1, 240, 160},
	};
	for (std::size_t index = 0; index < std::size(expected); ++index) {
		const MacroscopicProcess& process = model.processes[6 + index];
		QCOMPARE(process.type, MacroscopicProcessType::Infra);
		QCOMPARE(process.fromEvent, expected[index].from);
		QCOMPARE(process.toEvent, expected[index].to);
		QCOMPARE(process.minimum, expected[index].minimum);
		QVERIFY(process.maximum);
		QCOMPARE(*process.maximum, expected[index].maximum);
	}

	// Without an area of its own and with no switches, S has only sections 3 and 4, which F and R do not share: no headway.
	QCOMPARE(computeMacroscopicModel(trains, {{"S", std::nullopt, std::nullopt}}).processes.size(), std::size_t(6));

	// When F leaves C at 650 s and the run ends before it reaches D, it still departs from C, towards D.
	std::vector<MacroscopicTrain> ended = trains;
	ended[0].points[2].departure = 650.0;
	const MacroscopicModel endedModel = computeMacroscopicModel(ended, {});
	QCOMPARE(endedModel.events.size(), std::size_t(9));
	QCOMPARE(endedModel.events[4].station, "C");
	QCOMPARE(endedModel.events[4].farStation, "D");
	QCOMPARE(endedModel.events[4].type, MacroscopicEventType::Departure);
	QCOMPARE(endedModel.events[4].time, 650.0);
	QCOMPARE(endedModel.processes[3].type, MacroscopicProcessType::Dwell);
	QCOMPARE(endedModel.processes[3].minimum, 50.0);
}

void TestMacroscopicModel::defaultInterlockingArea() {
	// Layout around station S (1000 m), with the stop of Other at 0 m and of C at 2000 m:
	//   [0, 400]    open line (plain, holds station Other)
	//   [400, 600]  outer left switch (SW_OUT_L), on the side of S of halfway to Other
	//   [600, 800]  inner left switch (SW_IN_L)
	//   [800, 1200] platform block (P1 for F, P2 for R; holds station S)
	//   [1200, 1400] plain throat block between platform and right siding switch
	//   [1400, 1600] right switch (SW_R)
	//   [1600, 2000] open line (plain)
	// Adjacent switch walk reaches SW_IN_L and SW_OUT_L on the left, while defaultExtentM bridges the plain throat on the right.
	auto makeTrain = [](const char* name, bool reversed, const char* platform, double offset) {
		MacroscopicTrain t;
		t.description = name;
		t.number = 1;
		t.reversed = reversed;
		t.points = reversed
			? std::vector<MacroscopicTimetablePoint>{timetablePoint("C", 0 + offset, 20 + offset, 2000),
				  timetablePoint("S", 100 + offset, 140 + offset, 1000),
				  timetablePoint("Other", 260 + offset, kNotReached, 0)}
			: std::vector<MacroscopicTimetablePoint>{timetablePoint("Other", 0 + offset, 20 + offset, 0),
				  timetablePoint("S", 100 + offset, 140 + offset, 1000),
				  timetablePoint("C", 260 + offset, kNotReached, 2000)};
		t.routeSections = {
			{0, 400, std::make_pair(100.0, 200.0), {"Other"}}, // switch inside Other's section must never be crossed into
			{400, 600, std::make_pair(520.0, 580.0), {}},
			{600, 800, std::make_pair(650.0, 750.0), {}},
			{800, 1200, std::nullopt, {"S"}},
			{1200, 1400, std::nullopt, {}},
			{1400, 1600, std::make_pair(1450.0, 1550.0), {}},
			{1600, 2000, std::nullopt, {}},
		};
		if (reversed) {
			std::reverse(t.routeSections.begin(), t.routeSections.end());
			for (MacroscopicSection& section : t.routeSections)
				std::swap(section.geoStartM, section.geoEndM);
		}
		// Only SW_OUT_L (before S) and SW_R (after S) are shared; platforms P1/P2 and throat T1/T2 are separate.
		t.occupations = {
			occupation("OTHER_SW", 0, 400, 10 + offset, 40 + offset),
			occupation("SW_OUT_L", 400, 600, 40 + offset, 80 + offset),
			occupation("SW_IN_L_SEP", 600, 800, 60 + offset, 100 + offset),
			occupation(platform, 800, 1200, 80 + offset, 150 + offset),
			occupation(reversed ? "THROAT_R" : "THROAT_F", 1200, 1400, 130 + offset, 170 + offset),
			occupation("SW_R", 1400, 1600, 150 + offset, 190 + offset),
			occupation("OPEN_R", 1600, 2000, 180 + offset, 230 + offset),
		};
		if (reversed) {
			for (MacroscopicOccupation& occ : t.occupations)
				std::swap(occ.geoStartM, occ.geoEndM);
		}
		return t;
	};
	const std::vector<MacroscopicTrain> trains = {
		makeTrain("F", false, "P1", 0.0),
		makeTrain("R", true, "P2", 200.0),
	};

	// With defaultExtentM covering the siding from 650 to 1550, both SW_OUT_L (via consecutive switch walk) and SW_R (via
	// defaultExtentM bridging the plain throat) are included, while OTHER_SW is stopped by Other's section.
	const MacroscopicModel withInterlocking = computeMacroscopicModel(trains, {{"S", std::nullopt, std::make_pair(650.0, 1550.0)}});
	int infraCount = 0;
	for (const MacroscopicProcess& process : withInterlocking.processes) {
		if (process.type != MacroscopicProcessType::Infra)
			continue;
		++infraCount;
		// Neither train shares OTHER_SW inside S's area; every critical occupation is 40 s (SW_OUT_L or SW_R).
		QVERIFY(process.criticalOccupation);
		QCOMPARE(*process.criticalOccupation, 40.0);
	}
	QCOMPARE(infraCount, 4); // F->R and R->F on both sides of S

	// Without defaultExtentM, the plain throat block stops the right walk before SW_R, so only SW_OUT_L (before S) counts.
	const MacroscopicModel switchWalkOnly = computeMacroscopicModel(trains, {{"S", std::nullopt, std::nullopt}});
	int walkOnlyInfra = 0;
	for (const MacroscopicProcess& process : switchWalkOnly.processes)
		if (process.type == MacroscopicProcessType::Infra)
			++walkOnlyInfra;
	QCOMPARE(walkOnlyInfra, 2);

	// Explicit extentM covering only the platform [800, 1200] overrides both defaultExtentM and switchExtentM -> 0 headways.
	const MacroscopicModel explicitArea = computeMacroscopicModel(
		trains, {{"S", std::make_pair(800.0, 1200.0), std::make_pair(650.0, 1550.0)}});
	for (const MacroscopicProcess& process : explicitArea.processes)
		QVERIFY(process.type != MacroscopicProcessType::Infra);
}

void TestMacroscopicModel::neighbouringStationsShareNoSwitches() {
	// The throat switch sections of S and T follow each other without a station name or a plain section between them:
	//   [0, 800]     open line (holds A, stop at 0)
	//   [800, 1200]  platform of S (stop at 1000)
	//   [1200, 1450] throat switch of S (1250 to 1300)
	//   [1450, 1800] throat switch of T (1600 to 1700)
	//   [1800, 2200] platform of T (stop at 2000)
	//   [2200, 3000] open line (holds C, stop at 2600)
	// Halfway between S and T lies at 1500 m, so S takes in only its own switch and T only its own. F runs A, S, T, C and
	// R the other way; of the throat blocks they share only `shared`, so the headways show which area holds it.
	const auto makeTrain = [](const char* name, bool reversed, const std::string& shared) {
		const auto block = [name, &shared](const std::string& id) { return id == shared ? id : id + name; };
		MacroscopicTrain value;
		value.description = name;
		value.number = 1;
		value.reversed = reversed;
		value.routeSections = {{0, 800, std::nullopt, {"A"}}, {800, 1200, std::nullopt, {"S"}},
			{1200, 1450, std::make_pair(1250.0, 1300.0), {}}, {1450, 1800, std::make_pair(1600.0, 1700.0), {}},
			{1800, 2200, std::nullopt, {"T"}}, {2200, 3000, std::nullopt, {"C"}}};
		if (!reversed) {
			value.points = {timetablePoint("A", 0, 20, 0), timetablePoint("S", 100, 140, 1000),
				timetablePoint("T", 260, 300, 2000), timetablePoint("C", 420, kNotReached, 2600)};
			value.occupations = {occupation(block("PS").c_str(), 800, 1200, 80, 150),
				occupation(block("SWS").c_str(), 1200, 1450, 130, 170),
				occupation(block("SWT").c_str(), 1450, 1800, 160, 200),
				occupation(block("PT").c_str(), 1800, 2200, 240, 310)};
			return value;
		}
		std::reverse(value.routeSections.begin(), value.routeSections.end());
		for (MacroscopicSection& section : value.routeSections)
			std::swap(section.geoStartM, section.geoEndM);
		value.points = {timetablePoint("C", 500, 520, 2600), timetablePoint("T", 600, 640, 2000),
			timetablePoint("S", 760, 800, 1000), timetablePoint("A", 920, kNotReached, 0)};
		value.occupations = {occupation(block("PT").c_str(), 2200, 1800, 580, 650),
			occupation(block("SWT").c_str(), 1800, 1450, 630, 670),
			occupation(block("SWS").c_str(), 1450, 1200, 660, 700),
			occupation(block("PS").c_str(), 1200, 800, 740, 810)};
		return value;
	};
	struct Case {
		const char* shared;
		std::optional<std::pair<double, double>> clusterOfS;
		std::optional<std::pair<double, double>> clusterOfT;
		int headwaysAtS;
		int headwaysAtT;
	};
	const Case cases[] = {
		// The switch of S gives the two headways after S, that of T the two before T.
		{"SWS", std::nullopt, std::nullopt, 2, 0},
		{"SWT", std::nullopt, std::nullopt, 0, 2},
		// A switch cluster of its own does not let a station take in the switch of its neighbour.
		{"SWS", std::make_pair(1250.0, 1300.0), std::make_pair(1600.0, 1700.0), 2, 0},
		{"SWT", std::make_pair(1250.0, 1300.0), std::make_pair(1600.0, 1700.0), 0, 2},
		// When the cluster of T holds the switch on the side of S, as a siding of T would, S stops before it.
		{"SWS", std::nullopt, std::make_pair(1250.0, 1300.0), 0, 2},
	};
	for (const Case& testCase : cases) {
		const MacroscopicModel model = computeMacroscopicModel(
			{makeTrain("F", false, testCase.shared), makeTrain("R", true, testCase.shared)},
			{{"S", std::nullopt, testCase.clusterOfS}, {"T", std::nullopt, testCase.clusterOfT}});
		int headwaysAtS = 0;
		int headwaysAtT = 0;
		for (const MacroscopicProcess& process : model.processes) {
			if (process.type != MacroscopicProcessType::Infra)
				continue;
			const std::string& station = model.events[process.fromEvent].station;
			if (station == "S")
				++headwaysAtS;
			else if (station == "T")
				++headwaysAtT;
		}
		QCOMPARE(headwaysAtS, testCase.headwaysAtS);
		QCOMPARE(headwaysAtT, testCase.headwaysAtT);
	}
}

void TestMacroscopicModel::repeatedCallsAtStation() {
	// Train A calls at S twice: first a long stop [100, 500], then a second visit [700, 730].
	// Its departure from call 1 occupies exit block 4-B0 during [490, 540] (midpoint 515, closer in interval distance to
	// [100, 500] than to [700, 730], even though midpoint 515 would be closer to 715 than to 300!).
	MacroscopicTrain loopTrain;
	loopTrain.description = "Loop";
	loopTrain.number = 1;
	loopTrain.points = {
		timetablePoint("A", 0, 20, 0),
		timetablePoint("S", 100, 500, kStationM),
		timetablePoint("Turn", 600, 620, 12000),
		timetablePoint("S", 700, 730, kStationM),
		timetablePoint("C", 900, kNotReached, 16000),
	};
	loopTrain.routeSections = {{6000, 8000, std::nullopt, {"S"}}, {8000, 10000, std::nullopt, {"S"}}};
	loopTrain.occupations = {
		occupation("3-B0", 6000, 8000, 70, 130),   // call 1 arrival
		occupation("4-B0", 8000, 10000, 490, 540), // call 1 departure (after long dwell)
		occupation("3-B0", 6000, 8000, 670, 720),  // call 2 arrival
		occupation("4-B0", 8000, 10000, 710, 780), // call 2 departure
	};

	MacroscopicTrain other = forward("Other", 2,
		{timetablePoint("A", 200, 250, 0), timetablePoint("S", 400, 430, kStationM),
			timetablePoint("C", 600, kNotReached, 16000)},
		{300, 360, 350, 420, 410, 470, 450, 520});

	const MacroscopicModel model = computeMacroscopicModel({loopTrain, other}, {{"S", std::nullopt, std::nullopt}});
	// Loop has 8 events: A dep (0), S1 arr (1), S1 dep (2), Turn arr (3), Turn dep (4), S2 arr (5), S2 dep (6), C arr (7).
	// Other has 4 events: A dep (8), S arr (9), S dep (10), C arr (11).
	QCOMPARE(model.events.size(), std::size_t(12));

	// Check headways for both calls of Loop against Other, on both sides of S (8 infra processes total).
	int infraCount = 0;
	bool sawCall1After = false;
	bool sawCall2After = false;
	bool sawCall1Before = false;
	bool sawCall2Before = false;
	for (const MacroscopicProcess& process : model.processes) {
		if (process.type != MacroscopicProcessType::Infra)
			continue;
		++infraCount;
		// Call 1 departure (event 2, time 500) -> Other departure (event 10, time 430) on 4-B0:
		// (540 - 500) - (410 - 430) = 40 - (-20) = 60.
		if (process.fromEvent == 2 && process.toEvent == 10) {
			sawCall1After = true;
			QCOMPARE(process.minimum, 60.0);
			QCOMPARE(process.criticalOccupation, std::optional<double>(50.0));
		}
		// Call 2 departure (event 6, time 730) -> Other departure (event 10, time 430) on 4-B0:
		// (780 - 730) - (410 - 430) = 50 - (-20) = 70.
		if (process.fromEvent == 6 && process.toEvent == 10) {
			sawCall2After = true;
			QCOMPARE(process.minimum, 70.0);
			QCOMPARE(process.criticalOccupation, std::optional<double>(70.0));
		}
		// Call 1 arrival (event 1, time 100) -> Other arrival (event 9, time 400) on 3-B0:
		// (130 - 100) - (350 - 400) = 30 - (-50) = 80.
		if (process.fromEvent == 1 && process.toEvent == 9) {
			sawCall1Before = true;
			QCOMPARE(process.minimum, 80.0);
		}
		// Call 2 arrival (event 5, time 700) -> Other arrival (event 9, time 400) on 3-B0:
		// (720 - 700) - (350 - 400) = 20 - (-50) = 70.
		if (process.fromEvent == 5 && process.toEvent == 9) {
			sawCall2Before = true;
			QCOMPARE(process.minimum, 70.0);
		}
	}
	QCOMPARE(infraCount, 8);
	QVERIFY(sawCall1After);
	QVERIFY(sawCall2After);
	QVERIFY(sawCall1Before);
	QVERIFY(sawCall2Before);
}

void TestMacroscopicModel::callsAtTwoPlatformsOfOneVisit() {
	// Two platforms of S follow each other on the route, at 6000 and at 8000 m. Each train passes the first and stops at the second. Its
	// blocking time on section 3 between them is nearest in time to the stop, and counts for both calls.
	const std::vector<MacroscopicTrain> trains = {
		forward("F1", 1,
			{timetablePoint("A", 0, 20, 0), timetablePoint("S", 100, 100, 6000), timetablePoint("S", 130, 200, kStationM),
				timetablePoint("C", 400, kNotReached, 16000)},
			{60, 110, 90, 215, 190, 260, 230, 300}),
		forward("F2", 2,
			{timetablePoint("A", 300, 320, 0), timetablePoint("S", 400, 400, 6000), timetablePoint("S", 430, 500, kStationM),
				timetablePoint("C", 700, kNotReached, 16000)},
			{355, 410, 380, 515, 485, 560, 530, 600}),
	};
	const MacroscopicModel model = computeMacroscopicModel(trains, {{"S", std::nullopt, std::nullopt}});
	// F1: A dep (0), S arr and dep at 6000 m (1, 2), at 8000 m (3, 4), C arr (5). F2: the same from 6.
	QCOMPARE(model.events.size(), std::size_t(12));
	const std::vector<ExpectedProcess> expected = {
		// On section 3 after the first platform: (215 - 100) - (380 - 400) = 135, and (515 - 400) - (90 - 100) = 125.
		{2, 8, MacroscopicProcessType::Infra, 135, 125},
		{8, 2, MacroscopicProcessType::Infra, 125, 135},
		// On section 2 before it: (110 - 100) - (355 - 400) = 55, and (410 - 400) - (60 - 100) = 50.
		{1, 7, MacroscopicProcessType::Infra, 55, 50},
		{7, 1, MacroscopicProcessType::Infra, 50, 55},
		// On section 4 after the second platform: (260 - 200) - (485 - 500) = 75, and (560 - 500) - (190 - 200) = 70.
		{4, 10, MacroscopicProcessType::Infra, 75, 70},
		{10, 4, MacroscopicProcessType::Infra, 70, 75},
		// On section 3 before it: (215 - 130) - (380 - 430) = 135, and (515 - 430) - (90 - 130) = 125.
		{3, 9, MacroscopicProcessType::Infra, 135, 125},
		{9, 3, MacroscopicProcessType::Infra, 125, 135},
	};
	std::size_t headways = 0;
	for (const MacroscopicProcess& process : model.processes) {
		if (process.type != MacroscopicProcessType::Infra)
			continue;
		++headways;
		const auto match = std::find_if(expected.begin(), expected.end(),
			[&process](const ExpectedProcess& value) { return value.from == process.fromEvent && value.to == process.toEvent; });
		QVERIFY2(match != expected.end(), qPrintable(QString("%1 to %2").arg(process.fromEvent).arg(process.toEvent)));
		QCOMPARE(process.minimum, match->minimum);
		QCOMPARE(process.criticalOccupation, match->criticalOccupation);
	}
	QCOMPARE(headways, expected.size());
}

void TestMacroscopicModel::scheduledDurations() {
	// F1 has planned times at every stop; F2 passes S with planned times at A and S, but missing planned arrival at C.
	const std::vector<MacroscopicTrain> trains = {
		forward("F1", 1,
			{{"A", 40, 100, 0, std::nullopt, 90.0}, {"S", 300, 360, kStationM, 280.0, 340.0},
				{"C", 600, kNotReached, 16000, 580.0, std::nullopt}},
			{150, 260, 220, 330, 340, 420, 380, 470}),
		forward("F2", 2,
			{{"A", 340, 400, 0, std::nullopt, 390.0}, {"S", 600, 600, kStationM, 590.0, 590.0},
				{"C", 840, kNotReached, 16000, std::nullopt, std::nullopt}},
			{450, 560, 520, 610, 580, 650, 620, 700}),
	};
	const MacroscopicModel model = computeMacroscopicModel(trains, {{"S", std::nullopt, std::nullopt}});
	// Processes: 6 train processes + 4 infra processes (F1->F2 and F2->F1 on both sides of S).
	QCOMPARE(model.processes.size(), std::size_t(10));
	QCOMPARE(model.processes[0].scheduled, std::optional<double>(190.0)); // F1 run A->S: 280 - 90
	QCOMPARE(model.processes[1].scheduled, std::optional<double>(60.0));  // F1 dwell S: 340 - 280
	QCOMPARE(model.processes[2].scheduled, std::optional<double>(240.0)); // F1 run S->C: 580 - 340
	QCOMPARE(model.processes[3].scheduled, std::optional<double>(200.0)); // F2 run A->S: 590 - 390
	QCOMPARE(model.processes[4].scheduled, std::optional<double>(0.0));	  // F2 thru S: 590 - 590
	QVERIFY(!model.processes[5].scheduled);								  // F2 run S->C: missing planned arrival at C
	// Infra headways carry planned_to - planned_from, positive one way and negative the other.
	QCOMPARE(model.processes[6].scheduled, std::optional<double>(250.0));  // F1 dep 340 -> F2 dep 590
	QCOMPARE(model.processes[7].scheduled, std::optional<double>(310.0));  // F1 arr 280 -> F2 arr 590
	QCOMPARE(model.processes[8].scheduled, std::optional<double>(-250.0)); // F2 dep 590 -> F1 dep 340
	QCOMPARE(model.processes[9].scheduled, std::optional<double>(-310.0)); // F2 arr 590 -> F1 arr 280
}

void TestMacroscopicModel::midRouteStartKeepsDepartureAndHeadways() {
	// Short-turned / standby train starts at S with arrival = -1 and departure = 200, after an unreached earlier stop A.
	const MacroscopicTrain shortTurn = forward("ST", 1,
		{{"A", kNotReached, kNotReached, 0, std::nullopt, 50.0}, {"S", -1.0, 200.0, kStationM, std::nullopt, 195.0},
			{"C", 420.0, kNotReached, 16000, 410.0, std::nullopt}},
		{0, 0, 0, 0, 190, 270, 250, 320});
	// Normal train sharing exit block 4-B0 after S.
	const MacroscopicTrain normal = forward("N1", 2,
		{{"A", 40, 100, 0, std::nullopt, 100.0}, {"S", 300, 360, kStationM, 300.0, 360.0},
			{"C", 600, kNotReached, 16000, 600.0, std::nullopt}},
		{150, 260, 220, 330, 340, 420, 380, 470});

	const MacroscopicModel model = computeMacroscopicModel({shortTurn, normal}, {{"S", std::nullopt, std::nullopt}});
	// ST events: 0 departs from S at 200 s (toward C), 1 arrives at C at 420 s (no arrival at S).
	// N1 events: 2 departs A, 3 arrives S, 4 departs S, 5 arrives C.
	QCOMPARE(model.events.size(), std::size_t(6));
	QCOMPARE(model.events[0].station, "S");
	QCOMPARE(model.events[0].farStation, "C");
	QCOMPARE(model.events[0].type, MacroscopicEventType::Departure);
	QCOMPARE(model.events[0].time, 200.0);
	QCOMPARE(model.events[1].station, "C");
	QCOMPARE(model.events[1].farStation, "S");
	QCOMPARE(model.events[1].type, MacroscopicEventType::Arrival);
	QCOMPARE(model.events[1].time, 420.0);

	// First process is ST's run S -> C (220 s actual, 215 s scheduled).
	QCOMPARE(model.processes[0].fromEvent, std::size_t(0));
	QCOMPARE(model.processes[0].toEvent, std::size_t(1));
	QCOMPARE(model.processes[0].type, MacroscopicProcessType::Run);
	QCOMPARE(model.processes[0].minimum, 220.0);
	QCOMPARE(model.processes[0].scheduled, std::optional<double>(215.0));

	// Both directions of the after-S headway between ST dep (0) and N1 dep (4) exist on 4-B0.
	bool sawStToN1 = false;
	bool sawN1ToSt = false;
	for (const MacroscopicProcess& process : model.processes) {
		if (process.type != MacroscopicProcessType::Infra)
			continue;
		if (process.fromEvent == 0 && process.toEvent == 4) {
			sawStToN1 = true;
			// (270 - 200) - (340 - 360) = 70 - (-20) = 90
			QCOMPARE(process.minimum, 90.0);
			QCOMPARE(process.scheduled, std::optional<double>(165.0));
		}
		if (process.fromEvent == 4 && process.toEvent == 0) {
			sawN1ToSt = true;
			// (420 - 360) - (190 - 200) = 60 - (-10) = 70
			QCOMPARE(process.minimum, 70.0);
			QCOMPARE(process.scheduled, std::optional<double>(-165.0));
		}
	}
	QVERIFY(sawStToN1);
	QVERIFY(sawN1ToSt);

	// Also verify k > 0 with arrival = -1 and valid departure creates a departure without creating an arrival.
	const MacroscopicTrain laterMissingArrival = forward("L1", 1,
		{timetablePoint("A", 10, 50, 0), timetablePoint("S", -1.0, 220.0, kStationM),
			timetablePoint("C", 400.0, kNotReached, 16000)},
		{60, 120, 100, 180, 210, 290, 280, 360});
	const MacroscopicModel laterModel = computeMacroscopicModel({laterMissingArrival}, {});
	QCOMPARE(laterModel.events.size(), std::size_t(3));
	QCOMPARE(laterModel.events[0].type, MacroscopicEventType::Departure);
	QCOMPARE(laterModel.events[1].station, "S");
	QCOMPARE(laterModel.events[1].type, MacroscopicEventType::Departure);
	QCOMPARE(laterModel.events[1].time, 220.0);
	QCOMPARE(laterModel.events[2].type, MacroscopicEventType::Arrival);
}

void TestMacroscopicModel::writesResearchFormatAndOverviewSwitch() {
	const std::vector<MacroscopicTrain> trains = {
		forward("F, 1", 7,
			{{"A", 40, 100, 0, std::nullopt, 95.0}, {"S", 300, 360, kStationM, 290.0, 350.0},
				{"C", 600, kNotReached, 16000, 590.0, std::nullopt}},
			{150, 260, 220, 330, 340, 420, 380, 470}),
		reverse("R", 1,
			{{"C", 160, 200, 16000, std::nullopt, 200.0}, {"S", 290, 330, kStationM, 295.0, std::nullopt},
				{"A", 500, kNotReached, 0, 500.0, std::nullopt}},
			{230, 280, 250, 300, 320, 380, 340, 420}, "4-B1", "3-B1"),
	};
	MacroscopicModel model = computeMacroscopicModel(trains, {{"S", std::make_pair(4000.0, 12000.0), std::nullopt}});
	model.processes.resize(8);
	model.processes[7].minimum = 0.5;

	QTemporaryDir folder;
	writeMacroscopicModelFiles(trains, model, folder.path().toStdString());
	// A name with a comma is quoted; segmentno is 1; track is empty; a field without a value is empty; rows end with a
	// line feed alone, as the research format writes them.
	const std::string expectedEvents =
		"event_id,line_id,hourlyrunno,direction,segmentno,station_abbr,farstation_abbr,event_type,time,track\n"
		"1,\"F, 1\",7,0,1,A,S,0-dep,100,\n"
		"2,\"F, 1\",7,0,1,S,A,3-arr,300,\n"
		"3,\"F, 1\",7,0,1,S,C,0-dep,360,\n"
		"4,\"F, 1\",7,0,1,C,S,3-arr,600,\n"
		"5,R,1,1,1,C,S,0-dep,200,\n"
		"6,R,1,1,1,S,C,3-arr,290,\n"
		"7,R,1,1,1,S,A,0-dep,330,\n"
		"8,R,1,1,1,A,S,3-arr,500,\n";
	const std::string expectedProcesses =
		"from_event_id,to_event_id,mindur,scheddur,maxdur,process_type\n"
		"1,2,200,195,,run\n"
		"2,3,60,60,,dwell\n"
		"3,4,240,240,,run\n"
		"5,6,90,95,,run\n"
		"6,7,40,,,dwell\n"
		"7,8,170,,,run\n"
		"3,6,170,-55,80,infra\n"
		"2,7,0.5,,-160,infra\n";
	QCOMPARE(readText(folder.filePath("Events.csv")), expectedEvents);
	QCOMPARE(readText(folder.filePath("Processes.csv")), expectedProcesses);
	QCOMPARE(readText(folder.filePath("Processes_And_Connected_Events_Overview.csv")),
		std::string("Process_ID, Process_Type, Event_1_Type, Line1_ID, Direction_Line1, Station1_ID, Time_Event1,"
					" Event_2_Type, Line2_ID, Direction_Line2, Station2_ID, Time_Event2, MinDur, MaxDur, SchedDur\n"
					"1,run,0-dep,\"F, 1\",0,A,100,3-arr,\"F, 1\",0,S,300,200,,195\n"
					"2,dwell,3-arr,\"F, 1\",0,S,300,0-dep,\"F, 1\",0,S,360,60,,60\n"
					"3,run,0-dep,\"F, 1\",0,S,360,3-arr,\"F, 1\",0,C,600,240,,240\n"
					"4,run,0-dep,R,1,C,200,3-arr,R,1,S,290,90,,95\n"
					"5,dwell,3-arr,R,1,S,290,0-dep,R,1,S,330,40,,\n"
					"6,run,0-dep,R,1,S,330,3-arr,R,1,A,500,170,,\n"
					"7,infra,0-dep,\"F, 1\",0,S,360,3-arr,R,1,S,290,170,80,-55\n"
					"8,infra,3-arr,\"F, 1\",0,S,300,0-dep,R,1,S,330,0.5,-160,\n"));
}

void TestMacroscopicModel::matchesIndependentResearchFormula() {
	// Hand-made 3-train, 1-station-with-switches, both-directions test checked against an independent encoding of the
	// research Capacity.cpp formulas (no shared helper from BlockingTimeCore or CapacityAnalysis).
	// Station S is at 1000 m with left switch SW_L (600..800 m) and right switch SW_R (1200..1400 m).
	// F1 (forward) uses P1 (800..1200 m), F2 (forward, passing through S) uses P2 (800..1200 m), R1 (reverse) uses P1.
	auto makeSections = [](bool reversed) {
		std::vector<MacroscopicSection> sections = {
			{0, 600, std::nullopt, {"A"}},
			{600, 800, std::make_pair(650.0, 750.0), {}},
			{800, 1200, std::nullopt, {"S"}},
			{1200, 1400, std::make_pair(1250.0, 1350.0), {}},
			{1400, 2000, std::nullopt, {"C"}},
		};
		if (reversed) {
			std::reverse(sections.begin(), sections.end());
			for (MacroscopicSection& section : sections)
				std::swap(section.geoStartM, section.geoEndM);
		}
		return sections;
	};

	MacroscopicTrain f1;
	f1.description = "F1";
	f1.number = 1;
	f1.reversed = false;
	f1.points = {{"A", 0, 50, 0, std::nullopt, 50.0}, {"S", 200, 260, 1000, 200.0, 250.0},
		{"C", 400, kNotReached, 2000, 390.0, std::nullopt}};
	f1.routeSections = makeSections(false);
	f1.occupations = {
		occupation("L0", 0, 600, 40, 120),
		occupation("SW_L", 600, 800, 110, 175),
		occupation("P1", 800, 1200, 160, 275),
		occupation("SW_R", 1200, 1400, 255, 315),
		occupation("R0", 1400, 2000, 300, 395),
	};

	MacroscopicTrain f2;
	f2.description = "F2";
	f2.number = 2;
	f2.reversed = false;
	f2.points = {{"A", 180, 220, 0, std::nullopt, 220.0}, {"S", 350, 350, 1000, 350.0, 350.0},
		{"C", 480, kNotReached, 2000, 480.0, std::nullopt}};
	f2.routeSections = makeSections(false);
	f2.occupations = {
		occupation("L0", 0, 600, 210, 285),
		occupation("SW_L", 600, 800, 275, 330),
		occupation("P2", 800, 1200, 315, 370),
		occupation("SW_R", 1200, 1400, 345, 405),
		occupation("R0", 1400, 2000, 390, 475),
	};

	// R1 enters from C early enough on SW_R so (R1 -> F1) has a negative headway, exercising maxdur = mindur - criticalOcc.
	MacroscopicTrain r1;
	r1.description = "R1";
	r1.number = 1;
	r1.reversed = true;
	r1.points = {{"C", 50, 90, 2000, std::nullopt, 90.0}, {"S", 210, 240, 1000, 210.0, 240.0},
		{"A", 370, kNotReached, 0, 370.0, std::nullopt}};
	r1.routeSections = makeSections(true);
	r1.occupations = {
		occupation("R0", 2000, 1400, 85, 165),
		occupation("SW_R", 1400, 1200, 150, 195),
		occupation("P1", 1200, 800, 185, 255),
		occupation("SW_L", 800, 600, 245, 300),
		occupation("L0", 600, 0, 285, 365),
	};

	const std::vector<MacroscopicTrain> trains = {f1, f2, r1};
	const MacroscopicModel actual = computeMacroscopicModel(trains, {{"S", std::nullopt, std::nullopt}});

	// Independent research reference implementation for this 1-station interlocking area [650, 1350].
	struct RefEvent {
		std::size_t train;
		std::string station;
		std::string farStation;
		MacroscopicEventType type;
		double time;
		std::optional<double> planned;
	};
	struct RefProcess {
		std::size_t from;
		std::size_t to;
		MacroscopicProcessType type;
		double minimum;
		std::optional<double> maximum;
		std::optional<double> criticalOcc;
		std::optional<double> scheduled;
	};
	std::vector<RefEvent> refEvents;
	std::vector<std::pair<std::size_t, std::size_t>> stationEventOfTrain(trains.size());
	for (std::size_t ti = 0; ti < trains.size(); ++ti) {
		const MacroscopicTrain& tr = trains[ti];
		for (std::size_t pi = 0; pi < tr.points.size(); ++pi) {
			const MacroscopicTimetablePoint& pt = tr.points[pi];
			const bool pass = pt.arrival >= 0.0 && pt.departure >= 0.0 && pt.arrival == pt.departure;
			std::size_t arrIdx = 0;
			std::size_t depIdx = 0;
			if (pi > 0) {
				arrIdx = refEvents.size();
				refEvents.push_back({ti, pt.station, tr.points[pi - 1].station,
					pass ? MacroscopicEventType::PassArrival : MacroscopicEventType::Arrival, pt.arrival, pt.plannedArrival});
			}
			if (pi + 1 < tr.points.size()) {
				depIdx = refEvents.size();
				refEvents.push_back({ti, pt.station, tr.points[pi + 1].station,
					pass ? MacroscopicEventType::PassDeparture : MacroscopicEventType::Departure, pt.departure,
					pt.plannedDeparture});
			}
			if (pt.station == "S")
				stationEventOfTrain[ti] = {arrIdx, depIdx};
		}
	}

	std::vector<RefProcess> refProcesses;
	for (std::size_t i = 1; i < refEvents.size(); ++i) {
		if (refEvents[i - 1].train != refEvents[i].train)
			continue;
		MacroscopicProcessType kind = MacroscopicProcessType::Run;
		if (refEvents[i - 1].station == refEvents[i].station)
			kind = refEvents[i - 1].time == refEvents[i].time ? MacroscopicProcessType::Thru : MacroscopicProcessType::Dwell;
		std::optional<double> sched;
		if (refEvents[i - 1].planned && refEvents[i].planned)
			sched = *refEvents[i].planned - *refEvents[i - 1].planned;
		refProcesses.push_back({i - 1, i, kind, refEvents[i].time - refEvents[i - 1].time, std::nullopt, std::nullopt, sched});
	}

	// Trains entering interlocking [650, 1350], sorted by earliest startOccTime inside [650, 1350].
	struct RefEntry {
		std::size_t train;
		double entry;
		std::vector<MacroscopicOccupation> before;
		std::vector<MacroscopicOccupation> after;
	};
	std::vector<RefEntry> entries;
	for (std::size_t ti = 0; ti < trains.size(); ++ti) {
		RefEntry entry{ti, std::numeric_limits<double>::infinity(), {}, {}};
		for (const MacroscopicOccupation& occ : trains[ti].occupations) {
			const double lo = std::min(occ.geoStartM, occ.geoEndM);
			const double hi = std::max(occ.geoStartM, occ.geoEndM);
			if (!(lo < 1350.0 && hi > 650.0))
				continue;
			entry.entry = std::min(entry.entry, occ.times.startOccTime);
			if (lo < 1000.0)
				entry.before.push_back(occ);
			if (hi > 1000.0)
				entry.after.push_back(occ);
		}
		entries.push_back(std::move(entry));
	}
	std::stable_sort(entries.begin(), entries.end(), [](const RefEntry& a, const RefEntry& b) { return a.entry < b.entry; });

	const std::size_t firstRefInfra = refProcesses.size();
	for (const RefEntry& first : entries) {
		for (const RefEntry& second : entries) {
			if (first.train == second.train)
				continue;
			for (const bool after : {true, false}) {
				const std::size_t ev1 = (after != trains[first.train].reversed) ? stationEventOfTrain[first.train].second
																				: stationEventOfTrain[first.train].first;
				const std::size_t ev2 = (after != trains[second.train].reversed) ? stationEventOfTrain[second.train].second
																				 : stationEventOfTrain[second.train].first;
				const auto& blocks1 = after ? first.after : first.before;
				const auto& blocks2 = after ? second.after : second.before;
				double maxHeadway = -std::numeric_limits<double>::infinity();
				double criticalOcc = 0.0;
				bool hasShared = false;
				for (const MacroscopicOccupation& b1 : blocks1) {
					for (const MacroscopicOccupation& b2 : blocks2) {
						if (b1.times.blockId != b2.times.blockId)
							continue;
						// Research Capacity.cpp formula: h = (end1 - t1) - (start2 - t2)
						const double h = (b1.times.endOccTime - refEvents[ev1].time)
							- (b2.times.startOccTime - refEvents[ev2].time);
						if (!hasShared || h > maxHeadway) {
							hasShared = true;
							maxHeadway = h;
							criticalOcc = b1.times.endOccTime - b1.times.startOccTime;
						}
					}
				}
				if (hasShared) {
					std::optional<double> sched;
					if (refEvents[ev1].planned && refEvents[ev2].planned)
						sched = *refEvents[ev2].planned - *refEvents[ev1].planned;
					refProcesses.push_back({ev1, ev2, MacroscopicProcessType::Infra, maxHeadway, std::nullopt, criticalOcc, sched});
				}
			}
		}
	}
	for (std::size_t i = firstRefInfra; i < refProcesses.size(); ++i) {
		if (refProcesses[i].minimum <= 0.0) {
			refProcesses[i].maximum = refProcesses[i].minimum - *refProcesses[i].criticalOcc;
			for (std::size_t j = firstRefInfra; j < refProcesses.size(); ++j) {
				if (refProcesses[j].from == refProcesses[i].to && refProcesses[j].to == refProcesses[i].from)
					refProcesses[j].maximum = refProcesses[j].minimum - *refProcesses[j].criticalOcc;
			}
		}
	}

	QCOMPARE(actual.events.size(), refEvents.size());
	for (std::size_t i = 0; i < refEvents.size(); ++i) {
		QCOMPARE(actual.events[i].train, refEvents[i].train);
		QCOMPARE(actual.events[i].station, refEvents[i].station);
		QCOMPARE(actual.events[i].farStation, refEvents[i].farStation);
		QCOMPARE(actual.events[i].type, refEvents[i].type);
		QCOMPARE(actual.events[i].time, refEvents[i].time);
		QCOMPARE(actual.events[i].plannedTime, refEvents[i].planned);
	}

	QCOMPARE(actual.processes.size(), refProcesses.size());
	int negativeCount = 0;
	for (std::size_t i = 0; i < refProcesses.size(); ++i) {
		const QByteArray row = QByteArray::number(static_cast<qulonglong>(i));
		QVERIFY2(actual.processes[i].fromEvent == refProcesses[i].from && actual.processes[i].toEvent == refProcesses[i].to, row);
		QVERIFY2(actual.processes[i].type == refProcesses[i].type, row);
		QVERIFY2(actual.processes[i].minimum == refProcesses[i].minimum, row);
		QVERIFY2(actual.processes[i].maximum == refProcesses[i].maximum, row);
		QVERIFY2(actual.processes[i].criticalOccupation == refProcesses[i].criticalOcc, row);
		QVERIFY2(actual.processes[i].scheduled == refProcesses[i].scheduled, row);
		if (actual.processes[i].type == MacroscopicProcessType::Infra && actual.processes[i].minimum <= 0.0)
			++negativeCount;
	}
	QCOMPARE_GT(negativeCount, 0);
}

void TestMacroscopicModel::writeMacroscopicModelFromSimulationRun() {
	SimulationRun run;
	run.infra.numTrackLines = 2;
	run.infra.blockSets.resize(2);
	// Track 0: main line shared by A (0.2 km), S (1.0 km) and C (1.8 km).
	BlockSet& mainTrack = run.infra.blockSets[0];
	mainTrack.ID = 0;
	mainTrack.N.resize(5);
	mainTrack.N[0].X = 0.2;
	mainTrack.N[0].stationName = "A";
	mainTrack.N[1].X = 0.7;
	mainTrack.N[2].X = 1.0;
	mainTrack.N[2].stationName = "S";
	mainTrack.N[3].X = 1.3;
	mainTrack.N[4].X = 1.8;
	mainTrack.N[4].stationName = "C";
	mainTrack.numNodes = 5;

	// Track 1: passing loop exclusive to station S, connecting to track 0 at 0.7..0.8 km and 1.2..1.3 km.
	BlockSet& loopTrack = run.infra.blockSets[1];
	loopTrack.ID = 1;
	loopTrack.N.resize(3);
	loopTrack.N[0].X = 0.8;
	loopTrack.N[1].X = 1.0;
	loopTrack.N[1].stationName = "S";
	loopTrack.N[2].X = 1.2;
	loopTrack.numNodes = 3;

	Connections leftSwitch;
	leftSwitch.idFirstTrackLine = 0;
	leftSwitch.xFirstNode = 0.7;
	leftSwitch.idSecondTrackLine = 1;
	leftSwitch.xSecondNode = 0.8;
	Connections rightSwitch;
	rightSwitch.idFirstTrackLine = 1;
	rightSwitch.xFirstNode = 1.2;
	rightSwitch.idSecondTrackLine = 0;
	rightSwitch.xSecondNode = 1.3;
	run.infra.connections = {leftSwitch, rightSwitch};
	run.infra.numConnections = 2;

	Stations stationA;
	stationA.stationName = "A";
	stationA.hasArea = true;
	stationA.areaStartKm = 0.0;
	stationA.areaEndKm = 0.4; // converts to [0, 400] m
	Stations stationS;
	stationS.stationName = "S";
	stationS.hasArea = false; // default interlocking inferred from loopTrack connections: [700, 1300] m
	Stations stationC;
	stationC.stationName = "C";
	stationC.hasArea = false;
	run.infra.stations = {stationA, stationS, stationC};
	run.infra.numStations = 3;

	const std::vector<MacroscopicStationArea> areas = macroscopicStationAreas(run.infra);
	QCOMPARE(areas.size(), std::size_t(3));
	QVERIFY(areas[0].extentM);
	QCOMPARE(*areas[0].extentM, std::make_pair(0.0, 400.0));
	QVERIFY(!areas[1].extentM);
	QVERIFY(areas[1].defaultExtentM);
	QCOMPARE(*areas[1].defaultExtentM, std::make_pair(700.0, 1300.0));
	QVERIFY(!areas[2].extentM);
	QVERIFY(!areas[2].defaultExtentM);

	// Forward route (0 -> 2 km) and reversed route (2 -> 0 km, route X = 2.0 - scene X).
	Route forwardRoute;
	forwardRoute.reversed_direction = false;
	forwardRoute.sequence_of_block_sections = {
		makeRouteSection("A_PLAT", 0.0, 0.2, 0, 200, false, 0, 0, "A"),
		makeRouteSection("A_EXIT", 0.2, 0.4, 200, 400),
		makeRouteSection("OPEN_L", 0.4, 0.65, 400, 650),
		makeRouteSection("SW_L", 0.65, 0.85, 650, 850, true, 0.7, 0.8),
		makeRouteSection("S_MAIN", 0.85, 1.15, 850, 1150, false, 0, 0, "S"),
		makeRouteSection("SW_R", 1.15, 1.35, 1150, 1350, true, 1.2, 1.3),
		makeRouteSection("OPEN_R", 1.35, 1.65, 1350, 1650),
		makeRouteSection("C_END", 1.65, 2.0, 1650, 2000, false, 0, 0, "C"),
	};
	forwardRoute.N_Block_Sections = static_cast<int>(forwardRoute.sequence_of_block_sections.size());

	Route reverseRoute;
	reverseRoute.reversed_direction = true;
	reverseRoute.sequence_of_block_sections = {
		makeRouteSection("C_END", 0.0, 0.35, 2000, 1650, false, 0, 0, "C"),
		makeRouteSection("OPEN_R", 0.35, 0.65, 1650, 1350),
		makeRouteSection("SW_R", 0.65, 0.85, 1350, 1150, true, 0.7, 0.8),
		makeRouteSection("S_LOOP", 0.85, 1.15, 1150, 850, false, 0, 0, "S"),
		makeRouteSection("SW_L", 1.15, 1.35, 850, 650, true, 1.2, 1.3),
		makeRouteSection("OPEN_L", 1.35, 1.6, 650, 400),
		makeRouteSection("A_EXIT", 1.6, 1.8, 400, 200),
		makeRouteSection("A_PLAT", 1.8, 2.0, 200, 0, false, 0, 0, "A"),
	};
	reverseRoute.N_Block_Sections = static_cast<int>(reverseRoute.sequence_of_block_sections.size());
	run.infra.routes = {forwardRoute, reverseRoute};
	run.infra.numRoutes = 2;

	Train fTrain;
	fTrain.trainDescription = "IC-1";
	fTrain.ID = 1;
	fTrain.indexOfRoute = 0;
	fTrain.numStations = 3;
	fTrain.Stations.resize(3);
	fTrain.Stations[0].stationName = "A";
	fTrain.Stations[1].stationName = "S";
	fTrain.Stations[2].stationName = "C";
	fTrain.ScheduledArrivals[0] = -1.0;
	fTrain.ScheduledDepartures[0] = 100.0;
	fTrain.ScheduledArrivals[1] = 200.0;
	fTrain.ScheduledDepartures[1] = 240.0;
	fTrain.ScheduledArrivals[2] = 360.0;
	fTrain.ScheduledDepartures[2] = -1.0;
	fTrain.TimetablePoints = {
		makeTimetablePoint("A", 60, 100, 200),
		makeTimetablePoint("S", 200, 240, 1000),
		makeTimetablePoint("C", 360, kNotReached, 1800),
	};
	const BlockingTimes fBlocks[] = {
		makeBlockingTime("A_EXIT", 200, 400, 95, 130),
		makeBlockingTime("OPEN_L", 400, 650, 120, 165),
		makeBlockingTime("SW_L", 650, 850, 155, 190),
		makeBlockingTime("S_MAIN", 850, 1150, 180, 250),
		makeBlockingTime("SW_R", 1150, 1350, 235, 285),
	};
	fTrain.N_BlockSections = static_cast<int>(std::size(fBlocks));
	for (int i = 0; i < fTrain.N_BlockSections; ++i)
		fTrain.BlockTime[i] = fBlocks[i];

	// Reversed train starts mid-route at C (arrival = -1, departure = 260) and uses the separate loop track S_LOOP.
	Train rTrain;
	rTrain.trainDescription = "IC-2";
	rTrain.ID = 2;
	rTrain.indexOfRoute = 1;
	rTrain.numStations = 3;
	rTrain.Stations.resize(3);
	rTrain.Stations[0].stationName = "C";
	rTrain.Stations[1].stationName = "S";
	rTrain.Stations[2].stationName = "A";
	rTrain.ScheduledArrivals[0] = -1.0;
	rTrain.ScheduledDepartures[0] = 260.0;
	rTrain.ScheduledArrivals[1] = 350.0;
	rTrain.ScheduledDepartures[1] = 380.0;
	rTrain.ScheduledArrivals[2] = 480.0;
	rTrain.ScheduledDepartures[2] = -1.0;
	rTrain.TimetablePoints = {
		makeTimetablePoint("C", -1.0, 260, 1800),
		makeTimetablePoint("S", 350, 380, 1000),
		makeTimetablePoint("A", 480, kNotReached, 200),
	};
	const BlockingTimes rBlocks[] = {
		makeBlockingTime("SW_R", 1350, 1150, 300, 345),
		makeBlockingTime("S_LOOP", 1150, 850, 335, 390),
		makeBlockingTime("SW_L", 850, 650, 375, 420),
		makeBlockingTime("OPEN_L", 650, 400, 410, 450),
		makeBlockingTime("A_EXIT", 400, 200, 440, 485),
	};
	rTrain.N_BlockSections = static_cast<int>(std::size(rBlocks));
	for (int i = 0; i < rTrain.N_BlockSections; ++i)
		rTrain.BlockTime[i] = rBlocks[i];

	run.trains = {fTrain, rTrain};
	run.numTrains = 2;

	// The three files are written without the detailed trajectories.
	QTemporaryDir folder;
	run.settings.exportDetailedTrajectories = false;
	writeMacroscopicModel(run, folder.path().toStdString());

	const std::vector<std::string> eventLines = splitLines(readText(folder.filePath("Events.csv")));
	QCOMPARE(eventLines.size(), std::size_t(9));
	QCOMPARE(eventLines[0],
		std::string("event_id,line_id,hourlyrunno,direction,segmentno,station_abbr,farstation_abbr,event_type,time,track"));
	QCOMPARE(eventLines[1], std::string("1,IC-1,1,0,1,A,S,0-dep,100,"));
	QCOMPARE(eventLines[5], std::string("5,IC-2,2,1,1,C,S,0-dep,260,"));
	QCOMPARE(eventLines[8], std::string("8,IC-2,2,1,1,A,S,3-arr,480,"));

	const std::vector<std::string> processLines = splitLines(readText(folder.filePath("Processes.csv")));
	QCOMPARE(processLines[0], std::string("from_event_id,to_event_id,mindur,scheddur,maxdur,process_type"));
	// 6 train processes + 2 infra at A (A_EXIT inside explicit [0, 400] m) + 4 infra at S (SW_R and SW_L inside default [700, 1300] m).
	QCOMPARE(processLines.size(), std::size_t(1 + 6 + 2 + 4));
	// Check explicit km->m area headway at A: IC-1 dep (event 1, t=100, A_EXIT 95..130) -> IC-2 arr (event 8, t=480, A_EXIT 440..485):
	// min = (130 - 100) - (440 - 480) = 70, sched = 480 - 100 = 380.
	QVERIFY(std::find(processLines.begin(), processLines.end(), std::string("1,8,70,380,,infra")) != processLines.end());
	// Check default interlocking switch headway after S: IC-1 dep (event 3, t=240, SW_R 235..285) <-> IC-2 arr (event 6, t=350, SW_R 300..345):
	// 3->6 min = (285 - 240) - (300 - 350) = 95, 6->3 min = (345 - 350) - (235 - 240) = 0 (<= 0), so both get maxdur:
	// 3->6 max = 95 - 50 = 45, 6->3 max = 0 - 45 = -45.
	QVERIFY(std::find(processLines.begin(), processLines.end(), std::string("3,6,95,110,45,infra")) != processLines.end());
	QVERIFY(std::find(processLines.begin(), processLines.end(), std::string("6,3,0,-110,-45,infra")) != processLines.end());
	// Check default interlocking switch headway before S: IC-1 arr (event 2, t=200, SW_L 155..190) -> IC-2 dep (event 7, t=380, SW_L 375..420):
	// min = (190 - 200) - (375 - 380) = -5 (<= 0 -> maxdur = -5 - 35 = -40), sched = 380 - 200 = 180.
	QVERIFY(std::find(processLines.begin(), processLines.end(), std::string("2,7,-5,180,-40,infra")) != processLines.end());

	// The combined file has the header of the research version and 15 fields in every row.
	const std::vector<std::string> overviewLines = splitLines(readText(folder.filePath("Processes_And_Connected_Events_Overview.csv")));
	QCOMPARE(overviewLines.size(), processLines.size());
	QCOMPARE(overviewLines[0],
		std::string("Process_ID, Process_Type, Event_1_Type, Line1_ID, Direction_Line1, Station1_ID, Time_Event1,"
					" Event_2_Type, Line2_ID, Direction_Line2, Station2_ID, Time_Event2, MinDur, MaxDur, SchedDur"));
	for (std::size_t i = 1; i < overviewLines.size(); ++i)
		QCOMPARE(std::count(overviewLines[i].begin(), overviewLines[i].end(), ','), 14);
}

QTEST_GUILESS_MAIN(TestMacroscopicModel)
#include "test_macroscopicmodel.moc"
