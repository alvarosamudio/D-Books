// SPDX-License-Identifier: GPL-3.0-or-later
#include "library.h"
#include "application.h"
#include "bookdocument.h"
#include "covers.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QUuid>
#include <QtConcurrent>

namespace DBooks {

namespace {

QString indexPath()
{
    return dataDirectory() + QStringLiteral("/library.json");
}

QJsonObject toJson(const Book &b)
{
    QJsonObject o;
    o[QStringLiteral("id")] = b.id;
    o[QStringLiteral("path")] = b.path;
    o[QStringLiteral("format")] = b.format;
    o[QStringLiteral("hash")] = b.hash;
    o[QStringLiteral("title")] = b.title;
    o[QStringLiteral("authors")] = QJsonArray::fromStringList(b.authors);
    o[QStringLiteral("publisher")] = b.publisher;
    o[QStringLiteral("language")] = b.language;
    o[QStringLiteral("description")] = b.description;
    o[QStringLiteral("series")] = b.series;
    o[QStringLiteral("seriesIndex")] = b.seriesIndex;
    o[QStringLiteral("subjects")] = QJsonArray::fromStringList(b.subjects);
    o[QStringLiteral("date")] = b.date;
    o[QStringLiteral("added")] = b.added.toString(Qt::ISODate);
    if (b.lastOpened.isValid())
        o[QStringLiteral("lastOpened")] = b.lastOpened.toString(Qt::ISODate);
    o[QStringLiteral("progress")] = b.progress;
    o[QStringLiteral("position")] = b.position;
    o[QStringLiteral("finished")] = b.finished;
    o[QStringLiteral("favorite")] = b.favorite;
    o[QStringLiteral("collections")] = QJsonArray::fromStringList(b.collections);
    QJsonArray marks;
    for (const Bookmark &m : b.bookmarks) {
        QJsonObject mo;
        mo[QStringLiteral("position")] = m.position;
        mo[QStringLiteral("label")] = m.label;
        mo[QStringLiteral("progress")] = m.progress;
        mo[QStringLiteral("created")] = m.created.toString(Qt::ISODate);
        marks << mo;
    }
    o[QStringLiteral("bookmarks")] = marks;
    QJsonArray highlights;
    for (const Highlight &h : b.highlights) {
        QJsonObject ho;
        ho[QStringLiteral("chapter")] = h.chapter;
        ho[QStringLiteral("from")] = h.from;
        ho[QStringLiteral("to")] = h.to;
        ho[QStringLiteral("color")] = h.color;
        ho[QStringLiteral("note")] = h.note;
        ho[QStringLiteral("text")] = h.text;
        ho[QStringLiteral("created")] = h.created.toString(Qt::ISODate);
        highlights << ho;
    }
    o[QStringLiteral("highlights")] = highlights;
    o[QStringLiteral("color")] = b.color.isValid() ? b.color.name() : QString();
    o[QStringLiteral("hasCover")] = b.hasCover;
    o[QStringLiteral("customCover")] = b.customCover;
    o[QStringLiteral("pages")] = b.pages;
    o[QStringLiteral("size")] = double(b.size);
    o[QStringLiteral("readSeconds")] = double(b.readSeconds);
    o[QStringLiteral("heightCm")] = b.heightCm;
    o[QStringLiteral("length")] = b.length;
    o[QStringLiteral("pagesTurned")] = b.pagesTurned;
    return o;
}

QStringList strings(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &x : v.toArray())
        out << x.toString();
    return out;
}

Book fromJson(const QJsonObject &o)
{
    Book b;
    b.id = o.value(QStringLiteral("id")).toString();
    b.path = o.value(QStringLiteral("path")).toString();
    b.format = o.value(QStringLiteral("format")).toString();
    b.hash = o.value(QStringLiteral("hash")).toString();
    b.title = o.value(QStringLiteral("title")).toString();
    b.authors = strings(o.value(QStringLiteral("authors")));
    b.publisher = o.value(QStringLiteral("publisher")).toString();
    b.language = o.value(QStringLiteral("language")).toString();
    b.description = o.value(QStringLiteral("description")).toString();
    b.series = o.value(QStringLiteral("series")).toString();
    b.seriesIndex = o.value(QStringLiteral("seriesIndex")).toDouble();
    b.subjects = strings(o.value(QStringLiteral("subjects")));
    b.date = o.value(QStringLiteral("date")).toString();
    b.added = QDateTime::fromString(o.value(QStringLiteral("added")).toString(), Qt::ISODate);
    b.lastOpened = QDateTime::fromString(o.value(QStringLiteral("lastOpened")).toString(), Qt::ISODate);
    b.progress = o.value(QStringLiteral("progress")).toDouble();
    b.position = o.value(QStringLiteral("position")).toString();
    b.finished = o.value(QStringLiteral("finished")).toBool();
    b.favorite = o.value(QStringLiteral("favorite")).toBool();
    b.collections = strings(o.value(QStringLiteral("collections")));
    for (const QJsonValue &v : o.value(QStringLiteral("bookmarks")).toArray()) {
        const QJsonObject mo = v.toObject();
        Bookmark m;
        m.position = mo.value(QStringLiteral("position")).toString();
        m.label = mo.value(QStringLiteral("label")).toString();
        m.progress = mo.value(QStringLiteral("progress")).toDouble();
        m.created = QDateTime::fromString(mo.value(QStringLiteral("created")).toString(), Qt::ISODate);
        b.bookmarks << m;
    }
    for (const QJsonValue &v : o.value(QStringLiteral("highlights")).toArray()) {
        const QJsonObject ho = v.toObject();
        Highlight h;
        h.chapter = ho.value(QStringLiteral("chapter")).toInt();
        h.from = ho.value(QStringLiteral("from")).toInt();
        h.to = ho.value(QStringLiteral("to")).toInt();
        h.color = ho.value(QStringLiteral("color")).toString();
        h.note = ho.value(QStringLiteral("note")).toString();
        h.text = ho.value(QStringLiteral("text")).toString();
        h.created = QDateTime::fromString(ho.value(QStringLiteral("created")).toString(), Qt::ISODate);
        b.highlights << h;
    }
    b.color = QColor(o.value(QStringLiteral("color")).toString());
    b.hasCover = o.value(QStringLiteral("hasCover")).toBool();
    b.customCover = o.value(QStringLiteral("customCover")).toBool();
    b.pages = o.value(QStringLiteral("pages")).toInt();
    b.size = qint64(o.value(QStringLiteral("size")).toDouble());
    b.readSeconds = qint64(o.value(QStringLiteral("readSeconds")).toDouble());
    b.heightCm = o.value(QStringLiteral("heightCm")).toDouble();
    b.length = o.value(QStringLiteral("length")).toInt();
    b.pagesTurned = o.value(QStringLiteral("pagesTurned")).toInt();
    return b;
}

QString safeFileName(QString s)
{
    static const QRegularExpression bad(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]"));
    s.replace(bad, QStringLiteral(" "));
    s = s.simplified();
    if (s.size() > 120)
        s.truncate(120);
    return s.isEmpty() ? QStringLiteral("book") : s;
}

} // namespace

