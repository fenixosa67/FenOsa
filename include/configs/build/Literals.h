// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHostAddress>
#include <QString>

#include <algorithm>

// Numbers and addresses as strictly as the core reads them. Qt also takes "10.1" and "010.0.0.1".
namespace Configs::Building {
    inline bool IsPlainNumber(const QString &text, int maxDigits) {
        if (text.isEmpty() || text.size() > maxDigits) return false;
        if (text.size() > 1 && text.front() == u'0') return false;
        return std::ranges::all_of(text, [](QChar c) { return c >= u'0' && c <= u'9'; });
    }

    inline bool IsPlainIPv4(const QString &text) {
        const auto parts = text.split(u'.');
        return parts.size() == 4 && std::ranges::all_of(parts, [](const QString &part) {
                   return IsPlainNumber(part, 3) && part.toInt() <= 255;
               });
    }

    enum class Zone { Refused, Allowed }; // "fe80::1%eth0"
    inline bool IsPlainIPv6(const QString &text, Zone zone) {
        if (!text.contains(u':') || (zone == Zone::Refused && text.contains(u'%'))) return false;
        return QHostAddress(text).protocol() == QAbstractSocket::IPv6Protocol;
    }

    // "10.0.0.1" becomes "10.0.0.1/32"; what is no address or range becomes nothing.
    inline QString AsPrefix(const QString &range) {
        const auto text = range.trimmed();
        const auto address = text.section(u'/', 0, 0);
        const int longest = IsPlainIPv4(address) ? 32 : IsPlainIPv6(address, Zone::Refused) ? 128 : -1;
        if (longest < 0) return {};
        if (!text.contains(u'/')) return text + u'/' + QString::number(longest);
        const auto length = text.sliced(address.size() + 1);
        return IsPlainNumber(length, 3) && length.toInt() <= longest ? text : QString();
    }

    // As QHostAddress::parseSubnet() reads them: a length below zero is no range.
    using AddressRange = std::pair<QHostAddress, int>;

    inline bool IsRangeInside(const AddressRange &inner, const AddressRange &outer) {
        return outer.second >= 0 && inner.second >= outer.second && inner.first.protocol() == outer.first.protocol() &&
               inner.first.isInSubnet(outer.first, outer.second);
    }
} // namespace Configs::Building
