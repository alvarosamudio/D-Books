// SPDX-License-Identifier: GPL-3.0-or-later
#include "ribbon.h"

#include <climits>

#include <QAction>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <DFontSizeManager>
#include <DGuiApplicationHelper>

DWIDGET_USE_NAMESPACE
DGUI_USE_NAMESPACE

namespace DBooks {

namespace {

constexpr int kRows = 3;

bool isDark(const QColor &c)
{
    return c.lightness() < 128;
}

class HorizontalScrollArea : public QScrollArea
{
public:
    using QScrollArea::QScrollArea;

protected:
    void wheelEvent(QWheelEvent *e) override
    {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - e->angleDelta().y());
        e->accept();
    }
};

} // namespace

QColor readableAccent(const QColor &accent, const QColor &background)
{
    // Keep a clear lightness gap so the accent stays legible as text.
    QColor c = accent;
    int guard = 0;
    if (isDark(background)) {
        while (c.lightness() < 160 && guard++ < 20)
            c = c.lighter(115);
    } else {
        while (c.lightness() > 110 && guard++ < 20)
            c = c.darker(115);
    }
    return c;
}

// ---- tab strip ---------------------------------------------------------------

class RibbonTabBar : public QWidget
{
    Q_OBJECT
public:
    explicit RibbonTabBar(QWidget *parent)
        : QWidget(parent)
    {
        setMouseTracking(true);
        setAttribute(Qt::WA_Hover);
        setFixedHeight(34);
        // Keyboard users switch tabs with the arrow keys.
        setFocusPolicy(Qt::StrongFocus);
    }

    // Announces the strip and the current tab to screen readers.
    void polishNames()
    {
        setAccessibleName(tr("Ribbon tabs"));
        const int pages = titles.size();
        setAccessibleDescription(current >= 0 && current < pages
                                     ? tr("%1, tab %2 of %3").arg(titles[current]).arg(current + 1).arg(pages)
                                     : QString());
    }

    QStringList titles;
    QString fileText;
    QColor accent = QColor("#2b579a");
    int current = 0; // page index
    int hover = -2;  // -1 = File tab
    int focusTab = 0; // keyboard-focused tab (-1 = File)
    bool collapsed = false;

    QList<QRect> rects() const
    {
        QList<QRect> out;
        QFont bold = font();
        bold.setWeight(QFont::DemiBold);
        const QFontMetrics fm(bold);
        int x = 2;
        QStringList all{fileText};
        all << titles;
        for (int i = 0; i < all.size(); ++i) {
            const QString &t = all[i];
            if (i == 0 && t.isEmpty()) { // File tab hidden
                out << QRect();
                continue;
            }
            const int w = fm.horizontalAdvance(t) + 28;
            out << QRect(x, 2, w, height() - 2);
            x += w + 2;
        }
        return out;
    }

    QSize sizeHint() const override
    {
        const QList<QRect> r = rects();
        return QSize(r.isEmpty() ? 100 : r.last().right() + 8, 34);
    }
    // Never squeeze the tabs: the font changes when the strip moves into the title bar.
    QSize minimumSizeHint() const override { return sizeHint(); }

Q_SIGNALS:
    void fileClicked();
    void tabClicked(int page);
    void tabDoubleClicked(int page);

protected:
    int tabAt(const QPoint &p) const
    {
        const QList<QRect> r = rects();
        for (int i = 0; i < r.size(); ++i)
            if (r[i].contains(p))
                return i - 1;
        return -2;
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor bg = palette().window().color();
        const QColor text = palette().windowText().color();
        const QColor acc = readableAccent(accent, bg);
        const QList<QRect> r = rects();
        for (int i = 0; i < r.size(); ++i) {
            const int page = i - 1;
            const QRect rect = r[i].adjusted(0, 2, 0, -2);
            QFont f = font();
            if (page == -1 && fileText.isEmpty())
                continue;
            if (page == -1) {
                // "File" tab filled with the application colour.
                p.setPen(Qt::NoPen);
                p.setBrush(hover == -1 ? accent.lighter(115) : accent);
                p.drawRoundedRect(rect, 6, 6);
                p.setPen(Qt::white);
                p.setFont(f);
                p.drawText(rect, Qt::AlignCenter, fileText);
                continue;
            }
            const bool active = page == current && !collapsed;
            if (hover == page) {
                QColor h = text;
                h.setAlpha(24);
                p.setPen(Qt::NoPen);
                p.setBrush(h);
                p.drawRoundedRect(rect, 6, 6);
            }
            f.setWeight(active ? QFont::DemiBold : QFont::Normal);
            p.setFont(f);
            p.setPen(active ? acc : text);
            p.drawText(rect, Qt::AlignCenter, titles.value(page));
            if (active) {
                const int w = QFontMetrics(f).horizontalAdvance(titles.value(page));
                p.setPen(Qt::NoPen);
                p.setBrush(acc);
                p.drawRoundedRect(QRectF(rect.center().x() - w / 2.0, rect.bottom() - 2, w, 3), 1.5, 1.5);
            }
            if (hasFocus() && focusTab == page) {
                p.setPen(QPen(acc, 2));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(rect.adjusted(1, 1, -1, -1), 6, 6);
            }
        }
    }

