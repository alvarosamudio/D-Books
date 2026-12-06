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
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QApplication>
#include <QCloseEvent>
#include <QCollator>
#include <QDesktopServices>
#include <QFile>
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
    m_settings.modernDesk = QSettings().value(QStringLiteral("shelf/modern"), false).toBool();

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
        // The quiet check of the library folder only speaks when it found books.
        const bool quiet = Library::instance()->isQuietImport();
        QString text = tr("%n book(s) added to the library.", nullptr, added);
        if (duplicates > 0 && !quiet)
            text += QLatin1Char(' ') + tr("%n already there.", nullptr, duplicates);
        if (!quiet || added > 0)
            DMessageManager::instance()->sendMessage(this, themeIcon(QStringLiteral("library")), text);
        if (!failures.isEmpty() && !quiet) {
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
    // Books copied into the library folder by hand join the shelves.
    QTimer::singleShot(1500, this, [] {
        Library::instance()->syncLibraryFolder();
        Library::instance()->measureMissing();
    });
    // Developer aid: DBOOKS_SELECT_BOOK=<part of a title> selects that book.
    if (const QString want = qEnvironmentVariable("DBOOKS_SELECT_BOOK"); !want.isEmpty())
        QTimer::singleShot(300, this, [this, want] {
            for (const Book &b : Library::instance()->books())
                if (b.title.contains(want, Qt::CaseInsensitive)) {
                    m_shelf->setSelectedIds({b.id});
                    break;
                }
        });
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
    m_shelf->setModern(s.value(QStringLiteral("shelf/modern"), false).toBool());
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
            menu.addAction(m_unreadAct);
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
    m_unreadAct = action(QStringLiteral("refresh"), tr("Mark as unread"), tr("Forget the reading position so the book starts again from the beginning"));
    connect(m_unreadAct, &QAction::triggered, this, &MainWindow::startOver);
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
    organise->addSmall(m_unreadAct, 1, 1, true);
    organise->addSmall(m_removeAct, 2, 1, true);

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

    RibbonGroup *woodGroup = view->addGroup(tr("Finish"));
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
        a->setChecked(!m_shelf->isModern() && m_shelf->wood() == i);
        woods->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            m_shelf->setWood(Wood::Kind(i));
            m_shelf->setModern(false);
            QSettings().setValue(QStringLiteral("shelf/wood"), i);
            QSettings().setValue(QStringLiteral("shelf/modern"), false);
            m_settings.modernDesk = false;
            applyReaderSettings();
        });
        woodGroup->addSmall(a, i % 3, i / 3, true);
    }
    // Modern: plain shelves in the white or black of the app.
    QAction *modern = action(QStringLiteral("wood"), tr("Modern"), tr("Plain shelves in the light or dark colours of the app"), QStringLiteral("shelf-modern"));
    {
        QPixmap swatch(36, 36);
        swatch.fill(Qt::transparent);
        QPainter p(&swatch);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath path;
        path.addRoundedRect(QRectF(3, 3, 30, 30), 7, 7);
        p.setClipPath(path);
        p.fillRect(QRectF(3, 3, 15, 30), QColor(250, 250, 250));
        p.fillRect(QRectF(18, 3, 15, 30), QColor(28, 28, 30));
        p.setClipping(false);
        p.setPen(QPen(QColor(0, 0, 0, 90), 1.2));
        p.drawPath(path);
        p.end();
        modern->setIcon(QIcon(swatch));
    }
    modern->setCheckable(true);
    modern->setChecked(m_shelf->isModern());
    woods->addAction(modern);
    connect(modern, &QAction::triggered, this, [this] {
        m_shelf->setModern(true);
        QSettings().setValue(QStringLiteral("shelf/modern"), true);
        m_settings.modernDesk = true;
        applyReaderSettings();
    });
    woodGroup->addSmall(modern, 2, 1, true);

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
    // Ctrl+W puts the book back on the shelf, like the Library tab.
    auto *closeAct = new QAction(tr("Back to the library"), this);
    closeAct->setObjectName(QStringLiteral("close-book"));
    closeAct->setShortcut(QKeySequence::Close);
    connect(closeAct, &QAction::triggered, this, [this] {
        if (m_provider)
            closeBook(true);
    });
    page->addAction(closeAct);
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
    connect(m_view, &BookView::selectionFinished, this, &MainWindow::showSelectionMenu);
    connect(m_view, &BookView::highlightClicked, this, &MainWindow::showHighlightMenu);
    connect(m_panel, &ReaderPanel::highlightActivated, this, [this](int i) {
        const QList<Highlight> marks = currentHighlights();
        if (i >= 0 && i < marks.size())
            m_view->goToPosition(QStringLiteral("c:%1:%2").arg(marks.at(i).chapter).arg(marks.at(i).from));
    });
    connect(m_panel, &ReaderPanel::highlightRemoved, this, [this](int i) {
        QList<Highlight> marks = currentHighlights();
        if (i >= 0 && i < marks.size()) {
            marks.removeAt(i);
            storeHighlights(marks);
        }
    });
    connect(m_panel, &ReaderPanel::highlightNoteRequested, this, &MainWindow::editHighlightNote);
    connect(m_panel, &ReaderPanel::exportRequested, this, &MainWindow::exportNotes);
    auto *copy = new QAction(this);
    copy->setShortcut(QKeySequence::Copy);
    connect(copy, &QAction::triggered, this, [this] {
        if (m_provider && m_view->hasSelection())
            QGuiApplication::clipboard()->setText(
                m_provider->textRange(m_view->selectionChapter(), m_view->selectionFrom(), m_view->selectionTo()));
    });
    page->addAction(copy);
    return page;
}

