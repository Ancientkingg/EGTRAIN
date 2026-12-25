#include "graphics/items/TrackLineItem.h"

// adjust value of selectionOffset to control the margin used when clicking on the line item
TrackLineItem::TrackLineItem(const QLineF& line, QGraphicsItem* parent)
	: QGraphicsLineItem(line, parent), track(-1), arc(nullptr), selectionOffset(20), m_operationalState(TrackOperationalState::Free) {
	createSelectionPolygon();
}

TrackLineItem::~TrackLineItem() {
}

void TrackLineItem::setOperationalState(TrackOperationalState state, Parts occupied) {
	if (m_operationalState == state && m_occupied == occupied)
		return;
	m_operationalState = state;
	m_occupied = std::move(occupied);
	update();
}

TrackOperationalState TrackLineItem::operationalState() const {
	return m_operationalState;
}

const TrackLineItem::Parts& TrackLineItem::occupiedParts() const {
	return m_occupied;
}

void TrackLineItem::createSelectionPolygon() {
	QPolygonF nPolygon;
	qreal radAngle = line().angle() * M_PI / 180;
	qreal dx = selectionOffset * sin(radAngle);
	qreal dy = selectionOffset * cos(radAngle);
	QPointF offset1 = QPointF(dx, dy);
	QPointF offset2 = QPointF(-dx, -dy);
	nPolygon << line().p1() + offset1
			 << line().p1() + offset2
			 << line().p2() + offset2
			 << line().p2() + offset1;
	selectionPolygon = std::move(nPolygon);
	update();
}

QRectF TrackLineItem::boundingRect() const {
	return selectionPolygon.boundingRect();
}

QPainterPath TrackLineItem::shape() const {
	QPainterPath ret;
	ret.addPolygon(selectionPolygon);
	return ret;
}

void TrackLineItem::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) {
	Q_UNUSED(option);
	Q_UNUSED(widget);

	// Where trains occupy the track, red takes the place of the speed colour at the same width. Under a line that is red as
	// a whole the speed colour is left out, because it would shine through at the edges.
	QPen stroke = pen();
	painter->setPen(stroke);
	if (m_occupied.empty() || m_occupied.front() != std::pair<qreal, qreal>(0.0, 1.0))
		painter->drawLine(line());
	stroke.setColor(occupiedTrackColor());
	painter->setPen(stroke);
	for (const auto& [from, to] : m_occupied)
		painter->drawLine(QLineF(line().pointAt(from), line().pointAt(to)));
}
