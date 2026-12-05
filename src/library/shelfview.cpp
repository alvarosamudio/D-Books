// SPDX-License-Identifier: GPL-3.0-or-later
#include "shelfview.h"
#include "application.h"
#include "covers.h"
#include "icons.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QImageReader>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QToolTip>
#include <QtMath>

#include <DGuiApplicationHelper>

DGUI_USE_NAMESPACE

namespace DBooks {

namespace {

constexpr qreal kSide = 26;        // side boards of the bookcase
constexpr qreal kCrown = 20;       // top board
constexpr qreal kPadding = 30;     // space between side boards and books
constexpr qreal kGapAbove = 38;    // free space above the tallest book
constexpr qreal kSurfaceBack = 7;  // visible shelf surface behind the books
constexpr qreal kSurfaceFront = 7; // and in front of them
constexpr qreal kFace = 22;        // front edge of the shelf
constexpr qreal kCoverGap = 26;
constexpr qreal kSpineGap = 1.5;

quint32 hashOf(const QString &s)
{
    quint32 h = 2166136261u;
    for (const QChar c : s) {
        h ^= c.unicode();
        h *= 16777619u;
    }
    return h;
}

QColor shade(const QColor &c, double factor)
{
    return QColor::fromRgbF(float(qBound(0.0, c.redF() * factor, 1.0)), float(qBound(0.0, c.greenF() * factor, 1.0)),
                            float(qBound(0.0, c.blueF() * factor, 1.0)));
}

// Spine thickness from the size of the book (pages or bytes) and its id.
qreal spineWidth(const Book &b, qreal height)
{
    double weight;
    if (b.format == QLatin1String("PDF") || b.format == QLatin1String("DJVU") || b.format.startsWith(QLatin1String("CB")))
        weight = qBound(0.0, std::log10(qMax(10, b.pages)) / 3.0, 1.0);
    else
        weight = qBound(0.0, std::log10(qMax<qint64>(20000, b.size) / 20000.0) / 2.2, 1.0);
    const qreal w = height * (0.10 + 0.12 * weight) + (hashOf(b.id) % 7);
    return qBound<qreal>(18, w, 52);
}

} // namespace

ShelfView::ShelfView(QWidget *parent)
    : QAbstractScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setMouseTracking(true);
    viewport()->setAcceptDrops(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);
    verticalScrollBar()->setSingleStep(40);
    m_anim.setInterval(16);
    connect(&m_anim, &QTimer::timeout, this, &ShelfView::animateStep);
    setAccessibleName(tr("Bookcase"));
    connect(DGuiApplicationHelper::instance(), &DGuiApplicationHelper::themeTypeChanged, viewport(), qOverload<>(&QWidget::update));
}

void ShelfView::setBooks(const QList<Book> &books)
{
    QHash<QString, qreal> hover;
    for (const Item &it : std::as_const(m_items))
        hover.insert(it.book.id, it.hover);
    m_items.clear();
    m_index.clear();
    for (const Book &b : books) {
        Item it;
        it.book = b;
        it.hover = hover.value(b.id);
        m_index.insert(b.id, m_items.size());
        m_items << it;
    }
    QStringList keep;
    for (const QString &id : std::as_const(m_selected))
        if (m_index.contains(id))
            keep << id;
    const bool selectionChangedNow = keep != m_selected;
    m_selected = keep;
    m_hovered = -1;
    m_current = m_selected.isEmpty() ? -1 : m_index.value(m_selected.last());
    relayout();
    if (selectionChangedNow)
        Q_EMIT selectionChanged();
}

void ShelfView::setMode(Mode mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    relayout();
}

void ShelfView::setSizeLevel(int level)
{
    m_size = qBound(0, level, 2);
    m_covers.clear();
    relayout();
}

void ShelfView::setModern(bool modern)
{
    m_modern = modern;
    viewport()->update();
}

bool ShelfView::darkTheme() const
{
    return DGuiApplicationHelper::instance()->themeType() == DGuiApplicationHelper::DarkType;
}

void ShelfView::setWood(Wood::Kind kind)
{
    m_wood = kind;
    viewport()->update();
}

void ShelfView::setShowLabels(bool show)
{
    m_labels = show;
    viewport()->update();
}

void ShelfView::setEmptyText(const QString &title, const QString &hint)
{
    m_emptyTitle = title;
    m_emptyHint = hint;
    viewport()->update();
}

QStringList ShelfView::selectedIds() const
{
    return m_selected;
}

void ShelfView::setSelectedIds(const QStringList &ids)
{
    m_selected.clear();
    for (const QString &id : ids)
        if (m_index.contains(id))
            m_selected << id;
    m_current = m_selected.isEmpty() ? -1 : m_index.value(m_selected.last());
    viewport()->update();
    Q_EMIT selectionChanged();
}

