// SPDX-License-Identifier: GPL-3.0-or-later
#include "zipreader.h"

#include <QStringDecoder>

#include <zlib.h>

namespace DBooks {

namespace {

quint16 u16(const uchar *p)
{
    return quint16(p[0] | (p[1] << 8));
}

quint32 u32(const uchar *p)
{
    return quint32(p[0]) | (quint32(p[1]) << 8) | (quint32(p[2]) << 16) | (quint32(p[3]) << 24);
}

quint64 u64(const uchar *p)
{
    return quint64(u32(p)) | (quint64(u32(p + 4)) << 32);
}

} // namespace

ZipReader::ZipReader(const QString &path)
    : m_file(std::make_unique<QFile>(path))
{
    if (!m_file->open(QIODevice::ReadOnly))
        return;
    m_size = m_file->size();
    m_map = m_file->map(0, m_size);
    if (!m_map) {
        m_data = m_file->readAll();
        m_size = m_data.size();
    }
    parse();
}

ZipReader::ZipReader(const QByteArray &data)
    : m_data(data)
    , m_size(data.size())
{
    parse();
}

ZipReader::~ZipReader()
{
    if (m_map && m_file)
        m_file->unmap(m_map);
}

void ZipReader::parse()
{
    const uchar *d = bytes();
    if (m_size < 22)
        return;
    // End of central directory: scan back over a possible comment.
    qint64 eocd = -1;
    for (qint64 i = m_size - 22; i >= qMax<qint64>(0, m_size - 22 - 65535); --i) {
        if (u32(d + i) == 0x06054b50) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
        return;
    quint64 count = u16(d + eocd + 10);
    quint64 cdOffset = u32(d + eocd + 16);
    // ZIP64 end of central directory locator just before the classic record.
    if ((cdOffset == 0xffffffffu || count == 0xffff) && eocd >= 20 && u32(d + eocd - 20) == 0x07064b50) {
        const quint64 z64 = u64(d + eocd - 20 + 8);
        if (z64 + 56 <= quint64(m_size) && u32(d + z64) == 0x06064b50) {
            count = u64(d + z64 + 32);
            cdOffset = u64(d + z64 + 48);
        }
    }
    quint64 pos = cdOffset;
    for (quint64 i = 0; i < count; ++i) {
        if (pos + 46 > quint64(m_size) || u32(d + pos) != 0x02014b50)
            break;
        const quint16 flags = u16(d + pos + 8);
        Entry e;
        e.method = u16(d + pos + 10);
        e.compressedSize = u32(d + pos + 20);
        e.uncompressedSize = u32(d + pos + 24);
        const quint16 nameLen = u16(d + pos + 28);
        const quint16 extraLen = u16(d + pos + 30);
        const quint16 commentLen = u16(d + pos + 32);
        e.localHeaderOffset = u32(d + pos + 42);
        if (pos + 46 + nameLen + extraLen > quint64(m_size))
            break;
        const QByteArray rawName(reinterpret_cast<const char *>(d + pos + 46), nameLen);
        // ZIP64 extended information extra field.
        const uchar *extra = d + pos + 46 + nameLen;
        for (int x = 0; x + 4 <= extraLen;) {
            const quint16 id = u16(extra + x);
            const quint16 size = u16(extra + x + 2);
            if (id == 0x0001) {
                int o = x + 4;
                if (e.uncompressedSize == 0xffffffffu && o + 8 <= x + 4 + size) {
                    e.uncompressedSize = u64(extra + o);
                    o += 8;
                }
                if (e.compressedSize == 0xffffffffu && o + 8 <= x + 4 + size) {
                    e.compressedSize = u64(extra + o);
                    o += 8;
                }
                if (e.localHeaderOffset == 0xffffffffu && o + 8 <= x + 4 + size)
                    e.localHeaderOffset = u64(extra + o);
            }
            x += 4 + size;
        }
        // Bit 11: UTF-8 names; old archives use the DOS code page.
        QString name;
        if (flags & 0x800) {
            name = QString::fromUtf8(rawName);
        } else {
            auto utf8 = QStringDecoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
            name = utf8.decode(rawName);
            if (utf8.hasError())
                name = QString::fromLatin1(rawName);
        }
        pos += 46 + nameLen + extraLen + commentLen;
        if (name.endsWith(QLatin1Char('/')))
            continue;
        if (!m_entries.contains(name))
            m_order << name;
        m_entries.insert(name, e);
        m_folded.insert(name.toLower(), name);
    }
    m_valid = !m_entries.isEmpty();
}

QString ZipReader::find(const QString &name) const
{
    if (m_entries.contains(name))
        return name;
    QString n = name;
    while (n.startsWith(QLatin1String("./")))
        n = n.mid(2);
    if (n.startsWith(QLatin1Char('/')))
        n = n.mid(1);
    if (m_entries.contains(n))
        return n;
    return m_folded.value(n.toLower());
}

qint64 ZipReader::uncompressedSize(const QString &name) const
{
    const auto it = m_entries.constFind(find(name));
    return it == m_entries.constEnd() ? -1 : qint64(it->uncompressedSize);
}

QByteArray ZipReader::read(const QString &name) const
{
    const auto it = m_entries.constFind(find(name));
    if (it == m_entries.constEnd())
        return {};
    const Entry &e = *it;
    const uchar *d = bytes();
    if (e.localHeaderOffset + 30 > quint64(m_size) || u32(d + e.localHeaderOffset) != 0x04034b50)
        return {};
    const quint64 start = e.localHeaderOffset + 30 + u16(d + e.localHeaderOffset + 26) + u16(d + e.localHeaderOffset + 28);
    if (start + e.compressedSize > quint64(m_size))
        return {};
    const char *src = reinterpret_cast<const char *>(d + start);
    if (e.method == 0)
        return QByteArray(src, qsizetype(e.compressedSize));
    if (e.method != 8)
        return {};
    QByteArray out;
    out.resize(qsizetype(e.uncompressedSize));
    z_stream zs{};
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
        return {};
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(src));
    zs.avail_in = uInt(e.compressedSize);
    zs.next_out = reinterpret_cast<Bytef *>(out.data());
    zs.avail_out = uInt(out.size());
    const int r = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    if (r != Z_STREAM_END && r != Z_OK && r != Z_BUF_ERROR)
        return {};
    out.resize(qsizetype(zs.total_out));
    return out;
}

QByteArray ZipReader::readHead(const QString &name, qint64 max) const
{
    const auto it = m_entries.constFind(find(name));
    if (it == m_entries.constEnd())
        return {};
    const Entry &e = *it;
    if (qint64(e.uncompressedSize) <= max)
        return read(name);
    const uchar *d = bytes();
    if (e.localHeaderOffset + 30 > quint64(m_size) || u32(d + e.localHeaderOffset) != 0x04034b50)
        return {};
    const quint64 start = e.localHeaderOffset + 30 + u16(d + e.localHeaderOffset + 26) + u16(d + e.localHeaderOffset + 28);
    if (start + e.compressedSize > quint64(m_size))
        return {};
    const char *src = reinterpret_cast<const char *>(d + start);
    if (e.method == 0)
        return QByteArray(src, qsizetype(max));
    if (e.method != 8)
        return {};
    QByteArray out;
    out.resize(qsizetype(max));
    z_stream zs{};
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
        return {};
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(src));
    zs.avail_in = uInt(e.compressedSize);
    zs.next_out = reinterpret_cast<Bytef *>(out.data());
    zs.avail_out = uInt(out.size());
    inflate(&zs, Z_SYNC_FLUSH); // stops when the output is full
    inflateEnd(&zs);
    out.resize(qsizetype(zs.total_out));
    return out;
}

} // namespace DBooks
