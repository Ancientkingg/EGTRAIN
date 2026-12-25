// SceneModel.h has a member named signals, so it comes before the Qt headers.
#include "scene/SceneModel.h"
#include "scene/SectionInventory.h"

#include "graphics/NetworkPresenter.h"
#include "tests/NetworkPresenterTestAccess.h"

#include "simulation/GuiSimulationSnapshot.h"
#include "graphics/FollowCamera.h"
#include "graphics/NetworkImage.h"
#include "graphics/NetworkScene.h"
#include "graphics/NetworkView.h"
#include "graphics/RuntimeGeometrySource.h"
#include "graphics/VisualPolish.h"
#include "graphics/items/ConnectionItem.h"
#include "graphics/items/HighlightEffect.h"
#include "graphics/items/NetworkMarkItem.h"
#include "graphics/items/NodeItem.h"
#include "graphics/items/PassengerItem.h"
#include "graphics/items/PlatformItem.h"
#include "graphics/items/StationCalloutItem.h"
#include "graphics/items/SignalItem.h"
#include "graphics/items/StationOverlayItem.h"
#include "graphics/items/TrackLineItem.h"
#include "graphics/items/TrainBadgeItem.h"
#include "graphics/items/TrainBodyItem.h"
#include "graphics/items/TrainItemGroup.h"
#include "scene/TrackPreview.h"
#include "simulation/Signalling.h"
#include "simulation/SimulationRun.h"
#include "widgets/NetworkLegendWidget.h"

#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFontMetricsF>
#include <QGraphicsPixmapItem>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QGraphicsSceneContextMenuEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QImage>
#include <QLineF>
#include <QLoggingCategory>
#include <QMap>
#include <QObject>
#include <QPainter>
#include <QPixmap>
#include <QSignalSpy>
#include <QStringList>
#include <QTest>
#include <QTimer>
#include <QWheelEvent>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

// One track line from 0 to 10 km with a station at each end, a platform at the station B, two block sections and a route
// over both. The counts of the run of the simulation stay 0, so the presenter can only draw what this source gives it. A test
// can give the middle of the line a second platform of the station B by naming it on the node there.
class FakeGeometry final : public RuntimeGeometrySource {
public:
	FakeGeometry() : m_tracks(1), m_stations(2), m_sections(2) {
		BlockSet& track = m_tracks[0];
		track.len = 2;
		track.numNodes = 3;
		track.region = 0;
		track.hasGraphLayout = false;
		track.member.resize(2);
		track.member[0].startNode.X = 0.0;
		track.member[0].endNode.X = 5.0;
		track.member[1].startNode.X = 5.0;
		track.member[1].endNode.X = 10.0;
		track.member[1].endNode.stationName = "B";
		track.member[1].endNode.stationPlatformId = "P1";

		m_stations[0].stationName = "A";
		m_stations[0].X = 0.0;
		m_stations[0].Y = 0.0;
		m_stations[1].stationName = "B";
		m_stations[1].X = 10.0;
		m_stations[1].Y = 0.0;

		m_sections[0].ID = "s0";
		m_sections[0].trackLineId = 0;
		m_sections[0].start_node.X = 0.0;
		m_sections[0].end_node.X = 5.0;
		m_sections[0].length = 5000.0;
		m_sections[1].ID = "s1";
		m_sections[1].trackLineId = 0;
		m_sections[1].start_node.X = 5.0;
		m_sections[1].end_node.X = 10.0;
		m_sections[1].length = 5000.0;
		m_sections[0].total_arcs = 0;
		m_sections[1].total_arcs = 0;
		m_sections[0].GeoXBegNode = 0.0;
		m_sections[0].GeoXEndNode = 5000.0;
		m_sections[1].GeoXBegNode = 5000.0;
		m_sections[1].GeoXEndNode = 10000.0;

		m_route.N_Block_Sections = 2;
		m_route.sequence_of_block_sections = m_sections;
		m_undrawnRoute = m_route;
		for (Section& section : m_undrawnRoute.sequence_of_block_sections)
			section.trackLineId = 2;

		m_platform.ID = "P1";
		m_platform.StationID = "B";
		m_platform.Max_Passenger_Volume = 40;
		m_platform.Current_N_Passengers = 7;
		m_platformTwo.ID = "P2";
		m_platformTwo.StationID = "B";
		m_platformTwo.Max_Passenger_Volume = 30;
	}

	bool passengers = false;

	// Makes the line two parallel tracks, the scene tracks T and U, with a crossover from T at 4 km to U at secondKm, and
	// the route one from the start of T to the end of U over it, in the sections that the simulation makes of it: on T up
	// to 3 km, the section derived at the switch from 3 km to 1 km past secondKm, and on U. The positions along the route
	// are its X.
	void makeCrossover(double secondKm = 6.0) {
		makeTwoTracks();
		m_crossoverSecondKm = secondKm;
		m_sections.resize(3);
		const auto section = [this](std::size_t index, const char* id, int track, double fromKm, double toKm) {
			Section& made = m_sections[index];
			made.ID = id;
			made.trackLineId = track;
			made.start_node.X = fromKm;
			made.end_node.X = toKm;
			made.length = (toKm - fromKm) * 1000.0;
			made.total_arcs = 0;
			made.GeoXBegNode = fromKm * 1000.0;
			made.GeoXEndNode = toKm * 1000.0;
		};
		const std::string derived = "@1-s0@-4.000/@2-u1@-" + QString::number(secondKm, 'f', 3).toStdString();
		section(0, "@1-s0@", 0, 0.0, 3.0);
		section(1, derived.c_str(), -1, 3.0, secondKm + 1.0);
		section(2, "@2-u1@", 1, secondKm + 1.0, 10.0);
		m_route.N_Block_Sections = 3;
		m_route.sequence_of_block_sections = m_sections;
	}

	// Makes the line two parallel tracks, the scene tracks T and U, and puts the second section of the route on U, so
	// that the route runs on T up to 5 km and on U after it. The positions along the route are its X.
	void makeJoin() {
		makeTwoTracks();
		m_sections[1].trackLineId = 1;
		m_route.sequence_of_block_sections = m_sections;
	}

	// Gives the crossover of makeCrossover() its connection, from T at 4 km to U at the X that makeCrossover() was given.
	void addCrossoverConnection() {
		m_connections.resize(1);
		m_connections[0].ID = "c";
		m_connections[0].idFirstTrackLine = 0;
		m_connections[0].idSecondTrackLine = 1;
		m_connections[0].xFirstNode = 4.0;
		m_connections[0].xSecondNode = m_crossoverSecondKm;
	}

	// Adds a station with this name at X and Y in kilometres, after the stations A and B.
	void addStation(const std::string& name, double xKm, double yKm) {
		Stations& added = m_stations.emplace_back();
		added.stationName = name;
		added.X = xKm;
		added.Y = yKm;
	}

	int trackCount() const override { return static_cast<int>(m_tracks.size()); }
	const BlockSet& track(int index) const override { return m_tracks[static_cast<std::size_t>(index)]; }
	// The track line with this index, for a test to set up.
	BlockSet& track(int index) { return m_tracks[static_cast<std::size_t>(index)]; }
	int regionOfTrack(int index) const override { return m_tracks[static_cast<std::size_t>(index)].region; }
	int stationCount() const override { return static_cast<int>(m_stations.size()); }
	const Stations& station(int index) const override { return m_stations[static_cast<std::size_t>(index)]; }
	// The station with this index, for a test to set up.
	Stations& station(int index) { return m_stations[static_cast<std::size_t>(index)]; }
	int connectionCount() const override { return static_cast<int>(m_connections.size()); }
	const Connections& connection(int index) const override { return m_connections[static_cast<std::size_t>(index)]; }
	int sectionCount() const override { return static_cast<int>(m_sections.size()); }
	const Section& section(int index) const override { return m_sections[static_cast<std::size_t>(index)]; }
	// Route 1 runs over the same sections as route 0, so that a train can change its route where it is. Route 2 runs over
	// the same places on a track that the source does not have, so a train on it is not drawn.
	const Route* route(int index) const override {
		if (index == 2)
			return &m_undrawnRoute;
		return index == 0 || index == 1 ? &m_route : nullptr;
	}
	const StationPlatform* platform(const std::string& stationId, const std::string& platformId) const override {
		for (const StationPlatform* candidate : {&m_platform, &m_platformTwo})
			if (stationId == candidate->StationID && platformId == candidate->ID)
				return candidate;
		return nullptr;
	}
	bool passengerGui() const override { return passengers; }
	// Gives the second platform of the station B another id.
	void renameSecondPlatform(const std::string& id) { m_platformTwo.ID = id; }

private:
	// Makes the line two parallel tracks, the scene tracks T and U, with the station B at the end of T only.
	void makeTwoTracks() {
		m_tracks.resize(2);
		m_tracks[0].sceneTrackId = "T";
		m_tracks[1] = m_tracks[0];
		m_tracks[1].sceneTrackId = "U";
		m_tracks[1].member[1].endNode.stationName.clear();
		m_tracks[1].member[1].endNode.stationPlatformId.clear();
	}

	std::vector<BlockSet> m_tracks;
	std::vector<Stations> m_stations;
	std::vector<Connections> m_connections;
	std::vector<Section> m_sections;
	double m_crossoverSecondKm = 6.0;
	Route m_route;
	Route m_undrawnRoute;
	StationPlatform m_platform;
	StationPlatform m_platformTwo;
};

// A train of one wagon that is 100 m long and in the network, with its head at headKm and its tail 0.1 km behind it.
static GuiTrainState trainAt(double headKm) {
	GuiTrainState train;
	train.index = 0;
	train.entered = true;
	train.id = 1.0;
	train.description = "T1";
	train.routeIndex = 0;
	train.wagonCount = 0;
	train.length = 100.0;
	train.routeAxisPosition = headKm * 1000.0;
	train.wagonHeadPositions = {headKm};
	train.wagonTailPositions = {headKm - 0.1};
	return train;
}

static bool near(double left, double right) {
	return std::fabs(left - right) < 1e-6;
}

// Whether point lies within 1e-9 scene units of expected; prints both when it does not.
static bool samePoint(const QPointF& point, const QPointF& expected) {
	if (std::fabs(point.x() - expected.x()) < 1e-9 && std::fabs(point.y() - expected.y()) < 1e-9)
		return true;
	qWarning("drawn at %.12f, %.12f instead of %.12f, %.12f", point.x(), point.y(), expected.x(), expected.y());
	return false;
}

// The body of the train is the rectangle of 100 m along the track and twice 0.1 of the track separation across it.
static bool bodyAt(const NetworkPresenter& presenter, double headKm) {
	if (presenter.runTrains().size() != 1 || !presenter.runTrains()[0]->trainPolygonItemList)
		return false;
	const QPolygonF polygon = presenter.runTrains()[0]->trainPolygonItemList->at(0)->polygon();
	const double head = headKm * 1000.0;
	const double tail = head - 100.0;
	const double half = 0.10 * presenter.track_separation;
	return polygon.size() == 4 && near(polygon[0].x(), head) && near(polygon[0].y(), half) && near(polygon[1].x(), tail)
		&& near(polygon[1].y(), half) && near(polygon[2].x(), tail) && near(polygon[2].y(), -half)
		&& near(polygon[3].x(), head) && near(polygon[3].y(), -half);
}

// The middle of the first body of a train as it is drawn, in scene coordinates.
static QPointF drawnMiddle(const TrainItemGroup& train) {
	const TrainBodyItem* body = train.trainPolygonItemList->at(0);
	return body->mapToScene(body->polygon().boundingRect().center());
}

// A train of wagons of wagonMetres each, 100 m unless given, with its head at headKm, on a route whose positions are its X.
static GuiTrainState trainOfWagons(int wagons, double headKm, double wagonMetres = 100.0) {
	GuiTrainState train = trainAt(headKm);
	train.wagonCount = wagons - 1;
	train.length = wagonMetres * wagons;
	train.wagonHeadPositions.clear();
	train.wagonTailPositions.clear();
	for (int wagon = 0; wagon < wagons; ++wagon) {
		train.wagonHeadPositions.push_back(headKm - wagonMetres / 1000.0 * wagon);
		train.wagonTailPositions.push_back(headKm - wagonMetres / 1000.0 * (wagon + 1));
	}
	return train;
}

// The middle of the front of the first body of a train, where its head is drawn, in scene coordinates.
static QPointF drawnFront(const TrainItemGroup& train) {
	const TrainBodyItem* body = train.trainPolygonItemList->at(0);
	const QPolygonF polygon = body->polygon();
	return polygon.isEmpty() ? QPointF() : body->mapToScene((polygon.first() + polygon.last()) / 2);
}

// The middle of the back of the last body of a train, where its tail is drawn, in scene coordinates.
static QPointF drawnBack(const TrainItemGroup& train) {
	const TrainBodyItem* body = train.trainPolygonItemList->last();
	const QPolygonF polygon = body->polygon();
	const int corners = static_cast<int>(polygon.size());
	return corners < 2 ? QPointF() : body->mapToScene((polygon[corners / 2 - 1] + polygon[corners / 2]) / 2);
}

// The drawn line of a track of the preview, segment by segment.
static std::vector<QLineF> segmentsOf(const TrackPreviewLine& line) {
	std::vector<QLineF> segments;
	for (std::size_t i = 1; i < line.points.size(); ++i)
		segments.emplace_back(line.points[i - 1].x, line.points[i - 1].y + line.displayOffset, line.points[i].x,
			line.points[i].y + line.displayOffset);
	return segments;
}

// The point of the drawn line of a track of the preview at X in kilometres.
static QPointF linePointAt(const TrackPreviewLine& line, double xKm) {
	TrackPreviewPoint point;
	trackPreviewPointAtX(line, xKm, point);
	return QPointF(point.x, point.y + line.displayOffset);
}

// The distance from a point to the nearest of the segments of a line.
static qreal distanceTo(const std::vector<QLineF>& segments, const QPointF& point) {
	qreal nearest = std::numeric_limits<qreal>::max();
	for (const QLineF& segment : segments) {
		const QPointF along = segment.p2() - segment.p1();
		const qreal squared = QPointF::dotProduct(along, along);
		const qreal t = squared > 0.0 ? std::clamp(QPointF::dotProduct(point - segment.p1(), along) / squared, 0.0, 1.0) : 0.0;
		nearest = std::min(nearest, QLineF(point, segment.p1() + along * t).length());
	}
	return nearest;
}

// The distance from the line to the corner of a body of the train that is furthest from it; the largest distance when
// a body has no shape.
static qreal farthestCorner(const TrainItemGroup& train, const std::vector<QLineF>& segments) {
	qreal farthest = 0.0;
	for (const TrainBodyItem* body : *train.trainPolygonItemList) {
		if (body->polygon().isEmpty())
			return std::numeric_limits<qreal>::max();
		for (const QPointF& corner : body->polygon())
			farthest = std::max(farthest, distanceTo(segments, body->mapToScene(corner)));
	}
	return farthest;
}

// The centre of the middle line of the drawn bodies of a train, each piece weighted by its length, in scene coordinates.
// The first half of the corners of a body runs along one side from the front and the second half back along the other.
static QPointF drawnCentre(const TrainItemGroup& train) {
	QPointF sum;
	qreal drawn = 0.0;
	for (const TrainBodyItem* body : *train.trainPolygonItemList) {
		const QPolygonF polygon = body->mapToScene(body->polygon());
		const int corners = static_cast<int>(polygon.size());
		for (int i = 1; i < corners / 2; ++i) {
			const QPointF from = (polygon[i - 1] + polygon[corners - i]) / 2.0;
			const QPointF to = (polygon[i] + polygon[corners - 1 - i]) / 2.0;
			const qreal length = QLineF(from, to).length();
			sum += (from + to) * (length / 2.0);
			drawn += length;
		}
	}
	return drawn > 0.0 ? sum / drawn : QPointF();
}

// Whether the middle of the front or of the back of a body of a train lies within distance of one of the points, in
// scene coordinates.
static bool endNearCorner(const TrainItemGroup& train, const std::vector<QPointF>& points, qreal distance) {
	for (const TrainBodyItem* body : *train.trainPolygonItemList) {
		const QPolygonF polygon = body->mapToScene(body->polygon());
		const int corners = static_cast<int>(polygon.size());
		if (corners < 4)
			continue;
		for (const QPointF& end : {(polygon.first() + polygon.last()) / 2.0, (polygon[corners / 2 - 1] + polygon[corners / 2]) / 2.0})
			for (const QPointF& point : points)
				if (QLineF(end, point).length() < distance)
					return true;
	}
	return false;
}

// Records what apply() asks of its host, in order, and apart from that where the steps of a glide draw a train.
class RecordingHost final : public NetworkPresenter::FrameHost {
public:
	std::vector<std::string> calls;
	std::vector<QPointF> moves;
	QPointF placedAt;
	bool promoted = false;
	bool cameraMoves = false;

	bool isTrainOverlayPromoted(int) const override { return promoted; }
	void trainWillUpdate(int train) override { calls.push_back("willUpdate " + std::to_string(train)); }
	bool trainPlaced(int train, const QPointF& center) override {
		calls.push_back("placed " + std::to_string(train));
		placedAt = center;
		return cameraMoves;
	}
	void trainMoved(int, const QPointF& center) override { moves.push_back(center); }
	void trainHidden(int train) override { calls.push_back("hidden " + std::to_string(train)); }
	bool trainAdded(int train, bool firstLiveTrain) override {
		calls.push_back("added " + std::to_string(train) + (firstLiveTrain ? " first" : ""));
		return cameraMoves;
	}
	void signalsApplied() override { calls.push_back("signals"); }
	void trainsApplied(bool anyAdded, bool cameraMoved) override {
		calls.push_back(std::string("trains") + (anyAdded ? " added" : "") + (cameraMoved ? " moved" : ""));
	}
	void legendChanged() override { calls.push_back("legend"); }

	// The calls of one apply(), which are then forgotten.
	std::vector<std::string> take() {
		std::vector<std::string> taken;
		taken.swap(calls);
		return taken;
	}
};

using Calls = std::vector<std::string>;

// Follows train 0 with a camera, as the window does: the camera goes to the train as it is drawn at every update and at
// every step of its motion.
class FollowingHost final : public NetworkPresenter::FrameHost {
public:
	explicit FollowingHost(FollowCamera& camera) : m_camera(camera) {}

	bool isTrainOverlayPromoted(int train) const override { return train == 0; }
	void trainWillUpdate(int) override {}
	bool trainPlaced(int train, const QPointF& center) override { return follow(train, center, false); }
	void trainMoved(int train, const QPointF& center) override { follow(train, center, false); }
	void trainHidden(int) override {}
	bool trainAdded(int train, bool) override { return follow(train, QPointF(), true); }
	void signalsApplied() override {}
	void trainsApplied(bool, bool) override {}

	NetworkPresenter* presenter = nullptr;

private:
	bool follow(int train, const QPointF& center, bool snap) {
		if (train != 0 || !presenter)
			return false;
		m_camera.follow(snap ? presenter->trainCenter(train) : center, snap);
		return true;
	}

	FollowCamera& m_camera;
};

// A track line that counts how often it is painted.
class CountingTrack final : public TrackLineItem {
public:
	using TrackLineItem::TrackLineItem;
	int paints = 0;

	void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override {
		++paints;
		TrackLineItem::paint(painter, option, widget);
	}
};

// Counts how often the scene announces a change, which it does when an item asks to be painted again.
class SceneChanges {
public:
	explicit SceneChanges(QGraphicsScene& scene) {
		QObject::connect(&scene, &QGraphicsScene::changed, &m_context, [this]() { ++m_count; });
	}

	// The announcements since the last call, after the scene has delivered the changes that were waiting.
	int take() {
		for (int round = 0; round < 5; ++round)
			QApplication::processEvents();
		const int count = m_count;
		m_count = 0;
		return count;
	}

private:
	QObject m_context;
	int m_count = 0;
};

// Zooms the view of the fixture until a passenger figure is this many pixels high on the screen, which is what the
// platforms read when they choose between the counts and the figures, and refreshes them as every change of the view does,
// through the call that updateViewOverlays() makes.
template <typename Fixture>
static void zoomToFigures(Fixture& f, qreal pixels) {
	if (!f.view.scene()) {
		// The view is large, and its fit is far larger still, so that every scale in the tests is a zoom that keeps all of
		// the items in view.
		f.view.setScene(&f.scene);
		f.view.resize(20000, 15000);
		const QPointF centre = f.scene.itemsBoundingRect().center();
		f.view.fitToBounds(QRectF(centre.x() - 5e4, centre.y() - 3.75e4, 1e5, 7.5e4));
		PresenterAccess::view(f.presenter) = &f.view;
	}
	const qreal wanted = pixels / (PassengerItem::FigureHeight * f.presenter.presentationScale());
	f.view.zoomBy(wanted / std::abs(f.view.transform().m11()));
	PresenterAccess::applyPlatformVisibility(f.presenter);
}

// The infrastructure that the scene builder made for a run, as the window gives it to the canvas.
class RunGeometry final : public RuntimeGeometrySource {
public:
	explicit RunGeometry(const SimulationRun& run) : m_run(run) {}

	int trackCount() const override { return m_run.infra.numTrackLines; }
	const BlockSet& track(int index) const override { return m_run.infra.blockSets[index]; }
	int regionOfTrack(int index) const override { return m_run.infra.blockSets[index].region; }
	int stationCount() const override { return m_run.infra.numStations; }
	const Stations& station(int index) const override { return m_run.infra.stations[index]; }
	int connectionCount() const override { return m_run.infra.numConnections; }
	const Connections& connection(int index) const override { return m_run.infra.connections[index]; }
	int sectionCount() const override { return m_run.infra.numBlocks; }
	const Section& section(int index) const override { return m_run.infra.sections[static_cast<std::size_t>(index)]; }
	const Route* route(int index) const override {
		if (index < 0 || index >= static_cast<int>(m_run.infra.routes.size()))
			return nullptr;
		return &m_run.infra.routes[static_cast<std::size_t>(index)];
	}
	const StationPlatform* platform(const std::string&, const std::string&) const override { return nullptr; }
	bool passengerGui() const override { return false; }

private:
	const SimulationRun& m_run;
};

// Counts the paint events of a widget.
class PaintCounter : public QObject {
public:
	int count = 0;

	bool eventFilter(QObject*, QEvent* event) override {
		if (event->type() == QEvent::Paint)
			++count;
		return false;
	}
};

// The distance from a point to a polyline.
static qreal distanceToPolyline(const QPointF& point, const QPolygonF& line) {
	qreal nearest = line.isEmpty() ? std::numeric_limits<qreal>::max() : QLineF(point, line.first()).length();
	for (qsizetype index = 1; index < line.size(); ++index) {
		const QPointF start = line[index - 1];
		const QPointF along = line[index] - start;
		const qreal length2 = QPointF::dotProduct(along, along);
		const qreal t = length2 > 0 ? std::clamp(QPointF::dotProduct(point - start, along) / length2, 0.0, 1.0) : 0.0;
		nearest = std::min(nearest, QLineF(point, start + t * along).length());
	}
	return nearest;
}

// The data role that marks the items that the scene holds at some moment. An item without the mark was added later.
constexpr int kSeen = 99;

static int markItems(QGraphicsScene& scene) {
	const QList<QGraphicsItem*> items = scene.items();
	for (QGraphicsItem* item : items)
		item->setData(kSeen, true);
	return static_cast<int>(items.size());
}

struct ItemChanges {
	int added = 0;
	int removed = 0;
};

// The items that the scene gained and lost since markItems returned marked.
static ItemChanges itemChanges(QGraphicsScene& scene, int marked) {
	ItemChanges changes;
	for (const QGraphicsItem* item : scene.items())
		if (!item->data(kSeen).isValid())
			++changes.added;
	changes.removed = marked - (static_cast<int>(scene.items().size()) - changes.added);
	return changes;
}

// The passenger of each icon in the order in which the scene paints the icons, the last one on top.
static std::vector<std::string> paintedIcons(QGraphicsScene& scene) {
	std::vector<std::string> ids;
	for (QGraphicsItem* item : scene.items(Qt::AscendingOrder))
		if (const auto* icon = qgraphicsitem_cast<PassengerItem*>(item))
			ids.push_back(icon->passengerId);
	return ids;
}

// The passenger of each icon in the order of the platforms of the presenter and then of the passengers, which is the
// order in which a rebuild of all the icons would add them.
static std::vector<std::string> expectedIcons(const NetworkPresenter& presenter) {
	std::vector<std::string> ids;
	for (const PlatformItem* platform : PresenterAccess::allPlatforms(presenter))
		for (const PassengerItem* icon : platform->passengerIcons)
			ids.push_back(icon->passengerId);
	return ids;
}

static std::vector<std::string> iconIds(const PlatformItem& platform) {
	std::vector<std::string> ids;
	for (const PassengerItem* icon : platform.passengerIcons)
		ids.push_back(icon->passengerId);
	return ids;
}

// Where the figure at place i sits on a platform: in a row from the start of the bar at a fixed spacing, standing level
// just above the edge of the bar that is higher on the scene, centred on its place in the row.
static bool iconAt(const PlatformItem& platform, int i, qreal scale) {
	const QRectF rect = platform.rect();
	const qreal spacing = (PassengerItem::FigureWidth + 3.0) * scale;
	const qreal x = rect.left() + spacing * (i + 0.5);
	const QPointF axis = platform.mapToScene(QPointF(x, rect.center().y()));
	const QPointF towardsTop = platform.mapToScene(QPointF(x, rect.top())) - axis;
	const QPointF stand = axis + (towardsTop.y() <= 0 ? towardsTop : -towardsTop) - QPointF(0.0, 4.0 * scale);
	const QPointF at = platform.passengerIcons[i]->pos();
	return near(at.x(), stand.x() - PassengerItem::FigureWidth * scale / 2) && near(at.y(), stand.y() - PassengerItem::FigureHeight * scale);
}

// The line the presenter draws for the arc, from its start node to its end node; an empty line when it draws none.
static QLineF drawnArc(NetworkPresenter& presenter, const Arc& arc) {
	for (const TrackLineItem* item : PresenterAccess::allArcs(presenter))
		if (item->arc == &arc)
			return item->line();
	return {};
}

// Whether the platform is parallel, within half a degree, to direction, a unit vector that points to the right, with its
// centre 1.15 times size from node, the point where the node is drawn, on the upper side of the track.
static bool platformAlong(const PlatformItem& platform, const QPointF& node, const QPointF& direction, qreal size) {
	const QRectF rect = platform.rect();
	const QLineF axis(platform.mapToScene(QPointF(rect.left(), rect.center().y())),
		platform.mapToScene(QPointF(rect.right(), rect.center().y())));
	const QPointF centre = platform.mapToScene(rect.center());
	const QPointF expected = node + QPointF(direction.y(), -direction.x()) * 1.15 * size;
	return std::fabs(axis.dx() * direction.y() - axis.dy() * direction.x()) < axis.length() * std::sin(qDegreesToRadians(0.5))
		&& near(centre.x(), expected.x()) && near(centre.y(), expected.y());
}

// The fields of the source that hold a place on the canvas: the levels of the tracks and the regions of the stations with
// their positions in each, a map as its keys and values.
static std::vector<double> canvasFields(const RuntimeGeometrySource& source) {
	std::vector<double> fields;
	for (int track = 0; track < source.trackCount(); ++track)
		fields.push_back(source.track(track).graphID);
	for (int index = 0; index < source.stationCount(); ++index) {
		const Stations& station = source.station(index);
		fields.push_back(static_cast<double>(station.regions.size()));
		fields.insert(fields.end(), station.regions.begin(), station.regions.end());
		fields.push_back(static_cast<double>(station.regionX.size()));
		for (const auto& [key, value] : station.regionX) {
			fields.push_back(key);
			fields.push_back(value);
		}
	}
	return fields;
}

using Ids = std::vector<std::string>;

// The passengers `ids` as a platform lists them, and the platform counts as many.
static void listPassengers(GuiPlatformState& platform, const Ids& ids) {
	platform.passengers.clear();
	for (const std::string& id : ids) platform.passengers.push_back({id, "waiting", "P1", "T1", "A"});
	platform.passengerCount = static_cast<int>(ids.size());
}

static GuiPlatformState platformWith(const std::string& station, const std::string& id, int maxVolume, const Ids& ids) {
	GuiPlatformState platform;
	platform.stationId = station;
	platform.platformId = id;
	platform.maxVolume = maxVolume;
	listPassengers(platform, ids);
	return platform;
}

// Whether the presenter holds no item and points to none, the way a new presenter does.
static bool presenterEmpty(const NetworkPresenter& presenter) {
	return presenter.runTrains().isEmpty() && PresenterAccess::trainBadges(presenter).isEmpty() && !presenter.trainsMoving()
		&& presenter.runSignals().isEmpty() && PresenterAccess::signalsByAheadId(presenter).empty() && PresenterAccess::signalDecorations(presenter).isEmpty()
		&& PresenterAccess::allArcs(presenter).isEmpty() && PresenterAccess::tracksBySectionId(presenter).empty()
		&& PresenterAccess::arcsByStart(presenter).empty() && PresenterAccess::activeTrackItems(presenter).empty() && PresenterAccess::allPlatforms(presenter).isEmpty()
		&& PresenterAccess::connectionsByTracks(presenter).empty() && PresenterAccess::occupiedConnections(presenter).empty()
		&& presenter.stationOverlays().isEmpty() && PresenterAccess::stationDecorations(presenter).isEmpty() && PresenterAccess::stationLabels(presenter).isEmpty()
		&& PresenterAccess::stationPictures(presenter).isEmpty() && PresenterAccess::vcMessageItems(presenter).isEmpty() && !PresenterAccess::inspectedSignal(presenter)
		&& !presenter.selectedTrain() && !PresenterAccess::trainPaxInfoItem(presenter) && !PresenterAccess::paxIconItem(presenter) && !PresenterAccess::paxIconInfoItem(presenter)
		&& !presenter.hasHighlight();
}

// A presenter that draws the run of a FakeGeometry on a scene of its own.
struct RunFixture {
	const SceneModel model;
	NetworkScene scene{nullptr};
	// The view that zoomToFigures() gives the presenter; until then the presenter has none.
	NetworkView view;
	NetworkPresenter presenter{&scene, nullptr};
	FakeGeometry* source = nullptr;

	RunFixture() {
		auto fake = std::make_unique<FakeGeometry>();
		source = fake.get();
		presenter.setGeometrySource(std::move(fake));
	}
};

