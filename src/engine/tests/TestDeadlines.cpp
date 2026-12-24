// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/TestDeadlines.h"

#include "include/api/RPC.h"
#include "include/configs/ConfigBuild.h"
#include "include/configs/common/DnsTunnel.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/tests/TestTarget.h"

#include <QSet>

#include <algorithm>
#include <limits>

namespace Engine::Measuring {
    namespace {
        // The core's own limits; core/internal has them under these names.
        namespace CoreLimits {
            constexpr int urlTestTimeoutMs = 5000;
            constexpr int tunnelStartupMs = 5000;
            constexpr int tunnelHandshakeMs = 10000;
            constexpr int concurrency = 100; // also for a setting out of range
            constexpr int concurrencyEnd = 500;
            constexpr int speedServerListMs = 8000;
            constexpr int speedPingMs = 4000;
            constexpr int speedPhaseMs = 5000;
        }

        // For building and closing the box, and for a busy computer.
        constexpr qint64 boxSlackMs = 30000;
        constexpr qint64 speedSlackMs = 20000;

        int inRange(qint64 ms) {
            return static_cast<int>(std::min<qint64>(ms, std::numeric_limits<int>::max()));
        }

        int boxDeadlineMs(const TestTarget &target, int requests) {
            const auto &settings = Configs::dataManager->settingsRepo;
            const int wanted = settings->test_concurrent;
            const int atOnce = wanted > 0 && wanted < CoreLimits::concurrencyEnd ? wanted : CoreLimits::concurrency;

            qint64 requestMs = settings->url_test_timeout_ms > 0 ? settings->url_test_timeout_ms : CoreLimits::urlTestTimeoutMs;
            const bool throughXray = !target.xrayConfig.isEmpty() || !target.xrayFullConfigs.isEmpty();
            if (throughXray) requestMs = std::max<qint64>(requestMs, Configs::kFinalMaskTestMinTimeoutMs);

            int dnsTunnelMs = 0;
            for (const int id : target.everyProfile()) {
                dnsTunnelMs = std::max(dnsTunnelMs, Configs::DnsTunnelStartupAllowanceMs(Configs::dataManager->profilesRepo->GetProfile(id)));
            }

            const qint64 roundMs = CoreLimits::tunnelStartupMs + CoreLimits::tunnelHandshakeMs + dnsTunnelMs + requests * requestMs;
            const qint64 rounds = (std::max<qsizetype>(target.outbounds.size(), 1) + atOnce - 1) / atOnce;
            return inRange(rounds * roundMs + boxSlackMs);
        }

        // A lookup service that the user chose is the only one asked; left to the core, it goes through all of its own in turn.
        int exitRequests(const QString &provider) {
            static const QSet<QString> single{"ip2location", "ip-api", "ipwho", "ipinfo", "ipapi-co", "freeipapi", "cloudflare"};
            constexpr int automatic = 5;
            return single.contains(provider.trimmed()) ? 1 : automatic;
        }
    }

    int UrlDeadlineMs(const TestTarget &target) {
        constexpr int requests = 2; // a warm-up and the measured one
        return boxDeadlineMs(target, requests);
    }

    int ExitDeadlineMs(const TestTarget &target, const QString &provider) {
        return boxDeadlineMs(target, exitRequests(provider));
    }

    int SpeedDeadlineMs(const libcore::SpeedTestRequest &request) {
        const bool plain = request.simple_download.value();
        const int asked = request.timeout_ms.value();
        const qint64 phaseMs = asked > 0 ? asked : plain ? CoreLimits::urlTestTimeoutMs : CoreLimits::speedPhaseMs;
        if (plain) return inRange(speedSlackMs + phaseMs);
        const int phases = int(request.test_download.value()) + int(request.test_upload.value());
        return inRange(speedSlackMs + CoreLimits::speedServerListMs + CoreLimits::speedPingMs + phases * phaseMs);
    }
}