QString durationText(qint64 seconds)
{
    const qint64 minutes = (seconds + 30) / 60;
    if (minutes < 1)
        return QCoreApplication::translate("DBooks::Library", "less than a minute");
    if (minutes < 60)
        return QCoreApplication::translate("DBooks::Library", "%1 min").arg(minutes);
    return QCoreApplication::translate("DBooks::Library", "%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

QString fileHash(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash h(QCryptographicHash::Sha1);
    const qint64 size = f.size();
    h.addData(QByteArray::number(size));
    h.addData(f.read(256 * 1024));
    if (size > 512 * 1024) {
        f.seek(size - 256 * 1024);
        h.addData(f.read(256 * 1024));
    }
    return QString::fromLatin1(h.result().toHex());
}

Library *Library::instance()
{
    static Library *lib = new Library;
    return lib;
}

Library::Library()
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(600);
    connect(&m_saveTimer, &QTimer::timeout, this, &Library::save);
    connect(qApp, &QCoreApplication::aboutToQuit, this, &Library::save);
    connect(&m_watcher, &QFutureWatcher<ImportResult>::resultReadyAt, this, [this](int i) {
        const ImportResult r = m_watcher.resultAt(i);
        bool sameContent = false;
        for (const Book &b : std::as_const(m_books))
            sameContent = sameContent || (!r.book.hash.isEmpty() && b.hash == r.book.hash);
        if (sameContent && r.copied)
            QFile::remove(r.book.path);
        if (r.duplicate || sameContent) {
            ++m_importDuplicates;
        } else if (!r.error.isEmpty()) {
            m_importFailures << r.error;
        } else {
            m_books << r.book;
            if (!r.cover.isNull())
                r.cover.save(coverPath(r.book.id), "PNG");
            ++m_importAdded;
            scheduleSave();
            Q_EMIT changed();
        }
    });
    connect(&m_watcher, &QFutureWatcher<ImportResult>::progressValueChanged, this,
            [this](int v) { Q_EMIT importProgress(v, m_watcher.progressMaximum()); });
    connect(&m_watcher, &QFutureWatcher<ImportResult>::finished, this, [this] {
        Q_EMIT importFinished(m_importAdded, m_importDuplicates, m_importFailures);
        save();
        if (!m_pending.isEmpty()) {
            const QStringList next = m_pending;
            m_pending.clear();
            importPaths(next);
        }
    });
    load();
}

void Library::load()
{
    QFile f(indexPath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    for (const QJsonValue &v : root.value(QStringLiteral("books")).toArray()) {
        Book b = fromJson(v.toObject());
        if (!b.id.isEmpty())
            m_books << b;
    }
    m_collections = strings(root.value(QStringLiteral("collections")));
}

void Library::save()
{
    m_saveTimer.stop();
    QJsonArray arr;
    for (const Book &b : std::as_const(m_books))
        arr << toJson(b);
    QJsonObject root;
    root[QStringLiteral("version")] = 1;
    root[QStringLiteral("books")] = arr;
    root[QStringLiteral("collections")] = QJsonArray::fromStringList(m_collections);
    QSaveFile f(indexPath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        f.commit();
    }
}

void Library::scheduleSave()
{
    m_saveTimer.start();
}

const Book *Library::find(const QString &id) const
{
    for (const Book &b : m_books)
        if (b.id == id)
            return &b;
    return nullptr;
}

void Library::update(const Book &book)
{
    for (Book &b : m_books) {
        if (b.id == book.id) {
            b = book;
            scheduleSave();
            Q_EMIT bookChanged(book.id);
            return;
        }
    }
}

void Library::remove(const QStringList &ids, bool deleteFile)
{
    const QString libDir = QDir(libraryDirectory()).canonicalPath();
    for (int i = m_books.size() - 1; i >= 0; --i) {
        if (!ids.contains(m_books.at(i).id))
            continue;
        const Book &b = m_books.at(i);
        // Only files inside the library folder are ever deleted.
        if (deleteFile && QFileInfo(b.path).canonicalFilePath().startsWith(libDir + QLatin1Char('/')))
            QFile::remove(b.path);
        QFile::remove(coverPath(b.id));
        m_books.removeAt(i);
    }
    scheduleSave();
    Q_EMIT changed();
}

void Library::addCollection(const QString &name)
{
    if (name.trimmed().isEmpty() || m_collections.contains(name.trimmed()))
        return;
    m_collections << name.trimmed();
    scheduleSave();
    Q_EMIT changed();
}

void Library::removeCollection(const QString &name)
{
    m_collections.removeAll(name);
    for (Book &b : m_books)
        b.collections.removeAll(name);
    scheduleSave();
    Q_EMIT changed();
}

void Library::renameCollection(const QString &from, const QString &to)
{
    const QString t = to.trimmed();
    if (t.isEmpty() || m_collections.contains(t))
        return;
    m_collections.replaceInStrings(QRegularExpression(QStringLiteral("^") + QRegularExpression::escape(from) + QStringLiteral("$")), t);
    for (Book &b : m_books)
        for (QString &c : b.collections)
            if (c == from)
                c = t;
    scheduleSave();
    Q_EMIT changed();
}

QString Library::coverPath(const QString &id) const
{
    const QString dir = dataDirectory() + QStringLiteral("/covers");
    QDir().mkpath(dir);
    return dir + QLatin1Char('/') + id + QStringLiteral(".png");
}

QImage Library::cover(const QString &id) const
{
    return QImage(coverPath(id));
}

void Library::setCover(const QString &id, const QImage &image)
{
    for (Book &b : m_books) {
        if (b.id != id)
            continue;
        if (image.isNull()) {
            QFile::remove(coverPath(id));
            b.hasCover = false;
        } else {
            const QImage scaled = image.height() > 900 ? image.scaledToHeight(900, Qt::SmoothTransformation) : image;
            scaled.save(coverPath(id), "PNG");
            b.hasCover = true;
            b.color = Covers::dominantColor(scaled);
        }
        scheduleSave();
        Q_EMIT bookChanged(id);
        return;
    }
}

bool Library::copiesIntoLibrary()
{
    return QSettings().value(QStringLiteral("library/copy"), true).toBool();
}

void Library::setCopiesIntoLibrary(bool copy)
{
    QSettings().setValue(QStringLiteral("library/copy"), copy);
}

Library::ImportResult Library::importOne(const QString &path, const QSet<QString> &knownHashes, const QString &libraryDir, bool copy)
{
    ImportResult r;
    const QFileInfo fi(path);
    const QString hash = fileHash(path);
    if (hash.isEmpty()) {
        r.error = QStringLiteral("%1: %2").arg(fi.fileName(), tr("the file cannot be read"));
        return r;
    }
    if (knownHashes.contains(hash)) {
        r.duplicate = true;
        return r;
    }
    QString why;
    auto doc = BookDocument::open(path, &why);
    if (!doc) {
        r.error = QStringLiteral("%1: %2").arg(fi.fileName(), why);
        return r;
    }
    const BookMeta &m = doc->metadata();
    Book &b = r.book;
    b.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    b.hash = hash;
    b.format = BookDocument::formatLabel(path);
    b.title = m.title;
    b.authors = m.authors;
    b.publisher = m.publisher;
    b.language = m.language;
    b.description = m.description;
    b.series = m.series;
    b.seriesIndex = m.seriesIndex;
    b.subjects = m.subjects;
    b.date = m.date;
    b.added = QDateTime::currentDateTime();
    b.size = fi.size();
    b.pages = doc->layout() == BookDocument::Layout::Fixed ? doc->pageCount() : doc->chapterCount();
    measure(doc.get(), b);
    QImage cover = doc->cover();
    if (!cover.isNull()) {
        if (cover.height() > 900)
            cover = cover.scaledToHeight(900, Qt::SmoothTransformation);
        r.cover = cover.convertToFormat(QImage::Format_ARGB32);
        b.hasCover = true;
        b.color = Covers::dominantColor(r.cover);
    } else {
        b.color = Covers::colorFor(b.title + b.authorText());
    }
    doc.reset();
    b.path = fi.absoluteFilePath();
    const QString canonicalLib = QDir(libraryDir).canonicalPath();
    if (copy && !fi.canonicalFilePath().startsWith(canonicalLib + QLatin1Char('/'))) {
        // "Author - Title.ext", numbered when the name is taken.
        QString base = safeFileName(b.authors.isEmpty() ? b.title : b.authors.first() + QStringLiteral(" - ") + b.title);
        const QString suffix = fi.fileName().toLower().endsWith(QLatin1String(".fb2.zip")) ? QStringLiteral("fb2.zip") : fi.suffix();
        QString target = QStringLiteral("%1/%2.%3").arg(libraryDir, base, suffix);
        // An identical copy left by an interrupted import is used again.
        bool reuse = false;
        for (int n = 2; QFile::exists(target); ++n) {
            if (fileHash(target) == hash) {
                reuse = true;
                break;
            }
            target = QStringLiteral("%1/%2 (%3).%4").arg(libraryDir, base).arg(n).arg(suffix);
        }
        if (reuse) {
            b.path = target;
        } else if (QFile::copy(path, target)) {
            b.path = target;
            r.copied = true;
        }
    }
    return r;
}

int Library::syncLibraryFolder()
{
    QSet<QString> known;
    for (const Book &b : std::as_const(m_books))
        known.insert(QFileInfo(b.path).canonicalFilePath());
    QStringList fresh;
    QDirIterator it(libraryDirectory(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString f = it.next();
        if (BookDocument::isSupported(f) && !known.contains(QFileInfo(f).canonicalFilePath()))
            fresh << f;
    }
    if (fresh.isEmpty() || m_watcher.isRunning())
        return 0;
    m_nextQuiet = true;
    importPaths(fresh);
    return fresh.size();
}

void Library::measure(BookDocument *doc, Book &b)
{
    if (doc->layout() == BookDocument::Layout::Fixed) {
        b.length = qMax(1, doc->pageCount());
        if (b.format.startsWith(QLatin1String("CB"))) {
            b.heightCm = 26; // comic books; their pictures carry no physical size
        } else {
            const QSizeF pt = doc->pageSize(qMin(1, doc->pageCount() - 1));
            b.heightCm = qBound(12.0, pt.height() / 72.0 * 2.54, 34.0);
        }
        return;
    }
    // About 1800 characters make a printed page of a novel.
    static const QRegularExpression tags(QStringLiteral("<[^>]*>|&[#\\w]+;"));
    qint64 chars = 0;
    for (int i = 0; i < doc->chapterCount(); ++i) {
        QString text = doc->chapterHtml(i);
        text.remove(tags);
        chars += text.simplified().size();
    }
    b.length = int(qMax<qint64>(1, chars / 1800));
    // Novels and essays vary between pocket and large hardcover editions.
    quint32 h = 2166136261u;
    for (const QChar c : b.title)
        h = (h ^ c.unicode()) * 16777619u;
    const double thick = qBound(0.0, (b.length - 150) / 900.0, 1.0);
    b.heightCm = 17.5 + (h % 50) / 10.0 + thick * 2.5; // 17.5 - 24.5 cm, longer books larger
}

void Library::measureMissing()
{
    QList<Book> todo;
    for (const Book &b : std::as_const(m_books))
        if (b.length <= 0 || b.heightCm <= 0)
            todo << b;
    if (todo.isEmpty() || m_measurer.isRunning())
        return;
    connect(&m_measurer, &QFutureWatcher<Book>::resultReadyAt, this, [this](int i) {
        const Book measured = m_measurer.resultAt(i);
        for (Book &b : m_books)
            if (b.id == measured.id && measured.length > 0) {
                b.length = measured.length;
                b.heightCm = measured.heightCm;
                scheduleSave();
                Q_EMIT bookChanged(b.id);
            }
    }, Qt::UniqueConnection);
    m_measurer.setFuture(QtConcurrent::mapped(todo, [](Book b) {
        auto doc = BookDocument::open(b.path);
        if (doc)
            measure(doc.get(), b);
        return b;
    }));
}

void Library::importPaths(const QStringList &paths)
{
    if (m_watcher.isRunning()) {
        m_pending << paths;
        return;
    }
    m_quiet = m_nextQuiet;
    m_nextQuiet = false;
    QStringList files;
    for (const QString &p : paths) {
        const QFileInfo fi(p);
        if (fi.isDir()) {
            QDirIterator it(fi.absoluteFilePath(), QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString f = it.next();
                if (BookDocument::isSupported(f))
                    files << f;
            }
        } else if (fi.isFile()) {
            files << fi.absoluteFilePath();
        }
    }
    if (files.isEmpty()) {
        Q_EMIT importFinished(0, 0, {});
        return;
    }
    QSet<QString> known;
    for (const Book &b : std::as_const(m_books))
        known.insert(b.hash);
    // Two copies of one file in the same import are duplicates too.
    QStringList unique;
    QSet<QString> seen;
    for (const QString &f : std::as_const(files)) {
        const QString canonical = QFileInfo(f).canonicalFilePath();
        if (!seen.contains(canonical)) {
            seen.insert(canonical);
            unique << f;
        }
    }
    m_importAdded = 0;
    m_importDuplicates = 0;
    m_importFailures.clear();
    const QString dir = libraryDirectory();
    const bool copy = copiesIntoLibrary();
    Q_EMIT importStarted(unique.size());
    m_watcher.setFuture(QtConcurrent::mapped(unique, [known, dir, copy](const QString &f) {
        return importOne(f, known, dir, copy);
    }));
}

} // namespace DBooks
