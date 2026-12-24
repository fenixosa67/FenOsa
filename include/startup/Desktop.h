// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <functional>

class QApplication;

namespace Fenosa {
    struct CommandLine;
    class InstanceChannel;
    class LaunchInbox;

    // What the program with a window needs from the desktop it runs on. main() calls these in order.

    // macOS passes opened links and files as events instead of arguments. Nothing to do elsewhere.
    void collectOpenEvents(QApplication &app, LaunchInbox &inbox);

    // The coloured emoji that come with the program.
    void useBundledEmoji();

    // The end of the session of the user. stop has to finish the work before it returns.
    void onSessionEnd(QApplication &app, std::function<void()> stop);

    // A copy without a window may already run for another data folder; TUN then belongs to it.
    void tellAboutHeadlessCopy();

#ifdef Q_OS_WIN
    // For the setting "run as administrator". True: a copy with these rights has started and gets the waiting requests,
    // this one has to exit.
    bool continueAsAdministrator(InstanceChannel &channel, LaunchInbox &inbox, const CommandLine &commandLine);
#endif
} // namespace Fenosa
