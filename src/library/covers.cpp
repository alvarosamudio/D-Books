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

QFont sansFont(int pixelSize, int weight = QFont::Bold)
{
    QFont f;
    f.setFamilies({QStringLiteral("Noto Sans"), QStringLiteral("DejaVu Sans"), QStringLiteral("Liberation Sans"),
                   QStringLiteral("sans-serif")});
    f.setPixelSize(qMax(6, pixelSize));
    f.setWeight(QFont::Weight(weight));
    return f;
}

// Wraps text into at most maxLines lines inside width, making the font
// smaller (never under minPixels) until every word fits whole.
QStringList wrap(const QString &text, QFont &font, qreal width, int maxLines, int minPixels = 6)
{
    QStringList lines;
    for (;;) {
        const QFontMetricsF fm(font);
        lines.clear();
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
        for (const QString &l : std::as_const(lines))
            fits = fits && fm.horizontalAdvance(l) <= width;
        if (fits)
            return lines;
        if (font.pixelSize() <= minPixels)
            break;
        font.setPixelSize(qMax(minPixels, int(font.pixelSize() * 0.9)));
    }
    // Still too long at the smallest size: cut the last line.
    const QFontMetricsF fm(font);
    if (lines.size() > maxLines) {
        lines = lines.mid(0, maxLines);
        lines.last() += QStringLiteral(" …");
    }
    for (QString &l : lines)
        l = fm.elidedText(l, Qt::ElideRight, width);
    return lines;
}

// Draws lines one under the other from y, aligned in box; returns the
// y under the last one.
qreal drawLines(QPainter &p, const QStringList &lines, const QFont &font, const QRectF &box, Qt::Alignment align, qreal y,
                qreal leading = 1.0)
{
    const QFontMetricsF fm(font);
    p.setFont(font);
    for (const QString &l : lines) {
        p.drawText(QRectF(box.left(), y, box.width(), fm.height()), align | Qt::AlignVCenter, l);
        y += fm.height() * leading;
    }
    return y;
}

// The look of a drawn binding, from the book's subjects (EPUB subjects,
// FB2 genres) or, without them, from the book itself.
enum class Look { Classic, Band, Ornate, Modern, Noir, Playful };

Look lookFor(const Book &book, quint32 seed)
{
    const QString s = book.subjects.join(QLatin1Char(' ')).toLower();
    auto has = [&s](std::initializer_list<const char *> words) {
        for (const char *w : words)
            if (s.contains(QString::fromUtf8(w)))
                return true;
        return false;
    };
    if (has({"terror", "horror", "misterio", "mystery", "thriller", "policía", "policiac", "crime", "crimen", "noir",
             "suspense", "det_", "detective", "gótic", "gothic"}))
        return Look::Noir;
    if (has({"ciencia", "science", "sf_", "informática", "computer", "comp_", "programa", "tecnolog", "technolog",
             "negocio", "business", "econom", "autoayuda", "self-help", "psicolog", "psycholog", "sci_"}))
        return Look::Modern;
    if (has({"infantil", "child", "niños", "kids", "juvenil", "humor", "cocina", "cook", "receta", "recipe"}))
        return Look::Playful;
    if (has({"poesía", "poesia", "poetry", "poem", "romance", "love_", "fantas", "teatro", "drama", "clásic", "classic"}))
        return Look::Ornate;
    if (has({"historia", "history", "filosof", "philosoph", "religi", "ensayo", "essay", "biograf"}))
        return Look::Classic;
    static const Look any[] = {Look::Classic, Look::Band, Look::Ornate, Look::Modern, Look::Classic, Look::Band};
    return any[seed % 6];
}

