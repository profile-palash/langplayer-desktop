#include "session.h"

#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

#include <clocale>

Q_IMPORT_QML_PLUGIN(LangPlayerPlugin)

// Loads the real window with the Software renderer: every QML file must load without warnings,
// and the main flows must work through the keyboard.
class TestUi : public QObject
{
    Q_OBJECT

private:
    QQmlApplicationEngine *m_engine = nullptr;
    QQuickWindow *m_window = nullptr;
    Session *m_session = nullptr;
    QList<QQmlError> m_warnings;

    void key(int k, Qt::KeyboardModifiers mods = Qt::NoModifier) { QTest::keyClick(m_window, Qt::Key(k), mods); }

    QStringList openPopups() const
    {
        QStringList out;
        for (QObject *o : m_window->findChildren<QObject *>()) {
            // "visible" rather than "opened": a closing popup stays modal until its exit transition ends.
            if (o->inherits("QQuickPopup") && o->property("visible").toBool())
                out << QString::fromLatin1(o->metaObject()->className());
        }
        return out;
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        std::setlocale(LC_NUMERIC, "C");
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
        QQuickStyle::setStyle(QStringLiteral("Material"));

        m_engine = new QQmlApplicationEngine(this);
        connect(m_engine, &QQmlEngine::warnings, this, [this](const QList<QQmlError> &w) { m_warnings += w; });
        m_engine->loadFromModule("LangPlayer", "Main");
        QCOMPARE(m_engine->rootObjects().size(), 1);
        m_window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().first());
        QVERIFY(m_window);
        m_session = m_window->findChild<Session *>();
        QVERIFY(m_session);
        m_window->resize(1280, 800);
        m_window->show();
        m_window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
    }

    void homeLoadsCleanly()
    {
        QVERIFY(!m_window->grabWindow().isNull());
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void playerWithSubtitles()
    {
        CueList cues;
        cues << Cue{1, 1000, 2500, "Hello there"} << Cue{2, 4000, 6000, "How are you?"};
        m_session->setCuesForTesting(cues);
        m_session->updateTime(1.2);
        QTRY_COMPARE(m_session->activeText(), QStringLiteral("Hello there"));
        QVERIFY(!m_window->grabWindow().isNull());

        QSignalSpy seeks(m_session, &Session::seekRequested);
        QVERIFY(m_window->property("playerKeys").toBool());
        key(Qt::Key_D);
        QCOMPARE(m_session->activeIndex(), 1);
        key(Qt::Key_A);
        QCOMPARE(m_session->activeIndex(), 0);
        QCOMPARE(seeks.count(), 2);

        key(Qt::Key_Q);
        QVERIFY(m_session->autoPause());
        key(Qt::Key_Q);
        QVERIFY(!m_session->autoPause());

        key(Qt::Key_X);
        QCOMPARE(m_session->syncOffsetMs(), 100);
        key(Qt::Key_Z);
        key(Qt::Key_Z);
        QCOMPARE(m_session->syncOffsetMs(), -100);
        m_session->setSyncOffsetMs(0);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void longSubtitlesKeepPanelHeight()
    {
        QQuickItem *panel = nullptr;
        for (QQuickItem *item : m_window->findChildren<QQuickItem *>()) {
            if (QByteArray(item->metaObject()->className()).startsWith("SubtitlePanel"))
                panel = item;
        }
        QVERIFY(panel);
        QTRY_VERIFY(panel->height() > 0);
        const qreal height = panel->height();

        CueList cues;
        cues << Cue{1, 1000, 2500, "Short"}
             << Cue{2, 4000, 6000, "One line\nanother line\na third line\nand a fourth line that keeps going on"};
        m_session->setCuesForTesting(cues);
        m_session->updateTime(5);
        QTRY_VERIFY(m_session->activeText().contains("fourth"));
        QVERIFY(!m_window->grabWindow().isNull());
        QCOMPARE(panel->height(), height);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void layoutsRender()
    {
        const QString start = m_window->property("layouts").toStringList().value(0);
        QVERIFY(!start.isEmpty());
        for (int i = 0; i < 3; ++i) {
            key(Qt::Key_L);
            QVERIFY(!m_window->grabWindow().isNull());
        }
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void popupsOpen()
    {
        key(Qt::Key_F1);
        QTRY_COMPARE(openPopups().size(), 1);
        QVERIFY(!m_window->grabWindow().isNull());
        key(Qt::Key_Escape);
        QTRY_COMPARE(openPopups(), QStringList());
        key(Qt::Key_Comma, Qt::ControlModifier);
        QTRY_COMPARE(openPopups().size(), 1);
        QVERIFY(!m_window->grabWindow().isNull());
        key(Qt::Key_Escape);
        QTRY_COMPARE(openPopups(), QStringList());
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void studyKeysCloseDictionary()
    {
        CueList cues;
        cues << Cue{1, 1000, 2500, "Hello there"} << Cue{2, 4000, 6000, "How are you?"};
        m_session->setCuesForTesting(cues);
        m_session->updateTime(1.2);
        QMetaObject::invokeMethod(m_window, "openWord", Q_ARG(QVariant, QStringLiteral("Hello")),
                                  Q_ARG(QVariant, QPointF(400, 400)));
        QTRY_VERIFY(openPopups().size() >= 1);
        // ApplicationShortcuts in Main dismiss the dictionary (no duplicate popup Shortcuts).
        key(Qt::Key_Space);
        QTRY_VERIFY(openPopups().isEmpty());
        QMetaObject::invokeMethod(m_window, "openWord", Q_ARG(QVariant, QStringLiteral("Hello")),
                                  Q_ARG(QVariant, QPointF(400, 400)));
        QTRY_VERIFY(openPopups().size() >= 1);
        key(Qt::Key_D);
        QTRY_VERIFY(openPopups().isEmpty());
        QCOMPARE(m_session->activeIndex(), 1);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void closeReturnsHome()
    {
        QMetaObject::invokeMethod(m_window, "dismissStudyPopups");
        key(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(!m_session->hasMedia());
        QVERIFY(!m_window->grabWindow().isNull());
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void openingFromLinkFieldKeepsShortcuts()
    {
        QMetaObject::invokeMethod(m_window, "dismissStudyPopups");
        if (m_session->hasMedia())
            key(Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(!m_session->hasMedia());
        QTRY_VERIFY(m_window->property("typing").toBool());
        CueList cues;
        cues << Cue{1, 1000, 2500, "Hello there"};
        m_session->setCuesForTesting(cues);
        QTRY_VERIFY(m_window->property("playerKeys").toBool());
        const bool before = m_session->autoPause();
        key(Qt::Key_Q);
        QCOMPARE(m_session->autoPause(), !before);
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.value(0).toString()));
    }

    void cleanupTestCase()
    {
        delete m_engine;
        m_engine = nullptr;
    }
};

QTEST_MAIN(TestUi)
#include "tst_ui.moc"
