// FenOsa · 2026-12-26 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace Configs {
    class Profile;
}

// A provider sends the same servers as links to some apps and as configurations of Xray to others, and its links may leave out what the
// configurations say. Without the pin of its certificate a server that goes by the name of a foreign site is refused by Feno itself.
namespace Subscription {
    class ServerTwins {
    public:
        // Whether a document brings servers whose certificates may be meant to be pinned.
        static bool mayComplete(const QByteArray &document);

        // From configurations of Xray. Anything else brings nothing.
        void learn(const QByteArray &configs);
        // From a server that was completed before, for the time when the provider does not send its configurations.
        void learn(const Configs::Profile &server);

        // Adds what the server's twin has and the server itself says nothing about.
        void complete(Configs::Profile &server) const;

    private:
        struct Twin {
            QStringList pins;
            QStringList names;   // that the certificate may be made out to
            QJsonObject mux;
            bool isTorn = false; // two servers at one address want different Mux
        };

        void add(const QString &key, const Twin &twin);

        QHash<QString, Twin> twins;
    };
}
