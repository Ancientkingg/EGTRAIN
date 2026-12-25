#ifndef VISUALPOLISH_H
#define VISUALPOLISH_H

#include <QColor>
#include <QIcon>
#include <QList>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QString>
#include <string>

class QPainter;

/// The kind of a train, from substrings of its type and description, tested in the order Freight, HighSpeed,
/// Sprinter, Intercity; the first match wins. It chooses the icon and the badge shape.
enum class TrainVisualKind { Passenger, ///< None of the substrings below.
	Sprinter,							///< "sprinter" or "spr".
	Intercity,							///< "intercity", " ic" or "ic ".
	HighSpeed,							///< "ice", "hst", "highspeed" or "high speed".
	Freight /**< "freight", "cargo" or "goederen". */ };
/// The shape of a train badge.
enum class TrainBadgeShape { Rounded, ///< Corners with a radius of 3 pixels.
	Capsule,						  ///< Corners with a radius of 8 pixels.
	Square /**< Square corners. */ };
/// The state of a track line during a run. The inspector shows it; the canvas paints only the parts that trains
/// occupy, in occupiedTrackColor().
enum class TrackOperationalState { Free, ///< None of the states below.
	Prepared,							 ///< A route through the section has a signal code other than 0.
	Occupied,							 ///< A train occupies the arc or a part of it.
	Blocked /**< A signal failure in the section is active. */ };
/// The state that a signal head shows besides its colour.
enum class SignalCueKind { Neutral, ///< Any other aspect code: the head is unavailable.
	Stop,							///< Aspect codes 0 and 751.
	Caution,						///< Aspect code 75.
	Proceed /**< Aspect codes 180 and 270. */ };
/// What stands at the border of a block section for one direction. The signalling level of the section ahead decides it.
enum class SignalMark { Head, ///< A signal head, which shows an aspect.
	MarkerBoard,			  ///< The marker board of ETCS Level 2, which shows the place to stop and no aspect.
	None /**< Nothing: with moving block the border of a section says nothing to the driver. */ };
/// The class of a station, which chooses its mark.
enum class StationClass { Halt, ///< No platform.
	Station,					///< At least one platform.
	Major /**< Three or more connections at its node. */ };
/// The style of the station marks on the canvas, in the map key and in the menu icons, which the user chooses in the
/// Settings window. Every style avoids red and green.
enum class StationMarkStyle {
	/// A map pin that stands on the station, its class told by size and colour: the default.
	MapPin,
	/// Centred on the station: a ring for a halt, crossed by a blue bar for a station, and a disc filled blue within the
	/// ring with the bar for a major station.
	RingAndBar,
	/// Centred on the station: a ring for a halt, a disc for a station and an upright bar for a major station.
	ClassMarks,
	/// Centred on the station: a dot, larger for a station and larger again for a major station.
	PlainDot
};

/// The look of a track line.
struct TrackVisual {
	QColor color; ///< The colour of the line.
	int width;	  ///< The width of the cosmetic pen in pixels.
};

/// The look of a train.
struct TrainVisual {
	TrainVisualKind kind;  ///< The kind of the train.
	QColor fill;		   ///< The fill of the bodies.
	QColor outline;		   ///< The outline of the bodies.
	TrainBadgeShape shape; ///< The shape of the badge.
	QString iconResource;  ///< The Qt resource path of the icon of the kind.
};

/// The look of the square of a station node.
struct StationVisual {
	QColor fill;	  ///< The fill of the square.
	QColor outline;	  ///< The outline of the square.
	StationClass cls; ///< The class of the station.
};

/// The look of a track state.
struct TrackStateVisual {
	QColor color;		///< The colour of the line.
	int width;			///< The width of the pen in pixels.
	Qt::PenStyle style; ///< The style of the pen.
};

/// The look of a signal head.
struct SignalVisual {
	QColor lamp;		  ///< The colour of the lamp.
	SignalCueKind cue;	  ///< The state besides the colour.
	QString iconResource; ///< The Qt resource path of the icon of the state.
};

