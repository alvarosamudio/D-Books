// SPDX-License-Identifier: GPL-3.0-or-later
// The bookcase: wooden shelves with the books standing on them, either
// showing their covers or their spines. Books lift when the pointer is over
// them; double click opens one.
#pragma once

#include "library.h"
#include "wood.h"

#include <QAbstractScrollArea>
#include <QElapsedTimer>
#include <QHash>
#include <QPixmap>
#include <QTimer>

namespace DBooks {

class ShelfView : public QAbstractScrollArea
{
    Q_OBJECT
public:
    enum class Mode { Covers, Spines };

    explicit ShelfView(QWidget *parent = nullptr);

    // Books already filtered and sorted, in shelf order.
    void setBooks(const QList<Book> &books);
    void setMode(Mode mode);
    Mode mode() const { return m_mode; }
    // 0 = small, 1 = medium, 2 = large.
    void setSizeLevel(int level);
    int sizeLevel() const { return m_size; }
    void setWood(Wood::Kind kind);
    Wood::Kind wood() const { return m_wood; }
    // Modern shelves: plain, in the light or dark colours of the app.
    void setModern(bool modern);
    bool isModern() const { return m_modern; }
    void setShowLabels(bool show);
    bool showLabels() const { return m_labels; }
    void setEmptyText(const QString &title, const QString &hint);

    QStringList selectedIds() const;
    void setSelectedIds(const QStringList &ids);
    // Where a book is drawn, in global coordinates (for the opening animation).
    QRect globalRect(const QString &id) const;
    // The picture shown for the book (cover in both modes), device pixels.
    QPixmap coverPixmap(const QString &id, int height) const;
    void invalidateCovers(const QString &id = QString());

Q_SIGNALS:
    void openRequested(const QString &id);
    void selectionChanged();
    void contextMenuRequested(const QPoint &globalPos);
    void filesDropped(const QStringList &paths);
    void removeRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    bool viewportEvent(QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void changeEvent(QEvent *event) override;

private:
    struct Item {
        Book book;
        QRectF rect;    // content coordinates (book standing on its shelf)
        int row = 0;
        qreal hover = 0;
        qreal target = 0;
        qreal aspect = 0.68;
    };
    struct Row {
        qreal top = 0;      // top of the space above the shelf
        qreal baseline = 0; // shelf surface the books stand on
    };

    void relayout();
    int itemAt(const QPoint &viewportPos) const;
    void setHovered(int index);
    void animateStep();
    void select(int index, Qt::KeyboardModifiers mods);
    void ensureVisible(int index);
    qreal bookHeight() const;
    QPixmap cachedCover(const Item &item, int height) const;

    void paintBackWall(QPainter &p, const QRectF &visible);
    void paintShelf(QPainter &p, const Row &row, qreal left, qreal right);
    void paintSides(QPainter &p);
    void paintCover(QPainter &p, const Item &item);
    void paintSpineItem(QPainter &p, const Item &item);
    void paintBadges(QPainter &p, const Item &item, const QRectF &r);
    void paintLabel(QPainter &p, const Item &item, const Row &row);
    void paintEmpty(QPainter &p);

    QList<Item> m_items;
    QList<Row> m_rows;
    QHash<QString, int> m_index;
    QStringList m_selected;
    int m_anchor = -1;
    int m_current = -1;
    int m_hovered = -1;
    Mode m_mode = Mode::Covers;
    int m_size = 1;
    Wood::Kind m_wood = Wood::Walnut;
    bool m_modern = false;
    bool darkTheme() const;
    bool m_labels = true;
    bool m_dropHover = false;
    qreal m_contentHeight = 0;
    QString m_emptyTitle;
    QString m_emptyHint;
    QTimer m_anim;
    QElapsedTimer m_clock;
    mutable QHash<QString, QPixmap> m_covers;
};

} // namespace DBooks