// A second colour that goes with the cloth, for the modern bindings.
QColor accentFor(const QColor &base, quint32 seed)
{
    static const int turns[] = {35, 150, 180, 200, 320};
    const float hue = std::fmod(qMax(0.0f, base.hslHueF()) + turns[(seed >> 4) % 5] / 360.0f, 1.0f);
    const float light = base.lightnessF() < 0.45f ? 0.62f : 0.28f;
    return QColor::fromHslF(hue, 0.55f, light);
}

QString seriesText(const Book &book)
{
    if (book.series.isEmpty())
        return {};
    QString text = book.series;
    if (book.seriesIndex > 0)
        text += QStringLiteral(" · ") + QString::number(book.seriesIndex);
    return text;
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

// Everything a drawn binding is painted from.
struct Canvas {
    QPainter &p;
    QRectF r;
    qreal u; // a hundredth of the width
    const Book &book;
    QColor base;
    quint32 seed;
};

// Title, ornament and author of the bound looks, centred; the title block
// sits around centreY. Returns nothing: the caller draws frames first.
void paintBoundText(Canvas &c, const QColor &ink, qreal centreY, bool ornament = true)
{
    QPainter &p = c.p;
    const qreal u = c.u;
    const QRectF box(13 * u, 0, c.r.width() - 26 * u, 0);
    const QString series = seriesText(c.book);
    QFont tf = serifFont(int((c.book.title.size() <= 14 ? 13 : 11) * u), QFont::Bold);
    const QStringList title = wrap(c.book.title, tf, box.width(), 5, int(5 * u));
    const QFontMetricsF tfm(tf);
    QFont sf = serifFont(int(4.2 * u), QFont::Normal);
    sf.setCapitalization(QFont::AllUppercase);
    sf.setLetterSpacing(QFont::PercentageSpacing, 112);
    const QFontMetricsF sfm(sf);
    const qreal block = title.size() * tfm.height() + (series.isEmpty() ? 0 : sfm.height() + 2 * u);
    qreal y = qMax(14 * u, centreY - block / 2);
    p.setPen(ink);
    if (!series.isEmpty()) {
        QColor soft = ink;
        soft.setAlphaF(0.8f);
        p.setPen(soft);
        y = drawLines(p, wrap(series, sf, box.width(), 1, int(3.5 * u)), sf, box, Qt::AlignHCenter, y) + 2 * u;
        p.setPen(ink);
    }
    y = drawLines(p, title, tf, box, Qt::AlignHCenter, y);
    // Ornament between title and author, then the author.
    const qreal oy = qMax(c.r.height() * 0.64, y + 5 * u);
    if (ornament) {
        p.setPen(QPen(ink, qMax<qreal>(0.8, u * 0.5)));
        p.drawLine(QPointF(c.r.width() * 0.32, oy), QPointF(c.r.width() * 0.45, oy));
        p.drawLine(QPointF(c.r.width() * 0.55, oy), QPointF(c.r.width() * 0.68, oy));
        p.setBrush(ink);
        p.drawEllipse(QPointF(c.r.width() * 0.5, oy), 1.6 * u, 1.6 * u);
        p.setBrush(Qt::NoBrush);
    }
    QFont af = serifFont(int(6.5 * u), QFont::Normal);
    af.setItalic(true);
    p.setPen(ink);
    drawLines(p, wrap(c.book.authorText(), af, box.width(), 2, int(4.5 * u)), af, box, Qt::AlignHCenter, oy + 5 * u);
}

// Gold on dark cloth, dark ink on light cloth.
QColor clothInk(const QColor &base)
{
    return base.lightnessF() < 0.55 ? gold() : QColor(40, 28, 20);
}

// A double gold frame.
void paintClassic(Canvas &c)
{
    paintCloth(c.p, c.r, c.base, c.seed);
    const QColor ink = clothInk(c.base);
    const qreal u = c.u;
    c.p.setBrush(Qt::NoBrush);
    c.p.setPen(QPen(ink, qMax<qreal>(1, u * 0.8)));
    c.p.drawRect(c.r.adjusted(7 * u, 7 * u, -7 * u, -7 * u));
    c.p.setPen(QPen(ink, qMax<qreal>(0.6, u * 0.35)));
    c.p.drawRect(c.r.adjusted(9.5 * u, 9.5 * u, -9.5 * u, -9.5 * u));
    paintBoundText(c, ink, c.r.height() * 0.36);
}

// A darker band across the upper half, ruled in gold, holding the title.
void paintBand(Canvas &c)
{
    paintCloth(c.p, c.r, c.base, c.seed);
    const QColor ink = clothInk(c.base);
    const qreal u = c.u, w = c.r.width(), h = c.r.height();
    const QRectF band(0, h * 0.18, w, h * 0.38);
    QColor fill = c.base.lightnessF() < 0.55 ? c.base.darker(135) : c.base.lighter(118);
    fill.setAlpha(220);
    c.p.fillRect(band, fill);
    c.p.setPen(QPen(ink, qMax<qreal>(1, u * 0.7)));
    for (const qreal y : {band.top(), band.bottom()})
        c.p.drawLine(QPointF(0, y), QPointF(w, y));
    c.p.setPen(QPen(ink, qMax<qreal>(0.6, u * 0.3)));
    for (const qreal y : {band.top() + 1.8 * u, band.bottom() - 1.8 * u})
        c.p.drawLine(QPointF(0, y), QPointF(w, y));
    paintBoundText(c, ink, band.center().y());
}

// Fine frame with scrolled corners and a fleuron over the title.
void paintOrnate(Canvas &c)
{
    paintCloth(c.p, c.r, c.base, c.seed);
    const QColor ink = clothInk(c.base);
    QPainter &p = c.p;
    const qreal u = c.u, w = c.r.width(), h = c.r.height();
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(ink, qMax<qreal>(0.6, u * 0.4)));
    p.drawRect(c.r.adjusted(8 * u, 8 * u, -8 * u, -8 * u));
    const qreal k = 15 * u;
    for (int i = 0; i < 4; ++i) {
        p.save();
        p.translate(i % 2 ? w - 5 * u : 5 * u, i / 2 ? h - 5 * u : 5 * u);
        p.scale(i % 2 ? -1 : 1, i / 2 ? -1 : 1);
        QPainterPath path;
        path.moveTo(0, k);
        path.lineTo(0, 0);
        path.lineTo(k, 0);
        // Two scrolls curling into the corner.
        path.moveTo(k * 1.15, 3 * u);
        path.cubicTo(k * 0.55, 3 * u, 3 * u, 3 * u, 3 * u, k * 0.55);
        path.cubicTo(3 * u, k * 0.85, 7.5 * u, k * 0.85, 7.5 * u, k * 0.6);
        path.moveTo(3 * u, k * 1.15);
        path.cubicTo(3 * u, k * 0.75, 6 * u, 6 * u, k * 0.6, 7.5 * u);
        p.setPen(QPen(ink, qMax<qreal>(0.8, u * 0.55), Qt::SolidLine, Qt::RoundCap));
        p.drawPath(path);
        p.setBrush(ink);
        p.drawEllipse(QPointF(7.5 * u, 7.5 * u), 1.1 * u, 1.1 * u);
        p.setBrush(Qt::NoBrush);
        p.restore();
    }
    // Fleuron: a diamond between two leaves.
    const QPointF f(w / 2, h * 0.15);
    QPainterPath leaf;
    leaf.moveTo(f + QPointF(-14 * u, 0));
    leaf.quadTo(f + QPointF(-8 * u, -4 * u), f + QPointF(-3 * u, 0));
    leaf.quadTo(f + QPointF(-8 * u, 4 * u), f + QPointF(-14 * u, 0));
    leaf.moveTo(f + QPointF(14 * u, 0));
    leaf.quadTo(f + QPointF(8 * u, -4 * u), f + QPointF(3 * u, 0));
    leaf.quadTo(f + QPointF(8 * u, 4 * u), f + QPointF(14 * u, 0));
    QPolygonF diamond{f + QPointF(0, -2.6 * u), f + QPointF(2 * u, 0), f + QPointF(0, 2.6 * u), f + QPointF(-2 * u, 0)};
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    p.drawPath(leaf);
    p.drawPolygon(diamond);
    p.setBrush(Qt::NoBrush);
    paintBoundText(c, ink, h * 0.38);
}

