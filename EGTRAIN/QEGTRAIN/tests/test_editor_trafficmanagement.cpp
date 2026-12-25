#include "editors/TrafficManagementPanel.h"
#include "scene/SceneReferences.h"
#include "support/EditHistory.h"

#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

#include <string>
#include <vector>

static SceneModel caseScene() {
	SceneModel scene;
	scene.name = "Case D";
	scene.baseTime = "08:00:00";
	return scene;
}

// The texts of the checked entries of a list.
static QStringList checkedTexts(const QListWidget* list) {
	QStringList texts;
	for (int row = 0; row < list->count(); ++row)
		if (list->item(row)->checkState() == Qt::Checked)
			texts << list->item(row)->text();
	return texts;
}

class TestTrafficManagementPanel : public QObject {
	Q_OBJECT

private slots:
	/// The heading, the group Dwell time control with its five fields, and a tooltip that says the setting acts on trains.
	void namesFields();
	/// Dwell control defaults off with its parameter defaults, edits as Undo steps and leaves the other fields.
	void editsDwellControl();
	/// Each check box of the lists Services and Stations is one Undo step, and the note says what the lists mean.
	void limitsDwellControlToServicesAndStations();
	/// The lists follow the edits of other panels: a renamed service and station stay checked, and a new station joins. A
	/// value that is being typed meanwhile is kept.
	void listsFollowEditsOfOtherPanels();
};

void TestTrafficManagementPanel::namesFields() {
	TrafficManagementPanel panel;
	const auto* heading = panel.findChild<QLabel*>("trafficManagementHeading");
	if (heading == nullptr)
		QFAIL("the panel has no heading");
	QCOMPARE(heading->text(), "Real-time traffic management");
	const auto* group = panel.findChild<QGroupBox*>("dwellControlGroup");
	if (group == nullptr)
		QFAIL("the panel has no group Dwell time control");
	QCOMPARE(group->title(), "Dwell time control");
	for (QWidget* field : std::initializer_list<QWidget*>{panel.dwellControlCheck(), panel.dwellControlMinEdit(),
			 panel.dwellControlMaxHoldEdit(), panel.dwellControlHeadwayFractionEdit(), panel.dwellControlLateThresholdEdit(),
			 panel.dwellControlServiceList(), panel.dwellControlStationList()}) {
		QVERIFY(group->isAncestorOf(field));
		// Without a scene the fields are disabled.
		QVERIFY(!field->isEnabled());
	}
	QVERIFY(panel.dwellControlCheck()->toolTip().startsWith("Acts on trains"));
}

void TestTrafficManagementPanel::editsDwellControl() {
	SceneDocument document;
	TrafficManagementPanel panel;
	RunSelection selection;
	panel.setDocument(&document);
	document.replace(caseScene(), false);
	EditHistory history(document, selection, panel);
	QVERIFY(!panel.dwellControlCheck()->isChecked());
	QVERIFY(panel.dwellControlCheck()->isEnabled());
	QCOMPARE_EQ(panel.dwellControlMinEdit()->value(), kDefaultDwellControlMinSeconds);
	QCOMPARE_EQ(panel.dwellControlMaxHoldEdit()->value(), kDefaultDwellControlMaxHoldSeconds);
	QCOMPARE_EQ(panel.dwellControlHeadwayFractionEdit()->value(), kDefaultDwellControlHeadwayFraction);
	QCOMPARE_EQ(panel.dwellControlLateThresholdEdit()->value(), kDefaultDwellControlLateThresholdSeconds);

	const quint64 revision = document.revision();
	panel.dwellControlCheck()->setChecked(true);
	QVERIFY(document.model().settings.dwellControl);
	QCOMPARE(document.lastChangeLabel(), "Edit case settings");
	panel.dwellControlMinEdit()->setValue(15.0);
	panel.dwellControlMaxHoldEdit()->setValue(90.0);
	panel.dwellControlHeadwayFractionEdit()->setValue(0.75);
	panel.dwellControlLateThresholdEdit()->setValue(45.0);
	QCOMPARE(document.revision(), revision + 5);
	const SceneSimulationSettings& settings = document.model().settings;
	QVERIFY(settings.dwellControl);
	QCOMPARE_EQ(settings.dwellControlMinSeconds, 15.0);
	QCOMPARE_EQ(settings.dwellControlMaxHoldSeconds, 90.0);
	QCOMPARE_EQ(settings.dwellControlHeadwayFraction, 0.75);
	QCOMPARE_EQ(settings.dwellControlLateThresholdSeconds, 45.0);

	QVERIFY(history.undo());
	QCOMPARE_EQ(document.model().settings.dwellControlLateThresholdSeconds, kDefaultDwellControlLateThresholdSeconds);
	QCOMPARE_EQ(panel.dwellControlLateThresholdEdit()->value(), kDefaultDwellControlLateThresholdSeconds);
	// Undo of one field leaves the others.
	QCOMPARE_EQ(document.model().settings.dwellControlHeadwayFraction, 0.75);
	QVERIFY(document.model().settings.dwellControl);
	QVERIFY(history.redo());
	QCOMPARE_EQ(panel.dwellControlLateThresholdEdit()->value(), 45.0);
	panel.dwellControlCheck()->setChecked(false);
	QVERIFY(!document.model().settings.dwellControl);
	QCOMPARE_EQ(document.model().settings.dwellControlMinSeconds, 15.0);
	panel.hide();
}

// A case with the services IC1 and SPR2 and the stations st-a, named Alpha, and st-b without a name.
static SceneModel sceneWithServicesAndStations() {
	SceneModel scene = caseScene();
	for (const char* id : {"IC1", "SPR2"}) {
		SceneService service;
		service.id = id;
		scene.services.push_back(service);
	}
	for (const char* id : {"st-a", "st-b"}) {
		SceneStation station;
		station.id = id;
		scene.stations.push_back(station);
	}
	scene.stations.front().name = "Alpha";
	return scene;
}

