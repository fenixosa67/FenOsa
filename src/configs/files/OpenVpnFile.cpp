// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/files/VpnFiles.h"

#include "include/configs/files/VpnFileParts.h"
#include "include/configs/outbounds/openvpn.h"
#include "include/validation/Validation.h"

#include <QHostAddress>
#include <QObject>
#include <QStringTokenizer>

#include <climits>
#include <optional>
#include <type_traits>
#include <utility>

namespace Configs::OpenVpnFile {
    namespace {
        // A directive with the words after it, or a <block> with its lines.
        struct Entry {
            QString name;
            QStringList values;
            bool block = false;

            [[nodiscard]] bool has(qsizetype index) const { return index < values.size(); }
            [[nodiscard]] QString value(qsizetype index = 0) const { return values.value(index); } // empty when it is not there
        };

        struct Remote {
            QString host;
            int port = 0;
            QString network;
        };

        // What is known while the file is read. Things that depend on several directives wait here for the end.
        struct Reading {
            openvpn &out;
            const VpnFile::Remarks &remarks;
            QString refusal; // why the file cannot be used; nothing is read after that
            QString title;
            QList<Remote> remotes;
            int port = 0; // for the remotes that name none
            QString keyDirection;
            QString oldCipher; // of `cipher`, which newer files replace with `data-ciphers`
            QString localAddress, secondAddress; // of `ifconfig`; the second is a mask or the other end
            QString certificateSwitch; // the directive that turns the client certificate off
        };

        // ---- The text ----

        std::optional<Entry> directiveIn(const QString &line) {
            auto words = VpnFile::Words(line);
            if (words.isEmpty()) return {};
            const auto name = words.takeFirst();
            return Entry{name, words};
        }

        // "ca" for "<ca>"; empty when no block begins here.
        QString blockNameIn(const QString &line) {
            if (line.size() < 3 || !line.startsWith(u'<') || !line.endsWith(u'>') || line.startsWith(QLatin1String("</"))) return {};
            return line.sliced(1, line.size() - 2).trimmed();
        }

        void dropBlankEnds(QStringList &lines) {
            while (!lines.isEmpty() && lines.constLast().isEmpty()) lines.removeLast();
            while (!lines.isEmpty() && lines.constFirst().isEmpty()) lines.removeFirst();
        }

        QList<Entry> entriesIn(const QString &text) {
            QList<Entry> entries;
            std::optional<Entry> block;
            QString begun; // a line that ends in a backslash goes on in the next one
            const auto endBlock = [&] {
                dropBlankEnds(block->values);
                entries << *std::exchange(block, std::nullopt);
            };
            const auto endLine = [&] {
                if (const auto entry = directiveIn(std::exchange(begun, {}))) entries << *entry;
            };
            for (auto line : text.split(u'\n')) {
                line = line.remove(u'\r').trimmed();
                if (block) {
                    if (line == QStringLiteral("</%1>").arg(block->name)) endBlock();
                    else block->values << line;
                    continue;
                }
                if (const auto name = begun.isEmpty() ? blockNameIn(line) : QString(); !name.isEmpty()) {
                    block = Entry{name, {}, true};
                    continue;
                }
                const bool goesOn = line.endsWith(u'\\') && !line.endsWith(QLatin1String("\\\\"));
                begun += goesOn ? line.chopped(1) + u' ' : line;
                if (!goesOn) endLine();
            }
            if (block) endBlock();
            endLine();
            return entries;
        }

        // OpenVPN Connect keeps the name of a profile in a comment.
        QString titleIn(const QString &text) {
            constexpr QLatin1String mark("OVPN_FRIENDLY_PROFILE_NAME=");
            QString title;
            for (QStringView line : QStringTokenizer{text, u'\n'}) {
                line = line.trimmed();
                if (!line.startsWith(u'#')) continue;
                line = line.sliced(1).trimmed();
                if (line.startsWith(mark)) title = line.sliced(mark.size()).trimmed().toString();
            }
            return title;
        }

        // ---- Values ----

        // The core's name of a transport; empty for an unknown one and for those of a server.
        QString networkOf(const QString &proto) {
            auto network = proto.toLower();
            if (network.startsWith(QLatin1String("tcp")) && network.endsWith(QLatin1String("-client"))) network.chop(7);
            return openvpnNetworks.contains(network) ? network : QString();
        }

        QString directionOf(const QString &number) {
            if (number == QLatin1String("1")) return QStringLiteral("client");
            return number == QLatin1String("0") ? QStringLiteral("server") : QString();
        }

