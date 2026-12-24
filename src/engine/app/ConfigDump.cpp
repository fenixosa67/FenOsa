// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/app/ConfigDump.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <utility>

#include "include/api/RPC.h"
#include "include/base/App.h"
#include "include/base/Text.h"
#include "include/base/Log.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/configs/generate.h"
#include "include/database/DatabaseManager.h"
#include "include/database/OtpProfilesRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/engine/app/ExitCodes.h"
#include "include/startup/DataFolder.h"
#include "include/startup/FolderClaim.h"
#include "include/startup/FolderLock.h"
#include "include/startup/LaunchMode.h"
#ifdef Q_OS_LINUX
#include "include/sys/linux/systemChecks.h"
#endif

namespace Engine {
    namespace {
        const auto kPort = QStringLiteral("<port>");
        const auto kVolatile = QStringLiteral("<volatile>");
        const auto kManifest = QStringLiteral("manifest.json");

        void say(const QString &text) {
#ifdef Q_OS_WIN
            if (_fileno(stderr) < 0) return; // started without a console and without a file in its place
#endif
            std::fputs((QStringLiteral("-dump-configs: ") + text + u'\n').toLocal8Bit().constData(), stderr);
            std::fflush(stderr);
        }

        // ---- Masking

        void replace(QJsonObject &object, const QString &key, const QString &by) {
            if (object.contains(key)) object[key] = by;
        }

        // Where one core hands traffic to the other, both sides know one random word, used as the name and as the password, and
        // a port that was free at the time.
        bool isBridgeLogin(const QJsonObject &object, const QString &name, const QString &password) {
            static const QRegularExpression word(QStringLiteral("^[A-Za-z0-9]{32}$"));
            const auto value = object.value(name);
            return value.isString() && value == object.value(password) && word.match(value.toString()).hasMatch();
        }

        bool maskBridgeLogin(QJsonObject &object, const QString &name, const QString &password) {
            if (!isBridgeLogin(object, name, password)) return false;
            object[name] = object[password] = kVolatile;
            return true;
        }

        // The same as the only entry of a list.
        bool maskBridgeLogins(QJsonObject &object, const QString &list, const QString &name, const QString &password) {
            const auto logins = object.value(list).toArray();
            if (logins.size() != 1 || !isBridgeLogin(logins.first().toObject(), name, password)) return false;
            object[list] = QJsonArray{QJsonObject{{name, kVolatile}, {password, kVolatile}}};
            return true;
        }

        QJsonValue masked(const QJsonValue &value) {
            if (value.isArray()) {
                auto list = value.toArray();
                for (auto item : list) item = masked(item);
                return list;
            }
            if (!value.isObject()) return value;
            auto object = value.toObject();

            // sing-box: the outbound, then the inbound of a bridge.
            if (maskBridgeLogin(object, "username", "password")) replace(object, "server_port", kPort);
            if (maskBridgeLogins(object, "users", "username", "password")) {
                static const QRegularExpression namedAfterPort(QStringLiteral("^bridge-\\d+$"));
                replace(object, "listen_port", kPort);
                if (namedAfterPort.match(object.value("tag").toString()).hasMatch()) object["tag"] = "bridge-" + kPort;
            }
            // Xray: the same two.
            if (maskBridgeLogin(object, "user", "pass")) replace(object, "port", kPort);
            if (auto settings = object.value("settings").toObject(); maskBridgeLogins(settings, "accounts", "user", "pass")) {
                object["settings"] = settings;
                replace(object, "port", kPort);
            }
            // The age of what the auto selector remembers depends on the time of day.
            if (object.value("type") == QLatin1String("auto-selector")) replace(object, "warm", kVolatile);

            for (auto part : object) part = masked(part);
            return object;
        }

        // Changes the objects of the list object[list], if there is one.
        void forEachIn(QJsonObject &object, const QString &list, const std::function<void(QJsonObject &)> &change) {
            if (!object.contains(list)) return;
            auto items = object[list].toArray();
            for (auto item : items) {
                auto one = item.toObject();
                change(one);
                item = one;
            }
            object[list] = items;
        }

