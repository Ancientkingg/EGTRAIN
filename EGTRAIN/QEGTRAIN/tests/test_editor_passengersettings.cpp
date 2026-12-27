#include "app/DispatchController.h"
#include "editors/DwellModelPanel.h"
#include "editors/PassengerSettingsPanel.h"
#include "editors/RouteChoicePanel.h"
#include "scene/SceneWriter.h"
#include "simulation/InitialParameters.h"
#include "simulation/SimulationRun.h"
#include "support/EditHistory.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

static SceneModel caseScene() {
	SceneModel scene;
	scene.name = "Case P";
	scene.baseTime = "08:00:00";
	scene.settings.hasDuration = true;
	scene.settings.durationSeconds = 3600.0;
	return scene;
}

// The text field of a number field.
static QLineEdit* spinText(QAbstractSpinBox* edit) {
	return edit->findChild<QLineEdit*>();
}

// Gives a field of a shown panel the focus, as a click does.
static bool giveFocus(QWidget* edit) {
	edit->setFocus();
	QApplication::processEvents();
	if (!edit->hasFocus())
		std::cerr << "failed: " << edit->objectName().toStdString() << " did not get the focus\n";
	return edit->hasFocus();
}

// The labels of the rows of the form of `group`, from the top.
static QStringList rowLabels(const QGroupBox* group) {
	QStringList labels;
	const auto* form = qobject_cast<const QFormLayout*>(group->layout());
	for (int row = 0; form && row < form->rowCount(); ++row) {
		if (const QLayoutItem* item = form->itemAt(row, QFormLayout::LabelRole)) {
			if (const auto* label = qobject_cast<const QLabel*>(item->widget()))
				labels << label->text();
		}
	}
	return labels;
}

// A panel on a document that shows `scene`.
template <typename Panel>
struct PanelFixture {
	SceneDocument document;
	Panel panel;
	RunSelection selection;

	explicit PanelFixture(const SceneModel& scene) {
		panel.setDocument(&document);
		document.replace(scene, false);
	}

	// The panel is hidden while the fixture is whole. A panel destroyed while shown loses the focus in its QWidget
	// destructor, and a field that had the focus then calls a slot of the panel whose own part is already gone.
	~PanelFixture() { panel.hide(); }
	PanelFixture(const PanelFixture&) = delete;
	PanelFixture& operator=(const PanelFixture&) = delete;
};

// The dwell model fields of `panel`: the eight coefficients and the two shares.
static std::vector<QDoubleSpinBox*> dwellNumberFields(const DwellModelPanel& panel) {
	std::vector<QDoubleSpinBox*> fields;
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta)
		fields.push_back(panel.coefficientEdit(beta));
	fields.push_back(panel.platformCrowdingEdit());
	fields.push_back(panel.onboardCrowdingEdit());
	return fields;
}

// Paimpol as it loads from the committed scenes, which give no dwell model keys.
static SceneLoadResult loadPaimpol() {
	return loadScene(std::string(EGTRAIN_SCENES_DIR) + "/Paimpol");
}

class TestPassengerSettingsPanels : public QObject {
	Q_OBJECT

private slots:
	/// The three tabs show disabled fields without a scene and edit nothing.
	void showsNothingWithoutScene();
	/// The General tab names its group, its subsection and its fields as the Passengers dock shows them.
	void namesGeneralFields();
	/// The walking time, the wait for a late service and the wait with no journey option edit one Undo step each.
	void editsPassengerTimes();
	/// A stored time outside the range of its field stays stored until the user edits that field.
	void keepsUntouchedPassengerTimes();
	/// The average mass and the brakes that adapt to the load edit one Undo step each and leave the other settings.
	void editsPassengerMass();
	/// Deterministic stores even and Random stores random.
	void editsDemandArrivals();
	/// The Yes and No choices store the platform capacity limit and the passenger history.
	void editsYesNoChoices();
	/// The Dwell Time Model tab names each coefficient with its beta and the thresholds by what they do.
	void namesDwellModelFields();
	/// Shows the defaults of the dwell model for a case without its keys and edits each kind of field with Undo and Redo.
	void editsDwellModel();
	/// Restore defaults leaves the dwell model keys out of the case as one Undo step.
	void restoresDwellModelDefaults();
	/// Opening and saving a case without editing the dwell model keeps its scene files as they were.
	void savesUneditedDwellModelUnchanged();
	/// The next run takes an edited dwell coefficient from the document, without a save.
	void runUsesEditedDwellModel();
	/// The Route Choice Model tab lists the most transfers first, then the weights, each with its unit in the tooltip.
	void namesRouteChoiceFields();
	/// The transfer limit edits as one Undo step and keeps a stored value outside its range.
	void editsPassengerTransfers();
	/// The five route choice numbers edit one Undo step each and leave the others.
	void editsRouteChoiceWeights();
};

