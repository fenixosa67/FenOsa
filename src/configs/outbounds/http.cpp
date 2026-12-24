// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/http.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace Checks {
        QString HttpAuth(const QString &username, const QString &password) {
            const bool isLost = username.isEmpty() && !password.isEmpty();
            return isLost ? ValidationText::tr("Enter a user name too; without one the password is not sent.") : QString();
        }

        QString HttpVersion(int version, bool disableFallback, bool tls, bool pathOrHost) {
            if (!tls && version == 3) return ValidationText::tr("HTTP/3 needs TLS.");
            if (!tls && version == 2 && disableFallback) return ValidationText::tr("HTTP/2 without fallback needs TLS.");
            if (pathOrHost && version >= 2) return ValidationText::tr("A path or Host header works only with HTTP/1.1.");
            return {};
        }

        QString Http3Utls(bool utls) {
            return utls ? ValidationText::tr("uTLS is not used with HTTP/3.") : QString();
        }
    }

    namespace {
        const Wire::Table<http> &httpSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<http> table{
                Setting("username", &http::username).onlyInJson(),
                Setting("password", &http::password).onlyInJson(),
                Setting("path", &http::path),
                Setting("version", &http::version).onlyInJson().may(Rules::OneOf({u"0"_s, u"1"_s, u"2"_s, u"3"_s})),
                Setting("disable_version_fallback", &http::disable_version_fallback).onlyInJson(),
            };
            return table;
        }

        // In a link the headers are "name,value,name,value", with a comma of their own written as %2C.
        QString joinedHeaders(const QStringList &headers) {
            QStringList items;
            for (auto item : headers) items << item.replace(u'%', "%25"_L1).replace(u',', "%2C"_L1);
            return items.join(u',');
        }

        QStringList splitHeaders(const QString &joined) {
            QStringList headers;
            for (const auto &item : joined.split(u',')) headers << QUrl::fromPercentEncoding(item.toUtf8());
            if (headers.size() % 2 == 0) return headers;
            ParseDiag::Warn(u"headers"_s, ValidationText::tr("The headers must alternate names and values separated by commas, for example User-Agent,curl, so they were ignored."));
            return {};
        }
    }

    bool http::HasHostHeader() const {
        for (qsizetype name = 0; name + 1 < headers.size(); name += 2) {
            if (headers.at(name).compare("host"_L1, Qt::CaseInsensitive) == 0) return true;
        }
        return false;
    }

    bool http::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        std::tie(username, password) = from.login();
        // Providers that hand out a bare token expect it in both places.
        if (username.isEmpty()) username = password;
        httpSettings().read(*this, from);
        // Not decoded yet: the commas inside a header are still marked.
        if (const auto joined = from.query().queryItemValue(u"headers"_s); !joined.isEmpty()) headers = splitHeaders(joined);
        if (from.scheme() == "https"_L1 || from.text(u"security"_s) == "tls"_L1) {
            tls.readLink(from);
            tls.enabled = true;
        }
        if (server_port == 0) server_port = tls.enabled ? 443 : 80;
        return true;
    }

    bool http::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "http"_L1) return false;
        Server::readSaved(object);
        httpSettings().read(*this, object);
        if (const auto pairs = object.value("headers"_L1); pairs.isObject()) headers = jsonObjectToQStringList(pairs.toObject());
        Wire::ReadPart(object, u"tls"_s, tls);
        return true;
    }

    bool http::readClash(const clash::Entry &entry) {
        if (entry.type != "http") return false;
        Server::readClash(entry);
        username = QString::fromStdString(entry.username);
        password = QString::fromStdString(entry.password);
        for (const auto &[name, value] : entry.headers) headers << QString::fromStdString(name) << QString::fromStdString(value);
        tls.readClash(entry, entry.tls);
        return true;
    }

    QString http::link() const {
        Wire::LinkOut out(tls.enabled ? u"https"_s : u"http"_s, *this);
        out.user(username, password);
        httpSettings().write(*this, out.query());
        // Marked by joinedHeaders already.
        if (!headers.isEmpty()) out.query().addQueryItem(u"headers"_s, joinedHeaders(headers));
        tls.writeLink(out.query());
        return out.text();
    }

    QJsonObject http::saved() const {
        auto object = Wire::Typed(u"http"_s, Server::saved());
        httpSettings().write(*this, object);
        Wire::WritePart(object, u"headers"_s, qStringListToJsonObject(headers));
        Wire::WritePart(object, u"tls"_s, tls.saved());
        return object;
    }

    BuildResult http::build() const {
        Wire::CoreObject core(u"http"_s, Server::build());
        httpSettings().build(*this, core.fields());
        core.put(u"headers"_s, {qStringListToJsonObject(headers), {}});
        auto security = tls.build();
        // The core refuses to connect by HTTP/3 with either of them.
        if (version == 3) {
            security.object.remove("utls"_L1);
            security.object.remove("reality"_L1);
        }
        core.put(u"tls"_s, security);
        return core.result();
    }

    QString http::typeName() const {
        return u"HTTP"_s;
    }

    void http::check(Validation::Issues &into) const {
        using Validation::Severity;
        const auto report = [&into](Severity severity, const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({severity, field, message, value});
        };
        Server::check(into);
        report(Severity::Warning, u"password"_s, Checks::HttpAuth(username, password));
        httpSettings().check(*this, into);
        const bool isHttp1Only = !path.isEmpty() || HasHostHeader();
        report(Severity::Error, u"version"_s, Checks::HttpVersion(version, disable_version_fallback, tls.enabled, isHttp1Only), QString::number(version));
        const auto &print = tls.utls.fingerprint;
        report(Severity::Warning, u"tls.utls.fingerprint"_s, Checks::Http3Utls(version == 3 && tls.utls.enabled && !print.isEmpty()), print);
    }
} // namespace Configs
