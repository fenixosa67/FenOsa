// FenOsa · 2026-12-23 · GPL-3.0
#include <QObject>

#include "include/base/Json.h"
#include "include/base/Net.h"
#include "include/base/UserLog.h"
#include "include/configs/ConfigBuild.h"
#include "include/configs/build/Basics.h"
#include "include/configs/build/Chain.h"
#include "include/configs/build/Dns.h"
#include "include/configs/build/Lookup.h"
#include "include/configs/build/Tags.h"
#include "include/configs/build/XrayConfig.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/session/Credentials.h"
#include "include/session/Running.h"
#ifdef Q_OS_LINUX
#include "include/sys/linux/systemChecks.h"
#endif

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    namespace {
        // Why a server cannot be tested along with others; empty when it can.
        QString untestableReason(const Profile &profile) {
            if (profile.outbound->traits().isProgram) return u"it runs a program of its own"_s;
            if (profile.type == "tailscale"_L1) return QObject::tr("Tailscale cannot be tested");
            if (profile.type == "autoselector"_L1) return u"test the servers of the auto selector instead"_s;
            const auto *chain = profile.Chain();
            if (chain == nullptr) return {};
            for (const int id: chain->list) {
                const auto hop = FindProfile(id);
                if (hop == nullptr) continue;
                if (hop->outbound->traits().isProgram || hop->outbound->traits().isWholeXrayConfig) return u"a hop of the chain cannot be tested"_s;
                if (hop->type == "autoselector"_L1) return u"the chain has an auto selector, test its servers instead"_s;
            }
            return {};
        }

        // One configuration in which every server has an outbound of its own.
        class TestBuilder {
        public:
            explicit TestBuilder(const QList<ProfilePtr> &profiles) : profiles_(profiles) {
                draft_.purpose = Draft::Purpose::Test;
#ifdef Q_OS_LINUX
                draft_.isSystemdResolved = isSystemdResolvedDefaultResolver();
#endif
                // The servers may be of different subscriptions, so DNS is the one of the common routing set.
                draft_.dns = RouteDns::Current(&draft_.isDnsOfRoute);
            }

            std::shared_ptr<BuildTestConfigResult> build() {
                result_->error = run();
                return result_;
            }

        private:
            struct Candidate {
                ProfilePtr profile;
                QList<int> hops;
                HopSummary summary;
            };

            QString run() {
                for (const auto &profile: profiles_) {
                    if (profile == nullptr) continue;
                    if (auto error = consider(profile); !error.isEmpty()) return error;
                }
                buildCandidates();

                WriteBasics(draft_);
                HopNeeds needs;
                needs.echResolvers = draft_.needs.echResolvers; // a test needs nothing else from DNS
                WriteDns(draft_, needs, {});
                if (auto error = WriteXray(draft_); !error.isEmpty()) return error;
                writeRest();
                return {};
            }

            static void fail(Profile &profile, const QString &reason) {
                LogForUser(QObject::tr("Skipped testing %1: %2").arg(profile.outbound->titleWithType(), reason));
                profile.SetLatency(-1);
            }

            QString consider(const ProfilePtr &profile) {
                if (const auto reason = untestableReason(*profile); !reason.isEmpty()) {
                    LogForUser(QObject::tr("Skipped testing %1: %2").arg(profile->outbound->titleWithType(), reason));
                    return {};
                }
                if (!IsValid(profile)) {
                    fail(*profile, u"the configuration is not valid"_s);
                    return {};
                }
                if (IsWholeConfig(profile)) {
                    // It gets a core of its own, without the listeners, which the running one may have open.
                    auto config = QString2QJsonObject(profile->Custom()->config);
                    config.insert("inbounds"_L1, QJsonArray());
                    result_->fullConfigs.insert(profile->id, QJsonObject2QString(config, true));
                    return {};
                }
                auto hops = HopsOf(profile->id);
                if (!IsWholeXrayConfig(profile)) {
                    const auto group = dataManager->groupsRepo->GetGroup(profile->gid);
                    if (group == nullptr) return QObject::tr("The saved data of this server is damaged.");
                    if (group->landing_proxy_id >= 0) hops.prepend(group->landing_proxy_id);
                    if (group->front_proxy_id >= 0) hops.append(group->front_proxy_id);
                }
                const HopSummary summary(hops, false);
                candidates_.append({profile, hops, summary});
                return {};
            }

            void buildCandidates() {
                int portCount = 0;
                for (const auto &candidate: std::as_const(candidates_)) portCount += candidate.summary.portCount();
                auto ports = MkManyPorts(portCount);
                int number = 0;
                for (const auto &[profile, hops, summary]: std::as_const(candidates_)) {
                    const auto prefix = IsWholeXrayConfig(profile) ? Tag::hop(Tag::TestXrayFull, profile->id) : Tag::hop(Tag::TestChain, ++number);
                    const auto chain = BuildChain(draft_, {.hopIDs = hops, .prefix = prefix, .ports = summary.takePorts(ports)});
                    if (!chain.error.isEmpty()) {
                        fail(*profile, chain.error);
                        continue;
                    }
                    AddChain(draft_, chain);
                    if (!chain.wholeXray.isEmpty()) result_->xrayFullConfigs.append(QJsonObject2QString(chain.wholeXray, false));
                    result_->outboundTags.append(chain.entryTag);
                    result_->tag2entID.insert(chain.entryTag, profile->id);
                }
            }

            void writeRest() {
                auto &config = draft_.result->coreConfig;
                draft_.outbounds.append(QJsonObject{{"type"_L1, u"direct"_s}, {"tag"_L1, Tag::Direct}});
                config.insert("outbounds"_L1, draft_.outbounds);
                config.insert("endpoints"_L1, draft_.endpoints);
                config.insert("inbounds"_L1, draft_.bridges.singInbounds(BridgeNames::ByPort));
                // No rule sends what is left anywhere: it would leave through the first server.
                QJsonObject route{{"auto_detect_interface"_L1, true}, {"default_domain_resolver"_L1, DirectResolver()}};
                if (const auto rules = draft_.bridges.singRules(BridgeNames::ByPort); !rules.isEmpty()) route.insert("rules"_L1, rules);
                config.insert("route"_L1, route);

                result_->coreConfig = config;
                result_->xrayConfig = draft_.result->xrayConfig;
                result_->isXrayNeeded = draft_.result->isXrayNeeded;
                // Tun, when it runs, has the system's DNS, so Xray asks the DNS of the test instead.
                if (result_->isXrayNeeded || !result_->xrayFullConfigs.isEmpty()) result_->xrayDnsStrategy = getXrayOutboundDomainStrategy();
            }

            const QList<ProfilePtr> &profiles_;
            Draft draft_;
            QList<Candidate> candidates_;
            std::shared_ptr<BuildTestConfigResult> result_ = std::make_shared<BuildTestConfigResult>();
        };
    } // namespace
} // namespace Configs::Building

std::shared_ptr<Configs::BuildTestConfigResult> Configs::BuildTestConfig(const QList<std::shared_ptr<Profile>> &profiles) {
    const Session::CheckBuild check;
    const Session::BuildingWith building(Settings().current_route_id);
    const Building::BuildScope scope;
    return Building::TestBuilder(profiles).build();
}
