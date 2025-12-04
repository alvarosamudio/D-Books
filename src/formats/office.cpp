// SPDX-License-Identifier: GPL-3.0-or-later
// Word processing documents read as books: DOCX (WordprocessingML) and ODT
// (OpenDocument text). Headings, paragraphs, emphasis, lists, tables and
// pictures are kept; chapters start at the top-level headings.
#include "formats_p.h"
#include "zipreader.h"

#include <QDomDocument>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>

namespace DBooks::Formats {

namespace {

QString attr(const QDomElement &e, const QString &localName)
{
    const QDomNamedNodeMap attrs = e.attributes();
    for (int i = 0; i < attrs.count(); ++i) {
        const QDomAttr a = attrs.item(i).toAttr();
        if (a.localName() == localName || a.name() == localName || a.name().endsWith(QLatin1Char(':') + localName))
            return a.value();
    }
    return {};
}

QString local(const QDomNode &n)
{
    return n.localName().isEmpty() ? n.nodeName().section(QLatin1Char(':'), -1) : n.localName();
}

QDomElement child(const QDomNode &parent, const QString &name)
{
    for (QDomNode n = parent.firstChild(); !n.isNull(); n = n.nextSibling())
        if (n.isElement() && local(n) == name)
            return n.toElement();
    return {};
}

void readCoreProperties(const QByteArray &xml, BookMeta *meta)
{
    QDomDocument doc;
    if (!doc.setContent(xml, QDomDocument::ParseOption::UseNamespaceProcessing))
        return;
    for (QDomNode n = doc.documentElement().firstChild(); !n.isNull(); n = n.nextSibling()) {
        const QString name = local(n);
        const QString text = n.toElement().text().trimmed();
        if (text.isEmpty())
            continue;
        if (name == QLatin1String("title"))
            meta->title = text;
        else if ((name == QLatin1String("creator") || name == QLatin1String("initial-creator")) && meta->authors.isEmpty())
            meta->authors << text;
        else if (name == QLatin1String("description") || name == QLatin1String("subject"))
            meta->description = text;
        else if (name == QLatin1String("language"))
            meta->language = text;
        else if (name == QLatin1String("keywords") || name == QLatin1String("keyword"))
            meta->subjects << text;
    }
}

class OfficeBook : public BookDocument
{
public:
    explicit OfficeBook(const QString &path)
        : m_zip(path)
    {
        m_path = path;
    }

    bool load(QString *error)
    {
        if (!m_zip.isValid()) {
            *error = tr("The document is damaged (it is not a valid ZIP container).");
            return false;
        }
        QString body;
        if (QFileInfo(m_path).suffix().compare(QLatin1String("docx"), Qt::CaseInsensitive) == 0) {
            if (!readDocx(&body, error))
                return false;
            readCoreProperties(m_zip.read(QStringLiteral("docProps/core.xml")), &m_meta);
        } else {
            if (!readOdt(&body, error))
                return false;
            readCoreProperties(metaXml(), &m_meta);
        }
        m_chapters = splitAtHeadings(body);
        for (int i = 0; i < m_chapters.size(); ++i)
            m_chapterNames << QStringLiteral("part%1").arg(i);
        buildHeadingToc();
        return true;
    }

    Layout layout() const override { return Layout::Reflowable; }
    QString chapterHtml(int chapter) const override { return wrapHtml(m_chapters.value(chapter)); }

    QImage cover() override
    {
        // ODT documents carry a first-page thumbnail.
        const QImage thumb = QImage::fromData(m_zip.read(QStringLiteral("Thumbnails/thumbnail.png")));
        return thumb.width() > 120 ? thumb : QImage();
    }

protected:
    QByteArray readResource(const QString &name) const override
    {
        return m_zip.read(name.startsWith(QLatin1String("dbooks:")) ? name.mid(7) : name);
    }

private:
    QByteArray metaXml() const
    {
        // meta.xml: <office:document-meta><office:meta>...</office:meta>
        QDomDocument doc;
        if (!doc.setContent(m_zip.read(QStringLiteral("meta.xml")), QDomDocument::ParseOption::UseNamespaceProcessing))
            return {};
        const QDomElement meta = child(doc.documentElement(), QStringLiteral("meta"));
        QDomDocument out;
        out.appendChild(out.importNode(meta, true));
        return out.toByteArray();
    }

