// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

// How OpenVPN spells ciphers, fingerprints and the like. The checks work as those in Validation.h do; an empty text is fine for all of them.
namespace Configs::Checks {
    // --- Names of ciphers: in capitals for the core, however they are typed ---

    QString OpenVPNCipherName(const QString &name);
    // Of the mode with a static key: only CBC and NONE. About names that are known at all.
    QString OpenVPNStaticCipher(const QString &name);
    QString OpenVPNDigest(const QString &name);

    // --- TLS ---

    // OpenVPN writes TLS-ECDHE-RSA-WITH-... where the core knows TLS_ECDHE_RSA_WITH_...
    QString OpenVPNNormalizeTlsCipher(const QString &list);
    QString OpenVPNTlsCipher(const QString &list);
    QString OpenVPNTlsGroups(const QString &list);
    // As the core compares it: small letters and nothing between the bytes.
    QString OpenVPNNormalizeFingerprint(const QString &line);
    QString OpenVPNFingerprint(const QString &line);
    QString OpenVPNKeyUsage(const QString &item);
    QString OpenVPNExtendedKeyUsage(const QString &text);

    // --- Numbers and times ---

    QString OpenVPNFragment(const QString &bytes);
    QString OpenVPNReplayWindow(const QString &packets);
    QString OpenVPNReplayWindowTime(const QString &time);
    // Off with 0, otherwise a second or more. Pings are counted in whole seconds.
    QString OpenVPNInterval(const QString &time);
    QString OpenVPNPingInterval(const QString &time);
} // namespace Configs::Checks

// The reader of .ovpn files asks for these.
