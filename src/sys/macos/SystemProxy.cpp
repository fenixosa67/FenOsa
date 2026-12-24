// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/SystemProxy.hpp"

#include <QMutex>

#include "include/sys/RunTool.h"

// macOS keeps a proxy for each network service (Wi-Fi, Ethernet …), and three kinds of it.

namespace {
    QMutex systemProxyMutex;
    bool systemProxyIsOurs = false;

    constexpr const char *kProxyKinds[] = {"-setwebproxy", "-setsecurewebproxy", "-setsocksfirewallproxy"};

    QString networkSetup(const QStringList &arguments, QByteArray *output = nullptr) {
        return Sys::RunTool(QStringLiteral("/usr/sbin/networksetup"), arguments, QStringLiteral("networksetup"), output);
    }

    // The first line only explains the list, and a star stands before a service that is switched off.
    QStringList servicesIn(const QByteArray &list) {
        auto lines = QString::fromUtf8(list).split(u'\n', Qt::SkipEmptyParts);
        if (!lines.isEmpty()) lines.removeFirst();
        lines.removeIf([](const QString &line) { return line.startsWith(u'*'); });
        return lines;
    }

    // Runs one command for every service and kind of proxy. One failure does not stop the rest.
    QString forEveryProxy(const QStringList &services, const char *suffix, const QStringList &values) {
        QStringList problems;
        for (const auto &service : services) {
            for (const auto *kind : kProxyKinds) {
                const auto option = QString::fromLatin1(kind) + QString::fromLatin1(suffix);
                if (const auto problem = networkSetup(QStringList{option, service} + values); !problem.isEmpty()) problems << problem;
            }
        }
        return problems.join(QStringLiteral("; "));
    }
}

QString SystemProxy_Apply(const QString &host, int port, const QString &) {
    const QMutexLocker lock(&systemProxyMutex);
    QByteArray list;
    if (const auto problem = networkSetup({QStringLiteral("-listallnetworkservices")}, &list); !problem.isEmpty()) return problem;
    systemProxyIsOurs = true;
    // Setting an address switches the proxy on as well.
    return forEveryProxy(servicesIn(list), "", {host, QString::number(port)});
}

QString SystemProxy_Clear() {
    const QMutexLocker lock(&systemProxyMutex);
    if (!systemProxyIsOurs) return {};
    QByteArray list;
    if (const auto problem = networkSetup({QStringLiteral("-listallnetworkservices")}, &list); !problem.isEmpty()) return problem;
    const auto problems = forEveryProxy(servicesIn(list), "state", {QStringLiteral("off")});
    if (problems.isEmpty()) systemProxyIsOurs = false;
    return problems;
}
