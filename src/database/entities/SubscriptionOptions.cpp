// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/SubscriptionOptions.h"

#include <QDateTime>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <utility>

namespace Configs {
    namespace {
        // The names in the saved text. One list serves writing and reading.
        template<typename Owner, typename Value>
        using Fields = std::initializer_list<std::pair<const char *, Value Owner::*>>;

        constexpr Fields<SubUserInfo, qint64> InfoNumbers = {
            {"upload", &SubUserInfo::upload}, {"download", &SubUserInfo::download}, {"total", &SubUserInfo::total},
            {"expire", &SubUserInfo::expire}, {"refill", &SubUserInfo::refill},
        };
        constexpr Fields<SubUserInfo, QString> InfoTexts = {
            {"title", &SubUserInfo::title}, {"web_url", &SubUserInfo::web_url},
            {"support_url", &SubUserInfo::support_url}, {"announce", &SubUserInfo::announce},
        };

        using Options = SubscriptionOptions;
        constexpr Fields<Options, QString> OptionTexts = {
            {"user_agent", &Options::user_agent}, {"hwid", &Options::hwid}, {"hwid_os", &Options::hwid_os},
            {"hwid_os_version", &Options::hwid_os_version}, {"hwid_model", &Options::hwid_model},
            {"name_filter", &Options::name_filter}, {"name_exclude", &Options::name_exclude},
            {"country_filter", &Options::country_filter},
        };
        constexpr Fields<Options, bool> OptionFlags = {
            {"refresh_on_start", &Options::refresh_on_start}, {"ping_on_start", &Options::ping_on_start},
            {"keep_working", &Options::keep_working}, {"remove_duplicates", &Options::remove_duplicates},
            {"remove_insecure", &Options::remove_insecure}, {"remove_invalid", &Options::remove_invalid},
            {"url_test", &Options::url_test}, {"remove_unavailable", &Options::remove_unavailable},
            {"sort_by_latency", &Options::sort_by_latency}, {"hide_card", &Options::hide_card},
        };

        template<typename Owner>
        void writeTexts(QJsonObject &json, const Owner &owner, const Fields<Owner, QString> &fields) {
            for (const auto &[name, text] : fields)
                if (!(owner.*text).isEmpty()) json[QLatin1String(name)] = owner.*text;
        }

        template<typename Owner>
        void readTexts(const QJsonObject &json, Owner &owner, const Fields<Owner, QString> &fields) {
            for (const auto &[name, text] : fields) owner.*text = json[QLatin1String(name)].toString();
        }

        // One of the values from 0 to `last`; nothing for a value of a later version.
        template<typename Choice>
        std::optional<Choice> choice(const QJsonValue &saved, Choice last) {
            const int number = saved.toInt(-1);
            if (number < 0 || number > static_cast<int>(last)) return std::nullopt;
            return static_cast<Choice>(number);
        }

        QSet<QString> setOf(const QStringList &list) { return {list.begin(), list.end()}; }
    }

    qint64 SubUserInfo::remaining() const {
        return std::max<qint64>(total - used(), 0);
    }

    double SubUserInfo::percentUsed() const {
        return total > 0 ? std::clamp(100.0 * static_cast<double>(used()) / static_cast<double>(total), 0.0, 100.0) : 0.0;
    }

    bool SubUserInfo::isExpired() const {
        return expire > 0 && expire < QDateTime::currentSecsSinceEpoch();
    }

    QJsonObject SubUserInfo::toJson() const {
        if (!valid) return {};
        QJsonObject json{{"valid", true}, {"has_quota", has_quota}};
        for (const auto &[name, number] : InfoNumbers)
            if (this->*number > 0) json[QLatin1String(name)] = this->*number;
        writeTexts(json, *this, InfoTexts);
        if (server_interval > 0) json["server_interval"] = server_interval;
        return json;
    }

    SubUserInfo SubUserInfo::fromJson(const QJsonObject &json) {
        SubUserInfo info;
        info.valid = json["valid"].toBool();
        info.has_quota = json["has_quota"].toBool();
        for (const auto &[name, number] : InfoNumbers) info.*number = json[QLatin1String(name)].toInteger();
        readTexts(json, info, InfoTexts);
        info.server_interval = json["server_interval"].toInt();
        return info;
    }

    SubUserInfo ParseSubUserInfo(const QString &text) {
        static const QRegularExpression pair(R"(\b(upload|download|total|expire)\s*=\s*(\d+))", QRegularExpression::CaseInsensitiveOption);
        SubUserInfo info;
        for (auto found = pair.globalMatch(text); found.hasNext();) {
            const auto match = found.next();
            const auto name = match.captured(1).toLower();
            const qint64 value = match.capturedView(2).toLongLong();
            info.valid = true;
            if (name == QLatin1String("expire")) {
                constexpr qint64 milliseconds = 1'000'000'000'000; // as seconds this would be the year 33658
                info.expire = value > milliseconds ? value / 1000 : value;
                continue;
            }
            info.has_quota = true;
            (name == QLatin1String("upload") ? info.upload : name == QLatin1String("download") ? info.download : info.total) = value;
        }
        return info;
    }

    bool SubscriptionOptions::SameFilters(const SubscriptionOptions &other) const {
        return name_filter == other.name_filter && name_exclude == other.name_exclude && country_filter == other.country_filter
               && setOf(type_exclude) == setOf(other.type_exclude);
    }

    QJsonObject SubscriptionOptions::ToJson() const {
        QJsonObject json;
        writeTexts(json, *this, OptionTexts);
        for (const auto &[name, flag] : OptionFlags)
            if (this->*flag) json[QLatin1String(name)] = true;
        if (tls_version) json["tls_version"] = static_cast<int>(*tls_version);
        if (http_version) json["http_version"] = static_cast<int>(*http_version);
        if (send_hwid != sendHwid::keepDefault) json["send_hwid"] = static_cast<int>(send_hwid);
        if (update_interval > 0) json["update_interval"] = update_interval;
        if (respect_server_interval) json["respect_server_interval"] = *respect_server_interval;
        if (!type_exclude.isEmpty()) json["type_exclude"] = QJsonArray::fromStringList(type_exclude);
        return json;
    }

    SubscriptionOptions SubscriptionOptions::FromJson(const QJsonObject &json) {
        SubscriptionOptions options;
        readTexts(json, options, OptionTexts);
        for (const auto &[name, flag] : OptionFlags) options.*flag = json[QLatin1String(name)].toBool();
        options.tls_version = choice(json["tls_version"], subTlsVersion::tls13);
        options.http_version = choice(json["http_version"], subHttpVersion::http11);
        options.send_hwid = choice(json["send_hwid"], sendHwid::off).value_or(sendHwid::keepDefault);
        options.update_interval = std::max(json["update_interval"].toInt(), 0);
        if (const auto respect = json["respect_server_interval"]; respect.isBool()) options.respect_server_interval = respect.toBool();
        for (const auto &saved : json["type_exclude"].toArray()) {
            const auto type = saved.toString().trimmed();
            const bool gone = type == QLatin1String("juicity"); // no longer supported, and would only bring a warning with each update
            if (!type.isEmpty() && !gone && !options.type_exclude.contains(type)) options.type_exclude << type;
        }
        return options;
    }
}
