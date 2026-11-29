// SPDX-License-Identifier: GPL-3.0-or-later
// Read access to the archives books come in: ZIP natively; RAR, 7z and TAR
// through the system libarchive (loaded at run time) or, without it, the
// 7z / unar / unrar commands. Non-ZIP archives are unpacked once into the
// cache so random access to pages stays fast.
#pragma once

#include <QByteArray>
#include <QStringList>

#include <memory>

namespace DBooks {

class Archive
{
public:
    virtual ~Archive() = default;
    static std::unique_ptr<Archive> open(const QString &path, QString *error = nullptr);

    virtual QStringList fileNames() const = 0;
    virtual QByteArray read(const QString &name) = 0;
    // The beginning of an entry (picture headers), cheaper than read().
    virtual QByteArray readHead(const QString &name, qint64 max) { return read(name).left(qsizetype(max)); }
    // Unpacks every entry into a cache folder (no-op for ZIP); returns it or
    // an empty string. Formats made of loose files (CHM) need a folder.
    virtual QString unpackedFolder() { return {}; }
};

// Unpacks any archive the system can read into dir (libarchive or tools).
bool unpackArchive(const QString &path, const QString &dir, QString *error = nullptr);
// Cache folder reserved for one file (by path, size and date); old ones are pruned.
QString archiveCacheFolder(const QString &path);
// Sorts names like a person would: "page2" before "page10".
void naturalSort(QStringList &names);

} // namespace DBooks
