#include "app/RunSelection.h"
#include "editors/SceneDocument.h"
#include "editors/TimetableSwitchPanel.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QString>
#include <QStringList>
#include <QTest>

#include <string>
#include <vector>

// A case of one hour with the timetable variants closure and spare. The scenario base has the track closures close, from 600 s to
// 1800 s, and open, without an end, a breakdown and the switch morning to closure from 300 s to 900 s. The scenario alt has none.
static SceneModel switchScene() {
	SceneModel scene;
	scene.name = "Switches";
	scene.settings.hasDuration = true;
	scene.settings.durationSeconds = 3600.0;
	SceneService service;
	service.id = "s1";
	scene.services = {service};
	scene.timetables = {{"closure", "Closure", {}}, {"spare", "", {"s1"}}};
	SceneIncident close;
	close.id = "close";
	close.type = IncidentType::TrackClosure;
	close.sections = {"b1"};
	close.startSeconds = 600.0;
	close.endSeconds = 1800.0;
	close.hasEndSeconds = true;
	SceneIncident open = close;
	open.id = "open";
	open.startSeconds = 1200.0;
	open.endSeconds = 0.0;
	open.hasEndSeconds = false;
	SceneIncident breakdown;
	breakdown.id = "breakdown";
	breakdown.type = IncidentType::TrainBreakdown;
	breakdown.target = "s1";
	SceneScenario base;
	base.id = "base";
	base.incidents = {close, breakdown, open};
	base.timetableSwitches = {{"morning", "closure", 300.0, 900.0}};
	SceneScenario alt;
	alt.id = "alt";
	scene.scenarios = {base, alt};
	scene.defaultScenarioId = "base";
	return scene;
}

static QStringList items(const QListWidget* list) {
	QStringList result;
	for (int row = 0; row < list->count(); ++row)
		result << list->item(row)->text();
	return result;
}

static QStringList choices(const QComboBox* combo) {
	QStringList result;
	for (int index = 0; index < combo->count(); ++index)
		result << combo->itemText(index);
	return result;
}

// A panel with a run selection of its own on a document that shows switchScene(), with the scenario base selected.
struct SwitchFixture {
	SceneDocument document;
	TimetableSwitchPanel panel;
	RunSelection selection;
	QStringList status;

	SwitchFixture() {
		panel.setRunSelection(&selection);
		panel.setDocument(&document);
		document.replace(switchScene(), false);
		selection.selectScenario("base");
		panel.refresh();
		QObject::connect(&panel, &TimetableSwitchPanel::statusMessage, &panel, [this](const QString& text, int) { status << text; });
	}

	// The panel is hidden while the fixture is whole, as in the other editor tests.
	~SwitchFixture() { panel.hide(); }

	const std::vector<SceneTimetableSwitch>& switches() const { return document.model().scenarios[0].timetableSwitches; }
};

class TestTimetableSwitchPanel : public QObject {
	Q_OBJECT

private slots:
	/// Without a scene the panel shows nothing and edits nothing.
	void showsNothingWithoutScene();
	/// The list shows each switch with its variant and window, and the fields show the selected one.
	void listsAndShowsSwitches();
	/// Each field edit is one edit of the scenario, which marks it modified.
	void editsFields();
	/// Copy times puts the start and end of the chosen track closure into the switch, or the end of the run for an open one.
	void copiesIncidentTimes();
	/// Add, Duplicate and Delete give unique ids and report the deletion.
	void addsDuplicatesAndDeletes();
	/// Another scenario shows its own switches, and Add adds to it.
	void showsOtherScenario();
	/// While a run uses the scene the panel edits nothing.
	void ignoresActionsWhileRunUsesScene();
	/// The transition rules of the selected switch are listed, added, edited and deleted, each change one edit of the scenario.
	void editsTransitions();
};

