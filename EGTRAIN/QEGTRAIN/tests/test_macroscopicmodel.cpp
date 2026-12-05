#include "diagrams/CapacityAnalysis.h"
#include "simulation/MacroscopicModel.h"
#include "simulation/MacroscopicModelFiles.h"

#include <QTemporaryDir>
#include <QTest>

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

// Station S lies at 8000 m, between the sections 3 (6000 to 8000 m) and 4 (8000 to 10000 m). Section 2 lies before 3
// and section 5 after 4. A forward train runs A (0 m), S, C (16000 m); a reverse train C, S, A.
constexpr double kStationM = 8000.0;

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
		value.routeSections.push_back(reversed ? MacroscopicSection{start + 2000.0, start} : MacroscopicSection{start, start + 2000.0});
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
		forward("F1", 1, {{"A", 40, 100, 0}, {"S", 300, 360, kStationM}, {"C", 600, kNotReached, 16000}},
			{150, 260, 220, 330, 340, 420, 380, 470}),
		// F2 passes S at 600 s without stopping.
		forward("F2", 2, {{"A", 340, 400, 0}, {"S", 600, 600, kStationM}, {"C", 840, kNotReached, 16000}},
			{450, 560, 520, 610, 580, 650, 620, 700}),
		reverse("R1", 1, {{"C", 840, 900, 16000}, {"S", 1100, 1160, kStationM}, {"A", 1400, kNotReached, 0}},
			{950, 1050, 1020, 1110, 1140, 1220, 1180, 1270}),
		reverse("R2", 2, {{"C", 1140, 1200, 16000}, {"S", 1400, 1460, kStationM}, {"A", 1700, kNotReached, 0}},
			{1250, 1350, 1320, 1410, 1440, 1520, 1480, 1570}),
	};
}

struct ExpectedProcess {
	int from;
	int to;
	MacroscopicProcessType type;
	double minimum;
	double criticalOccupation;
};

std::string readText(const QString& path) {
	std::ifstream file(path.toStdString(), std::ios::binary);
	return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

} // namespace

class TestMacroscopicModel : public QObject {
	Q_OBJECT

private slots:
	void twoTrainsEachWayThroughOneStation();
	void headwaysEqualCapacityPairHeadways();
	void areaAndMaximumDurations();
	void writesFixedColumns();
};

