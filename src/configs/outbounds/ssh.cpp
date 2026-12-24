// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/ssh.h"

#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        QString packedSshKey(const QString &key) {
            return QString::fromLatin1(key.toUtf8().toBase64(QByteArray::OmitTrailingEquals));
        }

        const Wire::Table<ssh> &sshSettings() {
            using Wire::Setting;
            static const Wire::Table<ssh> table{
                Setting("user", &ssh::user),
                Setting("password", &ssh::password),
                Setting("private_key", &ssh::private_key).onlyInJson().taken(&SshKeys::PrivateFromJson),
                Setting("private_key_path", &ssh::private_key_path),
                Setting("private_key_passphrase", &ssh::private_key_passphrase),
                Setting("host_key", &ssh::host_key).onlyInJson(),
                Setting("host_key_algorithms", &ssh::host_key_algorithms).listed(&SshKeys::FromLinkList, &SshKeys::ToLinkList),
                Setting("client_version", &ssh::client_version).trimmed(),
            };
            return table;
        }

        // The usual name of a key in links, unless only the short one of other programs is filled in.
        QString sshLinkKey(const Wire::LinkIn &link, const QString &usual, const QString &brief) {
            return link.text(usual).trimmed().isEmpty() ? brief : usual;
        }
    }

    bool ssh::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        user = from.url().userName(QUrl::FullyDecoded);
        password = from.url().password(QUrl::FullyDecoded);
        sshSettings().read(*this, from);
        const auto key = sshLinkKey(from, u"private_key"_s, u"pk"_s);
        if (!from.text(key).trimmed().isEmpty()) private_key = SshKeys::PrivateFromLink(from, key);
        host_key = SshKeys::HostFromLink(from, sshLinkKey(from, u"host_key"_s, u"hk"_s));
        return !server.isEmpty();
    }

    bool ssh::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "ssh"_L1) return false;
        Server::readSaved(object);
        sshSettings().read(*this, object);
        SshKeys::DropEmpty(host_key);
        SshKeys::DropEmpty(host_key_algorithms);
        return true;
    }

    bool ssh::readClash(const clash::Entry &entry) {
        if (entry.type != "ssh") return false;
        Server::readClash(entry);
        user = QString::fromStdString(entry.username);
        password = QString::fromStdString(entry.password);
        // One word for both: it is a file unless it looks like a key.
        const auto key = QString::fromStdString(entry.private_key);
        (key.contains("PRIVATE KEY"_L1) ? private_key : private_key_path) = key;
        private_key_passphrase = QString::fromStdString(entry.private_key_passphrase);
        for (const auto &line : entry.host_key) host_key << QString::fromStdString(line);
        for (const auto &algorithm : entry.host_key_algorithms) host_key_algorithms << QString::fromStdString(algorithm);
        SshKeys::DropEmpty(host_key);
        SshKeys::DropEmpty(host_key_algorithms);
        return true;
    }

    QString ssh::link() const {
        Wire::LinkOut out(u"ssh"_s, *this);
        sshSettings().write(*this, out.query());
        out.add(u"private_key"_s, packedSshKey(private_key));
        out.add(u"host_key"_s, SshKeys::ToLinkList(host_key));
        return out.text();
    }

    QJsonObject ssh::saved() const {
        auto object = Wire::Typed(u"ssh"_s, Server::saved());
        sshSettings().write(*this, object);
        return object;
    }

    BuildResult ssh::build() const {
        Wire::CoreObject core(u"ssh"_s, Server::build());
        sshSettings().build(*this, core.fields());
        return core.result();
    }

    QString ssh::typeName() const {
        return u"SSH"_s;
    }

    SecurityInfo ssh::security() const {
        if (host_key.isEmpty()) return {.label = QObject::tr("Unverified Host Key"), .level = SecurityLevel::Weak};
        return {.label = QObject::tr("Encrypted"), .level = SecurityLevel::Secure};
    }

    void ssh::check(Validation::Issues &into) const {
        Server::check(into);
        SshKeys::Check({password, private_key, private_key_path, host_key, client_version}, {}, into);
    }
} // namespace Configs
