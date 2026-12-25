#include "scene/SafetyMargin.h"

#include <QTest>

#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <utility>

// The safety margin that a follower keeps behind the tail of its leader at levels 3 and 4, for each kind.
class TestSafetyMargin : public QObject {
	Q_OBJECT

private slots:
	void namesTheKinds();
	void fixedIsTheMinimum();
	void timeGapGrowsWithTheSpeedOfTheFollower();
	void relativeBrakingWithEqualBrakes();
	void relativeBrakingWithAWeakerFollower();
	void relativeBrakingBehindAFasterLeader();
	void brakingWithoutADecelerationAddsNoDistance();
	void splitsTheMarginIntoItsParts();
	/// Inverts each piece of the margins that grow with speed, including its zero-delay plateau.
	void invertsTheExtraMarginToMaxFollowerSpeed();
	/// The parts of the dynamic margin at 26.8 m/s, by hand.
	void dynamicMarginAddsAPartForEachRiskFactor();
	/// A train that is slower than its leader keeps no part for the delays or the emergency brake, never a negative one.
	void dynamicPartsAreNeverNegative();
	/// A leader with weaker brakes than its follower counts with the brakes of the follower.
	void dynamicMarginBehindWeakerBrakes();
	/// Two trains that keep the whole braking distance between them have no communication and no emergency part.
	void dynamicMarginAtAnAbsoluteBrakingDistance();
	/// The errors of the position of a train grow from the last signal.
	void positionErrorGrowsFromTheLastSignal();
	/// The communication delay is the age in steps of the state of the leader, and at least one.
	void communicationDelayInSteps();
	/// The emergency deceleration of a train unit that gives none.
	void defaultsTheEmergencyDeceleration();
	/// The speed that leaves the dynamic margin after one step, on every piece of the margin.
	void invertsTheDynamicMargin();
};

namespace {
constexpr double kMinimum = 50.0;
constexpr double kBrake = 0.5;		  // m/s2
constexpr double kWeakerBrake = 0.25; // m/s2

SafetyMarginRule rule(SafetyMarginKind kind) {
	SafetyMarginRule margin;
	margin.kind = kind;
	margin.timeGapSeconds = 2.0;
	margin.delaySeconds = 0.5;
	return margin;
}
} // namespace

// The keys of scene.json name the kinds; other spellings name none. The list of the kinds has one entry for each kind.
void TestSafetyMargin::namesTheKinds() {
	QVERIFY(safetyMarginKindNamed("fixed") == SafetyMarginKind::Fixed);
	QVERIFY(safetyMarginKindNamed("time_gap") == SafetyMarginKind::TimeGap);
	QVERIFY(safetyMarginKindNamed("relative_braking") == SafetyMarginKind::RelativeBraking);
	QVERIFY(safetyMarginKindNamed("dynamic") == SafetyMarginKind::Dynamic);
	QVERIFY(safetyMarginKindNamed(kDefaultSafetyMarginKind) == SafetyMarginKind::Fixed);
	for (const char* const name : {"", "Fixed", "time-gap", "relative braking", "Dynamic"})
		QVERIFY2(!safetyMarginKindNamed(name), name);
	std::set<SafetyMarginKind> kinds;
	for (const SafetyMarginKindName& name : kSafetyMarginKindNames) {
		QVERIFY2(safetyMarginKindNamed(name.key) == name.kind, name.key);
		QCOMPARE(safetyMarginKindName(name.key), &name);
		kinds.insert(name.kind);
	}
	QCOMPARE(kinds.size(), kSafetyMarginKindNames.size());
	QVERIFY(safetyMarginKindName("Fixed") == nullptr);
}

// The fixed kind keeps the minimum at every speed.
void TestSafetyMargin::fixedIsTheMinimum() {
	const SafetyMarginRule margin = rule(SafetyMarginKind::Fixed);
	QCOMPARE_EQ(margin.marginM(kMinimum, 0.0, kBrake, 0.0, kBrake), kMinimum);
	QCOMPARE_EQ(margin.marginM(kMinimum, 40.0, kWeakerBrake, 10.0, kBrake), kMinimum);
	QCOMPARE_EQ(SafetyMarginRule().marginM(kMinimum, 40.0, kWeakerBrake, 10.0, kBrake), kMinimum);
}