    void changeEvent(QEvent *e) override
    {
        if (e->type() == QEvent::FontChange)
            updateGeometry();
        QWidget::changeEvent(e);
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        const int h = tabAt(e->position().toPoint());
        if (h != hover) {
            hover = h;
            update();
        }
        setCursor(h >= -1 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void leaveEvent(QEvent *) override
    {
        hover = -2;
        update();
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton)
            return;
        const int t = tabAt(e->position().toPoint());
        if (t == -1)
            Q_EMIT fileClicked();
        else if (t >= 0)
            Q_EMIT tabClicked(t);
    }

    void mouseDoubleClickEvent(QMouseEvent *e) override
    {
        const int t = tabAt(e->position().toPoint());
        if (t >= 0)
            Q_EMIT tabDoubleClicked(t);
    }

    void keyPressEvent(QKeyEvent *e) override
    {
        const int first = fileText.isEmpty() ? 0 : -1;
        const int last = titles.size() - 1;
        if (last < first) {
            QWidget::keyPressEvent(e);
            return;
        }
        switch (e->key()) {
        case Qt::Key_Left:
            focusTab = focusTab <= first ? last : focusTab - 1;
            break;
        case Qt::Key_Right:
            focusTab = focusTab >= last ? first : focusTab + 1;
            break;
        case Qt::Key_Home:
            focusTab = first;
            break;
        case Qt::Key_End:
            focusTab = last;
            break;
        case Qt::Key_Enter:
        case Qt::Key_Return:
        case Qt::Key_Space:
            if (focusTab == -1)
                Q_EMIT fileClicked();
            else
                Q_EMIT tabClicked(focusTab);
            return;
        default:
            QWidget::keyPressEvent(e);
            return;
        }
        // Arrow keys switch page tabs at once; the File tab only highlights.
        if (focusTab >= 0)
            Q_EMIT tabClicked(focusTab);
        update();
        e->accept();
    }

    void focusInEvent(QFocusEvent *e) override
    {
        focusTab = current;
        QWidget::focusInEvent(e);
        update();
    }

    void focusOutEvent(QFocusEvent *e) override
    {
        QWidget::focusOutEvent(e);
        update();
    }
};

// ---- groups ------------------------------------------------------------------

RibbonGroup::RibbonGroup(const QString &title, QWidget *parent)
    : QWidget(parent)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 4, 6, 2);
    outer->setSpacing(1);

    m_grid = new QGridLayout;
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setHorizontalSpacing(2);
    m_grid->setVerticalSpacing(1);
    m_grid->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    outer->addLayout(m_grid, 1);

    auto *label = new QLabel(title, this);
    label->setAlignment(Qt::AlignHCenter);
    DFontSizeManager::instance()->bind(label, DFontSizeManager::T9);
    // Secondary but readable: text colour at reduced opacity, following the theme.
    auto applyColor = [label] {
        QPalette pal = label->palette();
        QColor c = QGuiApplication::palette().color(QPalette::WindowText);
        c.setAlphaF(0.75);
        pal.setColor(QPalette::WindowText, c);
        label->setPalette(pal);
    };
    applyColor();
    connect(DGuiApplicationHelper::instance(), &DGuiApplicationHelper::themeTypeChanged, label, applyColor);
    outer->addWidget(label);
}