void TestTimetableSwitchPanel::showsNothingWithoutScene() {
	TimetableSwitchPanel panel;
	QCOMPARE(panel.listWidget()->count(), 0);
	QVERIFY(!panel.addButton()->isEnabled());
	QVERIFY(!panel.timetableCombo()->isEnabled());
	QVERIFY(!panel.startEdit()->isEnabled());
	QVERIFY(!panel.copyButton()->isEnabled());
	SceneDocument document;
	panel.setDocument(&document);
	panel.addSwitch();
	panel.duplicateSwitch();
	panel.deleteSwitch();
	panel.copyIncidentTimes();
	panel.commitPendingEditors();
	QCOMPARE(document.revision(), quint64(0));
}

void TestTimetableSwitchPanel::listsAndShowsSwitches() {
	SwitchFixture f;
	QCOMPARE(items(f.panel.listWidget()), QStringList({"morning: Closure from 300 s to 900 s"}));
	QCOMPARE(f.panel.listWidget()->currentRow(), 0);
	// A variant without a name shows its id.
	QCOMPARE(choices(f.panel.timetableCombo()), QStringList({"Closure", "spare"}));
	QCOMPARE(f.panel.timetableCombo()->currentData().toString(), "closure");
	QCOMPARE_EQ(f.panel.startEdit()->value(), 300.0);
	QCOMPARE_EQ(f.panel.endEdit()->value(), 900.0);
	// Only the track closures of the scenario can lend their times.
	QCOMPARE(choices(f.panel.incidentCombo()), QStringList({"close (600 s to 1800 s)", "open (1200 s to the end of the run)"}));
	QVERIFY(f.panel.copyButton()->isEnabled());
	QVERIFY(f.panel.emptyStateLabel()->isHidden());
	QVERIFY(!f.document.isDirty());
	QVERIFY(!f.selection.isScenarioModified("base"));
}

void TestTimetableSwitchPanel::editsFields() {
	SwitchFixture f;
	f.panel.timetableCombo()->setCurrentIndex(1);
	QCOMPARE(f.switches()[0].timetable, "spare");
	QCOMPARE(f.document.lastChangeLabel(), "Change timetable switch variant");
	QVERIFY(f.selection.isScenarioModified("base"));
	QCOMPARE(items(f.panel.listWidget()), QStringList({"morning: spare from 300 s to 900 s"}));
	f.panel.startEdit()->setValue(450.0);
	f.panel.commitStart();
	QCOMPARE_EQ(f.switches()[0].startSeconds, 450.0);
	QCOMPARE(f.document.lastChangeLabel(), "Change timetable switch start");
	f.panel.endEdit()->setValue(1500.0);
	f.panel.commitEnd();
	QCOMPARE_EQ(f.switches()[0].endSeconds, 1500.0);
	QCOMPARE(f.document.lastChangeLabel(), "Change timetable switch end");
	// A field that does not change makes no edit.
	const quint64 revision = f.document.revision();
	f.panel.commitEnd();
	QCOMPARE(f.document.revision(), revision);
	// The announcement shows the start until it has a value of its own, and the start itself takes that away again.
	QCOMPARE_EQ(f.panel.announceEdit()->value(), 450.0);
	f.panel.announceEdit()->setValue(200.0);
	f.panel.commitAnnounce();
	QCOMPARE(f.switches()[0].announceSeconds, std::optional<double>(200.0));
	QCOMPARE(f.document.lastChangeLabel(), "Change timetable switch announcement");
	f.panel.announceEdit()->setValue(450.0);
	f.panel.commitAnnounce();
	QVERIFY(!f.switches()[0].announceSeconds);
}

void TestTimetableSwitchPanel::copiesIncidentTimes() {
	SwitchFixture f;
	f.panel.copyButton()->click();
	QCOMPARE_EQ(f.switches()[0].startSeconds, 600.0);
	QCOMPARE_EQ(f.switches()[0].endSeconds, 1800.0);
	QCOMPARE(f.document.lastChangeLabel(), "Copy incident times to timetable switch");
	QCOMPARE_EQ(f.panel.startEdit()->value(), 600.0);
	QCOMPARE_EQ(f.panel.endEdit()->value(), 1800.0);
	QCOMPARE(f.panel.incidentCombo()->currentData().toString(), "close");
	// A closure without an end lends the end of the run.
	f.panel.incidentCombo()->setCurrentIndex(1);
	f.panel.copyButton()->click();
	QCOMPARE_EQ(f.switches()[0].startSeconds, 1200.0);
	QCOMPARE_EQ(f.switches()[0].endSeconds, 3600.0);
	QCOMPARE(f.panel.incidentCombo()->currentData().toString(), "open");
	// The switch keeps no link to the incident.
	QCOMPARE(f.switches()[0].timetable, "closure");
	QCOMPARE(f.switches()[0].id, "morning");
}

