// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/ApiListener.h"

#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/ApiOptions.h"
#include "include/startup/OpenFolder.h"

#include <QDir>
#include <QTimer>

#include <utility>

namespace Headless {
    namespace {
        using Outcome = RemoteApi::ApplyResult::State;

        // An address that was asked for: it may come up a little later than we do. Then the program gives up.
        constexpr std::chrono::seconds addressRetry{1};
        constexpr int addressTries = 30;
        // The port of an API that nobody asked for in particular: no reason to end, ever.
        constexpr std::chrono::seconds portRetry{30};
        constexpr std::chrono::seconds addressLook{20};

        RemoteApi::ApplyResult apply(const RemoteApi::Effective &wanted) {
            return RemoteApi::Server::instance()->applyAndWait(wanted.config);
        }

        bool lacksAddress(const RemoteApi::ApplyResult &result) {
            return result.state == Outcome::BindFailed && result.error == QAbstractSocket::SocketAddressNotAvailableError;
        }

        QString nameOfSource(RemoteApi::ConfigSource source) {
            switch (source) {
                case RemoteApi::ConfigSource::Flags:
                    return QStringLiteral("flags");
                case RemoteApi::ConfigSource::Environment:
                    return QStringLiteral("env");
                case RemoteApi::ConfigSource::Default:
                    return QStringLiteral("default");
                case RemoteApi::ConfigSource::Settings:
                    break;
            }
            return QStringLiteral("settings");
        }

        QString nameOfOutcome(Outcome outcome) {
            switch (outcome) {
                case Outcome::Listening:
                    return QStringLiteral("listening");
                case Outcome::KeyInvalid:
                    return QStringLiteral("key_invalid");
                case Outcome::BindFailed:
                    return QStringLiteral("failed");
                case Outcome::Off:
                    break;
            }
            return QStringLiteral("off");
        }

        QString originOf(const RemoteApi::Effective &wanted) {
            return QStringLiteral("source %1, key from %2")
                .arg(nameOfSource(wanted.source), wanted.keyFile.isEmpty() ? QStringLiteral("the settings") : wanted.keyFile);
        }

        void logMissingKey(const QString &place, const RemoteApi::Effective &wanted) {
            // What is wrong with a file was said when it was read.
            const auto advice = wanted.keyFile.isEmpty() ? QStringLiteral("; pass --api-key-file FILE (or FENOSA_API_KEY_FILE)") : QString();
            LOG_WARN(QStringLiteral("[API] Not listening on %1: the key is missing or invalid (%2)%3").arg(place, originOf(wanted), advice));
        }
    } // namespace

    // ---- The key ----

    void ApiListener::prepareKey(RemoteApi::Overlay overlay, const QString &configFolder) {
        overlay.defaultKeyFile = QDir(configFolder).absoluteFilePath(QStringLiteral("api.key"));
        const bool hasOther = !overlay.keyFile.isEmpty() || Configs::dataManager->settingsRepo->remote_api_enable;
        if (!hasOther && !isSwitchedOff(overlay)) takeOwnKey(overlay);
        RemoteApi::SetOverlay(overlay);
    }

    void ApiListener::takeOwnKey(RemoteApi::Overlay &overlay) {
        const auto &path = overlay.defaultKeyFile;
        const auto file = RemoteApi::LoadKeyFile(path, true);
        if (!file.error.isEmpty()) {
            m_keyProblem = QStringLiteral("the key file %1 is not usable: %2; delete it to have a new key created at the next "
                                          "start, or write one with: fenosactl keygen -o %1").arg(path, file.error);
            LOG_WARN(QStringLiteral("[API] Not listening: %1").arg(m_keyProblem));
            return;
        }
        overlay.key = file.key;
        if (file.replaced) {
            LOG_WARN(QStringLiteral("[API] The key file %1 held no key (an interrupted first start?); created a new one. Clients "
                                    "need it again: FenOsa --headless --print-connection").arg(path));
        } else if (file.created) {
            LOG_INFO(QStringLiteral("[API] Created the key file %1 (owner only); FenOsa --headless --print-connection tells "
                                    "fenosactl where to find it.").arg(path));
        }
    }