// A line of eight sections of 2 km, with signalling areas along it of level 0 up to 4 km, 2 up to 8 km, 3 up to 12 km and 4
// up to its end, on the canvas as the window shows it: first the preview, then a run on it.
struct LevelsFixture {
	SceneModel model = loadScene(QFINDTESTDATA("fixtures/scenes/line").toStdString()).scene;
	SimulationRun run;
	NetworkScene scene{nullptr};
	// Connected before anything is drawn: a scene whose view has not painted yet announces nothing to a later listener.
	SceneChanges changes{scene};
	NetworkView view;
	NetworkPresenter presenter{&scene, &view};

	LevelsFixture() {
		view.setScene(&scene);
		view.resize(800, 600);
		model.signallingAreas = {{"level0", 0.0, 4.0, 0, ""}, {"level2", 4.0, 8.0, 2, ""}, {"level3", 8.0, 12.0, 3, ""},
			{"level4", 12.0, 16.0, 4, ""}};
		presenter.showPreview(model);
	}
	~LevelsFixture() { presenter.clear(); }

	// Draws the run of the model in place of the preview. False when the model does not build.
	bool showRun() {
		if (hasErrors(buildInfrastructureAndSignallingFromScene(run, model)))
			return false;
		presenter.clear();
		presenter.setGeometrySource(std::make_unique<RunGeometry>(run));
		presenter.showRuntime(model);
		return true;
	}

	// The signal at the border at km that faces left or right, or null.
	SignalItem* signalAt(double km, bool reversed) {
		for (QGraphicsItem* item : PresenterAccess::signalDecorations(presenter))
			if (auto* signal = qgraphicsitem_cast<SignalItem*>(item); signal && signal->X == km && signal->reversedDirection == reversed)
				return signal;
		return nullptr;
	}

	// A step of the run in which every section has a proceed signal in both directions, and the signals to the right that
	// protect `failed` have failed.
	static GuiSimulationSnapshot stepWithFailed(const std::vector<std::string>& failed) {
		GuiSimulationSnapshot snapshot;
		snapshot.timestep = 10;
		for (int section = 0; section < 8; ++section)
			for (const bool reversed : {false, true}) {
				const std::string id = "@" + std::to_string(section) + "-B0@";
				snapshot.signalStates.push_back({id, 180, reversed, 0,
					!reversed && std::find(failed.begin(), failed.end(), id) != failed.end()});
			}
		return snapshot;
	}

	// What stands at the borders without a failure.
	static QStringList marks() {
		return {"2 km: head, head", "4 km: head, board", "6 km: board, board", "8 km: board, none", "10 km: none, none",
			"12 km: none, none", "14 km: none, none"};
	}
};

// A run on which a test places the trains by hand, to read which track they turn red.
struct OccupiedFixture : LevelsFixture {
	GuiSimulationSnapshot snapshot;

	OccupiedFixture() { snapshot.timestep = 10; }

	// A train of these metres on the route with this index, with its head at headKm along the route.
	static GuiTrainState trainOn(int route, double headKm, double metres) {
		GuiTrainState train = trainAt(headKm);
		train.routeIndex = route;
		train.length = metres;
		return train;
	}

	// The red track after a step with these trains: the red parts of each arc as the track and the X in km, such as
	// "B0 2-4", and then the red connections by their id.
	QStringList redUnder(const std::vector<GuiTrainState>& trains, NetworkPresenter::Playback playback = NetworkPresenter::Playback::Replay) {
		snapshot.trains = trains;
		for (std::size_t index = 0; index < trains.size(); ++index)
			snapshot.trains[index].index = static_cast<int>(index);
		presenter.apply(snapshot, playback);
		QStringList red;
		for (const TrackLineItem* item : PresenterAccess::allArcs(presenter)) {
			const double start = item->arc->startNode.X;
			const double length = item->arc->endNode.X - start;
			for (const auto& part : item->occupiedParts())
				red << QStringLiteral("%1 %2-%3").arg(QString::fromStdString(presenter.sceneTrackId(item->track))).arg(start + part.first * length).arg(start + part.second * length);
		}
		for (const auto& entry : PresenterAccess::connectionsByTracks(presenter))
			if (entry.second->isOccupied())
				red << QString::fromStdString(entry.second->connection->ID);
		return red;
	}

	// How often the scene announces a change when the step is shown again.
	int changesOfSameStep() {
		changes.take();
		presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
		return changes.take();
	}
};

// The motion of a live train across updates, on the clock of the test, which runs the steps by hand. The track of this
// source runs along x in metres.
struct MotionFixture : RunFixture {
	qint64 now = 0;
	GuiSimulationSnapshot snapshot;

	MotionFixture() {
		presenter.setClock([this]() { return now; });
		presenter.showRuntime(model);
		snapshot.timestep = 0;
	}

	~MotionFixture() {
		presenter.setClock({});
		presenter.clear();
	}

	// Delivers the train with its head at headKm. The tail of a train that is still entering its route has no position,
	// as in a run.
	void update(double headKm) {
		GuiTrainState state = trainAt(headKm);
		if (headKm < 0.1)
			state.wagonTailPositions = {-1.0};
		snapshot.timestep += 1;
		snapshot.trains = {state};
		presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	}

	// The x of the head of the train as it is drawn; not a number when its body has no shape.
	double drawnHead() const {
		const TrainBodyItem* body = presenter.runTrains()[0]->trainPolygonItemList->at(0);
		const QPolygonF polygon = body->polygon();
		return polygon.isEmpty() ? std::numeric_limits<double>::quiet_NaN() : body->mapToScene(polygon.first()).x();
	}
};

// A run on the tracks T and U of a crossover whose connection runs from T at 4 km to U at 4.005 km, 5 m along the
// tracks. U is drawn 135 m beside T, and a body is 30 m wide and its wagon 50 m long: in Netherlands, where most
// connections are 10 m long, one level is about 67 m and a body about 15 m wide on the canvas. So the connection is
// drawn steep and many times longer than the distance along the tracks that a train covers on it. The positions along
// the route are its X.
struct ShortCrossover {
	static constexpr double startKm = 4.0;
	static constexpr double endKm = 4.005;
	QGraphicsScene scene;
	NetworkView view;
	NetworkPresenter presenter{&scene, &view};
	FakeGeometry* source = nullptr;
	SceneModel model;
	const TrackPreviewLine* first = nullptr;
	const TrackPreviewLine* second = nullptr;
	GuiSimulationSnapshot snapshot;

	ShortCrossover() {
		view.setScene(&scene);
		view.resize(400, 300);
		auto geometry = std::make_unique<FakeGeometry>();
		source = geometry.get();
		geometry->makeCrossover(endKm);
		geometry->addCrossoverConnection();
		presenter.setGeometrySource(std::move(geometry));
		model.tracks = {{"T"}, {"U"}};
		model.nodes = {{"T.a", "T", 0.0, 0.0}, {"T.c", "T", startKm, 0.0}, {"T.b", "T", 10.0, 0.0}, {"U.a", "U", 0.0, 0.135},
			{"U.c", "U", endKm, 0.135}, {"U.b", "U", 10.0, 0.135}};
		model.arcs = {{"T.1", "T", "T.a", "T.c", 0.0, 0.0, 12.0}, {"T.2", "T", "T.c", "T.b", 0.0, 0.0, 12.0},
			{"U.1", "U", "U.a", "U.c", 0.0, 0.0, 12.0}, {"U.2", "U", "U.c", "U.b", 0.0, 0.0, 12.0}};
		model.connections = {{"c", "T.c", "U.c"}};
		presenter.showPreview(model);
		presenter.showRuntime(model);
		view.fitToBounds(scene.itemsBoundingRect());
		first = presenter.trackLine("T");
		second = presenter.trackLine("U");
		snapshot.timestep = 10;
	}

	~ShortCrossover() { presenter.clear(); }

	// Places a train of three wagons of 50 m with its head the given metres along the route, as a replay frame does.
	void place(double headMetres) {
		snapshot.timestep += 1;
		snapshot.trains = {trainOfWagons(3, headMetres / 1000.0, 50.0)};
		presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	}

	// The point of the drawn track at the position along the route in metres: on T up to the connection, on the
	// connection in proportion to the X, and on U after it.
	QPointF drawnAt(double metres) const {
		const double km = metres / 1000.0;
		if (km <= startKm)
			return linePointAt(*first, km);
		if (km >= endKm)
			return linePointAt(*second, km);
		const QPointF start = linePointAt(*first, startKm);
		return start + (linePointAt(*second, endKm) - start) * ((km - startKm) / (endKm - startKm));
	}

	// The direction of the drawn track at the position along the route in metres, which is not an end of the connection.
	QPointF directionAt(double metres) const {
		const double km = metres / 1000.0;
		QPointF along;
		if (km < startKm)
			along = linePointAt(*first, startKm) - linePointAt(*first, startKm - 0.1);
		else if (km > endKm)
			along = linePointAt(*second, endKm + 0.1) - linePointAt(*second, endKm);
		else
			along = linePointAt(*second, endKm) - linePointAt(*first, startKm);
		return along / std::hypot(along.x(), along.y());
	}
};

class TestRuntimeCanvas : public QObject {
	Q_OBJECT

private slots:
	void initTestCase();
	void drawsNothingWithoutSource();
	void drawsGeometryOfSource();
	void virtualStationGetsNoPlatformBar();
	void applyShowsStepsOfRun();
	void trainOnUndrawnTrackShowsNoPassengers();
	void passengersOnBoardKeepTheirGroup();
	void badgeShowsLoadWithPassengerLayer();
	void headTooltipFollowsAspect();
	void stepTouchesOnlyWhatItChanges();
	void paintsOnlyTracksThatChangeState();
	void sectionsUnderTrainsAreRed();
	void onlyTrainsInTheNetworkTurnTrackRed();
	void sectionsAtSwitchesAreRedWithTheirConnection();
	void platformShowsBoundedIcons();
	void platformBarShowsCrowdingGauge();
	void zoomSwitchesCountAndFigures();
	void stationShowsWaitingCountInFarLook();
	void stationPillCountsPlatformWithTwoNodesOnce();
	void waitingFiguresWearTheBadgeOfTheirGroup();
	void stationCalloutListsDestinationsAndCalls();
	void stationCalloutOpensFromClicksAndCloses();
	void stationCountAndBarOpenTheMenuOfTheirStation();
	void stationCalloutClosesWithTheStationLayer();
	void stationCalloutHasATooltipForEachPart();
	void stationCalloutPlacesBelowAtTopOfView();
	void stationCalloutStaysInSceneIndex();
	void passengerMarkRingsTheFigureOrItsPlatform();
	void stationCalloutListsTwentyDestinationsAndScrolls();
	void trainGlidesAlongBentLine();
	void trainRunsOverCrossover();
	void wagonKeepsWidthOverShortConnection();
	void badgeStaysAtCentreOverShortConnection();
	void trainCentreStepsOverJoin();
	void drawsOnlyTrainsNearVisibleScene();
	void enteringTrainGlidesOnward();
	void glideStartsAtSectionEnd();
	void steadyRhythmGivesEvenSpeed();
	void replayPlayGlidesOverStep();
	void replaySeekPlacesAtOnce();
	void irregularGapsNeverMoveTrainBack();
	void longGapDoesNotSlowGlides();
	void updateLeavesGlidingTrainInPlace();
	void updatesDoNotHoldOffSteps();
	void unevenUpdatesGiveEvenSpeed();
	void stoppingTrainReachesItsPlace();
	void newRouteOrDirectionPlacesTrainAtOnce();
	void followedTrainMovesViewEvenly();
	void findsTrainsByIndex();
	void roundsLeaveNothingBehind();
	void headsUseSceneLabels();
	void doubleSwitchDrawsMiddleArc();
	void platformLiesAlongDiagonalTrack();
	void levelWithoutStationGeometryIsDrawnHigher();
	void runPutsPicturesWherePreviewDoes();
	void drawsRunAlongBendOfStations();
	void showingRunAgainLaysItOutAnew();
	void marksSectionsOfRun();
	void drawsTrackClosureOverlaysAndExports();
	void selectedClosurePreviewDoesNotLeakIntoRunOrReplay();
	void drawsSpeedRestrictionWithItsLimit();
	void bordersFollowTheLevelOfTheSectionAhead_data();
	void bordersFollowTheLevelOfTheSectionAhead();
	void markerBoardsPointAtTheirTrack_data();
	void markerBoardsPointAtTheirTrack();
	void failedSignalShowsAtEveryLevel();
	void signalLayerHidesBoardsAndTicks();
	void clicksPickWhatStandsAtTheBorder_data();
	void clicksPickWhatStandsAtTheBorder();
	void findListsWhatStandsAtTheBorder();
};

void TestRuntimeCanvas::initTestCase() {
	// The entity icons are resources of the application, which this test does not have.
	QLoggingCategory::setFilterRules(QStringLiteral("qt.svg.warning=false"));
}

// Without a source nothing of a run is drawn.
void TestRuntimeCanvas::drawsNothingWithoutSource() {
	const SceneModel model;
	QGraphicsScene scene;
	NetworkPresenter presenter(&scene, nullptr);
	presenter.showRuntime(model);
	QVERIFY2(scene.items().isEmpty(), "a presenter without a source draws nothing");
}

void TestRuntimeCanvas::drawsGeometryOfSource() {
	RunFixture f;
	const SceneModel& model = f.model;
	QGraphicsScene& scene = f.scene;
	NetworkPresenter& presenter = f.presenter;
	FakeGeometry* const source = f.source;
	qsizetype drawnItems = 0;
	for (int cycle = 0; cycle < 3; ++cycle) {
		source->passengers = cycle > 0;
		presenter.showRuntime(model);
		// The run draws both arcs and both stations of the source.
		QCOMPARE(PresenterAccess::allArcs(presenter).size(), qsizetype(2));
		QCOMPARE(presenter.stationOverlays().size(), qsizetype(2));
		// The run draws one signal with a head for each direction at the border of the block sections.
		QCOMPARE(presenter.runSignals().size(), qsizetype(2));
		QCOMPARE(PresenterAccess::signalDecorations(presenter).size(), qsizetype(6));
		// The signals are indexed by the section ahead of them.
		QCOMPARE(PresenterAccess::signalsByAheadId(presenter).size(), std::size_t(2));
		QCOMPARE(PresenterAccess::signalsByAheadId(presenter).count("s0"), std::size_t(1));
		QCOMPARE(PresenterAccess::signalsByAheadId(presenter).count("s1"), std::size_t(1));
		// The run draws the platform with or without passengers.
		QCOMPARE(PresenterAccess::allPlatforms(presenter).size(), qsizetype(1));
		PlatformItem* const platform = PresenterAccess::allPlatforms(presenter).value(0);
		// The counter and the details of the platform come only with the passengers. The platform takes its details from
		// the source and has a counter only in a run with passengers.
		if (platform == nullptr)
			QFAIL("the run draws no platform");
		if (source->passengers) {
			QCOMPARE(platform->stationId, "B");
			QCOMPARE(platform->platformId, "P1");
			QCOMPARE(platform->capacity(), 40);
			if (platform->textIcon == nullptr)
				QFAIL("the run with passengers draws no counter");
			// The count says how many passengers wait on the platform, and its tooltip also how many it holds.
			QCOMPARE(platform->textIcon->toPlainText(), "7");
			QCOMPARE(platform->toolTip(), "7 waiting (capacity 40)");
			QVERIFY(platform->gauge());
		} else {
			QVERIFY(platform->stationId.empty());
			QCOMPARE(platform->capacity(), 0);
			QVERIFY(!platform->textIcon);
			QVERIFY(!platform->gauge());
		}
		// The platform of a level track is level, above its node.
		QCOMPARE_EQ(platform->rotation(), 0.0);
		QVERIFY(platformAlong(*platform, drawnArc(presenter, source->track(0).member[1]).p2(), QPointF(1, 0),
			presenter.station_node_size * presenter.presentationScale()));
		// The bar shows with the stations in the near look; its count shows with it until the zoom brings the figures.
		const auto counterShown = [platform]() { return platform && platform->textIcon && platform->textIcon->isVisible(); };
		// The platform and its counter are hidden in the far look.
		QVERIFY(!platform->isVisible());
		QVERIFY(!counterShown());
		PresenterAccess::setStationNearLook(presenter, true);
		// The platform shows in the near look.
		QVERIFY(platform->isVisible());
		QCOMPARE(counterShown(), source->passengers);
		PresenterAccess::stationLayerVisible(presenter) = false;
		PresenterAccess::setStationNearLook(presenter, true);
		QVERIFY2(!platform->isVisible(), "the platform hides with the stations");
		PresenterAccess::stationLayerVisible(presenter) = true;

		presenter.paintTrain(trainAt(7.5), model, false);
		// The train and its badge are added.
		QCOMPARE(presenter.runTrains().size(), qsizetype(1));
		QVERIFY(PresenterAccess::trainBadges(presenter).contains(0));
		QVERIFY2(bodyAt(presenter, 7.5), "the body of the train lies on the track line of the source");
		// The body follows the train.
		QVERIFY(presenter.getTrainPolygonItemList(presenter.runTrains()[0]->trainPolygonItemList, trainAt(8.0)));
		QVERIFY(bodyAt(presenter, 8.0));
		QPolygonF none;
		GuiTrainState lost = trainAt(7.5);
		lost.routeIndex = 5;
		presenter.getTrainPolygon(&none, 0, lost);
		QVERIFY2(none.isEmpty(), "a train on a route that the source does not have has no shape");

		if (cycle == 0) {
			drawnItems = scene.items().size();
		} else {
			// The passengers add only the counter of the platform.
			QCOMPARE(scene.items().size(), drawnItems + 1);
		}
		presenter.clear();
		// Clear leaves nothing of the run.
		QVERIFY(scene.items().isEmpty());
		QVERIFY(PresenterAccess::allArcs(presenter).isEmpty());
		QVERIFY(presenter.runSignals().isEmpty());
		QVERIFY(PresenterAccess::signalsByAheadId(presenter).empty());
		QVERIFY(presenter.runTrains().isEmpty());
		QVERIFY(PresenterAccess::trainBadges(presenter).isEmpty());
		QVERIFY(PresenterAccess::allPlatforms(presenter).isEmpty());
		QVERIFY(presenter.stationOverlays().isEmpty());
	}
}

// A virtual station gets no platform bar, as it gets no overlay.
void TestRuntimeCanvas::virtualStationGetsNoPlatformBar() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	FakeGeometry* const source = f.source;
	source->passengers = true;
	Node& middle = source->track(0).member[0].endNode;
	middle.stationName = "virtualLink";
	middle.stationPlatformId = "P2";
	presenter.showRuntime(f.model);
	// A virtual station gets no platform bar.
	QCOMPARE(PresenterAccess::allPlatforms(presenter).size(), qsizetype(1));
	QCOMPARE(PresenterAccess::allPlatforms(presenter).value(0)->node, &source->track(0).member[1].endNode);
	presenter.clear();
}

// apply() shows the steps of a run on the items that showRuntime drew, on the clock of the test.
void TestRuntimeCanvas::applyShowsStepsOfRun() {
	RunFixture f;
	QGraphicsScene& scene = f.scene;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	RecordingHost host;
	presenter.setFrameHost(&host);
	qint64 now = 0;
	presenter.setClock([&now]() { return now; });
	SignalItem* const head = PresenterAccess::signalsByAheadId(presenter)["s0"].front();
	TrackLineItem* const track = PresenterAccess::arcsByStart(presenter).at({0, 5.0});
	PlatformItem* const platform = PresenterAccess::allPlatforms(presenter).value(0);
	const auto platformText = [platform]() { return platform->toolTip(); };

	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.trains = {trainAt(7.5)};
	snapshot.signalStates = {GuiSignalState{"s0", 75, head->reversedDirection, 3, false}};
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2"})};

	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// A live step reports the signals, then each train, then the end of the trains to the host.
	QCOMPARE(host.take(), Calls({"signals", "willUpdate 0", "added 0 first", "trains added"}));
	// A train of the step that is not on the canvas is added.
	QCOMPARE(presenter.runTrains().size(), qsizetype(1));
	QVERIFY(bodyAt(presenter, 7.5));
	// The head of a signal shows the state of its section.
	QCOMPARE(head->aspectCode(), 75);
	// A head without a state shows nothing.
	QCOMPARE(presenter.runSignals().size(), qsizetype(2));
	QCOMPARE_NE(presenter.runSignals()[0], presenter.runSignals()[1]);
	QCOMPARE((presenter.runSignals()[0] == head ? presenter.runSignals()[1] : presenter.runSignals()[0])->aspectCode(),
		kGuiSignalUnavailable);
	// The track of the section that the train stands in shows as occupied.
	QCOMPARE(track->operationalState(), TrackOperationalState::Occupied);
	// The platform shows its passengers.
	QCOMPARE(platform->passengerIcons.size(), qsizetype(2));
	QCOMPARE(platformText(), "2 waiting (capacity 40)");
	// The figures of the passengers on the platform show only where its bar shows, zoomed in, with the passenger layer.
	const auto iconsShown = [platform](bool shown) {
		return std::all_of(platform->passengerIcons.cbegin(), platform->passengerIcons.cend(),
			[shown](const PassengerItem* icon) { return icon->isVisible() == shown; });
	};
	// The passengers on a hidden platform bar are hidden.
	QVERIFY(!platform->isVisible());
	QVERIFY(iconsShown(false));
	PresenterAccess::setStationNearLook(presenter, true);
	// The bar shows in the near look with the count of its passengers, and the figures wait for the zoom.
	QVERIFY(platform->isVisible());
	QVERIFY(iconsShown(false));
	QVERIFY(platform->textIcon->isVisible());
	QCOMPARE(platform->textIcon->toPlainText(), "2");
	zoomToFigures(f, 24.0);
	// Zoomed in, the figures show and the count goes, without another step.
	QVERIFY(iconsShown(true));
	QVERIFY(!platform->textIcon->isVisible());
	// The details of a selected passenger go with its icon, also when the next step paints them again.
	PassengerItem* const selected = platform->passengerIcons[0];
	presenter.paintPassengerInfoIcon(selected, passengerStateIn(&snapshot, selected->passengerId), false);
	// The details of a selected passenger show.
	if (PresenterAccess::paxIconInfoItem(presenter) == nullptr)
		QFAIL("the details of the selected passenger are not drawn");
	QVERIFY(PresenterAccess::paxIconInfoItem(presenter)->isVisible());
	PresenterAccess::paxIconInfoItem(presenter)->setData(0, QStringLiteral("kept"));
	PresenterAccess::setStationNearLook(presenter, false);
	presenter.updatePaxIconInfo(&snapshot, NetworkPresenter::Playback::Live);
	// They hide with the icon in the far look. Painting the details again keeps their group.
	if (PresenterAccess::paxIconInfoItem(presenter) == nullptr)
		QFAIL("the details of the selected passenger are gone after the step");
	QVERIFY(!PresenterAccess::paxIconInfoItem(presenter)->isVisible());
	QCOMPARE(PresenterAccess::paxIconInfoItem(presenter)->data(0), QVariant(QStringLiteral("kept")));
	PresenterAccess::setStationNearLook(presenter, true);
	QVERIFY2(PresenterAccess::paxIconInfoItem(presenter)->isVisible(), "they show again with the icon");
	presenter.removePaxInfoIcon();
	presenter.clearSelectedPassengerIcon();
	PresenterAccess::passengerLayerVisible(presenter) = false;
	PresenterAccess::applyPlatformVisibility(presenter);
	// The passenger layer hides them and not the bar.
	QVERIFY(platform->isVisible());
	QVERIFY(iconsShown(false));
	PresenterAccess::passengerLayerVisible(presenter) = true;
	PresenterAccess::stationLayerVisible(presenter) = false;
	PresenterAccess::applyPlatformVisibility(presenter);
	// The station layer hides the bar and its passengers.
	QVERIFY(!platform->isVisible());
	QVERIFY(iconsShown(false));
	PresenterAccess::stationLayerVisible(presenter) = true;
	PresenterAccess::setStationNearLook(presenter, false);

	snapshot.timestep = 11;
	snapshot.trains = {trainAt(8.0)};
	snapshot.signalStates.clear();
	listPassengers(snapshot.platforms[0], {"p1"});
	snapshot.virtualCouplingMessages = {GuiVirtualCouplingState{11, "T1", "message"}};
	host.promoted = true;
	host.cameraMoves = true;
	now = 100;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// A train on the canvas is placed, and the host hears whether the camera moved.
	QCOMPARE(host.take(), Calls({"signals", "willUpdate 0", "placed 0", "trains moved"}));
	// A head keeps no earlier aspect.
	QCOMPARE(head->aspectCode(), kGuiSignalUnavailable);
	// The platform shows the passengers that are left.
	QCOMPARE(platform->passengerIcons.size(), qsizetype(1));
	QCOMPARE(platformText(), "1 waiting (capacity 40)");
	// The message of a virtual coupling shows above the train.
	QVERIFY(PresenterAccess::vcMessageItems(presenter).contains(0));
	QVERIFY(PresenterAccess::vcMessageItems(presenter)[0]->isVisible());
	// It shows by itself, so it stays under the station names, and over the train and its speed. The message of a virtual
	// coupling is stacked over the train and its speed and under the station names.
	QVERIFY(PresenterAccess::vcMessageItems(presenter).contains(0));
	if (PresenterAccess::trainBadges(presenter).value(0) == nullptr)
		QFAIL("the train has no badge");
	QCOMPARE_LT(PresenterAccess::vcMessageItems(presenter)[0]->zValue(), StationNameItem::NameZValue);
	QCOMPARE_GT(PresenterAccess::vcMessageItems(presenter)[0]->zValue(), PresenterAccess::trainBadges(presenter).value(0)->zValue());
	QCOMPARE_GT(PresenterAccess::trainBadges(presenter).value(0)->zValue(), presenter.runTrains()[0]->zValue());
	// The host decides whether the badge of a train is promoted.
	QVERIFY(PresenterAccess::trainBadges(presenter).value(0)->isPromoted());
	// A live train glides to its new place, from where it was drawn.
	QVERIFY(presenter.trainMoving(0));
	QVERIFY(bodyAt(presenter, 7.5));
	// The badge goes to the centre of the train and the callouts to its front, as it is drawn at each step.
	presenter.paintTrainPassengerInfo(presenter.runTrains()[0]);
	const auto onTrain = [&presenter](double headKm) {
		const auto at = [](const QGraphicsItem* item, const QPointF& point) {
			return item && QLineF(item->pos(), point).length() < 1e-6;
		};
		const QPointF front(headKm * 1000.0, 0.0);
		return bodyAt(presenter, headKm) && at(PresenterAccess::trainBadges(presenter).value(0), presenter.runTrains()[0]->sceneBoundingRect().center())
			&& at(PresenterAccess::vcMessageItems(presenter).value(0), front) && at(PresenterAccess::trainPaxInfoItem(presenter), front);
	};
	bool withTrain = onTrain(7.5);
	// half way through the glide of 500 ms, five times the interval between the two updates
	now += 250;
	presenter.stepTrains();
	withTrain &= onTrain(7.75) && presenter.trainMoving(0);
	now += 250;
	presenter.stepTrains();
	withTrain &= onTrain(8.0) && !presenter.trainMoving(0);
	QVERIFY2(withTrain, "the badge, the message of a virtual coupling and the passengers on board move with the train");
	presenter.removeTrainPaxInfoIcon();
	presenter.clearSelectedTrain();

	snapshot.timestep = 12;
	snapshot.trains = {trainAt(8.5)};
	snapshot.virtualCouplingMessages.clear();
	presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	// A replay step reports the same calls.
	QCOMPARE(host.take(), Calls({"signals", "willUpdate 0", "placed 0", "trains moved"}));
	// A replay step places the train without gliding.
	QVERIFY(!presenter.trainsMoving());
	QVERIFY(bodyAt(presenter, 8.5));
	// A message that the step does not carry is hidden.
	QVERIFY(PresenterAccess::vcMessageItems(presenter).contains(0));
	QVERIFY(!PresenterAccess::vcMessageItems(presenter)[0]->isVisible());

	snapshot.trains[0].outOfSimulation = true;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// A train that has left is hidden.
	QCOMPARE(host.take(), Calls({"signals", "willUpdate 0", "hidden 0", "trains"}));
	QVERIFY2(!presenter.runTrains()[0]->isVisible(), "the item of a train that has left is not shown");
	// The track that is no longer occupied is free again.
	QCOMPARE(track->operationalState(), TrackOperationalState::Free);

	snapshot.trains = {trainAt(7.5)};
	presenter.setFrameHost(nullptr);
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// A presenter without a host still shows the step.
	QVERIFY(host.take().empty());
	QVERIFY(presenter.runTrains()[0]->isVisible());
	QVERIFY(bodyAt(presenter, 7.5));

	snapshot.trains = {trainAt(8.0)};
	now += 100;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QVERIFY2(presenter.trainsMoving(), "the train glides on to its next place");
	presenter.clear();
	// Clear stops the motion of the trains.
	QVERIFY(!presenter.trainsMoving());
	QVERIFY(scene.items().isEmpty());
	presenter.setClock({});
}

// A selected train on a track that is not drawn shows no passengers on board, and stays selected.
void TestRuntimeCanvas::trainOnUndrawnTrackShowsNoPassengers() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.trains = {trainAt(7.5)};
	presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	TrainItemGroup* const train = presenter.runTrains().value(0);
	if (train == nullptr)
		QFAIL("the step draws no train");
	presenter.paintTrainPassengerInfo(train);
	// A selected train shows its passengers on board.
	QCOMPARE(presenter.selectedTrain(), train);
	QVERIFY(PresenterAccess::trainPaxInfoItem(presenter));
	snapshot.timestep = 11;
	snapshot.trains[0].routeIndex = 2;
	presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	// A selected train on a track that is not drawn shows no passengers on board.
	QVERIFY(!train->isVisible());
	QCOMPARE(presenter.selectedTrain(), train);
	QVERIFY(!PresenterAccess::trainPaxInfoItem(presenter));
	presenter.paintTrainPassengerInfo(train);
	// A train on a track that is not drawn shows no passengers on board when it is selected.
	QCOMPARE(presenter.selectedTrain(), train);
	QVERIFY(!PresenterAccess::trainPaxInfoItem(presenter));
	presenter.clear();
}

