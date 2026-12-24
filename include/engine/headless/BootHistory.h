// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/headless/BootRecord.h"

#include <QJsonObject>
#include <QString>

namespace Headless {
    // A service manager starts a crashed program again and again. This remembers across the runs which profile takes them down,
    // so that it is no longer connected at boot, and whether any run had a working core at all. Main thread.
    class BootHistory {
    public:
        // What works for this long is taken to be fine. The supervisor of the core counts the same way.
        static constexpr qint64 kSteadyMs = 60'000;
        // After so many shaky boots in a row the program stays up without a core: its API may be the only way to repair it.
        static constexpr int kMostShakyBoots = 3;

        explicit BootHistory(const QString &configFolder);

        // First thing of every run: judges the end of the last one.
        void beginBoot();
        [[nodiscard]] QJsonObject previousExit() const { return m_previousExit; } // empty: the last run could not say
        [[nodiscard]] int shakyBoots() const { return m_record.shakyBoots; }
        [[nodiscard]] bool staysUp() const { return shakyBoots() >= kMostShakyBoots; }
        void coreIsSteady();

        // ---- The profile that the boot connects ----

        // The wanted profile, or -1 when it has ended too many runs.
        int allowed(int wanted);
        [[nodiscard]] bool refused() const { return m_refused; }

        // From here on a bad end is blamed on the profile, until one of the next three.
        void watch(int profile);
        void unwatch();
        void coreDied();
        void profileIsSteady(int profile);
        [[nodiscard]] bool watching() const { return m_record.watchedSince.has_value(); }

        // The user has started another profile, so the next boot will not ask for the refused one.
        void otherProfileStarted(int profile);

        // ---- The end ----

        void noteExit(int code, const QString &reason);

    private:
        void blame(const QString &event);
        void save() const { m_record.write(m_path); }

        QString m_path;
        BootRecord m_record;
        QJsonObject m_previousExit;
        bool m_refused = false;
    };
} // namespace Headless
