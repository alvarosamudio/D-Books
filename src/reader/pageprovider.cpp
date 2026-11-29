// SPDX-License-Identifier: GPL-3.0-or-later
#include "pageprovider.h"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMutex>
#include <QPainter>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextLayout>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>

#include <map>

#include <deque>

namespace DBooks {

QString PageProvider::chapterTitle(PageRef page) const
{
    QString title;
    for (const TocEntry &e : m_doc->toc()) {
        const bool before = isFixed() ? (e.page >= 0 && e.page <= page.page) : e.chapter <= page.chapter;
        if (before)
            title = e.title;
        else if (isFixed() || e.chapter > page.chapter)
            break;
    }
    return title;
}

QColor PageProvider::highlightColor(const QString &name)
{
    if (name == QLatin1String("green"))
        return QColor(120, 210, 110);
    if (name == QLatin1String("blue"))
        return QColor(110, 170, 240);
    if (name == QLatin1String("pink"))
        return QColor(240, 130, 180);
    return QColor(255, 214, 60);
}

QString PageProvider::linkAt(PageRef, const QPointF &)
{
    return {};
}

PageRef PageProvider::followLink(PageRef, const QString &)
{
    return {};
}

namespace {

// Subtle paper grain, one tile per theme colour.
const QImage &paperTile(const QColor &paper)
{
    static QHash<QRgb, QImage> cache;
    auto it = cache.find(paper.rgb());
    if (it != cache.end())
        return *it;
    QImage img(192, 192, QImage::Format_RGB32);
    QRandomGenerator rng(7);
    const bool dark = paper.lightness() < 128;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const int n = rng.bounded(9) - 4;
            const int k = dark ? n / 2 : n;
            img.setPixel(x, y, qRgb(qBound(0, paper.red() + k, 255), qBound(0, paper.green() + k, 255), qBound(0, paper.blue() + k - (dark ? 0 : 1), 255)));
        }
    return *cache.insert(paper.rgb(), img);
}

void fillPaper(QPainter &p, const QRectF &r, const QColor &paper)
{
    p.save();
    p.setClipRect(r);
    p.drawTiledPixmap(r, QPixmap::fromImage(paperTile(paper)));
    p.restore();
}

// ---- reflowable books -------------------------------------------------------------

QString cleanCss(QString css, bool keepFonts)
{
    static const QRegularExpression colors(QStringLiteral("(?<![-\\w])(?:color|background(?:-color|-image)?)\\s*:[^;}\"]*;?"),
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fonts(QStringLiteral("(?<![-\\w])(?:font-family|font-size|line-height|font)\\s*:[^;}\"]*;?"),
                                          QRegularExpression::CaseInsensitiveOption);
    css.remove(colors);
    if (!keepFonts)
        css.remove(fonts);
    return css;
}

QString cleanHtml(const QString &html, bool keepFonts)
{
    QString out = BookDocument::sanitizeHtml(html);
    static const QRegularExpression styleAttr(QStringLiteral("\\bstyle\\s*=\\s*\"([^\"]*)\""), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression styleBlock(QStringLiteral("(<style[^>]*>)(.*?)(</style\\s*>)"),
                                               QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression fontTag(QStringLiteral("<font\\b[^>]*>|</font\\s*>"), QRegularExpression::CaseInsensitiveOption);
    QString result;
    int last = 0;
    auto it = styleAttr.globalMatch(out);
    while (it.hasNext()) {
        const auto m = it.next();
        result += QStringView(out).mid(last, m.capturedStart() - last);
        result += QStringLiteral("style=\"%1\"").arg(cleanCss(m.captured(1), keepFonts));
        last = m.capturedEnd();
    }
    result += QStringView(out).mid(last);
    out = result;
    result.clear();
    last = 0;
    it = styleBlock.globalMatch(out);
    while (it.hasNext()) {
        const auto m = it.next();
        result += QStringView(out).mid(last, m.capturedStart() - last);
        result += m.captured(1) + cleanCss(m.captured(2), keepFonts) + m.captured(3);
        last = m.capturedEnd();
    }
    result += QStringView(out).mid(last);
    if (!keepFonts)
        result.remove(fontTag);
    return result;
}

class ChapterDocument : public QTextDocument
{
public:
    ChapterDocument(BookDocument *book, int chapter, bool keepFonts)
        : m_book(book)
        , m_chapter(chapter)
        , m_keepFonts(keepFonts)
    {
    }

protected:
    QVariant loadResource(int type, const QUrl &name) override
    {
        const QString url = name.toString();
        if (type == QTextDocument::ImageResource) {
            QImage img = QImage::fromData(m_book->resource(m_chapter, url));
            if (img.isNull())
                return QVariant();
            return img;
        }
        if (type == QTextDocument::StyleSheetResource)
            return cleanCss(QString::fromUtf8(m_book->resource(m_chapter, url)), m_keepFonts);
        return QVariant();
    }

private:
    BookDocument *m_book;
    int m_chapter;
    bool m_keepFonts;
};

class ReflowProvider : public PageProvider
{
public:
    explicit ReflowProvider(std::shared_ptr<BookDocument> doc, QObject *parent)
        : PageProvider(std::move(doc), parent)
    {
        m_counts = QList<int>(m_doc->chapterCount(), -1);
        m_paginate.setInterval(15);
        connect(&m_paginate, &QTimer::timeout, this, [this] { countNext(); });
    }

    bool isFixed() const override { return false; }

    void setSettings(const ReaderSettings &s) override
    {
        m_settings = s;
        relayout();
    }

    void setPageSize(const QSizeF &size, qreal dpr) override
    {
        if (size == m_pageSize && qFuzzyCompare(dpr, m_dpr))
            return;
        m_pageSize = size;
        m_dpr = dpr;
        relayout();
    }

    qreal aspect(PageRef) const override
    {
        return m_pageSize.height() > 0 ? m_pageSize.width() / m_pageSize.height() : 0.7;
    }

    PageRef first() const override { return {m_skip == 0 && m_doc->chapterCount() > 1 ? 1 : 0, 0}; }

    void setCoverIsBoard(bool board) override
    {
        const int skip = board && m_doc->firstChapterIsCover() ? 0 : -1;
        if (skip == m_skip)
            return;
        m_skip = skip;
        relayout();
    }

    PageRef last() const override
    {
        const int ch = m_doc->chapterCount() - 1;
        return {ch, qMax(0, const_cast<ReflowProvider *>(this)->pages(ch) - 1)};
    }

    PageRef next(PageRef p) override
    {
        if (p.page + 1 < pages(p.chapter))
            return {p.chapter, p.page + 1};
        for (int ch = p.chapter + 1; ch < m_doc->chapterCount(); ++ch)
            if (pages(ch) > 0)
                return {ch, 0};
        return {};
    }

    PageRef prev(PageRef p) override
    {
        if (p.page > 0)
            return {p.chapter, p.page - 1};
        for (int ch = p.chapter - 1; ch >= 0; --ch)
            if (pages(ch) > 0)
                return {ch, pages(ch) - 1};
        return {};
    }

    QImage image(PageRef ref, const QSize &px) override
    {
        if (!ref.isValid())
            return {};
        const QString key = QStringLiteral("%1:%2:%3x%4").arg(ref.chapter).arg(ref.page).arg(px.width()).arg(px.height());
        auto it = m_cache.constFind(key);
        if (it != m_cache.constEnd())
            return *it;
        QImage img = render(ref, px);
        if (m_cache.size() > 24) {
            m_cache.remove(m_cacheOrder.takeFirst());
        }
        m_cache.insert(key, img);
        m_cacheOrder << key;
        return img;
    }

    QString position(PageRef ref) override
    {
        QTextDocument *d = doc(ref.chapter);
        if (!d)
            return QStringLiteral("c:0:0");
        const int pos = d->documentLayout()->hitTest(QPointF(1, ref.page * contentHeight() + 1), Qt::FuzzyHit);
        return QStringLiteral("c:%1:%2").arg(ref.chapter).arg(qMax(0, pos));
    }

    PageRef fromPosition(const QString &position) override
    {
        const QStringList parts = position.split(QLatin1Char(':'));
        if (parts.size() < 3 || parts.first() != QLatin1String("c"))
            return first();
        const int ch = qBound(0, parts.at(1).toInt(), m_doc->chapterCount() - 1);
        if (ch == m_skip)
            return first();
        return {ch, pageOfPosition(ch, parts.at(2).toInt())};
    }

    double progress(PageRef ref) override
    {
        if (!ref.isValid())
            return 0;
        const int total = pageTotal();
        if (total > 1)
            return double(pageNumber(ref) - 1) / (total - 1);
        const int n = m_doc->chapterCount();
        const int pc = qMax(1, pages(ref.chapter));
        return n > 0 ? (ref.chapter + double(ref.page) / pc) / n : 0;
    }

    PageRef atProgress(double f) override
    {
        f = qBound(0.0, f, 1.0);
        const int total = pageTotal();
        if (total > 0) {
            int index = qRound(f * (total - 1));
            for (int ch = 0; ch < m_counts.size(); ++ch) {
                if (index < m_counts.at(ch))
                    return {ch, index};
                index -= m_counts.at(ch);
            }
            return last();
        }
        const double x = f * m_doc->chapterCount();
        const int ch = qBound(0, int(x), m_doc->chapterCount() - 1);
        return {ch, qBound(0, int((x - ch) * pages(ch)), qMax(0, pages(ch) - 1))};
    }

    int pageNumber(PageRef ref) override
    {
        int n = 0;
        for (int ch = 0; ch < ref.chapter; ++ch) {
            if (m_counts.value(ch) < 0)
                return -1;
            n += m_counts.at(ch);
        }
        return n + ref.page + 1;
    }

    int pageTotal() override
    {
        int n = 0;
        for (int c : std::as_const(m_counts)) {
            if (c < 0)
                return -1;
            n += c;
        }
        return n;
    }

    PageRef tocTarget(const TocEntry &e) override
    {
        const int ch = qBound(0, e.chapter, m_doc->chapterCount() - 1);
        if (ch == m_skip)
            return first();
        QTextDocument *d = doc(ch);
        if (!d)
            return {ch, 0};
        int pos = -1;
        if (!e.anchor.isEmpty())
            pos = anchorPosition(d, e.anchor);
        if (pos < 0 && !e.headingText.isEmpty()) {
            const QTextCursor c = d->find(e.headingText);
            if (!c.isNull())
                pos = c.selectionStart();
        }
        return {ch, pos < 0 ? 0 : pageOfPosition(ch, pos)};
    }

    QString linkAt(PageRef ref, const QPointF &f) override
    {
        QTextDocument *d = doc(ref.chapter);
        if (!d)
            return {};
        const QRectF content = contentRect();
        const QPointF p(f.x() * m_pageSize.width() - content.left(),
                        f.y() * m_pageSize.height() - content.top() + ref.page * contentHeight());
        if (p.x() < 0 || p.x() > content.width() || p.y() < ref.page * contentHeight()
            || p.y() > (ref.page + 1) * contentHeight())
            return {};
        return d->documentLayout()->anchorAt(p);
    }

    PageRef followLink(PageRef from, const QString &href) override
    {
        int ch = from.chapter;
        QString anchor;
        if (!m_doc->resolveLink(from.chapter, href, &ch, &anchor))
            return {};
        TocEntry e;
        e.chapter = ch;
        e.anchor = anchor;
        return tocTarget(e);
    }

    QList<SearchHit> search(const QString &text) override
    {
        QList<SearchHit> hits;
        if (text.trimmed().isEmpty())
            return hits;
        for (int ch = 0; ch < m_doc->chapterCount() && hits.size() < 500; ++ch) {
            QTextDocument *d = doc(ch);
            if (!d)
                continue;
            QTextCursor c(d);
            while (hits.size() < 500) {
                c = d->find(text, c);
                if (c.isNull())
                    break;
                const QString block = c.block().text();
                const int at = c.selectionStart() - c.block().position();
                const int from = qMax(0, at - 40);
                QString snip = block.mid(from, 100).simplified();
                if (from > 0)
                    snip.prepend(QStringLiteral("…"));
                SearchHit h;
                h.position = QStringLiteral("c:%1:%2").arg(ch).arg(c.selectionStart());
                h.snippet = snip;
                h.where = chapterTitle({ch, pageOfPosition(ch, c.selectionStart())});
                hits << h;
            }
        }
        return hits;
    }

    void setHighlight(const QString &text) override
    {
        if (m_highlight == text)
            return;
        m_highlight = text;
        m_cache.clear();
        m_cacheOrder.clear();
        Q_EMIT pageReady();
    }

    QString snippet(PageRef ref) override
    {
        QTextDocument *d = doc(ref.chapter);
        if (!d)
            return {};
        const int start = d->documentLayout()->hitTest(QPointF(1, ref.page * contentHeight() + 1), Qt::FuzzyHit);
        QTextCursor c(d);
        c.setPosition(qMax(0, start));
        c.movePosition(QTextCursor::NextWord, QTextCursor::KeepAnchor, 10);
        QString s = c.selectedText().simplified();
        if (s.size() > 70)
            s = s.left(70) + QStringLiteral("…");
        return s;
    }

    int hitPosition(PageRef ref, const QPointF &f) override
    {
        QTextDocument *d = doc(ref.chapter);
        if (!d)
            return -1;
        const QRectF content = contentRect();
        const qreal ch = contentHeight();
        QPointF p(f.x() * m_pageSize.width() - content.left(), f.y() * m_pageSize.height() - content.top());
        p.setX(qBound<qreal>(0, p.x(), content.width()));
        p.setY(qBound<qreal>(0, p.y(), ch - 1) + ref.page * ch);
        // The nearest line (points often fall in the leading between lines),
        // then the character under x in that line.
        const int approx = d->documentLayout()->hitTest(p, Qt::FuzzyHit);
        QTextBlock b = d->findBlock(qMax(0, approx));
        for (int i = 0; i < 2 && b.previous().isValid(); ++i)
            b = b.previous();
        int best = approx;
        qreal bestDist = 1e9;
        for (int n = 0; b.isValid() && n < 5; b = b.next(), ++n) {
            const QTextLayout *l = b.layout();
            if (!l)
                continue;
            const QRectF br = d->documentLayout()->blockBoundingRect(b);
            for (int i = 0; i < l->lineCount(); ++i) {
                const QTextLine line = l->lineAt(i);
                const qreal top = br.top() + line.y(), bottom = top + line.height();
                const qreal dist = p.y() < top ? top - p.y() : p.y() > bottom ? p.y() - bottom : 0;
                if (dist < bestDist) {
                    bestDist = dist;
                    best = b.position() + line.xToCursor(p.x() - br.left());
                }
            }
        }
        return best;
    }

    QList<QRectF> rangeRects(PageRef ref, int from, int to) override
    {
        QList<QRectF> out;
        QTextDocument *d = doc(ref.chapter);
        if (!d || from >= to)
            return out;
        const QRectF content = contentRect();
        const qreal ch = contentHeight();
        const qreal top = ref.page * ch, bottom = top + ch;
        for (QTextBlock b = d->findBlock(from); b.isValid() && b.position() <= to; b = b.next()) {
            const QTextLayout *l = b.layout();
            const QRectF br = d->documentLayout()->blockBoundingRect(b);
            if (!l || br.top() > bottom)
                break;
            for (int i = 0; i < l->lineCount(); ++i) {
                const QTextLine line = l->lineAt(i);
                const int ls = b.position() + line.textStart();
                const int le = ls + line.textLength();
                if (le < from || ls > to)
                    continue;
                const qreal y = br.top() + line.y();
                if (y + line.height() <= top || y >= bottom)
                    continue;
                const qreal x1 = line.cursorToX(qMax(from, ls) - b.position());
                const qreal x2 = line.cursorToX(qMin(to, le) - b.position());
                const QRectF r(br.left() + qMin(x1, x2) + content.left(), y - top + content.top(), qAbs(x2 - x1), line.height());
                out << QRectF(r.x() / m_pageSize.width(), r.y() / m_pageSize.height(), r.width() / m_pageSize.width(), r.height() / m_pageSize.height());
            }
        }
        return out;
    }

    QString textRange(int chapter, int from, int to) override
    {
        QTextDocument *d = doc(chapter);
        if (!d)
            return {};
        QTextCursor c(d);
        c.setPosition(qBound(0, from, d->characterCount() - 1));
        c.setPosition(qBound(0, to, d->characterCount() - 1), QTextCursor::KeepAnchor);
        return c.selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n')).replace(QChar::LineSeparator, QLatin1Char('\n'));
    }

    void setHighlights(const QList<Highlight> &highlights) override
    {
        m_marks = highlights;
        m_cache.clear();
        m_cacheOrder.clear();
        Q_EMIT pageReady();
    }

    void setBusy(bool busy) override { m_busy = busy; }

    // The last contents entry that starts on or before this page (books
    // often hold several chapters in one file).
    QString chapterTitle(PageRef page) const override
    {
        auto *self = const_cast<ReflowProvider *>(this);
        const QList<TocEntry> &toc = m_doc->toc();
        QString title;
        for (int i = 0; i < toc.size(); ++i) {
            const TocEntry &e = toc.at(i);
            if (e.chapter > page.chapter)
                break;
            if (e.chapter < page.chapter) {
                title = e.title;
                continue;
            }
            auto it = m_tocPages.constFind(i);
            if (it == m_tocPages.constEnd())
                it = self->m_tocPages.insert(i, self->tocTarget(e).page);
            if (*it <= page.page)
                title = e.title;
        }
        return title;
    }

private:
    QRectF contentRect() const
    {
        static const double side[3] = {0.06, 0.09, 0.13};
        const qreal mx = qRound(m_pageSize.width() * side[m_settings.margins]);
        const qreal top = qRound(qMax<qreal>(28, m_pageSize.height() * 0.07));
        const qreal bottom = qRound(qMax<qreal>(30, m_pageSize.height() * 0.075));
        return QRectF(mx, top, m_pageSize.width() - 2 * mx, m_pageSize.height() - top - bottom);
    }
    qreal contentHeight() const { return contentRect().height(); }

    void relayout()
    {
        m_tocPages.clear();
        m_docs.clear();
        m_lru.clear();
        m_cache.clear();
        m_cacheOrder.clear();
        m_counts = QList<int>(m_doc->chapterCount(), -1);
        if (m_skip >= 0 && m_skip < m_counts.size())
            m_counts[m_skip] = 0;
        if (m_pageSize.isEmpty())
            return;
        m_paginate.start();
        Q_EMIT layoutChanged();
    }

    QTextDocument *doc(int ch)
    {
        if (ch < 0 || ch >= m_doc->chapterCount() || m_pageSize.isEmpty())
            return nullptr;
        auto it = m_docs.find(ch);
        if (it != m_docs.end()) {
            m_lru.removeAll(ch);
            m_lru << ch;
            return it->second.get();
        }
        auto d = build(ch);
        QTextDocument *raw = d.get();
        m_docs.emplace(ch, std::move(d));
        m_lru << ch;
        while (m_lru.size() > 6) {
            const int drop = m_lru.takeFirst();
            m_docs.erase(drop);
        }
        if (ch != m_skip)
            m_counts[ch] = qMax(1, raw->pageCount());
        return raw;
    }

    std::unique_ptr<QTextDocument> build(int ch) const
    {
        const bool keep = m_settings.publisherStyles;
        auto d = std::make_unique<ChapterDocument>(m_doc.get(), ch, keep);
        d->setUndoRedoEnabled(false);
        QFont font(m_settings.effectiveFont());
        font.setPixelSize(m_settings.fontSize);
        font.setStyleStrategy(QFont::PreferAntialias);
        font.setHintingPreference(QFont::PreferNoHinting);
        d->setDefaultFont(font);
        d->setDefaultStyleSheet(QStringLiteral("a { color: %1; text-decoration: none; } h1, h2, h3 { text-align: center; } "
                                               "p { margin-top: 0; margin-bottom: 0.35em; } img { }")
                                    .arg(m_settings.link().name()));
        const QRectF content = contentRect();
        d->setDocumentMargin(0);
        d->setPageSize(content.size());
        QElapsedTimer clock;
        clock.start();
        const QString html = cleanHtml(m_doc->chapterHtml(ch), keep);
        const qint64 tClean = clock.restart();
        d->setHtml(html);
        const qint64 tSet = clock.restart();
        normalize(d.get(), content.size());
        const qint64 tNorm = clock.restart();
        if (qEnvironmentVariableIsSet("DBOOKS_PROFILE") && tClean + tSet + tNorm > 30)
            qInfo() << "D-Books: chapter" << ch << "chars" << html.size() << "clean" << tClean << "setHtml" << tSet << "normalize" << tNorm;
        return d;
    }

    // Applies the reading settings on top of the book's own formatting.
    void normalize(QTextDocument *d, const QSizeF &content) const
    {
        // First collect the changes, then apply them: changing a fragment
        // while iterating splits and merges fragments under the iterator.
        struct BlockChange {
            int position;
            QTextBlockFormat format;
        };
        struct CharChange {
            int from;
            int to;
            QTextCharFormat format;
        };
        QList<BlockChange> blocks;
        QList<CharChange> chars;
        const QColor ink = m_settings.ink();
        const QColor link = m_settings.link();
        for (QTextBlock block = d->begin(); block.isValid(); block = block.next()) {
            QTextBlockFormat bf = block.blockFormat();
            bool changed = false;
            if (bf.background().style() != Qt::NoBrush) {
                bf.clearBackground();
                changed = true;
            }
            if (bf.headingLevel() == 0) {
                bf.setLineHeight(m_settings.lineHeight * 100, QTextBlockFormat::ProportionalHeight);
                changed = true;
                const Qt::Alignment a = bf.alignment() & Qt::AlignHorizontal_Mask;
                if (m_settings.justify && (a == Qt::AlignLeft || a == Qt::AlignLeading || a == 0 || a == (Qt::AlignLeft | Qt::AlignAbsolute)))
                    bf.setAlignment(Qt::AlignJustify);
                else if (!m_settings.justify && a == Qt::AlignJustify)
                    bf.setAlignment(Qt::AlignLeft);
            }
            if (changed)
                blocks << BlockChange{block.position(), bf};
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment frag = it.fragment();
                if (!frag.isValid())
                    continue;
                const QTextCharFormat cf = frag.charFormat();
                const int from = frag.position(), to = frag.position() + frag.length();
                if (cf.isImageFormat()) {
                    QTextImageFormat img = cf.toImageFormat();
                    const QImage pic = d->resource(QTextDocument::ImageResource, QUrl(img.name())).value<QImage>();
                    if (pic.isNull())
                        continue;
                    QSizeF natural(img.width() > 0 ? img.width() : pic.width(), img.height() > 0 ? img.height() : pic.height());
                    if (img.width() > 0 && img.height() <= 0)
                        natural.setHeight(pic.height() * img.width() / qMax(1, pic.width()));
                    if (img.height() > 0 && img.width() <= 0)
                        natural.setWidth(pic.width() * img.height() / qMax(1, pic.height()));
                    // Large pictures fill the page width (scaled down to fit the page).
                    QSizeF fit = natural;
                    if (natural.width() > content.width() * 0.5 || natural.height() > content.height() * 0.5)
                        fit = natural.scaled(content.width(), content.height() * 0.96, Qt::KeepAspectRatio);
                    img.setWidth(fit.width());
                    img.setHeight(fit.height());
                    chars << CharChange{from, to, img};
                    continue;
                }
                QTextCharFormat nf = cf;
                nf.setForeground(cf.isAnchor() && !cf.anchorHref().isEmpty() ? link : ink);
                nf.clearBackground();
                if (!m_settings.publisherStyles) {
                    nf.clearProperty(QTextFormat::FontFamilies);
                    nf.clearProperty(QTextFormat::FontPointSize);
                    nf.clearProperty(QTextFormat::FontPixelSize);
                    nf.clearProperty(QTextFormat::FontStyleHint);
                }
                if (nf != cf)
                    chars << CharChange{from, to, nf};
            }
        }
        // Formats only change, never the text, so the positions stay valid.
        QTextCursor cursor(d);
        cursor.beginEditBlock();
        for (const BlockChange &c : std::as_const(blocks)) {
            cursor.setPosition(c.position);
            cursor.setBlockFormat(c.format);
        }
        for (const CharChange &c : std::as_const(chars)) {
            cursor.setPosition(c.from);
            cursor.setPosition(c.to, QTextCursor::KeepAnchor);
            cursor.setCharFormat(c.format);
        }
        cursor.endEditBlock();
    }

    int pages(int ch)
    {
        if (ch < 0 || ch >= m_counts.size())
            return 0;
        if (m_counts.at(ch) < 0)
            doc(ch);
        return qMax(0, m_counts.value(ch));
    }

    int pageOfPosition(int ch, int pos)
    {
        QTextDocument *d = doc(ch);
        if (!d)
            return 0;
        pos = qBound(0, pos, d->characterCount() - 1);
        const QTextBlock b = d->findBlock(pos);
        if (!b.isValid())
            return 0;
        qreal y = d->documentLayout()->blockBoundingRect(b).top();
        if (const QTextLayout *l = b.layout()) {
            const QTextLine line = l->lineForTextPosition(pos - b.position());
            if (line.isValid())
                y += line.y();
        }
        return qBound(0, int((y + 1) / contentHeight()), qMax(0, pages(ch) - 1));
    }

    static int anchorPosition(QTextDocument *d, const QString &anchor)
    {
        for (QTextBlock b = d->begin(); b.isValid(); b = b.next()) {
            for (auto it = b.begin(); !it.atEnd(); ++it) {
                const QTextFragment f = it.fragment();
                if (f.isValid() && f.charFormat().anchorNames().contains(anchor))
                    return f.position();
            }
        }
        return -1;
    }

    void countNext()
    {
        if (m_busy)
            return;
        // Several small chapters per tick, within a few milliseconds, so the
        // window keeps responding while long books are counted.
        QElapsedTimer budget;
        budget.start();
        int ch = 0;
        while (budget.elapsed() < 12) {
            while (ch < m_counts.size() && m_counts.at(ch) >= 0)
                ++ch;
            if (ch >= m_counts.size()) {
                m_paginate.stop();
                Q_EMIT countChanged();
                return;
            }
            if (m_docs.count(ch) == 0) {
                // Count without keeping the document (unless it is cached already).
                auto d = build(ch);
                m_counts[ch] = qMax(1, d->pageCount());
            } else {
                m_counts[ch] = qMax(1, m_docs.at(ch)->pageCount());
            }
        }
    }

    QImage render(PageRef ref, const QSize &px)
    {
        QImage img(px, QImage::Format_ARGB32_Premultiplied);
        img.setDevicePixelRatio(m_dpr);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QSizeF logical(px.width() / m_dpr, px.height() / m_dpr);
        fillPaper(p, QRectF(QPointF(0, 0), logical), m_settings.paper());
        // The page is drawn for m_pageSize; scale when asked for another size.
        p.scale(logical.width() / m_pageSize.width(), logical.height() / m_pageSize.height());
        QTextDocument *d = doc(ref.chapter);
        if (!d)
            return img;
        const QRectF content = contentRect();
        const qreal ch = contentHeight();
        QAbstractTextDocumentLayout::PaintContext ctx;
        ctx.palette.setColor(QPalette::Text, m_settings.ink());
        ctx.palette.setColor(QPalette::Link, m_settings.link());
        ctx.clip = QRectF(0, ref.page * ch, content.width() + 2, ch);
        if (!m_highlight.isEmpty()) {
            const int start = d->documentLayout()->hitTest(QPointF(0, ref.page * ch), Qt::FuzzyHit);
            const int end = d->documentLayout()->hitTest(QPointF(content.width(), (ref.page + 1) * ch - 1), Qt::FuzzyHit);
            QTextCursor c(d);
            c.setPosition(qMax(0, start - 200));
            while (true) {
                c = d->find(m_highlight, c);
                if (c.isNull() || c.selectionStart() > end + 1)
                    break;
                QAbstractTextDocumentLayout::Selection sel;
                sel.cursor = c;
                QColor mark = m_settings.theme == ReaderSettings::Night ? QColor(200, 160, 40, 120) : QColor(255, 214, 60, 150);
                sel.format.setBackground(mark);
                ctx.selections << sel;
            }
        }
        // Passages the reader marked.
        for (const Highlight &h : std::as_const(m_marks)) {
            if (h.chapter != ref.chapter)
                continue;
            QAbstractTextDocumentLayout::Selection sel;
            sel.cursor = QTextCursor(d);
            sel.cursor.setPosition(qBound(0, h.from, d->characterCount() - 1));
            sel.cursor.setPosition(qBound(0, h.to, d->characterCount() - 1), QTextCursor::KeepAnchor);
            QColor c = highlightColor(h.color);
            c.setAlpha(m_settings.theme == ReaderSettings::Night ? 90 : 120);
            sel.format.setBackground(c);
            if (!h.note.isEmpty())
                sel.format.setUnderlineStyle(QTextCharFormat::DotLine);
            ctx.selections << sel;
        }
        p.save();
        p.translate(content.left(), content.top() - ref.page * ch);
        p.setClipRect(ctx.clip);
        d->documentLayout()->draw(&p, ctx);
        p.restore();
        // Running head and page number.
        QFont small(m_settings.effectiveFont());
        small.setPixelSize(qMax(9, int(m_settings.fontSize * 0.68)));
        small.setItalic(true);
        p.setFont(small);
        QColor dim = m_settings.ink();
        dim.setAlphaF(0.5f);
        p.setPen(dim);
        const QString head = chapterTitle(ref);
        const QFontMetricsF fm(small);
        if (ref.page > 0 && !head.isEmpty())
            p.drawText(QRectF(content.left(), content.top() * 0.35, content.width(), fm.height()), Qt::AlignCenter,
                       fm.elidedText(head, Qt::ElideRight, content.width()));
        const int number = pageNumber(ref);
        small.setItalic(false);
        p.setFont(small);
        if (number > 0)
            p.drawText(QRectF(content.left(), m_pageSize.height() - (m_pageSize.height() - content.bottom()) * 0.62, content.width(), fm.height()),
                       Qt::AlignCenter, QString::number(number));
        return img;
    }

    ReaderSettings m_settings;
    QSizeF m_pageSize;
    qreal m_dpr = 1;
    QList<int> m_counts;
    std::map<int, std::unique_ptr<QTextDocument>> m_docs;
    QList<int> m_lru;
    QHash<QString, QImage> m_cache;
    QStringList m_cacheOrder;
    QTimer m_paginate;
    QString m_highlight;
    QList<Highlight> m_marks;
    QHash<int, int> m_tocPages; // contents entry -> page in its chapter
    int m_skip = -1; // cover chapter not shown
    bool m_busy = false;
};

// ---- fixed layout ---------------------------------------------------------------

class RenderThread : public QThread
{
    Q_OBJECT
public:
    explicit RenderThread(BookDocument *doc, QObject *parent)
        : QThread(parent)
        , m_doc(doc)
    {
    }

    ~RenderThread() override
    {
        {
            QMutexLocker lock(&m_lock);
            m_stop = true;
            m_cond.wakeAll();
        }
        wait();
    }

    // The newest request is served first; older ones may be dropped.
    void request(int page, const QSize &size, int generation)
    {
        QMutexLocker lock(&m_lock);
        for (auto it = m_queue.begin(); it != m_queue.end();) {
            if (it->page == page)
                it = m_queue.erase(it);
            else
                ++it;
        }
        m_queue.push_back({page, size, generation});
        m_cond.wakeAll();
    }

    void setNightInk(const QColor &paper, const QColor &ink, bool invert)
    {
        QMutexLocker lock(&m_lock);
        m_paper = paper;
        m_ink = ink;
        m_invert = invert;
    }

Q_SIGNALS:
    void rendered(int page, const QSize &size, int generation, const QImage &image);

protected:
    void run() override
    {
        while (true) {
            Job job;
            bool invert;
            QColor paper, ink;
            {
                QMutexLocker lock(&m_lock);
                while (!m_stop && m_queue.empty())
                    m_cond.wait(&m_lock);
                if (m_stop)
                    return;
                job = m_queue.back();
                m_queue.pop_back();
                invert = m_invert;
                paper = m_paper;
                ink = m_ink;
            }
            QImage img;
            {
                QMutexLocker lock(m_doc->mutex());
                img = m_doc->renderPage(job.page, job.size);
            }
            if (invert && !img.isNull()) {
                // Light pages become the night paper, dark text the night ink.
                img = img.convertToFormat(QImage::Format_ARGB32);
                for (int y = 0; y < img.height(); ++y) {
                    QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
                    for (int x = 0; x < img.width(); ++x) {
                        const QRgb c = line[x];
                        const double l = (qRed(c) * 0.299 + qGreen(c) * 0.587 + qBlue(c) * 0.114) / 255.0;
                        const double t = 1.0 - l;
                        line[x] = qRgb(int(paper.red() + (ink.red() - paper.red()) * t),
                                       int(paper.green() + (ink.green() - paper.green()) * t),
                                       int(paper.blue() + (ink.blue() - paper.blue()) * t));
                    }
                }
            }
            Q_EMIT rendered(job.page, job.size, job.generation, img);
        }
    }

private:
    struct Job {
        int page = 0;
        QSize size;
        int generation = 0;
    };
    BookDocument *m_doc;
    QMutex m_lock;
    QWaitCondition m_cond;
    std::deque<Job> m_queue;
    bool m_stop = false;
    bool m_invert = false;
    QColor m_paper, m_ink;
};

class FixedProvider : public PageProvider
{
public:
    explicit FixedProvider(std::shared_ptr<BookDocument> doc, QObject *parent)
        : PageProvider(std::move(doc), parent)
        , m_thread(new RenderThread(m_doc.get(), this))
    {
        connect(m_thread, &RenderThread::rendered, this, [this](int page, const QSize &size, int gen, const QImage &img) {
            m_pending.remove(page);
            if (gen != m_generation || img.isNull())
                return;
            m_cache.insert(page, img);
            m_requested.insert(page, size);
            m_order.removeAll(page);
            m_order << page;
            while (m_order.size() > 16)
                m_cache.remove(m_order.takeFirst());
            Q_EMIT pageReady();
        }, Qt::QueuedConnection);
        m_thread->start(QThread::LowPriority);
    }

    bool isFixed() const override { return true; }

    void setSettings(const ReaderSettings &s) override
    {
        const bool invert = s.invertFixedAtNight && s.theme == ReaderSettings::Night;
        const bool changed = invert != m_invert;
        m_settings = s;
        m_invert = invert;
        m_thread->setNightInk(s.paper(), s.ink(), invert);
        if (changed) {
            ++m_generation;
            m_cache.clear();
            m_order.clear();
            m_pending.clear();
            Q_EMIT pageReady();
        }
    }

    void setPageSize(const QSizeF &size, qreal dpr) override
    {
        m_pageSize = size;
        m_dpr = dpr;
    }

    qreal aspect(PageRef p) const override
    {
        const QSizeF s = m_doc->pageSize(qMax(0, p.page));
        return s.height() > 0 ? s.width() / s.height() : 0.7;
    }

    PageRef first() const override { return {0, m_first}; }
    PageRef last() const override { return {0, m_doc->pageCount() - 1}; }
    PageRef next(PageRef p) override { return p.page + 1 < m_doc->pageCount() ? PageRef{0, qMax(m_first, p.page + 1)} : PageRef{}; }
    PageRef prev(PageRef p) override { return p.page > m_first ? PageRef{0, p.page - 1} : PageRef{}; }

    void setCoverIsBoard(bool board) override
    {
        m_first = board && m_doc->pageCount() > 1 ? 1 : 0;
        Q_EMIT layoutChanged();
    }

    QImage image(PageRef ref, const QSize &px) override
    {
        if (!ref.isValid() || ref.page >= m_doc->pageCount())
            return {};
        // Neighbours first: the newest request (this page) is rendered first.
        for (int d : {3, 2, -2, 1, -1})
            want(ref.page + d, px);
        auto it = m_cache.constFind(ref.page);
        QImage img;
        if (it != m_cache.constEnd()) {
            img = *it;
            const QSize got = img.size();
            const bool sharp = qAbs(got.width() - px.width()) <= 2 || qAbs(got.height() - px.height()) <= 2;
            if (!sharp)
                want(ref.page, px, true);
        } else {
            want(ref.page, px, true);
        }
        if (!img.isNull() && m_hits.contains(ref.page)) {
            img = img.copy();
            QPainter p(&img);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 214, 60, 110));
            for (const QRectF &r : m_hits.value(ref.page))
                p.drawRect(QRectF(r.x() * img.width(), r.y() * img.height(), r.width() * img.width(), r.height() * img.height()));
        }
        return img;
    }

    QString position(PageRef ref) override { return QStringLiteral("p:%1").arg(qMax(0, ref.page)); }

    PageRef fromPosition(const QString &position) override
    {
        if (!position.startsWith(QLatin1String("p:")))
            return first();
        return {0, qBound(m_first, position.mid(2).toInt(), m_doc->pageCount() - 1)};
    }

    double progress(PageRef ref) override
    {
        const int n = m_doc->pageCount() - m_first;
        return n > 1 ? double(ref.page - m_first) / (n - 1) : 0;
    }

    PageRef atProgress(double f) override
    {
        return {0, qBound(m_first, m_first + qRound(f * (m_doc->pageCount() - 1 - m_first)), m_doc->pageCount() - 1)};
    }

    int pageNumber(PageRef ref) override { return ref.page + 1; }
    int pageTotal() override { return m_doc->pageCount(); }

    PageRef tocTarget(const TocEntry &e) override
    {
        return {0, qBound(m_first, e.page, m_doc->pageCount() - 1)};
    }

    QList<SearchHit> search(const QString &text) override
    {
        QList<SearchHit> hits;
        m_hits.clear();
        if (text.trimmed().isEmpty()) {
            Q_EMIT pageReady();
            return hits;
        }
        for (int i = 0; i < m_doc->pageCount() && hits.size() < 500; ++i) {
            QList<QRectF> rects;
            {
                QMutexLocker lock(m_doc->mutex());
                rects = m_doc->search(i, text);
            }
            if (rects.isEmpty())
                continue;
            m_hits.insert(i, rects);
            SearchHit h;
            h.position = QStringLiteral("p:%1").arg(i);
            h.where = PageProvider::tr("Page %1").arg(i + 1);
            h.snippet = rects.size() == 1 ? PageProvider::tr("1 match") : PageProvider::tr("%1 matches").arg(rects.size());
            hits << h;
        }
        Q_EMIT pageReady();
        return hits;
    }

    void setHighlight(const QString &text) override
    {
        if (text.isEmpty() && !m_hits.isEmpty()) {
            m_hits.clear();
            Q_EMIT pageReady();
        }
    }

    QString snippet(PageRef ref) override { return PageProvider::tr("Page %1").arg(ref.page + 1); }

    QList<QSizeF> pageSizes() override
    {
        QMutexLocker lock(m_doc->mutex());
        return m_doc->pageSizes();
    }

    QString linkAt(PageRef ref, const QPointF &f) override
    {
        QList<PageLink> links;
        {
            QMutexLocker lock(m_doc->mutex());
            links = m_doc->links(ref.page);
        }
        for (const PageLink &l : std::as_const(links))
            if (l.area.contains(f))
                return l.page >= 0 ? QStringLiteral("page:%1").arg(l.page) : l.url;
        return {};
    }

    PageRef followLink(PageRef, const QString &href) override
    {
        if (!href.startsWith(QLatin1String("page:")))
            return {};
        return {0, qBound(0, href.mid(5).toInt(), m_doc->pageCount() - 1)};
    }

private:
    void want(int page, const QSize &px, bool force = false)
    {
        if (page < 0 || page >= m_doc->pageCount())
            return;
        if (!force && (m_cache.contains(page) || m_pending.contains(page)))
            return;
        if (m_pending.contains(page) && m_pendingSize.value(page) == px && !force)
            return;
        if (force && m_pending.contains(page) && m_pendingSize.value(page) == px)
            return;
        m_pending.insert(page);
        m_pendingSize.insert(page, px);
        m_thread->request(page, px, m_generation);
    }

    RenderThread *m_thread;
    ReaderSettings m_settings;
    QSizeF m_pageSize;
    qreal m_dpr = 1;
    bool m_invert = false;
    int m_generation = 0;
    int m_first = 0; // 1 when page 0 is the hard cover
    QHash<int, QImage> m_cache;
    QHash<int, QSize> m_requested;
    QList<int> m_order;
    QSet<int> m_pending;
    QHash<int, QSize> m_pendingSize;
    QHash<int, QList<QRectF>> m_hits;
};

} // namespace

PageProvider *PageProvider::create(std::shared_ptr<BookDocument> doc, QObject *parent)
{
    if (doc->layout() == BookDocument::Layout::Fixed)
        return new FixedProvider(std::move(doc), parent);
    return new ReflowProvider(std::move(doc), parent);
}

} // namespace DBooks

#include "pageprovider.moc"
