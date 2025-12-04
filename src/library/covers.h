// SPDX-License-Identifier: GPL-3.0-or-later
// Cover pictures: the book's own cover, or a cloth-bound cover drawn from
// its title and author when it has none; spines for the spine view.
#pragma once

#include <QColor>
#include <QImage>
#include <QPixmap>

class QPainter;

namespace DBooks {

struct Book;

namespace Covers {

// Average colour of the picture, weighted towards saturated pixels.
QColor dominantColor(const QImage &image);
// A cloth colour chosen from the text (stable for the same book).
QColor colorFor(const QString &text);
// Drawn cover for books without a picture (size in device pixels).
QImage generated(const Book &book, const QSize &size);
// The book's cover (own or drawn), scaled to height in device pixels.
QImage forBook(const Book &book, int height);
// Spine of a book standing on the shelf (rect in logical pixels).
void paintSpine(QPainter *p, const QRectF &rect, const Book &book, qreal light = 0);

} // namespace Covers
} // namespace DBooks
