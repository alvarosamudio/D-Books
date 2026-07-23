// SPDX-License-Identifier: GPL-3.0-or-later
// Sounds of the book: paper rustling when a page turns and a soft knock
// when the cover closes. They are synthesised once (filtered noise with an
// envelope) and written as small WAV files to the cache.
#pragma once

#include <QObject>

class QSoundEffect;

namespace DBooks {

class PageSound : public QObject
{
    Q_OBJECT
public:
    explicit PageSound(QObject *parent = nullptr);

    void setEnabled(bool enabled) { m_enabled = enabled; }
    bool isEnabled() const { return m_enabled; }
    void playPage();
    void playCover();

private:
    QSoundEffect *m_page[3] = {};
    QSoundEffect *m_cover = nullptr;
    int m_next = 0;
    bool m_enabled = true;
};

} // namespace DBooks