        // From address/bits or address/mask; empty when it is neither.
        QString subnetOf(const QString &text) {
            const auto [address, bits] = QHostAddress::parseSubnet(text);
            return address.isNull() || bits < 0 ? QString() : address.toString() + u'/' + QString::number(bits);
        }

        // A word for an address that is known only while connected.
        bool isSymbolic(const QString &address) {
            static const QStringList words{"vpn_gateway", "net_gateway", "remote_host", "default", "dhcp"};
            return words.contains(address);
        }

        // The file a directive names; empty when the content follows in a block.
        QString pathIn(const Entry &entry) { return entry.value() == QLatin1String("[inline]") ? QString() : entry.value(); }

        // host [port] [transport], the last two in either order.
        Remote remoteIn(const Entry &entry) {
            Remote remote{.host = entry.value()};
            for (const auto &word : entry.values.mid(1, 2)) {
                bool isNumber = false;
                const auto port = word.toInt(&isNumber);
                if (isNumber && port > 0) remote.port = port;
                else if (const auto network = networkOf(word); !network.isEmpty()) remote.network = network;
            }
            return remote;
        }

        // ---- Directives that fill one field of the profile or of its TLS part ----

        template <class T> T &fieldOf(Reading &file, T openvpn::*field) { return file.out.*field; }
        template <class T> T &fieldOf(Reading &file, T OpenVPNTLS::*field) { return (*file.out.tls).*field; }

        template <auto field> void takeText(Reading &file, const Entry &entry) { fieldOf(file, field) = entry.value(); }
        template <auto field> void takeUpper(Reading &file, const Entry &entry) { fieldOf(file, field) = entry.value().trimmed().toUpper(); }
        template <auto field> void takeLower(Reading &file, const Entry &entry) { fieldOf(file, field) = entry.value().toLower(); }
        template <auto field> void takeAll(Reading &file, const Entry &entry) { fieldOf(file, field) = entry.values; }
        template <auto field> void switchOn(Reading &file, const Entry &) { fieldOf(file, field) = true; }

        template <auto field> void takePath(Reading &file, const Entry &entry) {
            if (const auto path = pathIn(entry); !path.isEmpty()) fieldOf(file, field) = path;
        }

        template <auto field, qint64 most> void takeNumber(Reading &file, const Entry &entry) {
            auto &number = fieldOf(file, field);
            if (!file.remarks.accept(entry.name, entry.value(), Validation::Int(entry.value(), 0, most))) return;
            number = static_cast<std::remove_reference_t<decltype(number)>>(entry.value().toLongLong());
        }

        template <auto field> void takeDuration(Reading &file, const Entry &entry) {
            fieldOf(file, field) = file.remarks.duration(entry.name, entry.value());
        }

        // For a timer that 0 turns off, which the core wants to be told in another field.
        template <auto field, auto off> void takeTimer(Reading &file, const Entry &entry) {
            if (entry.value() == QLatin1String("0")) fieldOf(file, off) = true;
            else takeDuration<field>(file, entry);
        }

        // ---- Servers ----

        void addRemote(Reading &file, const Entry &entry) {
            if (const auto remote = remoteIn(entry); !remote.host.isEmpty()) file.remotes << remote;
        }

        // <connection>: a remote with its own transport and port.
        void addConnection(Reading &file, const Entry &block) {
            Remote remote;
            QString network;
            int port = 0;
            for (const auto &line : block.values) {
                const auto inner = directiveIn(line);
                if (!inner) continue;
                if (inner->name == QLatin1String("remote")) remote = remoteIn(*inner);
                else if (inner->name == QLatin1String("proto") && inner->has(0)) network = networkOf(inner->value());
                else if ((inner->name == QLatin1String("port") || inner->name == QLatin1String("rport")) && inner->has(0)) {
                    port = inner->value().toInt();
                }
            }
            if (remote.host.isEmpty()) {
                file.remarks.add(QObject::tr("<connection> block without a remote, skipped."));
                return;
            }
            if (remote.network.isEmpty()) remote.network = network;
            if (remote.port == 0) remote.port = port;
            file.remotes << remote;
        }

        void takeTransport(Reading &file, const Entry &entry) {
            const auto proto = entry.value();
            if (const auto network = networkOf(proto); !network.isEmpty()) file.out.network = network;
            else if (proto.endsWith(QLatin1String("-server"))) file.refusal = QObject::tr("`proto %1` is a server transport.").arg(proto);
            else file.remarks.add(QObject::tr("Unknown transport: proto %1").arg(proto));
        }

