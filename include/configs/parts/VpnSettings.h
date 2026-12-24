// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

#include <memory>

#include "include/configs/parts/Wire.h"
#include "include/validation/Validation.h"

// What IKEv2, OpenConnect and OpenVPN servers have in common.
namespace Configs {
    // Trimmed, without the blank ones. Certificates, keys and lists of names are kept like this.
    QStringList FilledLines(const QStringList &lines);

    // The DNS servers that a VPN names: not used, used for the sites it claims, or for all that is asked through the tunnel.
    inline constexpr auto kTunnelDnsNone = "none";
    inline constexpr auto kTunnelDnsPrefer = "prefer";
    inline constexpr auto kTunnelDnsStrict = "strict";

    // Versions before that setting had two switches in its place.
    void ReadTunnelDns(const QJsonObject &saved, QString &mode);

    // A list of objects. The empty ones are left out both ways.
    template <typename Part>
    void ReadParts(const QJsonObject &from, const QString &key, const Wire::Table<Part> &table, QList<std::shared_ptr<Part>> &into) {
        if (!from.contains(key)) return;
        into.clear();
        const auto list = from.value(key).toArray();
        for (const auto &item : list) {
            const auto object = item.toObject();
            if (object.isEmpty()) continue;
            into.append(std::make_shared<Part>());
            table.read(*into.constLast(), object);
        }
    }

    template <typename Part>
    void WriteParts(QJsonObject &into, const QString &key, const QList<std::shared_ptr<Part>> &parts, QJsonObject (*saved)(const Part &)) {
        QJsonArray list;
        for (const auto &part : parts) {
            if (const auto object = saved(*part); !object.isEmpty()) list.append(object);
        }
        if (!list.isEmpty()) into.insert(key, list);
    }

    // For checks that look at more than one setting. Without a message nothing is wrong.
    void ReportProblem(Validation::Issues &into, const QString &field, const QString &message, const QString &value = {});
    void ReportWarning(Validation::Issues &into, const QString &field, const QString &message, const QString &value = {});
    // Only the first bad item of a list.
    void ReportFirst(Validation::Issues &into, const QString &field, const QStringList &items, const Validation::Rule &rule,
                     Validation::Severity severity = Validation::Severity::Error);

    // The entries of the authenticator are known by their number here, which means another one elsewhere.
    void DropOtpLink(int &otpProfileId, Validation::Issues &issues);

    namespace Checks {
        // Of a port that the core chooses itself when it is 0.
        QString SparePort(const QString &port);
        // The core refuses a certificate or key that is given both ways.
        QString VpnMaterialConflict(const QStringList &pasted, const QString &path);
        // The mark for a one-time code is only replaced while an entry of the authenticator is chosen.
        QString OtpPlaceholderUnbound(const QString &text, int otpProfileId);
    }
} // namespace Configs
