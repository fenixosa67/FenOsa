// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Outbounds.h"

#include <QObject>

#include "include/base/Json.h"
#include "include/base/Net.h"
#include "include/configs/build/Chain.h"
#include "include/configs/build/Lookup.h"
#include "include/configs/build/Selector.h"
#include "include/configs/build/Tags.h"
#include "include/configs/build/WarpExit.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    namespace {
        class OutboundsWriter {
        public:
            explicit OutboundsWriter(Draft &draft) : draft_(draft), result_(*draft.result) {}

            QString write() {
                group_ = dataManager->groupsRepo->GetGroup(draft_.server->gid);
                if (group_ == nullptr) return QObject::tr("The saved data of this server is damaged.");

                const auto selector = draft_.server->type == "autoselector"_L1 ? draft_.server : SelectorInChain(draft_.server);
                if (auto error = selector != nullptr ? writeSelector(selector) : writeServer(); !error.isEmpty()) return error;
                result_.outboundNames.insert(hasExit_ ? Tag::WarpBypass : Tag::Proxy, NameOf(draft_.server));
                if (hasExit_) result_.outboundNames.insert(Tag::Proxy, ExitName(CurrentExit()));

                if (auto error = writeWaysOut(); !error.isEmpty()) return error;
                if (auto error = writeAuxiliaries(); !error.isEmpty()) return error;

                draft_.outbounds.append(QJsonObject{{"type"_L1, u"direct"_s}, {"tag"_L1, Tag::Direct}});
                if (draft_.hasLayerThreeBridge) {
                    // The kill switch on Linux knows the interface by the beginning of this name.
                    draft_.outbounds.append(QJsonObject{{"type"_L1, u"bridge"_s}, {"tag"_L1, Tag::LayerThreeDirect}, {"bridge_name"_L1, u"fenosa-br"_s}});
                }

                auto &config = result_.coreConfig;
                auto inbounds = config.value("inbounds"_L1).toArray();
                AppendAll(inbounds, draft_.bridges.singInbounds(BridgeNames::ByTarget));
                config.insert("inbounds"_L1, inbounds);
                config.insert("endpoints"_L1, draft_.endpoints);
                config.insert("outbounds"_L1, draft_.outbounds);
                return {};
            }

        private:
            [[nodiscard]] int landing() const { return group_->landing_proxy_id; }
            [[nodiscard]] int front() const { return group_->front_proxy_id; }

            // Exit, landing proxy, the server or the hops of the chain, front proxy.
            QString writeServer() {
                QList<int> hops;
                if (landing() >= 0) hops.append(landing());
                if (draft_.server->type == "chain"_L1) {
                    const auto *chain = draft_.server->Chain();
                    if (chain == nullptr) return QObject::tr("The saved data of this server is damaged.");
                    hops.append(QList<int>(chain->list.crbegin(), chain->list.crend()));
                } else {
                    hops.append(draft_.server->id);
                }
                if (front() >= 0) hops.append(front());
                if (hops.isEmpty()) return QObject::tr("The chain has no hops");
                if (hasExit_) hops.prepend(warpProfileID);

                auto chain = BuildChain(draft_, {.hopIDs = hops, .prefix = Tag::MainChain, .isMain = true, .isWarpInFront = hasExit_});
                if (!chain.error.isEmpty()) return chain.error;
                AddChain(draft_, chain);
                if (!chain.wholeXray.isEmpty()) {
                    // The last hop brings its own Xray configuration, and other servers may join it.
                    result_.xrayConfig = chain.wholeXray;
                    result_.isXrayNeeded = true;
                }
                if (chain.traffic) {
                    if (draft_.server->type == "chain"_L1) chain.traffic->profiles.append(draft_.server);
                    result_.chainGroups.append(*chain.traffic);
                }
                return {};
            }

            // Hops around the selector are built once: every server of it is reached through the ones
            // after it, and the ones before it are reached through the selector.
            QString writeSelector(const ProfilePtr &selector) {
                const bool isAlone = selector == draft_.server;
                const auto list = isAlone ? QList<int>{selector->id} : draft_.server->Chain()->list;
                const auto place = list.indexOf(selector->id);

                QList<int> before;
                if (hasExit_) before.append(warpProfileID);
                if (landing() >= 0) before.append(landing());
                for (auto i = list.size() - 1; i > place; --i) before.append(list.at(i));
                QList<int> after;
                for (auto i = place - 1; i >= 0; --i) after.append(list.at(i));
                // When all servers are of this group, each has the front proxy itself, as in its tests.
                if (front() >= 0 && (!after.isEmpty() || !SelectorDrawsOnlyFrom(selector, group_->id))) after.append(front());
                if (auto error = hopsProblem(before + after, isAlone); !error.isEmpty()) return error;

                SelectorRequest request{.isCountingServers = before.isEmpty(), .wrappedGroupId = group_->id};
                if (!isAlone) request.alsoCredited.append(draft_.server);
                if (!after.isEmpty()) {
                    const auto chain = BuildChain(draft_, {.hopIDs = after, .prefix = Tag::SelectorUpstream});
                    if (!chain.error.isEmpty()) return chain.error;
                    AddChain(draft_, chain);
                    request.through = chain.entryTag;
                    request.isThroughAskingDns = AsksDnsRules(*FindProfile(after.first()));
                    // No connection names these hops, so they count along with what is in front.
                    if (chain.traffic) request.alsoCredited.append(chain.traffic->profiles);
                }
                request.tag = before.isEmpty()                      ? Tag::Proxy
                              : before == QList<int>{warpProfileID} ? Tag::WarpBypass
                                                                    : Tag::ChainSelector;
                const auto built = BuildSelector(draft_, selector, request);
                if (!built.error.isEmpty() || before.isEmpty()) return built.error;

                auto chain = BuildChain(draft_, {.hopIDs = before,
                                                 .prefix = Tag::MainChain,
                                                 .isMain = true,
                                                 .isWarpInFront = hasExit_,
                                                 .through = request.tag,
                                                 .isThroughAskingDns = built.isAskingDns});
                if (!chain.error.isEmpty()) return chain.error;
                AddChain(draft_, chain);
                if (chain.traffic) {
                    chain.traffic->profiles.append(selector);
                    chain.traffic->profiles.append(request.alsoCredited);
                    result_.chainGroups.append(*chain.traffic);
                }
                return {};
            }

            [[nodiscard]] QString hopsProblem(const QList<int> &hops, bool isSelectorAlone) const {
                for (const int id: hops) {
                    if (id == warpProfileID) continue;
                    const auto hop = FindProfile(id);
                    if (hop == nullptr) return MissingHopProblem(draft_, id);
                    if (hop->type == "autoselector"_L1) return QObject::tr("A chain can hold only one auto selector");
                    if (hop->outbound->traits().isProgram || IsWholeConfig(hop) || IsWholeXrayConfig(hop)) {
                        return isSelectorAlone ? QObject::tr("An auto selector's group cannot use an Extra Core profile or a custom config as its front or landing proxy")
                                               : QObject::tr("Extra Core profiles and custom configs cannot share a chain with an auto selector");
                    }
                }
                return {};
            }

            // Names the way of a profile next to the main one, and counts its traffic.
            void noteSide(const ChainOutput &chain, const ProfilePtr &profile) {
                result_.outboundNames.insert(chain.entryTag, NameOf(profile));
                if (chain.traffic) result_.chainGroups.append(*chain.traffic);
            }

            QString writeWaysOut() {
                const auto &ways = draft_.routeGround.waysOut;
                const auto wholeXray = std::ranges::count_if(ways, [](const auto &way) { return IsWholeXrayConfig(way.profile); });
                auto ports = MkManyPorts(static_cast<int>(wholeXray));
                int number = 0;
                for (const auto &way: ways) {
                    const bool isWholeXray = IsWholeXrayConfig(way.profile);
                    ChainRequest request{.hopIDs = way.hopIDs, .prefix = Tag::RouteChain, .firstNumber = number, .isXrayBesideOthers = isWholeXray};
                    if (isWholeXray) request.ports.intoWholeXray = ports.takeFirst();
                    auto chain = BuildChain(draft_, request);
                    if (!chain.error.isEmpty()) return chain.error;
                    AddChain(draft_, chain);
                    if (isWholeXray) result_.xrayFullConfigs.append(QJsonObject2QString(chain.wholeXray, false));
                    if (way.chain != nullptr && chain.traffic) chain.traffic->profiles.append(way.chain);
                    noteSide(chain, way.profile);
                    number += static_cast<int>(way.hopIDs.size());
                }
                return {};
            }

            QString writeAuxiliaries() {
                QStringList tags;
                int number = 0;
                for (const auto &auxiliary: std::as_const(draft_.routeGround.auxiliaries)) {
                    QStringList inner;
                    for (const int place: auxiliary.innerHops) {
                        inner.append(Tag::hop(Tag::AuxEndpoint, number + place));
                        result_.outboundNames.insert(inner.last(), NameOf(FindProfile(auxiliary.hopIDs.at(place))));
                    }
                    auto chain = BuildChain(draft_, {.hopIDs = auxiliary.hopIDs,
                                                     .prefix = Tag::AuxEndpoint,
                                                     .firstNumber = number,
                                                     .isAuxiliary = true,
                                                     .namedTags = QSet<QString>(inner.cbegin(), inner.cend())});
                    if (!chain.error.isEmpty()) return chain.error;
                    AddChain(draft_, chain);
                    noteSide(chain, auxiliary.endpoint);
                    tags.append(chain.entryTag);
                    tags.append(inner);
                    number += static_cast<int>(auxiliary.hopIDs.size());
                }
                // Two tunnels may claim the same name or route. The order of the rules decides, for DNS too.
                for (const auto &tag: std::as_const(draft_.routeGround.endpointOrder)) {
                    if (tags.contains(tag)) draft_.vpnAuxiliaries.append(tag);
                }
                draft_.vpnAuxiliaries.append(tags);
                draft_.vpnAuxiliaries.removeDuplicates();
                return {};
            }

            Draft &draft_;
            BuildConfigResult &result_;
            std::shared_ptr<Group> group_;
            const bool hasExit_ = CurrentExit() != ExitThrough::Server;
        };
    } // namespace

    QString WriteOutbounds(Draft &draft) { return OutboundsWriter(draft).write(); }
} // namespace Configs::Building