/// The look of a free track: that of a track below 120 km/h.
TrackVisual freeTrackVisual();
/// The look of a track by its speed limit in m/s: blue and 4 pixels wide from 200 km/h, light grey and 3 pixels
/// wide from 120 km/h, grey and 2 pixels wide below.
TrackVisual classifyTrackSpeed(double speedLimitMetersPerSecond);
/// The colour of the track and the connections that trains occupy: red, RGB (255, 0, 0). Their lines keep their width.
QColor occupiedTrackColor();
/// The look of a track state. Free has a transparent colour, a width of 0 and no pen.
TrackStateVisual classifyTrackState(TrackOperationalState state);
/// The rank of a state when a track line has more than one; the highest wins: Blocked 3, Occupied 2,
/// Prepared 1, Free 0.
int trackStatePriority(TrackOperationalState state);
/// The fill of a train without a service colour: RGB (235, 210, 55).
QColor defaultTrainFill();
/// The outline of a train without a service colour: RGB (110, 90, 20).
QColor defaultTrainOutline();
/// The kind, badge shape and icon of a train from substrings of its type and description, ignoring case and
/// tested in the order that the TrainVisualKind comment gives, with the default colours.
TrainVisual classifyTrainType(const std::string& type, const std::string& description);
/// classifyTrainType(), with the fill set to serviceColor and the outline to a shade of it half as bright
/// when serviceColor is valid.
TrainVisual resolveTrainVisual(const std::string& type, const std::string& description,
	const QColor& serviceColor = QColor());
/// The badge shape of a kind: a capsule for an intercity, square for freight, rounded for the others.
TrainBadgeShape classifyTrainBadgeShape(TrainVisualKind kind);
/// The lamp colour, state and icon of a signal head for an aspect code: red, yellow or green by SignalCueKind,
/// grey RGB (128, 128, 128) otherwise.
SignalVisual classifySignalAspect(int code);
/// The state of a signal head for an aspect code, as SignalCueKind lists it.
SignalCueKind classifySignalCue(int code);
/// The mark of a signalling level: a marker board at ETCS Level 2, nothing at the moving-block levels, and a signal head
/// at every other level and without one.
SignalMark signalMarkOfLevel(int level);
/// The blue of a marker board, RGB (0, 108, 170): traffic blue made lighter until it has a contrast of 3:1 on the canvas.
QColor markerBoardColor();
/// The yellow of the triangle of a marker board, RGB (250, 210, 1), traffic yellow.
QColor markerBoardTriangleColor();
/// The corners of a marker board of side around centre, the two away from the track first. towardsTrack is the direction
/// from the board to its track; a null one points down.
QPolygonF markerBoardOutline(const QPointF& centre, qreal side, const QPointF& towardsTrack);
/// Paints the marker board with these corners, as sign 227b of the Dutch railway signs in its form with a triangle: a blue
/// square with a yellow triangle, whose base is the edge away from the track and whose apex touches the middle of the edge
/// towards it. The two other sides of the triangle have a white edge of 0.05 of the side of the board. Without triangle,
/// for a board that is too narrow to read it, the half away from the track is yellow.
void paintMarkerBoard(QPainter* painter, const QPolygonF& outline, bool triangle = true);
/// A marker board above its track at 16 and 32 pixels, for a menu.
QIcon markerBoardIcon();
/// The look of a station node: Major with three or more connections, Station with a platform id, Halt otherwise.
StationVisual classifyStation(bool hasPlatformId = false, int connectionCount = 0);
/// Paints the mark of a station class in style in frame, with a halo of haloWidth, in the units of the painter, around it.
/// The marks of a map pin have their tip on the bottom centre of frame: a circle of radius 0.3 k of the side of frame
/// whose centre is 0.78 k of it above the tip, and the two tangents from the tip to the circle. k is 1 for a station, a
/// pin in fill with a disc of 0.4 of its radius in the halo colour at the centre of the circle; 0.8 for a halt, a pin in
/// the halo colour with an edge of 0.8 haloWidth and a disc of 0.38 of its radius in fill; and 1.15 for a major station,
/// a blue (80, 120, 210) pin with an edge of 0.6 haloWidth and a disc of 0.42 of its radius in fill. The marks of the
/// other styles are centred in frame, in fill. Ring and bar: a ring of outer radius 0.36 and width 0.12 of the side for a
/// halt; the ring for a station, and for a major station the ring filled with a blue (80, 120, 210) disc, each crossed by
/// a blue bar 1.02 of the side long and 0.21 high with an edge of 0.75 haloWidth in the halo colour. Class marks: a ring
/// of radius 0.35 of the side and width 0.16 of it, or haloWidth when that is more, for a halt; a disc of that radius for
/// a station; and an upright bar 0.32 of the side wide and 0.8 high with rounded corners for a major station. Plain dot:
/// a dot 0.4 of the side across for a halt, 0.56 for a station and 0.72 for a major station.
void paintStationMark(QPainter* painter, const QRectF& frame, StationClass cls, StationMarkStyle style, const QColor& fill,
	const QColor& halo, qreal haloWidth);
