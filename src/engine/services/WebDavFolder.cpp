// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/WebDavFolder.h"

#include <QObject>

#include <utility>

namespace Engine::WebDav {
    namespace {
        // The answer to a PROPFIND. Some servers send it as a plain 200.
        bool isMultiStatus(const Answer &answer) { return answer.status == 207 || answer.status == 200; }

        // What the user typed, without anything that is not the address of a folder: a password in it would end up in error texts.
        QUrl serverAddress(const QString &typed) {
            const auto text = typed.trimmed();
            if (text.isEmpty()) throw Failure{QObject::tr("Enter the WebDAV server URL in the WebDAV settings.")};
            auto url = QUrl(text, QUrl::TolerantMode);
            const bool web = url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https");
            if (!url.isValid() || !web || url.host().isEmpty())
                throw Failure{QObject::tr("The WebDAV server URL must start with http:// or https://.")};
            return url.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
        }

        QString encodedName(const QString &name) { return QString::fromLatin1(QUrl::toPercentEncoding(name)); }
    }

    Folder::Folder(const WebDavBackup::Config &config) : client(config.user, config.pass, config.useProxy), base(serverAddress(config.server)) {
        auto path = base.path(QUrl::FullyEncoded);
        if (!path.endsWith(u'/')) path += u'/';
        auto names = config.path.split(u'/', Qt::SkipEmptyParts);
        if (names.isEmpty()) names << QStringLiteral("FenOsa");
        for (const auto &name : std::as_const(names)) {
            path += encodedName(name) + u'/';
            levels << path;
        }
    }

    QUrl Folder::at(const QString &encodedPath) const {
        auto url = base;
        url.setPath(encodedPath, QUrl::StrictMode);
        return url;
    }

    QUrl Folder::fileUrl(const QString &name) const {
        return at(levels.last() + encodedName(name));
    }

    Answer Folder::look(const QUrl &folder, const QByteArray &depth) {
        return client.send({
            .method = "PROPFIND",
            .url = folder,
            .headers = {{"Depth", depth}, {"Content-Type", "application/xml; charset=utf-8"}},
            .body = R"(<?xml version="1.0" encoding="utf-8"?><d:propfind xmlns:d="DAV:"><d:prop>)"
                    R"(<d:resourcetype/><d:getcontentlength/><d:getlastmodified/><d:getetag/></d:prop></d:propfind>)",
            .maxAnswer = 32 * 1024 * 1024,
        });
    }

    bool Folder::exists(const QUrl &folder) {
        try {
            return isMultiStatus(look(folder, "0"));
        } catch (const Failure &) {
            return false;
        }
    }

    void Folder::create() {
        const auto found = look(at(levels.last()), "0");
        if (isMultiStatus(found)) return;
        if (found.status != 404) throw found.failure();
        for (const auto &level : std::as_const(levels)) {
            const auto made = client.send({.method = "MKCOL", .url = at(level)});
            // 405 is for a folder that is there already, but not every server knows that.
            if (made.succeeded() || made.status == 405 || exists(at(level))) continue;
            throw Failure{QObject::tr("Could not create the folder on the server: %1").arg(made.failure().text)};
        }
    }

    QList<File> Folder::backups() {
        const auto folder = at(levels.last());
        const auto answer = look(folder, "1");
        if (answer.status == 404) return {};
        if (!isMultiStatus(answer)) throw answer.failure();
        auto files = ReadListing(answer.body, folder);
        if (!files) throw Failure{QObject::tr("The server's folder listing could not be read.")};
        return *std::move(files);
    }
}