// The passengers on board of a selected train stay in one group from step to step, whose text follows them.
void TestRuntimeCanvas::passengersOnBoardKeepTheirGroup() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.trains = {trainAt(7.5)};
	snapshot.trains[0].currentOnboardPassengers = 3;
	snapshot.trains[0].maxOnboardPassengers = 40;
	presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	TrainItemGroup* const train = presenter.runTrains().value(0);
	if (train == nullptr)
		QFAIL("the step draws no train");
	presenter.paintTrainPassengerInfo(train);
	const auto calloutText = [&presenter]() {
		if (PresenterAccess::trainPaxInfoItem(presenter))
			for (QGraphicsItem* child : PresenterAccess::trainPaxInfoItem(presenter)->childItems())
				if (const auto* text = qgraphicsitem_cast<QGraphicsTextItem*>(child))
					return text->toPlainText();
		return QString();
	};
	// A selected train shows its passengers on board.
	QCOMPARE(calloutText(), QStringLiteral("3 of 40 on board"));
	if (PresenterAccess::trainPaxInfoItem(presenter))
		PresenterAccess::trainPaxInfoItem(presenter)->setData(0, QStringLiteral("kept"));
	snapshot.timestep = 11;
	snapshot.trains[0].currentOnboardPassengers = 5;
	presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	// The next step keeps the group and gives it the new number of passengers.
	QVERIFY(PresenterAccess::trainPaxInfoItem(presenter));
	QCOMPARE(PresenterAccess::trainPaxInfoItem(presenter)->data(0), QVariant(QStringLiteral("kept")));
	QVERIFY(PresenterAccess::trainPaxInfoItem(presenter)->isVisible());
	QCOMPARE(calloutText(), QStringLiteral("5 of 40 on board"));
	presenter.clear();
}

// The badge of a train shows "n / capacity" in the Detailed presentation, only for a case with passengers and while the
// passenger layer is on, apart from the speed label.
void TestRuntimeCanvas::badgeShowsLoadWithPassengerLayer() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.trains = {trainAt(7.5)};
	snapshot.trains[0].currentOnboardPassengers = 212;
	snapshot.trains[0].maxOnboardPassengers = 600;
	const auto badge = [&]() -> TrainBadgeItem* {
		presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
		TrainBadgeItem* item = PresenterAccess::trainBadges(presenter).value(0, nullptr);
		if (item == nullptr) {
			QTest::qFail("the step draws no badge", __FILE__, __LINE__);
			return nullptr;
		}
		item->setPresentation(TrainBadgeItem::Presentation::Detailed);
		return item;
	};
	// A case without passengers shows no load.
	QVERIFY(!badge()->showsLoad());
	presenter.setCaseHasPassengers(true);
	TrainBadgeItem* item = badge();
	QVERIFY(item->showsLoad());
	QCOMPARE(item->loadText(), QStringLiteral("212 / 600"));
	QVERIFY(!item->loadTextRect().isEmpty());
	// The load sits above the speed and the bounds hold both.
	QCOMPARE_LT(item->loadTextRect().bottom(), item->speedTextRect().top());
	QVERIFY(item->boundingRect().contains(item->loadTextRect()));
	QVERIFY(item->boundingRect().contains(item->speedTextRect()));
	// The speed label layer does not hide the load, and the passenger layer does not hide the speed.
	presenter.setTrainSpeedLabelsVisible(false);
	QVERIFY(item->showsLoad());
	QVERIFY(!item->showsSpeed());
	presenter.setTrainSpeedLabelsVisible(true);
	presenter.setPassengerLayerVisible(false);
	QVERIFY(!item->showsLoad());
	QVERIFY(item->showsSpeed());
	QVERIFY(!badge()->showsLoad());
	presenter.setPassengerLayerVisible(true);
	QVERIFY(item->showsLoad());
	// An unknown capacity shows only the passengers on board.
	snapshot.trains[0].maxOnboardPassengers = 0;
	QCOMPARE(badge()->loadText(), QStringLiteral("212"));
	QCOMPARE(NetworkPresenter::trainLoadText(5, -1), QStringLiteral("5"));
	presenter.clear();
}

// The tooltip of a head follows its aspect, and a step that keeps the aspect leaves the tooltip as it is.
void TestRuntimeCanvas::headTooltipFollowsAspect() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	SignalItem* const head = PresenterAccess::signalsByAheadId(presenter)["s0"].front();
	const auto tip = [head](const QString& state) {
		return QStringLiteral("%1, facing %2\n%3")
			.arg(state, head->reversedDirection ? QStringLiteral("left") : QStringLiteral("right"), head->inspectionIdentity());
	};
	// A head of a run has its tooltip before the first step.
	QCOMPARE(head->toolTip(), tip("Proceed"));
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.signalStates = {GuiSignalState{"s0", 0, head->reversedDirection, 3, false}};
	presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	// The tooltip of a head follows its aspect.
	QCOMPARE(head->toolTip(), tip("Stop"));
	head->setToolTip(QStringLiteral("kept"));
	snapshot.timestep = 11;
	presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	// A step that keeps the aspect of a head does not set its tooltip again.
	QCOMPARE(head->toolTip(), "kept");
	snapshot.signalStates[0].failed = true;
	presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	// The tooltip of a failed head says so.
	QCOMPARE(head->toolTip(), tip("Failed"));
	presenter.clear();
}

// A step that changes nothing leaves the canvas as it is, and a step that changes a little touches only what it changes.
void TestRuntimeCanvas::stepTouchesOnlyWhatItChanges() {
	RunFixture f;
	QGraphicsScene& scene = f.scene;
	NetworkPresenter& presenter = f.presenter;
	FakeGeometry* const source = f.source;
	source->passengers = true;
	// a second platform, at the middle of the line
	source->track(0).member[0].endNode.stationName = "B";
	source->track(0).member[0].endNode.stationPlatformId = "P2";
	presenter.showRuntime(f.model);
	// The platforms and their passengers show in the near look.
	PresenterAccess::setStationNearLook(presenter, true);
	zoomToFigures(f, 24.0);
	const qreal scale = presenter.presentationScale();
	// The run draws both platforms.
	QCOMPARE(PresenterAccess::allPlatforms(presenter).size(), qsizetype(2));

	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.trains = {trainAt(7.5)};
	SignalItem* const head = PresenterAccess::signalsByAheadId(presenter)["s0"].front();
	snapshot.signalStates = {GuiSignalState{"s0", 75, head->reversedDirection, 3, false}};
	// listed in the opposite order of the platforms on the canvas
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2", "p3"}), platformWith("B", "P2", 30, Ids{"q1", "q2"})};
	PlatformItem* const endPlatform = PresenterAccess::allPlatforms(presenter).value(1);
	PlatformItem* const middlePlatform = PresenterAccess::allPlatforms(presenter).value(0);
	// The platforms are in the order of the line.
	QCOMPARE(endPlatform->platformId, "P1");
	QCOMPARE(middlePlatform->platformId, "P2");

	SceneChanges changes(scene);
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// A step that adds items is announced by the scene.
	QCOMPARE_GT(changes.take(), 0);
	// Each platform shows an icon for each of its passengers.
	QCOMPARE(iconIds(*endPlatform), Ids({"p1", "p2", "p3"}));
	QCOMPARE(iconIds(*middlePlatform), Ids({"q1", "q2"}));
	// The icons are painted in the order of the platforms, whatever the order of the snapshot.
	QCOMPARE(paintedIcons(scene), Ids({"q1", "q2", "p1", "p2", "p3"}));
	QCOMPARE(paintedIcons(scene), expectedIcons(presenter));

	// the same step again
	int marked = markItems(scene);
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	ItemChanges itemsNow = itemChanges(scene, marked);
	// A step that changes nothing adds and removes no item.
	QCOMPARE(itemsNow.added, 0);
	QCOMPARE(itemsNow.removed, 0);
	// A step that changes nothing asks for no item to be painted again.
	QCOMPARE(changes.take(), 0);

	// a passenger boards: only its icon goes and the others close up
	PassengerItem* const firstIcon = endPlatform->passengerIcons[0];
	PassengerItem* const lastIcon = endPlatform->passengerIcons[2];
	PresenterAccess::paxIconItem(presenter) = firstIcon;
	snapshot.timestep = 11;
	listPassengers(snapshot.platforms[0], {"p1", "p3"});
	marked = markItems(scene);
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	itemsNow = itemChanges(scene, marked);
	// A passenger who boards takes one icon away and adds none.
	QCOMPARE(itemsNow.added, 0);
	QCOMPARE(itemsNow.removed, 1);
	// The icons of the other passengers stay.
	QCOMPARE(endPlatform->passengerIcons.size(), qsizetype(2));
	QCOMPARE(endPlatform->passengerIcons[0], firstIcon);
	QCOMPARE(endPlatform->passengerIcons[1], lastIcon);
	// The figures that stay close up again.
	QVERIFY(iconAt(*endPlatform, 0, scale));
	QVERIFY(iconAt(*endPlatform, 1, scale));
	// The selected icon stays selected while its passenger is there.
	QCOMPARE(PresenterAccess::paxIconItem(presenter), firstIcon);
	// A change is announced.
	QCOMPARE_GT(changes.take(), 0);

	// passengers arrive, one of them between the two
	snapshot.timestep = 12;
	listPassengers(snapshot.platforms[0], {"p1", "p4", "p3", "p5"});
	marked = markItems(scene);
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	itemsNow = itemChanges(scene, marked);
	// Passengers who arrive add one icon each.
	QCOMPARE(itemsNow.added, 2);
	QCOMPARE(itemsNow.removed, 0);
	// The icons of the passengers who were there stay.
	QCOMPARE(iconIds(*endPlatform), Ids({"p1", "p4", "p3", "p5"}));
	QCOMPARE(endPlatform->passengerIcons[0], firstIcon);
	QCOMPARE(endPlatform->passengerIcons[2], lastIcon);
	// Icons that are added are painted in the place of their passenger.
	QCOMPARE(paintedIcons(scene), Ids({"q1", "q2", "p1", "p4", "p3", "p5"}));
	QCOMPARE(paintedIcons(scene), expectedIcons(presenter));
	for (int i = 0; i < 4; ++i)
		QVERIFY2(iconAt(*endPlatform, i, scale), "the figures stand in a row from the start of the bar");

	// the passengers swap places
	snapshot.timestep = 13;
	listPassengers(snapshot.platforms[0], {"p5", "p3", "p1", "p4"});
	marked = markItems(scene);
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	itemsNow = itemChanges(scene, marked);
	// Passengers who swap places keep their icons.
	QCOMPARE(itemsNow.added, 0);
	QCOMPARE(itemsNow.removed, 0);
	// The icons are painted in the new order.
	QCOMPARE(iconIds(*endPlatform), Ids({"p5", "p3", "p1", "p4"}));
	QCOMPARE(endPlatform->passengerIcons[2], firstIcon);
	QCOMPARE(paintedIcons(scene), Ids({"q1", "q2", "p5", "p3", "p1", "p4"}));
	// The icons move to their new places.
	QVERIFY(iconAt(*endPlatform, 0, scale));
	QVERIFY(iconAt(*endPlatform, 2, scale));

	// the platform that is not in the snapshot keeps what it shows
	snapshot.timestep = 14;
	snapshot.platforms.pop_back();
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// A platform that the snapshot does not list keeps its icons.
	QCOMPARE(iconIds(*middlePlatform), Ids({"q1", "q2"}));

	// nothing of the passengers is drawn while their layer is hidden, and the layer shows the step that is current when it is shown
	const QString middleText = middlePlatform->textIcon->toPlainText();
	const QString endText = endPlatform->textIcon->toPlainText();
	PresenterAccess::passengerLayerVisible(presenter) = false;
	snapshot.timestep = 15;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p9"}), platformWith("B", "P2", 30, Ids{})};
	marked = markItems(scene);
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	itemsNow = itemChanges(scene, marked);
	// A hidden passenger layer leaves the platforms as they are.
	QCOMPARE(itemsNow.added, 0);
	QCOMPARE(itemsNow.removed, 0);
	QCOMPARE(endPlatform->textIcon->toPlainText(), endText);
	QCOMPARE(middlePlatform->textIcon->toPlainText(), middleText);
	// A hidden layer keeps the icons of the earlier step.
	QCOMPARE(iconIds(*endPlatform).size(), std::size_t(4));
	QCOMPARE(iconIds(*middlePlatform).size(), std::size_t(2));
	PresenterAccess::passengerLayerVisible(presenter) = true;
	presenter.updatePaxIconInfo(&snapshot, NetworkPresenter::Playback::Live);
	// The layer that is shown again has the icons of the current step.
	QCOMPARE(iconIds(*endPlatform), Ids({"p9"}));
	QVERIFY(middlePlatform->passengerIcons.isEmpty());
	// The layer that is shown again has the counters of the current step.
	QCOMPARE(endPlatform->toolTip(), "1 waiting (capacity 40)");
	QCOMPARE(middlePlatform->toolTip(), "0 waiting (capacity 30)");
	// The selected icon is forgotten when its passenger has left.
	QCOMPARE(PresenterAccess::paxIconItem(presenter), nullptr);
	// No icon of a passenger who left is left on the canvas.
	QCOMPARE(paintedIcons(scene), Ids({"p9"}));
	marked = markItems(scene);
	presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
	itemsNow = itemChanges(scene, marked);
	// A platform that is up to date is not drawn again.
	QCOMPARE(itemsNow.added, 0);
	QCOMPARE(itemsNow.removed, 0);
	presenter.clear();
	QVERIFY2(scene.items().isEmpty(), "clear leaves nothing of the run");
}

// Only the track lines whose state or occupied part changes are painted again.
void TestRuntimeCanvas::paintsOnlyTracksThatChangeState() {
	RunFixture f;
	QGraphicsScene& scene = f.scene;
	NetworkPresenter& presenter = f.presenter;
	// Track lines far apart, so that the painting of one does not reach another.
	auto* prepared = new CountingTrack(QLineF(0, 0, 100, 0));
	auto* occupied = new CountingTrack(QLineF(0, 200, 100, 200));
	auto* blocked = new CountingTrack(QLineF(0, 400, 100, 400));
	auto* bothStates = new CountingTrack(QLineF(0, 600, 100, 600));
	const std::vector<CountingTrack*> tracks{prepared, occupied, blocked, bothStates};
	for (CountingTrack* track : tracks) {
		scene.addItem(track);
		PresenterAccess::allArcs(presenter).push_back(track);
	}
	PresenterAccess::tracksBySectionId(presenter)["prepared"] = {prepared, bothStates};
	PresenterAccess::tracksBySectionId(presenter)["blocked"] = {blocked};
	// The two sections of route 0 lie on one of the track lines, and those of route 2 on another.
	Arc arc;
	arc.startNode.X = 0.0;
	arc.endNode.X = 10.0;
	bothStates->arc = &arc;
	occupied->arc = &arc;
	PresenterAccess::arcsByStart(presenter)[{0, 0.0}] = bothStates;
	PresenterAccess::arcsByStart(presenter)[{2, 0.0}] = occupied;

	QGraphicsView view(&scene);
	view.resize(300, 400);
	view.show();
	QTest::qWait(200);
	view.fitInView(scene.itemsBoundingRect(), Qt::KeepAspectRatio);
	const auto resetPaints = [&tracks]() {
		for (CountingTrack* track : tracks)
			track->paints = 0;
	};
	const auto paintedTracks = [&tracks]() {
		return std::count_if(tracks.cbegin(), tracks.cend(), [](const CountingTrack* track) { return track->paints > 0; });
	};

	const TrackLineItem::Parts firstHalf = {{0.0, 0.5}};
	const TrackLineItem::Parts secondHalf = {{0.5, 1.0}};
	GuiSimulationSnapshot snapshot;
	snapshot.sectionStates = {GuiSectionState{"prepared", true, false}, GuiSectionState{"blocked", false, true}};
	snapshot.trains = {trainAt(2.0), trainAt(2.0)};
	snapshot.trains[1].index = 1;
	snapshot.trains[1].routeIndex = 2;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// A track line shows the state of its section or that a train occupies it, whichever ranks highest.
	QCOMPARE(prepared->operationalState(), TrackOperationalState::Prepared);
	QCOMPARE(occupied->operationalState(), TrackOperationalState::Occupied);
	QCOMPARE(blocked->operationalState(), TrackOperationalState::Blocked);
	QCOMPARE(bothStates->operationalState(), TrackOperationalState::Occupied);
	// The track lines under the trains have the part that is occupied.
	QVERIFY(occupied->occupiedParts() == firstHalf);
	QVERIFY(bothStates->occupiedParts() == firstHalf);
	QVERIFY(prepared->occupiedParts().empty());
	QVERIFY(blocked->occupiedParts().empty());
	// The track lines that show a state are the active ones.
	QCOMPARE(PresenterAccess::activeTrackItems(presenter).size(), std::size_t(4));
	// The view paints the track lines that changed state.
	QTRY_COMPARE(paintedTracks(), std::ptrdiff_t(4));
	QTest::qWait(100);

	resetPaints();
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QTest::qWait(300);
	// A step that changes no state paints no track line.
	QCOMPARE(paintedTracks(), std::ptrdiff_t(0));

	// one train leaves and the section is blocked as well: only these track lines change
	snapshot.trains[1].outOfSimulation = true;
	snapshot.sectionStates[1].prepared = true;
	snapshot.sectionStates[0].blocked = true;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// A blocked section outranks the other states.
	QCOMPARE(occupied->operationalState(), TrackOperationalState::Free);
	QCOMPARE(bothStates->operationalState(), TrackOperationalState::Blocked);
	QCOMPARE(prepared->operationalState(), TrackOperationalState::Blocked);
	QCOMPARE(blocked->operationalState(), TrackOperationalState::Blocked);
	// A blocked track line that a train occupies stays occupied.
	QVERIFY(bothStates->occupiedParts() == firstHalf);
	QVERIFY(occupied->occupiedParts().empty());
	// A track line that is free again is no longer active.
	QCOMPARE(PresenterAccess::activeTrackItems(presenter).size(), std::size_t(3));
	QVERIFY(!PresenterAccess::activeTrackItems(presenter).count(occupied));
	// Only the track lines that changed state are painted.
	QTRY_COMPARE(paintedTracks(), std::ptrdiff_t(3));
	QTest::qWait(100);
	QCOMPARE(blocked->paints, 0);

	// the other train runs into its next section, on the same track line: the state stays and the occupied part changes
	resetPaints();
	snapshot.trains[0].routeAxisPosition = 7000.0;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(bothStates->operationalState(), TrackOperationalState::Blocked);
	QVERIFY(bothStates->occupiedParts() == secondHalf);
	QTRY_COMPARE(paintedTracks(), std::ptrdiff_t(1));
	QTest::qWait(100);
	QCOMPARE_GT(bothStates->paints, 0);
	QCOMPARE(paintedTracks(), std::ptrdiff_t(1));

	presenter.clearOperationalTrackStates();
	// Every track line is free after they are cleared.
	QVERIFY(PresenterAccess::activeTrackItems(presenter).empty());
	QCOMPARE(prepared->operationalState(), TrackOperationalState::Free);
	QCOMPARE(bothStates->operationalState(), TrackOperationalState::Free);
	QVERIFY(bothStates->occupiedParts().empty());
	view.hide();
	presenter.clear();
}

// The track of every section from the one under the rear of a train to the one under its head is red from border to
// border, and nothing before or after it is.
void TestRuntimeCanvas::sectionsUnderTrainsAreRed() {
	OccupiedFixture f;
	// One arc from each station to the next, so that the sections of 2 km begin and end inside the arcs of 8 km. The arcs
	// meet where the metres of a border give an X that is a rounding error below that of the node.
	f.model.nodes = {f.model.nodes[0], f.model.nodes[4], f.model.nodes[8]};
	f.model.nodes[1].xKm = 7.9803;
	f.model.blocks[3].lengthKm = 1.9803;
	f.model.blocks[4].lengthKm = 2.0197;
	f.model.arcs = {{"AB", "B0", "B0.node.1", "B0.node.5", 0.0, 0.0, 30.0}, {"BC", "B0", "B0.node.5", "B0.node.9", 0.0, 0.0, 30.0}};
	f.presenter.clear();
	f.presenter.showPreview(f.model);
	QVERIFY(f.showRun());
	QCOMPARE(PresenterAccess::allArcs(f.presenter).size(), qsizetype(2));
	const auto there = [](double headKm) { return OccupiedFixture::trainOn(0, headKm, 200.0); };
	// Route 1 runs from 16 km to 0.
	const auto back = [](double headKm) { return OccupiedFixture::trainOn(1, headKm, 200.0); };

	QCOMPARE(f.redUnder({there(3.0)}), QStringList({"B0 2-4"}));
	// The head enters the next section on the border, and the rear leaves its section there.
	QCOMPARE(f.redUnder({there(3.999)}), QStringList({"B0 2-4"}));
	QCOMPARE(f.redUnder({there(4.0)}), QStringList({"B0 2-6"}));
	QCOMPARE(f.redUnder({there(4.199)}), QStringList({"B0 2-6"}));
	QCOMPARE(f.redUnder({there(4.2)}), QStringList({"B0 4-6"}));
	// The two sections of a train lie on two arcs.
	QCOMPARE(f.redUnder({there(8.1)}), QStringList({"B0 6-7.9803", "B0 7.9803-10"}));
	QCOMPARE(f.redUnder({there(9.0)}), QStringList({"B0 7.9803-10"}));
	// A train that is longer than a section occupies the sections under its middle too.
	QCOMPARE(f.redUnder({OccupiedFixture::trainOn(0, 7.0, 4500.0)}), QStringList({"B0 2-7.9803"}));

	// The places on a reversed route run against the X.
	QCOMPARE(f.redUnder({back(3.0)}), QStringList({"B0 12-14"}));
	QCOMPARE(f.redUnder({back(4.1)}), QStringList({"B0 10-14"}));

	// Two trains occupy two parts of an arc, or one part where their sections meet or are the same.
	QCOMPARE(f.redUnder({there(1.0), there(5.0)}), QStringList({"B0 0-2", "B0 4-6"}));
	QCOMPARE(f.redUnder({there(5.0), there(1.0)}), QStringList({"B0 0-2", "B0 4-6"}));
	QCOMPARE(f.redUnder({there(1.0), there(5.0), there(3.0)}), QStringList({"B0 0-6"}));
	QCOMPARE(f.redUnder({there(3.0), back(13.0)}), QStringList({"B0 2-4"}));
	QCOMPARE(f.redUnder({}), QStringList());
}

// Track is red under a train that has entered and has not left, in a live run and in a replay.
void TestRuntimeCanvas::onlyTrainsInTheNetworkTurnTrackRed() {
	OccupiedFixture f;
	QVERIFY(f.showRun());
	const GuiTrainState train = OccupiedFixture::trainOn(0, 3.0, 200.0);
	GuiTrainState waiting = train;
	waiting.entered = false;
	GuiTrainState early = train;
	early.departureTime = f.snapshot.timestep + 1;
	GuiTrainState gone = train;
	gone.outOfSimulation = true;
	for (const auto playback : {NetworkPresenter::Playback::Live, NetworkPresenter::Playback::Replay}) {
		QCOMPARE(f.redUnder({train}, playback), QStringList({"B0 2-4"}));
		QCOMPARE(f.redUnder({waiting}, playback), QStringList());
		QCOMPARE(f.redUnder({early}, playback), QStringList());
		QCOMPARE(f.redUnder({gone}, playback), QStringList());
	}
}

// In a section at a switch the first track is red up to the connection, then the connection, and then the second track.
void TestRuntimeCanvas::sectionsAtSwitchesAreRedWithTheirConnection() {
	OccupiedFixture f;
	// The route runs over four switches that follow each other, on the tracks T0 to T4.
	f.model = loadScene(QFINDTESTDATA("fixtures/scenes/crossovers").toStdString()).scene;
	// A second connection between T0 and T1, which no route uses.
	f.model.connections.push_back({"connection.5", "T0.node.9", "T1.node.1", false, 0.0});
	f.presenter.clear();
	f.presenter.showPreview(f.model);
	QVERIFY(f.showRun());
	const auto trainOn = &OccupiedFixture::trainOn;

	QCOMPARE(f.redUnder({trainOn(0, 1.9, 70.0)}), QStringList({"T0 1.75-2"}));
	QCOMPARE(f.redUnder({trainOn(0, 2.08, 70.0)}), QStringList({"T0 2-2.1", "T1 2.135-2.14", "connection.1"}));
	// A step that changes nothing repaints nothing.
	QCOMPARE(f.changesOfSameStep(), 0);
	QCOMPARE(f.redUnder({trainOn(0, 2.2, 10.0)}), QStringList({"T2 2.167-2.175", "T3 2.21-2.215", "connection.3"}));
	// Route 1 runs from 5 km to 0, over the same sections.
	QCOMPARE(f.redUnder({trainOn(1, 2.81, 10.0)}), QStringList({"T2 2.167-2.175", "T3 2.21-2.215", "connection.3"}));
	// The sections at two switches meet on the track between them.
	QCOMPARE(f.redUnder({trainOn(0, 2.2, 70.0)}),
		QStringList({"T0 2-2.1", "T1 2.135-2.145", "T2 2.159-2.175", "T3 2.21-2.215", "connection.1", "connection.2", "connection.3"}));
	QCOMPARE(f.redUnder({trainOn(0, 3.2, 70.0)}), QStringList({"T4 3-3.5"}));

	f.redUnder({trainOn(0, 2.08, 70.0)});
	f.presenter.clearOperationalTrackStates();
	// A connection is free after the states are cleared.
	QVERIFY(PresenterAccess::occupiedConnections(f.presenter).empty());
	for (const auto& entry : PresenterAccess::connectionsByTracks(f.presenter))
		QVERIFY(!entry.second->isOccupied());
}

// The number of figures that fit along the bar of a platform, which is how many the platform can show.
static int figuresThatFitOn(const PlatformItem& platform, qreal scale) {
	return static_cast<int>(platform.rect().width() / ((PassengerItem::FigureWidth + 3.0) * scale));
}

// A platform with more passengers than it shows figures for shows the figures that fit, the count of all of them, and a
// "+N" chip for the ones without a figure, which goes when every passenger has a figure.
void TestRuntimeCanvas::platformShowsBoundedIcons() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	PresenterAccess::setStationNearLook(presenter, true);
	zoomToFigures(f, 24.0);
	PlatformItem* const platform = PresenterAccess::allPlatforms(presenter).value(0);
	const int fit = figuresThatFitOn(*platform, presenter.presentationScale());
	QCOMPARE_GT(fit, 3);

	Ids ids;
	for (int i = 0; i < kGuiPlatformPassengerIcons; ++i) ids.push_back("p" + std::to_string(i));
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 400, ids)};
	snapshot.platforms[0].passengerCount = 60;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// The chip takes the last place of the row, so one figure fewer than fit, and tells how many have none.
	QCOMPARE(platform->passengerIcons.size(), qsizetype(fit - 1));
	QCOMPARE(platform->toolTip(), "60 waiting (capacity 400)");
	QVERIFY(platform->moreIcon);
	QCOMPARE(platform->moreLabel->text(), QStringLiteral("+%1").arg(60 - (fit - 1)));
	QVERIFY(platform->moreIcon->isVisible());
	// The count waits for the zoom out.
	QVERIFY(!platform->textIcon->isVisible());
	QCOMPARE(passengerStateIn(&snapshot, "p3").id, std::string("p3"));
	QCOMPARE(passengerStateIn(&snapshot, "p3").status, std::string("waiting"));

	// The chip follows the count.
	snapshot.platforms[0].passengerCount = 75;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(platform->moreLabel->text(), QStringLiteral("+%1").arg(75 - (fit - 1)));

	// It hides with the figures.
	PresenterAccess::passengerLayerVisible(presenter) = false;
	PresenterAccess::applyPlatformVisibility(presenter);
	QVERIFY(!platform->moreIcon->isVisible());
	PresenterAccess::passengerLayerVisible(presenter) = true;
	PresenterAccess::applyPlatformVisibility(presenter);
	QVERIFY(platform->moreIcon->isVisible());

	// A platform that lists more passengers than fit has the chip also when it lists all of them.
	snapshot.platforms[0].passengerCount = 50;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QVERIFY(platform->moreIcon);
	QCOMPARE(platform->moreLabel->text(), QStringLiteral("+%1").arg(50 - (fit - 1)));
	QCOMPARE(platform->toolTip(), "50 waiting (capacity 400)");

	// When every passenger has a figure, the chip is gone.
	listPassengers(snapshot.platforms[0], {"p1", "p2"});
	snapshot.platforms[0].passengerCount = 2;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QVERIFY(!platform->moreIcon);
	QVERIFY(!platform->moreLabel);
	QCOMPARE(platform->passengerIcons.size(), qsizetype(2));
}