namespace {
// Checked (toggle) buttons get a soft accent background so their state is
// visible in light and dark themes, not only through the text colour.
class RibbonToolButton : public QToolButton
{
public:
    using QToolButton::QToolButton;

protected:
    void paintEvent(QPaintEvent *event) override
    {
        if (isChecked()) {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            // Dark theme: neutral fill so the (accent coloured) label keeps its contrast.
            const bool dark = palette().color(QPalette::Window).lightness() < 128;
            QColor bg = dark ? palette().color(QPalette::WindowText) : palette().color(QPalette::Highlight);
            bg.setAlpha(dark ? 34 : 40);
            p.setPen(QPen(palette().color(QPalette::Highlight), 1));
            p.setBrush(bg);
            p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
            p.end();
            // Let the style draw it as unchecked: label and icon keep the normal
            // text colour (full contrast); the fill and border above show the state.
            QStylePainter sp(this);
            QStyleOptionToolButton opt;
            initStyleOption(&opt);
            opt.state &= ~QStyle::State_On;
            sp.drawComplexControl(QStyle::CC_ToolButton, opt);
            return;
        }
        QToolButton::paintEvent(event);
    }
};
} // namespace

QToolButton *RibbonGroup::makeButton(QAction *action, bool large, QWidget *parent)
{
    auto *b = new RibbonToolButton(parent);
    b->setDefaultAction(action);
    b->setAutoRaise(true);
    // Keyboard users reach every ribbon button with Tab.
    b->setFocusPolicy(Qt::StrongFocus);
    // Screen readers announce the action even on icon-only buttons.
    auto announce = [b, action] {
        QString name = action->text().remove(QLatin1Char('&'));
        if (name.isEmpty())
            name = action->toolTip();
        b->setAccessibleName(name);
        if (!action->toolTip().isEmpty())
            b->setAccessibleDescription(action->toolTip());
    };
    announce();
    QObject::connect(action, &QAction::changed, b, announce);
    if (large) {
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setIconSize(QSize(30, 30));
        b->setMinimumWidth(58);
        b->setFixedHeight(kRows * RowHeight + (kRows - 1));
        // Long labels go on two lines, so groups stay narrow in every
        // language. Re-applied when the action changes (the button copies its text).
        auto wrap = [b, action] {
            const QString text = action->iconText();
            const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            const QFontMetrics fm(b->font());
            if (words.size() < 2 || fm.horizontalAdvance(text) < 96) {
                b->setText(text);
                return;
            }
            int best = 1, bestWidth = INT_MAX;
            for (int i = 1; i < words.size(); ++i) {
                const int w = qMax(fm.horizontalAdvance(words.mid(0, i).join(QLatin1Char(' '))),
                                   fm.horizontalAdvance(words.mid(i).join(QLatin1Char(' '))));
                if (w < bestWidth) {
                    bestWidth = w;
                    best = i;
                }
            }
            b->setText(words.mid(0, best).join(QLatin1Char(' ')) + QLatin1Char('\n')
                       + words.mid(best).join(QLatin1Char(' ')));
        };
        wrap();
        QObject::connect(action, &QAction::changed, b, wrap);
    } else {
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setIconSize(QSize(18, 18));
        b->setFixedHeight(RowHeight);
        b->setMinimumWidth(RowHeight);
    }
    QString tip = action->toolTip();
    if (!action->shortcut().isEmpty())
        tip += QStringLiteral(" (%1)").arg(action->shortcut().toString(QKeySequence::NativeText));
    b->setToolTip(tip);
    if (action->menu())
        b->setPopupMode(action->property("splitMenu").toBool() ? QToolButton::MenuButtonPopup
                                                               : QToolButton::InstantPopup);
    return b;
}

QToolButton *RibbonGroup::addLarge(QAction *action, int column)
{
    auto *b = makeButton(action, true, this);
    // Never narrower than the label (the page scrolls instead); leave room for the menu arrow.
    b->setMinimumWidth(qMax(b->minimumWidth(), b->sizeHint().width() + (action->menu() ? 8 : 0)));
    m_grid->addWidget(b, 0, column, kRows, 1, Qt::AlignTop);
    return b;
}

