// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/EndpointSharing.h"

#include "include/base/Json.h"
#include "include/configs/ConfigBuild.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/OutboundFactory.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/validation/ValidationText.h"

#include <algorithm>
#include <limits>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        // Tells whether two profiles are the same server.
        QString identityOf(const Profile &profile) {
            return profile.type + '|'_L1 + QJsonObject2QString(profile.outbound->identity(), true);
        }

        // Whether it is an error only because the secrets were taken out.
        bool isMissingSecret(const QString &type, const Validation::Issue &issue) {
            static const QHash<QString, QStringList> secrets{
                {u"openvpn"_s, {u"static_key"_s, u"tls.certificate"_s, u"tls.client_certificate"_s}},
                {u"openconnect"_s, {u"tls.client_certificate"_s, u"tls.mca_certificate"_s}},
                {u"ikev2"_s, {u"pre_shared_key"_s, u"username"_s, u"password"_s, u"client_key"_s, u"eap_tls.client_key"_s}},
            };
            // This field is named both for a missing key and for a value of its own that is wrong.
            if (type == "openvpn"_L1 && issue.field == "tls.control_wrap.type"_L1)
                return Validation::OneOf(issue.value, {u"tls_auth"_s, u"tls_crypt"_s, u"tls_crypt_v2"_s}).isEmpty();
            return secrets.value(type).contains(issue.field);
        }

        // Reads the settings; what is wrong with them comes back.
        Validation::Issues readShared(Profile &profile, const QJsonObject &config) {
            Validation::Issues issues;
            {
                ParseDiag::Scope scope;
                const bool readable = profile.outbound->readSaved(config);
                issues = scope.take();
                if (!readable) {
                    if (!Validation::HasError(issues)) issues << Validation::Issue{.severity = Validation::Severity::Error, .message = ValidationText::tr("Could not be parsed.")};
                    return issues;
                }
            }
            profile.outbound->dropForeign(issues);
            Validation::Issues own;
            profile.outbound->check(own);
            for (auto &issue : own) {
                if (issue.severity != Validation::Severity::Error || !isMissingSecret(profile.type, issue)) continue;
                issue.severity = Validation::Severity::Warning;
                issue.message = ValidationText::tr("%1 Shared endpoints arrive without their keys and passwords.").arg(issue.message);
            }
            return issues + own;
        }
    }

    bool EndpointAdoption::isImagined(int id) const {
        return mode == SharedEndpoints::Count && id > std::numeric_limits<int>::max() - added;
    }

    int EndpointAdoption::existingOrNew(const std::shared_ptr<Profile> &profile) {
        const auto identity = identityOf(*profile);
        auto &repo = *dataManager->profilesRepo;
        for (const int id : repo.GetProfileIdsByType(profile->type)) {
            const auto known = repo.GetProfile(id);
            if (known && known->outbound && identityOf(*known) == identity) return id;
        }
        if (mode == SharedEndpoints::Count) {
            if (!imagined.contains(identity)) imagined[identity] = std::numeric_limits<int>::max() - added++;
            return imagined[identity];
        }
        if (!repo.AddProfile(profile)) {
            notes << u"could not create endpoint profile \"%1\""_s.arg(profile->outbound->shownName());
            return -1;
        }
        ++added;
        notes << u"created endpoint profile %1"_s.arg(profile->outbound->titleWithType());
        return profile->id;
    }

    // `hops` only for a whole endpoint: a chain refers to its hops by number, so elsewhere it is refused like other foreign types.
    std::optional<int> EndpointAdoption::profileFor(const QJsonObject &config, const Hops *hops) {
        const auto type = config["type"_L1].toString();
        if (const auto refusal = RefusedForeignType(type); !refusal.isEmpty() && !(hops && type == "chain"_L1)) {
            notes << refusal;
            return std::nullopt;
        }
        const auto profile = ProfilesRepo::NewProfile(type);
        if (!profile || !profile->outbound || profile->outbound->invalid) {
            notes << u"shared endpoint uses unknown protocol \"%1\", dropped"_s.arg(type);
            return std::nullopt;
        }
        const auto issues = readShared(*profile, config);
        for (const auto &issue : issues) {
            const auto text = issue.severity == Validation::Severity::Error ? ValidationText::tr("The shared endpoint %1 was not imported: %2")
                                                                            : ValidationText::tr("The shared endpoint %1 was imported with a warning: %2");
            const auto what = issue.field.isEmpty() ? issue.message : ValidationText::tr("%1: %2").arg(issue.field, issue.message);
            notes << text.arg(profile->outbound->titleWithType(), what);
        }
        if (Validation::HasError(issues)) return std::nullopt;
        if (const auto chain = profile->Chain()) {
            for (int &hop : chain->list) {
                if (!hops->contains(hop)) return std::nullopt;
                hop = hops->value(hop);
            }
        }
        const int id = existingOrNew(profile);
        return id < 0 ? std::nullopt : std::optional(id);
    }

    void EndpointAdoption::take(int shared, int local, bool innerHops, const Hops &hops) {
        if (isImagined(local) || ids.contains(local)) return;
        if (!CanBeAuxEndpoint(dataManager->profilesRepo->GetProfile(local))) {
            notes << u"endpoint profile id %1 not usable here, dropped"_s.arg(shared);
            return;
        }
        ids << local;
        if (innerHops) withInnerHops << local;
        localIds[shared] = local;
        localIds.insert(hops);
    }

    void EndpointAdoption::adopt(const QJsonObject &entry) {
        const auto id = entry["id"_L1];
        if (!id.isDouble()) return;
        Hops hops;
        for (const auto &item : entry["hops"_L1].toArray()) {
            const auto hop = item.toObject();
            const auto local = hop["id"_L1].isDouble() ? profileFor(hop["config"_L1].toObject(), nullptr) : std::nullopt;
            if (!local) {
                notes << u"a shared endpoint chain has an unusable hop, dropped"_s;
                return;
            }
            hops[hop["id"_L1].toInt()] = *local;
        }
        if (const auto local = profileFor(entry["config"_L1].toObject(), &hops)) take(id.toInt(), *local, entry["inner_hops"_L1].toBool(), hops);
    }

    void EndpointAdoption::run(const QJsonArray &endpoints) {
        for (const auto &endpoint : endpoints) {
            // A number is a profile of this computer: the profile was saved here and not shared.
            if (endpoint.isDouble()) {
                if (const int id = endpoint.toInt(-1); id >= 0) take(id, id, false, {});
            } else if (mode != SharedEndpoints::Skip) {
                adopt(endpoint.toObject());
            }
        }
    }
}
