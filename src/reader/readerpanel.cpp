// SPDX-License-Identifier: GPL-3.0-or-later
#include "readerpanel.h"
#include "application.h"

#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <DButtonBox>
#include <DGuiApplicationHelper>
#include <DSearchEdit>

DWIDGET_USE_NAMESPACE
DGUI_USE_NAMESPACE

namespace DBooks {

ReaderPanel::ReaderPanel(QWidget *parent)
    : QWidget(parent)
    , m_tabs(new DButtonBox(this))
    , m_stack(new QStackedWidget(this))
    , m_toc(new QTreeWidget(this))
    , m_bookmarks(new QListWidget(this))
    , m_results(new QListWidget(this))
    , m_notes(new QListWidget(this))
    , m_search(new DSearchEdit(this))
{
    setFixedWidth(280);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    auto *contents = new DButtonBoxButton(themeIcon(QStringLiteral("contents")), QString(), m_tabs);
    contents->setToolTip(tr("Contents"));
    auto *marks = new DButtonBoxButton(themeIcon(QStringLiteral("bookmarks")), QString(), m_tabs);
    marks->setToolTip(tr("Bookmarks"));
    auto *find = new DButtonBoxButton(themeIcon(QStringLiteral("search")), QString(), m_tabs);
    find->setToolTip(tr("Search"));
    auto *notes = new DButtonBoxButton(themeIcon(QStringLiteral("highlighter")), QString(), m_tabs);
    notes->setToolTip(tr("Highlights and notes"));
    m_tabs->setButtonList({contents, marks, find, notes}, true);
    for (DButtonBoxButton *b : {contents, marks, find, notes})
        b->setIconSize(QSize(18, 18));
    contents->setChecked(true);
    layout->addWidget(m_tabs);
    layout->addWidget(m_stack, 1);

    m_toc->setHeaderHidden(true);
    m_toc->setFrameShape(QFrame::NoFrame);
    m_toc->setIndentation(14);
    m_toc->setUniformRowHeights(true);
    m_toc->setAccessibleName(tr("Contents"));
    m_stack->addWidget(m_toc);

    m_bookmarks->setFrameShape(QFrame::NoFrame);
    m_bookmarks->setWordWrap(true);
    m_bookmarks->setContextMenuPolicy(Qt::CustomContextMenu);
    m_bookmarks->setAccessibleName(tr("Bookmarks"));
    m_stack->addWidget(m_bookmarks);

    auto *searchPage = new QWidget(this);
    auto *sl = new QVBoxLayout(searchPage);
    sl->setContentsMargins(0, 0, 0, 0);
    m_search->setPlaceHolder(tr("Search in the book"));
    sl->addWidget(m_search);
    m_results->setFrameShape(QFrame::NoFrame);
    m_results->setWordWrap(true);
    m_results->setAccessibleName(tr("Search results"));
    sl->addWidget(m_results, 1);
    m_stack->addWidget(searchPage);

    auto *notesPage = new QWidget(this);
    auto *nl = new QVBoxLayout(notesPage);
    nl->setContentsMargins(0, 0, 0, 0);
    m_notes->setFrameShape(QFrame::NoFrame);
    m_notes->setWordWrap(true);
    m_notes->setContextMenuPolicy(Qt::CustomContextMenu);
    m_notes->setAccessibleName(tr("Highlights and notes"));
    nl->addWidget(m_notes, 1);
    auto *exportButton = new QPushButton(themeIcon(QStringLiteral("note")), tr("Export notes…"), notesPage);
    nl->addWidget(exportButton);
    m_stack->addWidget(notesPage);
    connect(exportButton, &QPushButton::clicked, this, &ReaderPanel::exportRequested);
    connect(m_notes, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const int i = item->data(Qt::UserRole).toInt();
        if (i >= 0)
            Q_EMIT highlightActivated(i);
    });
    connect(m_notes, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_notes->itemAt(pos);
        if (!item || item->data(Qt::UserRole).toInt() < 0)
            return;
        const int i = item->data(Qt::UserRole).toInt();
        QMenu menu(this);
        menu.addAction(themeIcon(QStringLiteral("note")), tr("Edit note…"), this, [this, i] { Q_EMIT highlightNoteRequested(i); });
        menu.addAction(themeIcon(QStringLiteral("delete")), tr("Remove highlight"), this, [this, i] { Q_EMIT highlightRemoved(i); });
        menu.exec(m_notes->viewport()->mapToGlobal(pos));
    });

    connect(m_tabs, &DButtonBox::buttonClicked, this, [this](QAbstractButton *b) {
        const int page = int(m_tabs->buttonList().indexOf(b));
        m_stack->setCurrentIndex(page);
        if (page == Search)
            m_search->lineEdit()->setFocus();
    });
    // Lists in the full text colour of the theme (the style greys them).
    auto applyTextColors = [this] {
        for (QAbstractItemView *view : {static_cast<QAbstractItemView *>(m_toc), static_cast<QAbstractItemView *>(m_bookmarks),
                                        static_cast<QAbstractItemView *>(m_results), static_cast<QAbstractItemView *>(m_notes)}) {
            QPalette pal = view->palette();
            const QColor text = DGuiApplicationHelper::instance()->applicationPalette().color(QPalette::WindowText);
            pal.setColor(QPalette::Text, text);
            pal.setColor(QPalette::WindowText, text);
            view->setPalette(pal);
        }
    };
    applyTextColors();
    connect(DGuiApplicationHelper::instance(), &DGuiApplicationHelper::themeTypeChanged, this, applyTextColors);
    connect(m_toc, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        const int i = item->data(0, Qt::UserRole).toInt();
        if (i >= 0 && i < m_entries.size())
            Q_EMIT tocActivated(m_entries.at(i));
    });
    connect(m_toc, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
        const int i = item->data(0, Qt::UserRole).toInt();
        if (i >= 0 && i < m_entries.size())
            Q_EMIT tocActivated(m_entries.at(i));
    });
    connect(m_bookmarks, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const int i = m_bookmarks->row(item);
        if (i >= 0 && i < m_marks.size())
            Q_EMIT positionActivated(m_marks.at(i).position);
    });
    connect(m_bookmarks, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_bookmarks->itemAt(pos);
        if (!item)
            return;
        const int i = m_bookmarks->row(item);
        QMenu menu(this);
        menu.addAction(themeIcon(QStringLiteral("delete")), tr("Remove bookmark"), this, [this, i] { Q_EMIT bookmarkRemoved(i); });
        menu.exec(m_bookmarks->viewport()->mapToGlobal(pos));
    });
    connect(m_results, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const int i = m_results->row(item);
        if (i >= 0 && i < m_hits.size())
            Q_EMIT positionActivated(m_hits.at(i).position);
    });
    connect(m_search, &DSearchEdit::returnPressed, this, [this] { Q_EMIT searchRequested(m_search->text()); });
}

