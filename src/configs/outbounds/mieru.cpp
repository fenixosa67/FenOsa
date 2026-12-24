// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/mieru.h"

#include <QJsonArray>

#include "include/base/Text.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/MieruProfile.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const QStringList mieruProtocols{u"TCP"_s, u"UDP"_s};

        QString upperCased(const QString &text) {
            return text.trimmed().toUpper();
        }

        QString mieruTransport(const QString &text) {
            const auto protocol = upperCased(text);
            return protocol.isEmpty() ? mieruProtocols.first() : protocol;
        }

        // Husi has another word for it.
        QString mieruMultiplexing(const QString &text) {
            const auto level = upperCased(text);
            return level == "MULTIPLEXING_MEDIUM"_L1 ? u"MULTIPLEXING_MIDDLE"_s : level;
        }

        QString paddedPattern(const QString &text) {
            auto pattern = text.trimmed();
            if (Validation::Base64(pattern).isEmpty()) {
                while (pattern.size() % 4 != 0) pattern += u'=';
            }
            return pattern;
        }

        QString mieruMtuProblem(const QString &mtu) {
            return mtu.trimmed() == "0"_L1 ? QString() : Validation::Int(mtu, 1280, 1500);
        }

        // The core knows a third way to say "as usual".
        Validation::Rule oneOfMieru(const QStringList &names, const QString &usual) {
            return Validation::Rules::OneOf(names + QStringList{usual});
        }

        const Wire::Table<mieru> &mieruSettings() {
            using Wire::Setting;
            static const Wire::Table<mieru> table{
                Setting("transport", &mieru::transport).onlyInJson().tidied(&mieruTransport).must(Validation::Rules::OneOf(mieruProtocols)),
                Setting("username", &mieru::username).onlyInJson().must(Validation::Rules::Required()),
                Setting("password", &mieru::password).onlyInJson().must(Validation::Rules::Required()).secret(),
                Setting("multiplexing", &mieru::multiplexing).tidied(&mieruMultiplexing).may(oneOfMieru(mieruMultiplexingNames, u"MULTIPLEXING_DEFAULT"_s)),
                Setting("handshake_mode", &mieru::handshake_mode).inLinks("handshake-mode").tidied(&upperCased)
                    .may(oneOfMieru(mieruHandshakeNames, u"HANDSHAKE_DEFAULT"_s)),
                Setting("mtu", &mieru::mtu).may(&mieruMtuProblem),
                Setting("traffic_pattern", &mieru::traffic_pattern).inLinks("traffic-pattern").tidied(&paddedPattern).may(&Checks::MieruTrafficPattern).secret(),
            };
            return table;
        }

        QStringList portItems(const QString &text) {
            return Validation::Items(text, Validation::Split::Comma);
        }

        MieruPort mieruPort(const QString &item) {
            const auto slash = item.indexOf(u'/');
            return slash < 0 ? MieruPort{item.trimmed(), {}} : MieruPort{item.first(slash).trimmed(), upperCased(item.sliced(slash + 1))};
        }

        bool isPortRange(const QString &port) {
            return port.contains(u'-');
        }

        // Neither end may be 0 there, which is said before anything about their order.
        QString mieruRangeProblem(const QString &range) {
            const Validation::PortRangeStyle style{.sep = Validation::RangeSep::Dash, .checkOrder = false};
            const auto message = Validation::PortRange(range, style);
            if (!message.isEmpty()) return message;
            const auto ends = range.trimmed().split(u'-');
            const int begin = ends.first().toInt(), end = ends.last().toInt();
            if (begin == 0 || end == 0) return ValidationText::tr("Ports must be from 1 to 65535.");
            return begin <= end ? QString() : ValidationText::tr("The range starts after it ends; write it as %1-%2.").arg(QString::number(end), QString::number(begin));
        }

        QString mieruPortProblem(const QString &port) {
            return isPortRange(port) ? mieruRangeProblem(port) : Validation::Port(port);
        }

        QString mieruBindingProblem(const QString &item) {
            const auto [port, protocol] = mieruPort(item);
            const bool isKnown = protocol.isEmpty() || mieruProtocols.contains(protocol);
            return isKnown ? mieruPortProblem(port) : ValidationText::tr("Write /TCP or /UDP after the port.");
        }

        QString bindingsFromJson(const QJsonArray &array) {
            QStringList items;
            for (const auto &value : array) {
                const auto range = value["port_range"_L1].toString().trimmed();
                const auto protocol = value["transport"_L1].toString().trimmed();
                auto item = range.isEmpty() ? QString::number(value["port"_L1].toInt()) : range;
                if (!protocol.isEmpty()) item += u'/' + protocol;
                if (!ParseDiag::Active() || AcceptOptional("port_bindings", mieruBindingProblem(item), item)) items << item;
            }
            return items.join(u',');
        }

        QJsonObject bindingToJson(const QString &item) {
            const auto [port, protocol] = mieruPort(item);
            QJsonObject binding;
            if (isPortRange(port)) binding.insert("port_range"_L1, port);
            else binding.insert("port"_L1, port.toInt());
            if (!protocol.isEmpty()) binding.insert("transport"_L1, protocol);
            return binding;
        }
    }

    namespace Checks {
        QString MieruTrafficPattern(const QString &pattern) {
            const auto message = Validation::Base64(pattern);
            if (!message.isEmpty() || pattern.trimmed().size() % 4 == 0) return message;
            return ValidationText::tr("The = padding at the end is missing; copy the whole pattern.");
        }

        QString MieruServerPorts(const QString &ports) {
            return Validation::EachItem(ports, Validation::Split::Comma, &mieruRangeProblem);
        }

        QString MieruPortBindings(const QString &bindings) {
            return Validation::EachItem(bindings, Validation::Split::Comma, &mieruBindingProblem);
        }
    }

    // There are two kinds of links. The one with a whole configuration in it is base64, so it has no "@".
    bool mieru::readLink(const Wire::LinkIn &from) {
        const auto &link = from.raw();
        if (link.startsWith("mieru://"_L1, Qt::CaseInsensitive) && !SubStrBefore(link, u"#"_s).contains(u'@')) return readConfiguration(link);
        if (!from.isValid() || from.url().host().isEmpty()) return false;
        Server::readLink(from);
        username = from.url().userName();
        password = from.url().password();
        // A space is a "+" there.
        takeName(PercentDecodeLenient(from.query().queryItemValue(u"profile"_s, QUrl::FullyEncoded).replace(u'+', u' ')));

        // The first protocol belongs to the first port, and so on.
        const auto protocols = from.query().allQueryItemValues(u"protocol"_s, QUrl::FullyDecoded);
        const auto items = from.query().allQueryItemValues(u"port"_s, QUrl::FullyDecoded);
        QList<MieruPort> ports;
        for (qsizetype i = 0; i < items.size(); ++i) {
            const auto port = items.at(i).trimmed();
            if (!port.isEmpty()) ports << MieruPort{port, upperCased(protocols.value(i))};
        }
        // Husi writes a single port behind the address, as other links do.
        if (ports.isEmpty() && server_port > 0) ports << MieruPort{QString::number(server_port), upperCased(protocols.value(0))};
        takePorts(ports);
        mieruSettings().read(*this, from);
        return true;
    }

    bool mieru::readConfiguration(const QString &link) {
        const auto end = link.indexOf(u'#');
        if (end >= 0) name = PercentDecodeLenient(link.sliced(end + 1)).trimmed();
        auto text = PercentDecodeLenient(SubStrAfter(SubStrBefore(link, u"#"_s), u"://"_s)).trimmed();
        while (text.size() % 4 != 0) text += u'=';
        const bool isUrlAlphabet = text.contains(u'-') || text.contains(u'_');
        const auto profile = MieruProfile::Read(DecodeB64IfValid(text, isUrlAlphabet ? QByteArray::Base64UrlEncoding : QByteArray::Base64Encoding));
        if (!profile) return false;

        if (profile->otherProfiles > 0) {
            ParseDiag::Warn(u"profiles"_s,
                            ValidationText::tr("The configuration has %n more profile(s); only the active one was imported.", nullptr, profile->otherProfiles));
        }
        if (profile->password.isEmpty() && profile->isPasswordHashed) {
            ParseDiag::Error(u"password"_s, ValidationText::tr("The configuration holds only a hashed password; FenOsa needs the password itself."));
            return false;
        }
        if (profile->otherServers > 0) {
            ParseDiag::Warn(u"servers"_s, ValidationText::tr("The profile lists %n more server(s); only the first one was imported.", nullptr, profile->otherServers));
        }
        if (profile->hasDialer) {
            ParseDiag::Warn(u"dialer"_s, ValidationText::tr("The SOCKS5 dialer was not imported; chain a SOCKS5 profile in front instead."));
        }

        takeName(profile->name);
        username = profile->username;
        password = profile->password;
        server = toAceHost(profile->server);
        takePorts(profile->ports);
        if (AcceptOptional("mtu", mieruMtuProblem(profile->mtu), profile->mtu)) mtu = profile->mtu.toInt();
        const auto &table = mieruSettings();
        table.take(*this, u"multiplexing"_s, profile->multiplexing, u"multiplexing"_s);
        table.take(*this, u"handshake_mode"_s, profile->handshake, u"handshake_mode"_s);
        table.take(*this, u"traffic_pattern"_s, QString::fromLatin1(profile->trafficPattern.toBase64()), u"traffic_pattern"_s);
        return true;
    }

    // mieru calls the first profile "default", which says nothing about the server.
    void mieru::takeName(const QString &profile) {
        const auto text = profile.trimmed();
        if (name.isEmpty() && text != "default"_L1) name = text;
    }

    // The first port decides about the protocol of the server. The others go where the core has a place for them.
    void mieru::takePorts(const QList<MieruPort> &ports) {
        if (!ports.isEmpty() && !ports.first().protocol.isEmpty()) transport = ports.first().protocol;
        QStringList ranges, bindings;
        server_port = 0;
        for (const auto &[port, given] : ports) {
            if (!AcceptOptional("port", mieruPortProblem(port), port)) continue;
            const auto protocol = given.isEmpty() ? transport : given;
            if (protocol != transport) {
                if (AcceptOptional("protocol", Validation::OneOf(protocol, mieruProtocols), protocol)) bindings << port + u'/' + protocol;
            } else if (isPortRange(port)) {
                ranges << port;
            } else if (server_port == 0) {
                server_port = port.toInt();
            } else {
                ranges << port + u'-' + port;
            }
        }
        server_ports = ranges.join(u',');
        port_bindings = bindings.join(u',');
    }

    bool mieru::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "mieru"_L1) return false;
        Server::readSaved(object);
        mieruSettings().read(*this, object);
        // One range may stand there without a list around it.
        const auto ranges = JsonStringList(object.value("server_ports"_L1), u"server_ports"_s);
        server_ports = portItems(ranges.join(u',')).join(u',');
        if (object.contains("port_bindings"_L1)) port_bindings = bindingsFromJson(object.value("port_bindings"_L1).toArray());
        return true;
    }

    bool mieru::readClash(const clash::Entry &entry) {
        if (entry.type != "mieru") return false;
        Server::readClash(entry);
        username = QString::fromStdString(entry.username);
        password = QString::fromStdString(entry.password);
        const auto range = QString::fromStdString(entry.port_range).trimmed();
        if (!range.isEmpty() && AcceptOptional("port-range", mieruRangeProblem(range), range)) server_ports = range;
        transport = mieruTransport(QString::fromStdString(entry.transport));
        const auto &table = mieruSettings();
        table.take(*this, u"multiplexing"_s, QString::fromStdString(entry.multiplexing), u"multiplexing"_s);
        table.take(*this, u"handshake_mode"_s, QString::fromStdString(entry.handshake_mode), u"handshake_mode"_s);
        table.take(*this, u"traffic_pattern"_s, QString::fromStdString(entry.traffic_pattern), u"traffic_pattern"_s);
        return true;
    }

    // Every port is a parameter here, with its protocol in another one.
    QString mieru::link() const {
        Wire::LinkOut out(u"mierus"_s, *this);
        out.url().setPort(-1);
        out.user(username, password);
        // mieru asks for a name of the profile, and there is none here.
        out.add(u"profile"_s, u"default"_s);
        const auto addPort = [&out](const QString &port, const QString &protocol) {
            out.add(u"port"_s, port);
            out.add(u"protocol"_s, protocol);
        };
        const auto usual = mieruTransport(transport);
        if (server_port > 0) addPort(QString::number(server_port), usual);
        for (const auto &range : portItems(server_ports)) addPort(range, usual);
        for (const auto &item : portItems(port_bindings)) {
            const auto [port, protocol] = mieruPort(item);
            addPort(port, protocol.isEmpty() ? usual : protocol);
        }
        mieruSettings().write(*this, out.query());
        return out.text();
    }

    void mieru::writePorts(QJsonObject &into) const {
        const auto ranges = portItems(server_ports);
        if (!ranges.isEmpty()) into.insert("server_ports"_L1, QJsonArray::fromStringList(ranges));
        QJsonArray bindings;
        for (const auto &item : portItems(port_bindings)) bindings.append(bindingToJson(item));
        if (!bindings.isEmpty()) into.insert("port_bindings"_L1, bindings);
    }

    QJsonObject mieru::saved() const {
        auto object = Wire::Typed(u"mieru"_s, Server::saved());
        mieruSettings().write(*this, object);
        writePorts(object);
        return object;
    }

    BuildResult mieru::build() const {
        Wire::CoreObject core(u"mieru"_s, Server::build());
        mieruSettings().build(*this, core.fields());
        writePorts(core.fields());
        return core.result();
    }

    void mieru::moveTo(const QString &address, int port) {
        Server::moveTo(address, port);
        if (port <= 0) return;
        // The new address has the one port that was asked for.
        server_ports.clear();
        port_bindings.clear();
    }

    ServerTraits mieru::traits() const {
        return {.needsPort = portItems(server_ports).isEmpty() && portItems(port_bindings).isEmpty()};
    }

    QString mieru::typeName() const {
        return u"Mieru"_s;
    }

    SecurityInfo mieru::security() const {
        return {.label = QObject::tr("Encrypted"), .level = SecurityLevel::Secure};
    }

    void mieru::check(Validation::Issues &into) const {
        Server::check(into);
        mieruSettings().check(*this, into);
        const auto report = [&into](const QString &field, const QString &message, const QString &value) {
            if (!message.isEmpty()) into.append({Validation::Severity::Error, field, message, value});
        };
        report(u"server_ports"_s, Checks::MieruServerPorts(server_ports), server_ports);
        report(u"port_bindings"_s, Checks::MieruPortBindings(port_bindings), port_bindings);
    }
} // namespace Configs
