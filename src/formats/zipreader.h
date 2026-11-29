// SPDX-License-Identifier: GPL-3.0-or-later
// ZIP reader on top of zlib. The file is memory mapped, so large comic
// archives are not loaded into memory; entries are inflated on demand.
#pragma once

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QStringList>

#include <memory>

namespace DBooks {

class ZipReader
{
public:
    explicit ZipReader(const QString &path);
    explicit ZipReader(const QByteArray &data);
    ~ZipReader();

    bool isValid() const { return m_valid; }
    // Entry names in archive order (directories excluded).
    QStringList fileNames() const { return m_order; }
    bool contains(const QString &name) const { return m_entries.contains(name); }
    // Exact name, or the entry that matches ignoring case and a leading "./".
    QString find(const QString &name) const;
    QByteArray read(const QString &name) const;
    // At most the first max bytes of an entry (cheap even for big entries).
    QByteArray readHead(const QString &name, qint64 max) const;
    qint64 uncompressedSize(const QString &name) const;

private:
    struct Entry {
        quint16 method = 0;
        quint64 compressedSize = 0;
        quint64 uncompressedSize = 0;
        quint64 localHeaderOffset = 0;
    };
    void parse();
    const uchar *bytes() const { return m_map ? m_map : reinterpret_cast<const uchar *>(m_data.constData()); }

    std::unique_ptr<QFile> m_file;
    uchar *m_map = nullptr;
    QByteArray m_data;
    qint64 m_size = 0;
    QHash<QString, Entry> m_entries;
    QHash<QString, QString> m_folded; // lower-case name -> name
    QStringList m_order;
    bool m_valid = false;
};

} // namespace DBooks
