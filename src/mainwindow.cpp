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

void MainWindow::buildLibraryRibbon()
{
    RibbonPage *home = m_libRibbon->addPage(tr("Home"));
    RibbonGroup *add = home->addGroup(tr("Add"));
    QAction *addBooks = action(QStringLiteral("book-add"), tr("Add books…"), tr("Add book files to the library"), QStringLiteral("add-books"));
    addBooks->setShortcut(QKeySequence::Open);
    connect(addBooks, &QAction::triggered, this, &MainWindow::addBooks);
    QAction *addFolder = action(QStringLiteral("folder-add"), tr("Add folder…"), tr("Add every book in a folder and its subfolders"));
    connect(addFolder, &QAction::triggered, this, &MainWindow::addFolder);
    add->addLarge(addBooks, 0);
    add->addLarge(addFolder, 1);

    RibbonGroup *read = home->addGroup(tr("Read"));
    m_openAct = action(QStringLiteral("book-open"), tr("Open"), tr("Open the selected book"), QStringLiteral("open-book"));
    connect(m_openAct, &QAction::triggered, this, [this] {
        const QStringList ids = m_shelf->selectedIds();
        if (!ids.isEmpty())
            openBook(ids.first(), true);
    });
    m_continueAct = action(QStringLiteral("continue"), tr("Continue reading"), tr("Open the book you read last"), QStringLiteral("continue"));
    connect(m_continueAct, &QAction::triggered, this, &MainWindow::continueReading);
    read->addLarge(m_openAct, 0);
    read->addLarge(m_continueAct, 1);

    RibbonGroup *organise = home->addGroup(tr("Organise"));
    m_infoAct = action(QStringLiteral("edit-info"), tr("Information…"), tr("See and edit the details of the book"));
    connect(m_infoAct, &QAction::triggered, this, &MainWindow::editSelected);
    m_favoriteAct = action(QStringLiteral("favorite"), tr("Favourite"), tr("Add to or remove from your favourites"));
    m_favoriteAct->setCheckable(true);
    connect(m_favoriteAct, &QAction::triggered, this, &MainWindow::toggleFavorite);
    m_finishedAct = action(QStringLiteral("book-open"), tr("Finished"), tr("Mark the book as read to the end"));
    m_finishedAct->setCheckable(true);
    connect(m_finishedAct, &QAction::triggered, this, &MainWindow::toggleFinished);
    m_collectionAct = action(QStringLiteral("collection"), tr("Collection"), tr("Add the selected books to a collection"));
    auto *collectionMenu = new QMenu(this);
    m_collectionAct->setMenu(collectionMenu);
    connect(collectionMenu, &QMenu::aboutToShow, this, [this, collectionMenu] {
        collectionMenu->clear();
        for (const QString &c : Library::instance()->collections())
            collectionMenu->addAction(themeIcon(QStringLiteral("collection")), c, this, [this, c] { addSelectionToCollection(c); });
        if (!collectionMenu->isEmpty())
            collectionMenu->addSeparator();
        collectionMenu->addAction(tr("New collection…"), this, [this] { newCollection(true); });
    });
    m_removeAct = action(QStringLiteral("delete"), tr("Remove"), tr("Remove the selected books from the library"));
    connect(m_removeAct, &QAction::triggered, this, &MainWindow::removeSelected);
    organise->addSmall(m_infoAct, 0, 0, true);
    organise->addSmall(m_favoriteAct, 1, 0, true);
    organise->addSmall(m_finishedAct, 2, 0, true);
    organise->addSmall(m_collectionAct, 0, 1, true);
    organise->addSmall(m_removeAct, 1, 1, true);

    RibbonGroup *find = home->addGroup(tr("Find"));
    m_librarySearch = new DSearchEdit(find);
    m_librarySearch->setPlaceHolder(tr("Title, author, series or tag"));
    m_librarySearch->setFixedWidth(240);
    find->addWidget(m_librarySearch, 0, 0);
    connect(m_librarySearch, &DSearchEdit::textChanged, this, &MainWindow::refreshShelf);
    auto *findAct = new QAction(this);
    findAct->setShortcut(QKeySequence::Find);
    connect(findAct, &QAction::triggered, this, [this] {
        if (m_pages->currentIndex() == 0)
            m_librarySearch->lineEdit()->setFocus();
        else
            m_panel->focusSearch(), m_panel->show(), m_contentsAct->setChecked(true);
    });
    addAction(findAct);

    // View tab.
    RibbonPage *view = m_libRibbon->addPage(tr("View"));
    RibbonGroup *bookcase = view->addGroup(tr("Bookcase"));
    auto *modeGroup = new QActionGroup(this);
    m_coversAct = action(QStringLiteral("view-covers"), tr("Covers"), tr("Books show their covers"));
    m_spinesAct = action(QStringLiteral("view-spines"), tr("Spines"), tr("Books stand side by side showing their spines"));
    for (QAction *a : {m_coversAct, m_spinesAct}) {
        a->setCheckable(true);
        modeGroup->addAction(a);
    }
    (m_shelf->mode() == ShelfView::Mode::Covers ? m_coversAct : m_spinesAct)->setChecked(true);
    connect(m_coversAct, &QAction::triggered, this, [this] {
        m_shelf->setMode(ShelfView::Mode::Covers);
        QSettings().setValue(QStringLiteral("shelf/mode"), 0);
    });
    connect(m_spinesAct, &QAction::triggered, this, [this] {
        m_shelf->setMode(ShelfView::Mode::Spines);
        QSettings().setValue(QStringLiteral("shelf/mode"), 1);
    });
    bookcase->addLarge(m_coversAct, 0);
    bookcase->addLarge(m_spinesAct, 1);

    RibbonGroup *size = view->addGroup(tr("Size"));
    auto *sizeGroup = new QActionGroup(this);
    const QStringList sizeNames{tr("Small"), tr("Medium"), tr("Large")};
    const QStringList sizeIcons{QStringLiteral("size-small"), QStringLiteral("view-covers"), QStringLiteral("size-large")};
    for (int i = 0; i < 3; ++i) {
        QAction *a = action(sizeIcons.at(i), sizeNames.at(i));
        a->setCheckable(true);
        a->setChecked(m_shelf->sizeLevel() == i);
        sizeGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            m_shelf->setSizeLevel(i);
            QSettings().setValue(QStringLiteral("shelf/size"), i);
        });
        size->addSmall(a, i, 0, true);
    }

    RibbonGroup *sort = view->addGroup(tr("Sort by"));
    m_sortGroup = new QActionGroup(this);
    const QStringList sortNames{tr("Title"), tr("Author"), tr("Recently read"), tr("Recently added")};
    const QStringList sortIcons{QStringLiteral("sort-title"), QStringLiteral("sort-author"), QStringLiteral("sort-recent"), QStringLiteral("sort-added")};
    const int sortNow = QSettings().value(QStringLiteral("shelf/sort"), 2).toInt();
    for (int i = 0; i < 4; ++i) {
        QAction *a = action(sortIcons.at(i), sortNames.at(i));
        a->setCheckable(true);
        a->setData(i);
        a->setChecked(i == sortNow);
        m_sortGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            QSettings().setValue(QStringLiteral("shelf/sort"), i);
            refreshShelf();
        });
        sort->addSmall(a, i % 3, i / 3, true);
    }

    RibbonGroup *woodGroup = view->addGroup(tr("Wood"));
    auto *woods = new QActionGroup(this);
    for (int i = 0; i < Wood::KindCount; ++i) {
        QAction *a = action(QStringLiteral("wood"), Wood::name(Wood::Kind(i)));
        // Swatch of the wood instead of the generic icon.
        QPixmap swatch(36, 36);
        swatch.fill(Qt::transparent);
        {
            QPainter p(&swatch);
            p.setRenderHint(QPainter::Antialiasing);
            QPainterPath path;
            path.addRoundedRect(QRectF(3, 3, 30, 30), 7, 7);
            p.setClipPath(path);
            p.drawImage(QRectF(3, 3, 30, 30), Wood::texture(Wood::Kind(i), true), QRectF(40, 40, 120, 120));
            p.setClipping(false);
            p.setPen(QPen(QColor(0, 0, 0, 90), 1.2));
            p.drawPath(path);
        }
        a->setIcon(QIcon(swatch));
        a->setCheckable(true);
        a->setChecked(m_shelf->wood() == i);
        woods->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            m_shelf->setWood(Wood::Kind(i));
            QSettings().setValue(QStringLiteral("shelf/wood"), i);
        });
        woodGroup->addSmall(a, i % 3, i / 3, true);
    }

    RibbonGroup *show = view->addGroup(tr("Show"));
    m_labelsAct = action(QStringLiteral("titles"), tr("Title plates"), tr("Brass plates with the titles under the covers"));
    m_labelsAct->setCheckable(true);
    m_labelsAct->setChecked(m_shelf->showLabels());
    connect(m_labelsAct, &QAction::toggled, this, [this](bool on) {
        m_shelf->setShowLabels(on);
        QSettings().setValue(QStringLiteral("shelf/labels"), on);
    });
    m_panelAct = action(QStringLiteral("contents"), tr("Shelves panel"), tr("Show the list of shelves and collections"));
    m_panelAct->setCheckable(true);
    m_panelAct->setChecked(m_shelves->isVisible());
    connect(m_panelAct, &QAction::toggled, this, [this](bool on) {
        m_shelves->setVisible(on);
        QSettings().setValue(QStringLiteral("shelf/panel"), on);
    });
    show->addSmall(m_labelsAct, 0, 0, true);
    show->addSmall(m_panelAct, 1, 0, true);
    updateLibraryActions();
}