// The bar of a platform with passengers fills with the passengers waiting up to its capacity, in the colour of the
// crowding: teal up to the threshold, amber up to the capacity, red over it, and then it also has an end cap.
void TestRuntimeCanvas::platformBarShowsCrowdingGauge() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	PresenterAccess::setStationNearLook(presenter, true);
	PlatformItem* const platform = PresenterAccess::allPlatforms(presenter).value(0);
	QVERIFY(platform->gauge());

	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	// the waiting passengers, the capacity, the fraction of the bar that fills, and the crowding that colours the fill
	struct Case {
		int waiting;
		int capacity;
		qreal fraction;
		PlatformCrowding crowding;
	};
	const Case cases[] = {{20, 40, 0.5, PlatformCrowding::Normal}, {26, 40, 0.65, PlatformCrowding::Normal},
		{27, 40, 27.0 / 40.0, PlatformCrowding::Busy}, {40, 40, 1.0, PlatformCrowding::Busy},
		{41, 40, 1.0, PlatformCrowding::Over}, {5, 0, 0.0, PlatformCrowding::Normal}};
	for (const Case& c : cases) {
		snapshot.platforms = {platformWith("B", "P1", c.capacity, Ids{})};
		snapshot.platforms[0].passengerCount = c.waiting;
		presenter.apply(snapshot, NetworkPresenter::Playback::Live);
		QCOMPARE_EQ(platform->fillFraction(), c.fraction);
		QCOMPARE(platform->crowding(), c.crowding);
	}

	// What the bar paints: the colour at a place along the bar (0 to 1) and across it (0 at the top edge to 1 at the
	// bottom edge, outside that range past the bar) in a rendering of the item.
	const auto pixel = [platform](qreal along, qreal across) {
		const QRectF bar = platform->rect();
		constexpr qreal scale = 4.0;
		QImage image(QSize(qCeil(bar.width() * 1.2 * scale), qCeil(bar.height() * 3.0 * scale)), QImage::Format_ARGB32);
		image.fill(Qt::transparent);
		QPainter painter(&image);
		painter.scale(scale, scale);
		painter.translate(-bar.left() + bar.width() * 0.1, -bar.top() + bar.height());
		platform->paint(&painter, nullptr, nullptr);
		painter.end();
		return image.pixelColor(qRound(bar.width() * (0.1 + along) * scale), qRound(bar.height() * (1.0 + across) * scale));
	};
	const QColor trough = PassengerItem::troughFill();
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{})};
	snapshot.platforms[0].passengerCount = 30;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// Three quarters of the bar are amber from its start, the rest is the dark trough.
	QCOMPARE(pixel(0.1, 0.5).name(), PassengerItem::crowdingColour(PlatformCrowding::Busy).name());
	QCOMPARE(pixel(0.9, 0.5).name(), trough.name());
	// At capacity, the bar is full and has no end cap.
	snapshot.platforms[0].passengerCount = 40;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(pixel(0.9, 0.5).name(), PassengerItem::crowdingColour(PlatformCrowding::Busy).name());
	QCOMPARE(pixel(0.999, -0.3).alpha(), 0);
	// Over capacity the bar is red and the end cap reaches past the bar.
	snapshot.platforms[0].passengerCount = 55;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(pixel(0.5, 0.5).name(), PassengerItem::crowdingColour(PlatformCrowding::Over).name());
	QCOMPARE(pixel(0.999, -0.3).name(), PassengerItem::crowdingColour(PlatformCrowding::Over).name());
	// At capacity with passengers held at the entrance: red gauge with held overflow past capacity, "+N" in counter and held chip.
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{})};
	snapshot.platforms[0].passengerCount = 40;
	snapshot.platforms[0].heldCount = 15;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(platform->held(), 15);
	QCOMPARE(platform->crowding(), PlatformCrowding::Over);
	QCOMPARE_GT(platform->heldFraction(), 0.0);
	QCOMPARE(platform->textIcon->toPlainText(), QString("40 +15"));
	QVERIFY(platform->toolTip().contains("15 held at the entrance"));
	QVERIFY(platform->heldIcon);
	QCOMPARE(platform->heldLabel->text(), QString("+15 held"));
	QCOMPARE(pixel(0.5, 0.5).name(), PassengerItem::crowdingColour(PlatformCrowding::Over).name());
	// Clearing the held count removes the held chip and returns to Busy at capacity.
	snapshot.platforms[0].heldCount = 0;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(platform->held(), 0);
	QCOMPARE(platform->crowding(), PlatformCrowding::Busy);
	QCOMPARE(platform->textIcon->toPlainText(), QString("40"));
	QVERIFY(!platform->heldIcon);
	// A platform without capacity is the trough only.
	snapshot.platforms = {platformWith("B", "P1", 0, Ids{})};
	snapshot.platforms[0].passengerCount = 55;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(pixel(0.1, 0.5).name(), trough.name());

	// The passenger layer takes the gauge away: the bar is plain again.
	PresenterAccess::passengerLayerVisible(presenter) = false;
	PresenterAccess::applyPlatformVisibility(presenter);
	QVERIFY(!platform->gauge());
	PresenterAccess::passengerLayerVisible(presenter) = true;
	PresenterAccess::applyPlatformVisibility(presenter);
	QVERIFY(platform->gauge());
}

// In the far look a station shows one pill with the passengers waiting at all its platforms, in the colour of its most
// crowded platform, beside its mark; the pill is gone without passengers, with the passenger layer or the station layer
// off, and in the near look, where the platforms show their own counts.
void TestRuntimeCanvas::stationShowsWaitingCountInFarLook() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	// a second platform, at the middle of the line
	f.source->track(0).member[0].endNode.stationName = "B";
	f.source->track(0).member[0].endNode.stationPlatformId = "B.platform.2";
	f.source->renameSecondPlatform("B.platform.2");
	presenter.showRuntime(f.model);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	const auto deliver = [&](int waitingFirst, int waitingSecond) {
		snapshot.platforms = {platformWith("B", "P1", 40, Ids{}), platformWith("B", "B.platform.2", 30, Ids{})};
		snapshot.platforms[0].passengerCount = waitingFirst;
		snapshot.platforms[1].passengerCount = waitingSecond;
		presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	};
	deliver(30, 10);
	const auto& counts = PresenterAccess::stationCounts(presenter);
	QCOMPARE(counts.size(), std::size_t(1));
	const QGraphicsPathItem* const pill = counts[0].pill;
	// The pill adds up the platforms, in the colour of the most crowded one by its fraction of its capacity.
	QVERIFY(pill->isVisible());
	QCOMPARE(counts[0].text->text(), "40");
	QVERIFY(pill->flags().testFlag(QGraphicsItem::ItemIgnoresTransformations));
	QCOMPARE(pill->brush().color().name(), PassengerItem::crowdingColour(PlatformCrowding::Busy).name());
	QVERIFY(pill->toolTip().contains("Platform P1: 30 waiting (capacity 40)"));
	// the tooltip names the platform as a card does, without the station
	QVERIFY(pill->toolTip().contains("Platform 2: 10 waiting (capacity 30)"));
	// It is beside the pin, not over it: to the right of the top of the mark.
	const QRectF mark = counts[0].overlay->pictureItem()->sceneBoundingRect();
	QVERIFY(near(pill->pos().x(), mark.right()) && near(pill->pos().y(), mark.top()));
	deliver(10, 40);
	QCOMPARE(pill->brush().color().name(), PassengerItem::crowdingColour(PlatformCrowding::Over).name());
	deliver(5, 5);
	QCOMPARE(pill->brush().color().name(), PassengerItem::crowdingColour(PlatformCrowding::Normal).name());
	// The near look and the layers take the pill away.
	PresenterAccess::setStationNearLook(presenter, true);
	QVERIFY(!pill->isVisible());
	PresenterAccess::setStationNearLook(presenter, false);
	QVERIFY(pill->isVisible());
	PresenterAccess::passengerLayerVisible(presenter) = false;
	PresenterAccess::applyPlatformVisibility(presenter);
	QVERIFY(!pill->isVisible());
	PresenterAccess::passengerLayerVisible(presenter) = true;
	PresenterAccess::stationLayerVisible(presenter) = false;
	PresenterAccess::applyPlatformVisibility(presenter);
	QVERIFY(!pill->isVisible());
	PresenterAccess::stationLayerVisible(presenter) = true;
	PresenterAccess::applyPlatformVisibility(presenter);
	QVERIFY(pill->isVisible());
	// A station with nobody waiting shows no pill.
	deliver(0, 0);
	QVERIFY(!pill->isVisible());
	presenter.clear();
	QVERIFY(PresenterAccess::stationCounts(presenter).empty());
}

// A platform with two stop nodes is drawn as two bars but is one platform: the pill counts its waiting passengers once
// and its tooltip names it once.
void TestRuntimeCanvas::stationPillCountsPlatformWithTwoNodesOnce() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	// the platform P1 also stops at the middle of the line
	f.source->track(0).member[0].endNode.stationName = "B";
	f.source->track(0).member[0].endNode.stationPlatformId = "P1";
	presenter.showRuntime(f.model);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{})};
	snapshot.platforms[0].passengerCount = 30;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	const auto& counts = PresenterAccess::stationCounts(presenter);
	QCOMPARE(counts.size(), std::size_t(1));
	QCOMPARE(counts[0].waiting, 30);
	QCOMPARE(counts[0].text->text(), "30");
	QCOMPARE(counts[0].pill->toolTip(), "Platform P1: 30 waiting (capacity 40)");
	// The passengers with no train to their destination count among them, and the tooltip names how many they are.
	snapshot.timestep = 11;
	snapshot.platforms[0].waitingGroups[PassengerWait::NoService] = 12;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(counts[0].waiting, 30);
	QCOMPARE(counts[0].pill->toolTip(), "Platform P1: 30 waiting (capacity 40), 12 with no service");
}

// The figure of a waiting passenger shows the group of the passenger: plain on the first plan, with a badge otherwise.
void TestRuntimeCanvas::waitingFiguresWearTheBadgeOfTheirGroup() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	GuiSimulationSnapshot snapshot;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2", "p3", "p4", "p5"})};
	const PassengerWait::Group groups[] = {
		PassengerWait::FirstPlan, PassengerWait::LeftBehind, PassengerWait::MissedTrain, PassengerWait::NewRoute, PassengerWait::NoService};
	for (std::size_t i = 0; i < std::size(groups); ++i)
		snapshot.platforms[0].passengers[i].group = groups[i];
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	const PlatformItem* const platform = PresenterAccess::allPlatforms(presenter).value(0);
	QVERIFY(platform);
	QCOMPARE(platform->passengerIcons.size(), qsizetype(5));
	for (std::size_t i = 0; i < std::size(groups); ++i) {
		const QImage figure = PassengerItem::figure(PlatformCrowding::Normal, groups[i]).toImage();
		QCOMPARE(platform->passengerIcons[static_cast<qsizetype>(i)]->pixmap().toImage(), figure);
		// each group has a figure of its own
		if (i > 0)
			QCOMPARE_NE(figure, PassengerItem::figure(PlatformCrowding::Normal, groups[i - 1]).toImage());
	}
}

// The passengers `ids` as the platform lists them, each going to the destination that destinations gives at its place.
static void listPassengersTo(GuiPlatformState& platform, const std::vector<std::string>& destinations) {
	platform.passengers.clear();
	for (std::size_t i = 0; i < destinations.size(); ++i)
		platform.passengers.push_back({"p" + std::to_string(i), "OnPlatform", "P1", "T1", "next", destinations[i]});
	platform.passengerCount = static_cast<int>(destinations.size());
	std::map<std::string, int> counted;
	for (const std::string& destination : destinations) ++counted[destination];
	platform.destinations.clear();
	for (const auto& [destination, count] : counted) platform.destinations.push_back({destination, count});
	std::stable_sort(platform.destinations.begin(), platform.destinations.end(),
		[](const GuiDestinationCount& a, const GuiDestinationCount& b) { return a.count > b.count; });
}

static GuiStationCall callOf(const std::string& train, int arrival, int boarded, int alighted, int left, int load, bool counted = true) {
	GuiStationCall call;
	call.station = "B";
	call.train = train;
	call.arrival = arrival;
	call.departure = arrival + 60;
	call.clock = 8 * 3600 + arrival;
	call.boarded = boarded;
	call.alighted = alighted;
	call.leftBehind = left;
	call.load = load;
	call.counted = counted;
	return call;
}

// The card of a station names the station, the passengers waiting and the capacity, the four largest destinations with a
// bar each and the rest summed, and the latest three calls, newest first; it follows every step and goes with its close
// control or with the passenger layer.
void TestRuntimeCanvas::stationCalloutListsDestinationsAndCalls() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 100;
	GuiPlatformState platform = platformWith("B", "P1", 40, Ids{});
	// F and E have one passenger each; B and C tie at 3, D has 2 and A leads with 5
	listPassengersTo(platform, {"A", "A", "A", "A", "A", "B", "B", "B", "C", "C", "C", "D", "D", "F", "E"});
	snapshot.platforms = {platform};
	snapshot.stationCalls = {callOf("IC 3", 300, 12, 7, 0, 90), callOf("IC 2", 200, 5, 4, 2, 80), callOf("IC 1", 100, 1, 1, 0, 70),
		callOf("IC 0", 50, 9, 9, 9, 60)};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QVERIFY(!presenter.stationCallout("B"));

	presenter.openStationCallout("B", &snapshot);
	StationCalloutItem* const card = presenter.stationCallout("B");
	QVERIFY(card);
	QVERIFY(card->isVisible());
	// not ItemIgnoresTransformations, which the scene index cannot follow for a card this large
	QVERIFY(!card->flags().testFlag(QGraphicsItem::ItemIgnoresTransformations));
	QCOMPARE(card->zValue(), 5.0);
	QCOMPARE(card->scene(), &f.scene);
	const StationCalloutContent& content = card->content();
	QCOMPARE(content.title, "B");
	QCOMPARE(content.waiting, "15 waiting");
	// every destination is listed, largest first and ties by name
	QCOMPARE(content.destinations.size(), qsizetype(6));
	const QStringList names{"A", "B", "C", "D", "E", "F"};
	const QList<int> counts{5, 3, 3, 2, 1, 1};
	for (int i = 0; i < 6; ++i) {
		QCOMPARE(content.destinations[i].name, names[i]);
		QCOMPARE(content.destinations[i].count, counts[i]);
	}
	// only the latest three calls, newest first, with the time of the clock, a note on passengers left behind and the whole
	// call in the tooltip
	QCOMPARE(content.calls.size(), qsizetype(3));
	QCOMPARE(content.calls[0].train, "IC 3");
	QCOMPARE(content.calls[0].time, "08:05");
	QCOMPARE(content.calls[0].boarded, "12");
	QCOMPARE(content.calls[0].alighted, "7");
	QCOMPARE(content.calls[0].leftBehind, "");
	QCOMPARE(content.calls[0].toolTip, "IC 3 arrived at 08:05:00: 12 boarded, 7 alighted, 0 left behind, 90 on board");
	QCOMPARE(content.calls[1].train, "IC 2");
	QCOMPARE(content.calls[1].leftBehind, "2 left behind");
	QCOMPARE(content.calls[2].train, "IC 1");

	// the next step updates the open card
	listPassengersTo(snapshot.platforms[0], {"A", "B"});
	snapshot.stationCalls = {callOf("IC 4", 400, 0, 0, 0, 10, false)};
	snapshot.timestep = 101;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(card->content().waiting, "2 waiting");
	QCOMPARE(card->content().destinations.size(), qsizetype(2));
	QCOMPARE(card->content().calls.size(), qsizetype(1));
	// a call that a replay shows while the train stands has no counts
	QCOMPARE(card->content().calls[0].boarded, "-");
	QCOMPARE(card->content().calls[0].leftBehind, "");
	QCOMPARE(card->content().calls[0].toolTip, "IC 4 arrived at 08:06:40. Its counts show once it has left.");

	// more wait than the platform lists: the card shows the counts of all of them, not of the listed
	snapshot.platforms[0].passengerCount = 269;
	snapshot.platforms[0].destinations = {{"A", 200}, {"B", 60}, {"C", 9}};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(card->content().waiting, "269 waiting");
	QCOMPARE(card->content().toolTip, "Platform P1: 269 waiting (capacity 40)");
	// Beside the count, the passengers whose first plan failed, by why and without the empty groups. The tooltip has the rest:
	// the first plans and the totals of the station since the start.
	const qreal plainHeight = card->fullHeight();
	snapshot.platforms[0].waitingGroups = {250, 4, 2, 0, 13};
	snapshot.stationPlanTotals = {{"A", {7, 7, 7}}, {"B", {10, 1, 25}}};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(card->content().waiting, QString("269 waiting (4\u00a0left behind, 2\u00a0missed their train, 13\u00a0with no train)"));
	QCOMPARE(card->content().toolTip,
		"Platform P1: 269 waiting (capacity 40)\n250 waiting for the train of their first plan\n"
		"Since the start of the run: 10 left behind, 1 connection missed, 25 planned again");
	// the line is wider than the card, so it wraps and the card grows by a line
	QCOMPARE_GT(card->fullHeight(), plainHeight + 10.0);
	snapshot.stationPlanTotals[1].totals.missedConnections = 2;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QVERIFY(card->content().toolTip.endsWith("10 left behind, 2 connections missed, 25 planned again"));
	snapshot.platforms[0].waitingGroups = {};
	snapshot.stationPlanTotals.clear();
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(card->fullHeight(), plainHeight);
	QVERIFY(card->content().held.isEmpty());
	// passengers held at the entrance show on the station card while held > 0
	snapshot.platforms[0].passengerCount = 40;
	snapshot.platforms[0].heldCount = 12;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE(card->content().waiting, "40 waiting");
	QCOMPARE(card->content().held, QString("12 held at the entrance"));
	snapshot.platforms[0].heldCount = 0;
	snapshot.platforms[0].passengerCount = 269;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QVERIFY(card->content().held.isEmpty());
	QCOMPARE(card->content().destinations.size(), qsizetype(3));
	QCOMPARE(card->content().destinations[0].count, 200);
	QCOMPARE(card->content().destinations[1].count, 60);
	QCOMPARE(card->content().destinations[2].count, 9);
	// a platform without counts has no destinations to show
	snapshot.platforms[0].destinations.clear();
	snapshot.platforms[0].passengers.clear();
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QVERIFY(card->content().destinations.isEmpty());
	QCOMPARE(card->content().waiting, "269 waiting");

	// several cards stand at once, and a station with nobody and no calls opens one that says only that
	presenter.openStationCallout("A", &snapshot);
	StationCalloutItem* const second = presenter.stationCallout("A");
	QVERIFY(second && second != card);
	QVERIFY(card->isVisible() && second->isVisible());
	QCOMPARE(second->content().waiting, "Nobody waiting");
	QVERIFY(second->content().destinations.isEmpty() && second->content().calls.isEmpty());
	QCOMPARE_LT(second->fullHeight(), 60.0);

	// the close control closes one card, the passenger layer all of them
	card->onClose();
	QVERIFY(!presenter.stationCallout("B"));
	QVERIFY(second->isVisible());
	presenter.openStationCallout("B", &snapshot);
	QVERIFY(presenter.stationCallout("B"));
	presenter.setPassengerLayerVisible(false);
	QVERIFY(!presenter.stationCallout("A") && !presenter.stationCallout("B"));
	// a closed card does not open without the layer, nor without a snapshot
	presenter.openStationCallout("B", &snapshot);
	QVERIFY(!presenter.stationCallout("B"));
	presenter.setPassengerLayerVisible(true);
	presenter.openStationCallout("B", nullptr);
	QVERIFY(!presenter.stationCallout("B"));
	presenter.openStationCallout("Nowhere", &snapshot);
	QVERIFY(!presenter.stationCallout("Nowhere"));
	// a new run takes the cards away with the scene
	presenter.openStationCallout("B", &snapshot);
	presenter.clear();
	QVERIFY(!presenter.stationCallout("B"));
}

// A click on the count of a station, in the far look, or on one of its platform bars, in the near look, announces the
// station and selects its square; the card closes with a click on empty canvas, which the window wires to the cards.
void TestRuntimeCanvas::stationCalloutOpensFromClicksAndCloses() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	zoomToFigures(f, 4.0);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2"})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QStringList clicked;
	QObject::connect(&f.scene, &NetworkScene::MousePressedOnStation, [&](const QString& station) { clicked << station; });
	int squares = 0;
	QObject::connect(&f.scene, &NetworkScene::MousePressedOnStationNode, [&squares](StationNodeItem*) { ++squares; });
	const auto press = [&f](const QPointF& scenePos) {
		QGraphicsSceneMouseEvent event(QEvent::GraphicsSceneMousePress);
		event.setButton(Qt::LeftButton);
		event.setButtons(Qt::LeftButton);
		event.setScenePos(scenePos);
		event.setWidget(f.view.viewport());
		f.scene.mousePressEvent(&event);
	};
	// the count, a little right of the pin and level with its top
	const auto& counts = PresenterAccess::stationCounts(presenter);
	QVERIFY(counts[0].pill->isVisible());
	press(f.view.mapToScene(f.view.mapFromScene(counts[0].pill->pos()) + QPoint(12, 8)));
	QCOMPARE(clicked, QStringList{"B"});
	QCOMPARE(squares, 1);
	presenter.openStationCallout(clicked.front(), &snapshot);
	StationCalloutItem* const card = presenter.stationCallout("B");
	QVERIFY(card);
	// a click on the card is taken by the card and selects nothing
	clicked.clear();
	// (the card ignores the transformation of the view, so its place is found through the view)
	press(f.view.mapToScene(f.view.mapFromScene(card->pos()) + card->cardRect().center().toPoint()));
	QVERIFY(clicked.isEmpty());
	QCOMPARE(f.scene.selectedItem(), card);
	QVERIFY(card->isVisible());

	// a platform bar, in the near look, with the card out of the way
	presenter.closeStationCallouts();
	PresenterAccess::setStationNearLook(presenter, true);
	const PlatformItem* const bar = PresenterAccess::allPlatforms(presenter).value(0);
	QVERIFY(bar->isVisible());
	squares = 0;
	press(bar->sceneBoundingRect().center());
	QCOMPARE(clicked, QStringList{"B"});
	QCOMPARE(squares, 1);
}

// A right-click on the count of a station or on a platform bar asks for the menu of the square of that station, the item
// that a left click there selects.
void TestRuntimeCanvas::stationCountAndBarOpenTheMenuOfTheirStation() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	zoomToFigures(f, 4.0);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2"})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QList<QGraphicsItem*> asked;
	QObject::connect(&f.scene, &NetworkScene::ContextMenuRequested,
		[&asked](QGraphicsItem* item, const QPointF&, const QPoint&, bool) { asked << item; });
	const auto rightClick = [&f](const QPointF& scenePos) {
		QGraphicsSceneContextMenuEvent event(QEvent::GraphicsSceneContextMenu);
		event.setReason(QGraphicsSceneContextMenuEvent::Mouse);
		event.setScenePos(scenePos);
		event.setWidget(f.view.viewport());
		f.scene.contextMenuEvent(&event);
	};
	const auto stationOf = [](QGraphicsItem* item) {
		const auto* square = qgraphicsitem_cast<StationNodeItem*>(item);
		return square && square->node ? QString::fromStdString(square->node->stationName) : QString();
	};
	const auto& counts = PresenterAccess::stationCounts(presenter);
	QVERIFY(counts[0].pill->isVisible());
	rightClick(f.view.mapToScene(f.view.mapFromScene(counts[0].pill->pos()) + QPoint(12, 8)));
	QCOMPARE(asked.size(), 1);
	QCOMPARE(stationOf(asked.front()), "B");

	PresenterAccess::setStationNearLook(presenter, true);
	const PlatformItem* const bar = PresenterAccess::allPlatforms(presenter).value(0);
	QVERIFY(bar->isVisible());
	rightClick(bar->sceneBoundingRect().center());
	QCOMPARE(asked.size(), 2);
	const auto* square = qgraphicsitem_cast<StationNodeItem*>(asked.back());
	QVERIFY(square);
	QCOMPARE(square->node, bar->node);
}

// A card stands on the mark of its station, so it closes when the station layer is switched off.
void TestRuntimeCanvas::stationCalloutClosesWithTheStationLayer() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1"})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	presenter.openStationCallout("B", &snapshot);
	QVERIFY(presenter.stationCallout("B"));
	// switching the layer on again changes nothing for an open card
	presenter.setStationLayerVisible(true);
	QVERIFY(presenter.stationCallout("B"));
	presenter.setStationLayerVisible(false);
	QVERIFY(!presenter.stationCallout("B"));
}

// Each part of the card has the tooltip with its numbers: the lines at the top that of the station, and a call its own, over its
// row and the note on the passengers left behind. The pointer over the card brings the tooltip, and a hand over what a click works on.
void TestRuntimeCanvas::stationCalloutHasATooltipForEachPart() {
	RunFixture f;
	auto* card = new StationCalloutItem;
	f.scene.addItem(card);
	card->onListPassengers = [] {};
	StationCalloutContent content;
	content.title = "B";
	content.waiting = "3 waiting";
	content.toolTip = "station";
	content.destinations = {{"A", 2}, {"C", 1}};
	content.calls = {{"08:05", "IC 2", "5", "4", "2 left behind", "second"}, {"08:00", "IC 1", "1", "1", "", "first"}};
	card->setContent(content);
	card->setVisible(true);
	const QRectF area = card->cardRect();
	const auto tipAt = [&](qreal fromBottom) { return card->toolTipAt(QPointF(area.center().x(), area.bottom() - fromBottom)); };
	QCOMPARE(card->toolTipAt(area.topLeft() + QPointF(20.0, 15.0)), "station");
	QCOMPARE(card->toolTipAt(card->destinationsRect().center()), "");
	QCOMPARE(card->toolTipAt(card->closeRect().center()), "");
	// up from the bottom: 10 px of padding, the last call of 17 px and the call before it with its note, 32 px
	QCOMPARE(tipAt(5.0), "");
	QCOMPARE(tipAt(12.0), "first");
	QCOMPARE(tipAt(30.0), "second");
	QCOMPARE(tipAt(55.0), "second");
	QCOMPARE(tipAt(65.0), "");

	f.view.setScene(&f.scene);
	f.view.resize(500, 400);
	f.view.show();
	f.view.centerOn(area.center());
	const auto point = [&](const QPointF& pos) {
		const QPoint at = f.view.mapFromScene(card->mapToScene(pos));
		QMouseEvent move(QEvent::MouseMove, QPointF(at), QPointF(f.view.viewport()->mapToGlobal(at)), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
		QApplication::sendEvent(f.view.viewport(), &move);
	};
	card->setPixelScale(std::abs(f.view.transform().m11()));
	point(area.topLeft() + QPointF(20.0, 15.0));
	QCOMPARE(card->toolTip(), "station");
	QCOMPARE(card->cursor().shape(), Qt::ArrowCursor);
	// the tooltip keeps up with the content under a pointer that rests
	content.toolTip = "station, a step later";
	card->setContent(content);
	QCOMPARE(card->toolTip(), "station, a step later");
	point(card->listRect().center());
	QCOMPARE(card->toolTip(), "");
	QCOMPARE(card->cursor().shape(), Qt::PointingHandCursor);
	point(card->closeRect().center());
	QCOMPARE(card->cursor().shape(), Qt::PointingHandCursor);
}

// The card stands above the mark, and below it where it would leave the top of the view.
void TestRuntimeCanvas::stationCalloutPlacesBelowAtTopOfView() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	zoomToFigures(f, 4.0);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1"})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	std::string listed;
	presenter.setStationPassengerList([&listed](const std::string& station) { listed = station; });
	presenter.openStationCallout("B", &snapshot);
	StationCalloutItem* const card = presenter.stationCallout("B");
	QVERIFY(card);
	const auto markNow = [&presenter] { return PresenterAccess::stationCounts(presenter)[0].overlay->pictureItem()->sceneBoundingRect(); };
	f.view.setSceneRect(-1e6, -1e6, 2e6, 2e6);
	const auto place = [&](int viewportY) {
		const qreal scale = std::abs(f.view.transform().m11());
		const QRectF before = markNow();
		f.view.centerOn(QPointF(before.center().x(), before.top() + (f.view.viewport()->height() / 2.0 - viewportY) / scale));
		presenter.updateViewOverlays([](const StationOverlayItem*) { return false; }, nullptr);
		return f.view.mapFromScene(QPointF(markNow().center().x(), markNow().top())).y();
	};
	// well inside the view: above the top of the mark
	QVERIFY(place(5000) > 1000);
	QVERIFY(!card->below());
	QVERIFY(near(card->pos().x(), markNow().center().x()) && near(card->pos().y(), markNow().top()));
	// at the top edge: below the bottom of the mark
	QVERIFY(place(20) < 200);
	QVERIFY(card->below());
	QVERIFY(near(card->pos().y(), markNow().bottom()));

	// the card stays inside the view sideways, with the pointer still at the station
	const auto placeAcross = [&](int viewportX) {
		const qreal scale = std::abs(f.view.transform().m11());
		const QRectF before = markNow();
		f.view.centerOn(QPointF(before.center().x() + (f.view.viewport()->width() / 2.0 - viewportX) / scale, before.top()));
		presenter.updateViewOverlays([](const StationOverlayItem*) { return false; }, nullptr);
	};
	const auto cardInView = [&]() {
		const QPointF origin = f.view.mapFromScene(card->pos());
		return QRectF(origin.x() + card->cardRect().left(), 0, card->cardRect().width(), 1);
	};
	const qreal width = f.view.viewport()->width();
	QVERIFY(width > StationCalloutItem::CardWidth + 40);
	placeAcross(static_cast<int>(width / 2));
	QCOMPARE(card->shift(), 0.0);
	placeAcross(20);
	QVERIFY(card->shift() > 0.0);
	QVERIFY(cardInView().left() >= 0.0);
	QVERIFY(std::abs(f.view.mapFromScene(card->pos()).x() - 20.0) < 2.0);
	placeAcross(static_cast<int>(width) - 20);
	QVERIFY(card->shift() < 0.0);
	QVERIFY(cardInView().right() <= width);
}

// The card covers about 340 by 230 pixels of the screen, but at a small zoom those are few scene units. The scene finds an
// item by its extent in the scene, so the card must have that extent as it is on the screen: with an extent in scene units
// the repaint of a region that the card covers would not reach it, and a card that moved or changed stayed painted in
// the old place and was drawn in part in the new one.
void TestRuntimeCanvas::stationCalloutStaysInSceneIndex() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	zoomToFigures(f, 4.0);
	f.view.setSceneRect(-1e6, -1e6, 2e6, 2e6);
	QVERIFY(std::abs(f.view.transform().m11()) < 0.5);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1"})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	std::string listed;
	presenter.setStationPassengerList([&listed](const std::string& station) { listed = station; });
	presenter.openStationCallout("B", &snapshot);
	StationCalloutItem* const card = presenter.stationCallout("B");
	QVERIFY(card);
	const auto markNow = [&presenter] { return PresenterAccess::stationCounts(presenter)[0].overlay->pictureItem()->sceneBoundingRect(); };
	const auto placeAt = [&](int viewportY) {
		const qreal scale = std::abs(f.view.transform().m11());
		const QRectF before = markNow();
		f.view.centerOn(QPointF(before.center().x(), before.top() + (f.view.viewport()->height() / 2.0 - viewportY) / scale));
		presenter.updateViewOverlays([](const StationOverlayItem*) { return false; }, nullptr);
	};
	// The card covers its area on the screen in the scene: its extent mapped to the view holds that area, and the scene
	// finds the card at points of the area far from its origin.
	const auto checkIndexed = [&](const char* what) {
		const QPointF origin = f.view.mapFromScene(card->pos());
		const QRectF onScreen(origin + card->cardRect().topLeft(), card->cardRect().size());
		const QRectF extent = f.view.mapFromScene(card->sceneBoundingRect()).boundingRect();
		QVERIFY2(extent.contains(onScreen.adjusted(2, 2, -2, -2)), what);
		for (const QPointF& at : {onScreen.center(), onScreen.topLeft() + QPointF(10, 10), onScreen.bottomRight() - QPointF(10, 10),
				 onScreen.topRight() + QPointF(-10, 10), onScreen.bottomLeft() + QPointF(10, -10)})
			QVERIFY2(f.scene.items(f.view.mapToScene(at.toPoint())).contains(card), what);
		// and it is as large on the screen as it is laid out
		QVERIFY2(std::abs(onScreen.width() - StationCalloutItem::CardWidth) < 1.0, what);
	};
	placeAt(350);
	QVERIFY(!card->below());
	checkIndexed("above");
	// a change of content that makes the card shorter
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	checkIndexed("shorter");
	// a flip below the station at the top of the view
	placeAt(20);
	QVERIFY(card->below());
	checkIndexed("below");
	// and back, after a zoom, which changes the scale that the card is given
	placeAt(350);
	f.view.zoomBy(1.5);
	presenter.updateViewOverlays([](const StationOverlayItem*) { return false; }, nullptr);
	placeAt(350);
	QVERIFY(!card->below());
	checkIndexed("zoomed");
	// "List passengers" lists the passengers of the station, and the × still closes the card: the card takes a click through
	// the transform. The link shows with the destinations of those who wait.
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1"})};
	snapshot.platforms[0].destinations = {{"A", 1}};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	placeAt(350);
	const QPointF origin = f.view.mapFromScene(card->pos());
	QVERIFY(!card->listRect().isEmpty());
	QGraphicsSceneMouseEvent list(QEvent::GraphicsSceneMousePress);
	list.setButton(Qt::LeftButton);
	list.setButtons(Qt::LeftButton);
	list.setScenePos(f.view.mapToScene((origin + card->listRect().center()).toPoint()));
	list.setWidget(f.view.viewport());
	list.setScreenPos(f.view.viewport()->mapToGlobal((origin + card->listRect().center()).toPoint()));
	f.scene.mousePressEvent(&list);
	QCOMPARE(listed, std::string("B"));
	QVERIFY(presenter.stationCallout("B"));
	QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
	press.setButton(Qt::LeftButton);
	press.setButtons(Qt::LeftButton);
	press.setScenePos(f.view.mapToScene((origin + card->closeRect().center()).toPoint()));
	press.setWidget(f.view.viewport());
	// the scene hands the press to the item under the screen position of the event
	press.setScreenPos(f.view.viewport()->mapToGlobal((origin + card->closeRect().center()).toPoint()));
	f.scene.mousePressEvent(&press);
	QVERIFY(!presenter.stationCallout("B"));
}

