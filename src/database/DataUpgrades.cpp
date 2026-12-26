// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/DataUpgrades.h"

#include "include/database/DatabaseManager.h"
#include "include/database/MarkersRepo.h"

#include <QHostAddress>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        struct Upgrade {
            const char *marker;
            bool (*run)(DatabaseManager &data); // false: try again at the next start
        };

        // Shipped defaults changed; a value the user chose is another one and stays.
        template<typename Value>
        bool replaceValue(DatabaseManager &data, Value &value, const Value &from, const Value &to) {
            if (value == from) {
                value = to;
                data.settingsRepo->Save();
            }
            return true;
        }

        // The private networks of IPv6 bypass the tunnel like those of IPv4. An emptied list means that nothing does.
        bool addPrivateRanges(DatabaseManager &data) {
            auto &ranges = data.settingsRepo->vpn_private_ranges;
            if (ranges.isEmpty()) return true;
            const auto before = ranges.size();
            for (const auto &range : {u"fc00::/7"_s, u"fe80::/10"_s, u"ff00::/8"_s}) {
                const auto present = [subnet = QHostAddress::parseSubnet(range)](const QString &other) {
                    return QHostAddress::parseSubnet(other) == subnet; // however it is written
                };
                if (std::none_of(ranges.cbegin(), ranges.cend(), present)) ranges << range;
            }
            if (ranges.size() != before) data.settingsRepo->Save();
            return true;
        }

        constexpr Upgrade Upgrades[] = {
            {Markers::TunPrivateRangesIPv6, addPrivateRanges},
            {Markers::SimpleDownload5mb,
             [](DatabaseManager &data) {
                 return replaceValue(data, data.settingsRepo->simple_dl_url, u"http://cachefly.cachefly.net/1mb.test"_s,
                                     u"http://cachefly.cachefly.net/5mb.test"_s);
             }},
            {Markers::UrlTestTimeout5s,
             [](DatabaseManager &data) {
                 auto &timeout = data.settingsRepo->url_test_timeout_ms;
                 // 0 leaves the choice to the core, which also waits 5 seconds.
                 return timeout <= 0 || timeout >= 5000 || replaceValue(data, timeout, int(timeout), 5000);
             }},
            // A negative number of minutes is a switched off update.
            {Markers::AutoUpdate5Minutes,
             [](DatabaseManager &data) { return replaceValue(data, data.settingsRepo->sub_auto_update, -30, 5); }},
            {Markers::TestParallel20,
             [](DatabaseManager &data) { return replaceValue(data, data.settingsRepo->test_concurrent, 10, 20); }},
        };
    }

    void UpgradeData(DatabaseManager &data) {
        for (const auto &[marker, run] : Upgrades) {
            if (!data.markersRepo->IsMarked(marker) && run(data)) data.markersRepo->Mark(marker);
        }
    }
}
