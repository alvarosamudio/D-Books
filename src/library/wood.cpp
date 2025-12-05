// SPDX-License-Identifier: GPL-3.0-or-later
#include "wood.h"

#include <QCoreApplication>
#include <QHash>

#include <cmath>

namespace DBooks::Wood {

namespace {

// Value noise with smooth interpolation, tileable on a 256 lattice.
double lattice(int x, int y)
{
    quint32 h = quint32(x & 255) * 374761393u + quint32(y & 255) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return double(h & 0xffff) / 65535.0;
}

double noise(double x, double y)
{
    const int xi = int(std::floor(x)), yi = int(std::floor(y));
    const double fx = x - xi, fy = y - yi;
    const double sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const double a = lattice(xi, yi), b = lattice(xi + 1, yi);
    const double c = lattice(xi, yi + 1), d = lattice(xi + 1, yi + 1);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}

double fbm(double x, double y)
{
    double v = 0, amp = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += noise(x, y) * amp;
        x *= 2.03;
        y *= 2.03;
        amp *= 0.5;
    }
    return v;
}

QColor mix(const QColor &a, const QColor &b, double t)
{
    t = qBound(0.0, t, 1.0);
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                            float(a.blueF() + (b.blueF() - a.blueF()) * t));
}

QImage makeTexture(Kind kind, bool vertical)
{
    const Finish f = finish(kind);
    // Long along the grain.
    const int along = 512, across = 256;
    QImage img(vertical ? across : along, vertical ? along : across, QImage::Format_RGB32);
    const double seed = kind * 17.0;
    for (int j = 0; j < across; ++j) {
        for (int i = 0; i < along; ++i) {
            // u runs across the grain, v along it; warp u with noise for wavy lines.
            const double u = j / 256.0 * 8.0;
            const double v = i / 512.0 * 2.0;
            const double warp = fbm(u * 0.6 + seed, v * 1.5) * 3.2;
            const double rings = std::sin((u + warp) * 6.0) * 0.5 + 0.5;
            const double fine = fbm(u * 6.0, v * 0.6 + seed) ;
            double t = 0.55 * rings + 0.45 * fine;
            t = std::pow(t, 1.3);
            QColor c = mix(f.light, f.dark, t);
            // Pores: tiny dark streaks along the grain.
            if (noise(u * 40.0, v * 3.0 + seed) > 0.86)
                c = c.darker(112);
            const int x = vertical ? j : i, y = vertical ? i : j;
            img.setPixel(x, y, c.rgb());
        }
    }
    return img;
}

} // namespace

Finish finish(Kind kind)
{
    switch (kind) {
    case Walnut:
        return {QColor(92, 60, 40), QColor(58, 36, 22), QColor(122, 84, 56)};
    case Cherry:
        return {QColor(146, 70, 44), QColor(104, 44, 26), QColor(176, 98, 64)};
    case Maple:
        return {QColor(214, 178, 128), QColor(186, 146, 96), QColor(232, 204, 160)};
    case Ebony:
        return {QColor(44, 36, 34), QColor(26, 21, 20), QColor(66, 54, 50)};
    case Oak:
    default:
        return {QColor(176, 128, 80), QColor(140, 96, 56), QColor(204, 160, 108)};
    }
}

QString name(Kind kind)
{
    switch (kind) {
    case Walnut:
        return QCoreApplication::translate("DBooks::Wood", "Walnut");
    case Cherry:
        return QCoreApplication::translate("DBooks::Wood", "Cherry");
    case Maple:
        return QCoreApplication::translate("DBooks::Wood", "Maple");
    case Ebony:
        return QCoreApplication::translate("DBooks::Wood", "Ebony");
    case Oak:
    default:
        return QCoreApplication::translate("DBooks::Wood", "Oak");
    }
}

const QImage &texture(Kind kind, bool vertical)
{
    static QHash<int, QImage> cache;
    const int key = kind * 2 + (vertical ? 1 : 0);
    auto it = cache.find(key);
    if (it == cache.end())
        it = cache.insert(key, makeTexture(kind, vertical));
    return *it;
}

} // namespace DBooks::Wood
