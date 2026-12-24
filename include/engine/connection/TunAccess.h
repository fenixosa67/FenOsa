// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/RuntimeOptions.h"

#include <QDeadlineTimer>
#include <QString>

namespace Engine {
    // Whether Tun can be had here: who else holds it, and what the core lacks for it. Reasons are for the user; empty when
    // there is none. Main thread.
    class TunAccess {
    public:
        explicit TunAccess(const RuntimeOptions &options) : m_options(options) {}

        // Another program has a Tun on this computer. Looking for it takes a while, so the answer is kept for some seconds.
        // ownRuns: a profile of ours runs, and its DNS port is taken by itself.
        QString heldByAnother(bool ownRuns);
        void forgetAnswer() { m_answerIsGood = {}; }

        bool isPrivileged() const;
        // The core has been asked, and it cannot. canGainRights: do not count what administrator rights may give it.
        static QString WhyCoreCannot(bool canGainRights);

        // Headless on Linux, for a start with Tun: logs once which Tun settings can cut off clients of the HTTP API.
        static void WarnAboutApiClients();

    private:
        QString lookForAnother(const QString &cidr, int dnsPort) const;

        RuntimeOptions m_options;
        QString m_answer;
        QString m_question; // the settings that m_answer is for
        QDeadlineTimer m_answerIsGood;
    };
}
