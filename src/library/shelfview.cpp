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

} // namespace DBooks
