// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/windows/CoreGrant.h"

#include "include/sys/AutoRun.hpp"
#include "include/sys/windows/Account.h"
#include "include/sys/windows/Handles.h"
#include "include/sys/windows/MiniDump.h"
#include "include/sys/windows/TaskScheduler.h"
#include "FenOsaVersion.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVersionNumber>
#include <QtEndian>

#include <shlobj.h>

#include <array>
#include <optional>

namespace Sys::CoreGrant {
    using CoreElevation::Status;

    namespace {
        // FOLDERID_ProgramFiles, written out: it saves linking to uuid.
        constexpr GUID programFilesId = {0x905e63b6, 0xc1bf, 0x494e, {0xb2, 0x9c, 0x65, 0xb7, 0x32, 0xd3, 0xd2, 0x1a}};

        constexpr qint64 largestRecord = 64 * 1024;

        // The folder that all grants on this computer share. Empty if Windows does not name it.
        QString sharedFolder() {
            PWSTR found = nullptr;
            const bool known = SUCCEEDED(SHGetKnownFolderPath(programFilesId, 0, nullptr, &found));
            const QString programs = known && found != nullptr ? QString::fromWCharArray(found) : QString();
            CoTaskMemFree(found);
            return programs.isEmpty() ? QString() : QDir::toNativeSeparators(QDir::cleanPath(programs)) + QStringLiteral("\\FenOsa Core");
        }

        QString inFolder(const QString &folder, const QString &name) {
            return folder + u'\\' + name;
        }

        DWORD attributesOf(const QString &path) {
            return GetFileAttributesW(qUtf16Printable(path));
        }

        bool isThere(const QString &path) {
            return !path.isEmpty() && attributesOf(path) != INVALID_FILE_ATTRIBUTES;
        }

        QString recordPath(const Place &place) {
            return inFolder(place.folder, QStringLiteral("grant.json"));
        }

        // --- What gets copied

        // How an update is noticed: it changes the size or the time of the original.
        struct Stamp {
            qint64 size = -1;
            qint64 changed = -1; // milliseconds since 1970

            bool operator==(const Stamp &) const = default;
        };

        qint64 joined(DWORD high, DWORD low) {
            return qint64((quint64(high) << 32) | low);
        }

