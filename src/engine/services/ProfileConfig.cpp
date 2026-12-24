// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/ProfileService.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/Protocols.h"
#include "include/configs/common/utils.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/ThreadCheck.h"
#include "include/validation/Validation.h"

#include <utility>

using namespace Qt::StringLiterals;

namespace Engine::ProfileService {
    namespace {
        using Configs::Protocols::Is;

        std::shared_ptr<Configs::Profile> usableProfile(int id) {
            const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
            return profile != nullptr && profile->outbound != nullptr ? profile : nullptr;
        }

        // Types without links answer with something that is none.
        QString shareLink(Configs::Server &outbound) {
            const auto link = outbound.link();
            return link.contains("://"_L1) ? link : QString();
        }

        // What must not come from outside, such as a program to run, cannot be edited from there either. Asked of a copy, since the
        // question removes what it finds.
        QString foreignReason(const Configs::Profile &profile) {
            if (Is(profile.type, Configs::Protocols::RunsProgram)) return u"Extra Core profiles run programs, so the API does not edit them"_s;
            const auto copy = Configs::ProfilesRepo::NewProfile(profile.type);
            copy->outbound->readSaved(profile.outbound->saved());
            Validation::Issues found;
            copy->outbound->dropForeign(found);
            if (found.isEmpty()) return {};
            const auto &field = found.first().field;
            return field.isEmpty() ? u"It sets something that the API may not set"_s
                                   : u"It sets %1, which the API may not set"_s.arg(field);
        }

        ServiceError invalid(const QString &summary, const QStringList &reasons = {}) {
            return {422, u"invalid_profile"_s, (QStringList{summary} + reasons).join(u'\n')};
        }

        // Lines for the client: what is wrong, and what is only odd.
        struct Findings {
            QStringList errors;
            QStringList warnings;

            void add(const Validation::Issues &issues) {
                for (const auto &issue : issues) {
                    const auto line = issue.field.isEmpty() ? issue.message : u"%1: %2"_s.arg(issue.field, issue.message);
                    (issue.severity == Validation::Severity::Error ? errors : warnings) << line;
                }
            }
        };

        bool parse(Configs::Server &outbound, const QString &type, const ConfigInput &input) {
            if (!input.link) return outbound.readSaved(input.outbound.value_or(QJsonObject()));
            const auto link = input.link->trimmed();
            // As in an import: other links go through QUrl, which reads some addresses differently from the core.
            const bool isPlain = Is(type, Configs::Protocols::DnsTunnel);
            return outbound.readLink(Configs::Wire::LinkIn(isPlain ? link : Configs::StrictLinkAuthority(Configs::EscapeUserInfoAts(link))));
        }

        // The rules of a chain. How the hops go together is up to the build.
        QStringList hopProblems(int profileId, const Configs::chain &chain) {
            QStringList problems;
            bool hasSelector = false;
            for (qsizetype i = 0; i < chain.list.size(); ++i) {
                const int id = chain.list.at(i);
                const auto complain = [&](const QString &what) {
                    problems << u"list: Hop %1 (profile %2) %3"_s.arg(QString::number(i + 1), QString::number(id), what);
                };
                const auto hop = usableProfile(id);
                if (hop == nullptr) {
                    complain(u"does not exist"_s);
                } else if (id == profileId || hop->type == "chain"_L1) {
                    complain(u"is a chain, which cannot be a hop"_s);
                } else if (hop->type == "autoselector"_L1) {
                    if (hasSelector) complain(u"is a second auto selector; a chain can hold only one"_s);
                    hasSelector = true;
                }
            }
            return problems;
        }

        QStringList foreignLines(const Validation::Issues &stripped, const QString &type) {
            QStringList lines;
            for (const auto &issue : stripped) lines << u"%1: the API may not set it"_s.arg(issue.field.isEmpty() ? type : issue.field);
            lines.removeDuplicates();
            return lines;
        }
    }

    std::optional<ProfileConfig> ReadConfig(int profileId) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto profile = usableProfile(profileId);
        if (profile == nullptr) return std::nullopt;
        auto &outbound = *profile->outbound;
        return ProfileConfig{.type = profile->type,
                             .name = outbound.name,
                             .outbound = outbound.saved(),
                             .link = shareLink(outbound),
                             .notEditable = foreignReason(*profile)};
    }

    std::optional<ServiceError> CheckConfigEdit(int profileId) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto profile = usableProfile(profileId);
        if (profile == nullptr) return ServiceError{404, u"not_found"_s, u"Unknown profile %1"_s.arg(profileId)};
        if (const auto reason = foreignReason(*profile); !reason.isEmpty()) return ServiceError{403, u"not_editable"_s, reason};
        return std::nullopt;
    }

    std::optional<ServiceError> ApplyConfig(int profileId, const ConfigInput &input, ConfigApplied *applied) {
        ENGINE_CHECK_MAIN_THREAD();
        if (auto refusal = CheckConfigEdit(profileId)) return refusal;
        const auto profile = usableProfile(profileId);
        const auto type = profile->type;
        if (input.link && shareLink(*profile->outbound).isEmpty()) {
            return invalid(u"%1 profiles have no share link; send the outbound instead"_s.arg(type));
        }

        // The window and running jobs look at the profile meanwhile, so it gets a new outbound only when that is ready.
        const auto draft = Configs::ProfilesRepo::NewProfile(type);
        const auto outbound = draft->outbound;
        if (outbound == nullptr || outbound->invalid) return ServiceError{500, u"internal"_s, u"FenOsa cannot parse %1 profiles"_s.arg(type)};
        Findings findings;
        bool isParsed = false;
        {
            Configs::ParseDiag::Scope notes;
            isParsed = parse(*outbound, type, input);
            findings.add(notes.take());
        }
        if (!isParsed) {
            const auto summary = input.link ? u"The link is not a %1 link"_s : u"The outbound is not a valid %1 outbound"_s;
            return invalid(summary.arg(type), findings.errors);
        }
        if (!findings.errors.isEmpty()) return invalid(u"The profile could not be parsed"_s, findings.errors);
        if (input.link && outbound->name.isEmpty()) outbound->name = profile->outbound->name; // few links have one

        Validation::Issues stripped;
        outbound->dropForeign(stripped);
        if (!stripped.isEmpty()) return invalid(u"The profile sets what the API may not set"_s, foreignLines(stripped, type));

        Validation::Issues issues;
        outbound->check(issues);
        findings.add(issues);
        if (const auto *chain = draft->Chain()) findings.errors << hopProblems(profileId, *chain);
        if (!findings.errors.isEmpty()) return invalid(u"The profile is not valid"_s, findings.errors);

        outbound->profile_id = profile->id;
        profile->outbound = outbound;
        profile->name = outbound->name;
        if (auto refusal = Save({profile})) return refusal;
        if (applied != nullptr) applied->warnings = findings.warnings;
        return std::nullopt;
    }
}
