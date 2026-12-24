// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/files/VpnFiles.h"

#include "include/configs/files/VpnFileParts.h"
#include "include/configs/outbounds/openconnect.h"
#include "include/validation/Validation.h"

#include <QObject>

#include <algorithm>
#include <climits>
#include <optional>

namespace Configs::OpenConnectFile {
    namespace {
        // What is known while the options are read.
        struct Reading {
            openconnect &out;
            const VpnFile::Remarks &remarks;
            QString userGroup;
            QString refusal; // why the profile cannot be used
        };

        // ---- Options that fill one field of the profile or of its TLS part ----

        template <class T> T &fieldOf(Reading &file, T openconnect::*field) { return file.out.*field; }
        template <class T> T &fieldOf(Reading &file, T OpenConnectTLS::*field) { return (*file.out.tls).*field; }

        template <auto field> void takeText(Reading &file, const QString &, const QString &value) { fieldOf(file, field) = value; }
        template <auto field> void switchOn(Reading &file, const QString &, const QString &) { fieldOf(file, field) = true; }

        template <auto field, int most> void takeNumber(Reading &file, const QString &option, const QString &value) {
            if (file.remarks.accept(option, value, Validation::Int(value, 0, most))) fieldOf(file, field) = value.toInt();
        }

        template <auto field> void takeDuration(Reading &file, const QString &option, const QString &value) {
            fieldOf(file, field) = file.remarks.duration(option, value);
        }

        // ---- The server ----

        // The path of an address is the user group, but the one given by name goes first, wherever it stands.
        void takeAddress(Reading &file, const QString &, const QString &address) {
            file.out.SetServerUrl(address);
            if (!file.userGroup.isEmpty()) file.out.server_path = file.userGroup;
        }

        void takeUserGroup(Reading &file, const QString &, const QString &group) {
            file.userGroup = group;
            file.out.server_path = group;
        }

        void takeProtocol(Reading &file, const QString &, const QString &protocol) {
            static const QStringList spoken{"anyconnect", "nc", "gp", "pulse", "f5", "fortinet"};
            const auto flavor = protocol.toLower();
            if (spoken.contains(flavor)) {
                file.out.flavor = flavor;
                return;
            }
            // With the usual protocol instead, the profile would look fine and never connect.
            file.refusal = QObject::tr("The OpenConnect protocol \"%1\" is not supported; use anyconnect, nc, gp, pulse, f5 or fortinet.").arg(protocol);
        }

        void takeJuniper(Reading &file, const QString &, const QString &) { file.out.flavor = QStringLiteral("nc"); }

        void addFingerprint(Reading &file, const QString &, const QString &fingerprint) {
            if (!fingerprint.isEmpty()) file.out.tls->peer_fingerprint << fingerprint;
        }

        // ---- The connection ----

        void takeLocalPort(Reading &file, const QString &option, const QString &port) {
            if (file.remarks.accept(option, port, Validation::Port(port))) file.out.dtls_local_port = port.toInt();
        }

        void takeCompression(Reading &file, const QString &, const QString &value) {
            const auto mode = value.toLower();
            if (mode == QLatin1String("none")) file.out.compression_disabled = true;
            else if (mode == QLatin1String("stateless") || mode == QLatin1String("all")) file.out.compression_mode = mode;
            else file.remarks.add(QObject::tr("Unknown compression mode, ignored: %1").arg(value));
        }

        void takeDeadPeerInterval(Reading &file, const QString &option, const QString &value) {
            constexpr qint64 shortestNs = 2'000'000'000;
            const auto interval = file.remarks.duration(option, value);
            const auto ns = Validation::ParseDurationNs(interval).value_or(0);
            const bool tooShort = ns > 0 && ns < shortestNs;
            // The core would do the same without a word.
            if (tooShort) file.remarks.add(QObject::tr("Raised %1 %2 to 2s, the shortest interval the endpoint uses.").arg(option, value));
            file.out.dpd_interval = tooShort ? QStringLiteral("2s") : interval;
        }

        void noteProxy(Reading &file, const QString &option, const QString &) {
            file.remarks.add(QObject::tr("Configure a proxy through FenOsa's chain instead, ignored: %1").arg(option));
        }

        // ---- What the server is told, and signing in ----

        void takeSystem(Reading &file, const QString &, const QString &value) {
            static const QStringList known{"linux", "linux-64", "win", "mac-intel", "android", "apple-ios"};
            const auto system = value.toLower();
            if (known.contains(system)) file.out.reported_os = system;
            else file.remarks.add(QObject::tr("Unknown reported OS, ignored: %1").arg(value));
        }

