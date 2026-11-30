#ifndef TRACKOVERLAYITEM_H
#define TRACKOVERLAYITEM_H

#include <QColor>
#include <QGraphicsItem>
#include <QList>
#include <QPainterPath>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QString>

class QPainter;

/// The visual style of a stretch overlay drawn along track sections.
enum class TrackOverlayStyle {
	TrackClosure,	  ///< Hatched amber/orange works band with a barrier marker.
	SpeedRestriction, ///< Hatched magenta band with a white plate that shows the maximum speed.
};

/// The colours and widths of a stretch overlay style.
struct TrackOverlayVisual {
	QColor primary;		 ///< Base band fill colour.
	QColor stripe;		 ///< Diagonal hatch stripe colour.
	QColor casing;		 ///< Outer dark casing colour.
	qreal bandPixels;	 ///< Width of the overlay band in logical pixels.
	qreal stripePixels;	 ///< Width of each diagonal hatch stripe in logical pixels.
	qreal spacingPixels; ///< Distance along the track between hatch stripes in logical pixels.
};

/// The look of a stretch overlay style.
TrackOverlayVisual trackOverlayVisual(TrackOverlayStyle style);

/// Paints the map key swatch of a stretch overlay style inside area.
void paintTrackOverlaySwatch(QPainter* painter, const QRectF& area, TrackOverlayStyle style);

/// Paints the zoom-invariant marker symbol of a stretch overlay style centred in area.
void paintTrackOverlayMarker(QPainter* painter, const QRectF& area, TrackOverlayStyle style);

/// A zoom-invariant marker placed at the middle of a stretch overlay: a works barrier for a track closure, or a plate with the
/// label, such as "40 km/h", for a speed restriction.
class TrackOverlayMarkerItem : public QGraphicsItem {
public:
	/// Z value: over tracks, nodes, platforms and signals, under trains and station names.
	static constexpr qreal ZValue = 3.2;
	/// Width of the marker icon in logical pixels.
	static constexpr qreal WidthPixels = 22.0;
	/// Height of the marker icon in logical pixels.
	static constexpr qreal HeightPixels = 16.0;

	/// A marker of style with the given label and tooltip, placed at scenePos.
	TrackOverlayMarkerItem(TrackOverlayStyle style, const QString& label, const QString& toolTip,
		const QPointF& scenePos);

	enum { Type = UserType + 18 /**< The item type for qgraphicsitem_cast. */ };
	/// Returns Type.
	int type() const override { return Type; }

	/// The visual style of the marker.
	TrackOverlayStyle overlayStyle() const { return m_style; }
	/// The short label associated with the stretch.
	QString label() const { return m_label; }

	/// The local pixel bounds of the marker, centred at the origin; for a speed restriction they fit the plate around the label.
	QRectF boundingRect() const override;
	/// The hit area for hover tooltips.
	QPainterPath shape() const override;
	/// Draws the marker symbol in logical pixels.
	void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget = nullptr) override;

private:
	TrackOverlayStyle m_style;
	QString m_label;
};

/// A hatched stretch overlay that follows one or more track polylines in scene coordinates, with hover tooltip support.
/// Stacked over track lines and under nodes, signals and trains so it highlights the affected stretch without hiding trains.
class TrackOverlayItem : public QGraphicsItem {
public:
	/// Z value: over track lines and connections (z 0), under nodes (z 1), platforms (z 2) and trains (z 4).
	static constexpr qreal ZValue = 0.5;
	/// Width of the outer casing on each side of the band, in logical pixels.
	static constexpr qreal CasingPixels = 1.2;

	/// An empty overlay of style with label and tooltip.
	TrackOverlayItem(TrackOverlayStyle style, const QString& label, const QString& toolTip);

	enum { Type = UserType + 17 /**< The item type for qgraphicsitem_cast. */ };
	/// Returns Type.
	int type() const override { return Type; }

	/// Sets the track polylines in scene coordinates. Empty polylines are dropped.
	void setStretches(const QList<QPolygonF>& stretches);
	/// The polylines drawn by this overlay.
	const QList<QPolygonF>& stretches() const { return m_stretches; }
	/// The visual style of the overlay.
	TrackOverlayStyle overlayStyle() const { return m_style; }
	/// The short label of the overlay.
	QString label() const { return m_label; }
	/// True when there is no polyline to draw.
	bool isEmpty() const { return m_stretches.isEmpty(); }
	/// Point halfway along the combined length of the polylines, in scene coordinates; false when empty.
	bool midpoint(QPointF* point) const;

	/// Logical pixels per scene unit of the view, used for bounds and tooltip hit area.
	void setViewScale(qreal scale);
	/// Logical pixels per scene unit of the view.
	qreal viewScale() const { return m_scale; }

	/// Bounds of the polylines widened by the band and casing.
	QRectF boundingRect() const override;
	/// Stroked path around the polylines so hovering anywhere on the segment shows the tooltip.
	QPainterPath shape() const override;
	/// Draws the dark casing, base band and track-aligned diagonal hatching.
	void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget = nullptr) override;

private:
	void rebuild();

	TrackOverlayStyle m_style;
	QString m_label;
	QList<QPolygonF> m_stretches;
	qreal m_scale = 1.0;
	QRectF m_bounds;
	QPainterPath m_shape;
};

#endif // TRACKOVERLAYITEM_H
