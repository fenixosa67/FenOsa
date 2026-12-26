// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QList>
#include <QObject>
#include <QString>

class QWidget;

// Everything the simple interface knows about the engine. The app implements it over Engine::host(); the preview tool
// implements it with made-up data, so every state can be drawn and tested without a network.
namespace Fenosa {
    struct Server {
        int id = -1;
        QString name; // without the leading flag
        QString flag; // emoji, may be empty
        // Milliseconds, or 0 untested, -1 no answer, -2 connects without a measurement, -3 this computer was offline.
        int latency = 0;
        QString speed;
        double downloadBps = 0;
        bool favorite = false;
    };

    // One word of the line under a server's name: "VLESS", "WS", "TLS", "JSON".
    struct ServerTag {
        enum class Kind { Protocol, Transport, Security, Format };
        Kind kind = Kind::Protocol;
        QString text;
    };

    struct UpdateSchedule {
        bool enabled = false;
        int minutes = 5;
        bool refreshOnStart = false;
        bool pingOnStart = false;
        bool pingAfterRefresh = false;
        bool removesUnavailable = false;
        bool importRules = false;
    };

    struct Subscription {
        int id = -1;
        QString name;
        bool remote = false; // The view does not need the subscription URL or host.
        int servers = 0;
        qint64 used = 0;
        qint64 total = 0;
        qint64 expires = 0;
        qint64 updated = 0;
        bool sendsDeviceId = false;
        bool updating = false;
        UpdateSchedule schedule;
    };

    enum class Link { Off, Connecting, On, Stopping };
    // How the connection reaches programs.
    enum class Mode { SystemProxy = 0, WholePc = 1, PortOnly = 2, Combined = 3 };
    constexpr bool usesProxy(Mode mode) { return mode == Mode::SystemProxy || mode == Mode::Combined; }
    constexpr bool usesTun(Mode mode) { return mode == Mode::WholePc || mode == Mode::Combined; }
    constexpr Mode connectionMode(bool tun, bool proxy) {
        return tun ? (proxy ? Mode::Combined : Mode::WholePc) : (proxy ? Mode::SystemProxy : Mode::PortOnly);
    }
    // Whether something answered through the running server. Starting the core alone proves nothing.
    enum class Proof { None, Checking, Answered, Silent };

    struct Status {
        Link link = Link::Off;
        Proof proof = Proof::None;
        Mode mode = Mode::WholePc;
        int serverId = -1;
        QString server;
        QString flag;
        QString subscription;
        int latency = 0;
        qint64 since = 0; // unix seconds
        QString error;
        QString port; // the local proxy address
        bool blocked = false; // the kill switch holds the traffic back
        bool restartNeeded = false;
        bool selectedOnly = false; // only the listed apps and sites use the server
    };

    struct Test {
        enum class Kind { None, Latency, Speed };
        Kind kind = Kind::None;
        int done = 0;
        int total = 0;
        QString target;
        QString live;
        bool stopping = false;
    };

    // Everything the "Проверки и обновления" dialog edits, in one snapshot so Save is one atomic change.
    struct CheckOptions {
        QString url;
        int timeoutMs = 5000;
        int parallel = 20;
        int speedMs = 5000;
        int updateMinutes = 5;
        bool autoUpdate = true;
        bool respectServerInterval = false;
    };

    struct Shield {
        bool killSwitch = false;
        QString killSwitchProblem;
        bool dnsGuard = false;
        bool randomPort = false;
        bool proxyPassword = false;
        bool lanOpen = false;
        bool blockAds = false;
        bool httpsOnly = true;
        bool checkCertificates = true;
        bool remoteControl = false;
        bool startWithSystem = false;
        bool desktopShortcut = false;
        bool desktopPossible = false; // Windows only
        bool resume = false;
        bool ipv6 = false;
        bool startHidden = false;
        bool animations = true;
        bool trayAvailable = true;
    };

    enum class ShieldItem {
        KillSwitch, DnsGuard, RandomPort, ProxyPassword, LanOpen, BlockAds, HttpsOnly, CheckCertificates, RemoteControl,
        StartWithSystem, Resume, Ipv6, StartHidden, Animations, DesktopShortcut,
    };