void TestPassengerSettingsPanels::showsNothingWithoutScene() {
	PassengerSettingsPanel general;
	DwellModelPanel dwell;
	RouteChoicePanel route;
	for (QWidget* field : std::initializer_list<QWidget*>{general.walkingSecondsEdit(), general.lateThresholdEdit(),
			 general.noRouteWaitEdit(), general.passengerMassEdit(), general.brakesAdaptRadio(true), general.brakesAdaptRadio(false),
			 general.demandArrivalsCombo(), general.fullPlatformQueueRadio(true), general.fullPlatformQueueRadio(false),
			 general.journeyDetailsRadio(true), general.journeyDetailsRadio(false),
			 dwell.coefficientEdit(0), dwell.carBoardingEdit(), dwell.restoreButton(), route.maxTransfersEdit(),
			 route.crowdingWeightEdit()})
		QVERIFY2(!field->isEnabled(), qPrintable(field->objectName()));
	SceneDocument document;
	general.setDocument(&document);
	dwell.setDocument(&document);
	route.setDocument(&document);
	// A panel stays disabled while its document holds no scene, and an edit then changes nothing.
	QVERIFY(!general.walkingSecondsEdit()->isEnabled());
	general.walkingSecondsEdit()->setValue(30);
	general.passengerMassEdit()->setValue(80.0);
	general.brakesAdaptRadio(true)->setChecked(true);
	general.fullPlatformQueueRadio(false)->setChecked(true);
	dwell.coefficientEdit(0)->setValue(9.0);
	dwell.restoreButton()->click();
	route.maxTransfersEdit()->setValue(5);
	QCOMPARE(document.revision(), quint64(0));
	QVERIFY(!document.isDirty());
}

void TestPassengerSettingsPanels::namesGeneralFields() {
	PassengerSettingsPanel panel;
	const auto* group = panel.findChild<QGroupBox*>("passengerGeneralGroup");
	if (group == nullptr)
		QFAIL("the tab has no group of general settings");
	QCOMPARE(group->title(), "General passenger settings");
	const auto* heading = panel.findChild<QLabel*>("passengerPreferenceHeading");
	if (heading == nullptr)
		QFAIL("the group has no subsection");
	QCOMPARE(heading->text(), "Passenger preference settings");
	QCOMPARE(rowLabels(group), QStringList({"Walking time across platforms (s per platform)", "Max waiting time for a late service (s)", "Max waiting time with no journey option (s)", "Average passenger mass (kg)", "Do the brakes adapt to the load?", "Arrival times at origin platform", "Join the waiting queue even on a full platform", "Visualize real-time journey details"}));
	QCOMPARE(panel.demandArrivalsCombo()->itemText(0), "Deterministic");
	QCOMPARE(panel.demandArrivalsCombo()->itemText(1), "Random");
	QVERIFY(panel.lateThresholdEdit()->toolTip().contains("keeps waiting for the planned train"));
	QVERIFY(panel.noRouteWaitEdit()->toolTip().contains("leaves the network"));
	QVERIFY(panel.passengerMassEdit()->toolTip().contains("75 kg is an assumption"));
	QVERIFY(panel.brakesAdaptRadio(false)->toolTip().contains("braking distance grows"));
	QVERIFY(panel.journeyDetailsRadio(true)->toolTip().contains("passenger monitor and PassengerEvents.txt"));
	// A screen reader names each choice with its question.
	QCOMPARE(panel.fullPlatformQueueRadio(true)->accessibleName(), "Join the waiting queue even on a full platform: Yes");
	QCOMPARE(panel.journeyDetailsRadio(false)->accessibleName(), "Visualize real-time journey details: No");
}

