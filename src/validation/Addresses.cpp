// FenOsa · 2026-12-23 · GPL-3.0
#include "Common.h"

#include <QRegularExpression>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace Validation {
    using namespace Detail;

    namespace {
        // Addresses as Go's netip reads them. Qt and the system are more generous: "1.2.3", "010.0.0.1", "0x7f.1".
        struct Address {
            Family family;
            QStringView zone; // of "fe80::1%eth0"
        };

        bool isV4(QStringView text) {
            const auto parts = text.split(u'.');
            return parts.size() == 4 && std::ranges::all_of(parts, [](QStringView part) {
                return allDigits(part) && part.size() <= 3 && part.toInt() <= 255 && (part.size() == 1 || part[0] != u'0');
            });
        }

        // How many 16-bit groups these are, -1 when something else is among them. The last two may be written as an IPv4 address.
        int groupsIn(QStringView text, bool last) {
            if (text.isEmpty()) return 0;
            int count = 0;
            const auto groups = text.split(u':');
            for (qsizetype i = 0; i < groups.size(); ++i) {
                const auto group = groups[i];
                const bool hex = !group.isEmpty() && group.size() <= 4 && std::ranges::all_of(group, [](QChar c) { return hexValue(c.unicode()) >= 0; });
                const bool v4 = !hex && last && i == groups.size() - 1 && isV4(group);
                if (!hex && !v4) return -1;
                count += v4 ? 2 : 1;
            }
            return count;
        }

        bool isV6(QStringView text) {
            const auto gap = text.indexOf(u"::");
            if (gap < 0) return groupsIn(text, true) == 8;
            const int before = groupsIn(text.first(gap), false), after = groupsIn(text.sliced(gap + 2), true);
            return before >= 0 && after >= 0 && before + after < 8;
        }

        std::optional<Address> read(QStringView text) {
            if (isV4(text)) return Address{Family::V4, {}};
            const auto percent = text.indexOf(u'%');
            const auto address = percent < 0 ? text : text.first(percent);
            const auto zone = percent < 0 ? QStringView() : text.sliced(percent + 1);
            if ((percent >= 0 && zone.isEmpty()) || !isV6(address)) return std::nullopt;
            return Address{Family::V6, zone};
        }

        QString notAnAddress(Family family) {
            if (family == Family::V4) return ValidationText::tr("Not a valid IPv4 address (four numbers from 0 to 255 separated by dots).");
            return family == Family::V6 ? ValidationText::tr("Not a valid IPv6 address.") : ValidationText::tr("Not a valid IP address.");
        }

        QString notAHost() {
            return ValidationText::tr("Not a valid host name or IP address.");
        }

        QString withoutScheme() {
            return ValidationText::tr("Enter only the host name, without a scheme such as https://.");
        }

        QString check(const std::optional<Address> &address, Family wanted) {
            if (!address || (wanted != Family::Any && address->family != wanted)) return notAnAddress(wanted);
            return address->zone.isEmpty() ? QString() : ValidationText::tr("An IPv6 zone (the part starting with %) is not allowed here.");
        }

        // Somebody meant an IPv6 address, right or wrong.
        bool meantAsV6(QStringView text) {
            const auto address = text.first(text.indexOf(u'%') < 0 ? text.size() : text.indexOf(u'%'));
            const auto colon = address.indexOf(u':'), dot = address.indexOf(u'.');
            return colon >= 0 && (dot < 0 || colon < dot)
                   && std::ranges::all_of(address, [](QChar c) { return hexValue(c.unicode()) >= 0 || c == u':' || c == u'.'; });
        }

        // "host", "host:port", "[address]", "[address]:port" and a bare IPv6 address taken apart.
        struct Parts {
            QString host, port;
            bool brackets = false, hasPort = false;
        };

        Parts apart(const QString &text) {
            Parts parts;
            const auto close = text.startsWith(u'[') ? text.indexOf(u']') : -1;
            parts.brackets = close > 0;
            const auto address = parts.brackets ? std::nullopt : read(text);
            // No interface has a colon in its name: "fe80::1%eth0:80" is an address and a port.
            const bool whole = address && !address->zone.contains(u':');
            const auto colon = whole ? -1 : text.lastIndexOf(u':');
            parts.hasPort = colon > close;
            parts.host = parts.hasPort ? text.first(colon) : text;
            if (parts.hasPort) parts.port = text.sliced(colon + 1);
            if (parts.brackets) {
                // Anything between the bracket and the port makes it no address.
                parts.host = close == parts.host.size() - 1 ? parts.host.sliced(1, close - 1) : QString();
            }
            return parts;
        }

        QString checkName(const QString &text) {
            // Meant as an address, and the core would ask DNS for it.
            if (std::ranges::all_of(text, [](QChar c) { return isDigit(c.unicode()) || c == u'.'; })) return notAnAddress(Family::V4);
            auto name = QUrl::toAce(text);
            if (name.endsWith('.')) name.chop(1);
            static const QRegularExpression good(uR"(\A(?:(?!-)[A-Za-z0-9_-]{1,63}(?<!-)(?:\.(?!\z)|\z))+\z)"_s);
            return name.size() <= 253 && good.match(QString::fromLatin1(name)).hasMatch() ? QString() : notAHost();
        }
    }

    QString Ip(const QString &raw, Family family, Empty empty) {
        const Value value(raw, empty);
        return value.missing ? value.answer : check(read(value.text), family);
    }

    QString Cidr(const QString &raw, Family family, bool allowBareIp, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        const auto example = [] { return ValidationText::tr("Use an address with a prefix length, for example 10.0.0.0/8 or fd00::/8."); };
        const auto slash = value.text.lastIndexOf(u'/');
        if (slash < 0) return allowBareIp ? check(read(value.text), family) : example();
        const auto address = read(QStringView(value.text).first(slash));
        if (const auto message = check(address, family); !message.isEmpty()) return message;
        const auto bits = QStringView(value.text).sliced(slash + 1);
        if (bits.contains(u'.')) return ValidationText::tr("Use a prefix length instead of a netmask, for example 10.0.0.0/8.");
        if (!allDigits(bits)) return example();
        if (bits.size() > 1 && bits[0] == u'0') return ValidationText::tr("Write the prefix length without leading zeros.");
        const int most = address->family == Family::V4 ? 32 : 128;
        return bits.size() <= 3 && bits.toInt() <= most ? QString() : ValidationText::tr("The prefix length must be from 0 to %1.").arg(most);
    }

    QString Host(const QString &raw, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        const auto &text = value.text;
        if (text.contains(u"://"_s)) return withoutScheme();
        if (std::ranges::any_of(text, [](QChar c) { return c.isSpace(); })) return ValidationText::tr("Must not contain spaces.");
        if (std::ranges::any_of(text, [](QChar c) { return u"/?#@"_s.contains(c); })) return ValidationText::tr("Enter only the host name, without a path or user name.");

        const auto parts = apart(text);
        const auto address = read(parts.host);
        const bool v6 = address && address->family == Family::V6;
        if (text.startsWith(u'[') && !v6) return notAHost();
        if (!parts.hasPort) return address ? QString() : checkName(text);
        if (parts.host.contains(u':') && !v6) return meantAsV6(text) ? notAnAddress(Family::V6) : notAHost();
        if (v6 && !parts.brackets) return notAnAddress(Family::V6);
        return allDigits(parts.port) ? ValidationText::tr("Enter the port in its own field.") : notAHost();
    }

    QString HostPort(const QString &raw, bool portRequired, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        if (value.text.contains(u"://"_s)) return withoutScheme();
        const auto brackets = [] { return ValidationText::tr("Put an IPv6 address in brackets before the port, for example [2001:db8::1]:443."); };
        const auto parts = apart(value.text);
        const auto address = read(parts.host);
        const bool v6 = address && address->family == Family::V6;
        if (value.text.startsWith(u'[')) {
            if (!v6) return notAnAddress(Family::V6);
        } else if (v6) {
            if (parts.hasPort || portRequired) return brackets();
        } else if (parts.host.contains(u':')) {
            return meantAsV6(parts.host) ? brackets() : notAHost();
        } else if (parts.host.isEmpty()) {
            return notAHost();
        } else if (const auto message = Host(parts.host); !message.isEmpty()) {
            return message;
        }
        // Port() would forgive "host: 443".
        if (parts.hasPort) return Port(allDigits(parts.port) ? parts.port : u"0"_s);
        return portRequired ? ValidationText::tr("Add the port after a colon, for example example.com:443.") : QString();
    }

    QString Url(const QString &raw, const QStringList &schemes, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        if (std::ranges::any_of(value.text, [](QChar c) { return c.isSpace(); })) return ValidationText::tr("Must not contain spaces.");
        const QUrl url(value.text);
        if (!schemes.isEmpty() && !schemes.contains(url.scheme(), Qt::CaseInsensitive)) {
            QStringList shown;
            for (const auto &scheme : schemes) shown << scheme.toLower() + u"://"_s;
            const auto last = shown.takeLast();
            return ValidationText::tr("Must be a URL starting with %1.").arg(shown.isEmpty() ? last : ValidationText::tr("%1 or %2").arg(shown.join(u", "_s), last));
        }
        // For a port that is none QUrl only says that the whole URL is wrong.
        static const QRegularExpression port(uR"(\A[A-Za-z][A-Za-z0-9+.-]*://(?:[^/?#]*@)?+(?:\[[^\]/?#]*\]|[^\[/?#][^/?#]*):([^:/?#]+)(?:[/?#]|\z))"_s);
        if (const auto match = port.match(value.text); match.hasMatch()) {
            if (const auto message = Port(match.captured(1)); !message.isEmpty()) return message;
        }
        return url.isValid() && !url.scheme().isEmpty() && !url.host().isEmpty() ? QString() : ValidationText::tr("Not a valid URL.");
    }
}
