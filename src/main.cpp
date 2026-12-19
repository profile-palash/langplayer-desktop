// LangPlayer — a language-learning video player: mpv playback with clickable subtitles,
// a transcript, instant previous / repeat / next subtitle, word lookup and translation.

#include "session.h"

#include <QCommandLineParser>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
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
    engine.loadFromModule("LangPlayer", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;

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
