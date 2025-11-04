// SPDX-License-Identifier: GPL-3.0-or-later
// EPUB 2 and 3: container.xml -> OPF package (metadata, manifest, spine),
// table of contents from the EPUB 3 navigation document or the NCX.
#include "formats_p.h"
#include "zipreader.h"

#include <QDomDocument>
#include <QHash>
#include <QRegularExpression>

namespace DBooks::Formats {

namespace {

QDomElement firstChild(const QDomNode &parent, const QString &localName)
{
    for (QDomNode n = parent.firstChild(); !n.isNull(); n = n.nextSibling())
        if (n.isElement() && (n.localName() == localName || n.nodeName() == localName
                              || n.nodeName().endsWith(QLatin1Char(':') + localName)))
            return n.toElement();
    return {};
}

QList<QDomElement> children(const QDomNode &parent, const QString &localName)
{
    QList<QDomElement> out;
    for (QDomNode n = parent.firstChild(); !n.isNull(); n = n.nextSibling())
        if (n.isElement() && (n.localName() == localName || n.nodeName() == localName
                              || n.nodeName().endsWith(QLatin1Char(':') + localName)))
            out << n.toElement();
    return out;
}

// All descendants with this local name, in document order.
void descendants(const QDomNode &node, const QString &localName, QList<QDomElement> &out)
{
    for (QDomNode n = node.firstChild(); !n.isNull(); n = n.nextSibling()) {
        if (!n.isElement())
            continue;
        if (n.localName() == localName || n.nodeName() == localName)
            out << n.toElement();
        descendants(n, localName, out);
    }
}

bool parseXml(QDomDocument &doc, const QByteArray &bytes)
{
    return bool(doc.setContent(bytes, QDomDocument::ParseOption::UseNamespaceProcessing));
}

class EpubDocument : public BookDocument
{
public:
    explicit EpubDocument(const QString &path)
        : m_zip(path)
    {
        m_path = path;
    }