void MainWindow::buildReaderRibbon()
{
    RibbonPage *read = m_readRibbon->addPage(tr("Read"));
    RibbonGroup *turn = read->addGroup(tr("Turn the page"));
    m_prevAct = action(QStringLiteral("go-previous"), tr("Previous"), tr("Previous page"), QStringLiteral("previous-page"));
    m_nextAct = action(QStringLiteral("go-next"), tr("Next"), tr("Next page"), QStringLiteral("next-page"));
    connect(m_prevAct, &QAction::triggered, m_view, &BookView::previous);
    connect(m_nextAct, &QAction::triggered, m_view, &BookView::next);
    turn->addLarge(m_prevAct, 0);
    turn->addLarge(m_nextAct, 1);

    RibbonGroup *go = read->addGroup(tr("Go to"));
    QAction *first = action(QStringLiteral("go-first"), tr("Beginning"), tr("Go to the first page"));
    QAction *last = action(QStringLiteral("go-last"), tr("End"), tr("Go to the last page"));
    QAction *page = action(QStringLiteral("go-to"), tr("Page…"), tr("Go to a page number"));
    page->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
    connect(first, &QAction::triggered, m_view, &BookView::goFirst);
    connect(last, &QAction::triggered, m_view, &BookView::goLast);
    connect(page, &QAction::triggered, this, &MainWindow::goToPage);
    go->addSmall(first, 0, 0, true);
    go->addSmall(last, 1, 0, true);
    go->addSmall(page, 2, 0, true);
    m_backAct = action(QStringLiteral("history-back"), tr("Back"), tr("Return to where you were before the last jump"), QStringLiteral("history-back"));
    m_backAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    m_forwardAct = action(QStringLiteral("history-forward"), tr("Forward"), tr("Go again to the place you came back from"));
    m_forwardAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Right));
    connect(m_backAct, &QAction::triggered, m_view, &BookView::goBack);
    connect(m_forwardAct, &QAction::triggered, m_view, &BookView::goForward);
    connect(m_view, &BookView::historyChanged, this, [this] {
        m_backAct->setEnabled(m_view->canGoBack());
        m_forwardAct->setEnabled(m_view->canGoForward());
    });
    m_backAct->setEnabled(false);
    m_forwardAct->setEnabled(false);
    go->addSmall(m_backAct, 0, 1, true);
    go->addSmall(m_forwardAct, 1, 1, true);

    RibbonGroup *nav = read->addGroup(tr("Navigate"));
    m_contentsAct = action(QStringLiteral("contents"), tr("Contents"), tr("Show the contents, bookmarks and search"), QStringLiteral("contents"));
    m_contentsAct->setCheckable(true);
    m_contentsAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_T));
    connect(m_contentsAct, &QAction::toggled, this, [this](bool on) { m_panel->setVisible(on); });
    m_bookmarkAct = action(QStringLiteral("bookmark"), tr("Bookmark"), tr("Keep this page with a bookmark"), QStringLiteral("bookmark"));
    m_bookmarkAct->setCheckable(true);
    m_bookmarkAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    connect(m_bookmarkAct, &QAction::triggered, this, &MainWindow::toggleBookmark);
    QAction *marks = action(QStringLiteral("bookmarks"), tr("Bookmarks"), tr("List the bookmarks of the book"));
    connect(marks, &QAction::triggered, this, [this] {
        m_contentsAct->setChecked(true);
        m_panel->showPage(ReaderPanel::Bookmarks);
    });
    nav->addLarge(m_contentsAct, 0);
    nav->addLarge(m_bookmarkAct, 1);
    nav->addSmall(marks, 0, 2, true);
    QAction *notes = action(QStringLiteral("highlighter"), tr("Notes"), tr("List the highlights and notes of the book"), QStringLiteral("notes"));
    connect(notes, &QAction::triggered, this, [this] {
        m_contentsAct->setChecked(true);
        m_panel->showPage(ReaderPanel::Notes);
    });
    nav->addSmall(notes, 1, 2, true);

    RibbonGroup *find = read->addGroup(tr("Find"));
    m_bookSearch = new DSearchEdit(find);
    m_bookSearch->setPlaceHolder(tr("Search in the book"));
    m_bookSearch->setFixedWidth(220);
    find->addWidget(m_bookSearch, 0, 0);
    connect(m_bookSearch, &DSearchEdit::returnPressed, this, [this] { runSearch(m_bookSearch->text()); });
    connect(m_bookSearch, &DSearchEdit::textChanged, this, [this](const QString &t) {
        if (t.isEmpty() && m_provider)
            m_provider->setHighlight(QString());
    });

    // View tab.
    RibbonPage *view = m_readRibbon->addPage(tr("View"));
    RibbonGroup *pages = view->addGroup(tr("Pages"));
    auto *layoutGroup = new QActionGroup(this);
    const QList<QPair<QString, QString>> layouts{{QStringLiteral("page-auto"), tr("Automatic")},
                                                 {QStringLiteral("page-single"), tr("One page")},
                                                 {QStringLiteral("page-double"), tr("Two pages")}};
    for (int i = 0; i < layouts.size(); ++i) {
        QAction *a = action(layouts.at(i).first, layouts.at(i).second);
        a->setCheckable(true);
        a->setChecked(int(m_settings.pageLayout) == i);
        layoutGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            m_settings.pageLayout = ReaderSettings::PageLayout(i);
            applyReaderSettings();
        });
        pages->addSmall(a, i, 0, true);
    }

    RibbonGroup *turnGroup = view->addGroup(tr("Page turn"));
    auto *turns = new QActionGroup(this);
    const QList<QPair<QString, QString>> turnNames{{QStringLiteral("turn-curl"), tr("Page curl")},
                                                   {QStringLiteral("turn-slide"), tr("Slide")},
                                                   {QStringLiteral("turn-fade"), tr("Fade")},
                                                   {QStringLiteral("turn-none"), tr("No animation")}};
    for (int i = 0; i < turnNames.size(); ++i) {
        QAction *a = action(turnNames.at(i).first, turnNames.at(i).second);
        a->setCheckable(true);
        a->setChecked(int(m_settings.turn) == i);
        turns->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            m_settings.turn = ReaderSettings::Turn(i);
            applyReaderSettings();
        });
        turnGroup->addSmall(a, i % 2, i / 2, true);
    }
    QAction *speed = action(QStringLiteral("speed"), tr("Speed"), tr("How fast pages turn"));
    auto *speedMenu = new QMenu(this);
    auto *speeds = new QActionGroup(speedMenu);
    const QList<QPair<int, QString>> speedValues{{1100, tr("Slow")}, {650, tr("Normal")}, {380, tr("Fast")}};
    for (const auto &sv : speedValues) {
        QAction *a = speedMenu->addAction(sv.second);
        a->setCheckable(true);
        a->setChecked(qAbs(m_settings.turnMs - sv.first) < 50);
        speeds->addAction(a);
        const int ms = sv.first;
        connect(a, &QAction::triggered, this, [this, ms] {
            m_settings.turnMs = ms;
            applyReaderSettings();
        });
    }
    speed->setMenu(speedMenu);
    turnGroup->addSmall(speed, 2, 0, true);
    QAction *sound = action(QStringLiteral("speed"), tr("Paper sound"), tr("Rustle of paper when a page turns"));
    sound->setIcon(themeIcon(QStringLiteral("sound")));
    sound->setCheckable(true);
    sound->setChecked(m_settings.sound);
    connect(sound, &QAction::toggled, this, [this](bool on) {
        m_settings.sound = on;
        applyReaderSettings();
    });
    turnGroup->addSmall(sound, 2, 1, true);

    RibbonGroup *paper = view->addGroup(tr("Paper"));
    auto *themes = new QActionGroup(this);
    const QList<QPair<QString, QString>> themeNames{{QStringLiteral("theme-day"), tr("Day")},
                                                    {QStringLiteral("theme-sepia"), tr("Sepia")},
                                                    {QStringLiteral("theme-night"), tr("Night")}};
    for (int i = 0; i < themeNames.size(); ++i) {
        QAction *a = action(themeNames.at(i).first, themeNames.at(i).second, QString(), QStringLiteral("theme-%1").arg(i));
        a->setCheckable(true);
        a->setChecked(int(m_settings.theme) == i);
        themes->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            m_settings.theme = ReaderSettings::Theme(i);
            applyReaderSettings();
        });
        paper->addLarge(a, i);
    }
    QAction *invert = action(QStringLiteral("theme-night"), tr("Dark pages at night"), tr("Show PDF, DjVu and comic pages with light text on dark paper in the Night theme"));
    invert->setCheckable(true);
    invert->setChecked(m_settings.invertFixedAtNight);
    connect(invert, &QAction::toggled, this, [this](bool on) {
        m_settings.invertFixedAtNight = on;
        applyReaderSettings();
    });
    m_fixedActions << invert;

    // Options for books made of page pictures.
    RibbonGroup *zoom = view->addGroup(tr("PDF and comics"));
    QAction *fit = action(QStringLiteral("zoom-fit"), tr("Whole page"), tr("Fit the whole page in the window"));
    QAction *zin = action(QStringLiteral("zoom-in"), tr("Zoom in"));
    zin->setShortcut(QKeySequence::ZoomIn);
    QAction *zout = action(QStringLiteral("zoom-out"), tr("Zoom out"));
    zout->setShortcut(QKeySequence::ZoomOut);
    connect(fit, &QAction::triggered, this, [this] { m_view->setZoom(1); });
    connect(zin, &QAction::triggered, this, [this] { m_view->setZoom(m_view->zoom() * 1.25); });
    connect(zout, &QAction::triggered, this, [this] { m_view->setZoom(m_view->zoom() / 1.25); });
    zoom->addSmall(fit, 0, 0, true);
    zoom->addSmall(zin, 1, 0, true);
    zoom->addSmall(zout, 2, 0, true);
    zoom->addSmall(invert, 0, 1, true);
    m_fixedActions << fit << zin << zout;

    RibbonGroup *window = view->addGroup(tr("Window"));
    m_fullScreenAct = action(QStringLiteral("fullscreen"), tr("Full screen"), tr("Read without distractions (F11)"));
    m_fullScreenAct->setShortcut(QKeySequence(Qt::Key_F11));
    m_fullScreenAct->setCheckable(true);
    connect(m_fullScreenAct, &QAction::triggered, this, &MainWindow::toggleFullScreen);
    window->addLarge(m_fullScreenAct, 0);

    // Text tab (reflowable books).
    RibbonPage *text = m_readRibbon->addPage(tr("Text"));
    RibbonGroup *font = text->addGroup(tr("Font"));
    m_fontBox = new QFontComboBox(font);
    m_fontBox->setFixedWidth(200);
    m_fontBox->setCurrentFont(QFont(m_settings.effectiveFont()));
    font->addWidget(m_fontBox, 0, 0, 1, 3);
    connect(m_fontBox, &QFontComboBox::currentFontChanged, this, [this](const QFont &f) {
        m_settings.fontFamily = f.family();
        applyReaderSettings();
    });
    QAction *smaller = action(QStringLiteral("font-smaller"), tr("Smaller text"));
    smaller->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    QAction *larger = action(QStringLiteral("font-larger"), tr("Larger text"));
    larger->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Plus));
    connect(smaller, &QAction::triggered, this, [this] {
        m_settings.fontSize = qMax(10, m_settings.fontSize - 1);
        applyReaderSettings();
    });
    connect(larger, &QAction::triggered, this, [this] {
        m_settings.fontSize = qMin(40, m_settings.fontSize + 1);
        applyReaderSettings();
    });
    QAction *resetSize = action(QStringLiteral("font"), tr("Default size"), tr("Back to the default text size"));
    resetSize->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    connect(resetSize, &QAction::triggered, this, [this] {
        m_settings.fontSize = ReaderSettings().fontSize;
        applyReaderSettings();
    });
    // Ctrl+wheel steps are gathered so a fast wheel lays the text out once.
    auto *sizeTimer = new QTimer(this);
    sizeTimer->setSingleShot(true);
    sizeTimer->setInterval(180);
    connect(sizeTimer, &QTimer::timeout, this, &MainWindow::applyReaderSettings);
    connect(m_view, &BookView::textSizeStep, this, [this, sizeTimer](int step) {
        m_settings.fontSize = qBound(10, m_settings.fontSize + step, 40);
        m_fontSizeLabel->setText(QStringLiteral("%1 px").arg(m_settings.fontSize));
        sizeTimer->start();
    });
    font->addSmall(smaller, 1, 0);
    font->addSmall(larger, 1, 1);
    m_fontSizeLabel = new QLabel(font);
    font->addWidget(m_fontSizeLabel, 1, 2);
    font->addSmall(resetSize, 2, 0);
    m_textActions << smaller << larger << resetSize;

    RibbonGroup *spacing = text->addGroup(tr("Spacing"));
    QAction *lines = action(QStringLiteral("line-spacing"), tr("Line spacing"));
    auto *linesMenu = new QMenu(this);
    auto *lineGroup = new QActionGroup(linesMenu);
    for (double lh : {1.0, 1.2, 1.45, 1.7, 2.0}) {
        QAction *a = linesMenu->addAction(QLocale().toString(lh, 'f', lh == 1.45 ? 2 : 1));
        a->setCheckable(true);
        a->setChecked(qAbs(m_settings.lineHeight - lh) < 0.01);
        lineGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, lh] {
            m_settings.lineHeight = lh;
            applyReaderSettings();
        });
    }
    lines->setMenu(linesMenu);
    QAction *margins = action(QStringLiteral("margins"), tr("Margins"));
    auto *marginsMenu = new QMenu(this);
    auto *marginGroup = new QActionGroup(marginsMenu);
    const QStringList marginNames{tr("Narrow"), tr("Normal"), tr("Wide")};
    for (int i = 0; i < 3; ++i) {
        QAction *a = marginsMenu->addAction(marginNames.at(i));
        a->setCheckable(true);
        a->setChecked(m_settings.margins == i);
        marginGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            m_settings.margins = i;
            applyReaderSettings();
        });
    }
    margins->setMenu(marginsMenu);
    spacing->addLarge(lines, 0);
    spacing->addLarge(margins, 1);
    m_textActions << lines << margins;

    RibbonGroup *style = text->addGroup(tr("Style"));
    QAction *justify = action(QStringLiteral("justify"), tr("Justify"), tr("Align the text to both margins"));
    justify->setCheckable(true);
    justify->setChecked(m_settings.justify);
    connect(justify, &QAction::toggled, this, [this](bool on) {
        m_settings.justify = on;
        applyReaderSettings();
    });
    QAction *publisher = action(QStringLiteral("publisher-styles"), tr("Book fonts"), tr("Keep the fonts and sizes chosen by the publisher"));
    publisher->setCheckable(true);
    publisher->setChecked(m_settings.publisherStyles);
    connect(publisher, &QAction::toggled, this, [this](bool on) {
        m_settings.publisherStyles = on;
        applyReaderSettings();
    });
    style->addLarge(justify, 0);
    style->addLarge(publisher, 1);
    m_textActions << justify << publisher;
}

