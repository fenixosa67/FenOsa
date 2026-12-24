// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/ClientCommands.h"

#include "include/base/Compatibility.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/ApiOptions.h"
#include "include/engine/headless/ApiPort.h"
#include "include/engine/headless/Console.h"
#include "include/engine/headless/InstanceClient.h"
#include "include/engine/headless/InstanceName.h"

#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <optional>

namespace Headless {
    namespace {
        constexpr int answerMs = 3000;

        // The others say too much for a place where Docker keeps them: the address of the server, for example.
        constexpr const char *publicFields[] = {"ok",           "ready",            "state",          "degraded",     "stuck_s",
                                                "core_restarts", "headless_dialogs", "previous_crash", "previous_exit"};

        QString whereAsked(const QDir &dataFolder) {
            QString note;
            const auto places = InstanceName(dataFolder).places(&note);
            if (!note.isEmpty()) printNote(note);
            return places;
        }

        // Somebody is there, but not for us. The reason has been printed or logged.
        bool isTurnedAway(const InstanceClient &client) {
            if (client.isLockedOut()) return true;
            if (!client.isForbidden()) return false;
            printNote(QStringLiteral("The headless FenOsa on %1 answers only Administrators and SYSTEM: run this from an elevated prompt.")
                          .arg(client.name()));
            return true;
        }

        // ---- The connection ----

        struct Connection {
            QString address;
            QString keyFile; // empty: the key is in no file
        };

        std::optional<Connection> noConnection(const QString &why) {
            printNote(why);
            return std::nullopt;
        }

        // api: what the running program says about its API.
        std::optional<Connection> connectionTo(const QJsonObject &api) {
            const auto state = api.value(QStringLiteral("state")).toString();
            const auto problem = api.value(QStringLiteral("error")).toString(state);
            if (state == QLatin1String("off")) return noConnection(QStringLiteral("The FenOsa API of the running headless FenOsa is off."));
            // Its port may belong to another program by now.
            if (state == QLatin1String("failed") || state == QLatin1String("key_invalid")) {
                return noConnection(QStringLiteral("The FenOsa API of the running headless FenOsa is not listening (%1).").arg(problem));
            }
            RemoteApi::Overlay listener;
            QString ignored;
            const bool readable = RemoteApi::ParseListen(api.value(QStringLiteral("listen")).toString(), &listener, &ignored);
            if (!readable || !listener.port) return noConnection(QStringLiteral("The running headless FenOsa reported no API address."));

            // These may pass.
            if (state == QLatin1String("address_missing")) {
                printNote(QStringLiteral("Note: the API is unreachable (%1).").arg(problem));
            } else if (state != QLatin1String("listening")) {
                printNote(QStringLiteral("Note: the API is not listening (%1).").arg(problem));
            }
            return Connection{ApiPort{listener.address, *listener.port}.fromHere().text(), api.value(QStringLiteral("key_file")).toString()};
        }

        // Without an answer: what the program is going to do when it is started with the same options.
        std::optional<Connection> connectionBy(const RemoteApi::Overlay &overlay, const QString &ownKeyFile) {
            if (isSwitchedOff(overlay)) return noConnection(QStringLiteral("The FenOsa API is turned off (--api-listen or FENOSA_API_LISTEN)."));
            const ApiPort place = overlay.port ? ApiPort{overlay.address, *overlay.port} : ApiPort{{}, RemoteApi::kDefaultPort};
            const auto otherKeyFile = QFileInfo::exists(ownKeyFile) ? ownKeyFile : QString();
            return Connection{place.fromHere().text(), overlay.keyFile.isEmpty() ? otherKeyFile : overlay.keyFile};
        }

        // Some shells look for files even in the arguments of export, so brackets are quoted, too.
        QString forShell(const QString &value) {
            static const QRegularExpression harmless(QStringLiteral("^[A-Za-z0-9_@%+=:,./-]+$"));
            if (harmless.match(value).hasMatch()) return value;
            auto text = value;
            text.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
            return QLatin1Char('\'') + text + QLatin1Char('\'');
        }

        // Without export the variable would not reach the programs that the shell starts.
        void printVariable(QLatin1String name, const QString &value) {
            printLine(QStringLiteral("export ") + name + QLatin1Char('=') + forShell(value));
        }
    } // namespace

    int printHealth(const QDir &dataFolder) {
        InstanceClient client(dataFolder, answerMs);
        const bool answered = client.ask("HEALTH");
        if (isTurnedAway(client)) return Engine::ExitCode::NoInstance;
        if (!answered) {
            printNote(QStringLiteral("No headless FenOsa answered on %1. Pass the service's --data-dir and run as the user it runs as.")
                          .arg(whereAsked(dataFolder)));
            return Engine::ExitCode::NoInstance;
        }
        const auto document = QJsonDocument::fromJson(client.answer());
        if (!document.isObject()) {
            printNote(QStringLiteral("The answer on %1 is not a HEALTH reply.").arg(client.name()));
            return Engine::ExitCode::NoInstance;
        }

        const auto health = document.object();
        QJsonObject shown;
        for (const char *field : publicFields) {
            const auto value = health.constFind(QLatin1String(field));
            if (value != health.constEnd()) shown.insert(value.key(), value.value());
        }
        const auto api = health.value(QStringLiteral("api")).toObject();
        if (api.contains(QStringLiteral("state"))) shown.insert(QStringLiteral("api"), api.value(QStringLiteral("state")));
        printJson(QJsonDocument(shown).toJson(QJsonDocument::Compact));
        return health.value(QStringLiteral("ok")).toBool() ? Engine::ExitCode::Ok : Engine::ExitCode::Fatal;
    }

    int printConnection(const QDir &dataFolder, const RemoteApi::Overlay &overlay) {
        InstanceClient client(dataFolder, answerMs);
        const bool answered = client.ask("HEALTH");
        // Nor do we guess then: it would lead to a key that this account cannot read.
        if (isTurnedAway(client)) return Engine::ExitCode::NoInstance;

        std::optional<Connection> connection;
        const auto api = QJsonDocument::fromJson(client.answer()).object().value(QStringLiteral("api")).toObject();
        if (!api.isEmpty()) {
            connection = connectionTo(api);
        } else {
            const auto ownKeyFile = QDir(dataFolder.absoluteFilePath(QStringLiteral("config"))).absoluteFilePath(QStringLiteral("api.key"));
            if (answered) {
                printNote(QStringLiteral("The headless FenOsa is still starting; using the flags, the environment and %1.").arg(ownKeyFile));
            } else {
                printNote(QStringLiteral("No headless FenOsa answered on %1; using the flags, the environment and %2.")
                              .arg(whereAsked(dataFolder), ownKeyFile));
            }
            connection = connectionBy(overlay, ownKeyFile);
        }
        if (!connection) return Engine::ExitCode::NoInstance;

        printVariable(Fenosa::Compat::kControlAddress, connection->address);
        if (connection->keyFile.isEmpty()) {
            printNote(QStringLiteral("The API key is not in a file (it comes from the settings, or none was created yet); "
                                     "give fenosactl %1 or --key-file.").arg(Fenosa::Compat::kControlKey));
            return Engine::ExitCode::NoInstance;
        }
        printVariable(Fenosa::Compat::kControlKeyFile, connection->keyFile);
        return Engine::ExitCode::Ok;
    }
} // namespace Headless