        void takeCsdWrapper(Reading &file, const QString &, const QString &path) { file.out.csd->wrapper_path = path; }

        void takeTokenMode(Reading &file, const QString &, const QString &value) {
            static const QHash<QString, QString> coreNames{
                {"rsa", "stoken"}, {"stoken", "stoken"}, {"totp", "totp"}, {"hotp", "hotp"}, {"oidc", "oidc"},
            };
            const auto mode = coreNames.value(value.toLower());
            if (!mode.isEmpty()) file.out.token->mode = mode;
            else file.remarks.add(QObject::tr("Unsupported token mode, ignored: %1").arg(value));
        }

        // The secret itself, or @ and the file it is in.
        void takeTokenSecret(Reading &file, const QString &, const QString &value) {
            if (value.startsWith(u'@')) file.out.token->secret_path = value.sliced(1);
            else file.out.token->secret = value;
        }

        // FORM:OPTION=VALUE
        void addFormEntry(Reading &file, const QString &, const QString &text) {
            const auto colon = text.indexOf(u':');
            const auto equals = text.indexOf(u'=', colon + 1);
            if (colon < 0 || equals < 0) {
                file.remarks.add(QObject::tr("Expected --form-entry=FORM:OPTION=VALUE, ignored: %1").arg(text));
                return;
            }
            const auto entry = std::make_shared<OpenConnectFormEntry>();
            entry->form_id = text.first(colon);
            entry->name = text.sliced(colon + 1, equals - colon - 1);
            entry->value = text.sliced(equals + 1);
            file.out.form_entries << entry;
        }

        void skip(Reading &, const QString &, const QString &) {}

        // ---- Who reads what ----

        enum class Takes { Nothing, Value };

        struct Option {
            const char *names;
            Takes takes;
            void (*read)(Reading &file, const QString &option, const QString &value);
        };

        constexpr Option options[] = {
            {"server", Takes::Value, takeAddress},
            {"usergroup", Takes::Value, takeUserGroup},
            {"protocol", Takes::Value, takeProtocol},
            {"juniper", Takes::Nothing, takeJuniper},

            {"user", Takes::Value, takeText<&openconnect::username>},
            {"authgroup", Takes::Value, takeText<&openconnect::auth_group>},
            {"cookie", Takes::Value, takeText<&openconnect::cookie>},
            {"form-entry", Takes::Value, addFormEntry},
            {"token-mode", Takes::Value, takeTokenMode},
            {"token-secret", Takes::Value, takeTokenSecret},
            {"no-passwd", Takes::Nothing, switchOn<&openconnect::password_authentication_disabled>},
            {"no-external-auth", Takes::Nothing, switchOn<&openconnect::external_auth_disabled>},
            {"no-xmlpost", Takes::Nothing, switchOn<&openconnect::xml_post_disabled>},

            {"certificate", Takes::Value, takeText<&OpenConnectTLS::client_certificate_path>},
            {"sslkey", Takes::Value, takeText<&OpenConnectTLS::client_key_path>},
            {"key-password", Takes::Value, takeText<&OpenConnectTLS::client_key_password>},
            {"mca-certificate", Takes::Value, takeText<&OpenConnectTLS::mca_certificate_path>},
            {"mca-key", Takes::Value, takeText<&OpenConnectTLS::mca_key_path>},
            {"mca-key-password", Takes::Value, takeText<&OpenConnectTLS::mca_key_password>},
            {"cafile", Takes::Value, takeText<&OpenConnectTLS::certificate_authority_path>},
            {"servercert", Takes::Value, addFingerprint},
            {"no-system-trust", Takes::Nothing, switchOn<&OpenConnectTLS::system_trust_disabled>},
            {"sni", Takes::Value, takeText<&OpenConnectTLS::server_name>},
            {"pfs", Takes::Nothing, switchOn<&openconnect::pfs>},
            {"allow-insecure-crypto", Takes::Nothing, switchOn<&openconnect::allow_insecure_crypto>},

            {"useragent user-agent", Takes::Value, takeText<&openconnect::user_agent>},
            {"version-string", Takes::Value, takeText<&openconnect::version>},
            {"local-hostname localname", Takes::Value, takeText<&openconnect::local_hostname>},
            {"os", Takes::Value, takeSystem},
            {"csd-wrapper", Takes::Value, takeCsdWrapper},

            {"no-dtls", Takes::Nothing, switchOn<&openconnect::no_udp>},
            {"dtls-local-port", Takes::Value, takeLocalPort},
            {"disable-ipv6", Takes::Nothing, switchOn<&openconnect::ipv6_disabled>},
            {"no-http-keepalive", Takes::Nothing, switchOn<&openconnect::http_keepalive_disabled>},
            {"compression", Takes::Value, takeCompression},
            {"no-compression", Takes::Nothing, switchOn<&openconnect::compression_disabled>},
            {"mtu", Takes::Value, takeNumber<&openconnect::mtu, 65535>},
            {"base-mtu", Takes::Value, takeNumber<&openconnect::base_mtu, 65535>},
            {"queue-len", Takes::Value, takeNumber<&openconnect::queue_length, INT_MAX>},
            {"dpd force-dpd", Takes::Value, takeDeadPeerInterval},
            {"reconnect-timeout", Takes::Value, takeDuration<&openconnect::reconnect_timeout>},
            {"force-trojan", Takes::Value, takeDuration<&openconnect::trojan_interval>},
            {"proxy proxy-auth http-auth", Takes::Value, noteProxy},

            // About the program itself, its output or the system, which are FenOsa's business here.
            {"cert-expire-warning config csd-user gnutls-priority interface key-type pid-file resolve script setuid xmlconfig", Takes::Value, skip},
            {"authenticate background cookie-on-stdin cookieonly deflate dump-http-traffic gnutls-debug help key-password-from-fsid libproxy "
             "no-deflate no-proxy non-inter passtos passwd-on-stdin printcookie quiet script-tun syslog timestamp verbose version",
             Takes::Nothing, skip},
        };

