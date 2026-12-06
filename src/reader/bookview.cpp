// SPDX-License-Identifier: GPL-3.0-or-later
#include "bookview.h"
#include "bookribbon.h"
#include "pagesound.h"

#include <QDebug>

#include <algorithm>
#include <QDesktopServices>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QUrl>
#include <QtMath>

#include <DGuiApplicationHelper>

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
    connect(&m_boardAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_boardT = v.toReal();
        update();
    });
    connect(&m_boardAnim, &QVariantAnimation::finished, this, [this] {
        m_boardTurning = false;
        m_closed = !m_boardOpening;
        if (m_provider)
            m_provider->setBusy(false);
        if (m_boardOpening && !m_atBack)
            setCurrentSpread(spreadAt(m_provider->first()));
        if (m_boardOpening)
            m_atBack = false;
        update();
        Q_EMIT currentChanged();
    });
    connect(&m_ribbonAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_ribbonT = v.toReal();
        update();
    });
    connect(&m_ribbonAnim, &QVariantAnimation::finished, this, [this] {
        if (!m_placingRibbon)
            return;
        // A short rest with the ribbon in place before the book closes.
        QTimer::singleShot(m_settings.turn == ReaderSettings::None ? 0 : 160, this, [this] {
            if (!m_placingRibbon)
                return;
            m_placingRibbon = false;
            const std::function<void()> done = std::move(m_ribbonDone);
            m_ribbonDone = nullptr;
            if (done)
                done();
        });
    });
    m_wheelClock.start();
    connect(Dtk::Gui::DGuiApplicationHelper::instance(), &Dtk::Gui::DGuiApplicationHelper::themeTypeChanged, this, qOverload<>(&QWidget::update));
    m_sound = new PageSound(this);
}

