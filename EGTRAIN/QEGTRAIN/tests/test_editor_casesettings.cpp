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
#include <QPushButton>
#include <QScopeGuard>
#include <QSpinBox>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <array>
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
	void editsPassengerTransfers();
	void editsDefaultTurnaround();
	/// The separate split and join defaults are undoable and retain untouched invalid stored values.
	void editsDefaultSplitAndJoinTimes();
	void editsPassengerWalkingTime();
	void editsPassengerLateThreshold();
	void editsPassengerNoRouteWait();
	void editsVirtualCouplingNumbers();
	/// Edits the kind of safety margin, its time gap and its delay with Undo and Redo.
	void editsSafetyMargin();
	void editsVirtualCouplingServices();
	void keepsRenamedCouplingService_data();
	void keepsRenamedCouplingService();
	void editsPassengerDemandArrivals();
	void editsPlatformCapacityLimit();
	void editsPassengerHistory();
	void editsConnectionHolding();
	/// Edits the dwell control settings of a case.
	void editsDwellControl();
	void editsRouteChoiceWeights();
	/// Shows the defaults of the dwell model for a case without its keys and edits each kind of field with Undo and Redo.
	void editsDwellModel();
	/// Restore defaults leaves the dwell model keys out of the case as one Undo step.
	void restoresDwellModelDefaults();
	/// Opening and saving a case without editing the dwell model keeps its scene files as they were.
	void savesUneditedDwellModelUnchanged();
	/// The next run takes an edited dwell coefficient from the document, without a save.
	void runUsesEditedDwellModel();
	/// Runs unsaved checkbox edits and Undo through the first coupling, checking both participants.
	void runUsesEditedCouplingServices();
};

// The dwell model fields of `panel`: the eight coefficients and the two shares.
static std::vector<QDoubleSpinBox*> dwellNumberFields(const CaseSettingsPanel& panel) {
	std::vector<QDoubleSpinBox*> fields;
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta)
		fields.push_back(panel.dwellCoefficientEdit(beta));
	fields.push_back(panel.platformCrowdingEdit());
	fields.push_back(panel.onboardCrowdingEdit());
	return fields;
}

// Paimpol as it loads from the committed scenes, which give no dwell model keys.
static SceneLoadResult loadPaimpol() {
	return loadScene(std::string(EGTRAIN_SCENES_DIR) + "/Paimpol");
}

// Save, Undo and validation commit the field that is being edited. A stored number that a field shows at a limit of its
// range reaches the saved file and the validation as it is while the user does not edit it, even when the field has the
// focus or another field is edited, and a number that the user types is stored as typed.
void TestCaseSettingsPanel::keepsUntouchedNumbers() {
	SceneModel scene = caseScene("Case F", "08:00:00");
	scene.settings.durationSeconds = -60.0;
	scene.settings.hasBufferTime = true;
	scene.settings.bufferTimeSeconds = -5.0;
	scene.settings.hasRecoveryTime = true;
	scene.settings.recoveryTimePercent = -2.5;
	CaseFixture f(scene);
	SceneDocument& document = f.document;
	CaseSettingsPanel& panel = f.panel;
	// A negative duration, buffer and recovery are shown at 0.
	QCOMPARE_EQ(panel.durationSecondsEdit()->value(), 0.0);
	QCOMPARE_EQ(panel.bufferSecondsEdit()->value(), 0.0);
	QCOMPARE_EQ(panel.recoveryPercentEdit()->value(), 0.0);

	const nlohmann::json saved = encodeSceneMetadata(document.model());
	const quint64 revision = document.revision();
	panel.commitPendingEditors();
	panel.show();
	panel.activateWindow();
	for (QDoubleSpinBox* field : {panel.durationSecondsEdit(), panel.bufferSecondsEdit(), panel.recoveryPercentEdit()}) {
		QVERIFY(giveFocus(field));
		panel.commitPendingEditors();
	}
	QVERIFY(giveFocus(panel.nameEdit()));
	panel.commit();
	const SceneSimulationSettings& kept = document.model().settings;
	// A duration of -60 s, a buffer of -5 s and a recovery of -2.5 % are saved as stored.
	QCOMPARE_EQ(kept.durationSeconds, -60.0);
	QCOMPARE_EQ(kept.bufferTimeSeconds, -5.0);
	QCOMPARE_EQ(kept.recoveryTimePercent, -2.5);
	QVERIFY(encodeSceneMetadata(document.model()) == saved);
	// Visiting the number fields and committing them adds no Undo step.
	QVERIFY(f.events.log.empty());
	QCOMPARE(document.revision(), revision);
	QVERIFY(!document.isDirty());
	const std::vector<SceneDiagnostic> diagnostics = validateScene(document.model());
	// The validation still reports the stored values.
	QVERIFY(hasCode(diagnostics, "scene.duration.invalid"));
	QVERIFY(hasCode(diagnostics, "scene.buffer.invalid"));
	QVERIFY(hasCode(diagnostics, "scene.recovery.invalid"));

	typeAndLeave(panel.nameEdit(), "Renamed");
	// A name edit leaves the number fields as they are stored.
	QCOMPARE_EQ(kept.durationSeconds, -60.0);
	QCOMPARE_EQ(kept.bufferTimeSeconds, -5.0);
	QCOMPARE_EQ(kept.recoveryTimePercent, -2.5);
	QCOMPARE(document.model().name, "Renamed");
	QCOMPARE(document.revision(), revision + 1);
	QVERIFY(giveFocus(panel.bufferSecondsEdit()));
	spinText(panel.bufferSecondsEdit())->setText("12.5");
	panel.commitPendingEditors();
	// A buffer that is being typed is stored, and the other fields keep their values.
	QCOMPARE_EQ(kept.bufferTimeSeconds, 12.5);
	QCOMPARE_EQ(kept.durationSeconds, -60.0);
	QCOMPARE_EQ(kept.recoveryTimePercent, -2.5);
	QCOMPARE(document.revision(), revision + 2);
	panel.recoveryPercentEdit()->setValue(3.0);
	// A recovery edit is stored, and the duration keeps its value.
	QCOMPARE_EQ(kept.recoveryTimePercent, 3.0);
	QCOMPARE_EQ(kept.durationSeconds, -60.0);
	QCOMPARE(document.revision(), revision + 3);
}

