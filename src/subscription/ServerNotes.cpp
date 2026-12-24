// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/ServerNotes.h"

#include "include/subscription/DocumentText.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QUrl>

#include <algorithm>
#include <array>

namespace Subscription::ServerNotes {
    namespace {
        using Configs::SubUserInfo;

        QString textOfNote(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }

        // Servers send what is not Latin as "base64:…", in either alphabet.
        QString decodedNote(const QString &raw) {
            constexpr QLatin1String mark("base64:");
            const auto text = raw.trimmed();
            if (!text.startsWith(mark, Qt::CaseInsensitive)) return text;
            const auto payload = text.sliced(mark.size()).trimmed().toUtf8();
            auto decoded = Text::fromBase64(Text::bytes(payload), QByteArray::Base64UrlEncoding);
            if (decoded.isEmpty()) decoded = QByteArray::fromBase64(payload);
            return QString::fromUtf8(decoded).trimmed();
        }

        // Hours, or a number with the unit h, d or s. Zero when it is neither.
        int hoursIn(const QString &raw) {
            constexpr qint64 most = 366 * 24;
            static const QRegularExpression form(QStringLiteral(R"(^(\+?\d+)\s*([hds]?)$)"));
            const auto match = form.match(QString(raw).remove(QLatin1Char('"')).remove(QLatin1Char('\'')).trimmed().toLower());
            bool fits = false;
            const auto count = match.captured(1).toLongLong(&fits);
            if (!fits || count == 0) return 0;
            const auto unit = match.captured(2);
            const auto seconds = std::min(count, most * 3600) * (unit == QLatin1String("d") ? 86400 : unit == QLatin1String("s") ? 1 : 3600);
            return static_cast<int>(std::clamp<qint64>(seconds / 3600, 1, most));
        }

        template <QString SubUserInfo::*Field, bool MayBeEncoded>
        bool readText(SubUserInfo &info, const QString &value) {
            info.*Field = MayBeEncoded ? decodedNote(value) : value;
            return !(info.*Field).isEmpty();
        }

        bool readTraffic(SubUserInfo &info, const QString &value) {
            const auto traffic = Configs::ParseSubUserInfo(value);
            if (!traffic.valid) return false;
            info.upload = traffic.upload;
            info.download = traffic.download;
            info.total = traffic.total;
            info.expire = traffic.expire;
            info.has_quota = traffic.has_quota;
            return true;
        }

        bool readInterval(SubUserInfo &info, const QString &value) {
            info.server_interval = hoursIn(value);
            return info.server_interval > 0;
        }

        bool readRefill(SubUserInfo &info, const QString &value) {
            info.refill = std::max<qint64>(value.trimmed().toLongLong(), 0);
            return info.refill > 0;
        }

        struct Note {
            // Where it is looked for: the first header that is there, then the comments starting with a key.
            std::array<const char *, 2> headers;
            std::array<std::string_view, 2> keys;
            bool (*read)(SubUserInfo &info, const QString &value);
        };

        constexpr std::array notes{
            Note{{"Subscription-UserInfo"}, {"subscription-userinfo"}, readTraffic},
            Note{{"profile-update-interval", "x-profile-update-interval"}, {"profile-update-interval"}, readInterval},
            Note{{"Profile-Title"}, {"profile-title"}, readText<&SubUserInfo::title, true>},
            Note{{"Profile-Web-Page-Url"}, {"profile-web-page-url"}, readText<&SubUserInfo::web_url, false>},
            Note{{"Support-Url"}, {"support-url"}, readText<&SubUserInfo::support_url, false>},
            Note{{"Announce"}, {"announce", "notice"}, readText<&SubUserInfo::announce, true>},
            Note{{"subscription-refill-date"}, {}, readRefill},
        };

        // The part of the document where the comments may be, decoded if all of it is one Base64 text.
        QByteArray topOf(const QByteArray &body) {
            constexpr std::size_t enough = 16384;
            const auto top = Text::copied(Text::trimmed(Text::bytes(body)).substr(0, enough));
            auto joined = top;
            joined.removeIf(Text::isBlank);
            if (!Text::isBase64(Text::bytes(joined))) return top;
            // Cut at a whole group of four, as the text may go on.
            joined.truncate(joined.size() / 4 * 4);
            return QByteArray::fromBase64(joined);
        }

