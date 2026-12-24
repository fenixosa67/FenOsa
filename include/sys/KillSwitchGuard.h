// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTimer>

namespace Sys {
    // Why a guard is of no use. The remote API shows the codes; the first five are those of core/internal/guard/guard.go.
    struct GuardFailure {
        static constexpr QLatin1StringView kPrivilege{"privilege"};
        static constexpr QLatin1StringView kUnsupported{"unsupported"};
        static constexpr QLatin1StringView kConfig{"config"};
        static constexpr QLatin1StringView kTampered{"tampered"};
        static constexpr QLatin1StringView kInternal{"internal"};
        static constexpr QLatin1StringView kCrash{"crash"};
        static constexpr QLatin1StringView kTimeout{"timeout"};
        static constexpr QLatin1StringView kOverridden{"overridden"};

        QString code;
        QString message;

        // As long as nobody changes something, the next guard would fail in the same way.
        [[nodiscard]] bool lasting() const;
        bool operator==(const GuardFailure &) const = default;
    };

    // What a guard lets through.
    struct GuardRules {
        QByteArray json;
        QStringList extraCores; // Windows, where the firewall knows programs by their files

        // From the settings of this moment. apiPort: where the remote API listens, 0 for nowhere.
        static GuardRules fromSettings(quint16 apiPort);
        [[nodiscard]] bool permit(const QString &corePath) const;
        // The path in the form that the rules use; empty for none.
        static QString nativePath(const QString &path);
    };

    // One run of `FenOsaCore --guard`, the process that has the firewall rules. They last as long as its input stays open: when that
    // ends, with close() or with FenOsa, the guard takes them away and leaves. It deletes itself afterwards.
    class KillSwitchGuard : public QObject {
        Q_OBJECT

    public:
        // succeeds: an armed guard blocks until this one is ready.
        KillSwitchGuard(GuardRules rules, bool succeeds, QObject *parent);

        [[nodiscard]] const GuardRules &rules() const { return m_rules; }
        // The line that it gets on its input.
        [[nodiscard]] const QByteArray &order() const { return m_order; }

        // Can fail at once, that is before it returns.
        void start();
        void close();
        // For the end of the program: closes them all and waits.
        static void closeAndWait(const QList<KillSwitchGuard *> &guards);

    signals:
        void ready();
        // Once at most, and never after close(). The guard is closed by then.
        void failed(const Sys::GuardFailure &failure);

    private:
        [[nodiscard]] bool isRunning() const { return m_process.state() != QProcess::NotRunning; }
        // Its end is no failure from here on.
        void expectEnd();
        void stopHard();
        void obey(const QString &line);
        void readOutput();
        void readErrors();
        void onSilence();
        void onProcessError(QProcess::ProcessError error);
        void onFinished(int exitCode, QProcess::ExitStatus status);

        GuardRules m_rules;
        QByteArray m_order;
        QProcess m_process;
        QTimer m_patience; // runs until the guard is ready
        QByteArray m_errorText; // the last line, as long as it has no end
        bool m_isReady = false;
        bool m_isClosing = false;
    };
}
