#pragma once

class QProcess;

// Running add-on programs safely (#184): an add-on is a subprocess that
// may spawn children of its own (a downloader, a helper). Killing only
// the add-on process on a timeout or an output-cap breach used to leave
// those children running. Add-ons therefore start in their own process
// group/session, and killTree() stops the whole tree.
namespace AddonProcess {

// Call before QProcess::start(): puts the add-on in its own process
// group (Unix session / Windows process group) so killTree() can stop
// everything it spawned. The add-on's stdin/stdout/stderr pipes and
// working directory are unchanged.
void prepare(QProcess *process);

// Kill the add-on and every child it spawned, immediately. Safe to
// call when the process already exited or never started.
void killTree(QProcess *process);

} // namespace AddonProcess