    bool load(QString *error)
    {
        if (!m_zip.isValid()) {
            *error = tr("The EPUB file is damaged (it is not a valid ZIP container).");
            return false;
        }
        QDomDocument container;
        QString opfPath;
        if (parseXml(container, m_zip.read(QStringLiteral("META-INF/container.xml")))) {
            QList<QDomElement> roots;
            descendants(container, QStringLiteral("rootfile"), roots);
            for (const QDomElement &r : roots) {
                const QString media = r.attribute(QStringLiteral("media-type"));
                if (media.isEmpty() || media == QLatin1String("application/oebps-package+xml")) {
                    opfPath = r.attribute(QStringLiteral("full-path"));
                    break;
                }
            }
        }
        if (opfPath.isEmpty()) {
            for (const QString &n : m_zip.fileNames())
                if (n.endsWith(QLatin1String(".opf"), Qt::CaseInsensitive)) {
                    opfPath = n;
                    break;
                }
        }
        QDomDocument opf;
        if (opfPath.isEmpty() || !parseXml(opf, m_zip.read(opfPath))) {
            *error = tr("The EPUB file has no readable package document.");
            return false;
        }
        const QDomElement package = opf.documentElement();
        readMetadata(firstChild(package, QStringLiteral("metadata")));

        struct Item {
            QString href;
            QString media;
            QString properties;
        };
        QHash<QString, Item> manifest;
        for (const QDomElement &it : children(firstChild(package, QStringLiteral("manifest")), QStringLiteral("item"))) {
            Item item{resolvePath(opfPath, it.attribute(QStringLiteral("href"))), it.attribute(QStringLiteral("media-type")),
                      it.attribute(QStringLiteral("properties"))};
            manifest.insert(it.attribute(QStringLiteral("id")), item);
            if (item.properties.split(QLatin1Char(' ')).contains(QLatin1String("cover-image")))
                m_coverPath = item.href;
            if (item.properties.split(QLatin1Char(' ')).contains(QLatin1String("nav")))
                m_navPath = item.href;
        }
        if (m_coverPath.isEmpty() && !m_coverId.isEmpty() && manifest.contains(m_coverId))
            m_coverPath = manifest.value(m_coverId).href;

        const QDomElement spine = firstChild(package, QStringLiteral("spine"));
        m_rtl = spine.attribute(QStringLiteral("page-progression-direction")) == QLatin1String("rtl");
        const QString ncxId = spine.attribute(QStringLiteral("toc"));
        if (manifest.contains(ncxId))
            m_ncxPath = manifest.value(ncxId).href;
        for (const QDomElement &ref : children(spine, QStringLiteral("itemref"))) {
            const Item item = manifest.value(ref.attribute(QStringLiteral("idref")));
            if (item.href.isEmpty())
                continue;
            const bool html = item.media.contains(QLatin1String("html")) || item.href.endsWith(QLatin1String("html"))
                              || item.href.endsWith(QLatin1String(".htm"));
            if (html)
                m_chapterNames << item.href;
        }
        if (m_chapterNames.isEmpty()) {
            *error = tr("The EPUB file has no chapters.");
            return false;
        }
        // EPUB 2 guide: the cover page often holds the only cover picture.
        if (m_coverPath.isEmpty()) {
            for (const QDomElement &ref : children(firstChild(package, QStringLiteral("guide")), QStringLiteral("reference"))) {
                if (ref.attribute(QStringLiteral("type")).compare(QLatin1String("cover"), Qt::CaseInsensitive) != 0)
                    continue;
                const QString page = resolvePath(opfPath, ref.attribute(QStringLiteral("href")).section(QLatin1Char('#'), 0, 0));
                static const QRegularExpression img(QStringLiteral("(?:src|xlink:href|href)\\s*=\\s*[\"']([^\"']+\\.(?:jpe?g|png|gif|webp))[\"']"),
                                                    QRegularExpression::CaseInsensitiveOption);
                const auto m = img.match(decodeText(m_zip.read(page)));
                if (m.hasMatch())
                    m_coverPath = resolvePath(page, m.captured(1));
            }
        }
        if (m_coverPath.isEmpty()) {
            for (auto it = manifest.cbegin(); it != manifest.cend(); ++it)
                if (it->media.startsWith(QLatin1String("image/")) && it->href.contains(QLatin1String("cover"), Qt::CaseInsensitive)) {
                    m_coverPath = it->href;
                    break;
                }
        }
        if (!m_navPath.isEmpty())
            readNav();
        if (m_toc.isEmpty() && !m_ncxPath.isEmpty())
            readNcx();
        if (m_toc.isEmpty())
            buildHeadingToc();
        return true;
    }

    Layout layout() const override { return Layout::Reflowable; }

    QString chapterHtml(int chapter) const override
    {
        const QByteArray bytes = m_zip.read(chapterName(chapter));
        static const QRegularExpression charset(QStringLiteral("encoding=[\"']([\\w-]+)[\"']"));
        const auto m = charset.match(QString::fromLatin1(bytes.left(200)));
        return decodeText(bytes, m.hasMatch() ? m.captured(1).toLatin1() : QByteArray());
    }

    QImage cover() override
    {
        if (m_coverPath.isEmpty())
            return {};
        return QImage::fromData(m_zip.read(m_coverPath));
    }

protected:
    QByteArray readResource(const QString &name) const override { return m_zip.read(name); }

private:
    void readMetadata(const QDomElement &meta)
    {
        for (QDomNode n = meta.firstChild(); !n.isNull(); n = n.nextSibling()) {
            if (!n.isElement())
                continue;
            const QDomElement e = n.toElement();
            const QString name = e.localName().isEmpty() ? e.tagName().section(QLatin1Char(':'), -1) : e.localName();
            const QString text = e.text().simplified();
            if (name == QLatin1String("title") && m_meta.title.isEmpty())
                m_meta.title = text;
            else if (name == QLatin1String("creator") && !text.isEmpty()) {
                const QString role = e.attribute(QStringLiteral("role"), e.attributeNS(QStringLiteral("http://www.idpf.org/2007/opf"), QStringLiteral("role")));
                if (role.isEmpty() || role == QLatin1String("aut"))
                    m_meta.authors << text;
            } else if (name == QLatin1String("publisher"))
                m_meta.publisher = text;
            else if (name == QLatin1String("language") && m_meta.language.isEmpty())
                m_meta.language = text;
            else if (name == QLatin1String("description"))
                m_meta.description = plainText(e.text());
            else if (name == QLatin1String("date") && m_meta.date.isEmpty())
                m_meta.date = text.left(10);
            else if (name == QLatin1String("identifier") && m_meta.identifier.isEmpty())
                m_meta.identifier = text;
            else if (name == QLatin1String("subject") && !text.isEmpty())
                m_meta.subjects << text;
            else if (name == QLatin1String("meta")) {
                const QString metaName = e.attribute(QStringLiteral("name"));
                const QString property = e.attribute(QStringLiteral("property"));
                if (metaName == QLatin1String("cover"))
                    m_coverId = e.attribute(QStringLiteral("content"));
                else if (metaName == QLatin1String("calibre:series") || property == QLatin1String("belongs-to-collection"))
                    m_meta.series = metaName.isEmpty() ? text : e.attribute(QStringLiteral("content"));
                else if (metaName == QLatin1String("calibre:series_index") || property == QLatin1String("group-position"))
                    m_meta.seriesIndex = (metaName.isEmpty() ? text : e.attribute(QStringLiteral("content"))).toDouble();
            }
        }
    }

