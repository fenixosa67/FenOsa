// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

class QDir;

namespace Headless::Preflight {
    // The FenOsa that works on the data folder right now, and what it says about itself.
    struct Owner {
        qint64 pid = 0; // 0: there is none
        QString who;    // "the headless FenOsa of this data dir"

        // It has told its state; otherwise nothing of the following is known.
        bool hasStatus = false;
        QString connection;
        QString apiState;
        QString apiListen;
        QString apiError;
        bool usesPorts = false; // a profile runs, so that its core holds the ports of the settings
        bool runsTun = false;

        // Asks for the status. While it is still starting it has none.
        void askStatus(const QDir &dataFolder);
        // Its API is on the port that it names, or waits for the address to come back.
        [[nodiscard]] bool hasApi() const;
    };
} // namespace Headless::Preflight
