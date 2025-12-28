// SPDX-License-Identifier: GPL-3.0-or-later
// Side panel with the shelves of the library: all books, reading now,
// not started, finished, favourites and the user's own collections.
#pragma once

#include <QWidget>

class QListWidget;
class QListWidgetItem;

namespace DBooks {

class ShelvesPanel : public QWidget
{
    Q_OBJECT
public:
    enum Shelf { All, Reading, NotStarted, Finished, Favorites, Collection };

    explicit ShelvesPanel(QWidget *parent = nullptr);

    Shelf shelf() const { return m_shelf; }
    QString collection() const { return m_collection; }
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
    Shelf m_shelf = All;
    QString m_collection;
    bool m_rebuilding = false;
};

} // namespace DBooks
