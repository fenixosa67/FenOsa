// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/masque.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/MasqueTunnel.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        constexpr auto warpTunnelName = "consumer-masque.cloudflareclient.com"_L1;
        // The servers behind this name pass on TCP only.
        constexpr auto warpTcpProxyName = "consumer-masque-proxy.cloudflareclient.com"_L1;
        constexpr auto warpRequestHost = "cloudflareaccess.com"_L1;

        const Wire::Table<masque> &warpSettings() {
            using Wire::Setting;
            static const auto privateKey = [](const QString &key) { return Checks::MasqueKey(key, Validation::Empty::Required); };
            static const auto peerKey = [](const QString &key) { return Checks::MasqueKey(key, Validation::Empty::Allowed); };
            static const Wire::Table<masque> table{
                Setting("private_key", &masque::private_key).must(privateKey).secret(),
                Setting("peer_public_key", &masque::peer_public_key).must(peerKey).secret(),
                Setting("address", &masque::address),
                Setting("mtu", &masque::mtu),
                Setting("http_version", &masque::http_version).may(Validation::Rules::OneOf({u"0"_s, u"2"_s, u"3"_s})),
                Setting("disable_version_fallback", &masque::disable_version_fallback),
            };
            return table;
        }

        bool isWarpRequest(const QUrl &target) {
            const bool isRoot = target.path().isEmpty() || target.path() == "/"_L1;
            return target.host().compare(warpRequestHost, Qt::CaseInsensitive) == 0 && target.port(443) == 443 && isRoot && !target.hasQuery();
        }
    }

    masque::masque() {
        server_port = 443;
        tls.enabled = true;
        tls.server_name = warpTunnelName;
    }

    void masque::useOnlyHttp(int version) {
        http_version = version;
        disable_version_fallback = version == 3;
    }

    bool masque::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "masque"_L1) return false;
        Server::readSaved(object);
        warpSettings().read(*this, object);
        address = MasqueAddresses(address);
        if (object.contains("tls"_L1)) {
            // Without a name in it the server is asked for by its address, not by the name of WARP.
            tls.server_name.clear();
            Wire::ReadPart(object, u"tls"_s, tls);
        }
        tls.enabled = true;
        quic.readSaved(object);
        return true;
    }

    bool masque::readClash(const clash::Entry &entry) {
        if (entry.type != "masque") return false;
        Server::readClash(entry);
        if (server_port == 0) server_port = 443;
        private_key = QString::fromStdString(entry.private_key);
        peer_public_key = QString::fromStdString(entry.public_key);
        address = MasqueAddresses({QString::fromStdString(entry.ip), QString::fromStdString(entry.ipv6)});
        if (entry.mtu > 0) mtu = entry.mtu;
        if (!entry.sni.empty()) tls.server_name = QString::fromStdString(entry.sni);
        tls.insecure = entry.skip_cert_verify;
        useOnlyHttp(entry.network == "h2" ? 2 : 3);
        if (entry.network == "h3-l4proxy") readClashProxyMode(entry);

        const auto uri = QString::fromStdString(entry.uri).trimmed();
        if (!uri.isEmpty() && !isWarpRequest(QUrl(uri))) {
            ParseDiag::Warn(u"uri"_s,
                            ValidationText::tr("FenOsa always opens the tunnel at https://cloudflareaccess.com, so a server that needs this address refuses it."),
                            uri);
        }
        return !private_key.isEmpty();
    }

    // The same device can use the whole tunnel too, only at another server and with an address, which that mode does not need.
    void masque::readClashProxyMode(const clash::Entry &entry) {
        ParseDiag::Warn(u"network"_s, ValidationText::tr("FenOsa has no TCP-only proxy mode, so this runs as a full MASQUE tunnel, UDP included."),
                        QString::fromStdString(entry.network));
        if (address.isEmpty()) address << warpDeviceAddress;
        if (tls.server_name.compare(warpTcpProxyName, Qt::CaseInsensitive) == 0) tls.server_name = warpTunnelName;
    }

    QJsonObject masque::saved() const {
        auto object = Wire::Typed(u"masque"_s, Server::saved());
        warpSettings().write(*this, object);
        Wire::WritePart(object, u"tls"_s, tls.saved());
        mergeJsonObjects(object, quic.saved());
        return object;
    }

    QJsonObject masque::identity() const {
        // All devices use the same servers and differ only in this.
        auto object = Server::identity();
        object.insert("private_key"_L1, private_key);
        return object;
    }

    BuildResult masque::build() const {
        const auto title = "[%1] %2"_L1.arg(typeName(), shownName());
        if (private_key.isEmpty()) return {{}, QObject::tr("%1: the private key is empty").arg(title)};
        if (address.isEmpty()) return {{}, QObject::tr("%1: no address is set").arg(title)};
        Wire::CoreObject core(u"masque"_s, Server::build());
        if (!name.isEmpty()) core.fields().insert("tag"_L1, name);
        warpSettings().build(*this, core.fields());
        core.put(u"tls"_s, {MasqueTls(tls), {}});
        core.merge(quic.build());
        return core.result();
    }

    void masque::check(Validation::Issues &into) const {
        Server::check(into);
        warpSettings().check(*this, into);
        const auto message = address.isEmpty() ? ValidationText::tr("At least one local address is required, for example 10.0.0.2/32.")
                                               : Validation::EachItem(address.join(u','), Validation::Split::Comma, Validation::Rules::Cidr());
        if (!message.isEmpty()) into.append({Validation::Severity::Error, u"address"_s, message, {}});
    }

    ServerTraits masque::traits() const {
        // The core has a port of its own for it.
        return {.isEndpoint = true, .needsPort = false, .isAlwaysTls = true, .dialsTcp = http_version == 2 || !disable_version_fallback};
    }

    QString masque::typeName() const {
        return u"MASQUE"_s;
    }

    SecurityInfo masque::security() const {
        // The core checks the key even when it is told to accept any certificate.
        if (!peer_public_key.isEmpty()) return {.label = QObject::tr("TLS"), .level = SecurityLevel::Secure};
        return SecurityOf(activeTls(), {});
    }
} // namespace Configs