        // What is only in the configuration of a connection, not in that of a test.
        QJsonObject maskedConnection(const QJsonObject &config) {
            auto object = masked(config).toObject();
            // Made up once for each data folder.
            forEachIn(object, "services", [](QJsonObject &service) {
                if (service.value("type") == QLatin1String("api")) replace(service, "secret", kVolatile);
            });
            if (Configs::dataManager->settingsRepo->random_inbound_port) {
                forEachIn(object, "inbounds", [](QJsonObject &inbound) {
                    if (inbound.value("tag") == QLatin1String("mixed-in")) replace(inbound, "listen_port", kPort);
                });
            }
            // Names the folder the program is in.
            if (auto route = object.value("route").toObject(); route.contains("rule_set")) {
                forEachIn(route, "rule_set", [](QJsonObject &set) {
                    if (!set.contains("initial_path")) return;
                    set["initial_path"] = "<app>/rule-sets/" + QFileInfo(set["initial_path"].toString()).fileName();
                });
                object["route"] = route;
            }
            return object;
        }

        // A whole configuration written by the user or a provider. What cannot be read is shown as it is.
        QJsonValue maskedText(const QString &text) {
            const auto document = QJsonDocument::fromJson(text.toUtf8());
            return document.isObject() ? masked(document.object()) : QJsonValue(text);
        }

        QJsonArray maskedTexts(const QStringList &texts) {
            QJsonArray list;
            for (const auto &text : texts) list << maskedText(text);
            return list;
        }

        // ---- What goes into the files

        QJsonObject failure(const QString &error) { return {{"error", error}}; }

        QJsonObject connectionDocument(const std::shared_ptr<Configs::Profile> &profile, std::optional<int> route) {
            if (profile->outbound == nullptr) return failure(QStringLiteral("the profile has no outbound"));
            const auto built = Configs::BuildSingBoxConfig(profile, route);
            if (!built->error.isEmpty()) return failure(built->error);
            QJsonObject document{{"singbox", maskedConnection(built->coreConfig)}};
            if (!built->tunIPv4CIDR.isEmpty()) document["tun_ipv4_cidr"] = built->tunIPv4CIDR;
            if (!built->xrayConfig.isEmpty()) document["xray"] = masked(built->xrayConfig);
            if (!built->xrayFullConfigs.isEmpty()) document["xray_full_configs"] = maskedTexts(built->xrayFullConfigs);
            if (!built->xrayConfig.isEmpty() || !built->xrayFullConfigs.isEmpty()) {
                document["xray_outbound_dns_strategy"] = built->xrayDnsStrategy;
            }
            if (const auto &extra = built->extraCoreData; extra != nullptr && !extra->path.isEmpty()) {
                document["extra_core"] =
                    QJsonObject{{"path", extra->path}, {"args", extra->args}, {"config", extra->config}, {"no_log", extra->noLog}};
            }
            return document;
        }

        QJsonObject testDocument(const std::shared_ptr<Configs::Profile> &profile) {
            if (profile->outbound == nullptr) return failure(QStringLiteral("the profile has no outbound"));
            const auto built = Configs::BuildTestConfig({profile});
            if (!built->error.isEmpty()) return failure(built->error);
            QJsonObject document{{"singbox", masked(built->coreConfig)}, {"outbound_tags", QJsonArray::fromStringList(built->outboundTags)}};
            if (!built->xrayConfig.isEmpty()) document["xray"] = masked(built->xrayConfig);
            if (!built->xrayFullConfigs.isEmpty()) document["xray_full_configs"] = maskedTexts(built->xrayFullConfigs);
            if (!built->xrayDnsStrategy.isEmpty()) document["xray_dns_strategy"] = built->xrayDnsStrategy;
            QJsonObject own, profiles;
            for (const auto &[id, text] : built->fullConfigs.asKeyValueRange()) own[QString::number(id)] = maskedText(text);
            for (const auto &[tag, id] : built->tag2entID.asKeyValueRange()) profiles[tag] = id;
            if (!own.isEmpty()) document["custom_full_configs"] = own;
            document["tag_profiles"] = profiles;
            return document;
        }

        // The folder for the result.
        class Output {
        public:
            explicit Output(const QString &path) : m_folder(path) {}

            [[nodiscard]] QString path() const { return m_folder.absolutePath(); }
            [[nodiscard]] bool complete() const { return m_complete; }

