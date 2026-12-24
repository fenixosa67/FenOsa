// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/SystemProxy.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QSaveFile>
#include <QStringList>

#include <windows.h>
#include <wininet.h>
#include <ras.h>
#include <raserror.h>

#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

// WinINet has one proxy setting for the local network and one for every dial-up, PPPoE and VPN connection; programs follow the one of
// the connection in use. So all of them are set. "" is the name of the local network here.

namespace {
    using ProxyOption = INTERNET_PER_CONN_OPTIONW;

    // The user's own ways to find a proxy: automatic detection, and a script. They are off while the proxy is ours.
    constexpr DWORD kUserFlags = PROXY_TYPE_AUTO_DETECT | PROXY_TYPE_AUTO_PROXY_URL;

    constexpr char kNoteFile[] = "system-proxy.json";

    QMutex systemProxyMutex;

    // The connections that send their traffic to us, and what the user had there before.
    std::map<std::wstring, DWORD> proxiedConnections;

    INTERNET_PER_CONN_OPTION_LISTW optionList(std::wstring &connection, std::span<ProxyOption> options) {
        INTERNET_PER_CONN_OPTION_LISTW list{};
        list.dwSize = sizeof(list);
        list.pszConnection = connection.empty() ? nullptr : connection.data();
        list.dwOptionCount = static_cast<DWORD>(options.size());
        list.pOptions = options.data();
        return list;
    }