void TestPassengerSettingsPanels::editsPassengerTimes() {
	PanelFixture<PassengerSettingsPanel> f(caseScene());
	PassengerSettingsPanel& panel = f.panel;
	EditHistory history(f.document, f.selection, panel);
	QCOMPARE(panel.walkingSecondsEdit()->value(), kDefaultPassengerWalkingSeconds);
	QCOMPARE(panel.walkingSecondsEdit()->maximum(), kMaxPassengerWalkingSeconds);
	QCOMPARE(panel.lateThresholdEdit()->value(), kDefaultPassengerLateThresholdSeconds);
	QCOMPARE(panel.lateThresholdEdit()->maximum(), kMaxPassengerLateThresholdSeconds);
	QCOMPARE(panel.noRouteWaitEdit()->value(), kDefaultPassengerNoRouteWaitSeconds);
	QCOMPARE(panel.noRouteWaitEdit()->maximum(), kMaxPassengerNoRouteWaitSeconds);
	QVERIFY(panel.walkingSecondsEdit()->isEnabled());

	const quint64 revision = f.document.revision();
	panel.walkingSecondsEdit()->setValue(45);
	QCOMPARE(f.document.model().settings.passengerWalkingSecondsPerPlatform, 45);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	panel.lateThresholdEdit()->setValue(600);
	panel.noRouteWaitEdit()->setValue(0);
	QCOMPARE(f.document.revision(), revision + 3);
	// Each edit leaves the other two.
	QCOMPARE(f.document.model().settings.passengerWalkingSecondsPerPlatform, 45);
	QCOMPARE(f.document.model().settings.passengerLateThresholdSeconds, 600);
	QCOMPARE(f.document.model().settings.passengerNoRouteWaitSeconds, 0);

	QVERIFY(history.undo());
	QCOMPARE(f.document.model().settings.passengerNoRouteWaitSeconds, kDefaultPassengerNoRouteWaitSeconds);
	QCOMPARE(panel.noRouteWaitEdit()->value(), kDefaultPassengerNoRouteWaitSeconds);
	QCOMPARE(f.document.model().settings.passengerLateThresholdSeconds, 600);
	QVERIFY(history.redo());
	QCOMPARE(panel.noRouteWaitEdit()->value(), 0);
}

void TestPassengerSettingsPanels::keepsUntouchedPassengerTimes() {
	SceneModel scene = caseScene();
	scene.settings.passengerWalkingSecondsPerPlatform = -5;
	scene.settings.passengerLateThresholdSeconds = kMaxPassengerLateThresholdSeconds + 1;
	PanelFixture<PassengerSettingsPanel> f(scene);
	PassengerSettingsPanel& panel = f.panel;
	QCOMPARE(panel.walkingSecondsEdit()->value(), 0);
	QCOMPARE(panel.lateThresholdEdit()->value(), kMaxPassengerLateThresholdSeconds);
	const quint64 revision = f.document.revision();
	panel.show();
	panel.activateWindow();
	for (QSpinBox* field : {panel.walkingSecondsEdit(), panel.lateThresholdEdit()}) {
		QVERIFY(giveFocus(field));
		panel.commitPendingEditors();
	}
	// Visiting the fields stores nothing.
	QCOMPARE(f.document.revision(), revision);
	QVERIFY(giveFocus(panel.noRouteWaitEdit()));
	spinText(panel.noRouteWaitEdit())->setText("120");
	panel.commitPendingEditors();
	// A wait that is being typed is stored, and the other fields keep their stored values.
	QCOMPARE(f.document.model().settings.passengerNoRouteWaitSeconds, 120);
	QCOMPARE(f.document.model().settings.passengerWalkingSecondsPerPlatform, -5);
	QCOMPARE(f.document.model().settings.passengerLateThresholdSeconds, kMaxPassengerLateThresholdSeconds + 1);
	QCOMPARE(f.document.revision(), revision + 1);
}

void TestPassengerSettingsPanels::editsPassengerMass() {
	SceneModel scene = caseScene();
	scene.settings.passengerMassKg = kMaxPassengerMassKg + 1;
	PanelFixture<PassengerSettingsPanel> f(scene);
	PassengerSettingsPanel& panel = f.panel;
	EditHistory history(f.document, f.selection, panel);
	QCOMPARE_EQ(panel.passengerMassEdit()->minimum(), 0.0);
	QCOMPARE_EQ(panel.passengerMassEdit()->maximum(), kMaxPassengerMassKg);
	QVERIFY(panel.brakesAdaptRadio(false)->isChecked());

	const quint64 revision = f.document.revision();
	panel.brakesAdaptRadio(true)->setChecked(true);
	QVERIFY(f.document.model().settings.passengerBrakesAdaptToLoad);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	// A stored mass above the range shows at the limit and stays stored until the user edits the field.
	QCOMPARE_EQ(panel.passengerMassEdit()->value(), kMaxPassengerMassKg);
	QCOMPARE_EQ(f.document.model().settings.passengerMassKg, kMaxPassengerMassKg + 1);
	panel.passengerMassEdit()->setValue(82.5);
	QCOMPARE_EQ(f.document.model().settings.passengerMassKg, 82.5);
	QCOMPARE(f.document.revision(), revision + 2);
	QCOMPARE(f.document.model().settings.passengerNoRouteWaitSeconds, kDefaultPassengerNoRouteWaitSeconds);

	QVERIFY(history.undo());
	QCOMPARE_EQ(f.document.model().settings.passengerMassKg, kMaxPassengerMassKg + 1);
	QVERIFY(panel.brakesAdaptRadio(true)->isChecked());
	QVERIFY(history.undo());
	QVERIFY(!f.document.model().settings.passengerBrakesAdaptToLoad);
	QVERIFY(panel.brakesAdaptRadio(false)->isChecked());

	// A case without the settings shows the defaults.
	PanelFixture<PassengerSettingsPanel> g(caseScene());
	QCOMPARE_EQ(g.panel.passengerMassEdit()->value(), kDefaultPassengerMassKg);
	QVERIFY(g.panel.passengerMassEdit()->isEnabled());
	QVERIFY(!g.document.isDirty());
}

