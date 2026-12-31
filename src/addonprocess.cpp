#include "addonprocess.h"

#include <QProcess>

#if defined(Q_OS_WIN)
#include <windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif

namespace AddonProcess {

void prepare(QProcess *process)
{
#if defined(Q_OS_WIN)
    process->setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments *args) { args->flags |= CREATE_NEW_PROCESS_GROUP; });
#else
    // New session = new process group whose id is the add-on's pid.
    // Runs in the child between fork and exec; only async-signal-safe
    // calls are allowed there.
    process->setChildProcessModifier([] { ::setsid(); });
#endif
}

void killTree(QProcess *process)
{
    if (!process || process->state() == QProcess::NotRunning)
        return;
    const qint64 pid = process->processId();
#if defined(Q_OS_WIN)
    if (pid > 0) {
        // /T kills the whole tree, /F forces it. The add-on itself is
        // still running here (timeout/output cap), so taskkill can
        // walk from it to its children.
        QProcess taskkill;
        taskkill.start(QStringLiteral("taskkill"),
                       {QStringLiteral("/PID"), QString::number(pid), QStringLiteral("/T"), QStringLiteral("/F")});
        if (taskkill.waitForFinished(5000) && process->state() == QProcess::NotRunning)
            return;
    }
    process->kill();
#else
    if (pid > 0 && ::kill(-pid_t(pid), SIGKILL) == 0)
        return;
    // No such group (setsid failed, or the add-on already exited):
    // killing the process itself is the fallback.
    process->kill();
#endif
}

} // namespace AddonProcess
