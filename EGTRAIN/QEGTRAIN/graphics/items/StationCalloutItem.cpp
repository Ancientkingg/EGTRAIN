#include "graphics/items/StationCalloutItem.h"

#include "graphics/items/PassengerItem.h"
#include <QCursor>
#include <QFont>
#include <QFontMetricsF>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSceneWheelEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace {
constexpr qreal kCornerRadius = 5.0;
constexpr qreal kPadding = 12.0;
constexpr qreal kTopPadding = 10.0;
constexpr qreal kBottomPadding = 10.0;
constexpr qreal kTitleHeight = 18.0;
constexpr qreal kSectionGap = 8.0;
constexpr qreal kRowHeight = 17.0;
constexpr qreal kNoteHeight = 15.0;
constexpr qreal kBarHeight = 7.0;
constexpr qreal kNameWidth = 132.0;
constexpr qreal kBarWidth = 140.0;
constexpr qreal kScrollBarWidth = 4.0;
constexpr qreal kScrollBarInset = 4.0;
constexpr qreal kMinThumbHeight = 16.0;
constexpr qreal kWheelRowsPerNotch = 3.0;

const QColor kText(0xd7, 0xdd, 0xe4);
const QColor kMuted(0x8b, 0x96, 0xa3);
const QColor kLink(0x8f, 0xbc, 0xd4);
// Passengers left behind or held at the entrance: the red of a full platform, lighter so that small text stands out from the card.
const QColor kAlert(0xec, 0x72, 0x6b);
// The bars are none of the colours that tell how crowded a platform is.
const QColor kBar(0x5b, 0x71, 0x85);
const QString kListText = QStringLiteral("List passengers");

QFont pixelFont(int pixels, bool bold = false) {
	QFont font;
	font.setPixelSize(pixels);
	font.setBold(bold);
	return font;
}

// The height of the line of the waiting passengers, which wraps at the width of the card.
qreal waitingHeight(const QString& waiting) {
	const QRectF room(0.0, 0.0, StationCalloutItem::CardWidth - 2.0 * kPadding, 1000.0);
	return 2.0 + std::ceil(QFontMetricsF(pixelFont(12)).boundingRect(room, Qt::TextWordWrap, waiting).height());
}

// The height of a call: its row, and the note on the passengers left behind under it.
qreal callHeight(const StationCalloutContent::Call& call) {
	return kRowHeight + (call.leftBehind.isEmpty() ? 0.0 : kNoteHeight);
}
} // namespace

StationCalloutItem::StationCalloutItem(QGraphicsItem* parent)
	: QGraphicsItem(parent) {
	setAcceptedMouseButtons(Qt::LeftButton);
	setAcceptHoverEvents(true);
	setZValue(CardZValue);
	setVisible(false);
	layout();
}

void StationCalloutItem::setContent(const StationCalloutContent& content) {
	if (content == m_content)
		return;
	prepareGeometryChange();
	const bool sameStation = content.title == m_content.title;
	m_content = content;
	if (!sameStation)
		m_scrollOffset = 0.0;
	layout();
	setToolTip(toolTipAt(m_pointer));
	update();
}

void StationCalloutItem::setPixelScale(qreal scale) {
	if (scale <= 0.0)
		scale = 1.0;
	if (scale == m_pixelScale)
		return;
	// the extent in the scene changes with the transform, which Qt tells the index of
	m_pixelScale = scale;
	setTransform(QTransform::fromScale(1.0 / scale, 1.0 / scale));
}

void StationCalloutItem::setShift(qreal shift) {
	const qreal limit = CardWidth / 2.0 - 16.0;
	shift = std::clamp(shift, -limit, limit);
	if (shift == m_shift)
		return;
	prepareGeometryChange();
	m_shift = shift;
	update();
}

void StationCalloutItem::setBelow(bool below) {
	if (below == m_below)
		return;
	prepareGeometryChange();
	m_below = below;
	update();
}

void StationCalloutItem::setMaxHeight(qreal maxHeight) {
	if (maxHeight <= 0.0)
		maxHeight = 0.0;
	if (maxHeight == m_maxHeight)
		return;
	const qreal oldHeight = m_height;
	const qreal oldScroll = m_scrollOffset;
	const qreal oldMaxScroll = m_maxScrollOffset;
	m_maxHeight = maxHeight;
	if (fixedHeight() + layoutDestinationsHeight() != oldHeight)
		prepareGeometryChange();
	layout();
	if (m_height != oldHeight || m_scrollOffset != oldScroll || m_maxScrollOffset != oldMaxScroll)
		update();
}

