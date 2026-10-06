// SPDX-License-Identifier: GPL-3.0-or-later
// MOBI, AZW, AZW3 (KF8), PRC and PalmDOC (.pdb) books without DRM.
// PalmDB records -> PalmDOC or HUFF/CDIC decompression -> HTML; metadata
// from the EXTH header; pictures from the image records.
#include "formats_p.h"

#include <QFile>
#include <QRegularExpression>

#include <algorithm>
#include <map>

namespace DBooks::Formats {

namespace {

quint16 be16(const QByteArray &b, int o)
{
    return o + 2 <= b.size() ? quint16((uchar(b[o]) << 8) | uchar(b[o + 1])) : 0;
}

quint32 be32(const QByteArray &b, int o)
{
    return o + 4 <= b.size()
               ? (quint32(uchar(b[o])) << 24) | (quint32(uchar(b[o + 1])) << 16) | (quint32(uchar(b[o + 2])) << 8) | uchar(b[o + 3])
               : 0;
}

QByteArray palmDocDecompress(const QByteArray &in)
{
    QByteArray out;
    out.reserve(in.size() * 2);
    const int n = in.size();
    for (int i = 0; i < n;) {
        const uchar c = uchar(in[i++]);
        if (c >= 1 && c <= 8) {
            out.append(in.mid(i, c));
            i += c;
        } else if (c < 0x80) {
            out.append(char(c));
        } else if (c >= 0xC0) {
            out.append(' ');
            out.append(char(c ^ 0x80));
        } else if (i < n) {
            const int pair = (c << 8) | uchar(in[i++]);
            const int dist = (pair >> 3) & 0x07FF;
            const int len = (pair & 7) + 3;
            if (dist <= 0 || dist > out.size())
                continue;
            const int from = out.size() - dist;
            for (int k = 0; k < len; ++k)
                out.append(out.at(from + k));
        }
    }
    return out;
}

// HUFF/CDIC decompression (the dictionary compression of larger books).
class HuffCdic
{
public:
    bool load(const QByteArray &huff, const QList<QByteArray> &cdics)
    {
        if (!huff.startsWith(QByteArray("HUFF\0\0\0\x18", 8)))
            return false;
        const quint32 off1 = be32(huff, 8);
        const quint32 off2 = be32(huff, 12);
        for (int i = 0; i < 256; ++i) {
            const quint32 v = be32(huff, int(off1) + i * 4);
            Code c;
            c.len = v & 0x1f;
            c.term = v & 0x80;
            c.max = c.len ? (((quint64(v >> 8) + 1) << (32 - c.len)) - 1) : 0;
            m_dict1[i] = c;
        }
        m_min[0] = 0;
        m_max[0] = 0xffffffffull;
        for (int len = 1; len <= 32; ++len) {
            m_min[len] = quint64(be32(huff, int(off2) + (len - 1) * 8)) << (32 - len);
            m_max[len] = ((quint64(be32(huff, int(off2) + (len - 1) * 8 + 4)) + 1) << (32 - len)) - 1;
        }
        for (const QByteArray &cdic : cdics) {
            if (!cdic.startsWith(QByteArray("CDIC\0\0\0\x10", 8)))
                return false;
            const quint32 phrases = be32(cdic, 8);
            const quint32 bits = be32(cdic, 12);
            const int count = int(qMin<quint64>(quint64(1) << bits, phrases - quint64(m_phrases.size())));
            for (int i = 0; i < count; ++i) {
                const int off = be16(cdic, 16 + i * 2);
                const quint16 blen = be16(cdic, 16 + off);
                m_phrases.push_back({cdic.mid(16 + off + 2, blen & 0x7fff), bool(blen & 0x8000)});
            }
        }
        return true;
    }

