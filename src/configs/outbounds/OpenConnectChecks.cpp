// FenOsa · 2026-12-23 · GPL-3.0
#include <QRegularExpression>

#include <algorithm>
#include <utility>

#include "include/configs/outbounds/openconnect.h"
#include "include/configs/parts/VpnSettings.h"
#include "include/validation/ValidationText.h"

// What an OpenConnect server is warned about beyond the rules that single settings have.
namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // The core reads the address with Go's net/url and takes neither a query nor a fragment.
        QString openConnectPathProblem(const QString &path) {
            static const QRegularExpression loosePercent(u"%(?![0-9A-Fa-f]{2})"_s);
            if (path.contains(u'?') || path.contains(u'#')) return ValidationText::tr("Remove the part from ? or #; the server takes only a path such as /vpn.");
            return path.contains(loosePercent) ? ValidationText::tr("A % must start an escape such as %20.") : QString();
        }

        // A public key is given in Base64, a certificate in hexadecimal. The start of it is enough for the core.
        QString openConnectPinProblem(const QString &line) {
            static const QRegularExpression hexadecimal(u"\\A[0-9A-Fa-f]{4,}\\z"_s), base64(u"\\A[0-9A-Za-z+/]{2,42}[0-9A-Za-z+/=]{2}\\z"_s);
            const auto pin = line.trimmed();
            if (pin.isEmpty()) return {};
            const auto colon = pin.indexOf(u':');
            const auto kind = pin.first(std::max<qsizetype>(colon, 0));
            const auto value = pin.sliced(colon + 1);
            if (kind == "pin-sha256"_L1) {
                const bool isGood = value.contains(base64) && (value.size() < 44 || Validation::Base64Key(value, 32).isEmpty());
                return isGood ? QString() : ValidationText::tr("After pin-sha256: write the base64 SHA-256 of the public key (44 characters).");
            }
            if (colon >= 0 && kind != "sha1"_L1 && kind != "sha256"_L1) {
                return ValidationText::tr("Write the fingerprint without colons between the bytes, or as sha1:, sha256: or pin-sha256:.");
            }
            const int most = kind == "sha256"_L1 ? 64 : 40;
            if (value.size() <= most && value.contains(hexadecimal)) return {};
            return ValidationText::tr("Use at least 4 hexadecimal characters of the fingerprint (up to %1).").arg(most);
        }

        QString openConnectPairProblem(bool hasCertificate, bool hasKey) {
            if (hasCertificate == hasKey) return {};
            return hasCertificate ? ValidationText::tr("Add the key that belongs to this certificate.") : ValidationText::tr("Add the certificate that belongs to this key.");
        }

        QString openConnectTokenProblem(const OpenConnectToken &token) {
            if (token.mode.isEmpty()) return {};
            if (const auto problem = Validation::OneOf(token.mode, {u"totp"_s, u"hotp"_s, u"stoken"_s, u"oidc"_s}); !problem.isEmpty()) return problem;
            const int given = int(!token.secret.isEmpty()) + int(!token.secret_path.isEmpty());
            if (given == 2) return ValidationText::tr("Set the token secret either directly or as a file, not both.");
            return given == 0 ? ValidationText::tr("The software token needs its secret, directly or as a file.") : QString();
        }

        bool isTokenLost(const OpenConnectToken &token) {
            if (!token.mode.isEmpty()) return false;
            const QStringList texts{token.secret, token.secret_path, token.pin, token.password, token.device_id};
            return token.counter > 0 || std::ranges::any_of(texts, [](const QString &text) { return !text.isEmpty(); });
        }

        QString openConnectFormProblem(const OpenConnectFormEntry &entry) {
            if (entry.submission_key.isEmpty() && (entry.form_id.isEmpty() || entry.name.isEmpty())) {
                return ValidationText::tr("Needs a submission key, or a form ID and a field name.");
            }
            return entry.promote && !entry.value.isEmpty() ? ValidationText::tr("A promoted field is asked for when connecting, so it cannot also have a value.") : QString();
        }
    }

    // Only these three makers have a list of their own.
    QString openconnect::reportedOsProblem() const {
        if (!flavor.isEmpty() && flavor != "anyconnect"_L1 && flavor != "gp"_L1 && flavor != "pulse"_L1) return {};
        return Validation::OneOf(reported_os, {u"linux"_s, u"linux-64"_s, u"win"_s, u"mac-intel"_s, u"android"_s, u"apple-ios"_s});
    }

    void openconnect::checkConnection(Validation::Issues &into) const {
        ReportProblem(into, u"server_path"_s, openConnectPathProblem(server_path.trimmed()), server_path);
        ReportProblem(into, u"reported_os"_s, reportedOsProblem(), reported_os);
        if (compression_disabled && compression_mode == "all"_L1) {
            ReportProblem(into, u"compression_mode"_s, ValidationText::tr("Compression is disabled, so the mode must be empty or stateless."), compression_mode);
        }
        for (const auto &[field, size] : {std::pair(u"mtu"_s, mtu), std::pair(u"base_mtu"_s, base_mtu)}) {
            if (size > 0 && size < 576) ReportWarning(into, field, ValidationText::tr("The core raises values below 576 to 576."), QString::number(size));
        }
        constexpr qint64 shortestNs = 2'000'000'000;
        const auto interval = Validation::ParseDurationNs(dpd_interval.trimmed()).value_or(0);
        if (interval > 0 && interval < shortestNs) ReportWarning(into, u"dpd_interval"_s, ValidationText::tr("The core raises values below 2s to 2s."), dpd_interval);
    }

    void openconnect::checkFiles(Validation::Issues &into) const {
        const struct { const char *field; const QStringList &pasted; const QString &path; } materials[]{
            {"tls.certificate_authority", tls->certificate_authority, tls->certificate_authority_path},
            {"tls.client_certificate", tls->client_certificate, tls->client_certificate_path},
            {"tls.client_key", tls->client_key, tls->client_key_path},
            {"tls.mca_certificate", tls->mca_certificate, tls->mca_certificate_path},
            {"tls.mca_key", tls->mca_key, tls->mca_key_path},
        };
        for (const auto &[field, pasted, path] : materials) ReportProblem(into, QString::fromLatin1(field), Checks::VpnMaterialConflict(pasted, path));

        const auto isGiven = [](const QStringList &pasted, const QString &path) { return !pasted.isEmpty() || !path.trimmed().isEmpty(); };
        ReportProblem(into, u"tls.client_certificate"_s,
                      openConnectPairProblem(isGiven(tls->client_certificate, tls->client_certificate_path), isGiven(tls->client_key, tls->client_key_path)));
        ReportProblem(into, u"tls.mca_certificate"_s,
                      openConnectPairProblem(isGiven(tls->mca_certificate, tls->mca_certificate_path), isGiven(tls->mca_key, tls->mca_key_path)));

        for (qsizetype i = 0; i < tncc->certificates.size(); ++i) {
            const auto &item = *tncc->certificates[i];
            ReportProblem(into, u"tncc.certificates[%1]"_s.arg(i), Checks::VpnMaterialConflict(item.certificate, item.certificate_path));
        }

        ReportFirst(into, u"tls.peer_fingerprint"_s, tls->peer_fingerprint, openConnectPinProblem);
    }

    void openconnect::checkSignIn(Validation::Issues &into) const {
        ReportProblem(into, u"token"_s, openConnectTokenProblem(*token), token->mode);
        if (isTokenLost(*token)) {
            ReportWarning(into, u"token"_s, ValidationText::tr("Without a token mode these settings are not used or saved; pick a mode or clear them."));
        }
        if (token->counter > 0 && !token->mode.isEmpty() && token->mode != "hotp"_L1) {
            ReportWarning(into, u"token.counter"_s, ValidationText::tr("Only hotp tokens use the counter."));
        }

        const int known = int(!mobile->platform_version.isEmpty()) + int(!mobile->device_type.isEmpty()) + int(!mobile->device_unique_id.isEmpty());
        if (known == 1 || known == 2) ReportProblem(into, u"mobile"_s, ValidationText::tr("Fill in all three mobile fields or leave them all empty."));

        QStringList mayHoldCode{username, password, token->pin, token->password};
        for (qsizetype i = 0; i < form_entries.size(); ++i) {
            ReportProblem(into, u"form_entries[%1]"_s.arg(i), openConnectFormProblem(*form_entries[i]));
            mayHoldCode << form_entries[i]->value;
        }
        // An import never brings the link to an entry along, so this is no more than a reminder.
        for (const auto &text : mayHoldCode) {
            const auto reminder = Checks::OtpPlaceholderUnbound(text, otp_profile_id);
            if (reminder.isEmpty()) continue;
            ReportWarning(into, u"otp_profile_id"_s, reminder);
            break;
        }
    }

    void openconnect::dropForeign(Validation::Issues &issues) {
        DropOtpLink(otp_profile_id, issues);
        // Each of them is a program that the core would run while it signs in.
        const auto drop = [&issues](const QString &field, QString &path, const QString &message) {
            if (!path.isEmpty()) ReportWarning(issues, field, message, std::exchange(path, {}));
        };
        drop(u"csd.wrapper_path"_s, csd->wrapper_path,
             ValidationText::tr("Removed the CSD wrapper path from the imported profile: it names a program that would run when signing in."));
        drop(u"hip.wrapper_path"_s, hip->wrapper_path,
             ValidationText::tr("Removed the HIP wrapper path from the imported profile: it names a program that would run when signing in."));
        drop(u"tncc.wrapper_path"_s, tncc->wrapper_path,
             ValidationText::tr("Removed the TNCC wrapper path from the imported profile: it names a program that would run when signing in."));
    }
} // namespace Configs
