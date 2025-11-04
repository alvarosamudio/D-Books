// SPDX-License-Identifier: GPL-3.0-or-later
// Constructors of the individual formats (used by BookDocument::open) and
// small helpers they share.
#pragma once

#include "bookdocument.h"

#include <QByteArray>
#include <QString>

namespace DBooks::Formats {

std::unique_ptr<BookDocument> openEpub(const QString &path, QString *error);
std::unique_ptr<BookDocument> openFb2(const QString &path, QString *error);
std::unique_ptr<BookDocument> openMobi(const QString &path, QString *error);
std::unique_ptr<BookDocument> openPdf(const QString &path, QString *error);
std::unique_ptr<BookDocument> openComic(const QString &path, QString *error);
std::unique_ptr<BookDocument> openDjvu(const QString &path, QString *error);
std::unique_ptr<BookDocument> openChm(const QString &path, QString *error);
// TXT, Markdown, HTML and RTF.
std::unique_ptr<BookDocument> openPlainText(const QString &path, QString *error);
// DOCX and ODT.
std::unique_ptr<BookDocument> openOffice(const QString &path, QString *error);

// Text in UTF-8 / UTF-16 (BOM), a declared charset, or Windows-1252.
QString decodeText(const QByteArray &bytes, const QByteArray &declaredCharset = {});
// Splits an HTML body into chapters before each <h1> (keeps one if none).
QStringList splitAtHeadings(const QString &body, int minChapterLength = 2000);
// Text of an HTML fragment: tags removed, entities decoded, spaces simplified.
QString plainText(const QString &html);
// Wraps body markup into a complete HTML document.
QString wrapHtml(const QString &body, const QString &title = {});

} // namespace DBooks::Formats