qreal ShelfView::bookHeight() const
{
    static const qreal covers[3] = {150, 190, 240};
    static const qreal spines[3] = {180, 225, 280};
    return m_mode == Mode::Covers ? covers[m_size] : spines[m_size];
}

void ShelfView::relayout()
{
    const qreal width = viewport()->width();
    const qreal left = kSide + kPadding;
    const qreal right = width - kSide - kPadding;
    const qreal h = bookHeight();
    const qreal rowHeight = kGapAbove + h + kSurfaceFront + kFace;
    m_rows.clear();
    auto newRow = [&] {
        Row r;
        r.top = kCrown + m_rows.size() * rowHeight;
        r.baseline = r.top + kGapAbove + h;
        m_rows << r;
    };
    newRow();
    qreal x = left;
    for (Item &it : m_items) {
        qreal w, bh;
        if (m_mode == Mode::Covers) {
            if (it.book.hasCover) {
                static QHash<QString, qreal> aspects;
                auto a = aspects.constFind(it.book.id);
                if (a == aspects.constEnd()) {
                    const QSize s = QImageReader(Library::instance()->coverPath(it.book.id)).size();
                    a = aspects.insert(it.book.id, s.isValid() && s.height() > 0 ? qBound(0.5, double(s.width()) / s.height(), 0.9) : 0.68);
                }
                it.aspect = *a;
            } else {
                it.aspect = 0.68;
            }
            bh = h;
            w = h * it.aspect;
        } else {
            bh = h * (0.80 + 0.20 * ((hashOf(it.book.id) >> 8) % 100) / 100.0);
            w = spineWidth(it.book, h);
        }
        const qreal gap = m_mode == Mode::Covers ? kCoverGap : kSpineGap;
        if (x + w > right && x > left) {
            newRow();
            x = left;
        }
        it.row = m_rows.size() - 1;
        it.rect = QRectF(x, m_rows.last().baseline - bh, w, bh);
        x += w + gap;
    }
    // Always fill the window with shelves, even when empty.
    while (m_rows.last().top + rowHeight < viewport()->height())
        newRow();
    m_contentHeight = m_rows.last().top + rowHeight + 6;
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, qMax(0, int(m_contentHeight - viewport()->height())));
    viewport()->update();
}

QPixmap ShelfView::cachedCover(const Item &item, int height) const
{
    const qreal dpr = devicePixelRatioF();
    const int px = qRound(height * dpr);
    const QString key = item.book.id + QLatin1Char(':') + QString::number(px);
    auto it = m_covers.constFind(key);
    if (it != m_covers.constEnd())
        return *it;
    QImage img = Covers::forBook(item.book, px);
    if (img.width() != qRound(px * item.aspect) && m_mode == Mode::Covers)
        img = img.scaled(qRound(px * item.aspect), px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr);
    if (m_covers.size() > 400)
        m_covers.clear();
    m_covers.insert(key, pm);
    return pm;
}

QPixmap ShelfView::coverPixmap(const QString &id, int height) const
{
    const auto it = m_index.constFind(id);
    if (it == m_index.constEnd())
        return {};
    Item item = m_items.at(*it);
    if (item.book.hasCover) {
        const QSize s = QImageReader(Library::instance()->coverPath(id)).size();
        if (s.isValid() && s.height() > 0)
            item.aspect = qBound(0.5, double(s.width()) / s.height(), 0.9);
    }
    const qreal dpr = devicePixelRatioF();
    QImage img = Covers::forBook(item.book, qRound(height * dpr));
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr);
    return pm;
}

void ShelfView::invalidateCovers(const QString &id)
{
    if (id.isEmpty()) {
        m_covers.clear();
    } else {
        for (auto it = m_covers.begin(); it != m_covers.end();)
            it = it.key().startsWith(id + QLatin1Char(':')) ? m_covers.erase(it) : std::next(it);
    }
    relayout();
}

QRect ShelfView::globalRect(const QString &id) const
{
    const auto it = m_index.constFind(id);
    if (it == m_index.constEnd())
        return {};
    const QRectF r = m_items.at(*it).rect.translated(0, -verticalScrollBar()->value());
    return QRect(viewport()->mapToGlobal(r.topLeft().toPoint()), r.size().toSize());
}

// ---- painting ------------------------------------------------------------------