void TestTrafficManagementPanel::limitsDwellControlToServicesAndStations() {
	SceneDocument document;
	TrafficManagementPanel panel;
	RunSelection selection;
	panel.setDocument(&document);
	SceneModel scene = sceneWithServicesAndStations();
	// An id that the case does not have is shown checked after the others, so that it can be unchecked.
	scene.settings.dwellControlServices = {"gone"};
	document.replace(scene, false);
	EditHistory history(document, selection, panel);
	QListWidget* const services = panel.dwellControlServiceList();
	QListWidget* const stations = panel.dwellControlStationList();
	QCOMPARE(services->count(), 3);
	QCOMPARE(checkedTexts(services), QStringList({"gone"}));
	QCOMPARE(stations->count(), 2);
	// A station is shown by its name, with its id in the tooltip, and by its id when it has no name.
	QCOMPARE(stations->item(0)->text(), "Alpha");
	QCOMPARE(stations->item(0)->toolTip(), "st-a");
	QCOMPARE(stations->item(1)->text(), "st-b");
	QVERIFY(checkedTexts(stations).isEmpty());
	const QLabel* const note = panel.dwellControlScopeNote();
	QVERIFY(note->text().startsWith("When on, dwell time control acts on the trains of the checked services, at every station."));

	const quint64 revision = document.revision();
	const QSignalSpy edits(&panel, &TrafficManagementPanel::changed);
	services->item(2)->setCheckState(Qt::Unchecked);
	QVERIFY(document.model().settings.dwellControlServices.empty());
	QVERIFY(note->text().startsWith("When on, dwell time control acts on the trains of every service, at every station."));
	services->item(1)->setCheckState(Qt::Checked);
	stations->item(0)->setCheckState(Qt::Checked);
	QCOMPARE(document.revision(), revision + 3);
	QCOMPARE(edits.count(), 3);
	QCOMPARE(document.lastChangeLabel(), "Edit case settings");
	QVERIFY(document.model().settings.dwellControlServices == std::vector<std::string>({"SPR2"}));
	QVERIFY(document.model().settings.dwellControlStations == std::vector<std::string>({"st-a"}));
	QVERIFY(note->text().startsWith("When on, dwell time control acts on the trains of the checked services, at the checked stations."));

	// Undo takes back the station alone.
	QVERIFY(history.undo());
	QVERIFY(document.model().settings.dwellControlStations.empty());
	QVERIFY(checkedTexts(stations).isEmpty());
	QCOMPARE(checkedTexts(services), QStringList({"SPR2"}));
	QVERIFY(history.redo());
	QCOMPARE(checkedTexts(stations), QStringList({"Alpha"}));

	// Two services with the same id have an entry each. With one of the two unchecked the id is still listed, so that is no edit.
	QVERIFY(document.edit(SceneDocument::Services, "Same id", [](SceneModel& edited) { edited.services[0].id = "SPR2"; }));
	QCOMPARE(checkedTexts(services), QStringList({"SPR2", "SPR2"}));
	const quint64 repeated = document.revision();
	services->item(0)->setCheckState(Qt::Unchecked);
	QCOMPARE(document.revision(), repeated);
}

void TestTrafficManagementPanel::listsFollowEditsOfOtherPanels() {
	SceneDocument document;
	TrafficManagementPanel panel;
	panel.setDocument(&document);
	SceneModel scene = sceneWithServicesAndStations();
	scene.settings.dwellControlServices = {"IC1"};
	scene.settings.dwellControlStations = {"st-b"};
	document.replace(scene, false);
	QListWidget* const services = panel.dwellControlServiceList();
	QListWidget* const stations = panel.dwellControlStationList();
	panel.show();
	const auto hide = qScopeGuard([&panel] { panel.hide(); });
	panel.activateWindow();
	QDoubleSpinBox* const maxHold = panel.dwellControlMaxHoldEdit();
	maxHold->setFocus();
	QApplication::processEvents();
	QVERIFY(maxHold->hasFocus());
	maxHold->findChild<QLineEdit*>()->setText("90");
	QCOMPARE_EQ(document.model().settings.dwellControlMaxHoldSeconds, kDefaultDwellControlMaxHoldSeconds);
	QVERIFY(document.edit(SceneDocument::Services, "Rename service", [](SceneModel& edited) {
		sceneRewriteServiceReferences(edited, "IC1", "IC9");
		edited.services[0].id = "IC9";
	}));
	QCOMPARE(checkedTexts(services), QStringList({"IC9"}));
	QCOMPARE(services->count(), 2);
	// The typed value was taken before the panel showed the settings again.
	QCOMPARE_EQ(document.model().settings.dwellControlMaxHoldSeconds, 90.0);
	QVERIFY(document.edit(SceneDocument::Infrastructure, "Rename station", [](SceneModel& edited) {
		sceneRewriteStationReferences(edited, "st-b", "st-x");
		edited.stations[1].id = "st-x";
		SceneStation added;
		added.id = "st-c";
		edited.stations.push_back(added);
	}));
	QCOMPARE(checkedTexts(stations), QStringList({"st-x"}));
	QCOMPARE(stations->count(), 3);
	// With nothing typed the panel makes no edit of its own.
	QCOMPARE(document.lastChangeLabel(), "Rename station");
	QVERIFY(document.model().settings.dwellControlStations == std::vector<std::string>({"st-x"}));
}

QTEST_MAIN(TestTrafficManagementPanel)
#include "test_editor_trafficmanagement.moc"