        std::optional<Stamp> stampOf(const QString &path) {
            WIN32_FILE_ATTRIBUTE_DATA facts{};
            if (!GetFileAttributesExW(qUtf16Printable(path), GetFileExInfoStandard, &facts)) return {};
            if (facts.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return {};
            // Windows counts steps of 100 ns since 1601.
            constexpr qint64 from1601To1970 = 116444736000000000;
            const qint64 steps = joined(facts.ftLastWriteTime.dwHighDateTime, facts.ftLastWriteTime.dwLowDateTime);
            return Stamp{joined(facts.nFileSizeHigh, facts.nFileSizeLow), (steps - from1601To1970) / 10000};
        }

        struct Copy {
            QString original;
            QString target;
            QString sizeKey; // in the record
            QString changedKey;
            bool isCore;
        };

        // The core looks for the library of "naive" only next to itself and in PATH, so its copy needs one of its own. Not every
        // edition of FenOsa brings that library along.
        std::array<Copy, 2> copiesFor(const Place &place) {
            const QString library = QStringLiteral("libcronet.dll");
            const QString besideCore = QDir::toNativeSeparators(QDir::cleanPath(QFileInfo(place.core).absolutePath()));
            return {{
                {place.core, inFolder(place.folder, QStringLiteral("FenoCore.exe")), QStringLiteral("size"), QStringLiteral("mtime"), true},
                {inFolder(besideCore, library), inFolder(place.folder, library), QStringLiteral("cronet_size"), QStringLiteral("cronet_mtime"),
                 false},
            }};
        }

        // The core is a console program, and Task Scheduler would open a console window for it. In the copy it calls itself a program
        // with windows, which is one number in the file. False if this is no console program at all.
        bool hideConsole(QByteArray &program) {
            constexpr qint64 headerPointer = 0x3C, signatureAndFileHeader = 24, optionalSizeAt = 20, subsystemAt = 68;
            constexpr quint16 pe32 = 0x10b, pe32Plus = 0x20b, windowed = 2, console = 3;
            const auto number = [&program](qint64 at) { return qFromLittleEndian<quint16>(program.constData() + at); };

            if (program.size() < headerPointer + 4 || !program.startsWith("MZ")) return false;
            const qint64 header = qFromLittleEndian<quint32>(program.constData() + headerPointer);
            const qint64 optional = header + signatureAndFileHeader;
            const qint64 subsystem = optional + subsystemAt;
            if (subsystem + 2 > program.size() || program.sliced(header, 4) != QByteArrayView("PE\0\0", 4)) return false;
            if (number(header + optionalSizeAt) < subsystemAt + 2) return false;
            if (number(optional) != pe32 && number(optional) != pe32Plus) return false;
            if (number(subsystem) != console) return false;
            qToLittleEndian(windowed, program.data() + subsystem);
            return true;
        }

        struct Loaded {
            Copy copy;
            std::optional<Stamp> stamp; // empty: there is no such file, and that is fine
            QByteArray content;
        };

        // Everything is read before anything is written. The size tells whether somebody was still writing.
        bool load(Loaded &file) {
            file.stamp = stampOf(file.copy.original);
            if (!file.stamp) return !file.copy.isCore;
            QFile original(file.copy.original);
            if (!original.open(QIODevice::ReadOnly)) return false;
            file.content = original.readAll();
            if (file.content.size() != file.stamp->size) return false;
            return !file.copy.isCore || hideConsole(file.content);
        }

        // --- The protected folder

        // A new folder takes over the rights of Program Files. In place of a folder there could be a link to somewhere else.
        bool makeFolder(const QString &path) {
            if (path.isEmpty()) return false;
            if (!CreateDirectoryW(qUtf16Printable(path), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
            const DWORD attributes = attributesOf(path);
            constexpr DWORD kind = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT;
            return attributes != INVALID_FILE_ATTRIBUTES && (attributes & kind) == FILE_ATTRIBUTE_DIRECTORY;
        }

        QStringList filesIn(const QString &folder, const QStringList &patterns = {}) {
            return QDir(folder).entryList(patterns, QDir::Files | QDir::Hidden | QDir::System);
        }

        bool removeAtRestart(const QString &path) {
            return MoveFileExW(qUtf16Printable(path), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }

        // Windows lets nobody replace or delete a program that is running, but it does let it be renamed.
        bool moveAside(const QString &path) {
            const QFileInfo file(path);
            const QString name = inFolder(QDir::toNativeSeparators(file.absolutePath()), file.completeBaseName());
            for (int n = 1; n < 1000; ++n) {
                const QString aside = name + u'.' + QString::number(n) + QStringLiteral(".old");
                if (MoveFileExW(qUtf16Printable(path), qUtf16Printable(aside), 0)) {
                    removeAtRestart(aside);
                    return true;
                }
                const DWORD error = GetLastError();
                if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) return false;
            }
            return false;
        }

        bool write(const QString &path, const QByteArray &content) {
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
            if (file.write(content) == content.size() && file.flush()) return true;
            file.remove();
            return false;
        }

        // The new file is complete before the old one goes.
        bool replace(const QString &path, const QByteArray &content) {
            const QString fresh = path + QStringLiteral(".tmp");
            if (!write(fresh, content)) return false;
            const auto moveIn = [&](DWORD how) { return MoveFileExW(qUtf16Printable(fresh), qUtf16Printable(path), how) != FALSE; };
            if (moveIn(MOVEFILE_REPLACE_EXISTING) || (moveAside(path) && moveIn(0))) return true;
            DeleteFileW(qUtf16Printable(fresh));
            return false;
        }

        enum class Removal { Done, AtRestart, Failed };

        Removal removeFile(const QString &path) {
            if (DeleteFileW(qUtf16Printable(path))) return Removal::Done;
            const bool isAside = path.endsWith(QLatin1String(".old"), Qt::CaseInsensitive);
            return (isAside ? removeAtRestart(path) : moveAside(path)) ? Removal::AtRestart : Removal::Failed;
        }

        bool removeFolder(const QString &path) {
            const DWORD attributes = path.isEmpty() ? INVALID_FILE_ATTRIBUTES : attributesOf(path);
            if (attributes == INVALID_FILE_ATTRIBUTES) return true;
            const auto *name = qUtf16Printable(path);
            // Of a link only the link itself goes, never what it points at.
            if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) return RemoveDirectoryW(name) || DeleteFileW(name);
            if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) return DeleteFileW(name);

            bool isEmpty = true;
            for (const QString &file : filesIn(path)) {
                const Removal removal = removeFile(inFolder(path, file));
                if (removal == Removal::Failed) return false;
                if (removal == Removal::AtRestart) isEmpty = false;
            }
            return RemoveDirectoryW(name) || (!isEmpty && removeAtRestart(path));
        }

        // --- The record

        QJsonObject recordOf(const Place &place, const std::array<Loaded, 2> &files) {
            QJsonObject record{
                {QStringLiteral("core"), place.core},
                {QStringLiteral("gui"), place.gui},
                {QStringLiteral("version"), QStringLiteral(FENOSA_VERSION)},
                {QStringLiteral("sid"), place.sid},
            };
            for (const auto &[copy, stamp, content] : files) {
                if (!stamp) continue;
                record.insert(copy.sizeKey, stamp->size);
                record.insert(copy.changedKey, stamp->changed);
            }
            return record;
        }

        std::optional<QJsonObject> readRecord(const Place &place) {
            QFile file(recordPath(place));
            if (!file.open(QIODevice::ReadOnly)) return {};
            return QJsonDocument::fromJson(file.read(largestRecord)).object();
        }

        bool describesToday(const QJsonObject &record, const Place &place) {
            if (record.value(QStringLiteral("core")).toString().compare(place.core, Qt::CaseInsensitive) != 0) return false;
            for (const Copy &copy : copiesFor(place)) {
                const auto now = stampOf(copy.original);
                const Stamp then{record.value(copy.sizeKey).toInteger(-1), record.value(copy.changedKey).toInteger(-1)};
                if (then != now.value_or(Stamp{})) return false;
                if (now ? !isThere(copy.target) : copy.isCore) return false;
            }
            return true;
        }

        // --- The task

        bool isRegistered(const QString &task) {
            const Tasks::Folder folder;
            return folder.opened().ok() && folder.contains(task);
        }

        bool registerTask(const Place &place) {
            // The core believes what stands here, because only an administrator can have written it. $(Arg0) is what FenOsa adds
            // each time.
            const QJsonObject trusted{{QStringLiteral("core"), place.core}, {QStringLiteral("gui"), place.gui}};
            const QByteArray packed = QJsonDocument(trusted).toJson(QJsonDocument::Compact)
                                          .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            const Tasks::Description description{
                .kind = Tasks::Kind::Core,
                .author = Account::name(),
                .userSid = place.sid,
                .administrator = true,
                .program = inFolder(place.folder, QStringLiteral("FenoCore.exe")),
                .arguments = QStringLiteral("--attach ") + QString::fromLatin1(packed) + QStringLiteral(" $(Arg0)"),
            };
            const Tasks::Folder folder;
            return folder.opened().ok() && folder.save(place.task, description.xml()).ok();
        }

        bool removeTask(const QString &task) {
            const Tasks::Folder folder;
            return folder.opened().ok() && (!folder.contains(task) || folder.remove(task).ok());
        }

        bool copyFiles(const Place &place) {
            if (place.folder.isEmpty() || !makeFolder(sharedFolder()) || !makeFolder(place.folder)) return false;

            const auto copies = copiesFor(place);
            std::array<Loaded, 2> files{{{copies[0], {}, {}}, {copies[1], {}, {}}}};
            for (Loaded &file : files) {
                if (!load(file)) return false;
            }

            for (const QString &leftover : filesIn(place.folder, {QStringLiteral("*.old"), QStringLiteral("*.tmp")})) {
                DeleteFileW(qUtf16Printable(inFolder(place.folder, leftover)));
            }
            for (const auto &[copy, stamp, content] : files) {
                if (!stamp) {
                    DeleteFileW(qUtf16Printable(copy.target));
                } else if (!replace(copy.target, content)) {
                    return false;
                }
            }
            return write(recordPath(place), QJsonDocument(recordOf(place, files)).toJson(QJsonDocument::Compact));
        }
    }

