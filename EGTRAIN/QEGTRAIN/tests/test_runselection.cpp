#include "app/RunSelection.h"

#include "scene/RuntimeLimits.h"
#include "scene/SceneHistory.h"

#include <QTest>

#include <memory>
#include <string>
#include <utility>
#include <vector>

static SceneServiceOccurrence occurrence(const char* serviceId, int number) {
	SceneServiceOccurrence value;
	value.serviceId = serviceId;
	value.occurrence = number;
	return value;
}

// S1 runs once. S2 runs three times, every 600 s. S3 repeats every 1800 s, so it runs once in 1000 s and twice in
// 3600 s. All enter at time 0. Over 1000 s the scene has 5 occurrences, and 4 of them enter inside the period: the
// third run of S2 enters at 1200 s.
static SceneModel runScene() {
	SceneModel scene;
	SceneService s1;
	s1.id = "S1";
	SceneService s2;
	s2.id = "S2";
	s2.hasRepeat = true;
	s2.hasRepeatCount = true;
	s2.repeatCount = 3;
	s2.headwaySeconds = 600.0;
	SceneService s3;
	s3.id = "S3";
	s3.hasRepeat = true;
	s3.headwaySeconds = 1800.0;
	scene.services = {s1, s2, s3};
	return scene;
}

constexpr double kPeriod = 1000.0;

// The scene of runScene() with the scenarios `ids`, of which the first is the default.
static SceneModel sceneWithScenarios(std::vector<std::string> ids) {
	SceneModel scene = runScene();
	for (std::string& id : ids) {
		SceneScenario scenario;
		scenario.id = std::move(id);
		scene.scenarios.push_back(scenario);
	}
	scene.defaultScenarioId = scene.scenarios.front().id;
	return scene;
}

// A state of the edit history with `scene`, in which `scenarioId` was selected and `excluded` left out.
static SceneHistoryEntry historyState(const SceneModel& scene, const char* scenarioId, SceneRunSelection excluded = {}) {
	SceneHistoryEntry entry;
	entry.scene = std::make_shared<const SceneModel>(scene);
	entry.selectedScenarioId = scenarioId;
	entry.excludedOccurrences = std::move(excluded);
	return entry;
}

class TestRunSelection : public QObject {
	Q_OBJECT

private slots:
	void startsEmpty();
	void followsScenarioEdits();
	void findsSelectedScenario();
	void countsOccurrences();
	void excludesOccurrences();
	void prunesExclusions();
	void followsServiceRenames();
	void followsHistorySteps();
	void keepsExclusionsOutOfOversizedScene();
	/// The services of a timetable variant have no occurrences, as no run builds them.
	void leavesOutVariantServices();
	/// A scenario with a timetable switch counts and selects the variant occurrences that the switch builds.
	void selectsSwitchedVariantOccurrences();
};

void TestRunSelection::startsEmpty() {
	RunSelection selection;
	// a new selection has no scenario, no applied scenario, no exclusion and no edited scenario
	QVERIFY(selection.scenarioId().empty());
	QVERIFY(selection.appliedScenarioId().empty());
	QVERIFY(!selection.hasExclusions());
	QVERIFY(!selection.isScenarioModified("a"));
}

void TestRunSelection::followsScenarioEdits() {
	RunSelection selection;
	selection.selectScenario("a");
	selection.applySelectedScenario();
	selection.selectScenario("b");
	// selecting another scenario leaves the scenario of the latest run as it was
	QCOMPARE(selection.scenarioId(), "b");
	QCOMPARE(selection.appliedScenarioId(), "a");
	selection.clearAppliedScenario();
	// clearing the applied scenario keeps the selected one
	QVERIFY(selection.appliedScenarioId().empty());
	QCOMPARE(selection.scenarioId(), "b");

	selection.markScenarioModified("a");
	selection.markScenarioModified("b");
	selection.scenarioRenamed("a", "c");
	// renaming selects the new id and forgets that the old id was edited
	QCOMPARE(selection.scenarioId(), "c");
	QVERIFY(!selection.isScenarioModified("a"));
	QVERIFY(selection.isScenarioModified("b"));
	selection.markScenarioModified("c");
	selection.scenarioDeleted("c", "b");
	// deleting a scenario selects the next one and forgets that the deleted one was edited
	QCOMPARE(selection.scenarioId(), "b");
	QVERIFY(!selection.isScenarioModified("c"));
	QVERIFY(selection.isScenarioModified("b"));
	selection.clearModifiedScenarios();
	QVERIFY2(!selection.isScenarioModified("b"), "the edited scenarios can be cleared");
}

