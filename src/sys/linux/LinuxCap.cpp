// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/linux/LinuxCap.h"

#include <QProcess>
#include <QStandardPaths>

namespace {
    // The folders of the administrator's tools are often not in the PATH of a normal user.
    QString locateSystemTool(const QString &name) {
        const QString path = QStandardPaths::findExecutable(name);
        return path.isEmpty() ? QStandardPaths::findExecutable(name, {QStringLiteral("/usr/sbin"), QStringLiteral("/sbin")}) : path;
    }
}

bool Linux_HavePkexec() { return !QStandardPaths::findExecutable(QStringLiteral("pkexec")).isEmpty(); }

int Linux_RunAsRoot(const QString &program, const QStringList &arguments) {
    const QString path = locateSystemTool(program);
    return QProcess::execute(QStringLiteral("pkexec"), QStringList{path.isEmpty() ? program : path} + arguments);
}
