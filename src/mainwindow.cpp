// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "application.h"
#include "bookdocument.h"
#include "bookinfodialog.h"
#include "bookview.h"
#include "covers.h"
#include "openanimation.h"
#include "pageprovider.h"
#include "readerpanel.h"
#include "ribbon.h"
#include "shelvespanel.h"

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QCollator>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>

#include <DDialog>
#include <DFontSizeManager>
#include <DMessageManager>
#include <DSearchEdit>
#include <DSpinner>
#include <DTitlebar>

#include <algorithm>

DWIDGET_USE_NAMESPACE

namespace DBooks {

namespace {

// Lower case without accents, so "cronica" finds "Crónica".
QString fold(const QString &s)
{
    const QString d = s.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(d.size());
    for (const QChar c : d)
        if (c.category() != QChar::Mark_NonSpacing)
            out += c.toLower();
    return out;
}

QString surname(const Book &b)
{
    return b.authors.isEmpty() ? QString() : b.authors.first().section(QLatin1Char(' '), -1);
}

QWidget *makeStatusBar(QWidget *parent, QHBoxLayout **layout)
{
    auto *bar = new QWidget(parent);
    bar->setFixedHeight(30);
    *layout = new QHBoxLayout(bar);
    (*layout)->setContentsMargins(14, 0, 14, 0);
    (*layout)->setSpacing(14);
    return bar;
}

} // namespace

MainWindow::MainWindow()
{
    setMinimumSize(900, 600);
    setAcceptDrops(false);
    m_settings = ReaderSettings::load();

    m_pages = new QStackedWidget(this);
    m_pages->addWidget(buildLibraryPage());
    m_pages->addWidget(buildReaderPage());
    setCentralWidget(m_pages);

    titlebar()->setIcon(appIcon());
    titlebar()->setTitle(QString());
    buildLibraryRibbon();
    buildReaderRibbon();
    m_libCenter = new TitlebarCenter(m_libRibbon->tabStrip(), titlebar());
    m_readCenter = new TitlebarCenter(m_readRibbon->tabStrip(), titlebar());
    buildMenu();
    setShowingLibrary(true);
    m_libRibbon->setCurrentPage(qEnvironmentVariableIntValue("DBOOKS_RIBBON_TAB"));

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(800);
    connect(m_saveTimer, &QTimer::timeout, this, &MainWindow::saveProgress);

    Library *lib = Library::instance();
    connect(lib, &Library::changed, this, [this] {
        m_shelves->refresh();
        refreshShelf();
    });
    connect(lib, &Library::bookChanged, this, [this](const QString &id) {
        if (m_pages->currentIndex() == 0) {
            m_shelf->invalidateCovers(id);
            m_shelves->refresh();
            refreshShelf();
        } else {
            m_shelfDirty = true;
        }
    });
    connect(lib, &Library::importStarted, this, [this](int total) {
        m_importSpinner->show();
        m_importSpinner->start();
        m_libraryStatus->setText(tr("Adding %n book(s)…", nullptr, total));
    });
    connect(lib, &Library::importProgress, this, [this](int done, int total) {
        m_libraryStatus->setText(tr("Adding books… %1 of %2").arg(done).arg(total));
    });
    connect(lib, &Library::importFinished, this, [this](int added, int duplicates, const QStringList &failures) {
        m_importSpinner->stop();
        m_importSpinner->hide();
        QString text = tr("%n book(s) added to the library.", nullptr, added);
        if (duplicates > 0)
            text += QLatin1Char(' ') + tr("%n already there.", nullptr, duplicates);
        DMessageManager::instance()->sendMessage(this, themeIcon(QStringLiteral("library")), text);
        if (!failures.isEmpty()) {
            DDialog dlg(this);
            dlg.setIcon(themeIcon(QStringLiteral("info")));
            dlg.setTitle(tr("Some files could not be added"));
            dlg.setMessage(failures.mid(0, 12).join(QLatin1Char('\n')) + (failures.size() > 12 ? QStringLiteral("\n…") : QString()));
            dlg.addButton(tr("OK"), true, DDialog::ButtonRecommend);
            dlg.exec();
        }
        refreshShelf();
        // A book given on the command line opens once it is in the library.
        if (!m_pendingOpenHash.isEmpty()) {
            for (const Book &b : Library::instance()->books())
                if (b.hash == m_pendingOpenHash) {
                    m_pendingOpenHash.clear();
                    openBook(b.id, false);
                    break;
                }
        }
    });

    QSettings s;
    restoreGeometry(s.value(QStringLiteral("window/geometry")).toByteArray());
    if (!s.contains(QStringLiteral("window/geometry")))
        resize(1280, 820);
    refreshShelf();
}

MainWindow::~MainWindow()
{
    // The view must let go of the provider before the document goes away.
    if (m_view)
        m_view->setProvider(nullptr, QColor(), QString());
    delete m_provider;
}

QAction *MainWindow::action(const QString &icon, const QString &text, const QString &tip, const QString &name)
{
    auto *a = new QAction(themeIcon(icon), text, this);
    a->setToolTip(tip.isEmpty() ? QString(text).remove(QLatin1Char('&')).remove(QStringLiteral("…")) : tip);
    if (!name.isEmpty())
        a->setObjectName(name);
    addAction(a);
    return a;
}

// ---- library page --------------------------------------------------------------

QWidget *MainWindow::buildLibraryPage()
{
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_libRibbon = new RibbonBar(page);
    m_libRibbon->setAccent(accentColor());
    m_libRibbon->setFileTabVisible(false);
    v->addWidget(m_libRibbon);
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 4, 0, 0);
    h->setSpacing(0);
    m_shelves = new ShelvesPanel(page);
    m_shelf = new ShelfView(page);
    m_shelf->setEmptyText(tr("Your library is empty"), tr("Drag books here or use Add books. EPUB, PDF, MOBI, AZW3, FB2, comics, DjVu, text and office documents can be read."));
    h->addWidget(m_shelves);
    h->addWidget(m_shelf, 1);
    v->addLayout(h, 1);
    QHBoxLayout *sl;
    QWidget *bar = makeStatusBar(page, &sl);
    m_importSpinner = new DSpinner(bar);
    m_importSpinner->setFixedSize(16, 16);
    m_importSpinner->hide();
    m_libraryStatus = new QLabel(bar);
    DFontSizeManager::instance()->bind(m_libraryStatus, DFontSizeManager::T8);
    sl->addWidget(m_importSpinner);
    sl->addWidget(m_libraryStatus, 1);
    v->addWidget(bar);

