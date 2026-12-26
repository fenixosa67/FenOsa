// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include "include/engine/tests/TestObserver.h"
#include "include/ui/fenosa/Backend.h"

#include <QMutex>
#include <QSet>

#include <atomic>

namespace Stats {
    struct TrafficSample;
}

namespace Fenosa {
    // What the pages show and do, over the running engine. Main thread; what TestObserver says about threads holds for its part.
    class EngineBackend final : public Backend, public Engine::TestObserver {
        Q_OBJECT

    public:
        // The window owns it, and its dialogs belong to the window.
        explicit EngineBackend(QWidget *window);

        QList<Subscription> subscriptions() const override;
        int subscription() const override;
        void showSubscription(int id) override;
        void addSubscription(const QString &link = {}) override;
        void pasteSubscription(const QString &link) override;
        void refreshSubscription(int id) override;
        void setUpdateSchedule(int id, const UpdateSchedule &schedule) override;
        void renameSubscription(int id, const QString &name) override;
        void setSendsDeviceId(int id, bool on) override;
        void removeSubscription(int id) override;

        QList<Server> servers() const override;
        QList<Server> serversById(const QList<int> &ids) const override;
        QList<ServerTag> serverTags(int id) const override;
        void setFavorite(int id, bool on) override;
        void showServerConfig(int id) override;

        Status status() const override;
        int chosen() const override;
        void choose(int id) override;
        void connectTo(int id) override;
        void disconnectNow() override;
        void applyRestart() override;
        void setMode(Mode mode) override;

        Test test() const override { return m_test; }
        void testLatency(const QList<int> &ids, bool connectFastest = false) override;
        void testSpeed(int id) override;
        void stopTest() override;

        CheckOptions checkOptions() const override;
        QString saveCheckOptions(const CheckOptions &options) override;
        Shield shield() const override;
        void setShield(ShieldItem item, bool on) override;

        int scheme() const override;
        void setScheme(int scheme) override;

        QWidget *makeRoutes(bool viaVpn, QWidget *parent) override;
        void openSection(Section section) override;
        QString version() const override;

        void say(const QString &text) { emit notice(text, Tone::Neutral); }
        void addSubscription(const QString &link, const QString &name, bool pasted = false);
        // Everything about subscriptions and servers is read again.
        void reset();

        void testPassStarted(Engine::TestKind kind, int total, const QList<int> &latencyIds) override;
        void testAnswered() override;
        void testEnded() override;
        void speedSampled(const libcore::SpeedTestResult &result) override;
        void testedProfilesChanged(const QList<int> &ids) override;

    private:
        // False: the mode needs rights that were not given, so nothing should start.
        bool prepareMode();
        void wire();
        void pump();
        void onStarted(quint64 serial, int id, Engine::StartOutcome outcome, const QString &error);
        void onState();
        void onModes();
        void onTraffic(const Stats::TrafficSample &sample);
        void probe();
        void forgetResults(int id);
        bool applyMode(Mode mode, bool reconnect);
        void syncProxyPassword(Mode mode);
        void storeMode(Mode mode);
        void queueTestUpdate();
        void flushTest();
        void finishTest(Test::Kind kind, const QList<int> &ids, const QSet<int> &fresh);
        static QString explain(Engine::StartOutcome outcome, const QString &error);

        QWidget *m_window;
        int m_chosen = -1;

        // The last click wins: a request waits here while the engine is busy with another one.
        int m_wanted = -1;
        int m_target = -1;
        quint64 m_serial = 0;
        bool m_retryQueued = false;
        bool m_stopAsked = false;
        bool m_wasOn = false;
        int m_onId = -1;
        QString m_error;

        qint64 m_since = 0;
        Proof m_proof = Proof::None;
        int m_latency = 0;
        quint64 m_probe = 0;
        int m_probeTries = 0;
        int m_setupWaits = 0;

        Mode m_mode = Mode::WholePc;
        bool m_applyingMode = false;
        bool m_seenTun = false;
        bool m_seenProxy = false;

        Test m_test;
        int m_fastestGroup = -1;
        QSet<int> m_updating;
        QMutex m_liveLock;
        Test m_live;
        std::atomic<bool> m_flushQueued = false;
        mutable int m_autoRun = -1; // -1: not asked yet, the scheduler is slow to answer
    };
} // namespace Fenosa
