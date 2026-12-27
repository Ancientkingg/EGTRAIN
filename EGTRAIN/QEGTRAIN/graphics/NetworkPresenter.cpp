#include "graphics/NetworkPresenter.h"

#include "graphics/SignalItemRoles.h"

#ifdef signals
#define EGTRAIN_RESTORE_SIGNALS_KEYWORD
#undef signals
#endif
#include "scene/SceneModel.h"
#include "scene/SectionInventory.h"
#ifdef EGTRAIN_RESTORE_SIGNALS_KEYWORD
#define signals Q_SIGNALS
#undef EGTRAIN_RESTORE_SIGNALS_KEYWORD
#endif

#include "simulation/GuiSimulationSnapshot.h"
#include "graphics/AnnotationPlacement.h"
#include "graphics/NetworkScene.h"
#include "graphics/NetworkView.h"
#include "graphics/RuntimeGeometrySource.h"
#include "graphics/SignalGeometry.h"
#include "graphics/VisualPolish.h"
#include "graphics/items/ConnectionItem.h"
#include "graphics/items/HighlightEffect.h"
#include "graphics/items/NetworkMarkItem.h"
#include "graphics/items/NodeItem.h"
#include "graphics/items/PassengerItem.h"
#include "graphics/items/PlatformItem.h"
#include "graphics/items/SelectionCueItem.h"
#include "graphics/items/StationCalloutItem.h"
#include "graphics/items/SignalItem.h"
#include "graphics/items/StationNodeItem.h"
#include "graphics/items/StationOverlayItem.h"
#include "graphics/items/TrackLineItem.h"
#include "graphics/items/TrackOverlayItem.h"
#include "graphics/items/TrainBadgeItem.h"
#include "graphics/items/TrainBodyItem.h"
#include "graphics/items/TrainItemGroup.h"
#include "graphics/items/VirtualArcItem.h"
#include "scene/SceneReferences.h"
#include "util/PlaybackProfiler.h"
#include "util/SpeedFormat.h"
#include "util/TimeFormat.h"

// The simulation headers still give warnings (#453, #454, #482), so this strict target includes
// Signalling.h with them switched off, as diagrams/SimulationHeaders.h does.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wall"
#pragma clang diagnostic ignored "-Wextra"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wdeprecated-copy"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "simulation/Signalling.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <QCoreApplication>
#include <QEvent>
#include <QFont>
#include <QGraphicsItemGroup>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsPixmapItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsTextItem>
#include <QTextDocument>
#include <QPainterPath>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace {

// The value that the station layout of the runtime canvas has always used for pi.
constexpr double kPi = 3.14159265;

// The height on the screen, in pixels, from which the figures of the passengers on a platform are legible; below it the
// platform shows the count of its passengers.
constexpr qreal kFigureMinPixels = 18.0;

// The diameter of the nodes of a double switch, which keep their item but show no dot. It was once written as a
// cast of 0.1, which truncates to 0.
constexpr int kHiddenNodeSize = 0;

// The number of seconds after its step for which a message of virtual coupling shows at its train.
constexpr int kVirtualCouplingMessageSeconds = 40;

// Two X in kilometres that differ by no more than this are the same place of a track: the ends of a section are kept in
// metres, and the id of a section at a switch gives its connection in whole millimetres.
constexpr double kSamePlaceKm = 1e-6;

// The look of a callout: a line from the origin of its group to a box with a text in it, up to the bottom centre of the
// box, or down to its top centre when the callout hangs (drawCallout()).
struct CalloutLook {
	qreal rise;		  // The length of the line, in track separations.
	int fontDivisor;  // The pixel size of the font is station_size divided by this.
	qreal boxFactor;  // The box is this much wider and taller than the text.
	QColor textColor; // The colour of the text.
	qreal z;		  // The stacking of the callout.
};

// The passengers on board of the selected train.
const CalloutLook kTrainPassengersCallout{1.0, 15, 1.15, Qt::black, 5.0};
// The details of the selected passenger.
const CalloutLook kPassengerCallout{0.75, 15, 1.15, Qt::black, 5.0};
// The message of a virtual coupling, over the trains (z 4) and their speed (z 4.2 and 4.3), and under the station
// names (z 4.5): it shows by itself, and only what a click opens may cover a name.
const CalloutLook kVirtualCouplingCallout{2.0, 6, 1.25, Qt::white, 4.4};

// The orange of the line and the box of a callout.
const QColor kCalloutColor(242, 161, 106);

// A platform id split at its last ".platform.": the station part and the platform part. The import names the platforms
// of a station "Guingamp.platform.2". Any other id, and one with nothing after the separator, is whole in `platform`.
struct PlatformIdParts {
	std::string station;  // What stands before the separator; empty for an id that is not split.
	std::string platform; // What stands after it, or the whole id.
	bool split = false;	  // True when the id holds the separator with something after it.
};

PlatformIdParts splitPlatformId(const std::string& platformId) {
	const std::string separator = ".platform.";
	const std::size_t at = platformId.rfind(separator);
	if (at == std::string::npos || at + separator.size() == platformId.size())
		return {std::string(), platformId, false};
	return {platformId.substr(0, at), platformId.substr(at + separator.size()), true};
}

// The text of the platform in a card, in a tooltip and in a list: "2" for "Guingamp.platform.2", and any other id as it
// is.
QString platformShortName(const std::string& platformId) {
	return QString::fromStdString(splitPlatformId(platformId).platform);
}

// Who a passenger is: its name with "Passenger <id>" on the next line, as names are not unique, or "Passenger <id>" alone when the
// name is not known.
std::string passengerTitle(const GuiPassengerState& passenger) {
	const std::string id = "Passenger " + passenger.id;
	return passenger.name.empty() ? id : passenger.name + "\n" + id;
}

// A platform in words: "Guingamp, platform 2" for "Guingamp.platform.2", "platform 2" for ".platform.2", and any other
// id as it is.
std::string platformWords(const std::string& platformId) {
	const PlatformIdParts parts = splitPlatformId(platformId);
	if (!parts.split)
		return platformId;
	return (parts.station.empty() ? std::string() : parts.station + ", ") + "platform " + parts.platform;
}

// The counter of a platform: how many passengers wait on it and how many it holds, such as "3 waiting (capacity 99)",
// "99 waiting, 12 held at the entrance (capacity 99)" when passengers wait at the entrance, and ", 4 with no service" after it
// when some of those on the platform have no train to their destination.
QString platformCounterText(int waiting, int capacity, int held, int noService) {
	QString text = QStringLiteral("%1 waiting").arg(waiting);
	if (held > 0)
		text += QStringLiteral(", %1 held at the entrance").arg(held);
	if (capacity > 0)
		text += QStringLiteral(" (capacity %1)").arg(capacity);
	if (noService > 0)
		text += QStringLiteral(", %1 with no service").arg(noService);
	return text;
}

} // namespace

StationCalloutContent stationCalloutContent(const std::string& station, const GuiSimulationSnapshot& snapshot) {
	StationCalloutContent content;
	content.title = StationOverlayItem::displayName(station);
	int waiting = 0;
	int held = 0;
	PassengerWait::Counts groups{};
	QStringList numbers;
	std::map<std::string, int> byDestination;
	// A platform bound to several stop nodes has a state for each with the same passengers; the first stands for the platform.
	std::set<std::string> counted;
	for (const GuiPlatformState& platform : snapshot.platforms) {
		if (platform.stationId != station || !counted.insert(platform.platformId).second)
			continue;
		waiting += platform.passengerCount;
		held += platform.heldCount;
		for (std::size_t i = 0; i < groups.size(); ++i)
			groups[i] += platform.waitingGroups[i];
		numbers << QStringLiteral("Platform %1: %2").arg(platformShortName(platform.platformId), platformCounterText(platform.passengerCount, platform.maxVolume, platform.heldCount, 0));
		for (const GuiDestinationCount& destination : platform.destinations)
			byDestination[destination.destination] += destination.count;
	}
	content.waiting = waiting > 0 || held > 0 ? QStringLiteral("%1 waiting").arg(waiting) : QStringLiteral("Nobody waiting");
	if (held > 0)
		content.held = QStringLiteral("%1 held at the entrance").arg(held);
	// The card names the groups whose first plan failed. A line does not break between a count and its reason.
	QStringList failed;
	for (const auto& [group, reason] : {std::make_pair(PassengerWait::LeftBehind, "left behind"), std::make_pair(PassengerWait::MissedTrain, "missed their train"),
			 std::make_pair(PassengerWait::NewRoute, "changed route"), std::make_pair(PassengerWait::NoService, "with no train")})
		if (groups[group] > 0)
			failed << QStringLiteral("%1\u00a0%2").arg(groups[group]).arg(QLatin1String(reason));
	if (!failed.isEmpty())
		content.waiting += QStringLiteral(" (%1)").arg(failed.join(QStringLiteral(", ")));

	if (groups[PassengerWait::FirstPlan] > 0)
		numbers << QStringLiteral("%1 waiting for the train of their first plan").arg(groups[PassengerWait::FirstPlan]);
	const auto found = std::find_if(snapshot.stationPlanTotals.begin(), snapshot.stationPlanTotals.end(),
		[&station](const GuiStationPlanTotals& value) { return value.station == station; });
	if (found != snapshot.stationPlanTotals.end()) {
		const StationPlanTotals& totals = found->totals;
		numbers << (totals.missedConnections == 1 ? QStringLiteral("Since the start of the run: %1 left behind, %2 connection missed, %3 planned again")
												  : QStringLiteral("Since the start of the run: %1 left behind, %2 connections missed, %3 planned again"))
					   .arg(totals.leftBehind)
					   .arg(totals.missedConnections)
					   .arg(totals.replanned);
	}
	content.toolTip = numbers.join(QLatin1Char('\n'));

	std::vector<std::pair<std::string, int>> ranked(byDestination.begin(), byDestination.end());
	// the map is in the order of the names, which the stable sort keeps among equal counts
	std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
	for (const auto& entry : ranked)
		content.destinations.push_back({StationOverlayItem::displayName(entry.first), entry.second});

	const auto cell = [](const GuiStationCall& call, int value) { return call.counted ? QString::number(value) : QStringLiteral("-"); };
	for (const GuiStationCall& call : snapshot.stationCalls) {
		if (call.station != station || content.calls.size() >= kGuiStationCallsListed)
			continue;
		const QString arrival = QString::fromStdString(formatClockSeconds(call.clock));
		StationCalloutContent::Call row;
		row.time = arrival.section(QLatin1Char(':'), 0, 1);
		row.train = QString::fromStdString(call.train);
		row.boarded = cell(call, call.boarded);
		row.alighted = cell(call, call.alighted);
		if (call.counted && call.leftBehind > 0)
			row.leftBehind = QStringLiteral("%1 left behind").arg(call.leftBehind);
		row.toolTip = row.train
			+ (call.counted ? QStringLiteral(" arrived at %1: %2 boarded, %3 alighted, %4 left behind, %5 on board").arg(arrival).arg(call.boarded).arg(call.alighted).arg(call.leftBehind).arg(call.load)
							: QStringLiteral(" arrived at %1. Its counts show once it has left.").arg(arrival));
		content.calls.push_back(row);
	}
	return content;
}

namespace {
// The scene y of the top of the part of the scene that the view shows; minus infinity without a view.
qreal visibleTop(const QGraphicsView* view) {
	return view ? view->mapToScene(view->viewport()->rect()).boundingRect().top() : -std::numeric_limits<qreal>::infinity();
}

// Shows text in the callout group, which is made and added to scene when it is null, and returns the group. The callout
// points at target, a rectangle in scene coordinates: it stands on the middle of its top edge, or, when its box would
// then reach above the scene y ceiling, hangs from the middle of its bottom edge. The group goes to the start of its line.
// The text is laid out again only when it or the scale changes.
QGraphicsItemGroup* drawCallout(QGraphicsScene* scene, QGraphicsItemGroup* group, const CalloutLook& look,
	const QString& text, qreal scale, const QRectF& target, qreal ceiling = -std::numeric_limits<qreal>::infinity()) {
	const bool fresh = !group;
	QGraphicsLineItem* line = nullptr;
	QGraphicsRectItem* box = nullptr;
	QGraphicsTextItem* label = nullptr;
	if (fresh) {
		group = new QGraphicsItemGroup;
		line = new QGraphicsLineItem;
		box = new QGraphicsRectItem;
		label = new QGraphicsTextItem;
		QPen pen(kCalloutColor);
		pen.setWidth(NetworkPresenter::line_width);
		pen.setCosmetic(true);
		line->setPen(pen);
		box->setBrush(kCalloutColor);
		QFont font;
		font.setPixelSize(NetworkPresenter::station_size / look.fontDivisor);
		label->setFont(font);
		label->setDefaultTextColor(look.textColor);
		group->addToGroup(line);
		group->addToGroup(box);
		group->addToGroup(label);
		group->setZValue(look.z);
		scene->addItem(group);
	} else {
		for (QGraphicsItem* child : group->childItems()) {
			if (auto* lineChild = qgraphicsitem_cast<QGraphicsLineItem*>(child))
				line = lineChild;
			else if (auto* boxChild = qgraphicsitem_cast<QGraphicsRectItem*>(child))
				box = boxChild;
			else if (auto* textChild = qgraphicsitem_cast<QGraphicsTextItem*>(child))
				label = textChild;
		}
	}
	if (!line || !box || !label)
		return group;
	if (fresh || label->toPlainText() != text || label->scale() != scale) {
		label->setPlainText(text);
		label->setScale(scale);
		const QRectF textRect = label->boundingRect();
		box->setRect(QRectF(0, 0, look.boxFactor * (textRect.width() * scale), look.boxFactor * (textRect.height() * scale)));
		QPen boxPen = box->pen();
		boxPen.setWidthF(scale);
		box->setPen(boxPen);
	}

	// the box stands on the end of the line, or hangs from it, and the text is in its centre
	const qreal rise = look.rise * NetworkPresenter::track_separation * scale;
	const QRectF textRect = label->boundingRect();
	const QRectF boxRect = box->boundingRect();
	const bool hangs = target.top() - rise - boxRect.height() < ceiling;
	const QPointF end(0.0, hangs ? rise : -rise);
	line->setLine(QLineF(QPointF(), end));
	box->setPos(end.x() - boxRect.width() / 2, hangs ? end.y() : end.y() - boxRect.height());
	label->setPos(box->pos()
		+ QPointF(0.5 * (boxRect.width() - textRect.width() * scale), 0.5 * (boxRect.height() - textRect.height() * scale)));
	group->setPos(target.center().x(), hangs ? target.bottom() : target.top());
	return group;
}

// A station node stands for a platform: its platform id is neither empty nor "None".
bool hasPlatformId(const std::string& platformId) {
	return !platformId.empty() && !isNoneId(platformId);
}

// A station node gets a platform bar for a platform of a station that is not virtual: its name does not hold "virtual",
// as for the station overlays.
bool hasPlatformBar(const std::string& stationName, const std::string& platformId) {
	return hasPlatformId(platformId) && stationName.find("virtual") == std::string::npos;
}

// The compact count shown above a platform gauge bar: waiting count, plus "+N" when N passengers are held at the entrance.
QString platformGaugeCountText(int waiting, int held) {
	return held > 0 ? QStringLiteral("%1 +%2").arg(waiting).arg(held) : QString::number(waiting);
}

// The font of the count of the passengers on a platform, which the view shows at this size whatever the zoom.
QFont platformCountFont() {
	QFont font;
	font.setPixelSize(12);
	font.setBold(true);
	return font;
}

// Puts the count, whose item ignores the transformations of the view, level and centred above its position.
void centreCountAboveAnchor(QGraphicsTextItem* count) {
	constexpr qreal kGapAboveBar = 2.0;
	const QRectF box = count->boundingRect();
	count->setTransform(QTransform::fromTranslate(-box.width() / 2.0, -box.height() - kGapAboveBar));
}

// How many figures a bar of this length holds at this spacing.
int figuresThatFit(qreal barLength, qreal spacing) {
	return spacing > 0.0 ? static_cast<int>(std::floor(barLength / spacing + 1e-9)) : 0;
}

// Where a figure at x along the bar, in the coordinates of the bar, stands: the bottom centre of the figure, level above
// the edge of the bar that is higher on the scene, a gap clear of it.
QPointF figureStandPoint(const PlatformItem& platform, qreal x, qreal gap) {
	const QRectF bar = platform.rect();
	const QPointF axis = platform.mapToScene(QPointF(x, bar.center().y()));
	const QPointF towardsTop = platform.mapToScene(QPointF(x, bar.top())) - axis;
	const QPointF higher = towardsTop.y() <= -towardsTop.y() ? towardsTop : -towardsTop;
	return axis + higher - QPointF(0.0, gap);
}

// The glide of a train between two live updates lasts this many times the longest of the last update intervals but
// one, kept between these bounds. Up to 120 ms between updates the next update then comes well before the glide ends,
// and the glide that it starts has nearly the speed of the one before, also when the updates come unevenly or bring
// uneven steps of simulated time. Above that the longest bound applies, so the glide spans fewer updates: at the
// slowest speed, 2x, the updates come every 500 ms and the next one comes about 100 ms before the glide ends, which
// starts at the update or at the step before it. The longest bound is a little above that interval.
constexpr double kGlideFactor = 5.0;
constexpr qint64 kMinGlideMs = 16;
constexpr qint64 kMaxGlideMs = 600;
// The glide before the update interval is known.
constexpr qint64 kDefaultGlideMs = 120;
// A longer gap between two live updates, as at a pause, is not an update interval.
constexpr qint64 kMaxUpdateIntervalMs = 1000;
// The number of update intervals that the glide is measured over.
constexpr std::size_t kMeasuredIntervals = 8;
// The time between two steps of the motion of the trains, about one frame. The timer runs on at this interval while a
// train moves, whenever the updates come. An update leaves a gliding train that the last step drew where it is, so
// that a frame that follows an update shows no more motion than another.
constexpr int kMotionStepMs = 16;

// The middle of the front of a train as it is drawn, in scene coordinates, where its callouts start. Returns false while
// its head has no shape.
bool trainFront(const TrainItemGroup& train, QPointF& front) {
	if (!train.trainPolygonItemList || train.trainPolygonItemList->isEmpty())
		return false;
	const TrainBodyItem* head = train.trainPolygonItemList->at(0);
	if (!head || head->polygon().isEmpty())
		return false;
	front = head->mapToScene((head->polygon().first() + head->polygon().last()) / 2);
	return true;
}

// The positions along a route at which its first section starts and its last section ends, in metres. Returns false
// for a route without sections.
bool routeExtent(const Route* route, double& start, double& end) {
	const int sections = route ? std::min(route->N_Block_Sections, static_cast<int>(route->sequence_of_block_sections.size())) : 0;
	if (sections <= 0)
		return false;
	start = route->sequence_of_block_sections.front().start_node.X * 1000.0;
	end = route->sequence_of_block_sections[static_cast<std::size_t>(sections - 1)].end_node.X * 1000.0;
	return start <= end;
}

// The class of the mark of a station: the connections at its node and its platforms.
StationVisual stationMarkVisual(const SceneModel& sceneModel, const std::string& nodeId, int platformCount) {
	int connections = 0;
	if (!nodeId.empty())
		for (const auto& connection : sceneModel.connections)
			connections += (connection.fromNodeId == nodeId ? 1 : 0) + (connection.toNodeId == nodeId ? 1 : 0);
	return classifyStation(platformCount > 0, connections);
}

// True when the view of the track draws it as a double switch: without its first and last arc and without ordinary node dots.
bool drawnAsDoubleSwitch(const SceneModel& sceneModel, const std::string& trackId) {
	const auto view = std::find_if(sceneModel.trackViews.begin(), sceneModel.trackViews.end(),
		[&trackId](const SceneTrackView& candidate) { return candidate.trackId == trackId; });
	return view != sceneModel.trackViews.end() && view->doubleSwitch;
}

// The host of a presenter that has none: nothing is selected or followed.
class NoFrameHost final : public NetworkPresenter::FrameHost {
public:
	bool isTrainOverlayPromoted(int) const override { return false; }
	void trainWillUpdate(int) override {}
	bool trainPlaced(int, const QPointF&) override { return false; }
	void trainMoved(int, const QPointF&) override {}
	void trainHidden(int) override {}
	bool trainAdded(int, bool) override { return false; }
	void signalsApplied() override {}
	void trainsApplied(bool, bool) override {}
};

NoFrameHost& noFrameHost() {
	static NoFrameHost host;
	return host;
}

// The value of a display region in a map of the layout of a station, or 0 for a region that the map lacks.
double regionValue(const std::map<int, double>& values, int region) {
	const auto found = values.find(region);
	return found == values.end() ? 0.0 : found->second;
}

// The unit vector along which the display levels of the tracks shift at middle, on a line from previous through middle
// to next: the direction of the bisector of the angle at middle. The angle of the shift counts from the x axis of the
// screen and, because the y axis points down, is positive clockwise.
QPointF bisectorShift(const QPointF& previous, const QPointF& middle, const QPointF& next) {
	const double x1 = previous.x();
	const double y1 = previous.y();
	const double x2 = middle.x();
	const double y2 = middle.y();
	const double x3 = next.x();
	const double y3 = next.y();
	const double dot = (x1 - x2) * (x3 - x2) + (y1 - y2) * (y3 - y2); // dot product
	const double det = (x1 - x2) * (y3 - y2) - (y1 - y2) * (x3 - x2); // determinant
	// the angle between the two arcs, in the range 0 to 2 * kPi
	double alpha = atan2(det, dot);
	if (alpha < 0)
		alpha += 2 * kPi;
	// the angle between the first arc and the x axis of the screen
	const double beta = atan2(-(y1 - y2), (x1 - x2));
	const double gamma = alpha / 2 - beta;
	return QPointF(cos(gamma), sin(gamma));
}

// The longest that a mitre of the outline of a body reaches from its corner, in half widths of the body: twice the width,
// the default miter limit of QPainterPathStroker.
constexpr qreal kMitreLimit = 4.0;

// The middle line of a body along the drawn track of a route, from the points of that track from the back of the body
// to its front and their positions along the route: the points from the front, without a point within same of the one
// before it and without one on the straight way from its neighbours. Where the drawn track steps from one track to
// another at a single position, between two sections, the line leaves out both sides of the step, unless one is an end of
// the body, and runs straight from the point before it to the point after it, so that the step is not part of the body.
void bodyLine(const std::vector<QPointF>& points, const std::vector<double>& positions, qreal same,
	std::vector<QPointF>& line) {
	line.clear();
	for (std::size_t k = points.size(); k-- > 0;) {
		const QPointF& point = points[k];
		if (!line.empty() && QLineF(line.back(), point).length() <= same)
			continue;
		if (k + 1 < points.size() && positions[k] >= positions[k + 1] - 1e-6) {
			if (line.size() > 1)
				line.pop_back();
			if (k > 0)
				continue;
		}
		if (line.size() >= 2) {
			const QPointF in = line.back() - line[line.size() - 2];
			const QPointF out = point - line.back();
			const qreal cross = in.x() * out.y() - in.y() * out.x();
			if (std::fabs(cross) <= 1e-9 * std::hypot(in.x(), in.y()) * std::hypot(out.x(), out.y())
				&& QPointF::dotProduct(in, out) > 0.0)
				line.pop_back();
		}
		line.push_back(point);
	}
}

// The outline of a body whose middle runs along line, from its front to its back: the line stroked at twice half wide,
// with flat ends and mitred corners, as QPainterPathStroker strokes it with Qt::FlatCap and Qt::MiterJoin. A mitre
// reaches at most kMitreLimit half widths from its corner. A piece at an end of the line that is shorter than the inside
// of the corner at its other end reaches along it is left out, so that the body ends at that corner, square to the piece
// after it and at its full width. On the inside of a corner between two other pieces the outline reaches along neither
// piece past its middle, so that it does not fold over itself. The corners of the outline run along the right of the
// train from the front to the back and then along its left back to the front, so that the first and the last are the
// corners of its front. A line of fewer than two points has no outline.
void bodyOutline(const std::vector<QPointF>& line, qreal half, QPolygonF& outline) {
	outline.clear();
	if (line.size() < 2)
		return;
	const auto length = [&line](std::size_t piece) { return QLineF(line[piece], line[piece + 1]).length(); };
	// The direction of a piece from the front towards the back, and the side to the right of the train, which runs the
	// other way.
	const auto direction = [&line, &length](std::size_t piece) { return (line[piece + 1] - line[piece]) / length(piece); };
	const auto rightOf = [](const QPointF& along) { return QPointF(along.y(), -along.x()); };
	// The mitre of the corner at a point between two pieces, to the right of the train and in half widths.
	const auto mitreAt = [&direction, &rightOf](std::size_t corner) {
		const QPointF normals = rightOf(direction(corner - 1)) + rightOf(direction(corner));
		const qreal sum = std::hypot(normals.x(), normals.y());
		// normals has the length 2 cos(a / 2) for a turn by a, and the mitre the length 1 / cos(a / 2).
		if (sum * kMitreLimit >= 2.0)
			return normals * (2.0 / (sum * sum));
		return sum > 0.0 ? normals * (kMitreLimit / sum) : QPointF();
	};
	// How far the inside of a corner reaches back along the piece before it, as far as it reaches along the piece after it.
	const auto reachAt = [&mitreAt, &direction, half](std::size_t corner) {
		return half * std::fabs(QPointF::dotProduct(mitreAt(corner), direction(corner - 1)));
	};
	std::size_t first = 0;
	std::size_t last = line.size() - 1;
	while (last - first >= 2 && length(first) < reachAt(first + 1))
		++first;
	while (last - first >= 2 && length(last - 1) < reachAt(last - 1))
		--last;
	// How far a corner on the inside may reach along a piece: all of it at an end of the body, otherwise half of it.
	const auto room = [&length, first, last](std::size_t piece) {
		return piece == first || piece + 1 == last ? length(piece) : length(piece) / 2.0;
	};
	const std::size_t points = last - first + 1;
	outline.resize(static_cast<qsizetype>(2 * points));
	for (std::size_t i = first; i <= last; ++i) {
		QPointF right;
		QPointF left;
		if (i == first || i == last) {
			right = rightOf(direction(i == first ? first : last - 1));
			left = -right;
		} else {
			const QPointF mitre = mitreAt(i);
			// The corner on the inside lies back along the piece before it, as far as it lies along the piece after it.
			const qreal back = QPointF::dotProduct(mitre, direction(i - 1));
			const qreal reach = half * std::fabs(back);
			const qreal inside = reach > 0.0 ? std::min(1.0, std::min(room(i - 1), room(i)) / reach) : 1.0;
			right = mitre * (back < 0.0 ? inside : 1.0);
			left = -mitre * (back < 0.0 ? 1.0 : inside);
		}
		outline[static_cast<qsizetype>(i - first)] = line[i] + right * half;
		outline[static_cast<qsizetype>(2 * points - 1 - (i - first))] = line[i] + left * half;
	}
}

void tagPreviewItem(QGraphicsItem* item, const QString& kind, const std::string& id) {
	item->setData(PreviewGraphics::Kind, kind);
	item->setData(PreviewGraphics::Id, QString::fromStdString(id));
}

// Turns a platform bar, which is centred on its own origin, to the direction of the track at node, and puts its centre
// 1.15 times size from node on the upper side of the track, or on the left of a vertical track. The direction is the mean
// of the directions from before to node and from node to after; at the end of a line after is node itself. A segment of
// zero length has no direction, and a bar without one is level. The long side reads left to right, or top to bottom.
void placePlatformBar(QGraphicsItem* bar, const QPointF& before, const QPointF& node, const QPointF& after, qreal size) {
	QPointF direction;
	for (const QLineF& segment : {QLineF(before, node), QLineF(node, after)})
		if (segment.length() > 0)
			direction += (segment.p2() - segment.p1()) / segment.length();
	const qreal length = std::hypot(direction.x(), direction.y());
	direction = length > 0 ? direction / length : QPointF(1, 0);
	if (direction.x() < 0 || (direction.x() == 0 && direction.y() < 0))
		direction = -direction;
	const QPointF up = direction.x() == 0 ? QPointF(-1, 0) : QPointF(direction.y(), -direction.x());
	bar->setPos(node + up * 1.15 * size);
	bar->setRotation(qRadiansToDegrees(std::atan2(direction.y(), direction.x())));
}
} // namespace

