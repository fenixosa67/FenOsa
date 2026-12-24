// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineText.h"
#include "include/engine/tests/CorePoll.h"
#include "include/engine/tests/TestResults.h"
#include "include/engine/tests/TestSession.h"
#include "include/engine/tests/TestTarget.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Engine::Measuring {
    // Has the core test all profiles of one box. The core answers when it is done with the last of them; the finished ones are
    // asked for meanwhile, so that they show up at once. Owned by shared pointers: the last poll may outlive the test.
    template <typename Answer>
    class BoxTest : public std::enable_shared_from_this<BoxTest<Answer>> {
    public:
        virtual ~BoxTest() = default;
        Q_DISABLE_COPY_MOVE(BoxTest)

        // Returns when the core is done.
        void run() {
            if (session->stopping()) {
                LogForUser(EngineText::tr("Profile test aborted"));
                return;
            }
            bool ok = false;
            QString coreError;
            std::vector<Answer> answers;
            {
                constexpr int pollMs = 200;
                const CorePoll poll(pollMs, [self = this->shared_from_this(), ticket = session->ticket()] { self->showFinished(ticket); });
                answers = askForAll(&ok, &coreError);
            }
            if (ok) takeRest(answers);
            else ReportFailedBox(*session, failedText(), coreError, target.onlyProfile);
        }

    protected:
        BoxTest(std::shared_ptr<TestSession> session, TestTarget target, Configs::ProfileColumn column, ResultHook onResult = {})
            : session(std::move(session)), target(std::move(target)), column(column), onResult(std::move(onResult)) {}

        virtual std::vector<Answer> askForAll(bool *ok, QString *coreError) = 0;
        // Since the last call.
        virtual std::vector<Answer> askForFinished(bool *ok) = 0;
        [[nodiscard]] virtual QString failedText() const = 0;

        // Whether what a poll brings is already the last word.
        [[nodiscard]] virtual bool settledByPoll(const Answer &) const { return true; }
        virtual ResultUpdate judge(const std::shared_ptr<Configs::Profile> &profile, const Answer &answer) = 0;

        const std::shared_ptr<TestSession> session;
        const TestTarget target;
        BoxErrors errors{*session};

    private:
        static QString errorOf(const Answer &answer) { return QString::fromStdString(answer.error.value()); }

        void showFinished(TestSession::Ticket ticket) {
            if (ticket != session->ticket()) return;
            bool ok = false;
            const auto answers = askForFinished(&ok);
            if (!ok || answers.empty()) return;
            // Asked again: this may have sat in the core while its batch ended, and the next one uses the same names.
            session->take(ticket, [&] {
                ResultUpdates updates;
                for (const auto &answer : answers) {
                    if (auto update = takePolled(answer)) updates << *std::move(update);
                }
                if (updates.isEmpty()) return;
                PostResults(session->view(), std::move(updates), column, onResult);
            });
        }

        std::optional<ResultUpdate> takePolled(const Answer &answer) {
            const auto error = errorOf(answer);
            // Even if it is of another box of the batch: the core gives it to one poll only.
            session->view()->testAnswered();
            if (IsAborted(error) || !settledByPoll(answer)) return std::nullopt;
            // A box without names cannot tell whether this is its own answer.
            if (target.profiles.isEmpty()) return std::nullopt;
            const auto &outbound = answer.outbound_tag.value();
            const auto profile = Configs::dataManager->profilesRepo->GetProfile(target.profileOf(outbound));
            if (profile == nullptr || !taken.take(outbound)) return std::nullopt;
            return judge(profile, answer);
        }

        void takeRest(const std::vector<Answer> &answers) {
            ResultUpdates updates;
            for (const auto &answer : answers) {
                if (auto update = takeLast(answer)) updates << *std::move(update);
            }
            PostResults(session->view(), std::move(updates), column, onResult);
        }

        std::optional<ResultUpdate> takeLast(const Answer &answer) {
            const auto &outbound = answer.outbound_tag.value();
            const auto profile = ProfileOfAnswer(target.profileOf(outbound));
            if (profile == nullptr || IsAborted(errorOf(answer)) || !taken.take(outbound)) return std::nullopt;
            return judge(profile, answer);
        }

        const Configs::ProfileColumn column;
        const ResultHook onResult;
        TakenAnswers taken;
    };
}