    // ---- DOCX ----------------------------------------------------------------

    bool readDocx(QString *body, QString *error)
    {
        QDomDocument doc;
        if (!doc.setContent(m_zip.read(QStringLiteral("word/document.xml")), QDomDocument::ParseOption::UseNamespaceProcessing)) {
            *error = tr("The document has no readable text.");
            return false;
        }
        // Relationship id -> media path (pictures).
        QDomDocument rels;
        if (rels.setContent(m_zip.read(QStringLiteral("word/_rels/document.xml.rels")), QDomDocument::ParseOption::UseNamespaceProcessing)) {
            for (QDomNode n = rels.documentElement().firstChild(); !n.isNull(); n = n.nextSibling()) {
                const QDomElement e = n.toElement();
                m_rels.insert(e.attribute(QStringLiteral("Id")), resolvePath(QStringLiteral("word/document.xml"), e.attribute(QStringLiteral("Target"))));
            }
        }
        // Style id -> heading level (from the style name: "heading 1", "Title").
        QDomDocument styles;
        if (styles.setContent(m_zip.read(QStringLiteral("word/styles.xml")), QDomDocument::ParseOption::UseNamespaceProcessing)) {
            for (QDomNode n = styles.documentElement().firstChild(); !n.isNull(); n = n.nextSibling()) {
                const QDomElement e = n.toElement();
                if (local(e) != QLatin1String("style"))
                    continue;
                const QString name = attr(child(e, QStringLiteral("name")), QStringLiteral("val")).toLower();
                int level = 0;
                if (name == QLatin1String("title"))
                    level = 1;
                else if (name.startsWith(QLatin1String("heading ")))
                    level = qBound(1, name.mid(8).toInt() + 1, 6);
                const QString outline = attr(child(child(e, QStringLiteral("pPr")), QStringLiteral("outlineLvl")), QStringLiteral("val"));
                if (!outline.isEmpty())
                    level = qBound(1, outline.toInt() + 1, 6);
                if (level)
                    m_headingStyles.insert(attr(e, QStringLiteral("styleId")), level);
            }
        }
        const QDomElement b = child(doc.documentElement(), QStringLiteral("body"));
        *body = docxBlocks(b);
        return true;
    }

    QString docxBlocks(const QDomElement &parent)
    {
        QString out;
        for (QDomNode n = parent.firstChild(); !n.isNull(); n = n.nextSibling()) {
            const QDomElement e = n.toElement();
            const QString name = local(e);
            if (name == QLatin1String("p"))
                out += docxParagraph(e);
            else if (name == QLatin1String("tbl")) {
                out += QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\">");
                for (QDomNode r = e.firstChild(); !r.isNull(); r = r.nextSibling()) {
                    if (local(r) != QLatin1String("tr"))
                        continue;
                    out += QStringLiteral("<tr>");
                    for (QDomNode c = r.firstChild(); !c.isNull(); c = c.nextSibling())
                        if (local(c) == QLatin1String("tc"))
                            out += QStringLiteral("<td>") + docxBlocks(c.toElement()) + QStringLiteral("</td>");
                    out += QStringLiteral("</tr>");
                }
                out += QStringLiteral("</table>");
            } else if (name == QLatin1String("sdt")) {
                out += docxBlocks(child(e, QStringLiteral("sdtContent")));
            }
        }
        return out;
    }

