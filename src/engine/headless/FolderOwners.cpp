// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/FolderOwners.h"

#ifdef Q_OS_UNIX
#include <QByteArray>
#include <QFile>

#include <cerrno>

#include <grp.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Headless {
    namespace {
        bool hasOtherPrimaryMembers(uid_t user, gid_t group) {
            bool found = false;
            ::setpwent();
            while (const auto *entry = ::getpwent()) {
                found = entry->pw_gid == group && entry->pw_uid != user;
                if (found) break;
            }
            ::endpwent();
            return found;
        }

        bool hasOtherListedMembers(const QByteArray &user, gid_t group) {
            const auto *entry = ::getgrgid(group);
            if (entry == nullptr || entry->gr_mem == nullptr) return false;
            for (char **member = entry->gr_mem; *member != nullptr; ++member) {
                if (user.isEmpty() || user != *member) return true;
            }
            return false;
        }

        // Many systems give every user a group of their own, and then let the group write to all new files. Harmless.
        bool isGroupOfOneUser(uid_t user, gid_t group) {
            QByteArray name;
            if (const auto *entry = ::getpwuid(user); entry != nullptr) {
                if (entry->pw_gid != group) return false;
                name = entry->pw_name;
            } else if (user == 0 || user != group) {
                // An unknown user, as in a container that sees a folder of its host. Such groups have the number of their user.
                return false;
            }
            return !hasOtherListedMembers(name, group) && !hasOtherPrimaryMembers(user, group);
        }

        QString groupText(gid_t group) {
            const auto *entry = ::getgrgid(group);
            if (entry == nullptr) return QStringLiteral("group gid %1").arg(group);
            return QStringLiteral("group %1 (gid %2)").arg(QString::fromLocal8Bit(entry->gr_name), QString::number(group));
        }
    } // namespace

    FolderOwners FolderOwners::of(const QString &path) {
        const auto name = QFile::encodeName(path);
        struct stat link{};
        struct stat target{};
        if (::lstat(name.constData(), &link) != 0 || ::stat(name.constData(), &target) != 0) return {.error = errno};

        FolderOwners result;
        result.isFolder = S_ISDIR(target.st_mode);
        result.owner = target.st_uid;
        // Whoever owns the link can point it somewhere else.
        if (S_ISLNK(link.st_mode) && link.st_uid != 0 && link.st_uid != ::geteuid()) {
            result.openings << QStringLiteral("it is a symbolic link owned by uid %1").arg(link.st_uid);
        }
        if ((target.st_mode & S_IWOTH) != 0) result.openings << QStringLiteral("every user can write to it");
        if ((target.st_mode & S_IWGRP) != 0 && !isGroupOfOneUser(target.st_uid, target.st_gid)) {
            result.openings << groupText(target.st_gid) + QStringLiteral(" can write to it");
        }
        return result;
    }
} // namespace Headless
#endif