            // The folder may be any, even the current one, so only files that the list of an earlier result names are removed.
            bool prepare() {
                if (!QDir().mkpath(path())) {
                    say(QStringLiteral("could not create %1").arg(path()));
                    return false;
                }
                const auto present =
                    m_folder.entryList({"profile-*.json", "route-*.json", kManifest}, QDir::Files | QDir::Hidden | QDir::System);
                if (present.isEmpty()) return true;
                const auto earlier = QJsonDocument::fromJson(ReadFile(m_folder.absoluteFilePath(kManifest))).object();
                if (earlier.value("format").toInt() != 1 || !earlier.value("profiles").isArray()) {
                    say(QStringLiteral("%1 holds %2, which no previous dump wrote; use an empty directory")
                            .arg(QDir::toNativeSeparators(path()), present.first()));
                    return false;
                }
                QStringList names{kManifest};
                collectNames(earlier, names);
                return std::ranges::all_of(names, [this](const QString &name) {
                    if (!m_folder.exists(name) || m_folder.remove(name)) return true;
                    say(QStringLiteral("could not remove the previous %1").arg(m_folder.absoluteFilePath(name)));
                    return false;
                });
            }

            // Returns the entry for the list. That a configuration cannot be built is a result too.
            QJsonObject write(const QString &name, const QJsonObject &document) {
                QFile file(m_folder.absoluteFilePath(name));
                const auto text = QJsonDocument(document).toJson();
                if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(text) != text.size()) {
                    say(QStringLiteral("could not write %1: %2").arg(file.fileName(), file.errorString()));
                    m_complete = false;
                }
                QJsonObject entry{{"file", name}};
                if (document.contains("error")) entry["error"] = document["error"];
                return entry;
            }

        private:
            static void collectNames(const QJsonValue &value, QStringList &names) {
                static const QRegularExpression ours(R"(^(profile|route)-[^/\\]+\.json$)");
                for (const auto &item : value.toArray()) collectNames(item, names);
                const auto object = value.toObject();
                for (const auto &[key, part] : object.asKeyValueRange()) {
                    if (key != QLatin1String("file")) collectNames(part, names);
                    else if (ours.match(part.toString()).hasMatch()) names << part.toString();
                }
            }

            QDir m_folder;
            bool m_complete = true;
        };

        QString platformName() {
#if defined(Q_OS_WIN)
            return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
            return QStringLiteral("macos");
#elif defined(Q_OS_LINUX)
            return QStringLiteral("linux");
#else
            return QStringLiteral("unix");
#endif
        }

