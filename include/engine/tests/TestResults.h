// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/ProfilesRepo.h"
#include "include/engine/FrontEnd.h"
#include "include/engine/tests/TestObserver.h"
#include "include/engine/tests/TestTypes.h"

#include <QMutex>
#include <QSet>

namespace Engine::Measuring {
    class TestSession;

    // An aborted test says nothing about its profile.
    bool IsAborted(const QString &error);

    // New results of one profile: decided on a test thread, set on the main one.
    struct ResultUpdate {
        std::shared_ptr<Configs::Profile> profile;
        std::function<void(Configs::Profile &)> set;
        bool conclusive = true; // false: known only to have failed for a reason of this computer; no hook is called
    };
    using ResultUpdates = QList<ResultUpdate>;

    // Sets and saves them later, and nobody may wait for that on a pool thread: the main thread waits for the pool at the end.
    void PostResults(const ObserverRef &view, ResultUpdates updates, Configs::ProfileColumns columns, const ResultHook &onResult = {});

    // A profile's answer comes twice, from a poll and in the final reply. The first one to take it sets the result.
    class TakenAnswers {
    public:
        bool take(const std::string &outbound); // false: it is taken already

    private:
        QMutex mutex;
        QSet<QByteArray> outbounds;
    };

    // The errors of the profiles in one box, for the log. A missing geo file fails each of those that need it, and one
    // download is enough.
    class BoxErrors {
    public:
        explicit BoxErrors(const TestSession &session) : session(session) {}

        // %1 in the text: the profile, %2: the error.
        // True: the server has not even been asked. A geo file for its rules is missing and is being downloaded now.
        bool report(const QString &text, const Configs::Profile &profile, const QString &error);

    private:
        const TestSession &session;
        QMutex mutex;
        QSet<QString> geoFiles;
    };

    // For a final answer; null, with a line in the log, when there is no such profile.
    std::shared_ptr<Configs::Profile> ProfileOfAnswer(int id);

    // The whole box failed. %1 in the text: the error. `profile`: -1 when it cannot be put down to one.
    void ReportFailedBox(const TestSession &session, const QString &text, const QString &coreError, int profile);
}
