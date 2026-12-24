// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/vpn/VpnAuth.h"
#include "include/session/Credentials.h"

#include <QList>

#include <memory>
#include <optional>

namespace Configs {
    class OtpProfile;
    class Profile;
}

namespace Engine {
    // Answers a challenge with what is saved in the profile and a one-time code from its entry, so that nobody has to be
    // asked.
    class VpnSavedAnswer {
    public:
        // What a form entry of the profile puts into a field.
        struct FormEntry {
            QString submissionKey;
            QString name;
            QString value;
        };

        // For a profile without a usable entry for the codes it answers nothing.
        explicit VpnSavedAnswer(const Configs::Profile &profile);

        // The profile has all that this challenge asks for.
        bool fits(const VpnAuthChallenge &challenge) const;
        // The code of a clock, to tell whether it would be the same again. Empty for one that is counted.
        QString codeOfNow() const;
        // Takes a code, and none that is counted should be wasted: only when it fits.
        QString takeCode() const;
        VpnAuthAnswer with(const VpnAuthChallenge &challenge, const QString &code) const;

        // None when a field is left that nothing is known about. Whether there is one does not depend on the code.
        static std::optional<QMap<QString, QString>> FilledForm(const QList<VpnAuthField> &fields, const QList<FormEntry> &entries,
                                                                const Session::Credentials &credentials, const QString &code);

    private:
        enum class Kind { None, OpenVpn, OpenConnect };

        Kind m_kind = Kind::None;
        std::shared_ptr<Configs::OtpProfile> m_codes;
        Session::Credentials m_credentials;
        QList<FormEntry> m_entries;
    };
}
