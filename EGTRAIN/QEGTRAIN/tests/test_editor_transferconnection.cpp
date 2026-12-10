#include "editors/ServicePanel.h"
#include "editors/TransferConnectionPanel.h"
#include "support/EditHistory.h"
#include "support/FakePrompts.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QString>
#include <QStringList>
#include <QTest>

#include <string>
#include <vector>

static SceneStation station(const char* id) {
	SceneStation result;
	result.id = id;
	return result;
}

static SceneStop stop(const char* stationId) {
	SceneStop result;
	result.stationId = stationId;
	result.hasPlannedDeparture = true;
	return result;
}

static SceneService service(const char* id, std::vector<SceneStop> stops) {
	SceneService result;
	result.id = id;
	result.route = "r1";
	result.stops = std::move(stops);
	return result;
}

// Services feeder (A to B) and onward (B to C), at the stations A, B and C. Onward waits at B for feeder.
static SceneModel transferScene() {
	SceneModel scene;
	scene.name = "Transfers";
	scene.stations = {station("A"), station("B"), station("C")};
	scene.services = {service("feeder", {stop("A"), stop("B")}), service("onward", {stop("B"), stop("C")})};
	scene.transferConnections = {{"change", "feeder", "onward", "B"}};
	return scene;
}

static QStringList items(const QListWidget* list) {
	QStringList result;
	for (int row = 0; row < list->count(); ++row)
		result << list->item(row)->text();
	return result;
}

// A transfer connection panel and a service panel on one document that shows transferScene().
struct TransferFixture {
	SceneDocument document;
	TransferConnectionPanel panel;
	ServicePanel services;
	FakePrompts prompts;
	RunSelection selection;
	QStringList status;

	TransferFixture() {
		panel.setPrompts(&prompts);
		panel.setDocument(&document);
		services.setPrompts(&prompts);
		services.setRunSelection(&selection);
		services.setDocument(&document);
		document.replace(transferScene(), false);
		QObject::connect(&panel, &TransferConnectionPanel::statusMessage, &panel, [this](const QString& text, int) { status << text; });
	}

	// The panels are hidden while the fixture is whole, as in the other editor tests.
	~TransferFixture() {
		panel.hide();
		services.hide();
	}

	const std::vector<SceneTransferConnection>& connections() const { return document.model().transferConnections; }
};

class TestTransferConnectionPanel : public QObject {
	Q_OBJECT

private slots:
	/// Without a scene the fields are empty and the actions change nothing.
	void showsNothingWithoutScene();
	/// The list and the fields show the connection, with the case time while it has no max wait of its own.
	void listsAndShowsConnections();
	/// The case time is one Undo step, and a connection without its own max wait follows it.
	void editsTheCaseTime();
	/// Every field is one Undo step.
	void editsFieldsAsOneUndoableEditEach();
	/// Add appends a connection at the station where both services call, and Delete removes it.
	void addsAndDeletes();
	/// With fewer than two services Add is off, so that no train waits for itself.
	void addsOnlyWithTwoServices();
	/// A service rename reaches the connection, and a service that it names cannot be deleted.
	void followsServiceRenameAndRefusesDelete();
	/// While a run uses the scene, nothing can be edited.
	void ignoresActionsWhileRunUsesScene();
};

void TestTransferConnectionPanel::showsNothingWithoutScene() {
	TransferConnectionPanel panel;
	QCOMPARE(panel.listWidget()->count(), 0);
	QVERIFY(!panel.addButton()->isEnabled());
	QVERIFY(!panel.deleteButton()->isEnabled());
	QVERIFY(!panel.caseMaxWaitEdit()->isEnabled());
	QVERIFY(!panel.fromServiceCombo()->isEnabled());
	QVERIFY(!panel.maxWaitEdit()->isEnabled());
	SceneDocument document;
	panel.setDocument(&document);
	panel.addConnection();
	panel.deleteConnection();
	panel.commitCaseMaxWait();
	panel.commitMaxWait();
	panel.commitPendingEditors();
	QCOMPARE(document.revision(), quint64(0));
}

void TestTransferConnectionPanel::listsAndShowsConnections() {
	TransferFixture f;
	QCOMPARE(items(f.panel.listWidget()), QStringList({"change: onward waits for feeder at B, up to 180 s"}));
	QCOMPARE(f.panel.listWidget()->currentRow(), 0);
	QCOMPARE(f.panel.caseMaxWaitEdit()->value(), kDefaultConnectionHoldMaxSeconds);
	QCOMPARE(f.panel.fromServiceCombo()->currentData().toString(), "feeder");
	QCOMPARE(f.panel.toServiceCombo()->currentData().toString(), "onward");
	QCOMPARE(f.panel.stationCombo()->currentData().toString(), "B");
	QVERIFY(!f.panel.ownMaxWaitCheck()->isChecked());
	QCOMPARE(f.panel.maxWaitEdit()->value(), kDefaultConnectionHoldMaxSeconds);
	QVERIFY(!f.panel.maxWaitEdit()->isEnabled());
	QCOMPARE(f.panel.occurrencesEdit()->text(), "");
	QCOMPARE(f.panel.offsetEdit()->value(), 0);
	QVERIFY(f.panel.emptyStateLabel()->isHidden());
}

