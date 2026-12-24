// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/AppLinks.h"

#include "include/base/Compatibility.h"
#include "include/base/Text.h"
#include "include/configs/common/Protocols.h"
#include "include/subscription/DocumentText.h"

#include <QCoreApplication>
#include <QUrl>

#include <algorithm>
#include <optional>

namespace {
    bool isAsciiLetter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    bool isSchemeCharacter(char c) {
        return isAsciiLetter(c) || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
    }

    QString percentDecoded(const QString &text) {
        return QUrl::fromPercentEncoding(text.toUtf8());
    }

    bool beginsWith(const QString &text, const char *beginning) {
        return text.startsWith(QLatin1String(beginning), Qt::CaseInsensitive);
    }

    bool isHttp(const QString &text) {
        return beginsWith(text, "http://") || beginsWith(text, "https://");
    }

    // An app link in its parts: scheme://command/rest#name or scheme://command?query#name.
    struct AppLinkParts {
        QString scheme;
        QString command;
        // With the '/' or '?' it begins with.
        QString rest;
        QString fragment;

        // The parameters, when there is nothing before them.
        [[nodiscard]] std::optional<QString> query() const {
            if (rest.startsWith(u'?')) return rest.mid(1);
            if (rest.startsWith(QLatin1String("/?"))) return rest.mid(2);
            return std::nullopt;
        }

        [[nodiscard]] QString path() const { return rest.startsWith(u'/') ? rest.mid(1) : QString(); }
    };

    std::optional<AppLinkParts> partsOf(const QString &link) {
        const auto separator = link.indexOf(QLatin1String("://"));
        if (separator <= 0 || link.contains(u'\n')) return std::nullopt;
        AppLinkParts parts;
        parts.scheme = link.left(separator).toLower();
        const auto address = link.mid(separator + 3);
        const auto hash = address.indexOf(u'#');
        if (hash >= 0) parts.fragment = percentDecoded(address.mid(hash + 1)).trimmed();
        const auto target = hash >= 0 ? address.left(hash) : address;
        const auto end = std::find_if(target.begin(), target.end(), [](QChar c) { return c == u'/' || c == u'?'; });
        const auto length = static_cast<qsizetype>(end - target.begin());
        parts.command = target.left(length).toLower();
        parts.rest = target.mid(length);
        return parts;
    }

    struct Target {
        QString url;
        QString name;
    };

    QString nameAmong(const QString &parameters) {
        for (const auto &parameter : parameters.split(u'&')) {
            if (!beginsWith(parameter, "name=")) continue;
            if (const auto name = percentDecoded(parameter.mid(5)).trimmed(); !name.isEmpty()) return name;
        }
        return {};
    }

    // Pages write the address in three ways: percent-encoded; as it is, at the end of the link, with its own '&'s; or as it is
    // with "&name=…" after it. An address with a '?' before the first '&' is taken to own everything that follows.
    Target targetIn(const QString &query) {
        auto at = beginsWith(query, "url=") ? 0 : query.indexOf(QLatin1String("&url="), 0, Qt::CaseInsensitive);
        if (at < 0) return {};
        if (at > 0) ++at;
        const auto before = query.left(at);
        const auto value = query.mid(at + 4);
        const auto cut = value.indexOf(u'&');
        const auto question = value.indexOf(u'?');
        const bool plain = isHttp(value);
        const bool ownsTheRest = plain && question >= 0 && question < cut;

        Target target;
        target.name = nameAmong(before);
        if (cut >= 0 && !ownsTheRest && target.name.isEmpty()) target.name = nameAmong(value.mid(cut + 1));
        const auto address = cut < 0 || ownsTheRest ? value : value.left(cut);
        target.url = plain ? address : percentDecoded(address);
        return target;
    }

    // fenosa://addsub/<address>, or the address in Base64 with the name behind '#'.
    Target ownTarget(const QString &payload) {
        if (beginsWith(payload, "http")) return {payload, {}};
        const auto encoded = percentDecoded(payload.section(u'?', 0, 0));
        auto decoded = DecodeB64IfValid(encoded);
        if (decoded.isEmpty()) decoded = DecodeB64IfValid(encoded, QByteArray::Base64UrlEncoding);
        const QUrl url(QString::fromUtf8(decoded).trimmed());
        return {url.toString(QUrl::RemoveFragment), url.fragment()};
    }

    // "crypt", "crypt3" and the like: only the app itself holds the key.
    bool isEncrypted(const QString &command) {
        return command.startsWith(QLatin1String("crypt"))
               && std::all_of(command.begin() + 5, command.end(), [](QChar c) { return c.isDigit(); });
    }

    // Nothing when the command does not add a subscription.
    std::optional<Target> targetOf(const AppLinkParts &link) {
        if (Fenosa::Compat::isLinkScheme(link.scheme)) {
            if (link.command != QLatin1String("addsub")) return std::nullopt;
            return ownTarget(link.path());
        }
        const auto query = link.query();
        if (link.command == QLatin1String("add") || link.command == QLatin1String("import")) {
            return query ? targetIn(*query) : Target{link.path(), {}};
        }
        if (link.command == QLatin1String("install-config") || link.command == QLatin1String("import-remote-profile")
            || link.command == QLatin1String("subscription")) {
            return query ? targetIn(*query) : Target{};
        }
        return std::nullopt;
    }

    QString usableAddress(QString address) {
        if (beginsWith(address, "http%3a") || beginsWith(address, "https%3a")) address = percentDecoded(address);
        address = address.trimmed();
        const QUrl url(address);
        const auto scheme = url.scheme().toLower();
        const bool web = scheme == QLatin1String("http") || scheme == QLatin1String("https");
        return web && url.isValid() && !url.host().isEmpty() ? address : QString();
    }

    bool isServerLink(const QString &link) {
        const auto utf8 = link.toUtf8();
        return Configs::Protocols::ForLink(Subscription::Text::bytes(utf8)) != nullptr;
    }
}

namespace Subscription {
    std::string_view SchemeOf(std::string_view line) {
        const auto scheme = line.substr(0, line.find("://"));
        if (scheme.empty() || scheme.size() == line.size() || !isAsciiLetter(scheme.front())) return {};
        return std::all_of(scheme.begin(), scheme.end(), isSchemeCharacter) ? scheme : std::string_view();
    }

    bool IsRoutingLink(std::string_view line) {
        const auto scheme = SchemeOf(line);
        return !scheme.empty() && Text::startsWith(line.substr(scheme.size()), "://routing/");
    }

    AppLink OpenAppLink(const QString &text) {
        const auto link = text.trimmed();
        const auto parts = partsOf(link);
        if (!parts || parts->scheme == QLatin1String("http") || parts->scheme == QLatin1String("https")) return {};
        // A server may be called "add" or "import" as well.
        if (isServerLink(link)) return {};

        AppLink opened;
        if (!Fenosa::Compat::isLinkScheme(parts->scheme) && isEncrypted(parts->command)) {
            opened.refusal = QCoreApplication::translate("Validation", "This %1:// link is encrypted for that app, so FenOsa cannot read it. Ask your provider for the plain subscription URL.").arg(parts->scheme);
            return opened;
        }
        const auto target = targetOf(*parts);
        if (!target) return {};
        opened.url = usableAddress(target->url);
        if (opened.url.isEmpty()) {
            opened.refusal = QCoreApplication::translate("Validation", "This %1:// link carries no http or https subscription URL.").arg(parts->scheme);
            return opened;
        }
        opened.name = target->name.isEmpty() ? parts->fragment : target->name;
        return opened;
    }
}