        // The comment without its mark; empty optional when the line is not one.
        std::optional<std::string_view> commentIn(std::string_view line) {
            for (const std::string_view mark : {"#", "//"}) {
                if (line.starts_with(mark)) return Text::trimmed(line.substr(mark.size()));
            }
            return {};
        }

        QString hostIn(const QUrl &address) { return address.host().isEmpty() ? QString(QChar(0x2026)) : address.host(); }
    }

    SubUserInfo read(const HeaderOf &header, const QByteArray &body) {
        SubUserInfo info;
        std::array<bool, notes.size()> known{};
        const auto take = [&](std::size_t index, const QString &value) {
            if (value.isEmpty() || !notes[index].read(info, value)) return;
            known[index] = true;
            info.valid = true;
        };

        for (std::size_t i = 0; i < notes.size(); ++i) {
            for (const auto *name : notes[i].headers) {
                const auto value = name == nullptr ? QString() : header(name);
                if (value.isEmpty()) continue;
                take(i, value);
                break;
            }
        }

        const auto top = topOf(body);
        for (Text::Lines lines(Text::bytes(top)); const auto next = lines.next();) {
            const auto line = Text::trimmed(*next);
            if (line.empty()) continue;
            const auto comment = commentIn(line);
            if (!comment) break;
            const auto colon = comment->find(':');
            if (colon == std::string_view::npos) continue;
            const auto key = Text::trimmed(comment->substr(0, colon));
            for (std::size_t i = 0; i < notes.size(); ++i) {
                const auto matches = [key](std::string_view wanted) { return !wanted.empty() && Text::startsWith(key, wanted); };
                if (known[i] || std::ranges::none_of(notes[i].keys, matches)) continue;
                take(i, textOfNote(Text::trimmed(comment->substr(colon + 1))));
                break;
            }
        }
        return info;
    }

    // RFC 6266: filename="…" or a bare word, and filename*=UTF-8''… with percent signs, which wins.
    QString fileName(const QString &disposition) {
        static const QRegularExpression parameter(QStringLiteral(R"((?:^|;)([^;="]*)=((?:"[^"]*(?:"|$)|[^;"])*))"));
        QString plain;
        QString encoded;
        for (auto found = parameter.globalMatch(disposition); found.hasNext();) {
            const auto match = found.next();
            const auto key = match.captured(1).trimmed().toLower();
            const auto value = match.captured(2).trimmed();
            if (key == QLatin1String("filename*")) {
                const auto start = value.indexOf(QLatin1String("''"));
                if (start >= 0) encoded = QUrl::fromPercentEncoding(value.sliced(start + 2).toLatin1());
            } else if (key == QLatin1String("filename")) {
                const bool quoted = value.size() > 1 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"'));
                plain = quoted ? value.sliced(1, value.size() - 2) : value;
            }
        }
        // A slash in the plain form belongs to a path. In the other one it had to be encoded, so it is part of the title.
        static const QRegularExpression folders(QStringLiteral(R"(^.*[/\\])"), QRegularExpression::DotMatchesEverythingOption);
        auto name = (encoded.isEmpty() ? plain.remove(folders) : encoded).trimmed();
        static const QRegularExpression extension(QStringLiteral(R"(\.(yaml|yml|json|txt|conf)$)"), QRegularExpression::CaseInsensitiveOption);
        name = name.remove(extension).trimmed();

        static const QSet<QString> meaningless{"subscription", "sub", "config", "clash", "proxies", "profile", "profiles", "singbox", "sing-box"};
        constexpr qsizetype longest = 64;
        return name.size() > longest || meaningless.contains(name.toLower()) ? QString() : name;
    }

    QString withoutAddresses(const QString &text, const QString &url) {
        const QUrl address(url);
        auto result = text;
        // First the address in every form it may be written: with blanks in it, the expression below would stop short.
        for (const auto &form : {url, address.toString(), address.toString(QUrl::FullyEncoded), address.toDisplayString()}) {
            if (!form.isEmpty()) result.replace(form, hostIn(address));
        }
        static const QRegularExpression anyAddress(QStringLiteral(R"([A-Za-z][A-Za-z0-9+.\-]*://[^\s"'<>]+)"));
        for (qsizetype from = 0;;) {
            const auto match = anyAddress.match(result, from);
            if (!match.hasMatch()) return result;
            const auto host = hostIn(QUrl(match.captured()));
            result.replace(match.capturedStart(), match.capturedLength(), host);
            from = match.capturedStart() + host.size();
        }
    }
}
