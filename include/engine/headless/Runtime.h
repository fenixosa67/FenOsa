// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineHost.h"
#include "include/engine/headless/BootHistory.h"
#include "include/engine/headless/ExitDesk.h"
#include "include/engine/headless/Policy.h"

#include <QJsonObject>
#include <QObject>
#include <QString>

namespace Headless {
    class ApiListener;
    class BootResume;
    class CoreWatch;
    class ServiceLink;
    class Status;

    // Everything that stands around the engine when there is no window. There is one, for as long as the engine works.
    // Main thread.
    class Runtime final : public QObject {
    public:
        // After EngineHost::create() and before init(). restartsInPlace: exit code 75 replaces the process by a new one.
        // The API is somebody else's, but its state belongs into the answer to HEALTH.
        Runtime(Engine::EngineHost *engine, const ApiListener &api, const QString &configFolder, qint64 bootMs, bool restartsInPlace);
        ~Runtime() override;

        static Runtime *current();
        // Any thread, also in a program with a window, which then simply ends.
        static void requestExit(int code, const QString &reason);

        // Reads what the last runs have left behind, and says which profile the engine is to connect first.
        Engine::EngineHost::BootStart beginBoot(bool resume);
        // Just before the main loop.
        void beforeLoop();

        [[nodiscard]] Policy *policy() { return &m_policy; }
        [[nodiscard]] ExitDesk &exits() { return m_exits; }
        [[nodiscard]] Status &status() { return *m_status; }
        [[nodiscard]] ServiceLink &service() { return *m_service; }

        // The answer to HEALTH.
        [[nodiscard]] QJsonObject health() const;

    private:
        Engine::EngineHost *m_engine;
        const ApiListener &m_api;
        qint64 m_bootMs;
        Policy m_policy;
        BootHistory m_history;
        ExitDesk m_exits;
        Status *m_status;
        ServiceLink *m_service;
        BootResume *m_resume;
        CoreWatch *m_core;
    };
} // namespace Headless