// The time gap kind adds the speed of the follower times the time gap, whatever the leader does.
void TestSafetyMargin::timeGapGrowsWithTheSpeedOfTheFollower() {
	const SafetyMarginRule margin = rule(SafetyMarginKind::TimeGap);
	QCOMPARE_EQ(margin.marginM(kMinimum, 0.0, kBrake, 20.0, kBrake), kMinimum);
	QCOMPARE_EQ(margin.marginM(kMinimum, 10.0, kBrake, 20.0, kBrake), kMinimum + 20.0);
	QCOMPARE_EQ(margin.marginM(kMinimum, 20.0, kWeakerBrake, 0.0, kBrake), kMinimum + 40.0);
}

// With the same brake and speed as the leader, the braking distances cancel and the delay is left.
void TestSafetyMargin::relativeBrakingWithEqualBrakes() {
	const SafetyMarginRule margin = rule(SafetyMarginKind::RelativeBraking);
	QCOMPARE_EQ(margin.marginM(kMinimum, 0.0, kBrake, 0.0, kBrake), kMinimum);
	QCOMPARE_EQ(margin.marginM(kMinimum, 20.0, kBrake, 20.0, kBrake), kMinimum + 10.0);
	// A follower faster than the leader needs the difference of the braking distances: 400 - 225 m.
	QCOMPARE_EQ(margin.marginM(kMinimum, 20.0, kBrake, 15.0, kBrake), kMinimum + 175.0 + 10.0);
}

// A follower with a weaker brake than its leader keeps a longer margin at the same speed: 800 - 400 m more.
void TestSafetyMargin::relativeBrakingWithAWeakerFollower() {
	const SafetyMarginRule margin = rule(SafetyMarginKind::RelativeBraking);
	const double equal = margin.marginM(kMinimum, 20.0, kBrake, 20.0, kBrake);
	const double weaker = margin.marginM(kMinimum, 20.0, kWeakerBrake, 20.0, kBrake);
	QCOMPARE_EQ(weaker, kMinimum + 400.0 + 10.0);
	QCOMPARE_GT(weaker, equal);
}

// A leader that needs the longer braking distance never shortens the margin below the minimum and the delay.
void TestSafetyMargin::relativeBrakingBehindAFasterLeader() {
	const SafetyMarginRule margin = rule(SafetyMarginKind::RelativeBraking);
	QCOMPARE_EQ(margin.marginM(kMinimum, 10.0, kBrake, 30.0, kBrake), kMinimum + 5.0);
	QCOMPARE_EQ(margin.marginM(kMinimum, 20.0, kBrake, 20.0, kWeakerBrake), kMinimum + 10.0);
}

// A deceleration that is not above 0, or not a number, adds no braking distance instead of an infinite or undefined one.
void TestSafetyMargin::brakingWithoutADecelerationAddsNoDistance() {
	QCOMPARE_EQ(safetyBrakingDistanceM(20.0, 0.5), 400.0);
	for (const double deceleration : {0.0, -0.5, std::numeric_limits<double>::quiet_NaN()}) {
		QCOMPARE_EQ(safetyBrakingDistanceM(20.0, deceleration), 0.0);
		const SafetyMarginRule margin = rule(SafetyMarginKind::RelativeBraking);
		QCOMPARE_EQ(margin.marginM(kMinimum, 20.0, deceleration, 0.0, kBrake), kMinimum + 10.0);
		QCOMPARE_EQ(margin.marginM(kMinimum, 20.0, kBrake, 20.0, deceleration), kMinimum + 400.0 + 10.0);
	}
}

