// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

class QWidget;

namespace Fenosa {
    // The dialogs behind the buttons of the settings page. They work with the engine directly, not through Backend: nothing else needs
    // what they show.
    void openRulesAndDns(QWidget *window);
    void openPerformance(QWidget *window);
    void openLocalAccess(QWidget *window);
    void openCodes(QWidget *window);
    void openBackups(QWidget *window);
    void openDiagnostics(QWidget *window);
} // namespace Fenosa
