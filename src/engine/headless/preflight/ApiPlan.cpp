// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/ApiPlan.h"

#include "include/api/remote/Protocol.hpp"
#include "include/engine/headless/preflight/Paths.h"

#include <QDir>
#include <QFileInfo>

namespace Headless::Preflight {
    ApiPlan::ApiPlan(const Configs::SettingsValues &settings, const RemoteApi::Overlay &overlay, const QString &configFolder)
        : m_on(settings.remote_api_enable), m_keyText(settings.remote_api_key),
          m_keyFileFromCommandLine(overlay.keyFileSource == RemoteApi::ConfigSource::Flags) {
        const int savedPort = settings.remote_api_port;
        const bool isPort = savedPort > 0 && savedPort <= 0xffff;
        m_port = {QHostAddress(settings.remote_api_lan ? QHostAddress::Any : QHostAddress::LocalHost), isPort ? quint16(savedPort) : RemoteApi::kDefaultPort};

        // Without a window there would be no other way in.
        if (!m_on && overlay.headless) {
            m_on = true;
            m_port = {QHostAddress(QHostAddress::LocalHost), RemoteApi::kDefaultPort};
            m_source = RemoteApi::ConfigSource::Default;
            m_keyPlace = KeyPlace::OwnFile;
            m_keyFile = QDir(configFolder).absoluteFilePath(QStringLiteral("api.key"));
        }
        if (overlay.enabled == false) {
            m_on = false;
            m_source = overlay.listenSource;
            return;
        }
        if (overlay.port) {
            m_port = {overlay.address.isNull() ? QHostAddress(QHostAddress::LocalHost) : overlay.address, *overlay.port};
            m_source = overlay.listenSource;
        }
        if (!overlay.keyFile.isEmpty()) {
            m_keyPlace = KeyPlace::NamedFile;
            m_keyFile = overlay.keyFile;
        }
    }

    QString ApiPlan::source() const {
        switch (m_source) {
            case RemoteApi::ConfigSource::Settings:
                return QStringLiteral("from the settings");
            case RemoteApi::ConfigSource::Flags:
                return QStringLiteral("from --api-listen");
            case RemoteApi::ConfigSource::Environment:
                return QStringLiteral("from FENOSA_API_LISTEN");
            case RemoteApi::ConfigSource::Default:
                break;
        }
        return QStringLiteral("the headless default");
    }

    Finding ApiPlan::judgeKey() const {
        switch (m_keyPlace) {
            case KeyPlace::NamedFile:
                return judgeNamedKeyFile();
            case KeyPlace::OwnFile:
                return judgeOwnKeyFile();
            case KeyPlace::Settings:
                break;
        }
        return judgeKeyInSettings();
    }

    Finding ApiPlan::judgeKeyInSettings() const {
        if (!RemoteApi::KeyFromText(m_keyText).isEmpty()) return {Verdict::Ok, QStringLiteral("API key: from the settings (remote_api_key)"), {}};
        return {Verdict::Warning,
                QStringLiteral("API key: remote_api_key in the settings is missing or invalid, so the FenOsa API will not listen (key_invalid)"),
                {QStringLiteral("pass --api-key-file FILE (create one with: fenosactl keygen -o FILE)")}};
    }

    // A start does not go on without a key that somebody has asked for.
    Finding ApiPlan::judgeNamedKeyFile() const {
        const auto name = m_keyFileFromCommandLine ? QStringLiteral("--api-key-file") : QStringLiteral("FENOSA_API_KEY_FILE");
        const auto subject = QStringLiteral("API key: %1 (%2)").arg(shown(m_keyFile), name);
        const auto error = RemoteApi::LoadKeyFile(m_keyFile, false).error;
        if (error.isEmpty()) return {Verdict::Ok, subject, {}};
        return {Verdict::Failure, subject + QStringLiteral(" is not usable: ") + error + QStringLiteral("; FenOsa --headless exits 78"),
                {QStringLiteral("create one with: fenosactl keygen -o ") + forCommand(m_keyFile)}};
    }

    Finding ApiPlan::judgeOwnKeyFile() const {
        const auto subject = QStringLiteral("API key: ") + shown(m_keyFile);
        const QFileInfo info(m_keyFile);
        if (!info.exists() && !info.isSymLink()) return {Verdict::Info, subject + QStringLiteral(" is created on the first start"), {}};
        if (info.isFile() && info.size() == 0) {
            return {Verdict::Info, subject + QStringLiteral(" is empty; the next start writes a new key into it"), {}};
        }
        const auto error = RemoteApi::LoadKeyFile(m_keyFile, false).error;
        if (error.isEmpty()) return {Verdict::Ok, subject, {}};
        return {Verdict::Warning, subject + QStringLiteral(" is not usable (") + error + QStringLiteral("), so the FenOsa API may not listen"),
                {QStringLiteral("delete it to have a new key created at the next start, or write one with: fenosactl keygen -o ") + forCommand(m_keyFile)}};
    }
} // namespace Headless::Preflight