QToolButton *RibbonGroup::addSmall(QAction *action, int row, int column, bool withText)
{
    auto *b = makeButton(action, false, this);
    if (withText) {
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setMinimumWidth(b->sizeHint().width() + 6);
    }
    m_grid->addWidget(b, row, column);
    return b;
}

void RibbonGroup::addWidget(QWidget *widget, int row, int column, int rowSpan, int columnSpan)
{
    widget->setParent(this);
    if (rowSpan == 1)
        widget->setFixedHeight(RowHeight);
    m_grid->addWidget(widget, row, column, rowSpan, columnSpan);
}

RibbonPage::RibbonPage(QWidget *parent)
    : QWidget(parent)
{
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(4, 0, 4, 0);
    m_layout->setSpacing(0);
    m_layout->addStretch(1);
}

RibbonGroup *RibbonPage::addGroup(const QString &title)
{
    const int insertAt = m_layout->count() - 1; // before stretch
    if (insertAt > 0) {
        auto *sep = new QFrame(this);
        sep->setFrameShape(QFrame::VLine);
        sep->setFrameShadow(QFrame::Plain);
        sep->setForegroundRole(QPalette::Mid);
        sep->setFixedWidth(1);
        sep->setContentsMargins(0, 10, 0, 10);
        m_layout->insertWidget(insertAt, sep);
    }
    auto *g = new RibbonGroup(title, this);
    m_layout->insertWidget(m_layout->count() - 1, g);
    return g;
}

// ---- bar ---------------------------------------------------------------------

RibbonBar::RibbonBar(QWidget *parent)
    : QWidget(parent)
    , m_strip(new QWidget)
    , m_tabs(new RibbonTabBar(m_strip))
    , m_panel(new QWidget(this))
    , m_stack(new QStackedWidget(m_panel))
    , m_collapse(new QToolButton(m_strip))
{
    m_tabs->fileText = tr("File");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 4, 8, 6);
    layout->setSpacing(2);

    auto *tabsRow = new QHBoxLayout(m_strip);
    tabsRow->setContentsMargins(0, 0, 0, 0);
    tabsRow->setSpacing(2);
    tabsRow->addWidget(m_tabs);
    m_collapse->setAutoRaise(true);
    m_collapse->setArrowType(Qt::UpArrow);
    m_collapse->setFixedSize(28, 28);
    m_collapse->setFocusPolicy(Qt::StrongFocus);
    m_collapse->setToolTip(tr("Collapse the ribbon (Ctrl+F1)"));
    m_collapse->setAccessibleName(m_collapse->toolTip());
    tabsRow->addWidget(m_collapse);
    m_strip->setFixedHeight(36);
    m_strip->setAttribute(Qt::WA_TranslucentBackground);

    auto *pl = new QVBoxLayout(m_panel);
    pl->setContentsMargins(4, 4, 4, 2);
    auto *scroll = new HorizontalScrollArea(m_panel);
    scroll->setWidget(m_stack);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setFixedHeight(kRows * RibbonGroup::RowHeight + 2 + 30);
    scroll->viewport()->setAutoFillBackground(false);
    scroll->setAutoFillBackground(false);
    m_stack->setAutoFillBackground(false);
    pl->addWidget(scroll);
    layout->addWidget(m_panel);

    connect(m_tabs, &RibbonTabBar::fileClicked, this, &RibbonBar::fileTabClicked);
    connect(m_tabs, &RibbonTabBar::tabClicked, this, [this](int page) {
        setCurrentPage(page);
        if (m_collapsed)
            setCollapsed(false);
    });
    connect(m_tabs, &RibbonTabBar::tabDoubleClicked, this, [this](int) { setCollapsed(!m_collapsed); });
    connect(m_collapse, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });
    auto *toggle = new QAction(this);
    toggle->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F1));
    toggle->setShortcutContext(Qt::WindowShortcut);
    connect(toggle, &QAction::triggered, this, [this] { setCollapsed(!m_collapsed); });
    addAction(toggle);
    connect(DGuiApplicationHelper::instance(), &DGuiApplicationHelper::themeTypeChanged, this, [this] {
        update();
        m_tabs->update();
    });
}

