// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/ApiOptions.h"

#include "include/engine/headless/CommandLine.h"
#include "include/engine/headless/Words.h"

#include <QRegularExpression>

namespace Headless {
    namespace {
        using Reader = QString (*)(const CommandLine &, RemoteApi::Overlay &);

        RemoteApi::ConfigSource sourceOf(const CommandLine::Given &value) {
            return value.onCommandLine ? RemoteApi::ConfigSource::Flags : RemoteApi::ConfigSource::Environment;
        }

        QString readListen(const CommandLine &line, RemoteApi::Overlay &overlay) {
            const auto listen = line.given(Option::kApiListen, "FENOSA_API_LISTEN");
            if (!listen) return {};
            QString why;
            if (!RemoteApi::ParseListen(listen->text, &overlay, &why)) return QStringLiteral("%1: %2").arg(listen->name, why);
            overlay.listenSource = sourceOf(*listen);
            return {};
        }

        QString readKeyFile(const CommandLine &line, RemoteApi::Overlay &overlay) {
            const auto file = line.given(Option::kApiKeyFile, "FENOSA_API_KEY_FILE");
            if (!file) return {};
            if (file->text.trimmed().isEmpty()) return QStringLiteral("%1 needs a file path").arg(file->name);
            overlay.keyFile = line.absolute(file->text);
            overlay.keyFileSource = sourceOf(*file);
            return {};
        }

        QString readAdminLan(const CommandLine &line, RemoteApi::Overlay &overlay) {
            if (line.has(Option::kApiAdminLan)) {
                overlay.adminLan = true;
                return {};
            }
            const auto text = line.variable("FENOSA_API_ADMIN_LAN");
            if (text.isEmpty()) return {};
            overlay.adminLan = meaningOf(text, kSwitchWords);
            if (overlay.adminLan) return {};
            return QStringLiteral("FENOSA_API_ADMIN_LAN: \"%1\" is not 1/true/yes/on or 0/false/no/off").arg(text);
        }

        // The setting of the same kind skips what it cannot read. Here a slip must not open the API to more than was meant, and
        // neither must a variable that a script has left empty.
        QString mistakeInAllowed(const QString &text) {
            static const QRegularExpression between(QStringLiteral("[,\\s]+"));
            const auto entries = text.split(between, Qt::SkipEmptyParts);
            if (entries.isEmpty()) return QStringLiteral("it is empty; give at least one IPv4/IPv6 address or subnet");
            for (const auto &entry : entries) {
                if (RemoteApi::ParseAllowList(entry).size() == 1) continue;
                return QStringLiteral("\"%1\" is not an IPv4/IPv6 address or subnet").arg(entry);
            }
            return {};
        }

        QString readAllowed(const CommandLine &line, RemoteApi::Overlay &overlay) {
            const auto allowed = line.given(Option::kApiAllow, "FENOSA_API_ALLOW", true);
            if (!allowed) return {};
            if (const auto mistake = mistakeInAllowed(allowed->text); !mistake.isEmpty()) {
                return QStringLiteral("%1: %2").arg(allowed->name, mistake);
            }
            overlay.allow = allowed->text;
            return {};
        }

        constexpr Reader readers[] = {readListen, readKeyFile, readAdminLan, readAllowed};
    } // namespace

    QString readApiOptions(const CommandLine &line, RemoteApi::Overlay &overlay) {
        overlay.headless = true;
        for (const auto read : readers) {
            if (const auto mistake = read(line, overlay); !mistake.isEmpty()) return mistake;
        }
        return {};
    }

    QString readNamedKey(RemoteApi::Overlay &overlay) {
        if (overlay.keyFile.isEmpty() || isSwitchedOff(overlay)) return {};
        const auto file = RemoteApi::LoadKeyFile(overlay.keyFile, false);
        if (!file.error.isEmpty()) {
            return QStringLiteral("The API key file %1 is not usable: %2. Create one with: fenosactl keygen -o %1").arg(overlay.keyFile, file.error);
        }
        overlay.key = file.key;
        return {};
    }
} // namespace Headless
