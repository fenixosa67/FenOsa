// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/SettingsValues.h"

#include <QString>
#include <QStringList>

#include <optional>
#include <variant>
#include <vector>

// How each setting is saved and what a change of it asks for.
namespace Configs::SettingsSchema {
    enum class Scope : quint8 {
        Portable, // moves to another computer with a backup
        Host,     // is in backups, but restoring one leaves it alone
        Device,   // never leaves this computer
    };

    // What has to happen after a change. The first ones are for SettingsService; those beginning with Ui are for the window.
    enum Effect : quint32 {
        NoEffect = 0,

        RestartProfile = 0x1,
        RestartRouting = 0x2,
        RestartTun = 0x4,
        RestartProgram = 0x8,
        KillSwitch = 0x10,
        Periodic = 0x20,
        RemoteApi = 0x40,
        AutoRun = 0x80,

        UiTray = 0x1'0000,
        UiTrayIcon = 0x2'0000,
    };

    template<typename... Value>
    using MemberOf = std::variant<Value SettingsValues::*...>;
    using Member = MemberOf<bool, int, qint64, QString, QStringList, XrayVless>;

    struct IntRange {
        int min;
        int max;
    };

    struct Key {
        QString name; // in the table of the database
        Member member;
        Scope scope;
        quint32 effects;
        std::optional<IntRange> range; // of an int that the user may enter
    };

    const std::vector<Key> &Keys();
    const Key *Find(const QString &name);
    QStringList KeysIn(Scope scope);
    quint32 EffectsOf(const QStringList &names);

    // As it is in the database, where lists are JSON.
    QString Serialize(const SettingsValues &values, const Key &key);
    // Text that is no list leaves a list as it was; other nonsense counts as 0 or false.
    void Parse(SettingsValues &values, const Key &key, const QString &text);

    // The names of the settings that are not the same.
    QStringList Diff(const SettingsValues &a, const SettingsValues &b);
    void Copy(const SettingsValues &from, SettingsValues &to, const QStringList &names);
}
