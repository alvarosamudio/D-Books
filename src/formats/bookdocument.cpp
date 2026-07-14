// SPDX-License-Identifier: GPL-3.0-or-later
#include "bookdocument.h"
#include "formats_p.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QUrl>

namespace DBooks {

namespace {

struct FormatInfo {
    QStringList suffixes;
    std::unique_ptr<BookDocument> (*open)(const QString &, QString *);
};

const QList<FormatInfo> &formats()
{
    static const QList<FormatInfo> list{
        {{QStringLiteral("epub"), QStringLiteral("kepub")}, &Formats::openEpub},
        {{QStringLiteral("fb2"), QStringLiteral("fbz")}, &Formats::openFb2},
        {{QStringLiteral("mobi"), QStringLiteral("azw"), QStringLiteral("azw3"), QStringLiteral("kf8"),
          QStringLiteral("prc"), QStringLiteral("pdb")},
         &Formats::openMobi},
        {{QStringLiteral("pdf")}, &Formats::openPdf},
        {{QStringLiteral("cbz"), QStringLiteral("cbr"), QStringLiteral("cb7"), QStringLiteral("cbt")},
         &Formats::openComic},
        {{QStringLiteral("djvu"), QStringLiteral("djv")}, &Formats::openDjvu},
        {{QStringLiteral("chm")}, &Formats::openChm},
        {{QStringLiteral("txt"), QStringLiteral("text"), QStringLiteral("md"), QStringLiteral("markdown"),
          QStringLiteral("html"), QStringLiteral("htm"), QStringLiteral("xhtml"), QStringLiteral("rtf")},
         &Formats::openPlainText},
        {{QStringLiteral("docx"), QStringLiteral("odt")}, &Formats::openOffice},
    };
    return list;
}

QString suffixOf(const QString &path)
{
    const QString name = QFileInfo(path).fileName().toLower();
    if (name.endsWith(QLatin1String(".fb2.zip")))
        return QStringLiteral("fbz");
    return QFileInfo(path).suffix().toLower();
}

} // namespace

BookDocument::~BookDocument() = default;

std::unique_ptr<BookDocument> BookDocument::open(const QString &path, QString *error)
{
    const QString suffix = suffixOf(path);
    for (const FormatInfo &f : formats()) {
        if (!f.suffixes.contains(suffix))
            continue;
        QString why;
        auto doc = f.open(path, &why);
        if (!doc && error)
            *error = why.isEmpty() ? tr("The file could not be read.") : why;
        // A first chapter holding just a picture and a few words is the cover page.
        if (doc && doc->layout() == Layout::Reflowable && doc->chapterCount() > 1) {
            const QString html = doc->chapterHtml(0);
            static const QRegularExpression body(QStringLiteral("<body[^>]*>(.*)</body>"),
                                                 QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
            const auto m = body.match(html);
            const QString text = Formats::plainText(m.hasMatch() ? m.captured(1) : html);
            static const QRegularExpression picture(QStringLiteral("<(img|image|svg)\\b"), QRegularExpression::CaseInsensitiveOption);
            doc->m_firstChapterIsCover = text.size() < 120 && picture.match(html).hasMatch();
        }
        if (doc && doc->m_meta.title.trimmed().isEmpty())
            doc->m_meta.title = QFileInfo(path).completeBaseName().replace(QLatin1Char('_'), QLatin1Char(' '));
        return doc;
    }
    if (error)
        *error = tr("This file format is not supported.");
    return nullptr;
}

QStringList BookDocument::supportedSuffixes()
{
    QStringList out;
    for (const FormatInfo &f : formats())
        out << f.suffixes;
    out.removeAll(QStringLiteral("fbz"));
    out << QStringLiteral("fb2.zip");
    return out;
}

bool BookDocument::isSupported(const QString &path)
{
    const QString suffix = suffixOf(path);
    for (const FormatInfo &f : formats())
        if (f.suffixes.contains(suffix))
            return true;
    return false;
}

QString BookDocument::fileFilter()
{
    QStringList globs;
    for (const QString &s : supportedSuffixes())
        globs << QStringLiteral("*.") + s;
    return tr("Books (%1)").arg(globs.join(QLatin1Char(' '))) + QStringLiteral(";;") + tr("All files (*)");
}

QString BookDocument::formatLabel(const QString &path)
{
    const QString s = suffixOf(path);
    if (s == QLatin1String("fbz"))
        return QStringLiteral("FB2");
    if (s == QLatin1String("htm") || s == QLatin1String("xhtml"))
        return QStringLiteral("HTML");
    if (s == QLatin1String("markdown"))
        return QStringLiteral("MD");
    if (s == QLatin1String("kepub"))
        return QStringLiteral("EPUB");
    if (s == QLatin1String("djv"))
        return QStringLiteral("DJVU");
    return s.toUpper();
}

QSizeF BookDocument::pageSize(int) const
{
    return QSizeF(595, 842);
}

QString BookDocument::resolvePath(const QString &base, const QString &relative)
{
    QString rel = QUrl::fromPercentEncoding(relative.toUtf8());
    if (rel.startsWith(QLatin1Char('/')))
        return rel.mid(1);
    const int slash = base.lastIndexOf(QLatin1Char('/'));
    const QString dir = slash >= 0 ? base.left(slash + 1) : QString();
    QStringList parts;
    for (const QString &p : (dir + rel).split(QLatin1Char('/'))) {
        if (p.isEmpty() || p == QLatin1String("."))
            continue;
        if (p == QLatin1String("..")) {
            if (!parts.isEmpty())
                parts.removeLast();
            continue;
        }
        parts << p;
    }
    return parts.join(QLatin1Char('/'));
}

QByteArray BookDocument::resource(int chapter, const QString &url) const
{
    if (url.startsWith(QLatin1String("dbooks:")))
        return readResource(url);
    if (url.startsWith(QLatin1String("data:"))) {
        const int comma = url.indexOf(QLatin1Char(','));
        if (comma > 0 && url.left(comma).contains(QLatin1String(";base64")))
            return QByteArray::fromBase64(url.mid(comma + 1).toLatin1());
        return {};
    }
    QString clean = url;
    const int hash = clean.indexOf(QLatin1Char('#'));
    if (hash >= 0)
        clean.truncate(hash);
    return readResource(resolvePath(chapterName(chapter), clean));
}

bool BookDocument::resolveLink(int chapter, const QString &href, int *targetChapter, QString *anchor) const
{
    const QUrl url(href);
    if (!url.scheme().isEmpty() && url.scheme() != QLatin1String("file"))
        return false;
    QString file = href;
    QString frag;
    const int hash = href.indexOf(QLatin1Char('#'));
    if (hash >= 0) {
        file = href.left(hash);
        frag = href.mid(hash + 1);
    }
    *anchor = frag;
    if (file.isEmpty()) {
        // "#anchor": this chapter, or wherever the anchor lives (MOBI, FB2).
        if (!m_anchorsIndexed) {
            static const QRegularExpression re(QStringLiteral("\\b(?:id|name)\\s*=\\s*[\"']?([^\"'\\s>]+)"));
            for (int i = 0; i < chapterCount(); ++i) {
                const QString html = chapterHtml(i);
                auto it = re.globalMatch(html);
                while (it.hasNext())
                    m_anchors.insert(it.next().captured(1), i);
            }
            m_anchorsIndexed = true;
        }
        *targetChapter = m_anchors.value(frag, chapter);
        return true;
    }
    const QString target = resolvePath(chapterName(chapter), file);
    for (int i = 0; i < m_chapterNames.size(); ++i) {
        if (m_chapterNames.at(i).compare(target, Qt::CaseInsensitive) == 0) {
            *targetChapter = i;
            return true;
        }
    }
    return false;
}

void BookDocument::buildHeadingToc()
{
    static const QRegularExpression re(QStringLiteral("<h([1-3])[^>]*>(.*?)</h\\1>"),
                                       QRegularExpression::CaseInsensitiveOption
                                           | QRegularExpression::DotMatchesEverythingOption);
    for (int c = 0; c < chapterCount(); ++c) {
        auto it = re.globalMatch(chapterHtml(c));
        while (it.hasNext()) {
            const auto m = it.next();
            QString text = m.captured(2);
            text = Formats::plainText(text);
            if (text.isEmpty() || text.size() > 120)
                continue;
            TocEntry e;
            e.title = text;
            e.level = m.captured(1).toInt() - 1;
            e.chapter = c;
            e.headingText = text;
            m_toc << e;
        }
    }
}

QString BookDocument::sanitizeHtml(const QString &input)
{
    QString html = input;
    static const QRegularExpression xmlDecl(QStringLiteral("<\\?xml[^>]*\\?>|<!DOCTYPE[^>]*>"),
                                            QRegularExpression::CaseInsensitiveOption);
    html.remove(xmlDecl);
    static const QRegularExpression scripts(QStringLiteral("<script\\b.*?</script\\s*>"),
                                            QRegularExpression::CaseInsensitiveOption
                                                | QRegularExpression::DotMatchesEverythingOption);
    html.remove(scripts);
    // A cover page drawn with <svg><image xlink:href=.../></svg>.
    static const QRegularExpression svgImage(
        QStringLiteral("<svg\\b[^>]*>.*?<image\\b[^>]*?(?:xlink:)?href\\s*=\\s*[\"']([^\"']+)[\"'][^>]*>.*?</svg\\s*>"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    html.replace(svgImage, QStringLiteral("<div align=\"center\"><img src=\"\\1\"/></div>"));
    // <a id="x"/> and similar would open an element that never closes.
    static const QRegularExpression selfClosing(QStringLiteral("<((?!br\\b|hr\\b|img\\b|meta\\b|link\\b|input\\b|col\\b|area\\b|base\\b|wbr\\b)[a-zA-Z][\\w:-]*)(\\s[^<>]*?)?/>"));
    html.replace(selfClosing, QStringLiteral("<\\1\\2></\\1>"));
    return html;
}

namespace Formats {

QString decodeText(const QByteArray &bytes, const QByteArray &declaredCharset)
{
    if (bytes.startsWith("\xEF\xBB\xBF"))
        return QString::fromUtf8(bytes.mid(3));
    if (bytes.startsWith("\xFF\xFE") || bytes.startsWith("\xFE\xFF")) {
        auto dec = QStringDecoder(bytes.startsWith("\xFF\xFE") ? QStringDecoder::Utf16LE : QStringDecoder::Utf16BE);
        return dec.decode(bytes.mid(2));
    }
    if (!declaredCharset.isEmpty()) {
        auto dec = QStringDecoder(declaredCharset.constData());
        if (dec.isValid())
            return dec.decode(bytes);
    }
    auto utf8 = QStringDecoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8.decode(bytes);
    if (!utf8.hasError())
        return s;
    auto cp1252 = QStringDecoder("windows-1252");
    if (cp1252.isValid())
        return cp1252.decode(bytes);
    return QString::fromLatin1(bytes);
}

QString plainText(const QString &html)
{
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    static const QRegularExpression entity(QStringLiteral("&(#x?[0-9a-fA-F]+|[a-zA-Z]+);"));
    QString s = html;
    s.remove(tags);
    QString out;
    out.reserve(s.size());
    int last = 0;
    auto it = entity.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(s).mid(last, m.capturedStart() - last);
        const QString e = m.captured(1);
        if (e.startsWith(QLatin1String("#x")) || e.startsWith(QLatin1String("#X")))
            out += QChar::fromUcs4(e.mid(2).toUInt(nullptr, 16));
        else if (e.startsWith(QLatin1Char('#')))
            out += QChar::fromUcs4(e.mid(1).toUInt());
        else if (e == QLatin1String("amp")) out += QLatin1Char('&');
        else if (e == QLatin1String("lt")) out += QLatin1Char('<');
        else if (e == QLatin1String("gt")) out += QLatin1Char('>');
        else if (e == QLatin1String("quot")) out += QLatin1Char('"');
        else if (e == QLatin1String("apos")) out += QLatin1Char('\'');
        else if (e == QLatin1String("nbsp")) out += QChar(0xa0);
        else out += m.captured(0);
        last = m.capturedEnd();
    }
    out += QStringView(s).mid(last);
    return out.simplified();
}

QStringList splitAtHeadings(const QString &body, int minChapterLength)
{
    static const QRegularExpression h1(QStringLiteral("<h1[\\s>]"), QRegularExpression::CaseInsensitiveOption);
    QList<int> cuts;
    auto it = h1.globalMatch(body);
    while (it.hasNext())
        cuts << it.next().capturedStart();
    QStringList out;
    int start = 0;
    for (int cut : std::as_const(cuts)) {
        if (cut - start < minChapterLength)
            continue;
        out << body.mid(start, cut - start);
        start = cut;
    }
    out << body.mid(start);
    return out;
}

QString wrapHtml(const QString &body, const QString &title)
{
    return QStringLiteral("<html><head><meta charset=\"utf-8\"/><title>%1</title></head><body>%2</body></html>")
        .arg(title.toHtmlEscaped(), body);
}

} // namespace Formats

} // namespace DBooks
