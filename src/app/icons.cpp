// SPDX-License-Identifier: GPL-3.0-or-later
#include "icons.h"

#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

#include <cmath>
#include <functional>

namespace DBooks::Icons {

namespace {

// Small drawing kit working in 24x24 icon units.
struct Pen {
    QPainter *p;
    QColor c;
    qreal w = 1.7;

    void stroke(qreal width = -1)
    {
        p->setPen(QPen(c, width > 0 ? width : w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);
    }
    void fill()
    {
        p->setPen(Qt::NoPen);
        p->setBrush(c);
    }
    void line(qreal x1, qreal y1, qreal x2, qreal y2, qreal width = -1)
    {
        stroke(width);
        p->drawLine(QPointF(x1, y1), QPointF(x2, y2));
    }
    void rect(qreal x, qreal y, qreal w_, qreal h, qreal r = 1.5)
    {
        stroke();
        p->drawRoundedRect(QRectF(x, y, w_, h), r, r);
    }
    void fillRect(qreal x, qreal y, qreal w_, qreal h, qreal r = 0.8)
    {
        fill();
        p->drawRoundedRect(QRectF(x, y, w_, h), r, r);
    }
    void circle(qreal cx, qreal cy, qreal r)
    {
        stroke();
        p->drawEllipse(QPointF(cx, cy), r, r);
    }
    void dot(qreal cx, qreal cy, qreal r = 1.3)
    {
        fill();
        p->drawEllipse(QPointF(cx, cy), r, r);
    }
    void poly(const QPolygonF &pts, bool closed = false, bool filled = false)
    {
        if (filled) {
            fill();
            p->drawPolygon(pts);
        } else {
            stroke();
            closed ? p->drawPolygon(pts) : p->drawPolyline(pts);
        }
    }
    void path(const QPainterPath &pp, bool filled = false)
    {
        filled ? fill() : stroke();
        p->drawPath(pp);
    }
    void text(const QString &t, const QRectF &r, qreal size, int weight = QFont::Bold, bool serif = false)
    {
        QFont f = QGuiApplication::font();
        if (serif)
            f.setFamilies({QStringLiteral("Noto Serif"), QStringLiteral("DejaVu Serif"), QStringLiteral("serif")});
        f.setPixelSize(int(size));
        f.setWeight(QFont::Weight(weight));
        p->setFont(f);
        p->setPen(c);
        p->drawText(r, Qt::AlignCenter, t);
    }
    // Arrow head at (x, y) pointing in direction angle (degrees, 0 = right).
    void head(qreal x, qreal y, qreal angle, qreal size = 3.2)
    {
        const qreal a = qDegreesToRadians(angle);
        const QPointF tip(x, y);
        const QPointF l = tip - QPointF(std::cos(a - 0.6), std::sin(a - 0.6)) * size;
        const QPointF r = tip - QPointF(std::cos(a + 0.6), std::sin(a + 0.6)) * size;
        poly(QPolygonF{l, tip, r});
    }
    void plus(qreal cx, qreal cy, qreal r = 3)
    {
        line(cx - r, cy, cx + r, cy, 1.9);
        line(cx, cy - r, cx, cy + r, 1.9);
    }
    // Closed book seen from the front, spine on the left.
    void book(qreal x = 5, qreal y = 3, qreal w_ = 14, qreal h = 18)
    {
        QPainterPath pp;
        pp.moveTo(x + 2, y);
        pp.lineTo(x + w_, y);
        pp.lineTo(x + w_, y + h - 3);
        pp.lineTo(x + 2.5, y + h - 3);
        pp.quadTo(x, y + h - 3, x, y + h - 1.5 - 1.5);
        pp.lineTo(x, y + 2);
        pp.quadTo(x, y, x + 2, y);
        path(pp);
        QPainterPath foot;
        foot.moveTo(x + w_, y + h - 3);
        foot.lineTo(x + w_, y + h);
        foot.lineTo(x + 2.5, y + h);
        foot.quadTo(x, y + h, x, y + h - 1.5);
        path(foot);
        line(x + 3.2, y, x + 3.2, y + h - 3, 1.2);
    }
    // Open book seen from above.
    void openBook(qreal y = 6, qreal h = 13)
    {
        QPainterPath l;
        l.moveTo(12, y + 1.5);
        l.cubicTo(9.5, y - 0.5, 5.5, y - 0.5, 2.5, y + 0.5);
        l.lineTo(2.5, y + h);
        l.cubicTo(5.5, y + h - 1, 9.5, y + h - 1, 12, y + h + 0.8);
        path(l);
        QPainterPath r;
        r.moveTo(12, y + 1.5);
        r.cubicTo(14.5, y - 0.5, 18.5, y - 0.5, 21.5, y + 0.5);
        r.lineTo(21.5, y + h);
        r.cubicTo(18.5, y + h - 1, 14.5, y + h - 1, 12, y + h + 0.8);
        path(r);
        line(12, y + 1.5, 12, y + h + 0.8, 1.3);
    }
    void page(qreal x = 5, qreal y = 3, qreal w_ = 14, qreal h = 18)
    {
        QPainterPath pp;
        pp.moveTo(x + 1.5, y);
        pp.lineTo(x + w_ - 4, y);
        pp.lineTo(x + w_, y + 4);
        pp.lineTo(x + w_, y + h - 1.5);
        pp.quadTo(x + w_, y + h, x + w_ - 1.5, y + h);
        pp.lineTo(x + 1.5, y + h);
        pp.quadTo(x, y + h, x, y + h - 1.5);
        pp.lineTo(x, y + 1.5);
        pp.quadTo(x, y, x + 1.5, y);
        path(pp);
        line(x + w_ - 4, y, x + w_ - 4, y + 4);
        line(x + w_ - 4, y + 4, x + w_, y + 4);
    }
    void textLines(qreal x, qreal y, const QList<qreal> &widths, qreal gap = 4.5)
    {
        for (int i = 0; i < widths.size(); ++i)
            line(x, y + i * gap, x + widths[i], y + i * gap);
    }
    void heart(qreal cx = 12, qreal cy = 12.5, qreal s = 1.0, bool filled = false)
    {
        QPainterPath pp;
        pp.moveTo(cx, cy + 7 * s);
        pp.cubicTo(cx - 9 * s, cy + 1 * s, cx - 7.5 * s, cy - 7.5 * s, cx, cy - 3.5 * s);
        pp.cubicTo(cx + 7.5 * s, cy - 7.5 * s, cx + 9 * s, cy + 1 * s, cx, cy + 7 * s);
        path(pp, filled);
    }
    void star(qreal cx, qreal cy, qreal r, bool filled = false)
    {
        QPolygonF pts;
        for (int i = 0; i < 10; ++i) {
            const qreal a = qDegreesToRadians(-90.0 + i * 36.0);
            const qreal rr = (i % 2) ? r * 0.45 : r;
            pts << QPointF(cx + rr * std::cos(a), cy + rr * std::sin(a));
        }
        poly(pts, true, filled);
    }
    void bookmark(qreal x, qreal y, qreal w_, qreal h, bool filled = false)
    {
        poly(QPolygonF{{x, y}, {x + w_, y}, {x + w_, y + h}, {x + w_ / 2, y + h - w_ * 0.55}, {x, y + h}}, true,
             filled);
    }
};

} // namespace DBooks::Icons