void TestPassengerSettingsPanels::editsDemandArrivals() {
	PanelFixture<PassengerSettingsPanel> f(caseScene());
	QComboBox* arrivals = f.panel.demandArrivalsCombo();
	// A case without the setting shows Deterministic.
	QCOMPARE(arrivals->currentText(), "Deterministic");
	const quint64 revision = f.document.revision();
	arrivals->setCurrentIndex(arrivals->findText("Random"));
	QCOMPARE(f.document.model().settings.passengerDemandArrivals, std::string("random"));
	QCOMPARE(f.document.revision(), revision + 1);
	arrivals->setCurrentIndex(arrivals->findText("Deterministic"));
	QCOMPARE(f.document.model().settings.passengerDemandArrivals, std::string("even"));
	QCOMPARE(f.document.revision(), revision + 2);
	// Another field keeps the arrivals.
	f.panel.walkingSecondsEdit()->setValue(30);
	QCOMPARE(f.document.model().settings.passengerDemandArrivals, std::string("even"));
}

void TestPassengerSettingsPanels::editsYesNoChoices() {
	PanelFixture<PassengerSettingsPanel> f(caseScene());
	PassengerSettingsPanel& panel = f.panel;
	EditHistory history(f.document, f.selection, panel);
	// A case without the settings joins the queue on a full platform and records the journey details.
	QVERIFY(panel.fullPlatformQueueRadio(true)->isChecked());
	QVERIFY(!panel.fullPlatformQueueRadio(false)->isChecked());
	QVERIFY(panel.journeyDetailsRadio(true)->isChecked());
	QVERIFY(panel.fullPlatformQueueRadio(false)->isEnabled());

	const quint64 revision = f.document.revision();
	panel.fullPlatformQueueRadio(false)->setChecked(true);
	// No keeps passengers off a full platform.
	QVERIFY(f.document.model().settings.passengerPlatformCapacityLimit);
	QVERIFY(!panel.fullPlatformQueueRadio(true)->isChecked());
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	panel.journeyDetailsRadio(false)->setChecked(true);
	QCOMPARE(f.document.model().settings.passengerHistory, std::string("off"));
	QCOMPARE(f.document.revision(), revision + 2);
	// Each choice leaves the other.
	QVERIFY(f.document.model().settings.passengerPlatformCapacityLimit);

	QVERIFY(history.undo());
	QCOMPARE(f.document.model().settings.passengerHistory, std::string("on"));
	QVERIFY(panel.journeyDetailsRadio(true)->isChecked());
	QVERIFY(history.undo());
	QVERIFY(!f.document.model().settings.passengerPlatformCapacityLimit);
	QVERIFY(panel.fullPlatformQueueRadio(true)->isChecked());
	QVERIFY(history.redo());
	QVERIFY(panel.fullPlatformQueueRadio(false)->isChecked());
	panel.fullPlatformQueueRadio(true)->setChecked(true);
	QVERIFY(!f.document.model().settings.passengerPlatformCapacityLimit);
}

