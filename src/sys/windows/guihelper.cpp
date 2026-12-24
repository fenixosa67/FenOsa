// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/windows/guihelper.h"

#include <QDir>
#include <QString>
#include <QWidget>

#include "include/sys/windows/Handles.h"

#include <shlobj.h>

#include <string>

namespace {
    // Shares the input of two threads for as long as it lives: only the thread in front may put another window there.
    class SharedInput {
    public:
        SharedInput(DWORD own, DWORD other) : m_own(own), m_other(other) {
            m_shared = other != 0 && other != own && AttachThreadInput(own, other, TRUE);
        }
        ~SharedInput() {
            if (m_shared) AttachThreadInput(m_own, m_other, FALSE);
        }
        SharedInput(const SharedInput &) = delete;
        SharedInput &operator=(const SharedInput &) = delete;

    private:
        DWORD m_own;
        DWORD m_other;
        bool m_shared;
    };

    // "\\?\C:\…" and "\\?\UNC\server\…", as people write them.
    QString withoutLongPathMark(const QString &path) {
        const auto network = QStringLiteral("\\\\?\\UNC\\");
        const auto local = QStringLiteral("\\\\?\\");
        if (path.startsWith(network)) return QStringLiteral("\\\\") + path.sliced(network.size());
        return path.startsWith(local) ? path.sliced(local.size()) : path;
    }
}

void Windows_QWidget_SetForegroundWindow(QWidget *w) {
    const SharedInput input(GetCurrentThreadId(), GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
    SetForegroundWindow(reinterpret_cast<HWND>(w->winId()));
}

bool Windows_IsInAdmin() {
    static const bool administrator = IsUserAnAdmin() != FALSE;
    return administrator;
}

QString Windows_FinalPath(const QString &path) {
    const auto name = QDir::toNativeSeparators(path).toStdWString();
    // No access is asked for, so files that others have open are fine. The flag is what opens folders.
    const Sys::Win::Handle file(CreateFileW(name.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                            FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!file) return {};
    std::wstring real(32768, L'\0'); // the longest path there is
    const DWORD length = GetFinalPathNameByHandleW(file.get(), real.data(), static_cast<DWORD>(real.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length == 0 || length >= real.size()) return {};
    return withoutLongPathMark(QString::fromWCharArray(real.data(), static_cast<qsizetype>(length)));
}

bool Windows_ClientAreaAnimation() {
    BOOL enabled = TRUE;
    return !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) || enabled;
}
