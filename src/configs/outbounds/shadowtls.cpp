// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/shadowtls.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        QString shadowTlsVersion(const QString &text) {
            const auto number = Validation::ToInt(text);
            return number && *number >= 0 && *number <= 3 ? QString() : ValidationText::tr("The version must be 1, 2 or 3.");
        }
    }

    bool shadowtls::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        if (server_port == 0) server_port = 443;
        if (const auto text = from.text(u"version"_s).trimmed(); !text.isEmpty()) {
            if (const auto problem = shadowTlsVersion(text); !problem.isEmpty()) {
                ParseDiag::Error(u"version"_s, problem, text);
                return false;
            }
            version = text.toInt();
        }
        password = from.url().password();
        tls.readLink(from);
        tls.enabled = true;
        return !server.isEmpty();
    }

    bool shadowtls::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "shadowtls"_L1) return false;
        Server::readSaved(object);
        // Some programs write the number as text.
        if (const auto number = object.value("version"_L1); !number.isUndefined()) version = number.toVariant().toInt();
        password = object.value("password"_L1).toString();
        Wire::ReadPart(object, u"tls"_s, tls);
        return true;
    }

    void shadowtls::writeVersion(QJsonObject &into) const {
        into.insert("version"_L1, version);
        if (version > 1 && !password.isEmpty()) into.insert("password"_L1, password);
    }

    QString shadowtls::link() const {
        Wire::LinkOut out(u"shadowtls"_s, *this);
        if (version > 1) out.user({}, password);
        out.add(u"version"_s, QString::number(version));
        tls.writeLink(out.query());
        return out.text();
    }

    QJsonObject shadowtls::saved() const {
        auto object = Wire::Typed(u"shadowtls"_s, Server::saved());
        writeVersion(object);
        if (tls.enabled) object.insert("tls"_L1, tls.saved());
        return object;
    }

    QJsonObject shadowtls::identity() const {
        auto object = Server::identity();
        object.insert("version"_L1, version);
        return object;
    }

    BuildResult shadowtls::build() const {
        Wire::CoreObject core(u"shadowtls"_s, Server::build());
        writeVersion(core.fields());
        if (tls.enabled) core.put(u"tls"_s, tls.build());
        return core.result();
    }

    QString shadowtls::typeName() const {
        return u"ShadowTLS"_s;
    }

    void shadowtls::check(Validation::Issues &into) const {
        Server::check(into);
        const auto number = QString::number(version);
        if (const auto problem = shadowTlsVersion(number); !problem.isEmpty()) {
            into.append({Validation::Severity::Error, u"version"_s, problem, number});
        } else if (version > 1 && password.isEmpty()) {
            into.append({Validation::Severity::Error, u"password"_s, ValidationText::tr("ShadowTLS v2 and v3 need the password set on the server."), {}});
        }
    }
} // namespace Configs
