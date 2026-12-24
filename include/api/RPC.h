// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#ifndef Q_MOC_RUN
#include <core/gen/libcore.pb.h>
#endif

#include <QByteArray>
#include <QMap>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

class QLocalSocket;

namespace API {
    class CoreChannel;

    // What the core says it may do. The optionals are empty where it cannot tell.
    struct PrivilegeInfo {
        bool privileged = false;        // administrator or root; Linux: or the rights for Tun
        std::optional<bool> tunDevice;  // Linux: /dev/net/tun can be opened
        std::optional<bool> netAdmin;   // Linux: CAP_NET_ADMIN
        std::optional<bool> killSwitch; // administrator or root, on Linux with CAP_NET_ADMIN too
        QString detail;                 // the first thing that is missing, in English
        qint64 corePid = 0;             // of the core that answers: with an elevated one on Windows not the one that was started
    };

    // The methods of the core, see core/gen/libcore.proto.
    //
    // All of them wait for the answer, so they are not for the main thread, and all can be called from any other.
    // rpcOK: whether the core has answered; if not, the log tells why. A QString that is returned is the error the core
    // answered with, and "IPC error" where it did not answer (empty for Start and Stop). coreError: why the core refused, if
    // it did. timeoutMs 0: the usual one.
    class Client {
    public:
        Client();
        ~Client();

        void Reconnect(QLocalSocket *socket);
        // Not before the core's connection is accepted here, which is after the core says that it is connected.
        [[nodiscard]] bool IsConnected() const;

        QString Start(bool *rpcOK, const libcore::LoadConfigReq &request);
        QString Stop(bool *rpcOK, int timeoutMs = 0);
        QString CheckConfig(bool *rpcOK, const QString &config, bool isXray = false) const;
        bool IsPrivileged(bool *rpcOK, int timeoutMs = 0) const;
        PrivilegeInfo Privileges(bool *rpcOK, int timeoutMs = 0) const;

        // ---- Of the running configuration
        libcore::QueryStatsResp QueryStats();
        // closedAfter: closed_seq of the answer before, for the connections closed since; 0: all closed ones it remembers.
        [[nodiscard]] libcore::QueryConnectionsResp QueryConnections(quint64 closedAfter = 0) const;
        // Skips those that are gone already; closedCount: how many were not.
        QString CloseConnections(bool *rpcOK, const QStringList &ids, int *closedCount = nullptr) const;
        QString UpdateRuleSets(bool *rpcOK, int *updatedCount = nullptr) const;
        [[nodiscard]] libcore::QueryAutoSelectorsResponse QueryAutoSelectors(bool *rpcOK) const;
        // For all endpoints without tags.
        [[nodiscard]] libcore::VPNStatusResponse QueryVPNStatus(bool *rpcOK, const QStringList &endpointTags, int timeoutMs = 0) const;
        // OpenConnect takes formValues, by submission_key; OpenVPN the others.
        QString SubmitVPNChallenge(bool *rpcOK, const QString &endpointTag, const QString &challengeId, const QString &username,
                                   const QString &password, const QString &secret, const QMap<QString, QString> &formValues = {}) const;
        QString CancelVPNChallenge(bool *rpcOK, const QString &endpointTag, const QString &challengeId) const;

        // ---- Tests of servers. The Query ones give what a test has found so far.
        libcore::TestResp Test(bool *rpcOK, const libcore::TestReq &request, QString *coreError = nullptr, int timeoutMs = 0);
        libcore::QueryURLTestResponse QueryURLTest(bool *rpcOK);
        libcore::IPTestResp IPTest(bool *rpcOK, const libcore::IPTestRequest &request, QString *coreError = nullptr, int timeoutMs = 0);
        libcore::QueryIPTestResponse QueryIPTest(bool *rpcOK);
        libcore::SpeedTestResponse SpeedTest(bool *rpcOK, const libcore::SpeedTestRequest &request, QString *coreError = nullptr, int timeoutMs = 0);
        libcore::QuerySpeedTestResponse QueryCurrentSpeedTests(bool *rpcOK);
        void StopTests(bool *rpcOK);

        // ---- Tools
        [[nodiscard]] libcore::ListProcessesResponse ListProcesses(bool *rpcOK) const;
        // With an empty name when there is no default route.
        [[nodiscard]] libcore::GetDefaultInterfaceResponse GetDefaultInterface(bool *rpcOK) const;
        libcore::GenQuicSignatureResponse GenQuicSignature(bool *rpcOK, const QString &domain);
        libcore::WarpRegisterResponse WarpRegister(bool *rpcOK, const QString &tunnelType, const QString &proxy, const QStringList &apiHosts,
                                                   bool tlsFragment, bool tlsRecordFragment, const QString &tlsFragmentFallbackDelay);

    private:
        struct Call;

        std::optional<QByteArray> send(const Call &call, const std::string &request) const;
        // Empty when there is no answer that can be read.
        template<typename Reply, typename Request>
        std::optional<Reply> ask(const Call &call, const Request &request) const;
        QString askForError(const Call &call, const auto &request, const QString &withoutAnswer) const;

        std::unique_ptr<CoreChannel> m_channel;
    };

    inline Client *defaultClient;
}