void TestRunSelection::findsSelectedScenario() {
	SceneModel scene;
	const SceneModel& readOnly = scene;
	RunSelection selection;
	// a scene without scenarios has no selected scenario, and looking for it adds none
	QVERIFY(selection.selectedScenario(readOnly) == nullptr);
	QVERIFY(scene.scenarios.empty());
	SceneScenario first;
	first.id = "a";
	SceneScenario second;
	second.id = "b";
	scene.scenarios = {first, second};
	scene.defaultScenarioId = "b";
	// a selection that names no scenario gives the default scenario
	QCOMPARE(selection.selectedScenario(readOnly), &scene.scenarios[1]);
	QCOMPARE(selection.selectedScenario(scene), &scene.scenarios[1]);
	selection.selectScenario("a");
	// the selected scenario is the one with the selected id
	QCOMPARE(selection.selectedScenario(readOnly), &scene.scenarios[0]);
	QCOMPARE(selection.selectedScenario(scene), &scene.scenarios[0]);
	selection.selectScenario("gone");
	// a selected id that is not in the scene gives the default scenario
	QCOMPARE(selection.selectedScenario(readOnly), &scene.scenarios[1]);

	SceneModel empty;
	// asking for the scenario for an edit adds the baseline scenario to a scene without scenarios
	QVERIFY(selection.selectedScenario(empty) != nullptr);
	QCOMPARE(empty.scenarios.size(), std::size_t(1));
	QCOMPARE(empty.scenarios[0].id, "baseline");
}

// S2 in a timetable variant drops its three occurrences from every count and from the selection. An exclusion of one of them
// stays, and applies again once S2 is back in the regular timetable.
void TestRunSelection::leavesOutVariantServices() {
	SceneModel scene = runScene();
	scene.services[1].timetable = "closure";
	QCOMPARE(sceneTotalOccurrences(scene, nullptr, kPeriod), 2);
	QCOMPARE(sceneInPeriodOccurrences(scene, nullptr, kPeriod), 2);
	RunSelection selection;
	selection.setExcluded(occurrence("S1", 1), true);
	selection.setExcluded(occurrence("S2", 1), true);
	QCOMPARE(selection.selectedCount(scene, kPeriod), 1);
	QCOMPARE(selection.selectedInPeriodCount(scene, kPeriod), 1);
	QVERIFY(selection.selectedOccurrences(scene, kPeriod) == SceneRunSelection({occurrence("S3", 1)}));
	selection.pruneExcluded(scene, kPeriod);
	QVERIFY2(selection.excluded() == SceneRunSelection({occurrence("S1", 1), occurrence("S2", 1)}),
		"pruning keeps the exclusions of a variant service");
	QCOMPARE(selection.selectedCount(scene, kPeriod), 1);
	scene.services[1].timetable.clear();
	QCOMPARE(selection.selectedCount(scene, kPeriod), 3);
	QVERIFY2(!selection.selectedOccurrences(scene, kPeriod).count(occurrence("S2", 1)), "the exclusion applies again");
	scene.services[1].timetable = "closure";
	selection.excludeAll(scene, kPeriod);
	QVERIFY(selection.excluded() == SceneRunSelection({occurrence("S1", 1), occurrence("S3", 1)}));
}