    QByteArray unpack(const QByteArray &input, int depth = 0)
    {
        QByteArray out;
        if (depth > 32)
            return out;
        QByteArray data = input;
        qint64 bitsLeft = qint64(data.size()) * 8;
        data.append(QByteArray(8, '\0'));
        int pos = 0;
        auto q = [&data](int o) {
            quint64 v = 0;
            for (int i = 0; i < 8; ++i)
                v = (v << 8) | uchar(data[o + i]);
            return v;
        };
        quint64 x = q(pos);
        int n = 32;
        while (true) {
            if (n <= 0) {
                pos += 4;
                if (pos + 8 > data.size())
                    break;
                x = q(pos);
                n += 32;
            }
            const quint64 code = (x >> n) & 0xffffffffull;
            Code c = m_dict1[code >> 24];
            int len = c.len;
            quint64 max = c.max;
            if (!c.term) {
                while (len < 32 && code < m_min[len])
                    ++len;
                max = m_max[len];
            }
            if (len == 0)
                break;
            n -= len;
            bitsLeft -= len;
            if (bitsLeft < 0)
                break;
            const quint64 r = (max - code) >> (32 - len);
            if (r >= quint64(m_phrases.size()))
                break;
            Phrase &ph = m_phrases[size_t(r)];
            if (!ph.done) {
                ph.done = true; // guards against loops while expanding
                ph.bytes = unpack(ph.bytes, depth + 1);
            }
            out += ph.bytes;
        }
        return out;
    }

private:
    struct Code {
        int len = 0;
        bool term = false;
        quint64 max = 0;
    };
    struct Phrase {
        QByteArray bytes;
        bool done = false;
    };
    Code m_dict1[256];
    quint64 m_min[33] = {};
    quint64 m_max[33] = {};
    std::vector<Phrase> m_phrases;
};

int trailingSize(const QByteArray &rec, quint16 flags)
{
    int num = 0;
    const int size = rec.size();
    for (quint16 f = flags >> 1; f; f >>= 1) {
        if (!(f & 1))
            continue;
        // Backward-encoded variable-width integer at the end of the record.
        int bitpos = 0, result = 0, s = size - num;
        while (s > 0) {
            const uchar v = uchar(rec[s - 1]);
            result |= (v & 0x7F) << bitpos;
            bitpos += 7;
            --s;
            if ((v & 0x80) || bitpos >= 28)
                break;
        }
        num += result;
    }
    if ((flags & 1) && size - num - 1 >= 0)
        num += (uchar(rec[size - num - 1]) & 0x3) + 1;
    return qBound(0, num, size);
}

class MobiDocument : public BookDocument
{
public:
    explicit MobiDocument(const QString &path) { m_path = path; }

    bool load(QString *error)
    {
        QFile f(m_path);
        if (!f.open(QIODevice::ReadOnly)) {
            *error = f.errorString();
            return false;
        }
        m_file = f.readAll();
        if (m_file.size() < 86) {
            *error = tr("The file is too small to be a book.");
            return false;
        }
        const QByteArray type = m_file.mid(60, 8);
        if (type != "BOOKMOBI" && type != "TEXtREAd") {
            *error = tr("This is not a MOBI or PalmDOC book.");
            return false;
        }
        const int count = be16(m_file, 76);
        for (int i = 0; i < count; ++i)
            m_offsets << be32(m_file, 78 + i * 8);
        m_offsets << quint32(m_file.size());

        QByteArray rec0 = record(0);
        Header h;
        if (!parseHeader(rec0, 0, &h)) {
            *error = tr("The book header is damaged.");
            return false;
        }
        // Prefer the KF8 part of joint files: it has the newer markup.
        Header use = h;
        if (h.kf8Boundary > 0 && h.kf8Boundary < quint32(count)) {
            Header k;
            if (parseHeader(record(int(h.kf8Boundary) + 1), int(h.kf8Boundary) + 1, &k)) {
                use = k;
                use.title = h.title.isEmpty() ? k.title : h.title;
            }
        }
        if (use.encryption != 0) {
            *error = tr("This book is protected with DRM and cannot be opened.");
            return false;
        }
        m_firstImage = h.firstImage;
        m_meta = h.meta;
        if (m_meta.title.isEmpty())
            m_meta.title = h.title;
        m_coverRecord = h.coverOffset >= 0 && h.firstImage > 0 ? int(h.firstImage) + h.coverOffset : -1;

        QByteArray text = decompress(use);
        if (text.isEmpty()) {
            *error = tr("The text of the book could not be decompressed.");
            return false;
        }
        if (use.fdst > 0) {
            // KF8: flow 0 holds the HTML (others hold styles and SVG).
            const QByteArray fdst = record(use.base + int(use.fdst));
            if (fdst.startsWith("FDST") && be32(fdst, 8) > 0) {
                const quint32 start = be32(fdst, 12), end = be32(fdst, 16);
                if (end > start && end <= quint32(text.size()))
                    text = text.mid(int(start), int(end - start));
            }
        }
        const QString html = use.encoding == 1252 ? decodeText(text, "windows-1252") : decodeText(text, "UTF-8");
        if (use.version >= 8)
            buildKf8(html);
        else
            buildMobi(html, use.encoding != 1252);
        if (m_chapters.isEmpty())
            m_chapters << QString();
        for (int i = 0; i < m_chapters.size(); ++i)
            m_chapterNames << QStringLiteral("part%1").arg(i);
        if (m_tocFilepos >= 0)
            buildTocFromContentsPage();
        if (m_toc.isEmpty())
            buildHeadingToc();
        return true;
    }

