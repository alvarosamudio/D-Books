// SPDX-License-Identifier: GPL-3.0-or-later
// Command ribbon: a flat tab strip ("File" tab in the app colour,
// underlined active tab) above a panel of labelled command groups laid out in
// up to three rows.
#pragma once

#include <QColor>
#include <QList>
#include <QWidget>

class QAction;
class QGridLayout;
class QHBoxLayout;
class QStackedWidget;
class QToolButton;

namespace DBooks {

class RibbonGroup : public QWidget
{
    Q_OBJECT
public:
    explicit RibbonGroup(const QString &title, QWidget *parent = nullptr);

    static constexpr int RowHeight = 28;

    // Large button: icon above text, spanning the three rows of the group.
    QToolButton *addLarge(QAction *action, int column);
    // Small button in the 3-row grid; withText shows the label beside the icon.
    QToolButton *addSmall(QAction *action, int row, int column, bool withText = false);
    void addWidget(QWidget *widget, int row, int column, int rowSpan = 1, int columnSpan = 1);

    static QToolButton *makeButton(QAction *action, bool large, QWidget *parent);

private:
    QGridLayout *m_grid;
};

class RibbonPage : public QWidget
{
    Q_OBJECT
public:
    explicit RibbonPage(QWidget *parent = nullptr);
    RibbonGroup *addGroup(const QString &title);

private:
    QHBoxLayout *m_layout;
};

class RibbonTabBar;

class RibbonBar : public QWidget
{
    Q_OBJECT
public:
    explicit RibbonBar(QWidget *parent = nullptr);

    void setAccent(const QColor &accent);
    void setFileTabText(const QString &text);
    void setFileTabVisible(bool visible);
    RibbonPage *addPage(const QString &title);
    int currentPage() const;
    void setCurrentPage(int index);
    void setCollapsed(bool collapsed);
    bool isCollapsed() const { return m_collapsed; }
    // Tab strip (File, Home, Insert...) meant to be placed in the title bar.
    QWidget *tabStrip() const { return m_strip; }

Q_SIGNALS:
    void fileTabClicked();
    void collapsedChanged(bool collapsed);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QWidget *m_strip;
    RibbonTabBar *m_tabs;
    QWidget *m_panel;
    QStackedWidget *m_stack;
    QToolButton *m_collapse;
    bool m_collapsed = false;
};

// Keeps a widget (the ribbon tab strip) centred on the full width of a title
// bar, without covering an optional widget on its left (quick access tools).
class TitlebarCenter : public QObject
{
    Q_OBJECT
public:
    TitlebarCenter(QWidget *widget, QWidget *titlebar, QWidget *avoidLeft = nullptr);
    void place();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void schedule();
    QWidget *m_widget;
    QWidget *m_bar;
    QWidget *m_avoid;
};

// Accent adjusted for contrast against the current window background.
QColor readableAccent(const QColor &accent, const QColor &background);

} // namespace DBooks