    // ---- The first try ----

    ApiListener::Start ApiListener::start() {
        const auto wanted = RemoteApi::EffectiveConfig();
        if (wanted.config.enabled && !wanted.config.lan && RemoteApi::CurrentOverlay().adminLan.value_or(false)) {
            LOG_WARN(QStringLiteral("[API] --api-admin-lan has no effect: the listener accepts connections from this device only."));
        }
        const auto result = apply(wanted);
        auto place = ApiPort::of(wanted.config);
        if (!result.address.isNull()) place.address = result.address;
        switch (result.state) {
            case Outcome::Off:
                LOG_INFO(QStringLiteral("[API] Off (source %1)").arg(nameOfSource(wanted.source)));
                break;
            case Outcome::Listening:
                LOG_INFO(QStringLiteral("[API] Listening on %1 (%2)").arg(place.text(), originOf(wanted)));
                break;
            case Outcome::KeyInvalid:
                logMissingKey(place.text(), wanted);
                break;
            case Outcome::BindFailed:
                return judgeFailure(wanted, result, place);
        }
        return Start::Fine;
    }

    ApiListener::Start ApiListener::judgeFailure(const RemoteApi::Effective &wanted, const RemoteApi::ApplyResult &result, const ApiPort &place) {
        if (wanted.explicitListen && lacksAddress(result)) {
            m_wait = Wait::Address;
            LOG_WARN(QStringLiteral("[API] %1 is not available yet; retrying for %2 s").arg(place.text(), QString::number(addressTries)));
            return Start::Later;
        }
        if (wanted.explicitListen) {
            LOG_ERROR(QStringLiteral("[API] Cannot listen on %1 (%2): %3").arg(place.text(), originOf(wanted), result.text));
            return Start::Hopeless;
        }
        // The other FenOsa was here first. If we kept trying, we would take the port from it while it restarts, for good.
        if (result.error == QAbstractSocket::AddressInUseError && place.isHeldByFenOsa()) {
            LOG_WARN(QStringLiteral("[API] Not listening on %1 (%2): another FenOsa instance's API holds it; give this one "
                                    "--api-listen PORT (or FENOSA_API_LISTEN)")
                         .arg(place.text(), originOf(wanted)));
            return Start::Fine;
        }
        m_wait = Wait::Port;
        LOG_WARN(QStringLiteral("[API] Not listening on %1 (%2): %3; retrying quietly every %4 s. --api-listen PORT (or "
                                "FENOSA_API_LISTEN) picks another port")
                     .arg(place.text(), originOf(wanted), result.text, QString::number(portRetry.count())));
        return Start::Fine;
    }

    // ---- Later on ----

    void ApiListener::follow(std::function<void()> listening, std::function<void(int)> failed) {
        m_listening = std::move(listening);
        m_failed = std::move(failed);
        if (m_wait == Wait::Address) every(addressRetry, &ApiListener::tryAddress);
        if (m_wait == Wait::Port) every(portRetry, &ApiListener::tryPort);

        const auto wanted = RemoteApi::EffectiveConfig();
        m_watched = {wanted.config.address, wanted.config.port};
        if (wanted.explicitListen && wanted.config.enabled && m_watched.canDisappear()) every(addressLook, &ApiListener::lookForAddress);
    }

    void ApiListener::every(std::chrono::milliseconds pause, void (ApiListener::*step)()) {
        auto *timer = new QTimer(this);
        if (step != &ApiListener::lookForAddress) m_retry = timer;
        connect(timer, &QTimer::timeout, this, [this, timer, step] {
            if (!Fenosa::leaving()) return (this->*step)();
            timer->stop();
            if (timer == m_retry) stopWaiting();
        });
        timer->start(pause);
    }

    void ApiListener::stopWaiting() {
        m_wait = Wait::Nothing;
        m_retry->stop();
    }