// The mark of a followed passenger rings its figure while the figures show, else the bar of its platform, follows the view, and
// goes with an empty ID, an unknown station and the passenger layer off.
void TestRuntimeCanvas::passengerMarkRingsTheFigureOrItsPlatform() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	PlatformItem* const platform = PresenterAccess::allPlatforms(presenter).value(0);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2"})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	PresenterAccess::setStationNearLook(presenter, true);
	zoomToFigures(f, 24.0);
	QVERIFY(platform->passengerIcons.size() == 2 && platform->passengerIcons[1]->isVisible());

	const std::optional<QPointF> onFigure = presenter.markPassenger("p2", platform->stationId, platform->platformId);
	QVERIFY(onFigure);
	const QGraphicsPathItem* ring = presenter.passengerMark();
	QVERIFY(ring && ring->isVisible());
	const QRectF figure = platform->passengerIcons[1]->sceneBoundingRect();
	QVERIFY(ring->sceneBoundingRect().contains(figure));
	QVERIFY(!ring->sceneBoundingRect().contains(platform->passengerIcons[0]->sceneBoundingRect()));
	QVERIFY(std::abs(onFigure->x() - figure.center().x()) < figure.width());

	// zoomed out the figures go, and the ring takes the bar of the platform
	zoomToFigures(f, 4.0);
	QVERIFY(!platform->passengerIcons[1]->isVisible());
	QVERIFY(presenter.markPassenger("p2", platform->stationId, platform->platformId));
	QVERIFY(ring->sceneBoundingRect().contains(platform->sceneBoundingRect()));

	// the ring goes and comes back with the passenger layer, without another mark
	presenter.setPassengerLayerVisible(false);
	QVERIFY(!ring->isVisible());
	QVERIFY(!presenter.markPassenger("p2", platform->stationId, platform->platformId));
	presenter.setPassengerLayerVisible(true);
	QVERIFY(ring->isVisible());
	QVERIFY(!presenter.markPassenger("p2", "nowhere", "P9"));
	QVERIFY(presenter.markPassenger("p2", platform->stationId, platform->platformId));
	QVERIFY(!presenter.markPassenger({}, {}, {}));
	QVERIFY(!ring->isVisible());

	// A cleared canvas forgets the passenger: the next canvas, a run or the track preview, has no ring until it is asked for.
	QVERIFY(presenter.markPassenger("p2", platform->stationId, platform->platformId));
	presenter.clear();
	QVERIFY(!presenter.passengerMark());
	presenter.showRuntime(f.model);
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	presenter.updateViewOverlays([](const StationOverlayItem*) { return false; }, nullptr);
	QVERIFY(!presenter.passengerMark());
}

// A station with 20 destinations lists every one of them, largest first. When the full card is taller than the view
// allows, the card stays within the view and the destination list scrolls inside it on wheel and scroll bar drag while
// the title and calls stay put and the wheel still zooms elsewhere.
void TestRuntimeCanvas::stationCalloutListsTwentyDestinationsAndScrolls() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	f.view.setScene(&f.scene);
	f.view.resize(640, 420);
	f.view.show();
	f.view.fitToBounds(QRectF(-5000.0, -5000.0, 20000.0, 10000.0));
	PresenterAccess::view(presenter) = &f.view;

	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 100;
	GuiPlatformState platform = platformWith("B", "P1", 200, Ids{});
	platform.passengerCount = 0;
	// 20 destinations with counts 1..20 supplied in reverse order so the presenter must sort them largest first
	for (int i = 1; i <= 20; ++i) {
		const std::string dest = "Dest" + QStringLiteral("%1").arg(i, 2, 10, QLatin1Char('0')).toStdString();
		platform.destinations.push_back({dest, i});
		platform.passengerCount += i;
	}
	snapshot.platforms = {platform};
	snapshot.stationCalls = {callOf("IC 3", 300, 12, 7, 0, 90), callOf("IC 2", 200, 5, 4, 2, 80)};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	presenter.openStationCallout("B", &snapshot);

	StationCalloutItem* const card = presenter.stationCallout("B");
	if (card == nullptr)
		QFAIL("station card did not open");
	QCOMPARE(card->content().destinations.size(), qsizetype(20));
	QCOMPARE(card->content().destinations.first().name, QStringLiteral("Dest20"));
	QCOMPARE(card->content().destinations.first().count, 20);
	QCOMPARE(card->content().destinations.last().name, QStringLiteral("Dest01"));
	QCOMPARE(card->content().destinations.last().count, 1);

	// The card fits inside the 420 px view and enables scrolling over the destination list.
	const QPointF origin = f.view.mapFromScene(card->pos());
	const QRectF onScreen(origin + card->cardRect().topLeft(), card->cardRect().size());
	QCOMPARE_LT(card->cardRect().height(), card->fullHeight());
	QCOMPARE_GE(onScreen.top(), 0.0);
	QCOMPARE_LE(onScreen.bottom(), static_cast<qreal>(f.view.viewport()->height()));
	QVERIFY(card->canScroll());
	QCOMPARE(card->scrollOffset(), 0.0);
	QCOMPARE_GT(card->maxScrollOffset(), 0.0);
	// the shortened list shows whole rows of 17 px
	QCOMPARE(std::fmod(card->destinationsRect().height(), 17.0), 0.0);
	QVERIFY(!card->scrollBarRect().isEmpty());
	QVERIFY(!card->scrollThumbRect().isEmpty());

	// Render before and after scrolling: header and calls stay identical while the destination rows move.
	const auto renderCard = [card]() {
		const QRectF bounds = card->boundingRect();
		QImage image(qCeil(bounds.width()), qCeil(bounds.height()), QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::transparent);
		QPainter painter(&image);
		painter.translate(-bounds.topLeft());
		card->paint(&painter, nullptr, nullptr);
		return image;
	};
	const QImage atTop = renderCard();

	// Wheel down over the destination list scrolls the list and does not zoom the canvas.
	const qreal zoomBefore = f.view.zoomRatio();
	const QPoint destPoint = (origin + card->destinationsRect().center()).toPoint();
	QWheelEvent wheelDown(destPoint, f.view.viewport()->mapToGlobal(destPoint), QPoint(0, 0), QPoint(0, -120),
		Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
	QApplication::sendEvent(f.view.viewport(), &wheelDown);
	QCOMPARE_GT(card->scrollOffset(), 0.0);
	QVERIFY(near(f.view.zoomRatio(), zoomBefore));

	// Two-finger pixel scroll over the destination list scrolls smoothly without panning or zooming the view.
	const qreal offsetAfterNotch = card->scrollOffset();
	QWheelEvent pixelScroll(destPoint, f.view.viewport()->mapToGlobal(destPoint), QPoint(0, -20), QPoint(0, -20),
		Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
	QApplication::sendEvent(f.view.viewport(), &pixelScroll);
	QVERIFY(near(card->scrollOffset(), std::min(card->maxScrollOffset(), offsetAfterNotch + 20.0)));
	QVERIFY(near(f.view.zoomRatio(), zoomBefore));

	const QImage scrolled = renderCard();
	const QRectF bounds = card->boundingRect();
	const QRectF destArea = card->destinationsRect();
	const int destTopPx = qFloor(destArea.top() - bounds.top());
	const int destBottomPx = qCeil(destArea.bottom() - bounds.top());
	const int cardLeftPx = qCeil(card->cardRect().left() - bounds.left()) + 2;
	const int cardRightPx = qFloor(card->cardRect().right() - bounds.left()) - 2;
	auto regionsDiffer = [&](int yStart, int yEnd) {
		for (int y = yStart; y < yEnd; ++y)
			for (int x = cardLeftPx; x < cardRightPx; ++x)
				if (atTop.pixel(x, y) != scrolled.pixel(x, y))
					return true;
		return false;
	};
	QVERIFY2(!regionsDiffer(qCeil(card->cardRect().top() - bounds.top()) + 2, destTopPx - 1),
		"header stayed fixed while scrolling");
	QVERIFY2(regionsDiffer(destTopPx + 1, destBottomPx - 1),
		"destination rows changed when scrolled");
	QVERIFY2(!regionsDiffer(destBottomPx + 2, qFloor(card->cardRect().bottom() - bounds.top()) - 2),
		"calls table stayed fixed while scrolling");

	// Wheel over the header (outside the destination list) still zooms the canvas and keeps the scroll offset.
	const qreal offsetBeforeHeaderWheel = card->scrollOffset();
	const QPoint headerPoint = (origin + QPointF(card->cardRect().center().x(), card->cardRect().top() + 18.0)).toPoint();
	QWheelEvent headerWheel(headerPoint, f.view.viewport()->mapToGlobal(headerPoint), QPoint(0, 0), QPoint(0, 120),
		Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
	QApplication::sendEvent(f.view.viewport(), &headerWheel);
	QCOMPARE_GT(f.view.zoomRatio(), zoomBefore);
	QCOMPARE(card->scrollOffset(), offsetBeforeHeaderWheel);
	presenter.updateViewOverlays([](const StationOverlayItem*) { return false; }, nullptr);

	// Dragging the scroll bar thumb to the bottom reaches maxScrollOffset().
	const QPointF originZoomed = f.view.mapFromScene(card->pos());
	const QPointF thumbStart = card->scrollThumbRect().center();
	const QPointF trackEnd(card->scrollBarRect().center().x(), card->scrollBarRect().bottom());
	const auto sendCardMouse = [&](QEvent::Type type, const QPointF& itemPos, Qt::MouseButton button, Qt::MouseButtons buttons) {
		const QPoint viewPos = (originZoomed + itemPos).toPoint();
		QMouseEvent mouse(type, QPointF(viewPos), QPointF(f.view.viewport()->mapToGlobal(viewPos)), button, buttons, Qt::NoModifier);
		QApplication::sendEvent(f.view.viewport(), &mouse);
	};
	sendCardMouse(QEvent::MouseButtonPress, thumbStart, Qt::LeftButton, Qt::LeftButton);
	sendCardMouse(QEvent::MouseMove, trackEnd, Qt::NoButton, Qt::LeftButton);
	sendCardMouse(QEvent::MouseButtonRelease, trackEnd, Qt::LeftButton, Qt::NoButton);
	QVERIFY(near(card->scrollOffset(), card->maxScrollOffset()));

	// Playback update with fewer destinations clamps the scroll offset; when all fit, scrolling turns off and wheel zooms.
	snapshot.platforms[0].destinations.resize(12);
	snapshot.timestep = 101;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QCOMPARE_LE(card->scrollOffset(), card->maxScrollOffset());

	// Reopening after closing resets the scroll offset to the top.
	const qreal beforeClose = card->scrollOffset();
	QCOMPARE_GT(beforeClose, 0.0);
	presenter.closeStationCallout("B");
	presenter.openStationCallout("B", &snapshot);
	QCOMPARE(card->scrollOffset(), 0.0);

	// Switching an item's content directly to another station also resets its scroll offset.
	card->setScrollOffset(card->maxScrollOffset());
	QCOMPARE_GT(card->scrollOffset(), 0.0);
	StationCalloutContent other = card->content();
	other.title = QStringLiteral("A");
	card->setContent(other);
	QCOMPARE(card->scrollOffset(), 0.0);

	// Shrinking to 2 destinations removes the scroll bar and lets wheel events over the list zoom the view again.
	snapshot.platforms[0].destinations.resize(2);
	snapshot.timestep = 102;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QVERIFY(!card->canScroll());
	QVERIFY(card->scrollBarRect().isEmpty());
	const qreal zoomBeforeShortWheel = f.view.zoomRatio();
	const QPoint shortDestPoint = (f.view.mapFromScene(card->pos()) + card->destinationsRect().center()).toPoint();
	QWheelEvent shortWheel(shortDestPoint, f.view.viewport()->mapToGlobal(shortDestPoint), QPoint(0, 0), QPoint(0, 120),
		Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
	QApplication::sendEvent(f.view.viewport(), &shortWheel);
	QCOMPARE_GT(f.view.zoomRatio(), zoomBeforeShortWheel);
}

// A zoom alone, with no step, swaps the count of a platform for the queue of figures and back, and a click on a figure
// picks its passenger.
void TestRuntimeCanvas::zoomSwitchesCountAndFigures() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.source->passengers = true;
	presenter.showRuntime(f.model);
	PresenterAccess::setStationNearLook(presenter, true);
	PlatformItem* const platform = PresenterAccess::allPlatforms(presenter).value(0);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2", "p3"})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	const auto figuresShown = [platform]() {
		return std::all_of(platform->passengerIcons.cbegin(), platform->passengerIcons.cend(),
			[](const PassengerItem* icon) { return icon->isVisible(); });
	};
	QCOMPARE(platform->passengerIcons.size(), qsizetype(3));
	// Below the detail zoom the count shows, the number alone, and the figures do not.
	QVERIFY(platform->textIcon->isVisible());
	QCOMPARE(platform->textIcon->toPlainText(), "3");
	QVERIFY(platform->textIcon->flags().testFlag(QGraphicsItem::ItemIgnoresTransformations));
	QVERIFY(!figuresShown());
	zoomToFigures(f, 24.0);
	// Above it the figures show and the count does not.
	QVERIFY(!platform->textIcon->isVisible());
	QVERIFY(figuresShown());
	zoomToFigures(f, 4.0);
	QVERIFY(platform->textIcon->isVisible());
	QVERIFY(!figuresShown());
	// The switch is at a figure height of 18 pixels on the screen, not at a zoom ratio.
	zoomToFigures(f, 17.0);
	QVERIFY(platform->textIcon->isVisible());
	QVERIFY(!figuresShown());
	zoomToFigures(f, 19.0);
	QVERIFY(!platform->textIcon->isVisible());
	QVERIFY(figuresShown());
	zoomToFigures(f, 4.0);
	// A platform without passengers shows no count.
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	QVERIFY(!platform->textIcon->isVisible());

	// A click on a figure picks its passenger.
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2", "p3"})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	zoomToFigures(f, 24.0);
	const PassengerItem* picked = nullptr;
	QObject::connect(&f.scene, &NetworkScene::MousePressedOnPassenger, [&picked](PassengerItem* passenger) { picked = passenger; });
	const PassengerItem* const second = platform->passengerIcons[1];
	QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
	press.setButton(Qt::LeftButton);
	press.setButtons(Qt::LeftButton);
	press.setScenePos(second->sceneBoundingRect().center());
	press.setWidget(f.view.viewport());
	f.scene.mousePressEvent(&press);
	QCOMPARE(picked, second);
	presenter.clear();
}

// A live train glides along the drawn line of its track from where it is drawn, and every step draws it wagon by wagon
// where it is then, so every corner of every body stays on the line around a bend too. The host hears where it is drawn
// at every step.
void TestRuntimeCanvas::trainGlidesAlongBentLine() {
	QGraphicsScene bentScene;
	NetworkView bentView;
	bentView.setScene(&bentScene);
	bentView.resize(400, 300);
	NetworkPresenter bent(&bentScene, &bentView);
	auto geometry = std::make_unique<FakeGeometry>();
	geometry->track(0).sceneTrackId = "T";
	bent.setGeometrySource(std::move(geometry));
	SceneModel bentModel;
	bentModel.tracks = {{"T"}};
	bentModel.nodes = {{"T.a", "T", 0.0, 0.0}, {"T.b", "T", 4.8, 2.0}, {"T.c", "T", 10.0, 0.0}};
	bentModel.arcs = {{"T.arc.1", "T", "T.a", "T.b", 0.0, 0.0, 12.0}, {"T.arc.2", "T", "T.b", "T.c", 0.0, 0.0, 12.0}};
	bentModel.blocks = {{"s0", "T", 5.0}, {"s1", "T", 5.0}};
	// The run draws the track with the line of the preview.
	bent.showPreview(bentModel);
	bent.showRuntime(bentModel);
	bentView.fitToBounds(bentScene.itemsBoundingRect());
	RecordingHost host;
	host.promoted = true;
	bent.setFrameHost(&host);
	qint64 now = 0;
	bent.setClock([&now]() { return now; });
	const TrackPreviewLine* const line = bent.trackLine("T");
	const auto turn = [line]() {
		const QLineF first(line->points[0].x, line->points[0].y, line->points[1].x, line->points[1].y);
		const QLineF second(line->points[1].x, line->points[1].y, line->points[2].x, line->points[2].y);
		return first.angleTo(second);
	};
	// The line of the track bends at its middle node.
	if (line == nullptr)
		QFAIL("the run draws no line of track T");
	QCOMPARE(line->points.size(), std::size_t(3));
	QCOMPARE_GT(turn(), 20.0);
	QCOMPARE_LT(turn(), 340.0);
	// half the width of a body, and a hundredth of it
	const qreal half = 0.10 * bent.track_separation * bent.presentationScale();
	const qreal close = 0.01 * half;

	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	const auto deliver = [&](double headKm) {
		snapshot.timestep += 1;
		snapshot.trains = {trainOfWagons(3, headKm)};
		bent.apply(snapshot, NetworkPresenter::Playback::Live);
	};
	deliver(4.5);
	TrainItemGroup* const train = bent.trainGroup(0);
	// The train of three wagons is drawn on the bent line.
	if (train == nullptr)
		QFAIL("the step draws no train");
	QVERIFY(train->isVisible());
	QCOMPARE(train->trainPolygonItemList->size(), qsizetype(3));
	const std::vector<QLineF> drawnLine = segmentsOf(*line);
	// The furthest that a corner of a body gets from the line, whether the host heard the centre of the train as it is
	// drawn, and whether every step moved the train. While the whole train is on one leg of the line, that centre is on
	// the line at the middle of its bodies. Around the bend it is the centre of the two pieces of line from the tail to
	// the bend and from the bend to the head, inside the bend and off the line, as the middle of the bodies is, no
	// further than half the width of a body from it. An end of the train that is so little past the bend that the inside
	// of the bend reaches further along the line is drawn at the bend, without that piece, which the centre still counts:
	// the centre is then on the line, and no further than half the width of a body from the middle of the bodies.
	qreal farthest = 0.0;
	bool heard = true;
	bool everyStep = true;
	const auto stepBy = [&](qint64 ms) {
		now += ms;
		const QPointF before = bent.trainCenter(0);
		host.moves.clear();
		bent.stepTrains();
		farthest = std::max(farthest, farthestCorner(*train, drawnLine));
		const QPointF center = bent.trainCenter(0);
		const QPointF back = drawnBack(*train);
		const QPointF front = drawnFront(*train);
		const auto onLeg = [&](const QLineF& leg) { return distanceTo({leg}, front) <= close && distanceTo({leg}, back) <= close; };
		const bool oneLeg = onLeg(drawnLine[0]) || onLeg(drawnLine[1]);
		const qreal fromBodies = QLineF(drawnCentre(*train), center).length();
		const QPointF bend = drawnLine[0].p2();
		const qreal toBend = QLineF(back, bend).length();
		const qreal fromBend = QLineF(bend, front).length();
		const QPointF bendCentre = ((back + bend) * toBend + (bend + front) * fromBend) / (2.0 * (toBend + fromBend));
		const bool endAtBend = toBend <= close || fromBend <= close;
		heard &= host.moves.size() == 1 && QLineF(host.moves.back(), center).length() <= close
			&& (oneLeg ? distanceTo(drawnLine, center) <= close && fromBodies <= (endAtBend ? half : close)
					   : QLineF(bendCentre, center).length() <= close && fromBodies <= half);
		everyStep &= QLineF(center, before).length() > close;
	};
	const auto headAt = [&](double headKm) { return QLineF(drawnFront(*train), linePointAt(*line, headKm)).length() <= close; };

	// The glide from 4.5 km to 5.7 km lasts five times the update interval, 500 ms, at an even speed, and starts where
	// the train is drawn. Its first 200 ms take the head around the bend at 4.8 km.
	now = 100;
	deliver(5.7);
	// The glide starts where the train is drawn, and the host hears that place.
	QVERIFY(bent.trainMoving(0));
	QVERIFY(headAt(4.5));
	QCOMPARE_LE(QLineF(host.placedAt, bent.trainCenter(0)).length(), close);
	QCOMPARE_LE(distanceTo(drawnLine, host.placedAt), close);
	bool even = true;
	for (int ms = 5; ms <= 200; ms += 5) {
		stepBy(5);
		even &= headAt(4.5 + 1.2 * ms / 500.0);
	}
	QVERIFY2(even, "the head of a gliding train moves along the line at an even speed");

	// An update 200 ms after the last one, during the glide, starts the next glide where the train is drawn. Of the
	// intervals of 100 and 200 ms the glide takes five times the shorter one, 500 ms.
	now = 300;
	deliver(6.3);
	QVERIFY2(headAt(4.5 + 1.2 * 200.0 / 500.0), "a new update during a glide continues from where the train is drawn");
	for (int ms = 5; ms <= 495; ms += 5)
		stepBy(5);
	const bool onItsWay = bent.trainMoving(0);
	stepBy(5);
	// The next glide lasts 500 ms and ends at the new place.
	QVERIFY(onItsWay);
	QVERIFY(!bent.trainMoving(0));
	QVERIFY(headAt(6.3));
	// Every corner of every body stays on the drawn line at every step around the bend: half the width of a body from
	// it, and the outer corner of a body that bends with the line, its mitre, half that width from both legs.
	const qreal bend = qDegreesToRadians(std::min(turn(), 360.0 - turn()));
	QCOMPARE_LE(farthest, half / std::cos(bend / 2.0) + close);
	QVERIFY2(heard,
		"the host hears the centre of the train as it is drawn at every step: on the line on one leg, and at the "
		"centre of the line under it around the bend");
	QVERIFY2(everyStep, "every step of a glide moves the train");

	// Updates every 40 ms, as at Fastest, each 10 ms after a step. Once the longer intervals are no longer among the last
	// eight but one, a glide lasts 200 ms, so every update finds the train on its way and every step moves it. A glide
	// goes on from the step before its update, so the last one ends 190 ms after its update.
	double head = 6.3;
	bool eachUpdate = true;
	for (int update = 0; update < 12; ++update) {
		now += 10;
		if (update > 0)
			eachUpdate &= bent.trainMoving(0);
		head += 0.1;
		deliver(head);
		for (int step = 0; step < 3; ++step)
			stepBy(10);
	}
	now += 150;
	bent.stepTrains();
	eachUpdate &= bent.trainMoving(0);
	now += 10;
	bent.stepTrains();
	// At updates every 40 ms the train moves at every step, and a glide lasts 200 ms.
	QVERIFY(eachUpdate);
	QVERIFY(everyStep);
	QVERIFY(!bent.trainMoving(0));
	QVERIFY(headAt(head));

	// A pause is not an update interval.
	now += 3000;
	head += 0.1;
	deliver(head);
	now += 199;
	bent.stepTrains();
	const bool beforeEnd = bent.trainMoving(0);
	now += 1;
	bent.stepTrains();
	// The update after a pause glides as long as the ones before.
	QVERIFY(beforeEnd);
	QVERIFY(!bent.trainMoving(0));

	// An event loop too busy to run the steps does not hold the train back: the next update draws it where its glide is
	// by the clock, a fifth of the way.
	const double standing = head;
	now += 40;
	head += 0.1;
	deliver(head);
	now += 40;
	deliver(head + 0.1);
	// An update after steps that did not run draws the train where its glide is by the clock.
	QVERIFY(headAt(standing + 0.1 * 40.0 / 200.0));
	QCOMPARE_LE(QLineF(host.placedAt, bent.trainCenter(0)).length(), close);
	head += 0.1;

	// A train that runs backwards, and one that jumps further than the visible view, is placed at once.
	now += 40;
	deliver(head - 0.1);
	// A train that moves backwards is placed at once.
	QVERIFY(!bent.trainMoving(0));
	QVERIFY(headAt(head - 0.1));
	bentView.zoomBy(40.0);
	now += 40;
	deliver(head + 0.9);
	// A train that jumps further than the visible view is placed at once.
	QVERIFY(!bent.trainMoving(0));
	QVERIFY(headAt(head + 0.9));

	// A train that moves half the visible view at every update glides on, although after a few updates it is drawn more
	// than the visible view behind its newest place: the jump is measured from the place of the last update.
	head += 0.9;
	const QRectF visible = bentView.mapToScene(bentView.viewport()->rect()).boundingRect();
	const qreal view = std::max(visible.width(), visible.height());
	const qreal perKm = QLineF(linePointAt(*line, 10.0), linePointAt(*line, 4.8)).length() / 5.2;
	const double move = 0.5 * view / perKm;
	bool glidesOn = true;
	for (int update = 0; update < 5; ++update) {
		now += 40;
		head += move;
		deliver(head);
		glidesOn &= bent.trainMoving(0);
	}
	// A train that moves less than the visible view at every update glides, however far behind it is drawn.
	QCOMPARE_LT(head, 10.0);
	QVERIFY(glidesOn);
	QCOMPARE_GT(QLineF(drawnFront(*train), linePointAt(*line, head)).length(), view);
	bent.setFrameHost(nullptr);
	bent.setClock({});
}

// Through a crossover from one track to another every step draws the train where it is too, and every corner of every
// body stays on the line it runs on: the first track up to the switch, the connection and the second track after it. The
// centre of the train is the centre of the middle of its bodies, where no end of a body is closer to an end of the
// connection than the width of a body: there the inside of the bend is cut short and its corners are no longer even on
// both sides of the drawn track.
void TestRuntimeCanvas::trainRunsOverCrossover() {
	QGraphicsScene crossScene;
	NetworkView crossView;
	crossView.setScene(&crossScene);
	crossView.resize(400, 300);
	NetworkPresenter cross(&crossScene, &crossView);
	auto geometry = std::make_unique<FakeGeometry>();
	geometry->makeCrossover();
	cross.setGeometrySource(std::move(geometry));
	SceneModel crossModel;
	crossModel.tracks = {{"T"}, {"U"}};
	crossModel.nodes = {{"T.a", "T", 0.0, 0.0}, {"T.b", "T", 10.0, 0.0}, {"U.a", "U", 0.0, 1.0}, {"U.b", "U", 10.0, 1.0}};
	crossModel.arcs = {{"T.arc", "T", "T.a", "T.b", 0.0, 0.0, 12.0}, {"U.arc", "U", "U.a", "U.b", 0.0, 0.0, 12.0}};
	cross.showPreview(crossModel);
	cross.showRuntime(crossModel);
	crossView.fitToBounds(crossScene.itemsBoundingRect());
	RecordingHost host;
	host.promoted = true;
	cross.setFrameHost(&host);
	qint64 now = 0;
	cross.setClock([&now]() { return now; });
	const TrackPreviewLine* const first = cross.trackLine("T");
	const TrackPreviewLine* const second = cross.trackLine("U");
	const qreal half = 0.10 * cross.track_separation * cross.presentationScale();
	const qreal close = 0.01 * half;
	// The two tracks of the crossover are drawn apart.
	if (first == nullptr || second == nullptr)
		QFAIL("the run draws no line of both tracks");
	QCOMPARE_GT(QLineF(linePointAt(*first, 5.0), linePointAt(*second, 5.0)).length(), 20.0 * half);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.trains = {trainOfWagons(3, 3.2)};
	cross.apply(snapshot, NetworkPresenter::Playback::Live);
	TrainItemGroup* const train = cross.trainGroup(0);
	// The train of three wagons is drawn on the first track.
	if (train == nullptr)
		QFAIL("the step draws no train");
	QVERIFY(train->isVisible());
	QCOMPARE(train->trainPolygonItemList->size(), qsizetype(3));
	std::vector<QLineF> runsOn = segmentsOf(*first);
	for (const QLineF& segment : segmentsOf(*second))
		runsOn.push_back(segment);
	runsOn.emplace_back(linePointAt(*first, 4.0), linePointAt(*second, 6.0));
	qreal farthest = farthestCorner(*train, runsOn);
	bool centred = true;
	const std::vector<QPointF> bends = {linePointAt(*first, 4.0), linePointAt(*second, 6.0)};
	// Whether the middle of the bodies, and so the centre of the train, can be compared.
	const auto evenBodies = [&]() { return !endNearCorner(*train, bends, 2.0 * half); };
	// Updates every 250 ms, 1.2 km apart, take the train from 3.2 km, on the first track, to 8 km, on the second.
	for (int update = 1; update <= 4; ++update) {
		for (int ms = 5; ms <= 250; ms += 5) {
			now += 5;
			if (ms == 250) {
				snapshot.timestep += 1;
				snapshot.trains = {trainOfWagons(3, 3.2 + 1.2 * update)};
				cross.apply(snapshot, NetworkPresenter::Playback::Live);
			} else {
				cross.stepTrains();
			}
			farthest = std::max(farthest, farthestCorner(*train, runsOn));
			centred &= !evenBodies() || QLineF(drawnCentre(*train), cross.trainCenter(0)).length() <= close;
		}
	}
	while (cross.trainMoving(0)) {
		now += 5;
		cross.stepTrains();
		farthest = std::max(farthest, farthestCorner(*train, runsOn));
		centred &= !evenBodies() || QLineF(drawnCentre(*train), cross.trainCenter(0)).length() <= close;
	}
	// The train runs over the crossover to its place on the second track.
	QCOMPARE_LE(QLineF(drawnFront(*train), linePointAt(*second, 8.0)).length(), close);
	// Every corner of every body stays on the line through the crossover at every step.
	QCOMPARE_LE(farthest, half + close);
	QVERIFY2(centred, "the centre of the train is the centre of its drawn bodies through the crossover");
	cross.setFrameHost(nullptr);
	cross.setClock({});
}

// A train of three wagons runs over the short connection of ShortCrossover, half a metre at a time. Every body is the
// drawn track under its wagon stroked at the width of a body: the middle of the body runs along the drawn track and every
// edge of both of its sides lies half that width from the middle, along the bends at both ends of the connection too,
// also while an end of a wagon is just past a bend. The front of the train and its back are that width across, centred
// on the drawn track and square to it, where they are further from an end of the connection than the width of a body.
// Closer to it, the piece past the bend can be shorter than the inside of the bend reaches along it; the body then ends
// at the bend, square to the rest of it.
void TestRuntimeCanvas::wagonKeepsWidthOverShortConnection() {
	ShortCrossover f;
	if (f.first == nullptr || f.second == nullptr)
		QFAIL("the run draws no line of both tracks");
	const qreal half = 0.10 * f.presenter.track_separation * f.presenter.presentationScale();
	const qreal close = 0.01 * half;
	const QPointF start = f.drawnAt(4000.0);
	const QPointF end = f.drawnAt(4005.0);
	const qreal metre = QLineF(f.drawnAt(3999.0), start).length();
	// The connection is drawn steep: more than ten times as long as the 5 m of track that it spans, and more than four
	// times as long as a body is wide.
	QCOMPARE_GT(QLineF(start, end).length(), 10.0 * 5.0 * metre);
	QCOMPARE_GT(QLineF(start, end).length(), 4.0 * 2.0 * half);
	std::vector<QLineF> runsOn = segmentsOf(*f.first);
	for (const QLineF& segment : segmentsOf(*f.second))
		runsOn.push_back(segment);
	runsOn.emplace_back(start, end);
	// The distance from a corner to the straight line through two points.
	const auto fromLine = [](const QPointF& corner, const QPointF& one, const QPointF& other) {
		const QPointF along = other - one;
		return std::fabs(along.x() * (corner.y() - one.y()) - along.y() * (corner.x() - one.x()))
			/ std::hypot(along.x(), along.y());
	};
	// How far the end of a body with these two corners is from the width of a body across, from point in the middle and
	// from square to direction.
	const auto endOff = [half](const QPointF& one, const QPointF& other, const QPointF& point, const QPointF& direction) {
		return std::max({std::fabs(QLineF(one, other).length() - 2.0 * half), QLineF((one + other) / 2.0, point).length(),
			std::fabs(QPointF::dotProduct(one - other, direction))});
	};
	// Whether the point of the drawn track at the position along the route in metres is closer to an end of the
	// connection than the width of a body.
	const auto nearBend = [&f, &start, &end, half](double metres) {
		return QLineF(f.drawnAt(metres), start).length() < 2.0 * half || QLineF(f.drawnAt(metres), end).length() < 2.0 * half;
	};
	int onConnection = 0;
	int besideBend = 0;
	qreal middleOff = 0.0;
	qreal sideOff = 0.0;
	qreal frontOff = 0.0;
	qreal backOff = 0.0;
	for (int halfMetres = 2 * 3980; halfMetres <= 2 * 4180; ++halfMetres) {
		const double head = halfMetres / 2.0;
		f.place(head);
		const TrainItemGroup* const train = f.presenter.trainGroup(0);
		if (train == nullptr)
			QFAIL("the step draws no train");
		bool endNearBend = false;
		bool endOnConnection = false;
		for (int wagonEnd = 0; wagonEnd <= 3; ++wagonEnd) {
			const double at = head - 50.0 * wagonEnd;
			endNearBend = endNearBend || nearBend(at);
			endOnConnection = endOnConnection || (at > 4000.0 && at < 4005.0);
		}
		besideBend += endNearBend ? 1 : 0;
		onConnection += endOnConnection ? 1 : 0;
		for (const TrainBodyItem* body : *train->trainPolygonItemList) {
			const QPolygonF polygon = body->mapToScene(body->polygon());
			const int corners = static_cast<int>(polygon.size());
			if (corners < 4 || corners % 2 != 0)
				QFAIL("a body has no shape of two sides");
			const auto middle = [&polygon, corners](int i) { return (polygon[i] + polygon[corners - 1 - i]) / 2.0; };
			for (int i = 0; i < corners / 2; ++i) {
				middleOff = std::max(middleOff, distanceTo(runsOn, middle(i)));
				if (i + 1 == corners / 2)
					continue;
				for (const int corner : {i, i + 1, corners - 1 - i, corners - 2 - i})
					sideOff = std::max(sideOff, std::fabs(fromLine(polygon[corner], middle(i), middle(i + 1)) - half));
			}
		}
		const TrainBodyItem* const headBody = train->trainPolygonItemList->first();
		const TrainBodyItem* const tailBody = train->trainPolygonItemList->last();
		const QPolygonF front = headBody->mapToScene(headBody->polygon());
		const QPolygonF back = tailBody->mapToScene(tailBody->polygon());
		const int backCorners = static_cast<int>(back.size());
		if (!nearBend(head))
			frontOff = std::max(frontOff, endOff(front.first(), front.last(), f.drawnAt(head), f.directionAt(head)));
		if (!nearBend(head - 150.0))
			backOff = std::max(backOff, endOff(back[backCorners / 2 - 1], back[backCorners / 2], f.drawnAt(head - 150.0), f.directionAt(head - 150.0)));
	}
	// Ends of the wagons were on the connection, and close to its ends, at places that were checked.
	QCOMPARE_GE(onConnection, 8);
	QCOMPARE_GE(besideBend, 8);
	// The middle of every body runs along the drawn track.
	QCOMPARE_LE(middleOff, close);
	// Every edge of the sides of every body lies half the width of a body from its middle, also along the bends.
	QCOMPARE_LE(sideOff, close);
	// The front and the back of the train are the width of a body across, on the drawn track and square to it.
	QCOMPARE_LE(frontOff, close);
	QCOMPARE_LE(backOff, close);
}

// While a train runs over the short connection of ShortCrossover, its badge stays at its centre as trainCenter() finds
// it, where the camera that follows the train puts the middle of the view, also while the train bends over the
// connection.
void TestRuntimeCanvas::badgeStaysAtCentreOverShortConnection() {
	ShortCrossover f;
	const qreal close = 0.001 * f.presenter.track_separation * f.presenter.presentationScale();
	qreal farthest = 0.0;
	for (int head = 3980; head <= 4180; ++head) {
		f.place(head);
		const TrainBadgeItem* const badge = PresenterAccess::trainBadges(f.presenter).value(0, nullptr);
		if (badge == nullptr)
			QFAIL("the train has no badge");
		farthest = std::max(farthest, QLineF(badge->pos(), f.presenter.trainCenter(0)).length());
	}
	QCOMPARE_LE(farthest, close);
}

// Where two sections of a route lie on two tracks drawn side by side, the drawn path steps from one track to the other at
// the single position where the sections meet. The centre of a train that runs over that join in steps of 5 m moves at
// every step about as far as the train, without a jump to the other track, and stays at the centre of its drawn bodies.
void TestRuntimeCanvas::trainCentreStepsOverJoin() {
	QGraphicsScene joinScene;
	NetworkView joinView;
	joinView.setScene(&joinScene);
	joinView.resize(400, 300);
	NetworkPresenter join(&joinScene, &joinView);
	auto geometry = std::make_unique<FakeGeometry>();
	geometry->makeJoin();
	join.setGeometrySource(std::move(geometry));
	SceneModel joinModel;
	joinModel.tracks = {{"T"}, {"U"}};
	// U runs 40 m beside T: further than the width of a body, and less than half a wagon.
	joinModel.nodes = {{"T.a", "T", 0.0, 0.0}, {"T.b", "T", 10.0, 0.0}, {"U.a", "U", 0.0, 0.04}, {"U.b", "U", 10.0, 0.04}};
	joinModel.arcs = {{"T.arc", "T", "T.a", "T.b", 0.0, 0.0, 12.0}, {"U.arc", "U", "U.a", "U.b", 0.0, 0.0, 12.0}};
	join.showPreview(joinModel);
	join.showRuntime(joinModel);
	joinView.fitToBounds(joinScene.itemsBoundingRect());
	const TrackPreviewLine* const first = join.trackLine("T");
	const TrackPreviewLine* const second = join.trackLine("U");
	const qreal half = 0.10 * join.track_separation * join.presentationScale();
	const qreal close = 0.01 * half;
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	// A replay frame that places the train of three wagons, 300 m long, with its head the given metres past 4.8 km.
	const auto place = [&](int metres) {
		snapshot.timestep += 1;
		snapshot.trains = {trainOfWagons(3, 4.8 + metres / 1000.0)};
		join.apply(snapshot, NetworkPresenter::Playback::Replay);
	};
	place(0);
	const TrainItemGroup* const train = join.trainGroup(0);
	// The train of three wagons is drawn before the join.
	if (first == nullptr || second == nullptr)
		QFAIL("the run draws no line of both tracks");
	if (train == nullptr)
		QFAIL("the step draws no train");
	QVERIFY(train->isVisible());
	// A step of 5 m moves the centre 5 m along the tracks and, while the join is under the train, sideways by 5/300 of
	// the distance between the tracks, as 5 m of the 300 m of the train pass from one track to the other. A jump to the
	// other track would move it the whole distance at once.
	const qreal step = QLineF(linePointAt(*first, 4.8), linePointAt(*first, 4.805)).length();
	const qreal side = QLineF(linePointAt(*first, 5.0), linePointAt(*second, 5.0)).length();
	const qreal length = QLineF(linePointAt(*first, 4.8), linePointAt(*first, 5.1)).length();
	const qreal most = step * (1.0 + side / length) + close;
	// The tracks of the join are drawn further apart than a body is wide and than the train moves in a step.
	QCOMPARE_GT(side, 2.0 * half);
	QCOMPARE_GT(side, 5.0 * most);
	qreal farthestMove = 0.0;
	qreal farthestFromBodies = 0.0;
	QPointF center = join.trainCenter(0);
	for (int metres = 5; metres <= 600; metres += 5) {
		place(metres);
		const QPointF next = join.trainCenter(0);
		farthestMove = std::max(farthestMove, QLineF(center, next).length());
		farthestFromBodies = std::max(farthestFromBodies, QLineF(drawnCentre(*train), next).length());
		center = next;
	}
	// The train runs over the join onto the second track.
	QCOMPARE_LE(QLineF(drawnFront(*train), linePointAt(*second, 5.4)).length(), close);
	// The centre of the train moves about as far as the train at every step over the join.
	QCOMPARE_LE(farthestMove, most);
	// Only the wagon over the join is drawn across from one track to the other, so the middle of the bodies is off the
	// track under the train by about a sixth of the distance between the tracks. The centre of the train stays at the
	// middle of its drawn bodies over the join.
	QCOMPARE_LE(farthestFromBodies, half);
}

// A train that the host does not follow is drawn again at a step only while it is near the visible scene, within as far
// again on every side.
void TestRuntimeCanvas::drawsOnlyTrainsNearVisibleScene() {
	QGraphicsScene farScene;
	NetworkView farView;
	farView.setScene(&farScene);
	farView.resize(400, 300);
	// The view is laid out, and no event loop runs, so no paint changes the clock of the trains.
	farView.show();
	NetworkPresenter far(&farScene, &farView);
	auto geometry = std::make_unique<FakeGeometry>();
	geometry->track(0).sceneTrackId = "T";
	far.setGeometrySource(std::move(geometry));
	SceneModel farModel;
	farModel.tracks = {{"T"}};
	farModel.nodes = {{"T.a", "T", 0.0, 0.0}, {"T.b", "T", 10.0, 0.0}};
	farModel.arcs = {{"T.arc", "T", "T.a", "T.b", 0.0, 0.0, 12.0}};
	far.showPreview(farModel);
	far.showRuntime(farModel);
	farView.fitToBounds(farScene.itemsBoundingRect());
	RecordingHost host;
	far.setFrameHost(&host);
	qint64 now = 0;
	far.setClock([&now]() { return now; });
	const TrackPreviewLine* const line = far.trackLine("T");
	const qreal close = 0.001 * far.track_separation * far.presentationScale();
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	const auto deliver = [&](double headKm) {
		snapshot.timestep += 1;
		snapshot.trains = {trainOfWagons(3, headKm)};
		far.apply(snapshot, NetworkPresenter::Playback::Live);
	};
	// a glide of 500 ms from 4.5 km to 4.8 km
	deliver(4.5);
	now = 100;
	deliver(4.8);
	TrainItemGroup* const train = far.trainGroup(0);
	// The train that is not followed glides.
	if (line == nullptr)
		QFAIL("the run draws no line of track T");
	if (train == nullptr)
		QFAIL("the step draws no train");
	QVERIFY(far.trainMoving(0));
	// The view shows about 0.5 km around 0.5 km.
	farView.zoomBy(20.0);
	farView.centerOnExactly(linePointAt(*line, 0.5));
	const QPointF before = drawnFront(*train);
	now += 50;
	far.stepTrains();
	// A step does not draw a train far outside the visible scene again.
	QCOMPARE_LE(QLineF(drawnFront(*train), before).length(), close);
	QVERIFY(far.trainMoving(0));
	farView.centerOnExactly(linePointAt(*line, 4.6));
	now += 25;
	far.stepTrains();
	// A step draws it where it is by the clock once it is near the visible scene.
	QCOMPARE_LE(QLineF(drawnFront(*train), linePointAt(*line, 4.5 + 0.3 * 75.0 / 500.0)).length(), close);
	// The update after a step that left the train out draws it where its glide is by the clock.
	farView.centerOnExactly(linePointAt(*line, 0.5));
	now += 10;
	far.stepTrains();
	now += 10;
	deliver(5.0);
	// An update draws a train that the last step left out where its glide is by the clock.
	QCOMPARE_LE(QLineF(drawnFront(*train), linePointAt(*line, 4.5 + 0.3 * 95.0 / 500.0)).length(), close);
	far.setFrameHost(nullptr);
	far.setClock({});
}

// A train enters at the start of its route, at 0 km, and runs 20 m in every update of 100 ms. Its middle reaches the
// start of the route between the second and the third update, and its tail at the fifth. Until then only its head is
// drawn.
void TestRuntimeCanvas::enteringTrainGlidesOnward() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	qint64& now = f.now;
	f.update(0.0);
	bool glides = true;
	bool headSteady = true;
	bool centreOnward = true;
	double centre = presenter.trainCenter(0).x();
	const auto centreMovesOn = [&]() {
		const double next = presenter.trainCenter(0).x();
		centreOnward &= next >= centre - 1e-9;
		centre = next;
	};
	const auto stepFor = [&](int ms) {
		for (int elapsed = 10; elapsed <= ms; elapsed += 10) {
			now += 10;
			presenter.stepTrains();
			centreMovesOn();
		}
	};
	for (int step = 1; step <= 8; ++step) {
		stepFor(100);
		const double head = f.drawnHead();
		f.update(0.02 * step);
		glides &= presenter.trainMoving(0);
		// A train with its head at the start of its route has no part on it, and so no shape.
		headSteady &= std::isnan(head) ? std::isnan(f.drawnHead()) : std::fabs(f.drawnHead() - head) < 1e-6;
		centreMovesOn();
	}
	stepFor(500);
	// A train that enters its route glides from where it is drawn at every update.
	QVERIFY(glides);
	QVERIFY(headSteady);
	// The centre of a train that enters its route never moves back, also when its middle reaches the start.
	QVERIFY(centreOnward);
	QVERIFY(near(centre, 110.0));
	QVERIFY(!presenter.trainMoving(0));
}