// Flat colour with a bold shape in a second colour; sans-serif type.
void paintModern(Canvas &c)
{
    QPainter &p = c.p;
    const qreal u = c.u, w = c.r.width(), h = c.r.height();
    QLinearGradient g(0, 0, 0, h);
    g.setColorAt(0, c.base.lighter(108));
    g.setColorAt(1, c.base.darker(112));
    p.fillRect(c.r, g);
    const QColor accent = accentFor(c.base, c.seed);
    const bool darkBase = c.base.lightnessF() < 0.5;
    const QColor ink = darkBase ? QColor(250, 248, 244) : QColor(26, 26, 30);
    p.save();
    p.setClipRect(c.r);
    p.setPen(Qt::NoPen);
    switch ((c.seed >> 8) % 3) {
    case 0: // a large disc rising from the right edge, with a ring around it
        p.setBrush(accent);
        p.drawEllipse(QPointF(w * 0.78, h * 0.27), w * 0.34, w * 0.34);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(accent, u * 0.8));
        p.drawEllipse(QPointF(w * 0.78, h * 0.27), w * 0.43, w * 0.43);
        break;
    case 1: // three diagonal stripes
        p.setBrush(accent);
        for (int i = 0; i < 3; ++i) {
            const qreal x = w * (0.35 + i * 0.2);
            QPolygonF stripe{{x, 0}, {x + w * 0.11, 0}, {x + w * 0.11 + h * 0.3, h * 0.48}, {x + h * 0.3, h * 0.48}};
            p.drawPolygon(stripe.translated(-h * 0.08, 0));
        }
        break;
    default: { // a grid of dots fading towards the title
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 7; ++col) {
                QColor dot = accent;
                dot.setAlphaF(float(1.0 - row * 0.12));
                p.setBrush(dot);
                p.drawEllipse(QPointF(w * 0.42 + col * w * 0.085, h * 0.06 + row * w * 0.085), w * 0.022, w * 0.022);
            }
        break;
    }
    }
    // A darker foot for the author.
    p.setPen(Qt::NoPen);
    p.fillRect(QRectF(0, h * 0.84, w, h * 0.16), QColor(0, 0, 0, darkBase ? 60 : 30));
    p.restore();

    const QRectF box(11 * u, 0, w - 22 * u, 0);
    p.setPen(ink);
    const QString series = seriesText(c.book);
    if (!series.isEmpty()) {
        QFont sf = sansFont(int(4 * u), QFont::DemiBold);
        sf.setCapitalization(QFont::AllUppercase);
        sf.setLetterSpacing(QFont::PercentageSpacing, 115);
        drawLines(p, wrap(series, sf, w * 0.4, 2, int(3.2 * u)), sf, QRectF(11 * u, 0, w * 0.4, 0), Qt::AlignLeft, 10 * u);
    }
    QFont tf = sansFont(int((c.book.title.size() <= 14 ? 14 : 11.5) * u), QFont::Black);
    const QStringList title = wrap(c.book.title, tf, box.width(), 5, int(5 * u));
    const QFontMetricsF tfm(tf);
    // The title stands on a short rule, above the foot.
    const qreal bottom = h * 0.80;
    const qreal top = qMax(h * 0.47, bottom - title.size() * tfm.height() * 0.92);
    drawLines(p, title, tf, box, Qt::AlignLeft, top, 0.92);
    p.fillRect(QRectF(box.left(), top - 4 * u, 12 * u, 1.4 * u), accent.lightnessF() > 0.3 ? accent : ink);
    QFont af = sansFont(int(4.6 * u), QFont::DemiBold);
    af.setCapitalization(QFont::AllUppercase);
    af.setLetterSpacing(QFont::PercentageSpacing, 112);
    const QStringList author = wrap(c.book.authorText(), af, box.width(), 2, int(3.4 * u));
    drawLines(p, author, af, box, Qt::AlignLeft, h * 0.92 - author.size() * QFontMetricsF(af).height() / 2);
}

