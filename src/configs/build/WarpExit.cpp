// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/WarpExit.h"

#include <QObject>

#include "include/configs/Warp.h"
#include "include/base/Json.h"
#include "include/base/Text.h"
#include "include/database/DatabaseManager.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    bool WarpConfigured(const QString &mode) {
        const auto &set = Settings();
        if (mode == "masque"_L1) {
            return !set.warp_masque_private_key.isEmpty() && !set.warp_masque_peer_public_key.isEmpty() &&
                   !set.warp_masque_ep.isEmpty() && !set.warp_masque_ifc_addrs.isEmpty();
        }
        if (mode == "amnezia"_L1 && set.warp_amnezia_packets.isEmpty()) return false;
        return !set.warp_private_key.isEmpty() && !set.warp_public_key.isEmpty() && !set.warp_ep.isEmpty() &&
               !set.warp_ifc_addrs.isEmpty();
    }

    void SplitWarpEndpoint(const QString &endpoint, int defaultPort, QString &host, int &port) {
        host = endpoint.trimmed();
        port = defaultPort;
        QString digits;
        if (host.startsWith(u'[')) {
            const auto close = host.indexOf(u']');
            if (close < 0) return;
            if (const auto tail = host.sliced(close + 1); tail.startsWith(u':')) digits = tail.sliced(1);
            host = host.sliced(1, close - 1);
        } else if (host.count(u':') == 1) {
            const auto colon = host.indexOf(u':');
            digits = host.sliced(colon + 1);
            host.truncate(colon);
        }
        if (const int number = digits.toInt(); number > 0 && number <= 65535) port = number;
    }
} // namespace Configs

namespace Configs::Building {
    namespace {
        // Cloudflare's tunnels take packets of this size on any network.
        constexpr int kWarpMtu = 1280;

        std::shared_ptr<Server> warpOverMasque() {
            const auto &set = Settings();
            auto server = std::make_shared<masque>();
            SplitWarpEndpoint(set.warp_masque_ep, 443, server->server, server->server_port);
            server->private_key = set.warp_masque_private_key;
            server->peer_public_key = set.warp_masque_peer_public_key;
            server->address = set.warp_masque_ifc_addrs;
            server->mtu = kWarpMtu;
            if (!set.warp_masque_sni.isEmpty()) server->tls.server_name = set.warp_masque_sni;
            if (set.warp_masque_http_mode == 1) {
                server->http_version = 3;
                server->disable_version_fallback = true;
            } else if (set.warp_masque_http_mode == 2) {
                server->http_version = 2;
            }
            return server;
        }

        std::shared_ptr<Server> warpOverWireguard() {
            const auto &set = Settings();
            auto server = std::make_shared<wireguard>();
            SplitWarpEndpoint(set.warp_ep, 2408, server->server, server->server_port);
            server->private_key = set.warp_private_key;
            server->address = set.warp_ifc_addrs;
            server->mtu = kWarpMtu;

            server->peer.public_key = set.warp_public_key;
            server->peer.reserved = QStringList2QListInt(set.warp_reserved);
            server->peer.persistent_keepalive = u"10"_s;

            if (set.warp_mode == "amnezia"_L1) {
                // Junk before the handshake only: Cloudflare wants the packets themselves unchanged.
                server->enable_amnezia = true;
                server->jc = 4;
                server->jmin = 40;
                server->jmax = 70;
                server->h1 = u"1"_s;
                server->h2 = u"2"_s;
                server->h3 = u"3"_s;
                server->h4 = u"4"_s;
                qsizetype i = 0;
                for (auto *packet: {&server->i1, &server->i2, &server->i3, &server->i4, &server->i5}) {
                    *packet = set.warp_amnezia_packets.value(i++);
                }
            }
            return server;
        }
    } // namespace

    ExitThrough CurrentExit() { return ExitOf(Settings().exit_through); }

    ProfilePtr ExitProfile(QString *error) {
        if (error != nullptr) error->clear();
        if (CurrentExit() == ExitThrough::Server) return nullptr;

        const auto &mode = Settings().warp_mode;
        if (!WarpConfigured(mode)) {
            if (error != nullptr) {
                *error = QObject::tr("WARP is on, but it has no key yet.");
            }
            return nullptr;
        }
        const bool isMasque = mode == "masque"_L1;
        auto profile = std::make_shared<Profile>();
        profile->id = warpProfileID;
        profile->type = isMasque ? u"masque"_s : u"wireguard"_s;
        profile->name = u"warp"_s;
        profile->outbound = isMasque ? warpOverMasque() : warpOverWireguard();
        profile->outbound->name = profile->name;
        return profile;
    }

    QString ExitProblem() {
        QString error;
        ExitProfile(&error);
        return error;
    }
} // namespace Configs::Building