    // Maps "chapter.xhtml#anchor" (relative to base) to a TOC target.
    bool target(const QString &base, const QString &href, TocEntry *e) const
    {
        const QString file = resolvePath(base, href.section(QLatin1Char('#'), 0, 0));
        for (int i = 0; i < m_chapterNames.size(); ++i) {
            if (m_chapterNames.at(i).compare(file, Qt::CaseInsensitive) == 0) {
                e->chapter = i;
                e->anchor = href.contains(QLatin1Char('#')) ? href.section(QLatin1Char('#'), 1) : QString();
                return true;
            }
        }
        return false;
    }

    void readNavList(const QDomElement &ol, int level)
    {
        for (const QDomElement &li : children(ol, QStringLiteral("li"))) {
            QDomElement a = firstChild(li, QStringLiteral("a"));
            if (a.isNull())
                a = firstChild(li, QStringLiteral("span"));
            TocEntry e;
            e.title = a.text().simplified();
            e.level = level;
            if (!e.title.isEmpty() && target(m_navPath, a.attribute(QStringLiteral("href")), &e))
                m_toc << e;
            const QDomElement sub = firstChild(li, QStringLiteral("ol"));
            if (!sub.isNull())
                readNavList(sub, level + 1);
        }
    }

    void readNav()
    {
        QDomDocument nav;
        if (!parseXml(nav, m_zip.read(m_navPath)))
            return;
        QList<QDomElement> navs;
        descendants(nav, QStringLiteral("nav"), navs);
        for (const QDomElement &n : navs) {
            const QString type = n.attributeNS(QStringLiteral("http://www.idpf.org/2007/ops"), QStringLiteral("type"),
                                               n.attribute(QStringLiteral("epub:type")));
            if (type != QLatin1String("toc") && navs.size() > 1)
                continue;
            readNavList(firstChild(n, QStringLiteral("ol")), 0);
            break;
        }
    }

    void readNavPoints(const QDomElement &parent, int level)
    {
        for (const QDomElement &np : children(parent, QStringLiteral("navPoint"))) {
            TocEntry e;
            e.title = firstChild(firstChild(np, QStringLiteral("navLabel")), QStringLiteral("text")).text().simplified();
            e.level = level;
            if (!e.title.isEmpty() && target(m_ncxPath, firstChild(np, QStringLiteral("content")).attribute(QStringLiteral("src")), &e))
                m_toc << e;
            readNavPoints(np, level + 1);
        }
    }

    void readNcx()
    {
        QDomDocument ncx;
        if (parseXml(ncx, m_zip.read(m_ncxPath)))
            readNavPoints(firstChild(ncx.documentElement(), QStringLiteral("navMap")), 0);
    }

    ZipReader m_zip;
    QString m_coverPath;
    QString m_coverId;
    QString m_navPath;
    QString m_ncxPath;
};

} // namespace

std::unique_ptr<BookDocument> openEpub(const QString &path, QString *error)
{
    auto doc = std::make_unique<EpubDocument>(path);
    if (!doc->load(error))
        return nullptr;
    return doc;
}

} // namespace DBooks::Formats
