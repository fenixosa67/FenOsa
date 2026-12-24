// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/SystemProxy.hpp"

#include <QMutex>
#include <QStandardPaths>

#include "include/sys/RunTool.h"

// There is no one setting on Linux. GNOME's is written on every desktop, since GTK programs and Firefox read it everywhere; KDE has
// one of its own.

namespace {
    QMutex systemProxyMutex;
    bool systemProxyIsOurs = false;

    struct ProxyCommand {
        QString program;
        QStringList arguments;
    };

    // Empty: not here.
    struct ProxyTools {
        QString gnome;
        QString kde;
    };

    ProxyTools findProxyTools() {
        ProxyTools tools{.gnome = QStandardPaths::findExecutable(QStringLiteral("gsettings")), .kde = {}};
        const auto desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(u':');
        if (desktop.contains(QStringLiteral("KDE")) || desktop.contains(QStringLiteral("Trinity"))) {
            for (const auto *name : {"kwriteconfig6", "kwriteconfig5", "kwriteconfig"}) {
                if (tools.kde.isEmpty()) tools.kde = QStandardPaths::findExecutable(QString::fromLatin1(name));
            }
        }
        return tools;
    }

    ProxyCommand gnomeSet(const QString &gsettings, const QString &group, const QString &key, const QString &value) {
        return {gsettings, {QStringLiteral("set"), QStringLiteral("org.gnome.system.proxy") + group, key, value}};
    }

    ProxyCommand kdeSet(const QString &kwriteconfig, const QString &key, const QString &value) {
        const QString file = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/kioslaverc");
        return {kwriteconfig, {QStringLiteral("--file"), file, QStringLiteral("--group"), QStringLiteral("Proxy Settings"),
                               QStringLiteral("--key"), key, value}};
    }

    // Programs of KDE that already run read their file again.
    ProxyCommand kdeReload() {
        return {QStringLiteral("dbus-send"), {QStringLiteral("--type=signal"), QStringLiteral("/KIO/Scheduler"),
                                              QStringLiteral("org.kde.KIO.Scheduler.reparseSlaveConfiguration"), QStringLiteral("string:''")}};
    }

    QList<ProxyCommand> commandsToSet(const ProxyTools &tools, const QString &host, const QString &port) {
        QList<ProxyCommand> commands;
        if (!tools.gnome.isEmpty()) {
            for (const auto *kind : {".http", ".https", ".ftp", ".socks"}) {
                commands << gnomeSet(tools.gnome, QString::fromLatin1(kind), QStringLiteral("host"), host)
                         << gnomeSet(tools.gnome, QString::fromLatin1(kind), QStringLiteral("port"), port);
            }
            commands << gnomeSet(tools.gnome, {}, QStringLiteral("mode"), QStringLiteral("manual"));
        }
        if (!tools.kde.isEmpty()) {
            const QString address = (host.contains(u':') ? u'[' + host + u']' : host) + u' ' + port;
            for (const auto *key : {"httpProxy", "httpsProxy", "ftpProxy"}) {
                commands << kdeSet(tools.kde, QString::fromLatin1(key), QStringLiteral("http://") + address);
            }
            commands << kdeSet(tools.kde, QStringLiteral("socksProxy"), QStringLiteral("socks://") + address)
                     << kdeSet(tools.kde, QStringLiteral("ProxyType"), QStringLiteral("1")) << kdeReload();
        }
        return commands;
    }

    QList<ProxyCommand> commandsToClear(const ProxyTools &tools) {
        QList<ProxyCommand> commands;
        if (!tools.gnome.isEmpty()) commands << gnomeSet(tools.gnome, {}, QStringLiteral("mode"), QStringLiteral("none"));
        if (!tools.kde.isEmpty()) commands << kdeSet(tools.kde, QStringLiteral("ProxyType"), QStringLiteral("0")) << kdeReload();
        return commands;
    }

    // One failure does not stop the rest.
    QString runAll(const QList<ProxyCommand> &commands) {
        QStringList problems;
        for (const auto &[program, arguments] : commands) {
            if (const auto problem = Sys::RunTool(program, arguments, program); !problem.isEmpty()) problems << problem;
        }
        return problems.join(QStringLiteral("; "));
    }
}

QString SystemProxy_Apply(const QString &host, int port, const QString &) {
    const QMutexLocker lock(&systemProxyMutex);
    const auto commands = commandsToSet(findProxyTools(), host, QString::number(port));
    if (commands.isEmpty()) return QStringLiteral("no proxy settings tool was found (gsettings, or kwriteconfig under KDE)");
    systemProxyIsOurs = true;
    return runAll(commands);
}

QString SystemProxy_Clear() {
    const QMutexLocker lock(&systemProxyMutex);
    if (!systemProxyIsOurs) return {};
    const auto problems = runAll(commandsToClear(findProxyTools()));
    if (problems.isEmpty()) systemProxyIsOurs = false;
    return problems;
}