// The margin is its braking part plus the distance run in the time gap or the delay.
void TestSafetyMargin::splitsTheMarginIntoItsParts() {
	for (const SafetyMarginKind kind : {SafetyMarginKind::Fixed, SafetyMarginKind::TimeGap, SafetyMarginKind::RelativeBraking}) {
		const SafetyMarginRule margin = rule(kind);
		QCOMPARE_EQ(margin.marginM(kMinimum, 20.0, kWeakerBrake, 15.0, kBrake),
			margin.brakingMarginM(kMinimum, 20.0, kWeakerBrake, 15.0, kBrake) + margin.speedMarginM(20.0));
	}
	QCOMPARE_EQ(rule(SafetyMarginKind::TimeGap).brakingMarginM(kMinimum, 20.0, kWeakerBrake, 15.0, kBrake), kMinimum);
	QCOMPARE_EQ(rule(SafetyMarginKind::TimeGap).speedMarginM(20.0), 40.0);
	QCOMPARE_EQ(rule(SafetyMarginKind::RelativeBraking).brakingMarginM(kMinimum, 20.0, kWeakerBrake, 15.0, kBrake), kMinimum + 800.0 - 225.0);
	QCOMPARE_EQ(rule(SafetyMarginKind::RelativeBraking).speedMarginM(20.0), 10.0);
	QCOMPARE_EQ(rule(SafetyMarginKind::Fixed).speedMarginM(20.0), 0.0);
}

// maxFollowerSpeedMs inverts the extra margin beyond the minimum across all margin kinds and pieces.
void TestSafetyMargin::invertsTheExtraMarginToMaxFollowerSpeed() {
	const SafetyMarginRule fixed = rule(SafetyMarginKind::Fixed);
	QVERIFY(std::isinf(fixed.maxFollowerSpeedMs(0.0, kBrake, 20.0, kBrake)));
	QVERIFY(std::isinf(fixed.maxFollowerSpeedMs(50.0, kBrake, 20.0, kBrake)));
	QCOMPARE_EQ(fixed.maxFollowerSpeedMs(-1.0, kBrake, 20.0, kBrake), 0.0);

	const SafetyMarginRule timeGap = rule(SafetyMarginKind::TimeGap);
	QCOMPARE_EQ(timeGap.maxFollowerSpeedMs(40.0, kBrake, 20.0, kBrake), 20.0);
	QCOMPARE_EQ(timeGap.maxFollowerSpeedMs(0.0, kBrake, 20.0, kBrake), 0.0);
	QCOMPARE_EQ(timeGap.maxFollowerSpeedMs(-5.0, kBrake, 20.0, kBrake), 0.0);
	SafetyMarginRule zeroTimeGap = timeGap;
	zeroTimeGap.timeGapSeconds = 0.0;
	QVERIFY(std::isinf(zeroTimeGap.maxFollowerSpeedMs(10.0, kBrake, 20.0, kBrake)));

	const SafetyMarginRule relative = rule(SafetyMarginKind::RelativeBraking);
	QCOMPARE_EQ(relative.maxFollowerSpeedMs(-1.0, kWeakerBrake, 20.0, kBrake), 0.0);
	// Equal brakes: braking part is 0 for speeds up to the leader's, so only the delay remains.
	QCOMPARE_EQ(relative.maxFollowerSpeedMs(10.0, kBrake, 20.0, kBrake), 20.0);
	// Weaker follower (0.25 vs 0.5 m/s2 behind a leader at 20 m/s): braking matches at sqrt(200) m/s,
	// and at 20 m/s the extra margin is 400 m braking + 10 m delay = 410 m.
	QCOMPARE_EQ(relative.maxFollowerSpeedMs(5.0, kWeakerBrake, 20.0, kBrake), 10.0);
	for (const double available : {5.0, 7.0, 20.0, 150.0, 410.0, 425.0}) {
		const double speed = relative.maxFollowerSpeedMs(available, kWeakerBrake, 20.0, kBrake);
		const double extra = relative.brakingMarginM(0.0, std::min(speed, 20.0), kWeakerBrake, 20.0, kBrake)
			+ relative.speedMarginM(speed);
		QVERIFY2(std::abs(extra - available) < 1e-9, qPrintable(QString::number(available)));
	}
	QCOMPARE_EQ(relative.maxFollowerSpeedMs(425.0, kWeakerBrake, 20.0, kBrake), 50.0);
	// Zero delay with a weaker follower: bounded inside the braking piece, unbounded past the leader's speed.
	SafetyMarginRule zeroDelay = relative;
	zeroDelay.delaySeconds = 0.0;
	QVERIFY(std::abs(zeroDelay.maxFollowerSpeedMs(100.0, kWeakerBrake, 20.0, kBrake) - std::sqrt(250.0)) < 1e-9);
	QVERIFY(std::isinf(zeroDelay.maxFollowerSpeedMs(400.0, kWeakerBrake, 20.0, kBrake)));
	QVERIFY(std::isinf(zeroDelay.maxFollowerSpeedMs(401.0, kWeakerBrake, 20.0, kBrake)));
}

