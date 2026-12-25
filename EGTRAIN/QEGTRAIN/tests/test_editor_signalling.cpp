#include "app/DispatchController.h"
#include "editors/InfrastructurePanel.h"
#include "editors/NetworkSignallingPanel.h"
#include "editors/VirtualCouplingPanel.h"
#include "editors/infrastructure/BlockRouteFacets.h"
#include "editors/infrastructure/SignalFacets.h"
#include "editors/infrastructure/StationFacets.h"
#include "editors/infrastructure/TopologyFacets.h"
#include "scene/SceneReferences.h"
#include "scene/SceneValidator.h"
#include "scene/SignallingLevel.h"
#include "scene/SignallingLevelNames.h"
#include "simulation/InitialParameters.h"
#include "simulation/RollingStock.h"
#include "simulation/SimulationRun.h"
#include "support/EditHistory.h"
#include "support/FakePrompts.h"

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScopeGuard>
#include <QStandardItemModel>
#include <QString>
#include <QStringList>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QVBoxLayout>

#include <algorithm>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

static SceneNode node(const char* id, const char* trackId, double xKm) {
	SceneNode result;
	result.id = id;
	result.trackId = trackId;
	result.xKm = xKm;
	return result;
}

static SceneArc arc(const char* id, const char* trackId, const char* from, const char* to) {
	SceneArc result;
	result.id = id;
	result.trackId = trackId;
	result.fromNodeId = from;
	result.toNodeId = to;
	result.speedLimitMs = 20.0;
	return result;
}

static SceneBlock block(const char* id, const char* trackId, double lengthKm) {
	SceneBlock result;
	result.id = id;
	result.trackId = trackId;
	result.lengthKm = lengthKm;
	return result;
}

static SceneSignallingArea area(const char* id, double startKm, double endKm, int level, const char* trackId = "") {
	SceneSignallingArea result;
	result.id = id;
	result.startKm = startKm;
	result.endKm = endKm;
	result.level = level;
	result.trackId = trackId;
	return result;
}

// Two tracks: the first with blocks from 0 to 1 and from 1 to 2 km, the second with one block from 0 to 0.5 km. The network
// runs from 0 to 2 km. One route runs over the first track. The areas are given by each test.
static SceneModel networkScene(std::vector<SceneSignallingArea> areas) {
	SceneModel scene;
	scene.name = "Signalling";
	scene.tracks = {{"track-a"}, {"track-b"}};
	scene.nodes = {node("node-a0", "track-a", 0.0), node("node-a1", "track-a", 1.0), node("node-a2", "track-a", 2.0),
		node("node-b0", "track-b", 0.0), node("node-b1", "track-b", 0.5)};
	scene.arcs = {arc("arc-a1", "track-a", "node-a0", "node-a1"), arc("arc-a2", "track-a", "node-a1", "node-a2"),
		arc("arc-b1", "track-b", "node-b0", "node-b1")};
	scene.blocks = {block("block-a1", "track-a", 1.0), block("block-a2", "track-a", 1.0), block("block-b1", "track-b", 0.5)};
	SceneRoute route;
	route.id = "route-a";
	route.blocks = {"block-a1", "block-a2"};
	scene.routes = {route};
	scene.signallingAreas = std::move(areas);
	return scene;
}

// An infrastructure panel that offers the kinds `keys`, with the facets of the window.
static std::unique_ptr<InfrastructurePanel> restrictedPanel(const QStringList& keys) {
	auto panel = std::make_unique<InfrastructurePanel>(keys);
	for (const auto makeFacets : {makeTopologyFacets, makeBlockRouteFacets, makeStationFacets, makeSignalFacets})
		for (std::unique_ptr<InfrastructureFacet>& facet : makeFacets())
			panel->setFacet(std::move(facet));
	return panel;
}

// The text of the first column of each row of a table.
static QStringList firstColumn(const QTableWidget* table) {
	QStringList ids;
	for (int row = 0; row < table->rowCount(); ++row)
		ids << table->item(row, 0)->text();
	return ids;
}

// The network system panel and a panel of the signalling areas on one document, as the tab Signalling System has them, with
// the edit history of the window.
struct NetworkFixture {
	SceneDocument document;
	FakePrompts prompts;
	NetworkSignallingPanel panel;
	std::unique_ptr<InfrastructurePanel> areas = restrictedPanel({QStringLiteral("signalling_areas")});
	RunSelection selection;
	std::unique_ptr<EditHistory> history;

