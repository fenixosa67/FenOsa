// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/DbErrors.h"
#include "include/engine/headless/preflight/Checks.h"
#include "include/engine/headless/preflight/Paths.h"
#include "include/engine/headless/preflight/SettingsPeek.h"

#include <QDir>
#include <QFileInfo>

namespace Headless::Preflight {
    namespace {
        QString adviceForRights(const QString &file) {
            return QStringLiteral("make %1 and its -wal and -shm files readable and writable by the user FenOsa runs as").arg(file);
        }

        // The database is there, but a start could not work with it.
        Finding judgeWithoutRights(SettingsPeek::Outcome outcome, const QString &file) {
            QString problem;
            switch (outcome) {
                case SettingsPeek::Outcome::Read:
                    problem = QStringLiteral("read from %1, but this user cannot write it (or its -wal and -shm files); FenOsa --headless exits 78").arg(file);
                    break;
                case SettingsPeek::Outcome::NothingSaved:
                    problem = QStringLiteral("none saved yet in %1; the checks below use the defaults, but this user cannot write it (or its -wal "
                                             "and -shm files); FenOsa --headless exits 78").arg(file);
                    break;
                case SettingsPeek::Outcome::Damaged:
                case SettingsPeek::Outcome::Unreadable:
                    problem = QStringLiteral("this user cannot read and write %1 (or its -wal and -shm files); FenOsa --headless exits 78; the "
                                             "checks below use the defaults").arg(file);
                    break;
            }
            return {Verdict::Failure, QStringLiteral("settings: ") + problem, {adviceForRights(file)}};
        }

        // inUse: a FenOsa has the database open, so that what looks damaged may only be half written.
        Finding judgeDatabase(const SettingsPeek &peek, const QString &file, bool inUse) {
            if (peek.outcome == SettingsPeek::Outcome::Read) return {Verdict::Ok, QStringLiteral("settings: read from ") + file, {}};
            if (peek.outcome == SettingsPeek::Outcome::NothingSaved) {
                return {Verdict::Info, QStringLiteral("settings: none saved yet in %1; the checks below use the defaults").arg(file), {}};
            }
            if (peek.outcome == SettingsPeek::Outcome::Damaged && !inUse) {
                return {Verdict::Failure,
                        QStringLiteral("settings: %1 is unusable (%2); FenOsa --headless exits 78; the checks below use the defaults").arg(file, peek.error),
                        {QStringLiteral("move %1 and its -wal and -shm files aside to start with an empty database, or restore them from a backup")
                             .arg(file)}};
            }
            return {Verdict::Warning, QStringLiteral("settings: cannot read %1 (%2); the checks below use the defaults").arg(file, peek.error), {}};
        }

        Finding readSettings(const QString &path, bool inUse, Configs::SettingsValues &settings) {
            const auto file = shown(path);
            const QFileInfo info(path);
            if (!info.exists()) {
                return {Verdict::Info, QStringLiteral("settings: no database yet (%1); the checks below use the defaults").arg(file), {}};
            }
            if (!info.isFile()) {
                return {Verdict::Failure, QStringLiteral("settings: %1 is not a regular file; FenOsa --headless cannot open it").arg(file),
                        {QStringLiteral("move it aside")}};
            }
            const auto peek = SettingsPeek::into(path);
            settings = peek.settings;
            return Configs::DbFilesDenied(path) ? judgeWithoutRights(peek.outcome, file) : judgeDatabase(peek, file, inUse);
        }
    } // namespace

    void checkSettings(Survey &survey) {
        const QDir config(survey.subject.folder.config);
        survey.report.add(readSettings(config.absoluteFilePath(QStringLiteral("fenosa.db")), survey.owner.pid > 0, survey.settings));

        const auto statistics = config.absoluteFilePath(QStringLiteral("fenosa_stats.db"));
        if (!Configs::DbFilesDenied(statistics)) return;
        survey.report.add({Verdict::Warning,
                           QStringLiteral("settings: this user cannot read and write %1 (traffic statistics)").arg(shown(statistics)),
                           {adviceForRights(shown(statistics))}});
    }
} // namespace Headless::Preflight
