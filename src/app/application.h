// SPDX-License-Identifier: GPL-3.0-or-later
// Application setup shared by the whole program: DApplication metadata,
// translations, theme-tinted icons and a few developer aids.
#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

#include <DApplication>

class QMenu;
class QWidget;

namespace DBooks {

// Creates and configures the DApplication (metadata, icon, translations, theme).
Dtk::Widget::DApplication *createApplication(int &argc, char **argv);

// Brand colour (leather brown) used by the "Library" tab and highlights.
QColor accentColor();

QIcon appIcon();
// Own monochrome icon painted with the text colour of the theme.
QIcon themeIcon(const QString &name);
// The same icon painted with a fixed colour.
QIcon themeIcon(const QString &name, const QColor &color);

// ~/Documents/D-Books, where imported books are copied (created on demand).
QString libraryDirectory();
// Private data: library index, covers, reading positions.
QString dataDirectory();

// "Language" submenu (system, English, Español, 简体中文, Português, Italiano, Français).
QMenu *createLanguageMenu(QWidget *window);

// Developer aid: DBOOKS_GRAB=<file.png> saves a screenshot of the widget after
// DBOOKS_GRAB_DELAY ms (default 1500) and quits; DBOOKS_GRAB_SIZE=WxH resizes
// first and DBOOKS_TRIGGER="<action>;<action>" triggers actions before.
void installDebugGrab(QWidget *widget);

} // namespace DBooks