// ---- reader page ---------------------------------------------------------------

QWidget *MainWindow::buildReaderPage()
{
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_readRibbon = new RibbonBar(page);
    m_readRibbon->setAccent(accentColor());
    m_readRibbon->setFileTabText(tr("Library"));
    v->addWidget(m_readRibbon);
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 4, 0, 0);
    h->setSpacing(0);
    m_panel = new ReaderPanel(page);
    m_panel->hide();
    m_view = new BookView(page);
    m_view->setSettings(m_settings);
    h->addWidget(m_panel);
    h->addWidget(m_view, 1);
    v->addLayout(h, 1);
    QHBoxLayout *sl;
    QWidget *bar = makeStatusBar(page, &sl);
    m_chapterLabel = new QLabel(bar);
    m_pageLabel = new QLabel(bar);
    DFontSizeManager::instance()->bind(m_chapterLabel, DFontSizeManager::T8);
    DFontSizeManager::instance()->bind(m_pageLabel, DFontSizeManager::T8);
    m_slider = new QSlider(Qt::Horizontal, bar);
    m_slider->setRange(0, 1000);
    m_slider->setAccessibleName(tr("Position in the book"));
    m_chapterLabel->setMinimumWidth(120);
    sl->addWidget(m_chapterLabel, 2);
    sl->addWidget(m_slider, 3);
    sl->addWidget(m_pageLabel, 1, Qt::AlignRight);
    v->addWidget(bar);

    connect(m_readRibbon, &RibbonBar::fileTabClicked, this, [this] { closeBook(true); });
    connect(m_view, &BookView::currentChanged, this, &MainWindow::onPageChanged);
    connect(m_slider, &QSlider::sliderMoved, this, [this](int v) {
        if (!m_provider)
            return;
        const PageRef ref = m_provider->atProgress(v / 1000.0);
        const int n = m_provider->pageNumber(ref);
        QToolTip::showText(QCursor::pos(), n > 0 ? tr("Page %1").arg(n) : QStringLiteral("%1%").arg(v / 10));
    });
    connect(m_slider, &QSlider::sliderReleased, this, [this] {
        if (m_provider)
            m_view->goTo(m_provider->atProgress(m_slider->value() / 1000.0));
    });
    connect(m_panel, &ReaderPanel::tocActivated, this, [this](const TocEntry &e) {
        if (m_provider)
            m_view->goTo(m_provider->tocTarget(e));
    });
    connect(m_panel, &ReaderPanel::positionActivated, this, [this](const QString &pos) { m_view->goToPosition(pos); });
    connect(m_panel, &ReaderPanel::bookmarkRemoved, this, [this](int i) {
        const Book *b = Library::instance()->find(m_bookId);
        if (!b)
            return;
        Book copy = *b;
        if (i >= 0 && i < copy.bookmarks.size())
            copy.bookmarks.removeAt(i);
        Library::instance()->update(copy);
        m_panel->setBookmarks(copy.bookmarks);
        onPageChanged();
    });
    connect(m_panel, &ReaderPanel::searchRequested, this, &MainWindow::runSearch);
    return page;
}

} // namespace DBooks
