// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/ServiceManager.hpp"

#include "include/sys/windows/Account.h"
#include "include/sys/windows/Handles.h"
#include "include/sys/windows/Trust.h"

#include <QDir>
#include <QFileInfo>

#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>

#include <string>
#include <utility>
#include <vector>

// The data folder of a service. Its settings name programs that run with the rights of the service, so nobody but the system and
// administrators may have a hand in it.
namespace Sys::ServiceManager {
    namespace {
        // Full access for the system and administrators, also to everything inside; nothing is inherited from the parent.
        constexpr auto lockedList = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)";
        constexpr auto lockedAndOwned = L"O:SYG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)";

        // FOLDERID_ProgramData, written out: it saves linking to uuid.
        constexpr GUID programDataId = {0x62ab5d82, 0xfdc1, 0x4dc3, {0xa9, 0xdd, 0x07, 0x0d, 0x1d, 0x49, 0x5d, 0x97}};

        // What is wrong, in words that can follow the name of the folder. Empty: nothing.
        using Objection = QString;

        Objection objection(const QString &text, DWORD error) {
            return text.arg(Trust::errorText(error));
        }

        bool isGone(DWORD error) {
            return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        }

        Win::Local<void> parseRights(const wchar_t *text) {
            PSECURITY_DESCRIPTOR rights = nullptr;
            const bool parsed = ConvertStringSecurityDescriptorToSecurityDescriptorW(text, SDDL_REVISION_1, &rights, nullptr);
            return Win::Local<void>(parsed ? rights : nullptr);
        }

        // A file or a folder. A link is opened itself, not what it points at. All questions go through the one handle, so nobody can
        // put something else in its place between two of them. They return error codes.
        class FileObject {
        public:
            FileObject(const std::wstring &path, DWORD access)
                : m_handle(CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                       FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)),
                  m_openError(m_handle ? ERROR_SUCCESS : GetLastError()) {}

            [[nodiscard]] DWORD openError() const { return m_openError; }

