// SPDX-License-Identifier: GPL-3.0-or-later
// The book collection: an index of every book (metadata, cover, reading
// position, bookmarks, collections) kept as JSON in the data folder, and
// the import of files, which runs in the background.
#pragma once

#include <QColor>
#include <QDateTime>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QStringList>
#include <QTimer>

namespace DBooks {

class BookDocument;

struct Bookmark {
    QString position;
    QString label;
    double progress = 0;
    QDateTime created;
};

// Marked text in a reflowable book: character range of one chapter.
struct Highlight {
    int chapter = 0;
    int from = 0;
    int to = 0;
    QString color; // "yellow", "green", "blue" or "pink"
    QString note;
    QString text;
    QDateTime created;
};

struct Book {
    QString id;
    QString path;
    QString format;
    QString hash;
    QString title;
    QStringList authors;
    QString publisher;
    QString language;
    QString description;
    QString series;
    double seriesIndex = 0;
    QStringList subjects;
    QString date;
    QDateTime added;
    QDateTime lastOpened;
    double progress = 0;  // 0..1
    QString position;     // reader location ("c:chapter:offset" or "p:page")
    bool finished = false;
    bool favorite = false;
    QStringList collections;
    QList<Bookmark> bookmarks;
    QList<Highlight> highlights;
    QColor color;         // main colour of the cover (spines, placeholders)
    bool hasCover = false;
    // The cover was chosen by the user (picture or drawn binding): the
    // book's own first page then stays inside as a page.
    bool customCover = false;
    int pages = 0;        // fixed-layout page count, or chapters for others
    qint64 size = 0;
    // Physical feel on the shelf: height of the book and its length in
    // printed pages (estimated from the text for reflowable books).
    double heightCm = 0;
    int length = 0;
    qint64 readSeconds = 0; // time spent reading
    int pagesTurned = 0;    // pages read, for the reading pace

    QString authorText() const { return authors.join(QStringLiteral(", ")); }
    bool isNew() const { return !lastOpened.isValid(); }
    bool isReading() const { return lastOpened.isValid() && !finished; }
};

class Library : public QObject
{
    Q_OBJECT
public:
    static Library *instance();

    const QList<Book> &books() const { return m_books; }
    const Book *find(const QString &id) const;
    void update(const Book &book);
    // Removes from the library; deleteFile also deletes copies inside the library folder.
    void remove(const QStringList &ids, bool deleteFile);

    QStringList collections() const { return m_collections; }
    void addCollection(const QString &name);
    void removeCollection(const QString &name);
    void renameCollection(const QString &from, const QString &to);

    QString coverPath(const QString &id) const;
    QImage cover(const QString &id) const;
    void setCover(const QString &id, const QImage &image);

    // Imports files (folders are scanned); duplicates are skipped.
    void importPaths(const QStringList &paths);
    bool isImporting() const { return m_watcher.isRunning(); }
    // Books put into the library folder by hand (not in the index yet);
    // returns how many are being added.
    int syncLibraryFolder();
    // The running import was started by syncLibraryFolder().
    bool isQuietImport() const { return m_quiet; }
    // Measures books imported before heights and lengths were kept.
    void measureMissing();
    // Height and length of an open book.
    static void measure(BookDocument *doc, Book &book);
    // Whether imported books are copied into the library folder.
    static bool copiesIntoLibrary();
    static void setCopiesIntoLibrary(bool copy);

    void save();

Q_SIGNALS:
    void changed();
    void bookChanged(const QString &id);
    void importStarted(int total);
    void importProgress(int done, int total);
    void importFinished(int added, int duplicates, const QStringList &failures);

private:
    Library();
    void load();
    void scheduleSave();

    struct ImportResult {
        Book book;
        QImage cover;
        QString error;
        bool duplicate = false;
        bool copied = false;
    };
    static ImportResult importOne(const QString &path, const QSet<QString> &knownHashes, const QString &libraryDir, bool copy);

    QList<Book> m_books;
    QStringList m_collections;
    QTimer m_saveTimer;
    QFutureWatcher<ImportResult> m_watcher;
    QFutureWatcher<Book> m_measurer;
    int m_importAdded = 0;
    int m_importDuplicates = 0;
    QStringList m_importFailures;
    QStringList m_pending;
    bool m_quiet = false;
    bool m_nextQuiet = false;
};

// "2 h 15 min", "40 min" or "less than a minute".
QString durationText(qint64 seconds);

// Stable hash of a file (size + first and last 256 KiB) to spot duplicates.
QString fileHash(const QString &path);

} // namespace DBooks
