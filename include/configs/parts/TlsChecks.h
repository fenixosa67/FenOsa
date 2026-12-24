// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

#include <string>

#include "include/configs/parts/Part.h"

// What sing-box accepts in the TLS settings of a server, and how the spellings of other clients are turned into it.
namespace Configs {
    // Xray's name for Go's own TLS. For sing-box it means that uTLS is off, whatever the program's settings say.
    inline const QString tlsUnsafeFingerprint = QStringLiteral("unsafe");
    // The value of the tls_engine setting that leaves TLS to the operating system.
    inline const QString tlsEngineSystem = QStringLiteral("system");

    // The names Go has for them. Xray takes both lists, sing-box only the first.
    extern const QStringList tlsSecureCipherSuites, tlsInsecureCipherSuites;

    // Whether there is anything but blank lines.
    bool HasText(const QStringList &lines);

    // Links separate them by colons; commas are read too.
    QStringList splitCipherSuites(const QString &joined);

    // Certificate pins are hexadecimal in links and in the output of openssl, base64 in the core. A pin that is not
    // hexadecimal stays as it is, or is reported and left out.
    QStringList CertificatePinsFromHex(const QStringList &pins);
    QStringList CertificatePinsFromLink(const QString &joined, const QString &field);
    QString CertificatePinsToLink(const QStringList &pins);

    // What the import makes of a foreign value: the core's spelling of it, or nothing and a remark about the field.
    QString ImportTlsFingerprint(const QString &name, const QString &field);
    QStringList ImportTlsCipherSuites(const QStringList &names, const QString &field);
    QStringList ImportTlsCurves(const QStringList &names, const QString &field);
    // Without the padding that neither core takes.
    QString ImportRealityPublicKey(const QString &key);

    // Clash turns uTLS off with the word "none".
    bool IsClashNoFingerprint(const std::string &fingerprint);

    // Each of them says in one sentence what is wrong, or nothing.
    namespace Checks {
        QString SingBoxFingerprint(const QString &name);
        QString TlsVersion(const QString &version);
        QString TlsVersionOrder(const QString &lowest, const QString &highest);
        QString TlsCipherSuites(const QStringList &names);
        QString TlsCurve(const QString &name);
        QString TlsSpoofMethod(const QString &method);
        QString RealityPublicKey(const QString &key, bool isRequired = false);
        QString RealityShortId(const QString &id);
        QString PemCertificates(const QStringList &lines);
        QString PemPrivateKey(const QStringList &lines);
        QString CertificatePins(const QStringList &pins);
        QString EchConfig(const QStringList &lines);

        QString RealityConflict(bool hasEch, bool hasNoSni, bool isInsecure, bool isSpoofing);
        QString PinsWithCertificate(bool hasPins, bool hasCertificate);
        QString ClientCertificatePair(bool hasCertificate, bool hasKey);
        // The name that is sent: that of the TLS settings, else the address of the server.
        QString SpoofServerName(const QString &spoof, const QString &sentName, bool hasNoSni);
        // uTLS returns after splitting the greeting, before it gets to the spoof.
        QString SpoofIgnored(bool isSpoofing, bool hasUtls, bool isFragmenting, bool isFragmentingRecords);
    }
} // namespace Configs