// A glide that starts at the end of a section, where the next section begins, starts where the train is drawn and goes
// on into the next section: a tenth of the way through its 500 ms after 50 ms.
void TestRuntimeCanvas::glideStartsAtSectionEnd() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.update(5.05);
	const double boundary = drawnMiddle(*presenter.runTrains()[0]).x();
	f.now += 100;
	f.update(5.15);
	bool boundaryGlide = presenter.trainMoving(0) && near(boundary, 5000.0) && near(drawnMiddle(*presenter.runTrains()[0]).x(), boundary);
	f.now += 50;
	presenter.stepTrains();
	boundaryGlide &= near(drawnMiddle(*presenter.runTrains()[0]).x(), 5000.0 + 100.0 / 10.0);
	QVERIFY2(boundaryGlide, "a glide that starts at the end of a section starts where the train is drawn");
}

// At a steady 200 ms between updates, steps of 10 ms move the drawn middle by about the same distance, from one glide to
// the next. A glide of 600 ms spans three updates, so the train takes a few updates to reach its speed after it
// appears: the steps of the first five updates are left out.
void TestRuntimeCanvas::steadyRhythmGivesEvenSpeed() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	std::vector<double> steps;
	double previous = 0.0;
	for (int tick = 0; tick <= 300; ++tick) {
		f.now = tick * 10;
		// The steps run at every tick, as their timer runs whatever the updates do, and an update comes just after the
		// step of its tick.
		presenter.stepTrains();
		if (tick % 20 == 0)
			f.update(1.0 + 0.04 * (tick / 20.0));
		const double middle = drawnMiddle(*presenter.runTrains()[0]).x();
		if (tick > 100)
			steps.push_back(middle - previous);
		previous = middle;
	}
	const auto [smallest, largest] = std::minmax_element(steps.begin(), steps.end());
	// At a steady rhythm a gliding train moves at an even speed across the updates.
	QVERIFY(!steps.empty());
	QCOMPARE_GT(*smallest, 0.0);
	QCOMPARE_LE(*largest, 1.25 * *smallest);
}

// A step of Play, with a replay glide above 0, moves the train from where it is drawn to its next place over that time. A
// replay frame is delivered as the window does for a step of Play.
void TestRuntimeCanvas::replayPlayGlidesOverStep() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	const auto deliver = [&f](double headKm) {
		f.snapshot.timestep += 1;
		f.snapshot.trains = {trainAt(headKm)};
		f.presenter.apply(f.snapshot, NetworkPresenter::Playback::Replay);
	};
	const auto stepTo = [&f](qint64 at) {
		f.now = at;
		f.presenter.stepTrains();
	};
	presenter.setReplayGlideMs(200);
	deliver(1.0);
	// The first frame draws the train where it is.
	const double from = f.drawnHead();
	QVERIFY(!presenter.trainMoving(0));
	deliver(1.04);
	const qint64 start = f.now;
	// The next second starts a glide, which draws nothing yet.
	QVERIFY(presenter.trainMoving(0));
	QVERIFY(near(f.drawnHead(), from));
	stepTo(start + 100);
	const double half = f.drawnHead();
	QVERIFY(presenter.trainMoving(0));
	QCOMPARE_GT(half, from + 1e-6);
	stepTo(start + 200);
	const double to = f.drawnHead();
	QCOMPARE_GT(to, half + 1e-6);
	QVERIFY(near(half, from + (to - from) / 2.0));
	QVERIFY(!presenter.trainMoving(0));
	QVERIFY(near(to, from + 40.0));

	// A step that comes while the glide still runs, as the timer can fire early, goes on from where the train is drawn:
	// the head never moves back and reaches the new place when that step's glide ends.
	deliver(1.08);
	const qint64 second = f.now;
	stepTo(second + 100);
	double previous = f.drawnHead();
	deliver(1.12);
	const qint64 third = f.now;
	QCOMPARE_GE(f.drawnHead(), previous - 1e-6);
	bool onward = true;
	for (qint64 at = third + 10; at <= third + 200; at += 10) {
		stepTo(at);
		onward &= f.drawnHead() >= previous - 1e-6;
		previous = f.drawnHead();
	}
	QVERIFY(onward);
	QVERIFY(!presenter.trainMoving(0));
	QVERIFY(near(f.drawnHead(), from + 120.0));
}

// A seek places the train at its new place at once, with no glide to run, also after a glide has started.
void TestRuntimeCanvas::replaySeekPlacesAtOnce() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	const auto deliver = [&f](double headKm) {
		f.snapshot.timestep += 1;
		f.snapshot.trains = {trainAt(headKm)};
		f.presenter.apply(f.snapshot, NetworkPresenter::Playback::Replay);
	};
	presenter.setReplayGlideMs(200);
	deliver(1.0);
	deliver(1.04);
	QVERIFY(presenter.trainMoving(0));
	const double from = f.drawnHead();
	// The window stops the glides and gives a seek a glide of 0.
	presenter.stopTrainAnimations();
	presenter.setReplayGlideMs(0);
	deliver(1.5);
	QVERIFY(!presenter.trainMoving(0));
	const double placed = f.drawnHead();
	QVERIFY(near(placed, from + 500.0));
	f.now += 300;
	presenter.stepTrains();
	QVERIFY(!presenter.trainMoving(0));
	QVERIFY(near(f.drawnHead(), placed));
}

// With irregular gaps between the updates the drawn middle never moves back.
void TestRuntimeCanvas::irregularGapsNeverMoveTrainBack() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	f.update(1.0);
	bool onward = true;
	double previous = drawnMiddle(*presenter.runTrains()[0]).x();
	double headKm = 1.0;
	for (const int gap : {100, 60, 250, 30, 170, 90, 400, 40, 120, 200, 20, 300}) {
		for (int ms = 10; ms <= gap; ms += 10) {
			f.now += 10;
			if (ms == gap) {
				headKm += 0.01;
				f.update(headKm);
			} else {
				presenter.stepTrains();
			}
			const double middle = drawnMiddle(*presenter.runTrains()[0]).x();
			onward &= middle >= previous - 1e-9;
			previous = middle;
		}
	}
	QVERIFY2(onward, "with irregular gaps between the updates a gliding train never moves back");
}

// One gap of 900 ms, after a slow frame, in a rhythm of 33 ms leaves the glides at five times the rhythm, 165 ms. The
// glide after the gap starts at 1.04 km, where the train stands. The update after the next step leaves the train where
// that step drew it, and its glide goes on from there from the time of that step.
void TestRuntimeCanvas::longGapDoesNotSlowGlides() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	qint64& now = f.now;
	f.update(1.0);
	for (int step = 1; step <= 4; ++step) {
		now += 33;
		f.update(1.0 + 0.01 * step);
	}
	now += 900;
	f.update(1.05);
	now += 10;
	presenter.stepTrains();
	const double from = 1040.0 + 10.0 * 10.0 / 165.0;
	const bool afterGap = near(f.drawnHead(), from);
	now += 23;
	f.update(1.06);
	const bool stays = near(f.drawnHead(), from);
	now += 10;
	presenter.stepTrains();
	// One long gap between updates does not slow the glides that follow it.
	QVERIFY(afterGap);
	QVERIFY(stays);
	QVERIFY(near(f.drawnHead(), from + (1060.0 - from) * 33.0 / 165.0));
}

// An update that comes while a train glides, between two steps, leaves the train where the last step drew it. The next
// step moves it on from there at the speed of the glide that the update starts, as far as the time since the step
// before the update, so every move on screen comes from a step. The train runs 10 m in each update of 40 ms, so its
// glides last 200 ms, and the steps come every 16 ms, between the updates.
void TestRuntimeCanvas::updateLeavesGlidingTrainInPlace() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	qint64& now = f.now;
	double headKm = 1.0;
	f.update(headKm);
	bool updateKeepsPlace = true;
	bool stepAtGlideSpeed = true;
	int checkedUpdates = 0;
	qint64 lastStep = 0;
	qint64 nextStep = 8;
	for (int count = 1; count <= 25; ++count) {
		for (; nextStep < 40 * count; nextStep += 16) {
			now = nextStep;
			presenter.stepTrains();
			lastStep = nextStep;
		}
		now = 40 * count;
		const double before = f.drawnHead();
		const QPointF centreBefore = presenter.trainCenter(0);
		headKm += 0.01;
		f.update(headKm);
		if (count < 10)
			continue;
		++checkedUpdates;
		const double after = f.drawnHead();
		updateKeepsPlace &= after == before && presenter.trainCenter(0) == centreBefore;
		now = nextStep;
		presenter.stepTrains();
		stepAtGlideSpeed &=
			near(f.drawnHead(), after + (headKm * 1000.0 - after) * static_cast<double>(nextStep - lastStep) / 200.0);
		lastStep = nextStep;
		nextStep += 16;
	}
	// An update leaves a gliding train where the last step drew it, and the next step moves it on at the new speed.
	QCOMPARE(checkedUpdates, 16);
	QVERIFY(updateKeepsPlace);
	QVERIFY(stepAtGlideSpeed);
}

// The timer of the steps runs on the event loop at its own pace while the updates come, here every 5 ms, more often than
// its 16 ms, on a clock that runs. The updates do not hold its steps off: in 600 ms its steps, about 36, move the train
// between two updates at least 6 times.
void TestRuntimeCanvas::updatesDoNotHoldOffSteps() {
	MotionFixture f;
	QElapsedTimer running;
	running.start();
	f.presenter.setClock([&running]() { return running.elapsed(); });
	double headKm = 1.0;
	f.update(headKm);
	double atUpdate = f.drawnHead();
	int liveUpdates = 0;
	int movedBetween = 0;
	QTimer updater;
	updater.setTimerType(Qt::PreciseTimer);
	QObject::connect(&updater, &QTimer::timeout, &updater, [&]() {
		movedBetween += f.drawnHead() != atUpdate ? 1 : 0;
		headKm += 0.001;
		f.update(headKm);
		atUpdate = f.drawnHead();
		++liveUpdates;
	});
	updater.start(5);
	QEventLoop wait;
	QTimer::singleShot(600, &wait, &QEventLoop::quit);
	wait.exec();
	updater.stop();
	// Updates that come more often than the steps do not hold them off.
	QCOMPARE_GE(liveUpdates, 20);
	QCOMPARE_GE(movedBetween, 6);
}

// A train at a constant simulated speed whose updates come unevenly, 20, 60, 25 and 55 ms apart, moves at an even speed:
// after the first 24 updates, every step of 5 ms moves it by the same distance within a tenth. Its glides last five
// times the longest interval but one, 300 ms, so each update changes the speed only a little.
void TestRuntimeCanvas::unevenUpdatesGiveEvenSpeed() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	qint64& now = f.now;
	double headKm = 1.0;
	f.update(headKm);
	std::vector<double> moves;
	double previous = f.drawnHead();
	int updates = 0;
	for (int cycle = 0; cycle < 12; ++cycle) {
		for (const int gap : {20, 60, 25, 55}) {
			for (int ms = 5; ms <= gap; ms += 5) {
				now += 5;
				// An update comes just after the step of its tick.
				presenter.stepTrains();
				if (ms == gap) {
					headKm += 0.01;
					f.update(headKm);
					++updates;
				}
				const double head = f.drawnHead();
				if (updates > 24)
					moves.push_back(head - previous);
				previous = head;
			}
		}
	}
	std::vector<double> sortedMoves = moves;
	std::sort(sortedMoves.begin(), sortedMoves.end());
	const double medianMove = sortedMoves.empty() ? 0.0 : sortedMoves[sortedMoves.size() / 2];
	// A train whose updates come unevenly moves at an even speed from one step to the next.
	QVERIFY(!moves.empty());
	QCOMPARE_GE(sortedMoves.front(), 0.9 * medianMove);
	QCOMPARE_LE(sortedMoves.back(), 1.1 * medianMove);

	// At a pause the train goes on to the place of its last update at the same speed, stops there at the end of its
	// glide, and never passes it.
	const double last = headKm * 1000.0;
	bool beforeLast = true;
	bool sameSpeed = true;
	for (int ms = 5; ms < 300; ms += 5) {
		now += 5;
		presenter.stepTrains();
		beforeLast &= f.drawnHead() < last && presenter.trainMoving(0);
		sameSpeed &= std::fabs((f.drawnHead() - previous) - medianMove) <= 0.1 * medianMove;
		previous = f.drawnHead();
	}
	bool stops = true;
	for (int ms = 0; ms < 1000; ms += 5) {
		now += 5;
		presenter.stepTrains();
		stops &= near(f.drawnHead(), last) && !presenter.trainMoving(0);
	}
	// A pause stops the train at the place of its last update, which it never passes.
	QVERIFY(beforeLast);
	QVERIFY(sameSpeed);
	QVERIFY(stops);
}

// A train that stops at 1.1 km, after updates of 50 ms that move it 10 m each, goes on in the glide of its last move,
// 250 ms, while the updates that follow leave it at its place. When that glide ends it stands at its place, and from
// then on no step and no update changes its body. It never passes its place.
void TestRuntimeCanvas::stoppingTrainReachesItsPlace() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	qint64& now = f.now;
	const double stopKm = 1.0 + 0.01 * 10;
	for (int step = 0; step <= 10; ++step) {
		now += 50;
		f.update(1.0 + 0.01 * step);
	}
	const double place = stopKm * 1000.0;
	const auto body = [&presenter]() { return presenter.runTrains()[0]->trainPolygonItemList->at(0)->polygon(); };
	const auto sameBody = [](const QPolygonF& left, const QPolygonF& right) {
		return std::equal(left.begin(), left.end(), right.begin(), right.end(),
			[](const QPointF& a, const QPointF& b) { return a.x() == b.x() && a.y() == b.y(); });
	};
	bool glidesOn = true;
	bool standsStill = true;
	bool neverPasses = true;
	QPolygonF stood;
	for (int ms = 5; ms <= 1500; ms += 5) {
		now += 5;
		presenter.stepTrains();
		if (ms % 50 == 0)
			f.update(stopKm);
		neverPasses &= f.drawnHead() <= place + 1e-6;
		if (ms < 250) {
			glidesOn &= f.drawnHead() < place - 1e-6 && presenter.trainMoving(0);
		} else {
			if (stood.isEmpty())
				stood = body();
			standsStill &= near(f.drawnHead(), place) && !presenter.trainsMoving() && sameBody(body(), stood);
		}
	}
	// A train that stops reaches its place when its last glide ends, and then no step changes its body.
	QVERIFY(glidesOn);
	QVERIFY(standsStill);
	QVERIFY(neverPasses);
}

