// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

#include <bitset>
#include <optional>

#include "include/engine/EngineTypes.h"

namespace Engine {
    class EngineHost;
}

namespace Headless {
    // What a service manager and `--health` want to know: whether the start is complete, whether everything works, and one line
    // that says what is going on. Main thread.
    class Status final : public QObject {
        Q_OBJECT

    public:
        // The start is complete when each of these has happened.
        enum Step { Api, Core, KillSwitch, Resume, StepCount };

        // Create it when the engine exists: at coreStarted the engine has to be told first.
        Status(Engine::EngineHost *engine, qint64 bootMs, QObject *parent = nullptr);

        void done(Step step);
        [[nodiscard]] bool ready() const { return m_done.all(); }
        [[nodiscard]] QStringList missing() const;

        // For how long the profile has been connecting or stopping, 0: it is not.
        [[nodiscard]] qint64 connectingMs() const { return changingMs(Engine::ConnectionState::Connecting); }
        [[nodiscard]] qint64 stoppingMs() const { return changingMs(Engine::ConnectionState::Stopping); }
        // For how long the core has been stuck in a state in which it is of no use, although it should be coming up. Counts from
        // the first call that sees it.
        qint64 coreUselessMs();

        // "Idle", "Connected <profile> (Tun)", "Degraded: <code>" and the like, without line breaks.
        [[nodiscard]] QString line() const;

        // This program's part of the answer to HEALTH, and the whole answer while there is no engine yet.
        [[nodiscard]] QJsonObject health() const;
        static QJsonObject healthOfStart(qint64 bootMs);

    signals:
        void becameReady();
        void lineChanged(const QString &line);

    private:
        void follow(Engine::ConnectionState state);
        void refreshLine();
        [[nodiscard]] bool coreUseful() const;
        [[nodiscard]] bool healthy() const;
        [[nodiscard]] qint64 changingMs(Engine::ConnectionState state) const;
        [[nodiscard]] qint64 stuckSeconds() const;
        [[nodiscard]] QString coreLine() const;
        [[nodiscard]] QString connectionLine() const;

        Engine::EngineHost *m_engine;
        qint64 m_bootMs;
        std::bitset<StepCount> m_done;
        bool m_leaving = false;
        Engine::ConnectionState m_state = Engine::ConnectionState::Idle;
        qint64 m_stateSince = 0;
        std::optional<qint64> m_coreUselessSince;
        QString m_line;
    };
} // namespace Headless
