// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/Importers.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/Protocols.h"
#include "include/configs/outbounds/custom.h"
#include "include/configs/outbounds/shadowsocks.h"
#include "include/configs/outbounds/trusttunnel.h"
#include "include/configs/outbounds/wireguard.h"
#include "include/database/ProfilesRepo.h"
#include "include/subscription/reading/Labels.h"

#include <QCoreApplication>
#include <QUrl>

#include <algorithm>
#include <iterator>

namespace Subscription::Reading {
namespace {
    // Every config has some of these; they are no servers.
    bool isBuiltInType(const QString &type) {
        static const QString types[] = {"direct", "block", "dns", "selector", "urltest"};
        return std::find(std::begin(types), std::end(types), type) != std::end(types);
    }

    // What the server types have no place for. The choice of kernel TLS is FenOsa's own, so that goes without a word.
    QStringList ignoredKeys(const QJsonObject &outbound) {
        QStringList keys;
        const auto tls = outbound["tls"].toObject();
        const auto engine = tls["engine"].toString().trimmed();
        if (!engine.isEmpty() && engine != QLatin1String("go")) keys << QStringLiteral("tls.engine");
        const auto tricks = tls["tls_tricks"].toObject();
        for (const auto *name : {"padding_mode", "padding_size", "padding_sni"}) {
            const QString key = QLatin1String(name);
            if (!tricks[key].toString().trimmed().isEmpty()) keys << QStringLiteral("tls.tls_tricks.") + key;
        }
        return keys;
    }

    void importEntry(const QJsonValue &item, EntryKind kind, int number, Collector &collector) {
        if (!item.isObject()) return;
        const auto entry = item.toObject();
        const Label label = [&] { return EntryLabel(kind, entry["tag"].toString(), number); };
        if (entry.isEmpty()) return collector.refuse(label, {WarningNote(QCoreApplication::translate("Validation", "Empty object."))});
        const auto type = entry["type"].toString();
        if (type.isEmpty()) return collector.refuse(label, {WarningNote(QCoreApplication::translate("Validation", "Missing \"type\"."))});
        const auto *protocol = Configs::Protocols::ForSingBox(type);
        if (protocol == nullptr) {
            if (isBuiltInType(type)) return;
            return collector.refuse(label, {WarningNote(QCoreApplication::translate("Validation", "Unsupported sing-box type \"%1\".").arg(type))});
        }

        Candidate candidate{Configs::ProfilesRepo::NewProfile(protocol->Id())};
        candidate.isReadable = ReadNoting(candidate.issues, [&] { return candidate.server->outbound->readSaved(entry); });
        if (candidate.isReadable) {
            // A network card of the system takes administrator rights. Providers ask for one without need.
            if (auto *wireguard = candidate.server->Wireguard()) wireguard->system = false;
            if (const auto keys = ignoredKeys(entry); !keys.isEmpty()) {
                candidate.issues << WarningNote(QCoreApplication::translate("Validation", "FenOsa cannot store these settings, so they were ignored: %1.")
                                                    .arg(keys.join(QLatin1String(", "))));
            }
        }
        collector.add(std::move(candidate), label);
    }

    void importEntries(const QJsonArray &entries, EntryKind kind, Collector &collector) {
        int number = 0;
        for (const auto &entry : entries) importEntry(entry, kind, ++number, collector);
    }