void MainWindow::buildMenu()
{
    QMenu *menu = titlebar()->menu();
    if (!menu) {
        menu = new QMenu(this);
        titlebar()->setMenu(menu);
    }
    menu->addAction(themeIcon(QStringLiteral("book-add")), tr("Add books…"), this, &MainWindow::addBooks);
    menu->addAction(themeIcon(QStringLiteral("folder-add")), tr("Add folder…"), this, &MainWindow::addFolder);
    menu->addSeparator();
    QAction *copy = menu->addAction(tr("Copy added books into the library folder"));
    copy->setCheckable(true);
    copy->setChecked(Library::copiesIntoLibrary());
    connect(copy, &QAction::toggled, this, [](bool on) { Library::setCopiesIntoLibrary(on); });
    menu->addAction(themeIcon(QStringLiteral("refresh")), tr("Look for new books in the library folder"), this, [this] {
        if (Library::instance()->syncLibraryFolder() == 0)
            DMessageManager::instance()->sendMessage(this, themeIcon(QStringLiteral("library")), tr("No new books in the library folder."));
    });
    menu->addAction(themeIcon(QStringLiteral("folder-open")), tr("Open the library folder"), this,
                    [] { QDesktopServices::openUrl(QUrl::fromLocalFile(libraryDirectory())); });
    menu->addAction(themeIcon(QStringLiteral("folder-open")), tr("Change the library folder…"), this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Library folder"), libraryDirectory());
        if (!dir.isEmpty())
            QSettings().setValue(QStringLiteral("library/folder"), dir);
    });
    menu->addSeparator();
    menu->addMenu(createLanguageMenu(this));
}

