// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/SpeedTest.h"

#include "include/api/RPC.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineText.h"
#include "include/engine/tests/CorePoll.h"
#include "include/engine/tests/SpeedMeter.h"
#include "include/engine/tests/TestDeadlines.h"
#include "include/engine/tests/TestResults.h"
#include "include/engine/tests/TestSession.h"

#include <QDeadlineTimer>
#include <QThread>

#include <algorithm>
#include <utility>

namespace Engine::Measuring {
    namespace {
        constexpr int speedLookMs = 250;

        class SpeedRun {
        public:
            SpeedRun(const std::shared_ptr<TestSession> &session, const TestTarget &target, const ResultHook &onResult)
                : session(session), target(target), onResult(onResult), errors(*session), meter(std::make_shared<SpeedMeter>(session, target)) {}

            void run();

        private:
            void prepareRequest();
            void measure();
            [[nodiscard]] bool nothingMoved() const;
            void repeatAsDownload();
            void takeResults();
            bool takeResult(const std::shared_ptr<Configs::Profile> &profile, const libcore::SpeedTestResult &result);

            const std::shared_ptr<TestSession> &session;
            const TestTarget &target;
            const ResultHook &onResult;
            BoxErrors errors;
            const std::shared_ptr<SpeedMeter> meter;

            libcore::SpeedTestRequest request;
            bool ok = false;
            QString coreError;
            std::vector<libcore::SpeedTestResult> results;
            ResultUpdates updates;
        };

        // After a test that this side gave up on. Until the core is done with it, the next one could get mixed up with it.
        void stopSpeedTest() {
            bool ok = false;
            API::defaultClient->StopTests(&ok);
            if (!ok) return;
            constexpr int stopWaitMs = 5000;
            const QDeadlineTimer deadline(stopWaitMs);
            while (!deadline.hasExpired()) {
                const auto state = API::defaultClient->QueryCurrentSpeedTests(&ok);
                if (!ok || !state.is_running.value()) return;
                QThread::msleep(speedLookMs);
            }
        }

        void SpeedRun::run() {
            prepareRequest();
            session->view()->testAnswered(); // counted when it begins: the view takes that into account
            const int profile = target.runningCore ? session->runningId() : target.onlyProfile;
            {
                const CorePoll poll(speedLookMs, [meter = meter] { meter->look(); });
                measure();
                if (nothingMoved() && !session->stopping()) repeatAsDownload();
            }
            meter->close();

            if (ok) {
                takeResults();
                return;
            }
            stopSpeedTest();
            meter->restoreAllBut({});
            ReportFailedBox(*session, EngineText::tr("Speed test failed: %1"), coreError, profile);
        }

        void SpeedRun::prepareRequest() {
            using Configs::SpeedTest;
            const auto &settings = Configs::dataManager->settingsRepo;
            auto mode = static_cast<SpeedTest>(settings->speed_test_mode);
            // The database may be of an older version, or edited by hand.
            if (mode < SpeedTest::Full || mode > SpeedTest::SimpleDownload) mode = SpeedTest::Full;
            constexpr int longestMs = 3600000;

            target.describeTo(request);
            request.test_current = target.runningCore;
            request.test_download = mode == SpeedTest::Full || mode == SpeedTest::Download;
            request.test_upload = mode == SpeedTest::Full || mode == SpeedTest::Upload;
            request.simple_download = mode == SpeedTest::SimpleDownload;
            request.simple_download_addr = settings->simple_dl_url.toStdString();
            request.timeout_ms = std::clamp(settings->speed_test_timeout_ms, 1, longestMs);
        }

        void SpeedRun::measure() {
            coreError.clear();
            results = API::defaultClient->SpeedTest(&ok, request, &coreError, SpeedDeadlineMs(request)).results;
        }

        // The list of the measuring servers may be out of reach though the profile works.
        bool SpeedRun::nothingMoved() const {
            if (!ok || !request.test_download.value() || request.simple_download_addr.value().empty() || results.size() != 1) return false;
            const auto &only = results.front();
            const auto error = QString::fromStdString(only.error.value());
            if (only.cancelled.value() || IsAborted(error)) return false;
            if (only.dl_bytes.value() != 0 || only.ul_bytes.value() != 0) return false;
            return !error.isEmpty() || only.dl_speed.value().empty();
        }

        void SpeedRun::repeatAsDownload() {
            request.simple_download = true;
            request.test_download = false;
            request.test_upload = false;
            auto &address = request.simple_download_addr.value();
            if (address == "http://cachefly.cachefly.net/5mb.test") address = "https://cachefly.cachefly.net/5mb.test";
            measure();

            // A tiny response is not enough for a useful fallback measurement.
            constexpr qint64 enoughBytes = 65536;
            for (auto &result : results) {
                if (result.cancelled.value() || !result.error.value().empty() || result.dl_bytes.value() >= enoughBytes) continue;
                result.error = "Insufficient data for a speed measurement";
            }
        }

        void SpeedRun::takeResults() {
            QSet<int> measured;
            for (const auto &result : results) {
                const auto profile = ProfileOfAnswer(target.runningCore ? session->runningId() : target.profileOf(result.outbound_tag.value()));
                if (profile == nullptr) continue;
                meter->countResult(profile, result);
                if (takeResult(profile, result)) measured.insert(profile->id);
            }
            PostResults(session->view(), std::move(updates), Configs::ProfileColumn::Speed, onResult);
            meter->restoreAllBut(measured);
        }

        bool SpeedRun::takeResult(const std::shared_ptr<Configs::Profile> &profile, const libcore::SpeedTestResult &result) {
            const auto error = QString::fromStdString(result.error.value());
            auto down = QString::fromStdString(result.dl_speed.value());
            auto up = QString::fromStdString(result.ul_speed.value());
            if (result.cancelled.value() || IsAborted(error)) return false;
            // Stopped while it was still looking for a server.
            if (error.isEmpty() && down.isEmpty() && up.isEmpty()) return false;

            if (!error.isEmpty()) {
                errors.report(EngineText::tr("[%1] speed test error: %2"), *profile, error);
                // An upload can fail after a valid download, or vice versa.
                if (request.simple_download.value() || result.dl_bytes.value() == 0 || down.isEmpty()) down = QStringLiteral("N/A");
                if (result.ul_bytes.value() == 0 || up.isEmpty()) up = QStringLiteral("N/A");
            }
            updates.append({profile, [down, up](Configs::Profile &p) {
                p.dl_speed = down;
                p.ul_speed = up;
            }});
            return true;
        }
    }

    void MeasureSpeed(const std::shared_ptr<TestSession> &session, const TestTarget &target, const ResultHook &onResult) {
        if (session->stopping()) {
            LogForUser(EngineText::tr("Profile speed test aborted"));
            return;
        }
        SpeedRun(session, target, onResult).run();
    }
}
