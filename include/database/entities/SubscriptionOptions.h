// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace Configs {
    // What the server of a subscription says about it: the traffic, the dates and the texts of its owner. Times are Unix seconds.
    struct SubUserInfo {
        bool valid = false;     // it said something
        bool has_quota = false; // it named the traffic; without a total that means as much as you like
        qint64 upload = 0;
        qint64 download = 0;
        qint64 total = 0;
        qint64 expire = 0;
        qint64 refill = 0; // when the traffic starts from zero again
        QString title;
        QString web_url;
        QString support_url;
        QString announce;
        int server_interval = 0;

        [[nodiscard]] qint64 used() const { return upload + download; }
        [[nodiscard]] qint64 remaining() const;
        [[nodiscard]] double percentUsed() const;
        [[nodiscard]] bool isExpired() const;

        [[nodiscard]] QJsonObject toJson() const;
        static SubUserInfo fromJson(const QJsonObject &json);
    };

    // From the text of the Subscription-UserInfo header.
    SubUserInfo ParseSubUserInfo(const QString &info);

    // These are saved as numbers: new values go to the end.
    enum class sendHwid : int { keepDefault, on, off }; // also the rows of a list in the window of a subscription
    enum class subTlsVersion : int { automatic, tls12, tls13 };
    enum class subHttpVersion : int { automatic, http11 };

    // The settings of one subscription. What is left empty follows the settings for all of them.
    struct SubscriptionOptions {
        // How it is asked for.
        QString user_agent;
        std::optional<subTlsVersion> tls_version;
        std::optional<subHttpVersion> http_version;
        sendHwid send_hwid = sendHwid::keepDefault;
        QString hwid;
        QString hwid_os;
        QString hwid_os_version;
        QString hwid_model;

        // When.
        int update_interval = 0; // minutes
        std::optional<bool> respect_server_interval;
        bool refresh_on_start = false;
        bool ping_on_start = false;

        // Which of its servers stay out: regular expressions on the name (the second one wins), identifiers of
        // Configs::Protocols::ExcludedWith, and countries, either "HK,JP" for only these or "!RU" for all but this one.
        QString name_filter;
        QString name_exclude;
        QStringList type_exclude;
        QString country_filter;

        // What follows an update.
        bool keep_working = false;
        bool remove_duplicates = false;
        bool remove_insecure = false;
        bool remove_invalid = false;
        bool url_test = false;
        bool remove_unavailable = false; // this and the next one only after a test
        bool sort_by_latency = false;

        bool hide_card = false; // the card about the traffic, above the list

        [[nodiscard]] bool SameFilters(const SubscriptionOptions &other) const;

        // Only what differs from a new subscription.
        [[nodiscard]] QJsonObject ToJson() const;
        static SubscriptionOptions FromJson(const QJsonObject &json);
    };
}
