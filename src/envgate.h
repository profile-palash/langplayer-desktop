#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

// Developer/test environment overrides (#236). Production builds
// (-DLANGPLAYER_PRODUCTION_BUILD=ON, every packaging script) ignore
// them entirely, exactly like the Pro key/server overrides: a shipped
// app can never be pointed at another registry, plugin folder,
// Python runtime, speech binary, dictionary folder or secret store
// from the environment. Dev/test builds keep them for fixtures.
namespace EnvGate {

inline bool productionBuild()
{
#ifdef LANGPLAYER_PRODUCTION_BUILD
    return true;
#else
    return false;
#endif
}

inline QString devEnv(const char *name, const QString &fallback = QString())
{
    if (productionBuild())
        return fallback;
    const QString value = qEnvironmentVariable(name);
    return value.isEmpty() ? fallback : value;
}

inline bool devEnvSet(const char *name)
{
    return !productionBuild() && qEnvironmentVariableIsSet(name);
}

} // namespace EnvGate
