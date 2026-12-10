#include "editors/TrafficManagementPanel.h"
#include "support/EditHistory.h"

#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QLabel>
#include <QTest>

static SceneModel caseScene() {
	SceneModel scene;
	scene.name = "Case D";
	scene.baseTime = "08:00:00";
	return scene;
}

class TestTrafficManagementPanel : public QObject {
	Q_OBJECT

private slots:
	/// The heading, the group Dwell time control with its five fields, and a tooltip that says the setting acts on trains.
	void namesFields();
	/// Dwell control defaults off with its parameter defaults, edits as Undo steps and leaves the other fields.
	void editsDwellControl();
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
			 panel.dwellControlMaxHoldEdit(), panel.dwellControlHeadwayFractionEdit(), panel.dwellControlLateThresholdEdit()}) {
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

QTEST_MAIN(TestTrafficManagementPanel)
#include "test_editor_trafficmanagement.moc"