        // Null for an unknown one.
        const Option *optionNamed(const QString &name) {
            static const auto known = VpnFile::ByName(options);
            return known.value(name);
        }

        // Empty for an unknown letter.
        QString nameOfLetter(QChar letter) {
            static const QHash<QChar, QString> names{
                {u'b', "background"}, {u'C', "cookie"}, {u'c', "certificate"}, {u'e', "cert-expire-warning"}, {u'F', "form-entry"},
                {u'g', "usergroup"}, {u'h', "help"}, {u'i', "interface"}, {u'k', "sslkey"}, {u'l', "syslog"}, {u'm', "mtu"},
                {u'P', "proxy"}, {u'p', "key-password"}, {u'Q', "queue-len"}, {u'q', "quiet"}, {u'S', "script-tun"}, {u's', "script"},
                {u't', "token-mode"}, {u'U', "setuid"}, {u'u', "user"}, {u'V', "version"}, {u'v', "verbose"}, {u'x', "xmlconfig"},
            };
            return names.value(letter);
        }

        // ---- The command line ----

        // --name, --name=value or --name value; `text` is without the dashes, `rest` are the words that follow.
        void readLongOption(Reading &file, const QString &text, QStringList &rest) {
            const auto equals = text.indexOf(u'=');
            const auto name = equals < 0 ? text : text.first(equals);
            const auto *option = optionNamed(name);
            // The next word may be the value of an unknown option too, but never the last one: that is the server.
            const bool nextIsValue = option != nullptr ? option->takes == Takes::Value && !rest.isEmpty()
                                                       : rest.size() > 1 && !rest.constFirst().startsWith(u'-');
            std::optional<QString> value;
            if (equals >= 0) value = text.sliced(equals + 1);
            else if (nextIsValue) value = rest.takeFirst();

            if (option != nullptr) option->read(file, name, value.value_or(QString()));
            else file.remarks.add(QObject::tr("Unknown OpenConnect option, ignored: %1").arg(value ? name + u'=' + *value : name));
        }

        // -v, -uname, -u name, or several in one word: -bvu name
        void readLetters(Reading &file, const QString &letters, QStringList &rest) {
            for (qsizetype at = 0; at < letters.size(); ++at) {
                const auto name = nameOfLetter(letters[at]);
                if (name.isEmpty()) {
                    file.remarks.add(QObject::tr("Unknown OpenConnect option, ignored: -%1").arg(letters[at]));
                    return;
                }
                const auto *option = optionNamed(name);
                if (option->takes == Takes::Nothing) {
                    option->read(file, name, {});
                    continue;
                }
                auto value = letters.sliced(at + 1);
                if (value.isEmpty() && !rest.isEmpty()) value = rest.takeFirst();
                option->read(file, name, value);
                return;
            }
        }

        void readArguments(Reading &file, QStringList arguments) {
            while (!arguments.isEmpty()) {
                const auto word = arguments.takeFirst();
                if (word.startsWith(QLatin1String("--"))) readLongOption(file, word.sliced(2), arguments);
                else if (word.size() > 1 && word.startsWith(u'-')) readLetters(file, word.sliced(1), arguments);
                else takeAddress(file, {}, word);
            }
        }