// ---- library behaviour ---------------------------------------------------------

QList<Book> MainWindow::visibleBooks() const
{
    const QString query = fold(m_librarySearch ? m_librarySearch->text().trimmed() : QString());
    QList<Book> out;
    for (const Book &b : Library::instance()->books()) {
        switch (m_shelves->shelf()) {
        case ShelvesPanel::Reading:
            if (!b.isReading())
                continue;
            break;
        case ShelvesPanel::NotStarted:
            if (!b.isNew())
                continue;
            break;
        case ShelvesPanel::Finished:
            if (!b.finished)
                continue;
            break;
        case ShelvesPanel::Favorites:
            if (!b.favorite)
                continue;
            break;
        case ShelvesPanel::Collection:
            if (!b.collections.contains(m_shelves->collection()))
                continue;
            break;
        case ShelvesPanel::All:
        default:
            break;
        }
        if (!query.isEmpty()) {
            const QString hay = fold(b.title + QLatin1Char(' ') + b.authorText() + QLatin1Char(' ') + b.series + QLatin1Char(' ')
                                     + b.subjects.join(QLatin1Char(' ')) + QLatin1Char(' ') + b.format);
            bool all = true;
            for (const QString &word : query.split(QLatin1Char(' '), Qt::SkipEmptyParts))
                all = all && hay.contains(word);
            if (!all)
                continue;
        }
        out << b;
    }
    QCollator coll;
    coll.setNumericMode(true);
    coll.setCaseSensitivity(Qt::CaseInsensitive);
    const int sort = m_sortGroup && m_sortGroup->checkedAction() ? m_sortGroup->checkedAction()->data().toInt() : 2;
    std::stable_sort(out.begin(), out.end(), [&](const Book &a, const Book &b) {
        switch (sort) {
        case 0:
            return coll.compare(a.title, b.title) < 0;
        case 1: {
            const int c = coll.compare(surname(a), surname(b));
            if (c != 0)
                return c < 0;
            if (a.series != b.series)
                return coll.compare(a.series, b.series) < 0;
            if (a.seriesIndex != b.seriesIndex)
                return a.seriesIndex < b.seriesIndex;
            return coll.compare(a.title, b.title) < 0;
        }
        case 3:
            return a.added > b.added;
        case 2:
        default: {
            // Books being read first (latest first), then the newest additions.
            const QDateTime ka = a.lastOpened.isValid() ? a.lastOpened : a.added.addYears(-100);
            const QDateTime kb = b.lastOpened.isValid() ? b.lastOpened : b.added.addYears(-100);
            return ka > kb;
        }
        }
    });
    return out;
}

void MainWindow::refreshShelf()
{
    if (!m_shelf)
        return;
    const QList<Book> books = visibleBooks();
    m_shelf->setBooks(books);
    const int total = Library::instance()->books().size();
    if (!Library::instance()->isImporting())
        m_libraryStatus->setText(books.size() == total ? tr("%n book(s)", nullptr, total)
                                                       : tr("%1 of %n book(s)", nullptr, total).arg(books.size()));
    if (m_librarySearch && !m_librarySearch->text().isEmpty() && books.isEmpty())
        m_shelf->setEmptyText(tr("No books found"), tr("Nothing on this shelf matches “%1”.").arg(m_librarySearch->text()));
    else if (total > 0 && books.isEmpty())
        m_shelf->setEmptyText(tr("This shelf is empty"), tr("Books you mark this way will appear here."));
    else
        m_shelf->setEmptyText(tr("Your library is empty"), tr("Drag books here or use Add books. EPUB, PDF, MOBI, AZW3, FB2, comics, DjVu, text and office documents can be read."));
    updateLibraryActions();
}

void MainWindow::updateLibraryActions()
{
    if (!m_openAct)
        return;
    const QStringList ids = m_shelf->selectedIds();
    const bool any = !ids.isEmpty();
    m_openAct->setEnabled(ids.size() == 1);
    m_infoAct->setEnabled(ids.size() == 1);
    m_favoriteAct->setEnabled(any);
    m_finishedAct->setEnabled(any);
    m_unreadAct->setEnabled(any);
    m_collectionAct->setEnabled(any);
    m_removeAct->setEnabled(any);
    bool fav = any, fin = any;
    for (const QString &id : ids)
        if (const Book *b = Library::instance()->find(id)) {
            fav = fav && b->favorite;
            fin = fin && b->finished;
        }
    m_favoriteAct->setChecked(fav);
    m_favoriteAct->setIcon(themeIcon(fav ? QStringLiteral("favorite-on") : QStringLiteral("favorite")));
    m_finishedAct->setChecked(fin);
    bool reading = false;
    for (const Book &b : Library::instance()->books())
        reading = reading || b.lastOpened.isValid();
    m_continueAct->setEnabled(reading);
}

