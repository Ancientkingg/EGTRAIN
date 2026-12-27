#pragma once

#include <QLayout>
#include <QList>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QWidget>

#include <algorithm>

/// Layout without margins that sets its items beside each other, each at the width of its size hint, and starts a new row
/// where the next one does not fit. An item wider than the layout gets the width of the layout and the height that it needs
/// at that width, so a flow in a flow wraps too.
class FlowLayout : public QLayout {
public:
	/// An empty layout with `columnGap` between the items of a row and `rowGap` between the rows.
	FlowLayout(int columnGap, int rowGap, QWidget* parent = nullptr)
		: QLayout(parent), m_columnGap(columnGap), m_rowGap(rowGap) {
		setContentsMargins(0, 0, 0, 0);
	}
	~FlowLayout() override { qDeleteAll(m_items); }

	/// Puts `item` after the others and takes ownership of it. The layout becomes invalid, so that a window that is hidden now
	/// gives the item its place when it shows.
	void addItem(QLayoutItem* item) override {
		m_items.append(item);
		invalidate();
	}
	/// The number of items.
	int count() const override { return static_cast<int>(m_items.size()); }
	/// The item at `index`, or null when there is none.
	QLayoutItem* itemAt(int index) const override { return m_items.value(index); }
	/// Removes the item at `index` and gives it to the caller; null when there is none.
	QLayoutItem* takeAt(int index) override { return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr; }

	/// None: the layout has no use for more room than its size hint.
	Qt::Orientations expandingDirections() const override { return {}; }
	/// True, since a narrower layout has more rows.
	bool hasHeightForWidth() const override { return true; }
	/// The height of the rows that the items make at `width`.
	int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), false); }
	/// The size of all items in one row.
	QSize sizeHint() const override {
		QSize row(0, 0);
		for (const QLayoutItem* item : m_items)
			if (!item->isEmpty()) {
				const QSize hint = item->sizeHint();
				row = QSize(row.width() + (row.width() > 0 ? m_columnGap : 0) + hint.width(), std::max(row.height(), hint.height()));
			}
		return row;
	}
	/// The size that holds each item at its smallest.
	QSize minimumSize() const override {
		QSize smallest(0, 0);
		for (const QLayoutItem* item : m_items)
			if (!item->isEmpty())
				smallest = smallest.expandedTo(item->minimumSize());
		return smallest;
	}
	/// Places the items in rows from the top left of `rect`.
	void setGeometry(const QRect& rect) override {
		QLayout::setGeometry(rect);
		arrange(rect, true);
	}

private:
	// Goes through the rows of the items in the width of rect, places the items when asked, and returns the height of the rows.
	int arrange(const QRect& rect, bool place) const {
		int x = 0;
		int y = 0;
		int rowHeight = 0;
		for (QLayoutItem* item : m_items) {
			if (item->isEmpty())
				continue;
			const int width = std::min(item->sizeHint().width(), rect.width());
			const int height = item->hasHeightForWidth() ? item->heightForWidth(width) : item->sizeHint().height();
			if (x > 0 && x + width > rect.width()) {
				x = 0;
				y += rowHeight + m_rowGap;
				rowHeight = 0;
			}
			if (place)
				item->setGeometry(QRect(rect.topLeft() + QPoint(x, y), QSize(width, height)));
			x += width + m_columnGap;
			rowHeight = std::max(rowHeight, height);
		}
		return y + rowHeight;
	}

	QList<QLayoutItem*> m_items;
	const int m_columnGap;
	const int m_rowGap;
};
