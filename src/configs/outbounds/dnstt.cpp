// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/dnstt.h"

#include <algorithm>
#include <cmath>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/SshKeys.h"
#include "include/configs/outbounds/shadowsocks.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;
    namespace Rules = Validation::Rules;

    namespace {
        // The longest name that DNS has.
        constexpr int longestDnsName = 253;

        const QStringList dnsttBackendNames{u"socks"_s, u"shadowsocks"_s, u"ssh"_s};

        QString tunnelDomain(const QString &text) {
            return toAceHost(text.trimmed());
        }

        QString trimmedDuration(const QString &text) {
            return text.trimmed();
        }

        const Wire::Table<dnstt> &dnsttSettings() {
            using Wire::Setting;
            static const Wire::Table<dnstt> table{
                Setting("mode", &dnstt::mode).tidied(&LowerName).must(Rules::OneOf({u"dnstt"_s, u"vaydns"_s}, Validation::Empty::Required)),
                Setting("dnstt_compat", &dnstt::dnstt_compat).when([](const dnstt &server) { return server.mode == "vaydns"_L1; }),
                Setting("domain", &dnstt::domain).tidied(&tunnelDomain),
                Setting("public_key", &dnstt::public_key).tidied(&LowerName),
                Setting("record_type", &dnstt::record_type).tidied(&LowerName),
                Setting("client_id_size", &dnstt::client_id_size),
                Setting("max_qname_len", &dnstt::max_qname_len).must(Rules::Int(0, longestDnsName)),
                Setting("idle_timeout", &dnstt::idle_timeout).tidied(&trimmedDuration).must(TunnelDuration()),
                Setting("keepalive_interval", &dnstt::keepalive_interval).tidied(&trimmedDuration).must(TunnelDuration()),
                Setting("handshake_timeout", &dnstt::handshake_timeout).tidied(&trimmedDuration).must(TunnelDuration()),
                Setting("resolver_strategy", &dnstt::resolver_strategy).tidied(&LowerName).must(Rules::OneOf({u"round_robin"_s, u"failover"_s, u"fanout"_s})),
            };
            return table;
        }

        // The object of the same name holds them.
        const Wire::Table<dnstt> &backendSettings(const QString &backend) {
            using Wire::Setting;
            static const Wire::Table<dnstt> none{};
            static const QHash<QString, Wire::Table<dnstt>> tables{
                {u"socks"_s, {u"socks"_s, {
                    Setting("username", &dnstt::socks_username),
                    Setting("password", &dnstt::socks_password),
                    Setting("udp_over_tcp", &dnstt::socks_udp_over_tcp),
                }}},
                {u"shadowsocks"_s, {u"shadowsocks"_s, {
                    Setting("method", &dnstt::ss_method).tidied(&LowerName),
                    Setting("password", &dnstt::ss_password),
                    Setting("udp_over_tcp", &dnstt::ss_udp_over_tcp),
                }}},
                {u"ssh"_s, {u"ssh"_s, {
                    Setting("user", &dnstt::ssh_user),
                    Setting("password", &dnstt::ssh_password),
                    Setting("private_key", &dnstt::ssh_private_key).taken(&SshKeys::PrivateFromJson),
                    Setting("private_key_path", &dnstt::ssh_private_key_path),
                    Setting("private_key_passphrase", &dnstt::ssh_private_key_passphrase),
                    Setting("host_key", &dnstt::ssh_host_key),
                    Setting("host_key_algorithms", &dnstt::ssh_host_key_algorithms),
                    Setting("client_version", &dnstt::ssh_client_version),
                }}},
            };
            const auto found = tables.constFind(backend);
            return found == tables.constEnd() ? none : *found;
        }

        // A resolver is a line of text or an object of sing-box. An object may ask for TCP, which here holds for all of them.
        QStringList resolverLines(const QJsonValue &value, bool &isTcpFallback) {
            QStringList lines;
            for (const auto &item : value.isArray() ? value.toArray() : QJsonArray{value}) {
                if (item.isObject()) {
                    QString problem;
                    const auto line = DnsttResolverObjectLine(item.toObject(), &isTcpFallback, &problem);
                    if (!problem.isEmpty()) ParseDiag::Warn(u"resolvers"_s, problem, line);
                    if (!line.isEmpty()) lines << line;
                } else if (item.isString()) {
                    lines << item.toString();
                } else if (!item.isNull()) {
                    ParseDiag::Warn(u"resolvers"_s, ValidationText::tr("List items that are not text were ignored."));
                }
            }
            return lines;
        }

        // Nothing when the text is neither yes nor no.
        std::optional<bool> yesOrNo(const QString &text) {
            if (QStringList{u"true"_s, u"1"_s, u"yes"_s}.contains(text)) return true;
            if (QStringList{QString(), u"false"_s, u"0"_s, u"no"_s}.contains(text)) return false;
            return {};
        }

        QString clientIdProblem(int size, bool isClassic) {
            if (!isClassic) return Validation::Int(QString::number(size), 0, longestDnsName);
            const bool isUsual = size == 0 || size == 8;
            return isUsual ? QString() : ValidationText::tr("The classic dnstt wire always uses 8-byte client IDs.");
        }

        // How many bytes a query carries, by the core's own reckoning: what the domain leaves of the name, in base32 and without the header.
        int bytesInQuery(const dnstt &server) {
            int taken = 0;
            // Every label costs a byte for its length.
            for (const auto &label : tunnelDomain(server.domain).split(u'.', Qt::SkipEmptyParts)) taken += static_cast<int>(label.size()) + 1;
            const auto carried = [taken](int name, int header) { return std::max(name - taken, 0) * 63 / 64 * 5 / 8 - header; };
            if (server.mode != "vaydns"_L1) return carried(longestDnsName + 1, 13);
            const int name = server.max_qname_len > 0 ? std::min(server.max_qname_len, longestDnsName) : server.dnstt_compat ? longestDnsName : 101;
            const int clientId = server.client_id_size > 0 ? server.client_id_size : 2;
            return carried(name, server.dnstt_compat ? 13 : clientId + 1);
        }

        QString queryProblem(const dnstt &server) {
            const bool isVayDns = server.mode == "vaydns"_L1;
            const int bytes = bytesInQuery(server), needed = isVayDns ? 25 : 80;
            if (bytes >= needed) return {};
            const auto message = isVayDns
                ? ValidationText::tr("Each query would carry %1 bytes, fewer than the %2 the tunnel needs: use a shorter domain or a longer maximum QNAME length.")
                : ValidationText::tr("Each query would carry %1 bytes, fewer than the %2 the tunnel needs: use a shorter domain.");
            return message.arg(std::max(bytes, 0)).arg(needed);
        }

        // An empty value stands for the core's own.
        QString keepaliveProblem(const QString &idle, const QString &keepalive, bool isClassic) {
            const auto length = [](const QString &text, const QString &usual) {
                const auto given = text.trimmed();
                return Validation::ParseDurationNs(given.isEmpty() ? usual : given).value_or(0);
            };
            const auto quiet = length(idle, isClassic ? u"2m"_s : u"10s"_s), between = length(keepalive, isClassic ? u"10s"_s : u"2s"_s);
            // What is no duration at all is reported by itself.
            if (quiet <= 0 || between <= 0 || between < quiet) return {};
            return ValidationText::tr("The keepalive interval must be shorter than the idle timeout.");
        }
    }

    namespace Checks {
        QString DnsttRecordType(const QString &type, bool isClassic) {
            static const QStringList types{u"txt"_s, u"null"_s, u"cname"_s, u"a"_s, u"aaaa"_s, u"mx"_s, u"ns"_s, u"srv"_s, u"caa"_s};
            if (const auto message = Validation::OneOf(type, types); !message.isEmpty()) return message;
            const bool isUsable = !isClassic || type.isEmpty() || type == "txt"_L1;
            return isUsable ? QString() : ValidationText::tr("The classic dnstt wire only uses TXT records.");
        }

        QString DnsttRate(double rate) {
            if (!std::isfinite(rate)) return ValidationText::tr("Must be a number.");
            return rate < 0 ? ValidationText::tr("Must not be negative.") : QString();
        }
    }

    bool dnstt::readLink(const Wire::LinkIn &from) {
        const auto &link = from.raw();
        if (isTooLong(link)) return false;
        if (link.startsWith("slipnet://"_L1)) return readSlipNet(link);
        if (link.startsWith("slipnet-"_L1)) {
            ParseDiag::Error(u"link"_s, ValidationText::tr("Encrypted SlipNet links cannot be read: export the profile from SlipNet without encryption."));
            return false;
        }
        return readDnst(link);
    }

    bool dnstt::readDnst(const QString &link) {
        const auto opened = openDnst(link);
        if (!opened) return false;
        mode = opened->transport;
        if (mode != "dnstt"_L1 && !isVayDns()) {
            ParseDiag::Error(u"mode"_s, ValidationText::tr("This DNS tunnel type is not supported."), mode);
            return false;
        }
        name = opened->tag;
        domain = tunnelDomain(opened->domain);
        public_key = LowerName(opened->params.value(u"pubkey"_s));
        // The others are not for DNSTT.
        if (isVayDns()) readVayDns(opened->params);
        if (!readBackend(*opened)) return false;
        if (opened->hasResolvers) takeResolvers(opened->resolvers, ResolverFlavor::Dnstt);
        return true;
    }

    void dnstt::readVayDns(const QHash<QString, QString> &given) {
        const auto isYes = LowerName(given.value(u"dnstt-compat"_s));
        const auto choice = yesOrNo(isYes);
        if (AcceptOptional(u"dnstt_compat"_s, choice ? QString() : ValidationText::tr("Use true or false."), isYes)) dnstt_compat = *choice;

        const auto type = LowerName(given.value(u"record-type"_s));
        if (AcceptOptional(u"record_type"_s, Checks::DnsttRecordType(type, isClassic()), type)) record_type = type;

        const auto size = given.value(u"clientid-size"_s).trimmed();
        auto problem = Validation::Int(size, 0, longestDnsName);
        if (problem.isEmpty()) problem = clientIdProblem(size.toInt(), isClassic());
        if (AcceptOptional(u"client_id_size"_s, problem, size)) client_id_size = size.toInt();

        const auto readDuration = [&](const QString &key, const QString &field, QString &into) {
            const auto text = given.value(key).trimmed();
            if (AcceptOptional(field, TunnelDuration()(text), text)) into = text;
        };
        readDuration(u"idle-timeout"_s, u"idle_timeout"_s, idle_timeout);
        readDuration(u"keepalive"_s, u"keepalive_interval"_s, keepalive_interval);
    }

    bool dnstt::readBackend(const DnstLink &link) {
        const auto user = link.params.value(u"user"_s), password = link.params.value(u"password"_s);
        if (link.backend.isEmpty()) {
            ParseDiag::Error(u"backend"_s, ValidationText::tr("The link does not name the service behind the tunnel."));
            return false;
        }
        if (link.backend == "socks"_L1) {
            socks_username = user;
            socks_password = password;
        } else if (link.backend == "ssh"_L1) {
            ssh_user = user;
            ssh_password = password;
            ssh_private_key = link.params.value(u"pk"_s);
        } else if (link.backend == "shadowsocks"_L1) {
            ss_method = LowerName(link.params.value(u"method"_s));
            ss_password = password;
        } else if (link.backend == "custom"_L1) {
            return true;
        } else {
            ParseDiag::Error(u"backend"_s, ValidationText::tr("This service behind the tunnel is not supported."), link.backend);
            return false;
        }
        backend = link.backend;
        return true;
    }

    bool dnstt::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "dnstt"_L1) return false;
        DnsTunnelServer::readSaved(object);
        dnsttSettings().read(*this, object);
        if (mode.isEmpty()) mode = u"dnstt"_s;
        rps = object.value("rps"_L1).toDouble();
        tcp_fallback = object.value("tcp_fallback"_L1).toBool();
        if (object.contains("resolvers"_L1)) {
            takeResolvers(resolverLines(object.value("resolvers"_L1), tcp_fallback), ResolverFlavor::Dnstt);
        }

        auto found = dnsttBackendNames;
        found.removeIf([&object](const QString &name) { return !object.value(name).isObject(); });
        if (found.size() > 1) ParseDiag::Error(u"backend"_s, ValidationText::tr("Use only one of socks, shadowsocks and ssh."), found.join(", "_L1));
        backend = found.value(0);
        auto options = object.value(backend).toObject();
        // sing-box also takes an object with a switch of its own.
        const auto udp = options.value("udp_over_tcp"_L1);
        if (udp.isObject()) options.insert("udp_over_tcp"_L1, udp["enabled"_L1]);
        backendSettings(backend).read(*this, options);
        SshKeys::DropEmpty(ssh_host_key);
        SshKeys::DropEmpty(ssh_host_key_algorithms);
        return true;
    }

    QString dnstt::link() const {
        DnstLink out;
        out.tag = name;
        out.domain = domain;
        out.transport = isVayDns() ? u"vaydns"_s : u"dnstt"_s;
        out.backend = backend.isEmpty() ? u"custom"_s : backend;
        auto &params = out.params;
        // An empty one is not written.
        params.insert(u"pubkey"_s, LowerName(public_key));
        if (isVayDns()) {
            params.insert(u"record-type"_s, record_type);
            params.insert(u"dnstt-compat"_s, dnstt_compat ? u"true"_s : QString());
            params.insert(u"clientid-size"_s, client_id_size > 0 ? QString::number(client_id_size) : QString());
            params.insert(u"idle-timeout"_s, idle_timeout.trimmed());
            params.insert(u"keepalive"_s, keepalive_interval.trimmed());
        }
        const auto key = backend == "ssh"_L1 ? ssh_private_key.trimmed() : QString();
        if (backend == "socks"_L1) params.insert({{u"user"_s, socks_username}, {u"password"_s, socks_password}});
        if (backend == "shadowsocks"_L1) params.insert({{u"method"_s, ss_method}, {u"password"_s, ss_password}});
        if (backend == "ssh"_L1) params.insert({{u"user"_s, ssh_user}, {u"password"_s, ssh_password}, {u"pk"_s, key}});
        // The readable form has no room for every kind of key.
        return EncodeDnstLink(out, !key.isEmpty() && DnstPrivateKeyParam(key).isEmpty());
    }

    QJsonObject dnstt::settings(bool isForCore) const {
        const auto put = [&](const Wire::Table<dnstt> &table, QJsonObject &into) { isForCore ? table.build(*this, into) : table.write(*this, into); };
        QJsonObject object;
        put(dnsttSettings(), object);
        if (rps > 0) object.insert("rps"_L1, rps);
        if (!dnsttBackendNames.contains(backend)) return object;
        QJsonObject options;
        put(backendSettings(backend), options);
        // Even an empty one says that there is this service.
        object.insert(backend, options);
        return object;
    }

    QJsonObject dnstt::saved() const {
        auto object = Wire::Typed(u"dnstt"_s, DnsTunnelServer::saved());
        mergeJsonObjects(object, settings(false));
        if (tcp_fallback) object.insert("tcp_fallback"_L1, true);
        return object;
    }

    QJsonObject dnstt::identity() const {
        QJsonObject object{{u"type"_s, u"dnstt"_s}, {u"mode"_s, mode}, {u"domain"_s, domain.toLower()}, {u"public_key"_s, LowerName(public_key)}};
        if (isVayDns() && dnstt_compat) object.insert("dnstt_compat"_L1, true);
        if (backend.isEmpty()) return object;
        QJsonObject service{{u"type"_s, backend}};
        if (backend == "socks"_L1) service.insert("username"_L1, socks_username);
        if (backend == "shadowsocks"_L1) service.insert("method"_L1, ss_method);
        if (backend == "ssh"_L1) service.insert("user"_L1, ssh_user);
        object.insert("backend"_L1, service);
        return object;
    }

    BuildResult dnstt::build() const {
        Wire::CoreObject core(u"dnstt"_s, Server::build());
        core.merge({settings(true), {}});
        auto [asked, error, skipped] = builtResolvers(isVayDns() ? ResolverFlavor::VayDns : ResolverFlavor::Dnstt);
        for (auto &&item : asked) {
            auto resolver = item.toObject();
            if (!tcp_fallback || resolver.value("type"_L1) != "udp"_L1) continue;
            resolver.insert("tcp_fallback"_L1, true);
            item = resolver;
        }
        core.merge({QJsonObject{{u"resolvers"_s, asked}}, error});
        return core.result();
    }

    QString dnstt::typeName() const {
        return isVayDns() ? u"VayDNS"_s : u"DNSTT"_s;
    }

    SecurityInfo dnstt::security() const {
        return {.label = QObject::tr("Encrypted"), .level = SecurityLevel::Secure};
    }

    void dnstt::check(Validation::Issues &into) const {
        DnsTunnelServer::check(into);
        dnsttSettings().check(*this, into);
        checkTunnel(into);
        checkResolvers(into, &Configs::Checks::DnsttResolverLine);
        checkBackend(into);
    }

    void dnstt::checkTunnel(Validation::Issues &into) const {
        const auto report = [&into](const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({Validation::Severity::Error, field, message, value});
        };
        const auto domainProblem = Configs::Checks::DnsTunnelDomain(domain);
        report(u"domain"_s, domainProblem.isEmpty() ? queryProblem(*this) : domainProblem, domain);
        const bool isKey = Validation::Hex(public_key.trimmed(), 64, 64, true, Validation::Empty::Required).isEmpty();
        if (!isKey) report(u"public_key"_s, ValidationText::tr("Use the server's public key: 64 hexadecimal digits, as the server prints it."));
        report(u"record_type"_s, Checks::DnsttRecordType(record_type, isClassic()), record_type);
        report(u"client_id_size"_s, clientIdProblem(client_id_size, isClassic()), QString::number(client_id_size));
        report(u"rps"_s, Checks::DnsttRate(rps), QString::number(rps));
        report(u"keepalive_interval"_s, keepaliveProblem(idle_timeout, keepalive_interval, isClassic()), keepalive_interval);
    }

    void dnstt::checkBackend(Validation::Issues &into) const {
        using Validation::Severity;
        const auto report = [&into](Severity severity, const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({severity, field, message, value});
        };
        if (backend.isEmpty()) {
            report(Severity::Warning, u"backend"_s, ValidationText::tr("Without a backend, only a profile chained over this one can use the tunnel."));
        } else if (backend == "shadowsocks"_L1) {
            report(Severity::Error, u"ss_method"_s, Checks::ShadowsocksMethod(ss_method), ss_method);
            report(Severity::Error, u"ss_password"_s, Checks::ShadowsocksPassword(ss_method, ss_password));
        } else if (backend == "ssh"_L1) {
            SshKeys::Check({ssh_password, ssh_private_key, ssh_private_key_path, ssh_host_key, ssh_client_version}, u"ssh_"_s, into);
        }
    }
} // namespace Configs
