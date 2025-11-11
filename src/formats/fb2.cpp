// SPDX-License-Identifier: GPL-3.0-or-later
// FictionBook 2 (.fb2 and zipped .fb2.zip / .fbz): the XML is converted to
// HTML, one chapter per top-level section; pictures come from <binary>.
#include "formats_p.h"
#include "zipreader.h"

#include <QFile>
#include <QHash>
#include <QXmlStreamReader>

namespace DBooks::Formats {

namespace {

class Fb2Document : public BookDocument
{
public:
    explicit Fb2Document(const QString &path) { m_path = path; }

    bool load(QString *error)
    {
        QByteArray bytes;
        QFile f(m_path);
        if (!f.open(QIODevice::ReadOnly)) {
            *error = f.errorString();
            return false;
        }
        bytes = f.readAll();
        if (bytes.startsWith("PK")) {
            ZipReader zip(bytes);
            for (const QString &n : zip.fileNames())
                if (n.endsWith(QLatin1String(".fb2"), Qt::CaseInsensitive)) {
                    bytes = zip.read(n);
                    break;
                }
        }
        QXmlStreamReader xml(bytes);
        parse(xml);
        if (xml.hasError() && m_chapters.isEmpty()) {
            *error = tr("The FB2 file is damaged: %1").arg(xml.errorString());
            return false;
        }
        if (m_chapters.isEmpty())
            m_chapters << QString();
        for (int i = 0; i < m_chapters.size(); ++i)
            m_chapterNames << QStringLiteral("section%1").arg(i);
        return true;
    }

    Layout layout() const override { return Layout::Reflowable; }
    QString chapterHtml(int chapter) const override { return wrapHtml(m_chapters.value(chapter)); }
    QImage cover() override { return m_coverId.isEmpty() ? QImage() : QImage::fromData(m_binaries.value(m_coverId)); }

protected:
    QByteArray readResource(const QString &name) const override
    {
        return m_binaries.value(name.section(QLatin1Char('/'), -1));
    }

private:
    static QString href(const QXmlStreamAttributes &a)
    {
        for (const QXmlStreamAttribute &at : a)
            if (at.name() == QLatin1String("href"))
                return at.value().toString();
        return {};
    }

    QString readText(QXmlStreamReader &xml)
    {
        return xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified();
    }

    void parseAuthor(QXmlStreamReader &xml)
    {
        QStringList parts;
        QString nick;
        while (xml.readNextStartElement()) {
            const QString part = xml.name().toString();
            const QString text = readText(xml);
            if (part == QLatin1String("nickname"))
                nick = text;
            else if (part.endsWith(QLatin1String("-name")) && !text.isEmpty())
                parts << text;
        }
        const QString full = parts.isEmpty() ? nick : parts.join(QLatin1Char(' '));
        if (!full.isEmpty())
            m_meta.authors << full;
    }

    void parseTitleInfo(QXmlStreamReader &xml)
    {
        while (xml.readNextStartElement()) {
            const auto name = xml.name();
            if (name == QLatin1String("author")) {
                parseAuthor(xml);
            } else if (name == QLatin1String("book-title")) {
                m_meta.title = readText(xml);
            } else if (name == QLatin1String("annotation")) {
                m_meta.description = readText(xml);
            } else if (name == QLatin1String("lang")) {
                m_meta.language = readText(xml);
            } else if (name == QLatin1String("genre")) {
                m_meta.subjects << readText(xml);
            } else if (name == QLatin1String("date")) {
                m_meta.date = readText(xml);
            } else if (name == QLatin1String("sequence")) {
                m_meta.series = xml.attributes().value(QStringLiteral("name")).toString();
                m_meta.seriesIndex = xml.attributes().value(QStringLiteral("number")).toDouble();
                xml.skipCurrentElement();
            } else if (name == QLatin1String("coverpage")) {
                while (xml.readNextStartElement()) {
                    if (xml.name() == QLatin1String("image") && m_coverId.isEmpty())
                        m_coverId = href(xml.attributes()).remove(QLatin1Char('#'));
                    xml.skipCurrentElement();
                }
            } else {
                xml.skipCurrentElement();
            }
        }
    }

