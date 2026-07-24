// SPDX-License-Identifier: GPL-3.0-or-later
#include "shelvespanel.h"
#include "application.h"
#include "library.h"

#include <QLabel>
#include <QHBoxLayout>
#include <QListWidget>
#include <QSettings>
#include <QVariantAnimation>
#include <QMenu>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <DFontSizeManager>

DWIDGET_USE_NAMESPACE

namespace DBooks {

namespace {

constexpr int ShelfRole = Qt::UserRole + 1;
constexpr int CountRole = Qt::UserRole + 2;
constexpr int HeaderRole = Qt::UserRole + 3;

// Rows with icon, name and a count on the right; section headers in small caps.
class ShelfDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    bool compact = false;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (index.data(HeaderRole).toBool())
            return QSize(option.rect.width(), compact ? 14 : 30);
        return QSize(option.rect.width(), 36);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = option.rect.adjusted(6, 1, -6, -1);
        const QPalette &pal = option.palette;
        if (index.data(HeaderRole).toBool() && compact) {
            // Sections become thin rules in the narrow panel.
            QColor c = pal.color(QPalette::WindowText);
            c.setAlphaF(0.2f);
            p->fillRect(QRectF(r.left() + 6, r.center().y(), r.width() - 12, 1), c);
            p->restore();
            return;
        }
        if (index.data(HeaderRole).toBool()) {
            QFont f = option.font;
            f.setPixelSize(11);
            f.setWeight(QFont::DemiBold);
            f.setCapitalization(QFont::AllUppercase);
            p->setFont(f);
            QColor c = pal.color(QPalette::WindowText);
            c.setAlphaF(0.6f);
            p->setPen(c);
            p->drawText(r.adjusted(8, 0, 0, -2), Qt::AlignLeft | Qt::AlignBottom, index.data().toString());
            p->restore();
            return;
        }
        const bool selected = option.state & QStyle::State_Selected;
        const bool hover = option.state & QStyle::State_MouseOver;
        if (selected || hover) {
            QColor bg = selected ? pal.color(QPalette::Highlight) : pal.color(QPalette::WindowText);
            bg.setAlpha(selected ? 255 : 22);
            p->setPen(Qt::NoPen);
            p->setBrush(bg);
            p->drawRoundedRect(r, 8, 8);
        }
        const QColor text = selected ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::WindowText);
        const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
        const QRect iconRect = compact ? QRect(r.center().x() - 9, r.center().y() - 9, 18, 18)
                                       : QRect(r.left() + 10, r.center().y() - 9, 18, 18);
        if (selected)
            themeIcon(index.data(Qt::UserRole + 4).toString(), text).paint(p, iconRect);
        else
            icon.paint(p, iconRect);
        if (compact) {
            p->restore();
            return;
        }
        p->setPen(text);
        p->setFont(option.font);
        const QString count = index.data(CountRole).toString();
        const int countW = option.fontMetrics.horizontalAdvance(count) + 12;
        p->drawText(r.adjusted(38, 0, -countW, 0), Qt::AlignVCenter | Qt::AlignLeft,
                    option.fontMetrics.elidedText(index.data().toString(), Qt::ElideRight, r.width() - 40 - countW));
        QColor dim = text;
        dim.setAlphaF(0.65f);
        p->setPen(dim);
        p->drawText(r.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, count);
        p->restore();
    }
};

} // namespace

