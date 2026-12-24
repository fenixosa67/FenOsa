// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/TailscaleState.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/database/MarkersRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/Lifecycle.h"
#include "include/session/Running.h"

#ifdef Q_OS_UNIX
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#else
#include <QDirIterator>
#endif

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        constexpr char tailscaleRoot[] = "tailscale";
        // Nothing the core makes is nested nearly as deep.
        constexpr int tailscaleMaxDepth = 64;

        bool isTailscaleDetour(const QFileInfo &place) {
            return place.isSymLink() || place.isJunction();
        }

        // Whose folders there are. None if somebody has put a link in place of the root.
        QSet<int> tailscaleFolderOwners() {
            const QDir root(QString::fromLatin1(tailscaleRoot));
            QSet<int> owners;
            if (isTailscaleDetour(QFileInfo(root.path()))) return owners;
            for (const auto &name : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
                const int id = name.toInt();
                if (id >= 0 && QString::number(id) == name) owners.insert(id);
            }
            return owners;
        }

        // The program may run with more rights than the user who owns the data folder and who can put a link anywhere in it at
        // any moment. So a link is removed as a link, and what it points to stays untouched.
#ifdef Q_OS_UNIX
        class TailscaleDir {
        public:
            TailscaleDir(int parent, const char *name) : fd(::openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) {}
            ~TailscaleDir() { if (fd >= 0) ::close(fd); }
            Q_DISABLE_COPY_MOVE(TailscaleDir)

            [[nodiscard]] bool isOpen() const { return fd >= 0; }

            [[nodiscard]] std::vector<std::string> names() const {
                std::vector<std::string> found;
                // closedir() closes what it was given.
                const int own = ::dup(fd);
                DIR *listing = own < 0 ? nullptr : ::fdopendir(own);
                if (listing == nullptr) {
                    if (own >= 0) ::close(own);
                    return found;
                }
                while (const auto *entry = ::readdir(listing)) {
                    if (const std::string_view name = entry->d_name; name != "." && name != "..") found.emplace_back(name);
                }
                ::closedir(listing);
                return found;
            }

            // True if nothing is left under this name.
            bool remove(const char *name, int depth = 0) const {
                {
                    const TailscaleDir inner(fd, name);
                    if (!inner.isOpen()) {
                        if (errno == ENOENT) return true;
                        const bool isNoFolder = errno == ELOOP || errno == ENOTDIR;
                        return isNoFolder && ::unlinkat(fd, name, 0) == 0;
                    }
                    if (depth < tailscaleMaxDepth) {
                        for (const auto &entry : inner.names()) inner.remove(entry.c_str(), depth + 1);
                    }
                }
                return ::unlinkat(fd, name, AT_REMOVEDIR) == 0;
            }

        private:
            int fd;
        };

        bool removeTailscaleFolder(int profileId) {
            const TailscaleDir root(AT_FDCWD, tailscaleRoot);
            return root.isOpen() ? root.remove(QByteArray::number(profileId).constData()) : errno == ENOENT;
        }
#else
        bool removeTailscaleEntry(const QString &path, int depth = 0) {
            const QFileInfo place(path);
            if (isTailscaleDetour(place)) return QDir().rmdir(path) || QFile::remove(path);
            if (!place.exists()) return true;
            if (!place.isDir()) return QFile::remove(path);
            if (depth < tailscaleMaxDepth) {
                QDirIterator entries(path, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
                while (entries.hasNext()) removeTailscaleEntry(entries.next(), depth + 1);
            }
            return QDir().rmdir(path);
        }

        bool removeTailscaleFolder(int profileId) {
            return !isTailscaleDetour(QFileInfo(QString::fromLatin1(tailscaleRoot))) && removeTailscaleEntry(TailscaleStateFolder(profileId));
        }
#endif

        // The machine that all profiles shared lies in the root itself. The oldest profile takes it over, so nobody has to
        // sign in again. False: something was in the way, and the next start may have more luck.
        bool handOverSharedTailscale() {
            const QDir root(QString::fromLatin1(tailscaleRoot));
            const auto identity = u"tailscaled.state"_s;
            const QFileInfo shared(root.filePath(identity));
            if (isTailscaleDetour(QFileInfo(root.path())) || isTailscaleDetour(shared) || !shared.isFile()) return true;

            // Without such a profile it belongs to a configuration that the user wrote, which goes on using it there.
            const auto profiles = dataManager->profilesRepo->GetProfileIdsByType(u"tailscale"_s);
            if (profiles.isEmpty()) return true;
            const auto owner = QString::number(profiles.first());
            const auto moved = [&owner](const QString &name) { return owner + u'/' + name; };
            const QFileInfo folder(root.filePath(owner));
            if (isTailscaleDetour(folder) || QFileInfo::exists(root.filePath(moved(identity)))) return true;

            if (!folder.isDir()) {
                if (!root.mkdir(owner)) {
                    LOG_WARN(u"Tailscale: could not create %1 for the shared node"_s.arg(folder.absoluteFilePath()));
                    return false;
                }
                // It holds keys, so nobody else may look into it; the core does the same.
                QFile::setPermissions(folder.filePath(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            }
            if (!QDir(root).rename(identity, moved(identity))) {
                LOG_WARN(u"Tailscale: could not move %1 into %2"_s.arg(shared.absoluteFilePath(), folder.absoluteFilePath()));
                return false;
            }
            // Logs, certificates and the like: the machine works without them.
            for (const auto &name : {u"tailscaled.log.conf"_s, u"tailscaled.log1.txt"_s, u"tailscaled.log2.txt"_s, u"certs"_s, u"tka-profiles"_s, u"profile-data"_s}) {
                if (QFileInfo::exists(root.filePath(name)) && !QDir(root).rename(name, moved(name))) {
                    LOG_WARN(u"Tailscale: left %1 in the shared folder"_s.arg(root.absoluteFilePath(name)));
                }
            }
            LOG_INFO(u"Tailscale: profile %1 keeps the node all Tailscale profiles shared before"_s.arg(owner));
            return true;
        }
    }

    QString TailscaleStateFolder(int profileId) {
        return QString::fromLatin1(tailscaleRoot) + u'/' + QString::number(profileId);
    }

    void RemoveTailscaleState(const QList<int> &profileIds) {
        if (profileIds.isEmpty()) return;
        const auto owners = tailscaleFolderOwners();
        for (const int id : profileIds) {
            if (!owners.contains(id)) continue;
            if (Session::RunningUses(id) || Engine::Lifecycle::RunningProfileId() == id) {
                LOG_INFO(u"Tailscale: the running core still uses deleted profile %1; its state folder goes at the next launch"_s.arg(id));
            } else if (!removeTailscaleFolder(id)) {
                LOG_WARN(u"Tailscale: could not remove all of %1"_s.arg(QDir::current().absoluteFilePath(TailscaleStateFolder(id))));
            }
        }
    }

    void TidyTailscaleState() {
        auto &markers = *dataManager->markersRepo;
        if (!markers.IsMarked(Markers::TailscaleStatePerProfile) && handOverSharedTailscale()) markers.Mark(Markers::TailscaleStatePerProfile);

        const auto owners = tailscaleFolderOwners();
        if (owners.isEmpty()) return;
        // Nothing when the database could not say: then every folder may still be in use.
        if (const auto orphans = dataManager->profilesRepo->MissingIds(owners)) RemoveTailscaleState(orphans->values());
    }
} // namespace Configs
