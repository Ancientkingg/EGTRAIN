#include "graphics/items/TrackOverlayItem.h"

#include <QFont>
#include <QFontMetricsF>
#include <QLineF>
#include <QPainter>
#include <QPainterPathStroker>
#include <QPen>
#include <QStyleOptionGraphicsItem>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr int kMaxStripesPerSegment = 4000;

// Draws a diagonal hazard-striped bar inside rect using the colours of visual.
void paintHazardBar(QPainter* painter, const QRectF& rect, const TrackOverlayVisual& visual, qreal stripePitch,
	qreal stripeWidth, qreal radius) {
	painter->save();
	QPainterPath clip;
	clip.addRoundedRect(rect, radius, radius);
	painter->fillPath(clip, visual.primary);
	painter->setClipPath(clip);
	QPen stripePen(visual.stripe, stripeWidth);
	stripePen.setCapStyle(Qt::FlatCap);
	painter->setPen(stripePen);
	const qreal h = rect.height();
	if (stripePitch > 0.0) {
		const qreal startX = rect.left() - h;
		const qreal span = (rect.right() + h) - startX;
		const int count = static_cast<int>(std::floor(span / stripePitch));
		for (int index = 0; index <= count; ++index) {
			const qreal x = startX + static_cast<qreal>(index) * stripePitch;
			painter->drawLine(QPointF(x, rect.bottom() + 1.0), QPointF(x + h, rect.top() - 1.0));
		}
	}
	painter->restore();
}

// The font of the label on the plate of a speed restriction, in logical pixels.
QFont plateFont() {
	QFont font;
	font.setPixelSize(11);
	font.setBold(true);
	return font;
}

// Padding in logical pixels around the label on the plate of a speed restriction.
constexpr qreal kPlatePaddingX = 5.0;
constexpr qreal kPlatePaddingY = 2.0;

} // namespace

TrackOverlayVisual trackOverlayVisual(TrackOverlayStyle style) {
	switch (style) {
		case TrackOverlayStyle::TrackClosure:
			break;
		case TrackOverlayStyle::SpeedRestriction:
			return {
				QColor(214, 82, 168, 240),
				QColor(255, 236, 246, 220),
				QColor(28, 12, 24, 220),
				7.0,
				2.0,
				9.0,
			};
	}
	return {
		QColor(240, 140, 28, 240),
		QColor(34, 24, 14, 230),
		QColor(24, 18, 12, 220),
		9.0,
		2.5,
		9.0,
	};
}

