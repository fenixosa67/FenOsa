// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/vpn/VpnSavedAnswer.h"

#include "include/configs/outbounds/openconnect.h"
#include "include/configs/outbounds/openvpn.h"
#include "include/database/DatabaseManager.h"
#include "include/database/OtpProfilesRepo.h"
#include "include/database/entities/Profile.h"

#include <algorithm>

namespace Engine {
    namespace {
        const QLatin1String signInKind("credentials");

        bool mentions(const VpnAuthField &field, std::initializer_list<QLatin1String> words) {
            const QString text = field.name + u' ' + field.label;
            return std::ranges::any_of(words, [&](QLatin1String word) { return text.contains(word, Qt::CaseInsensitive); });
        }

        bool asksForCode(const VpnAuthField &field) {
            using namespace Qt::StringLiterals;
            return mentions(field, {"token"_L1, "otp"_L1, "passcode"_L1, "one-time"_L1, "onetime"_L1, "second"_L1, "challenge"_L1,
                                    "verification"_L1, "authenticator"_L1});
        }

        bool asksForUser(const VpnAuthField &field) {
            using namespace Qt::StringLiterals;
            return mentions(field, {"user"_L1, "login"_L1, "account"_L1});
        }

        bool isFor(const VpnSavedAnswer::FormEntry &entry, const VpnAuthField &field) {
            if (!entry.submissionKey.isEmpty()) return entry.submissionKey == field.submissionKey;
            // The core has filled in the entries that are given by name, all but those that wait for a code.
            return !entry.name.isEmpty() && entry.name == field.name && entry.value.contains(Session::OtpPlaceholder);
        }
    }

    VpnSavedAnswer::VpnSavedAnswer(const Configs::Profile &profile) {
        const auto *openVpn = profile.OpenVPN();
        const auto *openConnect = profile.OpenConnect();
        int codesId = -1;
        Session::Credentials saved;
        if (openVpn != nullptr) {
            codesId = openVpn->otp_profile_id;
            saved = {openVpn->username, openVpn->password};
        } else if (openConnect != nullptr) {
            codesId = openConnect->otp_profile_id;
            saved = {openConnect->username, openConnect->password};
        }
        if (codesId < 0) return;
        m_codes = Configs::dataManager->otpProfilesRepo->GetOtpProfile(codesId);
        if (m_codes == nullptr || !m_codes->Validate().isEmpty()) return;

        m_kind = openVpn != nullptr ? Kind::OpenVpn : Kind::OpenConnect;
        m_credentials = Session::CredentialsOf(profile.id, saved);
        if (openConnect == nullptr) return;
        for (const auto &entry : openConnect->form_entries) {
            if (entry != nullptr && !entry->promote) m_entries.append({entry->submission_key, entry->name, entry->value});
        }
    }

    bool VpnSavedAnswer::fits(const VpnAuthChallenge &challenge) const {
        switch (m_kind) {
            case Kind::None:
                return false;
            case Kind::OpenVpn:
                if (challenge.kind == signInKind) return !m_credentials.user.isEmpty() || !m_credentials.password.isEmpty();
                return challenge.kind == QLatin1String("secret");
            case Kind::OpenConnect:
                return challenge.kind == QLatin1String("form") && FilledForm(challenge.fields, m_entries, m_credentials, {});
        }
        return false;
    }

    QString VpnSavedAnswer::codeOfNow() const {
        return m_codes != nullptr && m_codes->type == OTP::Type::TOTP ? m_codes->CurrentCode() : QString();
    }

    QString VpnSavedAnswer::takeCode() const {
        return m_codes != nullptr ? Session::TakeOtpCode(m_codes->id) : QString();
    }

    VpnAuthAnswer VpnSavedAnswer::with(const VpnAuthChallenge &challenge, const QString &code) const {
        if (m_kind == Kind::OpenConnect) {
            return {.formValues = FilledForm(challenge.fields, m_entries, m_credentials, code).value_or(QMap<QString, QString>())};
        }
        if (challenge.kind != signInKind) return {.secret = code};
        return {
            .username = Session::WithOtp(m_credentials.user, code),
            .password = Session::WithOtp(m_credentials.password, code),
            .secret = code,
        };
    }

    std::optional<QMap<QString, QString>> VpnSavedAnswer::FilledForm(const QList<VpnAuthField> &fields, const QList<FormEntry> &entries,
                                                                     const Session::Credentials &credentials, const QString &code) {
        if (fields.isEmpty()) return std::nullopt;
        QMap<QString, QString> values;
        bool hasGivenPassword = false;
        for (const auto &field : fields) {
            QString value;
            // The last one, should there be several for it.
            const auto entry = std::find_if(entries.crbegin(), entries.crend(), [&](const FormEntry &e) { return isFor(e, field); });
            if (entry != entries.crend()) {
                value = Session::WithOtp(entry->value, code);
            } else if (field.kind == QLatin1String("password")) {
                // The first one is for the password, any other for the code, whatever they are called.
                const bool isPassword = !hasGivenPassword && !credentials.password.isEmpty() && !asksForCode(field);
                value = isPassword ? Session::WithOtp(credentials.password, code) : code;
                hasGivenPassword |= isPassword;
            } else if (asksForUser(field) && !credentials.user.isEmpty()) {
                value = Session::WithOtp(credentials.user, code);
            } else if (!field.value.isEmpty()) {
                value = field.value; // as the server suggests
            } else {
                return std::nullopt;
            }
            values.insert(field.submissionKey, value);
        }
        return values;
    }
}