    QString docxRuns(const QDomElement &parent)
    {
        QString out;
        for (QDomNode n = parent.firstChild(); !n.isNull(); n = n.nextSibling()) {
            const QDomElement e = n.toElement();
            const QString name = local(e);
            if (name == QLatin1String("r")) {
                const QDomElement rPr = child(e, QStringLiteral("rPr"));
                auto on = [&rPr](const QString &tag) {
                    const QDomElement t = child(rPr, tag);
                    if (t.isNull())
                        return false;
                    const QString v = attr(t, QStringLiteral("val"));
                    return v.isEmpty() || (v != QLatin1String("0") && v != QLatin1String("false") && v != QLatin1String("none"));
                };
                QString text;
                for (QDomNode c = e.firstChild(); !c.isNull(); c = c.nextSibling()) {
                    const QString cn = local(c);
                    if (cn == QLatin1String("t"))
                        text += c.toElement().text().toHtmlEscaped();
                    else if (cn == QLatin1String("tab"))
                        text += QStringLiteral("&nbsp;&nbsp;&nbsp;&nbsp;");
                    else if (cn == QLatin1String("br"))
                        text += QStringLiteral("<br/>");
                    else if (cn == QLatin1String("drawing") || cn == QLatin1String("pict")) {
                        QDomNodeList blips = c.toElement().elementsByTagNameNS(QStringLiteral("http://schemas.openxmlformats.org/drawingml/2006/main"), QStringLiteral("blip"));
                        for (int i = 0; i < blips.count(); ++i) {
                            const QString id = attr(blips.at(i).toElement(), QStringLiteral("embed"));
                            if (m_rels.contains(id))
                                text += QStringLiteral("<img src=\"dbooks:%1\"/>").arg(m_rels.value(id).toHtmlEscaped());
                        }
                    }
                }
                if (text.isEmpty())
                    continue;
                if (on(QStringLiteral("b")))
                    text = QStringLiteral("<b>") + text + QStringLiteral("</b>");
                if (on(QStringLiteral("i")))
                    text = QStringLiteral("<i>") + text + QStringLiteral("</i>");
                if (on(QStringLiteral("u")))
                    text = QStringLiteral("<u>") + text + QStringLiteral("</u>");
                const QString va = attr(child(rPr, QStringLiteral("vertAlign")), QStringLiteral("val"));
                if (va == QLatin1String("superscript"))
                    text = QStringLiteral("<sup>") + text + QStringLiteral("</sup>");
                else if (va == QLatin1String("subscript"))
                    text = QStringLiteral("<sub>") + text + QStringLiteral("</sub>");
                out += text;
            } else if (name == QLatin1String("hyperlink") || name == QLatin1String("smartTag") || name == QLatin1String("ins")
                       || name == QLatin1String("sdt") || name == QLatin1String("sdtContent") || name == QLatin1String("fldSimple")) {
                out += docxRuns(name == QLatin1String("sdt") ? child(e, QStringLiteral("sdtContent")) : e);
            }
        }
        return out;
    }

    QString docxParagraph(const QDomElement &p)
    {
        const QDomElement pPr = child(p, QStringLiteral("pPr"));
        const QString style = attr(child(pPr, QStringLiteral("pStyle")), QStringLiteral("val"));
        int level = m_headingStyles.value(style);
        if (!level && style.startsWith(QLatin1String("Heading"), Qt::CaseInsensitive))
            level = qBound(1, style.mid(7).toInt() + 1, 6);
        const QString jc = attr(child(pPr, QStringLiteral("jc")), QStringLiteral("val"));
        const QString align = jc == QLatin1String("center") ? QStringLiteral(" align=\"center\"")
                              : (jc == QLatin1String("right") || jc == QLatin1String("end")) ? QStringLiteral(" align=\"right\"")
                              : jc == QLatin1String("both") ? QStringLiteral(" align=\"justify\"")
                                                             : QString();
        const QString text = docxRuns(p);
        const bool list = !child(pPr, QStringLiteral("numPr")).isNull();
        if (level)
            return QStringLiteral("<h%1%2>%3</h%1>\n").arg(qMin(level, 6)).arg(align, text);
        if (list)
            return QStringLiteral("<ul><li>%1</li></ul>\n").arg(text);
        return QStringLiteral("<p%1>%2</p>\n").arg(align, text.isEmpty() ? QStringLiteral("&nbsp;") : text);
    }

    // ---- ODT -----------------------------------------------------------------