	explicit NetworkFixture(std::vector<SceneSignallingArea> sceneAreas) {
		panel.setPrompts(&prompts);
		panel.setDocument(&document);
		areas->setDocument(&document);
		document.replace(networkScene(std::move(sceneAreas)), false);
		areas->refresh();
		history = std::make_unique<EditHistory>(document, selection, panel);
	}

	QComboBox* combo() const { return panel.systemCombo(); }
	// Chooses the level in the combo, as the user does.
	void choose(int level) const { combo()->setCurrentIndex(combo()->findData(level)); }
	// True when the combo shows Mixed, which cannot be chosen, after the six levels.
	bool showsMixed() const {
		const auto* model = qobject_cast<const QStandardItemModel*>(combo()->model());
		return combo()->count() == 7 && combo()->currentIndex() == 6 && combo()->currentText() == "Mixed"
			&& !combo()->currentData().isValid() && model && !model->item(6)->isEnabled() && !panel.mixedNote()->isHidden();
	}
	// True when the combo shows the level, without Mixed.
	bool shows(int level) const {
		return combo()->count() == 6 && combo()->currentData().toInt() == level
			&& combo()->currentText() == QString::fromStdString(signallingLevelName(level)) && panel.mixedNote()->isHidden();
	}
};

// A case with the services F1, F2 and F3.
static SceneModel couplingScene() {
	SceneModel scene;
	scene.name = "Case V";
	scene.baseTime = "08:00:00";
	scene.settings.hasDuration = true;
	scene.settings.durationSeconds = 3600.0;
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

// An edit of the case settings that another panel makes, such as a new name.
static bool renameCase(SceneDocument& document) {
	return document.edit(SceneDocument::CaseSettings, "Edit case settings", [](SceneModel& edited) { edited.name = "Renamed"; });
}

// A virtual coupling panel on a document that shows `scene`.
struct CouplingFixture {
	SceneDocument document;
	VirtualCouplingPanel panel;

	explicit CouplingFixture(const SceneModel& scene) {
		panel.setDocument(&document);
		document.replace(scene, false);
	}

	// The panel is hidden while the fixture is whole. A panel destroyed while shown loses the focus in its QWidget
	// destructor, and a field that had the focus then calls a slot of the panel whose own part is already gone.
	~CouplingFixture() { panel.hide(); }
};

class TestSignallingEditor : public QObject {
	Q_OBJECT

private slots:
	void offersOnlyItsKinds();
	void editsAreasAndRoutes();
	void showsNetworkSystem();
	void namesSignallingOfScenario();
	void changesLevelOfNetworkArea();
	void addsNetworkArea();
	void replacesAreas();
	void cancelKeepsAreas();
	void showsVirtualCouplingWithoutScene();
	void editsVirtualCouplingNumbers();
	/// Edits the kind of safety margin, its time gap and its delay with Undo and Redo, also for the kind of a scenario.
	void editsSafetyMargin();
	void editsDynamicSafetyMargin();
	void editsVirtualCouplingServices();
	void keepsRenamedCouplingService_data();
	void keepsRenamedCouplingService();
	/// Runs unsaved checkbox edits and Undo through the first coupling, checking both participants.
	void runUsesEditedCouplingServices();
};

// A panel offers the kinds that it is made with, and hides the list of kinds when it offers one. It ignores the facets and
// the rows of the other kinds, so the Infrastructure dock, which offers every kind but the signalling areas and the
// routes, leaves those to the Signalling dock.
void TestSignallingEditor::offersOnlyItsKinds() {
	QStringList infrastructureKinds = InfrastructurePanel::facetKeys();
	infrastructureKinds.removeAll("signalling_areas");
	infrastructureKinds.removeAll("routes");
	const std::unique_ptr<InfrastructurePanel> infrastructure = restrictedPanel(infrastructureKinds);
	const std::unique_ptr<InfrastructurePanel> areas = restrictedPanel({"signalling_areas"});
	const std::unique_ptr<InfrastructurePanel> routes = restrictedPanel({"routes", "no-such-kind"});

	QCOMPARE(infrastructure->facetCombo()->count(), InfrastructurePanel::facetKeys().size() - 2);
	QCOMPARE(infrastructure->facetCombo()->findData("signalling_areas"), -1);
	QCOMPARE(infrastructure->facetCombo()->findData("routes"), -1);
	QVERIFY(!infrastructure->facetCombo()->isHidden());
	QVERIFY(infrastructure->facet("routes") == nullptr);
	QVERIFY(infrastructure->facet("signals") != nullptr);
	// A panel of one kind shows that kind without a list to choose from.
	QCOMPARE(areas->facetCombo()->count(), 1);
	QVERIFY(areas->facetCombo()->isHidden());
	QCOMPARE(areas->facetKey(), "signalling_areas");
	QVERIFY(areas->facet("signals") == nullptr);
	QCOMPARE(routes->facetCombo()->count(), 1);
	QCOMPARE(routes->facetKey(), "routes");

	SceneDocument document;
	for (InfrastructurePanel* panel : {infrastructure.get(), areas.get(), routes.get()})
		panel->setDocument(&document);
	document.replace(networkScene({area("area-1", 0.0, 2.0, 2)}), false);
	for (InfrastructurePanel* panel : {infrastructure.get(), areas.get(), routes.get()})
		panel->refresh();
	// Each kind is selected in the panel that offers it, and refused by the others.
	QVERIFY(!infrastructure->selectEntity("signalling area", "area-1"));
	QVERIFY(!infrastructure->selectEntity("route", "route-a"));
	QVERIFY(!routes->selectEntity("signalling_area", "area-1"));
	QVERIFY(!areas->selectEntity("arc", "arc-a1"));
	QVERIFY(areas->selectEntity("signalling area", "area-1"));
	QCOMPARE(areas->selectionId(), "area-1");
	QVERIFY(routes->selectEntity("route", "route-a"));
	QCOMPARE(routes->selectionId(), "route-a");
	QVERIFY(infrastructure->selectEntity("arc", "arc-a1"));
	QCOMPARE(infrastructure->facetKey(), "arcs");
	// Refusing a row edits nothing.
	QCOMPARE(document.revision(), quint64(1));
}

// The panels of the Signalling dock add, edit and delete their rows, each as one Undo step, and a panel lists what another
// panel changed.
void TestSignallingEditor::editsAreasAndRoutes() {
	SceneDocument document;
	FakePrompts prompts;
	const std::unique_ptr<InfrastructurePanel> areas = restrictedPanel({"signalling_areas"});
	const std::unique_ptr<InfrastructurePanel> routes = restrictedPanel({"routes"});
	for (InfrastructurePanel* panel : {areas.get(), routes.get()}) {
		panel->setPrompts(&prompts);
		panel->setDocument(&document);
	}
	document.replace(networkScene({area("area-1", 0.0, 2.0, 2)}), false);
	areas->refresh();
	routes->refresh();
	RunSelection selection;
	EditHistory history(document, selection, *areas);
	QCOMPARE(firstColumn(areas->table()), QStringList({"area-1"}));
	QCOMPARE(firstColumn(routes->table()), QStringList({"route-a"}));

	areas->addButton()->click();
	QCOMPARE(document.model().signallingAreas.size(), std::size_t(2));
	QCOMPARE(areas->table()->rowCount(), 2);
	areas->table()->item(1, 0)->setText("area-2");
	QCOMPARE(document.model().signallingAreas.back().id, "area-2");
	QCOMPARE(document.lastChangeLabel(), "Rename signalling area");
	areas->table()->item(1, 1)->setText("0.5");
	QCOMPARE_EQ(document.model().signallingAreas.back().startKm, 0.5);
	areas->table()->setCurrentCell(0, 0);
	areas->refresh();
	areas->deleteButton()->click();
	QCOMPARE(firstColumn(areas->table()), QStringList({"area-2"}));
	QVERIFY(history.undo());
	QCOMPARE(firstColumn(areas->table()), QStringList({"area-1", "area-2"}));
	QCOMPARE(document.model().signallingAreas.size(), std::size_t(2));

	routes->addButton()->click();
	QCOMPARE(document.model().routes.size(), std::size_t(2));
	routes->table()->item(1, 0)->setText("route-b");
	QCOMPARE(document.model().routes.back().id, "route-b");
	routes->table()->setCurrentCell(1, 0);
	routes->refresh();
	routes->deleteButton()->click();
	QCOMPARE(firstColumn(routes->table()), QStringList({"route-a"}));
	QVERIFY(history.undo());
	routes->refresh();
	QCOMPARE(firstColumn(routes->table()), QStringList({"route-a", "route-b"}));

	// An edit of the infrastructure that another panel makes is listed at once.
	QVERIFY(document.edit(SceneDocument::Infrastructure, "Rename route", [](SceneModel& edited) { edited.routes.front().id = "route-x"; }));
	QCOMPARE(firstColumn(routes->table()), QStringList({"route-x", "route-b"}));
}

// The combo shows the level that every section has, and Mixed with a line that points to the areas when the areas give the
// sections different levels or leave one without a level. Without a scene or without a section it is disabled.
void TestSignallingEditor::showsNetworkSystem() {
	{
		NetworkSignallingPanel panel;
		QVERIFY(!panel.systemCombo()->isEnabled());
		QCOMPARE(panel.systemCombo()->currentIndex(), -1);
		QCOMPARE(panel.systemCombo()->count(), 6);
		QCOMPARE(panel.systemCombo()->itemText(0), QString::fromStdString(signallingLevelName(levelValue(SignallingLevel::Atb))));
		QCOMPARE(panel.systemCombo()->itemText(5), QString::fromStdString(signallingLevelName(levelValue(SignallingLevel::Bacc))));
		SceneDocument empty;
		panel.setDocument(&empty);
		empty.replace(SceneModel(), false);
		QVERIFY(!panel.systemCombo()->isEnabled());
	}
	// One area over the whole network, and two areas of the same level that cover every section between them.
	QVERIFY(NetworkFixture({area("whole", 0.0, 2.0, 2)}).shows(2));
	QVERIFY(NetworkFixture({area("a", 0.0, 1.0, 3, "track-a"), area("b", 0.0, 2.0, 3)}).shows(3));
	// Different levels, a section without an area, no area, and an area without a system.
	QVERIFY(NetworkFixture({area("a", 0.0, 1.0, 0, "track-a"), area("b", 0.0, 2.0, 2)}).showsMixed());
	QVERIFY(NetworkFixture({area("half", 0.0, 1.0, 2)}).showsMixed());
	QVERIFY(NetworkFixture({}).showsMixed());
	QVERIFY(NetworkFixture({area("unset", 0.0, 2.0, kSignallingLevelUnset)}).showsMixed());

	NetworkFixture f({area("half", 0.0, 1.0, 2)});
	QVERIFY(f.combo()->isEnabled());
	// An edit of the areas in another panel shows at once.
	QVERIFY(f.document.edit(SceneDocument::Infrastructure, "Edit signalling area",
		[](SceneModel& edited) { edited.signallingAreas.front().endKm = 2.0; }));
	QVERIFY(f.shows(2));
	// Showing the level edits nothing.
	QCOMPARE(f.prompts.buttonCount, 0);
	// During a run the level shows, and cannot be chosen.
	f.document.setEditable(false);
	f.panel.refresh();
	QVERIFY(f.shows(2));
	QVERIFY(!f.combo()->isEnabled());
}

// The dock edits the case, and says so when the selected scenario sets a level or a kind of safety margin of its own.
void TestSignallingEditor::namesSignallingOfScenario() {
	NetworkFixture f({area("whole", 0.0, 2.0, 2)});
	f.panel.setRunSelection(&f.selection);
	SceneModel scene = f.document.model();
	SceneScenario plain;
	plain.id = "plain";
	SceneScenario moving;
	moving.id = "moving";
	moving.name = "Moving block";
	moving.signallingLevel = 3;
	moving.safetyMarginKind = "time_gap";
	scene.scenarios = {plain, moving};
	scene.defaultScenarioId = "plain";
	f.selection.selectScenario("plain");
	f.document.replace(scene, false);
	QVERIFY(f.panel.scenarioNote()->isHidden());

	f.selection.selectScenario("moving");
	f.panel.updateScenarioNote();
	QVERIFY(!f.panel.scenarioNote()->isHidden());
	QCOMPARE(f.panel.scenarioNote()->text(),
		QString("This tab sets the signalling of the case. The scenario Moving block sets %1 and the safety margin Time gap.")
			.arg(QString::fromStdString(signallingLevelName(3))));
	// The combo still shows and sets the level of the case.
	QVERIFY(f.shows(2));

	// Without a signalling area the level does nothing, and the line leaves it out.
	const QString onlyMargin = "This tab sets the signalling of the case. The scenario Moving block sets the safety margin Time gap.";
	QVERIFY(f.document.edit(SceneDocument::Infrastructure, "Delete signalling area",
		[](SceneModel& edited) { edited.signallingAreas.clear(); }));
	QCOMPARE(f.panel.scenarioNote()->text(), onlyMargin);
	f.document.replace(scene, false);
	QVERIFY(f.panel.scenarioNote()->text() != onlyMargin);

	// An edit of the scenario in its own dock shows at once.
	QVERIFY(f.document.edit(SceneDocument::Scenarios, "Change signalling level of scenario",
		[](SceneModel& edited) { edited.scenarios[1].signallingLevel.reset(); }));
	QCOMPARE(f.panel.scenarioNote()->text(), onlyMargin);
}

// With one network-wide area that covers every section, a choice changes its level and keeps its id and range.
void TestSignallingEditor::changesLevelOfNetworkArea() {
	NetworkFixture f({area("whole", -1.0, 3.0, 2)});
	const quint64 revision = f.document.revision();
	f.choose(levelValue(SignallingLevel::VirtualCoupling));
	QCOMPARE(f.prompts.buttonCount, 0);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.lastChangeLabel(), "Set signalling system of the network");
	QCOMPARE(f.document.model().signallingAreas.size(), std::size_t(1));
	const SceneSignallingArea& changed = f.document.model().signallingAreas.front();
	QCOMPARE(changed.id, "whole");
	QCOMPARE_EQ(changed.startKm, -1.0);
	QCOMPARE_EQ(changed.endKm, 3.0);
	QCOMPARE(changed.level, levelValue(SignallingLevel::VirtualCoupling));
	QVERIFY(f.shows(levelValue(SignallingLevel::VirtualCoupling)));

	QVERIFY(f.history->undo());
	QCOMPARE(f.document.model().signallingAreas.front().level, 2);
	QVERIFY(f.shows(2));

	// An area without a system over the whole network gets the chosen one.
	NetworkFixture unset({area("whole", 0.0, 2.0, kSignallingLevelUnset)});
	unset.choose(1);
	QCOMPARE(unset.prompts.buttonCount, 0);
	QCOMPARE(unset.document.model().signallingAreas.front().id, "whole");
	QVERIFY(unset.shows(1));
}

