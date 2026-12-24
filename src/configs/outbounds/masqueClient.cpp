// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/masqueClient.h"

#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>

#include "include/base/Json.h"
#include "include/base/Text.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/MasqueTunnel.h"
#include "include/configs/outbounds/http.h"
#include "include/configs/outbounds/naive.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const Wire::Table<masqueClient> &masqueClientSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<masqueClient> table{
                Setting("username", &masqueClient::username),
                Setting("password", &masqueClient::password),
                Setting("protocol", &masqueClient::protocol).trimmed().must(Rules::HttpToken()),
                Setting("path", &masqueClient::path).trimmed().must(&Checks::MasqueClientPath),
                Setting("version", &masqueClient::version).may(Rules::OneOf({u"0"_s, u"1"_s, u"2"_s, u"3"_s})),
                Setting("disable_version_fallback", &masqueClient::disable_version_fallback),
                Setting("http2_connect_mode", &masqueClient::http2_connect_mode).trimmed().may(Rules::OneOf({u"extended"_s, u"plain"_s})),
                Setting("address", &masqueClient::address),
                Setting("mtu", &masqueClient::mtu).must(&Checks::MasqueClientMtu),
            };
            return table;
        }

        // The core takes a text or a list of them.
        QString masqueHeaderValue(const QJsonValue &value) {
            if (!value.isArray()) return value.toString();
            QStringList items;
            for (const auto &item : value.toArray()) {
                if (item.isString()) items << item.toString();
            }
            return items.join(", "_L1);
        }

        // What follows "Basic" in the header of a sign-in. Nothing: it is another kind of sign-in.
        std::optional<QString> basicSignIn(const QString &header) {
            static const QRegularExpression form(u"^Basic (.*)$"_s, QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
            const auto found = form.match(header.trimmed());
            return found.hasMatch() ? std::optional(found.captured(1).trimmed()) : std::nullopt;
        }

        // "name:password" in base64.
        std::optional<QPair<QString, QString>> basicLogin(const QString &header) {
            const auto packed = basicSignIn(header);
            if (!packed) return {};
            const auto bytes = DecodeB64IfValid(*packed);
            const auto pair = QString::fromUtf8(bytes);
            const auto colon = pair.indexOf(u':');
            // Bytes that are no text would come back as others.
            if (colon < 0 || pair.toUtf8() != bytes) return {};
            return QPair(pair.first(colon), pair.sliced(colon + 1));
        }

        QString masqueTlsNote() {
            return ValidationText::tr("FenOsa connects to MASQUE servers only over TLS, so TLS was turned on.");
        }

        // Settings of the core that a profile has no place for.
        void reportUnknownSettings(const QJsonObject &object) {
            QStringList unknown;
            for (const auto &key : {u"system"_s, u"name"_s, u"advertise_routes"_s, u"on_demand"_s}) {
                const auto value = object.value(key);
                if (value.toBool() || !value.toString().isEmpty() || !value.toArray().isEmpty()) unknown << key;
            }
            const auto names = unknown.join(", "_L1);
            if (!unknown.isEmpty()) ParseDiag::Warn(names, ValidationText::tr("FenOsa cannot store these settings, so they were ignored: %1.").arg(names));
        }

        // The names of all settings that point to a file.
        QStringList fileSettings(const QJsonObject &object, const QString &part) {
            QStringList names;
            for (auto item = object.begin(); item != object.end(); ++item) {
                if (item.key().endsWith("_path"_L1) && !item->toString().trimmed().isEmpty()) names << part + item.key();
            }
            return names;
        }

        bool isSimplePlaceholder(QStringView content) {
            if (content.isEmpty() || u"+#./;"_s.contains(content.front())) return false;
            if (content.front() == u'?' || content.front() == u'&') content = content.sliced(1);
            const auto names = content.split(u',');
            return std::ranges::none_of(names, [](QStringView name) { return name.isEmpty() || name.contains(u':') || name.contains(u'*'); });
        }
    }

    namespace Checks {
        QString MasqueClientPath(const QString &text) {
            const auto path = text.trimmed();
            if (path.isEmpty()) return {};
            if (!path.startsWith(u'/')) return ValidationText::tr("Must start with /, as in /.well-known/masque/ip/{target}/{ipproto}/.");
            if (std::ranges::any_of(path, [](QChar c) { return c <= u' ' || c > u'~'; })) return ValidationText::tr("Use printable ASCII characters without spaces.");
            static const QRegularExpression placeholder(u"\\{([^}]*)(\\}?)"_s);
            for (const auto &found : placeholder.globalMatch(path)) {
                const bool isClosed = !found.capturedView(2).isEmpty();
                if (isClosed && isSimplePlaceholder(found.capturedView(1))) continue;
                return ValidationText::tr("Unsupported template expression %1; use simple ones such as {target}.").arg(found.captured(0));
            }
            return {};
        }

        QString MasqueClientMtu(const QString &text) {
            const auto size = Validation::ToInt(text.trimmed()).value_or(text.trimmed().isEmpty() ? 0 : -1);
            if (size == 0 || (size >= 1280 && size <= 65535)) return {};
            return ValidationText::tr("Must be from 1280 (the minimum for IPv6) to 65535.");
        }
    }

    void masqueClient::readLinkHeaders(const Wire::LinkIn &link) {
        const auto given = MasqueLinkHeaders(link.query());
        if (!given && link.has(u"headers"_s)) ParseDiag::Warn(u"headers"_s, ValidationText::tr("The headers value must be a JSON object, so it was ignored."));
        const auto object = given.value_or(QJsonObject());
        headers.clear();
        for (auto header = object.begin(); header != object.end(); ++header) {
            const auto value = masqueHeaderValue(*header);
            const auto login = username.isEmpty() && IsAuthorizationHeader(header.key()) ? basicLogin(value) : std::nullopt;
            if (login) std::tie(username, password) = *login;
            else headers << header.key() << value;
        }
    }

    // The link names the versions of HTTP the way TLS does.
    void masqueClient::readLinkVersion(const Wire::LinkIn &link) {
        const auto text = link.text(u"alpn"_s).trimmed();
        QStringList names;
        for (const auto &name : text.toLower().split(u',', Qt::SkipEmptyParts)) names << name.trimmed();
        if (names.isEmpty() || names.contains("h3"_L1)) return;
        if (names.contains("h2"_L1)) version = 2;
        else if (names.contains("http/1.1"_L1)) version = 1;
        else ParseDiag::Warn(u"alpn"_s, ValidationText::tr("Unknown ALPN, so HTTP/3 with fallback to HTTP/2 is used."), text);
        disable_version_fallback = version != 0;
    }

    void masqueClient::readLinkTls(const Wire::LinkIn &link) {
        tls.readLink(link);
        tls.enabled = true;
        // Read as the version.
        tls.alpn.clear();
        const auto security = link.text(u"security"_s).trimmed().toLower();
        if (security == "none"_L1 || security == "false"_L1 || security == "0"_L1) ParseDiag::Warn(u"security"_s, masqueTlsNote(), security);
        if (!tls.isReality()) return;
        tls.reality = {};
        ParseDiag::Warn(u"pbk"_s, ValidationText::tr("MASQUE does not run over REALITY, so its settings were ignored."));
    }

    bool masqueClient::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        if (server_port == 0) server_port = 443;
        readLinkHeaders(from);
        readLinkVersion(from);
        readLinkTls(from);
        path = from.text(u"path"_s).trimmed();
        const bool isPossible = ReportXrayOnlyLinkKeys(from.query(), UsesQuic() ? XrayOnlyLinkLayer::Quic : XrayOnlyLinkLayer::Tcp);
        return isPossible && !server.isEmpty();
    }

    bool masqueClient::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "masque-client"_L1) return false;
        Server::readSaved(object);
        masqueClientSettings().read(*this, object);
        address = MasqueAddresses(address);
        const auto given = object.value("headers"_L1).toObject();
        headers.clear();
        for (auto header = given.begin(); header != given.end(); ++header) headers << header.key() << masqueHeaderValue(*header);
        capsule_include_context_id = object.value("capsule_include_context_id"_L1).toBool(true);
        Wire::ReadPart(object, u"tls"_s, tls);
        if (!object.value("tls"_L1)["enabled"_L1].toBool()) ParseDiag::Warn(u"tls"_s, masqueTlsNote());
        tls.enabled = true;
        quic.readSaved(object);
        if (ParseDiag::Active()) {
            reportUnknownSettings(object);
            dropFiles(object);
        }
        return true;
    }

    // A core with the rights of an administrator would read any file that a stranger's profile points it to.
    void masqueClient::dropFiles(const QJsonObject &object) {
        const auto security = object.value("tls"_L1).toObject();
        const auto names = fileSettings(object, {}) + fileSettings(security, u"tls."_s) + fileSettings(security.value("ech"_L1).toObject(), u"tls.ech."_s);
        if (names.isEmpty()) return;
        for (auto *path : {&tls.certificate_path, &tls.client_certificate_path, &tls.client_key_path, &tls.ech.config_path}) path->clear();
        ParseDiag::Warn(names.join(", "_L1), ValidationText::tr("File paths are not imported; paste the certificate or key into the profile instead."));
    }

    QString masqueClient::link() const {
        QJsonObject request;
        for (qsizetype i = 0; i + 1 < headers.size(); i += 2) {
            if (username.isEmpty() || !IsAuthorizationHeader(headers.at(i))) request.insert(headers.at(i), headers.at(i + 1));
        }
        if (!username.isEmpty()) {
            const auto login = (username + u':' + password).toUtf8().toBase64();
            request.insert("Authorization"_L1, "Basic "_L1 + QLatin1StringView(login));
        }

        Wire::LinkOut out(u"masque"_s, *this);
        if (server_port <= 0) out.url().setPort(443);
        out.add(u"type"_s, u"masque"_s);
        out.add(u"security"_s, u"tls"_s);
        out.add(u"alpn"_s, version == 2 ? u"h2"_s : version == 1 ? u"http/1.1"_s : u"h3"_s);
        out.add(u"sni"_s, tls.server_name);
        if (tls.utls.enabled) out.add(u"fp"_s, tls.utls.fingerprint);
        if (tls.insecure) out.add(u"allowInsecure"_s, u"1"_s);
        // 3x-ui takes a plain plus for a space.
        const auto exactly = [&out](const QString &key, const QString &value) { out.query().addQueryItem(key, queryLiteral(value)); };
        if (!path.isEmpty()) exactly(u"path"_s, path);
        if (!request.isEmpty()) exactly(u"headers"_s, QJsonObject2QString(request, true));
        return out.text();
    }

    void masqueClient::writeExtras(QJsonObject &into) const {
        Wire::WritePart(into, u"headers"_s, qStringListToJsonObject(headers));
        if (!capsule_include_context_id) into.insert("capsule_include_context_id"_L1, false);
    }

    QJsonObject masqueClient::saved() const {
        auto object = Wire::Typed(u"masque-client"_s, Server::saved());
        masqueClientSettings().write(*this, object);
        writeExtras(object);
        Wire::WritePart(object, u"tls"_s, tls.saved());
        mergeJsonObjects(object, quic.saved());
        return object;
    }

    QJsonObject masqueClient::identity() const {
        // Many users may share one server.
        auto object = Server::identity();
        if (!username.isEmpty()) object.insert("username"_L1, username);
        return object;
    }

    BuildResult masqueClient::build() const {
        Wire::CoreObject core(u"masque-client"_s, Server::build());
        if (!name.isEmpty()) core.fields().insert("tag"_L1, name);
        masqueClientSettings().build(*this, core.fields());
        writeExtras(core.fields());

        auto security = MasqueTls(tls);
        // HTTP/3 has a TLS of its own, with which every connection would fail.
        if (UsesQuic()) security.remove("utls"_L1);
        core.put(u"tls"_s, {security, {}});

        // The core refuses what the chosen version does not know: of these settings HTTP/2 has some, and HTTP/1.1 none.
        if (version == 1) return core.result();
        auto [carrier, error] = quic.build();
        if (version == 2) {
            carrier.remove("initial_packet_size"_L1);
            carrier.remove("disable_path_mtu_discovery"_L1);
        }
        core.merge({carrier, error});
        return core.result();
    }

    void masqueClient::check(Validation::Issues &into) const {
        using Validation::Severity;
        Server::check(into);
        masqueClientSettings().check(*this, into);
        const auto report = [&into](Severity severity, const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({severity, field, message, value});
        };
        report(Severity::Warning, u"password"_s, Checks::HttpAuth(username, password));
        report(Severity::Error, u"headers"_s, Checks::HeaderNames(headers));
        report(Severity::Error, u"address"_s, Validation::EachItem(address.join(u','), Validation::Split::Comma, Validation::Rules::Cidr()));
        const bool isUtls = tls.utls.enabled && !tls.utls.fingerprint.isEmpty();
        report(Severity::Warning, u"tls.utls.fingerprint"_s, Checks::Http3Utls(UsesQuic() && isUtls), tls.utls.fingerprint);
    }

    void masqueClient::keepName(const QString &name) {
        Server::keepName(name);
        for (qsizetype i = 0; i < headers.size(); i += 2) {
            if (headers.at(i).compare("host"_L1, Qt::CaseInsensitive) == 0) return;
        }
        const bool isUsualPort = server_port <= 0 || server_port == 443;
        headers << u"Host"_s << (isUsualPort ? name : name + u':' + QString::number(server_port));
    }

    ServerTraits masqueClient::traits() const {
        return {.isEndpoint = true, .isAlwaysTls = true, .dialsTcp = !UsesQuic() || !disable_version_fallback};
    }

    QString masqueClient::typeName() const {
        return u"MASQUE IP"_s;
    }

    SecurityInfo masqueClient::security() const {
        return SecurityOf(activeTls(), {});
    }
} // namespace Configs

namespace Configs {
    bool MasqueLinkIsGeneric(const QString &link) {
        // By hand: the key of WARP in front of the address may be more than QUrl can read.
        static const QRegularExpression afterAddress(QStringLiteral("^[^?#]*\\?([^#]*)"));
        const auto headers = MasqueLinkHeaders(QUrlQuery(afterAddress.match(link).captured(1))).value_or(QJsonObject());
        for (auto header = headers.begin(); header != headers.end(); ++header) {
            if (IsAuthorizationHeader(header.key()) && basicSignIn(masqueHeaderValue(*header))) return true;
        }
        return false;
    }
} // namespace Configs
