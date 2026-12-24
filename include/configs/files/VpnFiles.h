// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <memory>

// Files made for other VPN clients.
namespace Configs {
    class openvpn;
    class openconnect;

    // Each fills a fresh profile and says whether it can be used; a name it already has stays unless the file brings one.
    // `problems` gets a sentence for the user about everything that was left out; after a refusal the last one is the reason.

    bool ParseOvpnConfig(const QString &text, openvpn &out, QStringList *problems = nullptr); // .ovpn

    // A command line of openconnect, its config file, or an AnyConnect profile, of which the first usable host is taken.
    bool ParseOpenConnectProfile(const QString &text, openconnect &out, QStringList *problems = nullptr);

    // An AnyConnect / Cisco Secure Client profile: every usable host.
    bool ParseAnyConnectXml(const QString &xml, QList<std::shared_ptr<openconnect>> &out, QStringList *problems = nullptr);
}
