// SPDX-License-Identifier: GPL-3.0-or-later
// Side panel of the reader: table of contents, bookmarks and search results.
#pragma once

#include "bookdocument.h"
#include "library.h"
#include "pageprovider.h"

#include <QWidget>

class QListWidget;
class QStackedWidget;
class QTreeWidget;

namespace Dtk::Widget {
class DButtonBox;
class DSearchEdit;
} // namespace Dtk::Widget

namespace DBooks {

class ReaderPanel : public QWidget
{
    Q_OBJECT
public:
    enum Page { Contents, Bookmarks, Search, Notes };

    explicit ReaderPanel(QWidget *parent = nullptr);

    void setToc(const QList<TocEntry> &toc);
    void setBookmarks(const QList<Bookmark> &bookmarks);
    void setResults(const QString &text, const QList<SearchHit> &hits);
    void setHighlights(const QList<Highlight> &highlights);
    void showPage(Page page);
    Page currentPage() const;
    void focusSearch();
    // Marks the contents entry of the chapter being read.
    void setCurrentChapterTitle(const QString &title);

Q_SIGNALS:
    void tocActivated(const TocEntry &entry);
    void positionActivated(const QString &position);
    void bookmarkRemoved(int index);
    void searchRequested(const QString &text);
    void highlightActivated(int index);
    void highlightRemoved(int index);
    void highlightNoteRequested(int index);
    void exportRequested();

private:
    Dtk::Widget::DButtonBox *m_tabs;
    QStackedWidget *m_stack;
    QTreeWidget *m_toc;
    QListWidget *m_bookmarks;
    QListWidget *m_results;
    QListWidget *m_notes;
    Dtk::Widget::DSearchEdit *m_search;
    QList<TocEntry> m_entries;
    QList<Bookmark> m_marks;
    QList<SearchHit> m_hits;
};

} // namespace DBooks
