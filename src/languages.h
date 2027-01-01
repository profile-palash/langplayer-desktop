#pragma once

#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

struct Language {
    QString code; // what translation services take (ISO 639-1, or zh-CN)
    QString name;
    QStringList iso2; // ISO 639-2 codes used in Matroska / mpv track languages
};

namespace Languages {

const QVector<Language> &all();
// Index into all() for an ISO 639-1, ISO 639-2 or full BCP 47 locale, or -1.
// all() is data-driven (QLocale) beyond the original list; see languages.cpp.
int indexOf(const QString &anyCode);
bool sameLanguage(const QString &a, const QString &b);
QString displayName(const QString &anyCode);
// [{ code, name }] for combo boxes.
QVariantList model();

} // namespace Languages
