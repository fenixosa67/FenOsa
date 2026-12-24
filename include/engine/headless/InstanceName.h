// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QDir>
#include <QString>
#include <QStringList>

namespace Headless {
    // The names under which the program without a window answers questions about a data folder. The version with a window has
    // another one, see Fenosa::DataFolder::channelName().
    //
    // Windows: a pipe, named after the folder. Unix: the socket config/.instance. Some file systems do not take sockets, and
    // long paths do not fit into an address; for these there is a spare name in a folder that belongs to this user alone.
    class InstanceName {
    public:
        // Asking creates nothing. Listening creates the private folder, and logs why it cannot be used.
        enum class Purpose { Ask, Listen };

        explicit InstanceName(const QDir &dataFolder, Purpose purpose = Purpose::Ask);

        // Each may be empty: then there is none that could be trusted.
        [[nodiscard]] QString usual() const;
        [[nodiscard]] QString spare() const;

        // Where a client looks, in this order.
        [[nodiscard]] QStringList all() const;

        // For the message that nobody has answered: names a spare one only if something is there. note: why the private folder
        // was left out.
        [[nodiscard]] QString places(QString *note) const;

    private:
        [[nodiscard]] QString inPrivateFolder(const QString &remedy) const;
        [[nodiscard]] QString hash() const;

        QDir m_dataFolder;
        Purpose m_purpose;
    };

#ifndef Q_OS_WIN
    // The folder for sockets that nobody but us can write to: others can neither take the name first nor answer on it.
    struct PrivateFolder {
        QString path;
        QString problem; // why it cannot be trusted. A missing one is fine as long as we only look

        static PrivateFolder find(bool create);
    };
#endif
} // namespace Headless
