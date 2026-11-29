// SPDX-License-Identifier: GPL-3.0-or-later
// A book opened for reading. Two kinds exist:
//  - reflowable books (EPUB, FB2, MOBI, text, office documents...) give their
//    content as HTML chapters that the reader paginates for the window;
//  - fixed-layout books (PDF, DjVu, comics) give ready-made pages as images.
#pragma once

#include <QCoreApplication>
#include <QHash>
#include <QImage>
#include <QList>
#include <QMutex>
#include <QRectF>
#include <QSizeF>
#include <QStringList>

#include <memory>

namespace DBooks {

struct BookMeta {
    QString title;
    QStringList authors;
    QString publisher;
    QString language;
    QString description;
    QString series;
    double seriesIndex = 0;
    QString identifier;
    QString date;
    QStringList subjects;
};

// A link on a fixed-layout page: area in fractions of the page; either a
// page of the book or an address outside it.
struct PageLink {
    QRectF area;
    int page = -1;
    QString url;
};

struct TocEntry {
    QString title;
    int level = 0;
    // Reflowable target: chapter and an anchor inside it (or a heading text).
    int chapter = 0;
    QString anchor;
    QString headingText;
    // Fixed-layout target.
    int page = -1;
};

class BookDocument
{
    Q_DECLARE_TR_FUNCTIONS(DBooks::BookDocument)
public:
    enum class Layout { Reflowable, Fixed };

    virtual ~BookDocument();

    // Opens any supported file; returns null with a message on failure.
    static std::unique_ptr<BookDocument> open(const QString &path, QString *error = nullptr);
    static QStringList supportedSuffixes();
    static bool isSupported(const QString &path);
    // Filter for file dialogs ("Books (*.epub *.pdf ...)").
    static QString fileFilter();
    // Short format label shown on the shelf ("EPUB", "PDF", "CBZ"...).
    static QString formatLabel(const QString &path);

    QString path() const { return m_path; }
    virtual Layout layout() const = 0;
    const BookMeta &metadata() const { return m_meta; }
    const QList<TocEntry> &toc() const { return m_toc; }
    // Cover picture from the book itself (null when it has none).
    virtual QImage cover() { return {}; }
    // The first chapter only shows the cover picture (EPUB/MOBI cover pages).
    bool firstChapterIsCover() const { return m_firstChapterIsCover; }
    // Right-to-left page order (manga).
    bool rightToLeft() const { return m_rtl; }

    // ---- reflowable ----------------------------------------------------------
    int chapterCount() const { return m_chapterNames.size(); }
    virtual QString chapterHtml(int chapter) const = 0;
    // Internal name of a chapter (path inside the container), for links.
    QString chapterName(int chapter) const { return m_chapterNames.value(chapter); }
    // Bytes of an image or style sheet referenced from a chapter.
    QByteArray resource(int chapter, const QString &url) const;
    // Resolves a link inside the book; false for external links.
    bool resolveLink(int chapter, const QString &href, int *targetChapter, QString *anchor) const;

    // ---- fixed layout --------------------------------------------------------
    virtual int pageCount() const { return 0; }
    // Page size in points (or pixels for pictures); used for the aspect ratio.
    virtual QSizeF pageSize(int page) const;
    // Sizes of every page, to lay out spreads (comics read their headers).
    virtual QList<QSizeF> pageSizes()
    {
        QList<QSizeF> out;
        for (int i = 0; i < pageCount(); ++i)
            out << pageSize(i);
        return out;
    }
    // Renders a page to fit size (keeping the aspect ratio). Callers lock mutex().
    virtual QImage renderPage(int page, const QSize &size)
    {
        Q_UNUSED(page)
        Q_UNUSED(size)
        return {};
    }
    // Areas matching text on a page, as fractions of the page (0..1).
    virtual QList<QRectF> search(int page, const QString &text)
    {
        Q_UNUSED(page)
        Q_UNUSED(text)
        return {};
    }
    // Links of a page (fixed layout). Callers lock mutex().
    virtual QList<PageLink> links(int page)
    {
        Q_UNUSED(page)
        return {};
    }
    QMutex *mutex() { return &m_mutex; }

    // Clean-up applied to every chapter before the text engine reads it.
    static QString sanitizeHtml(const QString &html);
    static QString escape(const QString &text) { return text.toHtmlEscaped(); }

protected:
    // Bytes stored under an absolute name inside the book.
    virtual QByteArray readResource(const QString &name) const
    {
        Q_UNUSED(name)
        return {};
    }
    // TOC from <h1>-<h3> headings, for books without one.
    void buildHeadingToc();
    static QString resolvePath(const QString &base, const QString &relative);

    QString m_path;
    BookMeta m_meta;
    QList<TocEntry> m_toc;
    QStringList m_chapterNames;
    bool m_rtl = false;
    bool m_firstChapterIsCover = false;
    QMutex m_mutex;

private:
    mutable QHash<QString, int> m_anchors;
    mutable bool m_anchorsIndexed = false;
};

} // namespace DBooks
