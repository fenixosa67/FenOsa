// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Selector.h"

#include <QDateTime>
#include <QObject>

#include "include/base/App.h"
#include "include/base/Json.h"
#include "include/base/Net.h"
#include "include/base/UserLog.h"
#include "include/configs/build/Chain.h"
#include "include/configs/build/Check.h"
#include "include/configs/build/Lookup.h"
#include "include/configs/build/Tags.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    namespace {
        QString seconds(int count) { return QString::number(count) + u's'; }

        class SelectorBuilder {
        public:
            SelectorBuilder(Draft &draft, const ProfilePtr &selector, const SelectorRequest &request)
                : draft_(draft), selector_(selector), request_(request) {}

            SelectorOutput build() {
                const auto *stored = selector_->AutoSelector();
                if (stored == nullptr) return failed(QObject::tr("The saved data of this server is damaged."));
                // A copy: others may be reading the stored one just now.
                options_ = *stored;
                options_.Normalize();
                plan_ = draft_.planOf(selector_);
                if (!plan_.error.isEmpty()) return failed(plan_.error);

                chooseServers();
                if (auto error = buildServers(); !error.isEmpty()) return failed(error);
                if (tags_.isEmpty()) return failed(QObject::tr("The automatic choice has no usable servers."));
                draft_.outbounds.append(object());
                draft_.result->autoSelectors.append(info_);
                return output_;
            }

        private:
            struct Server {
                ProfilePtr profile;
                QList<int> hops;
                HopSummary summary;
            };

            SelectorOutput failed(const QString &error) {
                output_.error = error;
                return output_;
            }

            [[nodiscard]] bool isThrough() const { return !request_.through.isEmpty(); }

            // Each server runs as it would alone: with the proxies of its own group around it.
            [[nodiscard]] QList<int> hopsOf(const Profile &server) const {
                const auto group = dataManager->groupsRepo->GetGroup(server.gid);
                if (group == nullptr) return {server.id};
                const bool isWrapped = server.gid == request_.wrappedGroupId;
                QList<int> hops;
                if (group->landing_proxy_id >= 0 && !isWrapped) hops.append(group->landing_proxy_id);
                hops.append(server.id);
                if (group->front_proxy_id >= 0 && !(isWrapped && isThrough())) hops.append(group->front_proxy_id);
                return hops;
            }

            void chooseServers() {
                const auto invalid = InvalidServers(plan_.build);
                int unreachable = 0;
                for (const int id: std::as_const(plan_.build)) {
                    if (invalid.contains(id)) continue;
                    const auto profile = OriginalOf(FindProfile(id));
                    if (profile == nullptr) continue;
                    const auto hops = hopsOf(*profile);
                    const HopSummary summary(hops, isThrough());
                    if (isThrough() && (!summary.isContinuable || summary.coreChanges > 2)) {
                        ++unreachable;
                        continue;
                    }
                    if (const auto first = FindProfile(hops.first()); first != nullptr && AsksDnsRules(*first)) output_.isAskingDns = true;
                    servers_.append({profile, hops, summary});
                }
                if (unreachable == 0) return;
                LogForUser(QObject::tr("[Auto selector] Left out %n profile(s) that cannot be reached through the hops in front of the selector "
                                        "(custom Xray configs, or too many switches between %1 and Xray).", nullptr, unreachable)
                                .arg(software_core_name));
            }

            QString buildServers() {
                int portCount = 0;
                for (const auto &server: std::as_const(servers_)) portCount += server.summary.portCount();
                auto ports = MkManyPorts(portCount);

                info_ = {.groupTag = request_.tag, .profile = selector_, .upstream = isThrough()};
                tiers_.resize(options_.Prioritized() ? options_.tiers.size() : 0);
                auto &result = *draft_.result;
                for (int i = 0; i < servers_.size(); ++i) {
                    const auto &server = servers_.at(i);
                    const bool isWholeXray = server.summary.isEndingInWholeXray;
                    auto chain = BuildChain(draft_, {.hopIDs = server.hops,
                                                     .prefix = Tag::hop(Tag::PoolChain, i),
                                                     .ports = server.summary.takePorts(ports),
                                                     .isXrayBesideOthers = isWholeXray,
                                                     .through = request_.through,
                                                     .isThroughAskingDns = request_.isThroughAskingDns});
                    if (!chain.error.isEmpty()) return chain.error;
                    AddChain(draft_, chain);
                    if (isWholeXray) result.xrayFullConfigs.append(QJsonObject2QString(chain.wholeXray, false));

                    noteServer(*server.profile, chain.entryTag);
                    info_.members.append({chain.entryTag, server.profile});
                    // In the list of connections the server stands, not the selector.
                    result.outboundNames.insert(chain.entryTag, NameOf(server.profile));
                    if (chain.traffic && request_.isCountingServers) {
                        chain.traffic->profiles.append(selector_);
                        chain.traffic->profiles.append(request_.alsoCredited);
                        result.chainGroups.append(*chain.traffic);
                    }
                }
                return {};
            }

            void noteServer(const Profile &server, const QString &tag) {
                tags_.append(tag);
                // Servers in no tier are used after all the tiers.
                const int tier = plan_.tierOf.value(server.id, -1);
                if (tier >= 0 && tier < tiers_.size()) tiers_[tier].append(tag);
                if (server.id == options_.pinnedID) pinned_ = tag;

                // A fresh result spares the first check, if it was measured on the same way.
                if (isThrough() || !server.HasLatencyResult() || server.latency_at <= 0) return;
                const auto age = now_ - server.latency_at;
                if (age < 0 || age > AutoSelectorResultValidity(server)) return;
                // Zero is a server that did not answer.
                known_.append(QJsonObject{{"tag"_L1, tag}, {"rtt"_L1, qMax(server.latency, 0)}, {"age"_L1, static_cast<double>(age)}});
            }

            [[nodiscard]] QJsonObject object() const {
                const auto &set = Settings();
                QJsonObject object{
                    {"type"_L1, u"auto-selector"_s},
                    {"tag"_L1, request_.tag},
                    {"outbounds"_L1, tags_},
                    {"url"_L1, options_.testURL.isEmpty() ? set.test_latency_url : options_.testURL},
                    {"interval"_L1, seconds(options_.intervalSec)},
                    {"bench_interval"_L1, seconds(options_.BenchIntervalSec(static_cast<int>(tags_.size())))},
                    {"watch_interval"_L1, seconds(options_.WatchIntervalSec())},
                    {"active_size"_L1, options_.ActiveSize()},
                    {"sampling"_L1, autoSelector::kSampling},
                    {"tolerance"_L1, options_.toleranceMs},
                    {"expected"_L1, options_.expected},
                    {"dial_retries"_L1, autoSelector::kDialRetries},
                    {"interrupt_exist_connections"_L1, options_.interruptOnSwitch},
                };
                if (!known_.isEmpty()) object.insert("warm"_L1, known_);
                if (!pinned_.isEmpty()) object.insert("pinned"_L1, pinned_);
                if (options_.maxRTTms > 0) object.insert("max_rtt"_L1, QString::number(options_.maxRTTms) + "ms"_L1);
                if (isThrough()) object.insert("upstream"_L1, request_.through);

                // Asked past the servers, to tell a dead network from dead servers. The address for the
                // latency would not do: directly it is often blocked. Without one the core trusts the system.
                const auto &network = options_.connectivityURL.isEmpty() ? set.direct_test_url : options_.connectivityURL;
                if (!network.isEmpty()) object.insert("connectivity_url"_L1, network);

                if (options_.balance) {
                    object.insert("balance"_L1, true);
                    object.insert("balance_mode"_L1, options_.balanceMode);
                    object.insert("balance_interval"_L1, seconds(autoSelector::kBalanceIntervalSec));
                }
                if (options_.Prioritized()) {
                    QJsonArray tiers;
                    for (const auto &tier: tiers_) tiers.append(tier);
                    object.insert("strategy"_L1, u"priority"_s);
                    object.insert("tiers"_L1, tiers);
                    object.insert("failback_checks"_L1, autoSelector::kFailbackChecks);
                    object.insert("failback_delay"_L1, seconds(autoSelector::kFailbackDelaySec));
                }
                if (options_.passive) {
                    object.insert("passive"_L1, QJsonObject{{"enabled"_L1, true},
                                                            {"site_memory"_L1, QString::number(autoSelector::kSiteMemoryMins) + u'm'}});
                }
                return object;
            }

            Draft &draft_;
            const ProfilePtr selector_;
            const SelectorRequest &request_;
            const qint64 now_ = QDateTime::currentSecsSinceEpoch();

            autoSelector options_;
            AutoSelectorPlan plan_;
            QList<Server> servers_;

            QJsonArray tags_;
            QList<QJsonArray> tiers_;
            QJsonArray known_;
            QString pinned_;
            AutoSelectorBuildInfo info_;
            SelectorOutput output_;
        };
    } // namespace

    SelectorOutput BuildSelector(Draft &draft, const ProfilePtr &selector, const SelectorRequest &request) {
        return SelectorBuilder(draft, selector, request).build();
    }
} // namespace Configs::Building
