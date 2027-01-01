#include "languages.h"

#include <QLocale>
#include <QVariantMap>

#include <algorithm>

namespace Languages {

const QVector<Language> &all()
{
    // The languages LangPlayer has always offered come first, with the
    // exact codes stored settings and add-ons already use. Every other
    // language Qt knows follows, data-driven from QLocale (#235): core
    // no longer bounds which languages an add-on can serve. Script
    // variants keep their full locale (zh-Hans, zh-Hant, sr-Latn,
    // pt-BR-style territory variants where Qt lists a distinct
    // language+script); matching still falls back to the base language.
    static const QVector<Language> list = [] {
        QVector<Language> out = {
            {"ar", "Arabic", {"ara"}},
            {"bn", "Bengali", {"ben"}},
            {"zh-CN", "Chinese", {"chi", "zho"}},
            {"cs", "Czech", {"cze", "ces"}},
            {"da", "Danish", {"dan"}},
            {"nl", "Dutch", {"dut", "nld"}},
            {"en", "English", {"eng"}},
            {"fi", "Finnish", {"fin"}},
            {"fr", "French", {"fre", "fra"}},
            {"de", "German", {"ger", "deu"}},
            {"el", "Greek", {"gre", "ell"}},
            {"he", "Hebrew", {"heb"}},
            {"hi", "Hindi", {"hin"}},
            {"hu", "Hungarian", {"hun"}},
            {"id", "Indonesian", {"ind"}},
            {"it", "Italian", {"ita"}},
            {"ja", "Japanese", {"jpn"}},
            {"ko", "Korean", {"kor"}},
            {"ms", "Malay", {"may", "msa"}},
            {"no", "Norwegian", {"nor", "nob", "nno"}},
            {"fa", "Persian", {"per", "fas"}},
            {"pl", "Polish", {"pol"}},
            {"pt", "Portuguese", {"por"}},
            {"ro", "Romanian", {"rum", "ron"}},
            {"ru", "Russian", {"rus"}},
            {"es", "Spanish", {"spa"}},
            {"sv", "Swedish", {"swe"}},
            {"ta", "Tamil", {"tam"}},
            {"th", "Thai", {"tha"}},
            {"tr", "Turkish", {"tur"}},
            {"uk", "Ukrainian", {"ukr"}},
            {"ur", "Urdu", {"urd"}},
            {"vi", "Vietnamese", {"vie"}},
        };
        QStringList seen;
        for (const Language &l : out)
            seen << l.code.toLower();
        QVector<Language> extra;
        const QList<QLocale> locales =
            QLocale::matchingLocales(QLocale::AnyLanguage, QLocale::AnyScript, QLocale::AnyCountry);
        for (const QLocale &locale : locales) {
            if (locale.language() == QLocale::C)
                continue;
            // Language + script, no territory: "pt", "zh-Hans",
            // "sr-Latn". Territory-only variants share the language
            // entry; a stored full locale (pt-BR) still matches it.
            QString code = locale.bcp47Name();
            const QStringList parts = code.split(u'-');
            if (parts.size() > 1 && parts.at(1).size() == 2)
                code = parts.at(0); // drop territory, keep script (4 letters)
            else if (parts.size() > 2)
                code = parts.at(0) + u'-' + parts.at(1);
            if (code.isEmpty() || seen.contains(code.toLower()))
                continue;
            seen << code.toLower();
            QString name = QLocale::languageToString(locale.language());
            if (parts.size() > 1 && parts.at(1).size() == 4)
                name += QStringLiteral(" (%1)").arg(QLocale::scriptToString(locale.script()));
            if (!name.isEmpty())
                extra << Language{code, name, {}};
        }
        std::sort(extra.begin(), extra.end(),
                  [](const Language &a, const Language &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
        out += extra;
        return out;
    }();
    return list;
}

namespace {
QString normalized(const QString &anyCode)
{
    return anyCode.trimmed().toLower().replace(u'_', u'-');
}
QString baseOf(const QString &code)
{
    return normalized(code).section(u'-', 0, 0);
}
} // namespace

int indexOf(const QString &anyCode)
{
    const QString code = normalized(anyCode);
    if (code.isEmpty() || code == u"und")
        return -1;
    const auto &list = all();
    // Exact full locale first (zh-hans, pt-br stored values, sr-latn),
    // then the base language / ISO 639-2 code, as before.
    for (int i = 0; i < list.size(); ++i)
        if (list[i].code.toLower() == code)
            return i;
    const QString base = baseOf(code);
    for (int i = 0; i < list.size(); ++i) {
        const Language &l = list[i];
        if (baseOf(l.code) == base || l.iso2.contains(base))
            return i;
    }
    return -1;
}

bool sameLanguage(const QString &a, const QString &b)
{
    if (baseOf(a).isEmpty() || baseOf(b).isEmpty())
        return false;
    if (baseOf(a) == baseOf(b))
        return true;
    const int ia = indexOf(a);
    return ia >= 0 && ia == indexOf(b);
}

QString displayName(const QString &anyCode)
{
    const int i = indexOf(anyCode);
    if (i >= 0 && all()[i].code.toLower() == normalized(anyCode))
        return all()[i].name;
    // A full locale we only know by its base (pt-BR): name it from Qt
    // so the dialect is not silently truncated away.
    const QLocale locale(anyCode.trimmed().replace(u'_', u'-'));
    if (locale.language() != QLocale::C) {
        QString name = QLocale::languageToString(locale.language());
        if (locale.script() != QLocale::AnyScript && normalized(anyCode).contains(u'-'))
            name += QStringLiteral(" (%1)").arg(locale.nativeTerritoryName().isEmpty()
                                                    ? QLocale::scriptToString(locale.script())
                                                    : locale.nativeTerritoryName());
        if (!name.isEmpty())
            return name;
    }
    return i >= 0 ? all()[i].name : anyCode;
}

QVariantList model()
{
    QVariantList out;
    for (const Language &l : all())
        out << QVariantMap{{"code", l.code}, {"name", l.name}};
    return out;
}

} // namespace Languages