        // "openconnect", also with its folder. An address may end the same way: vpn.example.com/openconnect
        bool isProgram(const QString &word) {
            const bool isPath = word.startsWith(u'/') || word.startsWith(u'.') || word.startsWith(u'~');
            return word == QLatin1String("openconnect") || (isPath && word.endsWith(QLatin1String("/openconnect"))) ||
                   word.endsWith(QLatin1String("openconnect.exe"));
        }

        // The words after the program; nothing when the text is no command line.
        std::optional<QStringList> argumentsOfCommand(const QString &text) {
            QStringList lines;
            for (auto line : text.split(u'\n')) {
                line = line.trimmed();
                lines << (line.endsWith(u'\\') ? line.chopped(1) : line);
            }
            const auto words = VpnFile::Words(lines.join(u'\n'));
            const auto first = words.value(0);
            if (first == QLatin1String("sudo")) {
                const auto program = std::find_if(words.cbegin(), words.cend(), isProgram);
                if (program == words.cend()) return {};
                return words.sliced(std::distance(words.cbegin(), program) + 1);
            }
            if (isProgram(first)) return words.sliced(1);
            if (first.startsWith(u'-') || first.startsWith(QLatin1String("openconnect"))) return words;
            return {};
        }

        // ---- The config file: an option in each line, without the dashes ----

        // The same as an argument. The name ends at a blank or at '=', and the value begins behind both.
        QString argumentOf(const QString &line) {
            const auto isBreak = [](QChar c) { return c == u'=' || c.isSpace(); };
            const auto length = std::distance(line.cbegin(), std::find_if(line.cbegin(), line.cend(), isBreak));
            const auto name = line.first(length);
            auto rest = QStringView(line).sliced(length).trimmed();
            const bool assigned = rest.startsWith(u'=');
            if (assigned) rest = rest.sliced(1);
            const auto value = VpnFile::Words(rest).join(u' ');
            // A lone word that is no option is the address of the server.
            const bool isOption = assigned || !value.isEmpty() || optionNamed(name) != nullptr;
            return isOption ? QStringLiteral("--") + name + u'=' + value : name;
        }

        QStringList argumentsInFile(const QString &text) {
            QStringList arguments;
            for (const auto &line : text.split(u'\n')) {
                if (!VpnFile::Words(line).isEmpty()) arguments << argumentOf(line.trimmed());
            }
            return arguments;
        }

        // ---- The whole text ----

        bool isXml(const QString &text) {
            return text.startsWith(QLatin1String("<?xml")) || text.contains(QLatin1String("<AnyConnectProfile")) ||
                   text.contains(QLatin1String("<ServerList"));
        }

        // Fills file.refusal if the profile cannot be used.
        void readText(Reading &file, const QString &text) {
            auto &out = file.out;
            out.tls->peer_fingerprint.clear();
            out.form_entries.clear();

            const auto command = argumentsOfCommand(text);
            const auto arguments = command ? *command : argumentsInFile(text);
            if (!command && arguments.isEmpty()) {
                file.refusal = QObject::tr("No OpenConnect options found.");
                return;
            }
            readArguments(file, arguments);
            if (!file.refusal.isEmpty()) return;
            if (out.server.isEmpty()) {
                file.refusal = QObject::tr("No OpenConnect server address found.");
                return;
            }
            if (out.name.isEmpty()) out.name = out.server;

            // The core refuses a value next to the file it could come from.
            if (!out.tls->client_certificate.isEmpty()) out.tls->client_certificate_path.clear();
            if (!out.tls->client_key.isEmpty()) out.tls->client_key_path.clear();
            if (!out.tls->certificate_authority.isEmpty()) out.tls->certificate_authority_path.clear();
            if (!out.token->secret.isEmpty()) out.token->secret_path.clear();
        }
    }
}

namespace Configs {
    bool ParseOpenConnectProfile(const QString &text, openconnect &out, QStringList *problems) {
        const VpnFile::Remarks remarks(problems);
        const auto body = text.trimmed();
        if (OpenConnectFile::isXml(body)) return VpnFile::ReadAnyConnectHost(body, out, remarks);

        OpenConnectFile::Reading file{.out = out, .remarks = remarks};
        if (body.isEmpty()) file.refusal = QObject::tr("Empty OpenConnect profile.");
        else OpenConnectFile::readText(file, body);
        if (!file.refusal.isEmpty()) remarks.add(file.refusal);
        return file.refusal.isEmpty();
    }
}
