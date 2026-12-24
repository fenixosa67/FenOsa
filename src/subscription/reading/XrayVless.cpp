// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/XrayVless.h"

#include "include/configs/common/xrayStreamSetting.h"
#include "include/configs/outbounds/xrayVless.h"
#include "include/configs/parts/TlsChecks.h"
#include "include/subscription/reading/Collector.h"

#include <QCoreApplication>
#include <QJsonArray>

#include <algorithm>
#include <span>

namespace {
    using Subscription::Reading::LostKey;

    // What Xray expects of a value. Anything else makes it refuse the outbound, so it cannot be lost either.
    enum class Shape { Switch, Text, TextOrList, Block };

    // Kept: the server type reads it, but in this spelling alone, while Xray does not mind upper and lower case.
    enum class Fate { Kept, Dropped };

    struct KeyRule {
        const char *name;
        Shape shape;
        Fate fate = Fate::Kept;
        bool isProtection = false;
    };

    constexpr KeyRule streamRule[] = {{"streamSettings", Shape::Block, Fate::Kept, true}};
    constexpr KeyRule securityRule[] = {{"security", Shape::Text, Fate::Kept, true}};
    constexpr KeyRule tlsBlockRule[] = {{"tlsSettings", Shape::Block, Fate::Kept, true}};
    constexpr KeyRule realityBlockRule[] = {{"realitySettings", Shape::Block, Fate::Kept, true}};
    constexpr KeyRule tlsRules[] = {
        {"allowInsecure", Shape::Switch},
        {"alpn", Shape::TextOrList},
        {"cipherSuites", Shape::Text},
        {"curvePreferences", Shape::TextOrList, Fate::Dropped},
        {"echConfigList", Shape::Text, Fate::Kept, true},
        {"fingerprint", Shape::Text},
        {"maxVersion", Shape::Text, Fate::Dropped},
        {"minVersion", Shape::Text, Fate::Dropped},
        {"pinnedPeerCertSha256", Shape::Text, Fate::Kept, true},
        {"serverName", Shape::Text},
        {"useSystemCA", Shape::Switch},
        {"verifyPeerCertByName", Shape::Text, Fate::Kept, true},
    };
    constexpr KeyRule realityRules[] = {
        {"fingerprint", Shape::Text},
        {"mldsa65Verify", Shape::Text, Fate::Kept, true},
        {"password", Shape::Text, Fate::Kept, true},
        {"publicKey", Shape::Text, Fate::Kept, true},
        {"serverName", Shape::Text},
        {"shortId", Shape::Text, Fate::Kept, true},
        {"spiderX", Shape::Text},
    };

    bool holds(const QJsonValue &value, Shape shape) {
        const bool isText = !value.toString().trimmed().isEmpty();
        switch (shape) {
        case Shape::Switch: return value.toBool();
        case Shape::Text: return isText;
        case Shape::TextOrList: return isText || !value.toArray().isEmpty();
        case Shape::Block: return !value.toObject().isEmpty();
        }
        return false;
    }

    // Adds what one block loses; says whether that was anything.
    bool lookForLost(const QJsonObject &block, const QString &path, std::span<const KeyRule> rules, QList<LostKey> &lost) {
        const auto before = lost.size();
        for (auto it = block.begin(); it != block.end(); ++it) {
            const auto rule = std::find_if(rules.begin(), rules.end(), [&](const KeyRule &one) {
                return it.key().compare(QLatin1String(one.name), Qt::CaseInsensitive) == 0;
            });
            if (rule == rules.end() || !holds(it.value(), rule->shape)) continue;
            const QString spelling = QLatin1String(rule->name);
            const bool isKept = rule->fate == Fate::Kept;
            if (isKept && it.key() == spelling) continue;
            lost.append({path + it.key(), isKept ? spelling : QString(), rule->isProtection});
        }
        return lost.size() > before;
    }

    QJsonObject firstOf(const QJsonValue &list) {
        return list.toArray().first().toObject();
    }

    QString textOfKey(const QJsonObject &object, const char *key) {
        return object.value(QLatin1String(key)).toString();
    }

    // Xray reads "sockopt" in any spelling; the server keeps neither of these two settings.
    bool dialsInItsOwnWay(const QJsonObject &stream) {
        const auto isKey = [](const QString &key, const char *name) { return key.compare(QLatin1String(name), Qt::CaseInsensitive) == 0; };
        for (auto part = stream.begin(); part != stream.end(); ++part) {
            if (!isKey(part.key(), "sockopt")) continue;
            const auto keys = part.value().toObject().keys();
            if (std::any_of(keys.begin(), keys.end(), [&](const QString &key) { return isKey(key, "dialerProxy") || isKey(key, "domainStrategy"); })) return true;
        }
        return false;
    }

