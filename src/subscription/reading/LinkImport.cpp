// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/Importers.h"

#include "include/base/Compatibility.h"
#include "include/base/Text.h"
#include "include/configs/common/DnsTunnel.h"
#include "include/configs/common/OutboundFactory.h"
#include "include/configs/common/Protocols.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/masqueClient.h"
#include "include/configs/outbounds/trusttunnel.h"
#include "include/database/ProfilesRepo.h"
#include "include/subscription/AppLinks.h"
#include "include/subscription/DocumentText.h"
#include "include/subscription/reading/Labels.h"
#include "include/subscription/reading/XrayVless.h"

#include <QCoreApplication>
#include <QUrl>

namespace Subscription::Reading {
namespace {
    // FenOsa's own links, which carry a server as JSON: json://#<Base64> and fenosa://add/<Base64>.
    enum class CarrierKind { Json, Own };

    struct Cargo {
        QString type;
        QString name;
        QJsonObject server;
        QString problem;
    };

    QByteArray cargoBytes(const QUrl &link, CarrierKind kind) {
        if (kind == CarrierKind::Json) return DecodeB64IfValid(link.fragment(QUrl::FullyDecoded).toUtf8(), QByteArray::Base64UrlEncoding);
        const auto encoded = link.path().mid(1);
        const auto bytes = DecodeB64IfValid(encoded);
        // Links made here use the alphabet for addresses.
        return bytes.isEmpty() ? DecodeB64IfValid(encoded, QByteArray::Base64UrlEncoding) : bytes;
    }

    Cargo cargoOf(const QString &text, CarrierKind kind) {
        Cargo cargo;
        const QUrl link(text);
        if (!link.isValid()) {
            cargo.problem = QCoreApplication::translate("Validation", "The link is damaged: it is not a valid URL.");
            return cargo;
        }
        const auto bytes = cargoBytes(link, kind);
        if (bytes.isEmpty()) {
            cargo.problem = QCoreApplication::translate("Validation", "The link is damaged: its payload is not valid base64.");
            return cargo;
        }
        cargo.server = QJsonDocument::fromJson(bytes).object();
        if (cargo.server.isEmpty()) {
            cargo.problem = QCoreApplication::translate("Validation", "The link is damaged: its payload is not a JSON object.");
            return cargo;
        }
        cargo.name = cargo.server.value("tag").toString();
        const bool isXray = cargo.server.contains("protocol");
        cargo.type = isXray ? QLatin1String("xray") + cargo.server.value("protocol").toString() : cargo.server.value("type").toString();
        if (!isXray) cargo.problem = Configs::RefusedForeignType(cargo.type);
        return cargo;
    }

    void importCarrier(const QString &text, CarrierKind kind, Collector &collector) {
        auto cargo = cargoOf(text, kind);
        const Label label = [&] {
            const auto prefix = kind == CarrierKind::Own ? QLatin1String("fenosa://add/") : QLatin1String("json://");
            const auto name = ShortName(cargo.name);
            return prefix + cargo.type + (name.isEmpty() ? QString() : QLatin1String(" #") + name);
        };
        Candidate candidate;
        if (cargo.problem.isEmpty()) {
            const bool isXray = cargo.server.contains("protocol");
            candidate.server = Configs::ProfilesRepo::NewProfile(isXray ? cargo.type : Configs::Protocols::Canonical(cargo.type));
            if (candidate.server->outbound->invalid) {
                cargo.problem = cargo.type.isEmpty() ? QCoreApplication::translate("Validation", "Missing \"type\".")
                                                     : QCoreApplication::translate("Validation", "Unsupported profile type \"%1\".").arg(cargo.type);
            }
        }
        if (!cargo.problem.isEmpty()) return collector.refuse(label, {ErrorNote(cargo.problem)});

        // An outbound copied from an Xray config has its server one level deeper. That it is moved up is no news to the user.
        Validation::Issues unsaid;
        const auto flat = FlatVless(cargo.server, unsaid);
        candidate.isReadable = ReadNoting(candidate.issues, [&] { return candidate.server->outbound->readSaved(flat.isEmpty() ? cargo.server : flat); });
        collector.add(std::move(candidate), label);
    }