        void takePort(Reading &file, const Entry &entry) {
            if (file.remarks.accept(entry.name, entry.value(), Validation::Port(entry.value()))) file.port = entry.value().toInt();
        }

        // ---- Files that are no profile for this program ----

        void refuseServer(Reading &file, const Entry &entry) {
            file.refusal = QObject::tr("This is an OpenVPN server configuration (%1), not a client profile.").arg(entry.name);
        }

        void checkMode(Reading &file, const Entry &entry) {
            if (entry.value() != QLatin1String("server")) return;
            file.refusal = QObject::tr("This is an OpenVPN server configuration (mode server), not a client profile.");
        }

        void checkDevice(Reading &file, const Entry &entry) {
            if (!entry.value().startsWith(QLatin1String("tap"))) return;
            file.refusal = QObject::tr("TAP (layer 2) tunnels are not supported; only `dev tun` profiles can be imported.");
        }

        void refusePkcs12(Reading &file, const Entry &) {
            file.refusal = QObject::tr("PKCS#12 bundles are not supported; export the CA, certificate and key as PEM.");
        }

        void refuseScramble(Reading &file, const Entry &) {
            file.refusal = QObject::tr("`scramble` is a patched OpenVPN obfuscation that the OpenVPN endpoint does not implement, so the server would refuse every connection.");
        }

        // ---- Signing in ----

        // The two lines of <auth-user-pass>.
        void takeLogin(Reading &file, const Entry &block) {
            if (block.has(0)) file.out.username = block.value(0);
            if (block.has(1)) file.out.password = block.value(1);
        }

        void noteLoginFile(Reading &file, const Entry &entry) {
            const auto path = pathIn(entry);
            if (!path.isEmpty()) file.remarks.add(QObject::tr("Credentials live in %1, which is not read.").arg(path));
        }

        void takeChallenge(Reading &file, const Entry &entry) {
            file.out.static_challenge = entry.value();
            if (entry.has(1)) file.out.static_challenge_echo = entry.value(1) == QLatin1String("1");
        }

        // OpenVPN 3 has two spellings for signing in without a client certificate, 2.x has none.
        void dropCertificate(Reading &file, const Entry &entry) { file.certificateSwitch = entry.name; }

        void takeVariable(Reading &file, const Entry &entry) {
            const auto name = entry.value(0);
            const auto value = entry.value(1);
            if (name == QLatin1String("CLIENT_CERT") && value == QLatin1String("0")) file.certificateSwitch = QStringLiteral("setenv CLIENT_CERT 0");
            else if (name == QLatin1String("FRIENDLY_NAME") && !value.isEmpty()) file.title = value;
        }

        // ---- Keys and certificates ----

        void takeKeyDirection(Reading &file, const Entry &entry) { file.keyDirection = directionOf(entry.value()); }

        void takeStaticKey(Reading &file, const Entry &entry) {
            file.out.mode = QStringLiteral("static_key");
            if (entry.block) {
                file.out.static_key = entry.values;
                return;
            }
            takePath<&openvpn::static_key_path>(file, entry);
            if (entry.has(1)) file.keyDirection = directionOf(entry.value(1));
        }

        // tls-auth, tls-crypt and tls-crypt-v2; only the first has a direction.
        void takeControlKey(Reading &file, const Entry &entry) {
            auto &wrap = *file.out.tls->control_wrap;
            wrap.type = QString(entry.name).replace(u'-', u'_');
            if (entry.block) {
                wrap.key = entry.values;
                return;
            }
            if (const auto path = pathIn(entry); !path.isEmpty()) wrap.key_path = path;
            if (entry.name == QLatin1String("tls-auth") && entry.has(1)) file.keyDirection = directionOf(entry.value(1));
        }

        void takeRevocations(Reading &file, const Entry &entry) {
            const auto path = pathIn(entry);
            if (path.isEmpty()) return;
            file.out.tls->crl_path = path;
            if (entry.value(1) == QLatin1String("dir")) {
                file.remarks.add(QObject::tr("A hash-directory CRL is not supported; point `crl-verify` at a PEM or DER file."));
            }
        }

        void addFingerprint(Reading &file, const QString &text) {
            const auto hex = Checks::OpenVPNNormalizeFingerprint(text);
            if (!hex.isEmpty() && Checks::OpenVPNFingerprint(hex).isEmpty()) file.out.tls->peer_fingerprint << hex;
            else file.remarks.add(QObject::tr("Ignored an unreadable peer fingerprint: %1").arg(text));
        }