void paintTrackOverlayMarker(QPainter* painter, const QRectF& area, TrackOverlayStyle style) {
	const TrackOverlayVisual visual = trackOverlayVisual(style);
	painter->save();
	painter->setRenderHint(QPainter::Antialiasing, true);

	if (style == TrackOverlayStyle::SpeedRestriction) {
		// A white plate with a rim in the colour of the band, as the speed boards along the line.
		painter->setPen(QPen(visual.primary, 2.0));
		painter->setBrush(QColor(250, 250, 250));
		painter->drawRoundedRect(area.adjusted(1.0, 1.0, -1.0, -1.0), 3.0, 3.0);
		painter->restore();
		return;
	}

	// Trestle barrier of our own design: two short dark-cased legs supporting a diagonal-striped warning rail.
	const qreal w = area.width();
	const qreal h = area.height();
	const qreal left = area.left();
	const qreal top = area.top();

	const QRectF rail(left + 0.08 * w, top + 0.14 * h, 0.84 * w, 0.48 * h);
	const qreal legWidth = std::max(1.5, 0.10 * w);
	const qreal legTop = rail.bottom() - 0.04 * h;
	const qreal legBottom = top + 0.90 * h;
	const qreal leftLegX = left + 0.24 * w;
	const qreal rightLegX = left + 0.76 * w;

	// Outer light/dark casing so the barrier stands out on both the dark canvas and light panels.
	QPen legCasing(QColor(245, 245, 245, 235), legWidth + 2.0, Qt::SolidLine, Qt::RoundCap);
	painter->setPen(legCasing);
	painter->drawLine(QPointF(leftLegX, legTop), QPointF(leftLegX, legBottom));
	painter->drawLine(QPointF(rightLegX, legTop), QPointF(rightLegX, legBottom));

	QPen legPen(visual.stripe, legWidth, Qt::SolidLine, Qt::RoundCap);
	painter->setPen(legPen);
	painter->drawLine(QPointF(leftLegX, legTop), QPointF(leftLegX, legBottom));
	painter->drawLine(QPointF(rightLegX, legTop), QPointF(rightLegX, legBottom));

	// Rail casing, striped body, and dark rim.
	painter->setPen(QPen(QColor(245, 245, 245, 235), 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	painter->setBrush(Qt::NoBrush);
	painter->drawRoundedRect(rail, 1.5, 1.5);

	const qreal pitch = std::max(4.5, rail.height() * 0.85);
	const qreal stripeW = std::max(1.6, rail.height() * 0.30);
	paintHazardBar(painter, rail, visual, pitch, stripeW, 1.5);

	painter->setPen(QPen(visual.casing, 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	painter->setBrush(Qt::NoBrush);
	painter->drawRoundedRect(rail, 1.5, 1.5);
	painter->restore();
}

void paintTrackOverlaySwatch(QPainter* painter, const QRectF& area, TrackOverlayStyle style) {
	const TrackOverlayVisual visual = trackOverlayVisual(style);
	painter->save();
	painter->setRenderHint(QPainter::Antialiasing, true);

	const qreal bandHeight = std::min(7.0, area.height() * 0.45);
	const QRectF band(area.left() + 2.0, area.center().y() - bandHeight / 2.0, area.width() - 4.0, bandHeight);
	painter->setPen(QPen(visual.casing, 1.0));
	painter->setBrush(Qt::NoBrush);
	paintHazardBar(painter, band, visual, 6.0, 2.0, 1.0);
	painter->drawRoundedRect(band, 1.0, 1.0);

	const qreal markerW = 16.0;
	const qreal markerH = 12.0;
	const QRectF markerRect(area.center().x() - markerW / 2.0, area.center().y() - markerH / 2.0, markerW, markerH);
	paintTrackOverlayMarker(painter, markerRect, style);
	painter->restore();
}

TrackOverlayMarkerItem::TrackOverlayMarkerItem(TrackOverlayStyle style, const QString& label, const QString& toolTip,
	const QPointF& scenePos)
	: m_style(style), m_label(label) {
	setFlag(QGraphicsItem::ItemIgnoresTransformations);
	setAcceptedMouseButtons(Qt::NoButton);
	setZValue(ZValue);
	setPos(scenePos);
	setToolTip(toolTip.isEmpty() ? label : toolTip);
}

QRectF TrackOverlayMarkerItem::boundingRect() const {
	if (m_style == TrackOverlayStyle::SpeedRestriction) {
		const QFontMetricsF metrics(plateFont());
		const qreal width = metrics.horizontalAdvance(m_label) + 2.0 * kPlatePaddingX + 2.0;
		const qreal height = metrics.height() + 2.0 * kPlatePaddingY + 2.0;
		return QRectF(-width / 2.0, -height / 2.0, width, height);
	}
	return QRectF(-WidthPixels / 2.0 - 2.0, -HeightPixels / 2.0 - 2.0, WidthPixels + 4.0, HeightPixels + 4.0);
}

QPainterPath TrackOverlayMarkerItem::shape() const {
	QPainterPath path;
	path.addRect(boundingRect());
	return path;
}

void TrackOverlayMarkerItem::paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) {
	if (m_style == TrackOverlayStyle::SpeedRestriction) {
		const QRectF plate = boundingRect();
		paintTrackOverlayMarker(painter, plate, m_style);
		painter->save();
		painter->setPen(QColor(20, 20, 20));
		painter->setFont(plateFont());
		painter->drawText(plate, Qt::AlignCenter, m_label);
		painter->restore();
		return;
	}
	const QRectF frame(-WidthPixels / 2.0, -HeightPixels / 2.0, WidthPixels, HeightPixels);
	paintTrackOverlayMarker(painter, frame, m_style);
}

TrackOverlayItem::TrackOverlayItem(TrackOverlayStyle style, const QString& label, const QString& toolTip)
	: m_style(style), m_label(label) {
	setZValue(ZValue);
	setAcceptedMouseButtons(Qt::NoButton);
	setToolTip(toolTip.isEmpty() ? label : toolTip);
}

void TrackOverlayItem::setStretches(const QList<QPolygonF>& stretches) {
	prepareGeometryChange();
	m_stretches.clear();
	for (const QPolygonF& line : stretches)
		if (!line.isEmpty())
			m_stretches.append(line);
	rebuild();
	update();
}

void TrackOverlayItem::setViewScale(qreal scale) {
	if (!(scale > 0.0) || scale == m_scale)
		return;
	prepareGeometryChange();
	m_scale = scale;
	rebuild();
	update();
}

bool TrackOverlayItem::midpoint(QPointF* point) const {
	if (m_stretches.isEmpty())
		return false;
	qreal totalLength = 0.0;
	for (const QPolygonF& line : m_stretches)
		for (qsizetype i = 1; i < line.size(); ++i)
			totalLength += QLineF(line[i - 1], line[i]).length();
	if (!(totalLength > 0.0)) {
		if (point)
			*point = m_stretches.first().first();
		return true;
	}
	const qreal target = totalLength / 2.0;
	qreal walked = 0.0;
	for (const QPolygonF& line : m_stretches) {
		for (qsizetype i = 1; i < line.size(); ++i) {
			const QLineF segment(line[i - 1], line[i]);
			const qreal len = segment.length();
			if (walked + len >= target && len > 0.0) {
				if (point)
					*point = segment.pointAt((target - walked) / len);
				return true;
			}
			walked += len;
		}
	}
	if (point)
		*point = m_stretches.last().last();
	return true;
}

void TrackOverlayItem::rebuild() {
	if (m_stretches.isEmpty()) {
		m_bounds = QRectF();
		m_shape = QPainterPath();
		return;
	}
	qreal left = std::numeric_limits<qreal>::max();
	qreal top = std::numeric_limits<qreal>::max();
	qreal right = std::numeric_limits<qreal>::lowest();
	qreal bottom = std::numeric_limits<qreal>::lowest();
	QPainterPath centerPath;
	for (const QPolygonF& line : m_stretches) {
		if (line.size() == 1) {
			centerPath.addEllipse(line.first(), 0.5 / m_scale, 0.5 / m_scale);
		} else {
			centerPath.moveTo(line.first());
			for (qsizetype i = 1; i < line.size(); ++i)
				centerPath.lineTo(line[i]);
		}
		for (const QPointF& pt : line) {
			left = std::min(left, pt.x());
			top = std::min(top, pt.y());
			right = std::max(right, pt.x());
			bottom = std::max(bottom, pt.y());
		}
	}
	const TrackOverlayVisual visual = trackOverlayVisual(m_style);
	const qreal margin = (visual.bandPixels / 2.0 + CasingPixels + 2.0) / m_scale;
	m_bounds = QRectF(QPointF(left, top), QPointF(right, bottom)).adjusted(-margin, -margin, margin, margin);
	QPainterPathStroker stroker;
	stroker.setWidth((visual.bandPixels + 2.0 * CasingPixels + 4.0) / m_scale);
	stroker.setCapStyle(Qt::RoundCap);
	stroker.setJoinStyle(Qt::RoundJoin);
	m_shape = stroker.createStroke(centerPath);
}

QRectF TrackOverlayItem::boundingRect() const {
	return m_bounds;
}

QPainterPath TrackOverlayItem::shape() const {
	return m_shape;
}

void TrackOverlayItem::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget*) {
	if (m_stretches.isEmpty())
		return;
	const TrackOverlayVisual visual = trackOverlayVisual(m_style);
	qreal scale = QStyleOptionGraphicsItem::levelOfDetailFromTransform(painter->worldTransform());
	if (!(scale > 0.0))
		scale = m_scale;

	painter->save();
	painter->setRenderHint(QPainter::Antialiasing, true);
	painter->setBrush(Qt::NoBrush);

	auto makeBandPen = [](const QColor& color, qreal width) {
		QPen pen(color, width);
		pen.setCosmetic(true);
		pen.setCapStyle(Qt::FlatCap);
		pen.setJoinStyle(Qt::RoundJoin);
		return pen;
	};

	const auto drawAll = [this, painter](const QPen& pen) {
		painter->setPen(pen);
		for (const QPolygonF& line : m_stretches) {
			if (line.size() == 1)
				painter->drawPoint(line.first());
			else
				painter->drawPolyline(line);
		}
	};

	drawAll(makeBandPen(visual.casing, visual.bandPixels + 2.0 * CasingPixels));
	drawAll(makeBandPen(visual.primary, visual.bandPixels));

	// Diagonal hazard stripes aligned at 45 degrees to each track segment.
	QPen stripePen(visual.stripe, visual.stripePixels);
	stripePen.setCosmetic(true);
	stripePen.setCapStyle(Qt::FlatCap);
	painter->setPen(stripePen);

	const qreal halfBandScene = (visual.bandPixels * 0.48) / scale;
	const qreal slantScene = halfBandScene * 0.65;
	const qreal spacingScene = visual.spacingPixels / scale;
	const QRectF exposed = option && !option->exposedRect.isEmpty()
		? option->exposedRect.adjusted(-2.0 * halfBandScene, -2.0 * halfBandScene, 2.0 * halfBandScene, 2.0 * halfBandScene)
		: QRectF();

	for (const QPolygonF& line : m_stretches) {
		qreal carry = spacingScene * 0.5;
		for (qsizetype i = 1; i < line.size(); ++i) {
			const QPointF p0 = line[i - 1];
			const QPointF p1 = line[i];
			const QPointF delta = p1 - p0;
			const qreal segLen = std::hypot(delta.x(), delta.y());
			if (!(segLen > 0.0))
				continue;
			const QRectF segBox = QRectF(p0, p1).normalized().adjusted(-halfBandScene, -halfBandScene, halfBandScene, halfBandScene);
			if (!exposed.isEmpty() && !segBox.intersects(exposed)) {
				carry = std::fmod(carry + segLen, spacingScene);
				continue;
			}
			const QPointF dir = delta / segLen;
			const QPointF perp(-dir.y(), dir.x());
			const qreal step = std::max(spacingScene, segLen / kMaxStripesPerSegment);
			qreal dist = carry;
			while (dist < segLen) {
				const QPointF center = p0 + dir * dist;
				const qreal alongMinus = std::min(slantScene, dist);
				const qreal alongPlus = std::min(slantScene, segLen - dist);
				const QPointF start = center - perp * halfBandScene - dir * alongMinus;
				const QPointF end = center + perp * halfBandScene + dir * alongPlus;
				painter->drawLine(start, end);
				dist += step;
			}
			carry = dist - segLen;
		}
	}
	painter->restore();
}
