// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/FolderOwners.h"
#include "include/engine/headless/preflight/Checks.h"
#include "include/engine/headless/preflight/Paths.h"

#include <QDir>
#include <QFileInfo>

#ifdef Q_OS_UNIX
#include <pwd.h>
#include <unistd.h>
#endif

namespace Headless::Preflight {
    namespace {
#ifdef Q_OS_UNIX
        QString nameOfThisUser() {
            const auto user = ::geteuid();
            const auto *entry = ::getpwuid(user);
            return entry != nullptr ? QString::fromLocal8Bit(entry->pw_name) : QString::number(user);
        }
#endif

        // The data folder and config/ in it, together.
        class FolderReview {
        public:
            explicit FolderReview(const QString &root) : m_root(root) {}

            void look(const QString &path) {
                const QFileInfo info(path);
                if (!info.exists()) return;
                if (!info.isDir()) {
                    m_failures << shown(path) + QStringLiteral(" is not a directory");
                    m_fixes << QStringLiteral("move it aside, or pass another --data-dir");
                    return;
                }
                if (!mayWrite(path)) {
                    m_failures << shown(path) + QStringLiteral(" is not writable by this user");
                    m_fixes << fixForRights();
                }
                lookAtOwners(path);
            }

            // whenFine: what there is to say when nothing is wrong.
            [[nodiscard]] Finding finding(const QString &subject, const QString &whenFine) const {
                const auto problems = m_failures + m_warnings;
                if (problems.isEmpty()) return {Verdict::Ok, subject + whenFine, {}};
                auto fixes = m_fixes;
                fixes.removeDuplicates();
                return {m_failures.isEmpty() ? Verdict::Warning : Verdict::Failure,
                        subject + QStringLiteral(": ") + problems.join(QStringLiteral("; ")), fixes};
            }

        private:
            [[nodiscard]] QString fixForRights() const {
#ifdef Q_OS_UNIX
                return QStringLiteral("run FenOsa (and this check) as the owner of the data dir, or: sudo chown -R %1 %2")
                    .arg(nameOfThisUser(), forCommand(m_root));
#else
                return QStringLiteral("give this user write access to it, or pass another --data-dir");
#endif
            }

            void lookAtOwners(const QString &path) {
#ifdef Q_OS_UNIX
                const auto owners = FolderOwners::of(path);
                if (owners.error != 0) return;
                if (!owners.openings.isEmpty()) {
                    const auto problem = shown(path) + QStringLiteral(": ") + owners.openings.join(QStringLiteral("; "));
                    if (::geteuid() == 0) {
                        m_failures << problem + QStringLiteral(" (FenOsa refuses to run as root with it)");
                    } else {
                        m_warnings << problem + QStringLiteral(", so other users can change the settings that name the programs FenOsa starts");
                    }
                    m_fixes << QStringLiteral("chmod go-w ") + forCommand(path);
                }
                if (owners.owner != ::geteuid()) {
                    m_warnings << shown(path) + QStringLiteral(" is owned by uid %1, who controls FenOsa's settings").arg(owners.owner);
                }
#else
                Q_UNUSED(path) // Windows: the folder in ProgramData is secured at every start, and the others are the user's own business
#endif
            }

            QString m_root;
            QStringList m_failures;
            QStringList m_warnings;
            QStringList m_fixes;
        };

        // Does not exist yet, which is fine as long as the first start can change that.
        Finding judgeMissing(const QString &root, const QString &subject) {
            if (mayCreateIn(root)) return {Verdict::Info, subject + QStringLiteral(": does not exist yet; the first start creates it"), {}};
            const auto parent = nearestExisting(root);
            const auto place = parent.isEmpty() ? QStringLiteral("any existing parent") : shown(parent);
#ifdef Q_OS_UNIX
            const auto fix = QStringLiteral("sudo install -d -m 700 -o %1 %2").arg(nameOfThisUser(), forCommand(root));
#else
            const auto fix = QStringLiteral("create it with write access for this user");
#endif
            return {Verdict::Failure, subject + QStringLiteral(": does not exist, and this user cannot create it in ") + place,
                    {fix, QStringLiteral("or pass another --data-dir")}};
        }

        Finding judgeFolder(const Fenosa::DataFolder &folder, const QString &source) {
            const auto root = folder.root.absolutePath();
            const auto subject = QStringLiteral("data dir %1 (%2)").arg(shown(root), source);
            if (!QFileInfo::exists(root)) return judgeMissing(root, subject);
            FolderReview review(root);
            review.look(root);
            review.look(folder.config);
            return review.finding(subject, QFileInfo::exists(folder.config) ? QStringLiteral(": writable")
                                                                           : QStringLiteral(": writable; config/ is created on the first start"));
        }
    } // namespace

    void checkFolder(Survey &survey) {
        survey.report.add(judgeFolder(survey.subject.folder, survey.subject.folderSource));
#ifdef Q_OS_UNIX
        // A service without a home would look for its data in the root folder.
        const auto home = survey.subject.env.value(QStringLiteral("HOME"));
        if (!home.isEmpty() && QDir::cleanPath(home) != QLatin1String("/")) return;
        survey.report.add({Verdict::Info,
                           QStringLiteral("HOME is not set (or is /): keep naming the data dir explicitly (--data-dir, FENOSA_DATA_DIR or "
                                          "STATE_DIRECTORY)"),
                           {}});
#endif
    }
} // namespace Headless::Preflight
