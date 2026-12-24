// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QLatin1StringView>
#include <QString>

// The name, password and one-time code that a corporate VPN is signed in to with.
namespace Session {
    // Stands for the one-time code in the saved name, password and form fields.
    inline constexpr QLatin1StringView OtpPlaceholder("{otp}");

    QString WithOtp(const QString &text, const QString &code);

    // A code from the saved entry; empty when there is no such entry. One that counts its codes moves on to the next with every
    // call, so call this only for a real sign-in.
    QString TakeOtpCode(int entryId);

    // While one exists, TakeOtpCode() gives nothing on this thread: a configuration that is only shown must not use codes up.
    class NoOtpCodes {
    public:
        NoOtpCodes();
        ~NoOtpCodes();
        Q_DISABLE_COPY_MOVE(NoOtpCodes)
    };

    struct Credentials {
        QString user;
        QString password;
    };

    // Typed in while connecting. Kept in memory until the profile is stopped and never saved.
    void SetTypedCredentials(int profileId, const Credentials &credentials);
    void ForgetTypedCredentials(int profileId);
    // The typed ones, else the saved ones.
    Credentials CredentialsOf(int profileId, const Credentials &saved);

    // While one exists, this thread builds the configuration of a check. That runs for a moment with nobody to ask for a code.
    class CheckBuild {
    public:
        CheckBuild();
        ~CheckBuild();
        Q_DISABLE_COPY_MOVE(CheckBuild)
    };

    bool IsCheckBuild();
}