void ShelfView::paintBackWall(QPainter &p, const QRectF &visible)
{
    if (m_modern) {
        // A plain wall in the colour of the app, barely shaded at the top.
        const bool dark = darkTheme();
        const QColor wall = dark ? QColor(24, 24, 26) : QColor(246, 246, 247);
        QLinearGradient g(visible.topLeft(), visible.bottomLeft());
        g.setColorAt(0, dark ? wall.darker(115) : wall.darker(103));
        g.setColorAt(0.25, wall);
        g.setColorAt(1, wall);
        p.fillRect(visible, g);
        return;
    }
    const Wood::Finish f = Wood::finish(m_wood);
    const QImage &tex = Wood::texture(m_wood, true);
    const qreal scroll = verticalScrollBar()->value();
    // Back boards, about 150 px wide, each from its own part of the texture.
    const qreal boardWidth = 150;
    const qreal width = viewport()->width();
    for (int b = 0; b * boardWidth < width; ++b) {
        const QRectF board(b * boardWidth, visible.top(), boardWidth, visible.height());
        p.save();
        p.setClipRect(board);
        const qreal offX = (b * 97) % qMax(1, int(tex.width() - boardWidth));
        // Every other tile mirrored, so the grain runs on without seams.
        static QHash<int, QImage> flipped;
        const QImage &flip = *flipped.insert(int(m_wood), tex.mirrored(false, true));
        const qreal start = scroll + b * 211;
        int k = int(std::floor(start / tex.height()));
        for (qreal y = -std::fmod(start, tex.height()); y < visible.height(); y += tex.height(), ++k)
            p.drawImage(QPointF(board.left() - offX, visible.top() + y), (k & 1) ? flip : tex);
        p.restore();
        // Joint between boards.
        p.fillRect(QRectF(board.left(), visible.top(), 1.5, visible.height()), QColor(0, 0, 0, 90));
        p.fillRect(QRectF(board.left() + 1.5, visible.top(), 1, visible.height()), QColor(255, 255, 255, 18));
    }
    // The inside of the case is in shade.
    const bool darkTheme = DGuiApplicationHelper::instance()->themeType() == DGuiApplicationHelper::DarkType;
    p.fillRect(visible, QColor(0, 0, 0, darkTheme ? 120 : 75));
    Q_UNUSED(f)
}

void ShelfView::paintShelf(QPainter &p, const Row &row, qreal left, qreal right)
{
    if (m_modern) {
        // A thin floating shelf with a soft shadow on the wall below it.
        const bool dark = darkTheme();
        const qreal inset = 14;
        const QRectF top(left + inset, row.baseline - 4, right - left - 2 * inset, 8);
        const QRectF front(top.left(), top.bottom(), top.width(), 7);
        QLinearGradient shadow(0, front.bottom(), 0, front.bottom() + 22);
        shadow.setColorAt(0, QColor(0, 0, 0, dark ? 150 : 38));
        shadow.setColorAt(1, QColor(0, 0, 0, 0));
        p.fillRect(QRectF(front.left() + 4, front.bottom(), front.width() - 8, 22), shadow);
        // Contact shadow of the books on the shelf.
        QLinearGradient contact(0, top.top() - 10, 0, top.top());
        contact.setColorAt(0, QColor(0, 0, 0, 0));
        contact.setColorAt(1, QColor(0, 0, 0, dark ? 70 : 22));
        p.fillRect(QRectF(top.left(), top.top() - 10, top.width(), 10), contact);
        p.setPen(Qt::NoPen);
        p.setBrush(dark ? QColor(52, 52, 56) : QColor(255, 255, 255));
        p.drawRoundedRect(top, 2, 2);
        p.setBrush(dark ? QColor(34, 34, 37) : QColor(228, 228, 231));
        p.drawRoundedRect(front, 2, 2);
        p.fillRect(QRectF(top.left() + 2, top.top(), top.width() - 4, 1), dark ? QColor(255, 255, 255, 30) : QColor(255, 255, 255));
        return;
    }
    const Wood::Finish f = Wood::finish(m_wood);
    const QImage &tex = Wood::texture(m_wood, false);
    const qreal surfaceTop = row.baseline - kSurfaceBack;
    const qreal faceTop = row.baseline + kSurfaceFront;
    // Shadow of the shelf above onto the back wall (under the previous face).
    QLinearGradient under(0, row.top, 0, row.top + 34);
    under.setColorAt(0, QColor(0, 0, 0, 120));
    under.setColorAt(1, QColor(0, 0, 0, 0));
    p.fillRect(QRectF(left, row.top, right - left, 34), under);
    // Contact shadow behind the books, on the wall just above the shelf.
    QLinearGradient contact(0, surfaceTop - 16, 0, surfaceTop);
    contact.setColorAt(0, QColor(0, 0, 0, 0));
    contact.setColorAt(1, QColor(0, 0, 0, 70));
    p.fillRect(QRectF(left, surfaceTop - 16, right - left, 16), contact);
    // Top surface seen in perspective: lighter, with grain.
    const QRectF surface(left, surfaceTop, right - left, kSurfaceBack + kSurfaceFront);
    p.save();
    p.setClipRect(surface);
    for (qreal x = left; x < right; x += tex.width())
        p.drawImage(QPointF(x, surfaceTop - 40), tex);
    QLinearGradient light(0, surface.top(), 0, surface.bottom());
    light.setColorAt(0, QColor(0, 0, 0, 70));
    light.setColorAt(1, QColor(255, 255, 255, 40));
    p.fillRect(surface, light);
    p.restore();
    // Front face of the shelf.
    const QRectF face(left, faceTop, right - left, kFace);
    p.save();
    p.setClipRect(face);
    for (qreal x = left; x < right; x += tex.width())
        p.drawImage(QPointF(x, faceTop - 120), tex);
    QLinearGradient faceShade(0, face.top(), 0, face.bottom());
    faceShade.setColorAt(0, QColor(255, 255, 255, 55));
    faceShade.setColorAt(0.12, QColor(255, 255, 255, 10));
    faceShade.setColorAt(1, QColor(0, 0, 0, 60));
    p.fillRect(face, faceShade);
    p.restore();
    p.fillRect(QRectF(left, faceTop, right - left, 1), shade(f.light, 1.15));
    p.fillRect(QRectF(left, face.bottom() - 1, right - left, 1), shade(f.dark, 0.6));
}

