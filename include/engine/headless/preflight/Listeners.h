// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/SettingsValues.h"
#include "include/engine/headless/preflight/ApiPlan.h"
#include "include/engine/headless/preflight/Report.h"

#include <QHostAddress>
#include <QList>
#include <QString>

namespace Headless::Preflight {
    // A port that FenOsa or its core will want.
    struct Listener {
        enum class Program {
            FenOsa, // for our API
            Core,   // for everything else, once a profile runs, and with rights of its own
        };

        QString name;
        QHostAddress address;
        int port = 0; // as it is in the settings, so maybe none at all
        bool isUdp = false;
        Program program = Program::Core;
        QString change; // how to give it another port, as a part of a sentence

        // "127.0.0.1:12080", "*:15533/udp"
        [[nodiscard]] QString where() const;
        // Not both can have what they want.
        [[nodiscard]] bool collidesWith(const Listener &other) const;
    };

    bool meetsAddress(const QHostAddress &one, const QHostAddress &other);

    // All of them, in the order of the report. Also says what there is no port for, and what is wrong before any port is tried.
    class ListenerList {
    public:
        ListenerList(const Configs::SettingsValues &settings, Report &report) : m_settings(settings), m_report(report) {}

        QList<Listener> collect(const ApiPlan &api);

    private:
        void addApi(const ApiPlan &api);
        void addMixedProxy();
        void addDnsServer();
        void addClashApi();
        void addSingBoxApi();

        const Configs::SettingsValues &m_settings;
        Report &m_report;
        QList<Listener> m_listeners;
    };
} // namespace Headless::Preflight
