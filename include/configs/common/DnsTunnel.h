// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

#include <memory>

// Servers that are reached through DNS: how long they take to start, and the dnst:// link that several programs share.
namespace Configs {
    class Profile;

    // How long to wait for all such tunnels that a profile starts, with those of its chain and its group.
    int DnsTunnelStartupAllowanceMs(const std::shared_ptr<Profile> &profile);

    struct DnstLink {
        QString tag;
        QString domain;
        QString transport;
        QString backend;
        // By the names of the readable form. "pk" is a whole PEM text here, whatever the link has.
        QHash<QString, QString> params;
        // Only in the JSON form.
        QStringList resolvers;
        bool hasResolvers = false;
    };

    // Drops an SSH key that it cannot read, with a remark.
    bool DecodeDnstLink(const QString &link, DnstLink &out, QString *error);
    // Only what kind of tunnel it is, without any remarks. Empty when the link cannot be read.
    QString DnstLinkTransport(const QString &link);
    QString EncodeDnstLink(const DnstLink &link, bool asJson);

    // The link has the bare bytes of the key, so its type has to be guessed from them.
    QString DnstPrivateKeyPem(const QString &param);
    // Empty for an old encrypted key: the link has no room for its headers.
    QString DnstPrivateKeyParam(const QString &pem);

    // Any kind of base64. Empty when it is none.
    QByteArray DnsTunnelBase64(const QString &text);

    namespace Checks {
        QString DnsTunnelDomain(const QString &text);
    }
}
