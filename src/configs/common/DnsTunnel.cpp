// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/DnsTunnel.h"

#include <QSet>

#include "include/configs/common/xrayStreamSetting.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Adds up the tunnels, as they start one after another. This is the time after which the program gives up on the core.
        class TunnelStart {
        public:
            void add(const std::shared_ptr<Profile> &profile, int depth) {
                if (profile == nullptr || profile->outbound == nullptr || depth > 8) return;
                if (profile->id >= 0) {
                    if (known.contains(profile->id)) return;
                    known.insert(profile->id);
                }
                sum += ownTime(*profile);
                if (const auto *chain = profile->Chain()) {
                    for (const int id : chain->list) add(dataManager->profilesRepo->GetProfile(id), depth + 1);
                }
            }

            [[nodiscard]] int milliseconds() const { return sum; }

        private:
            static int ownTime(const Profile &profile) {
                if (profile.type == "masterdns"_L1) return 90000;
                return 30000 * (profile.type == "dnstt"_L1 ? 1 : XrayXdnsOutboundCount(profile));
            }

            QSet<int> known;
            int sum = 0;
        };
    }

    int DnsTunnelStartupAllowanceMs(const std::shared_ptr<Profile> &profile) {
        if (profile == nullptr || dataManager == nullptr) return 0;
        TunnelStart start;
        start.add(profile, 0);
        if (const auto group = dataManager->groupsRepo->GetGroup(profile->gid)) {
            for (const int id : {group->front_proxy_id, group->landing_proxy_id}) {
                if (id >= 0) start.add(dataManager->profilesRepo->GetProfile(id), 1);
            }
        }
        return start.milliseconds();
    }

    namespace Checks {
        QString DnsTunnelDomain(const QString &text) {
            const auto domain = text.trimmed();
            if (domain.isEmpty()) return ValidationText::tr("Enter the tunnel domain, for example t.example.com.");
            if (const auto problem = Validation::Host(domain); !problem.isEmpty()) return problem;
            const auto name = domain.endsWith(u'.') ? domain.chopped(1) : domain;
            const bool isDelegated = name.contains(u'.') && !name.startsWith(u'[') && !Validation::Ip(name).isEmpty();
            return isDelegated ? QString() : ValidationText::tr("Use the domain name delegated to the tunnel server, for example t.example.com.");
        }
    }
}