void BookView::setProvider(PageProvider *provider, const QColor &boardColor, const QString &position,
                           const QImage &cover, bool closed)
{
    if (m_provider)
        disconnect(m_provider, nullptr, this, nullptr);
    m_anim.stop();
    m_boardAnim.stop();
    m_turning = false;
    m_boardTurning = false;
    m_cover = cover;
    m_closed = closed && provider;
    m_atBack = false;
    // A book opened where reading stopped shows the ribbon there.
    m_ribbonAnim.stop();
    m_placingRibbon = false;
    m_ribbonDone = nullptr;
    m_ribbonT = provider && !m_closed && !position.isEmpty() ? 1 : 0;
    m_provider = provider;
    m_board = boardColor.isValid() ? boardColor : QColor(110, 40, 30);
    m_position = position;
    m_zoom = 1;
    m_pan = QPointF();
    m_back.clear();
    m_forwardStack.clear();
    Q_EMIT historyChanged();
    if (!provider)
        return;
    connect(provider, &PageProvider::pageReady, this, qOverload<>(&QWidget::update));
    connect(provider, &PageProvider::layoutChanged, this, &BookView::onLayoutChanged);
    connect(provider, &PageProvider::countChanged, this, [this] {
        update();
        Q_EMIT currentChanged();
    });
    provider->setSettings(m_settings);
    rebuildFixedSpreads();
    computeGeometry();
    applyPageSize();
    // Developer aid: DBOOKS_SELECT=x1,y1,x2,y2 (fractions of the right page)
    // drags the mouse over the text a moment after opening.
    // DBOOKS_CLICK=x,y clicks there (fractions of the right page).
    const QStringList click = qEnvironmentVariable("DBOOKS_CLICK").split(QLatin1Char(','));
    if (click.size() == 2) {
        QTimer::singleShot(1200, this, [this, click] {
            const QPointF a(m_rightRect.left() + click[0].toDouble() * m_rightRect.width(), m_rightRect.top() + click[1].toDouble() * m_rightRect.height());
            QMouseEvent press(QEvent::MouseButtonPress, a, mapToGlobal(a), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            mousePressEvent(&press);
            QMouseEvent release(QEvent::MouseButtonRelease, a, mapToGlobal(a), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            mouseReleaseEvent(&release);
        });
    }
    const QStringList sel = qEnvironmentVariable("DBOOKS_SELECT").split(QLatin1Char(','));
    if (sel.size() == 4) {
        QTimer::singleShot(1200, this, [this, sel] {
            const QPointF a(m_rightRect.left() + sel[0].toDouble() * m_rightRect.width(), m_rightRect.top() + sel[1].toDouble() * m_rightRect.height());
            const QPointF b(m_rightRect.left() + sel[2].toDouble() * m_rightRect.width(), m_rightRect.top() + sel[3].toDouble() * m_rightRect.height());
            QMouseEvent press(QEvent::MouseButtonPress, a, mapToGlobal(a), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            mousePressEvent(&press);
            for (int i = 1; i <= 5; ++i) {
                const QPointF p = a + (b - a) * (i / 5.0);
                QMouseEvent move(QEvent::MouseMove, p, mapToGlobal(p), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                mouseMoveEvent(&move);
            }
            QMouseEvent release(QEvent::MouseButtonRelease, b, mapToGlobal(b), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            mouseReleaseEvent(&release);
        });
    }
    m_spread = spreadAt(provider->fromPosition(position));
    update();
    Q_EMIT currentChanged();
}

void BookView::setSettings(const ReaderSettings &settings)
{
    m_settings = settings;
    m_sound->setEnabled(settings.sound);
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
    if (!m_provider || !page.isValid() || m_placingRibbon)
        return;
    m_anim.stop();
    m_turning = false;
    m_queued = 0;
    const Spread target = spreadAt(page);
    if ((m_closed || m_boardTurning) && target.isValid()) {
        // A jump opens the closed book at once.
        dropBoard();
        setCurrentSpread(target);
        return;
    }
    if (!target.isValid() || target == m_spread)
        return;
    // Remember where the jump started, for Back.
    m_back << m_position;
    if (m_back.size() > 50)
        m_back.removeFirst();
    m_forwardStack.clear();
    setCurrentSpread(target);
    Q_EMIT historyChanged();
}

void BookView::goBack()
{
    if (!m_provider || m_back.isEmpty() || m_placingRibbon)
        return;
    m_forwardStack << m_position;
    const QString pos = m_back.takeLast();
    dropBoard();
    m_anim.stop();
    m_turning = false;
    setCurrentSpread(spreadAt(m_provider->fromPosition(pos)));
    Q_EMIT historyChanged();
}

void BookView::goForward()
{
    if (!m_provider || m_forwardStack.isEmpty() || m_placingRibbon)
        return;
    m_back << m_position;
    const QString pos = m_forwardStack.takeLast();
    dropBoard();
    m_anim.stop();
    m_turning = false;
    setCurrentSpread(spreadAt(m_provider->fromPosition(pos)));
    Q_EMIT historyChanged();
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
    if (!(s == m_spread))
        liftRibbon();
    m_spread = s;
    m_selFrom = m_selTo = -1;
    m_position = m_provider->position(firstOf(s));
    update();
    Q_EMIT currentChanged();
}

bool BookView::canGoNext() const
{
    // From the last pages the book closes on its back cover.
    return m_provider && !(m_closed && m_atBack);
}

bool BookView::canGoPrevious() const
{
    // From the first pages the book closes on its front cover.
    return m_provider && !(m_closed && !m_atBack);
}

bool BookView::atEnd() const
{
    if (!m_provider)
        return false;
    if (m_closed || m_boardTurning)
        return m_atBack;
    return !following(m_spread).isValid();
}

QRectF BookView::coverRect() const
{
    const qreal shift = m_two ? -m_rightRect.width() / 2 : 0;
    return m_rightRect.translated(shift, 0).adjusted(0, -8, 6, 8);
}

QColor BookView::ribbonColor() const
{
    return BookRibbon::colorFor(m_board);
}

void BookView::liftRibbon()
{
    if (m_placingRibbon || m_ribbonT <= 0)
        return;
    if (m_ribbonAnim.state() == QAbstractAnimation::Running && m_ribbonAnim.endValue().toReal() == 0)
        return;
    m_ribbonAnim.stop();
    m_ribbonAnim.setStartValue(m_ribbonT);
    m_ribbonAnim.setEndValue(0.0);
    m_ribbonAnim.setEasingCurve(QEasingCurve::InCubic);
    m_ribbonAnim.setDuration(m_settings.turn == ReaderSettings::None ? 1 : 280);
    m_ribbonAnim.start();
}

void BookView::placeRibbon(std::function<void()> done)
{
    if (m_placingRibbon)
        return;
    if (!m_provider || m_closed || m_boardTurning) {
        if (done)
            done();
        return;
    }
    // A turn under way settles first; the ribbon goes where it lands.
    if (m_turning) {
        m_queued = 0;
        m_anim.stop();
        m_dragging = false;
        m_pressed = false;
        unsetCursor();
        finishTurn();
    }
    clearSelection();
    m_placingRibbon = true;
    m_ribbonDone = std::move(done);
    m_ribbonAnim.stop();
    // Developer aid: DBOOKS_RIBBON=<0..1> freezes the ribbon on its way (screenshots).
    static const double freeze = qEnvironmentVariable("DBOOKS_RIBBON").toDouble();
    if (freeze > 0) {
        m_ribbonT = freeze;
        update();
        return;
    }
    m_ribbonAnim.setStartValue(m_ribbonT);
    m_ribbonAnim.setEndValue(1.0);
    // It slides down the fold from the headband and falls out at the foot.
    m_ribbonAnim.setEasingCurve(QEasingCurve::InOutSine);
    m_ribbonAnim.setDuration(m_settings.turn == ReaderSettings::None ? 1 : qMax(1, int(560 * (1 - m_ribbonT))));
    m_ribbonAnim.start();
}

void BookView::paintRibbon(QPainter &p)
{
    if (m_ribbonT <= 0 || m_rightRect.isEmpty())
        return;
    BookRibbon::forPage(m_rightRect).paint(p, ribbonColor(), m_ribbonT);
}

void BookView::dropBoard()
{
    if (!m_closed && !m_boardTurning)
        return;
    m_boardAnim.stop();
    if (m_boardTurning && m_provider)
        m_provider->setBusy(false);
    m_boardTurning = false;
    m_closed = false;
    m_atBack = false;
    update();
}

void BookView::startBoard(bool opening, bool back)
{
    if (!m_provider || m_boardTurning)
        return;
    m_boardOpening = opening;
    m_boardTurning = true;
    m_closed = false;
    m_atBack = back;
    liftRibbon();
    // The front board turns over the first pages; the back one over the
    // last pages, which are already shown.
    if (!back)
        m_spread = spreadAt(m_provider->first());
    m_provider->setBusy(true);
    m_boardAnim.stop();
    // Developer aid: DBOOKS_BOARD=<0..1> freezes the cover turn (screenshots).
    static const double freeze = qEnvironmentVariable("DBOOKS_BOARD").toDouble();
    if (freeze > 0) {
        m_boardT = freeze;
        update();
        return;
    }
    m_sound->playCover();
    m_boardAnim.setStartValue(opening ? 0.0 : 1.0);
    m_boardAnim.setEndValue(opening ? 1.0 : 0.0);
    m_boardAnim.setDuration(m_settings.turn == ReaderSettings::None ? 1 : int(m_settings.turnMs * 1.5));
    m_boardAnim.setEasingCurve(QEasingCurve::InOutCubic);
    m_boardAnim.start();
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
    const PageRef first = m_provider->first();
    if (m_provider->isFixed() && page.page < first.page)
        page = first;
    if (!m_provider->isFixed() && page.chapter < first.chapter)
        page = first;
    if (!m_two)
        return {PageRef{}, page};
    if (m_provider->isFixed() && page.page < m_spreadOfPage.size())
        return m_fixedSpreads.value(m_spreadOfPage.at(page.page));
    // As in a printed book, the first page is on the right, facing the
    // inside of the cover; then pages go in pairs.
    if (m_provider->isFixed() || page.chapter == first.chapter) {
        const int rel = page.page - first.page;
        if (rel == 0)
            return {PageRef{}, page};
        const PageRef left = rel % 2 == 1 ? page : m_provider->prev(page);
        const PageRef right = m_provider->next(left);
        return {left, right.isValid() && right.chapter == left.chapter ? right : PageRef{}};
    }
    // Reflowable: each chapter starts on a left page; an odd last page
    // leaves the right page blank, as in printed books.
    PageRef left = page;
    if (page.page % 2 == 1)
        left = PageRef{page.chapter, page.page - 1};
    const PageRef right = m_provider->next(left);
    return {left, right.isValid() && right.chapter == left.chapter ? right : PageRef{}};
}

void BookView::rebuildFixedSpreads()
{
    m_fixedSpreads.clear();
    m_spreadOfPage.clear();
    m_widePage.clear();
    m_typicalAspect = 0;
    if (!m_provider || !m_provider->isFixed())
        return;
    const QList<QSizeF> sizes = m_provider->pageSizes();
    if (sizes.isEmpty())
        return;
    QList<qreal> aspects;
    for (const QSizeF &s : sizes)
        aspects << (s.height() > 0 ? s.width() / s.height() : 0.7);
    QList<qreal> sorted = aspects;
    std::sort(sorted.begin(), sorted.end());
    m_typicalAspect = sorted.at(sorted.size() / 2);
    // In a book of upright pages, a page much wider than the others is a
    // double page printed across the spread.
    for (qreal a : std::as_const(aspects))
        m_widePage << (m_typicalAspect < 1.0 && a > qMax<qreal>(1.0, m_typicalAspect * 1.35));
    const int first = m_provider->first().page;
    const int count = int(sizes.size());
    m_spreadOfPage = QList<int>(count, 0);
    int p = first;
    while (p < count) {
        Spread s;
        int used = 1;
        if (m_widePage.at(p)) {
            s.left = PageRef{0, p};
            s.wide = true;
        } else if (p == first) {
            s.right = PageRef{0, p}; // facing the inside of the cover
        } else {
            s.left = PageRef{0, p};
            if (p + 1 < count && !m_widePage.at(p + 1)) {
                s.right = PageRef{0, p + 1};
                used = 2;
            }
        }
        for (int k = 0; k < used; ++k)
            m_spreadOfPage[p + k] = int(m_fixedSpreads.size());
        m_fixedSpreads << s;
        p += used;
    }
    for (int i = 0; i < first && i < count; ++i)
        m_spreadOfPage[i] = 0;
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
        a = m_typicalAspect > 0 ? m_typicalAspect
                                : m_provider->aspect(current().isValid() ? current() : PageRef{0, qMin(1, m_provider->pageTotal() - 1)});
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
        // Reflowable pages take the proportions of the book's cover.
        const qreal aspect = m_cover.isNull() || m_cover.height() <= 0
                                 ? 0.74
                                 : qBound(0.4, double(m_cover.width()) / m_cover.height(), 1.6);
        w = qMin(h * aspect, two ? avail.width() / 2 : avail.width());
        if (!two && avail.width() < h * aspect)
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
    if (m_boardTurning || m_placingRibbon)
        return;
    if (m_closed) {
        if (!m_atBack)
            startBoard(true);
        return;
    }
    if (m_turning) {
        if (m_queued < 3)
            ++m_queued;
        return;
    }
    // After the last pages the back board closes the book.
    if (!following(m_spread).isValid()) {
        startBoard(false, true);
        return;
    }
    startTurn(true);
}

void BookView::previous()
{
    if (m_boardTurning || m_placingRibbon)
        return;
    if (m_closed) {
        if (m_atBack)
            startBoard(true, true);
        return;
    }
    if (!m_turning && !preceding(m_spread).isValid()) {
        startBoard(false);
        return;
    }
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
    liftRibbon();
    if (m_settings.turn == ReaderSettings::None || m_zoom > 1.0) {
        setCurrentSpread(target);
        return;
    }
    m_forward = forward;
    m_a = forward ? m_spread : target;
    m_b = forward ? target : m_spread;
    // A double page does not curl like a single sheet: it fades.
    m_turnStyle = (m_settings.turn == ReaderSettings::Curl && (m_a.wide || m_b.wide)) ? ReaderSettings::Fade : m_settings.turn;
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
    if (m_settings.turn == ReaderSettings::Curl)
        m_sound->playPage();
    m_anim.setStartValue(0.0);
    m_anim.setEndValue(1.0);
    // Faster when several turns are queued (keys held down).
    const int ms = m_settings.turnMs / (m_queued != 0 ? 2 : 1);
    m_anim.setDuration(m_turnStyle == ReaderSettings::Curl ? ms : int(ms * 0.75));
    m_anim.setEasingCurve(m_turnStyle == ReaderSettings::Curl ? QEasingCurve::InOutSine : QEasingCurve::OutCubic);
    m_anim.start();
}

void BookView::finishTurn()
{
    if (!m_turning)
        return;
    m_turning = false;
    m_useCorner = false;
    const bool showB = m_t > 0.5;
    if (m_provider)
        m_provider->setBusy(false);
    setCurrentSpread(showB ? m_b : m_a);
    if (m_queued > 0) {
        --m_queued;
        startTurn(true);
    } else if (m_queued < 0) {
        ++m_queued;
        startTurn(false);
    }
}

QPointF BookView::cornerPath(qreal t) const
{
    const QRectF &r = m_rightRect;
    const QPointF c = m_cornerTop ? r.topRight() : r.bottomRight();
    const qreal lift = r.height() * 0.14 * std::sin(M_PI * t);
    return constrain(QPointF(c.x() - 2 * r.width() * t, m_cornerTop ? c.y() + lift : c.y() - lift));
}

// The paper cannot stretch: the corner stays within reach of the spine.
QPointF BookView::constrain(QPointF p) const
{
    const QRectF &r = m_rightRect;
    const qreal w = r.width();
    const QPointF near = m_cornerTop ? r.topLeft() : r.bottomLeft();
    const QPointF far = m_cornerTop ? r.bottomLeft() : r.topLeft();
    QPointF v = p - near;
    qreal len = std::hypot(v.x(), v.y());
    if (len > w)
        p = near + v * (w / len);
    const qreal diag = std::hypot(w, r.height());
    v = p - far;
    len = std::hypot(v.x(), v.y());
    if (len > diag)
        p = far + v * (diag / len);
    return p;
}

qreal BookView::tFromPoint(const QPointF &p) const
{
    const QRectF &r = m_rightRect;
    return qBound<qreal>(0, (r.right() - p.x()) / (2 * r.width()), 1);
}

// ---- painting ------------------------------------------------------------------

QImage BookView::pageImage(PageRef ref, const QRectF &rect)
{
    if (!m_provider || !ref.isValid())
        return {};
    const qreal dpr = devicePixelRatioF();
    return m_provider->image(ref, (rect.size() * dpr).toSize());
}

QPointF BookView::pageFraction(const QRectF &rect, PageRef ref, const QPointF &pos) const
{
    QRectF area = rect;
    if (m_provider && m_provider->isFixed()) {
        QSizeF size(m_provider->aspect(ref), 1);
        size.scale(rect.size(), Qt::KeepAspectRatio);
        area = QRectF(rect.center().x() - size.width() / 2, rect.center().y() - size.height() / 2, size.width(), size.height());
    }
    return QPointF((pos.x() - area.left()) / area.width(), (pos.y() - area.top()) / area.height());
}

bool BookView::inTurnZone(const QPointF &pos) const
{
    if (!m_provider || m_provider->isFixed())
        return true;
    const qreal zone = 0.14;
    if (m_rightRect.contains(pos) && pos.x() > m_rightRect.right() - m_rightRect.width() * zone)
        return true;
    if (m_two && m_leftRect.contains(pos))
        return pos.x() < m_leftRect.left() + m_leftRect.width() * zone;
    if (!m_two && m_rightRect.contains(pos))
        return pos.x() < m_rightRect.left() + m_rightRect.width() * zone;
    return !m_rightRect.contains(pos);
}

PageRef BookView::pageAt(const QPointF &pos, QRectF *rect) const
{
    if (m_two && m_leftRect.contains(pos)) {
        *rect = m_leftRect;
        return m_spread.left;
    }
    if (m_rightRect.contains(pos)) {
        *rect = m_rightRect;
        return m_spread.right;
    }
    return {};
}

void BookView::clearSelection()
{
    if (m_selFrom < 0 && !m_selecting)
        return;
    m_selFrom = m_selTo = -1;
    m_selecting = false;
    update();
}

BookView::Face BookView::faceFor(const Spread &s, bool right) const
{
    const PageRef r = right ? s.right : s.left;
    if (r.isValid())
        return Face::Page;
    // An empty left page at the start is the inside of the cover.
    return right ? Face::Blank : Face::Endpaper;
}

void BookView::paintFace(QPainter &p, const QRectF &rect, PageRef ref, Face face)
{
    if (face == Face::Endpaper) {
        QColor end = m_board.lighter(135);
        p.fillRect(rect, end);
        // Marbled endpaper hint: soft diagonal stripes.
        p.save();
        p.setClipRect(rect);
        QColor stripe = m_board.lighter(160);
        stripe.setAlpha(40);
        p.setPen(QPen(stripe, rect.width() / 30));
        for (qreal x = rect.left() - rect.height(); x < rect.right(); x += rect.width() / 9)
            p.drawLine(QPointF(x, rect.bottom()), QPointF(x + rect.height(), rect.top()));
        p.restore();
        return;
    }
    p.fillRect(rect, m_settings.paper());
    if (face == Face::Blank)
        return;
    const QImage img = pageImage(ref, rect);
    if (img.isNull()) {
        // Still being prepared: a faint page number.
        QColor dim = m_settings.ink();
        dim.setAlphaF(0.25f);
        p.setPen(dim);
        p.drawText(rect, Qt::AlignCenter, QStringLiteral("…"));
        return;
    }
    const qreal dpr = img.devicePixelRatio() > 0 ? img.devicePixelRatio() : 1;
    QSizeF size = QSizeF(img.size()) / dpr;
    // Fixed pages keep their own proportions inside the page area.
    size.scale(rect.size(), Qt::KeepAspectRatio);
    const QRectF target(rect.center().x() - size.width() / 2, rect.center().y() - size.height() / 2, size.width(), size.height());
    p.drawImage(target, img);
}

void BookView::paintDesk(QPainter &p)
{
    const QColor desk = m_settings.desk();
    QRadialGradient g(rect().center(), qMax(width(), height()) * 0.75);
    g.setColorAt(0, desk.lighter(118));
    g.setColorAt(1, desk.darker(150));
    p.fillRect(rect(), g);
}

void BookView::paintBookBase(QPainter &p, const Spread &s, qreal dx)
{
    const qreal progress = m_provider ? m_provider->progress(firstOf(s)) : 0;
    const QRectF pages = (m_two ? m_leftRect.united(m_rightRect) : m_rightRect).translated(dx, 0);
    // Cover boards, a little larger than the pages.
    const QRectF board = pages.adjusted(m_two ? -10 : -4, -8, 10, 8);
    for (int i = 5; i >= 1; --i) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 22));
        p.drawRoundedRect(board.adjusted(-i * 2.0, -i * 1.2, i * 2.0, i * 3.0), 8 + i, 8 + i);
    }
    QLinearGradient leather(board.topLeft(), board.bottomRight());
    leather.setColorAt(0, m_board.lighter(115));
    leather.setColorAt(1, m_board.darker(130));
    p.setBrush(leather);
    p.setPen(QPen(m_board.darker(160), 1));
    p.drawRoundedRect(board, 6, 6);
    // Stacks of pages under the open ones: thicker on the side still to read.
    const qreal maxStack = blockThickness();
    const qreal leftStack = m_two ? maxStack * qBound(0.0, progress, 1.0) : 0;
    const qreal rightStack = maxStack * (1 - qBound(0.0, progress, 1.0));
    const QColor edge = m_settings.paper().darker(112);
    p.setPen(QPen(edge.darker(115), 0.7));
    for (int i = int(rightStack); i >= 1; --i) {
        p.setBrush(i % 2 ? edge : edge.lighter(104));
        const QRectF r = (m_two ? m_rightRect : m_rightRect).translated(dx + i * 0.9, i * 0.8);
        p.drawRect(r);
    }
    for (int i = int(leftStack); i >= 1 && m_two; --i) {
        p.setBrush(i % 2 ? edge : edge.lighter(104));
        p.drawRect(m_leftRect.translated(dx - i * 0.9, i * 0.8));
    }
}

void BookView::paintGutter(QPainter &p, qreal dx)
{
    if (!m_two) {
        // Binding shade along the left edge of a single page.
        const QRectF r = m_rightRect.translated(dx, 0);
        QLinearGradient g(r.left(), 0, r.left() + r.width() * 0.05, 0);
        g.setColorAt(0, QColor(0, 0, 0, 60));
        g.setColorAt(1, QColor(0, 0, 0, 0));
        p.fillRect(QRectF(r.left(), r.top(), r.width() * 0.05, r.height()), g);
        return;
    }
    const qreal spine = m_rightRect.left() + dx;
    const qreal w = m_rightRect.width() * 0.09;
    QLinearGradient l(spine - w, 0, spine, 0);
    l.setColorAt(0, QColor(0, 0, 0, 0));
    l.setColorAt(0.7, QColor(0, 0, 0, 30));
    l.setColorAt(1, QColor(0, 0, 0, 95));
    p.fillRect(QRectF(spine - w, m_rightRect.top(), w, m_rightRect.height()), l);
    QLinearGradient r(spine, 0, spine + w, 0);
    r.setColorAt(0, QColor(0, 0, 0, 80));
    r.setColorAt(0.12, QColor(255, 255, 255, 30));
    r.setColorAt(0.3, QColor(0, 0, 0, 22));
    r.setColorAt(1, QColor(0, 0, 0, 0));
    p.fillRect(QRectF(spine, m_rightRect.top(), w, m_rightRect.height()), r);
}

void BookView::paintSpread(QPainter &p, const Spread &s, qreal dx)
{
    paintBookBase(p, s, dx);
    if (s.wide && m_two) {
        // A double page printed across both pages, over the fold.
        paintFace(p, m_leftRect.united(m_rightRect).translated(dx, 0), s.left, Face::Page);
        paintGutter(p, dx);
        return;
    }
    if (m_two)
        paintFace(p, m_leftRect.translated(dx, 0), s.left, faceFor(s, false));
    paintFace(p, m_rightRect.translated(dx, 0), s.right, faceFor(s, true));
    paintGutter(p, dx);
}

// The page lifted from its corner and folded back over the spine. The fold
// line is the perpendicular bisector between the resting corner and the
// dragged one; the lifted part is mirrored across it and shows the back of
// the sheet (the next left page, or see-through paper on a single page).
void BookView::paintCurl(QPainter &p, const QPointF &corner)
{
    const QRectF r = m_rightRect;
    const QPointF c = m_cornerTop ? r.topRight() : r.bottomRight();
    const QPointF d = corner - c;
    const qreal len = std::hypot(d.x(), d.y());

    // Static parts: A's left page and the book under everything.
    paintBookBase(p, m_t < 0.5 ? m_a : m_b, 0);
    if (m_two)
        paintFace(p, m_leftRect, m_a.left, faceFor(m_a, false));
    if (len < 0.5) {
        paintFace(p, r, m_a.right, faceFor(m_a, true));
        paintGutter(p, 0);
        return;
    }
    const QPointF n = d / len;
    const QPointF m = (c + corner) / 2;
    const QPolygonF page{r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft()};
    const QPolygonF lifted = clipHalfPlane(page, m, n, true);
    const QPolygonF rest = clipHalfPlane(page, m, n, false);
    // Reflection across the fold line.
    const qreal k = 2 * dot(m, n);
    const QTransform reflect(1 - 2 * n.x() * n.x(), -2 * n.x() * n.y(), -2 * n.x() * n.y(), 1 - 2 * n.y() * n.y(),
                             k * n.x(), k * n.y());
    const QPolygonF flap = reflect.map(lifted);
    // The back of the sheet is the mirror image of its front.
    const QTransform mirror(-1, 0, 0, 1, r.left() + r.right(), 0);

    // 1. The rest of the turning page, still lying flat.
    p.save();
    QPainterPath restPath;
    restPath.addPolygon(rest);
    p.setClipPath(restPath);
    paintFace(p, r, m_a.right, faceFor(m_a, true));
    p.restore();

    // 2. The page revealed underneath, with the shadow of the lifted sheet.
    p.save();
    QPainterPath liftedPath;
    liftedPath.addPolygon(lifted);
    p.setClipPath(liftedPath);
    if (m_two)
        paintFace(p, r, m_b.right, faceFor(m_b, true));
    else
        paintFace(p, r, m_b.right, faceFor(m_b, true));
    const qreal shadowLen = qMin(len * 0.35, r.width() * 0.3) + 6;
    QLinearGradient under(m, m - n * shadowLen);
    under.setColorAt(0, QColor(0, 0, 0, 120));
    under.setColorAt(1, QColor(0, 0, 0, 0));
    p.fillRect(r, under);
    p.restore();

    paintGutter(p, 0);

    // 3. Soft shadow cast by the flap.
    const qreal fade = m_two ? 1.0 : 1.0 - smoothstep(0.78, 1.0, m_t);
    p.save();
    p.setPen(Qt::NoPen);
    for (int i = 1; i <= 4; ++i) {
        p.setBrush(QColor(0, 0, 0, int(16 * fade)));
        p.drawPolygon(flap.translated(n * (i * 1.6) + QPointF(i * 0.8, i * 1.5)));
    }
    p.restore();

    // 4. The flap itself.
    p.save();
    p.setOpacity(fade);
    QPainterPath flapPath;
    flapPath.addPolygon(flap);
    p.setClipPath(flapPath);
    p.setTransform(mirror * reflect, true);
    if (m_two) {
        paintFace(p, r, m_b.left, faceFor(m_b, false));
    } else {
        // Single page: plain paper with the print showing through.
        p.fillRect(r, m_settings.paper());
        p.setOpacity(fade * 0.12);
        paintFace(p, r, m_a.right, faceFor(m_a, true));
        p.setOpacity(fade);
    }
    p.resetTransform();
    // Shading of the curl: crease at the fold, highlight, then the flat back.
    const qreal flapLen = qMax<qreal>(10, len / 2);
    QLinearGradient curl(m, m + n * flapLen);
    curl.setColorAt(0.0, QColor(0, 0, 0, 80));
    curl.setColorAt(0.05, QColor(0, 0, 0, 20));
    curl.setColorAt(0.16, QColor(255, 255, 255, 70));
    curl.setColorAt(0.45, QColor(255, 255, 255, 10));
    curl.setColorAt(1.0, QColor(0, 0, 0, 30));
    p.fillRect(flapPath.boundingRect(), curl);
    p.restore();
    // Edge of the paper.
    p.save();
    p.setOpacity(fade);
    p.setPen(QPen(QColor(0, 0, 0, 50), 0.8));
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(flap);
    p.restore();
}

void BookView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    paintDesk(p);
    if (!m_provider || m_rightRect.isEmpty())
        return;
    if (m_closed || m_boardTurning) {
        paintBoard(p, m_boardTurning ? m_boardT : 0);
        return;
    }
    if (!m_turning) {
        paintSpread(p, m_spread, 0);
        if (hasSelection()) {
            QColor sel = palette().color(QPalette::Highlight);
            sel.setAlpha(80);
            p.setPen(Qt::NoPen);
            p.setBrush(sel);
            for (const QRectF &f : m_provider->rangeRects(m_selRef, selectionFrom(), selectionTo()))
                p.drawRect(QRectF(m_selPage.left() + f.x() * m_selPage.width(), m_selPage.top() + f.y() * m_selPage.height(),
                                  f.width() * m_selPage.width(), f.height() * m_selPage.height()));
        }
        paintRibbon(p);
        return;
    }
    switch (m_turnStyle) {
    case ReaderSettings::Slide: {
        const qreal w = width();
        // A leaves to the left while B comes in from the right.
        paintSpread(p, m_a, -w * m_t);
        paintSpread(p, m_b, w * (1 - m_t));
        break;
    }
    case ReaderSettings::Fade:
        paintSpread(p, m_a, 0);
        p.setOpacity(m_t);
        paintSpread(p, m_b, 0);
        p.setOpacity(1);
        break;
    case ReaderSettings::Curl:
    default:
        paintCurl(p, m_useCorner ? m_corner : cornerPath(m_t));
        break;
    }
    paintRibbon(p);
}

// The boards are stiff: they do not bend like paper but turn whole around
// the spine, in perspective. The front board shows the inside of the cover
// as it opens; after the last page the back board rises from under the last
// page (carrying it, when there is one) and closes over the left one, showing
// the outside of the back cover.
void BookView::paintBoard(QPainter &p, qreal open)
{
    const bool back = m_atBack;
    const qreal w = m_rightRect.width(), h = m_rightRect.height();
    // The view draws back a little while the board is up, so the rising
    // edge (closer to the reader, so larger) stays inside the window.
    const qreal zoomOut = 1 - 0.12 * std::sin(M_PI * open);
    p.save();
    p.translate(rect().center());
    p.scale(zoomOut, zoomOut);
    p.translate(-rect().center());
    // The closed book sits in the middle and slides to its place as it opens.
    // Closed on its back, the spine is on the right.
    const qreal dx = m_two ? (back ? 1 : -1) * w / 2 * (1 - open) : 0;
    const QRectF page = ((back && m_two) ? m_leftRect : m_rightRect).translated(dx, 0);
    const qreal spine = back ? page.right() : page.left();
    const qreal over = 8; // the boards are a little larger than the pages
    // The other board and the block of pages.
    const qreal block = blockThickness();
    const QRectF base = back ? page.adjusted(-5 - block, -over, 2, over + block * 0.35)
                             : page.adjusted(-2, -over, 5 + block, over + block * 0.35);
    for (int i = 5; i >= 1; --i) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 24));
        p.drawRoundedRect(base.adjusted(-i * 2.0, -i * 1.2, i * 2.0, i * 3.0), 6 + i, 6 + i);
    }
    p.setPen(QPen(m_board.darker(170), 1));
    p.setBrush(m_board.darker(115));
    p.drawRoundedRect(base, 5, 5);
    const QColor edge = m_settings.paper().darker(112);
    p.setPen(QPen(edge.darker(118), 0.7));
    // The closed block of pages shows on the free side and at the foot.
    for (int i = int(block); i >= 1; --i) {
        p.setBrush(i % 2 ? edge : edge.lighter(104));
        p.drawRect(back ? page.adjusted(-3 - i, 0, 0, over * 0.5 + i * 0.35) : page.adjusted(0, 0, 3 + i, over * 0.5 + i * 0.35));
    }
    // The page the board turns over: the first one, or the last left one.
    if (back && m_two)
        paintFace(p, page, m_spread.left, faceFor(m_spread, false));
    else
        paintFace(p, page, m_spread.right, faceFor(m_spread, true));
    const qreal hingeW = w * 0.08;
    QLinearGradient hinge(spine, 0, back ? spine - hingeW : spine + hingeW, 0);
    hinge.setColorAt(0, QColor(0, 0, 0, 90));
    hinge.setColorAt(1, QColor(0, 0, 0, 0));
    p.fillRect(QRectF(back ? spine - hingeW : spine, page.top(), hingeW, h), hinge);
    // Shadow the turning board casts on the page.
    if (open > 0 && open < 1) {
        QColor shade(0, 0, 0, int(110 * std::sin(open * M_PI)));
        p.fillRect(page, shade);
    }

    // The board, turned around the spine from the right to the left; its free
    // edge lifts towards the reader (it looks larger while it rises). The
    // front board lies on the right while closed; the back one while open.
    const qreal turned = back ? 1 - open : open;
    const qreal angle = 180.0 * turned;
    QTransform t;
    t.translate(spine, page.center().y());
    t.rotate(angle, Qt::YAxis, 6 * w);
    t.translate(0, -(h / 2 + over));
    p.save();
    p.setTransform(t, true);
    const QRectF board(0, 0, w + 3, h + 2 * over);
    QPainterPath shape;
    shape.addRoundedRect(board, 5, 5);
    p.setClipPath(shape);
    // How far the visible side has turned away from lying flat.
    const qreal away = angle < 90 ? turned : 1 - turned;
    if (!back && angle < 90) {
        // Front: the cover picture, filling the board.
        p.fillRect(board, m_board);
        if (!m_cover.isNull()) {
            // The whole cover, never cropped: nearly equal proportions fill
            // the board; others sit centred on it.
            const qreal coverAspect = double(m_cover.width()) / m_cover.height();
            const qreal boardAspect = board.width() / board.height();
            QRectF target = board;
            if (qAbs(coverAspect - boardAspect) / boardAspect > 0.06) {
                QSizeF s = m_cover.size();
                s.scale(board.size(), Qt::KeepAspectRatio);
                target = QRectF(board.center().x() - s.width() / 2, board.center().y() - s.height() / 2, s.width(), s.height());
            }
            p.drawImage(target, m_cover);
        }
    } else if (back && angle >= 90) {
        // Outside of the back cover: plain board, drawn the right way round
        // (the turn mirrors it), so its hinge is now on the right.
        p.translate(board.width(), 0);
        p.scale(-1, 1);
        QLinearGradient leather(board.topLeft(), board.bottomRight());
        leather.setColorAt(0, m_board.lighter(108));
        leather.setColorAt(1, m_board.darker(118));
        p.fillRect(board, leather);
    } else if (back && m_two) {
        // Inside of the back board under the last right page (printed or
        // blank, as it was shown), which turns with it.
        p.fillRect(board, m_board.darker(110));
        paintFace(p, QRectF(0, over, w, h), m_spread.right, faceFor(m_spread, true));
    } else {
        // Inside of the cover: board edges around the endpaper.
        p.fillRect(board, m_board.darker(110));
        paintFace(p, board.adjusted(5, over, -6, -over), PageRef{}, Face::Endpaper);
    }
    if (angle < 90 ? !back : back) {
        // Outside: groove of the hinge, gloss, and darkening as it turns away.
        QLinearGradient groove(0, 0, board.width() * 0.07, 0);
        groove.setColorAt(0, QColor(0, 0, 0, 120));
        groove.setColorAt(0.45, QColor(0, 0, 0, 40));
        groove.setColorAt(0.6, QColor(255, 255, 255, 60));
        groove.setColorAt(1, QColor(255, 255, 255, 0));
        QTransform hingeSide;
        if (back) // the hinge is on the right of the mirrored back cover
            hingeSide = QTransform(-1, 0, 0, 1, board.width(), 0);
        p.save();
        p.setTransform(hingeSide, true);
        p.fillRect(QRectF(0, 0, board.width() * 0.07, board.height()), groove);
        p.restore();
        QLinearGradient gloss(board.topLeft(), board.bottomRight());
        gloss.setColorAt(0, QColor(255, 255, 255, 40));
        gloss.setColorAt(0.5, QColor(255, 255, 255, 0));
        p.fillRect(board, gloss);
        p.fillRect(board, QColor(0, 0, 0, int(150 * away * 2 * 0.9)));
    } else {
        p.fillRect(board, QColor(0, 0, 0, int(120 * away * 2)));
    }
    p.setClipping(false);
    p.setPen(QPen(QColor(0, 0, 0, 110), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(shape);
    p.restore();
    p.restore();
}

// ---- input ---------------------------------------------------------------------

void BookView::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    if (m_placingRibbon)
        return;
    if (event->button() == Qt::BackButton) {
        goBack();
        return;
    }
    if (event->button() == Qt::ForwardButton) {
        goForward();
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    m_pressed = true;
    m_dragging = false;
    m_panning = false;
    m_pressPos = event->position();
    m_lastPos = event->position();
    QRectF pageRect;
    m_selectCandidate = !m_closed && !m_turning && m_zoom == 1.0 && !inTurnZone(m_pressPos)
                        && pageAt(m_pressPos, &pageRect).isValid();
}

void BookView::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    if (!m_pressed) {
        // Hand over page corners, pointer over links.
        QString link;
        const QRectF &pageRect = (m_two && m_leftRect.contains(pos)) ? m_leftRect : m_rightRect;
        const PageRef ref = (m_two && m_leftRect.contains(pos)) ? m_spread.left : m_spread.right;
        if (m_provider && pageRect.contains(pos) && ref.isValid() && m_zoom == 1.0)
            link = m_provider->linkAt(ref, pageFraction(pageRect, ref, pos));
        const bool nearCorner = (pos.x() > m_rightRect.right() - m_rightRect.width() * 0.18 && m_rightRect.contains(pos))
                                || (m_two && pos.x() < m_leftRect.left() + m_leftRect.width() * 0.18 && m_leftRect.contains(pos));
        const bool overText = m_provider && !m_provider->isFixed() && !m_closed && !inTurnZone(pos)
                              && pageRect.contains(pos) && ref.isValid();
        setCursor(!link.isEmpty() ? Qt::PointingHandCursor
                  : (nearCorner && m_settings.turn == ReaderSettings::Curl) ? Qt::OpenHandCursor
                  : overText ? Qt::IBeamCursor
                             : Qt::ArrowCursor);
        return;
    }
    if (m_selectCandidate && !m_dragging) {
        if (!m_selecting) {
            if ((pos - m_pressPos).manhattanLength() < 5)
                return;
            m_selRef = pageAt(m_pressPos, &m_selPage);
            m_selFrom = m_provider->hitPosition(m_selRef, pageFraction(m_selPage, m_selRef, m_pressPos));
            m_selecting = m_selFrom >= 0;
            if (!m_selecting)
                return;
            setCursor(Qt::IBeamCursor);
        }
        // The selection stays on the page where it started.
        const QPointF clamped(qBound(m_selPage.left(), pos.x(), m_selPage.right()), qBound(m_selPage.top(), pos.y(), m_selPage.bottom()));
        m_selTo = m_provider->hitPosition(m_selRef, pageFraction(m_selPage, m_selRef, clamped));
        update();
        return;
    }
    if (m_zoom > 1.0 && !m_dragging) {
        m_panning = true;
        m_pan += pos - m_lastPos;
        m_lastPos = pos;
        computeGeometry();
        update();
        return;
    }
    if (!m_dragging) {
        if ((pos - m_pressPos).manhattanLength() < 8 || m_turning || m_settings.turn != ReaderSettings::Curl
            || m_closed || m_boardTurning)
            return;
        // Which way: grabbing the right page turns forward, the left one back.
        const qreal mid = m_two ? m_rightRect.left() : m_rightRect.center().x();
        const bool forward = m_pressPos.x() >= mid;
        const Spread target = forward ? following(m_spread) : preceding(m_spread);
        if (!target.isValid() || target.wide || m_spread.wide)
            return;
        m_dragForward = forward;
        m_turnStyle = ReaderSettings::Curl;
        m_forward = forward;
        m_a = forward ? m_spread : target;
        m_b = forward ? target : m_spread;
        m_cornerTop = m_pressPos.y() < m_rightRect.center().y();
        m_turning = true;
        m_useCorner = true;
        m_dragging = true;
        liftRibbon();
        m_provider->setBusy(true);
        setCursor(Qt::ClosedHandCursor);
    }
    m_corner = constrain(pos);
    m_t = tFromPoint(m_corner);
    update();
}

