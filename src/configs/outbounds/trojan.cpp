// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/trojan.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const Wire::Table<Trojan> &trojanSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<Trojan> table{
                Setting("password", &Trojan::password).onlyInJson().must(Rules::Required()).secret(),
                Setting("network", &Trojan::network).onlyInJson().taken(&Wire::NetworkFromJson).must(Rules::OneOf(outboundNetworks)),
            };
            return table;
        }

        // The way subconverter marks WebSocket. Clients put the SNI into the Host header then.
        void readOldWebSocket(const Wire::LinkIn &link, const TLS &tls, Transport &transport) {
            const auto mark = link.text(u"ws"_s);
            if (link.has(u"type"_s) || (mark != "1"_L1 && mark != "true"_L1)) return;
            transport.type = u"ws"_s;
            if (link.has(u"wspath"_s)) transport.path = link.text(u"wspath"_s);
            if (!link.has(u"host"_s)) transport.host = tls.server_name;
            transport.takeEarlyData();
        }

        bool asksForRawHttp(const Wire::LinkIn &link) {
            const auto type = SingBoxTransportType(link.text(u"type"_s));
            return link.text(u"headerType"_s) == "http"_L1 && (type.isEmpty() || type == "tcp"_L1 || type == "raw"_L1);
        }
    }

    bool Trojan::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        if (server_port == 0) server_port = 443;

        // Some clients do not escape the password, and a colon in it looks like the start of a second part.
        const auto rest = from.url().password();
        password = from.url().userName() + (rest.isEmpty() ? QString() : u':' + rest);

        if (from.has(u"pbk"_s) && !from.text(u"pqv"_s).trimmed().isEmpty()) {
            ParseDiag::Error(u"pqv"_s, ValidationText::tr("sing-box cannot verify the REALITY ML-DSA-65 key, and ignoring it would weaken the server check. FenOsa runs %1 only on sing-box.").arg("Trojan"_L1));
            return false;
        }

        tls.readLink(from);
        // Trojan means TLS: only a link that says otherwise goes without.
        if (from.text(u"security"_s).trimmed().isEmpty()) tls.enabled = true;
        transport.readLink(from);
        readOldWebSocket(from, tls, transport);
        multiplex.readLink(from);

        // "vcn" has a meaning only for TLS that is not REALITY.
        const bool isPlainTls = tls.enabled && !tls.reality.enabled;
        ReportXrayOnlyLinkKeys(from.query(), XrayOnlyLinkLayer::Tcp, isPlainTls ? QStringList() : QStringList{u"vcn"_s});
        // Over TLS the core's own HTTP transport speaks HTTP/2, which such a server does not answer.
        if (tls.enabled && transport.type == "http"_L1 && AsksForRawHttp(from)) {
            ParseDiag::Error({}, ValidationText::tr("sing-box cannot send the raw TCP HTTP header over TLS, and FenOsa runs %1 only on sing-box.").arg("Trojan"_L1));
        }
        return true;
    }

    bool Trojan::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "trojan"_L1) return false;
        Server::readSaved(object);
        trojanSettings().read(*this, object);
        Wire::ReadPart(object, u"tls"_s, tls);
        Wire::ReadPart(object, u"transport"_s, transport);
        Wire::ReadPart(object, u"multiplex"_s, multiplex);
        return true;
    }

    bool Trojan::readClash(const clash::Entry &entry) {
        if (entry.type != "trojan" || clash::ReportTlsWrapper(entry, "Trojan")) return false;
        Server::readClash(entry);
        password = QString::fromStdString(entry.password);
        network = Wire::NetworkFromClash(entry);
        tls.readClash(entry);
        tls.enabled = true;
        transport.readClash(entry);
        multiplex.readClash(entry);
        return true;
    }

    QString Trojan::link() const {
        Wire::LinkOut out(u"trojan"_s, *this);
        out.user(password);
        // Without the word "none" the link would be read back with TLS.
        if (tls.enabled) tls.writeLink(out.query());
        else out.add(u"security"_s, u"none"_s);
        if (!transport.type.isEmpty()) transport.writeLink(out.query(), tls.enabled);
        multiplex.writeLink(out.query());
        return out.text();
    }

    QJsonObject Trojan::saved() const {
        auto object = Wire::Typed(u"trojan"_s, Server::saved());
        trojanSettings().write(*this, object);
        Wire::WritePart(object, u"tls"_s, tls.saved());
        Wire::WritePart(object, u"transport"_s, transport.saved());
        Wire::WritePart(object, u"multiplex"_s, multiplex.saved());
        return object;
    }

    BuildResult Trojan::build() const {
        Wire::CoreObject core(u"trojan"_s, Server::build());
        trojanSettings().build(*this, core.fields());
        core.putStream(tls, transport);
        core.put(u"multiplex"_s, multiplex.build());
        return core.result();
    }

    QString Trojan::typeName() const {
        return u"Trojan"_s;
    }

    void Trojan::check(Validation::Issues &into) const {
        Server::check(into);
        trojanSettings().check(*this, into);
    }
} // namespace Configs