qreal StationCalloutItem::fullHeight() const {
	return fixedHeight() + fullDestinationsHeight();
}

void StationCalloutItem::setScrollOffset(qreal offset) {
	offset = std::clamp(offset, 0.0, m_maxScrollOffset);
	if (offset == m_scrollOffset)
		return;
	m_scrollOffset = offset;
	update();
}

// The title, the waiting passengers and those held at the entrance, with the padding above them.
qreal StationCalloutItem::headerHeight() const {
	return kTopPadding + kTitleHeight + waitingHeight(m_content.waiting) + (m_content.held.isEmpty() ? 0.0 : kRowHeight);
}

// The height of the card without the rows of the destinations. A section without rows has no heading either.
qreal StationCalloutItem::fixedHeight() const {
	qreal height = headerHeight() + kBottomPadding;
	if (!m_content.destinations.isEmpty())
		height += kSectionGap + kRowHeight;
	if (!m_content.calls.isEmpty())
		height += kSectionGap + kRowHeight;
	for (const auto& call : m_content.calls)
		height += callHeight(call);
	return height;
}

qreal StationCalloutItem::fullDestinationsHeight() const {
	return kRowHeight * static_cast<qreal>(m_content.destinations.size());
}

qreal StationCalloutItem::layoutDestinationsHeight() const {
	const qreal fullDest = fullDestinationsHeight();
	if (fullDest <= 0.0)
		return 0.0;
	const qreal fixed = fixedHeight();
	// whole rows, and at least one
	if (m_maxHeight > 0.0 && fixed + fullDest > m_maxHeight)
		return kRowHeight * std::max(1.0, std::floor((m_maxHeight - fixed) / kRowHeight));
	return fullDest;
}

void StationCalloutItem::layout() {
	const qreal fixed = fixedHeight();
	const qreal fullDest = fullDestinationsHeight();
	m_destinationsHeight = layoutDestinationsHeight();
	m_maxScrollOffset = std::max<qreal>(0.0, fullDest - m_destinationsHeight);
	m_scrollOffset = std::clamp(m_scrollOffset, 0.0, m_maxScrollOffset);
	if (!canScroll())
		m_draggingScrollBar = false;
	m_height = fixed + m_destinationsHeight;
}

QRectF StationCalloutItem::cardRect() const {
	return QRectF(-CardWidth / 2.0 + m_shift, m_below ? Gap : -(Gap + m_height), CardWidth, m_height);
}

QRectF StationCalloutItem::destinationsRect() const {
	if (m_destinationsHeight <= 0.0)
		return {};
	const QRectF card = cardRect();
	const qreal top = card.top() + headerHeight() + kSectionGap + kRowHeight;
	return QRectF(card.left(), top, CardWidth, m_destinationsHeight);
}

QRectF StationCalloutItem::scrollBarRect() const {
	if (!canScroll())
		return {};
	const QRectF area = destinationsRect();
	return QRectF(area.right() - kScrollBarInset - kScrollBarWidth, area.top(), kScrollBarWidth, area.height());
}

QRectF StationCalloutItem::scrollThumbRect() const {
	if (!canScroll())
		return {};
	const QRectF track = scrollBarRect();
	const qreal fullDest = fullDestinationsHeight();
	const qreal thumbHeight = std::clamp(track.height() * (m_destinationsHeight / fullDest),
		std::min(kMinThumbHeight, track.height()), track.height());
	const qreal travel = track.height() - thumbHeight;
	const qreal thumbTop = track.top() + (travel > 0.0 ? travel * (m_scrollOffset / m_maxScrollOffset) : 0.0);
	return QRectF(track.left(), thumbTop, track.width(), thumbHeight);
}

QRectF StationCalloutItem::scrollBarHitRect() const {
	const QRectF track = scrollBarRect();
	return track.isEmpty() ? track : track.adjusted(-4.0, 0.0, 4.0, 0.0);
}

void StationCalloutItem::scrollToThumbTop(qreal thumbTop) {
	if (!canScroll())
		return;
	const QRectF track = scrollBarRect();
	const QRectF thumb = scrollThumbRect();
	const qreal travel = track.height() - thumb.height();
	if (travel <= 0.0)
		return;
	const qreal clamped = std::clamp(thumbTop - track.top(), 0.0, travel);
	setScrollOffset(clamped / travel * m_maxScrollOffset);
}

QRectF StationCalloutItem::closeRect() const {
	const QRectF card = cardRect();
	return QRectF(card.right() - 28.0, card.top() + 4.0, 24.0, 24.0);
}

