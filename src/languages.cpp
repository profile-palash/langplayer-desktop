#include "languages.h"

#include <QVariantMap>

namespace Languages {

const QVector<Language> &all()
{
    // clang-format off
    static const QVector<Language> list = {
        {"ar", "Arabic", {"ara"}},          {"bn", "Bengali", {"ben"}},
        {"zh-CN", "Chinese", {"chi", "zho"}}, {"cs", "Czech", {"cze", "ces"}},
        {"da", "Danish", {"dan"}},          {"nl", "Dutch", {"dut", "nld"}},
        {"en", "English", {"eng"}},         {"fi", "Finnish", {"fin"}},
        {"fr", "French", {"fre", "fra"}},   {"de", "German", {"ger", "deu"}},
        {"el", "Greek", {"gre", "ell"}},    {"he", "Hebrew", {"heb"}},
        {"hi", "Hindi", {"hin"}},           {"hu", "Hungarian", {"hun"}},
        {"id", "Indonesian", {"ind"}},      {"it", "Italian", {"ita"}},
        {"ja", "Japanese", {"jpn"}},        {"ko", "Korean", {"kor"}},
        {"ms", "Malay", {"may", "msa"}},    {"no", "Norwegian", {"nor", "nob", "nno"}},
        {"fa", "Persian", {"per", "fas"}},  {"pl", "Polish", {"pol"}},
        {"pt", "Portuguese", {"por"}},      {"ro", "Romanian", {"rum", "ron"}},
        {"ru", "Russian", {"rus"}},         {"es", "Spanish", {"spa"}},
        {"sv", "Swedish", {"swe"}},         {"ta", "Tamil", {"tam"}},
        {"th", "Thai", {"tha"}},            {"tr", "Turkish", {"tur"}},
        {"uk", "Ukrainian", {"ukr"}},       {"ur", "Urdu", {"urd"}},
        {"vi", "Vietnamese", {"vie"}},
    };
    // clang-format on
    return list;
}

int indexOf(const QString &anyCode)
{
    const QString code = anyCode.trimmed().toLower();
    if (code.isEmpty() || code == u"und")
        return -1;
    const QString base = code.section(u'-', 0, 0).section(u'_', 0, 0);
    const auto &list = all();
    for (int i = 0; i < list.size(); ++i) {
        const Language &l = list[i];
        if (l.code.toLower() == code || l.code.section(u'-', 0, 0).toLower() == base || l.iso2.contains(base))
            return i;
    }
    return -1;
}

bool sameLanguage(const QString &a, const QString &b)
{
    const int ia = indexOf(a);
    return ia >= 0 && ia == indexOf(b);
}

QString displayName(const QString &anyCode)
{
    const int i = indexOf(anyCode);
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
