// SPDX-License-Identifier: GPL-3.0-or-later
#include "openanimation.h"
#include "bookribbon.h"

#include <QLinearGradient>
#include <QPainter>
#include <QtMath>

namespace DBooks {

OpenAnimation::OpenAnimation(QWidget *parent, const QPixmap &background, const QPixmap &cover, const QRectF &from,
                             const QRectF &to, const QColor &paper, const QColor &board, bool opening, bool swing)
    : QWidget(parent)
    , m_background(background)
    , m_cover(cover)
    , m_from(from)
    , m_to(to)
    , m_paper(paper)
    , m_board(board)
    , m_opening(opening)
    , m_swing(swing)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setGeometry(parent->rect());
    connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_t = v.toReal();
        update();
    });
    connect(&m_anim, &QVariantAnimation::finished, this, &OpenAnimation::finished);
}

void OpenAnimation::start(int ms)
{
    m_anim.setDuration(ms);
    m_anim.setStartValue(m_opening ? 0.0 : 1.0);
    m_anim.setEndValue(m_opening ? 1.0 : 0.0);
    m_anim.setEasingCurve(QEasingCurve::InOutCubic);
    show();
    raise();
    m_anim.start();
}

void OpenAnimation::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    auto smooth = [](qreal a, qreal b, qreal x) {
        const qreal t = qBound<qreal>(0, (x - a) / (b - a), 1);
        return t * t * (3 - 2 * t);
    };
    // The view being left fades away, revealing the one below: the shelf
    // while the cover swings open; the open book once it has closed and flies.
    const qreal progress = m_opening ? m_t : 1 - m_t;
    const qreal reveal = m_opening ? smooth(0.62, 1.0, progress) : smooth(0.35, 0.75, progress);
    p.setOpacity(1 - reveal);
    p.drawPixmap(rect(), m_background);
    // Room darkens as the book comes closer.
    p.fillRect(rect(), QColor(0, 0, 0, int(150 * qMin<qreal>(1, m_t * 1.4) * (1 - reveal * (m_opening ? 0 : 1)))));
    // The book itself fades in the last moment, onto the real page or shelf.
    p.setOpacity(m_opening ? 1 - smooth(0.85, 1.0, m_t) : 1 - smooth(0.9, 1.0, progress));
    // First half: fly and grow; second half: the cover swings open.
    // A closed book only flies; an open one also swings its cover open.
    const qreal fly = m_swing ? qMin<qreal>(1, m_t / 0.55) : m_t;
    const qreal swing = m_swing ? qBound<qreal>(0, (m_t - 0.45) / 0.55, 1) : 0;
    const qreal e = fly * fly * (3 - 2 * fly);
    const QRectF r(m_from.left() + (m_to.left() - m_from.left()) * e, m_from.top() + (m_to.top() - m_from.top()) * e,
                   m_from.width() + (m_to.width() - m_from.width()) * e, m_from.height() + (m_to.height() - m_from.height()) * e);
    // Shadow under the book.
    for (int i = 6; i >= 1; --i) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 20));
        p.drawRoundedRect(r.adjusted(-i * 2.0, -i, i * 2.0, i * 3.0), 6 + i, 6 + i);
    }
    // The ribbon, between the pages: only its tail shows below them.
    if (m_ribbon.isValid())
        BookRibbon::forPage(r).paint(p, m_ribbon);
    // The first page, revealed under the cover.
    p.fillRect(r, m_paper);
    QLinearGradient gutter(r.left(), 0, r.left() + r.width() * 0.08, 0);
    gutter.setColorAt(0, QColor(0, 0, 0, 70));
    gutter.setColorAt(1, QColor(0, 0, 0, 0));
    p.fillRect(r, gutter);
    // The cover turning around the spine (left edge), in perspective.
    // Positive: the free edge of the cover comes towards the viewer.
    const qreal angle = 175.0 * swing;
    QTransform t;
    t.translate(r.left(), r.center().y());
    t.rotate(angle, Qt::YAxis, 6 * r.width());
    t.translate(0, -r.height() / 2);
    p.setTransform(t);
    const QRectF local(0, 0, r.width(), r.height());
    if (angle < 90) {
        // Whole cover, in its own proportions.
        QSizeF s = m_cover.deviceIndependentSize();
        if (s.isEmpty())
            s = local.size();
        s.scale(local.size(), Qt::KeepAspectRatio);
        if (qAbs(s.width() - local.width()) / local.width() < 0.06 && qAbs(s.height() - local.height()) / local.height() < 0.06)
            s = local.size();
        else
            p.fillRect(local, m_board);
        p.drawPixmap(QRectF(local.center().x() - s.width() / 2, local.center().y() - s.height() / 2, s.width(), s.height()), m_cover, QRectF());
        QColor shade(0, 0, 0, int(140 * swing));
        p.fillRect(local, shade);
    } else {
        // Inside of the cover board.
        p.fillRect(local, m_board.lighter(130));
        QColor light(255, 255, 255, int(60 * (1 - swing)));
        p.fillRect(local, light);
    }
    p.setPen(QPen(QColor(0, 0, 0, 80), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(local);
}

} // namespace DBooks
