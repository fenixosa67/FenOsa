// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/OtpProfilesRepo.h"

#include "include/database/EntityIds.h"

namespace Configs {
    namespace {
        const std::string SelectOtp = "SELECT id, name, issuer, secret, algorithm, type, digits, period, counter FROM otp_profiles";
    }

    OtpProfilesRepo::OtpProfilesRepo(Database &database) : db(database) {
        db.ensureTable("otp_profiles", {{"id", "INTEGER PRIMARY KEY"},
                                        {"name", "TEXT NOT NULL DEFAULT ''"},
                                        {"issuer", "TEXT NOT NULL DEFAULT ''"},
                                        {"secret", "TEXT NOT NULL DEFAULT ''"},
                                        {"algorithm", "INTEGER NOT NULL DEFAULT 0"},
                                        {"type", "INTEGER NOT NULL DEFAULT 0"},
                                        {"digits", "INTEGER NOT NULL DEFAULT 6"},
                                        {"period", "INTEGER NOT NULL DEFAULT 30"},
                                        {"counter", "INTEGER NOT NULL DEFAULT 0"},
                                        {"sort_order", "INTEGER NOT NULL DEFAULT 0"},
                                        {"created_at", "INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))"},
                                        {"updated_at", "INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))"}});
    }

    std::shared_ptr<OtpProfile> OtpProfilesRepo::objectOf(SQLite::Statement &row) {
        const int id = row.getColumn(0).getInt();
        if (auto known = live.find(id)) return known;
        auto profile = NewOtpProfile();
        profile->id = id;
        profile->name = TextOf(row, 1);
        profile->issuer = TextOf(row, 2);
        profile->secret = TextOf(row, 3);
        profile->algorithm = static_cast<OTP::Algorithm>(row.getColumn(4).getInt());
        profile->type = static_cast<OTP::Type>(row.getColumn(5).getInt());
        profile->digits = row.getColumn(6).getInt();
        profile->period = row.getColumn(7).getInt();
        profile->counter = row.getColumn(8).getInt64();
        live.add(id, profile);
        return profile;
    }

    bool OtpProfilesRepo::write(const std::shared_ptr<OtpProfile> &profile) {
        const std::lock_guard hold(lock);
        live.add(profile->id, profile);
        return db.exec("INSERT INTO otp_profiles (id, name, issuer, secret, algorithm, type, digits, period, counter, sort_order) "
                       "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, (SELECT COALESCE(MAX(sort_order), 0) + 1 FROM otp_profiles)) "
                       "ON CONFLICT(id) DO UPDATE SET name = excluded.name, issuer = excluded.issuer, secret = excluded.secret, "
                       "algorithm = excluded.algorithm, type = excluded.type, digits = excluded.digits, period = excluded.period, "
                       "counter = excluded.counter, updated_at = strftime('%s', 'now')",
                       profile->id, profile->name, profile->issuer, profile->secret, profile->algorithm, profile->type, profile->digits,
                       profile->period, profile->counter) >= 0;
    }

    bool OtpProfilesRepo::AddOtpProfile(const std::shared_ptr<OtpProfile> &profile) {
        if (!profile || profile->id >= 0) return false;
        const auto id = TakeIds(db, "otp_profile_last_id");
        if (!id) return false;
        profile->id = *id;
        if (write(profile)) return true;
        profile->id = -1;
        return false;
    }

    bool OtpProfilesRepo::Save(const std::shared_ptr<OtpProfile> &profile) {
        return profile && profile->id >= 0 && write(profile);
    }

    void OtpProfilesRepo::DeleteOtpProfile(int id) {
        const std::lock_guard hold(lock);
        live.remove(id);
        db.exec("DELETE FROM otp_profiles WHERE id = ?", id);
    }

    std::shared_ptr<OtpProfile> OtpProfilesRepo::GetOtpProfile(int id) {
        const std::lock_guard hold(lock);
        if (auto known = live.find(id)) return known;
        const auto row = db.query(SelectOtp + " WHERE id = ?", id);
        return row && row->executeStep() ? objectOf(*row) : nullptr;
    }

    QList<std::shared_ptr<OtpProfile>> OtpProfilesRepo::GetAllOtpProfiles() {
        const std::lock_guard hold(lock);
        QList<std::shared_ptr<OtpProfile>> profiles;
        const auto rows = db.query(SelectOtp + " ORDER BY sort_order, id");
        while (rows && rows->executeStep()) profiles << objectOf(*rows);
        return profiles;
    }

    void OtpProfilesRepo::UpdateOtpProfilesOrder(const QList<int> &ids) {
        db.transaction("order of the one-time passwords", [&] {
            for (qsizetype i = 0; i < ids.size(); ++i) db.execThrow("UPDATE otp_profiles SET sort_order = ? WHERE id = ?", i + 1, ids[i]);
            return true;
        });
    }
}