void TestTransferConnectionPanel::editsTheCaseTime() {
	TransferFixture f;
	EditHistory history(f.document, f.selection, f.panel);
	const quint64 revision = f.document.revision();
	f.panel.caseMaxWaitEdit()->setValue(240);
	f.panel.commitCaseMaxWait();
	QCOMPARE(f.document.model().settings.connectionHoldMaxSeconds, 240);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Change max transfer connection time");
	QCOMPARE(f.panel.maxWaitEdit()->value(), 240);
	QCOMPARE(items(f.panel.listWidget()), QStringList({"change: onward waits for feeder at B, up to 240 s"}));
	// The same value again is no edit.
	f.panel.commitCaseMaxWait();
	QCOMPARE(f.document.revision(), revision + 1);
	QVERIFY(history.undo());
	QCOMPARE(f.document.model().settings.connectionHoldMaxSeconds, kDefaultConnectionHoldMaxSeconds);
	QCOMPARE(f.panel.caseMaxWaitEdit()->value(), kDefaultConnectionHoldMaxSeconds);
	// A change made elsewhere shows at once.
	f.document.edit(SceneDocument::CaseSettings, "Edit case settings", [](SceneModel& model) { model.settings.connectionHoldMaxSeconds = 90; });
	QCOMPARE(f.panel.caseMaxWaitEdit()->value(), 90);
	QCOMPARE(f.panel.maxWaitEdit()->value(), 90);
}

void TestTransferConnectionPanel::editsFieldsAsOneUndoableEditEach() {
	TransferFixture f;
	EditHistory history(f.document, f.selection, f.panel);
	// The own max wait starts at the case time and can then be edited.
	f.panel.ownMaxWaitCheck()->setChecked(true);
	QVERIFY(f.connections()[0].hasMaxWait);
	QCOMPARE(f.connections()[0].maxWaitSeconds, kDefaultConnectionHoldMaxSeconds);
	QVERIFY(f.panel.maxWaitEdit()->isEnabled());
	QCOMPARE(f.document.lastChangeLabel(), "Change transfer max wait");
	f.panel.maxWaitEdit()->setValue(300);
	f.panel.commitMaxWait();
	QCOMPARE(f.connections()[0].maxWaitSeconds, 300);
	QCOMPARE(items(f.panel.listWidget()), QStringList({"change: onward waits for feeder at B, up to 300 s"}));
	// It no longer follows the case time.
	f.panel.caseMaxWaitEdit()->setValue(60);
	f.panel.commitCaseMaxWait();
	QCOMPARE(f.panel.maxWaitEdit()->value(), 300);
	QVERIFY(history.undo());
	QVERIFY(history.undo());
	QCOMPARE(f.connections()[0].maxWaitSeconds, kDefaultConnectionHoldMaxSeconds);
	QCOMPARE(f.panel.maxWaitEdit()->value(), kDefaultConnectionHoldMaxSeconds);
	QVERIFY(history.redo());
	QCOMPARE(f.panel.maxWaitEdit()->value(), 300);

	f.panel.occurrencesEdit()->setText("1, 3");
	f.panel.commitOccurrences();
	QCOMPARE(f.connections()[0].occurrences, std::vector<int>({1, 3}));
	QCOMPARE(f.document.lastChangeLabel(), "Change transfer occurrences");
	QCOMPARE(items(f.panel.listWidget()), QStringList({"change: onward waits for feeder at B, up to 300 s (occurrences 1, 3)"}));
	// Text that is not a list of numbers is refused and shows the stored occurrences again.
	const quint64 revision = f.document.revision();
	f.panel.occurrencesEdit()->setText("1, x");
	f.panel.commitOccurrences();
	QCOMPARE(f.document.revision(), revision);
	QCOMPARE(f.panel.occurrencesEdit()->text(), "1, 3");
	QCOMPARE(f.status.size(), 1);
	f.panel.offsetEdit()->setValue(-1);
	f.panel.commitOffset();
	QCOMPARE(f.connections()[0].occurrenceOffset, -1);
	QCOMPARE(f.document.lastChangeLabel(), "Change transfer offset");

	f.panel.fromServiceCombo()->setCurrentIndex(1);
	QCOMPARE(f.connections()[0].fromServiceId, "onward");
	QCOMPARE(f.document.lastChangeLabel(), "Change feeder service");
	f.panel.toServiceCombo()->setCurrentIndex(0);
	QCOMPARE(f.connections()[0].toServiceId, "feeder");
	QCOMPARE(f.document.lastChangeLabel(), "Change connecting service");
	f.panel.stationCombo()->setCurrentIndex(0);
	QCOMPARE(f.connections()[0].stationId, "A");
	QCOMPARE(f.document.lastChangeLabel(), "Change transfer station");
	QVERIFY(history.undo());
	QCOMPARE(f.connections()[0].stationId, "B");
	// Unchecking the own max wait returns to the case time.
	f.panel.ownMaxWaitCheck()->setChecked(false);
	QVERIFY(!f.connections()[0].hasMaxWait);
	QCOMPARE(f.connections()[0].maxWaitSeconds, 0);
	QCOMPARE(f.panel.maxWaitEdit()->value(), kDefaultConnectionHoldMaxSeconds);
}

