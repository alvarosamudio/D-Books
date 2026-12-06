// SPDX-License-Identifier: GPL-3.0-or-later
// The ribbon bookmark sewn into the spine: it lies in the fold of the page
// where the reader stopped and its tail hangs out at the foot of the book.
#pragma once

#include <QColor>
#include <QPointF>
#include <QRectF>

class QPainter;

namespace DBooks {

struct BookRibbon {
    QPointF top;  // where it leaves the headband, over the spine
    QPointF bend; // control point: it runs down the fold...
    QPointF end;  // ...and leaves the book at the foot
    qreal width = 8;

    // The ribbon on a page whose left edge is the spine.
    static BookRibbon forPage(const QRectF &page);
    // A satin colour that stands out from the board.
    static QColor colorFor(const QColor &board);
    // length: how much of it is laid down, from the headband (0..1).
    void paint(QPainter &p, const QColor &color, qreal length = 1) const;
};

} // namespace DBooks