// The transfer limit of live passenger journeys is shown, edited as one Undo step, kept when another field is edited, and
// shown at the nearest limit while a stored value lies outside 0 to 10.
void TestCaseSettingsPanel::editsPassengerTransfers() {
	SceneModel scene = caseScene("Case T", "08:00:00");
	CaseFixture f(scene);
	SceneDocument& document = f.document;
	CaseSettingsPanel& panel = f.panel;
	// A case without the setting shows the default of 2.
	QCOMPARE(panel.maxTransfersEdit()->value(), kDefaultPassengerMaxTransfers);
	QVERIFY(panel.maxTransfersEdit()->isEnabled());
	const quint64 revision = document.revision();
	panel.maxTransfersEdit()->setValue(4);
	// An edit is stored as one change.
	QCOMPARE(document.model().settings.passengerMaxTransfers, 4);
	QCOMPARE(document.revision(), revision + 1);
	QCOMPARE(document.lastChangeLabel(), "Edit case settings");
	typeAndLeave(panel.nameEdit(), "Renamed");
	// A name edit keeps the transfer limit.
	QCOMPARE(document.model().settings.passengerMaxTransfers, 4);

	SceneModel outside = caseScene("Case U", "08:00:00");
	outside.settings.passengerMaxTransfers = 12;
	CaseFixture g(outside);
	// A stored value above the range is shown at 10 and stays stored until the user edits the field.
	QCOMPARE(g.panel.maxTransfersEdit()->value(), kMaxPassengerMaxTransfers);
	g.panel.commitPendingEditors();
	typeAndLeave(g.panel.nameEdit(), "Renamed");
	QCOMPARE(g.document.model().settings.passengerMaxTransfers, 12);
}

// The default minimum turnaround of the rolling stock connections is shown with its default and edited as one Undo step.
void TestCaseSettingsPanel::editsDefaultTurnaround() {
	CaseFixture f(caseScene("Case T", "08:00:00"));
	QCOMPARE(f.panel.turnaroundSecondsEdit()->value(), kDefaultTurnaroundSeconds);
	QCOMPARE(f.panel.turnaroundSecondsEdit()->maximum(), kMaxTurnaroundSeconds);
	QVERIFY(f.panel.turnaroundSecondsEdit()->isEnabled());
	const quint64 revision = f.document.revision();
	f.panel.turnaroundSecondsEdit()->setValue(300);
	QCOMPARE(f.document.model().settings.defaultTurnaroundSeconds, 300);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE(f.document.model().settings.defaultTurnaroundSeconds, 300);
}