void ShelfView::paintSides(QPainter &p)
{
    if (m_modern)
        return; // floating shelves have no case around them
    const Wood::Finish f = Wood::finish(m_wood);
    const QImage &tex = Wood::texture(m_wood, true);
    const qreal scroll = verticalScrollBar()->value();
    const qreal w = viewport()->width(), h = viewport()->height();
    for (int side = 0; side < 2; ++side) {
        const QRectF r(side ? w - kSide : 0, 0, kSide, h);
        p.save();
        p.setClipRect(r);
        static QHash<int, QImage> flippedSide;
        const QImage &flip = *flippedSide.insert(int(m_wood), tex.mirrored(false, true));
        int k = int(std::floor(scroll / tex.height()));
        for (qreal y = -std::fmod(scroll, tex.height()); y < h; y += tex.height(), ++k)
            p.drawImage(QPointF(r.left() - (side ? 60 : 20), y), (k & 1) ? flip : tex);
        QLinearGradient g(r.topLeft(), r.topRight());
        g.setColorAt(side ? 1 : 0, QColor(0, 0, 0, 50));
        g.setColorAt(0.5, QColor(255, 255, 255, 20));
        g.setColorAt(side ? 0 : 1, QColor(0, 0, 0, 30));
        p.fillRect(r, g);
        p.restore();
        // Inner edge and the shade it casts on the inside.
        const qreal edge = side ? r.left() : r.right();
        p.fillRect(QRectF(side ? edge - 1 : edge, 0, 1, h), shade(f.dark, 0.5));
        QLinearGradient cast(edge, 0, side ? edge - 22 : edge + 22, 0);
        cast.setColorAt(0, QColor(0, 0, 0, 100));
        cast.setColorAt(1, QColor(0, 0, 0, 0));
        p.fillRect(QRectF(side ? edge - 22 : edge, 0, 22, h), cast);
    }
    // Top board (crown), scrolling with the content.
    const QRectF crown(0, -scroll, w, kCrown);
    if (crown.bottom() > 0) {
        const QImage &htex = Wood::texture(m_wood, false);
        p.save();
        p.setClipRect(crown);
        for (qreal x = 0; x < w; x += htex.width())
            p.drawImage(QPointF(x, crown.top() - 60), htex);
        p.restore();
        p.fillRect(QRectF(0, crown.bottom() - 1, w, 1), shade(f.dark, 0.5));
    }
}

