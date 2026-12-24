// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/trusttunnel.h"

#include <algorithm>

#include "include/base/Net.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        struct TlsProfile {
            QLatin1StringView name;
            // The nearest that uTLS has. Empty: none.
            QString fingerprint;
        };

        // In the order of their numbers in the official links.
        const TlsProfile trustTunnelProfiles[] = {
            {"chrome"_L1, u"chrome"_s}, {"chrome_canary"_L1, u"chrome"_s}, {"safari"_L1, u"safari"_s}, {"firefox"_L1, u"firefox"_s},
            // The Android of uTLS is this library.
            {"okhttp"_L1, u"android"_s},
            {"openssl"_L1, {}},
            // A plain library that does not pretend to be a browser: so is Go's.
            {"boringssl"_L1, tlsUnsafeFingerprint},
        };

        const TlsProfile *trustTunnelProfile(const QString &name) {
            const auto wanted = name.trimmed().toLower();
            const auto end = std::end(trustTunnelProfiles);
            const auto found = std::find_if(std::begin(trustTunnelProfiles), end, [&wanted](const TlsProfile &profile) { return profile.name == wanted; });
            return found == end ? nullptr : found;
        }

        // The core takes any other name for "bbr" and says nothing. Empty: not one of them, which the import notes.
        QString knownTrustTunnelCongestion(const QString &text, const QString &field) {
            static const QStringList known{u""_s, u"bbr"_s, u"cubic"_s, u"reno"_s, u"bbr_standard"_s, u"bbr2"_s, u"bbr_variant"_s};
            const auto name = LegacyComboValue(text, known);
            return !ParseDiag::Active() || AcceptOptional(field, Validation::OneOf(name, known), name) ? name : QString();
        }

        QString trustTunnelCongestion(const QString &text) {
            return knownTrustTunnelCongestion(text, u"quic_congestion_control"_s);
        }

        // Clash has names of its own.
        QString trustTunnelClashCongestion(const std::string &text) {
            const auto name = QString::fromStdString(text).trimmed().toLower();
            if (name == "new_reno"_L1) return u"reno"_s;
            if (name == "bbr_meta_v1"_L1 || name == "bbr_meta_v2"_L1) return u"bbr"_s;
            return knownTrustTunnelCongestion(name, u"congestion-controller"_s);
        }

        QString clientRandomProblem(const QString &text) {
            const auto value = text.trimmed();
            const auto slash = value.indexOf(u'/');
            const auto prefix = slash < 0 ? value : value.first(slash);
            const auto mask = slash < 0 ? prefix : value.sliced(slash + 1);
            const bool isHex = Validation::Hex(prefix, 2, 64, true, Validation::Empty::Required).isEmpty() && Validation::Hex(mask, 0, 0).isEmpty();
            if (value.isEmpty() || (isHex && mask.size() == prefix.size())) return {};
            return ValidationText::tr("Use 1 to 32 bytes in hex, optionally followed by /mask of the same length, for example a0b0/f0f0.");
        }

        QString clientRandomKeyProblem(const QString &text) {
            return Validation::Hex(text, 0, 0);
        }

        const Wire::Table<trusttunnel> &trustTunnelSettings() {
            using Wire::Setting;
            static const Wire::Table<trusttunnel> table{
                Setting("username", &trusttunnel::username).onlyInJson(),
                Setting("password", &trusttunnel::password).onlyInJson(),
                Setting("health_check", &trusttunnel::health_check),
                Setting("quic", &trusttunnel::quic).onlyInJson(),
                Setting("quic_congestion_control", &trusttunnel::congestion_control).onlyInJson().tidied(&trustTunnelCongestion)
                    .when([](const trusttunnel &server) { return server.quic; }),
                Setting("custom_sni", &trusttunnel::custom_sni).trimmed().asHost().must(&Configs::Checks::ServerName),
                // Whoever knows them is let in.
                Setting("client_random", &trusttunnel::client_random).trimmed().must(&clientRandomProblem).secret(),
                Setting("client_random_auth_key", &trusttunnel::client_random_auth_key).trimmed().must(&clientRandomKeyProblem).secret(),
            };
            return table;
        }

        // The random bytes are made from the key and the very name that is sent.
        QString keyNameProblem(const TLS &tls, const QString &sentName) {
            if (tls.disable_sni) return ValidationText::tr("Client Random Key cannot be combined with Disable SNI.");
            if (tls.tls_tricks.value_or(false)) return ValidationText::tr("Client Random Key cannot be combined with mixed-case SNI.");
            auto name = sentName.trimmed();
            while (name.endsWith(u'.')) name.chop(1);
            if (!name.isEmpty() && !IsIpAddress(name)) return {};
            return ValidationText::tr("Client Random Key needs a domain name as the SNI; set Custom SNI or the TLS server name.");
        }

        // What the core cannot do at once. On QUIC there is neither uTLS nor REALITY.
        QString greetingProblem(const TLS &tls, bool hasClientRandom, bool hasCustomSni, bool isQuic) {
            if (hasClientRandom && tls.ech.enabled) return ValidationText::tr("Client random cannot be combined with ECH.");
            if (hasCustomSni && tls.ech.enabled) return ValidationText::tr("Custom SNI cannot be combined with ECH.");
            if (hasCustomSni && tls.disable_sni) return ValidationText::tr("Custom SNI cannot be combined with Disable SNI.");
            if (isQuic) return {};
            if ((hasClientRandom || hasCustomSni) && tls.reality.enabled) {
                return ValidationText::tr("Client random and custom SNI cannot be combined with REALITY.");
            }
            const bool isCustomGreeting = tls.utls.enabled && tls.utls.fingerprint == "custom"_L1;
            return hasClientRandom && isCustomGreeting ? ValidationText::tr("Client random cannot be combined with the custom uTLS fingerprint.") : QString();
        }
    }

    bool trusttunnel::KnowsTlsProfile(const QString &profile) {
        return trustTunnelProfile(profile) != nullptr;
    }

    bool trusttunnel::applyTlsProfile(const QString &name) {
        const auto profile = trustTunnelProfile(name);
        if (profile == nullptr) {
            ParseDiag::Error(u"tls_profile"_s, ValidationText::tr("Unknown TLS profile."), name);
        } else if (profile->fingerprint.isEmpty()) {
            ParseDiag::Warn(u"tls_profile"_s, ValidationText::tr("FenOsa has no OpenSSL fingerprint, so the default one is used."), name);
        } else {
            tls.utls.enabled = true;
            tls.utls.fingerprint = profile->fingerprint;
        }
        return profile != nullptr;
    }

    // One byte, the number of the profile. A withdrawn version wrote the name.
    bool trusttunnel::readDeepLinkProfile(const QByteArray &value) {
        const int number = value.size() == 1 ? static_cast<quint8>(value.front()) : -1;
        if (number >= 0 && number < static_cast<int>(std::size(trustTunnelProfiles))) return applyTlsProfile(trustTunnelProfiles[number].name);
        ParseDiag::Error(u"tls_profile"_s, ValidationText::tr("Unknown TLS profile."), number < 0 ? QString::fromUtf8(value) : QString::number(number));
        return false;
    }

    bool trusttunnel::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        if (from.url().host().isEmpty() && from.url().hasQuery()) return readDeepLink(from.url().query(QUrl::FullyEncoded));
        Server::readLink(from);
        if (server_port == 0) server_port = 443;
        username = from.url().userName();
        password = from.url().password();
        trustTunnelSettings().read(*this, from);
        // It stands for QUIC there.
        quic = from.has(u"congestion_control"_s);
        congestion_control = trustTunnelCongestion(from.text(u"congestion_control"_s));
        tls.readLink(from);
        tls.enabled = true;
        return !username.isEmpty() && !password.isEmpty() && !server.isEmpty();
    }

    bool trusttunnel::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "trusttunnel"_L1) return false;
        Server::readSaved(object);
        trustTunnelSettings().read(*this, object);
        Wire::ReadPart(object, u"tls"_s, tls);
        return true;
    }

    bool trusttunnel::readClash(const clash::Entry &entry) {
        if (entry.type != "trusttunnel") return false;
        Server::readClash(entry);
        username = QString::fromStdString(entry.username);
        password = QString::fromStdString(entry.password);
        health_check = entry.health_check;
        quic = entry.quic;
        if (quic) congestion_control = trustTunnelClashCongestion(entry.congestion_controller);
        if (quic && (entry.cwnd > 0 || !entry.bbr_profile.empty())) {
            ParseDiag::Warn(u"cwnd"_s, ValidationText::tr("FenOsa's TrustTunnel has no cwnd or bbr-profile option, so the core's defaults are used."));
        }
        tls.readClash(entry);
        tls.enabled = true;

        const auto checked = toAceHost(QString::fromStdString(entry.name_cert_verify).trimmed());
        if (checked.isEmpty()) return true;
        // Clash sends one name and checks the certificate against this other one.
        const auto sent = tls.server_name.isEmpty() ? server : tls.server_name;
        if (checked.compare(sent, Qt::CaseInsensitive) != 0) {
            // An address is never sent as a name.
            if (IsIpAddress(sent)) tls.disable_sni = true;
            else custom_sni = sent;
            tls.server_name = checked;
        }
        if (tls.insecure && tls.certificate_sha256.isEmpty()) {
            ParseDiag::Warn(u"name-cert-verify"_s,
                            ValidationText::tr("With skip-cert-verify on, the certificate is not checked at all. Turn off Allow insecure to check it against this name."),
                            checked);
        }
        return true;
    }

    QString trusttunnel::link() const {
        Wire::LinkOut out(u"tt"_s, *this);
        out.user(username, password);
        if (quic) out.add(u"congestion_control"_s, congestion_control.isEmpty() ? u"bbr"_s : congestion_control);
        trustTunnelSettings().write(*this, out.query());
        tls.writeLink(out.query());
        return out.text();
    }

    QJsonObject trusttunnel::saved() const {
        auto object = Wire::Typed(u"trusttunnel"_s, Server::saved());
        trustTunnelSettings().write(*this, object);
        Wire::WritePart(object, u"tls"_s, tls.saved());
        return object;
    }

    BuildResult trusttunnel::build() const {
        Wire::CoreObject core(u"trusttunnel"_s, Server::build());
        trustTunnelSettings().build(*this, core.fields());
        core.put(u"tls"_s, builtTls());
        return core.result();
    }

    BuildResult trusttunnel::builtTls() const {
        auto [object, error] = tls.build();
        if (object.isEmpty() || !error.isEmpty()) return {{}, error};
        // The official client looks like Chrome when nothing else was chosen.
        const bool isPlain = tls.utls.chosen() == tlsUnsafeFingerprint;
        if (!isPlain && !object.contains("utls"_L1)) object.insert("utls"_L1, QJsonObject{{u"enabled"_s, true}, {u"fingerprint"_s, u"chrome"_s}});
        // QUIC brings its own TLS, where every connection would fail with these.
        if (quic) {
            object.remove("utls"_L1);
            object.remove("reality"_L1);
        }
        // Here it can only come from the program's settings, and the core does not take it together with a key.
        if (!client_random_auth_key.isEmpty()) object.remove("tls_tricks"_L1);
        return {object, {}};
    }

    QString trusttunnel::typeName() const {
        return u"TrustTunnel"_s;
    }

    SecurityInfo trusttunnel::security() const {
        return SecurityOf(activeTls(), quic ? u"QUIC"_s : QString());
    }

    void trusttunnel::check(Validation::Issues &into) const {
        Server::check(into);
        trustTunnelSettings().check(*this, into);
        const auto report = [&into](const QString &field, const QString &message) {
            if (!message.isEmpty()) into.append({Validation::Severity::Error, field, message, {}});
        };
        if (username.trimmed().isEmpty() || password.isEmpty()) report(u"username"_s, ValidationText::tr("TrustTunnel needs both a username and a password."));
        const bool hasRandom = !client_random.isEmpty(), hasKey = !client_random_auth_key.isEmpty();
        const auto keyField = u"client_random_auth_key"_s;
        if (hasRandom && hasKey) report(keyField, ValidationText::tr("Use either Client Random or Client Random Key, not both."));
        if (hasKey) report(keyField, keyNameProblem(tls, !custom_sni.isEmpty() ? custom_sni : !tls.server_name.isEmpty() ? tls.server_name : server));
        report(u"tls"_s, greetingProblem(tls, hasRandom || hasKey, !custom_sni.isEmpty(), quic));
    }
} // namespace Configs