void TestCaseSettingsPanel::editsDefaultSplitAndJoinTimes() {
	CaseSettingsPanel empty;
	QVERIFY(!empty.splitSecondsEdit()->isEnabled());
	QVERIFY(!empty.joinSecondsEdit()->isEnabled());
	CaseFixture f(caseScene("Case S", "08:00:00"));
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	QCOMPARE(f.panel.splitSecondsEdit()->value(), kDefaultSplitSeconds);
	QCOMPARE(f.panel.joinSecondsEdit()->value(), kDefaultJoinSeconds);
	for (QSpinBox* field : {f.panel.splitSecondsEdit(), f.panel.joinSecondsEdit()}) {
		QVERIFY(field->isEnabled());
		QCOMPARE(field->minimum(), 0);
		QCOMPARE(field->maximum(), kMaxTurnaroundSeconds);
	}
	const quint64 revision = f.document.revision();
	f.panel.splitSecondsEdit()->setValue(240);
	f.panel.joinSecondsEdit()->setValue(600);
	QCOMPARE(f.document.revision(), revision + 2);
	QCOMPARE(f.document.model().settings.defaultSplitSeconds, 240);
	QCOMPARE(f.document.model().settings.defaultJoinSeconds, 600);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	QVERIFY(history.undo());
	QCOMPARE(f.panel.joinSecondsEdit()->value(), kDefaultJoinSeconds);
	QCOMPARE(f.panel.splitSecondsEdit()->value(), 240);
	QVERIFY(history.undo());
	QCOMPARE(f.panel.splitSecondsEdit()->value(), kDefaultSplitSeconds);
	QVERIFY(history.redo());
	QCOMPARE(f.panel.splitSecondsEdit()->value(), 240);
	QVERIFY(history.redo());
	QCOMPARE(f.panel.joinSecondsEdit()->value(), 600);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE(f.document.model().settings.defaultSplitSeconds, 240);
	QCOMPARE(f.document.model().settings.defaultJoinSeconds, 600);
	SceneModel invalid = caseScene("Invalid times", "08:00:00");
	invalid.settings.defaultSplitSeconds = -1;
	invalid.settings.defaultJoinSeconds = kMaxTurnaroundSeconds + 1;
	CaseFixture stored(invalid);
	typeAndLeave(stored.panel.nameEdit(), "Still invalid");
	QCOMPARE(stored.document.model().settings.defaultSplitSeconds, -1);
	QCOMPARE(stored.document.model().settings.defaultJoinSeconds, kMaxTurnaroundSeconds + 1);
}

// The walking time per platform is shown with its default, edited as one Undo step and kept when another field is edited.
void TestCaseSettingsPanel::editsPassengerWalkingTime() {
	SceneModel scene = caseScene("Case W", "08:00:00");
	CaseFixture f(scene);
	QCOMPARE(f.panel.walkingSecondsEdit()->value(), kDefaultPassengerWalkingSeconds);
	QCOMPARE(f.panel.walkingSecondsEdit()->maximum(), kMaxPassengerWalkingSeconds);
	const quint64 revision = f.document.revision();
	f.panel.walkingSecondsEdit()->setValue(45);
	QCOMPARE(f.document.model().settings.passengerWalkingSecondsPerPlatform, 45);
	QCOMPARE(f.document.revision(), revision + 1);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE(f.document.model().settings.passengerWalkingSecondsPerPlatform, 45);
}

// The late threshold is shown with its default, edited as one Undo step and kept when another field is edited.
void TestCaseSettingsPanel::editsPassengerLateThreshold() {
	SceneModel scene = caseScene("Case L", "08:00:00");
	CaseFixture f(scene);
	QCOMPARE(f.panel.lateThresholdEdit()->value(), kDefaultPassengerLateThresholdSeconds);
	QCOMPARE(f.panel.lateThresholdEdit()->maximum(), kMaxPassengerLateThresholdSeconds);
	const quint64 revision = f.document.revision();
	f.panel.lateThresholdEdit()->setValue(600);
	QCOMPARE(f.document.model().settings.passengerLateThresholdSeconds, 600);
	QCOMPARE(f.document.revision(), revision + 1);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE(f.document.model().settings.passengerLateThresholdSeconds, 600);
}

