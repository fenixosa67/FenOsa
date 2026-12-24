// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/Protocols.h"

#include <algorithm>

#include "include/configs/common/OutboundFactory.h"
#include "include/database/entities/Profile.h"
#include "include/validation/ValidationText.h"

namespace Configs::Protocols {
    namespace {
        template<class T>
        Server *make() {
            return new T;
        }

        constexpr ProtocolInfo protocols[] = {
            {.id = "socks", .create = make<socks>, .links = "socks socks4 socks4a socks5", .singBox = "socks", .clash = "socks5"},
            {.id = "http", .create = make<http>, .links = "http https", .singBox = "http", .clash = "http"},
            {.id = "shadowsocks", .create = make<shadowsocks>, .links = "ss", .singBox = "shadowsocks", .clash = "ss"},
            {.id = "trojan", .create = make<Trojan>, .links = "trojan", .singBox = "trojan", .clash = "trojan"},
            {.id = "vmess", .create = make<vmess>, .links = "vmess", .singBox = "vmess", .clash = "vmess"},
            {.id = "vless", .create = make<vless>, .links = "vless", .singBox = "vless", .clash = "vless"},
            {.id = "xrayvless", .create = make<xrayVless>, .excludedBy = "vless"},
            {.id = "hysteria", .alias = "hysteria2", .create = make<hysteria>,
             .links = "hysteria hysteria2 hy2 hysteria2+realm hy2+realm hysteria2+realm+http hy2+realm+http",
             .singBox = "hysteria hysteria2", .clash = "hysteria hysteria2"},
            {.id = "tuic", .create = make<tuic>, .links = "tuic", .singBox = "tuic", .clash = "tuic"},
            {.id = "naive", .create = make<naive>, .links = "naive+https naive+quic", .singBox = "naive"},
            {.id = "trusttunnel", .create = make<trusttunnel>, .links = "tt", .singBox = "trusttunnel", .clash = "trusttunnel"},
            {.id = "anytls", .create = make<anyTLS>, .links = "anytls", .singBox = "anytls", .clash = "anytls"},
            {.id = "mieru", .create = make<mieru>, .links = "mieru mierus", .singBox = "mieru", .clash = "mieru"},
            {.id = "snell", .create = make<snell>, .links = "snell", .singBox = "snell", .clash = "snell"},
            {.id = "shadowtls", .create = make<shadowtls>, .links = "shadowtls", .singBox = "shadowtls"},
            {.id = "ssh", .create = make<ssh>, .links = "ssh", .singBox = "ssh", .clash = "ssh"},

            {.id = "wireguard", .create = make<wireguard>, .links = "wg wireguard awg amneziawg warp", .singBox = "wireguard awg", .clash = "wireguard"},
            {.id = "masque", .create = make<masque>, .links = "masque", .singBox = "masque", .clash = "masque"},
            {.id = "masque-client", .create = make<masqueClient>, .singBox = "masque-client"},
            {.id = "openvpn", .alias = "openvpn-client", .create = make<openvpn>, .flags = VpnEndpoint, .singBox = "openvpn-client", .clash = "openvpn"},
            {.id = "openconnect", .create = make<openconnect>, .flags = VpnEndpoint, .singBox = "openconnect"},
            {.id = "ikev2", .alias = "ikev2-client", .create = make<ikev2>, .flags = VpnEndpoint, .singBox = "ikev2-client"},
            {.id = "tailscale", .create = make<tailscale>, .flags = Serverless, .singBox = "tailscale", .clash = "tailscale", .excludedBy = {}},

            // A dnst link may also mean MasterDNS, which the import finds out.
            {.id = "dnstt", .create = make<dnstt>, .flags = Serverless | DnsTunnel,
             .links = "dnst slipnet slipnet-enc slipnet-bundle-enc", .singBox = "dnstt"},
            {.id = "masterdns", .create = make<masterdns>, .flags = Serverless | DnsTunnel, .links = "masterdns stormdns", .singBox = "masterdns"},

            {.id = "direct", .create = make<direct>, .flags = Serverless, .excludedBy = {}},
            {.id = "custom", .create = make<Custom>, .flags = Serverless},
            {.id = "extracore", .create = make<extracore>, .flags = Serverless | RunsProgram,
             .foreignRefusal = QT_TRANSLATE_NOOP("Validation", "Refused to import an Extra Core profile: it would run a program on this computer."),
             .excludedBy = {}},
            {.id = "chain", .create = make<chain>, .flags = Serverless | Composite,
             .foreignRefusal = QT_TRANSLATE_NOOP("Validation", "Refused to import a Proxy Chain profile: its hops are profiles of another installation."),
             .excludedBy = {}},
            {.id = "autoselector", .create = make<autoSelector>, .flags = Serverless | Composite,
             .foreignRefusal = QT_TRANSLATE_NOOP("Validation", "Refused to import an Auto Selector profile: the group it tracks belongs to another installation."),
             .excludedBy = {}},
        };

