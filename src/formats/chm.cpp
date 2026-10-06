// SPDX-License-Identifier: GPL-3.0-or-later
// Compiled HTML help books (.chm): unpacked once into the cache with the
// system tools, then read as HTML chapters in the order of their contents
// file (.hhc).
#include "archive.h"
#include "formats_p.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>

namespace DBooks::Formats {

namespace {

class ChmBook : public BookDocument
{
public:
    explicit ChmBook(const QString &path) { m_path = path; }

    bool load(QString *error)
    {
        m_dir = archiveCacheFolder(m_path);
        if (!QFile::exists(m_dir + QStringLiteral("/.complete"))) {
            if (!unpackArchive(m_path, m_dir, error)) {
                *error = tr("CHM books need the 7z tool (package 7zip) to be opened.");
                return false;
            }
            QFile(m_dir + QStringLiteral("/.complete")).open(QIODevice::WriteOnly);
        }
        QString hhc;
        QStringList pages;
        QDirIterator it(m_dir, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString rel = QDir(m_dir).relativeFilePath(it.next());
            if (rel.endsWith(QLatin1String(".hhc"), Qt::CaseInsensitive))
                hhc = rel;
            else if (rel.endsWith(QLatin1String(".htm"), Qt::CaseInsensitive) || rel.endsWith(QLatin1String(".html"), Qt::CaseInsensitive))
                pages << rel;
        }
        if (!hhc.isEmpty())
            readContents(hhc);
        if (m_chapterNames.isEmpty()) {
            naturalSort(pages);
            m_chapterNames = pages;
        }
        if (m_chapterNames.isEmpty()) {
            *error = tr("The CHM book has no pages.");
            return false;
        }
        // The title of the first page names the book.
        static const QRegularExpression title(QStringLiteral("<title[^>]*>(.*?)</title>"),
                                              QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
        const auto m = title.match(chapterHtml(0));
        if (m.hasMatch())
            m_meta.title = plainText(m.captured(1));
        return true;
    }

    Layout layout() const override { return Layout::Reflowable; }

    QString chapterHtml(int chapter) const override
    {
        const QByteArray bytes = readResource(chapterName(chapter));
        static const QRegularExpression charset(QStringLiteral("charset=[\"']?([\\w-]+)"), QRegularExpression::CaseInsensitiveOption);
        const auto m = charset.match(QString::fromLatin1(bytes.left(1024)));
        return decodeText(bytes, m.hasMatch() ? m.captured(1).toLatin1() : QByteArray());
    }

protected:
    QByteArray readResource(const QString &name) const override
    {
        QFile f(m_dir + QLatin1Char('/') + name);
        if (f.open(QIODevice::ReadOnly))
            return f.readAll();
        // Names inside CHM files are case-insensitive.
        QDirIterator it(m_dir, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString p = it.next();
            if (QDir(m_dir).relativeFilePath(p).compare(name, Qt::CaseInsensitive) == 0) {
                QFile g(p);
                return g.open(QIODevice::ReadOnly) ? g.readAll() : QByteArray();
            }
        }
        return {};
    }

private:
    // <LI><OBJECT type="text/sitemap"><param name="Name" value="..."><param name="Local" value="..."></OBJECT>
    void readContents(const QString &hhc)
    {
        const QString text = decodeText(readResource(hhc));
        static const QRegularExpression token(QStringLiteral("<(/?)(ul|object)\\b[^>]*>|<param\\s+name=\"(\\w+)\"\\s+value=\"([^\"]*)\""),
                                              QRegularExpression::CaseInsensitiveOption);
        int level = -1;
        QString name, local;
        auto it = token.globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString tag = m.captured(2).toLower();
            if (tag == QLatin1String("ul")) {
                level += m.captured(1).isEmpty() ? 1 : -1;
            } else if (tag == QLatin1String("object")) {
                if (m.captured(1).isEmpty()) {
                    name.clear();
                    local.clear();
                } else if (!local.isEmpty()) {
                    const QString file = resolvePath(hhc, local.section(QLatin1Char('#'), 0, 0));
                    int index = m_chapterNames.indexOf(file);
                    if (index < 0) {
                        m_chapterNames << file;
                        index = m_chapterNames.size() - 1;
                    }
                    TocEntry e;
                    e.title = plainText(name);
                    e.level = qMax(0, level);
                    e.chapter = index;
                    e.anchor = local.section(QLatin1Char('#'), 1);
                    if (!e.title.isEmpty())
                        m_toc << e;
                }
            } else if (m.captured(3).compare(QLatin1String("Name"), Qt::CaseInsensitive) == 0) {
                name = m.captured(4);
            } else if (m.captured(3).compare(QLatin1String("Local"), Qt::CaseInsensitive) == 0) {
                local = m.captured(4);
            }
        }
    }

    QString m_dir;
};

} // namespace

std::unique_ptr<BookDocument> openChm(const QString &path, QString *error)
{
    auto doc = std::make_unique<ChmBook>(path);
    if (!doc->load(error))
        return nullptr;
    return doc;
}

} // namespace DBooks::Formats
