// FenOsa · 2026-12-24 · GPL-3.0
#include "include/sys/windows/Shortcut.h"

#include "include/sys/windows/Handles.h"

#include <QDir>
#include <QFileInfo>

#include <shlobj.h>

namespace Sys::Shortcut {
    namespace {
        // In this order, so that COM goes last.
        struct Link {
            Win::ComThread com;
            Win::Com<IShellLinkW> link;
            Win::Com<IPersistFile> file;
            HRESULT opened = E_FAIL;

            Link() {
                IShellLinkW *newLink = nullptr;
                opened = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&newLink));
                if (FAILED(opened)) return;
                link.reset(newLink);
                IPersistFile *newFile = nullptr;
                opened = link->QueryInterface(IID_PPV_ARGS(&newFile));
                if (SUCCEEDED(opened)) file.reset(newFile);
            }
        };

        std::wstring native(const QString &path) { return QDir::toNativeSeparators(path).toStdWString(); }
    }

    std::optional<QString> TargetOf(const QString &file) {
        const Link link;
        if (FAILED(link.opened) || FAILED(link.file->Load(native(file).c_str(), STGM_READ | STGM_SHARE_DENY_NONE))) return {};
        wchar_t target[MAX_PATH * 4] = {};
        // The path as it was written: a program that has moved away is not searched for.
        if (link.link->GetPath(target, static_cast<int>(std::size(target)), nullptr, SLGP_RAWPATH) != S_OK || target[0] == 0) return {};
        return QDir::fromNativeSeparators(QString::fromWCharArray(target));
    }

    QString Write(const QString &file, const QString &program, const QString &description) {
        const Link link;
        HRESULT result = link.opened;
        const auto step = [&result](HRESULT next) { if (SUCCEEDED(result)) result = next; };
        if (SUCCEEDED(result)) {
            const auto path = native(program);
            step(link.link->SetPath(path.c_str()));
            step(link.link->SetWorkingDirectory(native(QFileInfo(program).absolutePath()).c_str()));
            step(link.link->SetIconLocation(path.c_str(), 0));
            step(link.link->SetDescription(description.toStdWString().c_str()));
            step(link.file->Save(native(file).c_str(), TRUE));
        }
        if (SUCCEEDED(result)) return {};
        const auto words = Win::wordsFor(static_cast<DWORD>(result));
        return words.isEmpty() ? QStringLiteral("0x%1").arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0')) : words;
    }
}