    void ApiListener::tryAddress() {
        const bool last = ++m_tries >= addressTries;
        const auto wanted = RemoteApi::EffectiveConfig();
        const auto place = ApiPort::of(wanted.config);
        // Without this look the API would log a failure every second.
        if (!last && !place.isPresent()) return;
        const auto result = apply(wanted);
        if (lacksAddress(result) && !last) return;

        stopWaiting();
        if (result.state == Outcome::Off) return;
        if (result.state == Outcome::Listening) {
            LOG_INFO(QStringLiteral("[API] Listening on %1 after %2 s (%3)").arg(place.text(), QString::number(m_tries), originOf(wanted)));
            return m_listening();
        }
        LOG_ERROR(QStringLiteral("[API] Cannot listen on %1: %2").arg(place.text(), result.text));
        const bool refused = result.state == Outcome::BindFailed && !lacksAddress(result);
        m_failed(refused ? Engine::ExitCode::Config : Engine::ExitCode::Fatal);
    }

    void ApiListener::tryPort() {
        const auto last = RemoteApi::Server::instance()->lastResult();
        const auto wanted = RemoteApi::EffectiveConfig();
        // The engine applies the settings once by itself, and the user can change them.
        if (last.state != Outcome::BindFailed || wanted.explicitListen || !wanted.config.enabled) {
            stopWaiting();
            if (last.state == Outcome::Listening) m_listening();
            return;
        }
        const auto place = ApiPort::of(wanted.config);
        if (place.isHeldByFenOsa()) {
            LOG_WARN(QStringLiteral("[API] Another FenOsa instance's API holds %1; give this one --api-listen PORT (or "
                                    "FENOSA_API_LISTEN)").arg(place.text()));
            return stopWaiting();
        }
        m_freeInARow = place.isFree() ? m_freeInARow + 1 : 0;
        // Free only once: that may be another FenOsa which is restarting.
        if (m_freeInARow < 2) return;
        if (apply(wanted).state != Outcome::Listening) {
            m_freeInARow = 0;
            return;
        }
        stopWaiting();
        LOG_INFO(QStringLiteral("[API] Listening on %1 now that the port is free (%2)").arg(place.text(), originOf(wanted)));
        m_listening();
    }

    void ApiListener::lookForAddress() {
        // Until it listens, tryAddress() looks.
        if (RemoteApi::Server::instance()->lastResult().state != Outcome::Listening) return;
        if (m_addressGone == !m_watched.isPresent()) return;
        m_addressGone = !m_addressGone;
        const auto address = m_watched.address.toString();
        if (m_addressGone) {
            LOG_WARN(QStringLiteral("[API] %1 is no longer on any interface; the API is unreachable until it returns. To survive "
                                    "renumbering use --api-listen *:PORT with --api-allow <subnet>").arg(address));
        } else {
            LOG_INFO(QStringLiteral("[API] %1 is back on an interface; the API is reachable again").arg(address));
        }
    }

    // ---- For HEALTH ----

    QJsonObject ApiListener::status() const {
        const auto wanted = RemoteApi::EffectiveConfig();
        const auto result = RemoteApi::Server::instance()->lastResult();
        const bool listening = result.state == Outcome::Listening;
        const bool unreachable = listening && m_addressGone;
        const bool failed = result.state == Outcome::KeyInvalid || result.state == Outcome::BindFailed;

        QJsonObject status{{QStringLiteral("source"), nameOfSource(wanted.source)}, {QStringLiteral("state"), nameOfOutcome(result.state)}};
        if (m_wait == Wait::Address) status[QStringLiteral("state")] = QStringLiteral("retrying");
        if (unreachable) status[QStringLiteral("state")] = QStringLiteral("address_missing");

        if (listening || result.state == Outcome::BindFailed) {
            status[QStringLiteral("listen")] = ApiPort{result.address, result.port}.text();
        } else if (wanted.config.enabled) {
            status[QStringLiteral("listen")] = ApiPort::of(wanted.config).text();
        }
        if (!wanted.keyFile.isEmpty()) status[QStringLiteral("key_file")] = wanted.keyFile;

        if (unreachable) {
            status[QStringLiteral("error")] = QStringLiteral("%1 is no longer on any interface").arg(result.address.toString());
        } else if (failed) {
            const bool ownKey = result.state == Outcome::KeyInvalid && !m_keyProblem.isEmpty();
            status[QStringLiteral("error")] = ownKey ? m_keyProblem : result.text;
        }
        return status;
    }
} // namespace Headless
