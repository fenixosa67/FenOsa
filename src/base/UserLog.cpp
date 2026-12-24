// FenOsa · 2026-12-22 · GPL-3.0
#include "include/base/UserLog.h"

#include <QRegularExpression>

#include <utility>

#include "include/base/Sink.h"
#include "include/base/LogBuffer.h"
#include "include/base/Log.h"

using namespace Qt::StringLiterals;

namespace {
    Fenosa::Sink<QString> userLog;
    Fenosa::Sink<WindowRequest, QStringList> windowMessages;
}

QString WithoutSecrets(const QString &text) {
    QString clean = text;
    // Core lines arrive by the thousand, and few hold anything to hide.
    if (clean.contains(QLatin1String("://"))) {
        static const QRegularExpression web(R"((https?://)(?:[^\s/@"'<>]+@)?([^\s/?#"'<>]+)([/?#][^\s"'<>]*)?)", QRegularExpression::CaseInsensitiveOption);
        // Public files, whose full address helps and hides nothing.
        static const QRegularExpression open(R"(^(github\.com|raw\.githubusercontent\.com|cdn\.jsdelivr\.net|(127\.0\.0\.1|localhost)(:\d+)?)$)");
        QString out;
        qsizetype from = 0;
        for (auto it = web.globalMatch(clean); it.hasNext();) {
            const auto match = it.next();
            out += QStringView(clean).mid(from, match.capturedStart() - from);
            const auto host = match.captured(2);
            const auto rest = match.captured(3);
            out += match.captured(1) + host;
            if (rest.size() > 1 && !(open.match(host).hasMatch() && !rest.contains(u'?'))) out += QStringLiteral("/…");
            else out += rest;
            from = match.capturedEnd();
        }
        clean = out + QStringView(clean).mid(from);
        static const QRegularExpression share(R"(\b(?!https?://|file://|wss?://|tcp://|udp://|tls://|quic://|h3://|dhcp://|qrc?://)([a-z][a-z0-9+.-]{1,20})://[^\s"'<>]+)",
                                              QRegularExpression::CaseInsensitiveOption);
        clean.replace(share, QStringLiteral("\\1://…"));
    }
    if (clean.count(u'-') >= 4) {
        static const QRegularExpression uuid(R"(\b([0-9a-f]{4})[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\b)",
                                             QRegularExpression::CaseInsensitiveOption);
        clean.replace(uuid, QStringLiteral("\\1…"));
    }
    // The router's address tells where the computer stands.
    if (clean.contains(QLatin1String("mac"), Qt::CaseInsensitive)) {
        static const QRegularExpression mac(R"(\b([0-9a-f]{2})(?:[:-][0-9a-f]{2}){5}\b)", QRegularExpression::CaseInsensitiveOption);
        clean.replace(mac, QStringLiteral("\\1:…"));
    }
    return clean;
}

void LogForUser(const QString &line) {
    try {
        const auto clean = WithoutSecrets(line);
        Logging::BufferUserLog(clean);
        if (!userLog.send(clean)) Logging::WriteUserLog(clean);
    } catch (...) { // logging must not break what it reports on
    }
}

void SetUserLogSink(std::function<void(const QString &)> receiver) {
    userLog.set(std::move(receiver));
}

void AskWindow(WindowRequest message, const QStringList &arguments) {
    if (!windowMessages.send(message, arguments)) LOG_DEBUG(u"no window to take message %1"_s.arg(static_cast<int>(message)));
}

void SetWindowRequestSink(std::function<void(WindowRequest, const QStringList &)> receiver) {
    windowMessages.set(std::move(receiver));
}