void TestTimetableSwitchPanel::addsDuplicatesAndDeletes() {
	SwitchFixture f;
	f.panel.addSwitch();
	QCOMPARE(f.switches().size(), std::size_t{2});
	QCOMPARE(f.switches()[1].id, "switch");
	QCOMPARE(f.switches()[1].timetable, "closure");
	QCOMPARE_EQ(f.switches()[1].startSeconds, 0.0);
	QCOMPARE_EQ(f.switches()[1].endSeconds, 3600.0);
	QCOMPARE(f.panel.listWidget()->currentRow(), 1);
	QCOMPARE(f.document.lastChangeLabel(), "Add timetable switch");
	f.panel.listWidget()->setCurrentRow(0);
	f.panel.duplicateSwitch();
	QCOMPARE(f.switches().size(), std::size_t{3});
	QCOMPARE(f.switches()[1].id, "morning_copy");
	QCOMPARE_EQ(f.switches()[1].startSeconds, 300.0);
	QCOMPARE(f.panel.listWidget()->currentRow(), 1);
	f.panel.deleteSwitch();
	QCOMPARE(f.switches().size(), std::size_t{2});
	QCOMPARE(f.switches()[1].id, "switch");
	QCOMPARE(f.status, QStringList({"Deleted timetable switch 'morning_copy'. Undo restores it."}));
}

void TestTimetableSwitchPanel::showsOtherScenario() {
	SwitchFixture f;
	f.selection.selectScenario("alt");
	f.panel.refresh();
	QCOMPARE(f.panel.listWidget()->count(), 0);
	QVERIFY(!f.panel.emptyStateLabel()->isHidden());
	QCOMPARE(f.panel.emptyStateLabel()->text(), "This scenario has no timetable switches. Use Add.");
	QVERIFY2(!f.panel.copyButton()->isEnabled(), "a scenario without track closures has no times to copy");
	f.panel.addSwitch();
	QCOMPARE(f.document.model().scenarios[1].timetableSwitches.size(), std::size_t{1});
	// The id is free across the scenarios.
	QCOMPARE(f.document.model().scenarios[1].timetableSwitches[0].id, "switch");
	QVERIFY(f.selection.isScenarioModified("alt"));
	QVERIFY(!f.selection.isScenarioModified("base"));
}

void TestTimetableSwitchPanel::ignoresActionsWhileRunUsesScene() {
	SwitchFixture f;
	f.document.markSaved();
	f.document.setEditable(false);
	f.panel.refresh();
	QVERIFY(!f.panel.listWidget()->isEnabled());
	QVERIFY(!f.panel.addButton()->isEnabled());
	QVERIFY(!f.panel.duplicateButton()->isEnabled());
	QVERIFY(!f.panel.deleteButton()->isEnabled());
	QVERIFY(!f.panel.timetableCombo()->isEnabled());
	QVERIFY(!f.panel.startEdit()->isEnabled());
	QVERIFY(!f.panel.copyButton()->isEnabled());
	f.panel.startEdit()->setValue(5.0);
	f.panel.commitStart();
	f.panel.commitTimetable(1);
	f.panel.copyIncidentTimes();
	f.panel.addSwitch();
	f.panel.duplicateSwitch();
	f.panel.deleteSwitch();
	QVERIFY(!f.panel.transitionAddButton()->isEnabled());
	f.panel.addTransition();
	f.panel.deleteTransition();
	QVERIFY(!f.document.isDirty());
	QCOMPARE(f.switches().size(), std::size_t{1});
	QVERIFY(f.switches()[0].transitions.empty());
}

