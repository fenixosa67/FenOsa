// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/otp/Otp.h"

#include <QJsonObject>
#include <QString>

namespace Configs {
    // A saved source of one-time codes.
    class OtpProfile : public OTP::Entry {
    public:
        int id = -1;

        OtpProfile() = default;
        explicit OtpProfile(const Entry &entry) : Entry(entry) {}

        [[nodiscard]] QString DisplayName() const;

        [[nodiscard]] QString CurrentCode() const { return OTP::GenerateCode(*this); }
        [[nodiscard]] int SecondsRemaining() const { return OTP::SecondsRemaining(*this); }
        [[nodiscard]] QString Validate() const { return OTP::Validate(*this); } // what is wrong with it

        [[nodiscard]] QString ExportToLink() const { return OTP::ExportToLink(*this); }
        [[nodiscard]] QJsonObject ExportToJson() const;
        // False when there is no secret in it. An id is taken over only if there is one.
        bool ParseFromJson(const QJsonObject &object);
    };
}
