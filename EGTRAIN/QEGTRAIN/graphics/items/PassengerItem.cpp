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

QPixmap PassengerItem::figure(PlatformCrowding crowding) {
	constexpr qreal ratio = 4.0;
	QPixmap pixmap(QSize(qRound(FigureWidth * ratio), qRound(FigureHeight * ratio)));
	pixmap.setDevicePixelRatio(ratio);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	const QColor fill = crowdingColour(crowding);
	painter.setPen(QPen(ink(), 1.2));
	painter.setBrush(fill);
	// a head over a rounded body
	painter.drawRoundedRect(QRectF(3.0, 16.0, FigureWidth - 6.0, FigureHeight - 17.0), 7.0, 7.0);
	painter.drawEllipse(QPointF(FigureWidth / 2.0, 8.0), 6.5, 6.5);
	return pixmap;
}

QColor PassengerItem::noServiceColour() {
	return QColor(0x8a, 0x94, 0x9e);
}

QPixmap PassengerItem::noServiceFigure() {
	constexpr qreal ratio = 4.0;
	QPixmap pixmap(QSize(qRound(FigureWidth * ratio), qRound(FigureHeight * ratio)));
	pixmap.setDevicePixelRatio(ratio);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(QPen(ink(), 1.2));
	painter.setBrush(noServiceColour());
	painter.drawRoundedRect(QRectF(3.0, 16.0, FigureWidth - 6.0, FigureHeight - 17.0), 7.0, 7.0);
	painter.drawEllipse(QPointF(FigureWidth / 2.0, 8.0), 6.5, 6.5);
	// a no-entry mark: a red disc with a white bar, over the upper right of the body
	const QPointF centre(FigureWidth - 6.0, 19.0);
	painter.setPen(QPen(ink(), 1.0));
	painter.setBrush(QColor(0xe5, 0x53, 0x4b));
	painter.drawEllipse(centre, 5.5, 5.5);
	painter.setPen(QPen(Qt::white, 2.0, Qt::SolidLine, Qt::FlatCap));
	painter.drawLine(QLineF(centre.x() - 3.0, centre.y(), centre.x() + 3.0, centre.y()));
	return pixmap;
}
