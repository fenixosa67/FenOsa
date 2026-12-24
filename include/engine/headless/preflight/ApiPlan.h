// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Overlay.hpp"
#include "include/database/SettingsValues.h"
#include "include/engine/headless/ApiPort.h"
#include "include/engine/headless/preflight/Report.h"

#include <QString>

namespace Headless::Preflight {
    // How a start would set up our API. RemoteApi::EffectiveConfig() decides the same, but for the settings of the running
    // program, and a check has none.
    class ApiPlan {
    public:
        ApiPlan(const Configs::SettingsValues &settings, const RemoteApi::Overlay &overlay, const QString &configFolder);

        [[nodiscard]] bool isOn() const { return m_on; }
        [[nodiscard]] const ApiPort &port() const { return m_port; }
        // "from the settings", "from --api-listen" …
        [[nodiscard]] QString source() const;

        // About its key; only while it is on.
        [[nodiscard]] Finding judgeKey() const;

    private:
        enum class KeyPlace { Settings, NamedFile, OwnFile };

        [[nodiscard]] Finding judgeKeyInSettings() const;
        [[nodiscard]] Finding judgeNamedKeyFile() const;
        [[nodiscard]] Finding judgeOwnKeyFile() const;

        bool m_on;
        ApiPort m_port;
        RemoteApi::ConfigSource m_source = RemoteApi::ConfigSource::Settings;
        KeyPlace m_keyPlace = KeyPlace::Settings;
        QString m_keyText; // in the settings
        QString m_keyFile;
        bool m_keyFileFromCommandLine;
    };
} // namespace Headless::Preflight
