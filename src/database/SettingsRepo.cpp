// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/SettingsRepo.h"

#include "FenOsaVersion.h"
#include "include/configs/ExitThrough.h"
#include "include/database/SettingsSchema.h"
#include "include/sys/UrlScheme.hpp"
#include "include/validation/Validation.h"

#include <QMutexLocker>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        // Rows of earlier versions. The first ones are translated below.
        constexpr auto RetiredKeys = "'direct_dns_strategy', 'remote_dns_strategy', 'enable_warp', 'log_enable_exclude', 'log_exclude_keyword', "
                                     "'log_auto_scroll', 'simple_mode', 'enable_tor', 'disable_traffic_stats', 'log_enable_include', "
                                     "'log_include_keyword', 'log_include_regex', 'exit_country_lookup'";

        void takeOverRetired(SettingsValues &values, const QHash<QString, QString> &rows) {
            const auto isOn = [&](const QString &key) { return rows.value(key) == u"true" || rows.value(key) == u"1"; };

            // Of the ways to choose between IPv4 and IPv6 only this one ever did anything.
            if (const auto row = rows.find(u"direct_dns_strategy"_s); row != rows.end()) values.direct_dns_disable_ipv6 = *row == u"ipv4_only";
            if (const auto row = rows.find(u"remote_dns_strategy"_s); row != rows.end()) values.remote_dns_disable_ipv6 = *row == u"ipv4_only";

            if (!rows.contains(u"exit_through"_s) && isOn(u"enable_warp"_s)) values.exit_through = ExitValue(ExitThrough::Warp);
        }

        // It was once saved as the window showed it: "5 мин.", also with the digits of other scripts.
        QString intervalIn(const QString &label) {
            QString minutes;
            for (const QChar c : label)
                if (c.digitValue() >= 0) minutes += QString::number(c.digitValue());
            return minutes.isEmpty() ? u"30m"_s : minutes + u'm';
        }
    }

    SettingsRepo::SettingsRepo(Database &database) : db(database) {
        db.ensureTable("settings", {{"key", "TEXT PRIMARY KEY"}, {"value", "TEXT NOT NULL"}});
        url_scheme_auto_register = UrlScheme_AutoRegisterByDefault();
        load();
        write(); // settings that are new, and those that were saved in another form; the user has changed nothing
    }

    void SettingsRepo::load() {
        // Must not pass over a failure: the defaults would be written over everything that the user has set.
        for (const auto rows = db.queryThrow("SELECT key, value FROM settings"); rows->executeStep();) stored.insert(TextOf(*rows, 0), TextOf(*rows, 1));
        for (const auto &key : SettingsSchema::Keys())
            if (const auto row = stored.constFind(key.name); row != stored.cend()) SettingsSchema::Parse(*this, key, *row);
        takeOverRetired(*this, stored);
        db.exec(std::string("DELETE FROM settings WHERE key IN (") + RetiredKeys + ")"); // or they would be taken over again next time

        exit_through = ExitValue(ExitOf(exit_through)); // an exit that this version does not know
        if (!Validation::Duration(ntp_interval).isEmpty()) ntp_interval = intervalIn(ntp_interval);
        if (core_box_api_secret.isEmpty()) core_box_api_secret = QUuid::createUuid().toString(QUuid::Id128); // without one anybody gets in
    }

    // The names of the settings that have changed since the last time.
    QStringList SettingsRepo::write() {
        const QMutexLocker locker(&saving);
        QStringList changed;
        for (const auto &key : SettingsSchema::Keys()) {
            const auto value = SettingsSchema::Serialize(*this, key);
            if (const auto row = stored.constFind(key.name); row != stored.cend() && *row == value) continue;
            stored.insert(key.name, value);
            changed << key.name;
        }
        if (noSave) return changed;
        for (const auto &name : std::as_const(changed)) unwritten.insert(name);
        if (unwritten.isEmpty()) return changed;
        const bool done = db.transaction("saving settings", [this] {
            const auto save = db.queryThrow("INSERT INTO settings (key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value");
            for (const auto &name : std::as_const(unwritten)) Database::execAgain(*save, name, stored.value(name));
            db.countWrites(static_cast<int>(unwritten.size()));
            return true;
        });
        if (done) unwritten.clear();
        return changed;
    }

    bool SettingsRepo::Save(QStringList *changedKeys) {
        const auto changed = write();
        if (!changed.isEmpty()) ++revision;
        if (changedKeys != nullptr) *changedKeys = changed;
        return !changed.isEmpty();
    }

    QString SettingsRepo::GetUserAgent(bool isDefault) const {
        if (!isDefault && !user_agent.isEmpty()) return user_agent;
        const auto version = QStringLiteral(FENOSA_VERSION).section(u'-', 0, 0);
        return u"FenOsa/"_s + (version.contains(u'.') ? version : u"1.0.0"_s);
    }
}
