// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Check.h"

#include <QMutex>
#include <QThreadPool>

#include <optional>

#include "include/api/RPC.h"
#include "include/base/Json.h"
#include "include/base/UserLog.h"
#include "include/configs/ConfigBuild.h"
#include "include/configs/build/Lookup.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/configs/parts/Fragment.h"
#include "include/database/DatabaseManager.h"
#include "include/session/Credentials.h"

namespace Configs {
    using namespace Qt::StringLiterals;
    using Building::ProfilePtr;

    namespace {
        thread_local int offlineDepth = 0;

        // One question to the core about one server.
        class ServerCheck {
        public:
            explicit ServerCheck(bool *coreUnreachable) : coreUnreachable_(coreUnreachable) {}

            bool run(const ProfilePtr &profile) {
                if (profile->type == "autoselector"_L1) return checkSelector(profile);
                if (profile->type == "chain"_L1) return checkChain(profile);
                name_ = profile->outbound->name;
                if (Building::IsWholeXrayConfig(profile)) return checkWholeXray(*profile->Custom());
                if (Building::IsWholeConfig(profile)) return checkSing(QString2QJsonObject(profile->Custom()->config));
                return profile->outbound->traits().isOnXray ? checkXrayServer(*profile->outbound) : checkSingServer(*profile->outbound);
            }

        private:
            [[nodiscard]] bool refuse(const QString &reason) const {
                LogForUser(QStringLiteral("Invalid server %1: %2").arg(name_, reason));
                return false;
            }

            // The core's objection, or nothing. No answer at all is not the server's fault, but it is
            // no approval either.
            std::optional<QString> ask(const QJsonObject &config, bool isXray) const {
                bool isAnswered = false;
                const auto answer = API::defaultClient->CheckConfig(&isAnswered, QJsonObject2QString(config, true), isXray);
                if (isAnswered) return answer;
                LogForUser("Failed to Call the Core: "_L1 + answer);
                if (coreUnreachable_ != nullptr) *coreUnreachable_ = true;
                return std::nullopt;
            }

            [[nodiscard]] bool isApproved(const QJsonObject &config, bool isXray) const {
                if (offlineDepth > 0) return true;
                const auto objection = ask(config, isXray);
                if (!objection) return false;
                return objection->isEmpty() || refuse(*objection);
            }

            static bool checkSelector(const ProfilePtr &profile) {
                const auto plan = PlanAutoSelector(profile);
                if (!plan.error.isEmpty()) LogForUser("Invalid auto selector: "_L1 + plan.error);
                return plan.error.isEmpty() && !plan.build.isEmpty();
            }

            [[nodiscard]] bool checkChain(const ProfilePtr &profile) const {
                const auto *chain = profile->Chain();
                if (chain == nullptr) return false;
                for (const int id: chain->list) {
                    const auto hop = Building::FindProfile(id);
                    if (hop != nullptr && IsValid(hop, coreUnreachable_)) continue;
                    LogForUser(QStringLiteral("Invalid server in the chain %1: ID=%2").arg(profile->outbound->name, QString::number(id)));
                    return false;
                }
                return true;
            }

            [[nodiscard]] bool checkWholeXray(const Custom &custom) const {
                auto config = QString2QJsonObject(custom.config);
                if (config.isEmpty()) return refuse(u"Custom Xray full config is not valid JSON"_s);
                // As it will be run: without its own listeners and in today's words.
                config.remove("inbounds"_L1);
                UpgradeXrayConfig(config);
                if (offlineDepth > 0) return true;
                const auto objection = ask(config, true);
                if (!objection) return false;
                // Missing files with addresses can still be downloaded. The test of the server tells which.
                const bool isAboutFiles = objection->contains("geoip.dat"_L1) || objection->contains("geosite.dat"_L1);
                return objection->isEmpty() || isAboutFiles || refuse(*objection);
            }

            [[nodiscard]] bool checkXrayServer(Server &server) const {
                const auto built = server.buildXray();
                if (!built.error.isEmpty()) return refuse(built.error);
                return isApproved({{"outbounds"_L1, QJsonArray{built.object}}}, true);
            }

            [[nodiscard]] bool checkSingServer(Server &server) const {
                const auto built = server.build();
                if (!built.error.isEmpty()) {
                    // A bad setting of the program is not a fault of every server that uses it, and
                    // invalid servers may get deleted.
                    if (built.error != FragmentSettingsError()) return refuse(built.error);
                    LogForUser(QStringLiteral("Could not check server %1: %2").arg(name_, built.error));
                    return true;
                }
                return checkSing({{server.traits().isEndpoint ? "endpoints"_L1 : "outbounds"_L1, QJsonArray{built.object}}});
            }

            [[nodiscard]] bool checkSing(QJsonObject config) const {
                config.insert("log"_L1, QJsonObject{{"level"_L1, Settings().log_level}});
                return isApproved(config, false);
            }

            bool *const coreUnreachable_;
            QString name_;
        };
    } // namespace

    ScopedOfflineValidation::ScopedOfflineValidation() { ++offlineDepth; }

    ScopedOfflineValidation::~ScopedOfflineValidation() { --offlineDepth; }

    bool IsValid(const std::shared_ptr<Profile> &profile, bool *coreUnreachable) {
        const Session::NoOtpCodes noCodes;
        return ServerCheck(coreUnreachable).run(profile);
    }

    QSet<int> Building::InvalidServers(const QList<int> &ids) {
        constexpr int kAtOnce = 10;
        QSet<int> invalid;
        QMutex mutex;
        const bool isOffline = offlineDepth > 0;
        QThreadPool pool;
        pool.setMaxThreadCount(kAtOnce);
        for (const int id: ids) {
            pool.start([&, id] {
                std::optional<ScopedOfflineValidation> offline;
                if (isOffline) offline.emplace();
                const auto profile = FindProfile(id);
                if (profile == nullptr || IsValid(profile)) return;
                const QMutexLocker lock(&mutex);
                invalid.insert(id);
            });
        }
        pool.waitForDone();
        return invalid;
    }
} // namespace Configs
