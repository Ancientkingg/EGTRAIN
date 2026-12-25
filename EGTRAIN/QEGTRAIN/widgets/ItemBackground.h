#pragma once

#include <QBrush>
#include <QModelIndex>
#include <QPainter>
#include <QStyleOptionViewItem>
#include <QVariant>

/// Fills the cell of an item with its Qt::BackgroundRole, if it has one. The macOS style ignores the background of an item
/// once the style sheet styles view items, so a delegate whose items have a background calls this before it paints them.
inline void paintItemBackground(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) {
	const QBrush background = index.data(Qt::BackgroundRole).value<QBrush>();
	if (background.style() != Qt::NoBrush)
		painter->fillRect(option.rect, background);
}
