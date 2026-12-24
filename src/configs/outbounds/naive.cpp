// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/naive.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace Checks {
        QString HeaderNames(const QStringList &headers) {
            for (qsizetype i = 0; i + 1 < headers.size(); i += 2) {
                const auto message = Validation::HttpToken(headers.at(i), Validation::Empty::Required);
                if (!message.isEmpty()) return ValidationText::tr("Header name \"%1\": %2").arg(headers.at(i), message);
            }
            return {};
        }
    }

    namespace {
        const QStringList naiveCongestions{u"bbr"_s, u"bbr2"_s, u"cubic"_s, u"reno"_s};

        const Wire::Table<naive> &naiveSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const auto congestionName = [](const QString &text) { return LegacyComboValue(text, naiveCongestions); };
            static const auto isOnQuic = [](const naive &server) { return server.quic; };
            static const Wire::Table<naive> table{
                Setting("username", &naive::username).onlyInJson(),
                Setting("password", &naive::password).onlyInJson(),
                Setting("insecure_concurrency", &naive::insecure_concurrency).inLinks("insecure-concurrency"),
                Setting("udp_over_tcp", &naive::uot).inLinks("uot").asDigit(),
                Setting("quic", &naive::quic).onlyInJson(),
                Setting("quic_congestion_control", &naive::congestion_control).onlyInJson().tidied(congestionName).may(Rules::OneOf(naiveCongestions)).when(isOnQuic),
            };
            return table;
        }

        // Lines of "Name: value", encoded the way of web forms: a plus is a space.
        QStringList naiveHeadersFromLink(const Wire::LinkIn &link) {
            const auto encoded = link.query().queryItemValue(u"extra-headers"_s, QUrl::FullyEncoded).replace(u'+', u' ');
            QStringList headers;
            for (const auto &line : QUrl::fromPercentEncoding(encoded.toUtf8()).split(u'\n')) {
                const auto colon = line.indexOf(u':');
                const auto name = line.left(colon).trimmed();
                if (colon > 0 && !name.isEmpty()) {
                    headers << name << line.sliced(colon + 1).trimmed();
                } else if (!line.trimmed().isEmpty()) {
                    // Not shown, for there may be a password in it.
                    ParseDiag::Warn(u"extra-headers"_s, ValidationText::tr("A header line without a name and a colon was ignored; write each line as Name: value."));
                }
            }
            return headers;
        }

        QString naiveHeadersToLink(const QStringList &headers) {
            QStringList lines;
            for (qsizetype i = 0; i + 1 < headers.size(); i += 2) lines << headers.at(i) + u':' + headers.at(i + 1);
            return QString::fromLatin1(QUrl::toPercentEncoding(lines.join("\r\n"_L1)));
        }

        // The value of a header may be a list, of which the first item is taken.
        QStringList naiveHeadersFromJson(const QJsonObject &object) {
            QStringList headers;
            for (auto header = object.begin(); header != object.end(); ++header) {
                headers << header.key() << (header->isArray() ? header->toArray().first() : *header).toString();
            }
            return headers;
        }

        // The core refuses to start naive with any other setting of TLS.
        QJsonObject naiveTls(const QJsonObject &full) {
            QJsonObject limited{{u"enabled"_s, true}};
            for (const auto key : {"server_name"_L1, "certificate"_L1, "certificate_path"_L1, "ech"_L1}) {
                if (full.contains(key)) limited.insert(key, full.value(key));
            }
            return limited;
        }

        // Whether the dialer cuts the greeting is remembered as well.
        QJsonObject naiveSavedTls(const QJsonObject &full) {
            auto limited = naiveTls(full);
            if (full.contains("fragment"_L1)) limited.insert("fragment"_L1, full.value("fragment"_L1));
            return limited;
        }

        void readNaiveTls(const Wire::LinkIn &link, TLS &into) {
            into.server_name = link.text(u"sni"_s).trimmed();
            into.certificate = link.text(u"tls_certificate"_s).split(u',', Qt::SkipEmptyParts);
            into.certificate_path = link.text(u"tls_certificate_path"_s);
            if (link.has(u"tls_fragment"_s)) into.fragment = link.isOn(u"tls_fragment"_s);
            into.ech.readLink(link);
        }

        void writeNaiveTls(const TLS &tls, Wire::LinkOut &into) {
            into.add(u"sni"_s, tls.server_name);
            into.add(u"tls_certificate"_s, tls.certificate.join(u','));
            into.add(u"tls_certificate_path"_s, tls.certificate_path);
            if (tls.fragment) into.add(u"tls_fragment"_s, *tls.fragment ? u"true"_s : u"false"_s);
            tls.ech.writeLink(into.query());
        }
    }

    bool naive::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        if (server_port == 0) server_port = 443;
        username = from.url().userName();
        password = from.url().password();
        quic = from.scheme() == "naive+quic"_L1;
        naiveSettings().read(*this, from);
        const auto congestion = u"congestion_control"_s;
        if (quic && from.has(congestion)) naiveSettings().take(*this, u"quic_congestion_control"_s, from.text(congestion), congestion);
        extra_headers = naiveHeadersFromLink(from);
        readNaiveTls(from, tls);
        return !server.isEmpty();
    }

    bool naive::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "naive"_L1) return false;
        Server::readSaved(object);
        naiveSettings().read(*this, object);
        // Either a switch or {enabled, version}.
        if (const auto udp = object.value("udp_over_tcp"_L1); udp.isObject()) uot = udp["enabled"_L1].toBool();
        if (const auto headers = object.value("extra_headers"_L1); headers.isObject()) extra_headers = naiveHeadersFromJson(headers.toObject());
        if (object.contains("tls"_L1)) tls.readSaved(naiveSavedTls(object.value("tls"_L1).toObject()));
        return true;
    }

    QString naive::link() const {
        Wire::LinkOut out(quic ? u"naive+quic"_s : u"naive+https"_s, *this);
        out.user(username, password);
        naiveSettings().write(*this, out.query());
        if (quic) out.add(u"congestion_control"_s, congestion_control);
        // Encoded already: a plain plus in it would be read as a space.
        if (!extra_headers.isEmpty()) out.query().addQueryItem(u"extra-headers"_s, naiveHeadersToLink(extra_headers));
        writeNaiveTls(tls, out);
        return out.text();
    }

    QJsonObject naive::saved() const {
        auto object = Wire::Typed(u"naive"_s, Server::saved());
        naiveSettings().write(*this, object);
        Wire::WritePart(object, u"extra_headers"_s, qStringListToJsonObject(extra_headers));
        object.insert("tls"_L1, naiveSavedTls(tls.saved()));
        return object;
    }

    BuildResult naive::build() const {
        Wire::CoreObject core(u"naive"_s, Server::build());
        naiveSettings().build(*this, core.fields());
        core.put(u"extra_headers"_s, {qStringListToJsonObject(extra_headers), {}});
        // Not what TLS builds by itself: that has the program's settings in it, which naive does not know.
        auto security = tls.saved();
        Wire::WritePart(security, u"ech"_s, tls.ech.build());
        core.put(u"tls"_s, {naiveTls(security), {}});
        return core.result();
    }

    QString naive::typeName() const {
        return u"Naive"_s;
    }

    SecurityInfo naive::security() const {
        return SecurityOf(activeTls(), quic ? u"QUIC"_s : QString());
    }

    void naive::check(Validation::Issues &into) const {
        using Validation::Severity;
        Server::check(into);
        if (quic) {
            const auto message = Validation::OneOf(congestion_control, naiveCongestions);
            if (!message.isEmpty()) into.append({Severity::Error, u"quic_congestion_control"_s, message, congestion_control});
        }
        if (const auto message = Checks::HeaderNames(extra_headers); !message.isEmpty()) into.append({Severity::Warning, u"extra_headers"_s, message});
    }
} // namespace Configs