// V, a copy of S2 in the variant "closure" that replaces S2, enters at 0, 600 and 1200 s. The scenario "switch" switches to the
// variant from 500 s to 1300 s, which builds V-2 and V-3; S2-2 and S2-3 are suspended but still built, so that they keep their rows.
// V-3, like S2-3, enters after the period.
void TestRunSelection::selectsSwitchedVariantOccurrences() {
	SceneModel scene = sceneWithScenarios({"base", "switch"});
	SceneService variant = scene.services[1];
	variant.id = "V";
	variant.timetable = "closure";
	scene.services.push_back(variant);
	scene.timetables.push_back({"closure", "Closure", {"S2"}});
	scene.scenarios[1].timetableSwitches.push_back({"switch-closure", "closure", 500.0, 1300.0});
	QCOMPARE(sceneTotalOccurrences(scene, &scene.scenarios[0], kPeriod), 5);
	QCOMPARE(sceneTotalOccurrences(scene, &scene.scenarios[1], kPeriod), 7);
	QCOMPARE(sceneInPeriodOccurrences(scene, &scene.scenarios[1], kPeriod), 5);
	RunSelection selection;
	selection.selectScenario("base");
	QCOMPARE(selection.selectedCount(scene, kPeriod), 5);
	QCOMPARE(selection.selectedInPeriodCount(scene, kPeriod), 4);
	selection.selectScenario("switch");
	QCOMPARE(selection.selectedCount(scene, kPeriod), 7);
	QCOMPARE(selection.selectedInPeriodCount(scene, kPeriod), 5);
	selection.setExcluded(occurrence("V", 2), true);
	QCOMPARE(selection.selectedCount(scene, kPeriod), 6);
	QCOMPARE(selection.selectedInPeriodCount(scene, kPeriod), 4);
	QVERIFY2(selection.selectedOccurrences(scene, kPeriod)
			== SceneRunSelection({occurrence("S1", 1), occurrence("S2", 1), occurrence("S2", 2), occurrence("S2", 3), occurrence("S3", 1),
				occurrence("V", 3)}),
		"the run takes the variant occurrence that the switch builds and is not left out");
	selection.excludeAll(scene, kPeriod);
	QVERIFY2(selection.excluded()
			== SceneRunSelection({occurrence("S1", 1), occurrence("S2", 1), occurrence("S2", 2), occurrence("S2", 3), occurrence("S3", 1),
				occurrence("V", 2), occurrence("V", 3)}),
		"leaving out all leaves out the variant occurrences that the switch builds, and only those");
	QCOMPARE(selection.selectedCount(scene, kPeriod), 0);

	// Of two switches that overlap, the first one in the list starts later and covers occurrence 3 again.
	scene.scenarios[1].timetableSwitches.insert(scene.scenarios[1].timetableSwitches.begin(), {"switch-again", "closure", 700.0, 1300.0});
	QCOMPARE(sceneTotalOccurrences(scene, &scene.scenarios[1], kPeriod), 7);
	QCOMPARE(sceneBuiltOccurrences(&scene.scenarios[1], scene.services.back(), 3, 2), std::vector<int>({2, 3}));
}

void TestRunSelection::countsOccurrences() {
	const SceneModel scene = runScene();
	// the scene has 5 occurrences over the period and 4 of them enter inside it
	QCOMPARE(sceneTotalOccurrences(scene, nullptr, kPeriod), 5);
	QCOMPARE(sceneInPeriodOccurrences(scene, nullptr, kPeriod), 4);
	// a longer period adds the second run of S3
	QCOMPARE(sceneTotalOccurrences(scene, nullptr, 3600.0), 6);
	QCOMPARE(sceneInPeriodOccurrences(scene, nullptr, 3600.0), 6);
	// an empty scene has no occurrence
	QCOMPARE(sceneTotalOccurrences(SceneModel(), nullptr, kPeriod), 0);
	QCOMPARE(sceneInPeriodOccurrences(SceneModel(), nullptr, kPeriod), 0);
}

