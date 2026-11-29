// SPDX-License-Identifier: GPL-3.0-or-later
#include "archive.h"
#include "zipreader.h"

#include <QCollator>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QProcess>
#include <QStandardPaths>

#include <algorithm>

namespace DBooks {

namespace {

// ---- libarchive, resolved at run time ------------------------------------------

struct LibArchive {
    using New = void *(*)();
    using Support = int (*)(void *);
    using OpenFile = int (*)(void *, const char *, size_t);
    using NextHeader = int (*)(void *, void **);
    using Pathname = const char *(*)(void *);
    using Filetype = unsigned (*)(void *);
    using ReadData = long (*)(void *, void *, size_t);
    using Skip = int (*)(void *);
    using Free = int (*)(void *);

    New readNew = nullptr;
    Support filterAll = nullptr;
    Support formatAll = nullptr;
    OpenFile openFilename = nullptr;
    NextHeader nextHeader = nullptr;
    Pathname pathnameUtf8 = nullptr;
    Pathname pathname = nullptr;
    Filetype filetype = nullptr;
    ReadData readData = nullptr;
    Skip skip = nullptr;
    Free readFree = nullptr;
    bool ok = false;

    static const LibArchive &get()
    {
        static const LibArchive lib = [] {
            LibArchive l;
            static QLibrary so(QStringLiteral("archive"), 13);
            if (!so.load())
                return l;
            l.readNew = reinterpret_cast<New>(so.resolve("archive_read_new"));
            l.filterAll = reinterpret_cast<Support>(so.resolve("archive_read_support_filter_all"));
            l.formatAll = reinterpret_cast<Support>(so.resolve("archive_read_support_format_all"));
            l.openFilename = reinterpret_cast<OpenFile>(so.resolve("archive_read_open_filename"));
            l.nextHeader = reinterpret_cast<NextHeader>(so.resolve("archive_read_next_header"));
            l.pathnameUtf8 = reinterpret_cast<Pathname>(so.resolve("archive_entry_pathname_utf8"));
            l.pathname = reinterpret_cast<Pathname>(so.resolve("archive_entry_pathname"));
            l.filetype = reinterpret_cast<Filetype>(so.resolve("archive_entry_filetype"));
            l.readData = reinterpret_cast<ReadData>(so.resolve("archive_read_data"));
            l.skip = reinterpret_cast<Skip>(so.resolve("archive_read_data_skip"));
            l.readFree = reinterpret_cast<Free>(so.resolve("archive_read_free"));
            l.ok = l.readNew && l.filterAll && l.formatAll && l.openFilename && l.nextHeader && l.pathname
                   && l.filetype && l.readData && l.skip && l.readFree;
            return l;
        }();
        return lib;
    }

    // Walks the archive; visit(name) returns 0 = skip, 1 = read data, 2 = stop.
    // For read entries, data(name, bytes) receives the contents.
    template<typename Visit, typename Data>
    bool walk(const QString &path, Visit visit, Data data) const
    {
        if (!ok)
            return false;
        void *a = readNew();
        filterAll(a);
        formatAll(a);
        if (openFilename(a, QFile::encodeName(path).constData(), 1 << 16) != 0) {
            readFree(a);
            return false;
        }
        void *entry = nullptr;
        int r;
        while ((r = nextHeader(a, &entry)) == 0 || r == -20 /* ARCHIVE_WARN */) {
            if (filetype(entry) != 0100000) { // AE_IFREG
                skip(a);
                continue;
            }
            const char *n = pathnameUtf8 ? pathnameUtf8(entry) : nullptr;
            const QString name = n ? QString::fromUtf8(n) : QFile::decodeName(pathname(entry));
            const int what = visit(name);
            if (what == 2)
                break;
            if (what == 0) {
                skip(a);
                continue;
            }
            QByteArray bytes;
            char buf[1 << 16];
            long got;
            while ((got = readData(a, buf, sizeof buf)) > 0)
                bytes.append(buf, got);
            if (!data(name, bytes))
                break;
        }
        readFree(a);
        return true;
    }
};

// Keeps archive entries inside the target folder ("../" and absolute names).
QString safeRelative(QString name)
{
    name.replace(QLatin1Char('\\'), QLatin1Char('/'));
    QStringList parts;
    for (const QString &p : name.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        if (p == QLatin1String(".") || p == QLatin1String(".."))
            continue;
        parts << p;
    }
    return parts.join(QLatin1Char('/'));
}

class ZipArchive : public Archive
{
public:
    explicit ZipArchive(const QString &path)
        : m_zip(path)
        , m_path(path)
    {
    }
    bool isValid() const { return m_zip.isValid(); }
    QStringList fileNames() const override { return m_zip.fileNames(); }
    QByteArray read(const QString &name) override { return m_zip.read(name); }
    QByteArray readHead(const QString &name, qint64 max) override { return m_zip.readHead(name, max); }
    QString unpackedFolder() override
    {
        const QString dir = archiveCacheFolder(m_path);
        if (QFile::exists(dir + QStringLiteral("/.complete")))
            return dir;
        for (const QString &n : m_zip.fileNames()) {
            const QString rel = safeRelative(n);
            if (rel.isEmpty())
                continue;
            const QString target = dir + QLatin1Char('/') + rel;
            QDir().mkpath(QFileInfo(target).absolutePath());
            QFile f(target);
            if (f.open(QIODevice::WriteOnly))
                f.write(m_zip.read(n));
        }
        QFile(dir + QStringLiteral("/.complete")).open(QIODevice::WriteOnly);
        return dir;
    }

private:
    ZipReader m_zip;
    QString m_path;
};

// Any other archive: names listed from libarchive, contents unpacked into
// the cache on the first read that is not served by a single streaming pass.
class UnpackedArchive : public Archive
{
public:
    explicit UnpackedArchive(const QString &path)
        : m_path(path)
    {
        const LibArchive &lib = LibArchive::get();
        if (lib.ok) {
            lib.walk(
                path, [this](const QString &n) {
                    const QString rel = safeRelative(n);
                    if (!rel.isEmpty())
                        m_names << rel;
                    return 0;
                },
                [](const QString &, const QByteArray &) { return true; });
        } else if (!unpackedFolder().isEmpty()) {
            QDirIterator it(m_dir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString rel = QDir(m_dir).relativeFilePath(it.next());
                if (rel != QLatin1String(".complete"))
                    m_names << rel;
            }
        }
    }

