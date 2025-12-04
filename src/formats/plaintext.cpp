// SPDX-License-Identifier: GPL-3.0-or-later
// Plain text, Markdown, HTML and RTF books.
#include "formats_p.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTextDocument>

#include <cctype>

namespace DBooks::Formats {

namespace {

// Lines that open a chapter in plain text books, in the six UI languages.
bool isChapterHeading(const QString &line)
{
    static const QRegularExpression re(
        QStringLiteral("^\\s*((chapter|cap[ií]tulo|chapitre|capitolo|part|parte|partie|book|libro|livre|livro|prologue|pr[oó]logo|epilogue|ep[ií]logo|prefacio|preface|pr[eé]face)\\b.{0,60}|第.{1,8}[章回节卷部])\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    return line.size() < 80 && re.match(line).hasMatch();
}

QString textToHtml(const QString &text)
{
    QString t = text;
    t.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    t.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = t.split(QLatin1Char('\n'));
    // Paragraphs are separated by blank lines when the text has them;
    // otherwise every line is a paragraph.
    int blank = 0;
    for (const QString &l : lines)
        if (l.trimmed().isEmpty())
            ++blank;
    const bool blankSeparated = blank > lines.size() / 10;
    QString html;
    QString para;
    auto flush = [&] {
        if (!para.trimmed().isEmpty())
            html += QStringLiteral("<p>%1</p>\n").arg(para.trimmed().toHtmlEscaped());
        para.clear();
    };
    for (const QString &line : lines) {
        if (isChapterHeading(line)) {
            flush();
            html += QStringLiteral("<h1>%1</h1>\n").arg(line.trimmed().toHtmlEscaped());
            continue;
        }
        if (line.trimmed().isEmpty()) {
            flush();
            continue;
        }
        if (blankSeparated) {
            para += line.trimmed() + QLatin1Char(' ');
        } else {
            para = line;
            flush();
        }
    }
    flush();
    return html;
}

// Small RTF reader: text, paragraphs, bold/italic/underline, Unicode and
// hex escapes; skips fonts, colours, pictures and other destinations.
QString rtfToHtml(const QByteArray &rtf, BookMeta *meta)
{
    struct State {
        bool bold = false, italic = false, underline = false, skip = false;
        int uc = 1;
        QString *target = nullptr;
    };
    QList<State> stack{State{}};
    QString html, para, infoText;
    int pendingSkip = 0;
    auto open = [&](const State &s) {
        QString t;
        if (s.bold)
            t += QStringLiteral("<b>");
        if (s.italic)
            t += QStringLiteral("<i>");
        if (s.underline)
            t += QStringLiteral("<u>");
        return t;
    };
    auto close = [&](const State &s) {
        QString t;
        if (s.underline)
            t += QStringLiteral("</u>");
        if (s.italic)
            t += QStringLiteral("</i>");
        if (s.bold)
            t += QStringLiteral("</b>");
        return t;
    };
    auto emit_ = [&](const QString &text) {
        if (stack.last().target) {
            *stack.last().target += text;
            return;
        }
        if (stack.last().skip)
            return;
        para += open(stack.last()) + text.toHtmlEscaped() + close(stack.last());
    };
    auto endPara = [&] {
        html += QStringLiteral("<p>%1</p>\n").arg(para);
        para.clear();
    };
    QString title, author;
    const int n = rtf.size();
    for (int i = 0; i < n; ++i) {
        const char c = rtf[i];
        if (c == '{') {
            stack << stack.last();
            continue;
        }
        if (c == '}') {
            if (stack.size() > 1)
                stack.removeLast();
            continue;
        }
        if (c == '\r' || c == '\n')
            continue;
        if (c != '\\') {
            if (pendingSkip > 0) {
                --pendingSkip;
                continue;
            }
            emit_(QString(QLatin1Char(c)));
            continue;
        }
        if (i + 1 >= n)
            break;
        const char d = rtf[i + 1];
        if (d == '\\' || d == '{' || d == '}') {
            emit_(QString(QLatin1Char(d)));
            ++i;
            continue;
        }
        if (d == '\'') {
            const QByteArray hex = rtf.mid(i + 2, 2);
            i += 3;
            if (pendingSkip > 0) {
                --pendingSkip;
                continue;
            }
            emit_(decodeText(QByteArray(1, char(hex.toInt(nullptr, 16))), "windows-1252"));
            continue;
        }
        if (d == '*') {
            stack.last().skip = true;
            ++i;
            continue;
        }
        if (d == '~') {
            emit_(QString(QChar(0xa0)));
            ++i;
            continue;
        }
        // Control word with an optional numeric parameter.
        int j = i + 1;
        while (j < n && std::isalpha(uchar(rtf[j])))
            ++j;
        const QByteArray word = rtf.mid(i + 1, j - i - 1);
        int k = j;
        if (k < n && (rtf[k] == '-' || std::isdigit(uchar(rtf[k])))) {
            ++k;
            while (k < n && std::isdigit(uchar(rtf[k])))
                ++k;
        }
        const bool hasParam = k > j;
        const int param = hasParam ? rtf.mid(j, k - j).toInt() : 1;
        i = (k < n && rtf[k] == ' ') ? k : k - 1;
        State &s = stack.last();
        if (word == "par" || word == "sect" || word == "page") {
            if (!s.skip && !s.target)
                endPara();
        } else if (word == "line") {
            if (!s.skip && !s.target)
                para += QStringLiteral("<br/>");
        } else if (word == "tab") {
            emit_(QStringLiteral("\t"));
        } else if (word == "b") {
            s.bold = param != 0;
        } else if (word == "i") {
            s.italic = param != 0;
        } else if (word == "ul") {
            s.underline = param != 0;
        } else if (word == "ulnone") {
            s.underline = false;
        } else if (word == "plain") {
            s.bold = s.italic = s.underline = false;
        } else if (word == "uc") {
            s.uc = param;
        } else if (word == "u") {
            emit_(QString(QChar(char16_t(param < 0 ? param + 65536 : param))));
            pendingSkip = s.uc;
        } else if (word == "title") {
            s.target = &title;
        } else if (word == "author") {
            s.target = &author;
        } else if (word == "fonttbl" || word == "colortbl" || word == "stylesheet" || word == "pict"
                   || word == "header" || word == "footer" || word == "info" || word == "listtable"
                   || word == "listoverridetable" || word == "rsidtbl" || word == "generator" || word == "xmlnstbl") {
            // Title and author inside \\info still go to their own targets.
            s.skip = true;
        }
    }
    if (!para.isEmpty())
        endPara();
    meta->title = title.trimmed();
    if (!author.trimmed().isEmpty())
        meta->authors << author.trimmed();
    return html;
}

class TextBook : public BookDocument
{
public:
    explicit TextBook(const QString &path) { m_path = path; }

    bool load(QString *error)
    {
        QFile f(m_path);
        if (!f.open(QIODevice::ReadOnly)) {
            *error = f.errorString();
            return false;
        }
        const QByteArray bytes = f.readAll();
        const QString suffix = QFileInfo(m_path).suffix().toLower();
        QString body;
        if (suffix == QLatin1String("md") || suffix == QLatin1String("markdown")) {
            QTextDocument doc;
            doc.setMarkdown(decodeText(bytes));
            body = doc.toHtml();
            static const QRegularExpression bodyRe(QStringLiteral("<body[^>]*>(.*)</body>"), QRegularExpression::DotMatchesEverythingOption);
            const auto m = bodyRe.match(body);
            if (m.hasMatch())
                body = m.captured(1);
        } else if (suffix == QLatin1String("rtf")) {
            body = rtfToHtml(bytes, &m_meta);
        } else if (suffix.startsWith(QLatin1String("htm")) || suffix == QLatin1String("xhtml")) {
            static const QRegularExpression charset(QStringLiteral("charset=[\"']?([\\w-]+)"), QRegularExpression::CaseInsensitiveOption);
            const auto cm = charset.match(QString::fromLatin1(bytes.left(2048)));
            const QString html = decodeText(bytes, cm.hasMatch() ? cm.captured(1).toLatin1() : QByteArray());
            static const QRegularExpression titleRe(QStringLiteral("<title[^>]*>(.*?)</title>"), QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
            m_meta.title = plainText(titleRe.match(html).captured(1));
            static const QRegularExpression author(QStringLiteral("<meta\\s+name=[\"']author[\"']\\s+content=[\"']([^\"']+)"), QRegularExpression::CaseInsensitiveOption);
            const auto am = author.match(html);
            if (am.hasMatch())
                m_meta.authors << am.captured(1);
            // A single HTML file keeps its own head (styles) in one chapter.
            m_chapters << html;
            m_chapterNames << QFileInfo(m_path).fileName();
            buildHeadingToc();
            return true;
        } else {
            body = textToHtml(decodeText(bytes));
        }
        m_chapters = splitAtHeadings(body);
        for (int i = 0; i < m_chapters.size(); ++i)
            m_chapterNames << QStringLiteral("part%1").arg(i);
        buildHeadingToc();
        return true;
    }

    Layout layout() const override { return Layout::Reflowable; }

    QString chapterHtml(int chapter) const override
    {
        const QString c = m_chapters.value(chapter);
        return c.contains(QLatin1String("<html"), Qt::CaseInsensitive) ? c : wrapHtml(c);
    }

protected:
    // HTML pictures next to the file.
    QByteArray readResource(const QString &name) const override
    {
        QFile f(QFileInfo(m_path).absolutePath() + QLatin1Char('/') + name);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

private:
    QStringList m_chapters;
};

} // namespace

std::unique_ptr<BookDocument> openPlainText(const QString &path, QString *error)
{
    auto doc = std::make_unique<TextBook>(path);
    if (!doc->load(error))
        return nullptr;
    return doc;
}

} // namespace DBooks::Formats
