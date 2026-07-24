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

using Painter = std::function<void(Pen &)>;

const QHash<QString, Painter> &painters()
{
    static const QHash<QString, Painter> map = [] {
        QHash<QString, Painter> m;
        // ---- library ----------------------------------------------------------
        m.insert(QStringLiteral("library"), [](Pen &k) {
            // Shelf with three books, one leaning.
            k.rect(3, 4, 3.6, 14, 0.8);
            k.rect(7.6, 6, 3.6, 12, 0.8);
            QPainterPath lean;
            lean.moveTo(13.2, 7.2);
            lean.lineTo(16.6, 6.2);
            lean.lineTo(20.2, 17.6);
            lean.lineTo(16.8, 18.6);
            lean.closeSubpath();
            k.path(lean);
            k.line(2, 20.5, 22, 20.5, 2);
        });
        m.insert(QStringLiteral("book-add"), [](Pen &k) {
            k.book(3, 3, 12, 18);
            k.dot(18, 17, 5);
            k.p->setCompositionMode(QPainter::CompositionMode_Clear);
            k.line(15.6, 17, 20.4, 17, 1.7);
            k.line(18, 14.6, 18, 19.4, 1.7);
            k.p->setCompositionMode(QPainter::CompositionMode_SourceOver);
        });
        m.insert(QStringLiteral("folder-add"), [](Pen &k) {
            QPainterPath pp;
            pp.moveTo(2.5, 7);
            pp.lineTo(2.5, 18.5);
            pp.quadTo(2.5, 19.5, 3.5, 19.5);
            pp.lineTo(13, 19.5);
            pp.moveTo(2.5, 7);
            pp.quadTo(2.5, 5, 4.5, 5);
            pp.lineTo(9, 5);
            pp.lineTo(11, 7);
            pp.lineTo(19.5, 7);
            pp.quadTo(21.5, 7, 21.5, 9);
            pp.lineTo(21.5, 12);
            k.path(pp);
            k.plus(18, 17, 3.5);
        });
        m.insert(QStringLiteral("book-open"), [](Pen &k) { k.openBook(6, 12); });
        m.insert(QStringLiteral("continue"), [](Pen &k) {
            k.openBook(5, 12);
            k.bookmark(14.5, 3, 4, 8, true);
        });
        m.insert(QStringLiteral("edit-info"), [](Pen &k) {
            k.book(3, 3, 12, 18);
            QPainterPath pen;
            pen.moveTo(12.5, 19.5);
            pen.lineTo(13.2, 16.5);
            pen.lineTo(20, 9.7);
            pen.lineTo(22.3, 12);
            pen.lineTo(15.5, 18.8);
            pen.closeSubpath();
            k.p->setCompositionMode(QPainter::CompositionMode_Clear);
            k.path(pen, true);
            k.p->setCompositionMode(QPainter::CompositionMode_SourceOver);
            k.path(pen);
        });
        m.insert(QStringLiteral("favorite"), [](Pen &k) { k.heart(); });
        m.insert(QStringLiteral("favorite-on"), [](Pen &k) { k.heart(12, 12.5, 1.0, true); });
        m.insert(QStringLiteral("collection"), [](Pen &k) {
            // Stack of books lying down.
            k.rect(4, 15.5, 16, 4.5, 1);
            k.rect(6, 10.5, 14, 4.5, 1);
            k.rect(3.5, 5.5, 15, 4.5, 1);
            k.line(7, 17.75, 17, 17.75, 1.1);
        });
        m.insert(QStringLiteral("delete"), [](Pen &k) {
            k.line(4, 6.5, 20, 6.5);
            k.line(9.5, 6.5, 10, 3.5);
            k.line(10, 3.5, 14, 3.5);
            k.line(14, 3.5, 14.5, 6.5);
            QPainterPath pp;
            pp.moveTo(6, 6.5);
            pp.lineTo(7.2, 19.5);
            pp.quadTo(7.4, 21, 9, 21);
            pp.lineTo(15, 21);
            pp.quadTo(16.6, 21, 16.8, 19.5);
            pp.lineTo(18, 6.5);
            k.path(pp);
            k.line(10, 10, 10.3, 17.5, 1.3);
            k.line(14, 10, 13.7, 17.5, 1.3);
        });
        m.insert(QStringLiteral("folder-open"), [](Pen &k) {
            QPainterPath pp;
            pp.moveTo(2.5, 18.5);
            pp.lineTo(2.5, 6.5);
            pp.quadTo(2.5, 4.5, 4.5, 4.5);
            pp.lineTo(8.5, 4.5);
            pp.lineTo(10.5, 6.5);
            pp.lineTo(17.5, 6.5);
            pp.quadTo(19.5, 6.5, 19.5, 8.5);
            pp.lineTo(19.5, 10);
            k.path(pp);
            k.poly(QPolygonF{{2.5, 19.5}, {6, 10}, {22, 10}, {18.5, 19.5}}, true);
        });
        m.insert(QStringLiteral("view-covers"), [](Pen &k) {
            k.rect(3, 4, 7.5, 10, 1);
            k.rect(13.5, 4, 7.5, 10, 1);
            k.line(2, 17.5, 22, 17.5, 2);
            k.line(4.5, 20.5, 9, 20.5, 1.3);
            k.line(15, 20.5, 19.5, 20.5, 1.3);
        });
        m.insert(QStringLiteral("view-spines"), [](Pen &k) {
            k.rect(3, 5, 3.4, 14, 0.7);
            k.rect(7.4, 3, 3.4, 16, 0.7);
            k.rect(11.8, 6, 3.4, 13, 0.7);
            k.rect(16.2, 4, 3.4, 15, 0.7);
            k.line(2, 21, 22, 21, 2);
            k.line(4.7, 8, 4.7, 11, 1);
            k.line(9.1, 6, 9.1, 10, 1);
            k.line(13.5, 9, 13.5, 12, 1);
            k.line(17.9, 7, 17.9, 11, 1);
        });
        m.insert(QStringLiteral("size-large"), [](Pen &k) {
            k.rect(4, 3, 11, 16, 1);
            k.line(2, 21, 22, 21, 2);
            k.rect(17, 12, 4, 7, 0.6);
        });
        m.insert(QStringLiteral("size-small"), [](Pen &k) {
            k.rect(4, 11, 6, 8, 0.8);
            k.rect(12, 9, 6, 10, 0.8);
            k.line(2, 21, 22, 21, 2);
        });
        m.insert(QStringLiteral("sort-title"), [](Pen &k) {
            k.text(QStringLiteral("A"), QRectF(1, 0, 12, 12), 10, QFont::Bold);
            k.text(QStringLiteral("Z"), QRectF(1, 11, 12, 12), 10, QFont::Bold);
            k.line(18, 4, 18, 19.5);
            k.head(18, 20, 90, 3.5);
        });
        m.insert(QStringLiteral("sort-author"), [](Pen &k) {
            k.circle(9, 7.5, 3.6);
            QPainterPath pp;
            pp.moveTo(2.5, 20);
            pp.cubicTo(3, 13.5, 15, 13.5, 15.5, 20);
            k.path(pp);
            k.line(19, 4, 19, 19.5);
            k.head(19, 20, 90, 3.2);
        });
        m.insert(QStringLiteral("sort-recent"), [](Pen &k) {
            k.circle(12, 12, 8.5);
            k.line(12, 7, 12, 12);
            k.line(12, 12, 15.5, 14);
        });
        m.insert(QStringLiteral("sort-added"), [](Pen &k) {
            k.rect(3.5, 5, 17, 15, 1.8);
            k.line(3.5, 9.5, 20.5, 9.5);
            k.line(8, 3, 8, 6.5);
            k.line(16, 3, 16, 6.5);
            k.plus(12, 14.7, 2.8);
        });
        m.insert(QStringLiteral("wood"), [](Pen &k) {
            k.rect(3, 3, 18, 18, 2);
            QPainterPath g;
            g.moveTo(7, 3);
            g.cubicTo(5, 9, 10, 13, 7.5, 21);
            g.moveTo(12, 3);
            g.cubicTo(14, 8, 10, 12, 13, 21);
            g.moveTo(17, 3);
            g.cubicTo(15.5, 10, 19, 14, 16.5, 21);
            k.p->setPen(QPen(k.c, 1.1, Qt::SolidLine, Qt::RoundCap));
            k.p->drawPath(g);
        });
        m.insert(QStringLiteral("titles"), [](Pen &k) {
            k.rect(5, 2.5, 14, 13, 1);
            k.line(4, 19, 20, 19, 1.7);
            k.line(7, 22, 17, 22, 1.4);
        });
        m.insert(QStringLiteral("info"), [](Pen &k) {
            k.circle(12, 12, 9);
            k.dot(12, 7.6, 1.3);
            k.line(12, 11, 12, 17, 2);
        });
        m.insert(QStringLiteral("language"), [](Pen &k) {
            k.circle(12, 12, 9);
            k.p->drawEllipse(QPointF(12, 12), 4, 9);
            k.line(3, 12, 21, 12, 1.3);
            k.line(4.5, 7.5, 19.5, 7.5, 1.1);
            k.line(4.5, 16.5, 19.5, 16.5, 1.1);
        });
        m.insert(QStringLiteral("search"), [](Pen &k) {
            k.circle(10, 10, 6);
            k.line(14.4, 14.4, 20.5, 20.5, 2.2);
        });
        m.insert(QStringLiteral("refresh"), [](Pen &k) {
            k.stroke();
            k.p->drawArc(QRectF(4, 4, 16, 16), 60 * 16, 280 * 16);
            k.head(16.2, 5.1, -30, 3.4);
        });
        // ---- reading ----------------------------------------------------------
        m.insert(QStringLiteral("go-previous"), [](Pen &k) {
            k.line(19, 12, 5.5, 12, 2);
            k.head(5, 12, 180, 6);
        });
        m.insert(QStringLiteral("go-next"), [](Pen &k) {
            k.line(5, 12, 18.5, 12, 2);
            k.head(19, 12, 0, 6);
        });
        m.insert(QStringLiteral("history-back"), [](Pen &k) {
            QPainterPath pp;
            pp.moveTo(19, 18);
            pp.cubicTo(19, 10, 14, 8, 6.5, 8);
            k.path(pp);
            k.head(5.5, 8, 180, 4.5);
        });
        m.insert(QStringLiteral("history-forward"), [](Pen &k) {
            QPainterPath pp;
            pp.moveTo(5, 18);
            pp.cubicTo(5, 10, 10, 8, 17.5, 8);
            k.path(pp);
            k.head(18.5, 8, 0, 4.5);
        });
        m.insert(QStringLiteral("go-first"), [](Pen &k) {
            k.line(5, 5, 5, 19, 2);
            k.poly(QPolygonF{{18, 5}, {9.5, 12}, {18, 19}});
        });
        m.insert(QStringLiteral("go-last"), [](Pen &k) {
            k.line(19, 5, 19, 19, 2);
            k.poly(QPolygonF{{6, 5}, {14.5, 12}, {6, 19}});
        });
        m.insert(QStringLiteral("go-up"), [](Pen &k) { k.poly(QPolygonF{{5, 15}, {12, 8}, {19, 15}}); });
        m.insert(QStringLiteral("go-down"), [](Pen &k) { k.poly(QPolygonF{{5, 9}, {12, 16}, {19, 9}}); });
        m.insert(QStringLiteral("go-to"), [](Pen &k) {
            k.page(4, 3, 13, 18);
            k.line(9, 13, 20, 13, 1.8);
            k.head(21, 13, 0, 4);
        });
        m.insert(QStringLiteral("contents"), [](Pen &k) {
            k.dot(4.5, 6, 1.2);
            k.line(8, 6, 20, 6);
            k.dot(8, 12, 1.2);
            k.line(11.5, 12, 20, 12);
            k.dot(8, 18, 1.2);
            k.line(11.5, 18, 20, 18);
        });
        m.insert(QStringLiteral("bookmark"), [](Pen &k) { k.bookmark(6.5, 3, 11, 18); });
        m.insert(QStringLiteral("bookmark-on"), [](Pen &k) { k.bookmark(6.5, 3, 11, 18, true); });
        m.insert(QStringLiteral("bookmarks"), [](Pen &k) {
            k.bookmark(4, 5, 9, 16);
            k.poly(QPolygonF{{8, 3}, {18, 3}, {18, 18}, {15.5, 16}});
        });
        m.insert(QStringLiteral("page-single"), [](Pen &k) {
            k.rect(6, 3, 12, 18, 1.2);
            k.textLines(8.5, 7.5, {7, 7, 5}, 3.5);
        });
        m.insert(QStringLiteral("page-double"), [](Pen &k) { k.openBook(5, 14); });
        m.insert(QStringLiteral("page-auto"), [](Pen &k) {
            k.rect(2.5, 6, 19, 12, 1.5);
            k.line(12, 6, 12, 18, 1.2);
            k.head(5.5, 12, 180, 2.6);
            k.head(18.5, 12, 0, 2.6);
        });
        m.insert(QStringLiteral("turn-curl"), [](Pen &k) {
            QPainterPath pp;
            pp.moveTo(4, 3);
            pp.lineTo(20, 3);
            pp.lineTo(20, 13);
            pp.moveTo(4, 3);
            pp.lineTo(4, 21);
            pp.lineTo(12, 21);
            k.path(pp);
            QPainterPath curl;
            curl.moveTo(20, 13);
            curl.quadTo(14.5, 14, 12, 21);
            curl.quadTo(14, 16.5, 20, 13);
            k.path(curl);
            QPainterPath fold;
            fold.moveTo(20, 13);
            fold.cubicTo(17, 18, 15, 19, 12, 21);
            k.path(fold);
        });
        m.insert(QStringLiteral("turn-slide"), [](Pen &k) {
            k.rect(3, 5, 9, 14, 1);
            k.rect(14, 5, 7, 14, 1);
            k.line(6, 2, 18, 2, 1.2);
            k.head(19, 2, 0, 2.4);
        });
        m.insert(QStringLiteral("turn-fade"), [](Pen &k) {
            k.rect(3, 3, 12, 15, 1.2);
            k.p->setOpacity(0.55);
            k.rect(9, 6, 12, 15, 1.2);
            k.p->setOpacity(1.0);
        });
        m.insert(QStringLiteral("turn-none"), [](Pen &k) {
            k.rect(5, 3, 14, 18, 1.2);
            k.textLines(8, 8, {8, 8, 6}, 4);
        });
        m.insert(QStringLiteral("speed"), [](Pen &k) {
            k.stroke();
            k.p->drawArc(QRectF(3, 5, 18, 18), 0, 180 * 16);
            k.line(12, 14, 16.5, 8.5, 2);
            k.dot(12, 14, 1.8);
        });
        m.insert(QStringLiteral("theme-day"), [](Pen &k) {
            k.circle(12, 12, 4);
            for (int i = 0; i < 8; ++i) {
                const qreal a = qDegreesToRadians(i * 45.0);
                k.line(12 + 6.5 * std::cos(a), 12 + 6.5 * std::sin(a), 12 + 9 * std::cos(a), 12 + 9 * std::sin(a));
            }
        });
        m.insert(QStringLiteral("theme-sepia"), [](Pen &k) {
            k.page(5, 3, 14, 18);
            k.text(QStringLiteral("S"), QRectF(5, 7, 14, 14), 11, QFont::Bold, true);
        });
        m.insert(QStringLiteral("theme-night"), [](Pen &k) {
            QPainterPath moon;
            moon.addEllipse(QPointF(11, 12.5), 8, 8);
            QPainterPath bite;
            bite.addEllipse(QPointF(16, 8.5), 7, 7);
            k.path(moon.subtracted(bite), true);
            k.star(18.5, 16, 2.6, true);
        });
        m.insert(QStringLiteral("zoom-fit"), [](Pen &k) {
            k.line(3, 8, 3, 3);
            k.line(3, 3, 8, 3);
            k.line(16, 3, 21, 3);
            k.line(21, 3, 21, 8);
            k.line(21, 16, 21, 21);
            k.line(21, 21, 16, 21);
            k.line(8, 21, 3, 21);
            k.line(3, 21, 3, 16);
            k.rect(8, 7, 8, 10, 0.8);
        });
        m.insert(QStringLiteral("zoom-in"), [](Pen &k) {
            k.circle(10, 10, 6.5);
            k.line(14.8, 14.8, 20.5, 20.5, 2.2);
            k.plus(10, 10, 3);
        });
        m.insert(QStringLiteral("zoom-out"), [](Pen &k) {
            k.circle(10, 10, 6.5);
            k.line(14.8, 14.8, 20.5, 20.5, 2.2);
            k.line(7, 10, 13, 10, 1.9);
        });
        m.insert(QStringLiteral("fullscreen"), [](Pen &k) {
            k.line(3, 9, 3, 3);
            k.line(3, 3, 9, 3);
            k.line(3, 3, 9, 9);
            k.line(15, 3, 21, 3);
            k.line(21, 3, 21, 9);
            k.line(21, 3, 15, 9);
            k.line(21, 15, 21, 21);
            k.line(21, 21, 15, 21);
            k.line(21, 21, 15, 15);
            k.line(9, 21, 3, 21);
            k.line(3, 21, 3, 15);
            k.line(3, 21, 9, 15);
        });
        m.insert(QStringLiteral("font"), [](Pen &k) {
            k.text(QStringLiteral("A"), QRectF(0, 1, 15, 22), 18, QFont::DemiBold, true);
            k.text(QStringLiteral("a"), QRectF(12, 6, 12, 16), 13, QFont::DemiBold);
        });
        m.insert(QStringLiteral("font-larger"), [](Pen &k) {
            k.text(QStringLiteral("A"), QRectF(0, 3, 17, 20), 17, QFont::DemiBold);
            k.line(17, 8, 23, 8, 1.6);
            k.line(20, 5, 20, 11, 1.6);
        });
        m.insert(QStringLiteral("font-smaller"), [](Pen &k) {
            k.text(QStringLiteral("A"), QRectF(0, 6, 15, 17), 13, QFont::DemiBold);
            k.line(16, 8, 22, 8, 1.6);
        });
        m.insert(QStringLiteral("line-spacing"), [](Pen &k) {
            k.textLines(11, 6, {10, 10, 10}, 6);
            k.line(5, 4, 5, 20, 1.4);
            k.head(5, 3.5, -90, 3);
            k.head(5, 20.5, 90, 3);
        });
        m.insert(QStringLiteral("margins"), [](Pen &k) {
            k.rect(3, 3, 18, 18, 1.5);
            k.p->setPen(QPen(k.c, 1.1, Qt::DashLine));
            k.p->drawRect(QRectF(7, 7, 10, 10));
        });
        m.insert(QStringLiteral("justify"), [](Pen &k) { k.textLines(4, 6, {16, 16, 16, 16}); });
        m.insert(QStringLiteral("publisher-styles"), [](Pen &k) {
            QPainterPath brush;
            brush.moveTo(20.5, 3.5);
            brush.lineTo(11, 13);
            k.path(brush);
            QPainterPath tip;
            tip.moveTo(11.5, 12.5);
            tip.cubicTo(8, 11, 5, 14, 5.5, 17);
            tip.cubicTo(5.5, 19, 4.5, 20, 3, 20.5);
            tip.cubicTo(8, 21.5, 13, 19.5, 11.5, 12.5);
            k.path(tip, true);
        });
        m.insert(QStringLiteral("highlighter"), [](Pen &k) {
            // Marker pen above a marked line.
            QPainterPath body;
            body.moveTo(9, 14);
            body.lineTo(17.5, 3.5);
            body.lineTo(21, 6.5);
            body.lineTo(12.5, 17);
            body.closeSubpath();
            k.path(body);
            k.poly(QPolygonF{{9, 14}, {12.5, 17}, {10, 18.5}, {7.5, 16}}, true, true);
            k.line(3, 21, 21, 21, 2.6);
        });
        m.insert(QStringLiteral("note"), [](Pen &k) {
            k.rect(4, 4, 16, 16, 2);
            k.textLines(7.5, 9, {9, 9, 6}, 3.6);
        });
        m.insert(QStringLiteral("copy"), [](Pen &k) {
            k.rect(8, 7, 11, 14, 1.5);
            k.line(5, 17, 5, 4.5);
            k.line(5, 4.5, 14, 4.5);
        });
        m.insert(QStringLiteral("sound"), [](Pen &k) {
            k.poly(QPolygonF{{3, 9.5}, {7, 9.5}, {12, 5}, {12, 19}, {7, 14.5}, {3, 14.5}}, true);
            k.stroke();
            k.p->drawArc(QRectF(10, 7.5, 7, 9), -60 * 16, 120 * 16);
            k.p->drawArc(QRectF(10, 4, 11, 16), -60 * 16, 120 * 16);
        });
        m.insert(QStringLiteral("sidebar"), [](Pen &k) {
            k.rect(3, 4, 18, 16, 2);
            k.line(9, 4, 9, 20, 1.5);
            k.line(5, 8, 7, 8, 1.3);
            k.line(5, 11, 7, 11, 1.3);
            k.line(5, 14, 7, 14, 1.3);
        });
        m.insert(QStringLiteral("close"), [](Pen &k) {
            k.line(6, 6, 18, 18, 2);
            k.line(18, 6, 6, 18, 2);
        });
        m.insert(QStringLiteral("pages"), [](Pen &k) {
            k.rect(7, 3, 13, 16, 1.2);
            k.line(4, 6.5, 4, 21);
            k.line(4, 21, 16.5, 21);
        });
        return m;
    }();
    return map;
}

} // namespace

bool has(const QString &name)
{
    return painters().contains(name);
}

bool paint(QPainter *painter, const QString &name, const QRectF &rect, const QColor &color)
{
    const auto it = painters().constFind(name);
    if (it == painters().constEnd())
        return false;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setRenderHint(QPainter::TextAntialiasing);
    painter->translate(rect.topLeft());
    painter->scale(rect.width() / 24.0, rect.height() / 24.0);
    Pen pen{painter, color};
    (*it)(pen);
    painter->restore();
    return true;
}

} // namespace DBooks::Icons
