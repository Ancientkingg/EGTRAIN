// Splits and joins of trains at a station (rolling stock connections with parts) on the line fixture: the handovers that the
// builder makes of them and its checks.

#include "characterization/SplitJoinScene.h"
#include "scene/SceneModel.h"
#include "simulation/RollingStock.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/Signalling.h"
#include "simulation/SimulationRun.h"
#ifdef signals
#undef signals
#endif

#include <QObject>
#include <QTest>

#include <algorithm>
#include <string>
#include <vector>

namespace {

// The line fixture with the services of splitjoin::addSplitJoin(variant), at signalling level.
SceneModel splitJoinScene(const std::string& variant, int level) {
	SceneLoadResult loaded = loadScene(EGTRAIN_LINE_FIXTURE);
	SceneSignallingArea area;
	area.id = "area.all";
	area.startKm = 0.0;
	area.endKm = 16.0;
	area.level = level;
	loaded.scene.signallingAreas = {area};
	splitjoin::addSplitJoin(loaded.scene, variant);
	return loaded.scene;
}

// The diagnostics of building the run of scene, infrastructure first.
std::vector<SceneDiagnostic> build(const SceneModel& scene) {
	std::vector<SceneDiagnostic> diagnostics = buildInfrastructureAndSignallingFromScene(defaultRun(), scene);
	if (std::none_of(diagnostics.begin(), diagnostics.end(), [](const SceneDiagnostic& diagnostic) { return diagnostic.severity == SceneSeverity::Error; }))
		diagnostics = buildOperationsFromScene(defaultRun(), scene, "baseline");
	return diagnostics;
}

bool hasError(const std::vector<SceneDiagnostic>& diagnostics, const std::string& code) {
	return std::any_of(diagnostics.begin(), diagnostics.end(), [&code](const SceneDiagnostic& diagnostic) {
		return diagnostic.code == code && diagnostic.severity == SceneSeverity::Error;
	});
}

// The service with id in scene.
SceneService& serviceOf(SceneModel& scene, const std::string& id) {
	return *std::find_if(scene.services.begin(), scene.services.end(), [&id](const SceneService& service) { return service.id == id; });
}

// Adds a unit of lengthMetres and the route of the fixture from 6 km on, and lets the trains of the split or join at B that do not
// arrive there run on that route with the unit as their front unit. The route then does not reach far enough back for a rear part
// of a split, or for the joined train, to stand there.
void shortenRoutes(SceneModel& scene, double lengthMetres, const std::vector<std::string>& leaving) {
	SceneTrainUnit unit = scene.trainUnits.front();
	unit.id = "Long";
	unit.physical.length_m = lengthMetres;
	scene.trainUnits.push_back(unit);
	scene.compositions.push_back({"Long_x1", {"Long"}});
	scene.compositions.push_back({"Long_SLT", {"Long", "SLT_Sprinter"}});
	SceneRoute route;
	route.id = "routeFrom6";
	route.blocks = {"3-B0", "4-B0", "5-B0", "6-B0", "7-B0"};
	scene.routes.push_back(route);
	for (const std::string& id : leaving)
		serviceOf(scene, id).route = route.id;
}

} // namespace

class TestSplitJoin : public QObject {
	Q_OBJECT

private slots:
	/// A split or join whose trains do not all run in the same direction is refused.
	void refusesTrainsOfDifferentDirections();
	/// A rear part of a split, or a joined train, whose route does not reach far enough back for it to stand at the station is
	/// refused.
	void refusesTrainsThatCannotStandAtTheStation();
	/// The builder does not run splits and joins yet.
	void refusesSplitsAndJoins();
};

void TestSplitJoin::refusesTrainsOfDifferentDirections() {
	SceneModel scene = splitJoinScene("split", 0);
	SceneRoute back;
	back.id = "routeBA";
	back.blocks = {"4-B0", "3-B0", "2-B0", "1-B0", "0-B0"};
	scene.routes.push_back(back);
	SceneService& rear = serviceOf(scene, "SC");
	rear.route = back.id;
	rear.stops.back() = splitjoin::stop("A", 1300, -1, 0);
	QVERIFY(hasError(build(scene), "scene.native.connection.direction"));
}

void TestSplitJoin::refusesTrainsThatCannotStandAtTheStation() {
	// The route of SB and SC starts at 6000 m, and SC stands behind SB: with a front unit of 1990 m its tail is at 5940 m.
	const auto split = [](double frontMetres) {
		SceneModel scene = splitJoinScene("split", 0);
		shortenRoutes(scene, frontMetres, {"SB", "SC"});
		serviceOf(scene, "SA").composition = "Long_SLT";
		serviceOf(scene, "SB").composition = "Long_x1";
		return scene;
	};
	QVERIFY(hasError(build(split(1990.0)), "scene.native.connection.start"));
	QVERIFY(!hasError(build(split(1900.0)), "scene.native.connection.start"));
	// JD, as long as both units, does not fit on the route either.
	SceneModel join = splitJoinScene("join", 0);
	shortenRoutes(join, 1990.0, {"JD"});
	serviceOf(join, "JB").composition = "Long_x1";
	serviceOf(join, "JD").composition = "Long_SLT";
	QVERIFY(hasError(build(join), "scene.native.connection.start"));
}

void TestSplitJoin::refusesSplitsAndJoins() {
	QVERIFY(hasError(build(splitJoinScene("split", 0)), "scene.native.connection.split_join"));
	QVERIFY(hasError(build(splitJoinScene("join", 4)), "scene.native.connection.split_join"));
}

QTEST_GUILESS_MAIN(TestSplitJoin)
#include "test_splitjoin.moc"
