// SPDX-License-Identifier: GPL-3.0-or-later
#include "bookinfodialog.h"
#include "application.h"
#include "bookdocument.h"
#include "covers.h"

#include <QDesktopServices>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace DBooks {

BookInfoDialog::BookInfoDialog(const Book &book, QWidget *parent)
    : DDialog(parent)
    , m_book(book)
{
    setTitle(tr("Book information"));
    setIcon(themeIcon(QStringLiteral("edit-info")));
    auto *content = new QWidget(this);
    auto *row = new QHBoxLayout(content);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(18);

    auto *coverColumn = new QVBoxLayout;
    m_cover = new QLabel(content);
    m_cover->setFixedSize(150, 220);
    m_cover->setAlignment(Qt::AlignCenter);
    coverColumn->addWidget(m_cover);
    auto *change = new QPushButton(tr("Change cover…"), content);
    auto *reset = new QPushButton(tr("Use drawn cover"), content);
    auto *original = new QPushButton(tr("Original cover"), content);
    original->setToolTip(tr("Use the book's own cover again as its hard cover"));
    original->setEnabled(book.customCover);
    coverColumn->addWidget(change);
    coverColumn->addWidget(reset);
    coverColumn->addWidget(original);
    auto *coverNote = new QLabel(tr("A cover chosen here becomes the hard cover of the book; its own cover stays inside as the first page."), content);
    coverNote->setWordWrap(true);
    coverNote->setMaximumWidth(150);
    QFont small = coverNote->font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    coverNote->setFont(small);
    coverColumn->addWidget(coverNote);
    auto *where = new QPushButton(tr("Show file"), content);
    coverColumn->addWidget(where);
    coverColumn->addStretch(1);
    auto *info = new QLabel(content);
    info->setWordWrap(true);
    QString details = QStringLiteral("%1 · %2").arg(book.format, QLocale().formattedDataSize(book.size));
    if (book.readSeconds >= 60)
        details += QLatin1Char('\n') + tr("Read for %1").arg(durationText(book.readSeconds));
    if (book.lastOpened.isValid())
        details += QLatin1Char('\n') + tr("Last read %1").arg(QLocale().toString(book.lastOpened.date(), QLocale::ShortFormat));
    info->setText(details);
    coverColumn->addWidget(info);
    row->addLayout(coverColumn);

    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight);
    form->setVerticalSpacing(10);
    m_title = new QLineEdit(book.title, content);
    m_authors = new QLineEdit(book.authors.join(QStringLiteral(", ")), content);
    m_authors->setPlaceholderText(tr("Separate several authors with commas"));
    auto *seriesRow = new QHBoxLayout;
    m_series = new QLineEdit(book.series, content);
    m_seriesIndex = new QDoubleSpinBox(content);
    m_seriesIndex->setRange(0, 9999);
    m_seriesIndex->setDecimals(1);
    m_seriesIndex->setValue(book.seriesIndex);
    m_seriesIndex->setPrefix(QStringLiteral("#"));
    seriesRow->addWidget(m_series, 1);
    seriesRow->addWidget(m_seriesIndex);
    m_publisher = new QLineEdit(book.publisher, content);
    m_language = new QLineEdit(book.language, content);
    m_date = new QLineEdit(book.date, content);
    m_tags = new QLineEdit(book.subjects.join(QStringLiteral(", ")), content);
    m_description = new QPlainTextEdit(book.description, content);
    // The description takes the room left by the cover column.
    m_description->setMinimumHeight(90);
    m_description->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_collections = new QListWidget(content);
    m_collections->setFixedHeight(80);
    for (const QString &c : Library::instance()->collections()) {
        auto *item = new QListWidgetItem(c, m_collections);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(book.collections.contains(c) ? Qt::Checked : Qt::Unchecked);
    }
    form->addRow(tr("Title"), m_title);
    form->addRow(tr("Authors"), m_authors);
    form->addRow(tr("Series"), seriesRow);
    form->addRow(tr("Publisher"), m_publisher);
    form->addRow(tr("Language"), m_language);
    form->addRow(tr("Date"), m_date);
    form->addRow(tr("Tags"), m_tags);
    form->addRow(tr("Description"), m_description);
    if (m_collections->count() > 0)
        form->addRow(tr("Collections"), m_collections);
    else
        m_collections->hide();
    row->addLayout(form, 1);
    content->setMinimumWidth(640);
    addContent(content);

    addButton(tr("Cancel"), false, ButtonNormal);
    addButton(tr("Save"), true, ButtonRecommend);

    connect(change, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, tr("Choose a cover picture"), QString(),
                                                          tr("Pictures (*.png *.jpg *.jpeg *.webp *.bmp *.gif)"));
        if (file.isEmpty())
            return;
        const QImage img(file);
        if (img.isNull())
            return;
        m_newCover = img;
        m_coverChanged = true;
        m_restoreOriginal = false;
        showCover();
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        m_newCover = QImage();
        m_coverChanged = true;
        m_restoreOriginal = false;
        showCover();
    });
    connect(original, &QPushButton::clicked, this, [this] {
        // The cover of the file itself.
        QString error;
        auto doc = BookDocument::open(m_book.path, &error);
        m_newCover = doc ? doc->cover() : QImage();
        m_coverChanged = true;
        m_restoreOriginal = true;
        showCover();
    });
    connect(where, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_book.path).absolutePath()));
    });
    showCover();
}

void BookInfoDialog::showCover()
{
    const qreal dpr = devicePixelRatioF();
    QImage img;
    if (m_coverChanged) {
        Book b = m_book;
        b.hasCover = false;
        img = m_newCover.isNull() ? Covers::generated(b, QSize(int(150 * dpr), int(220 * dpr)))
                                  : m_newCover.scaled(QSize(int(150 * dpr), int(220 * dpr)), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    } else {
        img = Covers::forBook(m_book, int(220 * dpr));
        if (img.width() > 150 * dpr)
            img = img.scaledToWidth(int(150 * dpr), Qt::SmoothTransformation);
    }
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr);
    m_cover->setPixmap(pm);
}

void BookInfoDialog::apply()
{
    Book b = *Library::instance()->find(m_book.id);
    b.title = m_title->text().trimmed().isEmpty() ? b.title : m_title->text().trimmed();
    b.authors.clear();
    for (const QString &a : m_authors->text().split(QLatin1Char(','), Qt::SkipEmptyParts))
        if (!a.trimmed().isEmpty())
            b.authors << a.trimmed();
    b.series = m_series->text().trimmed();
    b.seriesIndex = m_seriesIndex->value();
    b.publisher = m_publisher->text().trimmed();
    b.language = m_language->text().trimmed();
    b.date = m_date->text().trimmed();
    b.subjects.clear();
    for (const QString &t : m_tags->text().split(QLatin1Char(','), Qt::SkipEmptyParts))
        if (!t.trimmed().isEmpty())
            b.subjects << t.trimmed();
    b.description = m_description->toPlainText().trimmed();
    b.collections.clear();
    for (int i = 0; i < m_collections->count(); ++i)
        if (m_collections->item(i)->checkState() == Qt::Checked)
            b.collections << m_collections->item(i)->text();
    if (!b.hasCover && !m_coverChanged)
        b.color = Covers::colorFor(b.title + b.authorText());
    if (m_coverChanged)
        b.customCover = !m_restoreOriginal;
    Library::instance()->update(b);
    if (m_coverChanged)
        Library::instance()->setCover(b.id, m_newCover);
}

} // namespace DBooks
