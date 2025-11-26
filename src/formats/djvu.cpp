// SPDX-License-Identifier: GPL-3.0-or-later
// DjVu books through the system libdjvulibre, loaded at run time so the
// program builds and runs without its development files.
#include "formats_p.h"

#include <QFile>
#include <QLibrary>

namespace DBooks::Formats {

namespace {

struct DdjvuRect {
    int x, y;
    unsigned int w, h;
};

struct DdjvuPageInfo {
    int width, height, dpi, rotation, version;
};

struct Ddjvu {
    void *(*contextCreate)(const char *) = nullptr;
    void (*contextRelease)(void *) = nullptr;
    void *(*documentCreate)(void *, const char *, int) = nullptr;
    void (*documentRelease)(void *) = nullptr;
    void *(*documentJob)(void *) = nullptr;
    int (*jobStatus)(void *) = nullptr;
    void *(*messageWait)(void *) = nullptr;
    void *(*messagePeek)(void *) = nullptr;
    void (*messagePop)(void *) = nullptr;
    int (*pageNum)(void *) = nullptr;
    int (*pageInfo)(void *, int, DdjvuPageInfo *, unsigned int) = nullptr;
    void *(*pageCreate)(void *, int) = nullptr;
    void *(*pageJob)(void *) = nullptr;
    void (*pageRelease)(void *) = nullptr;
    int (*pageRender)(void *, int, const DdjvuRect *, const DdjvuRect *, const void *, unsigned long, char *) = nullptr;
    void *(*formatCreate)(int, int, unsigned int *) = nullptr;
    void (*formatRowOrder)(void *, int) = nullptr;
    void (*formatYDirection)(void *, int) = nullptr;
    void (*formatRelease)(void *) = nullptr;
    bool ok = false;

    static const Ddjvu &get()
    {
        static const Ddjvu lib = [] {
            Ddjvu d;
            static QLibrary so(QStringLiteral("djvulibre"), 21);
            if (!so.load())
                return d;
            auto r = [](const char *name) { return so.resolve(name); };
            d.contextCreate = reinterpret_cast<decltype(d.contextCreate)>(r("ddjvu_context_create"));
            d.contextRelease = reinterpret_cast<decltype(d.contextRelease)>(r("ddjvu_context_release"));
            d.documentCreate = reinterpret_cast<decltype(d.documentCreate)>(r("ddjvu_document_create_by_filename_utf8"));
            d.documentRelease = reinterpret_cast<decltype(d.documentRelease)>(r("ddjvu_document_release"));
            d.documentJob = reinterpret_cast<decltype(d.documentJob)>(r("ddjvu_document_job"));
            d.jobStatus = reinterpret_cast<decltype(d.jobStatus)>(r("ddjvu_job_status"));
            d.messageWait = reinterpret_cast<decltype(d.messageWait)>(r("ddjvu_message_wait"));
            d.messagePeek = reinterpret_cast<decltype(d.messagePeek)>(r("ddjvu_message_peek"));
            d.messagePop = reinterpret_cast<decltype(d.messagePop)>(r("ddjvu_message_pop"));
            d.pageNum = reinterpret_cast<decltype(d.pageNum)>(r("ddjvu_document_get_pagenum"));
            d.pageInfo = reinterpret_cast<decltype(d.pageInfo)>(r("ddjvu_document_get_pageinfo_imp"));
            d.pageCreate = reinterpret_cast<decltype(d.pageCreate)>(r("ddjvu_page_create_by_pageno"));
            d.pageJob = reinterpret_cast<decltype(d.pageJob)>(r("ddjvu_page_job"));
            d.pageRelease = reinterpret_cast<decltype(d.pageRelease)>(r("ddjvu_page_release"));
            d.pageRender = reinterpret_cast<decltype(d.pageRender)>(r("ddjvu_page_render"));
            d.formatCreate = reinterpret_cast<decltype(d.formatCreate)>(r("ddjvu_format_create"));
            d.formatRowOrder = reinterpret_cast<decltype(d.formatRowOrder)>(r("ddjvu_format_set_row_order"));
            d.formatYDirection = reinterpret_cast<decltype(d.formatYDirection)>(r("ddjvu_format_set_y_direction"));
            d.formatRelease = reinterpret_cast<decltype(d.formatRelease)>(r("ddjvu_format_release"));
            d.ok = d.contextCreate && d.contextRelease && d.documentCreate && d.documentRelease && d.documentJob
                   && d.jobStatus && d.messageWait && d.messagePeek && d.messagePop && d.pageNum && d.pageInfo
                   && d.pageCreate && d.pageJob && d.pageRelease && d.pageRender && d.formatCreate
                   && d.formatRowOrder && d.formatYDirection && d.formatRelease;
            return d;
        }();
        return lib;
    }
};

constexpr int kJobOk = 2;          // DDJVU_JOB_OK
constexpr int kFormatRgb24 = 1;    // DDJVU_FORMAT_RGB24
constexpr int kRenderColor = 0;    // DDJVU_RENDER_COLOR

class DjvuBook : public BookDocument
{
public:
    explicit DjvuBook(const QString &path) { m_path = path; }

