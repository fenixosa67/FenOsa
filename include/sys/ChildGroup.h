// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

class QProcess;

// Without a window a terminal would send its Ctrl+C or its end to the core and the kill switch's guard as well, before
// FenOsa can stop them in their order. In groups of their own they do not notice.
namespace Sys::ChildGroup {
    // Before the first of them is started. Until then the others do nothing.
    void Use();
    // Before start(). On Windows also without a console window.
    void Prepare(QProcess *process);
    // Unix: ends all that a running one has started, and it too; elsewhere nothing. The process still needs its kill().
    void Kill(QProcess *process);
}