/// The point of frame that stands on the station: the tip of a map pin on the bottom centre of frame, and the centre of
/// frame for the other styles.
QPointF stationMarkAnchor(const QRectF& frame, StationMarkStyle style);
/// The area that paintStationMark() paints, its halo included. The pin of a station or a major station reaches past
/// the top of frame, the halo of every pin past its bottom, and the bar of a ring and bar past its sides.
QRectF stationMarkBounds(const QRectF& frame, StationClass cls, StationMarkStyle style, qreal haloWidth);
/// The mark that paintStationMark() paints in frame, the click target: its edges and the hole of a ring included, its
/// halo not.
QPainterPath stationMarkShape(const QRectF& frame, StationClass cls, StationMarkStyle style, qreal haloWidth);
/// The largest square frame in which paintStationMark() paints the mark of every station class of style inside area,
/// halo included, with what it paints for cls centred in area. The marks of the smaller classes keep their smaller size.
QRectF stationMarkFrameIn(const QRectF& area, StationClass cls, StationMarkStyle style, qreal haloWidth);
/// The footprint of a station on its squares at centres for a mark frame of side units, which places the mark and the
/// name of the station: the box of the centres widened by 0.255 side for a station and 0.265 side for a major station,
/// and the first centre widened by 0.15 side for a halt; empty without centres.
QRectF stationFootprintRect(const QList<QPointF>& centres, StationClass cls, qreal side);
/// The area of a station on the canvas: the convex hull of its node centres widened by width / 2 on every side, a
/// disc for one centre and a capsule for two; empty without centres.
QPainterPath stationAreaShape(const QList<QPointF>& centres, qreal width);
/// The fill of the area of a station: the blue of the pin of a major station at an alpha of 56 of 255.
QColor stationAreaColor();
/// The background of the network canvas, RGB (16, 26, 34). The station marks and names take it as their halo.
QColor canvasColor();
/// The light colour of the station marks, RGB (232, 238, 242): the pin of a station, the edge and the dot of the other
/// pins, and the marks of the other styles but their blue parts.
QColor stationMarkFill();
/// The mark of style at 16 and 32 pixels in the colours of the canvas: stationMarkFill() with a halo in canvasColor(),
/// which outlines the light mark on a light surface.
QIcon stationMarkIcon(StationClass cls, StationMarkStyle style);
/// The playback speed for a delay of delayMs milliseconds per simulated second, as a factor of real time:
/// 1000 / delayMs with an "x", whole from 10x and with one decimal below. "Fastest" for a delay of 0 or less.
QString simulationSpeedLabel(int delayMs);

#endif // VISUALPOLISH_H
