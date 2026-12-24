// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/Tls.h"

#include <QOperatingSystemVersion>
#include <QRegularExpression>

#include <algorithm>

#include "include/base/Net.h"
#include "include/base/Text.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/Wire.h"
#include "include/database/DatabaseManager.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const auto kPemStart = "-----BEGIN"_L1;

        QString clashText(const std::string &from) {
            return QString::fromStdString(from).trimmed();
        }

        QStringList pemLines(const QString &text) {
            return QString(text).remove(u'\r').split(u'\n', Qt::SkipEmptyParts);
        }

        QStringList listOfNames(const QString &text, const QString &) {
            return SplitAndTrim(text, u","_s, false);
        }

        // What differs between a saved profile and a link, and what hangs together, is in the functions below.
        const Wire::Table<TLS> &tlsSettings() {
            using Wire::Setting;
            static const Wire::Table<TLS> table{u"tls"_s, {
                Setting("disable_sni", &TLS::disable_sni).asWord(),
                Setting("server_name", &TLS::server_name).inLinks("sni").readAs({u"sni"_s, u"peer"_s}).trimmed().asHost(),
                Setting("insecure", &TLS::insecure).inLinks("allowInsecure").readAs({u"allowInsecure"_s, u"allow_insecure"_s, u"insecure"_s}).asWord(),
                Setting("alpn", &TLS::alpn).listed(&listOfNames)
                    .sifted([](const QStringList &items, const QString &field) { return listOfNames(items.join(u','), field); }),
                Setting("min_version", &TLS::min_version).inLinks("tls_min_version").trimmed().may(Checks::TlsVersion),
                Setting("max_version", &TLS::max_version).inLinks("tls_max_version").trimmed().may(Checks::TlsVersion),
                Setting("cipher_suites", &TLS::cipher_suites).inLinks("cs").readAs({u"tls_cipher_suites"_s, u"cs"_s})
                    .listed([](const QString &text, const QString &key) { return ImportTlsCipherSuites(splitCipherSuites(text), key); },
                            [](const QStringList &names) { return names.join(u':'); })
                    .sifted(&ImportTlsCipherSuites),
                Setting("curve_preferences", &TLS::curve_preferences).inLinks("tls_curve_preferences")
                    .listed([](const QString &text, const QString &key) { return ImportTlsCurves(text.split(u','), key); })
                    .sifted(&ImportTlsCurves),
                Setting("certificate", &TLS::certificate).inLinks("tls_certificate").lines(),
                Setting("certificate_path", &TLS::certificate_path).inLinks("tls_certificate_path"),
                Setting("certificate_sha256", &TLS::certificate_sha256).inLinks("pcs").listed(&CertificatePinsFromLink, &CertificatePinsToLink)
                    .sifted([](const QStringList &pins, const QString &) { return CertificatePinsFromHex(pins); }),
                Setting("certificate_public_key_sha256", &TLS::certificate_public_key_sha256).inLinks("tls_certificate_public_key_sha256").listed(&listOfNames)
                    .sifted([](const QStringList &pins, const QString &) { return CertificatePinsFromHex(pins); }),
                Setting("client_certificate", &TLS::client_certificate).inLinks("tls_client_certificate").lines(),
                Setting("client_certificate_path", &TLS::client_certificate_path).inLinks("tls_client_certificate_path"),
                Setting("client_key", &TLS::client_key).inLinks("tls_client_key").lines(),
                Setting("client_key_path", &TLS::client_key_path).inLinks("tls_client_key_path"),
                Setting("handshake_timeout", &TLS::handshake_timeout).onlyInJson().trimmed().may(Validation::Rules::Duration()),
                Setting("fragment", &TLS::fragment).inLinks("tls_fragment"),
                Setting("fragment_fallback_delay", &TLS::fragment_fallback_delay).inLinks("tls_fragment_fallback_delay").trimmed().may(Validation::Rules::Duration()),
                Setting("record_fragment", &TLS::record_fragment).inLinks("tls_record_fragment"),
                Setting("spoof_enabled", &TLS::spoof_enabled).inLinks("tls_spoof_enabled"),
                Setting("spoof", &TLS::spoof).inLinks("tls_spoof").trimmed(),
                Setting("spoof_method", &TLS::spoof_method).inLinks("tls_spoof_method").trimmed().may(Checks::TlsSpoofMethod)
                    .when([](const TLS &tls) { return !tls.spoof.isEmpty(); }),
                // An object in saved profiles.
                Setting("tls_tricks", &TLS::tls_tricks).onlyInLinks(),
            }};
            return table;
        }

        const Wire::Table<Ech> &echSettings() {
            using Wire::Setting;
            static const Wire::Table<Ech> table{u"tls.ech"_s, {
                Setting("config", &Ech::config).onlyInJson().lines(),
                Setting("config_path", &Ech::config_path).inLinks("ech_config_path"),
                Setting("query_server_name", &Ech::serverName).inLinks("ech_server_name").asHost(),
                Setting("resolver", &Ech::resolver).onlyInJson(),
            }};
            return table;
        }

        // The core's own name for the TLS of this system, or nothing.
        QString systemEngine() {
#if defined(Q_OS_WIN)
            // The core refuses Windows before version 1809.
            static const bool isNewEnough = QOperatingSystemVersion::current() >= QOperatingSystemVersion(QOperatingSystemVersion::Windows, 10, 0, 17763);
            return isNewEnough ? u"windows"_s : QString();
#elif defined(Q_OS_MACOS)
            return u"apple"_s;
#else
            return {};
#endif
        }

        // Protocols that hand their TLS settings to a plain handshake. The others need Go's own configuration.
        bool canLeaveTls(const QJsonObject &outbound, const QString &engine) {
            static const QStringList types{u"vless"_s, u"vmess"_s, u"trojan"_s, u"http"_s, u"anytls"_s, u"shadowtls"_s};
            const auto type = outbound.value("type"_L1).toString();
            const auto version = outbound.value("version"_L1).toInt();
            if (!types.contains(type) || outbound.contains("tls_fragment"_L1)) return false;
            if (outbound.value("transport"_L1).toObject().value("type"_L1).toString() == "quic"_L1) return false;
            // Vision reads the records of Go.
            if (type == "vless"_L1) return outbound.value("flow"_L1).toString().isEmpty();
            if (type == "http"_L1) return version != 3;
            // Version 3 sets the session ID in Go, and Apple's engine wants the bare socket that ShadowTLS wraps.
            if (type == "shadowtls"_L1) return engine == "windows"_L1 && version <= 2;
            return true;
        }

        // What the systems' own TLS cannot do. A built configuration has these only while they are in use.
        bool needsGo(const QJsonObject &tls) {
            static const QStringList keys{
                u"reality"_s, u"utls"_s, u"ech"_s, u"disable_sni"_s, u"cipher_suites"_s, u"curve_preferences"_s,
                u"client_certificate"_s, u"client_certificate_path"_s, u"client_key"_s, u"client_key_path"_s,
                u"fragment"_s, u"record_fragment"_s, u"tls_tricks"_s, u"spoof"_s, u"spoof_method"_s, u"kernel_tx"_s, u"kernel_rx"_s,
            };
            return std::any_of(keys.cbegin(), keys.cend(), [&tls](const QString &key) { return tls.contains(key); });
        }
    }

    // --- uTLS

    void Utls::readLink(const Wire::LinkIn &link) {
        if (link.has(u"fp"_s)) {
            const auto name = link.text(u"fp"_s);
            fingerprint = supported ? ImportTlsFingerprint(name, u"fp"_s) : name;
        }
        if (!fingerprint.isEmpty()) enabled = true;
    }

    void Utls::readSaved(const QJsonObject &object) {
        if (object.contains("enabled"_L1)) enabled = object.value("enabled"_L1).toBool();
        if (!object.contains("fingerprint"_L1)) return;
        const auto name = object.value("fingerprint"_L1).toString();
        fingerprint = supported && ParseDiag::Active() ? ImportTlsFingerprint(name, u"tls.utls.fingerprint"_s) : name;
    }

    void Utls::readClash(const clash::Entry &entry) {
        if (entry.client_fingerprint.empty()) return;
        const auto name = QString::fromStdString(entry.client_fingerprint);
        // An empty name would take the one of the program's settings instead of turning uTLS off.
        if (IsClashNoFingerprint(entry.client_fingerprint)) fingerprint = supported ? tlsUnsafeFingerprint : QString();
        else fingerprint = supported ? ImportTlsFingerprint(name, u"client-fingerprint"_s) : name;
        enabled = !fingerprint.isEmpty();
    }

    void Utls::writeLink(QUrlQuery &into) const {
        if (enabled && !fingerprint.isEmpty()) into.addQueryItem(u"fp"_s, queryText(fingerprint));
    }

    QJsonObject Utls::saved() const {
        if (!enabled) return {};
        QJsonObject object{{u"enabled"_s, true}};
        if (!fingerprint.isEmpty()) object.insert("fingerprint"_L1, fingerprint);
        return object;
    }

    QJsonObject Utls::identity() const {
        return enabled && !fingerprint.isEmpty() ? QJsonObject{{u"fingerprint"_s, fingerprint}} : QJsonObject();
    }

    QString Utls::chosen() const {
        return enabled && !fingerprint.isEmpty() ? fingerprint : Settings().utlsFingerprint;
    }

    QJsonObject Utls::build() const {
        const auto name = chosen();
        if (!supported || name == tlsUnsafeFingerprint) return {};
        if (name.isEmpty()) return saved();
        return {{u"enabled"_s, true}, {u"fingerprint"_s, name}};
    }

    // --- ECH

    QStringList Ech::framed(const QStringList &lines) {
        if (std::any_of(lines.cbegin(), lines.cend(), [](const QString &line) { return line.contains(kPemStart); })) return lines;
        const auto body = lines.join(QString()).trimmed();
        if (body.isEmpty()) return {};
        return {u"-----BEGIN ECH CONFIGS-----"_s, body, u"-----END ECH CONFIGS-----"_s};
    }

    void Ech::setQueryTarget(const QString &target) {
        const auto text = target.trimmed();
        const auto scheme = text.indexOf("://"_L1), plus = text.indexOf(u'+');
        // A resolver has a scheme, a name alone does not.
        const bool hasBoth = plus > 0 && plus < scheme;
        serverName = scheme < 0 ? text : hasBoth ? text.left(plus).trimmed() : QString();
        resolver = scheme < 0 ? QString() : hasBoth ? text.mid(plus + 1).trimmed() : text;
    }

    QString Ech::queryTarget() const {
        if (resolver.isEmpty()) return serverName;
        return serverName.isEmpty() ? resolver : serverName + u'+' + resolver;
    }

    QString Ech::configBase64() const {
        QString body;
        for (const auto &line : config) {
            if (!line.contains("-----"_L1)) body += line.trimmed();
        }
        return body;
    }

    void Ech::readLink(const Wire::LinkIn &link) {
        if (link.has(u"ech"_s)) {
            const auto text = link.text(u"ech"_s).trimmed();
            enabled = !text.isEmpty() && text != "0"_L1 && text != "false"_L1;
            const bool isOnlySwitch = !enabled || text == "1"_L1 || text == "true"_L1;
            // Base64 has neither of the two.
            if (!isOnlySwitch && (text.contains("://"_L1) || text.contains(u'.'))) setQueryTarget(text);
            else if (!isOnlySwitch) config = framed({text});
        }
        if (link.has(u"ech_enabled"_s)) enabled = link.isOn(u"ech_enabled"_s);
        if (link.has(u"ech_config"_s)) config = framed(link.text(u"ech_config"_s).split(u',', Qt::SkipEmptyParts));
        echSettings().read(*this, link);
    }

    void Ech::readSaved(const QJsonObject &object) {
        if (object.contains("enabled"_L1)) enabled = object.value("enabled"_L1).toBool();
        echSettings().read(*this, object);
        config = framed(config);
    }

    void Ech::readClash(const clash::Entry &entry, const QString &tlsName) {
        // Clash has no such option for a plain HTTP proxy.
        if (!entry.ech_opts || !entry.ech_opts->enable || entry.type == "http") return;
        const auto text = QString::fromStdString(entry.ech_opts->config).remove(u'\r').remove(u'\n').trimmed();
        if (!text.isEmpty()) {
            static const QRegularExpression base64(u"^(?:[A-Za-z0-9+/]{4})*(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?$"_s);
            if (!base64.match(text).hasMatch()) {
                ParseDiag::Error(u"ech-opts.config"_s, ValidationText::tr("The ECH config is not valid base64."), text);
                return;
            }
            config = framed({text});
        } else {
            serverName = clashText(entry.ech_opts->query_server_name);
            // The core looks the config up in the HTTPS record of this name.
            if (const auto name = serverName.isEmpty() ? tlsName.trimmed() : serverName; IsIpAddress(name)) {
                ParseDiag::Error(u"ech-opts.query-server-name"_s, ValidationText::tr("ECH looks its config up by domain name, and the server name is an IP address. Add query-server-name or an ECH config."), name);
                return;
            }
        }
        enabled = true;
    }

    void Ech::writeLink(QUrlQuery &into) const {
        if (!enabled) return;
        const auto body = configBase64();
        const auto add = [&into](const QString &key, const QString &value) {
            if (!value.isEmpty()) into.addQueryItem(key, queryText(value));
        };
        add(u"ech_enabled"_s, u"true"_s);
        add(u"ech_config"_s, body);
        echSettings().write(*this, into);
        // The one key that other clients read has room for the config or for the way to it.
        if (serverName.isEmpty()) add(u"ech"_s, body.isEmpty() ? resolver : body);
        else if (!resolver.isEmpty()) add(u"ech"_s, queryTarget());
    }

    QJsonObject Ech::saved() const {
        if (!enabled) return {};
        QJsonObject object{{u"enabled"_s, true}};
        echSettings().write(*this, object);
        return object;
    }

    QJsonObject Ech::identity() const {
        auto object = saved();
        object.remove("config"_L1);
        object.remove("config_path"_L1);
        return object;
    }

    QJsonObject Ech::build() const {
        auto object = saved();
        // This one is for the DNS of the program.
        object.remove("resolver"_L1);
        return object;
    }

    // --- REALITY

    void Reality::readLink(const Wire::LinkIn &link) {
        if (!link.has(u"pbk"_s)) return;
        enabled = true;
        public_key = ImportRealityPublicKey(link.text(u"pbk"_s));
        short_id = link.text(u"sid"_s).trimmed();
        if (!link.text(u"pqv"_s).trimmed().isEmpty()) {
            ParseDiag::Error(u"pqv"_s, ValidationText::tr("sing-box cannot verify the REALITY ML-DSA-65 key, and ignoring it would weaken the server check. Only VLESS profiles running on Xray support it."));
        }
    }

    void Reality::readSaved(const QJsonObject &object) {
        if (object.contains("enabled"_L1)) enabled = object.value("enabled"_L1).toBool();
        if (object.contains("public_key"_L1)) {
            const auto key = object.value("public_key"_L1).toString();
            public_key = ParseDiag::Active() ? ImportRealityPublicKey(key) : key.trimmed();
        }
        if (object.contains("short_id"_L1)) short_id = object.value("short_id"_L1).toString().trimmed();
    }

    void Reality::readClash(const clash::Entry &entry) {
        if (entry.reality_opts.public_key.empty()) return;
        enabled = true;
        public_key = ImportRealityPublicKey(QString::fromStdString(entry.reality_opts.public_key));
        short_id = clashText(entry.reality_opts.short_id);
    }

    void Reality::writeLink(QUrlQuery &into) const {
        if (!enabled) return;
        into.addQueryItem(u"pbk"_s, queryText(public_key));
        into.addQueryItem(u"sid"_s, queryText(short_id));
    }

    QJsonObject Reality::saved() const {
        if (!enabled) return {};
        QJsonObject object{{u"enabled"_s, true}};
        if (!public_key.isEmpty()) object.insert("public_key"_L1, public_key);
        if (!short_id.isEmpty()) object.insert("short_id"_L1, short_id);
        return object;
    }

    QJsonObject Reality::identity() const {
        // Providers change the keys of the same server.
        return enabled ? QJsonObject{{u"enabled"_s, true}} : QJsonObject();
    }

    BuildResult Reality::build() const {
        if (!isOn()) return {};
        QJsonObject object{{u"enabled"_s, true}, {u"public_key"_s, public_key}};
        // The core decodes the ID into eight bytes: a longer one crashes it, an odd number of digits is an error.
        static const QRegularExpression wholeBytes(u"^(?:[0-9a-fA-F]{2}){0,8}$"_s);
        if (!wholeBytes.match(short_id).hasMatch()) {
            qWarning() << "The REALITY short ID was left out: it is not hexadecimal, or longer than 8 bytes.";
            // The window shows this as rich text, so the value is not in it.
            return {object, ValidationText::tr("The REALITY short ID is invalid: it must be at most 16 hexadecimal characters, an even number of them.")};
        }
        if (!short_id.isEmpty()) object.insert("short_id"_L1, short_id);
        return {object, {}};
    }

    // --- TLS

    void TLS::readLink(const Wire::LinkIn &link) {
        tlsSettings().read(*this, link);
        // Hysteria has its own forms of this pin and reads it by itself.
        static const QStringList hysteria{u"hysteria"_s, u"hysteria2"_s, u"hy2"_s};
        const auto pin = u"pinSHA256"_s;
        if (!link.has(u"pcs"_s) && link.has(pin) && !hysteria.contains(link.scheme().toLower())) {
            certificate_sha256 = CertificatePinsFromLink(link.text(pin), pin);
        }

        // A name asks for TLS as well, unless the link says that there is none.
        const auto security = link.text(u"security"_s).trimmed().toLower();
        static const QStringList yes{u"tls"_s, u"true"_s, u"1"_s, u"reality"_s}, no{u"none"_s, u"false"_s, u"0"_s};
        if (!security.isEmpty()) enabled = yes.contains(security);
        if (!server_name.isEmpty() && !no.contains(security)) enabled = true;

        ech.readLink(link);
        utls.readLink(link);
        reality.readLink(link);
        // Without its key the server would quietly become one with plain TLS.
        if (security == "reality"_L1 && !link.has(u"pbk"_s)) ParseDiag::Error(u"pbk"_s, Checks::RealityPublicKey({}, true));
    }

    void TLS::readSaved(const QJsonObject &object) {
        if (object.contains("enabled"_L1)) enabled = object.value("enabled"_L1).toBool();
        tlsSettings().read(*this, object);
        if (object.contains("tls_tricks"_L1)) tls_tricks = object.value("tls_tricks"_L1).toObject().value("mixedcase_sni"_L1).toBool();
        Wire::ReadPart(object, u"ech"_s, ech);
        Wire::ReadPart(object, u"utls"_s, utls);
        Wire::ReadPart(object, u"reality"_s, reality);
    }

    void TLS::readClash(const clash::Entry &entry, bool isTlsOn) {
        enabled = entry.tls;
        const auto &name = !entry.servername.empty() ? entry.servername : !entry.sni.empty() ? entry.sni : entry.server;
        server_name = QString::fromStdString(name);
        insecure = entry.skip_cert_verify;
        for (const auto &item : entry.alpn) {
            if (const auto protocol = clashText(item); !protocol.isEmpty()) alpn << protocol;
        }
        // This is the pin; the greeting is called client-fingerprint there.
        if (isTlsOn && !entry.fingerprint.empty()) {
            certificate_sha256 = CertificatePinsFromLink(QString::fromStdString(entry.fingerprint), u"fingerprint"_s);
        }
        utls.readClash(entry);
        reality.readClash(entry);
        // With REALITY Clash leaves the rest out.
        if (!isTlsOn || reality.enabled) return;
        readClashCertificate(entry);
        ech.readClash(entry, server_name);
        reportClashNameCheck(entry);
    }

    void TLS::readClashCertificate(const clash::Entry &entry) {
        const auto own = clashText(entry.certificate), key = clashText(entry.private_key);
        if (own.isEmpty() != key.isEmpty()) {
            ParseDiag::Error(own.isEmpty() ? u"certificate"_s : u"private-key"_s, Checks::ClientCertificatePair(!own.isEmpty(), !key.isEmpty()));
            return;
        }
        // Either is a text or the path of a file.
        const auto put = [](const QString &from, QStringList &text, QString &path) {
            if (from.contains(kPemStart)) text = pemLines(from);
            else if (!from.isEmpty()) path = from;
        };
        put(own, client_certificate, client_certificate_path);
        put(key, client_key, client_key_path);
    }

    void TLS::reportClashNameCheck(const clash::Entry &entry) const {
        // Clash checks the certificate against this name instead of the server name. TrustTunnel can do that, Clash's own
        // MASQUE does not look at it, and a pin needs no name.
        const auto name = clashText(entry.name_cert_verify);
        if (name.isEmpty() || !certificate_sha256.isEmpty() || entry.type == "trusttunnel" || entry.type == "masque") return;
        const auto field = u"name-cert-verify"_s;
        if (insecure) {
            ParseDiag::Warn(field, ValidationText::tr("sing-box cannot check the certificate against this name, and with skip-cert-verify on it does not check the certificate at all."), name);
        } else if (name.compare(server_name.trimmed(), Qt::CaseInsensitive) != 0) {
            ParseDiag::Warn(field, ValidationText::tr("sing-box cannot check the certificate against this name, so it checks it against the server name instead."), name);
        }
    }

    void TLS::writeLink(QUrlQuery &into) const {
        if (!enabled) return;
        into.addQueryItem(u"security"_s, reality.enabled ? u"reality"_s : u"tls"_s);
        tlsSettings().write(*this, into);
        ech.writeLink(into);
        utls.writeLink(into);
        reality.writeLink(into);
    }

    QJsonObject TLS::saved() const {
        if (!enabled) return {};
        QJsonObject object{{u"enabled"_s, true}};
        tlsSettings().write(*this, object);
        if (tls_tricks) object.insert("tls_tricks"_L1, QJsonObject{{u"mixedcase_sni"_s, *tls_tricks}});
        Wire::WritePart(object, u"ech"_s, ech.saved());
        Wire::WritePart(object, u"utls"_s, utls.saved());
        Wire::WritePart(object, u"reality"_s, reality.saved());
        return object;
    }

    QJsonObject TLS::identity() const {
        if (!enabled) return {};
        QJsonObject object{{u"enabled"_s, true}};
        if (disable_sni) object.insert("disable_sni"_L1, true);
        // In one form, whether the name came from a link or from the database.
        if (!server_name.isEmpty()) object.insert("server_name"_L1, toAceHost(server_name));
        Wire::WritePart(object, u"utls"_s, utls.identity());
        Wire::WritePart(object, u"ech"_s, ech.identity());
        Wire::WritePart(object, u"reality"_s, reality.identity());
        return object;
    }

    BuildResult TLS::build() const {
        if (!enabled) return {};
        QJsonObject object{{u"enabled"_s, true}};
        tlsSettings().build(*this, object);
        if (Settings().skip_cert) object.insert("insecure"_L1, true);

        for (const auto key : {"fragment"_L1, "fragment_fallback_delay"_L1, "spoof_enabled"_L1, "spoof"_L1, "spoof_method"_L1}) object.remove(key);
        if (isFragmentingInCore()) {
            object.insert("fragment"_L1, true);
            if (!fragment_fallback_delay.isEmpty()) object.insert("fragment_fallback_delay"_L1, fragment_fallback_delay);
        }
        buildSpoof(object);
        if (tls_tricks.value_or(Settings().tls_tricks_default_on)) object.insert("tls_tricks"_L1, QJsonObject{{u"mixedcase_sni"_s, true}});

        Wire::WritePart(object, u"ech"_s, ech.build());
        Wire::WritePart(object, u"utls"_s, utls.build());
        // The core does REALITY only with the greeting of a browser.
        if (reality.enabled && !object.contains("utls"_L1)) object.insert("utls"_L1, QJsonObject{{u"enabled"_s, true}, {u"fingerprint"_s, u"random"_s}});
        const auto secret = reality.build();
        Wire::WritePart(object, u"reality"_s, secret.object);
        return {object, secret.error};
    }

    void TLS::buildSpoof(QJsonObject &into) const {
        if (!isSpoofing()) return;
        auto name = spoof;
        if (name.isEmpty()) {
            // The name from the settings is for all servers, so where the core would refuse it, it is left out. An empty
            // server name means the address, which is not known here.
            const auto common = Settings().tls_spoof.trimmed();
            const bool isRefused = isReality() || disable_sni ||
                                   (!server_name.isEmpty() && !Checks::SpoofServerName(common, toAceHost(server_name), false).isEmpty());
            if (!isRefused) name = common;
        }
        if (name.isEmpty()) return;
        into.insert("spoof"_L1, name);
        const auto method = spoof_method.isEmpty() ? Settings().tls_spoof_method.trimmed() : spoof_method;
        if (!method.isEmpty()) into.insert("spoof_method"_L1, method);
    }

    bool TLS::hasOwnFingerprint() const {
        const auto name = utls.fingerprint.trimmed();
        return utls.supported && utls.enabled && !name.isEmpty() && name != tlsUnsafeFingerprint;
    }

    bool TLS::isFragmenting() const {
        return fragment.value_or(Settings().fragment_default_on);
    }

    bool TLS::isFragmentingInCore() const {
        return isFragmenting() && Settings().fragment_implementation != "custom"_L1;
    }

    bool TLS::isSpoofing() const {
        // A server with a name of its own is older than the switch.
        return spoof_enabled.value_or(!spoof.isEmpty() || Settings().tls_spoof_default_on);
    }

    void TLS::applyEngine(QJsonObject &outbound) const {
        const auto engine = Settings().tls_engine == tlsEngineSystem ? systemEngine() : QString();
        // "unsafe" asks for Go's TLS by name and leaves nothing in the configuration to tell it by.
        if (engine.isEmpty() || utls.chosen() == tlsUnsafeFingerprint) return;
        auto tls = outbound.value("tls"_L1).toObject();
        if (!tls.value("enabled"_L1).toBool() || !canLeaveTls(outbound, engine) || needsGo(tls)) return;
        if (engine == "windows"_L1) {
            // Windows has TLS 1.3 since version 11 and Server 2022.
            static const bool hasTls13 = QOperatingSystemVersion::current() >= QOperatingSystemVersion(QOperatingSystemVersion::Windows, 10, 0, 20348);
            if (!hasTls13 && tls.value("min_version"_L1).toString() == "1.3"_L1) return;
        } else if (outbound.contains("detour"_L1) || outbound.value("tcp_fast_open"_L1).toBool()) {
            // Apple's needs the dialed socket itself.
            return;
        }
        tls.insert("engine"_L1, engine);
        outbound.insert("tls"_L1, tls);
    }

    void TLS::check(Validation::Issues &into, const QString &serverAddress, bool isLimited) const {
        const auto add = [&into](Validation::Severity severity, const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({severity, u"tls."_s + field, message, value});
        };
        const auto fail = [&add](const QString &field, const QString &message, const QString &value = {}) { add(Validation::Severity::Error, field, message, value); };
        const auto warn = [&add](const QString &field, const QString &message, const QString &value = {}) { add(Validation::Severity::Warning, field, message, value); };

        warn(u"server_name"_s, Checks::ServerName(server_name), server_name);
        fail(u"certificate"_s, Checks::PemCertificates(certificate));
        if (ech.enabled) {
            fail(u"ech.config"_s, Checks::EchConfig(ech.config));
            warn(u"ech.query_server_name"_s, Validation::Host(ech.serverName, Validation::Empty::Allowed), ech.serverName);
        }
        if (isLimited) return;

        fail(u"min_version"_s, Checks::TlsVersion(min_version), min_version);
        fail(u"max_version"_s, Checks::TlsVersion(max_version), max_version);
        fail(u"max_version"_s, Checks::TlsVersionOrder(min_version, max_version));
        fail(u"cipher_suites"_s, Checks::TlsCipherSuites(cipher_suites));
        fail(u"curve_preferences"_s, Validation::EachItem(curve_preferences.join(u','), Validation::Split::Comma, Checks::TlsCurve));
        fail(u"handshake_timeout"_s, Validation::Duration(handshake_timeout), handshake_timeout);
        if (utls.supported && utls.enabled) fail(u"utls.fingerprint"_s, Checks::SingBoxFingerprint(utls.fingerprint), utls.fingerprint);

        const bool hasPins = HasText(certificate_sha256) || HasText(certificate_public_key_sha256);
        fail(u"certificate_sha256"_s, Checks::CertificatePins(certificate_sha256));
        fail(u"certificate_public_key_sha256"_s, Checks::CertificatePins(certificate_public_key_sha256));
        fail(u"certificate_sha256"_s, Checks::PinsWithCertificate(hasPins, HasText(certificate) || !certificate_path.isEmpty()));
        fail(u"client_certificate"_s, Checks::PemCertificates(client_certificate));
        fail(u"client_key"_s, Checks::PemPrivateKey(client_key));
        fail(u"client_key"_s, Checks::ClientCertificatePair(HasText(client_certificate) || !client_certificate_path.isEmpty(), HasText(client_key) || !client_key_path.isEmpty()));

        if (isFragmentingInCore()) fail(u"fragment_fallback_delay"_s, Validation::Duration(fragment_fallback_delay), fragment_fallback_delay);

        // The name from the program's settings is not this server's to answer for.
        const auto ownSpoof = spoof_enabled.value_or(true) ? spoof.trimmed() : QString();
        if (!ownSpoof.isEmpty()) fail(u"spoof_method"_s, Checks::TlsSpoofMethod(spoof_method), spoof_method);
        if (isReality()) {
            fail(u"reality.public_key"_s, Checks::RealityPublicKey(reality.public_key, true));
            fail(u"reality.short_id"_s, Checks::RealityShortId(reality.short_id));
            fail(u"reality"_s, Checks::RealityConflict(ech.enabled, disable_sni, insecure, !ownSpoof.isEmpty()));
        } else {
            fail(u"spoof"_s, Checks::SpoofServerName(ownSpoof, server_name.isEmpty() ? serverAddress : server_name, disable_sni), ownSpoof);
        }
        const bool hasUtls = isReality() || !utls.build().isEmpty();
        warn(u"spoof"_s, Checks::SpoofIgnored(!ownSpoof.isEmpty(), hasUtls, isFragmentingInCore(), record_fragment));
    }
} // namespace Configs