NetworkPresenter::NetworkPresenter(QGraphicsScene* scene, NetworkView* view)
	: m_scene(scene), m_view(view), m_host(&noFrameHost()) {
	m_elapsed.start();
	m_motionTimer.setTimerType(Qt::PreciseTimer);
	m_motionTimer.setInterval(kMotionStepMs);
	QObject::connect(&m_motionTimer, &QTimer::timeout, &m_motionTimer, [this]() {
		stepTrains();
#ifndef Q_OS_WIN
		// On Windows a timer this short arrives in a posted event, inside which the flush must not run.
		flushSceneUpdates();
#endif
	});
	for (const PlatformCrowding crowding : {PlatformCrowding::Normal, PlatformCrowding::Busy, PlatformCrowding::Over})
		for (const auto group : {PassengerWait::FirstPlan, PassengerWait::LeftBehind, PassengerWait::MissedTrain, PassengerWait::NewRoute, PassengerWait::NoService})
			m_passengerFigures[static_cast<std::size_t>(crowding)][group] = PassengerItem::figure(crowding, group);
}

NetworkPresenter::~NetworkPresenter() {
	stopTrainAnimations();
}

void NetworkPresenter::setFrameHost(FrameHost* host) {
	m_host = host ? host : &noFrameHost();
}

void NetworkPresenter::clear() {
	m_inspectedSignal = nullptr;
	m_inspectedTrack = nullptr;
	// The motion of a train points to its items, which the scene is about to delete.
	stopTrainAnimations();
	m_runModel = nullptr;
	if (m_scene)
		m_scene->clear();

	// The scene has deleted the items, so every pointer to one is dropped.
	m_trainBadges.clear();
	m_updateIntervals.clear();
	m_lastUpdateMs = -1;
	allTrains.clear();
	allSignals.clear();
	m_signalDecorations.clear();
	m_failedMarks = 0;
	m_stationOverlays.clear();
	m_vcMessageItems.clear();
	m_stationDecorations.clear();
	m_stationLabels.clear();
	m_stationPictures.clear();
	m_stationTrackSpacing = 0.0;
	m_stationNearLook = false;
	m_signalsByAheadId.clear();
	allArcs.clear();
	allPlatforms.clear();
	m_tracksBySectionId.clear();
	m_sectionIndexById.clear();
	m_switchEnds.clear();
	m_arcsByStart.clear();
	m_connectionsByTracks.clear();
	m_activeTrackItems.clear();
	m_occupiedConnections.clear();
	m_regionStations.clear();
	m_trackLevels.clear();
	m_stationLayouts.clear();
	m_trainsByIndex.clear();
	m_platformsById.clear();
	m_stationCounts.clear();
	m_stationCallouts.clear();
	m_platformsStale = false;
	trainPaxInfoItem = nullptr;
	trainPaxItem = nullptr;
	if (paxIconInfoItem && m_passengerJourneyClosed)
		m_passengerJourneyClosed();
	paxIconInfoItem = nullptr;
	paxIconItem = nullptr;
	m_passengerMark = nullptr;
	m_passengerMarkCasing = nullptr;
	// The marked passenger belongs to the canvas that goes; the next one marks nobody until it is asked to.
	m_markedPassenger.clear();
	m_markedStation.clear();
	m_markedPlatform.clear();
	effect = nullptr;
	m_selectionMark = nullptr;
	m_runSectionMark = nullptr;
	m_trackOverlaysByStyle.clear();
	m_activeClosureIds.clear();
	m_selectedClosureOverlay = nullptr;
	m_selectedClosureMarker = nullptr;
	m_runSections.reset();
	m_previewNodeItems.clear();
	m_previewPlatformBars.clear();
	m_previewShown = false;
	m_previewGeneration.reset();
}

void NetworkPresenter::setGeometrySource(std::unique_ptr<RuntimeGeometrySource> source) {
	m_source = std::move(source);
}

void NetworkPresenter::resetPreviewFit() {
	m_previewFitBounds = QRectF();
	m_previewHasSelectedTrack = false;
}

void NetworkPresenter::restorePreviewFit(const PreviewFit& fit) {
	m_previewFitBounds = fit.bounds;
	m_previewZoomFocus = fit.zoomFocus;
}

bool NetworkPresenter::hasContent() const {
	return !allTrains.isEmpty() || !allArcs.isEmpty() || !allSignals.isEmpty() || !allPlatforms.isEmpty()
		|| !m_stationOverlays.isEmpty() || !m_stationDecorations.isEmpty() || !m_signalDecorations.isEmpty()
		|| !m_vcMessageItems.isEmpty() || hasTrackOverlays() || trainsMoving()
		|| !m_tracksBySectionId.empty() || !m_arcsByStart.empty() || !m_connectionsByTracks.empty() || !m_activeTrackItems.empty();
}

void NetworkPresenter::setStationLayerVisible(bool visible) {
	m_stationLayerVisible = visible;
	for (auto* item : std::as_const(m_stationDecorations))
		if (item)
			item->setVisible(visible);
	for (auto* label : std::as_const(m_stationLabels))
		if (label)
			label->setVisible(visible && m_stationNamesVisible);
	// A card stands on the mark of its station, which is hidden now.
	if (!visible)
		closeStationCallouts();
	if (m_selectionMark)
		m_selectionMark->sync();
}

void NetworkPresenter::setStationNamesVisible(bool visible) {
	m_stationNamesVisible = visible;
	for (auto* overlay : std::as_const(m_stationOverlays))
		if (overlay)
			overlay->setNameVisible(visible);
	for (auto* label : std::as_const(m_stationLabels))
		if (label)
			label->setVisible(visible && m_stationLayerVisible);
}

void NetworkPresenter::setTrainLayerVisible(bool visible, const std::function<bool(const TrainItemGroup&)>& present) {
	m_trainLayerVisible = visible;
	for (auto* train : std::as_const(allTrains))
		if (train)
			train->setVisible(visible && present(*train));
	for (auto it = m_trainBadges.cbegin(); it != m_trainBadges.cend(); ++it) {
		if (!it.value())
			continue;
		auto trainIt = std::find_if(allTrains.cbegin(), allTrains.cend(),
			[it](const TrainItemGroup* train) { return train && train->index == it.key(); });
		it.value()->setVisible(visible && trainIt != allTrains.cend() && present(**trainIt));
	}
}

void NetworkPresenter::setTrainSpeedLabelsVisible(bool visible) {
	m_trainSpeedLabelsVisible = visible;
	for (auto* badge : std::as_const(m_trainBadges))
		if (badge)
			badge->setSpeedVisible(visible);
}

void NetworkPresenter::setCaseHasPassengers(bool hasPassengers) {
	if (m_caseHasPassengers == hasPassengers)
		return;
	m_caseHasPassengers = hasPassengers;
	for (auto* badge : std::as_const(m_trainBadges))
		if (badge)
			badge->setLoadVisible(m_caseHasPassengers && m_passengerLayerVisible);
}

QString NetworkPresenter::trainLoadText(int onboard, int capacity) {
	return capacity > 0 ? QStringLiteral("%1 / %2").arg(onboard).arg(capacity) : QString::number(onboard);
}

void NetworkPresenter::setSignalLayerVisible(bool visible) {
	m_signalLayerVisible = visible;
}

void NetworkPresenter::setPassengerLayerVisible(bool visible) {
	m_passengerLayerVisible = visible;
	for (auto* badge : std::as_const(m_trainBadges))
		if (badge)
			badge->setLoadVisible(m_caseHasPassengers && m_passengerLayerVisible);
	applyPlatformVisibility();
	if (trainPaxInfoItem)
		trainPaxInfoItem->setVisible(visible);
	if (!visible)
		closeStationCallouts();
	// The mark of a followed passenger goes and comes back with the layer.
	updatePassengerMark();
}

void NetworkPresenter::updateViewOverlays(const std::function<bool(const StationOverlayItem*)>& selected,
	const StationOverlayItem* followed) {
	if (!m_view)
		return;
	for (auto* overlay : std::as_const(m_stationOverlays)) {
		if (!overlay)
			continue;
		overlay->setSelected(selected(overlay));
		overlay->setVisible(m_stationLayerVisible);
		overlay->setFollowed(overlay == followed);
	}
	const qreal viewScale = std::abs(m_view->transform().m11());
	if (effect)
		effect->setViewScale(viewScale);
	// The station marks give way to the station squares and the platform bars once the tracks of a station are far
	// enough apart on screen.
	const bool nearLook = m_stationTrackSpacing * viewScale >= StationOverlayItem::NearTrackSpacingPixels;
	setStationNearLook(nearLook);
	for (auto* overlay : std::as_const(m_stationOverlays))
		if (overlay)
			overlay->applyViewScale(viewScale, nearLook);
	refreshStationCounts();
	placeStationCallouts();
	// The mark follows the bars and the station marks, which the near look shows and hides.
	if (m_selectionMark) {
		m_selectionMark->setViewScale(viewScale);
		m_selectionMark->sync();
	}
	if (m_runSectionMark)
		m_runSectionMark->setViewScale(viewScale);
	for (auto& [style, group] : m_trackOverlaysByStyle) {
		(void)style;
		for (TrackOverlayItem* overlay : std::as_const(group.bands))
			if (overlay)
				overlay->setViewScale(viewScale);
	}
	if (m_selectedClosureOverlay)
		m_selectedClosureOverlay->setViewScale(viewScale);
	updatePassengerMark();
	for (TrainItemGroup* train : std::as_const(allTrains))
		if (train)
			train->applyViewScale(viewScale);
	StationOverlayItem::resolveNameCollisions(m_stationOverlays, m_view->viewportTransform(), m_view->paddedTopologyBounds());
	for (auto* overlay : std::as_const(m_stationOverlays))
		if (overlay && overlay->nameItem())
			overlay->nameItem()->setVisible(m_stationLayerVisible && m_stationNamesVisible
				&& !overlay->isNameHiddenByCollision());
}

// Keep every authored signal at its own anchor, including opposing heads.
// The decoration list also owns the posts and bases in preview and playback.
void NetworkPresenter::updateSignalCues() {
	for (QGraphicsItem* item : std::as_const(m_signalDecorations)) {
		if (!item)
			continue;
		const bool visible = m_signalLayerVisible && item->data(kSignalBaseVisibleRole).toBool();
		auto* signal = qgraphicsitem_cast<SignalItem*>(item);
		if (signal) {
			signal->setGroupedSignals({});
			if (item->data(kSignalAnchorRole).isValid())
				signal->setPos(item->data(kSignalAnchorRole).toPointF());
		}
		item->setVisible(visible);
	}
	if (m_selectionMark)
		m_selectionMark->sync();
}

void NetworkPresenter::showSignalMark(SignalItem* signal) {
	const bool marked = signal->shownMark() != SignalMark::None;
	for (QGraphicsItem* item : {static_cast<QGraphicsItem*>(signal), signal->post}) {
		item->setData(kSignalBaseVisibleRole, marked);
		item->setVisible(marked && m_signalLayerVisible);
	}
}

void NetworkPresenter::setSignalFailed(SignalItem* signal, bool failed) {
	if (signal->failed() == failed)
		return;
	signal->setFailed(failed);
	if (signal->levelMark() == SignalMark::Head)
		return;
	m_failedMarks += failed ? 1 : -1;
	showSignalMark(signal);
}

NetworkPresenter::SignalMarks NetworkPresenter::signalMarks() const {
	SignalMarks marks;
	marks.failures = m_failedMarks > 0;
	for (QGraphicsItem* item : m_signalDecorations)
		if (const auto* signal = qgraphicsitem_cast<SignalItem*>(item)) {
			marks.heads = marks.heads || signal->levelMark() == SignalMark::Head;
			marks.markerBoards = marks.markerBoards || signal->levelMark() == SignalMark::MarkerBoard;
		}
	return marks;
}

void NetworkPresenter::updateTrainBadges() {
	if (!m_view)
		return;
	for (auto it = m_trainBadges.cbegin(); it != m_trainBadges.cend(); ++it) {
		if (!it.value())
			continue;
		const bool promoted = m_host->isTrainOverlayPromoted(it.key());
		it.value()->setPromoted(promoted);
		it.value()->setPresentation(
			TrainBadgeItem::presentationForZoom(m_view->zoomRatio(), promoted));
	}
}

void NetworkPresenter::setHighlight(QGraphicsItem* item) {
	if (!effect) {
		effect = new HighlightEffect(Qt::blue, 1);
	}
	item->setGraphicsEffect(effect);
}

std::optional<QPointF> NetworkPresenter::markPassenger(const std::string& id, const std::string& station, const std::string& platform) {
	m_markedPassenger = id;
	m_markedStation = station;
	m_markedPlatform = platform;
	return updatePassengerMark();
}

std::optional<QPointF> NetworkPresenter::updatePassengerMark() {
	// The figure of the passenger on its platform while the figures show, else the bar of the platform, else the mark of the
	// station, which keeps its size on the screen.
	std::optional<QRectF> target;
	if (!m_markedPassenger.empty() && m_scene && m_view && m_passengerLayerVisible) {
		const auto platforms = m_platformsById.find({m_markedStation, m_markedPlatform});
		if (platforms != m_platformsById.end())
			for (const PlatformItem* platform : platforms->second) {
				for (const PassengerItem* figure : platform->passengerIcons)
					if (figure->passengerId == m_markedPassenger && figure->isVisible())
						target = figure->sceneBoundingRect();
				if (!target && platform->isVisible())
					target = platform->sceneBoundingRect();
			}
		if (!target)
			if (const StationOverlayItem* overlay = stationOverlay(m_markedStation, true))
				target = QRectF(overlay->stableAnchor(), QSizeF());
	}
	if (!target) {
		if (m_passengerMark)
			m_passengerMark->setVisible(false);
		return std::nullopt;
	}
	if (!m_passengerMark) {
		// a ring with a dark casing on both sides, as the selection cue draws it
		QPen ring(kSelectionCueColor, SelectionCueItem::RingPixels);
		ring.setCosmetic(true);
		QPen casing(QColor(0x0b, 0x24, 0x30), SelectionCueItem::RingPixels + 2.0 * SelectionCueItem::CasingPixels);
		casing.setCosmetic(true);
		m_passengerMark = new QGraphicsPathItem;
		m_passengerMark->setPen(ring);
		m_passengerMark->setZValue(StationCalloutItem::CardZValue - 0.1);
		m_passengerMark->setAcceptedMouseButtons(Qt::NoButton);
		m_passengerMarkCasing = new QGraphicsPathItem(m_passengerMark);
		m_passengerMarkCasing->setPen(casing);
		m_passengerMarkCasing->setFlag(QGraphicsItem::ItemStacksBehindParent);
		m_passengerMarkCasing->setAcceptedMouseButtons(Qt::NoButton);
		m_scene->addItem(m_passengerMark);
	}
	const qreal scale = std::max(std::abs(m_view->transform().m11()), 1e-9);
	const qreal padding = SelectionCueItem::PaddingPixels / scale;
	const qreal minimum = SelectionCueItem::MinPixels / scale;
	QRectF ring = target->adjusted(-padding, -padding, padding, padding);
	if (ring.width() < minimum)
		ring.adjust(-(minimum - ring.width()) / 2.0, 0.0, (minimum - ring.width()) / 2.0, 0.0);
	if (ring.height() < minimum)
		ring.adjust(0.0, -(minimum - ring.height()) / 2.0, 0.0, (minimum - ring.height()) / 2.0);
	QPainterPath path;
	const qreal radius = std::min(ring.width(), ring.height()) / 2.0;
	path.addRoundedRect(ring, radius, radius);
	m_passengerMark->setPath(path);
	m_passengerMarkCasing->setPath(path);
	m_passengerMark->setVisible(true);
	return ring.center();
}

void NetworkPresenter::clearHighlight() {
	if (effect) {
		delete effect;
		effect = nullptr;
	}
}

SignalItem* NetworkPresenter::inspectedSignal() const {
	return m_inspectedSignal && m_signalDecorations.contains(m_inspectedSignal) ? m_inspectedSignal : nullptr;
}

void NetworkPresenter::setInspectedSignal(SignalItem* signal) {
	m_inspectedSignal = signal;
}

void NetworkPresenter::clearSelectedTrain() {
	trainPaxItem = nullptr;
}

void NetworkPresenter::clearSelectedPassengerIcon() {
	paxIconItem = nullptr;
}

QList<NetworkPresenter::FindTarget> NetworkPresenter::findTargets() const {
	QList<FindTarget> targets;
	if (!m_scene)
		return targets;
	// A station node of a run has the node of its stopping board; one of the preview has none.
	for (QGraphicsItem* item : m_scene->items()) {
		auto* station = qgraphicsitem_cast<StationNodeItem*>(item);
		if (!station || !station->node || station->node->stationName.empty())
			continue;
		const std::string track = sceneTrackId(station->track);
		targets.append({QStringLiteral("Station: %1 (track %2)")
							.arg(QString::fromStdString(station->node->stationName),
								track.empty() ? QString::number(station->track) : QString::fromStdString(track)),
			station, station->sceneBoundingRect().center(), QString()});
	}
	// The overlay of a station of the preview is drawn at a fixed size on the screen, so its anchor is its place.
	for (StationOverlayItem* overlay : m_stationOverlays) {
		if (!m_stationLayerVisible || !overlay || overlay->data(PreviewGraphics::Kind).toString() != QLatin1String("station"))
			continue;
		const QString id = overlay->data(PreviewGraphics::Id).toString();
		const QString name = overlay->stationName();
		targets.append({name.isEmpty() || name == id ? QStringLiteral("Station: %1").arg(id) : QStringLiteral("Station: %1 (%2)").arg(name, id),
			overlay, overlay->stableAnchor(), QString()});
	}
	// A signal of a run knows its sections; the scene gives the ids of the signals that protect them.
	std::map<std::string, QStringList> authoredIds;
	if (m_runModel)
		for (const SceneSignal& source : sceneSignals(*m_runModel))
			authoredIds[source.protectedSection].append(QString::fromStdString(source.id));
	for (QGraphicsItem* item : m_signalDecorations) {
		auto* signal = qgraphicsitem_cast<SignalItem*>(item);
		if (!m_signalLayerVisible || !signal || signal->shownMark() == SignalMark::None)
			continue;
		QString identity = signal->inspectionIdentity();
		if (!identity.isEmpty())
			identity[0] = identity[0].toLower();
		const auto ids = signal->sectionAheadId.empty() ? authoredIds.end() : authoredIds.find(signal->sectionAheadId);
		const QString kind = signalName(signal->levelMark());
		const QString name = ids == authoredIds.end() ? kind : QStringLiteral("%1 %2").arg(kind, ids->second.join(QStringLiteral(", ")));
		// The labels and the ids of the sections find it too.
		targets.append({QStringLiteral("%1: %2, facing %3").arg(name, identity, signal->reversedDirection ? QStringLiteral("left") : QStringLiteral("right")),
			signal, signal->sceneBoundingRect().center(),
			QString::fromStdString(signal->sectionAheadId + " " + signal->sectionBehindId + " " + signal->sectionAheadLabel + " "
				+ signal->sectionBehindLabel)
				.simplified()});
	}
	for (TrainItemGroup* train : allTrains) {
		if (!train || !train->isVisible() || !train->trainPolygonItemList || train->trainPolygonItemList->isEmpty())
			continue;
		targets.append({QStringLiteral("Train: %1").arg(QString::fromStdString(followTrainName(train->trainDescription, train->index))),
			train->trainPolygonItemList->first(), train->sceneBoundingRect().center(), QString()});
	}
	std::stable_sort(targets.begin(), targets.end(), [](const FindTarget& a, const FindTarget& b) { return a.label < b.label; });
	targets.erase(std::unique(targets.begin(), targets.end(), [](const FindTarget& a, const FindTarget& b) { return a.label == b.label; }),
		targets.end());
	return targets;
}

const TrackPreviewLine* NetworkPresenter::trackLine(const std::string& sceneTrackId) const {
	const auto line = m_previewLinesById.find(sceneTrackId);
	return line == m_previewLinesById.end() ? nullptr : line->second;
}

const TrackPreviewSignal* NetworkPresenter::previewSignal(const std::string& trackId, const std::string& sectionId, bool reversed) const {
	const auto& heads = m_cachedTrackPreview.previewSignals;
	const auto found = std::find_if(heads.begin(), heads.end(), [&](const TrackPreviewSignal& head) {
		return head.trackId == trackId && head.sectionId == sectionId && head.reversed == reversed;
	});
	return found == heads.end() ? nullptr : &*found;
}

std::string NetworkPresenter::sceneTrackId(int track) const {
	if (!m_source || track < 0 || track >= m_source->trackCount())
		return {};
	return m_source->track(track).sceneTrackId;
}

const TrackPreviewLine* NetworkPresenter::cachedTrackLine(int track) const {
	if (!m_source || track < 0 || track >= m_source->trackCount() || m_source->track(track).sceneTrackId.empty())
		return nullptr;
	return trackLine(m_source->track(track).sceneTrackId);
}

NetworkPresenter::PreviewOutcome NetworkPresenter::showPreview(const SceneModel& sceneModel) {
	return showPreview(sceneModel, PreviewOptions());
}

/// What the stages of showPreview() share.
struct NetworkPresenter::PreviewDrawing {
	/// The line of each track that has a drawable shape, by track id, with its display offset.
	std::map<std::string, std::pair<const TrackPreviewLine*, qreal>> tracks;
	/// The same lines in the order of the preview.
	std::vector<const TrackPreviewLine*> drawnLines;
	/// The bounds of the points of the drawn lines and connections; empty until hasPreviewBounds.
	QRectF previewBounds;
	/// Whether previewBounds holds a point yet.
	bool hasPreviewBounds = false;
	/// The station and the platform of each node, by node id.
	std::map<std::string, PreviewStationMembership> memberships;

	/// Extends the bounds to point.
	void includePreviewPoint(const QPointF& point) {
		if (!hasPreviewBounds) {
			previewBounds = QRectF(point, point);
			hasPreviewBounds = true;
			return;
		}
		previewBounds.setLeft(qMin(previewBounds.left(), point.x()));
		previewBounds.setRight(qMax(previewBounds.right(), point.x()));
		previewBounds.setTop(qMin(previewBounds.top(), point.y()));
		previewBounds.setBottom(qMax(previewBounds.bottom(), point.y()));
	}
};

NetworkPresenter::PreviewOutcome NetworkPresenter::showPreview(const SceneModel& sceneModel, const PreviewOptions& options) {
	QGraphicsScene* const scene = m_scene;
	resetPreviewFit();
	PreviewDrawing drawing;
	m_previewShown = false;
	m_previewGeneration = options.modelGeneration;
	m_previewNodeItems.clear();
	m_previewPlatformBars.clear();
	m_selectionMark = nullptr;
	m_cachedTrackPreview = normalizeTrackPreview(loadTrackPreview(sceneModel));
	m_previewLinesById.clear();
	for (const TrackPreviewLine& line : m_cachedTrackPreview.lines)
		m_previewLinesById.emplace(line.id, &line);
	if (m_cachedTrackPreview.lines.empty()) {
		if (scene)
			scene->setSceneRect(QRectF());
		return {};
	}

	collectPreviewLines(drawing);
	drawPreviewConnections(drawing);
	drawPreviewTrackLines(sceneModel, drawing);
	drawPreviewNodes(sceneModel, drawing);
	drawPreviewStations(sceneModel, drawing);
	measureStationTrackSpacing();
	drawPreviewSignals(sceneModel, drawing);
	fitPreview(drawing);
	m_previewShown = true;
	// The mark takes the scale of the fitted view.
	placeSelectionMark(sceneModel, options);
	// The scene queues every added item for polishing until the event loop runs, and deleting a queued item
	// leaves an entry that each later deletion searches past. Previews drawn back to back would get slower with
	// every call, so run the queued work now.
	QCoreApplication::sendPostedEvents(scene, QEvent::MetaCall);
	return {true, static_cast<int>(drawing.tracks.size()), drawing.hasPreviewBounds};
}

// Takes the lines of the preview that have a drawable shape, at least two points and all of them finite, and the bounds
// of their points.
void NetworkPresenter::collectPreviewLines(PreviewDrawing& drawing) const {
	const TrackPreviewResult& preview = m_cachedTrackPreview;
	for (std::size_t index = 0; index < preview.lines.size(); ++index) {
		const auto& line = preview.lines[index];
		if (line.points.size() < 2 || std::any_of(line.points.begin(), line.points.end(), [](const auto& point) {
				return !std::isfinite(point.x) || !std::isfinite(point.y);
			}))
			continue;
		const qreal offset = static_cast<qreal>(line.displayOffset);
		drawing.tracks[line.id] = {&line, offset};
		drawing.drawnLines.push_back(&line);
		for (const auto& point : line.points)
			drawing.includePreviewPoint(QPointF(point.x, point.y + offset));
	}
}

// Draws the connections between two drawn lines, which extend the bounds.
void NetworkPresenter::drawPreviewConnections(PreviewDrawing& drawing) {
	const auto& tracks = drawing.tracks;
	for (const auto& connection : m_cachedTrackPreview.connections) {
		const auto first = tracks.find(connection.firstTrackId);
		const auto second = tracks.find(connection.secondTrackId);
		if (first == tracks.end() || second == tracks.end())
			continue;

		QPointF start;
		QPointF end;
		if (!previewPointAtNode(*first->second.first, connection.firstNodeId, first->second.second, start)
			|| !previewPointAtNode(*second->second.first, connection.secondNodeId, second->second.second, end))
			continue;

		auto* item = new ConnectionItem(QLineF(start, end));
		item->setPen(connectionPen(line_width));
		tagPreviewItem(item, "connection", connection.id);
		m_scene->addItem(item);
		drawing.includePreviewPoint(start);
		drawing.includePreviewPoint(end);
	}
}