void TestRunSelection::excludesOccurrences() {
	const SceneModel scene = runScene();
	RunSelection selection;
	// with nothing left out the selection is empty, as the builder reads it, and every occurrence counts
	QVERIFY(selection.selectedOccurrences(scene, kPeriod).empty());
	QCOMPARE(selection.selectedCount(scene, kPeriod), 5);
	QCOMPARE(selection.selectedInPeriodCount(scene, kPeriod), 4);

	selection.setExcluded(occurrence("S2", 2), true);
	// an occurrence can be left out
	QVERIFY(selection.hasExclusions());
	QVERIFY(selection.isExcluded(occurrence("S2", 2)));
	QVERIFY(!selection.isExcluded(occurrence("S2", 1)));
	const SceneRunSelection selected = selection.selectedOccurrences(scene, kPeriod);
	// the selection holds every occurrence except the ones that are left out
	QCOMPARE(selected.size(), std::size_t(4));
	QCOMPARE(selected.count(occurrence("S2", 2)), std::size_t(0));
	QCOMPARE(selected.count(occurrence("S2", 3)), std::size_t(1));
	QCOMPARE(selected.count(occurrence("S1", 1)), std::size_t(1));
	QCOMPARE(selected.count(occurrence("S3", 1)), std::size_t(1));
	// the counts leave out the excluded occurrence
	QCOMPARE(selection.selectedCount(scene, kPeriod), 4);
	QCOMPARE(selection.selectedInPeriodCount(scene, kPeriod), 3);
	selection.setExcluded(occurrence("S2", 3), true);
	// an excluded occurrence that enters after the period does not lower the count in the period
	QCOMPARE(selection.selectedCount(scene, kPeriod), 3);
	QCOMPARE(selection.selectedInPeriodCount(scene, kPeriod), 3);

	selection.setExcluded(occurrence("S2", 2), false);
	selection.setExcluded(occurrence("S2", 3), false);
	// including the occurrences again leaves nothing excluded
	QVERIFY(!selection.hasExclusions());
	QVERIFY(selection.selectedOccurrences(scene, kPeriod).empty());

	selection.setExcluded(occurrence("gone", 1), true);
	// an exclusion of a service that does not exist is not counted
	QCOMPARE(selection.selectedCount(scene, kPeriod), 5);

	selection.excludeAll(scene, kPeriod);
	// excluding all leaves 5 occurrences out and none selected
	QCOMPARE(selection.excluded().size(), std::size_t(5));
	QCOMPARE(selection.selectedCount(scene, kPeriod), 0);
	QCOMPARE(selection.selectedInPeriodCount(scene, kPeriod), 0);
	QVERIFY(selection.selectedOccurrences(scene, kPeriod).empty());
	selection.includeAll();
	// including all clears the exclusions
	QVERIFY(!selection.hasExclusions());
	QCOMPARE(selection.selectedCount(scene, kPeriod), 5);
}

void TestRunSelection::prunesExclusions() {
	const SceneModel scene = runScene();
	RunSelection selection;
	for (const SceneServiceOccurrence& value : {occurrence("S1", 1), occurrence("S2", 4), occurrence("S2", 0),
			 occurrence("gone", 1), occurrence("S3", 2)})
		selection.setExcluded(value, true);
	selection.pruneExcluded(scene, kPeriod);
	QVERIFY2(selection.excluded() == SceneRunSelection({occurrence("S1", 1)}),
		"pruning forgets services that are gone and occurrences beyond the count of their service");
	selection.setExcluded(occurrence("S3", 2), true);
	selection.pruneExcluded(scene, 3600.0);
	QVERIFY2(selection.excluded() == SceneRunSelection({occurrence("S1", 1), occurrence("S3", 2)}),
		"an occurrence stays when the period is long enough for it");
}

