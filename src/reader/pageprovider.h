// SPDX-License-Identifier: GPL-3.0-or-later
// Pages of an open book for the reader. Reflowable books are paginated
// with the text engine for the current page size and text settings
// (chapter by chapter, counting the rest in the background); fixed-layout
// books are rendered in a worker thread and cached.
#pragma once

#include "bookdocument.h"
#include "library.h"
#include "readersettings.h"

#include <QHash>
#include <QImage>
#include <QObject>

#include <memory>

namespace DBooks {

struct PageRef {
    int chapter = -1;
    int page = -1;
    bool isValid() const { return chapter >= 0 && page >= 0; }
    bool operator==(const PageRef &o) const { return chapter == o.chapter && page == o.page; }
    bool operator!=(const PageRef &o) const { return !(*this == o); }
};

struct SearchHit {
    QString position;
    QString snippet;
    QString where; // "Page 12" or the chapter title
};

class PageProvider : public QObject
{
    Q_OBJECT
public:
    static PageProvider *create(std::shared_ptr<BookDocument> doc, QObject *parent = nullptr);

    BookDocument *document() const { return m_doc.get(); }
    virtual bool isFixed() const = 0;
    virtual void setSettings(const ReaderSettings &settings) = 0;
    // Logical size of one page on screen and the screen's pixel ratio.
    virtual void setPageSize(const QSizeF &size, qreal dpr) = 0;
    // Width / height of a page (fixed layout); reflowable pages take any size.
    virtual qreal aspect(PageRef page) const = 0;

    virtual PageRef first() const = 0;
    virtual PageRef last() const = 0;
    virtual PageRef next(PageRef page) = 0;
    virtual PageRef prev(PageRef page) = 0;

    // The page picture at this pixel size; null while it is being prepared
    // (pageReady() follows).
    virtual QImage image(PageRef page, const QSize &pixels) = 0;

    virtual QString position(PageRef page) = 0;
    virtual PageRef fromPosition(const QString &position) = 0;
    virtual double progress(PageRef page) = 0;
    virtual PageRef atProgress(double fraction) = 0;
    // 1-based page number and total, or -1 while still counting.
    virtual int pageNumber(PageRef page) = 0;
    virtual int pageTotal() = 0;
    virtual QString chapterTitle(PageRef page) const;
    virtual PageRef tocTarget(const TocEntry &entry) = 0;
    // Link under a point of the page (fractions of the page size).
    virtual QString linkAt(PageRef page, const QPointF &fraction);
    // Target of an internal link; invalid for links leaving the book.
    virtual PageRef followLink(PageRef from, const QString &href);
    virtual QList<SearchHit> search(const QString &text) = 0;
    // Matches of this text are highlighted on the pages (empty = none).
    virtual void setHighlight(const QString &text) = 0;
    // A few words from the page, to name a bookmark.
    virtual QString snippet(PageRef page) = 0;
    // ---- text selection (reflowable books) -----------------------------------
    // Character position of the chapter under a point of the page, or -1.
    virtual int hitPosition(PageRef page, const QPointF &fraction)
    {
        Q_UNUSED(page)
        Q_UNUSED(fraction)
        return -1;
    }
    // Areas covered by a character range on a page, as fractions of the page.
    virtual QList<QRectF> rangeRects(PageRef page, int from, int to)
    {
        Q_UNUSED(page)
        Q_UNUSED(from)
        Q_UNUSED(to)
        return {};
    }
    virtual QString textRange(int chapter, int from, int to)
    {
        Q_UNUSED(chapter)
        Q_UNUSED(from)
        Q_UNUSED(to)
        return {};
    }
    // Marked passages drawn on the pages.
    virtual void setHighlights(const QList<Highlight> &highlights) { Q_UNUSED(highlights) }
    static QColor highlightColor(const QString &name);

    // The book's own cover is the hard cover of the book: its cover page
    // (first PDF/comic page, EPUB cover chapter) is not shown as a page.
    virtual void setCoverIsBoard(bool board) = 0;

    // Sizes of all pages of a fixed-layout book (empty for reflowable ones).
    virtual QList<QSizeF> pageSizes() { return {}; }

    // Pauses background work (during animations).
    virtual void setBusy(bool busy) { Q_UNUSED(busy) }

Q_SIGNALS:
    void pageReady();
    // Pages were laid out again (size or settings changed) or counted.
    void layoutChanged();
    void countChanged();

protected:
    explicit PageProvider(std::shared_ptr<BookDocument> doc, QObject *parent)
        : QObject(parent)
        , m_doc(std::move(doc))
    {
    }
    std::shared_ptr<BookDocument> m_doc;
};

} // namespace DBooks
