// SPDX-License-Identifier: GPL-3.0-or-later
#include "application.h"
#include "bookdocument.h"
#include "mainwindow.h"

#include <QCommandLineParser>
#include <QFileInfo>
#include <QTextStream>

int main(int argc, char *argv[])
{
    using namespace DBooks;
    auto *app = createApplication(argc, argv);
    QCommandLineParser parser;
    parser.setApplicationDescription(app->applicationDescription());
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption info(QStringLiteral("info"), QCoreApplication::translate("DBooks::App", "Print the details of a book and exit."));
    parser.addOption(info);
    parser.addPositionalArgument(QStringLiteral("files"), QCoreApplication::translate("DBooks::App", "Books to add to the library and open."));
    parser.process(*app);

    // --info <file>: metadata, contents and pages, for checking formats.
    if (parser.isSet(info)) {
        QTextStream out(stdout);
        int status = 0;
        for (const QString &path : parser.positionalArguments()) {
            QString error;
            auto doc = BookDocument::open(path, &error);
            if (!doc) {
                out << path << ": " << error << Qt::endl;
                status = 1;
                continue;
            }
            const BookMeta &m = doc->metadata();
            out << "file: " << path << Qt::endl
                << "format: " << BookDocument::formatLabel(path) << Qt::endl
                << "title: " << m.title << Qt::endl
                << "authors: " << m.authors.join(QStringLiteral("; ")) << Qt::endl
                << "language: " << m.language << Qt::endl
                << "series: " << m.series << " " << m.seriesIndex << Qt::endl
                << "layout: " << (doc->layout() == BookDocument::Layout::Fixed ? "fixed" : "reflowable") << Qt::endl
                << "chapters: " << doc->chapterCount() << Qt::endl
                << "pages: " << doc->pageCount() << Qt::endl
                << "cover: " << (doc->cover().isNull() ? "no" : "yes") << Qt::endl
                << "toc: " << doc->toc().size() << Qt::endl;
            for (const TocEntry &e : doc->toc().mid(0, 8))
                out << "  " << QString(e.level * 2, QLatin1Char(' ')) << e.title << " -> " << (e.page >= 0 ? QStringLiteral("p%1").arg(e.page) : QStringLiteral("c%1#%2").arg(e.chapter).arg(e.anchor)) << Qt::endl;
            if (doc->layout() == BookDocument::Layout::Fixed) {
                int links = 0;
                for (int i = 0; i < qMin(doc->pageCount(), 20); ++i)
                    for (const PageLink &l : doc->links(i))
                        out << "  link p" << i << " " << (l.page >= 0 ? QStringLiteral("-> page %1").arg(l.page) : l.url) << " at " << l.area.x() << "," << l.area.y() << " " << l.area.width() << "x" << l.area.height() << Qt::endl, ++links;
                out << "links (first 20 pages): " << links << Qt::endl;
            }
            if (doc->chapterCount() > 0)
                out << "first chapter chars: " << doc->chapterHtml(0).size() << Qt::endl;
        }
        delete app;
        return status;
    }

    int r = 0;
    {
        MainWindow window;
        window.show();
        QStringList files;
        for (const QString &path : parser.positionalArguments())
            if (QFileInfo(path).isFile())
                files << path;
        window.openFromCommandLine(files);
        installDebugGrab(&window);
        r = app->exec();
    }
    delete app;
    return r;
}