void TestMacroscopicModel::twoTrainsEachWayThroughOneStation() {
	const MacroscopicModel model = computeMacroscopicModel(twoEachWay(), {{"S", std::nullopt}});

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
		QCOMPARE(event.id, static_cast<int>(index) + 1);
		QCOMPARE(event.train, expectedEvents[index].train);
		QCOMPARE(event.station, expectedEvents[index].station);
		QCOMPARE(event.farStation, expectedEvents[index].far);
		QCOMPARE(event.type, expectedEvents[index].type);
		QCOMPARE(event.time, expectedEvents[index].time);
	}

	// Events at S: F1 arrives (2) at 300 s and departs (3) at 360 s, F2 passes (6, 7) at 600 s, R1 arrives (10) at
	// 1100 s and departs (11) at 1160 s, R2 arrives (14) at 1400 s and departs (15) at 1460 s.
	// The area of S is the sections that contain S, 3 and 4, so 2 and 5 do not count. Before S lies section 3, after it
	// section 4. The trains enter the area in the order F1 (220 s), F2 (520 s), R1 (1020 s), R2 (1320 s).
	// A headway is (end of the first train's occupation - its event) - (start of the second's - its event), on section 4
	// after S between the departures of forward trains and the arrivals of reverse ones, and on section 3 before S the
	// other way round. The critical occupation is end minus start of the first train on that section.
	using Process = MacroscopicProcessType;
	const ExpectedProcess expected[] = {
		// Runs and dwells: the differences of the event times.
		{1, 2, Process::Run, 200, -1},
		{2, 3, Process::Dwell, 60, -1},
		{3, 4, Process::Run, 240, -1},
		{5, 6, Process::Run, 200, -1},
		{6, 7, Process::Thru, 0, -1},
		{7, 8, Process::Run, 240, -1},
		{9, 10, Process::Run, 200, -1},
		{10, 11, Process::Dwell, 60, -1},
		{11, 12, Process::Run, 240, -1},
		{13, 14, Process::Run, 200, -1},
		{14, 15, Process::Dwell, 60, -1},
		{15, 16, Process::Run, 240, -1},
		// F1 first. After: F1 420 - 360 = 60. Before: F1 330 - 300 = 30.
		{3, 7, Process::Infra, 80, 80},	  // F2 dep 580 - 600 = -20: 60 + 20; 420 - 340
		{2, 6, Process::Infra, 110, 110}, // F2 arr 520 - 600 = -80: 30 + 80; 330 - 220
		{3, 10, Process::Infra, 140, 80}, // R1 arr 1020 - 1100 = -80: 60 + 80
		{2, 11, Process::Infra, 50, 110}, // R1 dep 1140 - 1160 = -20: 30 + 20
		{3, 14, Process::Infra, 140, 80}, // R2 arr 1320 - 1400 = -80
		{2, 15, Process::Infra, 50, 110}, // R2 dep 1440 - 1460 = -20
		// F2 first. After: 650 - 600 = 50, 650 - 580 = 70. Before: 610 - 600 = 10, 610 - 520 = 90.
		{7, 3, Process::Infra, 70, 70},	  // F1 dep 340 - 360 = -20: 50 + 20
		{6, 2, Process::Infra, 90, 90},	  // F1 arr 220 - 300 = -80: 10 + 80
		{7, 10, Process::Infra, 130, 70}, // 50 + 80
		{6, 11, Process::Infra, 30, 90},  // 10 + 20
		{7, 14, Process::Infra, 130, 70}, // 50 + 80
		{6, 15, Process::Infra, 30, 90},  // 10 + 20
		// R1 first. After (arrival): 1110 - 1100 = 10, 1110 - 1020 = 90. Before (departure): 1220 - 1160 = 60, 1220 - 1140 = 80.
		{10, 3, Process::Infra, 30, 90},  // 10 + 20
		{11, 2, Process::Infra, 140, 80}, // 60 + 80
		{10, 7, Process::Infra, 30, 90},  // F2 dep 580 - 600 = -20: 10 + 20
		{11, 6, Process::Infra, 140, 80}, // F2 arr 520 - 600 = -80: 60 + 80
		{10, 14, Process::Infra, 90, 90}, // R2 arr 1320 - 1400 = -80: 10 + 80
		{11, 15, Process::Infra, 80, 80}, // R2 dep 1440 - 1460 = -20: 60 + 20
		// R2 first. After: 1410 - 1400 = 10, 1410 - 1320 = 90. Before: 1520 - 1460 = 60, 1520 - 1440 = 80.
		{14, 3, Process::Infra, 30, 90},
		{15, 2, Process::Infra, 140, 80},
		{14, 7, Process::Infra, 30, 90},
		{15, 6, Process::Infra, 140, 80},
		{14, 10, Process::Infra, 90, 90}, // R1 arr 1020 - 1100 = -80: 10 + 80
		{15, 11, Process::Infra, 80, 80}, // R1 dep 1140 - 1160 = -20: 60 + 20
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
	}
}

