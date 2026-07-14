// SPDX-License-Identifier: GPL-3.0-or-later
// Book details: edit title, authors, series, description, collections and cover.
#pragma once

#include "library.h"

#include <DDialog>

class QLineEdit;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;

namespace DBooks {

class BookInfoDialog : public Dtk::Widget::DDialog
{
    Q_OBJECT
public:
    explicit BookInfoDialog(const Book &book, QWidget *parent = nullptr);
    // Writes the edits back to the library (call when accepted).
    void apply();

private:
    void showCover();

    Book m_book;
    QImage m_newCover;
    bool m_coverChanged = false;
    bool m_restoreOriginal = false;
    QLabel *m_cover;
    QLineEdit *m_title;
    QLineEdit *m_authors;
    QLineEdit *m_series;
    QDoubleSpinBox *m_seriesIndex;
    QLineEdit *m_publisher;
    QLineEdit *m_language;
    QLineEdit *m_date;
    QLineEdit *m_tags;
    QPlainTextEdit *m_description;
    QListWidget *m_collections;
};

} // namespace DBooks
