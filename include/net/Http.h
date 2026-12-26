// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QList>
#include <QNetworkProxy>
#include <QPair>
#include <QSsl>
#include <QString>

#include <functional>
#include <optional>

// The program's own web requests. Every call blocks, so none belongs on the main thread.
namespace Http {
    using Headers = QList<QPair<QByteArray, QByteArray>>;

    struct Response {
        QString error;
        QByteArray data;
        Headers headers;
        int status = 0; // 0: no answer arrived

        // Of the first header with this name in any letter case.
        [[nodiscard]] QString header(QByteArrayView name) const;
    };

    struct Options {
        bool useProxy = false;
        qint64 maxBytes = 0;    // a longer answer is an error; 0: any length
        QString userAgent = {}; // empty: the one from the settings
        Headers headers = {};
        QSsl::SslProtocol tls = QSsl::SecureProtocols;
        bool http2 = true;
        bool strictTls = false;            // check the certificate even when the settings do not
        bool sameOriginOnly = false;       // do not carry the headers to another host, port or scheme
        bool subscriptionDownload = false; // may go out directly while no profile runs, whatever the system proxy mode says
        int deadlineMs = 0; // total time, including slow responses
    };

    // How a request leaves this computer. Tun Mode captures it without a proxy, which looks like a direct one here.
    struct Route {
        std::optional<QNetworkProxy> proxy; // the program's own inbound
        QString error;                      // the request needs the profile, and it cannot be reached
    };

    Route RouteFor(bool useProxy, bool subscriptionDownload = false);

    Response Get(const QString &url, const Options &options = {});

    // Saves the file into the data folder, replacing the old one only when all of the new one has arrived. Returns the error.
    QString Download(const QString &url, const QString &fileName, bool useProxy = false);

    struct Progress {
        QString fileName;
        qint64 received = 0;
        qint64 total = 0; // -1: unknown
    };

    // Called on the main thread; without a value the download is over.
    using ProgressSink = std::function<void(const std::optional<Progress> &)>;

    void SetProgressSink(ProgressSink sink);

    // What the settings say about a request. HttpPolicy.cpp answers this, and the tests give their own answer.
    struct Policy {
        QString userAgent;
        bool checkCertificates = true;
        QString folder;
    };

    Policy CurrentPolicy();
}
