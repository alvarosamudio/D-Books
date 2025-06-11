// SPDX-License-Identifier: GPL-3.0-or-later
#include "application.h"
#include "icons.h"

#include <QActionGroup>
#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QIconEngine>
#include <QLibraryInfo>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QTranslator>

#include <DGuiApplicationHelper>
#include <DMessageManager>

DWIDGET_USE_NAMESPACE
DGUI_USE_NAMESPACE

namespace DBooks {

namespace {

void loadTranslations(QCoreApplication *app)
{
    // Language chosen in the menu (or DBOOKS_LANG), otherwise the system one.
    QString lang = qEnvironmentVariable("DBOOKS_LANG");
    if (lang.isEmpty())
        lang = QSettings().value(QStringLiteral("language")).toString();
    if (!lang.isEmpty())
        QLocale::setDefault(QLocale(lang));
    const QLocale locale;
    auto *qt = new QTranslator(app);
    if (qt->load(locale, QStringLiteral("qtbase"), QStringLiteral("_"),
                 QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app->installTranslator(qt);
    auto *own = new QTranslator(app);
    if (own->load(locale, QStringLiteral("dbooks"), QStringLiteral("_"), QStringLiteral(":/dbooks/translations")))
        app->installTranslator(own);
    else
        delete own;
}

// Paints the own icon set with the palette text colour so icons always
// match the theme (light or dark) and the text beside them.
class TintedIconEngine : public QIconEngine
{
public:
    explicit TintedIconEngine(const QString &name, const QColor &fixed = QColor())
        : m_name(name)
        , m_fixed(fixed)
    {
    }

    QIconEngine *clone() const override { return new TintedIconEngine(m_name, m_fixed); }
    QString key() const override { return QStringLiteral("dbooks-tinted"); }
    QString iconName() override { return m_name; }

    QColor tint(QIcon::Mode mode) const
    {
        const QPalette pal = QGuiApplication::palette();
        const QColor text = pal.color(QPalette::WindowText);
        const bool darkTheme = text.lightness() > 128;
        QColor c = m_fixed.isValid() ? m_fixed
                   : (mode == QIcon::Selected && darkTheme) ? pal.color(QPalette::HighlightedText)
                                                            : text;
        if (mode == QIcon::Disabled)
            c.setAlphaF(0.45);
        return c;
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State, qreal scale) override
    {
        const QSize px = size * scale;
        QPixmap pm(px);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        const qreal side = qMin(px.width(), px.height());
        Icons::paint(&p, m_name, QRectF((px.width() - side) / 2.0, (px.height() - side) / 2.0, side, side),
                     tint(mode));
        p.end();
        pm.setDevicePixelRatio(scale);
        return pm;
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        painter->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, dpr));
    }

    QSize actualSize(const QSize &size, QIcon::Mode, QIcon::State) override { return size; }
    bool isNull() override { return !Icons::has(m_name); }

private:
    QString m_name;
    QColor m_fixed;
};

} // namespace

DApplication *createApplication(int &argc, char **argv)
{
    auto *app = new DApplication(argc, argv);
    app->setOrganizationName(QStringLiteral("dbooks"));
    app->setApplicationName(QStringLiteral("dbooks"));
    app->setApplicationVersion(QStringLiteral(DBOOKS_VERSION));
    loadTranslations(app);

    app->setApplicationDisplayName(QStringLiteral("D-Books"));
    app->setProductName(QStringLiteral("D-Books"));
    app->setProductIcon(appIcon());
    app->setWindowIcon(appIcon());
    app->setApplicationDescription(
        QCoreApplication::translate("DBooks::App", "Your book library: keep, organise and read books in every format."));
    app->setApplicationLicense(QStringLiteral("GPL-3.0-or-later"));
    app->setApplicationAcknowledgementVisible(false);
    app->setQuitOnLastWindowClosed(true);

    // DBOOKS_THEME=light|dark forces a palette (to check both themes).
    const QString forced = qEnvironmentVariable("DBOOKS_THEME").toLower();
    if (forced == QLatin1String("light"))
        DGuiApplicationHelper::instance()->setPaletteType(DGuiApplicationHelper::LightType);
    else if (forced == QLatin1String("dark"))
        DGuiApplicationHelper::instance()->setPaletteType(DGuiApplicationHelper::DarkType);
    return app;
}

QColor accentColor()
{
    return QColor(QStringLiteral("#a4532b"));
}

QIcon appIcon()
{
    return QIcon::fromTheme(QStringLiteral("dbooks"), QIcon(QStringLiteral(":/dbooks/icons/dbooks.svg")));
}

QIcon themeIcon(const QString &name)
{
    return QIcon(new TintedIconEngine(name));
}

QIcon themeIcon(const QString &name, const QColor &color)
{
    return QIcon(new TintedIconEngine(name, color));
}

QString libraryDirectory()
{
    QString dir = QSettings().value(QStringLiteral("library/folder")).toString();
    if (dir.isEmpty()) {
        QString base = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        if (base.isEmpty())
            base = QDir::homePath();
        dir = base + QStringLiteral("/D-Books");
    }
    QDir().mkpath(dir);
    return dir;
}

QString dataDirectory()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir;
}