    void parseDescription(QXmlStreamReader &xml)
    {
        while (xml.readNextStartElement()) {
            const auto name = xml.name();
            if (name == QLatin1String("title-info")) {
                parseTitleInfo(xml);
            } else if (name == QLatin1String("publish-info")) {
                while (xml.readNextStartElement()) {
                    if (xml.name() == QLatin1String("publisher"))
                        m_meta.publisher = readText(xml);
                    else if (xml.name() == QLatin1String("isbn"))
                        m_meta.identifier = readText(xml);
                    else
                        xml.skipCurrentElement();
                }
            } else {
                xml.skipCurrentElement();
            }
        }
    }

    // Children of the current element, converted to HTML.
    QString convert(QXmlStreamReader &xml, int depth, bool notes)
    {
        QString out;
        const QString parent = xml.name().toString();
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isCharacters()) {
                out += escape(xml.text().toString());
                continue;
            }
            if (xml.isEndElement())
                break;
            if (xml.isStartElement())
                out += convertElement(xml, depth, notes, parent);
        }
        return out;
    }

    // The current start element (and its contents), converted to HTML.
    QString convertElement(QXmlStreamReader &xml, int depth, bool notes, const QString &parent)
    {
        QString out;
        const QString n = xml.name().toString();
        const QString id = xml.attributes().value(QStringLiteral("id")).toString();
        const QString anchor = id.isEmpty() ? QString() : QStringLiteral("<a name=\"%1\"></a>").arg(id.toHtmlEscaped());
        if (n == QLatin1String("p")) {
            out += QStringLiteral("<p>") + anchor + convert(xml, depth, notes) + QStringLiteral("</p>");
        } else if (n == QLatin1String("title")) {
            const int level = qMin(depth + 1, 4);
            const QString inner = convert(xml, depth, notes);
            out += QStringLiteral("<h%1 align=\"center\">%2%3</h%1>").arg(level).arg(anchor, inner);
            if (depth >= 1 && !notes && m_sectionTitlePending) {
                TocEntry e;
                e.title = plainText(inner);
                e.level = depth - 1;
                e.chapter = m_chapters.size();
                e.anchor = m_currentSectionAnchor;
                if (!e.title.isEmpty())
                    m_toc << e;
                m_sectionTitlePending = false;
            }
        } else if (n == QLatin1String("section")) {
            m_currentSectionAnchor = id.isEmpty() ? QStringLiteral("dbooks-s%1").arg(++m_sectionCounter) : id;
            m_sectionTitlePending = true;
            out += QStringLiteral("<a name=\"%1\"></a>").arg(m_currentSectionAnchor.toHtmlEscaped())
                   + convert(xml, depth + 1, notes);
        } else if (n == QLatin1String("subtitle")) {
            out += QStringLiteral("<h5 align=\"center\">") + anchor + convert(xml, depth, notes) + QStringLiteral("</h5>");
        } else if (n == QLatin1String("empty-line")) {
            out += QStringLiteral("<p>&nbsp;</p>");
            xml.skipCurrentElement();
        } else if (n == QLatin1String("emphasis")) {
            out += QStringLiteral("<i>") + convert(xml, depth, notes) + QStringLiteral("</i>");
        } else if (n == QLatin1String("strong")) {
            out += QStringLiteral("<b>") + convert(xml, depth, notes) + QStringLiteral("</b>");
        } else if (n == QLatin1String("strikethrough")) {
            out += QStringLiteral("<s>") + convert(xml, depth, notes) + QStringLiteral("</s>");
        } else if (n == QLatin1String("sub") || n == QLatin1String("sup") || n == QLatin1String("code")) {
            out += QStringLiteral("<%1>").arg(n) + convert(xml, depth, notes) + QStringLiteral("</%1>").arg(n);
        } else if (n == QLatin1String("a")) {
            const QString target = href(xml.attributes());
            const bool note = xml.attributes().value(QStringLiteral("type")) == QLatin1String("note");
            const QString inner = convert(xml, depth, notes);
            out += QStringLiteral("<a href=\"%1\">%2</a>").arg(target.toHtmlEscaped(), note ? QStringLiteral("<sup>%1</sup>").arg(inner) : inner);
        } else if (n == QLatin1String("image")) {
            const QString target = href(xml.attributes()).remove(QLatin1Char('#'));
            xml.skipCurrentElement();
            const bool inlineImage = parent == QLatin1String("p");
            const QString img = QStringLiteral("<img src=\"dbooks:bin/%1\"/>").arg(target.toHtmlEscaped());
            out += inlineImage ? img : QStringLiteral("<p align=\"center\">%1</p>").arg(img);
        } else if (n == QLatin1String("epigraph")) {
            out += QStringLiteral("<blockquote><i>") + convert(xml, depth, notes) + QStringLiteral("</i></blockquote>");
        } else if (n == QLatin1String("cite")) {
            out += QStringLiteral("<blockquote>") + convert(xml, depth, notes) + QStringLiteral("</blockquote>");
        } else if (n == QLatin1String("text-author")) {
            out += QStringLiteral("<p align=\"right\"><i>") + convert(xml, depth, notes) + QStringLiteral("</i></p>");
        } else if (n == QLatin1String("poem")) {
            out += QStringLiteral("<blockquote>") + convert(xml, depth, notes) + QStringLiteral("</blockquote>");
        } else if (n == QLatin1String("stanza")) {
            out += QStringLiteral("<p>") + convert(xml, depth, notes) + QStringLiteral("</p>");
        } else if (n == QLatin1String("v")) {
            out += convert(xml, depth, notes) + QStringLiteral("<br/>");
        } else if (n == QLatin1String("table")) {
            out += QStringLiteral("<table border=\"1\" cellpadding=\"3\" cellspacing=\"0\">") + convert(xml, depth, notes) + QStringLiteral("</table>");
        } else if (n == QLatin1String("tr") || n == QLatin1String("td") || n == QLatin1String("th")) {
            out += QStringLiteral("<%1>").arg(n) + convert(xml, depth, notes) + QStringLiteral("</%1>").arg(n);
        } else {
            out += convert(xml, depth, notes);
        }
        return out;
    }

