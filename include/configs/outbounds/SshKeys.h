// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonValue>
#include <QStringList>

#include "include/validation/Validation.h"

namespace Configs::Wire {
    class LinkIn;
}

// The keys of SSH, which a server of its own and the inner connection of a DNS tunnel use alike.
namespace Configs::SshKeys {
    // The private key as a PEM block with its line breaks, whichever way it was packed. Says so when there is none.
    QString PrivateFromLink(const Wire::LinkIn &link, const QString &key);
    QStringList HostFromLink(const Wire::LinkIn &link, const QString &key);

    // A list in a link: every item in base64, with "-" between them.
    QStringList FromLinkList(const QString &text, const QString &key);
    QString ToLinkList(const QStringList &items);

    // A saved private key is one text or a list of its lines.
    QString PrivateFromJson(const QJsonValue &value);
    // The core does not take an empty entry, and old versions of the program saved some.
    void DropEmpty(QStringList &items);

    struct Login {
        QString password;
        QString privateKey, privateKeyPath;
        QStringList hostKeys;
        QString clientVersion;
    };
    // The prefix stands before the names of the fields.
    void Check(const Login &login, const QString &prefix, Validation::Issues &into);
}

namespace Configs::Checks {
    QString SshPrivateKey(const QString &text);
    // A line as in authorized_keys or known_hosts.
    QString SshHostKey(const QString &line);
    // Remarks: the core connects even so.
    QString SshClientVersion(const QString &text);
    QString SshAuthentication(const QString &password, const QString &privateKey, const QString &privateKeyPath);
    QString SshKeySources(const QString &privateKey, const QString &privateKeyPath);
}
