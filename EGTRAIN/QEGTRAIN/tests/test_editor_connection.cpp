#include "editors/ServiceConnectionPanel.h"
#include "editors/ServiceConnectionSettingsPanel.h"
#include "editors/ServicePanel.h"
#include "scene/SceneHistory.h"
#include "support/FakePrompts.h"
#include "support/EditHistory.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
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

// A connection panel with the general settings at its top, as the Services dock has it, and a service panel on one document
// that shows connectionScene().
struct ConnectionFixture {
	SceneDocument document;
	ServiceConnectionPanel panel;
	ServiceConnectionSettingsPanel* settings = new ServiceConnectionSettingsPanel(&panel);
	ServicePanel services;
	FakePrompts prompts;
	RunSelection selection;
	QStringList status;

	ConnectionFixture() {
		panel.setSettingsWidget(settings);
		settings->setDocument(&document);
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
	/// The optional part is one Undo step, and zero removes the key.
	void editsPartsWithUndo();
	/// Covers splits and joins with their separate defaults and a shared maximum override.
	void showsSplitAndJoinSummaries_data();
	/// Shows front-first component summaries in both editor panels.
	void showsSplitAndJoinSummaries();
	void addsAndDeletes();
	void followsServiceRenameAndRefusesDelete();
	void ignoresActionsWhileRunUsesScene();
	/// The least turnaround, coupling and decoupling times of the case at the top of the tab.
	void editsGeneralConnectionTimes();
	/// A stored time outside the range of its field stays stored while the user edits another field.
	void keepsUntouchedConnectionTimes();
	/// Tab reaches the general times first, then the list and the fields of the selected connection.
	void tabsFromGeneralTimesToConnections();
};

void TestServiceConnectionPanel::showsNothingWithoutScene() {
	ServiceConnectionPanel panel;
	QCOMPARE(panel.listWidget()->count(), 0);
	QVERIFY(!panel.addButton()->isEnabled());
	QVERIFY(!panel.deleteButton()->isEnabled());
	QVERIFY(!panel.fromServiceCombo()->isEnabled());
	QVERIFY(!panel.turnaroundEdit()->isEnabled());
	QVERIFY(!panel.partEdit()->isEnabled());
	SceneDocument document;
	panel.setDocument(&document);
	panel.addConnection();
	panel.deleteConnection();
	panel.commitTurnaround();
	panel.commitPart();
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
	QCOMPARE(f.panel.partEdit()->value(), 0);
	QCOMPARE(f.panel.partEdit()->text(), "None");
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

void TestServiceConnectionPanel::editsPartsWithUndo() {
	ConnectionFixture f;
	EditHistory history(f.document, f.selection, f.panel);
	const quint64 revision = f.document.revision();
	f.panel.partEdit()->setValue(2);
	f.panel.commitPart();
	QVERIFY(f.connections()[0].hasPart);
	QCOMPARE(f.connections()[0].part, 2);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Change connection part");
	QVERIFY(history.undo());
	QVERIFY(!f.connections()[0].hasPart);
	QCOMPARE(f.panel.partEdit()->value(), 0);
	QVERIFY(history.redo());
	QCOMPARE(f.panel.partEdit()->value(), 2);
	f.panel.partEdit()->setValue(0);
	f.panel.commitPart();
	QVERIFY(!f.connections()[0].hasPart);
	QCOMPARE(f.connections()[0].part, 0);
	QVERIFY(history.undo());
	QVERIFY(f.connections()[0].hasPart);
	QCOMPARE(f.panel.partEdit()->value(), 2);
	f.document.edit(SceneDocument::Services, "Set invalid part", [](SceneModel& model) {
		model.rollingStockConnections[0].part = -1;
	});
	QCOMPARE(f.panel.partEdit()->value(), 0);
	f.panel.commitPart();
	QVERIFY(!f.connections()[0].hasPart);
}

void TestServiceConnectionPanel::showsSplitAndJoinSummaries_data() {
	QTest::addColumn<bool>("join");
	QTest::newRow("split") << false;
	QTest::newRow("join") << true;
}

void TestServiceConnectionPanel::showsSplitAndJoinSummaries() {
	QFETCH(bool, join);
	ConnectionFixture f;
	SceneModel scene = connectionScene();
	scene.services[1].stops = {stop(join ? "C" : "B"), stop(join ? "B" : "C")};
	scene.services[2].stops = {stop("B"), stop("A")};
	scene.rollingStockConnections = {{"part-2", "up", join ? "late" : "down", "B"}, {"part-1", join ? "down" : "up", "late", "B"}};
	scene.rollingStockConnections[0].hasPart = true;
	scene.rollingStockConnections[0].part = 2;
	scene.rollingStockConnections[1].hasPart = true;
	scene.rollingStockConnections[1].part = 1;
	f.document.replace(scene, false);
	const int seconds = join ? kDefaultJoinSeconds : kDefaultSplitSeconds;
	QCOMPARE(f.panel.partEdit()->value(), 2);
	QCOMPARE(f.panel.turnaroundEdit()->value(), seconds);
	f.document.edit(SceneDocument::Services, "Override part time", [](SceneModel& edited) {
		edited.rollingStockConnections[1].hasMinTurnaround = true;
		edited.rollingStockConnections[1].minTurnaroundSeconds = 480;
	});
	QCOMPARE(items(f.panel.listWidget()), join ? QStringList({"part-2: up couples into late at B, 480 s (part 2)", "part-1: down couples into late at B, 480 s (part 1)"}) : QStringList({"part-2: up decouples into down at B, 480 s (part 2)", "part-1: up decouples into late at B, 480 s (part 1)"}));
	// The editable time belongs to this connection; the summary gives the component maximum.
	QCOMPARE(f.panel.turnaroundEdit()->value(), seconds);
	f.panel.ownTurnaroundCheck()->setChecked(true);
	QCOMPARE(f.connections()[0].minTurnaroundSeconds, seconds);
	f.services.listWidget()->setCurrentRow(0);
	QCOMPARE(f.services.rollingStockLabel()->text(), join ? QStringLiteral("Couples with down into late at B (480 s)") : QStringLiteral("Decouples into late, down at B (480 s)"));
	f.services.listWidget()->setCurrentRow(2);
	QCOMPARE(f.services.rollingStockLabel()->text(), join ? QStringLiteral("Coupled from down, up at B (480 s)") : QStringLiteral("Decoupled from up at B (480 s)"));
	f.document.edit(SceneDocument::CaseSettings, "Change split and join defaults", [](SceneModel& edited) {
		edited.settings.defaultSplitSeconds = 600;
		edited.settings.defaultJoinSeconds = 660;
	});
	f.panel.ownTurnaroundCheck()->setChecked(false);
	QCOMPARE(f.panel.turnaroundEdit()->value(), join ? 660 : 600);
	QVERIFY(f.panel.listWidget()->item(0)->text().contains(join ? "660 s" : "600 s"));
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
	QVERIFY(!f.panel.partEdit()->isEnabled());
	f.panel.commitFromService(2);
	f.panel.commitOwnTurnaround(true);
	f.panel.partEdit()->setValue(2);
	f.panel.commitPart();
	f.panel.addConnection();
	f.panel.deleteConnection();
	QVERIFY(!f.document.isDirty());
	QCOMPARE(f.connections().size(), std::size_t{1});
}

// The group at the top of the tab shows the least times of the case with their defaults. Each edit is one Undo step that the
// list of connections follows, and an edit of one time leaves the others.
void TestServiceConnectionPanel::editsGeneralConnectionTimes() {
	ServiceConnectionSettingsPanel empty;
	for (const QSpinBox* field : {empty.turnaroundSecondsEdit(), empty.couplingSecondsEdit(), empty.decouplingSecondsEdit()})
		QVERIFY(!field->isEnabled());
	ConnectionFixture f;
	const auto* group = f.settings->findChild<QGroupBox*>("connectionSettingsGroup");
	if (group == nullptr)
		QFAIL("the tab has no group of general settings");
	QCOMPARE(group->title(), "General rolling stock connection settings");
	// The group comes first in the tab, above the list of connections.
	QCOMPARE(f.panel.layout()->indexOf(f.settings), 0);
	const auto* form = qobject_cast<QFormLayout*>(group->layout());
	if (form == nullptr)
		QFAIL("the group has no form");
	const auto labelOf = [form](QWidget* field) {
		const auto* label = qobject_cast<QLabel*>(form->labelForField(field));
		return label ? label->text() : QString();
	};
	QCOMPARE(labelOf(f.settings->turnaroundSecondsEdit()), "Minimum turnaround time (s)");
	QCOMPARE(labelOf(f.settings->couplingSecondsEdit()), "Minimum coupling time (s)");
	QCOMPARE(labelOf(f.settings->decouplingSecondsEdit()), "Minimum decoupling time (s)");
	QCOMPARE(f.settings->turnaroundSecondsEdit()->value(), kDefaultTurnaroundSeconds);
	QCOMPARE(f.settings->couplingSecondsEdit()->value(), kDefaultJoinSeconds);
	QCOMPARE(f.settings->decouplingSecondsEdit()->value(), kDefaultSplitSeconds);
	for (const QSpinBox* field : {f.settings->turnaroundSecondsEdit(), f.settings->couplingSecondsEdit(), f.settings->decouplingSecondsEdit()}) {
		QVERIFY(field->isEnabled());
		QCOMPARE(field->minimum(), 0);
		QCOMPARE(field->maximum(), kMaxTurnaroundSeconds);
	}
	// The connection panel says coupling and decoupling.
	QVERIFY(f.panel.ownTurnaroundCheck()->toolTip().contains("coupling or decoupling"));
	QVERIFY(f.panel.partEdit()->toolTip().contains("coupling or decoupling"));

	EditHistory history(f.document, f.selection, *f.settings);
	const quint64 revision = f.document.revision();
	f.settings->turnaroundSecondsEdit()->setValue(300);
	QCOMPARE(f.document.model().settings.defaultTurnaroundSeconds, 300);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Edit case settings");
	// The connection without a time of its own shows the new default.
	QCOMPARE(items(f.panel.listWidget()), QStringList({"turn: up continues as down at B, 300 s"}));
	f.settings->decouplingSecondsEdit()->setValue(240);
	f.settings->couplingSecondsEdit()->setValue(600);
	QCOMPARE(f.document.revision(), revision + 3);
	QCOMPARE(f.document.model().settings.defaultSplitSeconds, 240);
	QCOMPARE(f.document.model().settings.defaultJoinSeconds, 600);
	QCOMPARE(f.document.model().settings.defaultTurnaroundSeconds, 300);
	QVERIFY(history.undo());
	QCOMPARE(f.settings->couplingSecondsEdit()->value(), kDefaultJoinSeconds);
	QCOMPARE(f.settings->decouplingSecondsEdit()->value(), 240);
	QVERIFY(history.undo());
	QCOMPARE(f.settings->decouplingSecondsEdit()->value(), kDefaultSplitSeconds);
	QVERIFY(history.redo());
	QCOMPARE(f.settings->decouplingSecondsEdit()->value(), 240);
	QVERIFY(history.redo());
	QCOMPARE(f.settings->couplingSecondsEdit()->value(), 600);
	QCOMPARE(f.document.model().settings.defaultTurnaroundSeconds, 300);
}

void TestServiceConnectionPanel::keepsUntouchedConnectionTimes() {
	SceneModel invalid = connectionScene();
	invalid.settings.defaultSplitSeconds = -1;
	invalid.settings.defaultJoinSeconds = kMaxTurnaroundSeconds + 1;
	ConnectionFixture f;
	f.document.replace(invalid, false);
	// The stored times show at the nearest limit, and committing the fields stores nothing.
	QCOMPARE(f.settings->decouplingSecondsEdit()->value(), 0);
	QCOMPARE(f.settings->couplingSecondsEdit()->value(), kMaxTurnaroundSeconds);
	const quint64 revision = f.document.revision();
	f.settings->commitPendingEditors();
	QCOMPARE(f.document.revision(), revision);
	f.settings->turnaroundSecondsEdit()->setValue(300);
	QCOMPARE(f.document.model().settings.defaultTurnaroundSeconds, 300);
	QCOMPARE(f.document.model().settings.defaultSplitSeconds, -1);
	QCOMPARE(f.document.model().settings.defaultJoinSeconds, kMaxTurnaroundSeconds + 1);
}

void TestServiceConnectionPanel::tabsFromGeneralTimesToConnections() {
	// The panel sits between other widgets, as in the Services dock, so that the order shows where the settings come.
	QWidget window;
	auto* before = new QLineEdit(&window);
	before->setObjectName("before");
	auto* panel = new ServiceConnectionPanel(&window);
	auto* settings = new ServiceConnectionSettingsPanel(panel);
	panel->setSettingsWidget(settings);
	auto* after = new QLineEdit(&window);
	after->setObjectName("after");
	const QStringList fields{"before", "connectionTurnaroundSecondsEdit", "connectionCouplingSecondsEdit",
		"connectionDecouplingSecondsEdit", "serviceConnectionListWidget", "serviceConnectionAddButton",
		"serviceConnectionDeleteButton", "serviceConnectionFromCombo", "serviceConnectionToCombo", "serviceConnectionStationCombo",
		"serviceConnectionOwnTurnaroundCheck", "serviceConnectionTurnaroundSpin", "serviceConnectionPartSpin",
		"serviceConnectionOccurrencesEdit", "serviceConnectionOffsetSpin", "after"};
	// The order in which Tab moves through the fields, from the widget before the panel.
	QStringList order;
	QWidget* widget = before;
	do {
		if (fields.contains(widget->objectName()))
			order << widget->objectName();
		widget = widget->nextInFocusChain();
	} while (widget != before);
	QCOMPARE(order, fields);
}

QTEST_MAIN(TestServiceConnectionPanel)
#include "test_editor_connection.moc"
