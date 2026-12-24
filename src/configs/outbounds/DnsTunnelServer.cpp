// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/DnsTunnelServer.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    bool DnsTunnelServer::readSaved(const QJsonObject &object) {
        if (!Server::readSaved(object)) return false;
        // The core refuses an address here.
        server.clear();
        server_port = 0;
        if (!object.contains("resolver_list"_L1)) return true;
        if (ParseDiag::Active()) {
            ParseDiag::Warn(u"resolver_list"_s, ValidationText::tr("The resolver IP list belongs to another installation, so it was not imported."));
        } else {
            resolvers.ipListId = object.value("resolver_list"_L1).toInt(-1);
        }
        return true;
    }

    QJsonObject DnsTunnelServer::saved() const {
        auto object = Server::saved();
        if (!resolvers.lines.isEmpty()) object.insert("resolvers"_L1, QJsonArray::fromStringList(resolvers.lines));
        if (resolvers.ipListId >= 0) object.insert("resolver_list"_L1, resolvers.ipListId);
        return object;
    }

    void DnsTunnelServer::takeResolvers(QStringList lines, ResolverFlavor flavor) {
        lines.removeAll(QString());
        resolvers.lines = ImportResolverLines(lines, flavor, u"resolvers"_s);
    }

    ResolverBuild DnsTunnelServer::builtResolvers(ResolverFlavor flavor) const {
        return BuildResolvers(resolvers, flavor, "[%1] %2"_L1.arg(typeName(), shownName()));
    }

    void DnsTunnelServer::checkResolvers(Validation::Issues &into, const Validation::Rule &line) const {
        for (const auto &text : resolvers.lines) {
            const auto message = line(text);
            if (message.isEmpty()) continue;
            into.append({Validation::Severity::Error, u"resolvers"_s, message, text.trimmed()});
            return;
        }
    }

    std::optional<DnstLink> DnsTunnelServer::openDnst(const QString &link) {
        DnstLink opened;
        QString problem;
        if (DecodeDnstLink(link, opened, &problem)) return opened;
        ParseDiag::Error(u"link"_s, problem);
        return {};
    }

    bool DnsTunnelServer::isTooLong(const QString &link) {
        constexpr qsizetype most = 64 * 1024;
        if (link.size() <= most) return false;
        ParseDiag::Error(u"link"_s, ValidationText::tr("The link is too long."));
        return true;
    }
} // namespace Configs