        void takeFingerprint(Reading &file, const Entry &entry) { addFingerprint(file, entry.value()); }

        void takeFingerprints(Reading &file, const Entry &block) {
            for (const auto &line : block.values) addFingerprint(file, line);
        }

        void addKeyUsage(Reading &file, const Entry &entry) { file.out.tls->remote_certificate_ku << entry.values; }

        void takeServerName(Reading &file, const Entry &entry) {
            file.out.tls->server_name = entry.value();
            file.out.tls->server_name_type = entry.values.value(1, QStringLiteral("subject"));
        }

        // ---- Ciphers. What the core does not know is left out, and its own choice applies. ----

        void takeTlsCipher(Reading &file, const Entry &entry) {
            const auto suites = Checks::OpenVPNNormalizeTlsCipher(entry.value());
            if (file.remarks.accept(entry.name, entry.value(), Checks::OpenVPNTlsCipher(suites))) file.out.tls->cipher = suites;
        }

        void takeTlsGroups(Reading &file, const Entry &entry) {
            const auto groups = entry.value().trimmed().toUpper();
            if (file.remarks.accept(entry.name, entry.value(), Checks::OpenVPNTlsGroups(groups))) file.out.tls->groups = groups;
        }

        void takeOldCipher(Reading &file, const Entry &entry) { file.oldCipher = entry.value().trimmed().toUpper(); }

        void takeCiphers(Reading &file, const Entry &entry) {
            file.out.data_ciphers.clear();
            for (const auto &name : entry.value().split(u':', Qt::SkipEmptyParts)) {
                auto cipher = name.trimmed().toUpper();
                if (cipher.startsWith(u'?')) cipher.remove(0, 1); // OpenVPN 2.6: may be unknown
                if (file.remarks.accept(entry.name, name, Checks::OpenVPNCipherName(cipher))) file.out.data_ciphers << cipher;
            }
        }

        void takeFallbackCipher(Reading &file, const Entry &entry) {
            const auto cipher = entry.value().trimmed().toUpper();
            if (file.remarks.accept(entry.name, entry.value(), Checks::OpenVPNCipherName(cipher))) file.out.data_ciphers_fallback = cipher;
        }

        // ---- Packets ----

        void takeMssFix(Reading &file, const Entry &entry) {
            const auto size = entry.value();
            if (size.isEmpty()) return;
            if (size == QLatin1String("0")) {
                file.out.mss_fix_disabled = true;
                return;
            }
            if (!file.remarks.accept(entry.name, size, Validation::Int(size, 0, 65535))) return;
            file.out.mss_fix = size.toInt();
            if (const auto mode = entry.value(1); mode == QLatin1String("mtu") || mode == QLatin1String("fixed")) file.out.mss_fix_mode = mode;
        }

        void takeFragment(Reading &file, const Entry &entry) {
            if (file.remarks.accept(entry.name, entry.value(), Checks::OpenVPNFragment(entry.value()))) file.out.fragment = entry.value().toInt();
        }

        // size [seconds]
        void takeReplayWindow(Reading &file, const Entry &entry) {
            if (file.remarks.accept(entry.name, entry.value(), Checks::OpenVPNReplayWindow(entry.value()))) file.out.replay_window = entry.value().toInt();
            if (!entry.has(1)) return;
            const auto time = file.remarks.duration(entry.name, entry.value(1));
            if (file.remarks.accept(entry.name, entry.value(1), Checks::OpenVPNReplayWindowTime(time))) file.out.replay_window_time = time;
        }

        void takeCompression(Reading &file, const Entry &entry) {
            const auto mode = entry.value().toLower();
            if (mode == QLatin1String("lzo")) file.out.compression_lzo = QStringLiteral("yes"); // the same thing as `comp-lzo yes`
            else if (mode.isEmpty()) file.out.compression = QStringLiteral("stub");
            else file.out.compression = mode == QLatin1String("migrate") ? QStringLiteral("none") : mode;
        }

        void takeLzo(Reading &file, const Entry &entry) {
            file.out.compression_lzo = entry.value().isEmpty() ? QStringLiteral("adaptive") : entry.value().toLower();
        }

        void takeKeepalive(Reading &file, const Entry &entry) {
            file.out.ping_interval = file.remarks.duration(entry.name, entry.value(0));
            file.out.ping_restart = file.remarks.duration(entry.name, entry.value(1));
        }

