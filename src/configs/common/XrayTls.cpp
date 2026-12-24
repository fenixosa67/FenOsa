// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayTls.h"

#include "include/base/Base.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/TlsChecks.h"
#include "include/configs/parts/Wire.h"
#include "include/database/DatabaseManager.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        namespace Wire = Wire;

        QStringList alpnNames(const QString &text, const QString &) {
            return SplitAndTrim(text, u","_s, false);
        }

        const Wire::Table<xrayTLS> &xrayTlsTable() {
            using Wire::Setting;
            static const Wire::Table<xrayTLS> table{u"tlsSettings"_s, {
                Setting("serverName", &xrayTLS::serverName).inLinks("sni").readAs({u"sni"_s, u"peer"_s, u"server_name"_s}).trimmed().asHost(),
                Setting("pinnedPeerCertSha256", &xrayTLS::pinnedPeerCertSha256).inLinks("pcs").readAs({u"pinSHA256"_s, u"pcs"_s}).trimmed(),
                Setting("verifyPeerCertByName", &xrayTLS::verifyPeerCertByName).inLinks("vcn").trimmed(),
                // Xray takes one text with commas as well as a list.
                Setting("alpn", &xrayTLS::alpn).listed(&alpnNames).sifted([](const QStringList &names, const QString &field) {
                    return alpnNames(names.join(u','), field);
                }),
                Setting("fingerprint", &xrayTLS::fingerprint).inLinks("fp").trimmed()
                    .may([](const QString &name) { return Checks::XrayFingerprint(name, false); }),
                Setting("cipherSuites", &xrayTLS::cipherSuites).inLinks("cs")
                    .tidied([](const QString &names) { return splitCipherSuites(names).join(u':'); }),
                Setting("echConfigList", &xrayTLS::echConfigList).inLinks("ech").trimmed(),
                Setting("useSystemCA", &xrayTLS::useSystemCA).onlyInJson(),
                Setting("allowInsecure", &xrayTLS::allowInsecure).onlyInJson(),
            }};
            return table;
        }

        const Wire::Table<xrayReality> &xrayRealityTable() {
            using Wire::Setting;
            static const Wire::Table<xrayReality> table{u"realitySettings"_s, {
                Setting("serverName", &xrayReality::serverName).inLinks("sni").readAs({u"sni"_s, u"peer"_s}).trimmed().asHost(),
                Setting("fingerprint", &xrayReality::fingerprint).inLinks("fp").trimmed()
                    .may([](const QString &name) { return Checks::XrayFingerprint(name, true); }),
                Setting("password", &xrayReality::password).inLinks("pbk").tidied(&ImportRealityPublicKey),
                Setting("shortId", &xrayReality::shortId).inLinks("sid").trimmed(),
                Setting("spiderX", &xrayReality::spiderX).inLinks("spx").trimmed().may([](const QString &path) -> QString {
                    if (path.isEmpty() || path.startsWith(u'/')) return {};
                    return ValidationText::tr("Must start with /, for example /search?q=1.");
                }),
                Setting("mldsa65Verify", &xrayReality::mldsa65Verify).inLinks("pqv").trimmed(),
            }};
            return table;
        }

        // The name is always written, even an empty one.
        template <typename Settings>
        void writeXrayTls(const Wire::Table<Settings> &table, const Settings &from, QUrlQuery &into) {
            if (from.serverName.isEmpty()) into.addQueryItem(u"sni"_s, from.serverName);
            table.write(from, into);
        }

        template <typename Settings>
        QJsonObject savedXrayTls(const Wire::Table<Settings> &table, const Settings &from) {
            QJsonObject object{{u"serverName"_s, u""_s}};
            table.write(from, object);
            return object;
        }

        const QString &globalFingerprint() {
            return dataManager->settingsRepo->utlsFingerprint;
        }

        void putGlobalFingerprint(QJsonObject &into) {
            if (!into.contains("fingerprint"_L1) && !globalFingerprint().isEmpty()) into.insert("fingerprint"_L1, globalFingerprint());
        }

        // Clash sends the address of the server when no name is given.
        QString clashNameForTls(const clash::Entry &entry) {
            return QString::fromStdString(!entry.servername.empty() ? entry.servername : !entry.sni.empty() ? entry.sni : entry.server).trimmed();
        }

        QString unknownCipherSuite(const QString &names) {
            for (const auto &name : splitCipherSuites(names)) {
                if (tlsSecureCipherSuites.contains(name) || tlsInsecureCipherSuites.contains(name)) continue;
                return ValidationText::tr("Xray ignores the unknown cipher suite \"%1\".").arg(name);
            }
            return {};
        }

        QString uselessCipherSuites(const QString &names, const QString &fingerprint) {
            if (names.isEmpty() || fingerprint.trimmed().toLower() == tlsUnsafeFingerprint) return {};
            return ValidationText::tr("Cipher suites only take effect with the unsafe fingerprint.");
        }

        QString echConfigProblem(const QString &config, const QString &serverName) {
            if (config.isEmpty()) return {};
            if (!config.contains("://"_L1)) {
                if (Validation::Base64(config).isEmpty()) return {};
                return ValidationText::tr("Must be a base64 ECHConfigList, or domain+https://dns/dns-query to fetch it over DNS.");
            }
            // Xray asks for the name before the plus, else for the name of the server when that is a domain.
            const auto sent = serverName.trimmed();
            const bool isAddress = Validation::Ip(QString(sent).remove(u'[').remove(u']')).isEmpty();
            const auto name = config.contains(u'+') ? config.section(u'+', 0, 0).trimmed() : isAddress ? QString() : sent;
            return name.isEmpty() ? ValidationText::tr("Fetching ECH over DNS needs a domain SNI; otherwise write it as domain+https://dns/dns-query.") : QString();
        }
    }

    // --- TLS ---

    void xrayTLS::readLink(const Wire::LinkIn &link) {
        xrayTlsTable().read(*this, link);
        for (const auto &key : {u"allowInsecure"_s, u"allow_insecure"_s, u"insecure"_s}) {
            if (link.has(key)) allowInsecure = link.isOn(key) || link.text(key) == "1"_L1;
        }
    }

    void xrayTLS::readSaved(const QJsonObject &object) {
        xrayTlsTable().read(*this, object);
    }

    void xrayTLS::readClash(const clash::Entry &entry) {
        serverName = clashNameForTls(entry);
        for (const auto &item : entry.alpn) {
            if (const auto name = QString::fromStdString(item).trimmed(); !name.isEmpty()) alpn << name;
        }
        // The pin of the certificate; the greeting of a browser is client-fingerprint.
        pinnedPeerCertSha256 = QString::fromStdString(entry.fingerprint).trimmed();
        verifyPeerCertByName = QString::fromStdString(entry.name_cert_verify).trimmed();
        // Clash turns uTLS off with "none". Without a name Xray would imitate Chrome.
        if (IsClashNoFingerprint(entry.client_fingerprint)) fingerprint = tlsUnsafeFingerprint;
        else xrayTlsTable().take(*this, u"fingerprint"_s, QString::fromStdString(entry.client_fingerprint), u"client-fingerprint"_s);
        allowInsecure = entry.skip_cert_verify;
        echConfigList = XrayEchFromClash(entry.ech_opts, u"ech-opts.config"_s);
    }

    void xrayTLS::writeLink(QUrlQuery &into) const {
        writeXrayTls(xrayTlsTable(), *this, into);
    }

    QJsonObject xrayTLS::saved() const {
        return savedXrayTls(xrayTlsTable(), *this);
    }

    QJsonObject xrayTLS::build() const {
        auto object = saved();
        putGlobalFingerprint(object);
        if (dataManager->settingsRepo->skip_cert) object.insert("allowInsecure"_L1, true);
        return object;
    }

    void xrayTLS::check(const XrayReport &report, const QString &serverAddress) const {
        report.warning(u"serverName"_s, Checks::ServerName(serverName), serverName);
        report.error(u"fingerprint"_s, Checks::XrayFingerprint(fingerprint, false), fingerprint);
        report.error(u"pinnedPeerCertSha256"_s, Checks::XrayPinnedSha256(pinnedPeerCertSha256));
        report.warning(u"cipherSuites"_s, unknownCipherSuite(cipherSuites));
        report.warning(u"cipherSuites"_s, uselessCipherSuites(cipherSuites, fingerprint.isEmpty() ? globalFingerprint() : fingerprint));
        report.warning(u"echConfigList"_s, echConfigProblem(echConfigList, serverName.isEmpty() ? serverAddress : serverName));
    }

    // --- REALITY ---

    void xrayReality::readLink(const Wire::LinkIn &link) {
        xrayRealityTable().read(*this, link);
    }

    void xrayReality::readSaved(const QJsonObject &object) {
        auto usual = object;
        // The older name of the key, which Xray still looks at when there is no password.
        if (object.contains("publicKey"_L1) && object["password"_L1].toString().trimmed().isEmpty()) usual.insert("password"_L1, object["publicKey"_L1]);
        xrayRealityTable().read(*this, usual);
    }

    void xrayReality::readClash(const clash::Entry &entry) {
        serverName = clashNameForTls(entry);
        // REALITY cannot do without uTLS, so "none" leaves the choice to Xray.
        if (!IsClashNoFingerprint(entry.client_fingerprint)) {
            xrayRealityTable().take(*this, u"fingerprint"_s, QString::fromStdString(entry.client_fingerprint), u"client-fingerprint"_s);
        }
        password = ImportRealityPublicKey(QString::fromStdString(entry.reality_opts.public_key));
        shortId = QString::fromStdString(entry.reality_opts.short_id).trimmed();
    }

    void xrayReality::writeLink(QUrlQuery &into) const {
        writeXrayTls(xrayRealityTable(), *this, into);
    }

    QJsonObject xrayReality::saved() const {
        return savedXrayTls(xrayRealityTable(), *this);
    }

    QJsonObject xrayReality::build() const {
        auto object = saved();
        putGlobalFingerprint(object);
        // Go's own TLS cannot do REALITY. Without a name Xray imitates Chrome.
        if (object.value("fingerprint"_L1).toString().toLower() == tlsUnsafeFingerprint) object.remove("fingerprint"_L1);
        return object;
    }

    void xrayReality::check(const XrayReport &report) const {
        report.warning(u"serverName"_s, Checks::ServerName(serverName), serverName);
        report.error(u"fingerprint"_s, Checks::XrayFingerprint(fingerprint, true), fingerprint);
        report.error(u"password"_s, Checks::RealityPublicKey(password, true));
        report.error(u"shortId"_s, Checks::RealityShortId(shortId));
        report.error(u"spiderX"_s, spiderX.isEmpty() || spiderX.startsWith(u'/') ? QString() : ValidationText::tr("Must start with /, for example /search?q=1."), spiderX);
        report.error(u"mldsa65Verify"_s, Validation::Base64Key(mldsa65Verify, 1952, true, false, Validation::Empty::Allowed));
    }

    QString XrayEchFromClash(const std::optional<clash::Ech> &options, const QString &field, bool isReported) {
        if (!options || !options->enable) return {};
        const auto config = QString::fromStdString(options->config).trimmed();
        const auto problem = config.isEmpty()
            ? ValidationText::tr("Add the server's base64 ECH config here: Xray cannot look it up the way mihomo does.")
            : Validation::Base64(config);
        if (problem.isEmpty()) return config;
        if (isReported) ParseDiag::Error(field, problem, config);
        return {};
    }

    namespace Checks {
        QString XrayFingerprint(const QString &name, bool isReality) {
            // The three lists of Xray's transport/internet/tls/tls.go.
            static const auto known = u"chrome firefox safari ios android edge 360 qq random randomized randomizednoalpn unsafe "
                                      "hellogolang hellorandomized hellorandomizedalpn hellorandomizednoalpn "
                                      "hellochrome_auto hellochrome_58 hellochrome_62 hellochrome_70 hellochrome_72 hellochrome_83 hellochrome_87 "
                                      "hellochrome_96 hellochrome_100 hellochrome_100_psk hellochrome_102 hellochrome_106_shuffle hellochrome_112_psk_shuf "
                                      "hellochrome_114_padding_psk_shuf hellochrome_115_pq hellochrome_115_pq_psk hellochrome_120 hellochrome_120_pq "
                                      "hellochrome_131 hellochrome_133 "
                                      "hellofirefox_auto hellofirefox_55 hellofirefox_56 hellofirefox_63 hellofirefox_65 hellofirefox_99 "
                                      "hellofirefox_102 hellofirefox_105 hellofirefox_120 hellofirefox_148 "
                                      "helloios_auto helloios_11_1 helloios_12_1 helloios_13 helloios_14 helloandroid_11_okhttp "
                                      "helloedge_auto helloedge_85 helloedge_106 hellosafari_auto hellosafari_16_0 hellosafari_26_3 "
                                      "hello360_auto hello360_7_5 hello360_11_0 helloqq_auto helloqq_11_1"_s.split(u' ');
            const auto text = name.trimmed(), usual = text.toLower();
            if (isReality && usual == "hellogolang"_L1) return ValidationText::tr("REALITY cannot use the hellogolang fingerprint; choose another one.");
            if (usual.isEmpty() || known.contains(usual)) return {};
            return ValidationText::tr("Xray does not know the fingerprint \"%1\". Use chrome, firefox, safari, ios, android, edge, 360, qq, random, randomized or unsafe.").arg(text);
        }

        QString XrayPinnedSha256(const QString &pins) {
            return Validation::EachItem(pins, Validation::Split::Comma, [](const QString &pin) -> QString {
                if (Validation::Hex(QString(pin).remove(u':'), 64, 64, true, Validation::Empty::Required).isEmpty()) return {};
                return ValidationText::tr("Must be a SHA-256 in hexadecimal (64 characters, colons allowed).");
            });
        }
    }
}