ShelvesPanel::ShelvesPanel(QWidget *parent)
    : QWidget(parent)
    , m_list(new QListWidget(this))
    , m_toggle(new QToolButton(this))
    , m_add(new QToolButton(this))
    , m_widthAnim(new QVariantAnimation(this))
{
    setFixedWidth(220);
    m_widthAnim->setDuration(180);
    m_widthAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_widthAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) { setFixedWidth(v.toInt()); });
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 10, 6, 8);
    layout->setSpacing(6);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setItemDelegate(new ShelfDelegate(m_list));
    m_list->setMouseTracking(true);
    m_list->setAttribute(Qt::WA_Hover);
    m_list->viewport()->setAutoFillBackground(false);
    m_list->setAutoFillBackground(false);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setAccessibleName(tr("Shelves"));
    // Button that folds the panel down to its icons.
    m_toggle->setAutoRaise(true);
    m_toggle->setIconSize(QSize(18, 18));
    m_toggle->setFixedSize(32, 30);
    m_toggle->setIcon(themeIcon(QStringLiteral("sidebar")));
    auto *top = new QHBoxLayout;
    top->setContentsMargins(4, 0, 4, 0);
    top->addWidget(m_toggle);
    top->addStretch(1);
    layout->addLayout(top);
    connect(m_toggle, &QToolButton::clicked, this, [this] {
        setCompact(!m_compact);
        QSettings().setValue(QStringLiteral("shelf/compactPanel"), m_compact);
    });
    layout->addWidget(m_list, 1);

    auto *add = m_add;
    add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    add->setAutoRaise(true);
    add->setIcon(themeIcon(QStringLiteral("collection")));
    add->setText(tr("New collection…"));
    add->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(add);
    connect(add, &QToolButton::clicked, this, &ShelvesPanel::newCollectionRequested);

    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) { onCurrentChanged(item); });
    connect(m_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_list->itemAt(pos);
        if (!item || item->data(ShelfRole).toInt() != Collection)
            return;
        const QString name = item->data(Qt::UserRole + 5).toString();
        QMenu menu(this);
        menu.addAction(themeIcon(QStringLiteral("collection")), tr("Add the selected books here"), this,
                       [this, name] { Q_EMIT addSelectionToCollection(name); });
        menu.addAction(themeIcon(QStringLiteral("edit-info")), tr("Rename…"), this, [this, name] { Q_EMIT renameCollectionRequested(name); });
        menu.addAction(themeIcon(QStringLiteral("delete")), tr("Delete collection"), this, [this, name] { Q_EMIT removeCollectionRequested(name); });
        menu.exec(m_list->viewport()->mapToGlobal(pos));
    });
    refresh();
    setCompact(QSettings().value(QStringLiteral("shelf/compactPanel"), false).toBool(), false);
}

void ShelvesPanel::setCompact(bool compact, bool animate)
{
    m_compact = compact;
    static_cast<ShelfDelegate *>(m_list->itemDelegate())->compact = compact;
    m_add->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    m_add->setToolTip(compact ? m_add->text() : QString());
    m_toggle->setToolTip(compact ? tr("Show the names of the shelves") : tr("Show only the icons"));
    m_toggle->setAccessibleName(m_toggle->toolTip());
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->doItemsLayout();
    m_list->viewport()->update();
    const int target = compact ? 58 : 220;
    if (animate) {
        m_widthAnim->stop();
        m_widthAnim->setStartValue(width());
        m_widthAnim->setEndValue(target);
        m_widthAnim->start();
    } else {
        setFixedWidth(target);
    }
}

void ShelvesPanel::refresh()
{
    const QList<Book> &books = Library::instance()->books();
    int reading = 0, notStarted = 0, finished = 0, favorites = 0;
    QHash<QString, int> inCollection;
    for (const Book &b : books) {
        if (b.isReading())
            ++reading;
        if (b.isNew())
            ++notStarted;
        if (b.finished)
            ++finished;
        if (b.favorite)
            ++favorites;
        for (const QString &c : b.collections)
            inCollection[c] += 1;
    }
    m_rebuilding = true;
    m_list->clear();
    auto add = [this](const QString &icon, const QString &text, int count, Shelf shelf, const QString &collection = QString()) {
        auto *item = new QListWidgetItem(themeIcon(icon), text, m_list);
        item->setData(ShelfRole, shelf);
        item->setData(CountRole, count);
        item->setData(Qt::UserRole + 4, icon);
        item->setData(Qt::UserRole + 5, collection);
        item->setToolTip(QStringLiteral("%1 (%2)").arg(text).arg(count));
        if (shelf == m_shelf && collection == m_collection)
            m_list->setCurrentItem(item);
    };
    auto header = [this](const QString &text) {
        auto *item = new QListWidgetItem(text, m_list);
        item->setData(HeaderRole, true);
        item->setFlags(Qt::NoItemFlags);
    };
    header(tr("Library"));
    add(QStringLiteral("library"), tr("All books"), books.size(), All);
    add(QStringLiteral("continue"), tr("Reading now"), reading, Reading);
    add(QStringLiteral("book-add"), tr("Not started"), notStarted, NotStarted);
    add(QStringLiteral("book-open"), tr("Finished"), finished, Finished);
    add(QStringLiteral("favorite"), tr("Favourites"), favorites, Favorites);
    const QStringList collections = Library::instance()->collections();
    if (!collections.isEmpty())
        header(tr("Collections"));
    for (const QString &c : collections)
        add(QStringLiteral("collection"), c, inCollection.value(c), Collection, c);
    if (!m_list->currentItem()) {
        m_shelf = All;
        m_collection.clear();
        m_list->setCurrentRow(1);
    }
    m_rebuilding = false;
}

void ShelvesPanel::onCurrentChanged(QListWidgetItem *item)
{
    if (m_rebuilding || !item || item->data(HeaderRole).toBool())
        return;
    m_shelf = Shelf(item->data(ShelfRole).toInt());
    m_collection = item->data(Qt::UserRole + 5).toString();
    Q_EMIT shelfChanged();
}

} // namespace DBooks
