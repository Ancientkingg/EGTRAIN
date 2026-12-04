#include "editors/ServiceConnectionPanel.h"
#include "editors/ServicePanel.h"
#include "scene/SceneHistory.h"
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

// Services up (A to B), down (B to A) and late (A to C), at the stations A, B and C. Up continues as down at B with the default
// turnaround.
static SceneModel connectionScene() {
	SceneModel scene;
	scene.name = "Connections";
	scene.stations = {station("A"), station("B"), station("C")};
	scene.services = {service("up", {stop("A"), stop("B")}), service("down", {stop("B"), stop("A")}), service("late", {stop("A"), stop("C")})};
	scene.rollingStockConnections = {{"turn", "up", "down", "B"}};
	return scene;
}

static QStringList items(const QListWidget* list) {
	QStringList result;
	for (int row = 0; row < list->count(); ++row)
		result << list->item(row)->text();
	return result;
}

// A connection panel and a service panel on one document that shows connectionScene().
struct ConnectionFixture {
	SceneDocument document;
	ServiceConnectionPanel panel;
	ServicePanel services;
	FakePrompts prompts;
	RunSelection selection;
	QStringList status;

	ConnectionFixture() {
		panel.setPrompts(&prompts);
		panel.setDocument(&document);
		services.setPrompts(&prompts);
		services.setRunSelection(&selection);
		services.setDocument(&document);
		document.replace(connectionScene(), false);
		QObject::connect(&panel, &ServiceConnectionPanel::statusMessage, &panel, [this](const QString& text, int) { status << text; });
	}

	// The panels are hidden while the fixture is whole, as in the other editor tests.
	~ConnectionFixture() {
		panel.hide();
		services.hide();
	}

	const std::vector<SceneRollingStockConnection>& connections() const { return document.model().rollingStockConnections; }
};

class TestServiceConnectionPanel : public QObject {
	Q_OBJECT

private slots:
	void showsNothingWithoutScene();
	void listsAndShowsConnections();
	void editsFieldsAsOneUndoableEditEach();
	void addsAndDeletes();
	void followsServiceRenameAndRefusesDelete();
	void ignoresActionsWhileRunUsesScene();
};

void TestServiceConnectionPanel::showsNothingWithoutScene() {
	ServiceConnectionPanel panel;
	QCOMPARE(panel.listWidget()->count(), 0);
	QVERIFY(!panel.addButton()->isEnabled());
	QVERIFY(!panel.deleteButton()->isEnabled());
	QVERIFY(!panel.fromServiceCombo()->isEnabled());
	QVERIFY(!panel.turnaroundEdit()->isEnabled());
	SceneDocument document;
	panel.setDocument(&document);
	panel.addConnection();
	panel.deleteConnection();
	panel.commitTurnaround();
	panel.commitPendingEditors();
	QCOMPARE(document.revision(), quint64(0));
}

void TestServiceConnectionPanel::listsAndShowsConnections() {
	ConnectionFixture f;
	QCOMPARE(items(f.panel.listWidget()), QStringList({"turn: up continues as down at B, 420 s"}));
	QCOMPARE(f.panel.listWidget()->currentRow(), 0);
	QCOMPARE(f.panel.fromServiceCombo()->currentData().toString(), "up");
	QCOMPARE(f.panel.toServiceCombo()->currentData().toString(), "down");
	QCOMPARE(f.panel.stationCombo()->currentData().toString(), "B");
	// Without a turnaround of its own the connection shows the default, which it cannot edit.
	QVERIFY(!f.panel.ownTurnaroundCheck()->isChecked());
	QCOMPARE(f.panel.turnaroundEdit()->value(), kDefaultTurnaroundSeconds);
	QVERIFY(!f.panel.turnaroundEdit()->isEnabled());
	QCOMPARE(f.panel.occurrencesEdit()->text(), "");
	QCOMPARE(f.panel.offsetEdit()->value(), 0);
	QVERIFY(f.panel.emptyStateLabel()->isHidden());
	// The default of the case settings, edited elsewhere, shows at once.
	f.document.edit(SceneDocument::CaseSettings, "Edit case settings", [](SceneModel& model) { model.settings.defaultTurnaroundSeconds = 300; });
	QCOMPARE(f.panel.turnaroundEdit()->value(), 300);
	QCOMPARE(items(f.panel.listWidget()), QStringList({"turn: up continues as down at B, 300 s"}));
	// The service panel tells what the train of the selected service continues as.
	f.services.listWidget()->setCurrentRow(0);
	QCOMPARE(f.services.rollingStockLabel()->text(), "Continues as down at B (300 s)");
	f.services.listWidget()->setCurrentRow(1);
	QCOMPARE(f.services.rollingStockLabel()->text(), "Formed from up at B (300 s)");
	f.services.listWidget()->setCurrentRow(2);
	QCOMPARE(f.services.rollingStockLabel()->text(), "Runs on its own");
}