// Without an area, a choice adds one network-wide area named network over the chainage of every section.
void TestSignallingEditor::addsNetworkArea() {
	NetworkFixture f({});
	QCOMPARE(f.areas->table()->rowCount(), 0);
	const quint64 revision = f.document.revision();
	f.choose(levelValue(SignallingLevel::EtcsLevel3));
	QCOMPARE(f.prompts.buttonCount, 0);
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.model().signallingAreas.size(), std::size_t(1));
	const SceneSignallingArea& added = f.document.model().signallingAreas.front();
	QCOMPARE(added.id, "network");
	QVERIFY(added.trackId.empty());
	QCOMPARE_EQ(added.startKm, 0.0);
	QCOMPARE_EQ(added.endKm, 2.0);
	QCOMPARE(added.level, levelValue(SignallingLevel::EtcsLevel3));
	QVERIFY(f.shows(levelValue(SignallingLevel::EtcsLevel3)));
	// The areas of the tab list the new area.
	QCOMPARE(firstColumn(f.areas->table()), QStringList({"network"}));

	QVERIFY(f.history->undo());
	QVERIFY(f.document.model().signallingAreas.empty());
	QVERIFY(f.showsMixed());
}

// With other areas, a choice asks whether to replace them all by one network-wide area, and Replace does it in one Undo step.
void TestSignallingEditor::replacesAreas() {
	NetworkFixture f({area("a", 0.0, 1.0, 0, "track-a"), area("b", 0.0, 2.0, 2)});
	f.prompts.chosenButton = 0;
	const quint64 revision = f.document.revision();
	f.choose(1);
	QCOMPARE(f.prompts.buttonCount, 1);
	QCOMPARE(f.prompts.buttonTitle, "Signalling system of the network");
	QCOMPARE(f.prompts.buttonQuestion,
		"Replace the 2 signalling areas by one area for the whole network with 1 ETCS Level 1 fixed block?");
	QCOMPARE(f.prompts.offeredButtons, QStringList({"Replace"}));
	QCOMPARE(f.document.revision(), revision + 1);
	QCOMPARE(f.document.model().signallingAreas.size(), std::size_t(1));
	QCOMPARE(f.document.model().signallingAreas.front().id, "network");
	QCOMPARE(f.document.model().signallingAreas.front().level, 1);
	QVERIFY(f.shows(1));
	QCOMPARE(firstColumn(f.areas->table()), QStringList({"network"}));
	QVERIFY(f.history->undo());
	QCOMPARE(f.document.model().signallingAreas.size(), std::size_t(2));
	QVERIFY(f.showsMixed());

	// One area of a track, or one that leaves a section out, is replaced too.
	NetworkFixture tracked({area("a", 0.0, 2.0, 2, "track-a")});
	tracked.prompts.chosenButton = 0;
	tracked.choose(2);
	QCOMPARE(tracked.prompts.buttonQuestion,
		"Replace the signalling area by one area for the whole network with 2 ETCS Level 2 fixed block?");
	QCOMPARE(tracked.document.model().signallingAreas.front().id, "network");
	QVERIFY(tracked.document.model().signallingAreas.front().trackId.empty());
	QVERIFY(tracked.shows(2));
}

