// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/SpeedMeter.h"

#include "include/api/RPC.h"
#include "include/base/Threads.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/tests/TestObserver.h"
#include "include/engine/tests/TestSession.h"
#include "include/stats/traffic/TrafficStatsManager.hpp"

#include <utility>

namespace Engine::Measuring {
    namespace {
        // The core begins to count anew when the test is repeated in another way.
        qint64 bytesSince(qint64 before, qint64 now) {
            return now >= before ? now - before : now;
        }
    }

    SpeedMeter::SpeedMeter(std::shared_ptr<TestSession> session, TestTarget target)
        : session(std::move(session)), target(std::move(target)) {}

    void SpeedMeter::look() {
        if (closed) return;
        bool ok = false;
        const auto state = API::defaultClient->QueryCurrentSpeedTests(&ok);
        // An answer after the end may be about the next test already.
        if (closed || !ok || !state.is_running.value() || !state.result.has_value()) return;
        const auto &sample = *state.result;

        const auto outbound = QString::fromStdString(sample.outbound_tag.value());
        // By its number even when it is running: after an edit the running one is an old copy.
        const int id = target.runningCore ? session->runningId() : target.profiles.value(outbound, -1);
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
        if (profile == nullptr) return;
        {
            const QMutexLocker locker(&mutex);
            if (!complete) add(profile, sample);
        }
        runOnUiThread([self = shared_from_this(), profile, sample] {
            if (!self->closed) self->show(profile, sample);
        });
    }

    void SpeedMeter::close() {
        closed = true;
    }

    void SpeedMeter::countResult(const std::shared_ptr<Configs::Profile> &profile, const libcore::SpeedTestResult &result) {
        const QMutexLocker locker(&mutex);
        complete = true;
        add(profile, result);
    }

    void SpeedMeter::add(const std::shared_ptr<Configs::Profile> &profile, const libcore::SpeedTestResult &sample) {
        const auto outbound = QString::fromStdString(sample.outbound_tag.value());
        if (outbound.isEmpty()) return;
        auto &before = counted[outbound];
        const Bytes now{sample.ul_bytes.value(), sample.dl_bytes.value()};
        const Bytes added{bytesSince(before.up, now.up), bytesSince(before.down, now.down)};
        before = now;
        if (added.up <= 0 && added.down <= 0) return;

        Stats::trafficStatsManager->AddConfigDelta(profile->id, added.up, added.down);
        Stats::trafficStatsManager->AddAppDelta(Stats::SPEEDTEST_APP_NAME, "", added.up, added.down, false);
        profile->traffic_uplink += added.up;
        profile->traffic_downlink += added.down;
        Configs::dataManager->profilesRepo->SaveTraffic({profile});
        runOnUiThread([view = session->view(), id = profile->id] { view->testedProfilesChanged({id}); });
    }

    void SpeedMeter::show(const std::shared_ptr<Configs::Profile> &profile, const libcore::SpeedTestResult &sample) {
        session->view()->speedSampled(sample);
        if (!sample.error.value().empty() || sample.cancelled.value()) return;

        if (!lastResults.contains(profile->id)) lastResults.insert(profile->id, {profile->dl_speed, profile->ul_speed});
        if (const auto &down = sample.dl_speed.value(); !down.empty()) profile->dl_speed = QString::fromStdString(down);
        if (const auto &up = sample.ul_speed.value(); !up.empty()) profile->ul_speed = QString::fromStdString(up);
        session->view()->testedProfilesChanged({profile->id});
    }

    void SpeedMeter::restoreAllBut(const QSet<int> &measured) {
        // Behind everything that look() has queued.
        runOnUiThread([self = shared_from_this(), measured] {
            QList<int> restored;
            for (const auto &[id, speeds] : std::exchange(self->lastResults, {}).asKeyValueRange()) {
                if (measured.contains(id)) continue;
                const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
                if (profile == nullptr) continue;
                profile->dl_speed = speeds.down;
                profile->ul_speed = speeds.up;
                restored << id;
            }
            if (!restored.isEmpty()) self->session->view()->testedProfilesChanged(restored);
        });
    }
}
