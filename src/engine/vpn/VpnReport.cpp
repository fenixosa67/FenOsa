// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/vpn/VpnReport.h"

#include "include/api/RPC.h"

namespace Engine {
    namespace {
        template<typename T>
        QString text(const T &field) {
            return QString::fromStdString(field.value());
        }

        VpnEndpointState stateIn(const libcore::VPNEndpointStatus &status) {
            return {
                .tag = text(status.tag),
                .state = text(status.state),
                .error = text(status.error),
                .connected = status.connected.value(),
                .authFailed = status.auth_failed.value(),
            };
        }

        VpnAuthField fieldIn(const libcore::VPNChallengeField &told) {
            VpnAuthField field{
                .submissionKey = text(told.submission_key),
                .name = text(told.name),
                .label = text(told.label),
                .kind = text(told.kind),
                .value = text(told.value),
            };
            if (field.label.isEmpty()) field.label = field.name;
            for (const auto &option : told.options) field.options.append({text(option.value), text(option.label)});
            return field;
        }

        VpnAuthChallenge challengeIn(const libcore::VPNChallenge &told, const QString &tag) {
            VpnAuthChallenge challenge{
                .endpointTag = text(told.endpoint_tag),
                .id = text(told.id),
                .kind = text(told.kind),
                .username = text(told.username),
                .message = text(told.message),
                .banner = text(told.banner),
                .error = text(told.error),
                .url = text(told.url),
                .echo = told.echo.value(),
                .deadline = told.deadline.value(),
            };
            if (challenge.endpointTag.isEmpty()) challenge.endpointTag = tag;
            for (const auto &field : told.fields) challenge.fields << fieldIn(field);
            return challenge;
        }
    }

    VpnReport AskForVpnReport() {
        VpnReport report;
        const auto answer = API::defaultClient->QueryVPNStatus(&report.isAnswered, {});
        if (!report.isAnswered) return report;
        for (const auto &status : answer.results) {
            report.endpoints << stateIn(status);
            if (status.challenge) report.challenges << challengeIn(*status.challenge, report.endpoints.last().tag);
        }
        return report;
    }
}
