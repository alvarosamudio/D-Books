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

} // namespace DBooks::Formats
