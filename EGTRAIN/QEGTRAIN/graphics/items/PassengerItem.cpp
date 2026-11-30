#include "graphics/items/PassengerItem.h"

#include <QPainter>

PassengerItem::PassengerItem(const QPixmap& pixmap, QGraphicsItem* parent)
	: QGraphicsPixmapItem(pixmap, parent) {
	setZValue(3); // draw over platforms
	// The mask shape of a pixmap is worked out in device pixels, which is four times too large for a figure
	setShapeMode(QGraphicsPixmapItem::BoundingRectShape);
}

PassengerItem::~PassengerItem() {
}

QColor PassengerItem::crowdingColour(PlatformCrowding crowding) {
	switch (crowding) {
		case PlatformCrowding::Busy:
			return QColor(0xe3, 0xa3, 0x3b);
		case PlatformCrowding::Over:
			return QColor(0xe5, 0x53, 0x4b);
		case PlatformCrowding::Normal:
			break;
	}
	return QColor(0x4f, 0xb3, 0xbf);
}

QColor PassengerItem::troughFill() {
	return QColor(0x2c, 0x38, 0x46);
}

QColor PassengerItem::troughOutline() {
	return QColor(0x5c, 0x6a, 0x78);
}

QColor PassengerItem::ink() {
	return QColor(0x0d, 0x14, 0x1b);
}

QPixmap PassengerItem::figure(PlatformCrowding crowding, PassengerWait::Group group) {
	constexpr qreal ratio = 4.0;
	QPixmap pixmap(QSize(qRound(FigureWidth * ratio), qRound(FigureHeight * ratio)));
	pixmap.setDevicePixelRatio(ratio);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(QPen(ink(), 1.2));
	painter.setBrush(group == PassengerWait::NoService ? noServiceColour() : crowdingColour(crowding));
	// a head over a rounded body
	painter.drawRoundedRect(QRectF(3.0, 16.0, FigureWidth - 6.0, FigureHeight - 17.0), 7.0, 7.0);
	painter.drawEllipse(QPointF(FigureWidth / 2.0, 8.0), 6.5, 6.5);
	if (group == PassengerWait::FirstPlan)
		return pixmap;
	// the badge: a disc in the colour of the group with a mark, over the upper right of the body, large enough to tell the
	// colour where the figures first show
	const QPointF centre(FigureWidth - 7.0, 20.0);
	painter.setPen(QPen(ink(), 1.0));
	painter.setBrush(badgeColour(group));
	painter.drawEllipse(centre, 6.5, 6.5);
	painter.translate(centre);
	switch (group) {
		case PassengerWait::LeftBehind:
			// two bars: held back
			painter.setPen(QPen(Qt::white, 2.0, Qt::SolidLine, Qt::FlatCap));
			painter.drawLine(QLineF(-1.8, -3.2, -1.8, 3.2));
			painter.drawLine(QLineF(1.8, -3.2, 1.8, 3.2));
			break;
		case PassengerWait::MissedTrain:
			// the hands of a clock
			painter.setPen(QPen(ink(), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			painter.drawPolyline(QPolygonF{QPointF(0.0, -3.8), QPointF(0.0, 0.0), QPointF(3.0, 1.8)});
			break;
		case PassengerWait::NewRoute:
			// an arrow to the right
			painter.setPen(QPen(Qt::white, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			painter.drawLine(QLineF(-3.6, 0.0, 3.6, 0.0));
			painter.drawPolyline(QPolygonF{QPointF(0.8, -2.8), QPointF(3.6, 0.0), QPointF(0.8, 2.8)});
			break;
		case PassengerWait::NoService:
			// a no-entry bar
			painter.setPen(QPen(Qt::white, 2.0, Qt::SolidLine, Qt::FlatCap));
			painter.drawLine(QLineF(-3.6, 0.0, 3.6, 0.0));
			break;
		case PassengerWait::FirstPlan:
			break;
	}
	return pixmap;
}

QColor PassengerItem::noServiceColour() {
	return QColor(0x8a, 0x94, 0x9e);
}

QColor PassengerItem::badgeColour(PassengerWait::Group group) {
	switch (group) {
		case PassengerWait::LeftBehind:
			return QColor(0xb0, 0x6a, 0xd8);
		case PassengerWait::MissedTrain:
			return QColor(0xf2, 0xd0, 0x4b);
		case PassengerWait::NewRoute:
			return QColor(0x3d, 0x7f, 0xe0);
		case PassengerWait::NoService:
		case PassengerWait::FirstPlan:
			break;
	}
	return QColor(0xe5, 0x53, 0x4b);
}
