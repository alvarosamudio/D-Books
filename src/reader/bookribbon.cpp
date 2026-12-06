// SPDX-License-Identifier: GPL-3.0-or-later
#include "bookribbon.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QtMath>

#include <cmath>

namespace DBooks {

BookRibbon BookRibbon::forPage(const QRectF &page)
{
    BookRibbon r;
    r.width = qBound<qreal>(4, page.width() * 0.032, 12);
    const qreal tail = qBound<qreal>(8, page.height() * 0.035, 22);
    const qreal spine = page.left();
    // Close to the fold, clear of the text, until the bottom margin, where
    // it bends out over the edge.
    r.top = QPointF(spine + r.width * 0.7, page.top() - 3);
    r.bend = QPointF(spine + r.width * 0.6, page.bottom() - page.height() * 0.04);
    r.end = QPointF(spine + r.width * 1.6 + page.width() * 0.02, page.bottom() + tail);
    return r;
}

QColor BookRibbon::colorFor(const QColor &board)
{
    const float hue = board.hslHueF();
    const bool reddish = board.hslSaturationF() > 0.25f && hue >= 0 && (hue < 0.07f || hue > 0.92f);
    return reddish ? QColor(196, 158, 62) : QColor(158, 28, 40);
}

void BookRibbon::paint(QPainter &p, const QColor &color, qreal length) const
{
    length = qBound<qreal>(0, length, 1);
    if (length <= 0)
        return;
    // Centre line: a quadratic curve, sampled up to the laid-down length.
    const int steps = 32;
    QList<QPointF> line;
    QList<QPointF> normals;
    auto at = [this](qreal t) {
        const qreal u = 1 - t;
        return top * (u * u) + bend * (2 * u * t) + end * (t * t);
    };
    auto tangent = [this](qreal t) {
        const QPointF d = (bend - top) * (2 * (1 - t)) + (end - bend) * (2 * t);
        const qreal len = std::hypot(d.x(), d.y());
        return len > 0 ? d / len : QPointF(0, 1);
    };
    for (int i = 0; i <= steps; ++i) {
        const qreal t = length * i / steps;
        const QPointF d = tangent(t);
        line << at(t);
        normals << QPointF(-d.y(), d.x());
    }
    const qreal half = width / 2;
    QPolygonF shape;
    for (int i = 0; i < line.size(); ++i)
        shape << line[i] + normals[i] * half;
    // The cut end: a swallowtail notch.
    const QPointF tip = line.last();
    const QPointF dir = tangent(length);
    shape << tip - dir * (width * 0.6);
    for (int i = line.size() - 1; i >= 0; --i)
        shape << line[i] - normals[i] * half;

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    // Soft shadow on the page.
    p.setBrush(QColor(0, 0, 0, 45));
    p.drawPolygon(shape.translated(1.2, 1.8));
    p.setBrush(color);
    p.drawPolygon(shape);
    // Satin sheen along one side, and the woven edges.
    QPainterPath sheen;
    sheen.moveTo(line.first() + normals.first() * half * 0.35);
    for (int i = 1; i < line.size(); ++i)
        sheen.lineTo(line[i] + normals[i] * half * 0.35);
    QColor light = color.lighter(160);
    light.setAlpha(110);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(light, qMax<qreal>(1, width * 0.22), Qt::SolidLine, Qt::FlatCap));
    p.drawPath(sheen);
    p.setPen(QPen(color.darker(150), 0.8));
    p.drawPolygon(shape);
    p.restore();
}

} // namespace DBooks
