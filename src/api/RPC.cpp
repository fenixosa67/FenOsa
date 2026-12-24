// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/RPC.h"

#include "include/api/CoreChannel.h"
#include "include/base/UserLog.h"

#include <algorithm>
#include <chrono>
#include <exception>

namespace API {
    namespace {
        const QString noAnswer = QStringLiteral("IPC error");

        QString text(const std::optional<std::string> &field) {
            return QString::fromStdString(field.value_or(std::string()));
        }

        std::vector<std::string> listOf(const QStringList &values) {
            std::vector<std::string> list;
            list.reserve(values.size());
            for (const auto &value : values) list.push_back(value.toStdString());
            return list;
        }

        // The log line for an answer that is none.
        QString troubleWith(const char *method, const CoreChannel::Answer &answer) {
            QString reason;
            switch (answer.outcome) {
                case CoreChannel::Outcome::Answered:
                    reason = QStringLiteral("the answer cannot be read");
                    break;
                case CoreChannel::Outcome::Refused:
                    reason = QString::fromUtf8(answer.data);
                    break;
                case CoreChannel::Outcome::NotConnected:
                    reason = QStringLiteral("the core is not connected");
                    break;
                case CoreChannel::Outcome::Lost:
                    reason = QStringLiteral("the connection to the core was lost");
                    break;
                case CoreChannel::Outcome::TimedOut:
                    reason = QStringLiteral("the core did not answer in time");
                    break;
            }
            return QStringLiteral("[Core] %1 failed: %2").arg(QLatin1String(method), reason);
        }
    }

    struct Client::Call {
        const char *method;
        bool *isAnswered = nullptr;
        int timeoutMs = 0;
        QString *refusal = nullptr;
        bool isQuiet = false;
    };

    Client::Client() : m_channel(std::make_unique<CoreChannel>()) {
    }

    Client::~Client() = default;

    void Client::Reconnect(QLocalSocket *socket) {
        m_channel->use(socket);
    }

    bool Client::IsConnected() const {
        return m_channel->isConnected();
    }

    std::optional<QByteArray> Client::send(const Call &call, const std::string &request) const {
        constexpr int usualTimeoutMs = 30000;
        const std::chrono::milliseconds timeout(call.timeoutMs > 0 ? call.timeoutMs : usualTimeoutMs);
        auto answer = m_channel->ask(call.method, QByteArray::fromStdString(request), timeout);
        const bool isAnswered = answer.outcome == CoreChannel::Outcome::Answered;
        if (call.isAnswered != nullptr) *call.isAnswered = isAnswered;
        if (isAnswered) return std::move(answer.data);
        if (!call.isQuiet || answer.outcome == CoreChannel::Outcome::Refused) LogForUser(troubleWith(call.method, answer));
        if (call.refusal != nullptr && !answer.data.isEmpty()) *call.refusal = QString::fromUtf8(answer.data);
        return std::nullopt;
    }

    template<typename Reply, typename Request>
    std::optional<Reply> Client::ask(const Call &call, const Request &request) const {
        const auto data = send(call, spb::pb::serialize<std::string>(request));
        if (!data) return std::nullopt;
        try {
            return spb::pb::deserialize<Reply>(*data);
        } catch (const std::exception &) {
            // That of another version, say.
            if (call.isAnswered != nullptr) *call.isAnswered = false;
            LogForUser(troubleWith(call.method, {CoreChannel::Outcome::Answered, {}}));
            return std::nullopt;
        }
    }

    QString Client::askForError(const Call &call, const auto &request, const QString &withoutAnswer) const {
        const auto reply = ask<libcore::ErrorResp>(call, request);
        return reply ? text(reply->error) : withoutAnswer;
    }

    QString Client::Start(bool *rpcOK, const libcore::LoadConfigReq &request) {
        return askForError({"Start", rpcOK}, request, {});
    }

    QString Client::Stop(bool *rpcOK, int timeoutMs) {
        return askForError({"Stop", rpcOK, timeoutMs}, libcore::EmptyReq(), {});
    }

    QString Client::CheckConfig(bool *rpcOK, const QString &config, bool isXray) const {
        libcore::LoadConfigReq request;
        if (isXray) {
            request.need_xray = true;
            request.xray_config = config.toStdString();
        } else {
            request.core_config = config.toStdString();
        }
        return askForError({"CheckConfig", rpcOK}, request, noAnswer);
    }

