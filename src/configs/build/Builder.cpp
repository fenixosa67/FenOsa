// FenOsa · 2026-12-23 · GPL-3.0
#include "include/base/Json.h"
#include "include/base/UserLog.h"
#include "include/configs/ConfigBuild.h"
#include "include/configs/DnsAddress.h"
#include "include/configs/build/Basics.h"
#include "include/configs/build/Dns.h"
#include "include/configs/build/Inbounds.h"
#include "include/configs/build/Literals.h"
#include "include/configs/build/Lookup.h"
#include "include/configs/build/Outbounds.h"
#include "include/configs/build/Route.h"
#include "include/configs/build/Survey.h"
#include "include/configs/build/Tags.h"
#include "include/configs/build/XrayConfig.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/database/DatabaseManager.h"
#include "include/session/Running.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace Building {
        void WriteBasics(Draft &draft) {
            const auto &set = Settings();
            auto &config = draft.result->coreConfig;
            config.insert("log"_L1, QJsonObject{{"level"_L1, set.log_level}});
            config.insert("certificate"_L1, QJsonObject{{"store"_L1, set.use_mozilla_certs ? u"mozilla"_s : u"system"_s}});
            if (!set.enable_ntp) return;
            const bool isThroughProxy = draft.isRun() && set.ntp_outbound == Tag::Proxy;
            QJsonObject clock{{"enabled"_L1, true},
                              {"server"_L1, set.ntp_server_address},
                              {"server_port"_L1, set.ntp_server_port},
                              {"detour"_L1, isThroughProxy ? Tag::Proxy : Tag::Direct}};
            // Without one the core asks every 30 minutes; a bad one it refuses.
            if (const auto interval = set.ntp_interval.trimmed(); IsValidDuration(interval)) clock.insert("interval"_L1, interval);
            config.insert("ntp"_L1, clock);
        }

        namespace {
            void writeExperimental(QJsonObject &config) {
                const auto &set = Settings();
                // Always there: the downloaded rule sets and the last choice of a selector are kept in it too.
                QJsonObject experimental{{"cache_file"_L1, QJsonObject{{"enabled"_L1, true},
                                                                       {"store_fakeip"_L1, set.dns_persist_cache},
                                                                       {"store_dns"_L1, set.dns_persist_cache}}}};
                if (set.core_box_clash_api > 0) {
                    auto host = set.core_box_clash_listen_addr.trimmed();
                    if (host.isEmpty()) host = u"127.0.0.1"_s; // the core would take that for every address
                    if (IsPlainIPv6(host, Zone::Allowed)) host = u'[' + host + u']';
                    experimental.insert("clash_api"_L1, QJsonObject{{"external_controller"_L1, host + u':' + QString::number(set.core_box_clash_api)},
                                                                    {"secret"_L1, set.core_box_clash_api_secret}});
                }
                config.insert("experimental"_L1, experimental);
            }

            // The core counts traffic only when it has this service, so statistics need it as well.
            void writeService(QJsonObject &config) {
                const auto &set = Settings();
                const bool isOpen = set.core_box_api_port > 0;
                if (!isOpen && !set.enable_stats) return;
                QJsonObject service{{"type"_L1, u"api"_s},
                                    {"listen"_L1, u"127.0.0.1"_s},
                                    {"listen_port"_L1, isOpen ? set.core_box_api_port : 0},
                                    {"secret"_L1, set.core_box_api_secret}};
                if (isOpen) {
                    // By default any page open in the browser may ask.
                    service.insert("access_control_allow_origin"_L1, QJsonArray{"http://127.0.0.1:"_L1 + QString::number(set.core_box_api_port)});
                }
                config.insert("services"_L1, QJsonArray{service});
            }

            // The IPv4 range of Tun in a configuration that the user has written.
            QString tunRangeOf(const QJsonObject &config) {
                for (const auto &item: config.value("inbounds"_L1).toArray()) {
                    const auto inbound = item.toObject();
                    if (inbound.value("type"_L1).toString() != "tun"_L1) continue;
                    const auto address = inbound.value("address"_L1);
                    for (const auto &one: address.isString() ? QJsonArray{address} : address.toArray()) {
                        if (const auto range = one.toString(); !range.contains(u':')) return range;
                    }
                }
                return {};
            }

            QString writeAll(Draft &draft) {
                if (auto error = Survey(draft); !error.isEmpty()) return error;
                WriteBasics(draft);
                WriteInbounds(draft);
                if (auto error = WriteOutbounds(draft); !error.isEmpty()) return error;
                // After the outbounds, which tell what the tunnels are called and what the hops need.
                WriteDns(draft, draft.needs, draft.vpnAuxiliaries);
                if (auto error = WriteRoute(draft); !error.isEmpty()) return error;
                writeExperimental(draft.result->coreConfig);
                writeService(draft.result->coreConfig);
                return WriteXray(draft);
            }
        } // namespace
    } // namespace Building

    std::shared_ptr<BuildConfigResult> BuildSingBoxConfig(const std::shared_ptr<Profile> &profile, std::optional<int> routeId) {
        Building::Draft draft;
        auto &result = *draft.result;
        result.involvedProfiles = {profile->id};
        if (Building::IsWholeConfig(profile)) {
            // The user's own configuration runs as it is.
            result.coreConfig = profile->outbound->build().object;
            result.tunIPv4CIDR = Building::tunRangeOf(result.coreConfig);
            return draft.result;
        }

        draft.server = profile;
        draft.routeId = result.routeId = routeId ? *routeId : Session::RouteOfGroup(profile->gid);
        const Session::BuildingWith building(draft.routeId);
        const Building::BuildScope scope(&result.involvedProfiles);
        result.error = Building::writeAll(draft);
        if (!result.error.isEmpty()) {
            LogForUser("Could not build the configuration: "_L1 + result.error);
        } else if (!result.xrayConfig.isEmpty() || !result.xrayFullConfigs.isEmpty()) {
            result.xrayDnsStrategy = getXrayOutboundDomainStrategy();
        }
        return draft.result;
    }
} // namespace Configs