void MainWindow::addBooks()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add books"), QSettings().value(QStringLiteral("lastFolder")).toString(),
                                                            BookDocument::fileFilter());
    if (files.isEmpty())
        return;
    QSettings().setValue(QStringLiteral("lastFolder"), QFileInfo(files.first()).absolutePath());
    Library::instance()->importPaths(files);
}

void MainWindow::addFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Add a folder of books"), QSettings().value(QStringLiteral("lastFolder")).toString());
    if (dir.isEmpty())
        return;
    QSettings().setValue(QStringLiteral("lastFolder"), dir);
    Library::instance()->importPaths({dir});
}

void MainWindow::removeSelected()
{
    const QStringList ids = m_shelf->selectedIds();
    if (ids.isEmpty())
        return;
    DDialog dlg(this);
    dlg.setIcon(themeIcon(QStringLiteral("delete")));
    if (ids.size() == 1) {
        const Book *b = Library::instance()->find(ids.first());
        dlg.setTitle(tr("Remove “%1” from the library?").arg(b ? b->title : QString()));
    } else {
        dlg.setTitle(tr("Remove %n book(s) from the library?", nullptr, ids.size()));
    }
    dlg.setMessage(tr("Copies kept in the library folder can be deleted too; files elsewhere are never deleted."));
    dlg.addButton(tr("Cancel"));
    dlg.addButton(tr("Remove"), false, DDialog::ButtonWarning);
    dlg.addButton(tr("Remove and delete copies"), false, DDialog::ButtonWarning);
    const int r = dlg.exec();
    if (r == 1 || r == 2)
        Library::instance()->remove(ids, r == 2);
}

void MainWindow::editSelected()
{
    const QStringList ids = m_shelf->selectedIds();
    if (ids.size() != 1)
        return;
    const Book *b = Library::instance()->find(ids.first());
    if (!b)
        return;
    BookInfoDialog dlg(*b, this);
    if (dlg.exec() == 1) {
        dlg.apply();
        m_shelf->invalidateCovers(ids.first());
    }
}

void MainWindow::toggleFavorite()
{
    const bool on = m_favoriteAct->isChecked();
    for (const QString &id : m_shelf->selectedIds())
        if (const Book *b = Library::instance()->find(id)) {
            Book copy = *b;
            copy.favorite = on;
            Library::instance()->update(copy);
        }
    updateLibraryActions();
}

void MainWindow::startOver()
{
    for (const QString &id : m_shelf->selectedIds())
        if (const Book *b = Library::instance()->find(id)) {
            Book copy = *b;
            copy.progress = 0;
            copy.position.clear();
            copy.finished = false;
            copy.lastOpened = QDateTime();
            Library::instance()->update(copy);
        }
    updateLibraryActions();
}

void MainWindow::toggleFinished()
{
    const bool on = m_finishedAct->isChecked();
    for (const QString &id : m_shelf->selectedIds())
        if (const Book *b = Library::instance()->find(id)) {
            Book copy = *b;
            copy.finished = on;
            if (on && !copy.lastOpened.isValid())
                copy.lastOpened = QDateTime::currentDateTime();
            Library::instance()->update(copy);
        }
    updateLibraryActions();
}

void MainWindow::addSelectionToCollection(const QString &name)
{
    for (const QString &id : m_shelf->selectedIds())
        if (const Book *b = Library::instance()->find(id)) {
            Book copy = *b;
            if (!copy.collections.contains(name))
                copy.collections << name;
            Library::instance()->update(copy);
        }
    m_shelves->refresh();
}

void MainWindow::newCollection(bool addSelection)
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New collection"), tr("Name"), QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    Library::instance()->addCollection(name);
    if (addSelection)
        addSelectionToCollection(name);
}

void MainWindow::continueReading()
{
    const Book *latest = nullptr;
    for (const Book &b : Library::instance()->books())
        if (b.lastOpened.isValid() && (!latest || b.lastOpened > latest->lastOpened))
            latest = &b;
    if (latest)
        openBook(latest->id, true);
}

void MainWindow::setShowingLibrary(bool library)
{
    m_pages->setCurrentIndex(library ? 0 : 1);
    m_libRibbon->tabStrip()->setVisible(library);
    m_readRibbon->tabStrip()->setVisible(!library);
    m_libCenter->place();
    m_readCenter->place();
    if (library && m_shelfDirty) {
        m_shelfDirty = false;
        m_shelf->invalidateCovers();
        m_shelves->refresh();
        refreshShelf();
    }
}

void MainWindow::openFromCommandLine(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    const QString first = paths.first();
    const QString canonical = QFileInfo(first).canonicalFilePath();
    const QString hash = fileHash(first);
    QStringList toImport;
    QString openNow;
    for (const QString &path : paths) {
        bool known = false;
        const QString c = QFileInfo(path).canonicalFilePath();
        for (const Book &b : Library::instance()->books())
            known = known || QFileInfo(b.path).canonicalFilePath() == c || (path == first && !hash.isEmpty() && b.hash == hash);
        if (!known)
            toImport << path;
    }
    for (const Book &b : Library::instance()->books())
        if (QFileInfo(b.path).canonicalFilePath() == canonical || (!hash.isEmpty() && b.hash == hash))
            openNow = b.id;
    if (!openNow.isEmpty())
        QTimer::singleShot(0, this, [this, openNow] { openBook(openNow, false); });
    else
        m_pendingOpenHash = hash;
    if (!toImport.isEmpty())
        Library::instance()->importPaths(toImport);
}

// ---- reading -------------------------------------------------------------------

