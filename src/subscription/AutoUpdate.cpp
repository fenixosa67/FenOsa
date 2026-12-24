// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/AutoUpdate.h"

#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/Group.h"

#include <algorithm>
#include <chrono>

namespace Subscription {
    AutoUpdatePlan ResolveAutoUpdate(const Configs::Group &group) {
        using Source = AutoUpdatePlan::Source;
        using std::chrono::hours, std::chrono::minutes;
        const auto every = [](std::chrono::seconds interval, Source source) { return AutoUpdatePlan{interval.count(), source}; };
        if (group.url.isEmpty() || group.archive || group.skip_auto_update) return {};

        // A smaller number means "off" for all subscriptions. It does not switch off what the group has of its own.
        constexpr int shortest = 5;
        const auto &settings = Configs::Settings();
        const auto &own = group.sub_options;
        const bool allOn = settings.sub_auto_update >= shortest;
        if (const int asked = group.sub_info.server_interval; asked > 0 && own.respect_server_interval.value_or(allOn && settings.sub_respect_server_interval)) {
            return every(hours(asked), Source::server);
        }
        if (own.update_interval > 0) return every(minutes(std::max(own.update_interval, shortest)), Source::group);
        if (allOn) return every(minutes(settings.sub_auto_update), Source::global);
        return {};
    }
}