void TestRunSelection::followsServiceRenames() {
	RunSelection selection;
	selection.setExcluded(occurrence("S2", 1), true);
	selection.setExcluded(occurrence("S2", 3), true);
	selection.setExcluded(occurrence("S1", 1), true);
	selection.serviceRenamed("S2", "S2b");
	QVERIFY2(selection.excluded() == SceneRunSelection({occurrence("S1", 1), occurrence("S2b", 1), occurrence("S2b", 3)}),
		"renaming a service moves its exclusions to the new id and keeps the occurrence numbers");
	selection.serviceRenamed("S1", "S1");
	selection.serviceRenamed("other", "S9");
	QVERIFY2(selection.excluded() == SceneRunSelection({occurrence("S1", 1), occurrence("S2b", 1), occurrence("S2b", 3)}),
		"renaming to the same id, or a service without exclusions, changes nothing");
}

void TestRunSelection::followsHistorySteps() {
	const SceneModel withScenarios = sceneWithScenarios({"base", "alt"});
	SceneModel withoutS3 = withScenarios;
	withoutS3.services.pop_back();
	SceneHistoryEntry state = historyState(withScenarios, "base", {occurrence("S2", 1), occurrence("S3", 1)});
	state.modifiedScenarioIds = {"alt"};
	RunSelection selection;
	selection.selectScenario("base");
	selection.setExcluded(occurrence("S2", 3), true);
	selection.markScenarioModified("base");
	selection.historyRestored(withoutS3, state, kPeriod);
	QVERIFY2(selection.excluded() == SceneRunSelection({occurrence("S2", 3), occurrence("S3", 1)}),
		"a service that comes back has what the state left out of it, and the others keep what is left out now");
	QVERIFY2(selection.isScenarioModified("alt") && !selection.isScenarioModified("base"), "the edited scenarios are those of the state");
	selection.historyRestored(withScenarios, historyState(withoutS3, "base"), kPeriod);
	QVERIFY2(selection.excluded() == SceneRunSelection({occurrence("S2", 3)}), "a service that is gone loses what was left out of it");

	selection.historyRestored(sceneWithScenarios({"base"}), historyState(withScenarios, "alt"), kPeriod);
	// The scenario of the state is selected when it comes back,
	QCOMPARE(selection.scenarioId(), "alt");
	selection.selectScenario("base");
	selection.historyRestored(withScenarios, historyState(withScenarios, "alt"), kPeriod);
	// and not when it was there before.
	QCOMPARE(selection.scenarioId(), "base");
	selection.selectScenario("extra");
	selection.historyRestored(sceneWithScenarios({"base", "alt", "extra"}), historyState(withScenarios, "alt"), kPeriod);
	// It takes the place of a selected scenario that is gone,
	QCOMPARE(selection.scenarioId(), "alt");
	selection.selectScenario("extra");
	selection.historyRestored(sceneWithScenarios({"base", "alt", "extra"}), historyState(withScenarios, "gone"), kPeriod);
	// and when the state has none either, the default scenario does.
	QCOMPARE(selection.scenarioId(), "base");
}

void TestRunSelection::keepsExclusionsOutOfOversizedScene() {
	SceneModel scene = runScene();
	scene.services[1].repeatCount = RuntimeLimits::kMaxExpandedTrains + 1;
	RunSelection selection;
	selection.setExcluded(occurrence("S1", 1), true);
	// a scene with more occurrences than a run can expand keeps the exclusions out of the selection
	QCOMPARE_GT(sceneTotalOccurrences(scene, nullptr, kPeriod), RuntimeLimits::kMaxExpandedTrains);
	QVERIFY(selection.selectedOccurrences(scene, kPeriod).empty());
	QCOMPARE(selection.selectedInPeriodCount(scene, kPeriod), sceneInPeriodOccurrences(scene, nullptr, kPeriod));
}

QTEST_APPLESS_MAIN(TestRunSelection)
#include "test_runselection.moc"