void MainWindow::openBook(const QString &id, bool animate)
{
    const Book *found = Library::instance()->find(id);
    if (!found)
        return;
    const Book book = *found;
    if (!QFileInfo::exists(book.path)) {
        DMessageManager::instance()->sendMessage(this, themeIcon(QStringLiteral("info")),
                                                 tr("The file of “%1” is missing: %2").arg(book.title, book.path));
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    std::shared_ptr<BookDocument> doc(BookDocument::open(book.path, &error));
    QApplication::restoreOverrideCursor();
    if (!doc) {
        DMessageManager::instance()->sendMessage(this, themeIcon(QStringLiteral("info")),
                                                 tr("“%1” could not be opened. %2").arg(book.title, error));
        return;
    }
    if (m_provider)
        closeBook(false);
    // Picture of the bookcase (below the ribbon) for the opening animation.
    const int libTop = m_libRibbon->geometry().bottom() + 1;
    const QRect libArea(0, libTop, m_pages->width(), m_pages->height() - libTop);
    const QPixmap before = animate ? m_pages->grab(libArea) : QPixmap();
    const QRect shelfRect = m_shelf->globalRect(id);

    m_doc = doc;
    m_bookId = id;
    m_provider = PageProvider::create(doc, this);
    // The book's own cover is its hard cover, unless the reader chose another one.
    m_provider->setCoverIsBoard(!book.customCover);
    const bool fixed = m_provider->isFixed();
    for (QAction *a : std::as_const(m_textActions))
        a->setEnabled(!fixed);
    m_fontBox->setEnabled(!fixed);
    for (QAction *a : std::as_const(m_fixedActions))
        a->setEnabled(fixed);
    m_panel->setToc(doc->toc());
    m_panel->setBookmarks(book.bookmarks);
    m_panel->setResults(QString(), {});
    m_provider->setHighlights(book.highlights);
    m_view->setHighlights(book.highlights);
    m_panel->setHighlights(book.highlights);
    m_bookSearch->clear();
    m_fontSizeLabel->setText(QStringLiteral("%1 px").arg(m_settings.fontSize));
    setShowingLibrary(false);
    // DBOOKS_RIBBON_TAB=<n> shows that ribbon tab (screenshots).
    m_readRibbon->setCurrentPage(qEnvironmentVariableIntValue("DBOOKS_RIBBON_TAB"));
    QColor board = book.color.isValid() ? book.color : Covers::colorFor(book.title);
    board = QColor::fromHslF(board.hslHueF(), qMin(0.55f, board.hslSaturationF()), qMin(0.32f, board.lightnessF()));
    // A book never read opens closed, showing its cover.
    const bool closed = book.position.isEmpty();
    const QImage coverImage = Covers::forBook(book, int(900 * devicePixelRatioF()));
    m_view->setBookLength(book.length > 0 ? book.length : qMax(50, book.pages));
    m_view->setProvider(m_provider, board, book.position, coverImage, closed);
    m_pendingSeconds = 0;
    m_pendingPages = 0;
    m_lastPosition.clear();
    m_activity.start();
    m_view->setFocus();

    // Developer aid: DBOOKS_SEARCH=<text> searches the book once it is open.
    if (const QString text = qEnvironmentVariable("DBOOKS_SEARCH"); !text.isEmpty())
        QTimer::singleShot(800, this, [this, text] { runSearch(text); });

    Book opened = book;
    opened.lastOpened = QDateTime::currentDateTime();
    Library::instance()->update(opened);
    setWindowTitle(book.title);

    if (animate && !shelfRect.isEmpty()) {
        const QRect from(m_pages->mapFromGlobal(shelfRect.topLeft()) - QPoint(0, libTop), shelfRect.size());
        const QRectF target = closed ? m_view->coverRect() : m_view->pageRect();
        const QRectF page = target.translated(m_view->mapTo(m_pages, QPoint(0, 0)) - QPoint(0, libTop));
        const QPixmap cover = m_shelf->coverPixmap(id, int(page.height()));
        auto *anim = new OpenAnimation(m_pages, before, cover, from, page, m_settings.paper(), board, true, !closed);
        if (!closed)
            anim->setRibbon(m_view->ribbonColor());
        anim->setGeometry(libArea);
        connect(anim, &OpenAnimation::finished, anim, &QObject::deleteLater);
        anim->start();
    }
}

void MainWindow::closeBook(bool animate, bool ribbonLaid)
{
    if (!m_provider)
        return;
    if (animate && !ribbonLaid) {
        // The ribbon bookmark goes in where reading stopped, then the book
        // goes back to the shelf (unless another one was opened meanwhile).
        if (m_view->isPlacingRibbon())
            return;
        if (!m_view->isClosed()) {
            const QString id = m_bookId;
            m_view->placeRibbon([this, id] {
                if (m_provider && m_bookId == id)
                    closeBook(true, true);
            });
            return;
        }
    }
    if (isFullScreen())
        toggleFullScreen();
    saveProgress();
    const QString id = m_bookId;
    const int readTop = m_readRibbon->geometry().bottom() + 1;
    const QRect readArea(0, readTop, m_pages->width(), m_pages->height() - readTop);
    const QPixmap before = animate ? m_pages->grab(readArea) : QPixmap();
    const bool wasClosed = m_view->isClosed();
    // Closed after the last page, the back cover flies back to the shelf.
    const bool onBack = m_view->isClosedAtBack();
    const QColor backBoard = m_view->boardColor();
    const QColor ribbon = m_view->ribbonColor();
    const QRectF page = (wasClosed ? m_view->coverRect() : m_view->pageRect()).translated(m_view->mapTo(m_pages, QPoint(0, 0)) - QPoint(0, readTop));
    const QColor paper = m_settings.paper();
    m_view->setProvider(nullptr, QColor(), QString());
    delete m_provider;
    m_doc.reset();
    m_bookId.clear();
    setWindowTitle(QString());
    setShowingLibrary(true);
    m_shelf->setSelectedIds({id});
    m_shelf->setFocus();
    if (animate) {
        const QRect shelfRect = m_shelf->globalRect(id);
        if (shelfRect.isEmpty())
            return;
        const QRect to(m_pages->mapFromGlobal(shelfRect.topLeft()) - QPoint(0, readTop), shelfRect.size());
        QPixmap cover = m_shelf->coverPixmap(id, int(page.height()));
        if (onBack) {
            QPixmap plain(page.size().toSize() * devicePixelRatioF());
            plain.setDevicePixelRatio(devicePixelRatioF());
            QPainter painter(&plain);
            QLinearGradient leather(0, 0, page.width(), page.height());
            leather.setColorAt(0, backBoard.lighter(108));
            leather.setColorAt(1, backBoard.darker(118));
            painter.fillRect(QRectF(QPointF(0, 0), page.size()), leather);
            painter.end();
            cover = plain;
        }
        const Book *b = Library::instance()->find(id);
        QColor board = b && b->color.isValid() ? b->color.darker(170) : QColor(80, 30, 20);
        auto *anim = new OpenAnimation(m_pages, before, cover, to, page, paper, board, false, !wasClosed);
        if (!wasClosed)
            anim->setRibbon(ribbon);
        anim->setGeometry(readArea);
        connect(anim, &OpenAnimation::finished, anim, &QObject::deleteLater);
        anim->start(650);
    }
}

void MainWindow::onPageChanged()
{
    if (!m_provider)
        return;
    const PageRef cur = m_view->current();
    const int number = m_provider->pageNumber(cur);
    const int total = m_provider->pageTotal();
    const double progress = m_provider->progress(cur);
    QString text;
    if (number > 0 && total > 0) {
        const int shown = qMax(number, m_provider->pageNumber(m_view->lastShown()));
        text = shown != number ? tr("Pages %1–%2 of %3").arg(number).arg(shown).arg(total) : tr("Page %1 of %2").arg(number).arg(total);
    } else {
        text = tr("Counting pages…");
    }
    if (m_view->isClosedAtBack())
        text = tr("Back cover");
    else if (m_view->isClosed())
        text = tr("Cover");
    // Reading time: what passed since the last page, unless it was a long pause.
    const QString position = m_view->currentPosition();
    if (m_activity.isValid() && !position.isEmpty() && position != m_lastPosition && !m_lastPosition.isEmpty()) {
        const qint64 secs = m_activity.elapsed() / 1000;
        if (secs <= 300) {
            m_pendingSeconds += secs;
            m_pendingPages += m_view->isTwoPages() ? 2 : 1;
        }
    }
    if (position != m_lastPosition) {
        m_lastPosition = position;
        m_activity.restart();
    }
    QString left;
    if (const Book *b = Library::instance()->find(m_bookId)) {
        const qint64 seconds = b->readSeconds + m_pendingSeconds;
        const int pages = b->pagesTurned + m_pendingPages;
        if (pages >= 10 && total > 0 && number > 0) {
            const double perPage = double(seconds) / pages;
            left = QStringLiteral(" · ") + tr("about %1 left").arg(durationText(qint64(perPage * qMax(0, total - number))));
        }
    }
    m_pageLabel->setText(QStringLiteral("%1 · %2%%3").arg(text).arg(qRound(progress * 100)).arg(left));
    const QString chapter = m_view->isClosed() ? QString() : m_provider->chapterTitle(cur);
    m_chapterLabel->setText(chapter);
    m_panel->setCurrentChapterTitle(chapter);
    if (!m_slider->isSliderDown())
        m_slider->setValue(qRound(progress * 1000));
    m_prevAct->setEnabled(m_view->canGoPrevious());
    m_nextAct->setEnabled(m_view->canGoNext());
    // The bookmark button shows whether this page is kept.
    bool marked = false;
    if (const Book *b = Library::instance()->find(m_bookId))
        for (const Bookmark &m : b->bookmarks)
            marked = marked || m_provider->fromPosition(m.position) == cur
                     || (m_view->isTwoPages() && m_provider->next(cur) == m_provider->fromPosition(m.position));
    m_bookmarkAct->setChecked(marked);
    m_bookmarkAct->setIcon(themeIcon(marked ? QStringLiteral("bookmark-on") : QStringLiteral("bookmark")));
    m_saveTimer->start();
}

void MainWindow::saveProgress()
{
    if (!m_provider || m_bookId.isEmpty())
        return;
    const Book *b = Library::instance()->find(m_bookId);
    if (!b)
        return;
    Book copy = *b;
    copy.position = m_view->currentPosition();
    copy.progress = m_provider->progress(m_view->current());
    copy.lastOpened = QDateTime::currentDateTime();
    if (m_view->atEnd())
        copy.finished = true;
    copy.readSeconds += m_pendingSeconds;
    copy.pagesTurned += m_pendingPages;
    m_pendingSeconds = 0;
    m_pendingPages = 0;
    Library::instance()->update(copy);
}

void MainWindow::toggleBookmark()
{
    if (!m_provider)
        return;
    const Book *b = Library::instance()->find(m_bookId);
    if (!b)
        return;
    Book copy = *b;
    const PageRef cur = m_view->current();
    bool removed = false;
    for (int i = copy.bookmarks.size() - 1; i >= 0; --i) {
        const PageRef at = m_provider->fromPosition(copy.bookmarks.at(i).position);
        if (at == cur || (m_view->isTwoPages() && m_provider->next(cur) == at)) {
            copy.bookmarks.removeAt(i);
            removed = true;
        }
    }
    if (!removed) {
        Bookmark m;
        m.position = m_view->currentPosition();
        const QString chapter = m_provider->chapterTitle(cur);
        const QString words = m_provider->snippet(cur);
        m.label = chapter.isEmpty() ? words : (words.isEmpty() ? chapter : chapter + QStringLiteral(" — ") + words);
        m.progress = m_provider->progress(cur);
        m.created = QDateTime::currentDateTime();
        copy.bookmarks << m;
        std::sort(copy.bookmarks.begin(), copy.bookmarks.end(), [](const Bookmark &a, const Bookmark &b) { return a.progress < b.progress; });
    }
    Library::instance()->update(copy);
    m_panel->setBookmarks(copy.bookmarks);
    onPageChanged();
}

void MainWindow::applyReaderSettings()
{
    m_settings.save();
    m_fontSizeLabel->setText(QStringLiteral("%1 px").arg(m_settings.fontSize));
    m_view->setSettings(m_settings);
}

void MainWindow::goToPage()
{
    if (!m_provider)
        return;
    const int total = m_provider->pageTotal();
    bool ok = false;
    if (total > 0) {
        const int current = qMax(1, m_provider->pageNumber(m_view->current()));
        const int n = QInputDialog::getInt(this, tr("Go to page"), tr("Page (1–%1)").arg(total), current, 1, total, 1, &ok);
        if (ok)
            m_view->goTo(m_provider->atProgress(total > 1 ? double(n - 1) / (total - 1) : 0));
    } else {
        const int pct = QInputDialog::getInt(this, tr("Go to"), tr("Position in the book (%)"), qRound(m_provider->progress(m_view->current()) * 100), 0, 100, 1, &ok);
        if (ok)
            m_view->goTo(m_provider->atProgress(pct / 100.0));
    }
}

void MainWindow::runSearch(const QString &text)
{
    if (!m_provider)
        return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QList<SearchHit> hits = m_provider->search(text);
    m_provider->setHighlight(text);
    QApplication::restoreOverrideCursor();
    m_panel->setResults(text, hits);
    m_contentsAct->setChecked(true);
    m_panel->showPage(ReaderPanel::Search);
    if (!hits.isEmpty())
        m_view->goToPosition(hits.first().position);
}

void MainWindow::toggleFullScreen()
{
    if (isFullScreen()) {
        showNormal();
        m_readRibbon->setCollapsed(m_ribbonWasCollapsed);
        m_fullScreenAct->setChecked(false);
    } else {
        m_ribbonWasCollapsed = m_readRibbon->isCollapsed();
        m_readRibbon->setCollapsed(true);
        showFullScreen();
        m_fullScreenAct->setChecked(true);
    }
}

QList<Highlight> MainWindow::currentHighlights() const
{
    const Book *b = Library::instance()->find(m_bookId);
    return b ? b->highlights : QList<Highlight>();
}

void MainWindow::storeHighlights(const QList<Highlight> &highlights)
{
    const Book *b = Library::instance()->find(m_bookId);
    if (!b || !m_provider)
        return;
    Book copy = *b;
    QList<Highlight> sorted = highlights;
    std::sort(sorted.begin(), sorted.end(), [](const Highlight &a, const Highlight &b) {
        return a.chapter != b.chapter ? a.chapter < b.chapter : a.from < b.from;
    });
    copy.highlights = sorted;
    Library::instance()->update(copy);
    m_provider->setHighlights(sorted);
    m_view->setHighlights(sorted);
    m_panel->setHighlights(sorted);
}

namespace {

QIcon colorDot(const QString &name)
{
    QPixmap dot(32, 32);
    dot.fill(Qt::transparent);
    QPainter p(&dot);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0, 0, 0, 70), 1.5));
    p.setBrush(PageProvider::highlightColor(name));
    p.drawEllipse(QRectF(5, 5, 22, 22));
    return QIcon(dot);
}