    // The answer of a TrustTunnel server in the notation of sing-box, which the server type reads.
    QJsonObject trustTunnelOutbound(const QJsonObject &answer) {
        const auto text = [&](const char *key) { return answer[QLatin1String(key)].toString().trimmed(); };
        const QUrl address(QLatin1String("tt://") + text("address"));
        QJsonObject outbound{
            {"type", "trusttunnel"},
            {"server", address.host(QUrl::FullyEncoded)},
            {"server_port", address.port(443)},
            {"username", answer["username"].toString()},
            {"password", answer["password"].toString()},
        };
        if (answer["upstream_protocol"].toString() == QLatin1String("http3")) outbound["quic"] = true;
        if (const auto name = text("name"); !name.isEmpty()) outbound["tag"] = name;
        if (const auto name = text("custom_sni"); !name.isEmpty()) outbound["custom_sni"] = name;
        // Only one of the two can be sent, and the official client prefers the key.
        if (const auto key = text("client_random_auth_key"); !key.isEmpty()) outbound["client_random_auth_key"] = key;
        else if (const auto prefix = text("client_random_prefix"); !prefix.isEmpty()) outbound["client_random"] = prefix;

        QJsonObject tls{{"enabled", true}, {"server_name", text("hostname")}};
        if (answer["skip_verification"].toBool()) tls["insecure"] = true;
        // Their way around inspection is to send the greeting in pieces.
        if (answer["anti_dpi"].toBool()) tls["fragment"] = true;
        if (const auto certificate = answer["certificate"].toString().remove(u'\r').trimmed(); !certificate.isEmpty()) tls["certificate"] = certificate;
        outbound["tls"] = tls;
        return outbound;
    }

    bool readTrustTunnel(const QJsonObject &answer, Configs::Profile &server) {
        const auto profile = answer["tls_profile"].toString().trimmed();
        const bool isKnown = Configs::trusttunnel::KnowsTlsProfile(profile);
        if (!profile.isEmpty() && !isKnown) {
            Configs::ParseDiag::Warn(QStringLiteral("tls_profile"), QCoreApplication::translate("Validation", "sing-box has no such TLS fingerprint, so the default one is sent."), profile);
        }
        if (!server.outbound->readSaved(trustTunnelOutbound(answer))) return false;
        if (isKnown) server.TrustTunnel()->applyTlsProfile(profile);
        if (server.outbound->name.isEmpty()) server.outbound->name = answer["hostname"].toString().trimmed();
        return true;
    }
}

    void ImportSingBox(const QJsonDocument &json, Collector &collector) {
        if (json.isArray()) return importEntries(json.array(), EntryKind::SingBoxOutbound, collector);
        importEntries(json.object()["outbounds"].toArray(), EntryKind::SingBoxOutbound, collector);
        importEntries(json.object()["endpoints"].toArray(), EntryKind::SingBoxEndpoint, collector);
    }

    void ImportSingBoxOutbound(const QJsonObject &outbound, std::string_view text, Collector &collector) {
        auto server = CustomServer(Configs::Custom::CustomOutbound, AsText(text));
        collector.add({std::move(server)}, [&] { return EntryLabel(EntryKind::SingBoxOutbound, outbound["tag"].toString(), 1); });
    }

    void ImportSip008(const QJsonArray &servers, Collector &collector) {
        int number = 0;
        for (const auto &item : servers) {
            ++number;
            const Label label = [&] { return QCoreApplication::translate("Validation", "SIP008 server #%1").arg(number); };
            const auto entry = item.toObject();
            if (entry.isEmpty()) {
                collector.refuse(label, {WarningNote(QCoreApplication::translate("Validation", "Empty server object."))});
                continue;
            }
            Candidate candidate{Configs::ProfilesRepo::NewProfile(QStringLiteral("shadowsocks"))};
            candidate.isReadable = ReadNoting(candidate.issues, [&] { return candidate.server->ShadowSocks()->readSip008(entry); });
            collector.add(std::move(candidate), label);
        }
    }

    void ImportTrustTunnel(const QJsonObject &answer, Collector &collector) {
        Candidate candidate{Configs::ProfilesRepo::NewProfile(QStringLiteral("trusttunnel"))};
        candidate.isReadable = ReadNoting(candidate.issues, [&] { return readTrustTunnel(answer, *candidate.server); });
        collector.add(std::move(candidate), [] { return QCoreApplication::translate("Validation", "TrustTunnel subscription"); });
    }
}