void TestTransferConnectionPanel::addsAndDeletes() {
	TransferFixture f;
	f.panel.addConnection();
	QCOMPARE(f.connections().size(), std::size_t{2});
	QCOMPARE(f.connections()[1].id, "transfer");
	QCOMPARE(f.connections()[1].fromServiceId, "feeder");
	QCOMPARE(f.connections()[1].toServiceId, "onward");
	QCOMPARE(f.connections()[1].stationId, "B");
	QVERIFY(!f.connections()[1].hasMaxWait);
	QCOMPARE(f.panel.listWidget()->currentRow(), 1);
	QCOMPARE(f.document.lastChangeLabel(), "Add transfer connection");
	f.panel.addConnection();
	QCOMPARE(f.connections()[2].id, "transfer_2");
	f.panel.deleteConnection();
	f.panel.listWidget()->setCurrentRow(1);
	f.panel.deleteConnection();
	f.panel.listWidget()->setCurrentRow(0);
	f.panel.deleteConnection();
	QVERIFY(f.connections().empty());
	QCOMPARE(f.status,
		QStringList({"Deleted transfer connection 'transfer_2'. Undo restores it.", "Deleted transfer connection 'transfer'. Undo restores it.",
			"Deleted transfer connection 'change'. Undo restores it."}));
	QVERIFY(!f.panel.emptyStateLabel()->isHidden());
	QVERIFY(f.panel.emptyStateLabel()->text().startsWith("No train waits for another."));
	QVERIFY(f.panel.caseMaxWaitEdit()->isEnabled());
}

void TestTransferConnectionPanel::addsOnlyWithTwoServices() {
	SceneModel scene = transferScene();
	scene.services.pop_back();
	scene.transferConnections.clear();
	SceneDocument document;
	TransferConnectionPanel panel;
	panel.setDocument(&document);
	document.replace(scene, false);
	QVERIFY(!panel.addButton()->isEnabled());
	panel.addConnection();
	QVERIFY(document.model().transferConnections.empty());
	QVERIFY(!document.isDirty());
	QCOMPARE(panel.emptyStateLabel()->text(), "No train waits for another. A transfer connection needs two services.");
	panel.hide();
}

void TestTransferConnectionPanel::followsServiceRenameAndRefusesDelete() {
	TransferFixture f;
	f.services.listWidget()->setCurrentRow(0);
	f.services.idEdit()->setText("feeder-renamed");
	f.services.commitIdEdit();
	QCOMPARE(f.connections()[0].fromServiceId, "feeder-renamed");
	QCOMPARE(f.panel.fromServiceCombo()->currentData().toString(), "feeder-renamed");
	QCOMPARE(items(f.panel.listWidget()), QStringList({"change: onward waits for feeder-renamed at B, up to 180 s"}));
	// A service that a connection names cannot be deleted until the connection is removed or changed.
	f.services.listWidget()->setCurrentRow(1);
	f.services.deleteService();
	QCOMPARE(f.document.model().services.size(), std::size_t{2});
	QCOMPARE(f.prompts.errorCount, 1);
	QVERIFY2(f.prompts.errorMessage.contains("transfer connection 'change'"), qPrintable(f.prompts.errorMessage));
}

void TestTransferConnectionPanel::ignoresActionsWhileRunUsesScene() {
	TransferFixture f;
	f.document.markSaved();
	f.document.setEditable(false);
	f.panel.refresh();
	QVERIFY(!f.panel.listWidget()->isEnabled());
	QVERIFY(!f.panel.addButton()->isEnabled());
	QVERIFY(!f.panel.deleteButton()->isEnabled());
	QVERIFY(!f.panel.caseMaxWaitEdit()->isEnabled());
	QVERIFY(!f.panel.fromServiceCombo()->isEnabled());
	QVERIFY(!f.panel.ownMaxWaitCheck()->isEnabled());
	f.panel.commitFromService(1);
	f.panel.commitOwnMaxWait(true);
	f.panel.caseMaxWaitEdit()->setValue(60);
	f.panel.commitCaseMaxWait();
	f.panel.addConnection();
	f.panel.deleteConnection();
	QVERIFY(!f.document.isDirty());
	QCOMPARE(f.connections().size(), std::size_t{1});
}

QTEST_MAIN(TestTransferConnectionPanel)
#include "test_editor_transferconnection.moc"