void TestTimetableSwitchPanel::editsTransitions() {
	SwitchFixture f;
	// s1 calls at A, B and C; v1 of closure runs from B and v2 of spare from C.
	SceneModel scene = switchScene();
	const auto stop = [](const char* station) {
		SceneStop call;
		call.stationId = station;
		return call;
	};
	scene.services[0].stops = {stop("A"), stop("B"), stop("C")};
	SceneService v1;
	v1.id = "v1";
	v1.timetable = "closure";
	v1.stops = {stop("B"), stop("A")};
	SceneService v2 = v1;
	v2.id = "v2";
	v2.timetable = "spare";
	scene.services.push_back(v1);
	scene.services.push_back(v2);
	f.document.replace(scene, false);
	f.panel.refresh();
	QCOMPARE(f.panel.transitionList()->count(), 0);
	QVERIFY(f.panel.transitionAddButton()->isEnabled());
	QVERIFY(!f.panel.transitionDeleteButton()->isEnabled());
	QVERIFY(!f.panel.transitionEndCombo()->isEnabled());

	f.panel.transitionAddButton()->click();
	QCOMPARE(f.document.lastChangeLabel(), "Add timetable switch transition");
	QVERIFY(f.selection.isScenarioModified("base"));
	QCOMPARE(f.switches()[0].transitions.size(), std::size_t{1});
	QCOMPARE(f.switches()[0].transitions[0].serviceId, "s1");
	QCOMPARE(items(f.panel.transitionList()), QStringList({"s1-1 ends at its next stop"}));
	QCOMPARE(f.panel.transitionServiceCombo()->count(), 1);
	QCOMPARE(f.panel.transitionServiceCombo()->currentData().toString(), "s1");
	// The end is the next stop or a stop after the first, and only a named station lets the train continue as a train of the variant.
	QCOMPARE(choices(f.panel.transitionEndCombo()), QStringList({"Next stop", "B", "C"}));
	QCOMPARE(f.panel.continueServiceCombo()->count(), 2);
	QCOMPARE(f.panel.continueServiceCombo()->itemData(1).toString(), "v1");
	QVERIFY(!f.panel.continueServiceCombo()->isEnabled());

	f.panel.transitionEndCombo()->setCurrentIndex(1);
	QCOMPARE(f.switches()[0].transitions[0].endAtStation, "B");
	QCOMPARE(f.document.lastChangeLabel(), "Change transition end");
	QVERIFY(f.panel.continueServiceCombo()->isEnabled());
	f.panel.continueServiceCombo()->setCurrentIndex(1);
	QCOMPARE(f.switches()[0].transitions[0].continueAsServiceId, "v1");
	QCOMPARE(f.document.lastChangeLabel(), "Change transition continuation");
	QCOMPARE(items(f.panel.transitionList()), QStringList({"s1-1 ends at B, continues as v1-1"}));
	QVERIFY(f.panel.continueOccurrenceEdit()->isEnabled());
	f.panel.transitionOccurrenceEdit()->setValue(1);
	const quint64 revision = f.document.revision();
	f.panel.commitTransitionOccurrence();
	QCOMPARE(f.document.revision(), revision);
	// The next stop takes the continuation away.
	f.panel.transitionEndCombo()->setCurrentIndex(0);
	QVERIFY(f.switches()[0].transitions[0].continueAsServiceId.empty());
	QCOMPARE(items(f.panel.transitionList()), QStringList({"s1-1 ends at its next stop"}));

	f.panel.transitionDeleteButton()->click();
	QVERIFY(f.switches()[0].transitions.empty());
	QCOMPARE(f.status, QStringList({"Deleted transition 's1-1 ends at its next stop'. Undo restores it."}));
	QVERIFY(!f.panel.transitionDeleteButton()->isEnabled());
}

QTEST_MAIN(TestTimetableSwitchPanel)
#include "test_editor_timetableswitch.moc"