// Draws the drawn lines arc by arc, in the colour and width of the speed limit of the arc.
void NetworkPresenter::drawPreviewTrackLines(const SceneModel& sceneModel, const PreviewDrawing& drawing) {
	// The first arc of a track between two nodes, in either direction.
	std::map<std::tuple<std::string_view, std::string_view, std::string_view>, const SceneArc*> arcsByNodes;
	for (const SceneArc& arc : sceneModel.arcs) {
		const std::string_view from = arc.fromNodeId;
		const std::string_view to = arc.toNodeId;
		arcsByNodes.emplace(std::make_tuple(std::string_view(arc.trackId), std::min(from, to), std::max(from, to)), &arc);
	}
	// A run adds the connections first and the track lines after them, so a track is drawn over a connection.
	for (const TrackPreviewLine* drawn : drawing.drawnLines) {
		const auto& line = *drawn;
		const qreal offset = static_cast<qreal>(line.displayOffset);
		const bool doubleSwitch = drawnAsDoubleSwitch(sceneModel, line.id);
		for (std::size_t point = 1; point < line.points.size(); ++point) {
			if (doubleSwitch && (point == 1 || point + 1 == line.points.size()))
				continue;
			const std::string_view from = line.points[point - 1].nodeId;
			const std::string_view to = line.points[point].nodeId;
			const auto found = arcsByNodes.find(std::make_tuple(std::string_view(line.id), std::min(from, to), std::max(from, to)));
			const SceneArc* const arc = found == arcsByNodes.end() ? nullptr : found->second;
			const TrackVisual visual = classifyTrackSpeed(arc ? arc->speedLimitMs : 0.0);
			QPen pen(visual.color);
			pen.setWidth(visual.width);
			pen.setCosmetic(true);
			auto* item = new TrackLineItem(QLineF(line.points[point - 1].x, line.points[point - 1].y + offset,
				line.points[point].x, line.points[point].y + offset));
			item->setPen(pen);
			tagPreviewItem(item, arc ? "arc" : "track", arc ? arc->id : line.id);
			m_scene->addItem(item);
		}
	}
}

// Draws the node at each point of a drawn line: the square of a station node, with the bar of its platform, or the dot
// of another node.
void NetworkPresenter::drawPreviewNodes(const SceneModel& sceneModel, PreviewDrawing& drawing) {
	drawing.memberships = previewStationMemberships(sceneModel);
	const auto& memberships = drawing.memberships;
	std::map<std::string, int> connectionDegrees;
	for (const auto& connection : sceneModel.connections) {
		++connectionDegrees[connection.fromNodeId];
		++connectionDegrees[connection.toNodeId];
	}
	for (const auto& line : m_cachedTrackPreview.lines) {
		if (!drawing.tracks.count(line.id))
			continue;
		const bool doubleSwitch = drawnAsDoubleSwitch(sceneModel, line.id);
		for (std::size_t index = 0; index < line.points.size(); ++index) {
			const auto& point = line.points[index];
			const auto membership = memberships.find(point.nodeId);
			// Current runnable-chain presentation: first point is ordinary;
			// four-node ordinary starts paint zero size, but the terminal dot remains. A double switch paints none.
			const bool station = index > 0 && membership != memberships.end();
			const bool noDot = doubleSwitch || (line.points.size() == 4 && index + 1 < line.points.size());
			const qreal size = (station ? station_node_size : (noDot ? 0 : node_size)) * presentationScale();
			QRectF rect(0, 0, size, size);
			rect.moveCenter(QPointF(point.x, point.y + line.displayOffset));
			QAbstractGraphicsShapeItem* item;
			if (station) {
				auto* square = new StationNodeItem(rect);
				const auto& value = membership->second;
				// A platform darkens the square only at the end of the line; an interior one is the ordinary grey.
				const bool lineEnd = index + 1 == line.points.size();
				const StationVisual visual = classifyStation(lineEnd && hasPlatformId(value.platformId),
					connectionDegrees[point.nodeId]);
				square->setPen(QPen(visual.outline, 0));
				square->setBrush(visual.fill);
				item = square;
				tagPreviewItem(item, "station-node", point.nodeId);
				item->setData(PreviewGraphics::StationId, QString::fromStdString(value.stationId));
				item->setData(PreviewGraphics::PlatformId, QString::fromStdString(value.platformId));
				if (hasPlatformBar(value.name, value.platformId)) {
					// The bar is placed by points of the scene, as in the run.
					const auto pointAt = [&line](std::size_t at) {
						return QPointF(line.points[at].x, line.points[at].y + line.displayOffset);
					};
					m_previewPlatformBars[point.nodeId] =
						addPlatformBar(pointAt(index - 1), pointAt(index), lineEnd ? pointAt(index) : pointAt(index + 1), size);
				}
			} else {
				item = new NodeItem(rect);
				item->setPen(QPen(Qt::lightGray, 0));
				item->setBrush(Qt::lightGray);
				tagPreviewItem(item, "node", point.nodeId);
			}
			QPen pen = item->pen();
			pen.setCosmetic(true);
			item->setPen(pen);
			m_scene->addItem(item);
			m_previewNodeItems[point.nodeId] = item;
		}
	}
}

namespace {
// The polyline of a course on the preview in scene coordinates; empty when a point is not finite.
QPolygonF finitePolyline(const std::vector<TrackPreviewPoint>& course) {
	QPolygonF polyline;
	for (const TrackPreviewPoint& point : course) {
		if (!std::isfinite(point.x) || !std::isfinite(point.y))
			return {};
		polyline.append(QPointF(point.x, point.y));
	}
	return polyline;
}

// The courses of the sections that the reference names: the section that it resolves to, or else the block sections of
// the blocks that it names (sceneBlockReferenceComponents). None for an empty reference.
QList<QPolygonF> referenceCourses(const TrackPreviewResult& preview, const SceneSectionInventory& inventory,
	const std::string& reference) {
	QList<QPolygonF> courses;
	if (reference.empty())
		return courses;
	if (const SceneSectionDescriptor* section = inventory.resolve(reference)) {
		courses.append(previewSectionCourse(preview, *section));
		return courses;
	}
	for (const std::string& component : sceneBlockReferenceComponents(reference))
		if (const std::vector<std::size_t>* positions = inventory.sections.withSourceBlock(component))
			for (const std::size_t position : *positions)
				courses.append(previewSectionCourse(preview, inventory.sections[position]));
	return courses;
}

// The item with the id, or null.
template <typename Item>
const Item* itemWithId(const std::vector<Item>& items, const std::string& id) {
	const auto found = std::find_if(items.begin(), items.end(), [&id](const Item& item) { return item.id == id; });
	return found == items.end() ? nullptr : &*found;
}

// The item in the row that the id names by its number, or null.
template <typename Item>
const Item* itemInRow(const std::vector<Item>& items, const std::string& id) {
	bool ok = false;
	const int row = QString::fromStdString(id).toInt(&ok);
	return ok && row >= 0 && row < static_cast<int>(items.size()) ? &items[static_cast<std::size_t>(row)] : nullptr;
}

// What the mark of a selected row draws, before it is put in a NetworkMarkItem.
struct SelectionMarkParts {
	QList<QPolygonF> stretches;
	QList<QPolygonF> emphasis;
	bool directed = false;
	QList<const QGraphicsItem*> rings;
	QList<const QGraphicsItem*> halos;
	bool track = false;
};
} // namespace

void NetworkPresenter::placeSelectionMark(const SceneModel& sceneModel, const PreviewOptions& options) {
	delete m_selectionMark;
	m_selectionMark = nullptr;
	m_previewHasSelectedTrack = false;
	const std::string& facet = options.selectedFacet;
	const std::string& id = options.selectedId;
	if (!m_scene || !m_previewShown || facet.empty() || id.empty())
		return;
	const TrackPreviewResult& preview = m_cachedTrackPreview;
	SelectionMarkParts parts;
	const auto ringNode = [this, &parts](const std::string& nodeId) {
		if (const auto node = m_previewNodeItems.find(nodeId); node != m_previewNodeItems.end())
			parts.rings.append(node->second);
	};
	// The line between two nodes, each on the line of its own track.
	const auto addLine = [this, &parts, &sceneModel](const std::string& fromNodeId, const std::string& toNodeId) {
		QPolygonF line;
		for (const std::string& nodeId : {fromNodeId, toNodeId}) {
			const SceneNode* node = itemWithId(sceneModel.nodes, nodeId);
			const TrackPreviewLine* drawn = node ? trackLine(node->trackId) : nullptr;
			QPointF point;
			if (!drawn || !previewPointAtNode(*drawn, nodeId, drawn->displayOffset, point))
				return;
			line.append(point);
		}
		parts.stretches.append(line);
	};
	// The sections of the model, built for the kinds that need them.
	std::optional<SceneSectionInventory> built;
	const auto inventory = [&built, &sceneModel]() -> const SceneSectionInventory& {
		if (!built)
			built = buildSceneSectionInventory(sceneModel);
		return *built;
	};
	const auto addReference = [&](const std::string& reference) {
		parts.stretches.append(referenceCourses(preview, inventory(), reference));
	};

	if (facet == "tracks") {
		// The track as it is drawn: a double switch without its first and last arc.
		if (const TrackPreviewLine* line = trackLine(id)) {
			const bool doubleSwitch = drawnAsDoubleSwitch(sceneModel, id);
			const std::size_t skip = doubleSwitch ? 1 : 0;
			QPolygonF course;
			for (std::size_t index = skip; index + skip < line->points.size(); ++index)
				course.append(QPointF(line->points[index].x, line->points[index].y + line->displayOffset));
			const bool finite = std::all_of(course.cbegin(), course.cend(),
				[](const QPointF& point) { return std::isfinite(point.x()) && std::isfinite(point.y()); });
			if (course.size() >= 2 && finite) {
				parts.stretches.append(course);
				parts.track = true;
			}
		}
	} else if (facet == "nodes") {
		ringNode(id);
	} else if (facet == "arcs") {
		if (const SceneArc* arc = itemWithId(sceneModel.arcs, id))
			addLine(arc->fromNodeId, arc->toNodeId);
	} else if (facet == "connections") {
		if (const SceneConnection* connection = itemWithId(sceneModel.connections, id))
			addLine(connection->fromNodeId, connection->toNodeId);
	} else if (facet == "blocks") {
		if (const std::vector<std::size_t>* positions = inventory().sections.withSourceBlock(id))
			for (const std::size_t position : *positions)
				parts.stretches.append(previewSectionCourse(preview, inventory().sections[position]));
	} else if (facet == "stations") {
		if (const SceneStation* station = itemWithId(sceneModel.stations, id)) {
			for (StationOverlayItem* overlay : std::as_const(m_stationOverlays))
				if (overlay && overlay->data(PreviewGraphics::Id).toString().toStdString() == id)
					if (const QGraphicsPixmapItem* picture = m_stationPictures.value(overlay, nullptr))
						parts.rings.append(picture);
			for (const ScenePlatform& platform : station->platforms)
				for (const std::string& nodeId : platform.nodeIds)
					ringNode(nodeId);
			// A station without platforms has the squares of the nodes at its position.
			if (station->platforms.empty())
				for (const auto& [nodeId, membership] : previewStationMemberships(sceneModel))
					if (membership.stationId == id)
						ringNode(nodeId);
		}
	} else if (facet == "platforms") {
		const std::size_t separator = id.find('\n');
		const SceneStation* station = separator == std::string::npos ? nullptr : itemWithId(sceneModel.stations, id.substr(0, separator));
		if (const ScenePlatform* platform = station ? itemWithId(station->platforms, id.substr(separator + 1)) : nullptr) {
			for (const std::string& nodeId : platform->nodeIds) {
				ringNode(nodeId);
				if (const auto bar = m_previewPlatformBars.find(nodeId); bar != m_previewPlatformBars.end())
					parts.halos.append(bar->second);
			}
		}
	} else if (facet == "signals") {
		if (const SceneSignal* signal = itemWithId(sceneSignals(sceneModel), id)) {
			// The heads or marker boards that protect the section; the section itself when the preview draws none, as on a
			// track of one section and at the moving-block levels.
			if (const SceneSectionDescriptor* section = inventory().resolve(signal->protectedSection)) {
				for (QGraphicsItem* item : std::as_const(m_signalDecorations))
					if (const auto* head = qgraphicsitem_cast<SignalItem*>(item);
						head && head->sectionAheadId == section->id && head->levelMark() != SignalMark::None)
						parts.rings.append(item);
				if (parts.rings.isEmpty())
					parts.stretches.append(previewSectionCourse(preview, *section));
			}
		}
	} else if (facet == "signalling_areas") {
		if (const SceneSignallingArea* area = itemWithId(sceneModel.signallingAreas, id)) {
			for (const TrackPreviewLine& line : preview.lines)
				if (area->trackId.empty() || line.id == area->trackId)
					parts.stretches.append(finitePolyline(trackPreviewChainageCourse(line, area->startKm, area->endKm)));
		}
	} else if (facet == "routes") {
		if (const SceneRoute* route = itemWithId(sceneModel.routes, id)) {
			const SceneRouteTraversal traversal = buildSceneRouteTraversal(sceneModel, *route, inventory());
			// The courses in travel order: against the chainage on a route driven in reverse.
			for (std::size_t index = 0; index < route->blocks.size(); ++index) {
				QList<QPolygonF> courses = referenceCourses(preview, inventory(), route->blocks[index]);
				if (traversal.direction < 0)
					for (QPolygonF& course : courses)
						std::reverse(course.begin(), course.end());
				if (static_cast<int>(index) == options.selectedRouteSection)
					parts.emphasis.append(courses);
				parts.stretches.append(courses);
			}
			parts.directed = traversal.direction != 0;
		}
	} else if (facet == "single_track_restrictions") {
		if (const SceneSingleTrackRestriction* restriction = itemInRow(sceneModel.singleTrackRestrictions, id)) {
			// The block sections from the start to the end on one track, in the order of the inventory, which lists the
			// block sections of a track along it.
			const SceneSectionInventory& sections = inventory();
			const SceneSectionDescriptor* start = sections.resolve(restriction->startBlock);
			const SceneSectionDescriptor* end = sections.resolve(restriction->endBlock);
			const std::vector<std::size_t>* starts = start ? sections.sections.withId(start->id) : nullptr;
			const std::vector<std::size_t>* ends = end ? sections.sections.withId(end->id) : nullptr;
			if (starts && ends && !start->connectionDerived && !end->connectionDerived && start->firstTrackId == end->firstTrackId) {
				const std::size_t from = std::min(starts->front(), ends->front());
				const std::size_t to = std::max(starts->front(), ends->front());
				for (std::size_t position = from; position <= to; ++position)
					if (!sections.sections[position].connectionDerived && sections.sections[position].firstTrackId == start->firstTrackId)
						parts.stretches.append(previewSectionCourse(preview, sections.sections[position]));
			} else {
				addReference(restriction->startBlock);
				addReference(restriction->endBlock);
			}
			addReference(restriction->protectedStartBlock);
			addReference(restriction->protectedEndBlock);
		}
	} else if (facet == "station_boundaries") {
		if (const SceneStationBoundary* boundary = itemInRow(sceneModel.stationBoundaries, id)) {
			addReference(boundary->entranceBlock);
			if (boundary->hasExitBlock)
				addReference(boundary->exitBlock);
		}
	} else if (facet == "block_dependencies") {
		if (const SceneBlockDependency* dependency = itemInRow(sceneModel.blockDependencies, id)) {
			addReference(dependency->block);
			addReference(dependency->dependsOn);
		}
	}

	auto* mark = new NetworkMarkItem();
	m_scene->addItem(mark);
	if (m_view)
		mark->setViewScale(std::abs(m_view->transform().m11()));
	mark->setStretches(parts.stretches);
	mark->setEmphasis(parts.emphasis);
	mark->setDirected(parts.directed);
	mark->setRingTargets(parts.rings);
	mark->setHaloTargets(parts.halos);
	// The mark leaves out the empty courses; a row with nothing on the preview has no mark.
	if (mark->isEmpty()) {
		delete mark;
		return;
	}
	mark->setVisible(m_selectionMarkShown);
	m_selectionMark = mark;
	m_previewHasSelectedTrack = parts.track;
}

bool NetworkPresenter::markPreviewSelection(const SceneModel& sceneModel, const PreviewOptions& options) {
	if (!m_previewShown || !options.modelGeneration || options.modelGeneration != m_previewGeneration)
		return false;
	placeSelectionMark(sceneModel, options);
	if (!m_view || !m_selectionMark || !m_selectionMarkShown)
		return true;
	// The view keeps its zoom and moves only when it shows nothing of the mark.
	const QRectF visible = m_view->mapToScene(m_view->viewport()->rect()).boundingRect();
	QPointF nearest;
	if (!m_selectionMark->intersects(visible) && m_selectionMark->nearestPoint(visible.center(), &nearest))
		m_view->centerOn(nearest);
	return true;
}

void NetworkPresenter::setSelectionMarkShown(bool shown) {
	m_selectionMarkShown = shown;
	if (m_selectionMark)
		m_selectionMark->setVisible(shown);
}

void NetworkPresenter::markRunSections(const QStringList& sectionIds, const QStringList& emphasisIds) {
	if (!m_scene || !m_runModel || !m_runSections)
		return;
	// The run is drawn on the track preview where it has one, so the courses of the preview lie on its tracks.
	const auto courses = [this](const QStringList& ids) {
		std::vector<std::string> references;
		references.reserve(static_cast<std::size_t>(ids.size()));
		for (const QString& id : ids)
			references.push_back(id.toStdString());
		return previewSectionCourses(m_cachedTrackPreview, *m_runSections, references);
	};
	const QList<QPolygonF> stretches = courses(sectionIds);
	const QList<QPolygonF> emphasis = courses(emphasisIds);
	const auto drawn = [](const QList<QPolygonF>& lines) {
		return std::any_of(lines.begin(), lines.end(), [](const QPolygonF& line) { return !line.isEmpty(); });
	};
	// Nothing to draw adds no item to the scene.
	if (!drawn(stretches) && !drawn(emphasis)) {
		delete m_runSectionMark;
		m_runSectionMark = nullptr;
		return;
	}
	if (!m_runSectionMark) {
		m_runSectionMark = new NetworkMarkItem();
		if (m_view)
			m_runSectionMark->setViewScale(std::abs(m_view->transform().m11()));
		m_scene->addItem(m_runSectionMark);
	}
	m_runSectionMark->setStretches(stretches);
	m_runSectionMark->setEmphasis(emphasis);
}

namespace {

bool parseBaseTimeSeconds(const std::string& hhmmss, long long& outSeconds) {
	if (hhmmss.size() != 8 || hhmmss[2] != ':' || hhmmss[5] != ':')
		return false;
	for (const std::size_t idx : {std::size_t(0), std::size_t(1), std::size_t(3), std::size_t(4), std::size_t(6), std::size_t(7)})
		if (hhmmss[idx] < '0' || hhmmss[idx] > '9')
			return false;
	const int hours = (hhmmss[0] - '0') * 10 + (hhmmss[1] - '0');
	const int minutes = (hhmmss[3] - '0') * 10 + (hhmmss[4] - '0');
	const int seconds = (hhmmss[6] - '0') * 10 + (hhmmss[7] - '0');
	if (hours < 0 || hours > 23 || minutes < 0 || minutes > 59 || seconds < 0 || seconds > 59)
		return false;
	outSeconds = static_cast<long long>(hours) * 3600 + static_cast<long long>(minutes) * 60 + static_cast<long long>(seconds);
	return true;
}

QString formatClockShort(long long simSeconds, long long baseSeconds) {
	const std::string full = formatSimTime(simSeconds, baseSeconds);
	if (full.size() == 8 && full.compare(5, 3, ":00") == 0)
		return QString::fromStdString(full.substr(0, 5));
	return QString::fromStdString(full);
}

// A period such as "09:00 to 11:30" on the clock of baseTime ("HH:MM:SS"), or in seconds when baseTime is absent or invalid.
QString periodText(const std::string& baseTime, double startSeconds, double endSeconds) {
	long long baseSeconds = 0;
	if (std::isfinite(startSeconds) && std::isfinite(endSeconds) && parseBaseTimeSeconds(baseTime, baseSeconds)) {
		const auto startRounded = static_cast<long long>(std::llround(startSeconds));
		const auto endRounded = static_cast<long long>(std::llround(endSeconds));
		return QStringLiteral("%1 to %2").arg(formatClockShort(startRounded, baseSeconds), formatClockShort(endRounded, baseSeconds));
	}
	return QStringLiteral("%1 s to %2 s").arg(QString::number(startSeconds, 'g', 12), QString::number(endSeconds, 'g', 12));
}
} // namespace

QString NetworkPresenter::formatTrackClosurePeriod(const std::string& baseTime, double startSeconds, double endSeconds) {
	return QStringLiteral("Closed ") + periodText(baseTime, startSeconds, endSeconds);
}

QString NetworkPresenter::formatSpeedRestrictionLabel(double maxSpeedKmh) {
	return QStringLiteral("%1 km/h").arg(QString::number(maxSpeedKmh, 'g', 12));
}

QString NetworkPresenter::formatTrackClosureToolTip(const std::string& id, const std::vector<std::string>& sectionIds,
	const SceneSectionLabels& labels, const std::string& baseTime, double startSeconds, double endSeconds, std::optional<double> maxSpeedKmh) {
	const bool restriction = maxSpeedKmh.has_value();
	const QString kind = restriction ? QStringLiteral("Speed restriction") : QStringLiteral("Track closure");
	QStringList lines;
	lines << (id.empty() ? kind : QStringLiteral("%1 %2").arg(kind, QString::fromStdString(id)));
	lines << (restriction ? QStringLiteral("%1 from %2").arg(formatSpeedRestrictionLabel(maxSpeedKmh.value_or(0.0)), periodText(baseTime, startSeconds, endSeconds))
						  : formatTrackClosurePeriod(baseTime, startSeconds, endSeconds));
	QStringList shownSections;
	std::set<std::string> seen;
	for (const std::string& sectionId : sectionIds) {
		if (sectionId.empty() || !seen.insert(sectionId).second)
			continue;
		shownSections << QString::fromStdString(labels.label(sectionId));
	}
	if (!shownSections.isEmpty())
		lines << QStringLiteral("Sections: %1").arg(shownSections.join(QStringLiteral(", ")));
	return lines.join(QLatin1Char('\n'));
}

QList<QPolygonF> NetworkPresenter::resolveSectionCourses(const std::vector<std::string>& sections,
	const SceneSectionInventory* inventory) const {
	QList<QPolygonF> courses;
	const SceneSectionInventory* inv = inventory ? inventory : m_runSections.get();
	if (!m_cachedTrackPreview.lines.empty() && inv) {
		for (const std::string& ref : sections) {
			for (const QPolygonF& course : referenceCourses(m_cachedTrackPreview, *inv, ref))
				if (course.size() >= 2)
					courses.append(course);
		}
	}
	if (!courses.isEmpty() || m_tracksBySectionId.empty())
		return courses;
	for (const std::string& ref : sections) {
		std::string key = ref;
		if (m_tracksBySectionId.find(key) == m_tracksBySectionId.end() && inv) {
			if (const SceneSectionDescriptor* resolved = inv->resolve(ref))
				key = resolved->id;
		}
		const auto found = m_tracksBySectionId.find(key);
		if (found == m_tracksBySectionId.end())
			continue;
		for (const TrackLineItem* item : found->second) {
			if (!item)
				continue;
			const QLineF seg = item->line();
			QPolygonF line;
			line << seg.p1() << seg.p2();
			courses.append(line);
		}
	}
	return courses;
}

TrackOverlayItem* NetworkPresenter::drawSectionOverlay(const std::vector<std::string>& sections, TrackOverlayStyle style,
	const QString& label, const QString& toolTip, const SceneSectionInventory* inventory) {
	if (!m_scene || sections.empty())
		return nullptr;
	const QList<QPolygonF> courses = resolveSectionCourses(sections, inventory);
	if (courses.isEmpty())
		return nullptr;
	const QString tip = toolTip.isEmpty() ? label : toolTip;
	auto* band = new TrackOverlayItem(style, label, tip);
	if (m_view)
		band->setViewScale(std::abs(m_view->transform().m11()));
	band->setStretches(courses);
	if (band->isEmpty()) {
		delete band;
		return nullptr;
	}
	m_scene->addItem(band);
	TrackOverlayGroup& group = m_trackOverlaysByStyle[style];
	group.bands.push_back(band);
	QPointF mid;
	if (band->midpoint(&mid)) {
		auto* marker = new TrackOverlayMarkerItem(style, label, tip, mid);
		m_scene->addItem(marker);
		group.markers.push_back(marker);
	}
	return band;
}

void NetworkPresenter::clearTrackOverlays(TrackOverlayStyle style) {
	const auto found = m_trackOverlaysByStyle.find(style);
	if (found != m_trackOverlaysByStyle.end()) {
		for (TrackOverlayItem* band : std::as_const(found->second.bands))
			delete band;
		for (TrackOverlayMarkerItem* marker : std::as_const(found->second.markers))
			delete marker;
		m_trackOverlaysByStyle.erase(found);
	}
	m_activeClosureIds.clear();
}

void NetworkPresenter::setSelectedClosureOverlay(const SceneModel& sceneModel, const SceneIncident* closure) {
	clearSelectedClosureOverlay();
	if (!m_scene || !m_previewShown || !closure || !isTrackIncident(closure->type))
		return;
	const SceneSectionInventory inventory = buildSceneSectionInventory(sceneModel);
	const SceneTrackClosureResolution resolved = resolveClosedTrackSections(sceneModel, inventory, *closure);
	const std::vector<std::string>& refs = resolved.status == SceneTrackClosureStatus::Resolved
		? resolved.sectionIds
		: closure->sections;
	if (refs.empty())
		return;
	const QList<QPolygonF> courses = resolveSectionCourses(refs, &inventory);
	if (courses.isEmpty())
		return;
	const bool restriction = closure->type == IncidentType::SpeedRestriction;
	const std::optional<double> maxSpeedKmh = restriction ? std::optional<double>(closure->maxSpeedKmh.value_or(0.0)) : std::nullopt;
	const TrackOverlayStyle style = restriction ? TrackOverlayStyle::SpeedRestriction : TrackOverlayStyle::TrackClosure;
	const QString period = restriction ? formatSpeedRestrictionLabel(maxSpeedKmh.value_or(0.0))
									   : formatTrackClosurePeriod(sceneModel.baseTime, closure->startSeconds, closure->endSeconds);
	const QString tip = formatTrackClosureToolTip(closure->id, refs, sceneSectionLabels(inventory), sceneModel.baseTime, closure->startSeconds,
		closure->endSeconds, maxSpeedKmh);
	auto* band = new TrackOverlayItem(style, period, tip);
	if (m_view)
		band->setViewScale(std::abs(m_view->transform().m11()));
	band->setStretches(courses);
	if (band->isEmpty()) {
		delete band;
		return;
	}
	m_scene->addItem(band);
	m_selectedClosureOverlay = band;
	QPointF mid;
	if (band->midpoint(&mid)) {
		auto* marker = new TrackOverlayMarkerItem(style, period, tip, mid);
		m_scene->addItem(marker);
		m_selectedClosureMarker = marker;
	}
}

void NetworkPresenter::clearSelectedClosureOverlay() {
	delete m_selectedClosureOverlay;
	m_selectedClosureOverlay = nullptr;
	delete m_selectedClosureMarker;
	m_selectedClosureMarker = nullptr;
}

bool NetworkPresenter::hasTrackOverlays() const {
	if (m_selectedClosureOverlay != nullptr)
		return true;
	return std::any_of(m_trackOverlaysByStyle.cbegin(), m_trackOverlaysByStyle.cend(),
		[](const auto& entry) { return !entry.second.bands.isEmpty(); });
}