            DWORD readKind() {
                BY_HANDLE_FILE_INFORMATION facts{};
                if (!GetFileInformationByHandle(m_handle.get(), &facts)) return GetLastError();
                m_attributes = facts.dwFileAttributes;
                return ERROR_SUCCESS;
            }
            [[nodiscard]] bool isLink() const { return (m_attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0; }
            [[nodiscard]] bool isFolder() const { return (m_attributes & FILE_ATTRIBUTE_DIRECTORY) != 0; }

            DWORD readRights(SECURITY_INFORMATION what, Trust::Rights &rights) const {
                return Trust::readRights(m_handle.get(), SE_FILE_OBJECT, what, rights);
            }

            DWORD setList(PACL list) const {
                return SetSecurityInfo(m_handle.get(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr,
                                       nullptr, list, nullptr);
            }

        private:
            Win::Handle m_handle;
            DWORD m_openError;
            DWORD m_attributes = 0;
        };

        // The names of what is in a folder, as far as they could be read.
        struct Listing {
            std::vector<std::wstring> names;
            DWORD error = ERROR_SUCCESS;
        };

        Listing listFolder(const std::wstring &path) {
            Listing listing;
            WIN32_FIND_DATAW found{};
            const std::wstring all = path + L"\\*";
            const Win::Owned<HANDLE, ::FindClose> search(
                FindFirstFileExW(all.c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH));
            if (search) {
                do {
                    const std::wstring name = found.cFileName;
                    if (name != L"." && name != L"..") listing.names.push_back(name);
                } while (FindNextFileW(search.get(), &found));
            }
            const DWORD error = GetLastError();
            const bool isEnd = search ? error == ERROR_NO_MORE_FILES : isGone(error);
            if (!isEnd) listing.error = error;
            return listing;
        }

        // Everything in the data folder has to belong to somebody trusted. Taking an entry over would not help: whoever opened it
        // while it was open to all can still write to it.
        class ContentsCheck {
        public:
            explicit ContentsCheck(const std::wstring &folder) {
                // Behind this prefix Windows takes names as they are. Without it a file whose name ends with a dot could not be found,
                // and would pass as gone.
                const bool hasDrive = folder.size() > 3 && folder[1] == L':' && folder[2] == L'\\';
                m_root = hasDrive ? L"\\\\?\\" + folder : folder;
            }

            Objection run() {
                m_folders = {std::wstring()};
                while (!m_folders.empty()) {
                    const std::wstring folder = std::move(m_folders.back());
                    m_folders.pop_back();
                    if (const auto bad = checkFolder(folder); !bad.isEmpty()) return bad;
                }
                return {};
            }

        private:
            // All names are relative to the data folder, which itself has the empty one.
            Objection checkFolder(const std::wstring &folder) {
                const auto listing = listFolder(folder.empty() ? m_root : m_root + L'\\' + folder);
                const auto prefix = folder.empty() ? folder : folder + L'\\';
                for (const auto &name : listing.names) {
                    if (const auto bad = checkEntry(prefix + name); !bad.isEmpty()) return bad;
                }
                if (listing.error == ERROR_SUCCESS) return {};
                if (folder.empty()) return objection(QStringLiteral("its entries could not be listed: %1"), listing.error);
                return QStringLiteral("the entries of %1 could not be listed: %2")
                    .arg(QString::fromStdWString(folder), Trust::errorText(listing.error));
            }

            Objection checkEntry(const std::wstring &entry) {
                const QString name = QString::fromStdWString(entry);
                const auto unknownOwner = [&name](DWORD error) {
                    return QStringLiteral("the owner of %1 could not be read: %2; remove it").arg(name, Trust::errorText(error));
                };
                FileObject file(m_root + L'\\' + entry, READ_CONTROL | FILE_READ_ATTRIBUTES);
                if (isGone(file.openError())) return {};
                if (file.openError() != ERROR_SUCCESS) return unknownOwner(file.openError());
                if (const DWORD error = file.readKind(); error != ERROR_SUCCESS) {
                    return QStringLiteral("%1 could not be inspected: %2").arg(name, Trust::errorText(error));
                }
                if (file.isLink()) return QStringLiteral("%1 is a link or junction; remove it").arg(name);
                Trust::Rights rights;
                if (const DWORD error = file.readRights(OWNER_SECURITY_INFORMATION, rights); error != ERROR_SUCCESS) return unknownOwner(error);
                if (!Trust::isTrusted(rights.owner)) {
                    return QStringLiteral("%1 is owned by %2, not SYSTEM or Administrators; remove it").arg(name, Trust::shownSid(rights.owner));
                }
                if (file.isFolder()) m_folders.push_back(entry);
                return {};
            }

            std::wstring m_root;
            std::vector<std::wstring> m_folders; // still to look into
        };

        Objection checkKind(FileObject &folder) {
            if (const DWORD error = folder.readKind(); error != ERROR_SUCCESS) return objection(QStringLiteral("cannot be read: %1"), error);
            if (folder.isLink()) return QStringLiteral("is a link or junction; remove it");
            return {};
        }

        // Whether the folder has been in good hands so far.
        Objection checkPast(FileObject &folder) {
            if (const auto bad = checkKind(folder); !bad.isEmpty()) return bad;
            if (!folder.isFolder()) return QStringLiteral("is not a directory; remove it");
            Trust::Rights rights;
            if (const DWORD error = folder.readRights(OWNER_SECURITY_INFORMATION, rights); error != ERROR_SUCCESS) {
                return objection(QStringLiteral("its owner could not be read: %1"), error);
            }
            if (!Trust::isTrusted(rights.owner)) {
                return QStringLiteral("owned by %1, not SYSTEM or Administrators; remove it").arg(Trust::shownSid(rights.owner));
            }
            if (const DWORD error = folder.readRights(DACL_SECURITY_INFORMATION, rights); error != ERROR_SUCCESS) {
                return objection(QStringLiteral("its access list could not be read: %1"), error);
            }
            // Closing it now would be too late: whoever has it open may still write to it, and even turn it into a link.
            if (!Trust::isClosedToOthers(rights.list, Trust::kChangeFolder)) return QStringLiteral("other users can write to it; remove it");
            return {};
        }

        DWORD lockDown(const FileObject &folder, std::wstring path, PSECURITY_DESCRIPTOR rights) {
            BOOL isThere = FALSE;
            BOOL isDefault = FALSE;
            PACL list = nullptr;
            // An empty list in its place would open the folder to everybody.
            if (!GetSecurityDescriptorDacl(rights, &isThere, &list, &isDefault) || !isThere || list == nullptr) return ERROR_INVALID_SECURITY_DESCR;
            if (const DWORD error = folder.setList(list); error != ERROR_SUCCESS) return error;
            // Once more by its name: only this function hands the rights down to what is already in the folder.
            return SetNamedSecurityInfoW(path.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr,
                                         nullptr, list, nullptr);
        }

        Objection takeOver(FileObject &folder, const std::wstring &path) {
            if (const auto bad = checkPast(folder); !bad.isEmpty()) return bad;
            const auto rights = parseRights(lockedList);
            if (!rights) return objection(QStringLiteral("its access list could not be built: %1"), GetLastError());
            const DWORD lockError = lockDown(folder, path, rights.get());
            // It may have become a link just before it was locked.
            if (const auto bad = checkKind(folder); !bad.isEmpty()) return bad;
            // Even when the lock failed: the likely reason is an entry of somebody else, and this finds its name.
            if (const auto bad = ContentsCheck(path).run(); !bad.isEmpty()) return bad;
            if (lockError == ERROR_SUCCESS) return {};
            return objection(QStringLiteral("access could not be limited to SYSTEM and Administrators: %1"), lockError);
        }

        // Locked from the first moment on. Returns an error code.
        DWORD createLocked(const std::wstring &path) {
            DWORD error = ERROR_SUCCESS;
            // Only the system itself may make the system the owner. For other accounts of services it is the account.
            for (const auto *text : {lockedAndOwned, lockedList}) {
                const auto rights = parseRights(text);
                if (!rights) return GetLastError();
                SECURITY_ATTRIBUTES attributes{sizeof(attributes), rights.get(), FALSE};
                error = CreateDirectoryW(path.c_str(), &attributes) ? ERROR_SUCCESS : GetLastError();
                if (error != ERROR_INVALID_OWNER) break;
            }
            return error;
        }

        Objection explainClosed(DWORD error) {
            if (error == ERROR_ACCESS_DENIED) return QStringLiteral("denies this account access, so its owner cannot be checked; remove it");
            return objection(QStringLiteral("could not be opened: %1"), error);
        }

        Objection secureFolder(const QString &folder) {
            constexpr DWORD access = READ_CONTROL | WRITE_DAC | FILE_READ_ATTRIBUTES;
            const std::wstring path = QDir::toNativeSeparators(folder).toStdWString();
            if (FileObject existing(path, access); !isGone(existing.openError())) {
                if (existing.openError() == ERROR_SUCCESS) return takeOver(existing, path);
                return explainClosed(existing.openError());
            }
            QDir().mkpath(QFileInfo(folder).absolutePath());
            const DWORD error = createLocked(path);
            if (error == ERROR_SUCCESS) return {};
            if (error != ERROR_ALREADY_EXISTS) return objection(QStringLiteral("could not be created: %1"), error);
            // Somebody was faster, so it is not to be trusted without a look.
            FileObject existing(path, access);
            return existing.openError() == ERROR_SUCCESS ? takeOver(existing, path) : explainClosed(existing.openError());
        }
    }

