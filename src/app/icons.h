// SPDX-License-Identifier: GPL-3.0-or-later
// D-Books' own monochrome icon set, drawn with QPainter on a 24x24 grid and
// painted with one colour so it always matches the text of the theme.
#pragma once

#include <QColor>
#include <QRectF>
#include <QString>

class QPainter;

namespace DBooks::Icons {

bool has(const QString &name);
// Paints the icon into rect with the given colour; returns false if unknown.
bool paint(QPainter *painter, const QString &name, const QRectF &rect, const QColor &color);

} // namespace DBooks::Icons