void TestPassengerSettingsPanels::namesDwellModelFields() {
	DwellModelPanel panel;
	const auto* group = panel.findChild<QGroupBox*>("dwellModelGroup");
	if (group == nullptr)
		QFAIL("the tab has no group Dwell time model");
	const auto* description = panel.findChild<QLabel*>("dwellModelDescription");
	if (description == nullptr)
		QFAIL("the group has no description");
	QCOMPARE(description->text(), "Parameters of Gibson's model for the interaction between boarding and alighting passengers and the "
								  "dwell of trains at stations.");
	const QStringList labels = rowLabels(group);
	QCOMPARE(labels.size(), 11);
	QCOMPARE(labels[0], QStringLiteral("Min dwell time to open and close doors (\u03B20)"));
	QCOMPARE(labels[2], QStringLiteral("Time per boarding passenger (\u03B22)"));
	QCOMPARE(labels[3], QStringLiteral("Extra time per boarding passenger, crowded platform (\u03B23)"));
	QCOMPARE(labels[9], "Max allowed onboard occupancy rate (for passenger comfort)");
	QCOMPARE(labels[10], "Threshold no. boarding passengers per car triggering a crowded car boarding");
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta) {
		const QString greek = QStringLiteral("\u03B2%1").arg(beta);
		QVERIFY2(labels[static_cast<int>(beta)].endsWith(QStringLiteral("(%1)").arg(greek)), qPrintable(labels[static_cast<int>(beta)]));
		QVERIFY(panel.coefficientEdit(beta)->toolTip().startsWith(greek + ':'));
		QVERIFY(!labels[static_cast<int>(beta)].startsWith("Extra per"));
	}
	QVERIFY(group->isAncestorOf(panel.restoreButton()));
}

// The fields of the tab Dwell Time Model show the defaults of a case without the keys, with the ranges of the schema. An edit of
// a coefficient stores all eight, an edit of a threshold only that threshold, each as one Undo step, and Undo leaves the key out
// again.
void TestPassengerSettingsPanels::editsDwellModel() {
	PanelFixture<DwellModelPanel> f(caseScene());
	DwellModelPanel& panel = f.panel;
	EditHistory history(f.document, f.selection, panel);
	for (QDoubleSpinBox* edit : dwellNumberFields(panel)) {
		QVERIFY(edit->isEnabled());
		QCOMPARE_EQ(edit->minimum(), 0.0);
	}
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta) {
		QCOMPARE_EQ(panel.coefficientEdit(beta)->value(), kDefaultPassengerDwellCoefficients[beta]);
		QCOMPARE_EQ(panel.coefficientEdit(beta)->maximum(), kMaxPassengerDwellCoefficient);
	}
	QCOMPARE_EQ(panel.platformCrowdingEdit()->value(), kDefaultPassengerPlatformCrowdingThreshold);
	QCOMPARE_EQ(panel.platformCrowdingEdit()->maximum(), 1.0);
	QCOMPARE_EQ(panel.onboardCrowdingEdit()->value(), kDefaultPassengerOnboardCrowdingThreshold);
	QCOMPARE_EQ(panel.onboardCrowdingEdit()->maximum(), 1.0);
	QCOMPARE(panel.carBoardingEdit()->value(), kDefaultPassengerCarBoardingThreshold);
	QCOMPARE(panel.carBoardingEdit()->minimum(), 0);
	// Showing the defaults sets no key.
	QVERIFY(!f.document.model().settings.passengerDwellCoefficients);
	QVERIFY(!f.document.isDirty());

	const quint64 revision = f.document.revision();
	panel.coefficientEdit(4)->setValue(0.025);
	std::vector<double> expected(kDefaultPassengerDwellCoefficients.begin(), kDefaultPassengerDwellCoefficients.end());
	expected[4] = 0.025;
	QVERIFY2(f.document.model().settings.passengerDwellCoefficients == expected, "an edit of beta4 stores all eight coefficients");
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	// A coefficient edit sets no threshold.
	QVERIFY(!f.document.model().settings.passengerPlatformCrowdingThreshold);
	QVERIFY(!f.document.model().settings.passengerCarBoardingThreshold);
	panel.onboardCrowdingEdit()->setValue(0.85);
	panel.carBoardingEdit()->setValue(20);
	QCOMPARE(f.document.revision(), revision + 3);
	QCOMPARE(f.document.model().settings.passengerOnboardCrowdingThreshold, std::optional<double>(0.85));
	QCOMPARE(f.document.model().settings.passengerCarBoardingThreshold, std::optional<int>(20));
	QVERIFY(!f.document.model().settings.passengerPlatformCrowdingThreshold);
	// The threshold edits keep the coefficients.
	QVERIFY(f.document.model().settings.passengerDwellCoefficients == expected);

	QVERIFY(history.undo());
	QVERIFY(history.undo());
	// Undo of the threshold edits leaves both keys out again, and the fields show the defaults.
	QVERIFY(!f.document.model().settings.passengerOnboardCrowdingThreshold);
	QVERIFY(!f.document.model().settings.passengerCarBoardingThreshold);
	QCOMPARE_EQ(panel.onboardCrowdingEdit()->value(), kDefaultPassengerOnboardCrowdingThreshold);
	QCOMPARE(panel.carBoardingEdit()->value(), kDefaultPassengerCarBoardingThreshold);
	QVERIFY(history.undo());
	QVERIFY(!f.document.model().settings.passengerDwellCoefficients);
	QCOMPARE_EQ(panel.coefficientEdit(4)->value(), kDefaultPassengerDwellCoefficients[4]);
	QVERIFY(history.redo());
	QVERIFY(f.document.model().settings.passengerDwellCoefficients == expected);
	QCOMPARE_EQ(panel.coefficientEdit(4)->value(), 0.025);

	// An edit back to the default value keeps the key, with the default in it.
	panel.coefficientEdit(4)->setValue(kDefaultPassengerDwellCoefficients[4]);
	QVERIFY(f.document.model().settings.passengerDwellCoefficients
		== std::vector<double>(kDefaultPassengerDwellCoefficients.begin(), kDefaultPassengerDwellCoefficients.end()));
}

