// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QUrlQuery>

#include <climits>

// What the server types need beside their parts: values, links and host names. Everything here may be called on any thread.
namespace Configs {
    // --- Values ---

    // Import does not keep an optional value that breaks its rule, and says so. True: it may be used.
    bool AcceptOptional(const QString &field, const QString &message, const QString &value = {});

    // Anything but a whole number from min to max leaves the target alone.
    void ReadQueryInt(const QUrlQuery &query, const QString &key, int &target, int min = 0, int max = INT_MAX);

    // sing-box takes one text wherever it takes a list of them.
    QStringList JsonStringList(const QJsonValue &value, const QString &field);

    // Before 1.3.3 some choices were saved by their translated label. Gives the identifier back, or the text without spaces around it.
    QString LegacyComboValue(const QString &value, const QStringList &identifiers);

    // `User-Agent="Mozilla/5.0" X-Token=abc` as names and values in turn. Empty when a value is missing.
    QStringList parseHeaderPairs(const QString &rawHeader);
    QStringList jsonObjectToQStringList(const QJsonObject &obj);
    QJsonObject qStringListToJsonObject(const QStringList &list);
    void mergeJsonObjects(QJsonObject &baseObject, const QJsonObject &obj);

    namespace Checks {
        // host[:port], or several of them between commas.
        QString HostHeader(const QString &text, bool allowList);
        QString ServerName(const QString &text);
    }

    // --- Links ---

    void mergeUrlQuery(QUrlQuery &baseQuery, const QString &strQuery);

    // For QUrlQuery::addQueryItem, which takes %HH in a value for an escape. The first also protects a '+', which many
    // readers take for a space. The second leaves it: released versions would show such a value with "%2B" in it.
    QString queryLiteral(QString value);
    QString queryText(QString value);

    // The ways to read JSON in a link, the likeliest first: programs do not agree on '+' and some escape twice.
    // spaceFirst decides about a '+' that nothing else in the value explains.
    QStringList queryValueDecodings(const QUrlQuery &query, const QString &key, bool spaceFirst);

    // "id:secret", also where the colon is escaped.
    QPair<QString, QString> UserInfoPair(const QUrl &url);

    // Unlike QUrl leaves a '%' alone that no two hex digits follow.
    QString PercentDecodeLenient(const QString &text);

    // Servers written in Go look for the last '@', QUrl for the first: escapes all but the last.
    QString EscapeUserInfoAts(const QString &link);

    // QUrl takes the port 4294967739 for 443 and accepts the hosts of a future IP version. This makes it refuse both, as the cores do.
    QString StrictLinkAuthority(const QString &link);

    // --- Hosts ---

    // A name in the form that DNS has; also a list between commas.
    QString toAceHost(const QString &host);

    // What Xray calls private: this computer, the local network, reserved addresses, and names that only it can know.
    bool IsPrivateHost(const QString &host);

    // --- sing-box or Xray ---

    // What the choice of a core for a VLESS server depends on, whatever format it came in.
    struct VlessTraits {
        // One of XrayNetworks, else as it was written; empty for the default.
        QString transport;
        bool reality = false;
        // Uses something that sing-box does not have.
        bool xrayOnly = false;
        bool rawHttpOverTls = false;
    };
    bool useXrayVless(const VlessTraits &traits);
    bool useXrayVless(const QString &link);

    // The part of Xray's finalmask that would apply to a server's traffic. Quic has settings of its own beside the masks for UDP.
    enum class XrayOnlyLinkLayer { Tcp, Udp, Quic };

    // For a server that sing-box runs: says which settings of the link only Xray knows. False when the server cannot do without one.
    // The caller takes care of what is in `handled` (types of masks, "quicParams", "vcn") and finds its settings in `parsed`.
    bool ReportXrayOnlyLinkKeys(const QUrlQuery &query, XrayOnlyLinkLayer layer, const QStringList &handled = {}, QJsonObject *parsed = nullptr);
}