const QList<QPair<QString, const char *>> &highlightColors()
{
    static const QList<QPair<QString, const char *>> list{
        {QStringLiteral("yellow"), QT_TRANSLATE_NOOP("DBooks::MainWindow", "Yellow")},
        {QStringLiteral("green"), QT_TRANSLATE_NOOP("DBooks::MainWindow", "Green")},
        {QStringLiteral("blue"), QT_TRANSLATE_NOOP("DBooks::MainWindow", "Blue")},
        {QStringLiteral("pink"), QT_TRANSLATE_NOOP("DBooks::MainWindow", "Pink")},
    };
    return list;
}

} // namespace

void MainWindow::showSelectionMenu(const QPoint &globalPos)
{
    if (!m_provider || !m_view->hasSelection())
        return;
    Highlight h;
    h.chapter = m_view->selectionChapter();
    h.from = m_view->selectionFrom();
    h.to = m_view->selectionTo();
    h.text = m_provider->textRange(h.chapter, h.from, h.to).trimmed();
    h.created = QDateTime::currentDateTime();
    QMenu menu(this);
    for (const auto &c : highlightColors()) {
        menu.addAction(colorDot(c.first), tr("Highlight in %1").arg(tr(c.second).toLower()), this, [this, h, name = c.first] {
            Highlight mark = h;
            mark.color = name;
            QList<Highlight> marks = currentHighlights();
            marks << mark;
            storeHighlights(marks);
        });
    }
    menu.addAction(themeIcon(QStringLiteral("note")), tr("Add a note…"), this, [this, h] {
        bool ok = false;
        const QString note = QInputDialog::getMultiLineText(this, tr("Note"), QStringLiteral("“%1”").arg(h.text.left(200)), QString(), &ok);
        if (!ok)
            return;
        Highlight mark = h;
        mark.color = QStringLiteral("yellow");
        mark.note = note.trimmed();
        QList<Highlight> marks = currentHighlights();
        marks << mark;
        storeHighlights(marks);
    });
    menu.addSeparator();
    menu.addAction(themeIcon(QStringLiteral("copy")), tr("Copy"), this, [h] { QGuiApplication::clipboard()->setText(h.text); });
    menu.exec(globalPos);
    m_view->clearSelection();
}

