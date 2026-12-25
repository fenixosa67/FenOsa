// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/UrlTest.h"

#include "include/api/RPC.h"
#include "include/configs/common/Protocols.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/tests/BoxTest.h"
#include "include/engine/tests/TestDeadlines.h"

#include <core/gen/libcore.pb.h>

#include <QSet>

#include <algorithm>
#include <string>

namespace Engine::Measuring {
    namespace {
        libcore::TestReq urlRequestFor(const TestTarget &target) {
            const auto &settings = Configs::dataManager->settingsRepo;
            libcore::TestReq request;
            target.describeTo(request);
            request.url = settings->test_latency_url.toStdString();
            request.max_concurrency = settings->test_concurrent;
            request.test_timeout_ms = settings->url_test_timeout_ms;
            return request;
        }

        // The outbounds of VPNs that got their connection, though the test address did not answer.
        QSet<std::string> connectedTunnels(const libcore::TestResp &response) {
            QSet<std::string> outbounds;
            for (const auto &status : response.vpn_status) {
                if (status.connected.value()) outbounds.insert(status.tag.value());
            }
            return outbounds;
        }

        // The core counts whole milliseconds, but a 0 in a profile means that it was never measured.
        int measuredMs(int coreLatency) {
            return std::max(coreLatency, 1);
        }

        class UrlBoxTest final : public BoxTest<libcore::URLTestResp> {
        public:
            UrlBoxTest(const std::shared_ptr<TestSession> &session, const TestTarget &target, const ResultHook &onResult)
                : BoxTest(session, target, Configs::ProfileColumn::Latency, onResult) {}

            [[nodiscard]] int offlineCount() const { return offline; }

        protected:
            std::vector<libcore::URLTestResp> askForAll(bool *ok, QString *coreError) override {
                auto request = urlRequestFor(target);
                // The box is gone after the answer, so the state of these has to be asked for in advance.
                for (const auto &[outbound, id] : target.profiles.asKeyValueRange()) {
                    const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
                    if (profile == nullptr || !Configs::Protocols::Is(profile->type, Configs::Protocols::VpnEndpoint)) continue;
                    request.vpn_endpoint_tags.push_back(outbound.toStdString());
                }
                auto response = API::defaultClient->Test(ok, request, coreError, UrlDeadlineMs(target));
                connected = connectedTunnels(response);
                return std::move(response.results);
            }

            std::vector<libcore::URLTestResp> askForFinished(bool *ok) override { return API::defaultClient->QueryURLTest(ok).results; }

            [[nodiscard]] QString failedText() const override { return EngineText::tr("URL test failed: %1"); }

            // Only the final reply can tell a server that failed from a network of ours that did.
            [[nodiscard]] bool settledByPoll(const libcore::URLTestResp &answer) const override { return answer.error.value().empty(); }

            ResultUpdate judge(const std::shared_ptr<Configs::Profile> &profile, const libcore::URLTestResp &answer) override {
                const auto latency = [&profile](int value, bool conclusive = true) {
                    return ResultUpdate{profile, [value](Configs::Profile &p) { p.SetLatency(value); }, conclusive};
                };
                if (settledByPoll(answer)) return latency(measuredMs(answer.latency_ms.value()));
                if (connected.contains(answer.outbound_tag.value())) return latency(Configs::kLatencyConnectOnly);
                if (answer.inconclusive.value()) {
                    ++offline;
                    return latency(Configs::kLatencyInconclusive, false);
                }
                const bool notAsked = errors.report(EngineText::tr("[%1] test error: %2"), *profile, QString::fromStdString(answer.error.value()));
                return notAsked ? latency(0, false) : latency(-1);
            }

        private:
            // Both for the final reply alone: a poll does not judge failures.
            QSet<std::string> connected;
            int offline = 0;
        };
    }

    int TestUrls(const std::shared_ptr<TestSession> &session, const TestTarget &target, const ResultHook &onResult) {
        const auto test = std::make_shared<UrlBoxTest>(session, target, onResult);
        test->run();
        return test->offlineCount();
    }
}