    bool Client::IsPrivileged(bool *rpcOK, int timeoutMs) const {
        return Privileges(rpcOK, timeoutMs).privileged;
    }

    PrivilegeInfo Client::Privileges(bool *rpcOK, int timeoutMs) const {
        const auto reply = ask<libcore::IsPrivilegedResponse>({"IsPrivileged", rpcOK, timeoutMs}, libcore::EmptyReq());
        if (!reply) return {};
        return {
            .privileged = reply->has_privilege.value_or(false),
            .tunDevice = reply->tun_device,
            .netAdmin = reply->net_admin,
            .killSwitch = reply->kill_switch_privilege,
            .detail = text(reply->detail),
            .corePid = reply->core_pid.value_or(0),
        };
    }

    // ---- Of the running configuration

    libcore::QueryStatsResp Client::QueryStats() {
        // Every second, so it neither waits long nor complains.
        constexpr int timeoutMs = 500;
        return ask<libcore::QueryStatsResp>({.method = "QueryStats", .timeoutMs = timeoutMs, .isQuiet = true}, libcore::EmptyReq()).value_or(libcore::QueryStatsResp());
    }

    libcore::QueryConnectionsResp Client::QueryConnections(quint64 closedAfter) const {
        libcore::QueryConnectionsReq request;
        request.closed_after = closedAfter;
        return ask<libcore::QueryConnectionsResp>({"QueryConnections"}, request).value_or(libcore::QueryConnectionsResp());
    }

    QString Client::CloseConnections(bool *rpcOK, const QStringList &ids, int *closedCount) const {
        libcore::CloseConnectionsRequest request;
        request.ids = listOf(ids);
        const auto reply = ask<libcore::CloseConnectionsResponse>({"CloseConnections", rpcOK}, request);
        if (closedCount != nullptr) *closedCount = reply ? reply->closed.value_or(0) : 0;
        return reply ? text(reply->error) : noAnswer;
    }

    QString Client::UpdateRuleSets(bool *rpcOK, int *updatedCount) const {
        // The core gives itself 60 seconds for it, see rulesets.go.
        constexpr int timeoutMs = 75000;
        const auto reply = ask<libcore::UpdateRuleSetsResponse>({"UpdateRuleSets", rpcOK, timeoutMs}, libcore::EmptyReq());
        if (updatedCount != nullptr) *updatedCount = reply ? reply->updated.value_or(0) : 0;
        return reply ? text(reply->error) : noAnswer;
    }

    libcore::QueryAutoSelectorsResponse Client::QueryAutoSelectors(bool *rpcOK) const {
        return ask<libcore::QueryAutoSelectorsResponse>({"QueryAutoSelectors", rpcOK}, libcore::EmptyReq()).value_or(libcore::QueryAutoSelectorsResponse());
    }

    libcore::VPNStatusResponse Client::QueryVPNStatus(bool *rpcOK, const QStringList &endpointTags, int timeoutMs) const {
        libcore::VPNStatusRequest request;
        request.endpoint_tags = listOf(endpointTags);
        request.timeout_ms = timeoutMs;
        return ask<libcore::VPNStatusResponse>({"QueryVPNStatus", rpcOK}, request).value_or(libcore::VPNStatusResponse());
    }

    QString Client::SubmitVPNChallenge(bool *rpcOK, const QString &endpointTag, const QString &challengeId, const QString &username,
                                       const QString &password, const QString &secret, const QMap<QString, QString> &formValues) const {
        libcore::SubmitVPNChallengeRequest request;
        request.endpoint_tag = endpointTag.toStdString();
        request.challenge_id = challengeId.toStdString();
        request.username = username.toStdString();
        request.password = password.toStdString();
        request.secret = secret.toStdString();
        for (const auto &[key, value] : formValues.asKeyValueRange()) request.form_values[key.toStdString()] = value.toStdString();
        return askForError({"SubmitVPNChallenge", rpcOK}, request, noAnswer);
    }