void TestServiceConnectionPanel::editsFieldsAsOneUndoableEditEach() {
	ConnectionFixture f;
	SceneHistory history;
	history.reset(f.document.model());
	f.panel.ownTurnaroundCheck()->setChecked(true);
	QVERIFY(f.connections()[0].hasMinTurnaround);
	QCOMPARE(f.connections()[0].minTurnaroundSeconds, kDefaultTurnaroundSeconds);
	QVERIFY(f.panel.turnaroundEdit()->isEnabled());
	history.record(f.document.model());
	f.panel.turnaroundEdit()->setValue(600);
	f.panel.commitTurnaround();
	QCOMPARE(f.connections()[0].minTurnaroundSeconds, 600);
	QCOMPARE(f.document.lastChangeLabel(), "Change connection turnaround");
	history.record(f.document.model());
	QCOMPARE(history.undoCount(), std::size_t{2});
	const SceneHistoryEntry* undone = history.undo();
	QVERIFY(undone);
	f.document.restore(*undone->scene, true);
	f.panel.refresh();
	QCOMPARE(f.connections()[0].minTurnaroundSeconds, kDefaultTurnaroundSeconds);
	QCOMPARE(f.panel.turnaroundEdit()->value(), kDefaultTurnaroundSeconds);
	const SceneHistoryEntry* redone = history.redo();
	QVERIFY(redone);
	f.document.restore(*redone->scene, true);
	f.panel.refresh();
	QCOMPARE(f.panel.turnaroundEdit()->value(), 600);

	f.panel.occurrencesEdit()->setText("1, 3");
	f.panel.commitOccurrences();
	QCOMPARE(f.connections()[0].occurrences, std::vector<int>({1, 3}));
	QCOMPARE(f.document.lastChangeLabel(), "Change connection occurrences");
	QCOMPARE(items(f.panel.listWidget()), QStringList({"turn: up continues as down at B, 600 s (occurrences 1, 3)"}));
	// Text that is not a list of numbers is refused and shows the stored occurrences again.
	const quint64 revision = f.document.revision();
	f.panel.occurrencesEdit()->setText("1, x");
	f.panel.commitOccurrences();
	QCOMPARE(f.document.revision(), revision);
	QCOMPARE(f.panel.occurrencesEdit()->text(), "1, 3");
	QCOMPARE(f.status.size(), 1);
	f.panel.offsetEdit()->setValue(1);
	f.panel.commitOffset();
	QCOMPARE(f.connections()[0].occurrenceOffset, 1);

	// Another arriving service brings its last stop as the station.
	f.panel.fromServiceCombo()->setCurrentIndex(2);
	QCOMPARE(f.connections()[0].fromServiceId, "late");
	QCOMPARE(f.connections()[0].stationId, "C");
	QCOMPARE(f.document.lastChangeLabel(), "Change arriving service");
	f.panel.toServiceCombo()->setCurrentIndex(0);
	QCOMPARE(f.connections()[0].toServiceId, "up");
	f.panel.stationCombo()->setCurrentIndex(0);
	QCOMPARE(f.connections()[0].stationId, "A");
	// Unchecking the own turnaround returns to the default.
	f.panel.ownTurnaroundCheck()->setChecked(false);
	QVERIFY(!f.connections()[0].hasMinTurnaround);
	QCOMPARE(f.connections()[0].minTurnaroundSeconds, 0);
}

void TestServiceConnectionPanel::addsAndDeletes() {
	ConnectionFixture f;
	f.panel.addConnection();
	QCOMPARE(f.connections().size(), std::size_t{2});
	QCOMPARE(f.connections()[1].id, "turn_2");
	QCOMPARE(f.connections()[1].fromServiceId, "up");
	QCOMPARE(f.connections()[1].toServiceId, "down");
	QCOMPARE(f.connections()[1].stationId, "B");
	QCOMPARE(f.panel.listWidget()->currentRow(), 1);
	QCOMPARE(f.document.lastChangeLabel(), "Add rolling stock connection");
	f.panel.deleteConnection();
	f.panel.listWidget()->setCurrentRow(0);
	f.panel.deleteConnection();
	QVERIFY(f.connections().empty());
	QCOMPARE(f.status, QStringList({"Deleted rolling stock connection 'turn_2'. Undo restores it.", "Deleted rolling stock connection 'turn'. Undo restores it."}));
	QVERIFY(!f.panel.emptyStateLabel()->isHidden());
	QVERIFY(f.panel.emptyStateLabel()->text().startsWith("No train continues as another service."));
}

void TestServiceConnectionPanel::followsServiceRenameAndRefusesDelete() {
	ConnectionFixture f;
	f.services.listWidget()->setCurrentRow(0);
	f.services.idEdit()->setText("up-renamed");
	f.services.commitIdEdit();
	QCOMPARE(f.connections()[0].fromServiceId, "up-renamed");
	QCOMPARE(f.panel.fromServiceCombo()->currentData().toString(), "up-renamed");
	QCOMPARE(items(f.panel.listWidget()), QStringList({"turn: up-renamed continues as down at B, 420 s"}));
	// A service that a connection names cannot be deleted until the connection is removed or changed.
	f.services.listWidget()->setCurrentRow(1);
	f.services.deleteService();
	QCOMPARE(f.document.model().services.size(), std::size_t{3});
	QCOMPARE(f.prompts.errorCount, 1);
	QVERIFY2(f.prompts.errorMessage.contains("rolling stock connection 'turn'"), qPrintable(f.prompts.errorMessage));
}

void TestServiceConnectionPanel::ignoresActionsWhileRunUsesScene() {
	ConnectionFixture f;
	f.document.markSaved();
	f.document.setEditable(false);
	f.panel.refresh();
	QVERIFY(!f.panel.listWidget()->isEnabled());
	QVERIFY(!f.panel.addButton()->isEnabled());
	QVERIFY(!f.panel.deleteButton()->isEnabled());
	QVERIFY(!f.panel.fromServiceCombo()->isEnabled());
	QVERIFY(!f.panel.occurrencesEdit()->isEnabled());
	f.panel.commitFromService(2);
	f.panel.commitOwnTurnaround(true);
	f.panel.addConnection();
	f.panel.deleteConnection();
	QVERIFY(!f.document.isDirty());
	QCOMPARE(f.connections().size(), std::size_t{1});
}

QTEST_MAIN(TestServiceConnectionPanel)
#include "test_editor_connection.moc"