// A train that changes its route or its direction is placed at once, also where it could glide on.
void TestRuntimeCanvas::newRouteOrDirectionPlacesTrainAtOnce() {
	MotionFixture f;
	NetworkPresenter& presenter = f.presenter;
	qint64& now = f.now;
	GuiSimulationSnapshot& snapshot = f.snapshot;
	const auto send = [&](double atKm, int route, bool reversed) {
		GuiTrainState state = trainAt(atKm);
		state.routeIndex = route;
		state.reversedDirection = reversed;
		snapshot.timestep += 1;
		snapshot.trains = {state};
		presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	};
	send(5.0, 0, false);
	now += 40;
	send(5.1, 0, false);
	const bool glidesFirst = presenter.trainMoving(0);
	now += 40;
	send(5.2, 1, false);
	const bool newRoute = !presenter.trainMoving(0) && near(drawnMiddle(*presenter.runTrains()[0]).x(), 5150.0);
	now += 40;
	send(5.3, 1, false);
	const bool glidesOnIt = presenter.trainMoving(0);
	now += 40;
	send(5.4, 1, true);
	// A train that changes its route or its direction is placed at once. Reversed, the positions along route 1 run
	// against the X of its sections from the start of each, so the train is drawn from 4.7 to 4.6 km.
	QVERIFY(glidesFirst);
	QVERIFY(newRoute);
	QVERIFY(glidesOnIt);
	QVERIFY(!presenter.trainMoving(0));
	QVERIFY(near(drawnMiddle(*presenter.runTrains()[0]).x(), 4650.0));
}

// A followed train at a constant simulated speed whose updates come unevenly, 20, 60, 25 and 55 ms apart, moves the view
// by even steps: after the first 24 updates, the centre of the view moves by the same distance within a tenth from one
// frame of 16 ms to the next.
void TestRuntimeCanvas::followedTrainMovesViewEvenly() {
	QGraphicsScene followScene;
	NetworkView followView;
	followView.setScene(&followScene);
	followView.resize(400, 300);
	// The view is laid out, and no event loop runs, so only the test moves the trains and the view.
	followView.show();
	NetworkPresenter followed(&followScene, &followView);
	auto geometry = std::make_unique<FakeGeometry>();
	geometry->track(0).sceneTrackId = "T";
	followed.setGeometrySource(std::move(geometry));
	SceneModel followModel;
	followModel.tracks = {{"T"}};
	followModel.nodes = {{"T.a", "T", 0.0, 0.0}, {"T.b", "T", 10.0, 0.0}};
	followModel.arcs = {{"T.arc", "T", "T.a", "T.b", 0.0, 0.0, 12.0}};
	followed.showPreview(followModel);
	followed.showRuntime(followModel);
	followView.fitToBounds(followScene.itemsBoundingRect());
	// The view shows about 0.5 km.
	followView.zoomBy(20.0);
	qint64 now = 0;
	FollowCamera camera(&followView);
	camera.setClock([&now]() { return now; });
	followed.setClock([&now]() { return now; });
	FollowingHost host(camera);
	host.presenter = &followed;
	followed.setFrameHost(&host);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	double headKm = 2.0;
	const auto deliver = [&]() {
		snapshot.timestep += 1;
		snapshot.trains = {trainOfWagons(3, headKm)};
		followed.apply(snapshot, NetworkPresenter::Playback::Live);
	};
	deliver();
	const auto centre = [&followView]() { return followView.mapToScene(followView.viewport()->rect().center()); };
	const qreal pixel = 1.0 / std::abs(followView.transform().m11());
	const int gaps[] = {20, 60, 25, 55};
	int updates = 0;
	qint64 nextUpdate = gaps[0];
	qint64 nextFrame = 16;
	QPointF previous = centre();
	std::vector<qreal> moves;
	while (updates < 48) {
		if (nextUpdate <= nextFrame) {
			now = nextUpdate;
			headKm += 0.01;
			deliver();
			++updates;
			nextUpdate += gaps[updates % 4];
		} else {
			now = nextFrame;
			followed.stepTrains();
			const QPointF here = centre();
			if (updates > 24)
				moves.push_back(QLineF(here, previous).length() / pixel);
			previous = here;
			nextFrame += 16;
		}
	}
	std::vector<qreal> sorted = moves;
	std::sort(sorted.begin(), sorted.end());
	const qreal median = sorted.empty() ? 0.0 : sorted[sorted.size() / 2];
	// A followed train whose updates come unevenly moves the view by even steps.
	QVERIFY(camera.hasTarget());
	QVERIFY(!camera.running());
	QCOMPARE_GT(median, 1.0);
	QCOMPARE_GE(sorted.front(), 0.9 * median);
	QCOMPARE_LE(sorted.back(), 1.1 * median);
	followed.setFrameHost(nullptr);
	followed.setClock({});
}

// The trains of a snapshot are found by their index, whatever the order of the snapshot.
void TestRuntimeCanvas::findsTrainsByIndex() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	presenter.showRuntime(f.model);
	const auto train = [](int index, double headKm) {
		GuiTrainState state = trainAt(headKm);
		state.index = index;
		return state;
	};
	qint64 now = 0;
	presenter.setClock([&now]() { return now; });
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.trains = {train(3, 2.5), train(1, 5.5), train(2, 7.5)};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// Each train of the snapshot is added.
	QCOMPARE(presenter.runTrains().size(), qsizetype(3));

	snapshot.timestep = 11;
	snapshot.trains = {train(2, 8.5), train(3, 3.5), train(1, 6.5)};
	now = 100;
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// past the end of the glides
	now = 1000;
	presenter.stepTrains();
	const auto headOf = [&presenter](int index) {
		for (const TrainItemGroup* group : presenter.runTrains())
			if (group->index == index)
				return group->trainPolygonItemList->at(0)->polygon()[0].x();
		return -1.0;
	};
	// Each train of the snapshot is moved and none is added twice.
	QCOMPARE(presenter.runTrains().size(), qsizetype(3));
	QVERIFY(near(headOf(3), 3500.0));
	QVERIFY(near(headOf(1), 6500.0));
	QVERIFY(near(headOf(2), 8500.0));
	presenter.clear();
	presenter.setClock({});
	// The canvas is empty before the first round: clear leaves nothing of the runs before it.
	QVERIFY(presenterEmpty(presenter));
	QVERIFY(f.scene.items().isEmpty());
}

// The canvas is built, filled with the steps of a run and of its replay, with a selection on it, and cleared again and
// again. Nothing of an earlier round is left, and the next round draws what the first one drew.
void TestRuntimeCanvas::roundsLeaveNothingBehind() {
	RunFixture f;
	QGraphicsScene& scene = f.scene;
	NetworkPresenter& presenter = f.presenter;
	FakeGeometry* const source = f.source;
	// The canvas is empty before the first round.
	QVERIFY(presenterEmpty(presenter));
	QVERIFY(scene.items().isEmpty());
	qsizetype itemsAtEnd[2] = {0, 0};
	for (int round = 0; round < 20; ++round) {
		source->passengers = round % 2 == 1;
		presenter.showRuntime(f.model);
		SignalItem* const head = PresenterAccess::signalsByAheadId(presenter)["s0"].front();

		GuiSimulationSnapshot snapshot;
		snapshot.timestep = 10;
		snapshot.trains = {trainAt(7.5)};
		snapshot.signalStates = {GuiSignalState{"s0", 75, head->reversedDirection, 3, false}};
		snapshot.sectionStates = {GuiSectionState{"s1", true, true}};
		if (source->passengers) {
			snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2", "p3"})};
		}
		presenter.apply(snapshot, NetworkPresenter::Playback::Live);

		// a selection of a train, a signal and a passenger
		TrainItemGroup* const train = presenter.runTrains().value(0);
		presenter.paintTrainPassengerInfo(train);
		presenter.setInspectedSignal(head);
		presenter.setHighlight(train);
		if (source->passengers) {
			PassengerItem* const icon = PresenterAccess::allPlatforms(presenter).value(0)->passengerIcons.value(0);
			presenter.paintPassengerInfoIcon(icon, passengerStateIn(&snapshot, icon->passengerId), false);
		}

		// the train runs on, passengers board and arrive, and a message of a virtual coupling comes and goes
		for (int step = 0; step < 4; ++step) {
			snapshot.timestep = 11 + step;
			snapshot.trains = {trainAt(8.0 + step * 0.5)};
			snapshot.virtualCouplingMessages.clear();
			if (step == 1)
				snapshot.virtualCouplingMessages.push_back({12, "T1", "message"});
			if (source->passengers)
				listPassengers(snapshot.platforms[0], step % 2 == 0 ? Ids({"p1", "p3", "p4"}) : Ids({"p1", "p5"}));
			presenter.apply(snapshot, NetworkPresenter::Playback::Live);
		}
		snapshot.trains[0].outOfSimulation = true;
		presenter.apply(snapshot, NetworkPresenter::Playback::Live);

		// the replay of the run, forward and back
		presenter.stopTrainAnimations();
		for (const int time : {20, 15, 25, 10}) {
			snapshot.timestep = time;
			snapshot.trains = {trainAt(7.5 + (time - 10) * 0.1)};
			if (source->passengers)
				listPassengers(snapshot.platforms[0], time % 2 == 0 ? Ids({"p1", "p2"}) : Ids({"p2", "p1", "p6"}));
			presenter.apply(snapshot, NetworkPresenter::Playback::Replay);
		}
		// A round holds one train and one badge, whatever the earlier rounds drew.
		QCOMPARE(presenter.runTrains().size(), qsizetype(1));
		QCOMPARE(PresenterAccess::trainBadges(presenter).size(), qsizetype(1));
		// The selection is on the canvas before it is cleared.
		QVERIFY(PresenterAccess::trainPaxInfoItem(presenter));
		QVERIFY(presenter.inspectedSignal());
		QVERIFY(presenter.hasHighlight());
		QVERIFY(!source->passengers || PresenterAccess::paxIconInfoItem(presenter));
		itemsAtEnd[round % 2] = round < 2 ? scene.items().size() : itemsAtEnd[round % 2];
		// A round draws as many items as the first round of its kind.
		QCOMPARE(scene.items().size(), itemsAtEnd[round % 2]);

		presenter.clear();
		QApplication::processEvents();
		// Clear leaves no item, entry or pointer of the round.
		QVERIFY(presenterEmpty(presenter));
		QVERIFY(scene.items().isEmpty());
	}
}

// The heads of a run name their track by its id in the scene and their sections by the labels of the scene of the run,
// in the tooltip and in Find. The runtime number of the track and the section ids stay on the heads, and the ids find a
// head too.
void TestRuntimeCanvas::headsUseSceneLabels() {
	QGraphicsScene labelScene;
	NetworkPresenter labelPresenter(&labelScene, nullptr);
	auto geometry = std::make_unique<FakeGeometry>();
	geometry->track(0).sceneTrackId = "T";
	labelPresenter.setGeometrySource(std::move(geometry));
	SceneModel labelled;
	labelled.tracks = {{"T"}};
	labelled.nodes = {{"T.a", "T", 0.0, 0.0}, {"T.b", "T", 5.0, 0.0}, {"T.c", "T", 10.0, 0.0}};
	labelled.arcs = {{"T.arc.1", "T", "T.a", "T.b", 0.0, 0.0, 12.0}, {"T.arc.2", "T", "T.b", "T.c", 0.0, 0.0, 12.0}};
	labelled.blocks = {{"s0", "T", 5.0}, {"s1", "T", 5.0}};
	labelPresenter.showRuntime(labelled);
	const SignalItem* forward = nullptr;
	for (const SignalItem* head : labelPresenter.runSignals())
		if (!head->reversedDirection)
			forward = head;
	// The presenter gives the id in the scene of a track line of the run.
	QCOMPARE(labelPresenter.sceneTrackId(0), "T");
	QVERIFY(labelPresenter.sceneTrackId(1).empty());
	// A head of a run keeps its track number and section ids and gets the track id and the section labels.
	if (forward == nullptr)
		QFAIL("the run has no head facing right");
	QCOMPARE(forward->trackID, 0);
	QCOMPARE(forward->sceneTrackId, "T");
	QCOMPARE(forward->sectionAheadId, "s1");
	QCOMPARE(forward->sectionAheadLabel, "T 5.000 to 10.000 km");
	QCOMPARE(forward->sectionBehindId, "s0");
	QCOMPARE(forward->sectionBehindLabel, "T 0.000 to 5.000 km");
	// The tooltip of a head of a run names the track by its id.
	QCOMPARE(forward->inspectionIdentity(), "Track T at 5 km");
	const QList<NetworkPresenter::FindTarget> targets = labelPresenter.findTargets();
	const auto target = [&targets](const QString& label) {
		const auto found = std::find_if(targets.cbegin(), targets.cend(),
			[&label](const NetworkPresenter::FindTarget& candidate) { return candidate.label == label; });
		return found == targets.cend() ? nullptr : &*found;
	};
	const NetworkPresenter::FindTarget* signalTarget = target("Signal: track T at 5 km, facing right");
	// Find names a head by its track, position and direction and keeps the ids and labels of its sections as keys.
	if (signalTarget == nullptr)
		QFAIL("Find has no target for the head");
	QCOMPARE(signalTarget->item, forward);
	QCOMPARE(signalTarget->keys, "s1 s0 T 5.000 to 10.000 km T 0.000 to 5.000 km");
	QVERIFY2(target("Station: B (track T)") != nullptr, "Find names the track of a station node by its id");
	labelPresenter.clear();
}

// A run draws a track whose view sets double_switch as the original drew a double switch: the middle arc and no node
// dot. Without that view the track of four nodes keeps its three arcs and the dot at its end.
void TestRuntimeCanvas::doubleSwitchDrawsMiddleArc() {
	QGraphicsScene switchScene;
	NetworkPresenter switchPresenter(&switchScene, nullptr);
	auto geometry = std::make_unique<FakeGeometry>();
	BlockSet& track = geometry->track(0);
	track.sceneTrackId = "B0";
	track.len = 3;
	track.numNodes = 4;
	track.member.resize(3);
	track.member[1].endNode.X = 7.5;
	track.member[1].endNode.stationName.clear();
	track.member[1].endNode.stationPlatformId.clear();
	track.member[2].startNode.X = 7.5;
	track.member[2].endNode.X = 10.0;
	switchPresenter.setGeometrySource(std::move(geometry));
	const auto dots = [&switchScene]() {
		int count = 0;
		for (QGraphicsItem* item : switchScene.items()) {
			const auto* node = qgraphicsitem_cast<NodeItem*>(item);
			if (node && node->rect().width() > 0.0)
				++count;
		}
		return count;
	};
	SceneModel switchModel;
	switchPresenter.showRuntime(switchModel);
	// A run draws the three arcs of a track of four nodes and the dot at its end.
	QCOMPARE(PresenterAccess::allArcs(switchPresenter).size(), qsizetype(3));
	QCOMPARE(dots(), 1);
	switchPresenter.clear();
	switchModel.trackViews = {{"B0", 0, 0, true, true}};
	switchPresenter.showRuntime(switchModel);
	// A run draws the middle arc of a double switch and no node dot.
	QCOMPARE(PresenterAccess::allArcs(switchPresenter).size(), qsizetype(1));
	QCOMPARE(PresenterAccess::allArcs(switchPresenter)[0]->arc, &track.member[1]);
	QCOMPARE(dots(), 0);
	switchPresenter.clear();
}

// With the station B lower down the line runs diagonally. A platform lies along it on its upper side, while its counter
// stays level above it and its passengers share its length on its long axis.
void TestRuntimeCanvas::platformLiesAlongDiagonalTrack() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	FakeGeometry* const source = f.source;
	source->passengers = true;
	source->station(1).Y = 5.0;
	source->track(0).member[0].endNode.stationName = "B";
	source->track(0).member[0].endNode.stationPlatformId = "P2";
	presenter.showRuntime(f.model);
	// The platforms and their passengers show in the near look, zoomed in.
	PresenterAccess::setStationNearLook(presenter, true);
	zoomToFigures(f, 24.0);
	const QLineF lastArc = drawnArc(presenter, source->track(0).member[1]);
	const QLineF unit = lastArc.unitVector();
	const QPointF direction(unit.dx(), unit.dy());
	const qreal size = presenter.station_node_size * presenter.presentationScale();
	PlatformItem* const middlePlatform = PresenterAccess::allPlatforms(presenter).value(0);
	PlatformItem* const endPlatform = PresenterAccess::allPlatforms(presenter).value(1);
	// A platform lies along its diagonal track, on the upper side.
	QCOMPARE_GT(direction.y(), 0.1);
	if (middlePlatform == nullptr || endPlatform == nullptr)
		QFAIL("the run draws no two platforms");
	QVERIFY(platformAlong(*middlePlatform, lastArc.p1(), direction, size));
	QVERIFY(platformAlong(*endPlatform, lastArc.p2(), direction, size));

	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.platforms = {platformWith("B", "P1", 40, Ids{"p1", "p2", "p3"}), platformWith("B", "P2", 30, Ids{"q1", "q2"})};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	const qreal scale = presenter.presentationScale();
	bool upright = middlePlatform && endPlatform && middlePlatform->passengerIcons.size() == 2
		&& endPlatform->passengerIcons.size() == 3;
	for (const PlatformItem* platform : {middlePlatform, endPlatform}) {
		if (!upright)
			break;
		// The count is level and hangs from the top centre of the bar.
		const QRectF bar = platform->mapToScene(platform->rect()).boundingRect();
		upright = platform->textIcon->rotation() == 0 && near(platform->textIcon->pos().x(), bar.center().x())
			&& near(platform->textIcon->pos().y(), bar.top());
		for (int i = 0; i < platform->passengerIcons.size(); ++i)
			upright = upright && platform->passengerIcons[i]->rotation() == 0 && iconAt(*platform, i, scale);
	}
	QVERIFY2(upright, "the count and the passenger figures of a turned platform stay level, the figures on its long axis");
	presenter.clear();
}

// Without the geometry of its stations a track line is drawn one track separation higher for each level.
void TestRuntimeCanvas::levelWithoutStationGeometryIsDrawnHigher() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	FakeGeometry* const source = f.source;
	// The station B lies lower down, and the middle of the line has a second platform of it, in a run with passengers.
	source->passengers = true;
	source->station(1).Y = 5.0;
	source->track(0).member[0].endNode.stationName = "B";
	source->track(0).member[0].endNode.stationPlatformId = "P2";
	BlockSet& track = source->track(0);
	track.hasGraphLayout = true;
	track.graphID = 1;
	track.region = 1; // no station is in this region
	presenter.showRuntime(f.model);
	bool above = PresenterAccess::allArcs(presenter).size() == 2;
	for (const TrackLineItem* arc : PresenterAccess::allArcs(presenter))
		above = above && near(arc->line().y1(), -presenter.track_separation) && near(arc->line().y2(), -presenter.track_separation);
	QVERIFY2(above, "a track line on level 1 without station geometry is drawn above level 0");
	presenter.clear();
}

// With the preview of the scene a run puts the pictures of the stations on a higher schematic level where the preview
// put them.
void TestRuntimeCanvas::runPutsPicturesWherePreviewDoes() {
	SceneModel levels;
	levels.tracks = {{"low"}, {"high"}};
	levels.nodes = {{"low.a", "low", 0.0, 0.0}, {"low.b", "low", 10.0, 0.0}, {"high.a", "high", 0.0, 0.0},
		{"high.b", "high", 10.0, 0.0}};
	levels.arcs = {{"low.arc", "low", "low.a", "low.b", 0.0, 0.0, 12.0},
		{"high.arc", "high", "high.a", "high.b", 0.0, 0.0, 12.0}};
	levels.trackViews = {{"low", 0, 0}, {"high", 2, 0}};
	levels.stationViews = {{"A", 1.0, 0.0, {{0, 0.0}}, {}}, {"Koge", 1.0, 0.1, {{0, 10.0}}, {}}};
	for (const auto& stationData : {
			 std::pair<const char*, const char*>{"A", "high.a"}, std::pair<const char*, const char*>{"Koge", "high.b"}}) {
		SceneStation station;
		station.id = station.name = stationData.first;
		station.platforms.push_back({std::string(stationData.first) + ".platform", {stationData.second}});
		levels.stations.push_back(std::move(station));
	}
	QGraphicsScene levelScene;
	NetworkPresenter levelPresenter(&levelScene, nullptr);
	auto geometry = std::make_unique<FakeGeometry>();
	geometry->station(1).stationName = "Koge";
	levelPresenter.setGeometrySource(std::move(geometry));
	// The bottom centre of the picture of each station, by name.
	const auto pictureAnchors = [&levelPresenter]() {
		QMap<QString, QPointF> anchors;
		for (StationOverlayItem* overlay : levelPresenter.stationOverlays())
			if (const QGraphicsPixmapItem* picture = PresenterAccess::stationPictures(levelPresenter).value(overlay, nullptr))
				anchors.insert(overlay->stationName(),
					picture->mapToScene(QPointF(levelPresenter.station_size / 2.0, levelPresenter.station_size)));
		return anchors;
	};
	levelPresenter.showPreview(levels);
	const QMap<QString, QPointF> preview = pictureAnchors();
	levelPresenter.clear();
	levelPresenter.showRuntime(levels);
	const QMap<QString, QPointF> run = pictureAnchors();
	bool same = preview.size() == 2 && run.size() == 2;
	for (auto anchor = preview.cbegin(); anchor != preview.cend(); ++anchor)
		same = same && run.contains(anchor.key()) && QLineF(run.value(anchor.key()), anchor.value()).length() < 1e-6;
	QVERIFY2(same, "a run with the preview puts the station pictures of a higher schematic level where the preview put them");
}

// A run on the tracks T and U of a crossover, whose stations A, M and B bend at M, with a train over the end of the
// connection on U. U is one level above T. The connection, the two arcs of U and two corners of the body of the train lie
// where the layout rules put them, worked out here, the body has a shape, and drawing leaves the source as it was.
void TestRuntimeCanvas::drawsRunAlongBendOfStations() {
	RunFixture f;
	NetworkPresenter& presenter = f.presenter;
	FakeGeometry* const source = f.source;
	source->makeCrossover();
	source->addCrossoverConnection();
	source->station(1).Y = 1.0;
	source->addStation("M", 5.0, 2.0);
	const std::vector<double> before = canvasFields(*source);
	presenter.showRuntime(f.model);
	GuiSimulationSnapshot snapshot;
	snapshot.timestep = 10;
	snapshot.trains = {trainAt(6.05)};
	presenter.apply(snapshot, NetworkPresenter::Playback::Live);
	// The run draws the arcs of both tracks and the train.
	QCOMPARE(PresenterAccess::allArcs(presenter).size(), qsizetype(4));
	QCOMPARE(presenter.runTrains().size(), qsizetype(1));
	QVERIFY2(canvasFields(*source) == before, "drawing a run leaves the canvas fields of its source as they were");

	const auto unit = [](const QPointF& vector) { return vector / std::hypot(vector.x(), vector.y()); };
	// The bisector at corner of the angle that turns clockwise on the screen from the direction towards from to the
	// direction towards to. That angle is below half a turn at every corner here, so the bisector is the sum of the two
	// directions.
	const auto bisector = [&unit](const QPointF& from, const QPointF& corner, const QPointF& to) {
		return unit(unit(from - corner) + unit(to - corner));
	};
	const double separation = presenter.track_separation;
	// The stations stand at their X and Y in metres. In a region of three stations the first two shift the levels along
	// the bisector at the middle one, and the last takes the shift of the one before it.
	const QPointF a(0.0, 0.0);
	const QPointF m(5000.0, 2000.0);
	const QPointF b(10000.0, 1000.0);
	const QPointF shift = bisector(a, m, b);
	// The point at xKm on the track of this level: on the line between the shifted stations on both sides of it.
	const auto onLevel = [&](double xKm, int level) {
		const QPointF offset = shift * (level * separation);
		if (xKm < 5.0)
			return a + offset + (m - a) * (xKm / 5.0);
		return m + offset + (b - m) * ((xKm - 5.0) / 5.0);
	};

	// The connection runs from T at 4 km to U at 6 km.
	const ConnectionItem* drawnConnection = nullptr;
	for (QGraphicsItem* item : f.scene.items())
		if (auto* candidate = qgraphicsitem_cast<ConnectionItem*>(item))
			drawnConnection = candidate;
	QVERIFY(drawnConnection);
	const QPointF connectionStart = onLevel(4.0, 0);
	const QPointF connectionEnd = onLevel(6.0, 1);
	QVERIFY2(samePoint(drawnConnection->line().p1(), connectionStart), "the connection starts on T at 4 km");
	QVERIFY2(samePoint(drawnConnection->line().p2(), connectionEnd), "the connection ends on U at 6 km");
	// The arcs of U run from 0 to 5 km and from 5 to 10 km.
	const QLineF firstArc = drawnArc(presenter, source->track(1).member[0]);
	const QLineF secondArc = drawnArc(presenter, source->track(1).member[1]);
	QVERIFY2(samePoint(firstArc.p1(), onLevel(0.0, 1)) && samePoint(firstArc.p2(), onLevel(5.0, 1)),
		"the first arc of U runs one level up from A to M");
	QVERIFY2(samePoint(secondArc.p1(), onLevel(5.0, 1)) && samePoint(secondArc.p2(), onLevel(10.0, 1)),
		"the second arc of U runs one level up from M to B");

	// The body runs along one side from the head on U at 6.05 km over the end of the connection to the tail inside the
	// connection, and back along the other side.
	const TrainBodyItem* body = presenter.runTrains()[0]->trainPolygonItemList->at(0);
	const QPolygonF corners = body->mapToScene(body->polygon());
	QVERIFY2(!corners.isEmpty(), "the train has a body");
	QCOMPARE(corners.size(), qsizetype(6));
	// At the head the body lies 0.1 track separation to the side of the track, against the normal along which the
	// signals of B stand: the direction from M to B turned a quarter counterclockwise on the screen.
	const QPointF towardsB = unit(b - m);
	const QPointF signalNormal(towardsB.y(), -towardsB.x());
	QVERIFY2(samePoint(corners[0], onLevel(6.05, 1) - signalNormal * (0.10 * separation)),
		"the head of the body lies beside U against the signal normal of B");
	// At the end of the connection the body turns with the track: its corner on the outside of the bend, its mitre, lies
	// on the bisector of the angle there between the connection and U, 0.1 track separation from both.
	const QPointF connectionEndShift = bisector(connectionStart, connectionEnd, onLevel(10.0, 1));
	const qreal halfAngleSine = QLineF(unit(connectionStart - connectionEnd), unit(onLevel(10.0, 1) - connectionEnd)).length() / 2.0;
	QVERIFY2(samePoint(corners[1], connectionEnd - connectionEndShift * (0.10 * separation / halfAngleSine)),
		"the body turns at the end of the connection with a mitre on the bisector there");
	presenter.clear();
}

// A second showRuntime() without clear() lays the run out as one call does: the station names of the second call stand
// where one call puts them, and a train has the same body.
void TestRuntimeCanvas::showingRunAgainLaysItOutAnew() {
	RunFixture once;
	once.presenter.showRuntime(once.model);
	RunFixture twice;
	twice.presenter.showRuntime(twice.model);
	twice.presenter.showRuntime(twice.model);
	const QList<QGraphicsItem*>& onceLabels = PresenterAccess::stationLabels(once.presenter);
	const QList<QGraphicsItem*>& twiceLabels = PresenterAccess::stationLabels(twice.presenter);
	QCOMPARE(onceLabels.size(), qsizetype(2));
	// The second call adds its own labels after those of the first.
	QCOMPARE(twiceLabels.size(), qsizetype(4));
	for (qsizetype label = 0; label < onceLabels.size(); ++label)
		QCOMPARE(twiceLabels[label + 2]->pos(), onceLabels[label]->pos());
	QPolygonF onceBody;
	QPolygonF twiceBody;
	once.presenter.getTrainPolygon(&onceBody, 0, trainAt(7.5));
	twice.presenter.getTrainPolygon(&twiceBody, 0, trainAt(7.5));
	QVERIFY(!onceBody.isEmpty());
	QVERIFY2(twiceBody == onceBody, "a train has the body of one call after a second showRuntime()");
	once.presenter.clear();
	twice.presenter.clear();
}