// Night-dark cloth, silver rules and spaced capitals.
void paintNoir(Canvas &c)
{
    QPainter &p = c.p;
    const qreal u = c.u, w = c.r.width(), h = c.r.height();
    paintCloth(p, c.r, c.base.darker(170), c.seed);
    QRadialGradient vignette(QPointF(w / 2, h * 0.45), h * 0.75);
    vignette.setColorAt(0.4, QColor(0, 0, 0, 0));
    vignette.setColorAt(1, QColor(0, 0, 0, 150));
    p.fillRect(c.r, vignette);
    const QColor silver(214, 214, 220);
    const QColor red(178, 34, 40);
    p.setPen(QPen(silver, qMax<qreal>(0.6, u * 0.35)));
    for (const qreal y : {9 * u, 10.6 * u, h - 9 * u, h - 10.6 * u})
        p.drawLine(QPointF(9 * u, y), QPointF(w - 9 * u, y));
    const QRectF box(12 * u, 0, w - 24 * u, 0);
    const QString series = seriesText(c.book);
    QFont sf = sansFont(int(3.8 * u), QFont::Normal);
    sf.setCapitalization(QFont::AllUppercase);
    sf.setLetterSpacing(QFont::PercentageSpacing, 130);
    if (!series.isEmpty()) {
        p.setPen(silver);
        drawLines(p, wrap(series, sf, box.width(), 1, int(3 * u)), sf, box, Qt::AlignHCenter, 15 * u);
    }
    QFont tf = serifFont(int((c.book.title.size() <= 14 ? 11 : 9) * u), QFont::Normal);
    tf.setCapitalization(QFont::AllUppercase);
    tf.setLetterSpacing(QFont::PercentageSpacing, 118);
    const QStringList title = wrap(c.book.title, tf, box.width(), 5, int(4.5 * u));
    const QFontMetricsF tfm(tf);
    qreal y = h * 0.42 - title.size() * tfm.height() / 2;
    p.setPen(silver);
    y = drawLines(p, title, tf, box, Qt::AlignHCenter, y);
    // A thin red line with a drop under the title.
    const qreal ry = qMax(y + 5 * u, h * 0.62);
    p.setPen(QPen(red, qMax<qreal>(0.8, u * 0.5)));
    p.drawLine(QPointF(w * 0.38, ry), QPointF(w * 0.62, ry));
    p.setPen(Qt::NoPen);
    p.setBrush(red);
    QPainterPath drop;
    drop.moveTo(w / 2, ry + 1.5 * u);
    drop.cubicTo(w / 2 + 2.2 * u, ry + 5 * u, w / 2 + 1.6 * u, ry + 7 * u, w / 2, ry + 7 * u);
    drop.cubicTo(w / 2 - 1.6 * u, ry + 7 * u, w / 2 - 2.2 * u, ry + 5 * u, w / 2, ry + 1.5 * u);
    p.drawPath(drop);
    p.setBrush(Qt::NoBrush);
    QFont af = sansFont(int(4.4 * u), QFont::Normal);
    af.setCapitalization(QFont::AllUppercase);
    af.setLetterSpacing(QFont::PercentageSpacing, 125);
    p.setPen(silver);
    const QStringList author = wrap(c.book.authorText(), af, box.width(), 2, int(3.4 * u));
    drawLines(p, author, af, box, Qt::AlignHCenter, h - 16 * u - author.size() * QFontMetricsF(af).height());
}