void MainWindow::showHighlightMenu(int index, const QPoint &globalPos)
{
    QList<Highlight> marks = currentHighlights();
    if (index < 0 || index >= marks.size())
        return;
    QMenu menu(this);
    for (const auto &c : highlightColors()) {
        QAction *a = menu.addAction(colorDot(c.first), tr(c.second), this, [this, index, name = c.first] {
            QList<Highlight> m = currentHighlights();
            if (index < m.size()) {
                m[index].color = name;
                storeHighlights(m);
            }
        });
        a->setCheckable(true);
        a->setChecked(marks.at(index).color == c.first);
    }
    menu.addSeparator();
    menu.addAction(themeIcon(QStringLiteral("note")), marks.at(index).note.isEmpty() ? tr("Add a note…") : tr("Edit note…"), this,
                   [this, index] { editHighlightNote(index); });
    menu.addAction(themeIcon(QStringLiteral("copy")), tr("Copy"), this,
                   [text = marks.at(index).text] { QGuiApplication::clipboard()->setText(text); });
    menu.addAction(themeIcon(QStringLiteral("delete")), tr("Remove highlight"), this, [this, index] {
        QList<Highlight> m = currentHighlights();
        if (index < m.size()) {
            m.removeAt(index);
            storeHighlights(m);
        }
    });
    menu.exec(globalPos);
}

void MainWindow::editHighlightNote(int index)
{
    QList<Highlight> marks = currentHighlights();
    if (index < 0 || index >= marks.size())
        return;
    bool ok = false;
    const QString note = QInputDialog::getMultiLineText(this, tr("Note"), QStringLiteral("“%1”").arg(marks.at(index).text.left(200)),
                                                        marks.at(index).note, &ok);
    if (!ok)
        return;
    marks[index].note = note.trimmed();
    storeHighlights(marks);
}

void MainWindow::exportNotes()
{
    const Book *b = Library::instance()->find(m_bookId);
    if (!b)
        return;
    const QString path = QFileDialog::getSaveFileName(this, tr("Export notes"),
                                                      QDir::homePath() + QLatin1Char('/') + tr("Notes - %1").arg(b->title) + QStringLiteral(".md"),
                                                      tr("Markdown (*.md)"));
    if (path.isEmpty())
        return;
    QString md = QStringLiteral("# %1\n\n").arg(b->title);
    if (!b->authors.isEmpty())
        md += QStringLiteral("*%1*\n\n").arg(b->authorText());
    QString lastChapter;
    for (const Highlight &h : b->highlights) {
        const QString chapter = m_provider ? m_provider->chapterTitle(PageRef{h.chapter, 0}) : QString();
        if (!chapter.isEmpty() && chapter != lastChapter) {
            md += QStringLiteral("## %1\n\n").arg(chapter);
            lastChapter = chapter;
        }
        md += QStringLiteral("> %1\n\n").arg(h.text.simplified());
        if (!h.note.isEmpty())
            md += h.note + QStringLiteral("\n\n");
    }
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        f.write(md.toUtf8());
        DMessageManager::instance()->sendMessage(this, themeIcon(QStringLiteral("note")), tr("Notes exported to %1").arg(QFileInfo(path).fileName()));
    }
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && isFullScreen()) {
        toggleFullScreen();
        return;
    }
    DMainWindow::keyPressEvent(event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    saveProgress();
    Library::instance()->save();
    if (!isFullScreen())
        QSettings().setValue(QStringLiteral("window/geometry"), saveGeometry());
    DMainWindow::closeEvent(event);
}

} // namespace DBooks
