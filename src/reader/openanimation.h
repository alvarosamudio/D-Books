// SPDX-License-Identifier: GPL-3.0-or-later
// The book leaving the shelf: its cover flies to the middle of the window
// and swings open on its spine, showing the first page; closing plays it
// backwards.
#pragma once

#include <QPixmap>
#include <QVariantAnimation>
#include <QWidget>

namespace DBooks {

class OpenAnimation : public QWidget
{
    Q_OBJECT
public:
    // from: where the cover is (in parent coordinates); to: the right page area.
    // background: picture of the view being left, faded out as the book opens.
    OpenAnimation(QWidget *parent, const QPixmap &background, const QPixmap &cover, const QRectF &from, const QRectF &to,
                  const QColor &paper, const QColor &board, bool opening, bool swing = true);
    void start(int ms = 750);
    // The ribbon bookmark hanging out at the foot of the book (none if invalid).
    void setRibbon(const QColor &color) { m_ribbon = color; }

Q_SIGNALS:
    void finished();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QPixmap m_background;
    QPixmap m_cover;
    QRectF m_from, m_to;
    QColor m_paper, m_board;
    QColor m_ribbon;
    bool m_opening;
    bool m_swing;
    qreal m_t = 0;
    QVariantAnimation m_anim;
};

} // namespace DBooks