    QSettings s;
    m_shelf->setMode(s.value(QStringLiteral("shelf/mode"), 0).toInt() == 1 ? ShelfView::Mode::Spines : ShelfView::Mode::Covers);
    m_shelf->setSizeLevel(s.value(QStringLiteral("shelf/size"), 1).toInt());
    m_shelf->setWood(Wood::Kind(qBound(0, s.value(QStringLiteral("shelf/wood"), int(Wood::Walnut)).toInt(), Wood::KindCount - 1)));
    m_shelf->setShowLabels(s.value(QStringLiteral("shelf/labels"), true).toBool());
    m_shelves->setVisible(s.value(QStringLiteral("shelf/panel"), true).toBool());

    connect(m_shelves, &ShelvesPanel::shelfChanged, this, &MainWindow::refreshShelf);
    connect(m_shelves, &ShelvesPanel::newCollectionRequested, this, [this] { newCollection(false); });
    connect(m_shelves, &ShelvesPanel::addSelectionToCollection, this, &MainWindow::addSelectionToCollection);
    connect(m_shelves, &ShelvesPanel::renameCollectionRequested, this, [this](const QString &name) {
        bool ok = false;
        const QString to = QInputDialog::getText(this, tr("Rename collection"), tr("Name"), QLineEdit::Normal, name, &ok);
        if (ok)
            Library::instance()->renameCollection(name, to);
    });
    connect(m_shelves, &ShelvesPanel::removeCollectionRequested, this, [this](const QString &name) {
        DDialog dlg(this);
        dlg.setIcon(themeIcon(QStringLiteral("delete")));
        dlg.setTitle(tr("Delete the collection “%1”?").arg(name));
        dlg.setMessage(tr("The books stay in the library."));
        dlg.addButton(tr("Cancel"));
        dlg.addButton(tr("Delete"), true, DDialog::ButtonWarning);
        if (dlg.exec() == 1)
            Library::instance()->removeCollection(name);
    });
    connect(m_shelf, &ShelfView::openRequested, this, [this](const QString &id) { openBook(id, true); });
    connect(m_shelf, &ShelfView::selectionChanged, this, &MainWindow::updateLibraryActions);
    connect(m_shelf, &ShelfView::filesDropped, this, [](const QStringList &paths) { Library::instance()->importPaths(paths); });
    connect(m_shelf, &ShelfView::removeRequested, this, &MainWindow::removeSelected);
    connect(m_shelf, &ShelfView::contextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(this);
        if (m_shelf->selectedIds().isEmpty()) {
            menu.addAction(themeIcon(QStringLiteral("book-add")), tr("Add books…"), this, &MainWindow::addBooks);
            menu.addAction(themeIcon(QStringLiteral("folder-add")), tr("Add folder…"), this, &MainWindow::addFolder);
        } else {
            menu.addAction(m_openAct);
            menu.addAction(m_infoAct);
            menu.addSeparator();
            menu.addAction(m_favoriteAct);
            menu.addAction(m_finishedAct);
            menu.addAction(m_collectionAct);
            menu.addAction(themeIcon(QStringLiteral("folder-open")), tr("Show file"), this, [this] {
                if (const Book *b = Library::instance()->find(m_shelf->selectedIds().first()))
                    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(b->path).absolutePath()));
            });
            menu.addSeparator();
            menu.addAction(m_removeAct);
        }
        menu.exec(pos);
    });
    return page;
}

} // namespace DBooks