// Restore defaults gives every field of the dwell model its default and leaves the four keys out, as one Undo step that Undo
// takes back whole. With no key set it adds no step.
void TestPassengerSettingsPanels::restoresDwellModelDefaults() {
	SceneModel scene = caseScene();
	const std::vector<double> calibrated{6.0, 0.5, 2.0, 0.6, 5.0, 3.0, 0.1, 0.7};
	scene.settings.passengerDwellCoefficients = calibrated;
	scene.settings.passengerPlatformCrowdingThreshold = 0.5;
	scene.settings.passengerOnboardCrowdingThreshold = 0.6;
	scene.settings.passengerCarBoardingThreshold = 12;
	PanelFixture<DwellModelPanel> f(scene);
	DwellModelPanel& panel = f.panel;
	EditHistory history(f.document, f.selection, panel);
	QStringList events;
	QObject::connect(&f.document, &SceneDocument::changed, &panel, [&events] { events << "documentChanged"; });
	QObject::connect(&panel, &DwellModelPanel::changed, &panel, [&events] { events << "panelChanged"; });
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta)
		QCOMPARE_EQ(panel.coefficientEdit(beta)->value(), calibrated[beta]);
	QCOMPARE_EQ(panel.platformCrowdingEdit()->value(), 0.5);
	QCOMPARE(panel.carBoardingEdit()->value(), 12);

	const quint64 revision = f.document.revision();
	panel.restoreButton()->click();
	const SceneSimulationSettings& settings = f.document.model().settings;
	QVERIFY(!settings.passengerDwellCoefficients);
	QVERIFY(!settings.passengerPlatformCrowdingThreshold);
	QVERIFY(!settings.passengerOnboardCrowdingThreshold);
	QVERIFY(!settings.passengerCarBoardingThreshold);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Restore dwell model defaults");
	QCOMPARE(events, QStringList({"documentChanged", "panelChanged"}));
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta)
		QCOMPARE_EQ(panel.coefficientEdit(beta)->value(), kDefaultPassengerDwellCoefficients[beta]);
	QCOMPARE_EQ(panel.platformCrowdingEdit()->value(), kDefaultPassengerPlatformCrowdingThreshold);
	QCOMPARE_EQ(panel.onboardCrowdingEdit()->value(), kDefaultPassengerOnboardCrowdingThreshold);
	QCOMPARE(panel.carBoardingEdit()->value(), kDefaultPassengerCarBoardingThreshold);
	// The restored fields store nothing when they are committed.
	panel.commitPendingEditors();
	QCOMPARE(f.document.revision(), revision + 1);
	// A second click has nothing to restore.
	panel.restoreButton()->click();
	QCOMPARE(f.document.revision(), revision + 1);

	QVERIFY(history.undo());
	QVERIFY(f.document.model().settings.passengerDwellCoefficients == calibrated);
	QCOMPARE(f.document.model().settings.passengerPlatformCrowdingThreshold, std::optional<double>(0.5));
	QCOMPARE(f.document.model().settings.passengerOnboardCrowdingThreshold, std::optional<double>(0.6));
	QCOMPARE(f.document.model().settings.passengerCarBoardingThreshold, std::optional<int>(12));
	QCOMPARE_EQ(panel.coefficientEdit(0)->value(), 6.0);
	QVERIFY(history.redo());
	QVERIFY(!f.document.model().settings.passengerDwellCoefficients);
	QCOMPARE_EQ(panel.coefficientEdit(0)->value(), kDefaultPassengerDwellCoefficients[0]);
}

