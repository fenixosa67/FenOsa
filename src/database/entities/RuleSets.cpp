// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RuleSets.h"

#include "include/base/Compatibility.h"
#include "include/configs/common/utils.h"

#include <srslist.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        // The parts of an address that matter here. QUrl is not used: it refuses or changes some addresses that the Android app takes, and
        // both must give one address the same tag.
        struct FileAddress {
            QString scheme;
            bool host = false; // there is one
            QString file;
        };

        bool isScheme(QStringView text) {
            const auto letter = [](QChar c) { return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z'); };
            const auto other = [](QChar c) { return (c >= u'0' && c <= u'9') || c == u'+' || c == u'.' || c == u'-'; };
            return !text.isEmpty() && letter(text.front()) && std::ranges::all_of(text, [&](QChar c) { return letter(c) || other(c); });
        }

        std::optional<FileAddress> fileAddress(const QString &text) {
            const auto mark = text.indexOf("://"_L1);
            if (mark < 0 || !isScheme(QStringView(text).first(mark))) return std::nullopt;

            auto rest = QStringView(text).sliced(mark + 3);
            const auto pathEnd = std::ranges::find_if(rest, [](QChar c) { return c == u'?' || c == u'#'; });
            rest = rest.first(pathEnd - rest.begin());
            const auto pathStart = rest.indexOf(u'/');
            auto host = pathStart < 0 ? rest : rest.first(pathStart);
            host = host.sliced(host.lastIndexOf(u'@') + 1);
            return FileAddress{
                text.first(mark).toLower(),
                !host.isEmpty() && !host.startsWith(u':'),
                pathStart < 0 ? QString() : PercentDecodeLenient(rest.sliced(rest.lastIndexOf(u'/') + 1).toString()),
            };
        }

        quint32 crc32(const QByteArray &bytes) {
            quint32 rest = ~0u;
            for (const char byte : bytes) {
                rest ^= static_cast<quint8>(byte);
                for (int bit = 0; bit < 8; ++bit) rest = rest & 1 ? rest >> 1 ^ 0xEDB88320u : rest >> 1;
            }
            return ~rest;
        }
    }

    QString rule_set_url_format(const QString &entry) {
        const auto address = fileAddress(entry.trimmed());
        if (!address) return {};
        if (address->file.contains(".srs"_L1)) return u"binary"_s;
        return address->file.endsWith(".json"_L1, Qt::CaseInsensitive) ? u"source"_s : QString();
    }

    bool is_rule_set_url(const QString &entry) {
        const auto address = fileAddress(entry.trimmed());
        return address && (address->scheme == "http"_L1 || address->scheme == "https"_L1) && !rule_set_url_format(entry).isEmpty();
    }

    QString get_rule_set_name(const QString &entry) {
        const auto text = entry.trimmed();
        if (!is_rule_set_url(text)) return text;
        auto name = fileAddress(text)->file;
        name.replace(".srs"_L1, "-srs"_L1).replace(".json"_L1, "-json"_L1, Qt::CaseInsensitive);
        return u"%1-%2"_s.arg(name, QString::number(crc32(text.toUtf8()), 16).rightJustified(8, u'0'));
    }

    QString rule_set_list_url(const QString &name) {
        const auto key = name.toStdString();
        const auto found = std::ranges::lower_bound(ruleSetList, std::string_view(key), std::less<>(), [](const auto &list) { return list.first; });
        if (found == ruleSetList.end() || found->first != key) return {};
        return QString::fromUtf8(found->second.data(), static_cast<qsizetype>(found->second.size()));
    }

    bool IsKnownRuleSet(const QString &entry) {
        const auto text = entry.trimmed();
        if (is_rule_set_url(text)) return fileAddress(text)->host;
        return text == QLatin1StringView(adblockRuleSetTag) || text == Fenosa::Compat::kOldAdblockRuleSet || !rule_set_list_url(text).isEmpty();
    }
}