    bool RunningAsLocalSystem() {
        return Account::sid() == Trust::kSystem;
    }

    QString SystemDataDir(bool service) {
        if (!service && !RunningAsLocalSystem()) return {};
        PWSTR path = nullptr;
        const HRESULT result = SHGetKnownFolderPath(programDataId, 0, nullptr, &path);
        const QString programData = SUCCEEDED(result) && path != nullptr ? QString::fromWCharArray(path) : QString();
        CoTaskMemFree(path);
        return programData.isEmpty() ? QString() : QDir::fromNativeSeparators(programData) + QStringLiteral("/FenOsa");
    }

    // What the caller has seen before does not count: the folder is judged as it is now.
    bool SecureDataDir(const QString &path, bool, QString *error) {
        const auto bad = secureFolder(QDir::cleanPath(path));
        if (!bad.isEmpty() && error != nullptr) *error = bad;
        return bad.isEmpty();
    }

    QString UsersCanWriteDataDir(const QString &path) {
        struct Group {
            WELL_KNOWN_SID_TYPE kind;
            QLatin1StringView name;
        };
        constexpr Group groups[] = {
            {WinBuiltinUsersSid, QLatin1StringView("Users")},
            {WinAuthenticatedUserSid, QLatin1StringView("Authenticated Users")},
            {WinWorldSid, QLatin1StringView("Everyone")},
        };
        PACL list = nullptr;
        PSECURITY_DESCRIPTOR memory = nullptr;
        const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
        const DWORD error =
            GetNamedSecurityInfoW(native.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &list, nullptr, &memory);
        if (error != ERROR_SUCCESS) return {};
        const Win::Local<void> hold(memory);
        if (list == nullptr) return QStringLiteral("Everyone");
        for (const auto &group : groups) {
            BYTE sid[SECURITY_MAX_SID_SIZE];
            DWORD size = sizeof(sid);
            if (!CreateWellKnownSid(group.kind, nullptr, sid, &size)) continue;
            TRUSTEE_W whom{};
            BuildTrusteeWithSidW(&whom, sid);
            ACCESS_MASK rights = 0;
            if (GetEffectiveRightsFromAclW(list, &whom, &rights) == ERROR_SUCCESS && (rights & Trust::kChangeFolder) != 0) return group.name;
        }
        return {};
    }
}