        void takeExitNotify(Reading &file, const Entry &entry) {
            if (entry.value().isEmpty()) file.out.explicit_exit_notify = 1;
            else takeNumber<&openvpn::explicit_exit_notify, INT_MAX>(file, entry);
        }

        // ---- Addresses and routes ----

        void takeInterface(Reading &file, const Entry &entry) {
            file.localAddress = entry.value(0);
            file.secondAddress = entry.value(1);
        }

        void takeInterfaceV6(Reading &file, const Entry &entry) {
            if (!subnetOf(entry.value()).isEmpty()) file.out.address << entry.value();
            else file.remarks.add(QObject::tr("Ignored an unreadable IPv6 interface address: %1").arg(entry.value()));
            if (entry.has(1)) file.out.peer_address_ipv6 = entry.value(1);
        }

        void addPullFilter(Reading &file, const Entry &entry) {
            const auto filter = std::make_shared<OpenVPNPullFilter>();
            filter->action = entry.value(0);
            filter->text = entry.value(1);
            file.out.pull_filters << filter;
        }

        // False when the target cannot be read.
        bool addTarget(Reading &file, const Entry &entry, const QString &subnet) {
            if (subnet.isEmpty()) {
                file.remarks.add(QObject::tr("Ignored an unreadable route: %1").arg(entry.values.join(u' ')));
                return false;
            }
            if (!file.out.routes.contains(subnet)) file.out.routes << subnet;
            return true;
        }

        // target [mask] [gateway] [metric], each but the first may be `default`. The endpoint has one gateway and one metric
        // for all routes, so the first ones count.
        void addRoute(Reading &file, const Entry &entry) {
            const auto target = entry.value();
            if (isSymbolic(target)) {
                file.remarks.add(QObject::tr("Ignored a symbolic route target: route %1").arg(target));
                return;
            }
            const auto isDefault = [&entry](qsizetype index) { return entry.value(index) == QLatin1String("default"); };
            qsizetype gateway = 1; // where it stands
            auto subnet = target;
            if (!target.contains(u'/')) {
                const auto masked = isSymbolic(entry.value(1)) ? QString() : subnetOf(target + u'/' + entry.value(1));
                // Files leave the mask out too, so what is none may already be the gateway.
                if (!masked.isEmpty() || isDefault(1)) gateway = 2;
                subnet = masked.isEmpty() ? target + QLatin1String("/255.255.255.255") : masked;
            }
            if (!addTarget(file, entry, subnetOf(subnet))) return;
            const auto metric = gateway + 1;

            // OpenVPN also takes a host name there, but the endpoint needs an address.
            if (entry.has(gateway) && !isSymbolic(entry.value(gateway)) && file.out.route_gateway.isEmpty() &&
                file.remarks.accept(entry.name, entry.value(gateway), Validation::Ip(entry.value(gateway)))) {
                file.out.route_gateway = entry.value(gateway);
            }
            if (entry.has(metric) && !isDefault(metric) && file.out.route_metric == 0 &&
                file.remarks.accept(entry.name, entry.value(metric), Validation::Int(entry.value(metric), 0, INT_MAX))) {
                file.out.route_metric = entry.value(metric).toInt();
            }
        }

        void addRouteV6(Reading &file, const Entry &entry) { addTarget(file, entry, subnetOf(entry.value())); }

        void takeGateway(Reading &file, const Entry &entry) {
            const auto address = entry.value();
            if (isSymbolic(address)) return;
            const auto problem = Validation::Ip(address, Validation::Family::Any, Validation::Empty::Allowed);
            if (file.remarks.accept(entry.name, address, problem)) file.out.route_gateway = address;
        }

        template <auto field> void redirect(Reading &file, const Entry &entry) {
            fieldOf(file, field) = true;
            for (const auto &word : entry.values) {
                const auto flag = word.toLower();
                // Exceptions for the DHCP and DNS servers mean nothing here: FenOsa routes connection by connection.
                if (flag == QLatin1String("bypass-dhcp") || flag == QLatin1String("bypass-dns")) continue;
                if (flag == QLatin1String("block-local")) file.remarks.add(QObject::tr("redirect-gateway flag has no sing-box equivalent: %1").arg(flag));
                else if (!file.out.redirect_gateway_flags.contains(flag)) file.out.redirect_gateway_flags << flag;
            }
        }

        // ---- Directives without effect ----

        void skip(Reading &, const Entry &) {}

        void noteUnsupported(Reading &file, const Entry &entry) {
            file.remarks.add(QObject::tr("Not supported by the OpenVPN endpoint, ignored: %1").arg(entry.name));
        }

