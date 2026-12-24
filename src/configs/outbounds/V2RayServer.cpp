// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/V2RayServer.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const QStringList packetEncodings{QString(), u"packetaddr"_s, u"xudp"_s};

        const Wire::Table<V2RayServer> &v2raySettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<V2RayServer> table{
                Setting("uuid", &V2RayServer::uuid).must(Rules::Required()).secret(),
                Setting("network", &V2RayServer::network).taken(&Wire::NetworkFromJson).must(Rules::OneOf(outboundNetworks)),
            };
            return table;
        }
    }

    void V2RayServer::takePacketEncoding(const QString &text) {
        packet_encoding = text.trimmed();
        // This is how the program's own links write that there is none.
        if (packet_encoding == "none"_L1) packet_encoding.clear();
        if (packetEncodings.contains(packet_encoding)) return;
        ParseDiag::Warn(u"packet_encoding"_s, ValidationText::tr("Unknown packet encoding, so none was used. Use packetaddr or xudp."), packet_encoding);
        packet_encoding.clear();
    }

    QString V2RayServer::packetEncodingInLinks() const {
        return packet_encoding.isEmpty() ? u"none"_s : queryText(packet_encoding);
    }

    bool V2RayServer::readLink(const Wire::LinkIn &from) {
        Server::readLink(from);
        if (server_port == 0) server_port = 443;
        uuid = from.url().userName();
        transport.readLink(from);
        tls.readLink(from);
        multiplex.readLink(from);
        return !uuid.isEmpty() && !server.isEmpty();
    }

    bool V2RayServer::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != typeName().toLower()) return false;
        Server::readSaved(object);
        v2raySettings().read(*this, object);
        if (object.contains("packet_encoding"_L1)) packet_encoding = object.value("packet_encoding"_L1).toString();
        if (ParseDiag::Active()) takePacketEncoding(packet_encoding);
        Wire::ReadPart(object, u"tls"_s, tls);
        Wire::ReadPart(object, u"transport"_s, transport);
        Wire::ReadPart(object, u"multiplex"_s, multiplex);
        return true;
    }

    bool V2RayServer::readClash(const clash::Entry &entry) {
        const auto name = typeName();
        if (QString::fromStdString(entry.type) != name.toLower() || clash::ReportTlsWrapper(entry, qPrintable(name))) return false;
        Server::readClash(entry);
        uuid = QString::fromStdString(entry.uuid);
        network = Wire::NetworkFromClash(entry);
        tls.readClash(entry, entry.tls);
        transport.readClash(entry);
        multiplex.readClash(entry);
        return true;
    }

    QJsonObject V2RayServer::saved() const {
        auto object = Wire::Typed(typeName().toLower(), Server::saved());
        v2raySettings().write(*this, object);
        // Also when it is empty, which is not the default.
        object.insert("packet_encoding"_L1, packet_encoding);
        Wire::WritePart(object, u"tls"_s, tls.saved());
        Wire::WritePart(object, u"transport"_s, transport.saved());
        Wire::WritePart(object, u"multiplex"_s, multiplex.saved());
        return object;
    }

    BuildResult V2RayServer::build() const {
        Wire::CoreObject core(typeName().toLower(), Server::build());
        v2raySettings().build(*this, core.fields());
        core.fields().insert("packet_encoding"_L1, packet_encoding);
        core.putStream(tls, transport);
        core.put(u"multiplex"_s, multiplex.build());
        return core.result();
    }

    void V2RayServer::check(Validation::Issues &into) const {
        Server::check(into);
        v2raySettings().check(*this, into);
        if (const auto problem = Validation::OneOf(packet_encoding, packetEncodings); !problem.isEmpty()) {
            into.append({Validation::Severity::Error, u"packet_encoding"_s, problem, packet_encoding});
        }
    }
} // namespace Configs
