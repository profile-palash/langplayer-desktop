// LangPlayer — a language-learning video player: mpv playback with clickable subtitles,
// a transcript, instant previous / repeat / next subtitle, word lookup and translation.

#include "session.h"
#include "supportlog.h"

#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QStandardPaths>
#include <QSurfaceFormat>
#include <QTimer>
#include <QtQml/QQmlExtensionPlugin>

#include <algorithm>
#include <clocale>

Q_IMPORT_QML_PLUGIN(LangPlayerPlugin)

namespace {

Session *findSession(QQmlApplicationEngine &engine)
{
    const auto roots = engine.rootObjects();
    return roots.isEmpty() ? nullptr : roots.constFirst()->findChild<Session *>();
}

// macOS delivers "Open With" and Finder double-clicks as events rather than arguments.
class FileOpenFilter : public QObject
{
public:
    explicit FileOpenFilter(QQmlApplicationEngine *engine)
        : m_engine(engine)
    {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::FileOpen) {
            const auto *open = static_cast<QFileOpenEvent *>(event);
            if (Session *session = findSession(*m_engine)) {
                session->open(open->file().isEmpty() ? open->url().toString() : open->file());
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QQmlApplicationEngine *m_engine;
};

// Draws the window offscreen, presses keys through its Shortcuts, saves a PNG and quits.
// Used for README screenshots and visual checks: LANGPLAYER_SCREENSHOT=out.png langplayer
void scheduleScreenshot(QGuiApplication &app, QQmlApplicationEngine &engine, const QString &path)
{
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    const QStringList size = qEnvironmentVariable("LANGPLAYER_SCREENSHOT_SIZE", "1280x800").split(u'x');
    if (window && size.size() == 2)
        window->resize(size[0].toInt(), size[1].toInt());
    const QStringList keys = qEnvironmentVariable("LANGPLAYER_SCREENSHOT_KEYS").split(u' ', Qt::SkipEmptyParts);
    for (int i = 0; i < keys.size(); ++i) {
        QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
            for (QObject *o : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                if (qstrcmp(o->metaObject()->className(), "QQuickShortcut") != 0 || !o->property("enabled").toBool())
                    continue;
                QStringList sequences = o->property("sequences").toStringList();
                sequences << o->property("sequence").toString();
                if (std::any_of(sequences.cbegin(), sequences.cend(),
                                [&key](const QString &s) { return QKeySequence(s) == key; })) {
                    QMetaObject::invokeMethod(o, "activated");
                    break;
                }
            }
        });
    }
    if (const QString word = qEnvironmentVariable("LANGPLAYER_SCREENSHOT_WORD"); !word.isEmpty()) {
        // Opens the dictionary as if the word had been clicked near the bottom middle of the window.
        QTimer::singleShot(800 + int(keys.size()) * 300, &app, [&engine, word] {
            QObject *root = engine.rootObjects().constFirst();
            const QPointF at(root->property("width").toReal() * 0.35, root->property("height").toReal() * 0.45);
            QMetaObject::invokeMethod(root, "openWord", Q_ARG(QVariant, word), Q_ARG(QVariant, at),
                                      Q_ARG(QVariant, -1));
        });
    }
    if (const QString page = qEnvironmentVariable("LANGPLAYER_SCREENSHOT_PAGE"); !page.isEmpty()) {
        QTimer::singleShot(800 + int(keys.size()) * 300, &app, [&engine, page] {
            QMetaObject::invokeMethod(engine.rootObjects().constFirst(), "openSettingsPage", Q_ARG(QVariant, page));
        });
    }
    const int delay = qEnvironmentVariableIntValue("LANGPLAYER_SCREENSHOT_DELAY_MS");
    QTimer::singleShot(800 + int(keys.size()) * 300 + (delay > 0 ? delay : 1500), &app, [&engine, path] {
        if (auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
            w->grabWindow().save(path);
        QCoreApplication::quit();
    });
}

} // namespace

int main(int argc, char *argv[])
{
    // Warnings and errors go to the in-memory support log, with private
    // data removed when copied.
    static QtMessageHandler previousHandler =
        qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &context, const QString &message) {
            if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
                SupportLog::instance()->add(message);
            if (previousHandler)
                previousHandler(type, context, message);
        });
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    // EGL on X11 too: mpv's VAAPI interop needs an EGL context, GLX can't share frames with it.
    if (qEnvironmentVariableIsEmpty("QT_XCB_GL_INTEGRATION"))
        qputenv("QT_XCB_GL_INTEGRATION", "xcb_egl");
