#include "scene/RollingStockConnections.h"

#include <QTest>

/// Component grouping and minimum times without building a run.
class TestRollingStockConnections : public QObject {
	Q_OBJECT
private slots:
	/// Keeps chains separate and orders parts independently of file order.
	void groupsPartsAndChains();
	/// Expands occurrence filters and offsets before grouping.
	void groupsOccurrences();
	/// Detects joins and invalid shapes and resolves their defaults.
	void resolvesKinds();
};

/// Six services with three occurrences each.
static SceneModel sceneWithServices() {
	SceneModel scene;
	for (const char* const id : {"A", "B", "C", "D", "E", "F"}) {
		SceneService service;
		service.id = id;
		service.hasRepeat = true;
		service.hasRepeatCount = true;
		service.repeatCount = 3;
		service.headwaySeconds = 100;
		scene.services.push_back(service);
	}
	return scene;
}

void TestRollingStockConnections::groupsPartsAndChains() {
	SceneModel scene = sceneWithServices();
	scene.rollingStockConnections = {{"rear", "A", "C", "X"}, {"front", "A", "B", "X"}, {"next", "B", "D", "Y"}, {"later", "B", "E", "Y"}, {"turn", "C", "F", "Z"}};
	for (auto& connection : scene.rollingStockConnections)
		connection.occurrences = {1};
	scene.rollingStockConnections[0].hasPart = true;
	scene.rollingStockConnections[0].part = 2;
	scene.rollingStockConnections[0].hasMinTurnaround = true;
	scene.rollingStockConnections[0].minTurnaroundSeconds = 240;
	scene.rollingStockConnections[1].hasPart = true;
	scene.rollingStockConnections[1].part = 1;
	scene.rollingStockConnections[2].hasPart = true;
	scene.rollingStockConnections[2].part = 1;
	scene.rollingStockConnections[3].hasPart = true;
	scene.rollingStockConnections[3].part = 2;
	const auto links = sceneRollingStockLinks(scene, 1000);
	QCOMPARE(links.size(), std::size_t(5));
	QCOMPARE(links[0].part, 2);
	const auto components = sceneRollingStockComponents(scene, links);
	QCOMPARE(components.size(), std::size_t(3));
	QCOMPARE(components[0].kind, SceneRollingStockComponent::Kind::Split);
	QCOMPARE(components[0].links, std::vector<std::size_t>({0, 1}));
	QCOMPARE(components[0].leaving[0].serviceId, std::string("B"));
	QCOMPARE(components[0].leaving[1].serviceId, std::string("C"));
	QCOMPARE(components[0].seconds, 240);
	QCOMPARE(components[1].kind, SceneRollingStockComponent::Kind::Split);
	QCOMPARE(components[1].seconds, kDefaultSplitSeconds);
	QCOMPARE(components[2].kind, SceneRollingStockComponent::Kind::Turnaround);
	QCOMPARE(components[2].seconds, kDefaultTurnaroundSeconds);
	QVERIFY(sceneRollingStockComponents(scene, {}).empty());
}

void TestRollingStockConnections::groupsOccurrences() {
	SceneModel scene = sceneWithServices();
	scene.rollingStockConnections = {{"one", "A", "B", "X"}, {"two", "A", "C", "X"}};
	for (auto& connection : scene.rollingStockConnections) {
		connection.hasPart = true;
		connection.part = connection.id == "one" ? 1 : 2;
		connection.occurrenceOffset = 1;
	}
	scene.rollingStockConnections[1].occurrences = {2};
	const auto components = sceneRollingStockComponents(scene, sceneRollingStockLinks(scene, 1000));
	QCOMPARE(components.size(), std::size_t(2));
	QCOMPARE(components[0].kind, SceneRollingStockComponent::Kind::Turnaround);
	QCOMPARE(components[1].kind, SceneRollingStockComponent::Kind::Split);
	QCOMPARE(components[1].arriving[0].occurrence, 2);
	QCOMPARE(components[1].leaving[0].occurrence, 3);
	QCOMPARE(components[1].leaving[1].occurrence, 3);
	QCOMPARE(components[1].seconds, kDefaultSplitSeconds);
}

void TestRollingStockConnections::resolvesKinds() {
	SceneModel scene = sceneWithServices();
	scene.rollingStockConnections = {{"one", "A", "C", "X"}, {"two", "B", "C", "X"}};
	for (auto& connection : scene.rollingStockConnections)
		connection.occurrences = {1};
	auto components = sceneRollingStockComponents(scene, sceneRollingStockLinks(scene, 1000));
	QCOMPARE(components.size(), std::size_t(1));
	QCOMPARE(components[0].kind, SceneRollingStockComponent::Kind::Join);
	QCOMPARE(components[0].seconds, kDefaultJoinSeconds);
	scene.rollingStockConnections.push_back({"three", "B", "D", "X"});
	scene.rollingStockConnections.back().occurrences = {1};
	components = sceneRollingStockComponents(scene, sceneRollingStockLinks(scene, 1000));
	QCOMPARE(components[0].kind, SceneRollingStockComponent::Kind::Invalid);
	QCOMPARE(components[0].seconds, kDefaultTurnaroundSeconds);
}

QTEST_APPLESS_MAIN(TestRollingStockConnections)
#include "test_rollingstockconnections.moc"
