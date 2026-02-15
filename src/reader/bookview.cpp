// SPDX-License-Identifier: GPL-3.0-or-later
#include "bookview.h"

#include <QDesktopServices>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QUrl>
#include <QtMath>

namespace DBooks {

namespace {

qreal dot(const QPointF &a, const QPointF &b)
{
    return a.x() * b.x() + a.y() * b.y();
}

// Part of a convex polygon on one side of the line through m with normal n.
QPolygonF clipHalfPlane(const QPolygonF &poly, const QPointF &m, const QPointF &n, bool negativeSide)
{
    QPolygonF out;
    const int count = poly.size();
    if (count == 0)
        return out;
    auto side = [&](const QPointF &x) {
        const qreal d = dot(x - m, n);
        return negativeSide ? -d : d;
    };
    for (int i = 0; i < count; ++i) {
        const QPointF a = poly.at(i);
        const QPointF b = poly.at((i + 1) % count);
        const qreal da = side(a), db = side(b);
        if (da >= 0)
            out << a;
        if ((da >= 0) != (db >= 0)) {
            const qreal t = da / (da - db);
            out << a + (b - a) * t;
        }
    }
    return out;
}

qreal smoothstep(qreal a, qreal b, qreal x)
{
    const qreal t = qBound<qreal>(0, (x - a) / (b - a), 1);
    return t * t * (3 - 2 * t);
}

} // namespace

BookView::BookView(QWidget *parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(320, 300);
    m_resizeTimer.setSingleShot(true);
    m_resizeTimer.setInterval(140);
    connect(&m_resizeTimer, &QTimer::timeout, this, [this] {
        computeGeometry();
        applyPageSize();
        update();
    });
    connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        const qreal s = v.toReal();
        if (m_useCorner) {
            m_corner = constrain(m_settleFrom + (m_settleTo - m_settleFrom) * s);
            m_t = tFromPoint(m_corner);
        } else {
            m_t = m_forward ? s : 1 - s;
        }
        update();
    });
    connect(&m_anim, &QVariantAnimation::finished, this, &BookView::finishTurn);
    m_wheelClock.start();
}

void BookView::setProvider(PageProvider *provider, const QColor &boardColor, const QString &position)
{
    if (m_provider)
        disconnect(m_provider, nullptr, this, nullptr);
    m_anim.stop();
    m_turning = false;
    m_provider = provider;
    m_board = boardColor.isValid() ? boardColor : QColor(110, 40, 30);
    m_position = position;
    m_zoom = 1;
    m_pan = QPointF();
    if (!provider)
        return;
    connect(provider, &PageProvider::pageReady, this, qOverload<>(&QWidget::update));
    connect(provider, &PageProvider::layoutChanged, this, &BookView::onLayoutChanged);
    connect(provider, &PageProvider::countChanged, this, [this] {
        update();
        Q_EMIT currentChanged();
    });
    provider->setSettings(m_settings);
    computeGeometry();
    applyPageSize();
    m_spread = spreadAt(provider->fromPosition(position));
    update();
    Q_EMIT currentChanged();
}

void BookView::setSettings(const ReaderSettings &settings)
{
    m_settings = settings;
    if (!m_provider) {
        update();
        return;
    }
    const QString pos = m_position;
    m_provider->setSettings(settings);
    computeGeometry();
    applyPageSize();
    m_position = pos;
    m_spread = spreadAt(m_provider->fromPosition(pos));
    update();
    Q_EMIT currentChanged();
}

PageRef BookView::current() const
{
    return firstOf(m_spread);
}

void BookView::goTo(PageRef page)
{
    if (!m_provider || !page.isValid())
        return;
    m_anim.stop();
    m_turning = false;
    m_queued = 0;
    setCurrentSpread(spreadAt(page));
}

void BookView::goToPosition(const QString &position)
{
    if (m_provider)
        goTo(m_provider->fromPosition(position));
}

void BookView::setCurrentSpread(const Spread &s)
{
    if (!s.isValid())
        return;
    m_spread = s;
    m_position = m_provider->position(firstOf(s));
    update();
    Q_EMIT currentChanged();
}

bool BookView::canGoNext() const
{
    return m_provider && following(m_spread).isValid();
}

bool BookView::canGoPrevious() const
{
    return m_provider && preceding(m_spread).isValid();
}

void BookView::setZoom(double zoom)
{
    m_zoom = qBound(1.0, zoom, 4.0);
    if (m_zoom == 1.0)
        m_pan = QPointF();
    computeGeometry();
    update();
}

// ---- spreads -------------------------------------------------------------------

BookView::Spread BookView::spreadAt(PageRef page) const
{
    if (!m_provider || !page.isValid())
        return {};
    if (!m_two)
        return {PageRef{}, page};
    if (m_provider->isFixed()) {
        if (m_settings.coverAlone && page.page == 0)
            return {PageRef{}, page};
        const bool leftParity = m_settings.coverAlone ? (page.page % 2 == 1) : (page.page % 2 == 0);
        const PageRef left = leftParity ? page : m_provider->prev(page);
        return {left, m_provider->next(left)};
    }
    // Reflowable: each chapter starts on a left page; an odd last page
    // leaves the right page blank, as in printed books.
    PageRef left = page;
    if (page.page % 2 == 1)
        left = PageRef{page.chapter, page.page - 1};
    const PageRef right = m_provider->next(left);
    return {left, right.isValid() && right.chapter == left.chapter ? right : PageRef{}};
}