// Quaglietta et al. (2022): a follower of 0.7 or 0.8 m/s2 behind a leader that brakes at 1.2 m/s2 in an emergency.
void TestSafetyMargin::dynamicMarginAddsAPartForEachRiskFactor() {
	const SafetyMarginRule margin = rule(SafetyMarginKind::Dynamic);
	SafetyMarginTrain follower{26.8, 0.7, 6.0, 45.0};
	const SafetyMarginTrain leader{26.8, 1.2, 1.0, 25.0};
	const SafetyMarginParts parts = margin.dynamicParts(kMinimum, follower, leader, true);
	QCOMPARE_EQ(parts.constantM, kMinimum);
	QCOMPARE_EQ(parts.positionM, 70.0);
	QCOMPARE_EQ(parts.communicationM, 0.0);
	// 6 s and 1 s at 26.8 m/s.
	QVERIFY2(std::abs(parts.controlM - 134.0) < 1e-9, qPrintable(QString::number(parts.controlM)));
	// 26.8^2 / 1.4 = 513.03 m and 26.8^2 / 2.4 = 299.27 m.
	QVERIFY2(std::abs(parts.emergencyM - 213.762) < 1e-3, qPrintable(QString::number(parts.emergencyM)));
	QVERIFY(std::abs(parts.delaysM() - 134.0) < 1e-9);
	QVERIFY(std::abs(parts.totalM() - 467.762) < 1e-3);

	// 26.8^2 / 1.6 = 448.9 m.
	follower.decelerationMs2 = 0.8;
	QVERIFY(std::abs(margin.dynamicParts(kMinimum, follower, leader, true).emergencyM - 149.633) < 1e-3);

	// A follower that is 5 m/s faster runs 5 m further in a communication delay of 1 s, and 15 m in one of 3 s.
	SafetyMarginRule late = margin;
	follower.speedMs = 31.8;
	QVERIFY(std::abs(late.dynamicParts(kMinimum, follower, leader, true).communicationM - 5.0) < 1e-9);
	late.communicationDelaySeconds = 3.0;
	QVERIFY(std::abs(late.dynamicParts(kMinimum, follower, leader, true).communicationM - 15.0) < 1e-9);
}

void TestSafetyMargin::dynamicPartsAreNeverNegative() {
	const SafetyMarginTrain follower{10.0, 0.8, 1.0, 5.0};
	const SafetyMarginTrain leader{30.0, 1.2, 1.0, 5.0};
	const SafetyMarginParts parts = rule(SafetyMarginKind::Dynamic).dynamicParts(kMinimum, follower, leader, true);
	QCOMPARE_EQ(parts.communicationM, 0.0);
	QCOMPARE_EQ(parts.controlM, 0.0);
	QCOMPARE_EQ(parts.emergencyM, 0.0);
	QCOMPARE_EQ(parts.totalM(), kMinimum + 10.0);
}

// A leader at 15 m/s that brakes at 0.5 m/s2 stops in 225 m, but counts for the 112.5 m that a follower with 1 m/s2 needs from 15 m/s.
// So a faster follower has slowed down to 15 m/s where its margin ends, and nothing is left at equal speeds.
void TestSafetyMargin::dynamicMarginBehindWeakerBrakes() {
	const SafetyMarginRule margin = rule(SafetyMarginKind::Dynamic);
	SafetyMarginTrain follower{20.0, 1.0, 1.0, 5.0};
	const SafetyMarginTrain leader{15.0, 0.5, 1.0, 5.0};
	QCOMPARE_EQ(margin.dynamicParts(kMinimum, follower, leader, true).emergencyM, 200.0 - 112.5);
	follower.speedMs = 15.0;
	QCOMPARE_EQ(margin.dynamicParts(kMinimum, follower, leader, true).emergencyM, 0.0);
}

