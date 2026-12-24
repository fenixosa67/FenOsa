// FenOsa · 2026-12-23 · GPL-3.0
#include "include/session/Credentials.h"

#include "include/database/DatabaseManager.h"
#include "include/database/OtpProfilesRepo.h"

#include <QHash>

#include <mutex>

namespace Session {
    namespace {
        thread_local int codesOff = 0;
        thread_local int checkBuilds = 0;

        std::mutex typedLock;
        QHash<int, Credentials> typed;
    }

    QString WithOtp(const QString &text, const QString &code) {
        return code.isEmpty() ? text : QString(text).replace(OtpPlaceholder, code);
    }

    QString TakeOtpCode(int entryId) {
        if (codesOff > 0 || entryId < 0 || Configs::dataManager == nullptr || Configs::dataManager->otpProfilesRepo == nullptr) return {};
        // Two sign-ins at the same moment must not get the same counted code.
        static std::mutex oneAtATime;
        const std::lock_guard hold(oneAtATime);
        auto &entries = *Configs::dataManager->otpProfilesRepo;
        const auto entry = entries.GetOtpProfile(entryId);
        if (entry == nullptr || !entry->Validate().isEmpty()) return {};
        if (entry->type == OTP::Type::HOTP) {
            ++entry->counter;
            entries.Save(entry);
        }
        return entry->CurrentCode();
    }

    NoOtpCodes::NoOtpCodes() { ++codesOff; }
    NoOtpCodes::~NoOtpCodes() { --codesOff; }

    void SetTypedCredentials(int profileId, const Credentials &credentials) {
        if (profileId < 0) return;
        const std::lock_guard hold(typedLock);
        typed.insert(profileId, credentials);
    }

    void ForgetTypedCredentials(int profileId) {
        const std::lock_guard hold(typedLock);
        typed.remove(profileId);
    }

    Credentials CredentialsOf(int profileId, const Credentials &saved) {
        const std::lock_guard hold(typedLock);
        return typed.value(profileId, saved);
    }

    CheckBuild::CheckBuild() { ++checkBuilds; }
    CheckBuild::~CheckBuild() { --checkBuilds; }

    bool IsCheckBuild() { return checkBuilds > 0; }
}
