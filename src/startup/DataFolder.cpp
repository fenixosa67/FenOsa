// FenOsa · 2026-12-23 · GPL-3.0
#include "include/startup/DataFolder.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QStandardPaths>

namespace Fenosa {
    DataFolder DataFolder::choose(const QStringList &arguments, const QDir &base) {
        DataFolder folder;
        // -appdata alone is what old shortcuts say. It means the user's own folder, as no option at all does.
        const auto option = arguments.indexOf(QStringLiteral("-appdata"));
        const auto named = option < 0 ? QString() : arguments.value(option + 1);
        folder.own = !named.isEmpty() && !named.startsWith(u'-');
        if (folder.own) {
            folder.root = QDir(base.absoluteFilePath(named));
        } else {
            // The path has the name of the program in it.
            QCoreApplication::setApplicationName(QStringLiteral("FenOsa"));
            folder.root = QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
        }
        folder.config = folder.root.absoluteFilePath(QStringLiteral("config"));
        QDir().mkpath(folder.config);
        return folder;
    }

    QString DataFolder::channelName() const {
        const auto hash = QCryptographicHash::hash(root.absolutePath().toUtf8(), QCryptographicHash::Md5);
        auto name = hash.toBase64(QByteArray::OmitTrailingEquals);
        name.replace('+', '0').replace('/', '1'); // neither may be in the name of a socket
        return QStringLiteral("fenosa-") + QString::fromLatin1(name);
    }
} // namespace Fenosa
