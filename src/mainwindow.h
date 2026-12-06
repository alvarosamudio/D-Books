// SPDX-License-Identifier: GPL-3.0-or-later
// Main window: the bookcase (library) and the reader, each with its own
// ribbon whose tabs sit in the middle of the title bar.
#pragma once

#include "library.h"
#include "readersettings.h"
#include "shelfview.h"

#include <QElapsedTimer>
#include <QPointer>

#include <DMainWindow>

#include <memory>

class QActionGroup;
class QFontComboBox;
class QLabel;
class QSlider;
class QStackedWidget;

namespace Dtk::Widget {
class DSearchEdit;
class DSpinner;
} // namespace Dtk::Widget

namespace DBooks {

class BookDocument;
class BookView;
class PageProvider;
class ReaderPanel;
class RibbonBar;
class ShelvesPanel;
class TitlebarCenter;

class MainWindow : public Dtk::Widget::DMainWindow
{
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

    // Files given on the command line: added to the library, the first one opened.
    void openFromCommandLine(const QStringList &paths);

protected:
    void closeEvent(QCloseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QWidget *buildLibraryPage();
    QWidget *buildReaderPage();
    void buildLibraryRibbon();
    void buildReaderRibbon();
    void buildMenu();
    QAction *action(const QString &icon, const QString &text, const QString &tip = QString(), const QString &name = QString());

    // Library.
    void refreshShelf();
    QList<Book> visibleBooks() const;
    void updateLibraryActions();
    void addBooks();
    void addFolder();
    void removeSelected();
    void editSelected();
    void toggleFavorite();
    void toggleFinished();
    void startOver();
    void addSelectionToCollection(const QString &name);
    void newCollection(bool addSelection);
    void continueReading();
    void setShowingLibrary(bool library);

    // Reader.
    void openBook(const QString &id, bool animate);
    // ribbonLaid: the ribbon bookmark is already in place (it is laid first).
    void closeBook(bool animate, bool ribbonLaid = false);
    void onPageChanged();
    void saveProgress();
    void toggleBookmark();
    void applyReaderSettings();
    void goToPage();
    void runSearch(const QString &text);
    void toggleFullScreen();
    // Highlights and notes.
    void showSelectionMenu(const QPoint &globalPos);
    void showHighlightMenu(int index, const QPoint &globalPos);
    void storeHighlights(const QList<Highlight> &highlights);
    void editHighlightNote(int index);
    void exportNotes();
    QList<Highlight> currentHighlights() const;

    // Pages.
    QStackedWidget *m_pages = nullptr;
    RibbonBar *m_libRibbon = nullptr;
    RibbonBar *m_readRibbon = nullptr;
    TitlebarCenter *m_libCenter = nullptr;
    TitlebarCenter *m_readCenter = nullptr;

    // Library widgets.
    ShelvesPanel *m_shelves = nullptr;
    ShelfView *m_shelf = nullptr;
    Dtk::Widget::DSearchEdit *m_librarySearch = nullptr;
    QLabel *m_libraryStatus = nullptr;
    Dtk::Widget::DSpinner *m_importSpinner = nullptr;
    QAction *m_openAct = nullptr;
    QAction *m_continueAct = nullptr;
    QAction *m_infoAct = nullptr;
    QAction *m_favoriteAct = nullptr;
    QAction *m_finishedAct = nullptr;
    QAction *m_unreadAct = nullptr;
    QAction *m_collectionAct = nullptr;
    QAction *m_removeAct = nullptr;
    QAction *m_coversAct = nullptr;
    QAction *m_spinesAct = nullptr;
    QAction *m_labelsAct = nullptr;
    QAction *m_panelAct = nullptr;
    QActionGroup *m_sortGroup = nullptr;
    bool m_shelfDirty = false;

    // Reader widgets.
    BookView *m_view = nullptr;
    ReaderPanel *m_panel = nullptr;
    QLabel *m_chapterLabel = nullptr;
    QLabel *m_pageLabel = nullptr;
    QSlider *m_slider = nullptr;
    Dtk::Widget::DSearchEdit *m_bookSearch = nullptr;
    QFontComboBox *m_fontBox = nullptr;
    QLabel *m_fontSizeLabel = nullptr;
    QAction *m_prevAct = nullptr;
    QAction *m_nextAct = nullptr;
    QAction *m_backAct = nullptr;
    QAction *m_forwardAct = nullptr;
    QAction *m_contentsAct = nullptr;
    QAction *m_bookmarkAct = nullptr;
    QAction *m_fullScreenAct = nullptr;
    QList<QAction *> m_textActions;
    QList<QAction *> m_fixedActions;
    QWidget *m_textTabWidgets = nullptr;

    ReaderSettings m_settings;
    std::shared_ptr<BookDocument> m_doc;
    QPointer<PageProvider> m_provider;
    QString m_bookId;
    QString m_pendingOpenHash;
    QTimer *m_saveTimer = nullptr;
    bool m_ribbonWasCollapsed = false;
    // Reading time not yet stored: active time between page turns (pauses
    // longer than five minutes are not counted).
    QElapsedTimer m_activity;
    qint64 m_pendingSeconds = 0;
    int m_pendingPages = 0;
    QString m_lastPosition;
};

} // namespace DBooks