    ~DjvuBook() override
    {
        const Ddjvu &d = Ddjvu::get();
        if (m_doc)
            d.documentRelease(m_doc);
        if (m_ctx)
            d.contextRelease(m_ctx);
    }

    bool load(QString *error)
    {
        const Ddjvu &d = Ddjvu::get();
        if (!d.ok) {
            *error = tr("DjVu books need the djvulibre library (package libdjvulibre21).");
            return false;
        }
        m_ctx = d.contextCreate("dbooks");
        m_doc = d.documentCreate(m_ctx, QFile::encodeName(m_path).constData(), 1);
        if (!m_doc) {
            *error = tr("The DjVu file could not be read.");
            return false;
        }
        if (!waitFor([&] { return d.jobStatus(d.documentJob(m_doc)); })) {
            *error = tr("The DjVu file is damaged.");
            return false;
        }
        const int n = d.pageNum(m_doc);
        for (int i = 0; i < n; ++i) {
            DdjvuPageInfo info{};
            int status;
            while ((status = d.pageInfo(m_doc, i, &info, sizeof info)) < kJobOk)
                pump(true);
            const double dpi = info.dpi > 0 ? info.dpi : 300;
            m_sizes << (status == kJobOk ? QSizeF(info.width * 72.0 / dpi, info.height * 72.0 / dpi) : QSizeF(595, 842));
        }
        if (n <= 0) {
            *error = tr("The DjVu file has no pages.");
            return false;
        }
        return true;
    }

    Layout layout() const override { return Layout::Fixed; }
    QString chapterHtml(int) const override { return {}; }
    int pageCount() const override { return m_sizes.size(); }
    QSizeF pageSize(int page) const override { return m_sizes.value(page, QSizeF(595, 842)); }

    QImage renderPage(int index, const QSize &size) override
    {
        const Ddjvu &d = Ddjvu::get();
        void *page = d.pageCreate(m_doc, index);
        if (!page)
            return {};
        if (!waitFor([&] { return d.jobStatus(d.pageJob(page)); })) {
            d.pageRelease(page);
            return {};
        }
        const QSize target = m_sizes.value(index).toSize().scaled(size, Qt::KeepAspectRatio);
        QImage img(target, QImage::Format_RGB888);
        void *fmt = d.formatCreate(kFormatRgb24, 0, nullptr);
        d.formatRowOrder(fmt, 1);
        d.formatYDirection(fmt, 1);
        const DdjvuRect rect{0, 0, unsigned(target.width()), unsigned(target.height())};
        const bool ok = d.pageRender(page, kRenderColor, &rect, &rect, fmt, img.bytesPerLine(),
                                     reinterpret_cast<char *>(img.bits()));
        d.formatRelease(fmt);
        d.pageRelease(page);
        if (!ok)
            img.fill(Qt::white);
        return img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }

    QImage cover() override { return renderPage(0, QSize(600, 900)); }

private:
    void pump(bool wait)
    {
        const Ddjvu &d = Ddjvu::get();
        if (wait)
            d.messageWait(m_ctx);
        while (d.messagePeek(m_ctx))
            d.messagePop(m_ctx);
    }

    template<typename Status>
    bool waitFor(Status status)
    {
        int s;
        while ((s = status()) < kJobOk)
            pump(true);
        pump(false);
        return s == kJobOk;
    }

    void *m_ctx = nullptr;
    void *m_doc = nullptr;
    QList<QSizeF> m_sizes;
};

} // namespace

std::unique_ptr<BookDocument> openDjvu(const QString &path, QString *error)
{
    auto doc = std::make_unique<DjvuBook>(path);
    if (!doc->load(error))
        return nullptr;
    return doc;
}

} // namespace DBooks::Formats
