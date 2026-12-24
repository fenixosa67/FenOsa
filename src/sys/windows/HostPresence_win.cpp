// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/HostPresence.hpp"

#include "include/base/Log.h"
#include "include/sys/windows/Handles.h"

#include <QCoreApplication>

#include <sddl.h>

#include <algorithm>
#include <cstring>

// The sign is a named piece of shared memory. Windows removes it together with the last handle, so with its process.

namespace Sys::HostPresence {
    namespace {
        struct PresencePlace {
            const wchar_t *name;
            [[nodiscard]] QString text() const { return QString::fromWCharArray(name); }
        };
        // Seen by everybody on the computer, but only services and administrators may create it.
        constexpr PresencePlace presenceForAll{L"Global\\FenOsaHeadless"};
        // Seen inside one sign-in only.
        constexpr PresencePlace presenceForSession{L"Local\\FenOsaHeadless"};

        // What this process has put up. The handle is never closed.
        HANDLE ownSign = nullptr;
        const wchar_t *ownSignName = nullptr;

        // The whole piece of memory as seen by this process.
        class PresenceView {
        public:
            PresenceView(HANDLE memory, DWORD access) : m_start(MapViewOfFile(memory, access, 0, 0, 0)) {}
            ~PresenceView() {
                if (m_start != nullptr) UnmapViewOfFile(m_start);
            }
            PresenceView(const PresenceView &) = delete;
            PresenceView &operator=(const PresenceView &) = delete;

            [[nodiscard]] char *start() const { return static_cast<char *>(m_start); }
            [[nodiscard]] size_t size() const {
                MEMORY_BASIC_INFORMATION about{};
                return m_start != nullptr && VirtualQuery(m_start, &about, sizeof about) != 0 ? about.RegionSize : 0;
            }

        private:
            void *m_start;
        };

        Holder holderIn(HANDLE memory) {
            const PresenceView view(memory, FILE_MAP_READ);
            const auto size = view.size();
            return size == 0 ? Holder{} : Holder::fromJson(QByteArray(view.start(), qsizetype(strnlen(view.start(), size))));
        }

        std::optional<Holder> lookAt(const PresencePlace &place) {
            const Win::Handle memory(OpenFileMappingW(FILE_MAP_READ, FALSE, place.name));
            if (memory) return holderIn(memory.get());
            // Not readable for this user, but there.
            if (GetLastError() == ERROR_ACCESS_DENIED) return Holder{};
            return {};
        }

        struct PresenceAttempt {
            Win::Handle memory;
            DWORD error = ERROR_SUCCESS; // ERROR_ALREADY_EXISTS: `other` has it
            Holder other;
        };

        PresenceAttempt tryPlace(const PresencePlace &place, DWORD size) {
            // System and administrators: everything; everybody who is signed in: reading.
            PSECURITY_DESCRIPTOR rights = nullptr;
            ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GR;;;AU)", SDDL_REVISION_1, &rights, nullptr);
            const Win::Local<void> owner(rights);
            // Not inheritable: a child process with the handle would keep the sign up after us.
            SECURITY_ATTRIBUTES attributes{sizeof attributes, rights, FALSE};

            PresenceAttempt attempt;
            // Somebody who only looks keeps the memory of a finished process alive for a moment, so ask a few times.
            for (int left = 4; left > 0; --left) {
                SetLastError(ERROR_SUCCESS);
                attempt.memory.reset(CreateFileMappingW(INVALID_HANDLE_VALUE, &attributes, PAGE_READWRITE, 0, size, place.name));
                attempt.error = GetLastError();
                if (!attempt.memory || attempt.error != ERROR_ALREADY_EXISTS) break;
                attempt.other = holderIn(attempt.memory.get());
                attempt.memory.reset();
                if (left > 1) Sleep(50);
            }
            return attempt;
        }

        void explainSessionOnly() {
            const auto all = presenceForAll.text(), session = presenceForSession.text();
            if (const auto other = lookAt(presenceForAll)) {
                LOG_INFO(QStringLiteral("host presence: another headless FenOsa (%1) publishes %2; this one publishes in %3")
                             .arg(other->named(), all, session));
            } else {
                LOG_INFO(QStringLiteral("host presence: %1 needs elevation; publishing in %2, which only a GUI in this Windows session sees")
                             .arg(all, session));
            }
        }
    }

    bool Publish(const QString &dataDir) {
        if (ownSign != nullptr) return true;
        const auto note = Holder::self(dataDir).toJson();
        const auto size = std::max<DWORD>(DWORD(note.size()) + 1, 4096);

        auto place = presenceForAll;
        auto attempt = tryPlace(place, size);
        if (!attempt.memory && attempt.error == ERROR_ACCESS_DENIED) {
            explainSessionOnly();
            place = presenceForSession;
            attempt = tryPlace(place, size);
            // Without administrator rights a sign that is already up may only be read, and Windows calls that "denied" as well.
            if (const auto other = attempt.error == ERROR_ACCESS_DENIED ? lookAt(place) : std::nullopt) {
                attempt.error = ERROR_ALREADY_EXISTS;
                attempt.other = *other;
            }
        }

        if (!attempt.memory && attempt.error == ERROR_ALREADY_EXISTS) {
            LOG_WARN(QStringLiteral("host presence: another headless FenOsa (%1) already publishes %2; a GUI on this computer sees that one, not "
                                    "this one")
                         .arg(attempt.other.named(), place.text()));
            return false;
        }
        if (!attempt.memory) {
            LOG_WARN(QStringLiteral("host presence: could not create %1: error %2; a GUI on this computer cannot see this instance")
                         .arg(place.text())
                         .arg(attempt.error));
            return false;
        }

        ownSign = attempt.memory.release();
        ownSignName = place.name;
        if (const PresenceView view(ownSign, FILE_MAP_WRITE); view.start() != nullptr) {
            std::memcpy(view.start(), note.constData(), size_t(note.size()) + 1);
        } else {
            // Not the end: the sign is up, only the PID stays unknown.
            LOG_WARN(QStringLiteral("host presence: could not write %1: error %2").arg(place.text()).arg(GetLastError()));
        }
        LOG_INFO(QStringLiteral("host presence: published as %1").arg(place.text()));
        return true;
    }

    std::optional<Holder> OtherHeadless() {
        for (const auto &place : {presenceForAll, presenceForSession}) {
            if (place.name == ownSignName) continue;
            const auto holder = lookAt(place);
            if (holder && holder->pid != QCoreApplication::applicationPid()) return holder;
        }
        return {};
    }
}