QRectF StationCalloutItem::listRect() const {
	if (!onListPassengers || m_content.destinations.isEmpty())
		return {};
	const QRectF card = cardRect();
	const qreal width = QFontMetricsF(pixelFont(12)).horizontalAdvance(kListText) + 4.0;
	return QRectF(card.right() - kPadding - width, card.top() + headerHeight() + kSectionGap, width, kRowHeight);
}

QString StationCalloutItem::toolTipAt(const QPointF& pos) const {
	const QRectF card = cardRect();
	if (!card.contains(pos) || closeRect().contains(pos))
		return {};
	if (pos.y() < card.top() + headerHeight())
		return m_content.toolTip;
	// the calls end at the bottom of the card
	qreal y = card.bottom() - kBottomPadding;
	for (auto call = m_content.calls.crbegin(); call != m_content.calls.crend() && pos.y() < y; ++call) {
		y -= callHeight(*call);
		if (pos.y() >= y)
			return call->toolTip;
	}
	return {};
}

QRectF StationCalloutItem::boundingRect() const {
	return cardRect().united(QRectF(-6.0, -6.0, 12.0, 12.0)).adjusted(-1.0, -1.0, 1.0, 1.0);
}

QPainterPath StationCalloutItem::shape() const {
	QPainterPath path;
	path.addRoundedRect(cardRect(), kCornerRadius, kCornerRadius);
	return path;
}

void StationCalloutItem::paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) {
	painter->setRenderHint(QPainter::Antialiasing);
	const QRectF card = cardRect();

	// the pointer, from the card to the origin
	QPainterPath pointer;
	const qreal edge = m_below ? card.top() : card.bottom();
	pointer.moveTo(-6.0, edge);
	pointer.lineTo(0.0, 0.0);
	pointer.lineTo(6.0, edge);
	pointer.closeSubpath();
	painter->setPen(QPen(edgeColour(), 1.0));
	painter->setBrush(cardColour());
	painter->drawPath(pointer);
	painter->drawRoundedRect(card, kCornerRadius, kCornerRadius);
	// hide the line of the card where the pointer joins it
	painter->setPen(Qt::NoPen);
	painter->drawRect(QRectF(-5.0, edge + (m_below ? -0.5 : -1.0), 10.0, 1.5));

	const QPointF cross = closeRect().center();
	painter->setPen(QPen(kMuted, 1.5, Qt::SolidLine, Qt::RoundCap));
	painter->drawLine(cross + QPointF(-3.5, -3.5), cross + QPointF(3.5, 3.5));
	painter->drawLine(cross + QPointF(-3.5, 3.5), cross + QPointF(3.5, -3.5));

	const qreal left = card.left() + kPadding;
	const qreal right = card.right() - kPadding;
	// one line of text, at the left or the right of the space between two places
	const auto drawLine = [painter](qreal from, qreal to, qreal top, const QString& text, const QColor& colour, Qt::Alignment side = Qt::AlignLeft) {
		painter->setPen(colour);
		painter->drawText(QRectF(from, top, to - from, kRowHeight), Qt::AlignVCenter | side, text);
	};

	qreal y = card.top() + kTopPadding;
	painter->setFont(pixelFont(13, true));
	const qreal titleRight = right - 22.0;
	drawLine(left, titleRight, y, QFontMetricsF(painter->font()).elidedText(m_content.title, Qt::ElideRight, titleRight - left), Qt::white);
	y += kTitleHeight;
	painter->setFont(pixelFont(12));
	const QFontMetricsF metrics(painter->font());
	painter->setPen(kText);
	painter->drawText(QRectF(left, y + 1.0, right - left, waitingHeight(m_content.waiting)), Qt::TextWordWrap, m_content.waiting);
	y += waitingHeight(m_content.waiting);
	if (!m_content.held.isEmpty())
		drawLine(left, right, y, m_content.held, kAlert);
	y = card.top() + headerHeight();

	if (!m_content.destinations.isEmpty()) {
		y += kSectionGap;
		drawLine(left, right, y, QStringLiteral("Destination"), kMuted);
		if (const QRectF link = listRect(); !link.isEmpty())
			drawLine(link.left(), link.right(), y, kListText, kLink, Qt::AlignRight);
		const QRectF area = destinationsRect();
		// the first destination is the largest
		const int largest = std::max(1, m_content.destinations.first().count);
		painter->save();
		painter->setClipRect(area);
		qreal rowY = area.top() - m_scrollOffset;
		for (const auto& destination : m_content.destinations) {
			if (rowY + kRowHeight > area.top() && rowY < area.bottom()) {
				drawLine(left, left + kNameWidth, rowY, metrics.elidedText(destination.name, Qt::ElideRight, kNameWidth - 6.0), kText);
				painter->fillRect(QRectF(left + kNameWidth, rowY + (kRowHeight - kBarHeight) / 2.0,
									  std::max(1.0, kBarWidth * destination.count / largest), kBarHeight),
					kBar);
				drawLine(left, right, rowY, QString::number(destination.count), kText, Qt::AlignRight);
			}
			rowY += kRowHeight;
		}
		painter->restore();
		if (canScroll()) {
			const qreal radius = kScrollBarWidth / 2.0;
			painter->setPen(Qt::NoPen);
			painter->setBrush(edgeColour());
			painter->drawRoundedRect(scrollBarRect(), radius, radius);
			painter->setBrush(m_draggingScrollBar ? kText : kMuted);
			painter->drawRoundedRect(scrollThumbRect(), radius, radius);
		}
		y = area.bottom();
	}

	if (m_content.calls.isEmpty())
		return;
	const qreal trainLeft = left + 42.0;
	const qreal onRight = right - 34.0;
	const qreal trainRight = onRight - 34.0;
	y += kSectionGap;
	drawLine(left, right, y, QStringLiteral("Recent trains"), kMuted);
	drawLine(left, onRight, y, QStringLiteral("On"), kMuted, Qt::AlignRight);
	drawLine(left, right, y, QStringLiteral("Off"), kMuted, Qt::AlignRight);
	y += kRowHeight;
	for (const auto& call : m_content.calls) {
		drawLine(left, trainLeft, y, call.time, kText);
		// the middle of a long name goes, as the ends tell the trains of a line apart
		drawLine(trainLeft, trainRight, y, metrics.elidedText(call.train, Qt::ElideMiddle, trainRight - trainLeft), kText);
		drawLine(left, onRight, y, call.boarded, kText, Qt::AlignRight);
		drawLine(left, right, y, call.alighted, kText, Qt::AlignRight);
		drawLine(trainLeft, right, y + kNoteHeight, call.leftBehind, kAlert);
		y += callHeight(call);
	}
}