void RibbonBar::setAccent(const QColor &accent)
{
    m_tabs->accent = accent;
    m_tabs->update();
}

void RibbonBar::setFileTabVisible(bool visible)
{
    m_tabs->fileText = visible ? tr("File") : QString();
    m_tabs->updateGeometry();
    m_tabs->polishNames();
    m_tabs->update();
}

void RibbonBar::setFileTabText(const QString &text)
{
    m_tabs->fileText = text;
    m_tabs->updateGeometry();
    m_tabs->polishNames();
    m_tabs->update();
}

RibbonPage *RibbonBar::addPage(const QString &title)
{
    auto *page = new RibbonPage(m_stack);
    m_stack->addWidget(page);
    m_tabs->titles << title;
    m_tabs->updateGeometry();
    m_tabs->polishNames();
    m_tabs->update();
    return page;
}

int RibbonBar::currentPage() const
{
    return m_stack->currentIndex();
}

void RibbonBar::setCurrentPage(int index)
{
    if (index < 0 || index >= m_stack->count())
        return;
    m_stack->setCurrentIndex(index);
    m_tabs->current = index;
    m_tabs->focusTab = index;
    m_tabs->polishNames();
    m_tabs->update();
}

void RibbonBar::setCollapsed(bool collapsed)
{
    if (m_collapsed == collapsed)
        return;
    m_collapsed = collapsed;
    m_panel->setVisible(!collapsed);
    m_collapse->setArrowType(collapsed ? Qt::DownArrow : Qt::UpArrow);
    m_collapse->setToolTip(collapsed ? tr("Expand the ribbon (Ctrl+F1)") : tr("Collapse the ribbon (Ctrl+F1)"));
    m_collapse->setAccessibleName(m_collapse->toolTip());
    m_tabs->collapsed = collapsed;
    m_tabs->update();
    update();
    Q_EMIT collapsedChanged(collapsed);
}

void RibbonBar::paintEvent(QPaintEvent *)
{
    if (m_collapsed)
        return;
    // Rounded panel standing out from the window background.
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor window = palette().window().color();
    const QColor panel = isDark(window) ? window.lighter(140) : QColor(Qt::white);
    const QRectF r = QRectF(m_panel->geometry()).adjusted(0.5, 0.5, -0.5, -0.5);
    QColor border = palette().windowText().color();
    border.setAlpha(isDark(window) ? 45 : 30);
    p.setPen(QPen(border, 1));
    p.setBrush(panel);
    p.drawRoundedRect(r, 8, 8);
}

TitlebarCenter::TitlebarCenter(QWidget *widget, QWidget *titlebar, QWidget *avoidLeft)
    : QObject(widget)
    , m_widget(widget)
    , m_bar(titlebar)
    , m_avoid(avoidLeft)
{
    widget->setParent(titlebar);
    titlebar->installEventFilter(this);
    widget->installEventFilter(this);
    if (avoidLeft)
        avoidLeft->installEventFilter(this);
    schedule();
    QTimer::singleShot(300, this, &TitlebarCenter::place);
}

void TitlebarCenter::schedule()
{
    QTimer::singleShot(0, this, &TitlebarCenter::place);
}

void TitlebarCenter::place()
{
    // Measure with the current fonts and texts (they change once the widget
    // lives in the title bar and when translations are applied).
    if (m_widget->layout()) {
        m_widget->layout()->invalidate();
        m_widget->layout()->activate();
    }
    const QSize s = m_widget->sizeHint().expandedTo(m_widget->minimumSizeHint());
    int x = (m_bar->width() - s.width()) / 2;
    if (m_avoid && m_avoid->isVisible())
        x = qMax(x, m_avoid->mapTo(m_bar, QPoint(m_avoid->width(), 0)).x() + 8);
    m_widget->setGeometry(x, (m_bar->height() - s.height()) / 2, s.width(), s.height());
    m_widget->raise();
}

bool TitlebarCenter::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::LayoutRequest:
        if (watched == m_bar || watched == m_widget || watched == m_avoid)
            schedule();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace DBooks

#include "ribbon.moc"