void ShelfView::paintCover(QPainter &p, const Item &item)
{
    const qreal lift = 14 * item.hover;
    const QRectF r = item.rect.translated(0, -lift);
    // Soft shadow on the back wall, growing as the book lifts.
    for (int i = 6; i >= 1; --i) {
        QColor c(0, 0, 0, int(14 + 6 * item.hover));
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        const qreal s = i * (1.4 + item.hover);
        p.drawRoundedRect(r.adjusted(-s * 0.4 + 3, -s * 0.2 + 2, s * 0.6 + 3, s * 0.3), 3 + s, 3 + s);
    }
    QPainterPath shape;
    shape.moveTo(r.left(), r.top());
    shape.lineTo(r.right() - 3, r.top());
    shape.quadTo(r.right(), r.top(), r.right(), r.top() + 3);
    shape.lineTo(r.right(), r.bottom() - 3);
    shape.quadTo(r.right(), r.bottom(), r.right() - 3, r.bottom());
    shape.lineTo(r.left(), r.bottom());
    shape.closeSubpath();
    p.save();
    p.setClipPath(shape);
    p.drawPixmap(r, cachedCover(item, int(item.rect.height())), QRectF());
    // Hinge: crease and highlight near the spine, light gloss over the cover.
    QLinearGradient hinge(r.left(), 0, r.left() + r.width() * 0.16, 0);
    hinge.setColorAt(0, QColor(0, 0, 0, 90));
    hinge.setColorAt(0.25, QColor(255, 255, 255, 50));
    hinge.setColorAt(0.4, QColor(0, 0, 0, 40));
    hinge.setColorAt(1, QColor(0, 0, 0, 0));
    p.fillRect(r, hinge);
    QLinearGradient gloss(r.topLeft(), r.bottomRight());
    gloss.setColorAt(0, QColor(255, 255, 255, int(28 + 30 * item.hover)));
    gloss.setColorAt(0.45, QColor(255, 255, 255, 0));
    p.fillRect(r, gloss);
    p.restore();
    p.setPen(QPen(QColor(0, 0, 0, 90), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(shape);
    paintBadges(p, item, r);
}

void ShelfView::paintSpineItem(QPainter &p, const Item &item)
{
    // Pulled up a little when hovered, as if taken from the shelf.
    const qreal lift = 18 * item.hover;
    const QRectF r = item.rect.translated(0, -lift);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 60));
    p.drawRoundedRect(r.adjusted(1, 3, 3, 0), 3, 3);
    Covers::paintSpine(&p, r, item.book, item.hover);
    // Progress shown as a ribbon bookmark hanging from the head.
    if (item.book.progress > 0.005 && !item.book.finished) {
        const qreal rw = qMin<qreal>(8, r.width() * 0.35);
        const QRectF ribbon(r.center().x() - rw / 2, r.top() - 3, rw, 16 + 10 * item.hover);
        QPainterPath path;
        path.moveTo(ribbon.topLeft());
        path.lineTo(ribbon.topRight());
        path.lineTo(ribbon.right(), ribbon.bottom());
        path.lineTo(ribbon.center().x(), ribbon.bottom() - rw * 0.6);
        path.lineTo(ribbon.left(), ribbon.bottom());
        path.closeSubpath();
        p.setBrush(accentColor().lighter(115));
        p.drawPath(path);
    }
}

void ShelfView::paintBadges(QPainter &p, const Item &item, const QRectF &r)
{
    const Book &b = item.book;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QFont small = font();
    small.setPixelSize(10);
    small.setWeight(QFont::Bold);
    p.setFont(small);
    if (b.progress > 0.005 && !b.finished) {
        const QRectF bar(r.left() + 6, r.bottom() - 9, r.width() - 12, 4);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 140));
        p.drawRoundedRect(bar.adjusted(-1, -1, 1, 1), 3, 3);
        p.setBrush(accentColor().lighter(130));
        p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * qBound(0.0, b.progress, 1.0), bar.height()), 2, 2);
    }
    if (b.isNew()) {
        // Corner ribbon across the top right corner.
        const QString text = tr("New");
        p.save();
        p.setClipRect(r);
        p.translate(r.right(), r.top());
        p.rotate(45);
        const qreal bw = 70;
        p.setPen(Qt::NoPen);
        p.setBrush(accentColor());
        p.drawRect(QRectF(-bw / 2, 12, bw, 15));
        p.setPen(Qt::white);
        p.drawText(QRectF(-bw / 2, 12, bw, 15), Qt::AlignCenter, text.toUpper());
        p.restore();
    } else if (b.finished) {
        const QPointF c(r.right() - 13, r.top() + 13);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(46, 140, 80));
        p.drawEllipse(c, 9, 9);
        p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygonF{c + QPointF(-4.2, 0.2), c + QPointF(-1.2, 3.2), c + QPointF(4.2, -3)});
    }
    if (b.favorite) {
        const QRectF hr(r.left() + 6, r.top() + 6, 18, 18);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 110));
        p.drawEllipse(hr.adjusted(-2, -2, 2, 2));
        Icons::paint(&p, QStringLiteral("favorite-on"), hr.adjusted(2, 2, -2, -2), QColor(240, 90, 100));
    }
    p.restore();
}

