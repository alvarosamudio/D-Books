// SPDX-License-Identifier: GPL-3.0-or-later
// Reading preferences shared by every book: paper theme, text settings,
// page layout and the page turn animation.
#pragma once

#include <QColor>
#include <QString>

namespace DBooks {

struct ReaderSettings {
    enum Theme { Day, Sepia, Night };
    enum PageLayout { Auto, Single, Double };
    enum Turn { Curl, Slide, Fade, None };

    Theme theme = Day;
    PageLayout pageLayout = Auto;
    Turn turn = Curl;
    int turnMs = 650;
    QString fontFamily;   // empty = the default book serif
    int fontSize = 17;    // pixels at 100 %
    double lineHeight = 1.45;
    int margins = 1;      // 0 narrow, 1 normal, 2 wide
    bool justify = true;
    bool publisherStyles = false;
    bool invertFixedAtNight = false;
    bool sound = true; // paper sound when pages turn
    bool modernDesk = false; // the desk follows the app (modern shelves)

    QColor paper() const;
    QColor ink() const;
    QColor link() const;
    QColor desk() const; // background around the book
    QString effectiveFont() const;

    static ReaderSettings load();
    void save() const;
};

} // namespace DBooks