    QStringList fileNames() const override { return m_names; }

    QByteArray readHead(const QString &name, qint64 max) override
    {
        if (unpackedFolder().isEmpty())
            return {};
        QFile f(m_dir + QLatin1Char('/') + safeRelative(name));
        return f.open(QIODevice::ReadOnly) ? f.read(max) : QByteArray();
    }

    QByteArray read(const QString &name) override
    {
        const QString rel = safeRelative(name);
        if (m_dir.isEmpty() && !m_firstReadDone) {
            // The first request (usually the cover) streams just that entry.
            m_firstReadDone = true;
            QByteArray found;
            if (LibArchive::get().walk(
                    m_path, [&rel](const QString &n) { return safeRelative(n) == rel ? 1 : 0; },
                    [&found](const QString &, const QByteArray &b) {
                        found = b;
                        return false;
                    })
                && !found.isEmpty())
                return found;
        }
        if (unpackedFolder().isEmpty())
            return {};
        QFile f(m_dir + QLatin1Char('/') + rel);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    QString unpackedFolder() override
    {
        if (!m_dir.isEmpty())
            return m_dir;
        const QString dir = archiveCacheFolder(m_path);
        if (!QFile::exists(dir + QStringLiteral("/.complete"))) {
            if (!unpackArchive(m_path, dir))
                return {};
            QFile(dir + QStringLiteral("/.complete")).open(QIODevice::WriteOnly);
        }
        m_dir = dir;
        return m_dir;
    }

private:
    QString m_path;
    QString m_dir;
    QStringList m_names;
    bool m_firstReadDone = false;
};

} // namespace

std::unique_ptr<Archive> Archive::open(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return nullptr;
    }
    const QByteArray magic = f.read(4);
    f.close();
    if (magic.startsWith("PK")) {
        auto zip = std::make_unique<ZipArchive>(path);
        if (zip->isValid())
            return zip;
    }
    auto other = std::make_unique<UnpackedArchive>(path);
    if (other->fileNames().isEmpty()) {
        if (error)
            *error = QObject::tr("The archive could not be read. Install libarchive or the 7z tool to open it.");
        return nullptr;
    }
    return other;
}

bool unpackArchive(const QString &path, const QString &dir, QString *error)
{
    QDir().mkpath(dir);
    const LibArchive &lib = LibArchive::get();
    if (lib.ok) {
        int written = 0;
        lib.walk(
            path, [](const QString &n) { return safeRelative(n).isEmpty() ? 0 : 1; },
            [&](const QString &n, const QByteArray &bytes) {
                const QString target = dir + QLatin1Char('/') + safeRelative(n);
                QDir().mkpath(QFileInfo(target).absolutePath());
                QFile out(target);
                if (out.open(QIODevice::WriteOnly)) {
                    out.write(bytes);
                    ++written;
                }
                return true;
            });
        if (written > 0)
            return true;
    }
    // Command line tools as a fallback (7z also reads CHM).
    const QList<QPair<QString, QStringList>> tools{
        {QStringLiteral("7z"), {QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-o") + dir, path}},
        {QStringLiteral("unar"), {QStringLiteral("-q"), QStringLiteral("-f"), QStringLiteral("-D"), QStringLiteral("-o"), dir, path}},
        {QStringLiteral("unrar"), {QStringLiteral("x"), QStringLiteral("-o+"), QStringLiteral("-inul"), path, dir + QLatin1Char('/')}},
    };
    for (const auto &tool : tools) {
        const QString exe = QStandardPaths::findExecutable(tool.first);
        if (exe.isEmpty())
            continue;
        QProcess p;
        p.start(exe, tool.second);
        if (p.waitForFinished(120000) && p.exitCode() == 0 && !QDir(dir).isEmpty())
            return true;
    }
    if (error)
        *error = QObject::tr("No tool to unpack this archive was found.");
    return false;
}

QString archiveCacheFolder(const QString &path)
{
    const QFileInfo fi(path);
    const QByteArray key = (fi.absoluteFilePath() + QString::number(fi.size())
                            + QString::number(fi.lastModified().toSecsSinceEpoch())).toUtf8();
    const QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/unpacked");
    const QString dir = base + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex());
    if (!QFileInfo::exists(dir)) {
        // Keep the six most recently used unpacked books.
        QFileInfoList old = QDir(base).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
        for (int i = 5; i < old.size(); ++i)
            QDir(old.at(i).absoluteFilePath()).removeRecursively();
    }
    QDir().mkpath(dir);
    return dir;
}

void naturalSort(QStringList &names)
{
    QCollator c;
    c.setNumericMode(true);
    c.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(names.begin(), names.end(), [&c](const QString &a, const QString &b) { return c.compare(a, b) < 0; });
}

} // namespace DBooks
