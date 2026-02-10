// SPDX-License-Identifier: GPL-3.0-or-later
#include "pageprovider.h"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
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

} // namespace DBooks

#include "pageprovider.moc"
