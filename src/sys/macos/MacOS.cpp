// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/macos/MacOS.h"

#include <QProcess>

int Mac_Run_Command(const QString &command) {
    QString text = command;
    text.replace(u'\\', QStringLiteral("\\\\")).replace(u'"', QStringLiteral("\\\""));
    const auto terminal = QStringLiteral("tell application \"Terminal\" to ");
    return QProcess::execute(QStringLiteral("osascript"), {QStringLiteral("-e"), terminal + QStringLiteral("activate"),
                                                           QStringLiteral("-e"), terminal + QStringLiteral("do script \"%1\"").arg(text)});
}