void BookView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !m_pressed)
        return;
    m_pressed = false;
    const QPointF pos = event->position();
    if (m_panning) {
        m_panning = false;
        return;
    }
    if (m_dragging) {
        m_dragging = false;
        setCursor(Qt::ArrowCursor);
        // Finish the turn when the page went far enough (or was flicked).
        const qreal t = tFromPoint(m_corner);
        const bool flick = m_dragForward ? (pos.x() < m_lastPos.x() - 2) : (pos.x() > m_lastPos.x() + 2);
        const bool complete = m_dragForward ? (t > 0.3 || (flick && t > 0.08)) : (t < 0.7 || (flick && t < 0.92));
        const bool toB = m_dragForward ? complete : !complete;
        const QRectF &r = m_rightRect;
        const QPointF c = m_cornerTop ? r.topRight() : r.bottomRight();
        m_settleFrom = m_corner;
        m_settleTo = toB ? QPointF(c.x() - 2 * r.width(), c.y()) : c;
        if (complete)
            m_sound->playPage();
        m_anim.stop();
        m_anim.setStartValue(0.0);
        m_anim.setEndValue(1.0);
        m_anim.setEasingCurve(QEasingCurve::OutCubic);
        m_anim.setDuration(int(m_settings.turnMs * 0.6));
        m_anim.start();
        return;
    }
    if (m_closed && (pos - m_pressPos).manhattanLength() < 8) {
        if (m_atBack)
            previous();
        else
            next();
        return;
    }
    if (m_selecting) {
        m_selecting = false;
        unsetCursor();
        if (hasSelection()) {
            Q_EMIT selectionFinished(mapToGlobal(pos.toPoint()) + QPoint(0, 12));
        }
        else
            clearSelection();
        return;
    }
    if (hasSelection() && (pos - m_pressPos).manhattanLength() < 8) {
        // A click elsewhere only drops the selection.
        clearSelection();
        return;
    }
    if ((pos - m_pressPos).manhattanLength() < 8 && m_provider && !m_provider->isFixed() && !m_marks.isEmpty()) {
        QRectF pageRect;
        const PageRef ref = pageAt(pos, &pageRect);
        const int at = ref.isValid() ? m_provider->hitPosition(ref, pageFraction(pageRect, ref, pos)) : -1;
        for (int i = 0; at >= 0 && i < m_marks.size(); ++i) {
            const Highlight &h = m_marks.at(i);
            if (h.chapter == ref.chapter && at >= h.from && at < h.to) {
                Q_EMIT highlightClicked(i, mapToGlobal(pos.toPoint()) + QPoint(0, 12));
                return;
            }
        }
    }
    // A plain click: follow a link, or turn towards the side clicked.
    if ((pos - m_pressPos).manhattanLength() < 8 && m_provider && !m_turning) {
        const bool onLeft = m_two && m_leftRect.contains(pos);
        const QRectF &pageRect = onLeft ? m_leftRect : m_rightRect;
        const PageRef ref = onLeft ? m_spread.left : m_spread.right;
        if (pageRect.contains(pos) && ref.isValid()) {
            const QString href = m_provider->linkAt(ref, pageFraction(pageRect, ref, pos));
            if (!href.isEmpty()) {
                const PageRef target = m_provider->followLink(ref, href);
                if (target.isValid()) {
                    goTo(target);
                } else {
                    const QUrl url(href);
                    if (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("mailto"))
                        QDesktopServices::openUrl(url);
                }
                return;
            }
        }
        if (m_zoom > 1.0)
            return;
        const qreal mid = m_two ? m_rightRect.left() : m_rightRect.center().x();
        if (pos.x() >= mid)
            next();
        else
            previous();
    }
}

