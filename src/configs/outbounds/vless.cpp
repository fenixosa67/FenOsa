// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/vless.h"

#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        constexpr auto kXrayVision = "xtls-rprx-vision-udp443"_L1;

        // The core knows a flow in one spelling only and has no word for none.
        QString usualFlow(const QString &text) {
            const auto flow = text.trimmed().toLower();
            return flow == "none"_L1 ? QString() : flow;
        }

        const Wire::Table<vless> &vlessSettings() {
            static const Wire::Table<vless> table{Wire::Setting("flow", &vless::flow).tidied(&usualFlow)};
            return table;
        }
    }

    // Nothing gets through with a flow that does not fit. The one of Xray stays, so that the user sees what is wrong.
    void vless::dropUselessFlow() {
        if (flow != kXrayVision && !AcceptOptional(u"flow"_s, flowProblem(), flow)) flow.clear();
    }

    bool vless::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        const bool isWhole = V2RayServer::readLink(from);
        vlessSettings().read(*this, from);
        if (const auto encoding = from.text(u"packetEncoding"_s); !encoding.isEmpty()) takePacketEncoding(encoding);
        dropUselessFlow();
        return isWhole;
    }

    bool vless::readSaved(const QJsonObject &object) {
        if (!V2RayServer::readSaved(object)) return false;
        vlessSettings().read(*this, object);
        if (ParseDiag::Active()) dropUselessFlow();
        return true;
    }

    bool vless::readClash(const clash::Entry &entry) {
        if (!V2RayServer::readClash(entry)) return false;
        flow = usualFlow(QString::fromStdString(entry.flow));
        // Clash uses XUDP for everything else, "none" too.
        const auto encoding = QString::fromStdString(entry.packet_encoding).trimmed();
        const bool isPacketAddr = encoding == "packetaddr"_L1 || encoding == "packet"_L1 || (entry.packet_addr && !entry.xudp);
        packet_encoding = isPacketAddr ? u"packetaddr"_s : u"xudp"_s;
        dropUselessFlow();
        return true;
    }

    QString vless::link() const {
        Wire::LinkOut out(u"vless"_s, *this);
        out.user(uuid);
        out.query().addQueryItem(u"encryption"_s, u"none"_s);
        vlessSettings().write(*this, out.query());
        tls.writeLink(out.query());
        transport.writeLink(out.query(), tls.enabled);
        multiplex.writeLink(out.query());
        out.query().addQueryItem(u"packetEncoding"_s, packetEncodingInLinks());
        return out.text();
    }

    QJsonObject vless::saved() const {
        auto object = V2RayServer::saved();
        vlessSettings().write(*this, object);
        return object;
    }

    BuildResult vless::build() const {
        auto result = V2RayServer::build();
        if (result.error.isEmpty()) vlessSettings().build(*this, result.object);
        return result;
    }

    QString vless::typeName() const {
        return u"VLESS"_s;
    }

    QString vless::flowProblem() const {
        if (flow == kXrayVision) return ValidationText::tr("sing-box does not support xtls-rprx-vision-udp443; use xtls-rprx-vision, or the Xray VLESS type.");
        if (const auto problem = Validation::OneOf(flow, {u"xtls-rprx-vision"_s}); !problem.isEmpty()) return problem;
        const bool isTlsOverTcp = tls.enabled && (transport.type.isEmpty() || transport.type == "tcp"_L1);
        if (flow.isEmpty() || isTlsOverTcp) return {};
        return ValidationText::tr("XTLS Vision works only with TLS or REALITY directly over TCP: turn on TLS and set the network to tcp, or clear the flow.");
    }

    void vless::check(Validation::Issues &into) const {
        V2RayServer::check(into);
        if (const auto problem = flowProblem(); !problem.isEmpty()) into.append({Validation::Severity::Error, u"flow"_s, problem, flow});
    }
} // namespace Configs
