// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Checks.h"
#include "include/engine/headless/preflight/Listeners.h"

#include <QTcpServer>
#include <QUdpSocket>

#include <algorithm>

namespace Headless::Preflight {
    namespace {
        // What came of taking a port for a moment.
        struct Attempt {
            bool worked = false;
            QAbstractSocket::SocketError error = QAbstractSocket::UnknownSocketError;
            QString reason;
        };

        Attempt tryToListen(const Listener &listener) {
            if (listener.isUdp) {
                QUdpSocket socket;
                const bool worked = socket.bind(listener.address, quint16(listener.port), QAbstractSocket::DontShareAddress);
                return {worked, socket.error(), socket.errorString()};
            }
            QTcpServer server;
            const bool worked = server.listen(listener.address, quint16(listener.port));
            return {worked, server.serverError(), server.errorString()};
        }

        // One port against everything that is known about its owner.
        class PortReview {
        public:
            PortReview(const Listener &listener, const Owner &owner)
                : m_listener(listener), m_owner(owner), m_isApi(listener.program == Listener::Program::FenOsa),
                  m_subject(QStringLiteral("port %1 (%2): ").arg(listener.where(), listener.name)),
                  m_fixes{QStringLiteral("stop the program that holds it, or ") + listener.change} {}

            [[nodiscard]] Finding judge() const {
                const auto attempt = tryToListen(m_listener);
                if (attempt.worked) return {Verdict::Ok, m_subject + QStringLiteral("free"), {}};
                switch (attempt.error) {
                    case QAbstractSocket::AddressInUseError:
                        return judgeInUse();
                    case QAbstractSocket::SocketAccessError:
                        return judgeForbidden();
                    case QAbstractSocket::SocketAddressNotAvailableError:
                        return judgeWithoutAddress();
                    default:
                        return {Verdict::Warning, m_subject + QStringLiteral("cannot be probed: ") + attempt.reason, {}};
                }
            }

        private:
            // Fine when it is the FenOsa of this folder, which a new start would replace. Without its status one can only guess.
            [[nodiscard]] Finding judgeInUse() const {
                const auto inUse = m_subject + QStringLiteral("in use");
                const auto owner = QStringLiteral("by PID %1 (%2)").arg(QString::number(m_owner.pid), m_owner.who);
                if (m_owner.hasStatus) {
                    if (isHeldByOwner()) return {Verdict::Ok, inUse + QLatin1Char(' ') + owner, {}};
                    return {Verdict::Failure, inUse + QStringLiteral(" by another program") + whyNotOwner(), m_fixes};
                }
                if (m_owner.pid > 0) return {Verdict::Warning, inUse + QStringLiteral(", perhaps ") + owner, m_fixes};
                return {Verdict::Failure, inUse + QStringLiteral(" by another program"), m_fixes};
            }

            [[nodiscard]] bool isHeldByOwner() const {
                if (!m_isApi) return m_owner.usesPorts;
                if (!m_owner.hasApi()) return false;
                RemoteApi::Overlay itsApi;
                QString error;
                if (!RemoteApi::ParseListen(m_owner.apiListen, &itsApi, &error)) return false;
                return itsApi.port && *itsApi.port == m_listener.port && meetsAddress(itsApi.address, m_listener.address);
            }

            [[nodiscard]] QString whyNotOwner() const {
                const auto owner = QStringLiteral("; the headless FenOsa of this data dir (PID %1)").arg(m_owner.pid);
                if (!m_isApi) return owner + QStringLiteral(" runs no profile now");
                const auto error = m_owner.apiError.isEmpty() ? QString() : QStringLiteral(": ") + m_owner.apiError;
                if (m_owner.hasApi()) return owner + QStringLiteral(" has its API on ") + m_owner.apiListen + error;
                if (m_owner.apiState == QLatin1String("off")) return owner + QStringLiteral(" has its API off") + error;
                return owner + QStringLiteral(" has its API not listening (") + m_owner.apiState + QLatin1Char(')') + error;
            }

            [[nodiscard]] Finding judgeForbidden() const {
                if (m_isApi) {
                    return {Verdict::Failure, m_subject + QStringLiteral("this user may not listen on it (ports below 1024 need root or CAP_NET_BIND_SERVICE)"),
                            m_fixes};
                }
                return {Verdict::Warning,
                        m_subject + QStringLiteral("this user may not listen on it; the core can only as root or with CAP_NET_BIND_SERVICE"), m_fixes};
            }

            [[nodiscard]] Finding judgeWithoutAddress() const {
                if (m_isApi && ApiPort{m_listener.address, quint16(m_listener.port)}.canDisappear()) {
                    return {Verdict::Warning,
                            m_subject + QStringLiteral("the address is not on this computer now; FenOsa --headless waits up to 30 s for it at start"), {}};
                }
                return {Verdict::Failure, m_subject + QStringLiteral("the address is not on this computer"), m_fixes};
            }

            const Listener &m_listener;
            const Owner &m_owner;
            bool m_isApi;
            QString m_subject;
            QStringList m_fixes;
        };

        // index: of the listener to judge. The ones before it had the first choice.
        Finding judgePort(const QList<Listener> &listeners, qsizetype index, const Owner &owner) {
            const auto &listener = listeners.at(index);
            if (listener.port < 1 || listener.port > 0xffff) {
                return {Verdict::Failure, QStringLiteral("port %1 (%2): not a usable port number").arg(QString::number(listener.port), listener.name),
                        {listener.change}};
            }
            const auto end = listeners.begin() + index;
            const auto rival = std::find_if(listeners.begin(), end, [&](const Listener &other) { return listener.collidesWith(other); });
            if (rival != end) {
                return {Verdict::Failure, QStringLiteral("port %1 (%2): also set for %3").arg(listener.where(), listener.name, rival->name),
                        {QStringLiteral("give each its own port")}};
            }
            return PortReview(listener, owner).judge();
        }
    } // namespace

    void checkPorts(Survey &survey) {
        const ApiPlan api(survey.settings, survey.subject.api, survey.subject.folder.config);
        if (api.isOn()) survey.report.add(api.judgeKey());
        const auto listeners = ListenerList(survey.settings, survey.report).collect(api);
        for (qsizetype index = 0; index < listeners.size(); ++index) survey.report.add(judgePort(listeners, index, survey.owner));
    }
} // namespace Headless::Preflight