// A case saved without the dwell model keys, and one that gives each key its default, are saved byte for byte as they were
// after the panel has shown them and its fields have been visited and committed.
void TestPassengerSettingsPanels::savesUneditedDwellModelUnchanged() {
	const SceneLoadResult paimpol = loadPaimpol();
	QVERIFY2(!hasErrors(paimpol.diagnostics), "Paimpol loads cleanly");
	SceneModel explicitDefaults = paimpol.scene;
	explicitDefaults.settings.passengerDwellCoefficients =
		std::vector<double>(kDefaultPassengerDwellCoefficients.begin(), kDefaultPassengerDwellCoefficients.end());
	explicitDefaults.settings.passengerPlatformCrowdingThreshold = kDefaultPassengerPlatformCrowdingThreshold;
	explicitDefaults.settings.passengerOnboardCrowdingThreshold = kDefaultPassengerOnboardCrowdingThreshold;
	explicitDefaults.settings.passengerCarBoardingThreshold = kDefaultPassengerCarBoardingThreshold;
	for (const SceneModel& scene : {paimpol.scene, explicitDefaults}) {
		QTemporaryDir directory;
		QVERIFY(directory.isValid());
		const std::string opened = directory.filePath("opened").toStdString();
		QVERIFY(saveScene(scene, opened).success());
		const SceneLoadResult loaded = loadScene(opened);
		QVERIFY(!hasErrors(loaded.diagnostics));
		PanelFixture<DwellModelPanel> f(loaded.scene);
		f.panel.show();
		f.panel.activateWindow();
		for (QDoubleSpinBox* field : dwellNumberFields(f.panel)) {
			QVERIFY(giveFocus(field));
			f.panel.commitPendingEditors();
		}
		QVERIFY(giveFocus(f.panel.carBoardingEdit()));
		f.panel.commitPendingEditors();
		f.panel.commit();
		QVERIFY(!f.document.isDirty());
		const SceneSaveResult saved = saveScene(f.document.model(), directory.filePath("saved").toStdString());
		QVERIFY(saved.success());
		QVERIFY2(saved.inputSnapshot == loaded.inputSnapshot, "the scene files are saved as they were opened");
	}
}

// A run that starts after an edit of a coefficient, before any save, uses the edited value: the run of the window prepares the
// model of the document with the controller of the process, as here.
void TestPassengerSettingsPanels::runUsesEditedDwellModel() {
	const SceneLoadResult paimpol = loadPaimpol();
	QVERIFY2(!hasErrors(paimpol.diagnostics), "Paimpol loads cleanly");
	PanelFixture<DwellModelPanel> f(paimpol.scene);
	f.panel.coefficientEdit(0)->setValue(9.5);
	f.panel.platformCrowdingEdit()->setValue(0.4);

	QTemporaryDir output;
	QVERIFY(output.isValid());
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.OutputMainFolder = output.path().toStdString();
	initial_variables.InputMainFolder.clear();
	std::ostringstream sink;
	std::streambuf* saved = std::cout.rdbuf(sink.rdbuf());
	const std::vector<SceneDiagnostic> diagnostics = simulation.prepareScene(f.document.model());
	std::cout.rdbuf(saved);
	QVERIFY2(!hasErrors(diagnostics), "Paimpol prepares cleanly");
	const InitialParameters& settings = simulation.run().settings;
	QCOMPARE_EQ(settings.passengerDwellCoefficients[0], 9.5);
	QCOMPARE_EQ(settings.passengerDwellCoefficients[1], kDefaultPassengerDwellCoefficients[1]);
	QCOMPARE_EQ(settings.passengerPlatformCrowdingThreshold, 0.4);
	QCOMPARE(settings.passengerCarBoardingThreshold, kDefaultPassengerCarBoardingThreshold);
}

void TestPassengerSettingsPanels::namesRouteChoiceFields() {
	RouteChoicePanel panel;
	const auto* group = panel.findChild<QGroupBox*>("routeChoiceGroup");
	if (group == nullptr)
		QFAIL("the tab has no group Route choice model");
	QCOMPARE(rowLabels(group), QStringList({"Max number of transfers", "In-vehicle time weight", "Waiting time weight", "Walking time weight", "Transfer penalty (s per transfer)", "On-board crowding weight"}));
	QVERIFY(panel.transferPenaltyEdit()->toolTip().contains("seconds of travel time"));
	QVERIFY(panel.crowdingWeightEdit()->toolTip().contains("max allowed onboard occupancy rate of the dwell time model"));
	QVERIFY(panel.crowdingWeightEdit()->toolTip().contains("Platform crowding does not enter route choice"));
	for (const QDoubleSpinBox* weight : {panel.inVehicleWeightEdit(), panel.waitingWeightEdit(), panel.walkingWeightEdit()})
		QVERIFY(weight->toolTip().startsWith("A factor without unit"));
}