    bool readOdt(QString *body, QString *error)
    {
        QDomDocument doc;
        if (!doc.setContent(m_zip.read(QStringLiteral("content.xml")), QDomDocument::ParseOption::UseNamespaceProcessing)) {
            *error = tr("The document has no readable text.");
            return false;
        }
        const QDomElement root = doc.documentElement();
        // Automatic styles: which ones are bold, italic, underlined or centred.
        auto readStyles = [this](const QDomElement &styles) {
            for (QDomNode n = styles.firstChild(); !n.isNull(); n = n.nextSibling()) {
                const QDomElement s = n.toElement();
                if (local(s) != QLatin1String("style"))
                    continue;
                OdtStyle st;
                const QDomElement tp = child(s, QStringLiteral("text-properties"));
                st.bold = attr(tp, QStringLiteral("font-weight")) == QLatin1String("bold");
                st.italic = attr(tp, QStringLiteral("font-style")) == QLatin1String("italic");
                st.underline = !attr(tp, QStringLiteral("text-underline-style")).isEmpty() && attr(tp, QStringLiteral("text-underline-style")) != QLatin1String("none");
                st.align = attr(child(s, QStringLiteral("paragraph-properties")), QStringLiteral("text-align"));
                st.parent = attr(s, QStringLiteral("parent-style-name"));
                const QString level = attr(s, QStringLiteral("default-outline-level"));
                if (!level.isEmpty())
                    st.heading = level.toInt();
                m_odtStyles.insert(attr(s, QStringLiteral("name")), st);
            }
        };
        readStyles(child(root, QStringLiteral("automatic-styles")));
        QDomDocument stylesDoc;
        if (stylesDoc.setContent(m_zip.read(QStringLiteral("styles.xml")), QDomDocument::ParseOption::UseNamespaceProcessing))
            readStyles(child(stylesDoc.documentElement(), QStringLiteral("styles")));
        const QDomElement text = child(child(root, QStringLiteral("body")), QStringLiteral("text"));
        *body = odtBlocks(text);
        return true;
    }

    QString odtInline(const QDomNode &parent)
    {
        QString out;
        for (QDomNode n = parent.firstChild(); !n.isNull(); n = n.nextSibling()) {
            if (n.isText()) {
                out += n.nodeValue().toHtmlEscaped();
                continue;
            }
            const QDomElement e = n.toElement();
            const QString name = local(e);
            if (name == QLatin1String("span")) {
                const OdtStyle st = m_odtStyles.value(attr(e, QStringLiteral("style-name")));
                QString t = odtInline(e);
                if (st.bold)
                    t = QStringLiteral("<b>") + t + QStringLiteral("</b>");
                if (st.italic)
                    t = QStringLiteral("<i>") + t + QStringLiteral("</i>");
                if (st.underline)
                    t = QStringLiteral("<u>") + t + QStringLiteral("</u>");
                out += t;
            } else if (name == QLatin1String("s")) {
                out += QString(qMax(1, attr(e, QStringLiteral("c")).toInt()), QChar(0xa0));
            } else if (name == QLatin1String("tab")) {
                out += QStringLiteral("&nbsp;&nbsp;&nbsp;&nbsp;");
            } else if (name == QLatin1String("line-break")) {
                out += QStringLiteral("<br/>");
            } else if (name == QLatin1String("a")) {
                out += odtInline(e);
            } else if (name == QLatin1String("frame")) {
                const QDomElement img = child(e, QStringLiteral("image"));
                const QString href = attr(img, QStringLiteral("href"));
                if (!href.isEmpty() && !href.startsWith(QLatin1String("http")))
                    out += QStringLiteral("<img src=\"dbooks:%1\"/>").arg(href.toHtmlEscaped());
            } else if (name == QLatin1String("note")) {
                const QString cite = child(e, QStringLiteral("note-citation")).text();
                out += QStringLiteral("<sup>%1</sup>").arg(cite.toHtmlEscaped());
            } else if (name != QLatin1String("bookmark") && name != QLatin1String("bookmark-start")
                       && name != QLatin1String("bookmark-end") && name != QLatin1String("annotation")) {
                out += odtInline(e);
            }
        }
        return out;
    }