void ShelfView::paintLabel(QPainter &p, const Item &item, const Row &row)
{
    if (m_modern) {
        // Just the title, small and quiet, under the shelf edge.
        QFont f = font();
        f.setPixelSize(11);
        const QFontMetricsF fm(f);
        const qreal maxW = item.rect.width() + kCoverGap - 6;
        p.setFont(f);
        QColor c = darkTheme() ? QColor(220, 220, 224) : QColor(60, 60, 66);
        c.setAlphaF(0.85f);
        p.setPen(c);
        p.drawText(QRectF(item.rect.center().x() - maxW / 2, row.baseline + 14, maxW, fm.height()), Qt::AlignHCenter | Qt::AlignTop,
                   fm.elidedText(item.book.title, Qt::ElideRight, maxW));
        return;
    }
    const qreal faceTop = row.baseline + kSurfaceFront;
    QFont f = font();
    f.setPixelSize(10);
    f.setWeight(QFont::DemiBold);
    const QFontMetricsF fm(f);
    const qreal maxW = item.rect.width() + kCoverGap - 8;
    const QString text = fm.elidedText(item.book.title, Qt::ElideRight, maxW - 14);
    const qreal w = qMin(maxW, fm.horizontalAdvance(text) + 16);
    const QRectF plate(item.rect.center().x() - w / 2, faceTop + 4, w, kFace - 8);
    QLinearGradient brass(plate.topLeft(), plate.bottomLeft());
    brass.setColorAt(0, QColor(240, 214, 150));
    brass.setColorAt(0.5, QColor(200, 162, 88));
    brass.setColorAt(1, QColor(150, 112, 52));
    p.setPen(QPen(QColor(90, 64, 24), 0.8));
    p.setBrush(brass);
    p.drawRoundedRect(plate, 2, 2);
    p.setBrush(QColor(90, 64, 24));
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(plate.left() + 3.5, plate.center().y()), 1.1, 1.1);
    p.drawEllipse(QPointF(plate.right() - 3.5, plate.center().y()), 1.1, 1.1);
    p.setFont(f);
    p.setPen(QColor(255, 240, 200, 120));
    p.drawText(plate.translated(0, 0.8), Qt::AlignCenter, text);
    p.setPen(QColor(60, 40, 12));
    p.drawText(plate, Qt::AlignCenter, text);
}

void ShelfView::paintEmpty(QPainter &p)
{
    if (!m_items.isEmpty() || m_rows.isEmpty())
        return;
    // A card resting on the first shelf.
    const Row &row = m_rows.first();
    const QRectF card(viewport()->width() / 2.0 - 190, row.baseline - 150, 380, 150);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 70));
    p.drawRoundedRect(card.translated(3, 3), 10, 10);
    const bool modernDark = m_modern && darkTheme();
    p.setBrush(m_modern ? (modernDark ? QColor(40, 40, 44) : QColor(255, 255, 255)) : QColor(250, 244, 230));
    p.drawRoundedRect(card, 10, 10);
    Icons::paint(&p, QStringLiteral("library"), QRectF(card.center().x() - 20, card.top() + 16, 40, 40),
                 m_modern ? (modernDark ? QColor(220, 220, 224) : QColor(70, 70, 76)) : QColor(110, 70, 40));
    QFont f = font();
    f.setPixelSize(17);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(modernDark ? QColor(235, 235, 240) : m_modern ? QColor(40, 40, 46) : QColor(60, 40, 25));
    p.drawText(QRectF(card.left() + 10, card.top() + 62, card.width() - 20, 26), Qt::AlignCenter, m_emptyTitle);
    f.setPixelSize(12);
    f.setWeight(QFont::Normal);
    p.setFont(f);
    p.setPen(modernDark ? QColor(170, 170, 178) : m_modern ? QColor(100, 100, 108) : QColor(100, 80, 60));
    p.drawText(QRectF(card.left() + 16, card.top() + 90, card.width() - 32, 50), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, m_emptyHint);
}

void ShelfView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal scroll = verticalScrollBar()->value();
    const QRectF visible(0, 0, viewport()->width(), viewport()->height());
    paintBackWall(p, visible);
    p.translate(0, -scroll);
    const QRectF content = visible.translated(0, scroll);
    const qreal left = kSide, right = viewport()->width() - kSide;
    for (int r = 0; r < m_rows.size(); ++r) {
        const Row &row = m_rows.at(r);
        if (row.top > content.bottom() || row.baseline + kSurfaceFront + kFace < content.top())
            continue;
        paintShelf(p, row, left, right);
    }
    // Books, the hovered one last so it lifts over its neighbours.
    auto drawItem = [&](int i) {
        const Item &it = m_items.at(i);
        if (!it.rect.adjusted(-10, -30, 10, 10).intersects(content))
            return;
        if (m_mode == Mode::Covers)
            paintCover(p, it);
        else
            paintSpineItem(p, it);
        if (m_selected.contains(it.book.id)) {
            const qreal lift = (m_mode == Mode::Covers ? 14 : 18) * it.hover;
            QColor acc = palette().color(QPalette::Highlight);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(acc, 3));
            p.drawRoundedRect(it.rect.translated(0, -lift).adjusted(-4, -4, 4, 4), 6, 6);
            acc.setAlpha(70);
            p.setPen(QPen(acc, 7));
            p.drawRoundedRect(it.rect.translated(0, -lift).adjusted(-7, -7, 7, 7), 9, 9);
        }
        if (hasFocus() && i == m_current && m_selected.isEmpty()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(palette().color(QPalette::Highlight), 2, Qt::DashLine));
            p.drawRoundedRect(it.rect.adjusted(-4, -4, 4, 4), 6, 6);
        }
    };
    for (int i = 0; i < m_items.size(); ++i)
        if (i != m_hovered)
            drawItem(i);
    if (m_hovered >= 0 && m_hovered < m_items.size())
        drawItem(m_hovered);
    if (m_labels && m_mode == Mode::Covers)
        for (const Item &it : std::as_const(m_items))
            if (it.rect.adjusted(0, 0, 0, 40).intersects(content))
                paintLabel(p, it, m_rows.at(it.row));
    paintEmpty(p);
    p.resetTransform();
    paintSides(p);
    if (m_dropHover) {
        QColor acc = palette().color(QPalette::Highlight);
        p.setPen(QPen(acc, 3, Qt::DashLine));
        acc.setAlpha(40);
        p.setBrush(acc);
        p.drawRoundedRect(visible.adjusted(8, 8, -8, -8), 12, 12);
    }
}

