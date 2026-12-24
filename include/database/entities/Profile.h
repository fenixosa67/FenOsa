// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"
#include "include/configs/outbounds/anyTLS.h"
#include "include/configs/outbounds/autoselector.h"
#include "include/configs/outbounds/chain.h"
#include "include/configs/outbounds/custom.h"
#include "include/configs/outbounds/direct.h"
#include "include/configs/outbounds/dnstt.h"
#include "include/configs/outbounds/extracore.h"
#include "include/configs/outbounds/http.h"
#include "include/configs/outbounds/hysteria.h"
#include "include/configs/outbounds/ikev2.h"
#include "include/configs/outbounds/masque.h"
#include "include/configs/outbounds/masqueClient.h"
#include "include/configs/outbounds/masterdns.h"
#include "include/configs/outbounds/mieru.h"
#include "include/configs/outbounds/naive.h"
#include "include/configs/outbounds/openconnect.h"
#include "include/configs/outbounds/openvpn.h"
#include "include/configs/outbounds/shadowsocks.h"
#include "include/configs/outbounds/shadowtls.h"
#include "include/configs/outbounds/snell.h"
#include "include/configs/outbounds/socks.h"
#include "include/configs/outbounds/ssh.h"
#include "include/configs/outbounds/tailscale.h"
#include "include/configs/outbounds/trojan.h"
#include "include/configs/outbounds/trusttunnel.h"
#include "include/configs/outbounds/tuic.h"
#include "include/configs/outbounds/vless.h"
#include "include/configs/outbounds/vmess.h"
#include "include/configs/outbounds/wireguard.h"
#include "include/configs/outbounds/xrayVless.h"
#include "include/database/entities/EndpointSource.h"

#include <QList>
#include <QString>

#include <memory>

namespace Configs {
    // Not every latency is a time. 0: never measured, any other negative number: no answer.
    constexpr int kLatencyConnectOnly = -2;  // the tunnel is up, only the test address did not answer through it
    constexpr int kLatencyInconclusive = -3; // this computer was offline meanwhile, so nothing is known about the server

    // A server, or something else that connections can go through: a chain, a choice of several, an own config.
    class Profile {
    public:
        int id = -1;
        int gid = 0; // its group
        QString type;
        QString name; // as saved; the one to show is that of `outbound`
        std::shared_ptr<Configs::Server> outbound; // the settings of the connection
        EndpointSource endpoint;

        // Results of the tests. Set the latency with SetLatency, so that its time is right too.
        int latency = 0;
        qint64 latency_at = 0; // Unix seconds
        QString dl_speed;
        QString ul_speed;
        QString ip_out;
        QString test_country;

        qint64 traffic_downlink = 0;
        qint64 traffic_uplink = 0;

        Profile() = default;
        // Takes the ownership of `settings`.
        Profile(Configs::Server *settings, const QString &kind);

        void SetLatency(int ms);
        void ClearTestResults();

        [[nodiscard]] static bool IsUnavailable(int ms) { return ms < 0 && ms != kLatencyConnectOnly && ms != kLatencyInconclusive; }
        [[nodiscard]] bool IsUnavailable() const { return IsUnavailable(latency); }
        [[nodiscard]] bool IsWorking() const { return latency > 0 || latency == kLatencyConnectOnly; }
        [[nodiscard]] bool HasLatencyResult() const { return latency != 0 && latency != kLatencyInconclusive; }

        // The settings as those of one kind; null when they are of another.
        [[nodiscard]] Configs::socks *Socks() const { return as<Configs::socks>(); }
        [[nodiscard]] Configs::http *Http() const { return as<Configs::http>(); }
        [[nodiscard]] Configs::shadowsocks *ShadowSocks() const { return as<Configs::shadowsocks>(); }
        [[nodiscard]] Configs::vmess *VMess() const { return as<Configs::vmess>(); }
        [[nodiscard]] Configs::Trojan *Trojan() const { return as<Configs::Trojan>(); }
        [[nodiscard]] Configs::vless *VLESS() const { return as<Configs::vless>(); }
        [[nodiscard]] Configs::xrayVless *XrayVLESS() const { return as<Configs::xrayVless>(); }
        [[nodiscard]] Configs::anyTLS *AnyTLS() const { return as<Configs::anyTLS>(); }
        [[nodiscard]] Configs::mieru *Mieru() const { return as<Configs::mieru>(); }
        [[nodiscard]] Configs::snell *Snell() const { return as<Configs::snell>(); }
        [[nodiscard]] Configs::hysteria *Hysteria() const { return as<Configs::hysteria>(); }
        [[nodiscard]] Configs::ssh *SSH() const { return as<Configs::ssh>(); }
        [[nodiscard]] Configs::tailscale *Tailscale() const { return as<Configs::tailscale>(); }
        [[nodiscard]] Configs::tuic *TUIC() const { return as<Configs::tuic>(); }
        [[nodiscard]] Configs::trusttunnel *TrustTunnel() const { return as<Configs::trusttunnel>(); }
        [[nodiscard]] Configs::naive *Naive() const { return as<Configs::naive>(); }
        [[nodiscard]] Configs::shadowtls *ShadowTLS() const { return as<Configs::shadowtls>(); }
        [[nodiscard]] Configs::wireguard *Wireguard() const { return as<Configs::wireguard>(); }
        [[nodiscard]] Configs::masqueClient *MasqueClient() const { return as<Configs::masqueClient>(); }
        [[nodiscard]] Configs::openvpn *OpenVPN() const { return as<Configs::openvpn>(); }
        [[nodiscard]] Configs::openconnect *OpenConnect() const { return as<Configs::openconnect>(); }
        [[nodiscard]] Configs::ikev2 *IKEv2() const { return as<Configs::ikev2>(); }
        [[nodiscard]] Configs::Custom *Custom() const { return as<Configs::Custom>(); }
        [[nodiscard]] Configs::chain *Chain() const { return as<Configs::chain>(); }
        [[nodiscard]] Configs::autoSelector *AutoSelector() const { return as<Configs::autoSelector>(); }
        [[nodiscard]] Configs::direct *Direct() const { return as<Configs::direct>(); }
        [[nodiscard]] Configs::extracore *ExtraCore() const { return as<Configs::extracore>(); }
        [[nodiscard]] Configs::dnstt *Dnstt() const { return as<Configs::dnstt>(); }
        [[nodiscard]] Configs::masterdns *MasterDns() const { return as<Configs::masterdns>(); }

    private:
        template<typename Kind>
        Kind *as() const { return dynamic_cast<Kind *>(outbound.get()); }
    };

    // The first one of those that have the same settings; names do not count.
    QList<std::shared_ptr<Profile>> WithoutRepeats(const QList<std::shared_ptr<Profile>> &profiles);

    // Of a speed as the tests write it: "12.5 Mbps". Not measured: -1.
    double BitsPerSecond(const QString &speed);
}
