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

} // namespace DBooks

#include "ribbon.moc"