void StationCalloutItem::hoverMoveEvent(QGraphicsSceneHoverEvent* event) {
	m_pointer = event->pos();
	setCursor(closeRect().contains(m_pointer) || listRect().contains(m_pointer) ? Qt::PointingHandCursor : Qt::ArrowCursor);
	setToolTip(toolTipAt(m_pointer));
}

void StationCalloutItem::mousePressEvent(QGraphicsSceneMouseEvent* event) {
	event->accept();
	if (event->button() != Qt::LeftButton)
		return;
	if (closeRect().contains(event->pos()) && onClose) {
		onClose();
		return;
	}
	if (listRect().contains(event->pos())) {
		onListPassengers();
		return;
	}
	if (canScroll() && scrollBarHitRect().contains(event->pos())) {
		m_draggingScrollBar = true;
		const QRectF thumb = scrollThumbRect();
		if (event->pos().y() >= thumb.top() && event->pos().y() <= thumb.bottom())
			m_dragThumbOffset = event->pos().y() - thumb.top();
		else {
			m_dragThumbOffset = thumb.height() / 2.0;
			scrollToThumbTop(event->pos().y() - m_dragThumbOffset);
		}
		update();
	}
}

void StationCalloutItem::mouseMoveEvent(QGraphicsSceneMouseEvent* event) {
	if (m_draggingScrollBar && canScroll()) {
		scrollToThumbTop(event->pos().y() - m_dragThumbOffset);
		event->accept();
		return;
	}
	QGraphicsItem::mouseMoveEvent(event);
}

void StationCalloutItem::mouseReleaseEvent(QGraphicsSceneMouseEvent* event) {
	if (m_draggingScrollBar) {
		m_draggingScrollBar = false;
		update();
		event->accept();
		return;
	}
	QGraphicsItem::mouseReleaseEvent(event);
}

void StationCalloutItem::wheelEvent(QGraphicsSceneWheelEvent* event) {
	if (!canScroll() || !destinationsRect().contains(event->pos())
		|| (event->modifiers() & Qt::ControlModifier)) {
		event->ignore();
		return;
	}
	qreal step = 0.0;
	if (!event->pixelDelta().isNull()) {
		if (event->pixelDelta().y() == 0) {
			event->ignore();
			return;
		}
		step = -static_cast<qreal>(event->pixelDelta().y());
	} else if (event->orientation() == Qt::Vertical && event->delta() != 0) {
		step = -static_cast<qreal>(event->delta()) / 120.0 * (kWheelRowsPerNotch * kRowHeight);
	} else {
		event->ignore();
		return;
	}
	setScrollOffset(m_scrollOffset + step);
	event->accept();
}