    Place placeFor(const QString &gui, const QString &core, const QString &sid) {
        const QString program = QDir::cleanPath(gui);
        const QByteArray owner = (program.toLower() + u'|' + sid).toUtf8();
        const QString key = QString::fromLatin1(QCryptographicHash::hash(owner, QCryptographicHash::Md5).toHex().first(8));
        const QString shared = sharedFolder();
        return {
            .gui = QDir::toNativeSeparators(program),
            .core = QDir::toNativeSeparators(core),
            .sid = sid,
            .task = QStringLiteral("FenOsa Core ") + key,
            .folder = shared.isEmpty() || sid.isEmpty() ? QString() : inFolder(shared, key),
        };
    }

    Status look(const Place &place) {
        if (place.folder.isEmpty()) return Status::NotGranted;
        const bool registered = isRegistered(place.task);
        const auto record = readRecord(place);
        if (!registered && !record) return Status::NotGranted;
        return registered && record && describesToday(*record, place) ? Status::Granted : Status::Stale;
    }

    bool leavesNoTrace(const Place &place) {
        return !isRegistered(place.task) && !isThere(place.folder);
    }

    bool canRenew(const Place &place) {
        // The first version whose core knows how, see core/internal/renewal.
        const QVersionNumber first(1, 1, 1);
        if (place.folder.isEmpty() || !isRegistered(place.task)) return false;
        const auto record = readRecord(place);
        if (!record || record->value(QStringLiteral("core")).toString().compare(place.core, Qt::CaseInsensitive) != 0) return false;
        if (QVersionNumber::fromString(record->value(QStringLiteral("version")).toString()) < first) return false;
        return isThere(inFolder(QDir::toNativeSeparators(QFileInfo(place.core).absolutePath()), QStringLiteral("FenoCore.signed")));
    }

    CoreElevation::HelperExit give(const Place &place, const QString &crashFolder) {
        if (!copyFiles(place)) return CoreElevation::HelperCopyFailed;
        if (!registerTask(place)) return CoreElevation::HelperTaskFailed;
        if (!crashFolder.isEmpty()) {
            const QString program = QFileInfo(place.gui).fileName();
            Windows_RegisterWerDumps(qUtf16Printable(program), qUtf16Printable(QDir::toNativeSeparators(crashFolder)));
        }
        // From now on only the core needs the rights.
        AutoRun_SetLeastPrivilege(place.gui);
        return CoreElevation::HelperOk;
    }

    CoreElevation::HelperExit take(const Place &place) {
        // A failure in one half is no reason to leave the other behind.
        const bool taskGone = removeTask(place.task);
        const bool folderGone = removeFolder(place.folder);
        // Works only when no other user and no other copy of FenOsa has a grant in there.
        if (const QString shared = sharedFolder(); !shared.isEmpty()) RemoveDirectoryW(qUtf16Printable(shared));
        return taskGone && folderGone ? CoreElevation::HelperOk : CoreElevation::HelperRemoveFailed;
    }
}