        void noteProxy(Reading &file, const Entry &entry) {
            file.remarks.add(QObject::tr("`%1` was ignored, so this profile connects to the server directly.").arg(entry.name));
        }

        // ---- Who reads what ----

        struct Rule {
            const char *names;
            void (*read)(Reading &file, const Entry &entry);
            int values = 0; // with fewer it counts as an unknown directive
        };

        constexpr Rule directives[] = {
            {"remote", addRemote},
            {"proto", takeTransport},
            {"port rport", takePort},
            {"remote-random", switchOn<&openvpn::remote_random>},

            {"client-config-dir ifconfig-pool push server server-bridge tls-server", refuseServer},
            {"mode", checkMode},
            {"dev dev-type", checkDevice},
            {"pkcs12", refusePkcs12},
            {"scramble", refuseScramble},

            {"auth-user-pass", noteLoginFile},
            {"auth-retry", takeText<&openvpn::auth_retry>},
            {"static-challenge", takeChallenge},
            {"client-cert-not-required", dropCertificate},
            {"setenv", takeVariable},

            {"ca", takePath<&OpenVPNTLS::certificate_path>},
            {"cert", takePath<&OpenVPNTLS::client_certificate_path>},
            {"key", takePath<&OpenVPNTLS::client_key_path>},
            {"crl-verify", takeRevocations},
            {"tls-auth tls-crypt tls-crypt-v2", takeControlKey},
            {"secret", takeStaticKey},
            {"key-direction", takeKeyDirection},

            {"peer-fingerprint", takeFingerprint},
            {"remote-cert-tls", takeText<&OpenVPNTLS::remote_certificate_tls>},
            {"remote-cert-ku", addKeyUsage},
            {"remote-cert-eku", takeText<&OpenVPNTLS::remote_certificate_eku>},
            {"ns-cert-type", takeText<&OpenVPNTLS::ns_certificate_type>},
            {"verify-x509-name", takeServerName},
            {"tls-version-min", takeText<&OpenVPNTLS::version_min>},
            {"tls-version-max", takeText<&OpenVPNTLS::version_max>},
            {"tls-cert-profile", takeText<&OpenVPNTLS::certificate_profile>},
            {"tls-cipher", takeTlsCipher},
            {"tls-groups", takeTlsGroups},
            {"tls-timeout", takeDuration<&openvpn::tls_timeout>},
            {"hand-window", takeDuration<&openvpn::handshake_window>},
            {"reneg-sec", takeTimer<&openvpn::renegotiate_interval, &openvpn::renegotiate_disabled>},
            {"reneg-bytes", takeNumber<&openvpn::renegotiate_bytes, LLONG_MAX>},
            {"reneg-pkts", takeNumber<&openvpn::renegotiate_packets, LLONG_MAX>},

            {"cipher", takeOldCipher},
            {"data-ciphers ncp-ciphers", takeCiphers},
            {"data-ciphers-fallback", takeFallbackCipher},
            {"auth", takeUpper<&openvpn::auth>},
            {"compress", takeCompression},
            {"comp-lzo", takeLzo},
            {"allow-compression", takeLower<&openvpn::allow_compression>},
            {"mssfix", takeMssFix},
            {"fragment", takeFragment},
            {"tun-mtu", takeNumber<&openvpn::mtu, 65535>},
            {"replay-window", takeReplayWindow},
            {"keepalive", takeKeepalive, 2},
            {"ping", takeDuration<&openvpn::ping_interval>},
            {"ping-restart", takeTimer<&openvpn::ping_restart, &openvpn::ping_restart_disabled>},
            {"explicit-exit-notify", takeExitNotify},

            {"ifconfig", takeInterface, 2},
            {"ifconfig-ipv6", takeInterfaceV6, 1},
            {"topology", takeText<&openvpn::topology>},
            {"route", addRoute, 1},
            {"route-ipv6", addRouteV6, 1},
            {"route-gateway", takeGateway},
            {"route-metric", takeNumber<&openvpn::route_metric, INT_MAX>},
            {"route-nopull", switchOn<&openvpn::route_no_pull>},
            {"pull-filter", addPullFilter, 2},
            {"redirect-gateway", redirect<&openvpn::redirect_gateway>},
            {"redirect-private", redirect<&openvpn::redirect_private>},
            {"block-ipv6", switchOn<&openvpn::block_ipv6>},

            {"http-proxy socks-proxy", noteProxy},
            // The core has no such option. verify-hash pins the CA, which is no peer fingerprint.
            {"askpass capath cryptoapicert engine extra-certs inactive link-mtu management management-hold management-query-passwords no-replay "
             "ping-exit pkcs11-id pkcs11-providers providers tls-ciphersuites tls-crypt-v2-verify tls-export-cert verify-hash x509-track "
             "x509-username-field",
             noteUnsupported},
            // The endpoint does so anyway, or it means nothing to it.
            {"allow-recursive-routing auth-nocache auth-token auth-token-user bind block-outside-dns client connect-retry connect-retry-max "
             "connect-timeout daemon dco dev-node dh dhcp-option dhcp-release dhcp-renew disable-dco down down-pre echo errors-to-stderr fast-io "
             "float group hash-size http-proxy-option http-proxy-retry ifconfig-noexec ifconfig-nowarn ipchange key-method "
             "log log-append lport machine-readable-output max-routes mssfix-default mtu-disc mtu-test multihome mute mute-replay-warnings "
             "ncp-disable nice nobind opt-verify passtos persist-key persist-local-ip persist-remote-ip persist-tun ping-timer-rem pull "
             "push-peer-info rcvbuf register-dns remap-usr1 remote-random-hostname resolv-retry route-delay route-method route-pre-down route-up "
             "script-security server-poll-timeout service setenv-safe single-session sndbuf socket-flags socks-proxy-retry status "
             "suppress-timestamps syslog tls-client tls-exit tls-verify topology-subnet tran-window tun-mtu-extra txqueuelen up up-delay "
             "up-restart user verb windows-driver writepid",
             skip},
        };