    bool readOptions(std::wstring connection, std::span<ProxyOption> options) {
        auto list = optionList(connection, options);
        DWORD size = sizeof(list);
        return InternetQueryOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, &size);
    }

    bool writeOptions(std::wstring connection, std::span<ProxyOption> options) {
        auto list = optionList(connection, options);
        return InternetSetOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, sizeof(list));
    }

    ProxyOption flagsOption(DWORD flags = 0) {
        ProxyOption option{};
        option.dwOption = INTERNET_PER_CONN_FLAGS;
        option.Value.dwValue = flags;
        return option;
    }

    bool useProxy(const std::wstring &connection, std::wstring server) {
        ProxyOption options[] = {flagsOption(PROXY_TYPE_DIRECT | PROXY_TYPE_PROXY), {}};
        options[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
        options[1].Value.pszValue = server.data();
        return writeOptions(connection, options);
    }

    bool useNoProxy(const std::wstring &connection, DWORD userFlags) {
        ProxyOption option = flagsOption(PROXY_TYPE_DIRECT | (userFlags & kUserFlags));
        return writeOptions(connection, {&option, 1});
    }

    // Microsoft wants them read from FLAGS_UI, which older systems do not have, and always written to FLAGS.
    DWORD userFlagsOf(const std::wstring &connection) {
        for (const DWORD where : {DWORD{INTERNET_PER_CONN_FLAGS_UI}, DWORD{INTERNET_PER_CONN_FLAGS}}) {
            ProxyOption option{};
            option.dwOption = where;
            if (readOptions(connection, {&option, 1})) return option.Value.dwValue & kUserFlags;
        }
        return 0;
    }

    // The proxy the connection uses now.
    std::optional<QString> proxyInUse(const std::wstring &connection) {
        ProxyOption options[] = {flagsOption(), {}};
        options[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
        if (!readOptions(connection, options)) return {};
        const LPWSTR text = options[1].Value.pszValue;
        const QString server = text == nullptr ? QString() : QString::fromWCharArray(text);
        if (text != nullptr) GlobalFree(text);
        if (!(options[0].Value.dwValue & PROXY_TYPE_PROXY)) return {};
        return server;
    }

    std::vector<std::wstring> allConnections(QStringList &problems) {
        std::vector<std::wstring> names{L""};
        DWORD size = 0;
        DWORD count = 0;
        std::vector<RASENTRYNAMEW> entries;
        DWORD result = RasEnumEntriesW(nullptr, nullptr, nullptr, &size, &count);
        if (result == ERROR_BUFFER_TOO_SMALL) {
            entries.resize(size / sizeof(RASENTRYNAMEW) + 1);
            entries.front().dwSize = sizeof(RASENTRYNAMEW);
            size = static_cast<DWORD>(entries.size() * sizeof(RASENTRYNAMEW));
            result = RasEnumEntriesW(nullptr, nullptr, entries.data(), &size, &count);
        }
        if (result != ERROR_SUCCESS) {
            problems << QStringLiteral("RasEnumEntries failed (%1), only the LAN settings were changed").arg(result);
            return names;
        }
        for (DWORD i = 0; i < count && i < entries.size(); ++i) names.emplace_back(entries[i].szEntryName);
        return names;
    }

    // Running programs read the settings again.
    void announceProxy() {
        for (const DWORD what : {INTERNET_OPTION_SETTINGS_CHANGED, INTERNET_OPTION_PROXY_SETTINGS_CHANGED, INTERNET_OPTION_REFRESH}) {
            InternetSetOptionW(nullptr, what, nullptr, 0);
        }
    }

    QString refusedBy(const std::wstring &connection) {
        const DWORD code = GetLastError();
        const QString name = connection.empty() ? QStringLiteral("LAN") : QString::fromStdWString(connection);
        return QStringLiteral("%1: InternetSetOption failed (%2)").arg(name, QString::number(code));
    }

    // The setting is a template now; "http" and "socks" are left from the time when it was a choice of two.
    QString serverText(const QString &host, int port, const QString &setting) {
        QString text = setting.contains(QStringLiteral("{port}")) ? setting : QStringLiteral("{ip}:{port}");
        if (setting == QStringLiteral("http")) text = QStringLiteral("http://{ip}:{port}");
        if (setting == QStringLiteral("socks")) text = QStringLiteral("socks={ip}:{port}");
        text.replace(QStringLiteral("{ip}"), host.contains(u':') ? u'[' + host + u']' : host);
        return text.replace(QStringLiteral("{port}"), QString::number(port));
    }

    // The note for the next start, in case this process does not get to clear the setting.
    void writeNote(const QString &server) {
        QJsonObject flags;
        for (const auto &[connection, value] : proxiedConnections) flags[QString::fromStdWString(connection)] = qint64{value};
        QSaveFile file{QString::fromLatin1(kNoteFile)};
        if (!file.open(QIODevice::WriteOnly)) return;
        file.write(QJsonDocument(QJsonObject{{QStringLiteral("server"), server}, {QStringLiteral("flags"), flags}}).toJson(QJsonDocument::Compact));
        file.commit();
    }

    QJsonObject takeNote() {
        QFile file{QString::fromLatin1(kNoteFile)};
        if (!file.open(QIODevice::ReadOnly)) return {};
        const auto note = QJsonDocument::fromJson(file.readAll()).object();
        file.remove(); // closes it first
        return note;
    }
}

QString SystemProxy_Apply(const QString &host, int port, const QString &windowsFormat) {
    const QMutexLocker lock(&systemProxyMutex);
    QStringList problems;
    const QString server = serverText(host, port, windowsFormat);
    const auto connections = allConnections(problems);
    for (const auto &connection : connections) {
        // A connection that is ours already shows our flags, not the user's.
        if (!proxiedConnections.contains(connection)) proxiedConnections[connection] = userFlagsOf(connection);
    }
    // First the note, then the change: the other way round, a crash between them would leave the setting behind for good.
    writeNote(server);
    for (const auto &connection : connections) {
        if (!useProxy(connection, server.toStdWString())) problems << refusedBy(connection);
    }
    announceProxy();
    return problems.join(QStringLiteral("; "));
}

QString SystemProxy_Clear() {
    const QMutexLocker lock(&systemProxyMutex);
    if (proxiedConnections.empty()) return {};
    QStringList problems;
    std::erase_if(proxiedConnections, [&problems](const auto &entry) {
        if (useNoProxy(entry.first, entry.second)) return true;
        problems << refusedBy(entry.first);
        return false; // the next Clear tries again
    });
    if (proxiedConnections.empty()) QFile::remove(QString::fromLatin1(kNoteFile));
    announceProxy();
    return problems.join(QStringLiteral("; "));
}

void SystemProxy_RecoverAfterCrash() {
    const QMutexLocker lock(&systemProxyMutex);
    const auto note = takeNote();
    const QString server = note[QStringLiteral("server")].toString();
    if (server.isEmpty()) return;
    const auto flags = note[QStringLiteral("flags")].toObject();
    bool changed = false;
    for (auto it = flags.begin(); it != flags.end(); ++it) {
        const auto connection = it.key().toStdWString();
        if (proxyInUse(connection) != server) continue;
        changed |= useNoProxy(connection, static_cast<DWORD>(it.value().toInteger()));
    }
    if (changed) announceProxy();
}
