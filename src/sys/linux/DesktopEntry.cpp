// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/linux/DesktopEntry.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace Sys::DesktopEntry {
    QString program() {
#ifdef FENOSA_DESKTOP_EXEC
        return QStringLiteral(FENOSA_DESKTOP_EXEC);
#else
        if (qEnvironmentVariableIsSet("APPIMAGE")) return qEnvironmentVariable("APPIMAGE");
        return QCoreApplication::applicationFilePath();
#endif
    }

    QString quoted(const QString &program) {
        // Two rounds: the quotes of the Exec line, and then the backslashes of the file itself.
        QString text;
        for (const QChar c : program) {
            if (c == u'\\') text += QStringLiteral("\\\\\\\\");
            else if (c == u'"' || c == u'`' || c == u'$') text += QStringLiteral("\\\\") + c;
            else if (c == u'%') text += QStringLiteral("%%");
            else text += c;
        }
        return u'"' + text + u'"';
    }

    QString write(const QString &path, const QStringList &lines) {
        const QString folder = QFileInfo(path).absolutePath();
        if (!QDir().mkpath(folder)) return QStringLiteral("Could not create %1").arg(folder);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return file.errorString();
        const QByteArray text = lines.join(u'\n').toUtf8() + '\n';
        return file.write(text) == text.size() && file.flush() ? QString() : file.errorString();
    }

    QStringList read(const QString &path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return {};
        QStringList lines;
        for (const auto &line : file.readAll().split('\n')) lines << QString::fromUtf8(line).trimmed();
        return lines;
    }
}
