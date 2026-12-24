// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Lookup.h"

#include "include/base/UserLog.h"
#include "include/configs/common/Protocols.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    thread_local BuildScope *BuildScope::current_ = nullptr;

    BuildScope::BuildScope(QSet<int> *involved)
        : outer_(current_), memory_(outer_ != nullptr ? outer_->memory_ : this),
          involved_(involved != nullptr || outer_ == nullptr ? involved : outer_->involved_) {
        current_ = this;
    }

    BuildScope::~BuildScope() { current_ = outer_; }

    ProfilePtr BuildScope::movedCopy(const ProfilePtr &profile, QSet<int> *mentionedLists) {
        if (!HasSingleServer(profile)) return nullptr;
        const auto &source = profile->endpoint;
        const auto target = ResolveEndpointSource(source);
        if (target.address.isEmpty()) {
            if (!target.problem.isEmpty() && mentionedLists != nullptr && !mentionedLists->contains(source.ipListId)) {
                mentionedLists->insert(source.ipListId);
                LogForUser(QObject::tr("%1 dials its own address: %2").arg(profile->outbound->titleWithType(), target.problem));
            }
            return nullptr;
        }
        auto copy = CloneProfileWithServer(profile, target.address, target.port);
        if (copy != nullptr) copy->id = profile->id;
        return copy;
    }

    ProfilePtr BuildScope::moved(const ProfilePtr &profile) {
        const auto known = profiles_.constFind(profile->id);
        // The profile may have been replaced in the meantime, then it is another object.
        if (known != profiles_.cend() && known->original == profile) return known->copy != nullptr ? known->copy : profile;
        const auto copy = movedCopy(profile, &mentionedLists_);
        profiles_.insert(profile->id, {profile, copy});
        return copy != nullptr ? copy : profile;
    }

    ProfilePtr FindProfile(int id) {
        const auto profile = dataManager->profilesRepo->GetProfile(id);
        if (profile == nullptr) return nullptr;
        auto *scope = BuildScope::current_;
        if (scope == nullptr) {
            const auto copy = BuildScope::movedCopy(profile, nullptr);
            return copy != nullptr ? copy : profile;
        }
        if (scope->involved_ != nullptr) scope->involved_->insert(id);
        return scope->memory_->moved(profile);
    }

    ProfilePtr OriginalOf(const ProfilePtr &profile) {
        const auto *scope = BuildScope::current_;
        if (scope == nullptr || profile == nullptr) return profile;
        const auto &known = scope->memory_->profiles_;
        const auto found = known.constFind(profile->id);
        return found != known.cend() && found->copy == profile ? found->original : profile;
    }

    bool HasSingleServer(const ProfilePtr &profile) {
        if (profile == nullptr || profile->outbound == nullptr) return false;
        if (Protocols::Is(profile->type, Protocols::Serverless)) return false;
        if (profile->outbound->traits().isProgram || profile->outbound->traits().isWholeXrayConfig) return false;
        // A Hysteria realm finds its server by itself, a SOCKS gateway is whatever the network has.
        if (const auto *hysteria = profile->Hysteria(); hysteria != nullptr && hysteria->RealmActive()) return false;
        if (const auto *socks = profile->Socks(); socks != nullptr && socks->use_gateway) return false;
        return true;
    }

    bool IsWholeConfig(const ProfilePtr &profile) {
        const auto *custom = profile->type == "custom"_L1 ? profile->Custom() : nullptr;
        return custom != nullptr && custom->type == Custom::CustomFullConfig;
    }

    bool IsWholeXrayConfig(const ProfilePtr &profile) {
        return profile->outbound != nullptr && profile->outbound->traits().isWholeXrayConfig;
    }

    bool RunsOnXray(const ProfilePtr &profile) {
        return profile->outbound != nullptr && (profile->outbound->traits().isOnXray || profile->outbound->traits().isWholeXrayConfig);
    }

    QString NameOf(const ProfilePtr &profile) {
        return profile->outbound != nullptr ? profile->outbound->shownName() : profile->name;
    }

    QList<int> HopsOf(int id) {
        const auto profile = FindProfile(id);
        if (profile == nullptr) return {};
        if (profile->type != "chain"_L1) return {id};
        const auto *chain = profile->Chain();
        return chain != nullptr ? QList<int>(chain->list.crbegin(), chain->list.crend()) : QList<int>();
    }

    ProfilePtr SelectorInChain(const ProfilePtr &profile) {
        const auto *chain = profile != nullptr ? profile->Chain() : nullptr;
        if (chain == nullptr) return nullptr;
        for (const int id: chain->list) {
            if (const auto hop = FindProfile(id); hop != nullptr && hop->type == "autoselector"_L1) return hop;
        }
        return nullptr;
    }

    ProfilePtr ExtraCoreOf(const ProfilePtr &profile) {
        const auto needsProgram = [](const ProfilePtr &one) {
            return one != nullptr && one->outbound != nullptr && one->outbound->traits().isProgram;
        };
        if (needsProgram(profile)) return profile;
        const auto *chain = profile->type == "chain"_L1 ? profile->Chain() : nullptr;
        if (chain == nullptr || chain->list.isEmpty()) return nullptr;
        const auto first = FindProfile(chain->list.first());
        return needsProgram(first) ? first : nullptr;
    }
} // namespace Configs::Building