void BookView::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        if (m_provider && m_provider->isFixed())
            setZoom(m_zoom * (event->angleDelta().y() > 0 ? 1.15 : 1 / 1.15));
        else if (m_provider && event->angleDelta().y() != 0)
            Q_EMIT textSizeStep(event->angleDelta().y() > 0 ? 1 : -1);
        return;
    }
    if (m_zoom > 1.0) {
        m_pan += QPointF(event->angleDelta().x(), event->angleDelta().y()) * 0.6;
        computeGeometry();
        update();
        return;
    }
    m_wheelAccum += event->angleDelta().y() != 0 ? event->angleDelta().y() : event->angleDelta().x();
    // One turn per notch; touchpads send many small steps.
    if (qAbs(m_wheelAccum) >= 120) {
        if (m_wheelAccum < 0)
            next();
        else
            previous();
        m_wheelAccum = 0;
    }
}

void BookView::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Right:
    case Qt::Key_PageDown:
    case Qt::Key_Space:
    case Qt::Key_Down:
        next();
        break;
    case Qt::Key_Left:
    case Qt::Key_PageUp:
    case Qt::Key_Backspace:
    case Qt::Key_Up:
        previous();
        break;
    case Qt::Key_Home:
        goFirst();
        break;
    case Qt::Key_End:
        goLast();
        break;
    default:
        QWidget::keyPressEvent(event);
    }
}

void BookView::leaveEvent(QEvent *event)
{
    if (!m_pressed)
        unsetCursor();
    QWidget::leaveEvent(event);
}

} // namespace DBooks