bool NetworkPresenter::hasTrackOverlay(TrackOverlayStyle style) const {
	if (m_selectedClosureOverlay && style == m_selectedClosureOverlay->overlayStyle())
		return true;
	const auto found = m_trackOverlaysByStyle.find(style);
	return found != m_trackOverlaysByStyle.end() && !found->second.bands.isEmpty();
}

const QList<TrackOverlayItem*>& NetworkPresenter::trackOverlays(TrackOverlayStyle style) const {
	static const QList<TrackOverlayItem*> empty;
	const auto found = m_trackOverlaysByStyle.find(style);
	return found == m_trackOverlaysByStyle.end() ? empty : found->second.bands;
}

const QList<TrackOverlayMarkerItem*>& NetworkPresenter::trackOverlayMarkers(TrackOverlayStyle style) const {
	static const QList<TrackOverlayMarkerItem*> empty;
	const auto found = m_trackOverlaysByStyle.find(style);
	return found == m_trackOverlaysByStyle.end() ? empty : found->second.markers;
}

void NetworkPresenter::showPlannedSignalFailures(const SceneModel& sceneModel, const std::vector<SceneIncident>& incidents) {
	if (!m_previewShown)
		return;
	std::vector<SignalItem*> withoutLight;
	for (QGraphicsItem* item : std::as_const(m_signalDecorations))
		if (auto* signal = qgraphicsitem_cast<SignalItem*>(item); signal && signal->levelMark() != SignalMark::Head)
			withoutLight.push_back(signal);
	if (withoutLight.empty())
		return;
	const SceneSectionInventory inventory = buildSceneSectionInventory(sceneModel);
	std::set<std::string> failed;
	for (const SceneIncident& incident : incidents)
		if (incident.type == IncidentType::SignalFailure)
			if (const SceneSectionDescriptor* section = sceneSignalFailureSection(sceneModel, inventory, incident.target))
				failed.insert(section->id);
	for (SignalItem* signal : withoutLight)
		setSignalFailed(signal, failed.count(signal->sectionAheadId) > 0);
}

void NetworkPresenter::updateTrackOverlays(const GuiSimulationSnapshot& snapshot) {
	std::vector<std::string> nextIds;
	nextIds.reserve(snapshot.trackClosures.size());
	for (const GuiTrackClosure& closure : snapshot.trackClosures)
		nextIds.push_back(closure.id);
	if (nextIds == m_activeClosureIds)
		return;
	const bool hadClosures = hasTrackOverlay(TrackOverlayStyle::TrackClosure);
	const bool hadRestrictions = hasTrackOverlay(TrackOverlayStyle::SpeedRestriction);
	clearTrackOverlays(TrackOverlayStyle::SpeedRestriction);
	clearTrackOverlays(TrackOverlayStyle::TrackClosure);
	m_activeClosureIds = std::move(nextIds);
	const SceneSectionLabels labels = m_runSections ? sceneSectionLabels(*m_runSections) : SceneSectionLabels();
	const std::string baseTime = m_runModel ? m_runModel->baseTime : std::string();
	for (const GuiTrackClosure& closure : snapshot.trackClosures) {
		const bool restriction = closure.maxSpeedKmh > 0.0;
		const QString label = restriction ? formatSpeedRestrictionLabel(closure.maxSpeedKmh)
										  : formatTrackClosurePeriod(baseTime, closure.startSeconds, closure.endSeconds);
		const QString tip = formatTrackClosureToolTip(closure.id, closure.sections, labels,
			baseTime, closure.startSeconds, closure.endSeconds, restriction ? std::optional<double>(closure.maxSpeedKmh) : std::nullopt);
		drawSectionOverlay(closure.sections, restriction ? TrackOverlayStyle::SpeedRestriction : TrackOverlayStyle::TrackClosure, label, tip,
			m_runSections.get());
	}
	if (hasTrackOverlay(TrackOverlayStyle::TrackClosure) != hadClosures
		|| hasTrackOverlay(TrackOverlayStyle::SpeedRestriction) != hadRestrictions)
		m_host->legendChanged();
}

// Draws the station anchors: one fixed-size marker and name per canonical station.
void NetworkPresenter::drawPreviewStations(const SceneModel& sceneModel, const PreviewDrawing& drawing) {
	const TrackPreviewResult& preview = m_cachedTrackPreview;
	const auto& tracks = drawing.tracks;
	const auto& memberships = drawing.memberships;
	const auto& nodeItems = m_previewNodeItems;
	const auto& platformBars = m_previewPlatformBars;
	for (const auto& station : preview.stations) {
		if (station.name.find("virtual") != std::string::npos)
			continue;
		for (const auto& line : preview.lines) {
			if (!tracks.count(line.id))
				continue;
			const auto& points = line.points;
			QPointF anchor;
			if (!station.nodeId.empty()) {
				if (!previewPointAtNode(line, station.nodeId, line.displayOffset, anchor))
					continue;
			} else {
				const double minX = std::min(points.front().rawX, points.back().rawX);
				const double maxX = std::max(points.front().rawX, points.back().rawX);
				if (station.x < minX || station.x > maxX)
					continue;
				if (!previewPointAtX(line, station.x, line.displayOffset, anchor))
					break;
			}
			const auto sceneStation = std::find_if(sceneModel.stations.cbegin(), sceneModel.stations.cend(),
				[&station](const SceneStation& candidate) { return candidate.id == station.id; });
			const int platformCount = sceneStation == sceneModel.stations.cend() ? 0 : static_cast<int>(sceneStation->platforms.size());
			paintStationOverlay(anchor, stationMarkVisual(sceneModel, station.nodeId, platformCount), station.name,
				presentationScale(), stationArtworkOffset(line, sceneModel.stationViews, station.id, station.name),
				platformCount);
			auto* overlay = m_stationOverlays.back();
			tagPreviewItem(overlay, "station", station.id);
			// The mark hangs from the square of the node of the station, which it stacks over. The name stays an item of its
			// own, which stacks over everything.
			if (auto* picture = m_stationPictures.value(overlay, nullptr)) {
				tagPreviewItem(picture, "station", station.id);
				const auto host = nodeItems.find(station.nodeId);
				if (host != nodeItems.end()) {
					const QPointF position = picture->scenePos();
					picture->setParentItem(host->second);
					picture->setPos(host->second->mapFromScene(position));
					host->second->setZValue(StationMarkItem::HostZValue);
				}
				// The mark and its area are placed by the station squares of the platforms, and the area covers their bars. A
				// station without platforms has the squares of the nodes at its position, the nearest to its anchor first, as in
				// a run.
				QList<QPointF> centres;
				QList<QPolygonF> bars;
				const auto addSquare = [&](const std::string& nodeId) {
					const auto node = nodeItems.find(nodeId);
					if (node == nodeItems.end() || !qgraphicsitem_cast<StationNodeItem*>(node->second))
						return;
					const QPointF centre = node->second->sceneBoundingRect().center();
					if (!centres.contains(centre))
						centres.append(centre);
					if (const auto bar = platformBars.find(nodeId); bar != platformBars.end())
						bars.append(bar->second->mapToScene(bar->second->rect()));
				};
				if (sceneStation != sceneModel.stations.cend()) {
					for (const auto& platform : sceneStation->platforms)
						for (const auto& nodeId : platform.nodeIds)
							addSquare(nodeId);
					if (sceneStation->platforms.empty()) {
						for (const auto& [nodeId, membership] : memberships)
							if (membership.stationId == station.id)
								addSquare(nodeId);
						std::stable_sort(centres.begin(), centres.end(), [&anchor](const QPointF& left, const QPointF& right) {
							return QLineF(left, anchor).length() < QLineF(right, anchor).length();
						});
					}
				}
				overlay->setNodeCentres(centres);
				overlay->setPlatformBars(bars);
			}
			break;
		}
	}
}

// Draws the signals of the preview, which are derived from canonical block boundaries, each with the mark of the
// signalling level of the section that it protects. They stay in the existing decoration list so the layer toggle and
// teardown own them.
void NetworkPresenter::drawPreviewSignals(const SceneModel& sceneModel, const PreviewDrawing& drawing) {
	const TrackPreviewResult& preview = m_cachedTrackPreview;
	const auto& tracks = drawing.tracks;
	std::map<std::string, QStringList> signalIdsBySection;
	for (const SceneSignal& source : sceneSignals(sceneModel))
		signalIdsBySection[source.protectedSection].append(QString::fromStdString(source.id));
	for (const auto& signal : preview.previewSignals) {
		const auto track = tracks.find(signal.trackId);
		if (track == tracks.end())
			continue;
		QPointF center;
		if ((!signal.nodeId.empty()
				&& !previewPointAtNode(*track->second.first, signal.nodeId,
					track->second.second, center))
			|| (signal.nodeId.empty()
				&& !previewPointAtX(*track->second.first, signal.rawX,
					track->second.second, center)))
			continue;
		QPointF normal;
		if (!previewSignalNormal(*track->second.first, signal.rawX, normal))
			continue;

		const auto signalIds = signalIdsBySection.find(signal.sectionId);
		const QStringList canonicalIds = signalIds == signalIdsBySection.end() ? QStringList() : signalIds->second;
		QPointF before, after;
		if (!previewPointAtX(*track->second.first, signal.rawX - 0.008,
				track->second.second, before)
			|| !previewPointAtX(*track->second.first, signal.rawX + 0.008,
				track->second.second, after))
			continue;
		const SignalGeometry geometry = signalGeometry(center, before, after, normal, track_separation * presentationScale());
		const QLineF base = signal.reversed ? geometry.reversedBase : geometry.forwardBase;
		const QLineF post = signal.reversed ? geometry.reversedPost : geometry.forwardPost;
		const QPointF head = signal.reversed ? geometry.reversedHead : geometry.forwardHead;
		QPen white(Qt::white, line_width);
		white.setCosmetic(true);
		const auto addStroke = [&](const QLineF& stroke) {
			auto* line = m_scene->addLine(stroke, white);
			line->setData(kSignalDecorationRole, true);
			line->setData(kSignalTrackRole, -1);
			line->setData(kSignalBaseVisibleRole, true);
			line->setAcceptedMouseButtons(Qt::NoButton);
			m_signalDecorations.push_back(line);
			line->setVisible(m_signalLayerVisible);
			return line;
		};
		addStroke(base);
		auto* glyph = new SignalItem(QRectF(-node_size * presentationScale() / 2.0, -node_size * presentationScale() / 2.0,
			node_size * presentationScale(), node_size * presentationScale()));
		glyph->post = addStroke(post);
		tagPreviewItem(glyph, "signal", signal.sectionId);
		glyph->setData(PreviewGraphics::TrackId, QString::fromStdString(signal.trackId));
		glyph->setData(PreviewGraphics::Reversed, signal.reversed);
		glyph->X = signal.rawX;
		glyph->sectionAheadId = signal.sectionId;
		glyph->sectionAheadLabel = signal.sectionLabel;
		glyph->setInspectionIdentity(QStringLiteral("Track %1 at %2 km, section %3%4")
				.arg(QString::fromStdString(signal.trackId))
				.arg(signal.rawX, 0, 'g', 10)
				.arg(QString::fromStdString(signal.sectionLabel))
				.arg(canonicalIds.isEmpty() ? QString()
											: QStringLiteral(" (%1 %2)").arg(canonicalIds.size() == 1 ? "signal" : "signals", canonicalIds.join(", "))));
		glyph->setPen(signalHeadPen());
		glyph->setZValue(3.0);
		glyph->setPos(head);
		glyph->setAspectCode(180);
		glyph->setReversedDirection(signal.reversed);
		glyph->setLevelMark(signalMarkOfLevel(signal.level), signal.reversed ? normal : -normal);
		glyph->setData(kSignalDecorationRole, true);
		glyph->setData(kSignalTrackRole, -1);
		glyph->setData(kSignalAnchorRole, head);
		glyph->setAcceptedMouseButtons(Qt::NoButton);
		m_scene->addItem(glyph);
		m_signalDecorations.push_back(glyph);
		showSignalMark(glyph);
	}
}

// Fits the view to the bounds of what the preview drew, with margins, and keeps the point of the drawn lines nearest to
// the centre of the bounds as the zoom focus. Does nothing without bounds.
void NetworkPresenter::fitPreview(const PreviewDrawing& drawing) {
	if (!drawing.hasPreviewBounds)
		return;
	// Fit the drawn geometry directly; the generic fitView minimum-scale clamp
	// is tuned for case-study coordinates and crops these kilometre-scale paths.
	QRectF previewBounds = drawing.previewBounds;
	const QPointF target = previewBounds.center();
	qreal bestDistance = std::numeric_limits<qreal>::max();
	for (const auto& track : drawing.tracks) {
		const auto& line = *track.second.first;
		const qreal offset = track.second.second;
		for (std::size_t index = 1; index < line.points.size(); ++index) {
			const QPointF first(line.points[index - 1].x, line.points[index - 1].y + offset);
			const QPointF second(line.points[index].x, line.points[index].y + offset);
			const QPointF segment = second - first;
			const qreal lengthSquared = QPointF::dotProduct(segment, segment);
			const qreal ratio = lengthSquared > 0.0
				? qBound<qreal>(0.0, QPointF::dotProduct(target - first, segment) / lengthSquared, 1.0)
				: 0.0;
			const QPointF candidate = first + ratio * segment;
			const QPointF delta = candidate - target;
			const qreal distance = QPointF::dotProduct(delta, delta);
			if (distance < bestDistance) {
				bestDistance = distance;
				m_previewZoomFocus = candidate;
			}
		}
	}
	if (previewBounds.height() < previewBounds.width() * 0.2) {
		const qreal grow = previewBounds.width() * 0.2 - previewBounds.height();
		previewBounds.adjust(0, -grow / 2.0, 0, grow / 2.0);
	}
	const qreal marginX = previewBounds.width() * 0.05;
	const qreal marginY = previewBounds.height() * 0.1;
	previewBounds.adjust(-marginX, -marginY, marginX, marginY);
	m_previewFitBounds = previewBounds;
	m_scene->setSceneRect(previewBounds);
	if (m_view)
		m_view->fitToBounds(previewBounds);
}

// Keep native font/pixmap metrics and scale their scene-space presentation. The
// overlay then enlarges them on screen to their minimum readable size.
void NetworkPresenter::paintStationOverlay(QPointF coord, const StationVisual& visual, const std::string& sname,
	qreal scale, QPointF decorationOffset, int platformCount) {
	QGraphicsScene* const scene = m_scene;
	if (!scene)
		return;
	auto* overlay = new StationOverlayItem(QString::fromStdString(sname), coord, visual);
	overlay->setSceneDecoration(true);
	scene->addItem(overlay);
	m_stationOverlays.push_back(overlay);
	m_stationDecorations.push_back(overlay);
	overlay->setNameVisible(m_stationNamesVisible);
	overlay->setVisible(m_stationLayerVisible);

	// Keep picking/source identity at coord; only artwork and text move.
	const QPointF artworkCoord = coord + decorationOffset;
	auto* picture = new StationMarkItem(visual.cls, station_size);
	scene->addItem(picture);
	picture->setScale(scale);
	picture->setPos(artworkCoord.x() - station_size * scale / 2.0, artworkCoord.y() - station_size * scale);
	picture->setAcceptedMouseButtons(Qt::NoButton);
	m_stationDecorations.push_back(picture);
	m_stationPictures.insert(overlay, picture);
	picture->setVisible(m_stationLayerVisible);
	QFont font;
	font.setPixelSize(station_size / 5);
	auto* label = new StationNameItem(StationOverlayItem::displayName(sname), font);
	scene->addItem(label);
	label->setScale(scale);
	label->setPos(artworkCoord - QPointF(label->boundingRect().width() * scale / 2.0, label->boundingRect().height() * scale / 2.0));
	m_stationLabels.push_back(label);
	label->setVisible(m_stationLayerVisible && m_stationNamesVisible);
	overlay->attachArtwork(picture, label, platformCount);
}

void NetworkPresenter::setStationNearLook(bool nearLook) {
	m_stationNearLook = nearLook;
	applyPlatformVisibility();
}

void NetworkPresenter::applyPlatformVisibility() {
	for (QGraphicsItem* item : std::as_const(m_stationDecorations))
		if (qgraphicsitem_cast<PlatformItem*>(item))
			item->setVisible(platformBarsVisible());
	for (PlatformItem* platform : std::as_const(allPlatforms))
		if (platform)
			applyPlatformPassengerVisibility(platform);
	refreshStationCounts();
	// The details of a selected passenger go with its figure.
	if (paxIconInfoItem)
		paxIconInfoItem->setVisible(paxFiguresVisible());
}

void NetworkPresenter::refreshStationCounts() {
	// The pills show in the far look, where the bars and so the counts of the platforms do not.
	const bool far = m_passengerLayerVisible && m_stationLayerVisible && !m_stationNearLook;
	for (StationCount& entry : m_stationCounts) {
		const QGraphicsPixmapItem* picture = entry.overlay ? entry.overlay->pictureItem() : nullptr;
		entry.pill->setVisible(far && entry.waiting > 0 && picture != nullptr);
		if (!picture)
			continue;
		// beside the head of the pin: at the top right of the mark, which the view scale has enlarged
		const QRectF mark = picture->sceneBoundingRect();
		entry.pill->setPos(mark.right(), mark.top());
	}
}

StationOverlayItem* NetworkPresenter::stationOverlay(const std::string& station, bool withMark) const {
	for (StationOverlayItem* overlay : std::as_const(m_stationOverlays))
		if (overlay && (!withMark || overlay->pictureItem()) && overlay->stationName().toStdString() == station)
			return overlay;
	return nullptr;
}

void NetworkPresenter::updateStationCounts() {
	struct Total {
		int waiting = 0;
		qreal worst = -1.0;
		PlatformCrowding crowding = PlatformCrowding::Normal;
		QStringList lines;
	};
	std::map<std::string, Total> totals;
	for (const PlatformItem* platform : std::as_const(allPlatforms)) {
		if (!platform || !platform->textIcon || platform->stationId.empty())
			continue;
		// The bars of one platform share its state, so the first bar stands for the platform and the others are left out.
		const auto bars = m_platformsById.find({platform->stationId, platform->platformId});
		if (bars == m_platformsById.end() || bars->second.front() != platform)
			continue;
		Total& total = totals[platform->stationId];
		total.waiting += platform->waiting() + platform->held();
		const qreal fraction = platform->capacity() > 0
			? static_cast<qreal>(platform->waiting() + platform->held()) / platform->capacity()
			: 0.0;
		if (fraction > total.worst) {
			total.worst = fraction;
			total.crowding = platform->crowding();
		}
		total.lines << QStringLiteral("Platform %1: %2").arg(platformShortName(platform->platformId), platform->toolTip().section(QLatin1String(": "), -1));
	}
	for (const auto& stationTotal : totals) {
		const std::string& station = stationTotal.first;
		const Total& total = stationTotal.second;
		auto entry = std::find_if(m_stationCounts.begin(), m_stationCounts.end(),
			[&station](const StationCount& candidate) { return candidate.station == station; });
		if (entry == m_stationCounts.end()) {
			// the first overlay of the station carries the pill
			StationOverlayItem* overlay = stationOverlay(station, false);
			if (!overlay)
				continue;
			StationCount created;
			created.overlay = overlay;
			created.station = station;
			created.pill = new QGraphicsPathItem;
			created.pill->setFlag(QGraphicsItem::ItemIgnoresTransformations);
			created.pill->setPen(Qt::NoPen);
			created.pill->setAcceptedMouseButtons(Qt::NoButton);
			created.pill->setZValue(3.2);
			created.pill->setData(PreviewGraphics::CalloutStation, QString::fromStdString(station));
			created.pill->setVisible(false);
			created.text = new QGraphicsSimpleTextItem(created.pill);
			created.text->setBrush(PassengerItem::ink());
			QFont font;
			font.setPixelSize(11);
			font.setBold(true);
			created.text->setFont(font);
			m_scene->addItem(created.pill);
			m_stationCounts.push_back(created);
			entry = std::prev(m_stationCounts.end());
		}
		entry->waiting = total.waiting;
		entry->pill->setBrush(PassengerItem::crowdingColour(total.crowding));
		entry->pill->setToolTip(total.lines.join(QLatin1Char('\n')));
		const QString label = QString::number(total.waiting);
		if (entry->text->text() != label) {
			entry->text->setText(label);
			constexpr qreal kPadding = 5.0;
			constexpr qreal kHeight = 16.0;
			const QRectF text = entry->text->boundingRect();
			const qreal width = std::max(text.width() + 2 * kPadding, kHeight);
			QPainterPath shape;
			// a little right of the pin, with its top at the top of the pin
			shape.addRoundedRect(QRectF(3.0, 0.0, width, kHeight), kHeight / 2.0, kHeight / 2.0);
			entry->pill->setPath(shape);
			entry->text->setPos(3.0 + (width - text.width()) / 2.0, (kHeight - text.height()) / 2.0);
		}
	}
	refreshStationCounts();
}

void NetworkPresenter::applyPlatformPassengerVisibility(PlatformItem* platform) {
	// A platform without a count belongs to the preview or to a run without passengers.
	if (!platform->textIcon)
		return;
	const bool passengers = platformPassengersVisible();
	const bool figures = paxFiguresVisible();
	platform->setGauge(passengers);
	platform->textIcon->setVisible(passengers && !figures && (platform->waiting() > 0 || platform->held() > 0));
	if (platform->moreIcon)
		platform->moreIcon->setVisible(figures);
	if (platform->heldIcon)
		platform->heldIcon->setVisible(figures);
	for (PassengerItem* icon : std::as_const(platform->passengerIcons))
		icon->setVisible(figures);
}

void NetworkPresenter::measureStationTrackSpacing() {
	std::vector<qreal> smallest;
	for (const StationOverlayItem* overlay : std::as_const(m_stationOverlays)) {
		const auto* mark = overlay ? dynamic_cast<const StationMarkItem*>(overlay->pictureItem()) : nullptr;
		if (!mark)
			continue;
		const QList<QPointF> centres = mark->nodeCentres();
		qreal nearest = std::numeric_limits<qreal>::max();
		for (qsizetype first = 0; first < centres.size(); ++first)
			for (qsizetype second = first + 1; second < centres.size(); ++second) {
				// Squares at one place are one place, not two tracks.
				const qreal distance = QLineF(centres.at(first), centres.at(second)).length();
				if (distance > 1e-6)
					nearest = std::min(nearest, distance);
			}
		if (nearest < std::numeric_limits<qreal>::max())
			smallest.push_back(nearest);
	}
	if (smallest.empty()) {
		m_stationTrackSpacing = track_separation * presentationScale();
		return;
	}
	const auto median = smallest.begin() + static_cast<std::ptrdiff_t>(smallest.size() / 2);
	std::nth_element(smallest.begin(), median, smallest.end());
	m_stationTrackSpacing = *median;
}

QPointF NetworkPresenter::stationArtworkOffset(const TrackPreviewLine& line,
	const std::vector<SceneStationView>& views, const std::string& stationId, const std::string& name) const {
	const QPointF offset = stationDecorationOffset(views, stationId, name);
	if (!line.authoredStationProjection || !(line.levelSpacing > 0.0))
		return offset * presentationScale();
	const qreal scale = stationNamedYOffset(name) != 0.0 ? line.levelSpacing / track_separation : presentationScale();
	return offset * scale - QPointF(0.0, line.displayOffset);
}

void NetworkPresenter::bindStationOverlaySources() {
	if (!m_scene)
		return;
	QList<StationNodeItem*> stationNodes;
	for (QGraphicsItem* item : m_scene->items()) {
		auto* station = qgraphicsitem_cast<StationNodeItem*>(item);
		if (station && station->node)
			stationNodes.append(station);
	}
	QList<QList<StationNodeItem*>> assignments;
	assignments.reserve(m_stationOverlays.size());
	for (int index = 0; index < m_stationOverlays.size(); ++index)
		assignments.append(QList<StationNodeItem*>());
	for (auto* station : stationNodes) {
		const QString stationName = QString::fromStdString(station->node->stationName);
		const QPointF stationCenter = station->sceneBoundingRect().center();
		int nearestIndex = -1;
		qreal nearestDistance = std::numeric_limits<qreal>::max();
		for (int index = 0; index < m_stationOverlays.size(); ++index) {
			const auto* overlay = m_stationOverlays.at(index);
			if (!overlay || overlay->stationName() != stationName)
				continue;
			const QPointF delta = stationCenter - overlay->stableAnchor();
			const qreal distance = delta.x() * delta.x() + delta.y() * delta.y();
			bool nearer = nearestIndex < 0 || distance < nearestDistance;
			if (!nearer && distance == nearestDistance) {
				const QPointF currentAnchor = m_stationOverlays.at(nearestIndex)->stableAnchor();
				const QPointF candidateAnchor = overlay->stableAnchor();
				nearer = candidateAnchor.x() < currentAnchor.x()
					|| (candidateAnchor.x() == currentAnchor.x()
						&& candidateAnchor.y() < currentAnchor.y());
			}
			if (nearer) {
				nearestIndex = index;
				nearestDistance = distance;
			}
		}
		if (nearestIndex >= 0)
			assignments[nearestIndex].append(station);
	}

	for (int index = 0; index < m_stationOverlays.size(); ++index) {
		auto* overlay = m_stationOverlays.at(index);
		if (!overlay)
			continue;
		auto& assigned = assignments[index];
		std::sort(assigned.begin(), assigned.end(), [overlay](const auto* left, const auto* right) {
			const QPointF leftDelta = left->sceneBoundingRect().center() - overlay->stableAnchor();
			const QPointF rightDelta = right->sceneBoundingRect().center() - overlay->stableAnchor();
			const qreal leftDistance = leftDelta.x() * leftDelta.x() + leftDelta.y() * leftDelta.y();
			const qreal rightDistance = rightDelta.x() * rightDelta.x() + rightDelta.y() * rightDelta.y();
			if (leftDistance != rightDistance)
				return leftDistance < rightDistance;
			if (left->track != right->track)
				return left->track < right->track;
			return left->node->ID < right->node->ID;
		});
		QList<StationOverlayItem::SourceIdentity> identities;
		for (const auto* station : assigned)
			identities.append({station->node->ID, station->track});
		overlay->setSourceIdentities(identities);
		// The scene-sized artwork belongs to the real semantic station node.
		// It can be picked at its painted location, not at a stale screen-space
		// collision slot owned by the decorative overlay.
		if (QGraphicsPixmapItem* picture = m_stationPictures.value(overlay, nullptr)) {
			const QPointF scenePosition = picture->scenePos();
			StationNodeItem* target = assigned.isEmpty() ? nullptr : assigned.first();
			picture->setParentItem(target);
			picture->setPos(target ? target->mapFromScene(scenePosition) : scenePosition);
			if (target)
				target->setZValue(StationMarkItem::HostZValue);
			// The mark and its area are placed by the assigned station squares, and the area covers their platform bars.
			QList<QPointF> centres;
			for (const auto* station : assigned)
				centres.append(station->sceneBoundingRect().center());
			overlay->setNodeCentres(centres);
			QList<QPolygonF> bars;
			for (const auto* platform : std::as_const(allPlatforms))
				for (const auto* station : assigned)
					if (platform && platform->node == station->node)
						bars.append(platform->mapToScene(platform->rect()));
			overlay->setPlatformBars(bars);
		}
	}
	measureStationTrackSpacing();
}

