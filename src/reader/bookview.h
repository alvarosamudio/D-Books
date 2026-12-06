// SPDX-License-Identifier: GPL-3.0-or-later
// The open book on the desk: one page or a two-page spread with its covers
// and page edges. Pages turn with a paper curl that follows the pointer
// (drag a page corner) or plays by itself (keys, clicks, wheel); slide and
// fade are the alternatives.
#pragma once

#include "pageprovider.h"
#include "readersettings.h"

#include <QElapsedTimer>

#include <cmath>
#include <functional>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>

namespace DBooks {

class BookView : public QWidget
{
    Q_OBJECT
public:
    explicit BookView(QWidget *parent = nullptr);

    // cover: picture on the front board; closed: show the book closed first.
    void setProvider(PageProvider *provider, const QColor &boardColor, const QString &position,
                     const QImage &cover = QImage(), bool closed = false);
    PageProvider *provider() const { return m_provider; }
    void setSettings(const ReaderSettings &settings);

    // First page shown (left page of the spread, or the single page).
    PageRef current() const;
    // Last page shown (right page of the spread when there is one).
    PageRef lastShown() const { return m_spread.right.isValid() ? m_spread.right : m_spread.left; }
    // Empty while the book is closed on its front cover (it opens closed
    // again next time); closed on its back cover it keeps the last page.
    QString currentPosition() const { return m_closed && !m_atBack ? QString() : m_position; }
    void goTo(PageRef page);
    void goToPosition(const QString &position);
    bool canGoBack() const { return !m_back.isEmpty(); }
    bool canGoForward() const { return !m_forwardStack.isEmpty(); }
    bool canGoNext() const;
    bool canGoPrevious() const;
    bool isTwoPages() const { return m_two; }
    // Where the (right) page is drawn, in widget coordinates.
    QRectF pageRect() const { return m_rightRect; }
    // The front cover of the closed book, in widget coordinates.
    QRectF coverRect() const;
    bool isClosed() const { return m_closed; }
    // Closed after the last page, showing its back cover.
    bool isClosedAtBack() const { return m_closed && m_atBack; }
    // On the last pages, or closed after them.
    bool atEnd() const;
    QColor boardColor() const { return m_board; }

    // The ribbon bookmark marks where reading stopped: it lies on the pages
    // the book opens at, and slips away as soon as another page is turned.
    // placeRibbon lays it down in the pages shown, then calls done.
    void placeRibbon(std::function<void()> done);
    bool isPlacingRibbon() const { return m_placingRibbon; }
    QColor ribbonColor() const;
    // Length of the book in printed pages: the block of pages is as thick.
    void setBookLength(int pages) { m_length = pages; update(); }

    // Text selection (reflowable books): drag over the text; page turns are
    // dragged from the page corners and outer edges.
    bool hasSelection() const { return m_selFrom >= 0 && m_selTo > m_selFrom; }
    int selectionChapter() const { return m_selRef.chapter; }
    int selectionFrom() const { return qMin(m_selFrom, m_selTo); }
    int selectionTo() const { return qMax(m_selFrom, m_selTo); }
    void clearSelection();
    // Marked passages, to recognise clicks on them.
    void setHighlights(const QList<Highlight> &highlights) { m_marks = highlights; }

    // Fixed-layout zoom (1 = whole page).
    double zoom() const { return m_zoom; }
    void setZoom(double zoom);

public Q_SLOTS:
    void next();
    void previous();
    void goFirst();
    // Back and forward through the jumps (links, contents, search, bookmarks).
    void goBack();
    void goForward();
    void goLast();

Q_SIGNALS:
    void currentChanged();
    void historyChanged();
    // Ctrl+wheel over reflowable text: +1 larger, -1 smaller.
    void textSizeStep(int step);
    // Text was selected (global position: where to show the menu).
    void selectionFinished(const QPoint &globalPos);
    // A marked passage was clicked.
    void highlightClicked(int index, const QPoint &globalPos);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    struct Spread {
        PageRef left;
        PageRef right;
        bool wide = false; // one wide page across both (comic double pages)
        bool isValid() const { return left.isValid() || right.isValid(); }
        bool operator==(const Spread &o) const { return left == o.left && right == o.right && wide == o.wide; }
    };
    enum class Face { Page, Blank, Endpaper };

    Spread spreadAt(PageRef page) const;
    Spread following(const Spread &s) const;
    Spread preceding(const Spread &s) const;
    PageRef firstOf(const Spread &s) const { return s.left.isValid() ? s.left : s.right; }