    enum class Tone { Neutral, Good, Bad };

    // Settings that need more room than a switch: each has a dialog of its own.
    enum class Section { Rules, Performance, LocalAccess, Codes, Backups, Diagnostics };

    class Backend : public QObject {
        Q_OBJECT

    public:
        using QObject::QObject;

        virtual QList<Subscription> subscriptions() const = 0;
        virtual int subscription() const = 0;
        virtual void showSubscription(int id) = 0;
        virtual void addSubscription(const QString &link = {}) = 0;
        virtual void pasteSubscription(const QString &link) { addSubscription(link); }
        virtual void refreshSubscription(int id) = 0;
        virtual void setUpdateSchedule(int, const UpdateSchedule &) {}
        virtual void renameSubscription(int id, const QString &name) = 0;
        virtual void setSendsDeviceId(int id, bool on) = 0;
        virtual void removeSubscription(int id) = 0;

        // The shown subscription's servers in its own order, favourites first.
        virtual QList<Server> servers() const = 0;
        virtual QList<Server> serversById(const QList<int> &ids) const = 0;
        // How this server is reached. Read for the visible rows only: it needs all settings of the server.
        virtual QList<ServerTag> serverTags(int) const { return {}; }
        virtual void setFavorite(int id, bool on) = 0;
        virtual void showServerConfig(int) {}

        virtual Status status() const = 0;
        // The server the power button would connect to; survives switching subscriptions.
        virtual int chosen() const = 0;
        virtual void choose(int id) = 0;
        virtual void connectTo(int id) = 0;
        virtual void disconnectNow() = 0;
        virtual void applyRestart() = 0;
        virtual void setMode(Mode mode) = 0;

        virtual Test test() const = 0;
        virtual void testLatency(const QList<int> &ids, bool connectFastest = false) = 0;
        virtual void testSpeed(int id) = 0;
        virtual void stopTest() = 0;

        virtual CheckOptions checkOptions() const = 0;
        virtual QString saveCheckOptions(const CheckOptions &options) = 0;
        virtual Shield shield() const = 0;
        virtual void setShield(ShieldItem item, bool on) = 0;

        virtual int scheme() const = 0; // 0 system, 1 light, 2 dark
        virtual void setScheme(int scheme) = 0;

        virtual QWidget *makeRoutes(bool viaVpn, QWidget *parent) = 0;
        virtual void openSection(Section section) = 0;
        virtual QString version() const = 0;

    signals:
        void subscriptionsChanged();
        // The list was replaced, or only these rows changed.
        void serversReset();
        void serversChanged(const QList<int> &ids);
        void statusChanged();
        void testChanged();
        void latencyPending(const QList<int> &ids);
        void latencySettled(const QList<int> &ids);
        void shieldChanged();
        void traffic(double down, double up);
        void notice(const QString &text, Fenosa::Tone tone);
    };

    inline Server splitFlag(Server server) {
        // An explicit flag, even after a provider tag, takes priority over inferred locations.
        const auto indicator = [](const QString &s, qsizetype at) {
            return at + 1 < s.size() && s[at].unicode() == 0xD83C && s[at + 1].unicode() >= 0xDDE6 && s[at + 1].unicode() <= 0xDDFF;
        };
        const QString name = server.name.trimmed();
        for (qsizetype at = 0; at + 3 < name.size(); ++at) {
            if (!indicator(name, at) || !indicator(name, at + 2)) continue;
            server.flag = name.mid(at, 4);
            QString rest = name.left(at) + name.mid(at + 4);
            qsizetype skip = 0;
            while (skip < rest.size() && !rest[skip].isLetterOrNumber() && rest[skip] != '(' && rest[skip] != '[' && !rest[skip].isSurrogate()) ++skip;
            rest.remove(0, skip);
            server.name = rest.isEmpty() ? name : rest.simplified();
            return server;
        }
        server.name = name;
        return server;
    }

    // A flag for a plain country name such as "Германия #2" or "Netherlands"; empty when none is recognised.
    QString flagFromName(const QString &name);
} // namespace Fenosa