    // Some schemes stand for two kinds of servers.
    QString typeFor(const Configs::Protocols::ProtocolInfo &protocol, std::string_view line, const QString &link) {
        if (line.starts_with("vless://") && Configs::useXrayVless(link)) return QStringLiteral("xrayvless");
        if (line.starts_with("dnst://") && Configs::DnstLinkTransport(link) == QLatin1String("masterdns")) return QStringLiteral("masterdns");
        if (line.starts_with("masque://") && Configs::MasqueLinkIsGeneric(link)) return QStringLiteral("masque-client");
        return protocol.Id();
    }

    void importServer(const Configs::Protocols::ProtocolInfo &protocol, std::string_view line, const QString &name, Collector &collector) {
        const auto link = AsText(line);
        // QUrl is more lenient than the cores: it takes the first '@' for the end of the password and wraps large ports around.
        // Links of DNS tunnels are no addresses in this sense.
        const auto readable = protocol.has(Configs::Protocols::DnsTunnel) ? link : Configs::StrictLinkAuthority(Configs::EscapeUserInfoAts(link));
        Candidate candidate{Configs::ProfilesRepo::NewProfile(typeFor(protocol, line, link))};
        const auto server = candidate.server;
        candidate.isReadable = ReadNoting(candidate.issues, [&] { return server->outbound->readLink(Configs::Wire::LinkIn(readable)); });
        if (candidate.isReadable && protocol.id == "wireguard") NameServer(*server, name);
        if (!candidate.isReadable && protocol.id == "trusttunnel") {
            // The address of the subscription may be sound even so.
            const auto url = Configs::trusttunnel::DeepLinkSubscription(link);
            if (!url.isEmpty()) candidate.subscriptions << LinkedSubscription{server->outbound->name.trimmed(), url};
        }
        collector.add(std::move(candidate), [&] { return LinkLabel(link, server->outbound.get()); });
    }

    // The link of another app, one with a misspelled scheme, or one FenOsa does not know. Plain text is passed over.
    void explain(std::string_view line, Collector &collector) {
        if (IsRoutingLink(line)) return;
        const auto link = AsText(line);
        if (const auto wrapped = OpenAppLink(link); !wrapped.isNone()) {
            QList<LinkedSubscription> subscriptions;
            if (!wrapped.url.isEmpty()) subscriptions << LinkedSubscription{wrapped.name, wrapped.url};
            const auto remark = wrapped.refusal.isEmpty()
                ? QCoreApplication::translate("Validation", "This link adds a subscription in another app; it was not added here.")
                : wrapped.refusal;
            return collector.remark(LinkLabel(link), {WarningNote(remark)}, std::move(subscriptions));
        }
        const auto scheme = AsText(SchemeOf(line));
        if (scheme.isEmpty()) return;
        const auto lower = scheme.toLower();
        const bool isMisspelled = lower == QLatin1String("json") || Configs::Protocols::ForLink((lower + "://").toStdString()) != nullptr;
        const auto remark = isMisspelled
            ? QCoreApplication::translate("Validation", "Write the link type in lower case: \"%1://\", not \"%2://\".").arg(lower, scheme)
            : QCoreApplication::translate("Validation", "Unsupported link type \"%1://\".").arg(scheme);
        collector.refuse([&] { return LinkLabel(link); }, {WarningNote(remark)});
    }

    bool isOwnCarrier(std::string_view line) {
        const auto scheme = SchemeOf(line);
        return Fenosa::Compat::isLinkScheme(AsText(scheme).toLower()) && Text::startsWith(line.substr(scheme.size()), "://add/");
    }
}

    void ImportLink(std::string_view line, const QString &name, Collector &collector) {
        const bool isComment = line.starts_with('#') || line.starts_with("//");
        if (isComment || line.size() < 2) return;
        if (line.starts_with("json://")) return importCarrier(AsText(line), CarrierKind::Json, collector);
        if (isOwnCarrier(line)) return importCarrier(AsText(line), CarrierKind::Own, collector);
        if (const auto *protocol = Configs::Protocols::ForLink(line)) return importServer(*protocol, line, name, collector);
        explain(line, collector);
    }
}
