// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/ResolverLine.h"

#include <QHostAddress>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <limits>
#include <optional>

#include "include/base/Json.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/TlsChecks.h"
#include "include/database/DatabaseManager.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const QStringList &resolverSchemes() {
            static const QStringList list{u"udp"_s, u"tcp"_s, u"tls"_s, u"https"_s};
            return list;
        }

        bool isOnTlsScheme(const QString &scheme) {
            return scheme == "tls"_L1 || scheme == "https"_L1;
        }

        QString aboutResolverForm(ResolverFlavor flavor) {
            switch (flavor) {
                case ResolverFlavor::Dnstt:
                case ResolverFlavor::VayDns:
                    return ValidationText::tr("Use system, an IP address with an optional port, a range such as 192.0.2.0/24, or a udp://, tcp://, tls:// or https:// address.");
                case ResolverFlavor::MasterDns:
                    return ValidationText::tr("Use system, an IP address or a range such as 192.0.2.0/24, each with an optional :port.");
                case ResolverFlavor::Xdns:
                    break;
            }
            return ValidationText::tr("Use an IP address with an optional port, or a udp://, tcp:// or https:// address.");
        }

        QString usualIpSpelling(const QString &ip) {
            const QHostAddress address(ip);
            return address.isNull() ? ip : address.toString();
        }

        // "custom" would need settings that a line has no room for.
        bool isResolverFingerprint(const QString &fingerprint) {
            return fingerprint != "custom"_L1 && Checks::SingBoxFingerprint(fingerprint).isEmpty();
        }

        QString joinedWithPort(const QString &host, bool isV6, int port) {
            if (port <= 0) return host;
            return (isV6 ? u'[' + host + u']' : host) + u':' + QString::number(port);
        }

        struct HostAndPort {
            QString host;
            std::optional<QString> port;
        };

        // Nothing when brackets or colons are not where they belong.
        std::optional<HostAndPort> splitAuthority(const QString &authority) {
            if (!authority.startsWith(u'[')) {
                if (authority.count(u':') > 1) return {};
                if (!authority.contains(u':')) return HostAndPort{authority, {}};
                return HostAndPort{authority.section(u':', 0, 0), authority.section(u':', 1)};
            }
            const auto bracket = authority.indexOf(u']');
            if (bracket < 0) return {};
            const auto host = authority.sliced(1, bracket - 1), rest = authority.sliced(bracket + 1);
            if (!Validation::Ip(host, Validation::Family::V6).isEmpty()) return {};
            if (rest.isEmpty()) return HostAndPort{host, {}};
            if (!rest.startsWith(u':')) return {};
            return HostAndPort{host, rest.sliced(1)};
        }
    }

    ResolverLine ResolverLine::read(const QString &line, ResolverFlavor flavor) {
        ResolverLine result;
        const auto text = line.trimmed();
        if (text.isEmpty() || text.startsWith(u'#')) return result;
        if (flavor == ResolverFlavor::Xdns) result.readXdns(text);
        else result.readPlain(text, flavor);
        if (result.problem.isEmpty()) result.problem = result.rangeProblem(flavor);
        return result;
    }

    bool ResolverLine::readEntry(const QString &addressOrRange, int entryPort, ResolverFlavor flavor) {
        if (!readTarget(addressOrRange.trimmed()) || !rangeProblem(flavor).isEmpty()) return false;
        port = entryPort > 0 && entryPort <= 65535 ? entryPort : 0;
        scheme = u"udp"_s;
        return true;
    }

    bool ResolverLine::readTarget(const QString &text) {
        const auto slash = text.lastIndexOf(u'/');
        const bool isRange = slash >= 0;
        if (!(isRange ? Validation::Cidr(text) : Validation::Ip(text)).isEmpty()) return false;
        kind = isRange ? Kind::Range : Kind::Address;
        host = usualIpSpelling(isRange ? text.first(slash) : text);
        bits = isRange ? text.sliced(slash + 1).toInt() : 0;
        isV6 = host.contains(u':');
        return true;
    }

    QString ResolverLine::rangeProblem(ResolverFlavor flavor) const {
        const bool isLong = flavor == ResolverFlavor::MasterDns;
        const qint64 limit = isLong ? 65536 : 256;
        if (kind != Kind::Range || addressCount() <= limit) return {};
        return ValidationText::tr("A range may hold at most %1 addresses: use /%2 or longer for IPv4 and /%3 or longer for IPv6.")
            .arg(QString::number(limit), isLong ? u"16"_s : u"24"_s, isLong ? u"112"_s : u"120"_s);
    }

    // The core looks for an address first and splits a port off only then, so an IPv6 address needs no brackets.
    void ResolverLine::readPlain(const QString &text, ResolverFlavor flavor) {
        if (text.compare("system"_L1, Qt::CaseInsensitive) == 0) {
            kind = Kind::System;
            return;
        }
        if (text.contains("://"_L1)) {
            if (flavor == ResolverFlavor::MasterDns) problem = aboutResolverForm(flavor);
            else readUrl(text, flavor);
            return;
        }
        if (readTarget(text)) return;

        qsizetype colon = text.lastIndexOf(u':');
        const bool isInBrackets = text.startsWith(u'[');
        if (isInBrackets) {
            colon = text.indexOf(u']') + 1;
            if (colon <= 1 || !text.sliced(colon).startsWith(u':')) colon = -1;
        }
        const auto target = colon <= 0 ? QString() : (isInBrackets ? text.sliced(1, colon - 2) : text.first(colon)).trimmed();
        const auto portText = colon <= 0 ? QString() : text.sliced(colon + 1).trimmed();
        if (target.isEmpty() || portText.isEmpty() || !readTarget(target)) {
            problem = aboutResolverForm(flavor);
            return;
        }
        problem = Validation::Port(portText);
        port = portText.toInt();
    }

    // Go takes an IPv6 address without brackets apart at its last colon.
    void ResolverLine::readXdns(const QString &text) {
        const auto form = aboutResolverForm(ResolverFlavor::Xdns);
        if (text.contains("://"_L1)) {
            readUrl(text, ResolverFlavor::Xdns);
        } else if (text.compare("system"_L1, Qt::CaseInsensitive) == 0) {
            problem = ValidationText::tr("XDNS has no system resolver: enter the address of a DNS resolver.");
        } else if (text.contains(u'/')) {
            const auto address = text.section(u'/', 0, 0).remove(u'[');
            problem = Validation::Ip(address).isEmpty() ? ValidationText::tr("Enter single addresses here; a range works only from an IP list.") : form;
        } else if (Validation::Ip(text, Validation::Family::V6).isEmpty()) {
            problem = ValidationText::tr("Put an IPv6 address in brackets, for example [2001:db8::1]:53.");
        } else {
            readUrl("udp://"_L1 + text, ResolverFlavor::Xdns);
            if (problem.isEmpty() && !Validation::Ip(host).isEmpty()) problem = form;
        }
    }

    void ResolverLine::readUrl(const QString &text, ResolverFlavor flavor) {
        const auto form = aboutResolverForm(flavor);
        const auto mark = text.indexOf("://"_L1);
        const auto name = text.first(mark).toLower();
        const bool isXdns = flavor == ResolverFlavor::Xdns;
        const auto rest = text.sliced(mark + 3);
        // Only dnstt has options; for Xdns the question mark is a wrong letter like others.
        const auto question = isXdns ? -1 : rest.indexOf(u'?');
        const auto place = rest.first(question < 0 ? rest.size() : question);
        const auto options = question < 0 ? QString() : rest.sliced(question + 1);
        const auto slash = place.indexOf(u'/');
        const auto authority = place.first(slash < 0 ? place.size() : slash);
        const auto way = place.sliced(authority.size());

        const auto isStray = [](QChar c) { return c.isSpace() || c == u'?' || c == u'#' || c == u'@'; };
        const auto isClean = [&](const QString &piece) { return std::none_of(piece.begin(), piece.end(), isStray); };
        const bool isKnown = resolverSchemes().contains(name) && !(isXdns && name == "tls"_L1);
        if (!isKnown || authority.isEmpty() || !isClean(place) || !isClean(options)) {
            problem = form;
            return;
        }
        const bool hasPath = way.size() > 1;
        if (hasPath && name != "https"_L1) {
            problem = ValidationText::tr("Only https:// addresses take a path.");
            return;
        }
        const auto parts = splitAuthority(authority);
        if (!parts) {
            problem = form;
            return;
        }
        problem = Validation::Host(parts->host);
        if (problem.isEmpty() && parts->port) problem = parts->port->isEmpty() ? form : Validation::Port(*parts->port);
        if (!problem.isEmpty()) return;

        kind = Kind::Url;
        scheme = name;
        host = Validation::Ip(parts->host).isEmpty() ? usualIpSpelling(parts->host) : toAceHost(parts->host);
        isV6 = parts->host.contains(u':');
        port = parts->port.value_or(QString()).toInt();
        if (hasPath) path = way;
        if (question < 0) return;
        problem = isOnTlsScheme(scheme) ? readOptions(options) : ValidationText::tr("Only tls:// and https:// addresses take options.");
    }

    // Named as in share links. Gives the problem back.
    QString ResolverLine::readOptions(const QString &options) {
        QSet<QString> seen;
        const auto pairs = options.split(u'&', Qt::SkipEmptyParts);
        for (const auto &pair : pairs) {
            const auto key = PercentDecodeLenient(pair.section(u'=', 0, 0)).trimmed().toLower();
            const auto raw = pair.section(u'=', 1);
            const auto value = PercentDecodeLenient(raw).trimmed();
            if (!QStringList{u"sni"_s, u"insecure"_s, u"fp"_s, u"alpn"_s}.contains(key)) {
                return ValidationText::tr("Unknown option \"%1\": use sni, insecure, fp or alpn.").arg(key);
            }
            if (seen.contains(key)) return ValidationText::tr("The option \"%1\" appears more than once.").arg(key);
            seen.insert(key);

            if (key == "sni"_L1) {
                if (const auto wrong = Validation::Host(value, Validation::Empty::Allowed); !wrong.isEmpty()) return wrong;
                serverName = toAceHost(value);
                if (serverName.startsWith(u'[')) serverName = serverName.sliced(1).chopped(1);
            } else if (key == "insecure"_L1) {
                const auto word = value.toLower();
                isInsecure = word == "1"_L1 || word == "true"_L1;
                if (!isInsecure && !word.isEmpty() && word != "0"_L1 && word != "false"_L1) return ValidationText::tr("Use true or false.");
            } else if (key == "fp"_L1) {
                fingerprint = value.toLower();
                if (!isResolverFingerprint(fingerprint)) {
                    return ValidationText::tr("Unknown fingerprint \"%1\". Use chrome, firefox, safari, ios, android, edge, 360, qq, random, randomized or unsafe.").arg(value);
                }
            } else {
                // An escaped comma belongs to the name of a protocol.
                const auto names = raw.split(u',');
                for (const auto &name : names) alpn << PercentDecodeLenient(name).trimmed();
                alpn.removeAll(QString());
            }
        }
        return {};
    }

    qint64 ResolverLine::addressCount() const {
        if (kind != Kind::Range) return 1;
        if (hostBits() > 40) return std::numeric_limits<qint64>::max();
        const auto all = qint64(1) << hostBits();
        if (hostBits() < 2) return all;
        return isV6 ? all - 1 : all - 2;
    }

    QList<ResolverLine> ResolverLine::addresses() const {
        if (kind != Kind::Range) return {*this};
        const QHostAddress base(host);
        if (base.isNull() || hostBits() > 8) return {};
        // Only the last byte differs.
        auto bytes = base.toIPv6Address();
        const int first = bytes[15] & (0xFF << hostBits());
        QList<ResolverLine> list;
        for (qint64 i = 0; i < addressCount(); ++i) {
            bytes[15] = static_cast<quint8>(first + i + (hostBits() > 1 ? 1 : 0));
            auto one = *this;
            one.kind = Kind::Address;
            one.host = (isV6 ? QHostAddress(bytes) : QHostAddress(QHostAddress(bytes).toIPv4Address())).toString();
            list << one;
        }
        return list;
    }

    QJsonValue ResolverLine::built(ResolverFlavor flavor) const {
        if (flavor == ResolverFlavor::MasterDns) {
            if (kind == Kind::System) return u"system"_s;
            return joinedWithPort(kind == Kind::Range ? host + u'/' + QString::number(bits) : host, isV6, port);
        }
        if (flavor == ResolverFlavor::Xdns) {
            const auto name = host.toLower();
            if (scheme != "https"_L1) return scheme + "://"_L1 + joinedWithPort(name, isV6, port > 0 ? port : 53);
            return "https://"_L1 + (isV6 && port <= 0 ? u'[' + name + u']' : joinedWithPort(name, isV6, port)) + path;
        }
        if (kind == Kind::System) return QJsonObject{{u"type"_s, u"system"_s}};
        QJsonObject object{{u"type"_s, kind == Kind::Url ? scheme : u"udp"_s}, {u"server"_s, host}};
        if (port > 0) object.insert("server_port"_L1, port);
        if (!path.isEmpty()) object.insert("path"_L1, path);
        if (isOnTlsScheme(scheme)) object.insert("tls"_L1, builtTls());
        return object;
    }

    QJsonObject ResolverLine::builtTls() const {
        QJsonObject tls{{u"enabled"_s, true}};
        if (!serverName.isEmpty()) tls.insert("server_name"_L1, serverName);
        else if (!Validation::Ip(host).isEmpty()) tls.insert("server_name"_L1, host);
        if (isInsecure) tls.insert("insecure"_L1, true);
        if (!alpn.isEmpty()) tls.insert("alpn"_L1, QListStr2QJsonArray(alpn));
        // As for a server: its own fingerprint, else that of the settings.
        auto browser = fingerprint;
        if (browser.isEmpty() && dataManager != nullptr) browser = dataManager->settingsRepo->utlsFingerprint.trimmed();
        if (browser.isEmpty() || browser == tlsUnsafeFingerprint) return tls;
        tls.insert("utls"_L1, QJsonObject{{u"enabled"_s, true}, {u"fingerprint"_s, browser}});
        return tls;
    }

    namespace {
        // Whether a setting that a line cannot hold does anything.
        bool isInUse(const QJsonValue &value) {
            switch (value.type()) {
                case QJsonValue::Bool: return value.toBool();
                case QJsonValue::Double: return value.toDouble() != 0;
                case QJsonValue::String: return !value.toString().trimmed().isEmpty();
                case QJsonValue::Array: return !value.toArray().isEmpty();
                case QJsonValue::Object: {
                    const auto object = value.toObject();
                    return object.contains("enabled"_L1) ? object["enabled"_L1].toBool() : !object.isEmpty();
                }
                default: return false;
            }
        }

        QString escapedOption(const QString &text, const QByteArray &kept = {}) {
            return QString::fromLatin1(QUrl::toPercentEncoding(text, kept));
        }

        // The options of a line for the TLS settings of a resolver; `lost` gets the names of those without one.
        QString resolverOptions(const QJsonObject &tls, const QString &server, QStringList &lost) {
            QStringList options;
            const auto name = toAceHost(tls["server_name"_L1].toString().trimmed());
            if (!name.isEmpty() && name.compare(server, Qt::CaseInsensitive) != 0) {
                if (Validation::Host(name).isEmpty()) options << "sni="_L1 + escapedOption(name);
                else lost << u"server_name"_s;
            }
            if (tls["insecure"_L1].toBool()) options << u"insecure=1"_s;
            const auto utls = tls["utls"_L1].toObject();
            if (utls["enabled"_L1].toBool()) {
                // Without a name sing-box plays Chrome.
                const auto written = utls["fingerprint"_L1].toString().trimmed().toLower();
                const auto browser = written.isEmpty() ? u"chrome"_s : written;
                if (isResolverFingerprint(browser)) options << "fp="_L1 + browser;
                else lost << u"utls"_s;
            }
            QStringList protocols;
            const auto alpn = tls["alpn"_L1].isArray() ? tls["alpn"_L1].toArray() : QJsonArray{tls["alpn"_L1]};
            for (const auto &item : alpn) protocols << escapedOption(item.toString().trimmed(), "/");
            protocols.removeAll(QString());
            if (!protocols.isEmpty()) options << "alpn="_L1 + protocols.join(u',');

            static const QStringList known{u"enabled"_s, u"server_name"_s, u"insecure"_s, u"utls"_s, u"alpn"_s};
            for (auto item = tls.begin(); item != tls.end(); ++item) {
                if (!known.contains(item.key()) && isInUse(item.value())) lost << item.key();
            }
            return options.join(u'&');
        }
    }

    QString DnsttResolverObjectLine(const QJsonObject &object, bool *tcpFallback, QString *why) {
        const auto tell = [why](const QString &text) {
            if (why != nullptr) *why = text;
        };
        const auto type = object["type"_L1].toString().trimmed().toLower();
        if (type == "system"_L1) return type;
        const auto server = toAceHost(object["server"_L1].toString().trimmed());
        if (!resolverSchemes().contains(type) || server.isEmpty()) {
            tell(ValidationText::tr("Only system, udp, tcp, tls and https resolvers with a server are supported."));
            return {};
        }
        const int port = object["server_port"_L1].toInt();
        const bool isV6 = server.contains(u':');
        if (type == "udp"_L1) {
            if (tcpFallback != nullptr && object["tcp_fallback"_L1].toBool()) *tcpFallback = true;
            if (Validation::Ip(server).isEmpty()) return joinedWithPort(server, isV6, port);
        }
        auto line = type + "://"_L1 + joinedWithPort(isV6 ? u'[' + server + u']' : server, false, port);
        if (!isOnTlsScheme(type)) return line;
        const auto path = object["path"_L1].toString().trimmed();
        if (type == "https"_L1 && !path.isEmpty()) line += path.startsWith(u'/') ? path : u'/' + path;
        QStringList lost;
        const auto options = resolverOptions(object["tls"_L1].toObject(), server, lost);
        if (!lost.isEmpty()) tell(ValidationText::tr("These TLS settings of the resolver are not kept: %1.").arg(lost.join(", "_L1)));
        return options.isEmpty() ? line : line + u'?' + options;
    }
}