// ---- interaction ---------------------------------------------------------------

int ShelfView::itemAt(const QPoint &pos) const
{
    const QPointF c(pos.x(), pos.y() + verticalScrollBar()->value());
    for (int i = m_items.size() - 1; i >= 0; --i) {
        const Item &it = m_items.at(i);
        const qreal lift = (m_mode == Mode::Covers ? 14 : 18) * it.hover;
        if (it.rect.adjusted(0, -lift, 0, 0).contains(c))
            return i;
    }
    return -1;
}

void ShelfView::setHovered(int index)
{
    if (index == m_hovered)
        return;
    if (m_hovered >= 0 && m_hovered < m_items.size())
        m_items[m_hovered].target = 0;
    m_hovered = index;
    if (index >= 0)
        m_items[index].target = 1;
    viewport()->setCursor(index >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (!m_anim.isActive()) {
        m_clock.restart();
        m_anim.start();
    }
}

void ShelfView::animateStep()
{
    const qreal dt = qMin<qreal>(0.05, m_clock.restart() / 1000.0);
    bool moving = false;
    for (Item &it : m_items) {
        if (qFuzzyCompare(it.hover + 1, it.target + 1))
            continue;
        const qreal step = (it.target - it.hover) * qMin<qreal>(1.0, dt * 14);
        it.hover += step;
        if (qAbs(it.target - it.hover) < 0.01)
            it.hover = it.target;
        else
            moving = true;
    }
    viewport()->update();
    if (!moving)
        m_anim.stop();
}

void ShelfView::select(int index, Qt::KeyboardModifiers mods)
{
    if (index < 0) {
        if (!m_selected.isEmpty()) {
            m_selected.clear();
            Q_EMIT selectionChanged();
        }
        viewport()->update();
        return;
    }
    const QString id = m_items.at(index).book.id;
    if (mods & Qt::ControlModifier) {
        if (m_selected.contains(id))
            m_selected.removeAll(id);
        else
            m_selected << id;
        m_anchor = index;
    } else if ((mods & Qt::ShiftModifier) && m_anchor >= 0) {
        m_selected.clear();
        for (int i = qMin(m_anchor, index); i <= qMax(m_anchor, index); ++i)
            m_selected << m_items.at(i).book.id;
    } else {
        m_selected = {id};
        m_anchor = index;
    }
    m_current = index;
    viewport()->update();
    Q_EMIT selectionChanged();
}

void ShelfView::ensureVisible(int index)
{
    if (index < 0 || index >= m_items.size())
        return;
    const QRectF r = m_items.at(index).rect.adjusted(0, -40, 0, kSurfaceFront + kFace + 10);
    QScrollBar *bar = verticalScrollBar();
    if (r.top() < bar->value())
        bar->setValue(int(r.top()));
    else if (r.bottom() > bar->value() + viewport()->height())
        bar->setValue(int(r.bottom() - viewport()->height()));
}

void ShelfView::mouseMoveEvent(QMouseEvent *event)
{
    setHovered(itemAt(event->position().toPoint()));
    QAbstractScrollArea::mouseMoveEvent(event);
}

void ShelfView::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    const int i = itemAt(event->position().toPoint());
    if (event->button() == Qt::RightButton && i >= 0 && m_selected.contains(m_items.at(i).book.id))
        return; // keep the multiple selection for the menu
    select(i, event->modifiers());
}

void ShelfView::mouseDoubleClickEvent(QMouseEvent *event)
{
    const int i = itemAt(event->position().toPoint());
    if (i >= 0 && event->button() == Qt::LeftButton)
        Q_EMIT openRequested(m_items.at(i).book.id);
}

