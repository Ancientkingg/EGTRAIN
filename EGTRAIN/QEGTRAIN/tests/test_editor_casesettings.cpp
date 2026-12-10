#include "app/DispatchController.h"
#include "editors/CaseSettingsPanel.h"
#include "scene/SceneReferences.h"
#include "scene/SceneValidator.h"
#include "scene/SceneWriter.h"
#include "simulation/InitialParameters.h"
#include "simulation/RollingStock.h"
#include "simulation/SimulationRun.h"
#include "support/EditHistory.h"
#include "widgets/FocusWheel.h"

#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QScopeGuard>
#include <QSpinBox>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

static SceneModel caseScene(const char* name, const char* baseTime) {
	SceneModel scene;
	scene.name = name;
	scene.description = std::string("About ") + name;
	scene.baseTime = baseTime;
	scene.settings.hasDuration = true;
	scene.settings.durationSeconds = 3600.0;
	return scene;
}

// The order in which a panel and its document report an edit.
struct Events {
	std::vector<std::string> log;
	QString baseTime;

	Events(CaseSettingsPanel& panel, SceneDocument& document) {
		QObject::connect(&panel, &CaseSettingsPanel::baseTimeChanged, &panel, [this](const QString& text) {
			log.push_back("baseTimeChanged");
			baseTime = text;
		});
		QObject::connect(&document, &SceneDocument::changed, &panel, [this] { log.push_back("documentChanged"); });
		QObject::connect(&panel, &CaseSettingsPanel::changed, &panel, [this] { log.push_back("panelChanged"); });
	}
};

using Log = std::vector<std::string>;

// What the user does to a text field: type, then leave the field.
static void typeAndLeave(QLineEdit* edit, const QString& text) {
	edit->setText(text);
	emit edit->editingFinished();
}