    QString odtBlocks(const QDomElement &parent)
    {
        QString out;
        for (QDomNode n = parent.firstChild(); !n.isNull(); n = n.nextSibling()) {
            const QDomElement e = n.toElement();
            const QString name = local(e);
            const OdtStyle st = m_odtStyles.value(attr(e, QStringLiteral("style-name")));
            const QString align = st.align == QLatin1String("center") ? QStringLiteral(" align=\"center\"")
                                  : st.align == QLatin1String("end") || st.align == QLatin1String("right") ? QStringLiteral(" align=\"right\"")
                                  : st.align == QLatin1String("justify") ? QStringLiteral(" align=\"justify\"")
                                                                          : QString();
            if (name == QLatin1String("h")) {
                const int level = qBound(1, attr(e, QStringLiteral("outline-level")).toInt(), 6);
                out += QStringLiteral("<h%1%2>%3</h%1>\n").arg(level).arg(align, odtInline(e));
            } else if (name == QLatin1String("p") && odtHeading(attr(e, QStringLiteral("style-name"))) > 0) {
                const int level = qBound(1, odtHeading(attr(e, QStringLiteral("style-name"))), 6);
                out += QStringLiteral("<h%1%2>%3</h%1>\n").arg(level).arg(align, odtInline(e));
            } else if (name == QLatin1String("p")) {
                QString t = odtInline(e);
                if (st.bold)
                    t = QStringLiteral("<b>") + t + QStringLiteral("</b>");
                if (st.italic)
                    t = QStringLiteral("<i>") + t + QStringLiteral("</i>");
                out += QStringLiteral("<p%1>%2</p>\n").arg(align, t.isEmpty() ? QStringLiteral("&nbsp;") : t);
            } else if (name == QLatin1String("list")) {
                out += QStringLiteral("<ul>");
                for (QDomNode li = e.firstChild(); !li.isNull(); li = li.nextSibling())
                    if (local(li) == QLatin1String("list-item") || local(li) == QLatin1String("list-header"))
                        out += QStringLiteral("<li>") + odtBlocks(li.toElement()) + QStringLiteral("</li>");
                out += QStringLiteral("</ul>");
            } else if (name == QLatin1String("table")) {
                out += QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\">");
                QList<QDomElement> rows;
                for (QDomNode r = e.firstChild(); !r.isNull(); r = r.nextSibling()) {
                    if (local(r) == QLatin1String("table-row"))
                        rows << r.toElement();
                    else if (local(r) == QLatin1String("table-header-rows") || local(r) == QLatin1String("table-rows"))
                        for (QDomNode rr = r.firstChild(); !rr.isNull(); rr = rr.nextSibling())
                            if (local(rr) == QLatin1String("table-row"))
                                rows << rr.toElement();
                }
                for (const QDomElement &r : rows) {
                    out += QStringLiteral("<tr>");
                    for (QDomNode c = r.firstChild(); !c.isNull(); c = c.nextSibling())
                        if (local(c) == QLatin1String("table-cell"))
                            out += QStringLiteral("<td>") + odtBlocks(c.toElement()) + QStringLiteral("</td>");
                    out += QStringLiteral("</tr>");
                }
                out += QStringLiteral("</table>");
            } else if (name == QLatin1String("section") || name == QLatin1String("index-body")
                       || name == QLatin1String("table-of-content")) {
                out += odtBlocks(name == QLatin1String("table-of-content") ? child(e, QStringLiteral("index-body")) : e);
            }
        }
        return out;
    }

    // Heading level of a paragraph style ("Heading_20_2", or derived from one).
    int odtHeading(const QString &style) const
    {
        QString name = style;
        for (int guard = 0; guard < 8 && !name.isEmpty(); ++guard) {
            static const QRegularExpression re(QStringLiteral("^Heading(?:_20_)?(\\d)$"));
            const auto m = re.match(name);
            if (m.hasMatch())
                return m.captured(1).toInt();
            if (name == QLatin1String("Title"))
                return 1;
            const auto it = m_odtStyles.constFind(name);
            if (it == m_odtStyles.constEnd())
                return 0;
            if (it->heading > 0)
                return it->heading;
            name = it->parent;
        }
        return 0;
    }

    struct OdtStyle {
        bool bold = false, italic = false, underline = false;
        QString align;
        QString parent;
        int heading = 0;
    };

    ZipReader m_zip;
    QStringList m_chapters;
    QHash<QString, QString> m_rels;
    QHash<QString, int> m_headingStyles;
    QHash<QString, OdtStyle> m_odtStyles;
};

} // namespace

std::unique_ptr<BookDocument> openOffice(const QString &path, QString *error)
{
    auto doc = std::make_unique<OfficeBook>(path);
    if (!doc->load(error))
        return nullptr;
    return doc;
}

} // namespace DBooks::Formats
