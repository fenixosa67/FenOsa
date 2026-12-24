// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/Predecessor.h"

#include "include/engine/headless/RestartMode.h"
#include "include/sys/ServiceManager.hpp"

#include <utility>

namespace Headless {
    namespace {
        constexpr char terminalVariable[] = "FENOSA_RESTART_TTY";
        // In every process that was started in place: "reload" or "1".
        constexpr char predecessorVariable[] = "FENOSA_RESTART_EXECED";

        QByteArray assignment(const char *name, const char *value) {
            return QByteArray(name) + '=' + value;
        }
    } // namespace

    QList<QByteArray> LastWords::variables() const {
        QList<QByteArray> all{assignment(predecessorVariable, reloading ? "reload" : "1")};
        if (hadTerminal) all << assignment(terminalVariable, "1");
        if (keepsRestarting) all << assignment(kRestartedInPlace, "exec");
        return all;
    }

    Predecessor::Predecessor(const QProcessEnvironment &env)
        : m_exists(!env.value(QLatin1String(predecessorVariable)).isEmpty()),
          m_hadTerminal(env.value(QLatin1String(terminalVariable)) == QLatin1String("1")),
          m_reloading(env.value(QLatin1String(predecessorVariable)) == QLatin1String("reload") && Sys::ServiceManager::NotifyEnabled()) {
        for (const char *name : {kRestartedInPlace, terminalVariable, predecessorVariable}) qunsetenv(name);
    }

    bool Predecessor::takeReload() {
        return std::exchange(m_reloading, false);
    }

    Predecessor::~Predecessor() {
        // As ServiceLink::giveUpReload().
        if (!takeReload()) return;
        Sys::ServiceManager::NotifyReady(QStringLiteral("Stopping"));
        Sys::ServiceManager::NotifyStopping(QStringLiteral("Stopping"));
    }
} // namespace Headless