// The text field of a number field.
static QLineEdit* spinText(QDoubleSpinBox* edit) {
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

static bool hasCode(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code) {
	return std::any_of(diagnostics.begin(), diagnostics.end(), [&code](const SceneDiagnostic& diagnostic) { return diagnostic.code == code; });
}

// The value of a field as an accessibility client such as VoiceOver reads and sets it, or null.
static QAccessibleValueInterface* accessibleValue(QWidget* field) {
	QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(field);
	return accessible ? accessible->valueInterface() : nullptr;
}

// A panel on a document that shows `scene`, and the events of both.
struct CaseFixture {
	SceneDocument document;
	CaseSettingsPanel panel;
	Events events{panel, document};

	explicit CaseFixture(const SceneModel& scene) {
		panel.setDocument(&document);
		document.replace(scene, false);
	}

	// The panel is hidden while the fixture is whole. A panel destroyed while shown loses the focus in its QWidget
	// destructor, and a field that had the focus then calls a slot of the panel whose own part is already gone.
	~CaseFixture() { panel.hide(); }
};

class TestCaseSettingsPanel : public QObject {
	Q_OBJECT

private slots:
	void keepsUntouchedNumbers();
	void namesFields();
	void showsNothingWithoutScene();
	void showsNewScene();
	void leavingUnchangedFieldEditsNothing();
	void editsFieldsAndDropsUnfinishedText();
	void editableDuringRun();
	void detachedPanelIgnoresDocument();
	void forgetsDeletedDocument();
	void longDescriptionShowsStartAfterFocus();
	void accessibilityStepsBySingleStep();
	void namesCommandLineOverrides();
	void editsVirtualCouplingNumbers();
	/// Edits the kind of safety margin, its time gap and its delay with Undo and Redo.
	void editsSafetyMargin();
	void editsVirtualCouplingServices();
	void keepsRenamedCouplingService_data();
	void keepsRenamedCouplingService();
	void editsConnectionHolding();
	/// Runs unsaved checkbox edits and Undo through the first coupling, checking both participants.
	void runUsesEditedCouplingServices();
};

// Save, Undo and validation commit the field that is being edited. A stored number that a field shows at a limit of its
// range reaches the saved file and the validation as it is while the user does not edit it, even when the field has the
// focus or another field is edited, and a number that the user types is stored as typed.
void TestCaseSettingsPanel::keepsUntouchedNumbers() {
	SceneModel scene = caseScene("Case F", "08:00:00");
	scene.settings.durationSeconds = -60.0;
	CaseFixture f(scene);
	SceneDocument& document = f.document;
	CaseSettingsPanel& panel = f.panel;
	// A negative duration is shown at 0.
	QCOMPARE_EQ(panel.durationSecondsEdit()->value(), 0.0);

	const nlohmann::json saved = encodeSceneMetadata(document.model());
	const quint64 revision = document.revision();
	panel.commitPendingEditors();
	panel.show();
	panel.activateWindow();
	QVERIFY(giveFocus(panel.durationSecondsEdit()));
	panel.commitPendingEditors();
	QVERIFY(giveFocus(panel.nameEdit()));
	panel.commit();
	const SceneSimulationSettings& kept = document.model().settings;
	// A duration of -60 s is saved as stored.
	QCOMPARE_EQ(kept.durationSeconds, -60.0);
	QVERIFY(encodeSceneMetadata(document.model()) == saved);
	// Visiting the number fields and committing them adds no Undo step.
	QVERIFY(f.events.log.empty());
	QCOMPARE(document.revision(), revision);
	QVERIFY(!document.isDirty());
	const std::vector<SceneDiagnostic> diagnostics = validateScene(document.model());
	// The validation still reports the stored values.
	QVERIFY(hasCode(diagnostics, "scene.duration.invalid"));

	typeAndLeave(panel.nameEdit(), "Renamed");
	// A name edit leaves the duration as it is stored.
	QCOMPARE_EQ(kept.durationSeconds, -60.0);
	QCOMPARE(document.model().name, "Renamed");
	QCOMPARE(document.revision(), revision + 1);
	QVERIFY(giveFocus(panel.durationSecondsEdit()));
	spinText(panel.durationSecondsEdit())->setText("1800");
	panel.commitPendingEditors();
	// A duration that is being typed is stored.
	QCOMPARE_EQ(kept.durationSeconds, 1800.0);
	QCOMPARE(document.revision(), revision + 2);
}

// A case with the services F1, F2 and F3.
static SceneModel couplingScene() {
	SceneModel scene = caseScene("Case V", "08:00:00");
	for (const char* id : {"F1", "F2", "F3"}) {
		SceneService service;
		service.id = id;
		scene.services.push_back(service);
	}
	return scene;
}

// The ids of the checked services of the list.
static QStringList checkedServices(const QListWidget* list) {
	QStringList ids;
	for (int row = 0; row < list->count(); ++row) {
		if (list->item(row)->checkState() == Qt::Checked)
			ids << list->item(row)->text();
	}
	return ids;
}

// The three numbers of the group "Virtual coupling" show their defaults and their ranges, and each edit is one Undo step.
void TestCaseSettingsPanel::editsVirtualCouplingNumbers() {
	CaseFixture f(couplingScene());
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	const QGroupBox* group = f.panel.findChild<QGroupBox*>("caseVirtualCouplingGroup");
	if (group == nullptr)
		QFAIL("the panel has no group Virtual coupling");
	QCOMPARE(group->title(), "Virtual coupling");
	QVERIFY(group->isAncestorOf(f.panel.couplingDistanceEdit()));
	QVERIFY(group->isAncestorOf(f.panel.authorityMarginEdit()));
	QCOMPARE_EQ(f.panel.couplingDistanceEdit()->value(), kDefaultVirtualCouplingDistanceM);
	QCOMPARE_EQ(f.panel.couplingSpeedToleranceEdit()->value(), kDefaultVirtualCouplingSpeedToleranceMs);
	QCOMPARE_EQ(f.panel.authorityMarginEdit()->value(), kDefaultEndOfAuthorityMarginM);
	QCOMPARE_EQ(f.panel.couplingDistanceEdit()->minimum(), kMinVirtualCouplingDistanceM);
	QCOMPARE_EQ(f.panel.couplingSpeedToleranceEdit()->maximum(), kMaxVirtualCouplingSpeedToleranceMs);
	QCOMPARE_EQ(f.panel.authorityMarginEdit()->maximum(), kMaxEndOfAuthorityMarginM);

	const quint64 revision = f.document.revision();
	f.panel.couplingDistanceEdit()->setValue(60.0);
	QCOMPARE_EQ(f.document.model().settings.virtualCouplingDistanceM, 60.0);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	f.panel.couplingSpeedToleranceEdit()->setValue(0.5);
	f.panel.authorityMarginEdit()->setValue(40.0);
	QCOMPARE(f.document.revision(), revision + 3);
	// Another field keeps the numbers.
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE_EQ(f.document.model().settings.endOfAuthorityMarginM, 40.0);

	QVERIFY(history.undo());
	QVERIFY(history.undo());
	// Undo takes back one number at a time and shows the restored value.
	QCOMPARE_EQ(f.document.model().settings.endOfAuthorityMarginM, kDefaultEndOfAuthorityMarginM);
	QCOMPARE_EQ(f.panel.authorityMarginEdit()->value(), kDefaultEndOfAuthorityMarginM);
	QCOMPARE_EQ(f.document.model().settings.virtualCouplingSpeedToleranceMs, 0.5);
	QVERIFY(history.undo());
	QVERIFY(history.undo());
	QCOMPARE_EQ(f.document.model().settings.virtualCouplingDistanceM, kDefaultVirtualCouplingDistanceM);
	QCOMPARE_EQ(f.panel.couplingDistanceEdit()->value(), kDefaultVirtualCouplingDistanceM);
}

// The kind of safety margin is in the group "Virtual coupling" and starts at Fixed. The time gap is enabled only for the kind Time
// gap and the delay only for Relative braking. Each edit is one Undo step, and Undo and Redo show the restored values.
void TestCaseSettingsPanel::editsSafetyMargin() {
	CaseFixture f(couplingScene());
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	const QGroupBox* group = f.panel.findChild<QGroupBox*>("caseVirtualCouplingGroup");
	if (group == nullptr)
		QFAIL("the panel has no group Virtual coupling");
	QComboBox* const kind = f.panel.safetyMarginKindCombo();
	QVERIFY(group->isAncestorOf(kind));
	QVERIFY(group->isAncestorOf(f.panel.safetyMarginTimeGapEdit()));
	QVERIFY(group->isAncestorOf(f.panel.safetyMarginDelayEdit()));
	QCOMPARE(kind->currentText(), "Fixed");
	QCOMPARE(kind->count(), 3);
	QCOMPARE_EQ(f.panel.safetyMarginTimeGapEdit()->value(), kDefaultSafetyMarginTimeGapSeconds);
	QCOMPARE_EQ(f.panel.safetyMarginDelayEdit()->value(), kDefaultSafetyMarginDelaySeconds);
	for (const QDoubleSpinBox* edit : {f.panel.safetyMarginTimeGapEdit(), f.panel.safetyMarginDelayEdit()}) {
		QCOMPARE_EQ(edit->minimum(), 0.0);
		QCOMPARE_EQ(edit->maximum(), kMaxSafetyMarginSeconds);
	}
	QVERIFY(!f.panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!f.panel.safetyMarginDelayEdit()->isEnabled());

	const quint64 revision = f.document.revision();
	kind->setCurrentIndex(kind->findData(QStringLiteral("time_gap")));
	QCOMPARE(f.document.model().settings.safetyMarginKind, std::string("time_gap"));
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	QVERIFY(f.panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!f.panel.safetyMarginDelayEdit()->isEnabled());
	f.panel.safetyMarginTimeGapEdit()->setValue(2.5);
	QCOMPARE_EQ(f.document.model().settings.safetyMarginTimeGapSeconds, 2.5);
	kind->setCurrentIndex(kind->findData(QStringLiteral("relative_braking")));
	QVERIFY(!f.panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(f.panel.safetyMarginDelayEdit()->isEnabled());
	f.panel.safetyMarginDelayEdit()->setValue(1.5);
	QCOMPARE(f.document.revision(), revision + 4);
	// Another field keeps the safety margin.
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE(f.document.model().settings.safetyMarginKind, std::string("relative_braking"));
	QCOMPARE_EQ(f.document.model().settings.safetyMarginDelaySeconds, 1.5);

	QVERIFY(history.undo());
	QVERIFY(history.undo());
	QCOMPARE_EQ(f.document.model().settings.safetyMarginDelaySeconds, kDefaultSafetyMarginDelaySeconds);
	QCOMPARE_EQ(f.panel.safetyMarginDelayEdit()->value(), kDefaultSafetyMarginDelaySeconds);
	QVERIFY(history.undo());
	QCOMPARE(f.document.model().settings.safetyMarginKind, std::string("time_gap"));
	QCOMPARE(kind->currentText(), "Time gap");
	QVERIFY(f.panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!f.panel.safetyMarginDelayEdit()->isEnabled());
	QVERIFY(history.redo());
	QCOMPARE(kind->currentText(), "Relative braking");
	QVERIFY(f.panel.safetyMarginDelayEdit()->isEnabled());
	QCOMPARE_EQ(f.document.model().settings.safetyMarginTimeGapSeconds, 2.5);

	// A delay that is being typed is stored by commitPendingEditors, as one Undo step.
	const quint64 typed = f.document.revision();
	f.panel.show();
	f.panel.activateWindow();
	QVERIFY(giveFocus(f.panel.safetyMarginDelayEdit()));
	spinText(f.panel.safetyMarginDelayEdit())->setText("2.5");
	f.panel.commitPendingEditors();
	QCOMPARE_EQ(f.document.model().settings.safetyMarginDelaySeconds, 2.5);
	QCOMPARE(f.document.revision(), typed + 1);
	f.panel.commitPendingEditors();
	QCOMPARE(f.document.revision(), typed + 1);

	// Back at Fixed, both numbers are disabled and keep their values.
	kind->setCurrentIndex(kind->findData(QStringLiteral("fixed")));
	QCOMPARE(f.document.model().settings.safetyMarginKind, std::string("fixed"));
	QVERIFY(!f.panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!f.panel.safetyMarginDelayEdit()->isEnabled());
	QCOMPARE_EQ(f.document.model().settings.safetyMarginTimeGapSeconds, 2.5);
	QCOMPARE_EQ(f.document.model().settings.safetyMarginDelaySeconds, 2.5);
}

// The list shows the services of the case, a check is one Undo step, and with none checked every train may couple.
void TestCaseSettingsPanel::editsVirtualCouplingServices() {
	SceneModel scene = couplingScene();
	// A listed id that names no service of the case is shown checked after the services, so that it can be unchecked.
	scene.settings.virtualCouplingServices = {"F9"};
	CaseFixture f(scene);
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	QListWidget* list = f.panel.couplingServiceList();
	QCOMPARE(list->count(), 4);
	QCOMPARE(list->item(3)->text(), "F9");
	QCOMPARE(checkedServices(list), QStringList({"F9"}));
	const QString only = f.panel.couplingServicesNote()->text();

	const quint64 revision = f.document.revision();
	list->item(3)->setCheckState(Qt::Unchecked);
	QVERIFY(f.document.model().settings.virtualCouplingServices.empty());
	QCOMPARE(f.document.revision(), revision + 1);
	QVERIFY2(f.panel.couplingServicesNote()->text() != only, "the note says that every train may couple");
	list->item(1)->setCheckState(Qt::Checked);
	list->item(0)->setCheckState(Qt::Checked);
	QCOMPARE(f.document.revision(), revision + 3);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	QVERIFY(f.document.model().settings.virtualCouplingServices == std::vector<std::string>({"F1", "F2"}));
	QCOMPARE(f.panel.couplingServicesNote()->text(), only);

	// Leaving another field unchanged, or listing the same services in another order, edits nothing.
	QVERIFY(f.document.edit(SceneDocument::CaseSettings, "Reorder", [](SceneModel& edited) { edited.settings.virtualCouplingServices = {"F2", "F1"}; }));
	const quint64 reordered = f.document.revision();
	f.panel.commitPendingEditors();
	QCOMPARE(f.document.revision(), reordered);

	QVERIFY(history.undo());
	QVERIFY(history.undo());
	// Undo takes back the last check and shows the list as it was.
	QVERIFY(f.document.model().settings.virtualCouplingServices == std::vector<std::string>({"F2"}));
	QCOMPARE(checkedServices(list), QStringList({"F2"}));
	QCOMPARE(list->count(), 3);

	// A service that another panel adds joins the list.
	QVERIFY(f.document.edit(SceneDocument::Services, "Add service", [](SceneModel& edited) {
		SceneService added;
		added.id = "F4";
		edited.services.push_back(added);
	}));
	QCOMPARE(list->count(), 4);
	QCOMPARE(list->item(3)->text(), "F4");
	QCOMPARE(list->item(3)->checkState(), Qt::Unchecked);
}

void TestCaseSettingsPanel::keepsRenamedCouplingService_data() {
	QTest::addColumn<bool>("windowFirst");
	QTest::newRow("panel refreshes first") << false;
	QTest::newRow("window takes the pending text first") << true;
}

// Renaming a listed service in the Services panel keeps the new id in the list: the panel makes no edit of its own, also
// when the window takes the pending text of every panel before the panel shows the renamed service.
void TestCaseSettingsPanel::keepsRenamedCouplingService() {
	QFETCH(bool, windowFirst);
	SceneModel scene = couplingScene();
	scene.settings.virtualCouplingServices = {"F1"};
	SceneDocument document;
	CaseSettingsPanel* window = nullptr;
	// The window answers changed() by taking the pending text of every panel (MainWindow::commitPendingEditorValues).
	const auto takeText = [&window](SceneDocument::ChangeKinds) {
		if (window != nullptr)
			window->commitPendingEditors();
	};
	if (windowFirst)
		connect(&document, &SceneDocument::changed, this, takeText);
	CaseSettingsPanel panel;
	panel.setDocument(&document);
	document.replace(scene, false);
	window = &panel;
	QCOMPARE(checkedServices(panel.couplingServiceList()), QStringList({"F1"}));
	const quint64 revision = document.revision();
	// The edit of ServicePanel::commitIdEdit.
	QVERIFY(document.edit(SceneDocument::Services | SceneDocument::Scenarios | SceneDocument::Passengers, "Rename service",
		[](SceneModel& edited) {
			sceneRewriteServiceReferences(edited, "F1", "F1x");
			edited.services[0].id = "F1x";
		}));
	if (!windowFirst)
		panel.commitPendingEditors();
	QCOMPARE(document.revision(), revision + 1);
	QCOMPARE(document.lastChangeLabel(), "Rename service");
	QVERIFY(document.model().settings.virtualCouplingServices == std::vector<std::string>({"F1x"}));
	QCOMPARE(checkedServices(panel.couplingServiceList()), QStringList({"F1x"}));
	QCOMPARE(panel.couplingServiceList()->count(), 3);
	QVERIFY(!hasCode(validateScene(document.model()), "scene.virtual_coupling.service.unknown"));
	window = nullptr;
}

// The connection holding check box and its two numbers edit one Undo step each and keep their defaults until edited.
void TestCaseSettingsPanel::editsConnectionHolding() {
	SceneModel scene = caseScene("Case H", "08:00:00");
	CaseFixture f(scene);
	QVERIFY(!f.panel.connectionHoldingCheck()->isChecked());
	QCOMPARE(f.panel.connectionHoldMaxEdit()->value(), kDefaultConnectionHoldMaxSeconds);
	QCOMPARE(f.panel.connectionHoldMinPassengersEdit()->value(), kDefaultConnectionHoldMinPassengers);
	const quint64 revision = f.document.revision();
	f.panel.connectionHoldingCheck()->setChecked(true);
	QVERIFY(f.document.model().settings.connectionHolding);
	QCOMPARE(f.document.revision(), revision + 1);
	f.panel.connectionHoldMaxEdit()->setValue(240);
	QCOMPARE(f.document.model().settings.connectionHoldMaxSeconds, 240);
	f.panel.connectionHoldMinPassengersEdit()->setValue(12);
	QCOMPARE(f.document.model().settings.connectionHoldMinPassengers, 12);
	QCOMPARE(f.document.revision(), revision + 3);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QVERIFY(f.document.model().settings.connectionHolding);
	QCOMPARE(f.document.model().settings.connectionHoldMaxSeconds, 240);
}

void TestCaseSettingsPanel::runUsesEditedCouplingServices() {
	SceneLoadResult loaded = loadScene(std::string(EGTRAIN_SCENES_DIR) + "/Assignment_Gvc_Gdg_Ut");
	QVERIFY(!hasErrors(loaded.diagnostics));
	for (SceneSignallingArea& area : loaded.scene.signallingAreas)
		area.level = 4;
	loaded.scene.settings.hasDuration = true;
	loaded.scene.settings.durationSeconds = 3600.0;
	loaded.scene.settings.virtualCouplingServices.clear();
	CaseFixture f(loaded.scene);
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	QListWidget* const list = f.panel.couplingServiceList();
	const auto leaderItems = list->findItems("IC1723", Qt::MatchExactly);
	const auto followerItems = list->findItems("S19825", Qt::MatchExactly);
	QCOMPARE(leaderItems.size(), 1);
	QCOMPARE(followerItems.size(), 1);

	QTemporaryDir output;
	QVERIFY(output.isValid());
	initial_variables.GUI = 0;
	initial_variables.PAX_GUI = false;
	initial_variables.OutputMainFolder = output.path().toStdString();
	initial_variables.InputMainFolder.clear();
	initial_variables.signallingLevelOverride = SignallingLevelOverride::None;
	std::ostringstream sink;
	std::streambuf* const saved = std::cout.rdbuf(sink.rdbuf());
	const auto cleanup = qScopeGuard([&] {
		std::cout.rdbuf(saved);
		simulation.setSnapshotsEnabled(false);
		initial_variables.signallingLevelOverride = SignallingLevelOverride::None;
	});
	const auto run = [&](bool mayCouple, bool overrideLevel3 = false) {
		f.panel.commitPendingEditors();
		const QStringList services = mayCouple ? QStringList{"IC1723", "S19825"} : QStringList{"IC1723"};
		QCOMPARE(checkedServices(list), services);
		QVERIFY(f.document.isDirty());
		SceneModel scene = f.document.model();
		if (overrideLevel3) {
			for (SceneSignallingArea& area : scene.signallingAreas)
				area.level = 3;
		}
		initial_variables.signallingLevelOverride = overrideLevel3 ? SignallingLevelOverride::Level3To4 : SignallingLevelOverride::None;
		const std::vector<SceneDiagnostic> diagnostics = simulation.prepareScene(scene);
		QVERIFY(!hasErrors(diagnostics));
		QVERIFY(simulation.run().settings.virtualCouplingServices == scene.settings.virtualCouplingServices);
		QString invalidCoupling;
		int steps = 0;
		simulation.setSnapshotsEnabled(true);
		const auto connection = QObject::connect(&simulation, &DispatchController::snapshotAvailable, &f.panel, [&] {
			const auto snapshot = simulation.takeSimulationSnapshot();
			if (!snapshot)
				return;
			if (snapshot->timestep != steps)
				invalidCoupling = "a simulation step was not checked";
			++steps;
			for (const Train& train : simulation.run().trains) {
				if (!train.IsTrainCoupling && !train.IsTrainInFollowingMode && !train.IsInUnintentionalDecoupling)
					continue;
				const std::string& leaderId = train.IsTrainInFollowingMode ? train.LeadingTrainInFollowingMode : train.Predicted_MA_To_CoupleAt.TrainInfo.trainDescription;
				const Train* const leader = simulation.run().trainNamed(leaderId);
				if (!mayCouple || !leader || train.serviceId != "S19825" || leader->serviceId != "IC1723")
					invalidCoupling = QString::fromStdString(train.trainDescription + " follows " + leaderId);
			}
		});
		simulation.runSimulation();
		QObject::disconnect(connection);
		QCOMPARE(steps, 3600);
		QVERIFY2(invalidCoupling.isEmpty(), qPrintable(invalidCoupling));
		const auto& notices = simulation.run().vcMsgText;
		const auto coupled = std::count(notices.begin(), notices.end(), "Virtually coupled");
		QCOMPARE(coupled > 0, mayCouple);
	};

	leaderItems.front()->setCheckState(Qt::Checked);
	run(false);
	followerItems.front()->setCheckState(Qt::Checked);
	run(true);
	QVERIFY(history.undo());
	run(false);
	list->findItems("S19825", Qt::MatchExactly).front()->setCheckState(Qt::Checked);
	run(true, true);
}

void TestCaseSettingsPanel::namesFields() {
	CaseSettingsPanel panel;
	QStringList labels;
	for (const QLabel* label : panel.findChildren<QLabel*>())
		labels << label->text();
	// The panel has no note about when changes apply, and the duration is named with its unit.
	QVERIFY(!panel.findChild<QLabel*>("caseSettingsNote"));
	QVERIFY(labels.contains("Duration (s)"));
	QVERIFY(!labels.contains("Duration / horizon (s)"));
	// The timetable, connection, traffic management and passenger settings have their own editors.
	for (const char* const moved : {"Buffer (s)", "Minimum turnaround (s)", "Minimum dwell (s)", "Passenger transfers"})
		QVERIFY2(!labels.contains(moved), moved);
	QVERIFY2(panel.baseTimeEdit()->placeholderText() == "HH:MM:SS", "the base time field shows the format it expects");
}

void TestCaseSettingsPanel::showsNothingWithoutScene() {
	CaseSettingsPanel panel;
	// A panel without a document shows empty, disabled fields.
	QVERIFY(panel.nameEdit()->text().isEmpty());
	QVERIFY(!panel.nameEdit()->isEnabled());
	QVERIFY(!panel.baseTimeEdit()->isEnabled());
	QVERIFY(!panel.durationSecondsEdit()->isEnabled());
	QVERIFY(!panel.connectionHoldingCheck()->isEnabled());
	QVERIFY(!panel.connectionHoldMaxEdit()->isEnabled());
	QVERIFY(!panel.safetyMarginKindCombo()->isEnabled());
	QVERIFY(!panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!panel.safetyMarginDelayEdit()->isEnabled());
	SceneDocument document;
	panel.setDocument(&document);
	// A panel stays disabled while its document holds no scene.
	QVERIFY(!panel.nameEdit()->isEnabled());
	QVERIFY(!panel.durationSecondsEdit()->isEnabled());
	QVERIFY(!panel.safetyMarginKindCombo()->isEnabled());
	QVERIFY(!panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!panel.safetyMarginDelayEdit()->isEnabled());
	panel.refresh();
	QVERIFY(!panel.safetyMarginKindCombo()->isEnabled());
	typeAndLeave(panel.nameEdit(), "typed");
	// A field edited while the document holds no scene changes nothing.
	QVERIFY(document.model().name.empty());
	QCOMPARE(document.revision(), quint64(0));
	QVERIFY(!document.isDirty());
}

void TestCaseSettingsPanel::showsNewScene() {
	CaseFixture f(caseScene("Case A", "08:00:00"));
	CaseSettingsPanel& panel = f.panel;
	// A new scene is shown in the fields.
	QCOMPARE(panel.nameEdit()->text(), "Case A");
	QCOMPARE(panel.descriptionEdit()->text(), "About Case A");
	QCOMPARE(panel.baseTimeEdit()->text(), "08:00:00");
	QCOMPARE_EQ(panel.durationSecondsEdit()->value(), 3600.0);
	// The name and the description show the start of their text.
	QCOMPARE(panel.nameEdit()->cursorPosition(), 0);
	QCOMPARE(panel.descriptionEdit()->cursorPosition(), 0);
	// The fields are enabled once a scene is loaded.
	QVERIFY(panel.nameEdit()->isEnabled());
	QVERIFY(panel.baseTimeEdit()->isEnabled());
	QVERIFY(panel.durationSecondsEdit()->isEnabled());
	// Showing a scene edits nothing.
	QVERIFY(f.events.log.empty());
	QVERIFY(!f.document.isDirty());
	QCOMPARE(f.document.revision(), quint64(1));
}

void TestCaseSettingsPanel::leavingUnchangedFieldEditsNothing() {
	CaseFixture f(caseScene("Case A", "08:00:00"));
	emit f.panel.nameEdit()->editingFinished();
	f.panel.commitPendingEditors();
	// Leaving a field without changing it does not touch the document.
	QVERIFY(f.events.log.empty());
	QCOMPARE(f.document.revision(), quint64(1));
	QVERIFY(!f.document.isDirty());
}

// The edits of the fields, then the pending edits, which see the duration that the edits left, and a refresh, which
// sees the name.
void TestCaseSettingsPanel::editsFieldsAndDropsUnfinishedText() {
	CaseFixture f(caseScene("Case A", "08:00:00"));
	SceneDocument& document = f.document;
	CaseSettingsPanel& panel = f.panel;
	Events& events = f.events;

	typeAndLeave(panel.nameEdit(), "Renamed");
	// A finished name edit is written to the document and marks it changed.
	QCOMPARE(document.model().name, "Renamed");
	QVERIFY(document.isDirty());
	QCOMPARE(document.revision(), quint64(2));
	QCOMPARE(document.lastChangeLabel(), "Edit case settings");
	QVERIFY2(events.log == Log({"documentChanged", "panelChanged"}),
		"a name edit reports the document change and then the panel change, without a base time change");
	// The other fields keep their values.
	QCOMPARE(document.model().description, "About Case A");
	QCOMPARE(document.model().baseTime, "08:00:00");
	// A name edit leaves the optional settings as they were.
	QVERIFY(document.model().settings.hasDuration);
	QVERIFY(!document.model().settings.hasBufferTime);
	QVERIFY(!document.model().settings.hasRecoveryTime);

	// The base time.
	events.log.clear();
	typeAndLeave(panel.baseTimeEdit(), "09:30:00");
	// A base time edit is written to the document and reported with its text.
	QCOMPARE(document.model().baseTime, "09:30:00");
	QCOMPARE(events.baseTime, "09:30:00");
	QVERIFY2(events.log == Log({"baseTimeChanged", "documentChanged", "panelChanged"}),
		"the base time is reported before the document is marked changed");

	// The duration.
	events.log.clear();
	panel.durationSecondsEdit()->setValue(7200.0);
	// A duration edit is written to the document.
	QCOMPARE_EQ(document.model().settings.durationSeconds, 7200.0);
	QVERIFY(document.model().settings.hasDuration);
	QVERIFY2(events.log == Log({"documentChanged", "panelChanged"}), "a number edit is one document change");

	// Pending edits: a number field commits the text in it only while it has the focus.
	const quint64 revisionBeforePending = document.revision();
	events.log.clear();
	panel.show();
	panel.activateWindow();
	panel.descriptionEdit()->setText("typed, not finished");
	spinText(panel.couplingDistanceEdit())->setText("90");
	QVERIFY(giveFocus(panel.durationSecondsEdit()));
	spinText(panel.durationSecondsEdit())->setText("60");
	// Text that is still being typed is not in the document.
	QCOMPARE(document.model().description, "About Case A");
	QCOMPARE(document.revision(), revisionBeforePending);
	panel.commitPendingEditors();
	// Committing the pending editors writes the text of text fields and of the number field with the focus.
	QCOMPARE(document.model().description, "typed, not finished");
	QCOMPARE_EQ(document.model().settings.durationSeconds, 60.0);
	QVERIFY2(document.model().settings.virtualCouplingDistanceM == kDefaultVirtualCouplingDistanceM,
		"committing the pending editors does not take a number in a field without the focus");
	// The pending values of all fields are one change.
	QCOMPARE(document.revision(), revisionBeforePending + 1);
	QCOMPARE(events.log, Log({"documentChanged", "panelChanged"}));
	panel.hide();

	// Cancel: text that was typed and not finished is dropped when the fields are refreshed.
	document.markSaved();
	const quint64 revisionBeforeCancel = document.revision();
	events.log.clear();
	panel.nameEdit()->setText("abandoned");
	panel.refresh();
	// Refreshing drops unfinished text and leaves the document as it is.
	QCOMPARE(panel.nameEdit()->text(), "Renamed");
	QVERIFY(!document.isDirty());
	QCOMPARE(document.revision(), revisionBeforeCancel);
	QVERIFY(events.log.empty());
	panel.nameEdit()->setText("abandoned");
	document.replace(caseScene("Case B", "10:00:00"), false);
	// Opening another scene replaces unfinished text without an edit.
	QCOMPARE(panel.nameEdit()->text(), "Case B");
	QCOMPARE(panel.baseTimeEdit()->text(), "10:00:00");
	QCOMPARE_EQ(panel.durationSecondsEdit()->value(), 3600.0);
	QCOMPARE_EQ(panel.couplingDistanceEdit()->value(), kDefaultVirtualCouplingDistanceM);
	QVERIFY(!document.isDirty());
	QVERIFY(events.log.empty());
}

// A run does not close the case settings.
void TestCaseSettingsPanel::editableDuringRun() {
	CaseFixture f(caseScene("Case A", "08:00:00"));
	f.document.setEditable(false);
	// The fields stay enabled while the document is closed for edits.
	QVERIFY(f.panel.nameEdit()->isEnabled());
	QVERIFY(f.panel.durationSecondsEdit()->isEnabled());
	typeAndLeave(f.panel.nameEdit(), "Edited during a run");
	QVERIFY2(f.document.model().name == "Edited during a run", "the case settings can be edited during a run");
}

void TestCaseSettingsPanel::detachedPanelIgnoresDocument() {
	CaseFixture f(caseScene("Case A", "08:00:00"));
	f.panel.setDocument(nullptr);
	// A detached panel shows nothing.
	QVERIFY(f.panel.nameEdit()->text().isEmpty());
	QVERIFY(!f.panel.nameEdit()->isEnabled());
	const quint64 revisionDetached = f.document.revision();
	typeAndLeave(f.panel.nameEdit(), "ignored");
	f.document.replace(caseScene("Case C", "11:00:00"), false);
	// A detached panel neither edits nor follows the document.
	QCOMPARE(f.panel.nameEdit()->text(), "ignored");
	QCOMPARE(f.document.model().name, "Case C");
	QCOMPARE(f.document.revision(), revisionDetached + 1);
}

void TestCaseSettingsPanel::forgetsDeletedDocument() {
	auto* document = new SceneDocument;
	CaseSettingsPanel panel;
	panel.setDocument(document);
	document->replace(caseScene("Case D", "07:00:00"), false);
	delete document;
	panel.nameEdit()->setText("after the document");
	panel.commit();
	panel.commitPendingEditors();
	panel.refresh();
	// A panel whose document is gone shows nothing and edits nothing.
	QVERIFY(panel.nameEdit()->text().isEmpty());
	QVERIFY(!panel.nameEdit()->isEnabled());
}

// Tab selects the whole text of a field, which puts the cursor at its end. The main window watches each editor dock as
// below, so that a field shows the start of its text again once the focus has left it.
void TestCaseSettingsPanel::longDescriptionShowsStartAfterFocus() {
	SceneDocument document;
	SceneModel scene = caseScene("Case E", "08:00:00");
	scene.description = "A description that is much longer than the field, so that the field shows only a part of it";
	document.replace(scene, false);
	{
		CaseSettingsPanel panel;
		panel.setDocument(&document);
		FocusWheel::watch(&panel);
		// The panel is destroyed while shown, without a hide first: the checks after this block are about that.
		panel.show();
		panel.activateWindow();
		QApplication::processEvents();
		QLineEdit* description = panel.descriptionEdit();
		description->setFocus(Qt::TabFocusReason);
		QApplication::processEvents();
		// Tab into a long description puts the cursor at its end.
		QVERIFY(description->hasFocus());
		QCOMPARE(qsizetype(description->cursorPosition()), description->text().size());
		QCOMPARE_GT(description->fontMetrics().horizontalAdvance(description->text()), description->width());
		panel.baseTimeEdit()->setFocus(Qt::TabFocusReason);
		QApplication::processEvents();
		// A long description shows its start again once the focus has left it.
		QVERIFY(!description->hasFocus());
		QCOMPARE(description->cursorPosition(), 0);
		QCOMPARE(description->text(), QString::fromStdString(scene.description));
		panel.baseTimeEdit()->setText("09:00:00");
	}
	// A panel window that is closed with the focus in a field leaves the document as it is.
	QCOMPARE(document.model().baseTime, "08:00:00");
	QVERIFY(!document.isDirty());
	QCOMPARE(document.revision(), quint64(1));
}

// Qt's accessibility performs an Increment, such as VO+Up of VoiceOver, by adding the step that a number field reports
// to its value, and a tenth of the range when the field reports none: that took a Duration of 8000 s to 1.8e307 s.
void TestCaseSettingsPanel::accessibilityStepsBySingleStep() {
	SceneModel scene = caseScene("Case A", "08:00:00");
	scene.settings.durationSeconds = 8000.0;
	CaseFixture f(scene);
	CaseSettingsPanel& panel = f.panel;
	QAccessibleValueInterface* value = accessibleValue(panel.durationSecondsEdit());
	if (value == nullptr)
		QFAIL("the duration field has no accessible value");
	// The field reports its single step, 1, and an Increment adds it.
	QCOMPARE_EQ(value->minimumStepSize().toDouble(), 1.0);
	value->setCurrentValue(value->currentValue().toDouble() + value->minimumStepSize().toDouble());
	// The Increment stores a duration of 8001 s.
	QCOMPARE_EQ(f.document.model().settings.durationSeconds, 8001.0);
}

// A value that the command line replaces is named above the fields, which keep the values of the case.
void TestCaseSettingsPanel::namesCommandLineOverrides() {
	CaseFixture f(caseScene("Case A", "08:00:00"));
	CaseSettingsPanel& panel = f.panel;
	f.panel.show();
	// Without an override no line shows.
	QVERIFY(!panel.overrideNotice()->isVisible());
	panel.setCommandLineOverrides(600.0);
	QVERIFY(panel.overrideNotice()->isVisible());
	QVERIFY(panel.overrideNotice()->text().contains("uses -h 600 from the command line"));
	// The field still shows the case.
	QCOMPARE_EQ(panel.durationSecondsEdit()->value(), 3600.0);
	panel.setCommandLineOverrides(std::nullopt);
	QVERIFY(!panel.overrideNotice()->isVisible());
	QVERIFY(panel.overrideNotice()->text().isEmpty());
}

QTEST_MAIN(TestCaseSettingsPanel)
#include "test_editor_casesettings.moc"