void NetworkPresenter::updateStationOverlayDegrees() {
	if (!m_scene)
		return;
	const auto atEndpoint = [](const QPointF& point, const QPointF& endpoint) {
		return QLineF(point, endpoint).length() <= 1e-4;
	};
	const auto segmentDegree = [&](QGraphicsItem* item, const QLineF& line, const QPointF& point) {
		const QPointF first = item->mapToScene(line.p1());
		const QPointF second = item->mapToScene(line.p2());
		return (atEndpoint(point, first) || atEndpoint(point, second)) ? 1 : 0;
	};
	QList<StationNodeItem*> stationNodes;
	QList<QGraphicsItem*> edges;
	for (QGraphicsItem* item : m_scene->items()) {
		if (!item || !item->isVisible())
			continue;
		if (auto* station = qgraphicsitem_cast<StationNodeItem*>(item)) {
			if (station->node)
				stationNodes.append(station);
		} else if (qgraphicsitem_cast<TrackLineItem*>(item)
			|| qgraphicsitem_cast<ConnectionItem*>(item)) {
			edges.append(item);
		}
	}

	for (auto* overlay : std::as_const(m_stationOverlays)) {
		if (!overlay)
			continue;
		int highestDegree = 0;
		bool hasInterchange = false;
		bool hasEndpoint = false;
		for (auto* station : stationNodes) {
			const bool assigned = overlay->hasSourceIdentity()
				? overlay->matchesSourceIdentity(station->node->ID, station->track)
				: QString::fromStdString(station->node->stationName) == overlay->stationName();
			if (!assigned)
				continue;
			const QPointF point = station->sceneBoundingRect().center();
			int degree = 0;
			for (auto* edge : edges) {
				if (auto* track = qgraphicsitem_cast<TrackLineItem*>(edge)) {
					degree += segmentDegree(track, track->line(), point);
					if (auto* virtualArc = dynamic_cast<VirtualArcItem*>(track))
						degree += segmentDegree(virtualArc, virtualArc->secondPaintedLine(), point);
				} else if (auto* connection = qgraphicsitem_cast<ConnectionItem*>(edge)) {
					degree += segmentDegree(connection, connection->line(), point);
				}
			}
			highestDegree = std::max(highestDegree, degree);
			hasInterchange = hasInterchange || degree >= 3;
			hasEndpoint = hasEndpoint || degree == 1;
		}
		overlay->setNetworkDegree(highestDegree, hasInterchange, hasEndpoint);
	}
}

void NetworkPresenter::showRuntime(const SceneModel& sceneModel) {
	if (!m_source)
		return;
	m_runModel = &sceneModel;
	m_previewShown = false;
	// The caller has cleared the scene, which took the mark of an earlier run.
	m_runSectionMark = nullptr;
	m_trackOverlaysByStyle.clear();
	m_activeClosureIds.clear();
	m_selectedClosureOverlay = nullptr;
	m_selectedClosureMarker = nullptr;

	// The layout of this run, which starts from the authored levels and regions of the source. The track levels, the
	// station layouts and the stations of each region are renewed together, so that nothing of an earlier call is left.
	m_regionStations.clear();
	m_trackLevels.clear();
	for (int track = 0; track < m_source->trackCount(); ++track)
		m_trackLevels.push_back(m_source->track(track).graphID);
	m_stationLayouts.assign(static_cast<std::size_t>(m_source->stationCount()), StationLayout());

	// Reuse drawing levels once track spans stop overlapping when the scene has
	// no authored display layout.
	struct TrackSpan {
		int track;
		double begin;
		double end;
	};
	std::vector<TrackSpan> trackSpans;
	for (int track = 0; track < m_source->trackCount(); ++track) {
		const BlockSet& trackSet = m_source->track(track);
		if (trackSet.hasGraphLayout)
			continue;
		if (trackSet.len <= 0) {
			m_trackLevels[static_cast<std::size_t>(track)] = 0;
			continue;
		}
		double begin = std::numeric_limits<double>::max();
		double end = std::numeric_limits<double>::lowest();
		for (int arc = 0; arc < trackSet.len; ++arc) {
			begin = std::min({begin, trackSet.member[arc].startNode.X, trackSet.member[arc].endNode.X});
			end = std::max({end, trackSet.member[arc].startNode.X, trackSet.member[arc].endNode.X});
		}
		trackSpans.push_back({track, begin, end});
	}
	std::sort(trackSpans.begin(), trackSpans.end(), [](const TrackSpan& left, const TrackSpan& right) {
		return left.begin < right.begin || (left.begin == right.begin && left.track < right.track);
	});
	std::vector<double> levelEnds;
	for (const TrackSpan& span : trackSpans) {
		auto available = std::find_if(levelEnds.begin(), levelEnds.end(), [&span](double end) {
			return end < span.begin;
		});
		if (available == levelEnds.end()) {
			m_trackLevels[static_cast<std::size_t>(span.track)] = static_cast<int>(levelEnds.size());
			levelEnds.push_back(span.end);
		} else {
			m_trackLevels[static_cast<std::size_t>(span.track)] = static_cast<int>(std::distance(levelEnds.begin(), available));
			*available = span.end;
		}
	}
	// Use a single fallback region for stations without authored view metadata.
	for (int stationIndex = 0; stationIndex < m_source->stationCount(); ++stationIndex) {
		const Stations& legacyStation = m_source->station(stationIndex);
		StationLayout& layout = m_stationLayouts[static_cast<std::size_t>(stationIndex)];
		layout.regions = legacyStation.regions;
		layout.regionX = legacyStation.regionX;
		if (layout.regions.empty()) {
			layout.regions.push_back(0);
			layout.regionX[0] = legacyStation.X;
		}
	}

	// calculate screen coordinates and shifts for each station (graphical levels)
	calculateStationCoordAndShift();
	const bool hasSharedPreview = !m_cachedTrackPreview.lines.empty();
	const auto sharedStationPoint = [this, &sceneModel, hasSharedPreview](int stationIndex, QPointF& point,
										std::string& nodeId, const TrackPreviewLine*& stationLine) {
		if (!hasSharedPreview || stationIndex < 0
			|| stationIndex >= static_cast<int>(sceneModel.stations.size()))
			return false;
		const auto& modelStation = sceneModel.stations[static_cast<std::size_t>(stationIndex)];
		const auto station = std::find_if(m_cachedTrackPreview.stations.begin(),
			m_cachedTrackPreview.stations.end(), [&modelStation](const TrackPreviewStation& candidate) {
				return (!modelStation.id.empty() && candidate.id == modelStation.id)
					|| (modelStation.id.empty() && candidate.name == modelStation.name);
			});
		if (station == m_cachedTrackPreview.stations.end())
			return false;
		nodeId = station->nodeId;
		for (const auto& line : m_cachedTrackPreview.lines) {
			stationLine = &line;
			if (!station->nodeId.empty()) {
				if (previewPointAtNode(line, station->nodeId,
						static_cast<qreal>(line.displayOffset), point))
					return true;
				continue;
			}
			if (line.points.empty())
				continue;
			const double minX = std::min(line.points.front().rawX, line.points.back().rawX);
			const double maxX = std::max(line.points.front().rawX, line.points.back().rawX);
			if (station->x < minX || station->x > maxX)
				continue;
			if (previewPointAtX(line, station->x,
					static_cast<qreal>(line.displayOffset), point))
				return true;
		}
		stationLine = nullptr;
		return false;
	};

	// draw station icons and print names
	QPointF pt;
	for (int i = 0; i < m_source->stationCount(); i++) {
		const Stations& legacyStation = m_source->station(i);
		const StationLayout& layout = m_stationLayouts[static_cast<std::size_t>(i)];
		// ignore virtual stations (name contains "virtual")
		if (legacyStation.stationName.find("virtual") != std::string::npos) {
			continue;
		}
		QPointF sharedPoint;
		std::string sharedNodeId;
		const TrackPreviewLine* sharedLine = nullptr;
		if (sharedStationPoint(i, sharedPoint, sharedNodeId, sharedLine)) {
			const int platformCount = static_cast<int>(sceneModel.stations[static_cast<std::size_t>(i)].platforms.size());
			paintStationOverlay(sharedPoint,
				stationMarkVisual(sceneModel, sharedNodeId, platformCount),
				legacyStation.stationName, presentationScale(),
				stationArtworkOffset(*sharedLine, sceneModel.stationViews,
					sceneModel.stations[static_cast<std::size_t>(i)].id, legacyStation.stationName),
				platformCount);
			continue;
		}

		// Keep the native graph position as the source anchor when no shared line resolves.
		pt = QPointF(layout.graphX, layout.graphY);
		QPointF averageShift;
		int validRegions = 0;
		for (int region : layout.regions) {
			const double x = regionValue(layout.shiftX, region);
			const double y = regionValue(layout.shiftY, region);
			if (std::isfinite(x) && std::isfinite(y)) {
				averageShift += QPointF(x, y);
				++validRegions;
			}
		}
		if (validRegions > 0)
			averageShift /= validRegions;
		const QPointF decorationOffset = averageShift * (station_name_graphID * track_separation)
			+ QPointF(0.0, stationNamedYOffset(legacyStation.stationName));

		const int platformCount = i < static_cast<int>(sceneModel.stations.size())
			? static_cast<int>(sceneModel.stations[static_cast<std::size_t>(i)].platforms.size())
			: 0;
		paintStationOverlay(pt, classifyStation(platformCount > 0), legacyStation.stationName, 1.0, decorationOffset,
			platformCount);
	}

	// draw connections
	for (int c = 0; c < m_source->connectionCount(); c++) {
		const Connections& connection = m_source->connection(c);
		if (hasSharedPreview && (!cachedTrackLine(connection.idFirstTrackLine) || !cachedTrackLine(connection.idSecondTrackLine)))
			continue;
		// get shifted connections
		const QLineF ends = egtrainPoint2Screen(connection, connection.idFirstTrackLine, connection.idSecondTrackLine, track_separation);
		paintConnection(ends.p1(), ends.p2(), line_width, &connection);
	}

	// draw tracklines
	QPointF pt_prev, pte;
	for (int track = 0; track < m_source->trackCount(); track++) {
		if (hasSharedPreview && !cachedTrackLine(track))
			continue;
		const BlockSet& trackSet = m_source->track(track);
		// a double switch is drawn without its first and last arc and without ordinary node dots
		const bool doubleSwitch = drawnAsDoubleSwitch(sceneModel, trackSet.sceneTrackId);
		// run over all arcs
		for (int i = 0; i < trackSet.len; i++) {
			// get shifted nodes
			pt = egtrainPoint2Screen(trackSet.member[i].startNode, track, track_separation);
			pte = egtrainPoint2Screen(trackSet.member[i].endNode, track, track_separation);

			// draw nodes
			if (i > 0 && !trackSet.member[i - 1].endNode.stationName.empty()) { // station Node (only visible from end nodes [end_node] -> i>1)
				paintStationNode(pt, station_node_size, track, &trackSet.member[i - 1].endNode, false);
				if (hasPlatformBar(trackSet.member[i - 1].endNode.stationName, trackSet.member[i - 1].endNode.stationPlatformId)) {
					paintStationPlatform(pt_prev, pt, pte, station_node_size, &trackSet.member[i - 1].endNode);
				}
			}
			// if it is a double switch then do not paint nodes Copenhagen case
			else if (doubleSwitch || trackSet.numNodes == 4) {
				paintNode(pt, kHiddenNodeSize, track, &trackSet.member[i].startNode);
			} else {
				paintNode(pt, node_size, track, &trackSet.member[i].startNode);
			}

			// draw arcs
			if (i > 0 && !(doubleSwitch && i == 1)) {
				paintArc(pt_prev, pt, line_width, track, &trackSet.member[i - 1]);
			}

			// draw last Arc and last Node - end_node Node needed
			if (i == (trackSet.len - 1)) {
				// draw last Arc
				if (!doubleSwitch)
					paintArc(pt, pte, line_width, track, &trackSet.member[i]);

				// draw last end_node Node
				if (!trackSet.member[i].endNode.stationName.empty()) { // station Node
					paintStationNode(pte, station_node_size, track, &trackSet.member[i].endNode, true);
					if (hasPlatformBar(trackSet.member[i].endNode.stationName, trackSet.member[i].endNode.stationPlatformId)) {
						paintStationPlatform(pt, pte, pte, station_node_size, &trackSet.member[i].endNode);
					}
				} else {
					paintNode(pte, doubleSwitch ? 0 : node_size, track, &trackSet.member[i].endNode);
				}
			}

			pt_prev = pt;
		}
	}

	// draw signalling; the signals name their sections by the labels of the scene of the run
	m_runSections = std::make_unique<SceneSectionInventory>(buildSceneSectionInventory(sceneModel));
	const SceneSectionLabels sectionLabels = sceneSectionLabels(*m_runSections);
	for (int i = 0; i < m_source->sectionCount(); i++) {
		const Section& section = m_source->section(i);
		// draw signal
		if (section.trackLineId != -1) { // compound block sections are not drawn
			if (hasSharedPreview && !cachedTrackLine(section.trackLineId))
				continue;

			// ignore first signal of trackline
			if ((i == 0) || (section.trackLineId != m_source->section(i - 1).trackLineId)) {
				continue;
			}

			// ignore 'virtual' signals (in the middle of double switches)
			if (section.start_node.virtualSignal) {
				continue;
			}

			// draw signals at beggining of block section
			paintSignal(section.start_node.X, node_size, line_width, section.trackLineId, track_separation, i, sectionLabels);
		}
	}

	buildSignalIndex();
	buildTrackIndexes();
}

// draws a Node
void NetworkPresenter::paintNode(QPointF coord, int size, int track, const Node* node) {
	QPen pen = QPen(Qt::lightGray);
	pen.setWidth(0);
	pen.setCosmetic(true);

	// center the station marker on its network coordinate
	const qreal diameter = size * (cachedTrackLine(track) ? presentationScale() : 1.0);
	QRectF rect = QRectF(0, 0, diameter, diameter);
	rect.moveCenter(coord);

	NodeItem* el = new NodeItem(rect);
	el->setPen(pen);
	el->setBrush(Qt::lightGray);

	// add track and Node pointer to ellipse item
	el->track = track;
	el->node = node;

	// add Node to scene
	m_scene->addItem(el);
}

// draws a station Node; its platform id darkens the square only at the end of a line
void NetworkPresenter::paintStationNode(QPointF coord, int size, int track, const Node* node, bool lineEnd) {
	const bool hasPlatform = lineEnd && node && hasPlatformId(node->stationPlatformId);
	StationVisual visual = classifyStation(hasPlatform, node ? node->numConnections : 0);
	QPen pen = QPen(visual.outline);
	pen.setWidth(0);
	pen.setCosmetic(true);

	// draws using rectangle with center on top-left corner (center_x,center_y,width,height)
	const qreal diameter = size * (cachedTrackLine(track) ? presentationScale() : 1.0);
	QRectF rect = QRectF(0, 0, diameter, diameter);
	rect.moveCenter(coord);

	StationNodeItem* el = new StationNodeItem(rect);
	el->setPen(pen);
	el->setBrush(visual.fill);

	// add track and Node pointer to the station item
	el->track = track;
	el->node = node;

	// add station Node to scene
	m_scene->addItem(el);
}

// Adds the white bar of a platform, 5 by 0.9 times size, the side of the square of the station node at node, and puts it
// beside the node with placePlatformBar(), along the track from before through node to after. It is a decoration of the
// stations, which platformBarsVisible() shows.
PlatformItem* NetworkPresenter::addPlatformBar(QPointF before, QPointF node, QPointF after, qreal size) {
	QPen pen = QPen(Qt::white);
	pen.setWidth(0);
	pen.setCosmetic(true);
	// a rectangle centred on the origin of the item, which lies along the track on the upper side of the station Node
	auto* bar = new PlatformItem(QRectF(-2.5 * size, -0.45 * size, 5 * size, 0.9 * size));
	placePlatformBar(bar, before, node, after, size);
	bar->setPen(pen);
	bar->setBrush(Qt::white);
	m_scene->addItem(bar);
	m_stationDecorations.push_back(bar);
	bar->setVisible(platformBarsVisible());
	return bar;
}

// paint platform next to station Node (upper side), along the track from before through coord to after
void NetworkPresenter::paintStationPlatform(QPointF before, QPointF coord, QPointF after, int size, const Node* node) {
	PlatformItem* platformItem = addPlatformBar(before, coord, after, size * presentationScale());
	platformItem->node = node;
	allPlatforms.push_back(platformItem);
	// The counter and the passengers of a platform belong to a run with passengers.
	if (!m_source->passengerGui())
		return;

	// find corresponding station platform
	const StationPlatform* platform = m_source->platform(node->stationName, node->stationPlatformId);

	// platform found
	if (platform) {
		platformItem->stationId = platform->StationID;
		platformItem->platformId = platform->ID;
		platformItem->setData(PreviewGraphics::CalloutStation, QString::fromStdString(platform->StationID));
	}

	const int waiting = platform ? platform->Current_N_Passengers : 0;
	const int held = platform ? platform->Current_N_Held : 0;
	const int capacity = platform ? platform->Max_Passenger_Volume : 0;
	platformItem->setCrowding(waiting, capacity, m_source->platformCrowdingThreshold(), held);
	platformItem->setToolTip(platformCounterText(waiting, capacity, held, 0));
	platformItem->setGauge(m_passengerLayerVisible);

	// The count is level and centred above the bar, whatever the direction of the bar, at one size on the screen.
	auto* textItem = new QGraphicsTextItem(platformGaugeCountText(waiting, held));
	textItem->setDefaultTextColor(Qt::white);
	textItem->setFont(platformCountFont());
	textItem->document()->setDocumentMargin(1.0);
	textItem->setFlag(QGraphicsItem::ItemIgnoresTransformations);
	textItem->setAcceptedMouseButtons(Qt::NoButton);
	textItem->setToolTip(platformItem->toolTip());
	const QRectF bar = platformItem->mapToScene(platformItem->rect()).boundingRect();
	textItem->setPos(QPointF(bar.center().x(), bar.top()));
	centreCountAboveAnchor(textItem);
	textItem->setZValue(3); // draw on top of every item

	// add textItem pointer to rect item
	platformItem->textIcon = textItem;

	// add to scene
	m_scene->addItem(textItem);

	// hide textItem at first
	textItem->setVisible(false);

	m_platformsById[{platformItem->stationId, platformItem->platformId}].push_back(platformItem);
}

// paint train passenger info on top of train
void NetworkPresenter::paintTrainPassengerInfo(TrainItemGroup* trainItem) {
	// The train is selected also while it has no shape, and then shows no passengers.
	trainPaxItem = trainItem;
	QPointF front;
	if (!trainItem || !trainFront(*trainItem, front)) {
		removeTrainPaxInfoIcon();
		return;
	}
	// drawn from the front of the train, where the group is, above it or, at the top edge of the view, below it. A train that
	// holds a connection says for which train it waits.
	QString text = QStringLiteral("%1 of %2 on board").arg(trainItem->currentOnboardPassengers).arg(trainItem->maxOnboardPassengers);
	if (!trainItem->holdText.empty())
		text += QLatin1Char('\n') + QString::fromStdString(trainItem->holdText);
	trainPaxInfoItem = drawCallout(m_scene, trainPaxInfoItem, kTrainPassengersCallout, text, presentationScale(), QRectF(front, front),
		visibleTop(m_view));
	trainPaxInfoItem->setVisible(true);
}

// paint passenger info on top of passenger icon
void NetworkPresenter::paintPassengerInfoIcon(PassengerItem* paxItem, const GuiPassengerState& passenger, bool replayActive) {
	// The run writes "None" for what it does not have.
	const auto known = [](const std::string& value) { return !value.empty() && !isNoneId(value); };
	std::string text = passengerTitle(passenger);
	if (passenger.group == PassengerWait::NoService)
		text += "\nNo train to " + (known(passenger.finalDestination) ? passenger.finalDestination : std::string("its destination"));
	if (passenger.status == "OnPlatform")
		text += known(passenger.waitingPlatform) ? "\nWaiting at " + platformWords(passenger.waitingPlatform) : "\nWaiting";
	else if (passenger.status == "OnBoard")
		text += "\nOn board";
	else if (passenger.status == "None") // outside the network a passenger has an icon only where its journey ended
		text += "\nArrived";
	const std::optional<PassengerJourneyNote> journey = m_passengerJourney ? m_passengerJourney(passenger.id) : std::nullopt;
	const std::string nextTrain = known(passenger.nextTrain) || !journey ? passenger.nextTrain : journey->nextTrain;
	const std::string nextDestination = !passenger.nextDestination.empty() || !journey ? passenger.nextDestination : journey->nextDestination;
	if (known(nextTrain))
		text += "\nNext train: " + nextTrain;
	if (!nextDestination.empty())
		text += "\nNext destination: " + nextDestination;
	if (journey && !journey->lastEvent.empty())
		text += "\nLast: " + journey->lastEvent;
	else if (replayActive && !journey)
		text += "\nJourney not shown in the replay";

	// drawn from the top centre of the icon or, at the top edge of the view, from its bottom centre
	paxIconInfoItem = drawCallout(m_scene, paxIconInfoItem, kPassengerCallout, QString::fromStdString(text), presentationScale(),
		paxItem->sceneBoundingRect(), visibleTop(m_view));
	paxIconInfoItem->setVisible(true);
	paxIconItem = paxItem;
}


// draws an Arc
void NetworkPresenter::paintArc(QPointF start, QPointF end, int penWidth, int track, const Arc* arc) {
	arcDrawing(start, end, penWidth, track, arc);
}

// Arc drawing
void NetworkPresenter::arcDrawing(QPointF start, QPointF end, int penWidth, int track, const Arc* arc) {
	TrackVisual visual = classifyTrackSpeed(arc ? arc->speedLimit : 0.0);
	QPen pen = QPen(visual.color);
	pen.setWidth(std::max(penWidth, visual.width));
	pen.setCosmetic(true);

	// draws a line from start to end with a given line width
	TrackLineItem* line = new TrackLineItem(QLineF(start.x(), start.y(), end.x(), end.y()));
	line->setPen(pen);

	// add track and Arc pointer to line item
	line->track = track;
	line->arc = arc;

	// RIGOS
	allArcs.push_back(line);

	// add item to scene
	m_scene->addItem(line);
}

// draws a connection
void NetworkPresenter::paintConnection(QPointF start, QPointF end, int penWidth, const Connections* connection) {
	// draws a line from start to end with a given line width
	ConnectionItem* line = new ConnectionItem(QLineF(start.x(), start.y(), end.x(), end.y()));
	line->setPen(connectionPen(penWidth));

	// add connection pointer to line item
	line->connection = connection;
	m_connectionsByTracks.emplace(std::make_pair(connection->idFirstTrackLine, connection->idSecondTrackLine), line);

	// add item to scene
	m_scene->addItem(line);
}

// draws trackside signals (X is the beginning of the block section - except for the last signal of each trackline)
void NetworkPresenter::paintSignal(double X, int size, int penWidth, int track, int separation, int sectionIndex,
	const SceneSectionLabels& labels) {
	const Section& section = m_source->section(sectionIndex);
	const TrackPreviewLine* previewLine = cachedTrackLine(track);
	if (!previewLine && !hasTrackGeometry(track))
		return;

	double centerX, centerY, beforeX, beforeY, afterX, afterY;
	egtrainPoint2Screen(X, track, separation, centerX, centerY);
	egtrainPoint2Screen(X - 0.008, track, separation, beforeX, beforeY);
	egtrainPoint2Screen(X + 0.008, track, separation, afterX, afterY);
	QPointF normal;
	if (previewLine) {
		if (!previewSignalNormal(*previewLine, X, normal))
			return;
	} else {
		int stationIdx[2];
		neighbourStations(X, track, stationIdx);
		const StationLayout& station = stationLayout(stationIdx[1]);
		normal = QPointF(regionValue(station.signalDeltaX, m_source->track(track).region),
			regionValue(station.signalDeltaY, m_source->track(track).region));
	}
	const SignalGeometry geometry = signalGeometry(QPointF(centerX, centerY),
		QPointF(beforeX, beforeY), QPointF(afterX, afterY), normal,
		separation * (previewLine ? presentationScale() : 1.0));

	// post/basis
	QPen penPost = QPen(Qt::white);
	penPost.setWidth(penWidth);
	penPost.setCosmetic(true);

	// plate
	const QPen penPlate = signalHeadPen();
	// draws using rectangle with center on top-left corner (center_x,center_y,width,height)
	const qreal diameter = size * (previewLine ? presentationScale() : 1.0);
	QRectF rect = QRectF(0, 0, diameter, diameter);
	rect.moveCenter(QPointF(0.0, 0.0));

	// post #1
	QGraphicsLineItem* post1 = new QGraphicsLineItem(geometry.reversedPost);
	post1->setPen(penPost);

	// plate #1
	SignalItem* plate1 = new SignalItem(rect);
	plate1->setZValue(3);
	plate1->setPos(geometry.reversedHead);
	plate1->setData(kSignalAnchorRole, plate1->pos());
	plate1->setPen(penPlate);
	plate1->setBrush(Qt::green);
	plate1->setAspectCode(180);

	// add trackID, direction and immutable section display fields to signal item
	plate1->trackID = section.trackLineId;
	plate1->X = X;
	plate1->setReversedDirection(true);
	// last signal of trackline
	if (X == section.end_node.X) {
		plate1->sectionAheadId = section.ID;
		plate1->sectionAheadLength = section.length;
		plate1->sectionAheadTrackId = section.trackLineId;
		plate1->setLevelMark(signalMarkOfLevel(section.SignallingLevel), normal);
	}
	// remaining signals
	else {
		if (sectionIndex > 0 && m_source->section(sectionIndex - 1).trackLineId == section.trackLineId) {
			plate1->sectionAheadId = m_source->section(sectionIndex - 1).ID;
			plate1->sectionAheadLength = m_source->section(sectionIndex - 1).length;
			plate1->sectionAheadTrackId = m_source->section(sectionIndex - 1).trackLineId;
			plate1->setLevelMark(signalMarkOfLevel(m_source->section(sectionIndex - 1).SignallingLevel), normal);
		}
		plate1->sectionBehindId = section.ID;
		plate1->sectionBehindLength = section.length;
		plate1->sectionBehindTrackId = section.trackLineId;
	}

	// basis #1, and the opposing direction's post and base
	QGraphicsLineItem* basis1 = new QGraphicsLineItem(geometry.reversedBase);
	basis1->setPen(penPost);
	QGraphicsLineItem* post2 = new QGraphicsLineItem(geometry.forwardPost);
	post2->setPen(penPost);

	SignalItem* plate2 = new SignalItem(rect);
	plate2->setZValue(3);
	plate2->setPos(geometry.forwardHead);
	plate2->setData(kSignalAnchorRole, plate2->pos());
	plate2->setPen(penPlate);
	plate2->setBrush(Qt::green);
	plate2->setAspectCode(180);

	// add trackID, direction and immutable section display fields to signal item
	plate2->trackID = section.trackLineId;
	plate2->X = X;
	plate2->setReversedDirection(false);
	// last signal of trackline
	if (X == section.end_node.X) {
		plate2->sectionBehindId = section.ID;
		plate2->sectionBehindLength = section.length;
		plate2->sectionBehindTrackId = section.trackLineId;
	}
	// remaining signals
	else {
		plate2->sectionAheadId = section.ID;
		plate2->sectionAheadLength = section.length;
		plate2->sectionAheadTrackId = section.trackLineId;
		plate2->setLevelMark(signalMarkOfLevel(section.SignallingLevel), -normal);
		if (sectionIndex > 0 && m_source->section(sectionIndex - 1).trackLineId == section.trackLineId) {
			plate2->sectionBehindId = m_source->section(sectionIndex - 1).ID;
			plate2->sectionBehindLength = m_source->section(sectionIndex - 1).length;
			plate2->sectionBehindTrackId = m_source->section(sectionIndex - 1).trackLineId;
		}
	}

	QGraphicsLineItem* basis2 = new QGraphicsLineItem(geometry.forwardBase);
	basis2->setPen(penPost);

	// The tooltip and the inspector name the track and the sections as the scene does.
	for (SignalItem* plate : {plate1, plate2}) {
		plate->sceneTrackId = m_source->track(track).sceneTrackId;
		if (!plate->sectionAheadId.empty())
			plate->sectionAheadLabel = labels.label(plate->sectionAheadId);
		if (!plate->sectionBehindId.empty())
			plate->sectionBehindLabel = labels.label(plate->sectionBehindId);
		plate->updateToolTip();
	}

	const auto addSignalDecoration = [this, track](QGraphicsItem* item) {
		item->setData(kSignalDecorationRole, true);
		item->setData(kSignalTrackRole, track);
		item->setData(kSignalBaseVisibleRole, true);
		m_scene->addItem(item);
		m_signalDecorations.push_back(item);
		item->setVisible(m_signalLayerVisible);
	};
	addSignalDecoration(post1);
	addSignalDecoration(plate1);
	addSignalDecoration(basis1);
	addSignalDecoration(post2);
	addSignalDecoration(plate2);
	addSignalDecoration(basis2);
	plate1->post = post1;
	plate2->post = post2;
	for (SignalItem* plate : {plate1, plate2})
		showSignalMark(plate);

	// add signals to allSignals list
	allSignals.push_back(plate1);
	allSignals.push_back(plate2);
}