// Cancel leaves the areas as they are and shows the old value again; a case that cannot be edited is not changed either.
void TestSignallingEditor::cancelKeepsAreas() {
	NetworkFixture f({area("a", 0.0, 1.0, 0, "track-a"), area("b", 0.0, 2.0, 2)});
	const SceneModel before = f.document.model();
	const quint64 revision = f.document.revision();
	f.prompts.chosenButton = -1;
	f.choose(4);
	QCOMPARE(f.prompts.buttonCount, 1);
	QCOMPARE(f.document.revision(), revision);
	QVERIFY(!f.document.isDirty());
	QCOMPARE(f.document.model().signallingAreas.size(), before.signallingAreas.size());
	QVERIFY(f.showsMixed());

	NetworkFixture same({area("a", 0.0, 1.0, 3), area("b", 1.0, 2.0, 3)});
	same.prompts.chosenButton = -1;
	same.choose(0);
	QVERIFY(same.shows(3));

	// A run closes the case for edits: the choice is refused and the old value shows again.
	NetworkFixture running({area("whole", 0.0, 2.0, 2)});
	running.document.setEditable(false);
	running.choose(5);
	QCOMPARE(running.document.model().signallingAreas.front().level, 2);
	QVERIFY(running.shows(2));
}

void TestSignallingEditor::showsVirtualCouplingWithoutScene() {
	VirtualCouplingPanel panel;
	// A line above the group says where the settings apply.
	const auto* layout = qobject_cast<QVBoxLayout*>(panel.layout());
	const QGroupBox* group = panel.findChild<QGroupBox*>("virtualCouplingGroup");
	QVERIFY(layout && group);
	QCOMPARE(group->title(), "Virtual coupling");
	QCOMPARE(panel.levelNote()->text(), "These settings apply at levels 3 and 4.");
	QCOMPARE_LT(layout->indexOf(panel.levelNote()), layout->indexOf(const_cast<QGroupBox*>(group)));
	// A panel without a document shows disabled fields.
	QVERIFY(!panel.couplingDistanceEdit()->isEnabled());
	QVERIFY(!panel.safetyMarginKindCombo()->isEnabled());
	QVERIFY(!panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!panel.safetyMarginDelayEdit()->isEnabled());
	QVERIFY(!panel.couplingServiceList()->isEnabled());
	SceneDocument document;
	panel.setDocument(&document);
	// A panel stays disabled while its document holds no scene, and an edit changes nothing.
	QVERIFY(!panel.safetyMarginKindCombo()->isEnabled());
	QVERIFY(!panel.safetyMarginTimeGapEdit()->isEnabled());
	panel.couplingDistanceEdit()->setValue(70.0);
	QCOMPARE(document.revision(), quint64(0));
	QVERIFY(!document.isDirty());
}

