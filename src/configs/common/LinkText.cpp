// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/utils.h"

#include <QUrl>

#include <algorithm>
#include <cctype>

// Links as text: what has to be done to them before and after QUrl and QUrlQuery.
namespace Configs {
    using namespace Qt::StringLiterals;

    void mergeUrlQuery(QUrlQuery &baseQuery, const QString &strQuery) {
        const auto items = QUrlQuery(strQuery).queryItems();
        for (const auto &[key, value] : items) baseQuery.addQueryItem(key, value);
    }

    QString queryText(QString value) {
        return value.replace(u'%', "%25"_L1);
    }

    QString queryLiteral(QString value) {
        return queryText(std::move(value)).replace(u'+', "%2B"_L1);
    }

    namespace {
        QStringList readingsOfQueryValue(const QByteArray &escaped, bool isSpaceLikelier, int escapedTimes) {
            // A form writes a space as '+' and escapes the sign itself. One that writes %20 means the sign.
            const bool isForm = escaped.toUpper().contains("%2B") || (isSpaceLikelier && !escaped.contains("%20"));
            QStringList texts{QUrl::fromPercentEncoding(escaped), QUrl::fromPercentEncoding(QByteArray(escaped).replace('+', "%20"))};
            if (escaped.contains('+') && isForm) texts.swapItemsAt(0, 1);
            QStringList readings;
            for (const auto &text : texts) {
                // No JSON starts like this, so it was escaped once more.
                const auto rest = text.trimmed();
                if (rest.startsWith(u'%') && escapedTimes < 3) readings << readingsOfQueryValue(rest.toUtf8(), isSpaceLikelier, escapedTimes + 1);
                else readings << text;
            }
            readings.removeDuplicates();
            return readings;
        }

        // The user, host and port of a link, between "://" and the path.
        struct AuthorityPlace {
            qsizetype begin = -1;
            qsizetype end = -1;
            [[nodiscard]] bool isFound() const { return begin >= 0; }
        };

        AuthorityPlace authorityOf(const QString &link) {
            const auto scheme = link.indexOf("://"_L1);
            if (scheme < 0) return {};
            const auto begin = link.begin() + scheme + 3;
            const auto end = std::find_if(begin, link.end(), [](QChar c) { return c == u'/' || c == u'?' || c == u'#'; });
            return {begin - link.begin(), end - link.begin()};
        }

        // Where the ':' before the port is; those between the brackets of an IPv6 address are none.
        qsizetype portMarkIn(QStringView hostAndPort) {
            const auto colon = hostAndPort.lastIndexOf(u':');
            if (!hostAndPort.startsWith(u'[')) return colon;
            const auto bracket = hostAndPort.indexOf(u']');
            return bracket >= 0 && bracket < colon ? colon : -1;
        }

        // More digits than any port has, not counting zeros in front.
        bool isEndlessPort(QStringView port) {
            const auto isDigit = [](QChar c) { return c >= u'0' && c <= u'9'; };
            const auto first = std::find_if(port.begin(), port.end(), [](QChar c) { return c != u'0'; });
            return port.end() - first > 5 && std::all_of(port.begin(), port.end(), isDigit);
        }
    }

    QStringList queryValueDecodings(const QUrlQuery &query, const QString &key, bool spaceFirst) {
        return readingsOfQueryValue(query.queryItemValue(key, QUrl::FullyEncoded).toUtf8(), spaceFirst, 1);
    }

    QPair<QString, QString> UserInfoPair(const QUrl &url) {
        const auto name = url.userName(), secret = url.password();
        if (secret.isEmpty() && name.contains(u':')) return {name.section(u':', 0, 0), name.section(u':', 1)};
        return {name, secret};
    }

    QString PercentDecodeLenient(const QString &text) {
        if (!text.contains(u'%')) return text;
        const auto digit = [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) ? QByteArray(1, c).toInt(nullptr, 16) : -1; };
        const auto from = text.toUtf8();
        QByteArray to;
        for (qsizetype i = 0; i < from.size(); ++i) {
            const bool isEscape = from[i] == '%' && i + 2 < from.size() && digit(from[i + 1]) >= 0 && digit(from[i + 2]) >= 0;
            to += isEscape ? static_cast<char>(digit(from[i + 1]) * 16 + digit(from[i + 2])) : from[i];
            if (isEscape) i += 2;
        }
        return QString::fromUtf8(to);
    }

    QString EscapeUserInfoAts(const QString &link) {
        const auto place = authorityOf(link);
        if (!place.isFound()) return link;
        const auto authority = link.sliced(place.begin, place.end - place.begin);
        const auto last = authority.lastIndexOf(u'@');
        if (last <= 0) return link;
        return link.first(place.begin) + authority.first(last).replace(u'@', "%40"_L1) + link.sliced(place.begin + last);
    }

    QString StrictLinkAuthority(const QString &link) {
        const auto place = authorityOf(link);
        if (!place.isFound()) return link;
        const auto authority = QStringView(link).sliced(place.begin, place.end - place.begin);
        const auto user = authority.first(authority.lastIndexOf(u'@') + 1);
        auto host = authority.sliced(user.size()), port = QStringView();
        if (const auto mark = portMarkIn(host); mark >= 0) {
            port = host.sliced(mark);
            host = host.first(mark);
        }
        const bool isOfTheFuture = host.size() > 2 && host.startsWith("[v"_L1, Qt::CaseInsensitive);
        // A comma makes the port unreadable for QUrl. Lists of ports, which hysteria has, pass over an empty item.
        const auto stop = !port.isEmpty() && isEndlessPort(port.sliced(1)) ? ","_L1 : ""_L1;
        return link.first(place.begin) + user + (isOfTheFuture ? u"[]" : host) + port + stop + link.sliced(place.end);
    }
}