        void dump(Output &output) {
            auto &settings = *Configs::dataManager->settingsRepo;
            auto &profiles = *Configs::dataManager->profilesRepo;
            const auto sorted = [](auto ids) {
                std::ranges::sort(ids);
                return ids;
            };

            struct Dumped {
                std::shared_ptr<Configs::Profile> profile;
                QString name; // of its files, without the ending
                QJsonObject entry;
                // A routing profile can be shown with it.
                [[nodiscard]] bool plain() const {
                    return !entry["config"].toObject().contains("error") && profile->type != QLatin1String("autoselector");
                }
            };
            QList<Dumped> dumped;
            for (const int id : sorted(profiles.GetAllProfileIds())) {
                const auto profile = profiles.GetProfile(id);
                if (profile == nullptr) continue;
                Dumped one{profile, QStringLiteral("profile-%1").arg(id), {}};
                one.entry = {
                    {"id", id},
                    {"name", profile->outbound != nullptr ? profile->outbound->shownName() : profile->name},
                    {"type", profile->type},
                    {"group", profile->gid},
                    {"config", output.write(one.name + ".json", connectionDocument(profile, std::nullopt))},
                };
                const bool tun = std::exchange(settings.spmode_vpn, true);
                one.entry["tun"] = output.write(one.name + ".tun.json", connectionDocument(profile, std::nullopt));
                settings.spmode_vpn = tun;
                dumped << one;
            }

            // Every routing profile with one server: the one used last, or else the first that works.
            auto sample = std::ranges::find_if(dumped, [&](const Dumped &one) { return one.profile->id == settings.remember_id && one.plain(); });
            if (sample == dumped.end()) sample = std::ranges::find_if(dumped, &Dumped::plain);
            QJsonArray routes;
            for (const int id : sorted(Configs::dataManager->routesRepo->GetAllRouteProfileIds())) {
                const auto route = Configs::dataManager->routesRepo->GetRouteProfile(id);
                if (route == nullptr) continue;
                // Named, or the group of the server could choose another.
                auto entry = sample == dumped.end() ? failure(QStringLiteral("no profile to build the route with"))
                                                    : output.write(QStringLiteral("route-%1.json").arg(id),
                                                                   connectionDocument(sample->profile, id));
                entry["id"] = id;
                entry["name"] = route->name;
                routes << entry;
            }

            // At the end, because a failed check counts as a failed latency test, and the auto selector looks at those.
            QJsonArray entries;
            for (auto &one : dumped) {
                one.entry["test"] = output.write(one.name + ".test.json", testDocument(one.profile));
                entries << one.entry;
            }

            QJsonObject manifest{
                {"format", 1},
                {"platform", platformName()},
                {"current_route_id", settings.current_route_id},
                {"route_dump_profile_id", sample == dumped.end() ? -1 : sample->profile->id},
                {"profiles", entries},
                {"routes", routes},
                {"placeholders",
                 QJsonObject{
                     {kPort, "a port picked at build time (sing-box <-> Xray bridges; the mixed inbound when random_inbound_port is set)"},
                     {kVolatile,
                      "a per-build or per-data-dir random value (bridge credentials, the api service secret, auto-selector warm entries)"},
                 }},
                {"notes",
                 QJsonArray{
                     "No core runs: IsValid() makes only its local checks and counts the core's config check as passed.",
                     "OTP codes are not resolved; {otp} placeholders stay in the credentials.",
                 }},
            };
#ifdef Q_OS_LINUX
            manifest["systemd_resolved"] = isSystemdResolvedDefaultResolver();
#endif
            output.write(kManifest, manifest);
            LOG_INFO(QStringLiteral("-dump-configs: %1 profiles, %2 routes written to %3").arg(entries.size()).arg(routes.size()).arg(output.path()));
        }
    } // namespace

    int RunConfigDump(int argc, char **argv) {
        Fenosa::useParentConsole();
        QCoreApplication app(argc, argv);
        Logging::EnableStdSink(Logging::Level::Info);

        const auto arguments = QCoreApplication::arguments();
        const auto folderAfter = [&](const char *option) {
            const auto at = arguments.indexOf(QLatin1String(option));
            const auto value = at < 0 ? QString() : arguments.value(at + 1);
            return value.isEmpty() || value.startsWith(u'-') ? QString() : QDir::cleanPath(QDir::current().absoluteFilePath(value));
        };
        const auto target = folderAfter("-dump-configs"), source = folderAfter("-appdata");
        if (target.isEmpty() || source.isEmpty()) {
            say(QStringLiteral("usage: FenOsa -dump-configs <outdir> -appdata <dir>   (<dir> should be a copy of a data directory)"));
            return ExitCode::Usage;
        }
        // Looked for first: choosing a data folder creates it.
        if (const auto database = QDir(source).absoluteFilePath(QStringLiteral("config/fenosa.db")); !QFileInfo(database).isFile()) {
            say(QStringLiteral("no database at %1").arg(QDir::toNativeSeparators(database)));
            return ExitCode::NoInput;
        }
        say(QStringLiteral("run this on a COPY of the data directory, opening the database may migrate it."));
        const auto folder = Fenosa::DataFolder::choose(arguments, QDir::current());
        dataFolder = folder.root.absolutePath();

        Fenosa::FolderLock lock;
        if (lock.take(folder.config, QStringLiteral("dump-configs")) == Fenosa::FolderLock::Result::Busy) {
            say(QStringLiteral("%1 is in use by %2").arg(dataFolder, Fenosa::FolderLock::owner(folder.config).text()));
            return ExitCode::DataDirOwned;
        }
        if (!lock.problem().isEmpty()) LOG_WARN(QStringLiteral("-dump-configs: ") + lock.problem());
        // The lock says nothing about a version that does not know it.
        if (Fenosa::Neighbours::of(folder).handOver({})) {
            say(QStringLiteral("a running FenOsa owns %1").arg(dataFolder));
            return ExitCode::DataDirOwned;
        }

        Output output(target);
        if (!output.prepare()) return ExitCode::CantCreate;

        QDir::setCurrent(folder.config);
        Configs::OpenDatabase(QDir::current().absoluteFilePath(QStringLiteral("fenosa.db")).toStdString());
        Configs::dataManager->settingsRepo->noSave = true;
        LOG_INFO(QStringLiteral("-dump-configs: data dir %1, output %2").arg(dataFolder, output.path()));

        // Is asked to check a configuration only by mistake, and then fails instead of crashing.
        API::defaultClient = new API::Client();
        const Configs::ScopedOfflineValidation withoutCore;
        // Nobody gives out codes without it: some may be used only once, and others change with the time.
        auto codes = std::exchange(Configs::dataManager->otpProfilesRepo, nullptr);
        const auto restore = qScopeGuard([&codes] {
            Configs::dataManager->otpProfilesRepo = std::move(codes);
            delete std::exchange(API::defaultClient, nullptr);
        });

        dump(output);
        return output.complete() ? ExitCode::Ok : ExitCode::IoError;
    }
} // namespace Engine
