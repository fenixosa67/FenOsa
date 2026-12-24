// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/Labels.h"

#include "include/configs/parts/Server.h"
#include "include/configs/common/utils.h"

#include <QCoreApplication>
#include <QUrl>

namespace {
    struct EntryTexts {
        const char *named;
        const char *numbered;
    };

    // In the order of EntryKind.
    constexpr EntryTexts entryTexts[] = {
        {QT_TRANSLATE_NOOP("Validation", "sing-box outbound \"%1\""), QT_TRANSLATE_NOOP("Validation", "sing-box outbound #%1")},
        {QT_TRANSLATE_NOOP("Validation", "sing-box endpoint \"%1\""), QT_TRANSLATE_NOOP("Validation", "sing-box endpoint #%1")},
        {QT_TRANSLATE_NOOP("Validation", "Xray outbound \"%1\""), QT_TRANSLATE_NOOP("Validation", "Xray outbound #%1")},
        {QT_TRANSLATE_NOOP("Validation", "Xray config \"%1\""), QT_TRANSLATE_NOOP("Validation", "Xray config #%1")},
        {QT_TRANSLATE_NOOP("Validation", "Clash proxy \"%1\""), QT_TRANSLATE_NOOP("Validation", "Clash proxy #%1")},
    };

    struct LinkFacts {
        QString host;
        int port = 0;
        QString name;
    };

    LinkFacts factsOf(const QString &link, const Configs::Server *server) {
        LinkFacts facts;
        if (server != nullptr) facts = {server->server.trimmed(), server->server_port, server->name};
        const bool nameless = facts.name.trimmed().isEmpty();
        if (!facts.host.isEmpty() && !nameless) return facts;

        const QUrl url(Configs::StrictLinkAuthority(link));
        // A Base64 body also looks like a host. Only a port tells an address from it.
        if (facts.host.isEmpty() && url.port() > 0 && !url.host().isEmpty()) {
            facts.host = url.host();
            facts.port = url.port();
        }
        if (nameless) facts.name = url.fragment(QUrl::FullyDecoded);
        return facts;
    }
}

namespace Subscription::Reading {
    QString ShortName(const QString &name) {
        constexpr qsizetype longest = 64;
        auto shown = name.trimmed();
        if (shown.size() > longest) shown = shown.left(longest) + u'…';
        return shown;
    }

    QString EntryLabel(EntryKind kind, const QString &name, int number) {
        const auto &texts = entryTexts[static_cast<int>(kind)];
        const auto shown = ShortName(name);
        if (shown.isEmpty()) return QCoreApplication::translate("Validation", texts.numbered).arg(number);
        return QCoreApplication::translate("Validation", texts.named).arg(shown);
    }

    QString LinkLabel(const QString &link, const Configs::Server *server) {
        QString label;
        if (const auto separator = link.indexOf(QLatin1String("://")); separator > 0) label = link.left(separator).toLower() + QLatin1String("://");
        const auto facts = factsOf(link, server);
        if (!facts.host.isEmpty()) {
            const bool isIpv6 = facts.host.contains(u':');
            label += isIpv6 ? u'[' + facts.host + u']' : facts.host;
            if (facts.port > 0) label += u':' + QString::number(facts.port);
        }
        if (const auto name = ShortName(facts.name); !name.isEmpty()) label += QLatin1String(" #") + name;
        return label;
    }

    QString FileLabel(const QString &kind, const QString &name) {
        const auto shown = ShortName(name);
        return shown.isEmpty() ? kind : QStringLiteral("%1 \"%2\"").arg(kind, shown);
    }

    QString AsText(std::string_view bytes) {
        return QString::fromUtf8(bytes.data(), static_cast<qsizetype>(bytes.size())).trimmed();
    }
}