    void parseBody(QXmlStreamReader &xml)
    {
        const bool notes = !xml.attributes().value(QStringLiteral("name")).isEmpty();
        QString intro;
        while (xml.readNextStartElement()) {
            if (xml.name() == QLatin1String("section") && !notes) {
                const QString id = xml.attributes().value(QStringLiteral("id")).toString();
                m_currentSectionAnchor = id.isEmpty() ? QStringLiteral("dbooks-s%1").arg(++m_sectionCounter) : id;
                m_sectionTitlePending = true;
                if (!intro.isEmpty()) {
                    m_chapters << intro;
                    intro.clear();
                }
                const QString html = QStringLiteral("<a name=\"%1\"></a>").arg(m_currentSectionAnchor.toHtmlEscaped())
                                     + convert(xml, 1, false);
                m_chapters << html;
            } else {
                intro += convertElement(xml, notes ? 1 : 0, notes, QStringLiteral("body"));
            }
        }
        if (!intro.isEmpty()) {
            if (notes)
                intro.prepend(QStringLiteral("<hr/>"));
            m_chapters << intro;
        }
    }

    void parse(QXmlStreamReader &xml)
    {
        while (!xml.atEnd()) {
            if (!xml.readNextStartElement())
                continue;
            const auto name = xml.name();
            if (name == QLatin1String("FictionBook"))
                continue;
            if (name == QLatin1String("description"))
                parseDescription(xml);
            else if (name == QLatin1String("body"))
                parseBody(xml);
            else if (name == QLatin1String("binary")) {
                const QString id = xml.attributes().value(QStringLiteral("id")).toString();
                m_binaries.insert(id, QByteArray::fromBase64(xml.readElementText().toLatin1(), QByteArray::Base64Encoding));
            } else {
                xml.skipCurrentElement();
            }
        }
    }

    QStringList m_chapters;
    QHash<QString, QByteArray> m_binaries;
    QString m_coverId;
    QString m_currentSectionAnchor;
    bool m_sectionTitlePending = false;
    int m_sectionCounter = 0;
};

} // namespace

std::unique_ptr<BookDocument> openFb2(const QString &path, QString *error)
{
    auto doc = std::make_unique<Fb2Document>(path);
    if (!doc->load(error))
        return nullptr;
    return doc;
}

} // namespace DBooks::Formats