QMenu *createLanguageMenu(QWidget *window)
{
    auto *menu = new QMenu(QCoreApplication::translate("DBooks::Language", "Language"), window);
    menu->setIcon(themeIcon(QStringLiteral("language")));
    auto *group = new QActionGroup(menu);
    const QString current = QSettings().value(QStringLiteral("language")).toString();
    const QList<QPair<QString, QString>> langs{
        {QString(), QCoreApplication::translate("DBooks::Language", "System language")},
        {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("es"), QStringLiteral("Español")},
        {QStringLiteral("zh_CN"), QStringLiteral("简体中文")},
        {QStringLiteral("pt"), QStringLiteral("Português")},
        {QStringLiteral("it"), QStringLiteral("Italiano")},
        {QStringLiteral("fr"), QStringLiteral("Français")},
    };
    for (const auto &l : langs) {
        QAction *a = menu->addAction(l.second);
        a->setCheckable(true);
        a->setChecked(l.first == current);
        group->addAction(a);
        const QString code = l.first;
        QObject::connect(a, &QAction::triggered, window, [window, code] {
            QSettings().setValue(QStringLiteral("language"), code);
            DMessageManager::instance()->sendMessage(
                window, themeIcon(QStringLiteral("info")),
                QCoreApplication::translate("DBooks::Language",
                                            "The language will change the next time you open D-Books."));
        });
    }
    return menu;
}

void installDebugGrab(QWidget *widget)
{
    const QString path = qEnvironmentVariable("DBOOKS_GRAB");
    if (path.isEmpty())
        return;
    const int delay = qEnvironmentVariableIntValue("DBOOKS_GRAB_DELAY");
    const QStringList size = qEnvironmentVariable("DBOOKS_GRAB_SIZE").split(QLatin1Char('x'));
    if (size.size() == 2)
        QTimer::singleShot(100, widget, [widget, size] { widget->resize(size[0].toInt(), size[1].toInt()); });
    const QStringList triggers = qEnvironmentVariable("DBOOKS_TRIGGER").split(QLatin1Char(';'), Qt::SkipEmptyParts);
    const int total = delay > 0 ? delay : 1500;
    for (int i = 0; i < triggers.size(); ++i) {
        const QString text = triggers.at(i);
        QTimer::singleShot(total / 3 + i * 500, widget, [widget, text] {
            for (QAction *a : widget->findChildren<QAction *>()) {
                if (a->text().remove(QLatin1Char('&')) == text || a->objectName() == text) {
                    a->trigger();
                    return;
                }
            }
            qWarning() << "DBOOKS_TRIGGER: no action" << text;
        });
    }
    QTimer::singleShot(total, widget, [widget, path] {
        if (QWidget *modal = QApplication::activeModalWidget(); modal && modal != widget) {
            modal->grab().save(path);
            modal->close();
        } else {
            widget->grab().save(path);
        }
        QCoreApplication::quit();
    });
}

} // namespace DBooks
