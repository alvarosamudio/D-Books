// SPDX-License-Identifier: GPL-3.0-or-later
#include "covers.h"
#include "library.h"

#include <QFontDatabase>
#include <QGuiApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QTextLayout>

#include <cmath>

namespace DBooks::Covers {

namespace {

quint32 hashOf(const QString &s)
{
    quint32 h = 2166136261u;
    for (const QChar c : s) {
        h ^= c.unicode();
        h *= 16777619u;
    }
    return h;
}

QFont serifFont(int pixelSize, int weight = QFont::DemiBold)
{
    QFont f;
    f.setFamilies({QStringLiteral("Noto Serif"), QStringLiteral("DejaVu Serif"), QStringLiteral("Liberation Serif"),
                   QStringLiteral("serif")});
    f.setPixelSize(qMax(6, pixelSize));
    f.setWeight(QFont::Weight(weight));
    return f;
}

// Wraps text into at most maxLines lines inside width; shrinks the font if needed.
QStringList wrap(const QString &text, QFont &font, qreal width, int maxLines)
{
    for (int attempt = 0; attempt < 6; ++attempt) {
        const QFontMetricsF fm(font);
        QStringList lines;
        QString line;
        for (const QString &word : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            const QString candidate = line.isEmpty() ? word : line + QLatin1Char(' ') + word;
            if (fm.horizontalAdvance(candidate) <= width || line.isEmpty()) {
                line = candidate;
            } else {
                lines << line;
                line = word;
            }
        }
        if (!line.isEmpty())
            lines << line;
        bool fits = lines.size() <= maxLines;
        for (const QString &l : lines)
            fits = fits && fm.horizontalAdvance(l) <= width * 1.02;
        if (fits || attempt == 5) {
            if (lines.size() > maxLines) {
                lines = lines.mid(0, maxLines);
                lines.last() = fm.elidedText(lines.last() + QStringLiteral(" …"), Qt::ElideRight, width);
            }
            for (QString &l : lines)
                l = fm.elidedText(l, Qt::ElideRight, width);
            return lines;
        }
        font.setPixelSize(qMax(6, int(font.pixelSize() * 0.85)));
    }
    return {};
}

QColor gold()
{
    return QColor(222, 190, 120);
}

// Cloth weave: fine crossing lines in light and shade.
void paintCloth(QPainter &p, const QRectF &r, const QColor &base, quint32 seed)
{
    QLinearGradient g(r.topLeft(), r.bottomRight());
    g.setColorAt(0, base.lighter(112));
    g.setColorAt(1, base.darker(118));
    p.fillRect(r, g);
    QRandomGenerator rng(seed);
    const qreal step = qMax<qreal>(1.5, r.width() / 160.0);
    for (qreal y = r.top(); y < r.bottom(); y += step) {
        QColor c = (int(y / step) % 2) ? QColor(255, 255, 255, 10 + rng.bounded(8)) : QColor(0, 0, 0, 12 + rng.bounded(8));
        p.fillRect(QRectF(r.left(), y, r.width(), step * 0.5), c);
    }
    for (qreal x = r.left(); x < r.right(); x += step * 1.3) {
        QColor c(0, 0, 0, 6 + rng.bounded(6));
        p.fillRect(QRectF(x, r.top(), step * 0.4, r.height()), c);
    }
}

} // namespace

QColor dominantColor(const QImage &image)
{
    if (image.isNull())
        return QColor(120, 60, 40);
    const QImage small = image.scaled(24, 24, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    double r = 0, g = 0, b = 0, w = 0;
    for (int y = 0; y < small.height(); ++y) {
        for (int x = 0; x < small.width(); ++x) {
            const QColor c = QColor::fromRgb(small.pixel(x, y));
            const double weight = 0.2 + c.saturationF() * (1.0 - std::abs(c.lightnessF() - 0.5));
            r += c.redF() * weight;
            g += c.greenF() * weight;
            b += c.blueF() * weight;
            w += weight;
        }
    }
    QColor c = QColor::fromRgbF(float(r / w), float(g / w), float(b / w));
    // Keep spines readable: neither washed out nor black.
    float h, s, l;
    c.getHslF(&h, &s, &l);
    return QColor::fromHslF(h, qMin(1.0f, s * 1.15f), qBound(0.22f, l, 0.62f));
}

QColor colorFor(const QString &text)
{
    static const QList<QColor> cloth{
        QColor(122, 31, 38),  QColor(26, 58, 94),   QColor(31, 84, 61),  QColor(98, 66, 37),
        QColor(64, 42, 92),   QColor(140, 84, 30),  QColor(36, 36, 40),  QColor(15, 92, 100),
        QColor(150, 54, 42),  QColor(78, 92, 40),   QColor(110, 34, 72), QColor(44, 70, 120),
    };
    return cloth.at(int(hashOf(text) % quint32(cloth.size())));
}

QImage generated(const Book &book, const QSize &size)
{
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    const QColor base = book.color.isValid() ? book.color : colorFor(book.title + book.authorText());
    const quint32 seed = hashOf(book.id + book.title);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    const QRectF r(QPointF(0, 0), QSizeF(size));
    paintCloth(p, r, base, seed);
    const qreal u = r.width() / 100.0;
    const bool dark = base.lightnessF() < 0.55;
    const QColor ink = dark ? gold() : QColor(40, 28, 20);
    const int style = int(seed % 3);
    p.setPen(QPen(ink, qMax<qreal>(1, u * 0.8)));
    p.setBrush(Qt::NoBrush);
    if (style == 0) {
        // Double frame.
        p.drawRect(r.adjusted(7 * u, 7 * u, -7 * u, -7 * u));
        p.setPen(QPen(ink, qMax<qreal>(0.6, u * 0.35)));
        p.drawRect(r.adjusted(9.5 * u, 9.5 * u, -9.5 * u, -9.5 * u));
    } else if (style == 1) {
        // Band across the upper half holding the title.
        QColor band = ink;
        band.setAlpha(dark ? 50 : 40);
        p.fillRect(QRectF(0, r.height() * 0.2, r.width(), r.height() * 0.34), band);
        p.drawLine(QPointF(0, r.height() * 0.2), QPointF(r.width(), r.height() * 0.2));
        p.drawLine(QPointF(0, r.height() * 0.54), QPointF(r.width(), r.height() * 0.54));
    } else {
        // Corner ornaments.
        const qreal c = 14 * u;
        for (int i = 0; i < 4; ++i) {
            p.save();
            p.translate(i % 2 ? r.width() - 6 * u : 6 * u, i / 2 ? r.height() - 6 * u : 6 * u);
            p.scale(i % 2 ? -1 : 1, i / 2 ? -1 : 1);
            QPainterPath path;
            path.moveTo(0, c);
            path.lineTo(0, 0);
            path.lineTo(c, 0);
            path.moveTo(3 * u, c * 0.7);
            path.quadTo(3 * u, 3 * u, c * 0.7, 3 * u);
            p.drawPath(path);
            p.restore();
        }
    }
    // Spine hinge on the left.
    QLinearGradient hinge(0, 0, 7 * u, 0);
    hinge.setColorAt(0, QColor(0, 0, 0, 90));
    hinge.setColorAt(0.6, QColor(255, 255, 255, 25));
    hinge.setColorAt(1, QColor(0, 0, 0, 0));
    p.fillRect(QRectF(0, 0, 7 * u, r.height()), hinge);

    QFont tf = serifFont(int(11 * u), QFont::Bold);
    const QStringList titleLines = wrap(book.title, tf, r.width() - 26 * u, 4);
    const QFontMetricsF tfm(tf);
    qreal y = (style == 1 ? r.height() * 0.37 : r.height() * 0.34) - titleLines.size() * tfm.height() / 2;
    p.setFont(tf);
    p.setPen(ink);
    for (const QString &l : titleLines) {
        p.drawText(QRectF(10 * u, y, r.width() - 20 * u, tfm.height()), Qt::AlignCenter, l);
        y += tfm.height();
    }
    // Ornament between title and author.
    const qreal oy = r.height() * 0.64;
    p.setPen(QPen(ink, qMax<qreal>(0.8, u * 0.5)));
    p.drawLine(QPointF(r.width() * 0.32, oy), QPointF(r.width() * 0.45, oy));
    p.drawLine(QPointF(r.width() * 0.55, oy), QPointF(r.width() * 0.68, oy));
    p.setBrush(ink);
    p.drawEllipse(QPointF(r.width() * 0.5, oy), 1.6 * u, 1.6 * u);
    QFont af = serifFont(int(6.5 * u), QFont::Normal);
    af.setItalic(true);
    const QStringList authorLines = wrap(book.authorText(), af, r.width() - 26 * u, 2);
    const QFontMetricsF afm(af);
    y = r.height() * 0.70;
    p.setFont(af);
    for (const QString &l : authorLines) {
        p.drawText(QRectF(10 * u, y, r.width() - 20 * u, afm.height()), Qt::AlignCenter, l);
        y += afm.height();
    }
    p.end();
    return img;
}

QImage forBook(const Book &book, int height)
{
    QImage own;
    if (book.hasCover)
        own = Library::instance()->cover(book.id);
    if (!own.isNull())
        return own.scaledToHeight(height, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    return generated(book, QSize(qRound(height * 0.68), height));
}

void paintSpine(QPainter *p, const QRectF &rect, const Book &book, qreal light)
{
    const QColor base = book.color.isValid() ? book.color : colorFor(book.title + book.authorText());
    const quint32 seed = hashOf(book.id);
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    QPainterPath shape;
    shape.addRoundedRect(rect, 2.5, 2.5);
    p->setClipPath(shape);
    paintCloth(*p, rect, base.lighter(int(100 + light * 18)), seed);
    // Rounded back: shade towards both edges, highlight left of centre.
    QLinearGradient round(rect.topLeft(), rect.topRight());
    round.setColorAt(0.0, QColor(0, 0, 0, 110));
    round.setColorAt(0.18, QColor(0, 0, 0, 20));
    round.setColorAt(0.38, QColor(255, 255, 255, 46));
    round.setColorAt(0.62, QColor(255, 255, 255, 0));
    round.setColorAt(1.0, QColor(0, 0, 0, 120));
    p->fillRect(rect, round);
    const bool dark = base.lightnessF() < 0.55;
    const QColor ink = dark ? gold() : QColor(35, 25, 18);
    // Bands near head and tail.
    const int style = int(seed % 3);
    p->setPen(QPen(ink, 1.1));
    const qreal w = rect.width();
    auto band = [&](qreal y) {
        p->drawLine(QPointF(rect.left() + 2, y), QPointF(rect.right() - 2, y));
    };
    if (style != 2) {
        band(rect.top() + rect.height() * 0.07);
        band(rect.top() + rect.height() * 0.07 + 3);
        band(rect.bottom() - rect.height() * 0.07);
        band(rect.bottom() - rect.height() * 0.07 - 3);
    } else {
        QColor label = dark ? QColor(20, 14, 10, 150) : QColor(255, 250, 235, 170);
        p->fillRect(QRectF(rect.left() + 2, rect.top() + rect.height() * 0.08, w - 4, rect.height() * 0.1), label);
    }
    // Title running from head to tail.
    p->translate(rect.center());
    p->rotate(90);
    const qreal length = rect.height() * 0.70;
    QFont f = serifFont(int(qBound<qreal>(8, w * 0.42, 15)), QFont::DemiBold);
    QFontMetricsF fm(f);
    QString title = book.title;
    const QString author = book.authors.isEmpty() ? QString() : book.authors.first().section(QLatin1Char(' '), -1);
    qreal titleSpace = author.isEmpty() ? length : length * 0.72;
    while (f.pixelSize() > 8 && fm.horizontalAdvance(title) > titleSpace) {
        f.setPixelSize(f.pixelSize() - 1);
        fm = QFontMetricsF(f);
    }
    title = fm.elidedText(title, Qt::ElideRight, titleSpace);
    p->setFont(f);
    p->setPen(ink);
    const qreal start = -length / 2;
    p->drawText(QRectF(start, -w / 2, titleSpace, w), Qt::AlignVCenter | Qt::AlignLeft, title);
    if (!author.isEmpty()) {
        QFont af = serifFont(qMax(7, int(f.pixelSize() * 0.8)), QFont::Normal);
        af.setItalic(true);
        p->setFont(af);
        const QFontMetricsF afm(af);
        p->drawText(QRectF(start + titleSpace, -w / 2, length - titleSpace, w), Qt::AlignVCenter | Qt::AlignRight,
                    afm.elidedText(author, Qt::ElideRight, length - titleSpace - 6));
    }
    p->restore();
}

} // namespace DBooks::Covers