    bool hasRepairedReality(const QJsonObject &written, const Configs::xrayReality &read) {
        const auto password = textOfKey(written, "password");
        const bool hasPassword = !password.trimmed().isEmpty();
        // Xray prefers any password to the public key, blanks too, and then fails.
        if (!hasPassword && !password.isEmpty()) return true;
        // REALITY does not work with this one, so it is left out when the config is built.
        if (read.fingerprint.toLower() == Configs::tlsUnsafeFingerprint) return true;
        return (hasPassword ? password : textOfKey(written, "publicKey")) != read.password || textOfKey(written, "fingerprint") != read.fingerprint
               || textOfKey(written, "shortId") != read.shortId || textOfKey(written, "mldsa65Verify") != read.mldsa65Verify;
    }
}

namespace Subscription::Reading {
    QJsonObject FlatVless(const QJsonObject &outbound, Validation::Issues &issues) {
        if (outbound["protocol"].toString() != QLatin1String("vless")) return {};
        const auto settings = outbound["settings"].toObject();
        const auto servers = settings["vnext"].toArray();
        if (!settings.contains("vnext") && settings.contains("address")) return outbound;
        const auto users = servers.first().toObject()["users"].toArray();
        if (users.isEmpty()) return {};

        if (servers.size() > 1) {
            issues << WarningNote(QCoreApplication::translate("Validation", "Only the first server of %n was imported.", nullptr, static_cast<int>(servers.size())),
                                  QStringLiteral("vnext"));
        }
        if (users.size() > 1) {
            issues << WarningNote(QCoreApplication::translate("Validation", "Only the first user of %n was imported.", nullptr, static_cast<int>(users.size())),
                                  QStringLiteral("users"));
        }
        const auto server = servers.first().toObject();
        const auto user = users.first().toObject();
        QJsonObject flat{
            {"address", server["address"]},
            {"port", server["port"]},
            {"id", user["id"]},
            {"encryption", user.contains("encryption") ? user["encryption"] : QJsonValue("none")},
            {"flow", user["flow"]},
        };
        if (settings.contains("multiplex")) flat["multiplex"] = settings["multiplex"];
        auto result = outbound;
        result["settings"] = flat;
        return result;
    }

    QList<LostKey> LostKeysOf(const QJsonObject &outbound) {
        QList<LostKey> lost;
        lookForLost(outbound, {}, streamRule, lost);
        const auto stream = outbound["streamSettings"].toObject();
        const auto path = QStringLiteral("streamSettings.");
        // An oddly spelled "security" counts for Xray. Which block it reads is not known then, so neither may be lost.
        const bool isUncertain = lookForLost(stream, path, securityRule, lost);
        const auto security = stream["security"].toString().trimmed().toLower();
        const bool isTls = security == QLatin1String("tls");
        const bool isReality = security == QLatin1String("reality");
        if (isUncertain || isTls) lookForLost(stream, path, tlsBlockRule, lost);
        if (isUncertain || isReality) lookForLost(stream, path, realityBlockRule, lost);
        if (isTls) lookForLost(stream["tlsSettings"].toObject(), path + QLatin1String("tlsSettings."), tlsRules, lost);
        if (isReality) lookForLost(stream["realitySettings"].toObject(), path + QLatin1String("realitySettings."), realityRules, lost);
        return lost;
    }

    Validation::Issue AboutLostKey(const LostKey &key) {
        if (key.spelling.isEmpty()) {
            return WarningNote(QCoreApplication::translate("Validation", "A VLESS profile cannot store this setting, so it was ignored. Such an outbound is kept as written only when nothing else in it needs fixing."), key.path);
        }
        if (!key.isProtection) {
            return WarningNote(QCoreApplication::translate("Validation", "Rename this key to \"%1\": FenOsa reads only that spelling, so its value was ignored.").arg(key.spelling), key.path);
        }
        return ErrorNote(QCoreApplication::translate("Validation", "Rename this key to \"%1\": FenOsa reads only that spelling, and dropping its value would weaken the connection's security.").arg(key.spelling), key.path);
    }

    bool WasRepaired(const QJsonObject &outbound, const Configs::xrayVless &server) {
        const auto settings = outbound["settings"].toObject();
        const auto user = settings.contains("vnext") ? firstOf(firstOf(settings["vnext"])["users"]) : settings;
        if (textOfKey(user, "flow") != server.flow || textOfKey(user, "encryption") != server.encryption) return true;

        const auto stream = outbound["streamSettings"].toObject();
        const auto &read = server.streamSetting;
        if (stream.contains("security") && stream["security"].toString().toLower() != read.security) return true;
        // Masks in an old notation are brought up to date.
        if (stream["finalmask"].toObject() != read.finalmask) return true;
        if (dialsInItsOwnWay(stream)) return true;
        auto downloads = Configs::XrayDownloadLeg(outbound);
        if (std::any_of(downloads.begin(), downloads.end(), [](QJsonObject &leg) { return Configs::StripXrayDialerState(leg); })) return true;

        if (read.security == QLatin1String("tls")) return textOfKey(stream["tlsSettings"].toObject(), "fingerprint") != read.TLS.fingerprint;
        if (read.security == QLatin1String("reality")) return hasRepairedReality(stream["realitySettings"].toObject(), read.reality);
        return false;
    }
}