// The three numbers of the group "Virtual coupling" show their defaults and their ranges, and each edit is one Undo step.
// Committing the pending editors takes only the number field with the focus, and another case shows its own values.
void TestSignallingEditor::editsVirtualCouplingNumbers() {
	CouplingFixture f(couplingScene());
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	const QGroupBox* group = f.panel.findChild<QGroupBox*>("virtualCouplingGroup");
	if (group == nullptr)
		QFAIL("the panel has no group Virtual coupling");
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
	// Another edit of the case settings keeps the numbers.
	QVERIFY(renameCase(f.document));
	f.panel.commitPendingEditors();
	QCOMPARE(f.document.revision(), revision + 4);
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

	// A number field commits the text in it only while it has the focus.
	f.panel.show();
	f.panel.activateWindow();
	const quint64 pending = f.document.revision();
	spinText(f.panel.couplingDistanceEdit())->setText("90");
	f.panel.commitPendingEditors();
	QCOMPARE_EQ(f.document.model().settings.virtualCouplingDistanceM, kDefaultVirtualCouplingDistanceM);
	QCOMPARE(f.document.revision(), pending);
	QVERIFY(giveFocus(f.panel.couplingDistanceEdit()));
	spinText(f.panel.couplingDistanceEdit())->setText("90");
	f.panel.commitPendingEditors();
	QCOMPARE_EQ(f.document.model().settings.virtualCouplingDistanceM, 90.0);
	QCOMPARE(f.document.revision(), pending + 1);
	f.panel.hide();
	// Opening another case shows its values without an edit.
	f.document.replace(couplingScene(), false);
	QCOMPARE_EQ(f.panel.couplingDistanceEdit()->value(), kDefaultVirtualCouplingDistanceM);
	QVERIFY(!f.document.isDirty());
}