// draws a train
void NetworkPresenter::paintTrain(const GuiTrainState& train, const SceneModel& sceneModel, bool promoted) {
	// The scene in the window is the scene that was run: an edit discards the results.
	QColor serviceColor;
	int red = 0, green = 0, blue = 0;
	if (sceneParseVisualizationColor(sceneServiceVisualizationColor(sceneModel, train.serviceId), &red, &green, &blue))
		serviceColor = QColor(red, green, blue);
	TrainVisual visual = resolveTrainVisual(train.type, train.description, serviceColor);
	QPen pen = QPen(visual.outline);
	pen.setWidthF(3 * presentationScale());

	// create train polygon item list
	QList<TrainBodyItem*>* trainPolygonItemList = new QList<TrainBodyItem*>();

	// create group of polygons
	TrainItemGroup* trainPolygonGroup = new TrainItemGroup();

	// get polygon for each wagon
	for (int wagon = 0; wagon <= train.wagonCount; wagon++) {
		QPolygonF trainPolygon;
		getTrainPolygon(&trainPolygon, wagon, train);

		// train graphical item
		TrainBodyItem* trainItem = new TrainBodyItem(trainPolygon);
		trainItem->setPen(pen);
		trainItem->setBrush(visual.fill);
		trainItem->setOpacity(1);

		trainItem->index = train.index;

		// add to polygon group
		trainPolygonGroup->addToGroup(trainItem);

		// add item to list
		trainPolygonItemList->push_back(trainItem);
	}
	const bool hasVisibleGeometry = std::any_of(trainPolygonItemList->cbegin(),
		trainPolygonItemList->cend(), [](const TrainBodyItem* item) {
			return item && !item->polygon().isEmpty();
		});

	// add train pointer and index to the item
	trainPolygonGroup->index = train.index;
	trainPolygonGroup->trainId = train.id;
	trainPolygonGroup->trainDescription = train.description;
	trainPolygonGroup->trainType = train.type;
	trainPolygonGroup->fillColor = visual.fill;
	trainPolygonGroup->outlineColor = visual.outline;
	trainPolygonGroup->serviceId = train.serviceId;
	trainPolygonGroup->trainLength = train.length;
	trainPolygonGroup->wagonCount = train.wagonCount;
	trainPolygonGroup->currentOnboardPassengers = train.currentOnboardPassengers;
	trainPolygonGroup->maxOnboardPassengers = train.maxOnboardPassengers;
	trainPolygonGroup->holdText = train.holdText;
	trainPolygonGroup->outOfSimulation = train.outOfSimulation;
	trainPolygonGroup->trainPolygonItemList = trainPolygonItemList;

	// add train to scene
	m_scene->addItem(trainPolygonGroup);
	if (m_view)
		trainPolygonGroup->applyViewScale(m_view->transform().m11());
	trainPolygonGroup->setVisible(m_trainLayerVisible && !train.outOfSimulation && hasVisibleGeometry);

	// add train to allTrains list
	allTrains.push_back(trainPolygonGroup);
	m_trainsByIndex.emplace(train.index, trainPolygonGroup);

	TrainBadgeItem* badge = new TrainBadgeItem();
	badge->setIdentifier(QString::fromStdString(guiTrainDisplayIdentifier(train)));
	badge->setTooltipDetails(QString::fromStdString(train.description),
		QString::fromStdString(train.operatingCode), QString::fromStdString(train.type));
	badge->setSpeedText(QString::fromStdString(formatSpeedLabel(train.speedKmh)));
	badge->setSpeedVisible(m_trainSpeedLabelsVisible);
	badge->setLoadText(trainLoadText(train.currentOnboardPassengers, train.maxOnboardPassengers));
	badge->setLoadVisible(m_caseHasPassengers && m_passengerLayerVisible);
	badge->setTrainVisual(visual);
	badge->setReversed(train.reversedDirection);
	badge->setPromoted(promoted);
	badge->setPresentation(TrainBadgeItem::presentationForZoom(
		m_view ? m_view->zoomRatio() : 1.0, promoted));
	m_scene->addItem(badge);
	badge->setVisible(m_trainLayerVisible && !train.outOfSimulation && hasVisibleGeometry);
	QPointF centre;
	badge->setPos(centreOnRoute(train, train.routeAxisPosition, centre) ? centre
																		: trainPolygonGroup->sceneBoundingRect().center());
	m_trainBadges[train.index] = badge;
}

TrainItemGroup* NetworkPresenter::trainGroup(int train) const {
	const auto found = m_trainsByIndex.find(train);
	return found == m_trainsByIndex.end() ? nullptr : found->second;
}

QPointF NetworkPresenter::trainCenter(int train) const {
	const TrainItemGroup* group = trainGroup(train);
	if (!group)
		return QPointF();
	const auto found = m_trainMotions.find(train);
	QPointF centre;
	if (found != m_trainMotions.end() && centreOnRoute(found->second.newest, found->second.drawnHead, centre))
		return centre;
	return group->sceneBoundingRect().center();
}

// The centre of the drawn track under the part of a train on its route, with the route and the length of state and
// its head at head, in metres along the route, each piece weighted by its drawn length (trainCenter()). Returns false
// when the train has no place on its route or the track under it is not drawn.
bool NetworkPresenter::centreOnRoute(const GuiTrainState& state, double head, QPointF& centre) const {
	double start = 0.0;
	double end = 0.0;
	RoutePath path;
	if (!routeExtent(m_source ? m_source->route(state.routeIndex) : nullptr, start, end)
		|| !routePath(state.routeIndex, state.reversedDirection, std::clamp(head - state.length, start, end),
			std::clamp(head, start, end), path))
		return false;
	QPointF sum;
	qreal drawn = 0.0;
	for (std::size_t i = 1; i < path.points.size(); ++i) {
		// Where two sections meet, the path can step from one drawn track to another at a single position. That step
		// is not part of the train.
		if (path.positions[i] <= path.positions[i - 1] + 1e-6)
			continue;
		const qreal length = path.lengths[i] - path.lengths[i - 1];
		sum += (path.points[i - 1] + path.points[i]) * (length / 2.0);
		drawn += length;
	}
	centre = drawn > 0.0 ? sum / drawn : path.points.back();
	return true;
}

// converts geodetic to cartesian coordinates
QPointF NetworkPresenter::Coord2ScreenPoint(double x, double y, double factor) const {
	// width and height are from the map (screen)
	double width = m_view ? m_view->width() : 0.0;
	double height = m_view ? m_view->height() : 0.0;
	double mercN = log(tan((kPi / 4) + (x * kPi / 180 / 2)));

	x = fmod((width * (180 + y) / 360), (width + (width / 2)));

	y = (height / 2) - (width * mercN / (2 * kPi));

	return QPointF(factor * x, factor * y);
}

// get station screen coordinates
// find shift vector for each station/region
// find delta X,Y to place trackside signals
void NetworkPresenter::calculateStationCoordAndShift() {
	const auto stationAt = [this](int index) -> StationLayout& { return m_stationLayouts[static_cast<std::size_t>(index)]; };
	double beta; // angle between first Arc and screen x axis
	double x1, x2, x3;
	double y1, y2, y3;
	QPointF pt;

	// get station screen coordinates
	for (int i = 0; i < m_source->stationCount(); i++) { // need a separate for as the one below accesses positions ahead of i
		const Stations& station = m_source->station(i);
		if (std::fabs(station.latitude) > 1e-12 || std::fabs(station.longitude) > 1e-12) {
			pt = Coord2ScreenPoint(station.latitude, station.longitude, geo_scale);
			stationAt(i).graphX = pt.x();
			stationAt(i).graphY = pt.y();
		} else {
			// Native scenes may intentionally omit legacy geographic metadata.
			stationAt(i).graphX = station.X * 1000.0;
			stationAt(i).graphY = station.Y * 1000.0;
		}
	}

	// find number of regions
	for (int i = 0; i < m_source->stationCount(); i++) {
		for (int j = 0; j < static_cast<int>(stationAt(i).regions.size()); j++) {
			// increase size if needed
			if (static_cast<std::size_t>(stationAt(i).regions[j]) >= m_regionStations.size()) {
				m_regionStations.resize(stationAt(i).regions[j] + 1);
			}
			m_regionStations[stationAt(i).regions[j]].push_back(i);
		}
	}

	// create X-ordered array of stations per region
	for (auto& region : m_regionStations)
		std::sort(region.begin(), region.end(), [this](int a, int b) { return m_source->station(a).X < m_source->station(b).X; });

	// calculate shifts and signal deltas per region
	for (int r = 0; r < static_cast<int>(m_regionStations.size()); r++) {
		if (m_regionStations[r].size() < 2) {
			continue;
		}
		if (m_regionStations[r].size() == 2) {
			int s1 = m_regionStations[r][0];
			int s2 = m_regionStations[r][1];
			x1 = stationAt(s1).graphX;
			y1 = stationAt(s1).graphY;
			x2 = stationAt(s2).graphX;
			y2 = stationAt(s2).graphY;
			beta = atan2(-(y1 - y2), (x1 - x2));
			stationAt(s1).signalDeltaX[r] = sin(beta);
			stationAt(s1).signalDeltaY[r] = cos(beta);
			stationAt(s1).shiftX[r] = cos(kPi / 2 - beta);
			stationAt(s1).shiftY[r] = sin(kPi / 2 - beta);
			stationAt(s2).signalDeltaX[r] = sin(beta);
			stationAt(s2).signalDeltaY[r] = cos(beta);
			stationAt(s2).shiftX[r] = cos(kPi / 2 - beta);
			stationAt(s2).shiftY[r] = sin(kPi / 2 - beta);
			continue;
		}
		for (int i = 0; i < static_cast<int>(m_regionStations[r].size()); i++) {
			if (i == static_cast<int>(m_regionStations[r].size()) - 1) { // special case - last Arc
				// use shifts of previous Arc
				stationAt(m_regionStations[r][i]).shiftX[r] = regionValue(stationAt(m_regionStations[r][i - 1]).shiftX, r);
				stationAt(m_regionStations[r][i]).shiftY[r] = regionValue(stationAt(m_regionStations[r][i - 1]).shiftY, r);

				// special case for signal deltas (need to use next Arc)
				x1 = stationAt(m_regionStations[r][i - 1]).graphX;
				x2 = stationAt(m_regionStations[r][i]).graphX;
				y1 = stationAt(m_regionStations[r][i - 1]).graphY;
				y2 = stationAt(m_regionStations[r][i]).graphY;

				beta = atan2(-(y1 - y2), (x1 - x2));

				// calculate trackside signal deltas
				stationAt(m_regionStations[r][i]).signalDeltaX[r] = sin(beta);
				stationAt(m_regionStations[r][i]).signalDeltaY[r] = cos(beta);
			} else {
				if (i == 0) { // special case - first Arc - do the same as 1st regular case
					x1 = stationAt(m_regionStations[r][i]).graphX;
					x2 = stationAt(m_regionStations[r][i + 1]).graphX;
					x3 = stationAt(m_regionStations[r][i + 2]).graphX;
					y1 = stationAt(m_regionStations[r][i]).graphY;
					y2 = stationAt(m_regionStations[r][i + 1]).graphY;
					y3 = stationAt(m_regionStations[r][i + 2]).graphY;

				} else { // regular case
					x1 = stationAt(m_regionStations[r][i - 1]).graphX;
					x2 = stationAt(m_regionStations[r][i]).graphX;
					x3 = stationAt(m_regionStations[r][i + 1]).graphX;
					y1 = stationAt(m_regionStations[r][i - 1]).graphY;
					y2 = stationAt(m_regionStations[r][i]).graphY;
					y3 = stationAt(m_regionStations[r][i + 1]).graphY;
				}

				beta = atan2(-(y1 - y2), (x1 - x2));

				// calculate trackside signal deltas
				stationAt(m_regionStations[r][i]).signalDeltaX[r] = sin(beta);
				stationAt(m_regionStations[r][i]).signalDeltaY[r] = cos(beta);

				// calculate shifts
				const QPointF shift = bisectorShift(QPointF(x1, y1), QPointF(x2, y2), QPointF(x3, y3));
				stationAt(m_regionStations[r][i]).shiftX[r] = shift.x();
				stationAt(m_regionStations[r][i]).shiftY[r] = shift.y();
			}
		}
	}
}

bool NetworkPresenter::hasTrackGeometry(int track) const {
	if (track < 0 || track >= m_source->trackCount())
		return false;
	const int region = m_source->track(track).region;
	return region >= 0 && region < static_cast<int>(m_regionStations.size()) && m_regionStations[region].size() >= 2;
}


// finds the indexes of the two closest stations given a point
void NetworkPresenter::neighbourStations(double X, int tracklineID, int* stationIdx) const {
	stationIdx[0] = 0;
	stationIdx[1] = 0;
	if (!hasTrackGeometry(tracklineID))
		return;
	const int region = m_source->track(tracklineID).region;
	const std::vector<int>& trackStIdx = m_regionStations[region];
	const auto regionX = [this, region](int index) { return regionValue(stationLayout(index).regionX, region); };

	// find neighbour stations
	// check if value is inside/outside X range of stations
	if (X < regionX(trackStIdx[0])) { // x before first station (interpolation with fisrt two stations)
		stationIdx[0] = trackStIdx[0];
		stationIdx[1] = trackStIdx[1];
	} else if (X >= regionX(trackStIdx[trackStIdx.size() - 1])) { // x >= last station (interpolation with last two stations)
		stationIdx[0] = trackStIdx[trackStIdx.size() - 2];
		stationIdx[1] = trackStIdx[trackStIdx.size() - 1];
	} else { // point inside range of stations (interpolation with two closest stations)
		// find closest stations
		for (int i = 0; i < static_cast<int>(trackStIdx.size()) - 1; i++) {
			if ((X >= regionX(trackStIdx[i])) && (X < regionX(trackStIdx[i + 1]))) { // right side of the interval must be open
				stationIdx[0] = trackStIdx[i];
				stationIdx[1] = trackStIdx[i + 1];
				break;
			}
		}
	}
}

int NetworkPresenter::trackLevel(int track) const {
	if (track >= 0 && track < static_cast<int>(m_trackLevels.size()))
		return m_trackLevels[static_cast<std::size_t>(track)];
	return m_source->track(track).graphID;
}

const NetworkPresenter::StationLayout& NetworkPresenter::stationLayout(int index) const {
	static const StationLayout none;
	if (index < 0 || index >= static_cast<int>(m_stationLayouts.size()))
		return none;
	return m_stationLayouts[static_cast<std::size_t>(index)];
}

// The point at the position X of a track line, shifted to its display level: a linear interpolation of the
// shifted stations on both sides of X in the region of the track line.
QPointF NetworkPresenter::interpolateBetweenStations(int firstIndex, int secondIndex, int region, double X, double level,
	double separation) const {
	const StationLayout& first = stationLayout(firstIndex);
	const StationLayout& second = stationLayout(secondIndex);
	// shifted stations
	const double x1 = first.graphX + regionValue(first.shiftX, region) * level * separation;
	const double x2 = second.graphX + regionValue(second.shiftX, region) * level * separation;
	const double y1 = first.graphY + regionValue(first.shiftY, region) * level * separation;
	const double y2 = second.graphY + regionValue(second.shiftY, region) * level * separation;

	// linear interpolation of geodetic coordinates using known coordinates of closest stations
	const double firstX = regionValue(first.regionX, region);
	const double secondX = regionValue(second.regionX, region);
	return QPointF(x1 + (((X - firstX) / (secondX - firstX)) * (x2 - x1)), y1 + (((X - firstX) / (secondX - firstX)) * (y2 - y1)));
}

// get shifted screen coordinates of a point (given 1D X coordinate)
void NetworkPresenter::egtrainPoint2Screen(double X, int track, double separation, double& graphX, double& graphY) const {
	if (const auto* line = cachedTrackLine(track)) {
		TrackPreviewPoint point;
		if (trackPreviewPointAtX(*line, X, point)) {
			graphX = point.x;
			graphY = point.y + line->displayOffset;
			return;
		}
	}
	if (!hasTrackGeometry(track)) {
		graphX = X * 1000.0;
		graphY = -static_cast<double>(trackLevel(track)) * separation;
		return;
	}
	double graphID = (double)trackLevel(track);

	// find index of closest stations
	int stationIdx[2];
	neighbourStations(X, track, stationIdx);

	const QPointF point = interpolateBetweenStations(stationIdx[0], stationIdx[1], m_source->track(track).region, X, graphID, separation);
	graphX = point.x();
	graphY = point.y();
}

// get shifted screen coordinates of a Node
QPointF NetworkPresenter::egtrainPoint2Screen(const Node& node, int track, double separation) const {
	if (const auto* line = cachedTrackLine(track)) {
		TrackPreviewPoint point;
		if ((!node.sceneNodeId.empty()
				&& trackPreviewPointAtNode(*line, node.sceneNodeId, point))
			|| trackPreviewPointAtX(*line, node.X, point)) {
			return QPointF(point.x, point.y + line->displayOffset);
		}
	}
	if (!hasTrackGeometry(track))
		return QPointF(node.X * 1000.0, node.Y * 1000.0 - static_cast<double>(trackLevel(track)) * separation);
	int stationIdx[2];
	neighbourStations(node.X, track, stationIdx);
	int graphID = trackLevel(track);

	return interpolateBetweenStations(stationIdx[0], stationIdx[1], m_source->track(track).region, node.X, graphID, separation);
}

// get shifted screen coordinates of the two ends of a connection, from the first node to the second
QLineF NetworkPresenter::egtrainPoint2Screen(const Connections& connection, int track1, int track2, double separation) const {
	if (const auto* firstLine = cachedTrackLine(track1)) {
		if (const auto* secondLine = cachedTrackLine(track2)) {
			TrackPreviewPoint first;
			TrackPreviewPoint second;
			const bool hasFirst = (!connection.sceneFirstNodeId.empty()
									  && trackPreviewPointAtNode(*firstLine, connection.sceneFirstNodeId, first))
				|| trackPreviewPointAtX(*firstLine, connection.xFirstNode, first);
			const bool hasSecond = (!connection.sceneSecondNodeId.empty()
									   && trackPreviewPointAtNode(*secondLine, connection.sceneSecondNodeId, second))
				|| trackPreviewPointAtX(*secondLine, connection.xSecondNode, second);
			if (hasFirst && hasSecond)
				return QLineF(first.x, first.y + firstLine->displayOffset, second.x, second.y + secondLine->displayOffset);
		}
	}
	if (!hasTrackGeometry(track1) || !hasTrackGeometry(track2)) {
		return QLineF(connection.xFirstNode * 1000.0, -static_cast<double>(trackLevel(track1)) * separation,
			connection.xSecondNode * 1000.0, -static_cast<double>(trackLevel(track2)) * separation);
	}
	int graphID1 = trackLevel(track1);
	int graphID2 = trackLevel(track2);

	// find index of closest stations
	int stationIdx[2];
	neighbourStations(connection.xFirstNode, track1, stationIdx);
	const QPointF first = interpolateBetweenStations(stationIdx[0], stationIdx[1], m_source->track(track1).region,
		connection.xFirstNode, graphID1, separation);

	// find index of closest stations
	neighbourStations(connection.xSecondNode, track2, stationIdx);
	const QPointF second = interpolateBetweenStations(stationIdx[0], stationIdx[1], m_source->track(track2).region,
		connection.xSecondNode, graphID2, separation);
	return QLineF(first, second);
}

// The ends of the connection of a section derived at a switch, whose id is "<first id>@-<x1>/@<second id>@-<x2>": the
// sections of the two tracks that it joins and the X in kilometres of the connection on each. Returns false for another
// section and when the source lacks one of the two sections. The id is read once and its ends kept in m_switchEnds.
bool NetworkPresenter::switchSectionEnds(const Section& section, const Section*& first, const Section*& second,
	double& firstX, double& secondX) const {
	auto ends = m_switchEnds.find(section.ID);
	if (ends == m_switchEnds.end()) {
		SwitchEnds fresh;
		const std::size_t index1 = section.ID.find("@-");
		const std::size_t index2 = section.ID.find("/@", index1 + 1);
		const std::size_t index3 = section.ID.find("@-", index2 + 1);
		fresh.parsed = index1 != std::string::npos && index2 != std::string::npos && index3 != std::string::npos;
		if (fresh.parsed) {
			fresh.firstX = atof(section.ID.substr(index1 + 2, index2 - index1 - 2).c_str());
			fresh.secondX = atof(section.ID.substr(index3 + 2, std::string::npos).c_str());
			const auto indexOf = [this](const std::string& id) {
				const auto found = m_sectionIndexById.find(id);
				return found == m_sectionIndexById.end() ? -1 : found->second;
			};
			fresh.first = indexOf(section.ID.substr(0, index1 + 1));
			fresh.second = indexOf(section.ID.substr(index2 + 1, index3 - index2));
		}
		ends = m_switchEnds.emplace(section.ID, fresh).first;
	}
	const SwitchEnds& read = ends->second;
	if (!read.parsed)
		return false;
	firstX = read.firstX;
	secondX = read.secondX;
	first = read.first < 0 ? nullptr : &m_source->section(read.first);
	second = read.second < 0 ? nullptr : &m_source->section(read.second);
	return first && second && first != second;
}

// The point of the drawn track at the X in kilometres in a section of a route, where getTrainPolygon() puts the end of
// a wagon there: on the track of a single section, and in a section derived at a switch on the first track up to the
// connection, on the straight line between the ends of the connection, and on the second track after it. Returns false
// where the track of the section is not drawn.
bool NetworkPresenter::sectionPointAt(const Section& section, double x, QPointF& point) const {
	const bool hasPreview = !m_cachedTrackPreview.lines.empty();
	const auto drawn = [this, hasPreview](int track) {
		return cachedTrackLine(track) || (!hasPreview && hasTrackGeometry(track));
	};
	const auto onTrack = [this](int track, double trackX) {
		QPointF at;
		egtrainPoint2Screen(trackX, track, track_separation, at.rx(), at.ry());
		return at;
	};
	if (section.ID.find('/') == std::string::npos) {
		if (!drawn(section.trackLineId))
			return false;
		point = onTrack(section.trackLineId, x);
		return true;
	}
	const Section* first = nullptr;
	const Section* second = nullptr;
	double firstX = 0.0;
	double secondX = 0.0;
	if (!switchSectionEnds(section, first, second, firstX, secondX) || !drawn(first->trackLineId)
		|| !drawn(second->trackLineId))
		return false;
	if (x <= firstX)
		point = onTrack(first->trackLineId, x);
	else if (x >= secondX)
		point = onTrack(second->trackLineId, x);
	else {
		const QPointF start = onTrack(first->trackLineId, firstX);
		point = start + (onTrack(second->trackLineId, secondX) - start) * ((x - firstX) / (secondX - firstX));
	}
	return true;
}

// Adds the X in kilometres of every corner of the drawn track of a section of a route that lies strictly between fromX
// and toX: the points of its line in the preview, or else the nodes of its arcs, and in a section derived at a switch
// the two ends of the connection.
void NetworkPresenter::addSectionCorners(const Section& section, double fromX, double toX, std::vector<double>& xs) const {
	const auto addTrack = [this, &xs](int track, double low, double high) {
		const auto add = [&xs, low, high](double x) {
			if (x > low && x < high)
				xs.push_back(x);
		};
		if (const TrackPreviewLine* line = cachedTrackLine(track)) {
			for (const TrackPreviewPoint& point : line->points)
				add(point.rawX);
		} else if (track >= 0 && track < m_source->trackCount()) {
			const BlockSet& arcs = m_source->track(track);
			for (int i = 0; i < std::min(arcs.len, static_cast<int>(arcs.member.size())); ++i) {
				add(arcs.member[static_cast<std::size_t>(i)].startNode.X);
				add(arcs.member[static_cast<std::size_t>(i)].endNode.X);
			}
		}
	};
	const double low = std::min(fromX, toX);
	const double high = std::max(fromX, toX);
	if (section.ID.find('/') == std::string::npos) {
		addTrack(section.trackLineId, low, high);
		return;
	}
	const Section* first = nullptr;
	const Section* second = nullptr;
	double firstX = 0.0;
	double secondX = 0.0;
	if (!switchSectionEnds(section, first, second, firstX, secondX))
		return;
	addTrack(first->trackLineId, low, std::min(high, firstX));
	addTrack(second->trackLineId, std::max(low, secondX), high);
	for (const double end : {firstX, secondX})
		if (end > low && end < high)
			xs.push_back(end);
}