void TestSafetyMargin::dynamicMarginAtAnAbsoluteBrakingDistance() {
	const SafetyMarginTrain follower{26.8, 0.7, 2.0, 45.0};
	const SafetyMarginTrain leader{20.0, 1.2, 1.0, 25.0};
	const SafetyMarginParts parts = rule(SafetyMarginKind::Dynamic).dynamicParts(kMinimum, follower, leader, false);
	QCOMPARE_EQ(parts.communicationM, 0.0);
	QCOMPARE_EQ(parts.emergencyM, 0.0);
	QVERIFY(std::abs(parts.controlM - 33.6) < 1e-9);
	QVERIFY(std::abs(parts.totalM() - 153.6) < 1e-9);
}

void TestSafetyMargin::positionErrorGrowsFromTheLastSignal() {
	SafetyMarginRule margin = rule(SafetyMarginKind::Dynamic);
	QCOMPARE_EQ(margin.positionErrorM(0.0), 5.0);
	QCOMPARE_EQ(margin.positionErrorM(400.0), 25.0);
	QCOMPARE_EQ(margin.positionErrorM(800.0), 45.0);
	margin.gnssErrorM = 10.0;
	QCOMPARE_EQ(margin.positionErrorM(800.0), 55.0);
}

void TestSafetyMargin::communicationDelayInSteps() {
	SafetyMarginRule margin;
	QCOMPARE_EQ(margin.communicationSteps(1.0), 1);
	const std::pair<double, int> steps[] = {{0.0, 1}, {0.4, 1}, {1.2, 2}, {3.0, 3}, {60.0, 60}};
	for (const auto& [delay, expected] : steps) {
		margin.communicationDelaySeconds = delay;
		QCOMPARE_EQ(margin.communicationSteps(1.0), expected);
	}
	margin.communicationDelaySeconds = 1.0;
	QCOMPARE_EQ(margin.communicationSteps(0.5), 2);
}

void TestSafetyMargin::defaultsTheEmergencyDeceleration() {
	QCOMPARE_EQ(emergencyDecelerationMs2(std::nullopt, 0.7), 1.2);
	QCOMPARE_EQ(emergencyDecelerationMs2(std::nullopt, 1.4), 1.4);
	QCOMPARE_EQ(emergencyDecelerationMs2(1.0, 0.7), 1.0);
}

void TestSafetyMargin::invertsTheDynamicMargin() {
	SafetyMarginRule margin = rule(SafetyMarginKind::Dynamic);
	margin.communicationDelaySeconds = 2.0;
	const SafetyMarginTrain leader{20.0, 1.2, 1.0, 0.0};
	const SafetyMarginTrain followers[] = {{0.0, 0.5, 1.0, 0.0}, {0.0, 0.5, 6.0, 0.0}, {0.0, 0.5, 0.0, 0.0}, {0.0, 1.5, 1.0, 0.0}, {0.0, 0.0, 1.0, 0.0}};
	for (const bool relativeBraking : {true, false}) {
		for (SafetyMarginTrain follower : followers) {
			QCOMPARE_EQ(margin.maxDynamicSpeedMs(0.0, 1.0, follower, leader, relativeBraking), 0.0);
			QCOMPARE_EQ(margin.maxDynamicSpeedMs(-5.0, 1.0, follower, leader, relativeBraking), 0.0);
			for (const double roomM : {0.01, 1.0, 8.0, 15.0, 22.0, 60.0, 200.0, 900.0}) {
				follower.speedMs = margin.maxDynamicSpeedMs(roomM, 1.0, follower, leader, relativeBraking);
				const SafetyMarginParts parts = margin.dynamicParts(0.0, follower, leader, relativeBraking);
				double used = 1.05 * follower.speedMs + parts.totalM();
				if (!relativeBraking)
					used += safetyBrakingDistanceM(follower.speedMs, follower.decelerationMs2);
				QVERIFY2(std::abs(used - roomM) < 1e-9 * std::max(1.0, roomM),
					qPrintable(QString("room %1, speed %2, used %3").arg(roomM).arg(follower.speedMs).arg(used)));
			}
		}
	}
}

QTEST_APPLESS_MAIN(TestSafetyMargin)
#include "test_safetymargin.moc"