// The five numbers of the kind Dynamic (risk factors) show their defaults and ranges, are enabled only for that kind, and each edit
// is one Undo step of its own setting.
void TestSignallingEditor::editsDynamicSafetyMargin() {
	CouplingFixture f(couplingScene());
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	// A number field of the kind, its setting, default value, largest value and a value to edit it to.
	struct Field {
		QDoubleSpinBox* edit;
		double SceneSimulationSettings::* setting;
		double initial;
		double maximum;
		double edited;
	};
	const std::vector<Field> fields = {
		{f.panel.communicationDelayEdit(), &SceneSimulationSettings::safetyMarginCommunicationDelaySeconds, 1.0, 60.0, 2.0},
		{f.panel.controlDelayEdit(), &SceneSimulationSettings::safetyMarginControlDelaySeconds, 1.0, 60.0, 1.5},
		{f.panel.odometerErrorEdit(), &SceneSimulationSettings::safetyMarginOdometerErrorM, 5.0, 100.0, 7.0},
		{f.panel.odometerErrorShareEdit(), &SceneSimulationSettings::safetyMarginOdometerErrorShare, 0.05, 1.0, 0.02},
		{f.panel.gnssErrorEdit(), &SceneSimulationSettings::safetyMarginGnssErrorM, 0.0, 100.0, 12.5},
	};
	const QGroupBox* group = f.panel.findChild<QGroupBox*>("virtualCouplingGroup");
	if (group == nullptr)
		QFAIL("the panel has no group Virtual coupling");
	QComboBox* const kind = f.panel.safetyMarginKindCombo();
	const int dynamic = kind->findData(QStringLiteral("dynamic"));
	QCOMPARE(kind->itemText(dynamic), "Dynamic (risk factors)");
	for (const Field& field : fields) {
		QVERIFY(group->isAncestorOf(field.edit));
		QCOMPARE_EQ(field.edit->value(), field.initial);
		QCOMPARE_EQ(field.edit->minimum(), 0.0);
		QCOMPARE_EQ(field.edit->maximum(), field.maximum);
		QVERIFY(!field.edit->isEnabled());
	}

	kind->setCurrentIndex(dynamic);
	QCOMPARE(f.document.model().settings.safetyMarginKind, std::string("dynamic"));
	QVERIFY(!f.panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!f.panel.safetyMarginDelayEdit()->isEnabled());
	for (const Field& field : fields) {
		QVERIFY(field.edit->isEnabled());
		const quint64 revision = f.document.revision();
		field.edit->setValue(field.edited);
		QCOMPARE_EQ(f.document.model().settings.*field.setting, field.edited);
		QCOMPARE(f.document.revision(), revision + 1);
	}
	for (auto field = fields.rbegin(); field != fields.rend(); ++field) {
		QVERIFY(history.undo());
		QCOMPARE_EQ(f.document.model().settings.*field->setting, field->initial);
		QCOMPARE_EQ(field->edit->value(), field->initial);
	}
	kind->setCurrentIndex(kind->findData(QStringLiteral("relative_braking")));
	for (const Field& field : fields)
		QVERIFY(!field.edit->isEnabled());
}