void ReaderPanel::setToc(const QList<TocEntry> &toc)
{
    m_entries = toc;
    m_toc->clear();
    QList<QTreeWidgetItem *> parents;
    for (int i = 0; i < toc.size(); ++i) {
        const TocEntry &e = toc.at(i);
        const int level = qMax(0, e.level);
        while (parents.size() > level)
            parents.removeLast();
        QTreeWidgetItem *item = parents.isEmpty() ? new QTreeWidgetItem(m_toc) : new QTreeWidgetItem(parents.last());
        item->setText(0, e.title);
        item->setToolTip(0, e.title);
        item->setData(0, Qt::UserRole, i);
        while (parents.size() < level)
            parents << item; // missing intermediate levels
        parents << item;
    }
    m_toc->expandToDepth(0);
    if (toc.isEmpty()) {
        auto *item = new QTreeWidgetItem(m_toc);
        item->setText(0, tr("This book has no table of contents."));
        item->setData(0, Qt::UserRole, -1);
        item->setFlags(Qt::ItemIsEnabled);
    }
}

void ReaderPanel::setBookmarks(const QList<Bookmark> &bookmarks)
{
    m_marks = bookmarks;
    m_bookmarks->clear();
    for (const Bookmark &b : bookmarks) {
        auto *item = new QListWidgetItem(themeIcon(QStringLiteral("bookmark-on")),
                                         QStringLiteral("%1\n%2 · %3%").arg(b.label, QLocale().toString(b.created, QLocale::ShortFormat)).arg(qRound(b.progress * 100)),
                                         m_bookmarks);
        item->setToolTip(b.label);
    }
    if (bookmarks.isEmpty()) {
        auto *item = new QListWidgetItem(tr("No bookmarks yet. Use Bookmark in the Read tab to keep a page."), m_bookmarks);
        item->setFlags(Qt::NoItemFlags);
    }
}