// The wait of a passenger with no train is shown with its default, edited as one Undo step and kept when another field is edited.
void TestCaseSettingsPanel::editsPassengerNoRouteWait() {
	SceneModel scene = caseScene("Case N", "08:00:00");
	CaseFixture f(scene);
	QCOMPARE(f.panel.noRouteWaitEdit()->value(), kDefaultPassengerNoRouteWaitSeconds);
	QCOMPARE(f.panel.noRouteWaitEdit()->maximum(), kMaxPassengerNoRouteWaitSeconds);
	const quint64 revision = f.document.revision();
	f.panel.noRouteWaitEdit()->setValue(0);
	QCOMPARE(f.document.model().settings.passengerNoRouteWaitSeconds, 0);
	QCOMPARE(f.document.revision(), revision + 1);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE(f.document.model().settings.passengerNoRouteWaitSeconds, 0);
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

// The demand arrivals setting is shown with its default (Even), edited as one Undo step and kept when another field is edited.
void TestCaseSettingsPanel::editsPassengerDemandArrivals() {
	SceneModel scene = caseScene("Case D", "08:00:00");
	CaseFixture f(scene);
	QCOMPARE(f.panel.demandArrivalsCombo()->currentIndex(), 0);
	QCOMPARE(f.panel.demandArrivalsCombo()->currentText(), "Even");
	const quint64 revision = f.document.revision();
	f.panel.demandArrivalsCombo()->setCurrentIndex(1);
	QCOMPARE(f.document.model().settings.passengerDemandArrivals, std::string("random"));
	QCOMPARE(f.document.revision(), revision + 1);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE(f.document.model().settings.passengerDemandArrivals, std::string("random"));
}

// The platform capacity limit check box defaults off, edits as one Undo step, and stays across other edits.
void TestCaseSettingsPanel::editsPlatformCapacityLimit() {
	SceneModel scene = caseScene("Case P", "08:00:00");
	CaseFixture f(scene);
	QVERIFY(!f.panel.platformCapacityLimitCheck()->isChecked());
	QVERIFY(f.panel.platformCapacityLimitCheck()->isEnabled());
	const quint64 revision = f.document.revision();
	f.panel.platformCapacityLimitCheck()->setChecked(true);
	QVERIFY(f.document.model().settings.passengerPlatformCapacityLimit);
	QCOMPARE(f.document.revision(), revision + 1);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QVERIFY(f.document.model().settings.passengerPlatformCapacityLimit);
	f.panel.platformCapacityLimitCheck()->setChecked(false);
	QVERIFY(!f.document.model().settings.passengerPlatformCapacityLimit);
}

// The passenger history setting is shown with its default (On), edited as one Undo step and kept when another field is edited.
void TestCaseSettingsPanel::editsPassengerHistory() {
	SceneModel scene = caseScene("Case H", "08:00:00");
	CaseFixture f(scene);
	QCOMPARE(f.panel.passengerHistoryCombo()->currentIndex(), 0);
	QCOMPARE(f.panel.passengerHistoryCombo()->currentText(), "On");
	const quint64 revision = f.document.revision();
	f.panel.passengerHistoryCombo()->setCurrentIndex(1);
	QCOMPARE(f.document.model().settings.passengerHistory, std::string("off"));
	QCOMPARE(f.document.revision(), revision + 1);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE(f.document.model().settings.passengerHistory, std::string("off"));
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

// Dwell control defaults off with its parameter defaults, edits as Undo steps and survives unrelated edits.
void TestCaseSettingsPanel::editsDwellControl() {
	SceneModel scene = caseScene("Case D", "08:00:00");
	CaseFixture f(scene);
	const QGroupBox* group = f.panel.findChild<QGroupBox*>("caseDwellControlGroup");
	if (group == nullptr)
		QFAIL("the panel has no group Dwell control");
	QCOMPARE(group->title(), "Dwell control");
	QVERIFY(group->isAncestorOf(f.panel.dwellControlCheck()));
	QVERIFY(!f.panel.dwellControlCheck()->isChecked());
	QCOMPARE_EQ(f.panel.dwellControlMinEdit()->value(), kDefaultDwellControlMinSeconds);
	QCOMPARE_EQ(f.panel.dwellControlMaxHoldEdit()->value(), kDefaultDwellControlMaxHoldSeconds);
	QCOMPARE_EQ(f.panel.dwellControlHeadwayFractionEdit()->value(), kDefaultDwellControlHeadwayFraction);
	QCOMPARE_EQ(f.panel.dwellControlLateThresholdEdit()->value(), kDefaultDwellControlLateThresholdSeconds);

	const quint64 revision = f.document.revision();
	f.panel.dwellControlCheck()->setChecked(true);
	QVERIFY(f.document.model().settings.dwellControl);
	f.panel.dwellControlMinEdit()->setValue(15.0);
	f.panel.dwellControlMaxHoldEdit()->setValue(90.0);
	f.panel.dwellControlHeadwayFractionEdit()->setValue(0.75);
	f.panel.dwellControlLateThresholdEdit()->setValue(45.0);
	QCOMPARE(f.document.revision(), revision + 5);
	QCOMPARE_EQ(f.document.model().settings.dwellControlMinSeconds, 15.0);
	QCOMPARE_EQ(f.document.model().settings.dwellControlMaxHoldSeconds, 90.0);
	QCOMPARE_EQ(f.document.model().settings.dwellControlHeadwayFraction, 0.75);
	QCOMPARE_EQ(f.document.model().settings.dwellControlLateThresholdSeconds, 45.0);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QVERIFY(f.document.model().settings.dwellControl);
	QCOMPARE_EQ(f.document.model().settings.dwellControlMinSeconds, 15.0);
}

// The five numbers of the group "Route choice" show their defaults and their ranges, each edit is one Undo step, and an edit of
// another field keeps them.
void TestCaseSettingsPanel::editsRouteChoiceWeights() {
	CaseFixture f(caseScene("Case R", "08:00:00"));
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	const QGroupBox* group = f.panel.findChild<QGroupBox*>("caseRouteChoiceGroup");
	if (group == nullptr)
		QFAIL("the panel has no group Route choice");
	QCOMPARE(group->title(), "Route choice");
	for (QDoubleSpinBox* edit : {f.panel.inVehicleWeightEdit(), f.panel.waitingWeightEdit(), f.panel.walkingWeightEdit(),
			 f.panel.transferPenaltyEdit(), f.panel.crowdingWeightEdit()})
		QVERIFY(group->isAncestorOf(edit));
	QCOMPARE_EQ(f.panel.inVehicleWeightEdit()->value(), kDefaultPassengerInVehicleWeight);
	QCOMPARE_EQ(f.panel.waitingWeightEdit()->value(), kDefaultPassengerWaitingWeight);
	QCOMPARE_EQ(f.panel.walkingWeightEdit()->value(), kDefaultPassengerWalkingWeight);
	QCOMPARE_EQ(f.panel.transferPenaltyEdit()->value(), kDefaultPassengerTransferPenaltySeconds);
	QCOMPARE_EQ(f.panel.crowdingWeightEdit()->value(), kDefaultPassengerCrowdingWeight);
	QCOMPARE_EQ(f.panel.waitingWeightEdit()->minimum(), 0.0);
	QCOMPARE_EQ(f.panel.waitingWeightEdit()->maximum(), kMaxPassengerTimeWeight);
	QCOMPARE_EQ(f.panel.transferPenaltyEdit()->maximum(), kMaxPassengerTransferPenaltySeconds);
	QCOMPARE_EQ(f.panel.crowdingWeightEdit()->minimum(), kMinPassengerCrowdingWeight);
	QCOMPARE_EQ(f.panel.crowdingWeightEdit()->maximum(), kMaxPassengerCrowdingWeight);

	const quint64 revision = f.document.revision();
	f.panel.transferPenaltyEdit()->setValue(300.0);
	QCOMPARE_EQ(f.document.model().settings.passengerTransferPenaltySeconds, 300.0);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	f.panel.waitingWeightEdit()->setValue(1.5);
	f.panel.crowdingWeightEdit()->setValue(2.0);
	QCOMPARE(f.document.revision(), revision + 3);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	QCOMPARE_EQ(f.document.model().settings.passengerWaitingWeight, 1.5);
	QCOMPARE_EQ(f.document.model().settings.passengerCrowdingWeight, 2.0);
	QCOMPARE_EQ(f.document.model().settings.passengerTransferPenaltySeconds, 300.0);

	QVERIFY(history.undo());
	QVERIFY(history.undo());
	QCOMPARE_EQ(f.document.model().settings.passengerCrowdingWeight, kDefaultPassengerCrowdingWeight);
	QCOMPARE_EQ(f.panel.crowdingWeightEdit()->value(), kDefaultPassengerCrowdingWeight);
	QCOMPARE_EQ(f.document.model().settings.passengerWaitingWeight, 1.5);
}

// The fields of the group "Dwell model" show the defaults of a case without the keys, with the ranges of the schema. An edit of a
// coefficient stores all eight, an edit of a threshold only that threshold, each as one Undo step, and Undo leaves the key out
// again.
void TestCaseSettingsPanel::editsDwellModel() {
	CaseFixture f(caseScene("Case M", "08:00:00"));
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	const QGroupBox* group = f.panel.findChild<QGroupBox*>("caseDwellModelGroup");
	if (group == nullptr)
		QFAIL("the panel has no group Dwell model");
	QCOMPARE(group->title(), "Dwell model");
	for (QDoubleSpinBox* edit : dwellNumberFields(f.panel)) {
		QVERIFY(group->isAncestorOf(edit));
		QVERIFY(edit->isEnabled());
		QCOMPARE_EQ(edit->minimum(), 0.0);
	}
	QVERIFY(group->isAncestorOf(f.panel.carBoardingEdit()));
	QVERIFY(group->isAncestorOf(f.panel.dwellModelRestoreButton()));
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta) {
		QCOMPARE_EQ(f.panel.dwellCoefficientEdit(beta)->value(), kDefaultPassengerDwellCoefficients[beta]);
		QCOMPARE_EQ(f.panel.dwellCoefficientEdit(beta)->maximum(), kMaxPassengerDwellCoefficient);
		QVERIFY(f.panel.dwellCoefficientEdit(beta)->toolTip().startsWith(QStringLiteral("beta%1:").arg(beta)));
	}
	QCOMPARE_EQ(f.panel.platformCrowdingEdit()->value(), kDefaultPassengerPlatformCrowdingThreshold);
	QCOMPARE_EQ(f.panel.platformCrowdingEdit()->maximum(), 1.0);
	QCOMPARE_EQ(f.panel.onboardCrowdingEdit()->value(), kDefaultPassengerOnboardCrowdingThreshold);
	QCOMPARE_EQ(f.panel.onboardCrowdingEdit()->maximum(), 1.0);
	QCOMPARE(f.panel.carBoardingEdit()->value(), kDefaultPassengerCarBoardingThreshold);
	QCOMPARE(f.panel.carBoardingEdit()->minimum(), 0);
	// Showing the defaults sets no key.
	QVERIFY(!f.document.model().settings.passengerDwellCoefficients);
	QVERIFY(!f.document.isDirty());

	const quint64 revision = f.document.revision();
	f.panel.dwellCoefficientEdit(4)->setValue(0.025);
	std::vector<double> expected(kDefaultPassengerDwellCoefficients.begin(), kDefaultPassengerDwellCoefficients.end());
	expected[4] = 0.025;
	QVERIFY2(f.document.model().settings.passengerDwellCoefficients == expected, "an edit of beta4 stores all eight coefficients");
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	// A coefficient edit sets no threshold.
	QVERIFY(!f.document.model().settings.passengerPlatformCrowdingThreshold);
	QVERIFY(!f.document.model().settings.passengerCarBoardingThreshold);
	f.panel.onboardCrowdingEdit()->setValue(0.85);
	f.panel.carBoardingEdit()->setValue(20);
	QCOMPARE(f.document.revision(), revision + 3);
	QCOMPARE(f.document.model().settings.passengerOnboardCrowdingThreshold, std::optional<double>(0.85));
	QCOMPARE(f.document.model().settings.passengerCarBoardingThreshold, std::optional<int>(20));
	QVERIFY(!f.document.model().settings.passengerPlatformCrowdingThreshold);
	typeAndLeave(f.panel.nameEdit(), "Renamed");
	// A name edit keeps the dwell model.
	QVERIFY(f.document.model().settings.passengerDwellCoefficients == expected);
	QCOMPARE(f.document.model().settings.passengerCarBoardingThreshold, std::optional<int>(20));

	QVERIFY(history.undo());
	QVERIFY(history.undo());
	QVERIFY(history.undo());
	// Undo of the threshold edits leaves both keys out again, and the fields show the defaults.
	QVERIFY(!f.document.model().settings.passengerOnboardCrowdingThreshold);
	QVERIFY(!f.document.model().settings.passengerCarBoardingThreshold);
	QCOMPARE_EQ(f.panel.onboardCrowdingEdit()->value(), kDefaultPassengerOnboardCrowdingThreshold);
	QCOMPARE(f.panel.carBoardingEdit()->value(), kDefaultPassengerCarBoardingThreshold);
	QVERIFY(history.undo());
	QVERIFY(!f.document.model().settings.passengerDwellCoefficients);
	QCOMPARE_EQ(f.panel.dwellCoefficientEdit(4)->value(), kDefaultPassengerDwellCoefficients[4]);
	QVERIFY(history.redo());
	QVERIFY(f.document.model().settings.passengerDwellCoefficients == expected);
	QCOMPARE_EQ(f.panel.dwellCoefficientEdit(4)->value(), 0.025);

	// An edit back to the default value keeps the key, with the default in it.
	f.panel.dwellCoefficientEdit(4)->setValue(kDefaultPassengerDwellCoefficients[4]);
	QVERIFY(f.document.model().settings.passengerDwellCoefficients
		== std::vector<double>(kDefaultPassengerDwellCoefficients.begin(), kDefaultPassengerDwellCoefficients.end()));
}

// Restore defaults gives every field of the dwell model its default and leaves the four keys out, as one Undo step that Undo
// takes back whole. With no key set it adds no step.
void TestCaseSettingsPanel::restoresDwellModelDefaults() {
	SceneModel scene = caseScene("Case D", "08:00:00");
	const std::vector<double> calibrated{6.0, 0.5, 2.0, 0.6, 5.0, 3.0, 0.1, 0.7};
	scene.settings.passengerDwellCoefficients = calibrated;
	scene.settings.passengerPlatformCrowdingThreshold = 0.5;
	scene.settings.passengerOnboardCrowdingThreshold = 0.6;
	scene.settings.passengerCarBoardingThreshold = 12;
	CaseFixture f(scene);
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta)
		QCOMPARE_EQ(f.panel.dwellCoefficientEdit(beta)->value(), calibrated[beta]);
	QCOMPARE_EQ(f.panel.platformCrowdingEdit()->value(), 0.5);
	QCOMPARE(f.panel.carBoardingEdit()->value(), 12);

	const quint64 revision = f.document.revision();
	f.panel.dwellModelRestoreButton()->click();
	const SceneSimulationSettings& settings = f.document.model().settings;
	QVERIFY(!settings.passengerDwellCoefficients);
	QVERIFY(!settings.passengerPlatformCrowdingThreshold);
	QVERIFY(!settings.passengerOnboardCrowdingThreshold);
	QVERIFY(!settings.passengerCarBoardingThreshold);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Restore dwell model defaults");
	QCOMPARE(f.events.log, (Log{"documentChanged", "panelChanged"}));
	for (std::size_t beta = 0; beta < kPassengerDwellCoefficientCount; ++beta)
		QCOMPARE_EQ(f.panel.dwellCoefficientEdit(beta)->value(), kDefaultPassengerDwellCoefficients[beta]);
	QCOMPARE_EQ(f.panel.platformCrowdingEdit()->value(), kDefaultPassengerPlatformCrowdingThreshold);
	QCOMPARE_EQ(f.panel.onboardCrowdingEdit()->value(), kDefaultPassengerOnboardCrowdingThreshold);
	QCOMPARE(f.panel.carBoardingEdit()->value(), kDefaultPassengerCarBoardingThreshold);
	// The restored fields store nothing when they are committed.
	f.panel.commitPendingEditors();
	QCOMPARE(f.document.revision(), revision + 1);
	// A second click has nothing to restore.
	f.panel.dwellModelRestoreButton()->click();
	QCOMPARE(f.document.revision(), revision + 1);

	QVERIFY(history.undo());
	QVERIFY(f.document.model().settings.passengerDwellCoefficients == calibrated);
	QCOMPARE(f.document.model().settings.passengerPlatformCrowdingThreshold, std::optional<double>(0.5));
	QCOMPARE(f.document.model().settings.passengerOnboardCrowdingThreshold, std::optional<double>(0.6));
	QCOMPARE(f.document.model().settings.passengerCarBoardingThreshold, std::optional<int>(12));
	QCOMPARE_EQ(f.panel.dwellCoefficientEdit(0)->value(), 6.0);
	QVERIFY(history.redo());
	QVERIFY(!f.document.model().settings.passengerDwellCoefficients);
	QCOMPARE_EQ(f.panel.dwellCoefficientEdit(0)->value(), kDefaultPassengerDwellCoefficients[0]);
}