// The transfer limit of live passenger journeys is shown, edited as one Undo step, kept when another field is edited, and
// shown at the nearest limit while a stored value lies outside 0 to 10.
void TestPassengerSettingsPanels::editsPassengerTransfers() {
	PanelFixture<RouteChoicePanel> f(caseScene());
	// A case without the setting shows the default of 2.
	QCOMPARE(f.panel.maxTransfersEdit()->value(), kDefaultPassengerMaxTransfers);
	QVERIFY(f.panel.maxTransfersEdit()->isEnabled());
	const quint64 revision = f.document.revision();
	f.panel.maxTransfersEdit()->setValue(4);
	// An edit is stored as one change.
	QCOMPARE(f.document.model().settings.passengerMaxTransfers, 4);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	f.panel.waitingWeightEdit()->setValue(2.0);
	// A weight edit keeps the transfer limit.
	QCOMPARE(f.document.model().settings.passengerMaxTransfers, 4);

	SceneModel outside = caseScene();
	outside.settings.passengerMaxTransfers = 12;
	PanelFixture<RouteChoicePanel> g(outside);
	// A stored value above the range is shown at 10 and stays stored until the user edits the field.
	QCOMPARE(g.panel.maxTransfersEdit()->value(), kMaxPassengerMaxTransfers);
	g.panel.commitPendingEditors();
	g.panel.waitingWeightEdit()->setValue(2.0);
	QCOMPARE(g.document.model().settings.passengerMaxTransfers, 12);
}

// The five numbers of the tab show their defaults and their ranges, each edit is one Undo step, and an edit of another field
// keeps them.
void TestPassengerSettingsPanels::editsRouteChoiceWeights() {
	PanelFixture<RouteChoicePanel> f(caseScene());
	RouteChoicePanel& panel = f.panel;
	EditHistory history(f.document, f.selection, panel);
	QCOMPARE_EQ(panel.inVehicleWeightEdit()->value(), kDefaultPassengerInVehicleWeight);
	QCOMPARE_EQ(panel.waitingWeightEdit()->value(), kDefaultPassengerWaitingWeight);
	QCOMPARE_EQ(panel.walkingWeightEdit()->value(), kDefaultPassengerWalkingWeight);
	QCOMPARE_EQ(panel.transferPenaltyEdit()->value(), kDefaultPassengerTransferPenaltySeconds);
	QCOMPARE_EQ(panel.crowdingWeightEdit()->value(), kDefaultPassengerCrowdingWeight);
	QCOMPARE_EQ(panel.waitingWeightEdit()->minimum(), 0.0);
	QCOMPARE_EQ(panel.waitingWeightEdit()->maximum(), kMaxPassengerTimeWeight);
	QCOMPARE_EQ(panel.transferPenaltyEdit()->maximum(), kMaxPassengerTransferPenaltySeconds);
	QCOMPARE_EQ(panel.crowdingWeightEdit()->minimum(), kMinPassengerCrowdingWeight);
	QCOMPARE_EQ(panel.crowdingWeightEdit()->maximum(), kMaxPassengerCrowdingWeight);

	const quint64 revision = f.document.revision();
	panel.transferPenaltyEdit()->setValue(300.0);
	QCOMPARE_EQ(f.document.model().settings.passengerTransferPenaltySeconds, 300.0);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	panel.waitingWeightEdit()->setValue(1.5);
	panel.crowdingWeightEdit()->setValue(2.0);
	QCOMPARE(f.document.revision(), revision + 3);
	panel.maxTransfersEdit()->setValue(3);
	QCOMPARE_EQ(f.document.model().settings.passengerWaitingWeight, 1.5);
	QCOMPARE_EQ(f.document.model().settings.passengerCrowdingWeight, 2.0);
	QCOMPARE_EQ(f.document.model().settings.passengerTransferPenaltySeconds, 300.0);

	QVERIFY(history.undo());
	QVERIFY(history.undo());
	QCOMPARE_EQ(f.document.model().settings.passengerCrowdingWeight, kDefaultPassengerCrowdingWeight);
	QCOMPARE_EQ(panel.crowdingWeightEdit()->value(), kDefaultPassengerCrowdingWeight);
	QCOMPARE_EQ(f.document.model().settings.passengerWaitingWeight, 1.5);
}

QTEST_MAIN(TestPassengerSettingsPanels)
#include "test_editor_passengersettings.moc"