    Layout layout() const override { return Layout::Reflowable; }
    QString chapterHtml(int chapter) const override { return wrapHtml(m_chapters.value(chapter)); }

    QImage cover() override
    {
        if (m_coverRecord >= 0) {
            const QImage img = QImage::fromData(record(m_coverRecord));
            if (!img.isNull())
                return img;
        }
        // No EXTH cover: the first picture of the book is usually it.
        if (m_firstImage > 0)
            for (int i = int(m_firstImage); i < qMin(int(m_firstImage) + 3, m_offsets.size() - 1); ++i) {
                const QImage img = QImage::fromData(record(i));
                if (!img.isNull() && img.height() > img.width())
                    return img;
            }
        return {};
    }

protected:
    QByteArray readResource(const QString &name) const override
    {
        // dbooks:rec/<absolute record index>
        return record(name.section(QLatin1Char('/'), -1).toInt());
    }

private:
    struct Header {
        int base = 0;
        quint16 compression = 1;
        quint32 textLength = 0;
        quint16 textRecords = 0;
        quint16 encryption = 0;
        quint32 encoding = 1252;
        quint32 version = 0;
        quint32 firstImage = 0;
        quint32 huffRecord = 0;
        quint32 huffCount = 0;
        quint16 extraFlags = 0;
        quint32 fdst = 0;
        quint32 kf8Boundary = 0;
        int coverOffset = -1;
        QString title;
        BookMeta meta;
    };

    QByteArray record(int i) const
    {
        if (i < 0 || i + 1 >= m_offsets.size())
            return {};
        const quint32 a = m_offsets.at(i), b = m_offsets.at(i + 1);
        if (b < a || b > quint32(m_file.size()))
            return {};
        return m_file.mid(int(a), int(b - a));
    }

    bool parseHeader(const QByteArray &r, int base, Header *h)
    {
        if (r.size() < 16)
            return false;
        h->base = base;
        h->compression = be16(r, 0);
        h->textLength = be32(r, 4);
        h->textRecords = be16(r, 8);
        h->encryption = be16(r, 12);
        if (r.mid(16, 4) != "MOBI")
            return true; // plain PalmDOC
        const quint32 len = be32(r, 20);
        h->encoding = be32(r, 28);
        h->version = be32(r, 36);
        const quint32 nameOff = be32(r, 84), nameLen = be32(r, 88);
        h->title = decodeText(r.mid(int(nameOff), int(nameLen)), h->encoding == 65001 ? "UTF-8" : "windows-1252");
        h->firstImage = be32(r, 108);
        h->huffRecord = be32(r, 112);
        h->huffCount = be32(r, 116);
        if (len >= 0xE4)
            h->extraFlags = be16(r, 16 + 0xE2);
        if (h->version >= 8 && len >= 0xB8)
            h->fdst = be32(r, 0xC0);
        const quint32 exthFlags = be32(r, 128);
        if (exthFlags & 0x40) {
            const int e = 16 + int(len);
            if (r.mid(e, 4) == "EXTH") {
                const quint32 n = be32(r, e + 8);
                int p = e + 12;
                for (quint32 i = 0; i < n && p + 8 <= r.size(); ++i) {
                    const quint32 type = be32(r, p), size = be32(r, p + 4);
                    if (size < 8)
                        break;
                    const QByteArray data = r.mid(p + 8, int(size) - 8);
                    const QString s = decodeText(data, h->encoding == 65001 ? "UTF-8" : "windows-1252").trimmed();
                    switch (type) {
                    case 100: h->meta.authors << s; break;
                    case 101: h->meta.publisher = s; break;
                    case 103: h->meta.description = plainText(s); break;
                    case 104: h->meta.identifier = s; break;
                    case 105: h->meta.subjects << s; break;
                    case 106: h->meta.date = s.left(10); break;
                    case 121: h->kf8Boundary = be32(data, 0); break;
                    case 201: h->coverOffset = int(be32(data, 0)); break;
                    case 503: h->meta.title = s; break;
                    case 524: h->meta.language = s; break;
                    default: break;
                    }
                    p += int(size);
                }
            }
        }
        return true;
    }

