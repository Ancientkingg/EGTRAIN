#include "editors/TimetableGenerationPanel.h"
#include "scene/SceneValidator.h"
#include "scene/SceneWriter.h"
#include "support/EditHistory.h"

#include <QAccessible>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QTest>

#include <algorithm>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

static SceneModel caseScene() {
	SceneModel scene;
	scene.name = "Case T";
	scene.baseTime = "08:00:00";
	scene.settings.hasDuration = true;
	scene.settings.durationSeconds = 3600.0;
	return scene;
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

// A Timetable Generation panel on a document that shows `scene`.
struct TimetableFixture {
	SceneDocument document;
	TimetableGenerationPanel panel;
	RunSelection selection;

	explicit TimetableFixture(const SceneModel& scene) {
		panel.setDocument(&document);
		document.replace(scene, false);
	}

	// The panel is hidden while the fixture is whole, so that a field with the focus edits nothing in the teardown.
	~TimetableFixture() { panel.hide(); }
	TimetableFixture(const TimetableFixture&) = delete;
	TimetableFixture& operator=(const TimetableFixture&) = delete;
};

class TestTimetableGenerationPanel : public QObject {
	Q_OBJECT

private slots:
	/// The panel names its heading and its two fields, which are disabled without a scene.
	void namesFields();
	/// A buffer edit sets only the buffer key, a recovery edit only the recovery key, each as one Undo step.
	void editsBufferAndRecovery();
	/// Stored negative values stay as they are until the user edits their field, and a value being typed is committed.
	void keepsUntouchedNumbers();
	/// An Increment of a screen reader adds the single step of each field.
	void accessibilityStepsBySingleStep();
	/// The -b and -c values of the command line are named above the fields, which keep the values of the case.
	void namesCommandLineOverrides();
};

void TestTimetableGenerationPanel::namesFields() {
	TimetableGenerationPanel panel;
	const auto* heading = panel.findChild<QLabel*>("timetableGenerationHeading");
	if (heading == nullptr)
		QFAIL("the panel has no heading");
	QCOMPARE(heading->text(), "Automatic capacity-effective timetable generation");
	const auto* form = qobject_cast<QFormLayout*>(panel.layout());
	if (form == nullptr)
		QFAIL("the panel has no form");
	const auto labelOf = [form](QWidget* field) {
		const auto* label = qobject_cast<QLabel*>(form->labelForField(field));
		return label ? label->text() : QString();
	};
	QCOMPARE(labelOf(panel.bufferSecondsEdit()), "Buffer time (s)");
	QCOMPARE(labelOf(panel.recoveryPercentEdit()), "Recovery time (%)");
	QVERIFY(panel.bufferSecondsEdit()->toolTip().contains("blocking time"));
	QVERIFY(panel.recoveryPercentEdit()->toolTip().contains("running time supplement"));
	QVERIFY(!panel.bufferSecondsEdit()->isEnabled());
	QVERIFY(!panel.recoveryPercentEdit()->isEnabled());
	SceneDocument document;
	panel.setDocument(&document);
	// The fields stay disabled while the document holds no scene, and an edit then changes nothing.
	QVERIFY(!panel.bufferSecondsEdit()->isEnabled());
	panel.bufferSecondsEdit()->setValue(30.0);
	panel.commit();
	QCOMPARE(document.revision(), quint64(0));
}

void TestTimetableGenerationPanel::editsBufferAndRecovery() {
	TimetableFixture f(caseScene());
	TimetableGenerationPanel& panel = f.panel;
	EditHistory history(f.document, f.selection, panel);
	QCOMPARE_EQ(panel.bufferSecondsEdit()->value(), 0.0);
	QCOMPARE_EQ(panel.recoveryPercentEdit()->value(), 0.0);
	QVERIFY(panel.bufferSecondsEdit()->isEnabled());
	// Showing a scene edits nothing.
	QVERIFY(!f.document.isDirty());

	const quint64 revision = f.document.revision();
	panel.bufferSecondsEdit()->setValue(45.0);
	const SceneSimulationSettings& settings = f.document.model().settings;
	// A buffer edit sets only the buffer key.
	QVERIFY(settings.hasBufferTime);
	QCOMPARE_EQ(settings.bufferTimeSeconds, 45.0);
	QVERIFY(!settings.hasRecoveryTime);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	panel.recoveryPercentEdit()->setValue(5.0);
	QVERIFY(f.document.model().settings.hasRecoveryTime);
	QCOMPARE_EQ(f.document.model().settings.recoveryTimePercent, 5.0);
	// The recovery edit keeps the buffer.
	QCOMPARE_EQ(f.document.model().settings.bufferTimeSeconds, 45.0);
	QCOMPARE(f.document.revision(), revision + 2);

	QVERIFY(history.undo());
	QVERIFY(!f.document.model().settings.hasRecoveryTime);
	QCOMPARE_EQ(panel.recoveryPercentEdit()->value(), 0.0);
	QVERIFY(history.undo());
	QVERIFY(!f.document.model().settings.hasBufferTime);
	QCOMPARE_EQ(panel.bufferSecondsEdit()->value(), 0.0);
	QVERIFY(history.redo());
	QCOMPARE_EQ(panel.bufferSecondsEdit()->value(), 45.0);
	// An edit to 0 keeps the key.
	panel.bufferSecondsEdit()->setValue(0.0);
	QVERIFY(f.document.model().settings.hasBufferTime);
	QCOMPARE_EQ(f.document.model().settings.bufferTimeSeconds, 0.0);
}

void TestTimetableGenerationPanel::keepsUntouchedNumbers() {
	SceneModel scene = caseScene();
	scene.settings.hasBufferTime = true;
	scene.settings.bufferTimeSeconds = -5.0;
	scene.settings.hasRecoveryTime = true;
	scene.settings.recoveryTimePercent = -2.5;
	TimetableFixture f(scene);
	TimetableGenerationPanel& panel = f.panel;
	// A negative buffer and recovery are shown at 0.
	QCOMPARE_EQ(panel.bufferSecondsEdit()->value(), 0.0);
	QCOMPARE_EQ(panel.recoveryPercentEdit()->value(), 0.0);

	const nlohmann::json saved = encodeSceneMetadata(f.document.model());
	const quint64 revision = f.document.revision();
	panel.show();
	panel.activateWindow();
	for (QDoubleSpinBox* field : {panel.bufferSecondsEdit(), panel.recoveryPercentEdit()}) {
		QVERIFY(giveFocus(field));
		panel.commitPendingEditors();
	}
	// Visiting the fields adds no Undo step, and the values are saved as stored.
	QCOMPARE(f.document.revision(), revision);
	QVERIFY(encodeSceneMetadata(f.document.model()) == saved);
	// The validation still reports the stored values.
	const std::vector<SceneDiagnostic> diagnostics = validateScene(f.document.model());
	QVERIFY(hasCode(diagnostics, "scene.buffer.invalid"));
	QVERIFY(hasCode(diagnostics, "scene.recovery.invalid"));

	QVERIFY(giveFocus(panel.bufferSecondsEdit()));
	panel.bufferSecondsEdit()->findChild<QLineEdit*>()->setText("12.5");
	// Text that is still being typed is not in the document.
	QCOMPARE_EQ(f.document.model().settings.bufferTimeSeconds, -5.0);
	panel.commitPendingEditors();
	// A buffer that is being typed is stored, and the recovery keeps its value.
	QCOMPARE_EQ(f.document.model().settings.bufferTimeSeconds, 12.5);
	QCOMPARE_EQ(f.document.model().settings.recoveryTimePercent, -2.5);
	QCOMPARE(f.document.revision(), revision + 1);
}

void TestTimetableGenerationPanel::accessibilityStepsBySingleStep() {
	TimetableFixture f(caseScene());
	for (QDoubleSpinBox* field : {f.panel.bufferSecondsEdit(), f.panel.recoveryPercentEdit()}) {
		QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(field);
		QAccessibleValueInterface* value = accessible ? accessible->valueInterface() : nullptr;
		if (value == nullptr)
			QFAIL("a number field has no accessible value");
		// Each number field reports its single step, 1, and an Increment adds it.
		QCOMPARE_EQ(value->minimumStepSize().toDouble(), 1.0);
		value->setCurrentValue(value->currentValue().toDouble() + value->minimumStepSize().toDouble());
	}
	// The Increments store a buffer of 1 s and a recovery of 1 %.
	QCOMPARE_EQ(f.document.model().settings.bufferTimeSeconds, 1.0);
	QCOMPARE_EQ(f.document.model().settings.recoveryTimePercent, 1.0);
}

void TestTimetableGenerationPanel::namesCommandLineOverrides() {
	TimetableFixture f(caseScene());
	TimetableGenerationPanel& panel = f.panel;
	panel.show();
	// Without an override no line shows.
	QVERIFY(!panel.overrideNotice()->isVisible());
	panel.setCommandLineOverrides(30.0, 7.0);
	QVERIFY(panel.overrideNotice()->isVisible());
	QVERIFY(panel.overrideNotice()->text().contains("uses -b 30 and -c 7 from the command line"));
	// The fields still show the case.
	QCOMPARE_EQ(panel.bufferSecondsEdit()->value(), 0.0);
	panel.setCommandLineOverrides(12.5, std::nullopt);
	QVERIFY(panel.overrideNotice()->text().contains("uses -b 12.5 from the command line"));
	QVERIFY(!panel.overrideNotice()->text().contains("-c"));
	panel.setCommandLineOverrides(std::nullopt, 7.0);
	QVERIFY(panel.overrideNotice()->text().contains("uses -c 7 from the command line"));
	panel.setCommandLineOverrides(std::nullopt, std::nullopt);
	QVERIFY(!panel.overrideNotice()->isVisible());
	QVERIFY(panel.overrideNotice()->text().isEmpty());
}

QTEST_MAIN(TestTimetableGenerationPanel)
#include "test_editor_timetablegeneration.moc"
