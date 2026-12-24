// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/ExitLookup.h"

#include "include/api/RPC.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/tests/BoxTest.h"
#include "include/engine/tests/TestDeadlines.h"

namespace Engine::Measuring {
    namespace {
        class ExitBoxTest final : public BoxTest<libcore::IPTestRes> {
        public:
            ExitBoxTest(const std::shared_ptr<TestSession> &session, const TestTarget &target)
                : BoxTest(session, target, Configs::ProfileColumn::ExitIp) {}

        protected:
            std::vector<libcore::IPTestRes> askForAll(bool *ok, QString *coreError) override {
                const auto &settings = Configs::dataManager->settingsRepo;
                const auto provider = settings->exit_lookup_provider;
                libcore::IPTestRequest request;
                target.describeTo(request);
                request.max_concurrency = settings->test_concurrent;
                request.test_timeout_ms = settings->url_test_timeout_ms;
                request.provider = provider.toStdString();
                return API::defaultClient->IPTest(ok, request, coreError, ExitDeadlineMs(target, provider)).results;
            }

            std::vector<libcore::IPTestRes> askForFinished(bool *ok) override { return API::defaultClient->QueryIPTest(ok).results; }

            [[nodiscard]] QString failedText() const override { return EngineText::tr("Exit IP test failed: %1"); }

            ResultUpdate judge(const std::shared_ptr<Configs::Profile> &profile, const libcore::IPTestRes &answer) override {
                QString address, country; // stay empty after an error: the exit of an earlier test may be wrong by now
                if (const auto error = QString::fromStdString(answer.error.value()); !error.isEmpty()) {
                    errors.report(EngineText::tr("[%1] Exit IP test error: %2"), *profile, error);
                } else {
                    address = QString::fromStdString(answer.ip.value());
                    country = QString::fromStdString(answer.country_code.value());
                }
                return {profile, [address, country](Configs::Profile &p) {
                    p.ip_out = address;
                    p.test_country = country;
                }};
            }
        };
    }

    void LookUpExits(const std::shared_ptr<TestSession> &session, const TestTarget &target) {
        std::make_shared<ExitBoxTest>(session, target)->run();
    }
}
