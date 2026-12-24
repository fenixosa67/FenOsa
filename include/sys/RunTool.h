// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QProcess>
#include <QString>
#include <QStringList>

namespace Sys {
    // Runs a small tool of the system and waits for it, ten seconds at most. Returns what went wrong, beginning with shownAs.
    inline QString RunTool(const QString &program, const QStringList &arguments, const QString &shownAs, QByteArray *output = nullptr) {
        QProcess tool;
        tool.start(program, arguments);
        if (!tool.waitForFinished(10'000)) return shownAs + QStringLiteral(": ") + tool.errorString();
        if (tool.exitStatus() == QProcess::NormalExit && tool.exitCode() == 0) {
            if (output != nullptr) *output = tool.readAllStandardOutput();
            return {};
        }
        QString reason = QString::fromLocal8Bit(tool.readAllStandardError()).trimmed();
        if (reason.isEmpty()) reason = QStringLiteral("exit code %1").arg(tool.exitCode());
        return shownAs + u' ' + arguments.join(u' ') + QStringLiteral(": ") + reason;
    }
}