void TestMacroscopicModel::headwaysEqualCapacityPairHeadways() {
	const std::vector<MacroscopicTrain> trains = twoEachWay();
	const MacroscopicModel model = computeMacroscopicModel(trains, {{"S", std::nullopt}});
	// The Capacity window's pair headway of two trains, each with its occupation of the section on one side of S and
	// the time of its event there as the profile reference.
	const auto occupationOf = [&trains](std::size_t train, const char* block) {
		for (const MacroscopicOccupation& value : trains[train].occupations)
			if (value.times.blockId == block)
				return value.times;
		return BlockingTimeDiagramInput();
	};
	int compared = 0;
	for (const MacroscopicProcess& process : model.processes) {
		if (process.type != MacroscopicProcessType::Infra)
			continue;
		const MacroscopicEvent& first = model.events[static_cast<std::size_t>(process.fromEvent - 1)];
		const MacroscopicEvent& second = model.events[static_cast<std::size_t>(process.toEvent - 1)];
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
			{{"A", 40, 100, 0}, {"S", 300, 360, kStationM}, {"C", 600, kNotReached, 16000},
				{"D", kNotReached, kNotReached, 20000}},
			{150, 260, 220, 330, 340, 420, 380, 470}),
		reverse("R", 1, {{"C", 160, 200, 16000}, {"S", 290, 330, kStationM}, {"A", 500, kNotReached, 0}},
			{230, 280, 250, 300, 320, 380, 340, 420}, "4-B1", "3-B1"),
	};
	const MacroscopicModel model = computeMacroscopicModel(trains, {{"S", std::make_pair(4000.0, 12000.0)}});
	// F: 1 departs from A at 100 s, 2 arrives at S at 300 s, 3 departs at 360 s, 4 arrives at C at 600 s.
	// R: 5 departs from C at 200 s, 6 arrives at S at 290 s, 7 departs at 330 s, 8 arrives at A at 500 s.
	QCOMPARE(model.events.size(), std::size_t(8));
	QCOMPARE(model.events[3].station, "C");
	QCOMPARE(model.events[4].train, std::size_t(1));
	QCOMPARE(model.processes.size(), std::size_t(10));
	// F enters the area first, at 150 s, and R at 230 s.
	struct Expected {
		int from;
		int to;
		double minimum;
		double maximum;
	};
	const Expected expected[] = {
		// After S, on 5-B0: (F end 470 - dep 360) - (R start 230 - arr 290) = 110 + 60 = 170; its reverse below is -30,
		// so it gets 170 - (470 - 380) = 80.
		{3, 6, 170, 80},
		// Before S, on 2-B0: (F end 260 - arr 300) - (R start 340 - dep 330) = -40 - 10 = -50; -50 - (260 - 150) = -160.
		{2, 7, -50, -160},
		// After S: (R end 280 - arr 290) - (F start 380 - dep 360) = -10 - 20 = -30; -30 - (280 - 230) = -80.
		{6, 3, -30, -80},
		// Before S: (R end 420 - dep 330) - (F start 150 - arr 300) = 90 + 150 = 240; its reverse is -50, so
		// 240 - (420 - 340) = 160.
		{7, 2, 240, 160},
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

	// Without an area of its own, S has the sections 3 and 4 of each train, which F and R do not share: no headway.
	QCOMPARE(computeMacroscopicModel(trains, {{"S", std::nullopt}}).processes.size(), std::size_t(6));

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

void TestMacroscopicModel::writesFixedColumns() {
	const std::vector<MacroscopicTrain> trains = {
		forward("F, 1", 7, {{"A", 40, 100, 0}, {"S", 300, 360, kStationM}, {"C", 600, kNotReached, 16000}},
			{150, 260, 220, 330, 340, 420, 380, 470}),
		reverse("R", 1, {{"C", 160, 200, 16000}, {"S", 290, 330, kStationM}, {"A", 500, kNotReached, 0}},
			{230, 280, 250, 300, 320, 380, 340, 420}, "4-B1", "3-B1"),
	};
	MacroscopicModel model = computeMacroscopicModel(trains, {{"S", std::make_pair(4000.0, 12000.0)}});
	model.processes.resize(8);
	model.processes[7].minimum = 0.5;
	QTemporaryDir folder;
	writeMacroscopicModelFiles(trains, model, folder.path().toStdString());
	// A name with a comma is quoted; a field without a value is empty; a row ends with CR LF.
	QCOMPARE(readText(folder.filePath("MacroEvents.csv")),
		std::string("event_id,train,train_number,direction,station,far_station,event_type,time\r\n"
					"1,\"F, 1\",7,0,A,S,0-dep,100\r\n"
					"2,\"F, 1\",7,0,S,A,3-arr,300\r\n"
					"3,\"F, 1\",7,0,S,C,0-dep,360\r\n"
					"4,\"F, 1\",7,0,C,S,3-arr,600\r\n"
					"5,R,1,1,C,S,0-dep,200\r\n"
					"6,R,1,1,S,C,3-arr,290\r\n"
					"7,R,1,1,S,A,0-dep,330\r\n"
					"8,R,1,1,A,S,3-arr,500\r\n"));
	QCOMPARE(readText(folder.filePath("MacroProcesses.csv")),
		std::string("from_event_id,to_event_id,min_duration,scheduled_duration,max_duration,process_type\r\n"
					"1,2,200,,,run\r\n"
					"2,3,60,,,dwell\r\n"
					"3,4,240,,,run\r\n"
					"5,6,90,,,run\r\n"
					"6,7,40,,,dwell\r\n"
					"7,8,170,,,run\r\n"
					"3,6,170,,80,infra\r\n"
					"2,7,0.5,,-160,infra\r\n"));
	QCOMPARE(readText(folder.filePath("MacroProcessesOverview.csv")),
		std::string("process_id,process_type,event1_type,train1,direction1,station1,time1,event2_type,train2,direction2,station2,"
					"time2,min_duration,max_duration,scheduled_duration\r\n"
					"1,run,0-dep,\"F, 1\",0,A,100,3-arr,\"F, 1\",0,S,300,200,,\r\n"
					"2,dwell,3-arr,\"F, 1\",0,S,300,0-dep,\"F, 1\",0,S,360,60,,\r\n"
					"3,run,0-dep,\"F, 1\",0,S,360,3-arr,\"F, 1\",0,C,600,240,,\r\n"
					"4,run,0-dep,R,1,C,200,3-arr,R,1,S,290,90,,\r\n"
					"5,dwell,3-arr,R,1,S,290,0-dep,R,1,S,330,40,,\r\n"
					"6,run,0-dep,R,1,S,330,3-arr,R,1,A,500,170,,\r\n"
					"7,infra,0-dep,\"F, 1\",0,S,360,3-arr,R,1,S,290,170,80,\r\n"
					"8,infra,3-arr,\"F, 1\",0,S,300,0-dep,R,1,S,330,0.5,-160,\r\n"));
}

QTEST_GUILESS_MAIN(TestMacroscopicModel)
#include "test_macroscopicmodel.moc"
