#include "contextai.h"

#include "appsettings.h"
#include "plugins.h"

#include <QJsonArray>
#include <QJsonObject>

#include <functional>
#include <memory>

ContextAi::ContextAi(QObject *parent)
    : QObject(parent)
{}

void ContextAi::clear()
{
    ++m_serial;
    m_text.clear();
    m_error.clear();
    m_lines.clear();
    m_busy = false;
    emit changed();
}

void ContextAi::finish(int serial, const QString &text, const QString &error)
{
    if (serial != m_serial)
        return;
    m_busy = false;
    m_text = text.trimmed();
    m_error = error;
    emit changed();
}

void ContextAi::explain(const QString &word, const QStringList &lines, const QString &studyLang,
                        const QString &nativeLang)
{
    const int serial = ++m_serial;
    m_lines = lines;
    m_text.clear();
    m_error.clear();
    m_busy = true;
    emit changed();

    AppSettings *settings = AppSettings::instance();
    if (settings->offlineDictionary()) {
        // Offline dictionary only: word help is an outside service, so it is
        // not asked. The offline dictionary content is what gets saved.
        finish(serial, {}, tr("Only downloaded dictionaries is on, so word help is not asked online."));
        return;
    }

    // Add-on only (issues #131/#132): provider, key, model and prompt
    // are the Context add-on's own settings, declared in its manifest,
    // rendered generically by core and passed as request "settings" by
    // Plugins. Core sends only the word and its dialogue. The add-on is
    // looked up on every explain, so installing or updating it takes
    // effect without restarting. No built-in provider behind it.
    const QList<Plugins::Plugin> addons = Plugins::instance()->pluginsOfType(QStringLiteral("context"));
    if (addons.isEmpty()) {
        finish(serial, {}, tr("Install a word help add-on in Settings → Add-ons for word help."));
        return;
    }
    QJsonArray lineArray;
    for (const QString &line : lines)
        lineArray << line;
    const QJsonObject request{{QStringLiteral("action"), QStringLiteral("explain")},
                              {QStringLiteral("word"), word},
                              {QStringLiteral("lines"), lineArray},
                              {QStringLiteral("studyLang"), studyLang},
                              {QStringLiteral("nativeLang"), nativeLang}};
    // Preferred word-help provider first, next on failure (#227).
    auto tryNext = std::make_shared<std::function<void(int)>>();
    *tryNext = [this, serial, addons, request, tryNext](int index) {
        if (index >= addons.size()) {
            finish(serial, {},
                   tr("The word help add-on could not explain that. Check it in Settings → Add-ons, "
                      "or try again."));
            return;
        }
        Plugins::instance()->explain(addons.at(index), request,
                                     [this, serial, index, tryNext](const QString &text, const QString &error) {
                                         Q_UNUSED(error);
                                         if (!text.isEmpty())
                                             finish(serial, text, {});
                                         else
                                             (*tryNext)(index + 1);
                                     });
    };
    (*tryNext)(0);
}