// The bright version of a cloth colour for the playful bindings.
QColor playfulBase(const QColor &base)
{
    return QColor::fromHslF(qMax(0.0f, base.hslHueF()), qMax(0.45f, base.hslSaturationF()), qBound(0.48f, base.lightnessF(), 0.62f));
}

// Bright cloth scattered with confetti, a paper label for the title.
void paintPlayful(Canvas &c)
{
    QPainter &p = c.p;
    const qreal u = c.u, w = c.r.width(), h = c.r.height();
    const QColor base = playfulBase(c.base);
    QLinearGradient g(0, 0, w, h);
    g.setColorAt(0, base.lighter(112));
    g.setColorAt(1, base.darker(108));
    p.fillRect(c.r, g);
    const QRectF label(11 * u, h * 0.22, w - 22 * u, h * 0.40);
    const QRectF authorArea(6 * u, label.bottom() + 4 * u, w - 12 * u, 18 * u);
    // Confetti: dots, rings and little stars, kept off the label and the author.
    QRandomGenerator rng(c.seed);
    const QColor accent = accentFor(base, c.seed);
    const QColor colours[] = {QColor(255, 255, 255, 150), accent, accent.lighter(140), QColor(255, 214, 92)};
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 34; ++i) {
        const QPointF at(rng.bounded(w), rng.bounded(h));
        const qreal size = (1.2 + rng.bounded(2.2)) * u;
        if (label.adjusted(-size, -size, size, size).contains(at) || authorArea.adjusted(-size, -size, size, size).contains(at))
            continue;
        const QColor col = colours[rng.bounded(4)];
        switch (rng.bounded(3)) {
        case 0:
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(at, size, size);
            break;
        case 1:
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(col, u * 0.7));
            p.drawEllipse(at, size, size);
            break;
        default: {
            QPolygonF star;
            for (int k = 0; k < 10; ++k) {
                const qreal a = M_PI / 5 * k - M_PI / 2;
                const qreal rr = k % 2 ? size * 0.45 : size * 1.2;
                star << at + QPointF(std::cos(a) * rr, std::sin(a) * rr);
            }
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawPolygon(star);
        }
        }
    }
    // The label, a little lifted off the cloth.
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 45));
    p.drawRoundedRect(label.translated(0.6 * u, 1.2 * u), 6 * u, 6 * u);
    p.setBrush(QColor(252, 247, 236));
    p.drawRoundedRect(label, 6 * u, 6 * u);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(accent, u * 0.6, Qt::DashLine));
    p.drawRoundedRect(label.adjusted(2 * u, 2 * u, -2 * u, -2 * u), 4.5 * u, 4.5 * u);
    const QColor ink(46, 36, 30);
    const QRectF box(label.left() + 6 * u, 0, label.width() - 12 * u, 0);
    const QString series = seriesText(c.book);
    QFont sf = sansFont(int(3.8 * u), QFont::DemiBold);
    const QFontMetricsF sfm(sf);
    QFont tf = sansFont(int((c.book.title.size() <= 14 ? 12 : 10) * u), QFont::ExtraBold);
    const QStringList title = wrap(c.book.title, tf, box.width(), 4, int(4.5 * u));
    const QFontMetricsF tfm(tf);
    const qreal block = title.size() * tfm.height() + (series.isEmpty() ? 0 : sfm.height() + u);
    qreal y = label.center().y() - block / 2;
    if (!series.isEmpty()) {
        p.setPen(accent.darker(120));
        y = drawLines(p, wrap(series, sf, box.width(), 1, int(3 * u)), sf, box, Qt::AlignHCenter, y) + u;
    }
    p.setPen(ink);
    drawLines(p, title, tf, box, Qt::AlignHCenter, y);
    QFont af = sansFont(int(5.2 * u), QFont::DemiBold);
    const QColor authorInk = base.lightnessF() < 0.58 ? QColor(255, 255, 255) : ink;
    p.setPen(authorInk);
    drawLines(p, wrap(c.book.authorText(), af, w - 22 * u, 2, int(3.6 * u)), af, QRectF(11 * u, 0, w - 22 * u, 0),
              Qt::AlignHCenter, label.bottom() + 8 * u);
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
    Canvas c{p, r, r.width() / 100.0, book, base, seed};
    switch (lookFor(book, seed)) {
    case Look::Classic:
        paintClassic(c);
        break;
    case Look::Band:
        paintBand(c);
        break;
    case Look::Ornate:
        paintOrnate(c);
        break;
    case Look::Modern:
        paintModern(c);
        break;
    case Look::Noir:
        paintNoir(c);
        break;
    case Look::Playful:
        paintPlayful(c);
        break;
    }
    // Spine hinge on the left.
    const qreal u = c.u;
    QLinearGradient hinge(0, 0, 7 * u, 0);
    hinge.setColorAt(0, QColor(0, 0, 0, 90));
    hinge.setColorAt(0.6, QColor(255, 255, 255, 25));
    hinge.setColorAt(1, QColor(0, 0, 0, 0));
    p.fillRect(QRectF(0, 0, 7 * u, r.height()), hinge);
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
    QColor base = book.color.isValid() ? book.color : colorFor(book.title + book.authorText());
    // The same look as the drawn cover of the book.
    const quint32 seed = hashOf(book.id + book.title);
    const Look look = lookFor(book, seed);
    if (look == Look::Noir)
        base = base.darker(170);
    else if (look == Look::Playful)
        base = playfulBase(base);
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    QPainterPath shape;
    shape.addRoundedRect(rect, 2.5, 2.5);
    p->setClipPath(shape);
    const QColor lit = base.lighter(int(100 + light * 18));
    if (look == Look::Modern || look == Look::Playful) {
        p->fillRect(rect, lit);
    } else {
        paintCloth(*p, rect, lit, hashOf(book.id));
    }
    const qreal w = rect.width(), h = rect.height();
    const bool modern = look == Look::Modern;
    const QColor accent = accentFor(look == Look::Playful ? base : (book.color.isValid() ? book.color : base), seed);
    QColor ink = clothInk(base);
    if (look == Look::Noir)
        ink = QColor(214, 214, 220);
    else if (modern)
        ink = base.lightnessF() < 0.5 ? QColor(250, 248, 244) : QColor(26, 26, 30);
    else if (look == Look::Playful)
        ink = QColor(46, 36, 30);
    auto band = [&](qreal y, qreal width) {
        p->setPen(QPen(ink, width));
        p->drawLine(QPointF(rect.left() + 2, y), QPointF(rect.right() - 2, y));
    };
    // Title area along the spine (between head and tail decorations).
    qreal from = rect.top() + h * 0.13, to = rect.bottom() - h * 0.06;
    switch (look) {
    case Look::Classic:
    case Look::Ornate:
        to = rect.bottom() - h * 0.12;
        for (const qreal y : {rect.top() + h * 0.07, rect.bottom() - h * 0.07}) {
            band(y, 1.1);
            band(y + (y < rect.center().y() ? 3 : -3), 1.1);
        }
        if (look == Look::Ornate) {
            p->setPen(Qt::NoPen);
            p->setBrush(ink);
            const QPointF d(rect.center().x(), rect.top() + h * 0.07 + 8);
            p->drawPolygon(QPolygonF{d + QPointF(0, -3), d + QPointF(2.2, 0), d + QPointF(0, 3), d + QPointF(-2.2, 0)});
        }
        break;
    case Look::Band: {
        // A darker label ruled in gold near the head.
        const QRectF label(rect.left(), rect.top() + h * 0.06, w, h * 0.1);
        p->fillRect(label, base.lightnessF() < 0.55 ? base.darker(140) : base.lighter(120));
        band(label.top(), 1.0);
        band(label.bottom(), 1.0);
        band(rect.bottom() - h * 0.06, 1.0);
        from = label.bottom() + h * 0.02;
        to = rect.bottom() - h * 0.09;
        break;
    }
    case Look::Modern:
        p->fillRect(QRectF(rect.left(), rect.top(), w, h * 0.1), accent);
        p->fillRect(QRectF(rect.left(), rect.bottom() - h * 0.06, w, h * 0.06), QColor(0, 0, 0, 50));
        from = rect.top() + h * 0.13;
        to = rect.bottom() - h * 0.08;
        break;
    case Look::Noir:
        band(rect.top() + h * 0.05, 0.8);
        band(rect.bottom() - h * 0.05, 0.8);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(178, 34, 40));
        p->drawEllipse(QPointF(rect.center().x(), rect.top() + h * 0.09), 1.8, 1.8);
        from = rect.top() + h * 0.13;
        to = rect.bottom() - h * 0.08;
        break;
    case Look::Playful: {
        // The title on a paper label.
        const QRectF label = QRectF(rect.left() + 2.5, rect.top() + h * 0.1, w - 5, h * 0.8);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(252, 247, 236));
        p->drawRoundedRect(label, 3, 3);
        p->setBrush(accent);
        p->drawEllipse(QPointF(rect.center().x(), rect.top() + h * 0.05), 2.4, 2.4);
        p->drawEllipse(QPointF(rect.center().x(), rect.bottom() - h * 0.05), 2.4, 2.4);
        from = label.top() + 4;
        to = label.bottom() - 4;
        break;
    }
    }
    // Rounded back: shade towards both edges, highlight left of centre.
    QLinearGradient round(rect.topLeft(), rect.topRight());
    round.setColorAt(0.0, QColor(0, 0, 0, 110));
    round.setColorAt(0.18, QColor(0, 0, 0, 20));
    round.setColorAt(0.38, QColor(255, 255, 255, 46));
    round.setColorAt(0.62, QColor(255, 255, 255, 0));
    round.setColorAt(1.0, QColor(0, 0, 0, 120));
    p->fillRect(rect, round);

    // Title running from head to tail, then the author's surname.
    p->translate(rect.left() + w / 2, (from + to) / 2);
    p->rotate(90);
    const qreal length = to - from;
    const bool sans = modern || look == Look::Playful;
    QFont f = sans ? sansFont(int(qBound<qreal>(8, w * 0.4, 14)), QFont::Bold)
                   : serifFont(int(qBound<qreal>(8, w * 0.42, 15)), look == Look::Noir ? QFont::Normal : QFont::DemiBold);
    if (look == Look::Noir) {
        f.setCapitalization(QFont::AllUppercase);
        f.setLetterSpacing(QFont::PercentageSpacing, 115);
    }
    QFontMetricsF fm(f);
    QString title = book.title;
    const QString author = book.authors.isEmpty() ? QString() : book.authors.first().section(QLatin1Char(' '), -1);
    const qreal titleSpace = author.isEmpty() ? length : length * 0.72;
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
        QFont af = sans ? sansFont(qMax(7, int(f.pixelSize() * 0.75)), QFont::Normal)
                        : serifFont(qMax(7, int(f.pixelSize() * 0.8)), QFont::Normal);
        af.setItalic(!sans && look != Look::Noir);
        if (look == Look::Noir)
            af.setCapitalization(QFont::AllUppercase);
        p->setFont(af);
        const QFontMetricsF afm(af);
        p->drawText(QRectF(start + titleSpace, -w / 2, length - titleSpace, w), Qt::AlignVCenter | Qt::AlignRight,
                    afm.elidedText(author, Qt::ElideRight, length - titleSpace - 6));
    }
    p->restore();
}

} // namespace DBooks::Covers
