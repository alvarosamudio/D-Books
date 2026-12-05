// SPDX-License-Identifier: GPL-3.0-or-later
#include "readersettings.h"

#include <QFontDatabase>
#include <QSettings>

#include <DGuiApplicationHelper>

namespace DBooks {

QColor ReaderSettings::paper() const
{
    switch (theme) {
    case Sepia:
        return QColor(244, 233, 210);
    case Night:
        return QColor(34, 33, 36);
    case Day:
    default:
        return QColor(253, 252, 248);
    }
}

QColor ReaderSettings::ink() const
{
    switch (theme) {
    case Sepia:
        return QColor(76, 56, 36);
    case Night:
        return QColor(206, 200, 190);
    case Day:
    default:
        return QColor(30, 30, 32);
    }
}

QColor ReaderSettings::link() const
{
    switch (theme) {
    case Night:
        return QColor(130, 170, 230);
    case Sepia:
        return QColor(140, 70, 30);
    case Day:
    default:
        return QColor(30, 90, 170);
    }
}

QColor ReaderSettings::desk() const
{
    if (modernDesk) {
        // Neutral grey or near black, like the modern shelves.
        const bool dark = Dtk::Gui::DGuiApplicationHelper::instance()->themeType() == Dtk::Gui::DGuiApplicationHelper::DarkType;
        if (theme == Night || dark)
            return QColor(20, 20, 22);
        return QColor(206, 206, 210);
    }
    switch (theme) {
    case Sepia:
        return QColor(120, 92, 66);
    case Night:
        return QColor(18, 18, 20);
    case Day:
    default:
        return QColor(96, 76, 60);
    }
}

QString ReaderSettings::effectiveFont() const
{
    if (!fontFamily.isEmpty())
        return fontFamily;
    static const QString serif = [] {
        const QStringList families = QFontDatabase::families();
        for (const QString &f : {QStringLiteral("Noto Serif"), QStringLiteral("Source Serif 4"), QStringLiteral("Liberation Serif"),
                                 QStringLiteral("DejaVu Serif")})
            if (families.contains(f))
                return f;
        return QStringLiteral("serif");
    }();
    return serif;
}

ReaderSettings ReaderSettings::load()
{
    QSettings s;
    s.beginGroup(QStringLiteral("reader"));
    ReaderSettings r;
    r.theme = Theme(qBound(0, s.value(QStringLiteral("theme"), int(r.theme)).toInt(), 2));
    r.pageLayout = PageLayout(qBound(0, s.value(QStringLiteral("layout"), int(r.pageLayout)).toInt(), 2));
    r.turn = Turn(qBound(0, s.value(QStringLiteral("turn"), int(r.turn)).toInt(), 3));
    r.turnMs = qBound(200, s.value(QStringLiteral("turnMs"), r.turnMs).toInt(), 2000);
    r.fontFamily = s.value(QStringLiteral("font")).toString();
    r.fontSize = qBound(9, s.value(QStringLiteral("fontSize"), r.fontSize).toInt(), 48);
    r.lineHeight = qBound(1.0, s.value(QStringLiteral("lineHeight"), r.lineHeight).toDouble(), 2.5);
    r.margins = qBound(0, s.value(QStringLiteral("margins"), r.margins).toInt(), 2);
    r.justify = s.value(QStringLiteral("justify"), r.justify).toBool();
    r.publisherStyles = s.value(QStringLiteral("publisherStyles"), r.publisherStyles).toBool();
    r.invertFixedAtNight = s.value(QStringLiteral("invertFixedAtNight"), r.invertFixedAtNight).toBool();
    r.sound = s.value(QStringLiteral("sound"), r.sound).toBool();
    return r;
}

void ReaderSettings::save() const
{
    QSettings s;
    s.beginGroup(QStringLiteral("reader"));
    s.setValue(QStringLiteral("theme"), int(theme));
    s.setValue(QStringLiteral("layout"), int(pageLayout));
    s.setValue(QStringLiteral("turn"), int(turn));
    s.setValue(QStringLiteral("turnMs"), turnMs);
    s.setValue(QStringLiteral("font"), fontFamily);
    s.setValue(QStringLiteral("fontSize"), fontSize);
    s.setValue(QStringLiteral("lineHeight"), lineHeight);
    s.setValue(QStringLiteral("margins"), margins);
    s.setValue(QStringLiteral("justify"), justify);
    s.setValue(QStringLiteral("publisherStyles"), publisherStyles);
    s.setValue(QStringLiteral("invertFixedAtNight"), invertFixedAtNight);
    s.setValue(QStringLiteral("sound"), sound);
}

} // namespace DBooks