    void computeGeometry();
    // Spreads of a fixed-layout book, built once from its page sizes.
    void rebuildFixedSpreads();
    void applyPageSize();
    void onLayoutChanged();
    void setCurrentSpread(const Spread &s);

    // Turning.
    void startTurn(bool forward);
    void finishTurn();
    QPointF cornerPath(qreal t) const;
    QPointF constrain(QPointF p) const;
    qreal tFromPoint(const QPointF &p) const;

    // Painting.
    void paintDesk(QPainter &p);
    void paintBookBase(QPainter &p, const Spread &s, qreal dx);
    void paintFace(QPainter &p, const QRectF &rect, PageRef ref, Face face);
    void paintSpread(QPainter &p, const Spread &s, qreal dx);
    void paintGutter(QPainter &p, qreal dx);
    void paintCurl(QPainter &p, const QPointF &corner);
    // The closed book (open = 0) or one of its boards turning on the spine:
    // the front one, or the back one after the last page (m_atBack).
    void paintBoard(QPainter &p, qreal open);
    void startBoard(bool opening, bool back = false);
    // Stops a board turn at once, leaving the book open.
    void dropBoard();
    // The ribbon slips out of the pages being left.
    void liftRibbon();
    void paintRibbon(QPainter &p);
    QImage pageImage(PageRef ref, const QRectF &rect);
    // Point as fractions of the page shown in rect (fixed pages keep their proportions).
    QPointF pageFraction(const QRectF &rect, PageRef ref, const QPointF &pos) const;
    Face faceFor(const Spread &s, bool right) const;
    // Where dragging turns the page instead of selecting text.
    bool inTurnZone(const QPointF &pos) const;
    // Page under a point (and its rect), or an invalid page.
    PageRef pageAt(const QPointF &pos, QRectF *rect) const;

    QPointer<PageProvider> m_provider;
    class PageSound *m_sound = nullptr;
    QImage m_cover;
    QList<Spread> m_fixedSpreads;
    QList<int> m_spreadOfPage;
    QList<bool> m_widePage;
    qreal m_typicalAspect = 0;
    ReaderSettings::Turn m_turnStyle = ReaderSettings::Curl; // of the turn in progress
    int m_length = 300;
    // Thickness of the whole block of pages, in pixels.
    qreal blockThickness() const { return qBound<qreal>(3, 2 + std::sqrt(qMax(1, m_length)) * 0.3, 20); }
    QList<Highlight> m_marks;
    PageRef m_selRef;
    QRectF m_selPage;
    int m_selFrom = -1;
    int m_selTo = -1;
    bool m_selecting = false;
    bool m_selectCandidate = false;
    bool m_closed = false;
    bool m_atBack = false; // the closed or turning board is the back one
    bool m_boardTurning = false;
    bool m_boardOpening = true;
    qreal m_boardT = 0; // 0 = closed, 1 = open
    QVariantAnimation m_boardAnim;
    qreal m_ribbonT = 0; // how much of the ribbon lies on the pages (0..1)
    bool m_placingRibbon = false;
    std::function<void()> m_ribbonDone;
    QVariantAnimation m_ribbonAnim;
    ReaderSettings m_settings;
    QColor m_board;
    Spread m_spread;
    QString m_position;
    QStringList m_back;
    QStringList m_forwardStack;
    bool m_two = true;
    QRectF m_leftRect, m_rightRect; // pages (in single mode only the right one)
    double m_zoom = 1;
    QPointF m_pan;
    QTimer m_resizeTimer;

    // Turn in progress, always seen as "from spread A to spread B" (forward).
    bool m_turning = false;
    Spread m_a, m_b;
    bool m_forward = true;
    qreal m_t = 0;           // 0 = A shown, 1 = B shown
    bool m_cornerTop = false;
    bool m_useCorner = false; // dragged / settling corner instead of the path
    QPointF m_corner;
    QPointF m_settleFrom, m_settleTo;
    QVariantAnimation m_anim;
    int m_queued = 0;        // turns requested while one is running

    // Pointer.
    bool m_pressed = false;
    bool m_dragging = false;
    bool m_panning = false;
    bool m_dragForward = true;
    QPointF m_pressPos;
    QPointF m_lastPos;
    QElapsedTimer m_wheelClock;
    int m_wheelAccum = 0;
};

} // namespace DBooks
