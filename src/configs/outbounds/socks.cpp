// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/socks.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const Wire::Table<socks> &socksSettings() {
            using Wire::Setting;
            static const Wire::Table<socks> table{
                Setting("username", &socks::username).onlyInJson(),
                Setting("password", &socks::password).onlyInJson(),
                Setting("uot", &socks::uot).onlyInLinks().asDigit(),
                Setting("use_gateway", &socks::use_gateway).inLinks("gateway").asDigit(),
                Setting("network", &socks::network).onlyInJson().taken(&ImportOutboundNetwork).must(Validation::Rules::OneOf(outboundNetworks)),
            };
            return table;
        }

        void readVersion(const QString &text, socks &into) {
            const auto version = text.trimmed().toLower();
            into.socks4a = version == "4a"_L1;
            into.version = into.socks4a || version == "4"_L1 ? 4 : 5;
            if (into.version == 5 && version != "5"_L1 && !version.isEmpty()) {
                ParseDiag::Warn(u"version"_s, ValidationText::tr("Unknown SOCKS version, so SOCKS5 was used. Use 4, 4a or 5."), text.trimmed());
            }
        }

        // Either a switch or {enabled, version}.
        void readUdpOverTcp(const QJsonValue &value, socks &into) {
            if (value.isBool()) into.uot = value.toBool();
            if (!value.isObject()) return;
            into.uot = value["enabled"_L1].toBool();
            into.uot_version = value["version"_L1].toInt();
            if (into.uot_version >= 0 && into.uot_version <= 2) return;
            ParseDiag::Warn(u"udp_over_tcp.version"_s, ValidationText::tr("Unknown UDP over TCP version, so version 2 was used. Use 1 or 2."), QString::number(into.uot_version));
            into.uot_version = 0;
        }

        QJsonObject udpOverTcp(const socks &server) {
            return {{u"enabled"_s, server.uot}, {u"version"_s, server.uot_version}};
        }

        // SOCKS5 is what the core does by itself.
        void writeVersion(const socks &server, QJsonObject &into) {
            if (server.version == 4) into.insert("version"_L1, server.socks4a ? u"4a"_s : u"4"_s);
        }
    }

    namespace Checks {
        QString SocksAuth(int version, const QString &username, const QString &password) {
            if (password.isEmpty()) return {};
            if (version == 4) return ValidationText::tr("SOCKS4 sends no password, so it is ignored.");
            return username.isEmpty() ? ValidationText::tr("Enter a user name too; without one the password is not sent.") : QString();
        }
    }

    bool socks::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        if (server_port == 0) server_port = 1080;
        const auto scheme = from.scheme();
        if (from.has(u"version"_s)) readVersion(from.text(u"version"_s), *this);
        else if (scheme == "socks4"_L1 || scheme == "socks4a"_L1) readVersion(scheme.sliced(5), *this);
        std::tie(username, password) = from.login();
        socksSettings().read(*this, from);
        return use_gateway || !server.isEmpty();
    }

    bool socks::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "socks"_L1) return false;
        Server::readSaved(object);
        socksSettings().read(*this, object);
        if (object.contains("version"_L1)) readVersion(object.value("version"_L1).toVariant().toString(), *this);
        if (object.contains("uot"_L1)) uot = object.value("uot"_L1).toBool();
        readUdpOverTcp(object.value("udp_over_tcp"_L1), *this);
        return true;
    }

    bool socks::readClash(const clash::Entry &entry) {
        if (entry.type != "socks5") return false;
        Server::readClash(entry);
        username = QString::fromStdString(entry.username);
        password = QString::fromStdString(entry.password);
        network = Wire::NetworkFromClash(entry);
        if (entry.tls) ParseDiag::Error(u"tls"_s, ValidationText::tr("sing-box's SOCKS outbound cannot run over TLS."));
        return true;
    }

    QString socks::link() const {
        Wire::LinkOut out(version != 4 ? u"socks5"_s : socks4a ? u"socks4a"_s : u"socks4"_s, *this);
        out.user(username, password);
        socksSettings().write(*this, out.query());
        return out.text();
    }

    QJsonObject socks::saved() const {
        auto object = Wire::Typed(u"socks"_s, Server::saved());
        socksSettings().write(*this, object);
        writeVersion(*this, object);
        // The long form also keeps the version of a switched-off setting.
        if (uot_version != 0) object.insert("udp_over_tcp"_L1, udpOverTcp(*this));
        else if (uot) object.insert("uot"_L1, true);
        return object;
    }

    QJsonObject socks::identity() const {
        auto object = Server::identity();
        if (use_gateway) object.insert("use_gateway"_L1, true);
        return object;
    }

    BuildResult socks::build() const {
        Wire::CoreObject core(u"socks"_s, Server::build());
        auto &object = core.fields();
        socksSettings().build(*this, object);
        writeVersion(*this, object);
        if (uot) object.insert("udp_over_tcp"_L1, uot_version == 0 ? QJsonValue(true) : QJsonValue(udpOverTcp(*this)));
        return core.result();
    }

    QString socks::shownAddress() const {
        return use_gateway ? u"gateway:"_s + QString::number(server_port) : Server::shownAddress();
    }

    QString socks::typeName() const {
        return u"Socks"_s;
    }

    SecurityInfo socks::security() const {
        if (!use_gateway) return Server::security();
        // The way to the gateway does not leave the local network.
        SecurityInfo info;
        info.label = QObject::tr("Private");
        info.level = SecurityLevel::Secure;
        return info;
    }

    void socks::check(Validation::Issues &into) const {
        Validation::Issues common;
        Server::check(common);
        // With the gateway nobody uses the address, whatever it is.
        if (use_gateway) common.removeIf([](const Validation::Issue &issue) { return issue.field == "server"_L1; });
        into += common;
        if (const auto message = Checks::SocksAuth(version, username, password); !message.isEmpty()) {
            into.append({Validation::Severity::Warning, u"password"_s, message});
        }
        socksSettings().check(*this, into);
    }
} // namespace Configs
