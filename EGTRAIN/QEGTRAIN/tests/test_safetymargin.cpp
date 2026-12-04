#include "scene/SafetyMargin.h"

#include <QTest>

#include <limits>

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

// The keys of scene.json name the kinds; other spellings name none.
void TestSafetyMargin::namesTheKinds() {
	QVERIFY(safetyMarginKindNamed("fixed") == SafetyMarginKind::Fixed);
	QVERIFY(safetyMarginKindNamed("time_gap") == SafetyMarginKind::TimeGap);
	QVERIFY(safetyMarginKindNamed("relative_braking") == SafetyMarginKind::RelativeBraking);
	QVERIFY(safetyMarginKindNamed(kDefaultSafetyMarginKind) == SafetyMarginKind::Fixed);
	for (const char* const name : {"", "Fixed", "time-gap", "relative braking"})
		QVERIFY2(!safetyMarginKindNamed(name), name);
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

QTEST_APPLESS_MAIN(TestSafetyMargin)
#include "test_safetymargin.moc"