// The drawn track along a route, run in reverse when reversed, from the position from to the position to, in metres
// along the route, found section by section as getTrainPolygon() finds the ends of the wagons. A position at the end of
// a section has the point of that section and, unless the path ends there, also that of the next one. Returns false
// when to lies before from, and when a position between them is on no section of the route or has no point on the
// canvas.
bool NetworkPresenter::routePath(int routeIndex, bool reversed, double from, double to, RoutePath& path) const {
	const Route* route = m_source ? m_source->route(routeIndex) : nullptr;
	if (!route || to < from)
		return false;
	path.points.clear();
	path.positions.clear();
	path.lengths.clear();
	// The sections of a reversed route run against their X.
	const double sign = reversed ? -1.0 : 1.0;
	const auto add = [this, &path](const Section& section, double position, double x) {
		QPointF point;
		if (!sectionPointAt(section, x, point))
			return false;
		path.lengths.push_back(path.points.empty() ? 0.0 : path.lengths.back() + QLineF(path.points.back(), point).length());
		path.points.push_back(point);
		path.positions.push_back(position);
		return true;
	};
	const int sections = std::min(route->N_Block_Sections, static_cast<int>(route->sequence_of_block_sections.size()));
	for (int h = 0; h < sections; ++h) {
		const Section& section = route->sequence_of_block_sections[static_cast<std::size_t>(h)];
		const double start = section.start_node.X * 1000.0;
		const double end = section.end_node.X * 1000.0;
		if (end < from || start > to)
			continue;
		const double first = std::max(from, start);
		const double last = std::min(to, end);
		// The path begins at from, and the sections of the route follow each other without a gap, up to rounding.
		if (first > (path.positions.empty() ? from : path.positions.back()) + 1e-6)
			return false;
		const auto xAt = [&section, start, sign](double position) {
			return (section.GeoXBegNode + sign * (position - start)) / 1000.0;
		};
		std::vector<double> corners;
		addSectionCorners(section, xAt(first), xAt(last), corners);
		std::sort(corners.begin(), corners.end(), [sign](double a, double b) { return sign > 0.0 ? a < b : a > b; });
		if (!add(section, first, xAt(first)))
			return false;
		for (const double x : corners)
			if (!add(section, start + sign * (x * 1000.0 - section.GeoXBegNode), x))
				return false;
		if (last > first && !add(section, last, xAt(last)))
			return false;
		if (last >= to)
			return true;
	}
	return false;
}

void NetworkPresenter::setClock(Clock clock) {
	m_clock = std::move(clock);
	// What was measured on the old clock means nothing on the new one.
	m_updateIntervals.clear();
	m_lastUpdateMs = -1;
	for (auto& entry : m_trainMotions) {
		entry.second.fromHead = entry.second.newest.routeAxisPosition;
		entry.second.fromMs = entry.second.toMs = entry.second.drawnMs = std::numeric_limits<qint64>::min();
	}
}

qint64 NetworkPresenter::nowMs() const {
	return m_clock ? m_clock() : m_elapsed.elapsed();
}

// Keeps the last intervals between two live updates.
void NetworkPresenter::noteLiveUpdate() {
	const qint64 now = nowMs();
	const qint64 interval = m_lastUpdateMs < 0 ? -1 : now - m_lastUpdateMs;
	m_lastUpdateMs = now;
	if (interval <= 0 || interval > kMaxUpdateIntervalMs)
		return;
	if (m_updateIntervals.size() == kMeasuredIntervals)
		m_updateIntervals.erase(m_updateIntervals.begin());
	m_updateIntervals.push_back(interval);
}

// Several times the longest of the last update intervals but one, so that the next update changes the speed of a glide
// only a little while the intervals vary, and one long gap, after a slow frame, does not make the trains trail far
// behind.
qint64 NetworkPresenter::glideDurationMs() const {
	if (m_updateIntervals.empty())
		return kDefaultGlideMs;
	std::vector<qint64> sorted = m_updateIntervals;
	std::sort(sorted.begin(), sorted.end(), std::greater<>());
	const qint64 longest = sorted[std::min<std::size_t>(1, sorted.size() - 1)];
	return std::clamp<qint64>(std::llround(kGlideFactor * static_cast<double>(longest)), kMinGlideMs, kMaxGlideMs);
}

// The longest move of a train from one update to the next that it glides, in scene units: the larger side of the visible
// scene. Without a view a glide has no limit.
qreal NetworkPresenter::longestGlide() const {
	if (!m_view)
		return std::numeric_limits<qreal>::max();
	const QSizeF visible = m_view->mapToScene(m_view->viewport()->rect()).boundingRect().size();
	return std::max(visible.width(), visible.height());
}

// The middle of the part of a train that is on its route, with its head at head, in metres along the route. It moves
// on without a jump while the train enters its route and while it leaves it.
double NetworkPresenter::middleOnRoute(int routeIndex, double head, double length) const {
	double start = 0.0;
	double end = 0.0;
	if (!routeExtent(m_source ? m_source->route(routeIndex) : nullptr, start, end))
		return head - length / 2.0;
	return (std::clamp(head - length, start, end) + std::clamp(head, start, end)) / 2.0;
}

// The position of the head of a train along its route at the time at: on its way at an even speed from where its glide
// started to the place of its last update, and at that place once the glide has ended.
double NetworkPresenter::glideHead(const TrainMotion& motion, qint64 at) const {
	const double to = motion.newest.routeAxisPosition;
	if (at >= motion.toMs)
		return to;
	if (at <= motion.fromMs)
		return motion.fromHead;
	return motion.fromHead
		+ (to - motion.fromHead) * static_cast<double>(at - motion.fromMs) / static_cast<double>(motion.toMs - motion.fromMs);
}

// Gives a train the state of an update and starts its glide at the time now from drawnHead, where its head is drawn,
// to its new place, over glideMs. A train with no glide stands at the new place.
void NetworkPresenter::startGlide(TrainMotion& motion, const GuiTrainState& state, qint64 now, double drawnHead,
	qint64 glideMs) {
	GuiTrainState& newest = motion.newest;
	newest.routeIndex = state.routeIndex;
	newest.reversedDirection = state.reversedDirection;
	newest.wagonCount = state.wagonCount;
	newest.length = state.length;
	newest.routeAxisPosition = state.routeAxisPosition;
	newest.wagonHeadPositions = state.wagonHeadPositions;
	newest.wagonTailPositions = state.wagonTailPositions;
	motion.fromHead = glideMs > 0 ? drawnHead : state.routeAxisPosition;
	motion.fromMs = now;
	motion.toMs = now + glideMs;
}

// Draws a train with its head at head along its route, from the state of its last update with the head moved there:
// every wagon of that update at its distance from the head along the drawn route (getTrainPolygon()). The badge goes to
// the centre of the train, as trainCenter() finds it, and the callouts to the front of the train. Tells whether a body
// has a shape.
bool NetworkPresenter::drawTrain(TrainItemGroup& trainItem, TrainMotion& motion, double head) {
	const GuiTrainState& newest = motion.newest;
	const GuiTrainState* state = &newest;
	if (head != newest.routeAxisPosition) {
		GuiTrainState& drawn = motion.drawn;
		drawn.routeIndex = newest.routeIndex;
		drawn.reversedDirection = newest.reversedDirection;
		drawn.wagonCount = newest.wagonCount;
		drawn.length = newest.length;
		drawn.routeAxisPosition = head;
		drawn.wagonHeadPositions = newest.wagonHeadPositions;
		drawn.wagonTailPositions = newest.wagonTailPositions;
		state = &drawn;
	}
	motion.drawnHead = head;
	const bool hasVisibleGeometry = getTrainPolygonItemList(trainItem.trainPolygonItemList, *state);
	trainItem.setVisible(m_trainLayerVisible && hasVisibleGeometry);
	if (TrainBadgeItem* badge = m_trainBadges.value(trainItem.index, nullptr)) {
		badge->setVisible(m_trainLayerVisible && hasVisibleGeometry);
		QPointF centre;
		badge->setPos(centreOnRoute(newest, head, centre) ? centre : trainItem.sceneBoundingRect().center());
	}
	moveTrainCallouts(trainItem);
	return hasVisibleGeometry;
}

// Puts the message of a virtual coupling of a train, and the passenger information of the selected train, at the front
// of the train as it is drawn. paintVCouplingMsg() and paintTrainPassengerInfo() draw both from their own origin.
void NetworkPresenter::moveTrainCallouts(const TrainItemGroup& trainItem) {
	QGraphicsItemGroup* message = m_vcMessageItems.value(trainItem.index, nullptr);
	QGraphicsItemGroup* passengers = trainPaxItem == &trainItem ? trainPaxInfoItem : nullptr;
	QPointF front;
	if ((!message && !passengers) || !trainFront(trainItem, front))
		return;
	if (message)
		message->setPos(front);
	if (passengers)
		passengers->setPos(front);
}

void NetworkPresenter::stepTrains() {
	QEGTRAIN_PROFILE_SCOPE("gui/train_motion/step", "gui", "");
	const qint64 at = nowMs();
	// The scene around the visible scene, as far again on every side. The steps do not move a train that is drawn
	// beyond it: the next update draws it where its glide then is, as it draws every train that the last step did not
	// draw, and a step draws it when its glide ends. A train can be drawn further than this margin behind its newest
	// place, so one that glides into the view from beyond it shows there only at the next update, or at a pause only
	// when its glide ends.
	QRectF around;
	if (m_view) {
		const QRectF visible = m_view->mapToScene(m_view->viewport()->rect()).boundingRect();
		const qreal margin = std::max(visible.width(), visible.height());
		around = visible.adjusted(-margin, -margin, margin, margin);
	}
	bool moving = false;
	for (auto& [train, motion] : m_trainMotions) {
		const double head = glideHead(motion, at);
		const bool stops = head == motion.newest.routeAxisPosition;
		moving = moving || !stops;
		motion.drawnMs = std::numeric_limits<qint64>::min();
		TrainItemGroup* trainItem = head == motion.drawnHead ? nullptr : trainGroup(train);
		if (!trainItem)
			continue;
		const bool promoted = m_host->isTrainOverlayPromoted(train);
		if (!stops && !promoted) {
			const QRectF drawn = trainItem->sceneBoundingRect();
			if (!m_trainLayerVisible || (!around.isNull() && !drawn.isEmpty() && !around.intersects(drawn)))
				continue;
		}
		motion.drawnMs = at;
		drawTrain(*trainItem, motion, head);
		if (promoted)
			m_host->trainMoved(train, trainCenter(train));
	}
	if (!moving)
		m_motionTimer.stop();
}

void NetworkPresenter::flushSceneUpdates() {
	// The work of the scene queues more of its own, as its changed() signal and the selection cue that follows it, so it
	// runs in a few rounds.
	for (int round = 0; m_scene && round < 3; ++round)
		QCoreApplication::sendPostedEvents(m_scene, QEvent::MetaCall);
}

bool NetworkPresenter::trainMoving(int train) const {
	const auto found = m_trainMotions.find(train);
	return found != m_trainMotions.end() && found->second.drawnHead != found->second.newest.routeAxisPosition;
}

bool NetworkPresenter::trainsMoving() const {
	return std::any_of(m_trainMotions.begin(), m_trainMotions.end(),
		[](const auto& entry) { return entry.second.drawnHead != entry.second.newest.routeAxisPosition; });
}

// returns the full train shape (list of polygons)
bool NetworkPresenter::getTrainPolygonItemList(QList<TrainBodyItem*>* trainPolygonItemList, const GuiTrainState& train) {
	if (!trainPolygonItemList)
		return false;
	// get the polygon of each wagon
	const int wagons = std::min(train.wagonCount + 1, static_cast<int>(trainPolygonItemList->size()));
	std::vector<QPolygonF>& polygons = m_wagonPolygons;
	polygons.resize(static_cast<std::size_t>(std::max(wagons, 0)));
	bool changed = false;
	bool hasVisibleGeometry = false;
	for (int wagon = 0; wagon < wagons; wagon++) {
		QPolygonF& trainPolygon = polygons[static_cast<std::size_t>(wagon)];
		trainPolygon.clear();
		getTrainPolygon(&trainPolygon, wagon, train);
		changed = changed || trainPolygon != trainPolygonItemList->at(wagon)->polygon();
		hasVisibleGeometry = hasVisibleGeometry || !trainPolygon.isEmpty();
	}
	// A train that stands still keeps its shape, and so does not invalidate the scene.
	if (!changed)
		return hasVisibleGeometry;
	for (TrainBodyItem* body : *trainPolygonItemList) {
		if (!body)
			continue;
		if (auto* group = qgraphicsitem_cast<TrainItemGroup*>(body->parentItem()))
			group->prepareForChildGeometryChange();
		break;
	}
	for (int wagon = 0; wagon < wagons; wagon++)
		trainPolygonItemList->at(wagon)->setPolygon(polygons[static_cast<std::size_t>(wagon)]);
	return hasVisibleGeometry;
}

// The drawn track under the wagon, from its back to its front, stroked at the width of a body (bodyOutline()). The part
// of the wagon that is off its route, as while the train enters it, is left out.
void NetworkPresenter::getTrainPolygon(QPolygonF* trainPolygon, int wagon, const GuiTrainState& train) {
	if (!trainPolygon)
		return;
	trainPolygon->clear();
	double start = 0.0;
	double end = 0.0;
	if (wagon < 0 || wagon > train.wagonCount || wagon >= static_cast<int>(train.wagonHeadPositions.size())
		|| wagon >= static_cast<int>(train.wagonTailPositions.size())
		|| !routeExtent(m_source ? m_source->route(train.routeIndex) : nullptr, start, end))
		return;
	const double wagonLength = train.length / (train.wagonCount + 1);
	const double head = train.routeAxisPosition - wagon * wagonLength;
	const double front = std::clamp(head, start, end);
	const double back = std::clamp(head - wagonLength, start, end);
	RoutePath& path = m_wagonScratch.path;
	if (back >= front || !routePath(train.routeIndex, train.reversedDirection, back, front, path))
		return;
	const bool hasPreview = !m_cachedTrackPreview.lines.empty();
	const qreal half = 0.10 * track_separation * (hasPreview ? presentationScale() : 1.0);
	bodyLine(path.points, path.positions, 1e-3 * half, m_wagonScratch.line);
	bodyOutline(m_wagonScratch.line, half, *trainPolygon);
}

// paint VCoupling notification
void NetworkPresenter::paintVCouplingMsg(TrainItemGroup* trainItem, const std::string& message) {
	if (!trainItem || !trainItem->trainPolygonItemList || trainItem->trainPolygonItemList->isEmpty())
		return;
	TrainBodyItem* headPolygon = trainItem->trainPolygonItemList->at(0);
	if (!headPolygon || headPolygon->polygon().isEmpty())
		return;
	QPointF frontUp = headPolygon->polygon().first();
	QPointF frontDown = headPolygon->polygon().last();

	// The message is drawn from the front of the train, where the group is.
	const QPointF front = headPolygon->mapToScene((frontUp + frontDown) / 2);
	QGraphicsItemGroup*& msgGroup = m_vcMessageItems[trainItem->index];
	msgGroup = drawCallout(m_scene, msgGroup, kVirtualCouplingCallout, QString::fromStdString(message), presentationScale(),
		QRectF(front, front));
	msgGroup->setVisible(true);
}

GuiPassengerState passengerStateIn(const GuiSimulationSnapshot* snapshot, const std::string& id) {
	GuiPassengerState passenger;
	passenger.id = id;
	if (!snapshot)
		return passenger;
	for (const GuiPlatformState& platform : snapshot->platforms) {
		const auto found = std::find_if(platform.passengers.begin(), platform.passengers.end(),
			[&id](const GuiPassengerState& value) { return value.id == id; });
		if (found != platform.passengers.end())
			return *found;
	}
	return passenger;
}

double NetworkPresenter::platformCrowdingThreshold() const {
	return m_source ? m_source->platformCrowdingThreshold() : kDefaultPassengerPlatformCrowdingThreshold;
}

bool NetworkPresenter::passengerGui() const {
	return m_source && m_source->passengerGui();
}

bool NetworkPresenter::paxFiguresVisible() const {
	if (!platformPassengersVisible() || !m_view)
		return false;
	return PassengerItem::FigureHeight * presentationScale() * std::abs(m_view->transform().m11()) >= kFigureMinPixels;
}

void NetworkPresenter::apply(const GuiSimulationSnapshot& snapshot, Playback playback) {
	QEGTRAIN_PROFILE_SCOPE("gui/snapshot_delivery/render_frame", "gui", "gui/snapshot_delivery");

	{
		QEGTRAIN_PROFILE_SCOPE("gui/snapshot_delivery/render_frame/signalling", "gui",
			"gui/snapshot_delivery/render_frame");
		updateSignalling(snapshot);
	}
	updateTrackOverlays(snapshot);
	{
		QEGTRAIN_PROFILE_SCOPE("gui/snapshot_delivery/render_frame/train_position", "gui",
			"gui/snapshot_delivery/render_frame");
		updateTrainPosition(snapshot, snapshot.timestep, playback);
	}

	// pax info
	if (passengerGui()) {
		{
			QEGTRAIN_PROFILE_SCOPE("gui/snapshot_delivery/render_frame/platforms", "gui",
				"gui/snapshot_delivery/render_frame");
			updatePlatforms(snapshot);
		}
		{
			QEGTRAIN_PROFILE_SCOPE("gui/snapshot_delivery/render_frame/passenger_icons", "gui",
				"gui/snapshot_delivery/render_frame");
			updatePaxIconInfo(&snapshot, playback);
		}
		{
			QEGTRAIN_PROFILE_SCOPE("gui/snapshot_delivery/render_frame/train_passenger_info", "gui",
				"gui/snapshot_delivery/render_frame");
			updateTrainPaxInfo();
		}
		updateStationCallouts(snapshot);
	}
	updatePassengerMark();
}

void NetworkPresenter::updateSignalling(const GuiSimulationSnapshot& snapshot) {
	const bool hadFailedMarks = m_failedMarks > 0;
	std::set<const SignalItem*> updated;
	for (const GuiSignalState& signal : snapshot.signalStates)
		updateSignalAspect(signal, updated);
	// A head without a state has no route running through its section in its
	// direction. It has nothing to show, so it must not keep an earlier aspect.
	for (SignalItem* signal : allSignals) {
		if (updated.count(signal))
			continue;
		signal->setAspectCode(kGuiSignalUnavailable);
		setSignalFailed(signal, false);
	}
	if ((m_failedMarks > 0) != hadFailedMarks)
		m_host->legendChanged();
	m_host->signalsApplied();
}

void NetworkPresenter::updateSignalAspect(const GuiSignalState& state, std::set<const SignalItem*>& updated) {
	const auto heads = m_signalsByAheadId.find(state.sectionId);
	if (heads == m_signalsByAheadId.end())
		return;
	for (auto* signal : heads->second) {
		if (signal->reversedDirection != state.reversedDirection)
			continue;
		signal->setAspectCode(guiSignalDisplayCode(state));
		setSignalFailed(signal, state.failed);
		updated.insert(signal);
	}
}

// update the passenger counter and the passenger icons at the platforms
void NetworkPresenter::updatePlatforms(const GuiSimulationSnapshot& snapshot) {
	// A hidden layer shows none of this. The platforms are brought up to date when the layer is shown.
	m_platformsStale = !m_passengerLayerVisible;
	if (m_platformsStale)
		return;

	std::vector<PassengerItem*> restack;
	for (const GuiPlatformState& state : snapshot.platforms) {
		const auto platforms = m_platformsById.find({state.stationId, state.platformId});
		if (platforms == m_platformsById.end())
			continue;
		for (PlatformItem* platform : platforms->second)
			updatePlatform(platform, state, restack);
	}
	stackPassengerIcons(restack);
	updateStationCounts();
}

// The "+N" chip after the figures of a platform, which tells how many passengers have no figure. It exists only while
// there are some. It stands in the place after the shown figures, level and bottom aligned with them.
void NetworkPresenter::updatePlatformMore(PlatformItem* platform, int hidden, int shown, qreal spacing) {
	if (hidden <= 0) {
		delete platform->moreIcon;
		platform->moreIcon = nullptr;
		platform->moreLabel = nullptr;
		return;
	}
	constexpr qreal kChipHeight = 22.0;
	constexpr qreal kChipPadding = 7.0;
	if (!platform->moreIcon) {
		auto* chip = new QGraphicsPathItem;
		chip->setPen(QPen(PassengerItem::troughOutline(), 1.0));
		chip->setBrush(PassengerItem::ink());
		chip->setZValue(3);
		chip->setAcceptedMouseButtons(Qt::NoButton);
		auto* label = new QGraphicsSimpleTextItem(chip);
		label->setBrush(Qt::white);
		QFont font;
		font.setPixelSize(14);
		font.setBold(true);
		label->setFont(font);
		m_scene->addItem(chip);
		platform->moreIcon = chip;
		platform->moreLabel = label;
	}
	QGraphicsPathItem* chip = platform->moreIcon;
	QGraphicsSimpleTextItem* label = platform->moreLabel;
	label->setText(QStringLiteral("+%1").arg(hidden));
	const QRectF text = label->boundingRect();
	const qreal width = std::max(text.width() + 2 * kChipPadding, PassengerItem::FigureWidth);
	QPainterPath shape;
	shape.addRoundedRect(QRectF(0.0, 0.0, width, kChipHeight), 6.0, 6.0);
	chip->setPath(shape);
	label->setPos((width - text.width()) / 2.0, (kChipHeight - text.height()) / 2.0);
	chip->setScale(presentationScale());
	const qreal x = platform->rect().left() + spacing * (shown + 0.5);
	const QPointF stand = figureStandPoint(*platform, x, 4.0 * presentationScale());
	chip->setPos(stand - QPointF(width * presentationScale() / 2.0, kChipHeight * presentationScale()));
	chip->setVisible(paxFiguresVisible());
}

// The "+N held" chip past the end of the platform bar when passengers wait at the entrance while figures show.
void NetworkPresenter::updatePlatformHeld(PlatformItem* platform, int held) {
	if (held <= 0) {
		delete platform->heldIcon;
		platform->heldIcon = nullptr;
		platform->heldLabel = nullptr;
		return;
	}
	constexpr qreal kChipHeight = 22.0;
	constexpr qreal kChipPadding = 7.0;
	if (!platform->heldIcon) {
		auto* chip = new QGraphicsPathItem;
		chip->setPen(QPen(PassengerItem::troughOutline(), 1.0));
		chip->setBrush(PassengerItem::crowdingColour(PlatformCrowding::Over));
		chip->setZValue(3);
		chip->setAcceptedMouseButtons(Qt::NoButton);
		auto* label = new QGraphicsSimpleTextItem(chip);
		label->setBrush(PassengerItem::ink());
		QFont font;
		font.setPixelSize(14);
		font.setBold(true);
		label->setFont(font);
		m_scene->addItem(chip);
		platform->heldIcon = chip;
		platform->heldLabel = label;
	}
	QGraphicsPathItem* chip = platform->heldIcon;
	QGraphicsSimpleTextItem* label = platform->heldLabel;
	label->setText(QStringLiteral("+%1 held").arg(held));
	const QRectF text = label->boundingRect();
	const qreal width = std::max(text.width() + 2 * kChipPadding, PassengerItem::FigureWidth);
	QPainterPath shape;
	shape.addRoundedRect(QRectF(0.0, 0.0, width, kChipHeight), 6.0, 6.0);
	chip->setPath(shape);
	label->setPos((width - text.width()) / 2.0, (kChipHeight - text.height()) / 2.0);
	chip->setScale(presentationScale());
	const QRectF bounds = platform->boundingRect();
	const qreal x = (platform->rect().right() + bounds.right()) / 2.0;
	const QPointF stand = figureStandPoint(*platform, x, 4.0 * presentationScale());
	chip->setPos(stand - QPointF(width * presentationScale() / 2.0, kChipHeight * presentationScale()));
	chip->setVisible(paxFiguresVisible());
}

// The count of a platform, the crowding that its gauge and its figures show, and one figure for each passenger on it that
// the snapshot lists and that fits along the bar. A figure stays for as long as its passenger is on the platform and
// moves when the passengers stand differently. The figures that this adds, or that swap places, are listed in restack.
void NetworkPresenter::updatePlatform(PlatformItem* platform, const GuiPlatformState& state, std::vector<PassengerItem*>& restack) {
	const auto& listed = state.passengers;

	platform->setCrowding(state.passengerCount, state.maxVolume, platformCrowdingThreshold(), state.heldCount);
	const QString tooltip = platformCounterText(state.passengerCount, state.maxVolume, state.heldCount, state.waitingGroups[PassengerWait::NoService]);
	platform->setToolTip(tooltip);
	const QString count = platformGaugeCountText(state.passengerCount, state.heldCount);
	if (platform->textIcon->toPlainText() != count) {
		platform->textIcon->setPlainText(count);
		centreCountAboveAnchor(platform->textIcon);
	}
	platform->textIcon->setToolTip(tooltip);

	// the figures stand level in a row along the long axis of the bar, from its start, as many as fit; a chip takes the
	// place after them when some passengers have no figure
	const QRectF platformRect = platform->rect();
	const qreal spacing = (PassengerItem::FigureWidth + 3.0) * presentationScale();
	const int fit = figuresThatFit(platformRect.width(), spacing);
	const int nListed = static_cast<int>(listed.size());
	const bool chip = state.passengerCount > nListed || nListed > fit;
	const int nPaxIcons = chip ? std::min(nListed, std::max(fit - 1, 0)) : nListed;
	const auto& figures = m_passengerFigures[static_cast<std::size_t>(platform->crowding())];
	const QSizeF figureSize = figures.front().deviceIndependentSize() * presentationScale();
	updatePlatformMore(platform, chip ? std::max(state.passengerCount - nPaxIcons, 1) : 0, nPaxIcons, spacing);
	updatePlatformHeld(platform, state.heldCount);
	applyPlatformPassengerVisibility(platform);

	// the figures stay when they belong to the same passengers in the same order
	QList<PassengerItem*>& icons = platform->passengerIcons;
	bool sameIcons = icons.size() == nPaxIcons;
	for (int i = 0; sameIcons && i < nPaxIcons; ++i)
		sameIcons = icons[i]->passengerId == listed[static_cast<std::size_t>(i)].id;

	// the figures of the passengers that are on the platform, with their place in the list
	std::unordered_multimap<std::string_view, std::pair<PassengerItem*, int>> staying;
	if (!sameIcons)
		for (int i = 0; i < icons.size(); ++i)
			staying.emplace(icons[i]->passengerId, std::make_pair(icons[i], i));

	QList<PassengerItem*> shown;
	shown.reserve(nPaxIcons);
	int previousPlace = -1;
	bool swapped = false;
	const bool visible = paxFiguresVisible();
	for (int i = 0; i < nPaxIcons; ++i) {
		const std::string& paxID = listed[static_cast<std::size_t>(i)].id;
		const QPixmap& look = figures[listed[static_cast<std::size_t>(i)].group];
		const QPointF stand = figureStandPoint(*platform, platformRect.left() + spacing * (i + 0.5), 4.0 * presentationScale());
		const QPointF position = stand - QPointF(figureSize.width() / 2.0, figureSize.height());
		if (sameIcons) {
			icons[i]->setPos(position);
			if (icons[i]->pixmap().cacheKey() != look.cacheKey())
				icons[i]->setPixmap(look);
			continue;
		}

		const auto stays = staying.find(paxID);
		if (stays != staying.end()) {
			PassengerItem* icon = stays->second.first;
			swapped = swapped || stays->second.second < previousPlace;
			previousPlace = stays->second.second;
			staying.erase(stays);
			icon->setPos(position);
			if (icon->pixmap().cacheKey() != look.cacheKey())
				icon->setPixmap(look);
			shown.push_back(icon);
			continue;
		}

		auto* item = new PassengerItem(look);
		item->setScale(presentationScale());
		item->setPos(position);
		item->setTransformationMode(Qt::SmoothTransformation);
		item->passengerId = paxID;
		item->setToolTip(QString::fromStdString(passengerTitle(listed[static_cast<std::size_t>(i)])));
		item->setVisible(visible);
		m_scene->addItem(item);
		shown.push_back(item);
		restack.push_back(item);
	}
	if (sameIcons)
		return;

	// the passengers that left take their figures with them, and with them the selection of the figure
	for (const auto& departed : staying) {
		if (departed.second.first == paxIconItem)
			paxIconItem = nullptr;
		delete departed.second.first;
	}
	if (swapped)
		restack.insert(restack.end(), shown.cbegin(), shown.cend());
	icons = std::move(shown);
}