void ReaderPanel::setResults(const QString &text, const QList<SearchHit> &hits)
{
    m_hits = hits;
    m_results->clear();
    if (m_search->text() != text)
        m_search->setText(text);
    for (const SearchHit &h : hits) {
        auto *item = new QListWidgetItem(h.where.isEmpty() ? h.snippet : QStringLiteral("%1\n%2").arg(h.where, h.snippet), m_results);
        item->setToolTip(h.snippet);
    }
    if (hits.isEmpty() && !text.isEmpty()) {
        auto *item = new QListWidgetItem(tr("No matches for “%1”.").arg(text), m_results);
        item->setFlags(Qt::NoItemFlags);
    }
}

void ReaderPanel::setHighlights(const QList<Highlight> &highlights)
{
    m_notes->clear();
    for (int i = 0; i < highlights.size(); ++i) {
        const Highlight &h = highlights.at(i);
        QPixmap dot(16, 16);
        dot.fill(Qt::transparent);
        {
            QPainter p(&dot);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(PageProvider::highlightColor(h.color));
            p.drawRoundedRect(QRectF(2, 2, 12, 12), 3, 3);
        }
        QString text = h.text.simplified();
        if (text.size() > 160)
            text = text.left(160) + QStringLiteral("…");
        QString label = QStringLiteral("“%1”").arg(text);
        if (!h.note.isEmpty())
            label += QStringLiteral("\n✎ ") + h.note;
        auto *item = new QListWidgetItem(QIcon(dot), label, m_notes);
        item->setData(Qt::UserRole, i);
        item->setToolTip(h.note.isEmpty() ? h.text : h.text + QStringLiteral("\n\n") + h.note);
    }
    if (highlights.isEmpty()) {
        auto *item = new QListWidgetItem(tr("Select text on a page to highlight it or add a note."), m_notes);
        item->setData(Qt::UserRole, -1);
        item->setFlags(Qt::NoItemFlags);
    }
}

void ReaderPanel::showPage(Page page)
{
    m_stack->setCurrentIndex(page);
    const QList<QAbstractButton *> buttons = m_tabs->buttonList();
    if (page >= 0 && page < buttons.size())
        buttons.at(page)->setChecked(true);
}

ReaderPanel::Page ReaderPanel::currentPage() const
{
    return Page(m_stack->currentIndex());
}

void ReaderPanel::focusSearch()
{
    showPage(Search);
    m_search->lineEdit()->setFocus();
    m_search->lineEdit()->selectAll();
}

void ReaderPanel::setCurrentChapterTitle(const QString &title)
{
    QTreeWidgetItemIterator it(m_toc);
    while (*it) {
        QFont f = (*it)->font(0);
        f.setBold(!title.isEmpty() && (*it)->text(0) == title);
        (*it)->setFont(0, f);
        if (f.bold())
            m_toc->scrollToItem(*it);
        ++it;
    }
}

} // namespace DBooks