        constexpr Rule blocks[] = {
            {"connection", addConnection},
            {"ca", takeAll<&OpenVPNTLS::certificate>},
            {"cert", takeAll<&OpenVPNTLS::client_certificate>},
            {"key", takeAll<&OpenVPNTLS::client_key>},
            {"tls-auth tls-crypt tls-crypt-v2", takeControlKey},
            {"secret", takeStaticKey},
            {"auth-user-pass", takeLogin},
            {"peer-fingerprint", takeFingerprints},
            {"pkcs12", refusePkcs12},
        };

        void readEntry(Reading &file, const Entry &entry) {
            static const auto directiveRules = VpnFile::ByName(directives);
            static const auto blockRules = VpnFile::ByName(blocks);
            const auto *rule = (entry.block ? blockRules : directiveRules).value(entry.name);
            if (rule != nullptr && entry.values.size() >= rule->values) rule->read(file, entry);
            else if (entry.block) file.remarks.add(QObject::tr("Ignored inline block: <%1>").arg(entry.name));
            else file.remarks.add(QObject::tr("Unknown OpenVPN directive, ignored: %1").arg(entry.name));
        }

        // ---- What depends on the whole file ----

        // Whether certificate and key go together: the core, like OpenVPN 2.x, takes both or neither.
        bool settleCertificate(Reading &file) {
            auto &tls = *file.out.tls;
            bool certificate = !tls.client_certificate.isEmpty() || !tls.client_certificate_path.isEmpty();
            bool key = !tls.client_key.isEmpty() || !tls.client_key_path.isEmpty();
            if (!file.certificateSwitch.isEmpty() && (certificate || key)) {
                tls.client_certificate.clear();
                tls.client_certificate_path.clear();
                tls.client_key.clear();
                tls.client_key_path.clear();
                certificate = key = false;
                file.remarks.add(QObject::tr("`%1` turns the client certificate off; it was dropped and the server has to accept "
                                             "password login.").arg(file.certificateSwitch));
            }
            if (certificate == key) return true;
            file.refusal = certificate ? QObject::tr("`cert` without a `key`: add the private key, or `client-cert-not-required` for password-only login.")
                                       : QObject::tr("`key` without a `cert`: add the client certificate.");
            return false;
        }

        bool settleServers(Reading &file) {
            constexpr int usualPort = 1194;
            if (file.remotes.isEmpty()) {
                file.refusal = QObject::tr("No `remote` server in the OpenVPN configuration.");
                return false;
            }
            for (auto &remote : file.remotes) {
                if (remote.port == 0) remote.port = file.port > 0 ? file.port : usualPort;
            }

            // The core takes one server or a list, never both.
            auto &out = file.out;
            const auto &first = file.remotes.constFirst();
            const bool single = file.remotes.size() == 1;
            out.server = single ? first.host : QString();
            out.server_port = single ? first.port : 0;
            if (single) {
                if (!first.network.isEmpty()) out.network = first.network;
            } else {
                for (const auto &remote : file.remotes) {
                    const auto server = std::make_shared<OpenVPNRemote>();
                    server->server = remote.host;
                    server->server_port = remote.port;
                    server->network = remote.network;
                    out.servers << server;
                }
            }
            if (!file.title.isEmpty()) out.name = file.title;
            if (out.name.isEmpty()) out.name = first.host;
            return true;
        }