BookView::Spread BookView::following(const Spread &s) const
{
    if (!m_provider || !s.isValid())
        return {};
    const PageRef last = s.right.isValid() ? s.right : s.left;
    const PageRef n = m_provider->next(last);
    return n.isValid() ? spreadAt(n) : Spread{};
}

BookView::Spread BookView::preceding(const Spread &s) const
{
    if (!m_provider || !s.isValid())
        return {};
    const PageRef first = firstOf(s);
    const PageRef p = m_provider->prev(first);
    return p.isValid() ? spreadAt(p) : Spread{};
}

// ---- geometry ------------------------------------------------------------------

void BookView::computeGeometry()
{
    const QRectF avail = QRectF(rect()).adjusted(34, 26, -34, -30);
    if (avail.width() < 50 || avail.height() < 50)
        return;
    const bool fixed = m_provider && m_provider->isFixed();
    qreal a = 0.68;
    if (fixed)
        a = m_provider->aspect(current().isValid() ? current() : PageRef{0, qMin(1, m_provider->pageTotal() - 1)});
    bool two;
    switch (m_settings.pageLayout) {
    case ReaderSettings::Single:
        two = false;
        break;
    case ReaderSettings::Double:
        two = true;
        break;
    case ReaderSettings::Auto:
    default:
        two = fixed ? (2 * avail.height() * a <= avail.width() * 1.25) : avail.width() >= avail.height() * 1.15;
        break;
    }
    const bool changed = two != m_two;
    m_two = two;
    qreal h = avail.height();
    qreal w;
    if (fixed) {
        w = h * a;
        const qreal maxW = two ? avail.width() / 2 : avail.width();
        if (w > maxW) {
            w = maxW;
            h = w / a;
        }
        w *= m_zoom;
        h *= m_zoom;
    } else {
        w = qMin(h * 0.74, two ? avail.width() / 2 : avail.width());
        if (!two && avail.width() < h * 0.74)
            w = avail.width();
    }
    const QPointF c = avail.center() + m_pan;
    if (two) {
        m_leftRect = QRectF(c.x() - w, c.y() - h / 2, w, h);
        m_rightRect = QRectF(c.x(), c.y() - h / 2, w, h);
    } else {
        m_leftRect = QRectF();
        m_rightRect = QRectF(c.x() - w / 2, c.y() - h / 2, w, h);
    }
    if (changed && m_provider)
        m_spread = spreadAt(m_provider->fromPosition(m_position));
}

void BookView::applyPageSize()
{
    if (!m_provider || m_rightRect.isEmpty())
        return;
    m_provider->setPageSize(m_rightRect.size() / m_zoom, devicePixelRatioF());
}

void BookView::onLayoutChanged()
{
    m_anim.stop();
    m_turning = false;
    m_spread = spreadAt(m_provider->fromPosition(m_position));
    update();
    Q_EMIT currentChanged();
}

void BookView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    // Fixed pages follow at once; text is laid out again once resizing settles.
    computeGeometry();
    if (m_provider && m_provider->isFixed())
        applyPageSize();
    else
        m_resizeTimer.start();
}

// ---- turning -------------------------------------------------------------------

void BookView::next()
{
    if (m_turning) {
        if (m_queued < 3)
            ++m_queued;
        return;
    }
    startTurn(true);
}

void BookView::previous()
{
    if (m_turning) {
        if (m_queued > -3)
            --m_queued;
        return;
    }
    startTurn(false);
}

void BookView::goFirst()
{
    if (m_provider)
        goTo(m_provider->first());
}

void BookView::goLast()
{
    if (m_provider)
        goTo(m_provider->last());
}

void BookView::startTurn(bool forward)
{
    if (!m_provider)
        return;
    const Spread target = forward ? following(m_spread) : preceding(m_spread);
    if (!target.isValid())
        return;
    if (m_settings.turn == ReaderSettings::None || m_zoom > 1.0) {
        setCurrentSpread(target);
        return;
    }
    m_forward = forward;
    m_a = forward ? m_spread : target;
    m_b = forward ? target : m_spread;
    m_turning = true;
    m_useCorner = false;
    m_cornerTop = false;
    m_t = forward ? 0 : 1;
    m_provider->setBusy(true);
    m_anim.stop();
    // Developer aid: DBOOKS_CURL=<0..1> freezes the turn at that point (screenshots).
    static const double freeze = qEnvironmentVariable("DBOOKS_CURL").toDouble();
    if (freeze > 0) {
        m_t = forward ? freeze : 1 - freeze;
        m_cornerTop = qEnvironmentVariableIsSet("DBOOKS_CURL_TOP");
        update();
        return;
    }
    m_anim.setStartValue(0.0);
    m_anim.setEndValue(1.0);
    // Faster when several turns are queued (keys held down).
    const int ms = m_settings.turnMs / (m_queued != 0 ? 2 : 1);
    m_anim.setDuration(m_settings.turn == ReaderSettings::Curl ? ms : int(ms * 0.75));
    m_anim.setEasingCurve(m_settings.turn == ReaderSettings::Curl ? QEasingCurve::InOutSine : QEasingCurve::OutCubic);
    m_anim.start();
}

} // namespace DBooks