// The kind of safety margin is in the group "Virtual coupling" and starts at Fixed. The time gap is enabled only for the kind Time
// gap and the delay only for Relative braking. Each edit is one Undo step, and Undo and Redo show the restored values.
void TestSignallingEditor::editsSafetyMargin() {
	CouplingFixture f(couplingScene());
	RunSelection selection;
	EditHistory history(f.document, selection, f.panel);
	const QGroupBox* group = f.panel.findChild<QGroupBox*>("virtualCouplingGroup");
	if (group == nullptr)
		QFAIL("the panel has no group Virtual coupling");
	QComboBox* const kind = f.panel.safetyMarginKindCombo();
	QVERIFY(group->isAncestorOf(kind));
	QVERIFY(group->isAncestorOf(f.panel.safetyMarginTimeGapEdit()));
	QVERIFY(group->isAncestorOf(f.panel.safetyMarginDelayEdit()));
	QCOMPARE(kind->currentText(), "Fixed");
	QCOMPARE(kind->count(), 4);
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
	// Another edit of the case settings keeps the safety margin.
	QVERIFY(renameCase(f.document));
	f.panel.commitPendingEditors();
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

	// A run of a scenario with a kind of its own takes the number of that kind from the case, so that field is enabled too.
	QVERIFY(f.document.edit(SceneDocument::Scenarios, "Change safety margin of scenario",
		[](SceneModel& edited) { edited.scenarios.emplace_back().safetyMarginKind = "time_gap"; }));
	QCOMPARE(kind->currentText(), "Fixed");
	QVERIFY(f.panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(!f.panel.safetyMarginDelayEdit()->isEnabled());
	QVERIFY(f.document.edit(SceneDocument::Scenarios, "Change safety margin of scenario",
		[](SceneModel& edited) { edited.scenarios.back().safetyMarginKind = "relative_braking"; }));
	QVERIFY(!f.panel.safetyMarginTimeGapEdit()->isEnabled());
	QVERIFY(f.panel.safetyMarginDelayEdit()->isEnabled());
	QVERIFY(!f.panel.odometerErrorEdit()->isEnabled());
	QVERIFY(f.document.edit(SceneDocument::Scenarios, "Change safety margin of scenario",
		[](SceneModel& edited) { edited.scenarios.back().safetyMarginKind = "dynamic"; }));
	QVERIFY(!f.panel.safetyMarginDelayEdit()->isEnabled());
	for (const QDoubleSpinBox* field : {f.panel.communicationDelayEdit(), f.panel.controlDelayEdit(), f.panel.odometerErrorEdit(),
			 f.panel.odometerErrorShareEdit(), f.panel.gnssErrorEdit()})
		QVERIFY(field->isEnabled());
}

// The list shows the services of the case, a check is one Undo step, and with none checked every train may couple.
void TestSignallingEditor::editsVirtualCouplingServices() {
	SceneModel scene = couplingScene();
	// A listed id that names no service of the case is shown checked after the services, so that it can be unchecked.
	scene.settings.virtualCouplingServices = {"F9"};
	CouplingFixture f(scene);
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

void TestSignallingEditor::keepsRenamedCouplingService_data() {
	QTest::addColumn<bool>("windowFirst");
	QTest::newRow("panel refreshes first") << false;
	QTest::newRow("window takes the pending text first") << true;
}

// Renaming a listed service in the Services panel keeps the new id in the list: the panel makes no edit of its own, also
// when the window takes the pending text of every panel before the panel shows the renamed service.
void TestSignallingEditor::keepsRenamedCouplingService() {
	QFETCH(bool, windowFirst);
	SceneModel scene = couplingScene();
	scene.settings.virtualCouplingServices = {"F1"};
	SceneDocument document;
	VirtualCouplingPanel* window = nullptr;
	// The window answers changed() by taking the pending text of every panel (MainWindow::commitPendingEditorValues).
	const auto takeText = [&window](SceneDocument::ChangeKinds) {
		if (window != nullptr)
			window->commitPendingEditors();
	};
	if (windowFirst)
		connect(&document, &SceneDocument::changed, this, takeText);
	VirtualCouplingPanel panel;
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

void TestSignallingEditor::runUsesEditedCouplingServices() {
	SceneLoadResult loaded = loadScene(std::string(EGTRAIN_SCENES_DIR) + "/Assignment_Gvc_Gdg_Ut");
	QVERIFY(!hasErrors(loaded.diagnostics));
	for (SceneSignallingArea& sceneArea : loaded.scene.signallingAreas)
		sceneArea.level = 4;
	loaded.scene.settings.hasDuration = true;
	loaded.scene.settings.durationSeconds = 3600.0;
	loaded.scene.settings.virtualCouplingServices.clear();
	CouplingFixture f(loaded.scene);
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
			for (SceneSignallingArea& sceneArea : scene.signallingAreas)
				sceneArea.level = 3;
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

QTEST_MAIN(TestSignallingEditor)
#include "test_editor_signalling.moc"
