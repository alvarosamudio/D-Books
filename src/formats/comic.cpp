// SPDX-License-Identifier: GPL-3.0-or-later
// Comic book archives: CBZ (ZIP), CBR (RAR), CB7 (7z) and CBT (TAR). Pages
// are the pictures in natural order; ComicInfo.xml gives the metadata.
#include "archive.h"
#include "formats_p.h"

#include <QBuffer>
#include <QImageReader>
#include <QXmlStreamReader>

namespace DBooks::Formats {

namespace {

class ComicBook : public BookDocument
{
public:
    explicit ComicBook(const QString &path) { m_path = path; }

    bool load(QString *error)
    {
        m_archive = Archive::open(m_path, error);
        if (!m_archive)
            return false;
        QString info;
        for (const QString &n : m_archive->fileNames()) {
            const QString lower = n.toLower();
            if (lower.contains(QLatin1String("__macosx/")))
                continue;
            if (lower.endsWith(QLatin1String(".jpg")) || lower.endsWith(QLatin1String(".jpeg"))
                || lower.endsWith(QLatin1String(".png")) || lower.endsWith(QLatin1String(".gif"))
                || lower.endsWith(QLatin1String(".webp")) || lower.endsWith(QLatin1String(".bmp")))
                m_pages << n;
            else if (lower.section(QLatin1Char('/'), -1) == QLatin1String("comicinfo.xml"))
                info = n;
        }
        if (m_pages.isEmpty()) {
            *error = tr("The comic archive has no pictures.");
            return false;
        }
        naturalSort(m_pages);
        if (!info.isEmpty())
            readComicInfo(m_archive->read(info));
        // The first page (cover) gives the default size of every page.
        m_sizes.resize(m_pages.size());
        return true;
    }

    Layout layout() const override { return Layout::Fixed; }
    QString chapterHtml(int) const override { return {}; }
    int pageCount() const override { return m_pages.size(); }

    QSizeF pageSize(int page) const override
    {
        if (page >= 0 && page < m_sizes.size() && m_sizes.at(page).isValid())
            return m_sizes.at(page);
        for (const QSizeF &s : m_sizes)
            if (s.isValid())
                return s;
        return QSizeF(1000, 1500);
    }

    QImage renderPage(int page, const QSize &size) override
    {
        const QByteArray bytes = m_archive->read(m_pages.value(page));
        QBuffer buf;
        buf.setData(bytes);
        buf.open(QIODevice::ReadOnly);
        QImageReader reader(&buf);
        reader.setAutoTransform(true);
        const QSize natural = reader.size();
        if (natural.isValid()) {
            if (page < m_sizes.size())
                m_sizes[page] = natural;
            // Decoding straight to the wanted size is much faster for big scans.
            const QSize target = natural.scaled(size, Qt::KeepAspectRatio);
            if (target.width() < natural.width())
                reader.setScaledSize(target);
        }
        QImage img = reader.read();
        if (img.isNull())
            return {};
        if (img.width() > size.width() * 1.05 || img.height() > size.height() * 1.05)
            img = img.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }

    QImage cover() override { return renderPage(0, QSize(600, 900)); }

    QList<QSizeF> pageSizes() override
    {
        if (!m_allSizes) {
            m_allSizes = true;
            for (int i = 0; i < m_pages.size(); ++i) {
                if (m_sizes.at(i).isValid())
                    continue;
                // The picture header is enough for the size.
                QByteArray head = m_archive->readHead(m_pages.at(i), 256 * 1024);
                QBuffer buf(&head);
                buf.open(QIODevice::ReadOnly);
                QImageReader reader(&buf);
                reader.setAutoTransform(true);
                const QSize s = reader.size();
                if (s.isValid())
                    m_sizes[i] = s;
            }
        }
        return BookDocument::pageSizes();
    }

private:
    void readComicInfo(const QByteArray &xmlBytes)
    {
        QXmlStreamReader xml(xmlBytes);
        QString series, number;
        while (!xml.atEnd()) {
            if (!xml.readNextStartElement())
                continue;
            const auto n = xml.name();
            if (n == QLatin1String("ComicInfo"))
                continue;
            const QString text = xml.readElementText().trimmed();
            if (n == QLatin1String("Title"))
                m_meta.title = text;
            else if (n == QLatin1String("Series"))
                series = text;
            else if (n == QLatin1String("Number"))
                number = text;
            else if (n == QLatin1String("Writer") && !text.isEmpty())
                m_meta.authors << text.split(QLatin1Char(','), Qt::SkipEmptyParts);
            else if (n == QLatin1String("Publisher"))
                m_meta.publisher = text;
            else if (n == QLatin1String("Summary"))
                m_meta.description = text;
            else if (n == QLatin1String("LanguageISO"))
                m_meta.language = text;
            else if (n == QLatin1String("Genre"))
                m_meta.subjects = text.split(QLatin1Char(','), Qt::SkipEmptyParts);
            else if (n == QLatin1String("Year"))
                m_meta.date = text;
            else if (n == QLatin1String("Manga"))
                m_rtl = text == QLatin1String("YesAndRightToLeft");
        }
        for (QString &a : m_meta.authors)
            a = a.trimmed();
        if (!series.isEmpty()) {
            m_meta.series = series;
            m_meta.seriesIndex = number.toDouble();
            if (m_meta.title.isEmpty())
                m_meta.title = number.isEmpty() ? series : QStringLiteral("%1 #%2").arg(series, number);
        }
    }

    std::unique_ptr<Archive> m_archive;
    QStringList m_pages;
    QList<QSizeF> m_sizes;
    bool m_allSizes = false;
};

} // namespace

std::unique_ptr<BookDocument> openComic(const QString &path, QString *error)
{
    auto doc = std::make_unique<ComicBook>(path);
    if (!doc->load(error))
        return nullptr;
    return doc;
}

} // namespace DBooks::Formats
