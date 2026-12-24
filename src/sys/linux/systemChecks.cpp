// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/linux/systemChecks.h"

#include <QFile>

#include <algorithm>

bool isSystemdResolvedDefaultResolver() {
    QFile file(QStringLiteral("/etc/resolv.conf"));
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto lines = file.readAll().split('\n');
    return std::any_of(lines.begin(), lines.end(), [](const QByteArray &line) {
        return line.trimmed().startsWith("nameserver") && line.contains("127.0.0.53");
    });
}
