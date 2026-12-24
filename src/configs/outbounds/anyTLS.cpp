// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/anyTLS.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const Wire::Table<anyTLS> &anyTlsSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<anyTLS> table{
                Setting("password", &anyTLS::password).onlyInJson().must(Rules::Required()).secret(),
                Setting("idle_session_check_interval", &anyTLS::idle_session_check_interval).trimmed().may(Rules::Duration()),
                Setting("idle_session_timeout", &anyTLS::idle_session_timeout).trimmed().may(Rules::Duration()),
                Setting("client_metadata", &anyTLS::client_metadata).onlyInJson().trimmed().may(&Checks::AnyTlsClientMetadata),
            };
            return table;
        }

        // Sub-Store writes the keys of Clash with some or all of their "-" turned into "_", and whole seconds without a unit.
        QMap<QString, QString> subStoreValues(const Wire::LinkIn &link) {
            QMap<QString, QString> values;
            for (auto [key, value] : link.query().queryItems(QUrl::FullyDecoded)) {
                key.replace(u'-', u'_');
                if (!values.contains(key)) values.insert(key, value.trimmed());
            }
            return values;
        }

        QString withUnit(const QString &duration) {
            return Validation::ToInt(duration).value_or(-1) >= 0 ? duration + u's' : duration;
        }
    }

    namespace Checks {
        QString AnyTlsClientMetadata(const QString &text) {
            const bool isOneLine = !text.contains(u'\n') && !text.contains(u'\r');
            return isOneLine ? QString() : ValidationText::tr("Must not contain line breaks.");
        }
    }

    bool anyTLS::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        if (server_port == 0) server_port = 443;
        // The core refuses to start this type with it.
        dial.tcp_fast_open = false;
        password = from.url().userName();

        const auto values = subStoreValues(from);
        for (const auto &key : {u"idle_session_check_interval"_s, u"idle_session_timeout"_s}) {
            if (values.contains(key)) anyTlsSettings().take(*this, key, withUnit(values.value(key)), key);
        }
        if (const auto key = u"client_metadata"_s; values.contains(key)) anyTlsSettings().take(*this, key, values.value(key), key);
        if (const auto key = u"min_idle_session"_s; values.contains(key)) {
            const auto text = values.value(key);
            if (AcceptOptional(key, Validation::Int(text, 0, INT_MAX), text)) min_idle_session = text.toInt();
        }

        tls.readLink(from);
        tls.enabled = true;
        return true;
    }

    bool anyTLS::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "anytls"_L1) return false;
        Server::readSaved(object);
        if (ParseDiag::Active()) dial.tcp_fast_open = false;
        anyTlsSettings().read(*this, object);
        if (const auto count = object.value("min_idle_session"_L1); !count.isUndefined()) min_idle_session = count.toInt();
        Wire::ReadPart(object, u"tls"_s, tls);
        return true;
    }

    bool anyTLS::readClash(const clash::Entry &entry) {
        if (entry.type != "anytls") return false;
        // mihomo can put TLS into one of these, and such a server answers to nothing else.
        const auto wrapper = entry.has_shadow_tls_opts ? u"shadow-tls-opts"_s : entry.has_restls_opts ? u"restls-opts"_s : entry.has_jls_opts ? u"jls-opts"_s : QString();
        if (!wrapper.isEmpty()) {
            ParseDiag::Error(wrapper, ValidationText::tr("AnyTLS inside ShadowTLS, Restls or JLS is not supported."));
            return false;
        }
        Server::readClash(entry);
        password = QString::fromStdString(entry.password);
        if (entry.idle_session_check_interval > 0) idle_session_check_interval = QString::number(entry.idle_session_check_interval) + u's';
        if (entry.idle_session_timeout > 0) idle_session_timeout = QString::number(entry.idle_session_timeout) + u's';
        if (entry.min_idle_session > 0) min_idle_session = entry.min_idle_session;
        anyTlsSettings().take(*this, u"client_metadata"_s, QString::fromStdString(entry.client_metadata), u"client-metadata"_s);
        tls.readClash(entry);
        tls.enabled = true;
        return true;
    }

    QString anyTLS::link() const {
        Wire::LinkOut out(u"anytls"_s, *this);
        out.user(password);
        anyTlsSettings().write(*this, out.query());
        // Zero as well: without the key a link is read with the 5 of a new server.
        if (min_idle_session >= 0) out.add(u"min_idle_session"_s, QString::number(min_idle_session));
        tls.writeLink(out.query());
        return out.text();
    }

    QJsonObject anyTLS::saved() const {
        auto object = Wire::Typed(u"anytls"_s, Server::saved());
        anyTlsSettings().write(*this, object);
        if (min_idle_session >= 0) object.insert("min_idle_session"_L1, min_idle_session);
        object.insert("tls"_L1, tls.saved());
        return object;
    }

    BuildResult anyTLS::build() const {
        Wire::CoreObject core(u"anytls"_s, Server::build());
        core.fields().remove("tcp_fast_open"_L1);
        anyTlsSettings().build(*this, core.fields());
        if (min_idle_session > 0) core.fields().insert("min_idle_session"_L1, min_idle_session);
        core.put(u"tls"_s, tls.build());
        return core.result();
    }

    QString anyTLS::typeName() const {
        return u"AnyTLS"_s;
    }

    void anyTLS::check(Validation::Issues &into) const {
        Server::check(into);
        anyTlsSettings().check(*this, into);
    }
} // namespace Configs
