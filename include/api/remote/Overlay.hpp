// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Server.hpp"

#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QPair>
#include <QString>

#include <optional>

// How the server is set up when it is not only the settings that decide: command line, environment, a file with the key.
namespace RemoteApi {
    enum class ConfigSource { Settings, Flags, Environment, Default };

    // What a program without a window was told at its start. It goes before the settings and is never saved.
    struct Overlay {
        bool headless = false; // then the server runs even when it is off in the settings

        // ---- The listener ----
        std::optional<bool> enabled; // false for "off"
        QHostAddress address;        // null when none was named
        std::optional<quint16> port;
        ConfigSource listenSource = ConfigSource::Default;

        // ---- Who may do what ----
        std::optional<bool> adminLan;
        std::optional<QString> allow; // written like remote_api_allow

        // ---- The key ----
        QString keyFile; // absolute; empty when none was named
        ConfigSource keyFileSource = ConfigSource::Default;
        QByteArray key; // read by the headless mode, from that file or from the usual one
        QString defaultKeyFile; // api.key in the data folder
    };

    // Set once, before the engine starts. Main thread.
    void SetOverlay(const Overlay &overlay);
    const Overlay &CurrentOverlay();

    // Reads "off", "none", "PORT", "IPv4:PORT", "[IPv6]:PORT", "*:PORT" or ":PORT" into the overlay.
    // False with the reason when it is something else; names of hosts are.
    bool ParseListen(const QString &text, Overlay *overlay, QString *error);

    // Addresses and subnets, separated by commas or spaces. What is neither is left out.
    QList<QPair<QHostAddress, int>> ParseAllowList(const QString &text);

    // ---- The file with the key ----
    struct KeyFile {
        QByteArray key;
        QString error; // why it cannot be used: "it does not exist"
        bool created = false;
        bool replaced = false; // there was one without any key in it, left by a first start that was cut off; `created` is set too
    };

    // createIfMissing is for FenOsa's own file. Such a file is made for the owner alone and appears only when it is complete. It is
    // replaced when it has nothing in it, and on Unix it is closed to other users when it is open to them.
    // A file that somebody else provides is only read.
    KeyFile LoadKeyFile(const QString &path, bool createIfMissing);

    // ---- The outcome ----
    struct Effective {
        Config config;
        ConfigSource source = ConfigSource::Settings; // of the listener
        bool explicitListen = false;                  // somebody has named the port
        QString keyFile;                              // empty when the key is in the settings
    };

    // The settings, and over them what the overlay says. Main thread.
    Effective EffectiveConfig();
}
