// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Database.h"
#include "include/database/SettingsValues.h"

#include <QHash>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>

#include <atomic>

namespace Configs {
    // The settings in use. Read and written as plain members on the main thread; what was changed is on the disk after Save.
    class SettingsRepo : public SettingsValues {
    public:
        explicit SettingsRepo(Database &database);

        // True when something had changed; `changedKeys` gets its names in the database.
        bool Save(QStringList *changedKeys = nullptr);
        bool noSave = false; // from now on nothing goes to the disk

        // Changes with every Save that finds a change. For any thread.
        quint64 Revision() const { return revision.load(); }

        // What to call the program when it downloads something: as the user wishes, or as the program does by itself.
        [[nodiscard]] QString GetUserAgent(bool isDefault = false) const;

        // The rest is not saved: it is the state of the running program.

        QStringList argv;
        bool flag_tray = false;
        bool flag_debug = false;
        bool flag_restart_tun_on = false;

        QString core_socket_name;
        bool core_running = false;
        bool prepare_exit = false;
        bool spmode_vpn = false;
        bool spmode_system_proxy = false;

        QStringList ignoreConnTag;
        bool refreshing_group_list = false;
        bool refreshing_group = false;

    private:
        Database &db;
        QMutex saving; // guards the next two
        QHash<QString, QString> stored; // the last known value of every row
        QSet<QString> unwritten;        // keys of `stored` that could not be written so far
        std::atomic<quint64> revision{0};

        void load();
        QStringList write();
    };
}
