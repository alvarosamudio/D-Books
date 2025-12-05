// SPDX-License-Identifier: GPL-3.0-or-later
// Procedural wood for the bookcase: grain textures and the colours of each
// finish (oak, walnut, cherry, maple, ebony).
#pragma once

#include <QColor>
#include <QImage>
#include <QString>

namespace DBooks::Wood {

enum Kind { Oak, Walnut, Cherry, Maple, Ebony };
constexpr int KindCount = 5;

struct Finish {
    QColor base;
    QColor dark;
    QColor light;
};

Finish finish(Kind kind);
QString name(Kind kind);
// Grain texture; vertical = grain running top to bottom (side boards, back).
const QImage &texture(Kind kind, bool vertical);

} // namespace DBooks::Wood