void ShelfView::leaveEvent(QEvent *event)
{
    setHovered(-1);
    QAbstractScrollArea::leaveEvent(event);
}

void ShelfView::keyPressEvent(QKeyEvent *event)
{
    if (m_items.isEmpty()) {
        QAbstractScrollArea::keyPressEvent(event);
        return;
    }
    int next = m_current < 0 ? 0 : m_current;
    auto nearestInRow = [this](int row, qreal x) {
        int best = -1;
        qreal bestDist = 1e9;
        for (int i = 0; i < m_items.size(); ++i) {
            if (m_items.at(i).row != row)
                continue;
            const qreal d = qAbs(m_items.at(i).rect.center().x() - x);
            if (d < bestDist) {
                bestDist = d;
                best = i;
            }
        }
        return best;
    };
    switch (event->key()) {
    case Qt::Key_Left:
        next = qMax(0, next - (m_current < 0 ? 0 : 1));
        break;
    case Qt::Key_Right:
        next = qMin(int(m_items.size()) - 1, next + (m_current < 0 ? 0 : 1));
        break;
    case Qt::Key_Up:
    case Qt::Key_Down: {
        const Item &cur = m_items.at(next);
        const int row = cur.row + (event->key() == Qt::Key_Up ? -1 : 1);
        const int found = nearestInRow(row, cur.rect.center().x());
        if (found >= 0)
            next = found;
        break;
    }
    case Qt::Key_Home:
        next = 0;
        break;
    case Qt::Key_End:
        next = int(m_items.size()) - 1;
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (m_current >= 0)
            Q_EMIT openRequested(m_items.at(m_current).book.id);
        return;
    case Qt::Key_Delete:
        if (!m_selected.isEmpty())
            Q_EMIT removeRequested();
        return;
    case Qt::Key_A:
        if (event->modifiers() & Qt::ControlModifier) {
            m_selected.clear();
            for (const Item &it : std::as_const(m_items))
                m_selected << it.book.id;
            viewport()->update();
            Q_EMIT selectionChanged();
            return;
        }
        [[fallthrough]];
    default:
        QAbstractScrollArea::keyPressEvent(event);
        return;
    }
    select(next, event->modifiers() & Qt::ShiftModifier);
    ensureVisible(next);
}

void ShelfView::contextMenuEvent(QContextMenuEvent *event)
{
    const int i = itemAt(viewport()->mapFrom(this, event->pos()));
    if (i >= 0 && !m_selected.contains(m_items.at(i).book.id))
        select(i, Qt::NoModifier);
    Q_EMIT contextMenuRequested(event->globalPos());
}

bool ShelfView::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *he = static_cast<QHelpEvent *>(event);
        const int i = itemAt(he->pos());
        if (i < 0) {
            QToolTip::hideText();
            return true;
        }
        const Book &b = m_items.at(i).book;
        QString tip = QStringLiteral("<b>%1</b>").arg(b.title.toHtmlEscaped());
        if (!b.authors.isEmpty())
            tip += QStringLiteral("<br/>%1").arg(b.authorText().toHtmlEscaped());
        if (!b.series.isEmpty())
            tip += QStringLiteral("<br/><i>%1</i>").arg((b.seriesIndex > 0 ? QStringLiteral("%1 #%2").arg(b.series).arg(b.seriesIndex) : b.series).toHtmlEscaped());
        QString state = b.finished ? tr("Finished") : b.isNew() ? tr("Not started") : tr("%1% read").arg(qRound(b.progress * 100));
        if (b.readSeconds >= 60)
            state += QStringLiteral(" · ") + tr("read for %1").arg(durationText(b.readSeconds));
        tip += QStringLiteral("<br/><span style=\"color:gray\">%1 · %2</span>").arg(b.format, state);
        QToolTip::showText(he->globalPos(), tip, viewport());
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}

void ShelfView::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        m_dropHover = true;
        viewport()->update();
    }
}

void ShelfView::dragMoveEvent(QDragMoveEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void ShelfView::dropEvent(QDropEvent *event)
{
    m_dropHover = false;
    QStringList paths;
    for (const QUrl &u : event->mimeData()->urls())
        if (u.isLocalFile())
            paths << u.toLocalFile();
    viewport()->update();
    if (!paths.isEmpty()) {
        event->acceptProposedAction();
        Q_EMIT filesDropped(paths);
    }
}

void ShelfView::scrollContentsBy(int, int)
{
    viewport()->update();
}

void ShelfView::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    relayout();
}

void ShelfView::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange)
        viewport()->update();
    QAbstractScrollArea::changeEvent(event);
}

} // namespace DBooks