        // How often a word stands in a list.
        constexpr int countIn(std::string_view list, std::string_view word) {
            int count = 0;
            while (!list.empty()) {
                const auto end = std::min(list.find(' '), list.size());
                if (list.substr(0, end) == word) ++count;
                list.remove_prefix(std::min(end + 1, list.size()));
            }
            return count;
        }

        using Names = std::string_view ProtocolInfo::*;

        constexpr const ProtocolInfo *findIn(Names names, std::string_view name) {
            if (name.empty()) return nullptr;
            const auto *found = std::ranges::find_if(protocols, [&](const ProtocolInfo &protocol) { return countIn(protocol.*names, name) > 0; });
            return found != std::end(protocols) ? found : nullptr;
        }

        // No name leads to two types.
        consteval bool isUnique(Names names) {
            for (const auto &protocol: protocols) {
                for (auto list = protocol.*names; !list.empty();) {
                    const auto end = std::min(list.find(' '), list.size());
                    int count = 0;
                    for (const auto &other: protocols) count += countIn(other.*names, list.substr(0, end));
                    if (end == 0 || count != 1) return false;
                    list.remove_prefix(std::min(end + 1, list.size()));
                }
            }
            return true;
        }
        static_assert(isUnique(&ProtocolInfo::links) && isUnique(&ProtocolInfo::singBox) && isUnique(&ProtocolInfo::clash));
        static_assert(isUnique(&ProtocolInfo::id) && isUnique(&ProtocolInfo::alias));

        static_assert(std::ranges::all_of(protocols, [](const ProtocolInfo &protocol) {
            return !protocol.id.empty() && (protocol.alias.empty() || findIn(&ProtocolInfo::id, protocol.alias) == nullptr);
        }), "an alias is not the id of another type");

        static_assert(std::ranges::all_of(protocols, [](const ProtocolInfo &protocol) {
            return protocol.excludedBy.empty() || protocol.excludedBy == protocol.id || findIn(&ProtocolInfo::id, protocol.excludedBy)->excludedBy == protocol.excludedBy;
        }), "a type is excluded by itself or along with one that is");

        static_assert(std::ranges::all_of(protocols, [](const ProtocolInfo &protocol) {
            const bool isLocal = protocol.has(Composite) || protocol.has(RunsProgram);
            const bool hasNames = !(protocol.links.empty() && protocol.singBox.empty() && protocol.clash.empty());
            return isLocal == (protocol.foreignRefusal != nullptr) && !(isLocal && hasNames);
        }), "what only makes sense on this computer is never taken from others");

        // Names are ASCII, and what is not equals none of them.
        const ProtocolInfo *findIn(Names names, QStringView name) { return findIn(names, std::string_view(name.toUtf8())); }
    } // namespace

    std::span<const ProtocolInfo> All() { return protocols; }

    const ProtocolInfo *Find(QStringView type) {
        const auto *protocol = findIn(&ProtocolInfo::id, type);
        return protocol != nullptr ? protocol : findIn(&ProtocolInfo::alias, type);
    }

    bool Is(QStringView type, Flag flag) {
        const auto *protocol = Find(type);
        return protocol != nullptr && protocol->has(flag);
    }

    QString Canonical(const QString &type) {
        const auto *protocol = Find(type);
        return protocol != nullptr ? QString(protocol->Id()) : type;
    }

    const ProtocolInfo *ForLink(std::string_view link) {
        const auto end = link.find("://");
        return end != std::string_view::npos ? findIn(&ProtocolInfo::links, link.substr(0, end)) : nullptr;
    }

    const ProtocolInfo *ForSingBox(QStringView type) { return findIn(&ProtocolInfo::singBox, type); }

    const ProtocolInfo *ForClash(std::string_view type) { return findIn(&ProtocolInfo::clash, type); }

    QStringList ExcludedWith(QStringView id) {
        QStringList types;
        for (const auto &protocol: protocols) {
            if (!protocol.excludedBy.empty() && id == QLatin1StringView(protocol.excludedBy)) types.append(QString(protocol.Id()));
        }
        return types;
    }
} // namespace Configs::Protocols

namespace Configs {
    namespace {
        // From a newer version of the program, or damaged.
        class UnknownServer final : public Server {
        public:
            explicit UnknownServer(const QString &type) : type_(type) { invalid = true; }

            [[nodiscard]] QString typeName() const override { return type_; }
            [[nodiscard]] SecurityInfo security() const override { return {}; }
            [[nodiscard]] BuildResult build() const override { return {{}, ValidationText::tr("Unsupported profile type \"%1\".").arg(type_)}; }

        private:
            const QString type_;
        };
    } // namespace

    Server *NewOutboundByType(const QString &type) {
        const auto *protocol = Protocols::Find(type);
        return protocol != nullptr ? protocol->create() : new UnknownServer(type);
    }

    QString RefusedForeignType(const QString &type) {
        const auto *protocol = Protocols::Find(type);
        return protocol != nullptr && protocol->foreignRefusal != nullptr ? ValidationText::tr(protocol->foreignRefusal) : QString();
    }
} // namespace Configs