// A case saved without the dwell model keys, and one that gives each key its default, are saved byte for byte as they were
// after the panel has shown them and its fields have been visited and committed.
void TestCaseSettingsPanel::savesUneditedDwellModelUnchanged() {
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
		CaseFixture f(loaded.scene);
		f.panel.show();
		f.panel.activateWindow();
		for (QDoubleSpinBox* field : dwellNumberFields(f.panel)) {
			QVERIFY(giveFocus(field));
			f.panel.commitPendingEditors();
		}
		QVERIFY(giveFocus(f.panel.carBoardingEdit()));
		f.panel.commitPendingEditors();
		QVERIFY(giveFocus(f.panel.nameEdit()));
		f.panel.commit();
		QVERIFY(!f.document.isDirty());
		const SceneSaveResult saved = saveScene(f.document.model(), directory.filePath("saved").toStdString());
		QVERIFY(saved.success());
		QVERIFY2(saved.inputSnapshot == loaded.inputSnapshot, "the scene files are saved as they were opened");
	}
}

// A run that starts after an edit of a coefficient, before any save, uses the edited value: the run of the window prepares the
// model of the document with the controller of the process, as here.
void TestCaseSettingsPanel::runUsesEditedDwellModel() {
	const SceneLoadResult paimpol = loadPaimpol();
	QVERIFY2(!hasErrors(paimpol.diagnostics), "Paimpol loads cleanly");
	CaseFixture f(paimpol.scene);
	f.panel.dwellCoefficientEdit(0)->setValue(9.5);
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
	QVERIFY(labels.contains("Demand arrivals"));
	QVERIFY(labels.contains("Passenger history"));
	QVERIFY(labels.contains("Transfer penalty (s)"));
	QVERIFY(labels.contains("Fixed time of a stop (s)"));
	QVERIFY(labels.contains("Alighting speed-up per passenger at a door"));
	QVERIFY(labels.contains("Car crowded above (boarding passengers)"));
	QVERIFY2(panel.baseTimeEdit()->placeholderText() == "HH:MM:SS", "the base time field shows the format it expects");
}

