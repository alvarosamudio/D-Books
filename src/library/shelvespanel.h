// SPDX-License-Identifier: GPL-3.0-or-later
// Side panel with the shelves of the library: all books, reading now,
// not started, finished, favourites and the user's own collections.
#pragma once

#include <QWidget>

class QListWidget;
class QListWidgetItem;
class QToolButton;
class QVariantAnimation;

namespace DBooks {

class ShelvesPanel : public QWidget
{
    Q_OBJECT
public:
    enum Shelf { All, Reading, NotStarted, Finished, Favorites, Collection };

    explicit ShelvesPanel(QWidget *parent = nullptr);

    Shelf shelf() const { return m_shelf; }
    QString collection() const { return m_collection; }
    // Narrow panel showing only the icons.
    void setCompact(bool compact, bool animate = true);
    bool isCompact() const { return m_compact; }
    // Recounts and rebuilds the list from the library.
    void refresh();

Q_SIGNALS:
    void shelfChanged();
    void newCollectionRequested();
    void renameCollectionRequested(const QString &name);
    void removeCollectionRequested(const QString &name);
    // Books dragged from the bookcase onto a collection are not supported;
    // this is emitted when a collection is chosen to receive the selection.
    void addSelectionToCollection(const QString &name);

private:
    void onCurrentChanged(QListWidgetItem *item);

    QListWidget *m_list;
    QToolButton *m_toggle;
    QToolButton *m_add;
    QVariantAnimation *m_widthAnim;
    bool m_compact = false;
    Shelf m_shelf = All;
    QString m_collection;
    bool m_rebuilding = false;
};

} // namespace DBooks