        void settleInterface(Reading &file) {
            if (file.localAddress.isEmpty() || file.secondAddress.isEmpty()) return;
            const bool isMask = file.out.topology == QLatin1String("subnet") || file.secondAddress.startsWith(QLatin1String("255."));
            const auto bits = QHostAddress::parseSubnet(file.localAddress + u'/' + (isMask ? file.secondAddress : QStringLiteral("32"))).second;
            // The address itself, not the start of its network.
            if (bits >= 0) file.out.address << file.localAddress + u'/' + QString::number(bits);
            else file.remarks.add(QObject::tr("Ignored an unreadable interface address: %1").arg(file.localAddress));
            if (!isMask) file.out.peer_address = file.secondAddress;
        }

        void settleCipherAndDirection(Reading &file) {
            auto &out = file.out;
            const bool staticKey = out.mode == QLatin1String("static_key");
            if (!file.keyDirection.isEmpty()) {
                if (out.tls->control_wrap->type == QLatin1String("tls_auth")) out.tls->control_wrap->direction = file.keyDirection;
                else if (staticKey) out.key_direction = file.keyDirection;
            }
            if (file.oldCipher.isEmpty()) return;
            // With TLS the cipher is negotiated, and this is the one for a server that cannot do that.
            if (staticKey) out.cipher = file.oldCipher;
            else if (out.data_ciphers_fallback.isEmpty() &&
                     file.remarks.accept(QStringLiteral("cipher"), file.oldCipher, Checks::OpenVPNCipherName(file.oldCipher))) {
                out.data_ciphers_fallback = file.oldCipher;
            }
        }

        // The core refuses pairs of fields that say the same thing.
        void settleConflicts(Reading &file) {
            auto &out = file.out;
            auto &tls = *out.tls;
            if (!tls.remote_certificate_eku.isEmpty() && !tls.remote_certificate_tls.isEmpty()) {
                file.remarks.add(QObject::tr("`remote-cert-eku` replaces `remote-cert-tls`; the latter was dropped."));
                tls.remote_certificate_tls.clear();
            }
            if (!tls.certificate.isEmpty()) tls.certificate_path.clear();
            if (!tls.client_certificate.isEmpty()) tls.client_certificate_path.clear();
            if (!tls.client_key.isEmpty()) tls.client_key_path.clear();
            if (!tls.control_wrap->key.isEmpty()) tls.control_wrap->key_path.clear();
            if (!out.static_key.isEmpty()) out.static_key_path.clear();
        }

        // The lists that are added to; everything else is overwritten.
        void clearLists(openvpn &out) {
            out.servers.clear();
            out.address.clear();
            out.routes.clear();
            out.data_ciphers.clear();
            out.pull_filters.clear();
            out.redirect_gateway_flags.clear();
            out.tls->peer_fingerprint.clear();
            out.tls->remote_certificate_ku.clear();
        }

        // Fills file.refusal if the file cannot be used.
        void readFile(Reading &file, const QString &text) {
            const auto entries = entriesIn(text);
            if (entries.isEmpty()) {
                file.refusal = QObject::tr("Empty OpenVPN configuration.");
                return;
            }
            clearLists(file.out);
            file.title = titleIn(text);
            for (const auto &entry : entries) {
                readEntry(file, entry);
                if (!file.refusal.isEmpty()) return;
            }
            if (!settleCertificate(file) || !settleServers(file)) return;
            settleInterface(file);
            settleCipherAndDirection(file);
            settleConflicts(file);
            // Such a file wants everything to go through the tunnel, not only the networks that the server names.
            if (file.out.redirect_gateway && !file.out.route_no_pull) file.out.only_advertised_routes = false;
        }
    }
}

namespace Configs {
    bool ParseOvpnConfig(const QString &text, openvpn &out, QStringList *problems) {
        const VpnFile::Remarks remarks(problems);
        OpenVpnFile::Reading file{.out = out, .remarks = remarks};
        OpenVpnFile::readFile(file, text);
        if (!file.refusal.isEmpty()) remarks.add(file.refusal);
        return file.refusal.isEmpty();
    }
}
