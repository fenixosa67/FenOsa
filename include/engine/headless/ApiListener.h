// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Overlay.hpp"
#include "include/engine/headless/ApiPort.h"

#include <QJsonObject>
#include <QObject>
#include <QString>

#include <chrono>
#include <functional>

class QTimer;

namespace Headless {
    // The API is the only way into a program without a window. This gives it its key, starts it, and does not give up easily when
    // its address or port cannot be had yet. Main thread.
    class ApiListener final : public QObject {
    public:
        using QObject::QObject;

        // Once the settings can be read. Without a key of its own the API gets one, in config/api.key. If that fails, the API
        // stays off and the program goes on.
        void prepareKey(RemoteApi::Overlay overlay, const QString &configFolder);

        // After EngineHost::create() and before init(). Later: the address asked for does not exist yet. Hopeless: what was asked
        // for on the command line or in the environment cannot be done. Fine: everything else, even when nobody listens.
        enum class Start { Fine, Later, Hopeless };
        Start start();

        // From the main loop on: tries again what has not worked yet, and watches the address. listening: it has worked now.
        // failed: it will not, and this is the exit code to end with.
        void follow(std::function<void()> listening, std::function<void(int exitCode)> failed);

        // For HEALTH. Never says the key.
        [[nodiscard]] QJsonObject status() const;

    private:
        enum class Wait { Nothing, Address, Port };

        void takeOwnKey(RemoteApi::Overlay &overlay);
        Start judgeFailure(const RemoteApi::Effective &wanted, const RemoteApi::ApplyResult &result, const ApiPort &place);
        void every(std::chrono::milliseconds pause, void (ApiListener::*step)());
        void stopWaiting();

        void tryAddress();
        void tryPort();
        void lookForAddress();

        Wait m_wait = Wait::Nothing;
        QTimer *m_retry = nullptr;
        int m_tries = 0;
        int m_freeInARow = 0;
        ApiPort m_watched;
        bool m_addressGone = false;
        QString m_keyProblem;
        std::function<void()> m_listening;
        std::function<void(int)> m_failed;
    };
} // namespace Headless
