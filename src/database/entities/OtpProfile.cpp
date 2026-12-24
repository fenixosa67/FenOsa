// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/OtpProfile.h"

#include <QVariant>

namespace Configs {
    QString OtpProfile::DisplayName() const {
        if (name.isEmpty() || issuer.isEmpty()) return issuer + name;
        return QStringLiteral("%1 (%2)").arg(issuer, name);
    }

    QJsonObject OtpProfile::ExportToJson() const {
        return {{"id", id},
                {"name", name},
                {"issuer", issuer},
                {"secret", secret},
                {"type", OTP::TypeToString(type)},
                {"algorithm", OTP::AlgorithmToString(algorithm)},
                {"digits", digits},
                {"period", period},
                {"counter", counter}};
    }

    bool OtpProfile::ParseFromJson(const QJsonObject &object) {
        if (object.isEmpty()) return false;
        id = object.contains("id") ? object["id"].toInt(-1) : id;
        name = object["name"].toString();
        issuer = object["issuer"].toString();
        secret = OTP::NormalizeSecret(object["secret"].toString());
        type = OTP::TypeFromString(object["type"].toString());
        algorithm = OTP::AlgorithmFromString(object["algorithm"].toString());
        digits = object["digits"].toInt(OTP::DEFAULT_DIGITS);
        period = object["period"].toInt(OTP::DEFAULT_PERIOD);
        counter = object["counter"].toVariant().toLongLong(); // may also be text
        return !secret.isEmpty();
    }
}