#endif
#if defined(Q_OS_MACOS)
    // macOS only offers modern OpenGL through a core profile context.
    QSurfaceFormat format = QSurfaceFormat::defaultFormat();
    format.setVersion(3, 2);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QSurfaceFormat::setDefaultFormat(format);
#endif

    QGuiApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("LangPlayer"));
    app.setApplicationName(QStringLiteral("LangPlayer"));
    app.setApplicationVersion(QStringLiteral(LANGPLAYER_VERSION));
    app.setDesktopFileName(QStringLiteral("langplayer"));
    app.setWindowIcon(QIcon(QStringLiteral(":/qt/qml/LangPlayer/resources/langplayer.png")));

    // libmpv refuses to start unless numbers are formatted the C way.
    std::setlocale(LC_NUMERIC, "C");

#if defined(Q_OS_LINUX)
    // The AppImage bundles OpenSSL, whose compiled-in CA paths (and Qt's system-CA search)
    // match the build distribution, not necessarily the user's: with no CA certificates
    // found, every HTTPS request (translation, dictionary, Drive) fails verification while
    // a direct build on the same machine works. Fall back to the CA bundle shipped in the
    // AppImage (packaging/linux/appimage.sh) when the system store comes up empty.
    // FFmpeg's OpenSSL (used by libmpv for HTTPS streams) does not read Qt's
    // configuration, so point it at the same bundle through SSL_CERT_FILE.
    const QString bundled =
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/ca-certificates/ca-certificates.crt");
    if (qEnvironmentVariableIsEmpty("SSL_CERT_FILE") && QFile::exists(bundled))
        qputenv("SSL_CERT_FILE", bundled.toUtf8());
    if (QSslConfiguration::defaultConfiguration().caCertificates().isEmpty()) {
        const QList<QSslCertificate> certs = QSslCertificate::fromPath(bundled, QSsl::Pem);
        if (!certs.isEmpty()) {
            QSslConfiguration config = QSslConfiguration::defaultConfiguration();
            config.setCaCertificates(certs);
            QSslConfiguration::setDefaultConfiguration(config);
        }
    }
#endif

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Language-learning video player built on mpv."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("media"), QStringLiteral("A video file or an http(s) link to open."));
    parser.process(app);

    // mpv renders through OpenGL, so Qt Quick must use it too (not Direct3D, Metal or Vulkan).
    const bool offscreen = QGuiApplication::platformName() == u"offscreen";
    QQuickWindow::setGraphicsApi(offscreen ? QSGRendererInterface::Software : QSGRendererInterface::OpenGL);
    QQuickStyle::setStyle(QStringLiteral("Material"));

    QQmlApplicationEngine engine;
    // Belt and braces for the Windows bundle: windeployqt puts QML modules in qml/ next to
    // the exe, while MSYS2's Qt only searches share/qt6/qml unless qt.conf redirects it.
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/qml"));
    QStringList startupErrors;
    QObject::connect(&engine, &QQmlEngine::warnings, &app, [&startupErrors](const QList<QQmlError> &warnings) {
        for (const QQmlError &warning : warnings)
            startupErrors << warning.toString();
    });
    engine.loadFromModule("LangPlayer", "Main");
    if (engine.rootObjects().isEmpty()) {
        // A GUI-subsystem app has no console, so without this a broken bundle (for example
        // QML modules Qt cannot find) exits with no window and no message at all.
        const QString logDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(logDir);
        QFile log(logDir + QStringLiteral("/startup-error.log"));
        if (log.open(QIODevice::WriteOnly | QIODevice::Text)) {
            const QString report =
                QStringLiteral("LangPlayer %1 failed to start at %2\n%3\n")
                    .arg(QStringLiteral(LANGPLAYER_VERSION), QDateTime::currentDateTime().toString(Qt::ISODate),
                         startupErrors.join(u'\n'));
            log.write(report.toUtf8());
        }
        return 1;
    }

    FileOpenFilter fileOpen(&engine);
    app.installEventFilter(&fileOpen);

    if (!parser.positionalArguments().isEmpty()) {
        if (Session *session = findSession(engine))
            session->open(parser.positionalArguments().constFirst());
    }

    if (const QString shot =
            qEnvironmentVariable("LANGPLAYER_SCREENSHOT", qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"));
        !shot.isEmpty())
        scheduleScreenshot(app, engine, shot);

    return app.exec();
}
