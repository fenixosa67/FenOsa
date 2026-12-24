// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/autoselector/MemberRanking.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/configs/AutoSelectorPlan.h"
#include "include/engine/EngineText.h"
#include "include/engine/tests/TestRunner.h"

#include <QMutex>
#include <QSet>
#include <QWaitCondition>

#include <optional>

namespace Engine {
    namespace {
        // What the tests have found so far. Shared with them, as a late result may come after the ranking has ended.
        class MemberSweep {
        public:
            struct Interim {
                qsizetype working = 0;
                QSet<int> measured;
            };

            MemberSweep(int workingBefore, int enough) : workingBefore(workingBefore), enough(enough) {}

            void add(int member, bool works) {
                const QMutexLocker locker(&mutex);
                measured << member;
                if (works) working << member;
                else working.remove(member);
                // Not for every result: the thread would then be awake to look in the middle of a batch, and rank with less.
                if (hasEnough()) changed.wakeAll();
            }

            void finish() {
                const QMutexLocker locker(&mutex);
                finished = true;
                changed.wakeAll();
            }

            // Nothing when the tests have ended before enough members worked.
            std::optional<Interim> waitForEnough() {
                const QMutexLocker locker(&mutex);
                while (!finished && !hasEnough()) changed.wait(&mutex);
                if (finished) return std::nullopt;
                return Interim{workingBefore + working.size(), measured};
            }

            void waitForEnd() {
                const QMutexLocker locker(&mutex);
                while (!finished) changed.wait(&mutex);
            }

        private:
            [[nodiscard]] bool hasEnough() const { return enough > 0 && workingBefore + working.size() >= enough; }

            QMutex mutex;
            QWaitCondition changed;
            QSet<int> measured;
            QSet<int> working;
            const int workingBefore;
            const int enough; // 0: never, only the end counts
            bool finished = false;
        };

        void beginEarly(const MemberRanking &ranking, qsizetype asked, const MemberSweep::Interim &found) {
            // The working ones come first. The core itself tries the others, and must not trust what they were before.
            QList<int> untrusted;
            for (const int id : ranking.stale) {
                if (!found.measured.contains(id)) untrusted << id;
            }
            Configs::RerankAutoSelectorPool(ranking.selector, untrusted);
            const auto left = std::max<qsizetype>(0, asked - found.measured.size());
            LogForUser(EngineText::tr("[Auto selector] %1 working profiles found; starting now while the remaining %2 are "
                                         "still being measured.").arg(found.working).arg(left));
            runOnUiThread(ranking.startEarly);
        }
    }

    bool RankMembers(TestRunner &tests, const MemberRanking &ranking) {
        const auto &selector = ranking.selector;
        if (selector == nullptr || selector->type != "autoselector") return false;

        int workingBefore = 0;
        const auto unmeasured = Configs::AutoSelectorUnmeasuredCandidates(selector, ranking.stale, &workingBefore);
        if (unmeasured.isEmpty()) {
            const auto ranked = Configs::RerankAutoSelectorPool(selector);
            LogForUser(EngineText::tr("[Auto selector] Reusing existing test results; ranked %1 profiles.").arg(ranked.size()));
            return false;
        }

        LogForUser(EngineText::tr("[Auto selector] Measuring %1 not-yet-tested profiles...").arg(unmeasured.size()));
        const int enough = ranking.startEarly ? Configs::AutoSelectorStartQuorum(selector) : 0;
        const auto sweep = std::make_shared<MemberSweep>(workingBefore, enough);
        const auto onResult = [sweep, selector](const std::shared_ptr<Configs::Profile> &member) {
            sweep->add(member->id, Configs::AutoSelectorMemberWorks(selector, member));
        };
        // When other tests are running this one is refused, and that ends the sweep too.
        tests.runUrlTests(unmeasured, [sweep] { sweep->finish(); }, ranking.interactive, onResult);

        if (const auto found = sweep->waitForEnough()) {
            beginEarly(ranking, unmeasured.size(), *found);
            sweep->waitForEnd();
            return true;
        }
        const auto ranked = Configs::RerankAutoSelectorPool(selector);
        LogForUser(EngineText::tr("[Auto selector] Ranked %1 profiles.").arg(ranked.size()));
        return false;
    }
}