    QByteArray decompress(const Header &h)
    {
        QByteArray text;
        HuffCdic huff;
        if (h.compression == 17480) {
            QList<QByteArray> cdics;
            for (quint32 i = 1; i < h.huffCount; ++i)
                cdics << record(h.base + int(h.huffRecord + i));
            if (!huff.load(record(h.base + int(h.huffRecord)), cdics))
                return {};
        }
        for (int i = 1; i <= h.textRecords; ++i) {
            QByteArray rec = record(h.base + i);
            rec.chop(trailingSize(rec, h.extraFlags));
            if (h.compression == 2)
                text += palmDocDecompress(rec);
            else if (h.compression == 17480)
                text += huff.unpack(rec);
            else
                text += rec;
        }
        if (h.textLength > 0 && quint32(text.size()) > h.textLength)
            text.truncate(int(h.textLength));
        return text;
    }

    void buildMobi(QString html, bool utf8)
    {
        // <guide><reference type="toc" filepos=...>: the book's own contents page.
        static const QRegularExpression tocRef(QStringLiteral("<reference\\b[^>]*type\\s*=\\s*[\"']?toc[^>]*>"),
                                               QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression fileposNumber(QStringLiteral("filepos\\s*=\\s*[\"']?0*(\\d+)"),
                                                      QRegularExpression::CaseInsensitiveOption);
        const auto tm = tocRef.match(html);
        if (tm.hasMatch()) {
            const auto fm = fileposNumber.match(tm.captured(0));
            if (fm.hasMatch())
                m_tocFilepos = fm.captured(1).toInt();
        }
        // filepos links point at byte offsets: put anchors there (from the end).
        static const QRegularExpression filepos(QStringLiteral("filepos\\s*=\\s*[\"']?0*(\\d+)[\"']?"),
                                                QRegularExpression::CaseInsensitiveOption);
        std::map<int, bool> targets;
        auto it = filepos.globalMatch(html);
        while (it.hasNext())
            targets[it.next().captured(1).toInt()] = true;
        if (!targets.empty()) {
            // Offsets count bytes of the encoded text: map them to characters once.
            QList<int> byteAt; // byte offset of each character
            byteAt.reserve(html.size() + 1);
            int bytes = 0;
            for (int i = 0; i < html.size(); ++i) {
                byteAt << bytes;
                const char16_t c = html.at(i).unicode();
                if (!utf8 || c < 0x80)
                    bytes += 1;
                else if (c < 0x800)
                    bytes += 2;
                else if (QChar::isHighSurrogate(c))
                    bytes += 4;
                else if (QChar::isLowSurrogate(c))
                    bytes += 0;
                else
                    bytes += 3;
            }
            byteAt << bytes;
            for (auto t = targets.rbegin(); t != targets.rend(); ++t) {
                if (t->first >= bytes)
                    continue;
                int at = int(std::lower_bound(byteAt.cbegin(), byteAt.cend(), t->first) - byteAt.cbegin());
                // Never inside a tag.
                const int lt = html.lastIndexOf(QLatin1Char('<'), at), gt = html.lastIndexOf(QLatin1Char('>'), at);
                if (lt > gt)
                    at = lt;
                html.insert(at, QStringLiteral("<a name=\"filepos%1\"></a>").arg(t->first));
            }
            html.replace(filepos, QStringLiteral("href=\"#filepos\\1\""));
        }
        // <img recindex="00003"> -> record of the third picture.
        static const QRegularExpression recindex(QStringLiteral("recindex\\s*=\\s*[\"']?0*(\\d+)[\"']?"),
                                                 QRegularExpression::CaseInsensitiveOption);
        QString out;
        int last = 0;
        auto ri = recindex.globalMatch(html);
        while (ri.hasNext()) {
            const auto m = ri.next();
            out += QStringView(html).mid(last, m.capturedStart() - last);
            out += QStringLiteral("src=\"dbooks:rec/%1\"").arg(int(m_firstImage) + m.captured(1).toInt() - 1);
            last = m.capturedEnd();
        }
        out += QStringView(html).mid(last);
        html = out;
        static const QRegularExpression body(QStringLiteral("</?(?:html|body)[^>]*>|<head>.*?</head>"),
                                             QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
        html.remove(body);
        static const QRegularExpression pagebreak(QStringLiteral("<mbp:pagebreak\\s*/?>"), QRegularExpression::CaseInsensitiveOption);
        for (const QString &part : html.split(pagebreak)) {
            if (part.trimmed().isEmpty())
                continue;
            // Join tiny parts (title pages, one-line breaks) to the previous one.
            if (!m_chapters.isEmpty() && part.size() < 400)
                m_chapters.last() += part;
            else
                m_chapters << part;
        }
    }

    void buildKf8(QString html)
    {
        // kindle:embed:XXXX (base 32, 1-based) -> picture record.
        static const QRegularExpression embed(QStringLiteral("kindle:embed:([0-9A-Va-v]+)(?:\\?[^\"')]*)?"));
        QString out;
        int last = 0;
        auto it = embed.globalMatch(html);
        while (it.hasNext()) {
            const auto m = it.next();
            out += QStringView(html).mid(last, m.capturedStart() - last);
            out += QStringLiteral("dbooks:rec/%1").arg(int(m_firstImage) + m.captured(1).toInt(nullptr, 32) - 1);
            last = m.capturedEnd();
        }
        out += QStringView(html).mid(last);
        html = out;
        static const QRegularExpression flowLinks(QStringLiteral("<link[^>]*kindle:flow[^>]*>"), QRegularExpression::CaseInsensitiveOption);
        html.remove(flowLinks);
        static const QRegularExpression kindleLinks(QStringLiteral("href\\s*=\\s*[\"']kindle:pos:[^\"']*[\"']"), QRegularExpression::CaseInsensitiveOption);
        html.replace(kindleLinks, QStringLiteral("href=\"#\""));
        // Each part starts with its own <html> skeleton, followed by its fragments.
        static const QRegularExpression start(QStringLiteral("<\\?xml[^>]*>|<html\\b"), QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression wrappers(QStringLiteral("</?(?:html|body)\\b[^>]*>|<head\\b.*?</head\\s*>|<\\?xml[^>]*>|<!DOCTYPE[^>]*>"),
                                                 QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
        QList<int> cuts;
        auto si = start.globalMatch(html);
        while (si.hasNext()) {
            const int at = si.next().capturedStart();
            if (cuts.isEmpty() || at - cuts.last() > 64)
                cuts << at;
        }
        if (cuts.isEmpty() || cuts.first() != 0)
            cuts.prepend(0);
        for (int i = 0; i < cuts.size(); ++i) {
            QString part = html.mid(cuts[i], (i + 1 < cuts.size() ? cuts[i + 1] : html.size()) - cuts[i]);
            part.remove(wrappers);
            if (part.trimmed().isEmpty())
                continue;
            if (!m_chapters.isEmpty() && part.size() < 400)
                m_chapters.last() += part;
            else
                m_chapters << part;
        }
    }

    // Entries are the links of the contents page (MOBI 6 drops heading tags).
    void buildTocFromContentsPage()
    {
        const QString start = QStringLiteral("name=\"filepos%1\"").arg(m_tocFilepos);
        int chapter = -1, at = -1;
        for (int i = 0; i < m_chapters.size() && chapter < 0; ++i) {
            at = m_chapters.at(i).indexOf(start);
            if (at >= 0)
                chapter = i;
        }
        if (chapter < 0)
            return;
        static const QRegularExpression link(QStringLiteral("<a\\b[^>]*href=\"#(filepos\\d+)\"[^>]*>(.*?)</a>"),
                                             QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
        QHash<QString, int> anchorChapter;
        static const QRegularExpression name(QStringLiteral("name=\"(filepos\\d+)\""));
        for (int i = 0; i < m_chapters.size(); ++i) {
            auto it = name.globalMatch(m_chapters.at(i));
            while (it.hasNext())
                anchorChapter.insert(it.next().captured(1), i);
        }
        auto it = link.globalMatch(m_chapters.at(chapter), at);
        while (it.hasNext()) {
            const auto m = it.next();
            TocEntry e;
            e.title = plainText(m.captured(2));
            e.anchor = m.captured(1);
            e.chapter = anchorChapter.value(e.anchor, -1);
            if (!e.title.isEmpty() && e.chapter >= 0 && e.anchor != QStringLiteral("filepos%1").arg(m_tocFilepos))
                m_toc << e;
        }
    }

    QByteArray m_file;
    QList<quint32> m_offsets;
    QStringList m_chapters;
    int m_tocFilepos = -1;
    quint32 m_firstImage = 0;
    int m_coverRecord = -1;
};

} // namespace

std::unique_ptr<BookDocument> openMobi(const QString &path, QString *error)
{
    auto doc = std::make_unique<MobiDocument>(path);
    if (!doc->load(error))
        return nullptr;
    return doc;
}

} // namespace DBooks::Formats