// The stretch of a scope dialog and the blocks of a blocking time window, on the run of Paimpol: the mark lies over the
// courses of their sections on the track preview, which hold the lines that the run draws for each section, with the
// sections under the pointer as its emphasis. No id with a course removes it, and so does clearing the run. The view keeps
// its place and zoom, the follow camera its train, and a modal dialog still lets the view paint the mark.
void TestRuntimeCanvas::marksSectionsOfRun() {
	const SceneModel model = loadScene(QFINDTESTDATA("../Scenes/Paimpol").toStdString()).scene;
	auto run = std::make_unique<SimulationRun>();
	QVERIFY2(!hasErrors(buildInfrastructureAndSignallingFromScene(*run, model)), "Paimpol builds its infrastructure");
	QVERIFY2(!run->infra.routes.empty(), "Paimpol builds its routes");
	QGraphicsScene scene;
	NetworkView view;
	view.setScene(&scene);
	view.resize(800, 600);
	view.show();
	QVERIFY(QTest::qWaitForWindowExposed(&view));
	NetworkPresenter presenter(&scene, &view);
	presenter.setGeometrySource(std::make_unique<RunGeometry>(*run));
	// As the window does: the preview of the case, then the run on it.
	presenter.showPreview(model);
	presenter.clear();
	presenter.showRuntime(model);
	view.fitToBounds(scene.itemsBoundingRect());
	view.zoomBy(3.0);
	FollowCamera camera(&view);
	const auto& tracks = PresenterAccess::tracksBySectionId(presenter);
	QVERIFY(!tracks.empty());
	camera.follow(tracks.begin()->second.front()->sceneBoundingRect().center(), true);
	const QTransform transform = view.transform();
	const QRectF sceneRect = view.sceneRect();
	const QPointF centre = view.mapToScene(view.viewport()->rect().center());
	const bool following = camera.hasTarget();
	const bool cameraRunning = camera.running();
	QSignalSpy viewMoves(&view, &NetworkView::viewportChanged);

	// The blocks of the longest route, as a scope dialog sends them, and the courses that they have on the preview.
	const auto longest = std::max_element(run->infra.routes.begin(), run->infra.routes.end(), [](const Route& a, const Route& b) {
		return a.sequence_of_block_sections.size() < b.sequence_of_block_sections.size();
	});
	QStringList stretch;
	for (const Section& section : longest->sequence_of_block_sections)
		stretch << QString::fromStdString(section.ID);
	const SceneSectionInventory inventory = buildSceneSectionInventory(model);
	const auto coursesOf = [&presenter, &inventory](const QStringList& ids) {
		std::vector<std::string> references;
		for (const QString& id : ids)
			references.push_back(id.toStdString());
		QList<QPolygonF> courses;
		for (const QPolygonF& course : previewSectionCourses(presenter.trackPreview(), inventory, references))
			if (!course.isEmpty())
				courses.append(course);
		return courses;
	};
	presenter.markRunSections(stretch, {});
	const NetworkMarkItem* mark = presenter.runSectionMark();
	if (mark == nullptr)
		QFAIL("the stretch of a route has a mark");
	QCOMPARE(mark->scene(), &scene);
	QCOMPARE(mark->stretches(), coursesOf(stretch));
	QVERIFY(mark->emphasis().isEmpty());
	QCOMPARE(mark->viewScale(), std::abs(view.transform().m11()));
	// The course of each section holds the lines that the run draws for that section.
	const qreal tolerance = 1e-6 * std::max(scene.itemsBoundingRect().width(), scene.itemsBoundingRect().height());
	int drawnSections = 0;
	for (const QString& id : stretch) {
		const auto drawn = tracks.find(id.toStdString());
		if (drawn == tracks.end())
			continue;
		const QList<QPolygonF> course = coursesOf({id});
		QCOMPARE(course.size(), qsizetype(1));
		for (const TrackLineItem* item : drawn->second)
			for (const QPointF& end : {item->mapToScene(item->line().p1()), item->mapToScene(item->line().p2())})
				QVERIFY2(distanceToPolyline(end, course.first()) <= tolerance,
					qPrintable(QString("a line of %1 lies on its course").arg(id)));
		++drawnSections;
	}
	QCOMPARE_GT(drawnSections, 5);

	// An entry under the pointer adds its blocks as the emphasis, and leaving it takes them away.
	const QStringList entry = stretch.mid(2, 3);
	presenter.markRunSections(stretch, entry);
	QCOMPARE(presenter.runSectionMark(), mark);
	QCOMPARE(mark->stretches(), coursesOf(stretch));
	QCOMPARE(mark->emphasis(), coursesOf(entry));
	QVERIFY(!mark->emphasis().isEmpty());
	presenter.markRunSections(stretch, {});
	QVERIFY(mark->emphasis().isEmpty());
	// A block under the pointer alone is its emphasis.
	presenter.markRunSections({}, {stretch.first()});
	QVERIFY(mark->stretches().isEmpty());
	QCOMPARE(mark->emphasis(), coursesOf({stretch.first()}));
	// Nothing, or ids without a course, remove the mark.
	presenter.markRunSections({}, {});
	QVERIFY(presenter.runSectionMark() == nullptr);
	presenter.markRunSections({QStringLiteral("@no-such-block@")}, {});
	QVERIFY(presenter.runSectionMark() == nullptr);
	for (const QGraphicsItem* item : scene.items())
		QVERIFY(item->type() != NetworkMarkItem::Type);

	// A modal dialog runs an event loop of its own, in which the view paints the mark.
	PaintCounter paints;
	view.viewport()->installEventFilter(&paints);
	QDialog dialog;
	dialog.setModal(true);
	int paintsWhileOpen = 0;
	QTimer::singleShot(0, &dialog, [&]() {
		paints.count = 0;
		presenter.markRunSections(stretch, entry);
		QTimer::singleShot(300, &dialog, [&]() {
			paintsWhileOpen = paints.count;
			dialog.reject();
		});
	});
	dialog.exec();
	view.viewport()->removeEventFilter(&paints);
	QCOMPARE_GT(paintsWhileOpen, 0);
	QVERIFY(presenter.runSectionMark() != nullptr);

	// The view and the follow camera are as they were.
	QCOMPARE(view.transform(), transform);
	QCOMPARE(view.sceneRect(), sceneRect);
	QCOMPARE(view.mapToScene(view.viewport()->rect().center()), centre);
	QCOMPARE(viewMoves.count(), 0);
	QCOMPARE(camera.hasTarget(), following);
	QCOMPARE(camera.running(), cameraRunning);

	// Clearing the run removes the mark, and without a run nothing is marked.
	presenter.clear();
	QVERIFY(presenter.runSectionMark() == nullptr);
	presenter.markRunSections(stretch, entry);
	QVERIFY(presenter.runSectionMark() == nullptr);
	QVERIFY(scene.items().isEmpty());
}

void TestRuntimeCanvas::drawsTrackClosureOverlaysAndExports() {
	SceneModel model = loadScene(QFINDTESTDATA("../Scenes/Paimpol").toStdString()).scene;
	model.baseTime = "08:00:00";
	auto run = std::make_unique<SimulationRun>();
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(*run, model)));
	QVERIFY(!run->infra.routes.empty());
	const std::vector<std::string> closedSections = {
		run->infra.routes.front().sequence_of_block_sections[1].ID,
		run->infra.routes.front().sequence_of_block_sections[2].ID,
	};

	QGraphicsScene scene;
	NetworkView view;
	view.setScene(&scene);
	view.resize(800, 600);
	NetworkPresenter presenter(&scene, &view);
	struct OverlayHost final : NetworkPresenter::FrameHost {
		int overlayChanges = 0;
		bool isTrainOverlayPromoted(int) const override { return false; }
		void trainWillUpdate(int) override {}
		bool trainPlaced(int, const QPointF&) override { return false; }
		void trainMoved(int, const QPointF&) override {}
		void trainHidden(int) override {}
		bool trainAdded(int, bool) override { return false; }
		void signalsApplied() override {}
		void trainsApplied(bool, bool) override {}
		void legendChanged() override { ++overlayChanges; }
	} host;
	presenter.setFrameHost(&host);
	presenter.setGeometrySource(std::make_unique<RunGeometry>(*run));
	presenter.showPreview(model);
	presenter.clear();
	presenter.showRuntime(model);
	view.fitToBounds(scene.itemsBoundingRect());

	// Format helper produces "Closed 09:00 to 11:30" for base 08:00:00 and [3600, 12600].
	QCOMPARE(NetworkPresenter::formatTrackClosurePeriod("08:00:00", 3600.0, 12600.0),
		QStringLiteral("Closed 09:00 to 11:30"));

	// Before the closure period: no overlay.
	GuiSimulationSnapshot before;
	before.timestep = 3599;
	presenter.apply(before, NetworkPresenter::Playback::Live);
	QVERIFY(!presenter.hasTrackOverlays());
	QCOMPARE(host.overlayChanges, 0);

	// During the closure period: hatched band + midpoint barrier marker with tooltip.
	GuiSimulationSnapshot during;
	during.timestep = 3600;
	during.trackClosures.push_back({"maint-1", 3600.0, 12600.0, closedSections});
	presenter.apply(during, NetworkPresenter::Playback::Live);
	QVERIFY(presenter.hasTrackOverlays());
	QCOMPARE(host.overlayChanges, 1);
	QCOMPARE(presenter.trackOverlays(TrackOverlayStyle::TrackClosure).size(), qsizetype(1));
	QCOMPARE(presenter.trackOverlayMarkers(TrackOverlayStyle::TrackClosure).size(), qsizetype(1));
	const TrackOverlayItem* band = presenter.trackOverlays(TrackOverlayStyle::TrackClosure).front();
	const TrackOverlayMarkerItem* marker = presenter.trackOverlayMarkers(TrackOverlayStyle::TrackClosure).front();
	QVERIFY(band->toolTip().contains("maint-1"));
	QVERIFY(band->toolTip().contains("Closed 09:00 to 11:30"));
	QCOMPARE(marker->toolTip(), band->toolTip());

	// Exported PNG and SVG include the closure overlay (primary amber alpha-blended onto the canvas).
	const QImage png = renderNetworkImage(scene, presenter.previewFit().bounds, QSize(800, 600));
	QVERIFY(!png.isNull());
	const QColor amber = trackOverlayVisual(TrackOverlayStyle::TrackClosure).primary;
	bool sawAmber = false;
	for (int y = 0; y < png.height() && !sawAmber; ++y) {
		for (int x = 0; x < png.width() && !sawAmber; ++x) {
			const QColor px = png.pixelColor(x, y);
			if (px.red() > 200 && px.green() >= 100 && px.green() <= 170 && px.blue() < 60)
				sawAmber = true;
		}
	}
	QVERIFY2(sawAmber, "exported PNG contains the track closure overlay colour");
	const auto svg = renderNetworkSvg(scene, presenter.previewFit().bounds, QSize(800, 600), QStringLiteral("Closure"));
	QVERIFY(svg.has_value() && svg->find(amber.name().toStdString()) != std::string::npos);

	// After the closure period: runtime overlay disappears, and per-style queries report none.
	GuiSimulationSnapshot after;
	after.timestep = 12601;
	presenter.apply(after, NetworkPresenter::Playback::Live);
	QVERIFY(presenter.trackOverlays(TrackOverlayStyle::TrackClosure).isEmpty());
	QVERIFY(presenter.trackOverlayMarkers(TrackOverlayStyle::TrackClosure).isEmpty());
	QVERIFY(!presenter.hasTrackOverlay(TrackOverlayStyle::TrackClosure));
	QVERIFY(!presenter.hasTrackOverlays());
	// drawSectionOverlay() and clearTrackOverlays(style) manage overlays per style.
	QVERIFY(presenter.drawSectionOverlay(closedSections, TrackOverlayStyle::TrackClosure, QStringLiteral("Closed")) != nullptr);
	QVERIFY(presenter.hasTrackOverlay(TrackOverlayStyle::TrackClosure));
	QCOMPARE(presenter.trackOverlays(TrackOverlayStyle::TrackClosure).size(), qsizetype(1));
	presenter.clearTrackOverlays(TrackOverlayStyle::TrackClosure);
	QVERIFY(!presenter.hasTrackOverlay(TrackOverlayStyle::TrackClosure));
	QVERIFY(!presenter.hasTrackOverlays());
	presenter.clear();
}

void TestRuntimeCanvas::selectedClosurePreviewDoesNotLeakIntoRunOrReplay() {
	SceneModel model = loadScene(QFINDTESTDATA("../Scenes/Paimpol").toStdString()).scene;
	model.baseTime = "08:00:00";
	auto run = std::make_unique<SimulationRun>();
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(*run, model)));
	QVERIFY(!run->infra.routes.empty());
	const std::vector<std::string> closedSections = {
		run->infra.routes.front().sequence_of_block_sections[1].ID,
		run->infra.routes.front().sequence_of_block_sections[2].ID,
	};
	SceneIncident selectedClosure;
	selectedClosure.id = "maint-1";
	selectedClosure.type = IncidentType::TrackClosure;
	selectedClosure.sections = closedSections;
	selectedClosure.startSeconds = 400.0;
	selectedClosure.endSeconds = 1000.0;
	selectedClosure.hasEndSeconds = true;

	QGraphicsScene scene;
	NetworkView view;
	view.setScene(&scene);
	view.resize(800, 600);
	NetworkPresenter presenter(&scene, &view);
	presenter.setGeometrySource(std::make_unique<RunGeometry>(*run));

	// On the track preview before a run, selecting the closure shows the preview overlay.
	presenter.showPreview(model);
	presenter.setSelectedClosureOverlay(model, &selectedClosure);
	QVERIFY(presenter.selectedClosureOverlay() != nullptr);
	QVERIFY(presenter.selectedClosureMarker() != nullptr);
	QVERIFY(presenter.hasTrackOverlays());

	// The preview draws the set the run closes: a closed block takes the switch section over it along.
	const SceneSectionInventory inventory = buildSceneSectionInventory(model);
	const auto switchSection = std::find_if(inventory.sections.begin(), inventory.sections.end(),
		[](const SceneSectionDescriptor& section) { return section.connectionDerived; });
	QVERIFY(switchSection != inventory.sections.end());
	SceneIncident blockClosure = selectedClosure;
	blockClosure.sections = {switchSection->firstBlockId};
	presenter.setSelectedClosureOverlay(model, &blockClosure);
	QVERIFY(presenter.selectedClosureOverlay() != nullptr);
	const std::vector<std::string> closedByRun = resolveClosedTrackSections(model, inventory, blockClosure).sectionIds;
	QVERIFY(std::find(closedByRun.begin(), closedByRun.end(), switchSection->id) != closedByRun.end());
	QCOMPARE(presenter.selectedClosureOverlay()->toolTip(),
		NetworkPresenter::formatTrackClosureToolTip(blockClosure.id, closedByRun, sceneSectionLabels(inventory),
			model.baseTime, blockClosure.startSeconds, blockClosure.endSeconds));
	QVERIFY(presenter.selectedClosureOverlay()->toolTip().contains(
		QString::fromStdString(sceneSectionLabels(inventory).label(switchSection->id))));
	presenter.setSelectedClosureOverlay(model, &selectedClosure);

	// During a run and when scrubbing replay outside the closure period (t=200),
	// a selected closure in the editor draws nothing and the map key omits "Closed track".
	presenter.clear();
	presenter.showRuntime(model);
	GuiSimulationSnapshot during;
	during.timestep = 500;
	during.trackClosures.push_back({"maint-1", 400.0, 1000.0, closedSections});
	presenter.apply(during, NetworkPresenter::Playback::Live);
	QVERIFY(presenter.hasTrackOverlays());

	GuiSimulationSnapshot replayOutside;
	replayOutside.timestep = 200;
	presenter.apply(replayOutside, NetworkPresenter::Playback::Replay);
	presenter.setSelectedClosureOverlay(model, &selectedClosure);
	QVERIFY(presenter.selectedClosureOverlay() == nullptr);
	QVERIFY(presenter.selectedClosureMarker() == nullptr);
	QVERIFY(presenter.trackOverlays(TrackOverlayStyle::TrackClosure).isEmpty());
	QVERIFY(presenter.trackOverlayMarkers(TrackOverlayStyle::TrackClosure).isEmpty());
	QVERIFY(!presenter.hasTrackOverlays());

	NetworkLegendWidget legend;
	NetworkLegendContent content;
	content.hasTracks = true;
	content.hasClosedTrack = presenter.hasTrackOverlay(TrackOverlayStyle::TrackClosure);
	legend.setCaseContent(content);
	QVERIFY(!legend.entryLabels().contains(QStringLiteral("Closed track")));
	presenter.clear();
}

// An active speed restriction is drawn in its own style with the limit as the label, in the run, in the image export and on the
// preview when the editor selects it, and the map key has a row for it.
void TestRuntimeCanvas::drawsSpeedRestrictionWithItsLimit() {
	SceneModel model = loadScene(QFINDTESTDATA("../Scenes/Paimpol").toStdString()).scene;
	model.baseTime = "08:00:00";
	auto run = std::make_unique<SimulationRun>();
	QVERIFY(!hasErrors(buildInfrastructureAndSignallingFromScene(*run, model)));
	QVERIFY(!run->infra.routes.empty());
	const std::vector<std::string> sections = {run->infra.routes.front().sequence_of_block_sections[1].ID};
	QGraphicsScene scene;
	NetworkView view;
	view.setScene(&scene);
	view.resize(800, 600);
	NetworkPresenter presenter(&scene, &view);
	presenter.setGeometrySource(std::make_unique<RunGeometry>(*run));
	presenter.showPreview(model);
	presenter.clear();
	presenter.showRuntime(model);
	view.fitToBounds(scene.itemsBoundingRect());

	QCOMPARE(NetworkPresenter::formatSpeedRestrictionLabel(40.0), QStringLiteral("40 km/h"));
	QCOMPARE(NetworkPresenter::formatSpeedRestrictionLabel(42.5), QStringLiteral("42.5 km/h"));
	GuiSimulationSnapshot during;
	during.timestep = 3600;
	during.trackClosures.push_back({"slow-1", 3600.0, 12600.0, sections, 40.0});
	presenter.apply(during, NetworkPresenter::Playback::Live);
	QVERIFY(presenter.trackOverlays(TrackOverlayStyle::TrackClosure).isEmpty());
	QCOMPARE(presenter.trackOverlays(TrackOverlayStyle::SpeedRestriction).size(), qsizetype(1));
	QCOMPARE(presenter.trackOverlayMarkers(TrackOverlayStyle::SpeedRestriction).size(), qsizetype(1));
	const TrackOverlayMarkerItem* marker = presenter.trackOverlayMarkers(TrackOverlayStyle::SpeedRestriction).front();
	QCOMPARE(marker->label(), QStringLiteral("40 km/h"));
	QVERIFY(marker->toolTip().contains(QStringLiteral("Speed restriction slow-1")));
	QVERIFY(marker->toolTip().contains(QStringLiteral("40 km/h from 09:00 to 11:30")));
	const QColor magenta = trackOverlayVisual(TrackOverlayStyle::SpeedRestriction).primary;
	const auto svg = renderNetworkSvg(scene, presenter.previewFit().bounds, QSize(800, 600), QStringLiteral("Restriction"));
	QVERIFY(svg.has_value() && svg->find(magenta.name().toStdString()) != std::string::npos);

	NetworkLegendWidget legend;
	NetworkLegendContent content;
	content.hasTracks = true;
	content.hasSpeedRestriction = presenter.hasTrackOverlay(TrackOverlayStyle::SpeedRestriction);
	legend.setCaseContent(content);
	QVERIFY(legend.entryLabels().contains(QStringLiteral("Speed restriction")));

	GuiSimulationSnapshot after;
	after.timestep = 12600;
	presenter.apply(after, NetworkPresenter::Playback::Live);
	QVERIFY(!presenter.hasTrackOverlays());

	SceneIncident selected;
	selected.id = "slow-1";
	selected.type = IncidentType::SpeedRestriction;
	selected.sections = sections;
	selected.startSeconds = 400.0;
	selected.endSeconds = 1000.0;
	selected.hasEndSeconds = true;
	selected.maxSpeedKmh = 60.0;
	presenter.clear();
	presenter.showPreview(model);
	presenter.setSelectedClosureOverlay(model, &selected);
	QVERIFY(presenter.selectedClosureOverlay() != nullptr);
	QCOMPARE(presenter.selectedClosureOverlay()->overlayStyle(), TrackOverlayStyle::SpeedRestriction);
	QCOMPARE(presenter.selectedClosureMarker()->label(), QStringLiteral("60 km/h"));
	QVERIFY(presenter.hasTrackOverlay(TrackOverlayStyle::SpeedRestriction));
	// A restriction without a valid maximum speed is still named as one.
	selected.maxSpeedKmh.reset();
	presenter.setSelectedClosureOverlay(model, &selected);
	QVERIFY(presenter.selectedClosureOverlay() != nullptr);
	QVERIFY(presenter.selectedClosureOverlay()->toolTip().startsWith(QStringLiteral("Speed restriction slow-1\n")));
	presenter.clear();
}

void TestRuntimeCanvas::bordersFollowTheLevelOfTheSectionAhead_data() {
	QTest::addColumn<bool>("run");
	QTest::newRow("track preview") << false;
	QTest::newRow("run") << true;
}

// Each signal follows the level of the section that it protects in its direction, so at a border where the level changes
// the two directions differ: a head at level 0, a marker board at ETCS Level 2 and nothing with moving block. The strokes
// across the track mark the border at every level.
void TestRuntimeCanvas::bordersFollowTheLevelOfTheSectionAhead() {
	QFETCH(bool, run);
	LevelsFixture f;
	if (run)
		QVERIFY(f.showRun());
	QCOMPARE(PresenterAccess::borderMarks(f.presenter), LevelsFixture::marks());
	QCOMPARE(PresenterAccess::shownTicks(f.presenter), 14);
	NetworkPresenter::SignalMarks marks = f.presenter.signalMarks();
	QVERIFY(marks.heads);
	QVERIFY(marks.markerBoards);
	QVERIFY(!marks.failures);

	// Another level of an area changes the borders that protect its sections.
	f.model.signallingAreas = {{"level3", 0.0, 16.0, 3, ""}};
	f.presenter.clear();
	f.presenter.showPreview(f.model);
	if (run)
		QVERIFY(f.showRun());
	QCOMPARE(PresenterAccess::borderMarks(f.presenter).size(), qsizetype(7));
	for (const QString& border : PresenterAccess::borderMarks(f.presenter))
		QVERIFY2(border.endsWith("km: none, none"), qPrintable(border));
	QCOMPARE(PresenterAccess::shownTicks(f.presenter), 14);
	marks = f.presenter.signalMarks();
	QVERIFY(!marks.heads);
	QVERIFY(!marks.markerBoards);
}

void TestRuntimeCanvas::markerBoardsPointAtTheirTrack_data() {
	bordersFollowTheLevelOfTheSectionAhead_data();
}

// The triangle of a marker board points at the track from both its sides: away from the track the board is yellow, and
// towards it blue beside the apex.
void TestRuntimeCanvas::markerBoardsPointAtTheirTrack() {
	QFETCH(bool, run);
	LevelsFixture f;
	const TrackPreviewLine* line = f.presenter.trackLine("B0");
	QVERIFY(line);
	const QPointF border = linePointAt(*line, 6.0);
	if (run)
		QVERIFY(f.showRun());
	for (const bool reversed : {false, true}) {
		const SignalItem* board = f.signalAt(6.0, reversed);
		if (board == nullptr)
			QFAIL("the border has no signal in this direction");
		QCOMPARE(board->shownMark(), SignalMark::MarkerBoard);
		const QRectF square = board->sceneTransform().mapRect(board->rect());
		// The track runs level, so it lies straight above or below the board.
		const qreal towards = border.y() > square.center().y() ? 1.0 : -1.0;
		const QImage image = renderNetworkImage(f.scene, square, QSize(400, 400));
		const qreal across = image.width();
		// The pixel at `along` halves of the board towards the track and `beside` halves beside its middle.
		const auto at = [&](qreal beside, qreal along) {
			return image.pixelColor(static_cast<int>(across / 2.0 * (1.0 + beside)), static_cast<int>(across / 2.0 * (1.0 + towards * along)));
		};
		QCOMPARE(image.width(), image.height());
		for (const qreal beside : {-0.5, 0.0, 0.5})
			QCOMPARE(at(beside, -0.8), markerBoardTriangleColor());
		QCOMPARE(at(0.0, 0.5), markerBoardTriangleColor());
		QCOMPARE(at(-0.6, 0.5), markerBoardColor());
		QCOMPARE(at(0.6, 0.5), markerBoardColor());
	}
}

// A signal failure stops trains at every level, so the signal that fails shows the head of a failed signal on its post
// where a marker board or nothing stands, as long as it lasts. The map key is told when its row comes and goes.
void TestRuntimeCanvas::failedSignalShowsAtEveryLevel() {
	LevelsFixture f;
	QVERIFY(f.showRun());
	RecordingHost host;
	f.presenter.setFrameHost(&host);
	f.presenter.apply(LevelsFixture::stepWithFailed({}), NetworkPresenter::Playback::Live);
	QCOMPARE(host.take(), Calls({"signals", "trains"}));
	QCOMPARE(PresenterAccess::borderMarks(f.presenter), LevelsFixture::marks());

	// A failed signal head alone tells the map key nothing new.
	f.presenter.apply(LevelsFixture::stepWithFailed({"@1-B0@"}), NetworkPresenter::Playback::Live);
	QCOMPARE(host.take(), Calls({"signals", "trains"}));
	QCOMPARE(PresenterAccess::borderMarks(f.presenter).front(), "2 km: head, failed");
	QVERIFY(!f.presenter.signalMarks().failures);

	const std::vector<std::string> sections = {"@3-B0@", "@5-B0@", "@6-B0@"};
	const QStringList failed = {"2 km: head, head", "4 km: head, board", "6 km: board, failed", "8 km: board, none",
		"10 km: none, failed", "12 km: none, failed", "14 km: none, none"};
	f.presenter.apply(LevelsFixture::stepWithFailed(sections), NetworkPresenter::Playback::Live);
	QCOMPARE(host.take(), Calls({"legend", "signals", "trains"}));
	QCOMPARE(PresenterAccess::borderMarks(f.presenter), failed);
	QVERIFY(f.presenter.signalMarks().failures);
	const SignalItem* signal = f.signalAt(10.0, false);
	QVERIFY(signal && signal->toolTip().startsWith("Failed, facing right\n"));

	// The next step of the same failure tells nothing new, and a step of a replay without it ends it.
	f.presenter.apply(LevelsFixture::stepWithFailed(sections), NetworkPresenter::Playback::Live);
	QCOMPARE(host.take(), Calls({"signals", "trains"}));
	f.presenter.apply(LevelsFixture::stepWithFailed({}), NetworkPresenter::Playback::Replay);
	QCOMPARE(host.take(), Calls({"legend", "signals", "trains"}));
	QCOMPARE(PresenterAccess::borderMarks(f.presenter), LevelsFixture::marks());

	// A step without signal states has no failed signal either.
	f.presenter.apply(LevelsFixture::stepWithFailed(sections), NetworkPresenter::Playback::Replay);
	QCOMPARE(PresenterAccess::borderMarks(f.presenter), failed);
	GuiSimulationSnapshot empty;
	empty.timestep = 11;
	f.presenter.apply(empty, NetworkPresenter::Playback::Replay);
	QCOMPARE(PresenterAccess::borderMarks(f.presenter), LevelsFixture::marks());
	QVERIFY(!f.presenter.signalMarks().failures);
	f.presenter.setFrameHost(nullptr);

	// A run shows the failures of its steps, not the ones that the scenario plans.
	SceneIncident planned;
	planned.type = IncidentType::SignalFailure;
	planned.target = "5-B0";
	f.presenter.showPlannedSignalFailures(f.model, {planned});
	QCOMPARE(PresenterAccess::borderMarks(f.presenter), LevelsFixture::marks());
}

// The signal layer hides the heads, the marker boards, their posts and the strokes across the track together, also a
// failure that starts while it is hidden.
void TestRuntimeCanvas::signalLayerHidesBoardsAndTicks() {
	LevelsFixture f;
	QVERIFY(f.showRun());
	f.presenter.setSignalLayerVisible(false);
	f.presenter.updateSignalCues();
	const auto allHidden = [&f]() {
		const auto& items = PresenterAccess::signalDecorations(f.presenter);
		return std::none_of(items.cbegin(), items.cend(), [](const QGraphicsItem* item) { return item->isVisible(); });
	};
	QVERIFY(allHidden());
	f.presenter.apply(LevelsFixture::stepWithFailed({"@5-B0@"}), NetworkPresenter::Playback::Live);
	QVERIFY2(allHidden(), "a failure does not show while the layer is hidden");
	// The map key keeps its rows, as it does for the signal heads.
	QVERIFY(f.presenter.signalMarks().markerBoards);
	f.presenter.setSignalLayerVisible(true);
	f.presenter.updateSignalCues();
	QStringList failed = LevelsFixture::marks();
	failed[4] = "10 km: none, failed";
	QCOMPARE(PresenterAccess::borderMarks(f.presenter), failed);
	QCOMPARE(PresenterAccess::shownTicks(f.presenter), 14);
}

void TestRuntimeCanvas::clicksPickWhatStandsAtTheBorder_data() {
	bordersFollowTheLevelOfTheSectionAhead_data();
}

// A click takes a marker board in its corners too, and nothing where no signal stands, except while the signal there has
// failed.
void TestRuntimeCanvas::clicksPickWhatStandsAtTheBorder() {
	QFETCH(bool, run);
	LevelsFixture f;
	if (run)
		QVERIFY(f.showRun());
	QList<QGraphicsItem*> picked;
	QObject::connect(&f.scene, &NetworkScene::MousePressedOnSignal, [&picked](SignalItem* signal) { picked << signal; });
	QObject::connect(&f.scene, &NetworkScene::MousePressedOnPreview, [&picked](QGraphicsItem* item) { picked << item; });
	SignalItem* const board = f.signalAt(6.0, false);
	SignalItem* const none = f.signalAt(10.0, false);
	if (board == nullptr || none == nullptr)
		QFAIL("the borders have no signals to the right");
	// At this zoom a board is 40 pixels wide, far wider than the circle that a click has around the centre of a small one.
	f.view.setTransform(QTransform::fromScale(40.0 / board->rect().width(), 40.0 / board->rect().width()));
	const auto press = [&](const QPointF& scenePos) {
		picked.clear();
		QGraphicsSceneMouseEvent event(QEvent::GraphicsSceneMousePress);
		event.setButton(Qt::LeftButton);
		event.setButtons(Qt::LeftButton);
		event.setScenePos(scenePos);
		event.setWidget(f.view.viewport());
		f.scene.mousePressEvent(&event);
		return picked.value(0);
	};
	const qreal corner = board->rect().width() * 0.47;
	QCOMPARE(press(board->scenePos()), board);
	QCOMPARE(press(board->scenePos() + QPointF(corner, corner)), board);
	QCOMPARE(press(board->scenePos() + QPointF(-corner, corner)), board);
	QVERIFY(press(board->scenePos() + QPointF(1.1, 1.1) * corner) != board);
	QVERIFY2(!press(none->scenePos()), "nothing stands at a border with moving block");
	if (!run)
		return;
	f.presenter.apply(LevelsFixture::stepWithFailed({"@3-B0@", "@5-B0@"}), NetworkPresenter::Playback::Live);
	QCOMPARE(press(none->scenePos()), none);
	QCOMPARE(press(board->scenePos()), board);
	QVERIFY2(press(board->scenePos() + QPointF(corner, corner)) != board, "a failed head is round");
}

// Find names a marker board as one and leaves out a border at which nothing stands, until the signal there fails.
void TestRuntimeCanvas::findListsWhatStandsAtTheBorder() {
	LevelsFixture f;
	QVERIFY(f.showRun());
	const auto signalTargets = [&f]() {
		QStringList labels;
		for (const NetworkPresenter::FindTarget& target : f.presenter.findTargets())
			if (qgraphicsitem_cast<SignalItem*>(target.item))
				labels << target.label;
		labels.sort();
		return labels;
	};
	QStringList expected = {"Marker board: track B0 at 4 km, facing right", "Marker board: track B0 at 6 km, facing left",
		"Marker board: track B0 at 6 km, facing right", "Marker board: track B0 at 8 km, facing left",
		"Signal: track B0 at 2 km, facing left", "Signal: track B0 at 2 km, facing right", "Signal: track B0 at 4 km, facing left"};
	QCOMPARE(signalTargets(), expected);
	f.presenter.apply(LevelsFixture::stepWithFailed({"@3-B0@", "@5-B0@"}), NetworkPresenter::Playback::Live);
	// A failed marker board keeps its name.
	expected.insert(4, "Signal: track B0 at 10 km, facing right");
	QCOMPARE(signalTargets(), expected);
}

QTEST_MAIN(TestRuntimeCanvas)
#include "test_runtimecanvas.moc"
