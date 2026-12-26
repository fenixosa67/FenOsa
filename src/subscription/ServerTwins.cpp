// FenOsa · 2026-12-26 · GPL-3.0
#include "include/subscription/ServerTwins.h"

#include "include/base/Text.h"
#include "include/configs/outbounds/xrayVless.h"
#include "include/configs/parts/TlsChecks.h"
#include "include/database/entities/Profile.h"
#include "include/subscription/DocumentReader.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace Subscription {
    using namespace Qt::StringLiterals;

    namespace {
        // One address with one name to ask for has one certificate, whoever connects.
        QString keyOf(const QString &address, int port, const QString &name) {
            return u"%1|%2|%3"_s.arg(address.trimmed().toLower(), QString::number(port), name.trimmed().toLower());
        }

        QStringList listOf(const QJsonValue &names) {
            return SplitAndTrim(names.toString(), u","_s, false);
        }

        void join(QStringList &all, const QStringList &more) {
            for (const auto &one : more)
                if (!all.contains(one, Qt::CaseInsensitive)) all << one;
        }

        // Only a server that checks the certificate and has nothing but the authorities to check it by.
        Configs::xrayTLS *openTls(const Configs::Profile &server) {
            auto *vless = server.XrayVLESS();
            if (vless == nullptr || vless->streamSetting.security != "tls"_L1) return nullptr;
            auto &tls = vless->streamSetting.TLS;
            if (tls.allowInsecure || Configs::XrayTlsPinsPeer(tls.pinnedPeerCertSha256, tls.verifyPeerCertByName)) return nullptr;
            return &tls;
        }

        Configs::TLS *openSingTls(const Configs::Profile &server) {
            auto *tls = server.outbound->parts().tls;
            if (tls == nullptr || !tls->enabled || tls->isReality() || tls->insecure || tls->isPinned()) return nullptr;
            return tls;
        }
    }

    bool ServerTwins::mayComplete(const QByteArray &document) {
        bool found = false;
        ReadDocument(document, {.server = [&found](const std::shared_ptr<Configs::Profile> &server) {
                         found = found || openTls(*server) != nullptr || openSingTls(*server) != nullptr;
                     }});
        return found;
    }

    void ServerTwins::add(const QString &key, const Twin &twin) {
        const auto known = twins.find(key);
        if (known == twins.end()) {
            twins.insert(key, twin);
            return;
        }
        join(known->pins, twin.pins);
        join(known->names, twin.names);
        known->isTorn = known->isTorn || twin.isTorn || known->mux != twin.mux;
    }

    void ServerTwins::learn(const QByteArray &configs) {
        const auto json = QJsonDocument::fromJson(configs);
        for (const auto &config : json.isArray() ? json.array() : QJsonArray{json.object()}) {
            for (const auto &item : config["outbounds"_L1].toArray()) {
                const auto outbound = item.toObject();
                const auto stream = outbound["streamSettings"_L1].toObject();
                if (stream["security"_L1].toString() != "tls"_L1) continue;
                const auto tls = stream["tlsSettings"_L1].toObject();
                Twin twin{.pins = listOf(tls["pinnedPeerCertSha256"_L1]), .names = listOf(tls["verifyPeerCertByName"_L1])};
                if (const auto mux = outbound["mux"_L1].toObject(); mux["enabled"_L1].toBool()) twin.mux = mux;

                const auto settings = outbound["settings"_L1].toObject();
                const auto list = settings[settings.contains("vnext"_L1) ? "vnext"_L1 : "servers"_L1].toArray();
                const auto peer = list.isEmpty() ? settings : list.first().toObject();
                add(keyOf(peer["address"_L1].toString(), peer["port"_L1].toInt(), tls["serverName"_L1].toString()), twin);
            }
        }
    }

    void ServerTwins::learn(const Configs::Profile &server) {
        const auto &outbound = *server.outbound;
        if (const auto *vless = server.XrayVLESS(); vless != nullptr && vless->streamSetting.security == "tls"_L1) {
            const auto &tls = vless->streamSetting.TLS;
            if (!Configs::XrayTlsPinsPeer(tls.pinnedPeerCertSha256, tls.verifyPeerCertByName)) return;
            add(keyOf(outbound.server, outbound.server_port, tls.serverName),
                {.pins = listOf(tls.pinnedPeerCertSha256), .names = listOf(tls.verifyPeerCertByName), .mux = vless->multiplex.saved()});
        } else if (const auto *own = outbound.parts().tls; own != nullptr && own->enabled && !own->certificate_sha256.isEmpty()) {
            add(keyOf(outbound.server, outbound.server_port, own->server_name), {.pins = listOf(Configs::CertificatePinsToLink(own->certificate_sha256))});
        }
    }

    void ServerTwins::complete(Configs::Profile &server) const {
        const auto twinOf = [&](const QString &name) { return twins.constFind(keyOf(server.outbound->server, server.outbound->server_port, name)); };
        if (auto *tls = openTls(server)) {
            const auto twin = twinOf(tls->serverName);
            if (twin == twins.cend()) return;
            tls->pinnedPeerCertSha256 = twin->pins.join(u',');
            tls->verifyPeerCertByName = twin->names.join(u',');
            if (auto &mux = server.XrayVLESS()->multiplex; mux.useDefault && !twin->isTorn && !twin->mux.isEmpty()) mux.readSaved(twin->mux);
        } else if (auto *own = openSingTls(server)) {
            const auto twin = twinOf(own->server_name);
            if (twin != twins.cend()) own->certificate_sha256 = Configs::CertificatePinsFromLink(twin->pins.join(u','), u"pinnedPeerCertSha256"_s);
        }
    }
}