    QString Client::CancelVPNChallenge(bool *rpcOK, const QString &endpointTag, const QString &challengeId) const {
        libcore::SubmitVPNChallengeRequest request;
        request.endpoint_tag = endpointTag.toStdString();
        request.challenge_id = challengeId.toStdString();
        return askForError({"CancelVPNChallenge", rpcOK}, request, noAnswer);
    }

    // ---- Tests of servers

    libcore::TestResp Client::Test(bool *rpcOK, const libcore::TestReq &request, QString *coreError, int timeoutMs) {
        return ask<libcore::TestResp>({"Test", rpcOK, timeoutMs, coreError}, request).value_or(libcore::TestResp());
    }

    libcore::QueryURLTestResponse Client::QueryURLTest(bool *rpcOK) {
        return ask<libcore::QueryURLTestResponse>({"QueryURLTest", rpcOK}, libcore::EmptyReq()).value_or(libcore::QueryURLTestResponse());
    }

    libcore::IPTestResp Client::IPTest(bool *rpcOK, const libcore::IPTestRequest &request, QString *coreError, int timeoutMs) {
        return ask<libcore::IPTestResp>({"IPTest", rpcOK, timeoutMs, coreError}, request).value_or(libcore::IPTestResp());
    }

    libcore::QueryIPTestResponse Client::QueryIPTest(bool *rpcOK) {
        return ask<libcore::QueryIPTestResponse>({"QueryIPTest", rpcOK}, libcore::EmptyReq()).value_or(libcore::QueryIPTestResponse());
    }

    libcore::SpeedTestResponse Client::SpeedTest(bool *rpcOK, const libcore::SpeedTestRequest &request, QString *coreError, int timeoutMs) {
        return ask<libcore::SpeedTestResponse>({"SpeedTest", rpcOK, timeoutMs, coreError}, request).value_or(libcore::SpeedTestResponse());
    }

    libcore::QuerySpeedTestResponse Client::QueryCurrentSpeedTests(bool *rpcOK) {
        return ask<libcore::QuerySpeedTestResponse>({"QuerySpeedTest", rpcOK}, libcore::EmptyReq()).value_or(libcore::QuerySpeedTestResponse());
    }

    void Client::StopTests(bool *rpcOK) {
        send({"StopTest", rpcOK}, {});
    }

    // ---- Tools

    libcore::ListProcessesResponse Client::ListProcesses(bool *rpcOK) const {
        return ask<libcore::ListProcessesResponse>({"ListProcesses", rpcOK}, libcore::EmptyReq()).value_or(libcore::ListProcessesResponse());
    }

    libcore::GetDefaultInterfaceResponse Client::GetDefaultInterface(bool *rpcOK) const {
        return ask<libcore::GetDefaultInterfaceResponse>({"GetDefaultInterface", rpcOK}, libcore::EmptyReq()).value_or(libcore::GetDefaultInterfaceResponse());
    }

    libcore::GenQuicSignatureResponse Client::GenQuicSignature(bool *rpcOK, const QString &domain) {
        libcore::GenQuicSignatureRequest request;
        request.domain = domain.toStdString();
        return ask<libcore::GenQuicSignatureResponse>({"GenQuicSignature", rpcOK}, request).value_or(libcore::GenQuicSignatureResponse());
    }

    libcore::WarpRegisterResponse Client::WarpRegister(bool *rpcOK, const QString &tunnelType, const QString &proxy, const QStringList &apiHosts,
                                                       bool tlsFragment, bool tlsRecordFragment, const QString &tlsFragmentFallbackDelay) {
        libcore::WarpRegisterRequest request;
        request.tunnel_type = tunnelType.toStdString();
        request.proxy = proxy.toStdString();
        request.api_hosts = listOf(apiHosts);
        request.tls_fragment = tlsFragment;
        request.tls_record_fragment = tlsRecordFragment;
        request.tls_fragment_fallback_delay = tlsFragmentFallbackDelay.toStdString();
        // The core tries one host after the other, and two of its own when it is given none, see warp.go.
        constexpr int perHostMs = 25000;
        const int hosts = static_cast<int>(std::max<qsizetype>(apiHosts.size(), 2));
        return ask<libcore::WarpRegisterResponse>({"WarpRegister", rpcOK, 30000 + hosts * perHostMs}, request).value_or(libcore::WarpRegisterResponse());
    }
}
