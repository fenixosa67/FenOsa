// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Part.h"
#include "include/configs/parts/TlsChecks.h"

namespace Configs {
    // The greeting of a browser instead of Go's own.
    class Utls {
    public:
        // Protocols on QUIC and naive cannot change the greeting. They keep the name they were given, unread.
        bool supported = true;
        bool enabled = false;
        QString fingerprint;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] QJsonObject identity() const;
        [[nodiscard]] QJsonObject build() const;

        // The server's own, else that of the program's settings.
        [[nodiscard]] QString chosen() const;
    };

    // Hides the name of the server in the greeting.
    class Ech {
    public:
        bool enabled = false;
        // Lines of PEM text. Without them the config is looked up in the DNS, by this name and at this resolver.
        QStringList config;
        QString config_path;
        QString serverName;
        QString resolver;

        // Bare base64 gets the frame that the core asks for.
        static QStringList framed(const QStringList &lines);

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry, const QString &tlsName);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] QJsonObject identity() const;
        [[nodiscard]] QJsonObject build() const;

        // "name+resolver", "resolver" or "name".
        void setQueryTarget(const QString &target);
        [[nodiscard]] QString queryTarget() const;
        [[nodiscard]] QString configBase64() const;
    };

    class Reality {
    public:
        bool enabled = false;
        QString public_key;
        QString short_id;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] QJsonObject identity() const;
        [[nodiscard]] BuildResult build() const;

        // A key alone turns it on.
        [[nodiscard]] bool isOn() const { return enabled || !public_key.isEmpty(); }
    };

    class TLS {
    public:
        bool enabled = false;
        bool disable_sni = false;
        QString server_name;
        bool insecure = false;
        QStringList alpn;
        QString min_version;
        QString max_version;
        QStringList cipher_suites;
        QStringList curve_preferences;

        // What the certificate of the server is checked against, besides the system's list.
        QStringList certificate;
        QString certificate_path;
        QStringList certificate_sha256;
        QStringList certificate_public_key_sha256;

        // What the server checks the client by.
        QStringList client_certificate;
        QString client_certificate_path;
        QStringList client_key;
        QString client_key_path;

        QString handshake_timeout;

        // Ways to keep the greeting from being read on the way.
        Choice fragment;
        QString fragment_fallback_delay;
        bool record_fragment = false;
        Choice spoof_enabled;
        QString spoof;
        QString spoof_method;
        Choice tls_tricks;

        Ech ech;
        Utls utls;
        Reality reality;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        // Clash reads the pin, the client's certificate, ECH and name-cert-verify only while TLS is in use.
        void readClash(const clash::Entry &entry, bool isTlsOn = true);

        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] QJsonObject identity() const;
        [[nodiscard]] BuildResult build() const;
        // Limited are the protocols that take only a name, a certificate and ECH.
        void check(Validation::Issues &into, const QString &serverAddress, bool isLimited) const;

        [[nodiscard]] bool isReality() const { return reality.isOn(); }
        // A browser was chosen for this very server.
        [[nodiscard]] bool hasOwnFingerprint() const;
        // Pins vouch for the server as well as an authority does.
        [[nodiscard]] bool isPinned() const { return !certificate_sha256.isEmpty() || !certificate_public_key_sha256.isEmpty(); }
        [[nodiscard]] bool isFragmenting() const;

        // Leaves TLS to the operating system when the settings ask for it and this server can do with it.
        void applyEngine(QJsonObject &outbound) const;

    private:
        // The core splits the greeting itself, rather than the dialer.
        [[nodiscard]] bool isFragmentingInCore() const;
        [[nodiscard]] bool isSpoofing() const;
        void buildSpoof(QJsonObject &into) const;
        void readClashCertificate(const clash::Entry &entry);
        void reportClashNameCheck(const clash::Entry &entry) const;
    };
} // namespace Configs