// New icons are on top of the scene. The icons of the platforms are stacked in the order of the platforms and then of
// the passengers, the way a rebuild of all of them would stack them, so that icons that overlap look the same.
void NetworkPresenter::stackPassengerIcons(const std::vector<PassengerItem*>& restack) {
	if (restack.empty())
		return;
	const std::unordered_set<const PassengerItem*> moved(restack.cbegin(), restack.cend());
	PassengerItem* above = nullptr;
	for (auto platform = allPlatforms.size() - 1; platform >= 0; --platform) {
		const QList<PassengerItem*>& icons = allPlatforms[platform]->passengerIcons;
		for (auto i = icons.size() - 1; i >= 0; --i) {
			if (above && moved.count(icons[i]))
				icons[i]->stackBefore(above);
			above = icons[i];
		}
	}
}

// update the passenger counter of the selected train
void NetworkPresenter::updateTrainPaxInfo() {
	if (!m_passengerLayerVisible) {
		if (trainPaxInfoItem)
			trainPaxInfoItem->setVisible(false);
		return;
	}
	if (trainPaxInfoItem)
		paintTrainPassengerInfo(trainPaxItem);
}

// update the passenger info of the selected passenger icon
void NetworkPresenter::updatePaxIconInfo(const GuiSimulationSnapshot* snapshot, Playback playback) {
	if (!m_passengerLayerVisible) {
		if (paxIconInfoItem)
			paxIconInfoItem->setVisible(false);
		return;
	}
	if (m_platformsStale && snapshot)
		updatePlatforms(*snapshot);
	if (!paxIconInfoItem)
		return;
	// the details go with the icon of the passenger, and with the passenger when it left
	if (!paxIconItem) {
		removePaxInfoIcon();
		return;
	}
	paintPassengerInfoIcon(paxIconItem, passengerStateIn(snapshot, paxIconItem->passengerId), playback == Playback::Replay);
	paxIconInfoItem->setVisible(paxFiguresVisible());
}

StationCalloutItem* NetworkPresenter::stationCallout(const QString& stationName) const {
	const std::string station = stationName.toStdString();
	for (const StationCallout& callout : m_stationCallouts)
		if (callout.station == station && callout.item && callout.item->isVisible())
			return callout.item;
	return nullptr;
}

void NetworkPresenter::openStationCallout(const QString& stationName, const GuiSimulationSnapshot* snapshot) {
	if (!m_scene || !snapshot || !passengerGui() || !m_passengerLayerVisible)
		return;
	const std::string station = stationName.toStdString();
	if (!stationOverlay(station, true))
		return;
	auto found = std::find_if(m_stationCallouts.begin(), m_stationCallouts.end(), [&station](const StationCallout& callout) { return callout.station == station; });
	if (found == m_stationCallouts.end()) {
		auto* item = new StationCalloutItem;
		item->onClose = [this, stationName] { closeStationCallout(stationName); };
		if (m_stationPassengerList)
			item->onListPassengers = [this, station] { m_stationPassengerList(station); };
		m_scene->addItem(item);
		m_stationCallouts.push_back({station, item});
		found = std::prev(m_stationCallouts.end());
	}
	const bool wasVisible = found->item->isVisible();
	found->item->setContent(stationCalloutContent(station, *snapshot));
	if (!wasVisible)
		found->item->setScrollOffset(0.0);
	found->item->setVisible(true);
	placeStationCallouts();
}

void NetworkPresenter::closeStationCallout(const QString& stationName) {
	const std::string station = stationName.toStdString();
	for (StationCallout& callout : m_stationCallouts)
		if (callout.station == station && callout.item)
			callout.item->setVisible(false);
}

void NetworkPresenter::closeStationCallouts() {
	for (StationCallout& callout : m_stationCallouts)
		if (callout.item)
			callout.item->setVisible(false);
}

void NetworkPresenter::updateStationCallouts(const GuiSimulationSnapshot& snapshot) {
	bool any = false;
	for (const StationCallout& callout : m_stationCallouts) {
		if (!callout.item || !callout.item->isVisible())
			continue;
		callout.item->setContent(stationCalloutContent(callout.station, snapshot));
		any = true;
	}
	if (any)
		placeStationCallouts();
}

void NetworkPresenter::placeStationCallouts() {
	for (const StationCallout& callout : m_stationCallouts) {
		if (!callout.item || !callout.item->isVisible())
			continue;
		// the first overlay of the station that has a mark carries the card, as it carries the count
		const StationOverlayItem* overlay = stationOverlay(callout.station, true);
		if (!overlay)
			continue;
		const QGraphicsPixmapItem* picture = overlay->pictureItem();
		// beside the mark, and in the near look beside the platform bars of the station, which the card must not cover
		QRectF mark = picture->sceneBoundingRect();
		const QPointF centre = mark.center();
		if (m_stationNearLook)
			for (const PlatformItem* platform : std::as_const(allPlatforms))
				if (platform && platform->isVisible() && platform->stationId == callout.station)
					mark = mark.united(platform->sceneBoundingRect());
		const QPointF top(centre.x(), mark.top());
		if (m_view && m_view->viewport()->height() > 0) {
			constexpr qreal kMargin = 8.0;
			const qreal viewHeight = m_view->viewport()->height();
			const qreal topY = m_view->mapFromScene(top).y();
			const qreal bottomY = m_view->mapFromScene(QPointF(centre.x(), mark.bottom())).y();
			const qreal spaceAbove = topY - StationCalloutItem::Gap - kMargin;
			const qreal spaceBelow = viewHeight - bottomY - StationCalloutItem::Gap - kMargin;
			const qreal fullHeight = callout.item->fullHeight();
			// Above the mark when the full card fits there; otherwise below when it fits there, or on the side with more room.
			const bool below = fullHeight > spaceAbove && (fullHeight <= spaceBelow || spaceBelow > spaceAbove);
			const qreal room = below ? spaceBelow : spaceAbove;
			const qreal maxHeight = std::min(room, viewHeight - 2.0 * kMargin);
			// one unit of the card is one pixel of the view
			callout.item->setMaxHeight(std::max<qreal>(1.0, maxHeight));
			callout.item->setPixelScale(std::abs(m_view->transform().m11()));
			callout.item->setBelow(below);
			callout.item->setPos(below ? QPointF(centre.x(), mark.bottom()) : top);
			// sideways into the view, the pointer staying at the station
			const qreal half = StationCalloutItem::CardWidth / 2.0;
			const qreal at = m_view->mapFromScene(centre).x();
			const qreal low = kMargin + half - at;
			const qreal high = m_view->viewport()->width() - kMargin - half - at;
			callout.item->setShift(low > high ? low : std::clamp(0.0, low, high));
		} else {
			callout.item->setMaxHeight(0.0);
			callout.item->setPixelScale(m_view ? std::abs(m_view->transform().m11()) : 1.0);
			callout.item->setBelow(false);
			callout.item->setPos(top);
		}
	}
}

void NetworkPresenter::removeTrainPaxInfoIcon() {
	if (trainPaxInfoItem) {
		m_scene->removeItem(trainPaxInfoItem);
		delete trainPaxInfoItem;
		trainPaxInfoItem = nullptr;
	}
}

void NetworkPresenter::removePaxInfoIcon() {
	if (paxIconInfoItem) {
		m_scene->removeItem(paxIconInfoItem);
		delete paxIconInfoItem;
		paxIconInfoItem = nullptr;
		if (m_passengerJourneyClosed)
			m_passengerJourneyClosed();
	}
}

// Adds what is drawn of a track line from one X in kilometres to a larger one to what the trains occupy, arc by arc.
void NetworkPresenter::addOccupiedLine(int track, double fromX, double toX, OccupiedTrack& occupied) const {
	// The first arc is the last one that starts at fromX or before it.
	auto found = m_arcsByStart.upper_bound({track, fromX});
	if (found != m_arcsByStart.begin() && std::prev(found)->first.first == track)
		--found;
	for (; found != m_arcsByStart.end() && found->first.first == track && found->first.second < toX; ++found) {
		TrackLineItem* const item = found->second;
		const double start = item->arc->startNode.X;
		const double end = item->arc->endNode.X;
		const double low = fromX <= start + kSamePlaceKm ? start : fromX;
		const double high = toX >= end - kSamePlaceKm ? end : toX;
		if (high - low <= kSamePlaceKm)
			continue;
		qreal from = (low - start) / (end - start);
		qreal to = (high - start) / (end - start);
		// The new part takes in the parts that it meets.
		auto& parts = occupied.parts[item];
		const auto first = std::find_if(parts.begin(), parts.end(), [from](const auto& part) { return part.second >= from; });
		auto last = first;
		for (; last != parts.end() && last->first <= to; ++last) {
			from = std::min(from, last->first);
			to = std::max(to, last->second);
		}
		parts.emplace(parts.erase(first, last), from, to);
	}
}

// Adds every section of the route of a train from the one under its rear to the one under its head to what the trains
// occupy: the track of the section from its start to its end, and in a section derived at a switch the first track up to
// the connection, the connection and the second track after it.
void NetworkPresenter::addOccupiedSections(const GuiTrainState& train, OccupiedTrack& occupied) const {
	const Route* route = m_source ? m_source->route(train.routeIndex) : nullptr;
	if (!route)
		return;
	const double head = train.routeAxisPosition;
	const double rear = head - train.length;
	const auto end = route->sequence_of_block_sections.end();
	// The sections of a route follow each other, so the first one that ends after the rear is found by bisection.
	auto section = std::partition_point(route->sequence_of_block_sections.begin(), end,
		[rear](const Section& behind) { return behind.end_node.X * 1000 <= rear; });
	for (; section != end && section->start_node.X * 1000 <= head; ++section) {
		// The sections of a reversed route run against their X.
		const double low = std::min(section->GeoXBegNode, section->GeoXEndNode) / 1000.0;
		const double high = std::max(section->GeoXBegNode, section->GeoXEndNode) / 1000.0;
		if (section->ID.find('/') == std::string::npos) {
			addOccupiedLine(section->trackLineId, low, high, occupied);
			continue;
		}
		const Section* first = nullptr;
		const Section* second = nullptr;
		double firstX = 0.0;
		double secondX = 0.0;
		if (!switchSectionEnds(*section, first, second, firstX, secondX))
			continue;
		addOccupiedLine(first->trackLineId, low, std::min(high, firstX), occupied);
		addOccupiedLine(second->trackLineId, std::max(low, secondX), high, occupied);
		const auto connections = m_connectionsByTracks.equal_range({first->trackLineId, second->trackLineId});
		for (auto found = connections.first; found != connections.second; ++found)
			if (std::fabs(found->second->connection->xFirstNode - firstX) <= kSamePlaceKm
				&& std::fabs(found->second->connection->xSecondNode - secondX) <= kSamePlaceKm)
				occupied.connections.insert(found->second);
	}
}

// Shows the prepared and blocked sections and the track that the trains in the network occupy on the track lines and the
// connections. Occupied track is red also when its section is blocked. A line that shows what it is to show is not touched,
// so a step that changes nothing repaints none.
void NetworkPresenter::showTrackStates(const GuiSimulationSnapshot& snapshot, int t) {
	// The state that each track line is to show, apart from free. The state with the highest priority wins.
	std::map<TrackLineItem*, TrackOperationalState> states;
	const auto requireState = [&states](TrackLineItem* track, TrackOperationalState state) {
		if (!track)
			return;
		const auto entry = states.emplace(track, state);
		if (!entry.second && trackStatePriority(state) > trackStatePriority(entry.first->second))
			entry.first->second = state;
	};
	const auto requireSectionState = [this, &requireState](const GuiSectionState& section, TrackOperationalState state) {
		const auto tracks = m_tracksBySectionId.find(section.sectionId);
		if (tracks == m_tracksBySectionId.end())
			return;
		for (TrackLineItem* track : tracks->second)
			requireState(track, state);
	};
	for (const GuiSectionState& section : snapshot.sectionStates) {
		if (section.prepared)
			requireSectionState(section, TrackOperationalState::Prepared);
		if (section.blocked)
			requireSectionState(section, TrackOperationalState::Blocked);
	}
	OccupiedTrack occupied;
	for (const GuiTrainState& train : snapshot.trains)
		if (train.entered && guiReplayTrainHasPosition(train, t))
			addOccupiedSections(train, occupied);
	for (const auto& entry : occupied.parts)
		requireState(entry.first, TrackOperationalState::Occupied);

	for (auto active = m_activeTrackItems.begin(); active != m_activeTrackItems.end();) {
		if (*active && states.count(*active)) {
			++active;
			continue;
		}
		if (*active)
			(*active)->setOperationalState(TrackOperationalState::Free);
		active = m_activeTrackItems.erase(active);
	}
	for (const auto& [track, state] : states) {
		track->setOperationalState(state, std::move(occupied.parts[track]));
		m_activeTrackItems.insert(track);
	}
	for (ConnectionItem* connection : m_occupiedConnections)
		connection->setOccupied(occupied.connections.count(connection) > 0);
	for (ConnectionItem* connection : occupied.connections)
		connection->setOccupied(true);
	m_occupiedConnections = std::move(occupied.connections);
}

void NetworkPresenter::clearOperationalTrackStates() {
	for (auto* track : m_activeTrackItems)
		if (track)
			track->setOperationalState(TrackOperationalState::Free);
	m_activeTrackItems.clear();
	for (ConnectionItem* connection : m_occupiedConnections)
		connection->setOccupied(false);
	m_occupiedConnections.clear();
}

void NetworkPresenter::stopTrainAnimation(int train) {
	m_trainMotions.erase(train);
}

void NetworkPresenter::setReplayGlideMs(qint64 ms) {
	m_replayGlideMs = std::max<qint64>(ms, 0);
}

void NetworkPresenter::stopTrainAnimations() {
	m_motionTimer.stop();
	m_trainMotions.clear();
}

// updates train positions given a specific timestep
void NetworkPresenter::updateTrainPosition(const GuiSimulationSnapshot& snapshot, int t, Playback playback) {
	const bool replay = playback == Playback::Replay;
	const qint64 now = nowMs();
	if (!replay)
		noteLiveUpdate();
	bool legendNeedsUpdate = false;
	// The camera was given the position of the followed train in this update.
	bool followedTrainMoved = false;
	for (auto* group : m_vcMessageItems)
		if (group)
			group->setVisible(false);
	// update every train
	showTrackStates(snapshot, t);
	for (const GuiTrainState& state : snapshot.trains) {
		const int train = state.index;
		m_host->trainWillUpdate(train);
		// check if train item exists
		TrainItemGroup* trainItem = trainGroup(train);

		// trainItem found
		if (trainItem) {
			trainItem->outOfSimulation = state.outOfSimulation;
			trainItem->currentOnboardPassengers = state.currentOnboardPassengers;
			trainItem->maxOnboardPassengers = state.maxOnboardPassengers;
			trainItem->holdText = state.holdText;
			const bool hasPosition = guiReplayTrainHasPosition(state, t);
			trainItem->setVisible(m_trainLayerVisible && (replay ? hasPosition : !state.outOfSimulation));
			if (replay && !hasPosition && m_trainBadges.contains(train))
				m_trainBadges[train]->hide();
			// update train position
			if (!state.outOfSimulation && (!replay || hasPosition)) {
				// A live train, and a replay train while Play glides, goes on from where it is drawn now, unless it was
				// placed otherwise, has another route, direction or shape, runs backwards, or has jumped further than
				// the visible view since the last update.
				const auto found = m_trainMotions.find(train);
				const TrainMotion* last = found == m_trainMotions.end() ? nullptr : &found->second;
				bool moves = (!replay || m_replayGlideMs > 0) && last && last->newest.routeIndex == state.routeIndex
					&& last->newest.reversedDirection == state.reversedDirection && last->newest.wagonCount == state.wagonCount
					&& last->newest.length == state.length && state.routeAxisPosition >= last->newest.routeAxisPosition - 1e-6;
				if (moves) {
					RoutePath path;
					moves = routePath(state.routeIndex, state.reversedDirection,
								middleOnRoute(state.routeIndex, last->newest.routeAxisPosition, state.length),
								middleOnRoute(state.routeIndex, state.routeAxisPosition, state.length), path)
						&& path.lengths.back() <= longestGlide();
				}
				// A train on its way that the last step drew, with no update since, stays where it is drawn, and its new
				// glide starts there at the time of that step, so that only the steps move it on screen and each step
				// moves it as far as the time since the step before. Any other train that goes on, as one that stands
				// or one that the last step did not draw, because it was far from the view or because no step ran
				// since the last update, goes on from where its glide is now.
				const bool held = moves && last->drawnHead != last->newest.routeAxisPosition
					&& last->drawnMs != std::numeric_limits<qint64>::min();
				const qint64 from = held ? last->drawnMs : now;
				double drawnHead = moves ? glideHead(*last, now) : state.routeAxisPosition;
				if (held)
					drawnHead = last->drawnHead;
				TrainMotion& motion = m_trainMotions[train];
				// An update that leaves the train at its place keeps the glide that runs, so that a train that stops
				// reaches its place when that glide ends and then stands still.
				if (moves && state.routeAxisPosition == motion.newest.routeAxisPosition)
					startGlide(motion, state, motion.fromMs, motion.fromHead, motion.toMs - motion.fromMs);
				else
					startGlide(motion, state, from, drawnHead, moves ? (replay ? m_replayGlideMs : glideDurationMs()) : 0);
				motion.drawnMs = std::numeric_limits<qint64>::min();
				const bool hasVisibleGeometry = drawTrain(*trainItem, motion, drawnHead);
				checkVCouplingMsg(trainItem, state, snapshot, t);
				if (TrainBadgeItem* badge = m_trainBadges.value(train, nullptr)) {
					badge->setIdentifier(QString::fromStdString(guiTrainDisplayIdentifier(state)));
					badge->setTooltipDetails(QString::fromStdString(state.description),
						QString::fromStdString(state.operatingCode), QString::fromStdString(state.type));
					badge->setSpeedText(QString::fromStdString(formatSpeedLabel(state.speedKmh)));
					badge->setSpeedVisible(m_trainSpeedLabelsVisible);
					badge->setLoadText(trainLoadText(state.currentOnboardPassengers, state.maxOnboardPassengers));
					badge->setLoadVisible(m_caseHasPassengers && m_passengerLayerVisible);
					badge->setReversed(state.reversedDirection);
					const bool promoted = m_host->isTrainOverlayPromoted(train);
					badge->setPromoted(promoted);
					badge->setPresentation(TrainBadgeItem::presentationForZoom(
						m_view ? m_view->zoomRatio() : 1.0, promoted));
					badge->setVisible(m_trainLayerVisible && hasVisibleGeometry);
				}
				if (m_host->trainPlaced(train, trainCenter(train)))
					followedTrainMoved = true;
			}
			// hide train whose simulation is finished
			else {
				stopTrainAnimation(train);
				trainItem->hide();
				if (m_trainBadges.contains(train))
					m_trainBadges[train]->setVisible(false);
				m_host->trainHidden(train);
			}
		}
		// new train starting; >= not == because the frame throttle may drop
		// the exact departure frame, and the recorded trajectory (not the live
		// train state) is what says whether the train is on the network at t
		else if (m_runModel
			&& (replay ? guiReplayTrainHasPosition(state, t)
					   : t >= state.departureTime && state.routeAxisPosition != -9999)) {
			const bool firstTrain = allTrains.isEmpty();
			paintTrain(state, *m_runModel, m_host->isTrainOverlayPromoted(state.index));
			// The next update moves the train on from here.
			TrainMotion& motion = m_trainMotions[train];
			startGlide(motion, state, now, state.routeAxisPosition, 0);
			motion.drawnHead = state.routeAxisPosition;
			legendNeedsUpdate = true;
			if (m_host->trainAdded(train, firstTrain && !replay))
				followedTrainMoved = true;
		}
	}
	if ((!replay || m_replayGlideMs > 0) && trainsMoving() && !m_motionTimer.isActive())
		m_motionTimer.start();
	m_host->trainsApplied(legendNeedsUpdate, followedTrainMoved);
}

// manage VCoupling notifications
void NetworkPresenter::checkVCouplingMsg(TrainItemGroup* trainItem, const GuiTrainState& train,
	const GuiSimulationSnapshot& snapshot, int t) {
	for (auto it = snapshot.virtualCouplingMessages.rbegin(); it != snapshot.virtualCouplingMessages.rend(); ++it) {
		if (it->trainDescription == train.description && t >= it->timestep && t <= it->timestep + kVirtualCouplingMessageSeconds) {
			paintVCouplingMsg(trainItem, it->message);
			break;
		}
	}
}

void NetworkPresenter::buildSignalIndex() {
	m_signalsByAheadId.clear();
	for (auto* signal : allSignals) {
		if (!signal->sectionAheadId.empty()) {
			m_signalsByAheadId[signal->sectionAheadId].push_back(signal);
		}
	}
}

void NetworkPresenter::buildTrackIndexes() {
	m_tracksBySectionId.clear();
	m_sectionIndexById.clear();
	m_switchEnds.clear();
	m_arcsByStart.clear();

	const auto sameArc = [](const Arc& left, const Arc& right) {
		return (left.ID == right.ID && left.startNode.X == right.startNode.X && left.endNode.X == right.endNode.X)
			|| (left.startNode.X == right.startNode.X && left.endNode.X == right.endNode.X
				&& left.length == right.length);
	};
	// The same arcs have the same X at both ends, so a section arc is compared only with the arcs with its ends, in the
	// order of allArcs. An end at NaN is equal to none.
	const auto hasEnds = [](const Arc& arc) { return !std::isnan(arc.startNode.X) && !std::isnan(arc.endNode.X); };
	std::map<std::pair<double, double>, std::vector<TrackLineItem*>> arcsByEnds;
	for (auto* item : allArcs) {
		if (!item || !item->arc || !hasEnds(*item->arc))
			continue;
		arcsByEnds[{item->arc->startNode.X, item->arc->endNode.X}].push_back(item);
		m_arcsByStart[{item->track, item->arc->startNode.X}] = item;
	}
	for (int sectionIndex = 0; sectionIndex < m_source->sectionCount(); ++sectionIndex) {
		const Section& section = m_source->section(sectionIndex);
		if (section.ID.empty())
			continue;
		// the last section with the id
		m_sectionIndexById[section.ID] = sectionIndex;
		const int arcCount = std::min(section.total_arcs, static_cast<int>(section.arcs_in_signalling_block_section.size()));
		auto& tracks = m_tracksBySectionId[section.ID];
		for (int arcIndex = 0; arcIndex < arcCount; ++arcIndex) {
			const Arc& sectionArc = section.arcs_in_signalling_block_section[arcIndex];
			const auto candidates = hasEnds(sectionArc) ? arcsByEnds.find({sectionArc.startNode.X, sectionArc.endNode.X})
														: arcsByEnds.end();
			if (candidates == arcsByEnds.end())
				continue;
			for (auto* item : candidates->second) {
				if (!sameArc(*item->arc, sectionArc))
					continue;
				const bool trackMatches = section.trackLineId < 0
					|| item->track == section.trackLineId
					|| item->track == section.FirstConnectedTrackLineID
					|| item->track == section.SecondConnectedTrackLineID;
				if (!trackMatches || std::find(tracks.begin(), tracks.end(), item) != tracks.end())
					continue;
				tracks.push_back(item);
			}
		}
		if (tracks.empty())
			m_tracksBySectionId.erase(section.ID);
	}
}

// The pen of a connection, shared by the preview before Run and a run.
QPen connectionPen(int width) {
	QPen pen(Qt::white);
	pen.setWidth(width);
	pen.setCosmetic(true);
	return pen;
}

// The outline of a signal head, a hairline at every zoom, shared by the preview before Run and a run.
QPen signalHeadPen() {
	QPen pen;
	pen.setWidth(0);
	return pen;
}

std::map<std::string, PreviewStationMembership> previewStationMemberships(const SceneModel& model) {
	std::map<std::string, PreviewStationMembership> result;
	std::set<std::tuple<std::string, std::string, std::string>> assigned;
	for (const auto& station : model.stations) {
		const auto assign = [&](const std::string& nodeId) -> PreviewStationMembership& {
			auto& membership = result[nodeId];
			membership.stationId = station.id;
			membership.name = sceneStationLabel(station);
			return membership;
		};
		if (!station.platforms.empty()) {
			for (const auto& platform : station.platforms)
				for (const auto& nodeId : platform.nodeIds)
					if (assigned.emplace(nodeId, station.id, platform.id).second)
						assign(nodeId).platformId = platform.id;
		} else if (station.hasPosition) {
			for (const auto& node : model.nodes)
				if (std::fabs(node.xKm - station.positionKm) <= 1e-8)
					assign(node.id); // Native position binding retains any earlier platform.
		}
	}
	return result;
}

bool previewPointAtNode(const TrackPreviewLine& line, const std::string& nodeId, qreal offset, QPointF& point) {
	TrackPreviewPoint candidate;
	if (!trackPreviewPointAtNode(line, nodeId, candidate))
		return false;
	point = QPointF(candidate.x, candidate.y + offset);
	return true;
}

bool previewPointAtX(const TrackPreviewLine& line, double x, qreal offset, QPointF& point) {
	TrackPreviewPoint candidate;
	if (!trackPreviewPointAtX(line, x, candidate))
		return false;
	point = QPointF(candidate.x, candidate.y + offset);
	return true;
}

QPolygonF previewSectionCourse(const TrackPreviewResult& preview, const SceneSectionDescriptor& section) {
	return finitePolyline(trackPreviewSectionCourse(preview, section));
}

QList<QPolygonF> previewSectionCourses(const TrackPreviewResult& preview, const SceneSectionInventory& inventory,
	const std::vector<std::string>& references) {
	QList<QPolygonF> courses;
	for (const std::string& reference : references) {
		const SceneSectionDescriptor* section = inventory.resolve(reference);
		courses.append(section ? previewSectionCourse(preview, *section) : QPolygonF());
	}
	return courses;
}

QPointF stationDecorationOffset(const std::vector<SceneStationView>& views,
	const std::string& stationId, const std::string& name) {
	const auto shift = annotationStationShift(views, stationId);
	return QPointF(shift.first, shift.second + stationNamedYOffset(name));
}

bool previewSignalNormal(const TrackPreviewLine& line, double rawX, QPointF& normal) {
	std::pair<double, double> direction;
	if (!annotationSignalNormal(line, rawX, direction))
		return false;
	normal = QPointF(direction.first, direction.second);
	return true;
}