void TestCaseSettingsPanel::showsNothingWithoutScene() {
	CaseSettingsPanel panel;
	// A panel without a document shows empty, disabled fields.
	QVERIFY(panel.nameEdit()->text().isEmpty());
	QVERIFY(!panel.nameEdit()->isEnabled());
	QVERIFY(!panel.baseTimeEdit()->isEnabled());
	QVERIFY(!panel.durationSecondsEdit()->isEnabled());
	QVERIFY(!panel.demandArrivalsCombo()->isEnabled());
	QVERIFY(!panel.platformCapacityLimitCheck()->isEnabled());
	QVERIFY(!panel.passengerHistoryCombo()->isEnabled());
	QVERIFY(!panel.connectionHoldingCheck()->isEnabled());
	QVERIFY(!panel.connectionHoldMaxEdit()->isEnabled());
	QVERIFY(!panel.safetyMarginKindCombo()->isEnabled());
	QVERIFY(!panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!panel.safetyMarginDelayEdit()->isEnabled());
	SceneDocument document;
	panel.setDocument(&document);
	// A panel stays disabled while its document holds no scene.
	QVERIFY(!panel.nameEdit()->isEnabled());
	QVERIFY(!panel.recoveryPercentEdit()->isEnabled());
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
	QCOMPARE_EQ(panel.bufferSecondsEdit()->value(), 0.0);
	QCOMPARE_EQ(panel.recoveryPercentEdit()->value(), 0.0);
	// The name and the description show the start of their text.
	QCOMPARE(panel.nameEdit()->cursorPosition(), 0);
	QCOMPARE(panel.descriptionEdit()->cursorPosition(), 0);
	// The fields are enabled once a scene is loaded.
	QVERIFY(panel.nameEdit()->isEnabled());
	QVERIFY(panel.baseTimeEdit()->isEnabled());
	QVERIFY(panel.durationSecondsEdit()->isEnabled());
	QVERIFY(panel.recoveryPercentEdit()->isEnabled());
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

	// The flags of the optional settings.
	events.log.clear();
	panel.bufferSecondsEdit()->setValue(45.0);
	// A buffer edit sets only the buffer flag.
	QVERIFY(document.model().settings.hasBufferTime);
	QCOMPARE_EQ(document.model().settings.bufferTimeSeconds, 45.0);
	QVERIFY(!document.model().settings.hasRecoveryTime);
	QVERIFY(document.model().settings.hasDuration);
	panel.durationSecondsEdit()->setValue(7200.0);
	// A duration edit is written to the document.
	QCOMPARE_EQ(document.model().settings.durationSeconds, 7200.0);
	QVERIFY(document.model().settings.hasDuration);
	panel.recoveryPercentEdit()->setValue(5.0);
	// A recovery edit is written to the document.
	QVERIFY(document.model().settings.hasRecoveryTime);
	QCOMPARE_EQ(document.model().settings.recoveryTimePercent, 5.0);
	QVERIFY2(events.log == Log({"documentChanged", "panelChanged", "documentChanged", "panelChanged", "documentChanged", "panelChanged"}),
		"each number edit is one document change");

	// Pending edits: a number field commits the text in it only while it has the focus.
	const quint64 revisionBeforePending = document.revision();
	events.log.clear();
	panel.show();
	panel.activateWindow();
	panel.descriptionEdit()->setText("typed, not finished");
	spinText(panel.durationSecondsEdit())->setText("90");
	QVERIFY(giveFocus(panel.bufferSecondsEdit()));
	spinText(panel.bufferSecondsEdit())->setText("60");
	// Text that is still being typed is not in the document.
	QCOMPARE(document.model().description, "About Case A");
	QCOMPARE(document.revision(), revisionBeforePending);
	panel.commitPendingEditors();
	// Committing the pending editors writes the text of text fields and of the number field with the focus.
	QCOMPARE(document.model().description, "typed, not finished");
	QCOMPARE_EQ(document.model().settings.bufferTimeSeconds, 60.0);
	QVERIFY2(document.model().settings.durationSeconds == 7200.0,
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
	QCOMPARE_EQ(panel.bufferSecondsEdit()->value(), 0.0);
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
	for (QDoubleSpinBox* field : {panel.durationSecondsEdit(), panel.bufferSecondsEdit(), panel.recoveryPercentEdit()}) {
		QAccessibleValueInterface* value = accessibleValue(field);
		if (value == nullptr)
			QFAIL("a number field has no accessible value");
		// Each number field reports its single step, 1, and an Increment adds it.
		QCOMPARE_EQ(value->minimumStepSize().toDouble(), 1.0);
		value->setCurrentValue(value->currentValue().toDouble() + value->minimumStepSize().toDouble());
	}
	// The Increments store a duration of 8001 s, a buffer of 1 s and a recovery of 1 %.
	const SceneSimulationSettings& settings = f.document.model().settings;
	QCOMPARE_EQ(settings.durationSeconds, 8001.0);
	QCOMPARE_EQ(settings.bufferTimeSeconds, 1.0);
	QCOMPARE_EQ(settings.recoveryTimePercent, 1.0);
}

// A value that the command line replaces is named above the fields, which keep the values of the case.
void TestCaseSettingsPanel::namesCommandLineOverrides() {
	CaseFixture f(caseScene("Case A", "08:00:00"));
	CaseSettingsPanel& panel = f.panel;
	f.panel.show();
	// Without an override no line shows.
	QVERIFY(!panel.overrideNotice()->isVisible());
	panel.setCommandLineOverrides(600.0, 30.0, 7.0);
	QVERIFY(panel.overrideNotice()->isVisible());
	QVERIFY(panel.overrideNotice()->text().contains("-h 600, -b 30 and -c 7 from the command line"));
	// The fields still show the case.
	QCOMPARE_EQ(panel.durationSecondsEdit()->value(), 3600.0);
	panel.setCommandLineOverrides(std::nullopt, 12.5, std::nullopt);
	QVERIFY(panel.overrideNotice()->text().contains("-b 12.5 from the command line"));
	QVERIFY(!panel.overrideNotice()->text().contains("-h"));
	QVERIFY(!panel.overrideNotice()->text().contains("-c"));
	panel.setCommandLineOverrides(600.0, std::nullopt, 7.0);
	QVERIFY(panel.overrideNotice()->text().contains("-h 600 and -c 7 from the command line"));
	panel.setCommandLineOverrides(std::nullopt, std::nullopt, std::nullopt);
	QVERIFY(!panel.overrideNotice()->isVisible());
	QVERIFY(panel.overrideNotice()->text().isEmpty());
}

QTEST_MAIN(TestCaseSettingsPanel)
#include "test_editor_casesettings.moc"
