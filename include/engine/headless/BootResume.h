// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineHost.h"

#include <QObject>

namespace Headless {
    class BootHistory;
    class ExitDesk;

    // Connects the profile used last when the program starts, and watches over it, so that BootHistory learns whether it was
    // the profile that ended the run. Main thread.
    class BootResume final : public QObject {
    public:
        // Create it before the engine starts: the signals must not be missed.
        BootResume(Engine::EngineHost *engine, BootHistory &history, const ExitDesk &exits, QObject *parent = nullptr);

        // What the engine is to connect as soon as the core runs. Once, after BootHistory::beginBoot().
        Engine::EngineHost::BootStart choose(bool wanted);

        // The core gave up before the profile had its turn, and is being started once more: the profile goes along.
        void tryAgain();

    private:
        using Outcome = Engine::StartOutcome;

        [[nodiscard]] int remembered(bool wanted) const;
        void onDispatch(int profile);
        void onCoreEnd();
        void onStartEnd(quint64 serial, int profile, Outcome outcome);
        void onRunning();
        void checkLater(int profile);
        void isSteady(int profile);
        void liftRefusal(int profile);

        // Waiting: not begun yet. Watched: begun, and a bad end now is the fault of the profile. Over: no longer our business.
        enum class Phase { Waiting, Watched, Over };

        Engine::EngineHost *m_engine;
        BootHistory &m_history;
        const ExitDesk &m_exits;
        Engine::EngineHost::BootStart m_start;
        Phase m_phase = Phase::Over;
        int m_owed = -1;          // the profile that tryAgain() starts
        quint64 m_changes = 0;    // of the connection or the core; an answer from before the last one is out of date
    };
} // namespace Headless
