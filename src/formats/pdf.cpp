// SPDX-License-Identifier: GPL-3.0-or-later
// PDF books rendered with poppler: pages, outline and text search.
#include "formats_p.h"

#include <QDateTime>
#include <QRegularExpression>

#include <poppler-qt6.h>

namespace DBooks::Formats {

namespace {

class PdfBook : public BookDocument
{
public:
    explicit PdfBook(const QString &path) { m_path = path; }

    bool load(QString *error)
    {
        m_doc = Poppler::Document::load(m_path);
        if (!m_doc) {
            *error = tr("The PDF file could not be read.");
            return false;
        }
        if (m_doc->isLocked()) {
            *error = tr("This PDF is protected with a password.");
            return false;
        }
        m_doc->setRenderHint(Poppler::Document::Antialiasing);
        m_doc->setRenderHint(Poppler::Document::TextAntialiasing);
        m_doc->setRenderHint(Poppler::Document::TextHinting);
        m_meta.title = m_doc->info(QStringLiteral("Title")).trimmed();
        const QString author = m_doc->info(QStringLiteral("Author")).trimmed();
        if (!author.isEmpty())
            m_meta.authors << author;
        m_meta.description = m_doc->info(QStringLiteral("Subject")).trimmed();
        const QString keywords = m_doc->info(QStringLiteral("Keywords")).trimmed();
        if (!keywords.isEmpty())
            m_meta.subjects = keywords.split(QRegularExpression(QStringLiteral("[,;]\\s*")), Qt::SkipEmptyParts);
        const QDateTime created = m_doc->date(QStringLiteral("CreationDate"));
        if (created.isValid())
            m_meta.date = created.date().toString(Qt::ISODate);
        // Titles like "Microsoft Word - file.doc" or "untitled" are not real titles.
        if (m_meta.title.contains(QLatin1String(" - ")) && m_meta.title.contains(QLatin1Char('.')))
            m_meta.title.clear();
        if (m_meta.title.compare(QLatin1String("untitled"), Qt::CaseInsensitive) == 0)
            m_meta.title.clear();
        const int n = m_doc->numPages();
        for (int i = 0; i < n; ++i) {
            std::unique_ptr<Poppler::Page> p(m_doc->page(i));
            m_sizes << (p ? p->pageSizeF() : QSizeF(595, 842));
        }
        if (n == 0) {
            *error = tr("The PDF file has no pages.");
            return false;
        }
        readOutline(m_doc->outline(), 0);
        return true;
    }

    Layout layout() const override { return Layout::Fixed; }
    QString chapterHtml(int) const override { return {}; }
    int pageCount() const override { return m_sizes.size(); }
    QSizeF pageSize(int page) const override { return m_sizes.value(page, QSizeF(595, 842)); }

    QImage renderPage(int page, const QSize &size) override
    {
        std::unique_ptr<Poppler::Page> p(m_doc->page(page));
        if (!p)
            return {};
        const QSizeF pts = p->pageSizeF();
        const double scale = qMin(size.width() / pts.width(), size.height() / pts.height());
        const double dpi = 72.0 * scale;
        QImage img = p->renderToImage(dpi, dpi);
        return img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }

    QImage cover() override
    {
        return renderPage(0, QSize(600, 900));
    }

    QList<QRectF> search(int page, const QString &text) override
    {
        std::unique_ptr<Poppler::Page> p(m_doc->page(page));
        if (!p)
            return {};
        const QSizeF pts = p->pageSizeF();
        QList<QRectF> out;
        for (const QRectF &r : p->search(text, Poppler::Page::IgnoreCase | Poppler::Page::IgnoreDiacritics))
            out << QRectF(r.x() / pts.width(), r.y() / pts.height(), r.width() / pts.width(), r.height() / pts.height());
        return out;
    }

    QList<PageLink> links(int page) override
    {
        auto cached = m_links.constFind(page);
        if (cached != m_links.constEnd())
            return *cached;
        QList<PageLink> out;
        std::unique_ptr<Poppler::Page> p(m_doc->page(page));
        if (p) {
            for (const std::unique_ptr<Poppler::Link> &link : p->links()) {
                PageLink l;
                l.area = link->linkArea().normalized();
                if (link->linkType() == Poppler::Link::Goto) {
                    const auto *go = static_cast<const Poppler::LinkGoto *>(link.get());
                    if (go->isExternal())
                        continue;
                    l.page = go->destination().pageNumber() - 1;
                } else if (link->linkType() == Poppler::Link::Browse) {
                    l.url = static_cast<const Poppler::LinkBrowse *>(link.get())->url();
                } else {
                    continue;
                }
                if (!l.area.isEmpty() && (l.page >= 0 || !l.url.isEmpty()))
                    out << l;
            }
        }
        m_links.insert(page, out);
        return out;
    }

private:
    QHash<int, QList<PageLink>> m_links;

    void readOutline(const QList<Poppler::OutlineItem> &items, int level)
    {
        for (const Poppler::OutlineItem &item : items) {
            TocEntry e;
            e.title = item.name().simplified();
            e.level = level;
            const auto dest = item.destination();
            e.page = dest ? dest->pageNumber() - 1 : -1;
            if (!e.title.isEmpty() && e.page >= 0)
                m_toc << e;
            if (item.hasChildren())
                readOutline(item.children(), level + 1);
        }
    }

    std::unique_ptr<Poppler::Document> m_doc;
    QList<QSizeF> m_sizes;
};

} // namespace

std::unique_ptr<BookDocument> openPdf(const QString &path, QString *error)
{
    auto doc = std::make_unique<PdfBook>(path);
    if (!doc->load(error))
        return nullptr;
    return doc;
}

} // namespace DBooks::Formats
