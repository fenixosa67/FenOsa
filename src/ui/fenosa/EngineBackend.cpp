// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/EngineBackend.h"

#include "FenOsaVersion.h"
#include "include/subscription/GroupUpdater.h"
#include "include/api/RPC.h"
#include "include/api/remote/Protocol.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/entities/Group.h"
#include "include/database/entities/Profile.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/session/Running.h"
#include "include/configs/generate.h"
#include "include/session/Credentials.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/services/AssetUpdates.h"
#include "include/engine/services/GroupService.h"
#include "include/engine/services/SettingsService.h"
#include "include/engine/services/StatsService.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/engine/tests/TestRunner.h"
#include "include/net/Http.h"
#include "include/net/LocalNetwork.h"
#include "include/base/Base.h"
#include "include/stats/StatsSink.hpp"
#include "include/sys/AutoRun.hpp"
#include "include/sys/KillSwitch.hpp"
#include "include/ui/fenosa/ConfigView.h"
#include "include/ui/fenosa/DesktopShortcut.h"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Motion.h"
#include "include/ui/fenosa/Refusal.h"
#include "include/ui/fenosa/Routes.h"
#include "include/ui/fenosa/ProgramPicker.h"
#include "include/ui/fenosa/ServerTags.h"
#include "include/ui/fenosa/Settings.h"
#include "include/ui/fenosa/Style.h"
#include "include/ui/fenosa/Subscriptions.h"

#include <QDateTime>
#include <QGuiApplication>
#include <QPointer>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QUrl>
#include <QWidget>

#include <algorithm>
#include <utility>

namespace Fenosa {
    namespace {
        Configs::SettingsRepo &settings() { return *Configs::dataManager->settingsRepo; }
        Configs::GroupsRepo &groups() { return *Configs::dataManager->groupsRepo; }
        Configs::ProfilesRepo &profiles() { return *Configs::dataManager->profilesRepo; }
        Engine::ConnectionManager *connection() { return Engine::host()->connection(); }

        QString subscriptionLabel(const Configs::Group &group) {
            const auto host = QUrl(group.url).host();
            if (!host.isEmpty() && group.name.contains(host, Qt::CaseInsensitive))
                return QObject::tr("Подписка %1").arg(group.id);
            return group.name;
        }

        bool sendsId(const Configs::Group &group) {
            const auto own = group.sub_options.send_hwid;
            return own == Configs::sendHwid::keepDefault ? settings().sub_send_hwid : own == Configs::sendHwid::on;
        }

        // "48.3 Mbps" as the core writes it.
        QString localSpeed(QString text) {
            if (text.isEmpty() || text == QLatin1String("N/A")) return {};
            text.remove(' ').replace('.', ',');
            const QChar gap(QChar::Nbsp);
            return text.replace(QLatin1String("Gbps"), gap + QObject::tr("Гбит/с")).replace(QLatin1String("Mbps"), gap + QObject::tr("Мбит/с"))
                .replace(QLatin1String("Kbps"), gap + QObject::tr("Кбит/с")).replace(QLatin1String("bps"), gap + QObject::tr("бит/с"));
        }

        QString speeds(const QString &down, const QString &up) {
            QStringList parts;
            if (const auto text = localSpeed(down); !text.isEmpty()) parts << QStringLiteral("↓ ") + text;
            if (const auto text = localSpeed(up); !text.isEmpty()) parts << QStringLiteral("↑ ") + text;
            return parts.join(QStringLiteral("  "));
        }

        Server toServer(const Configs::ProfilesRepo::Brief &brief, bool favorite) {
            Server server;
            server.id = brief.id;
            server.name = brief.name.trimmed().isEmpty() ? QObject::tr("Сервер %1").arg(brief.id) : brief.name;
            server.latency = brief.latency;
            server.speed = speeds(brief.dlSpeed, brief.ulSpeed);
            server.downloadBps = Configs::BitsPerSecond(brief.dlSpeed);
            server.favorite = favorite;
            server = splitFlag(std::move(server));
            if (server.flag.isEmpty()) server.flag = flagFromName(server.name);
            return server;
        }

        constexpr auto passwordOwner = "fenosa-";
    } // namespace

    EngineBackend::EngineBackend(QWidget *window) : Backend(window), m_window(window) {
        m_mode = static_cast<Mode>(std::clamp(settings().fenosa_mode, 0, 3));
        // Tun waits for the first connection: it may have to ask for rights.
        if (!settings().spmode_vpn) {
            settings().spmode_system_proxy = usesProxy(m_mode);
            settings().remember_system_proxy = settings().spmode_system_proxy;
        } else {
            m_mode = connectionMode(true, settings().spmode_system_proxy);
        }
        m_seenTun = settings().spmode_vpn;
        m_seenProxy = settings().spmode_system_proxy;
        setAnimationsEnabled(Motion::allowed());
        setScheme(settings().fenosa_scheme);
        wire();
    }

    void EngineBackend::wire() {
        connect(Engine::host()->supervisor(), &Engine::CoreSupervisor::coreStarted, this, [] { warmProgramPicker(); });
        auto *link = connection();
        connect(link, &Engine::ConnectionManager::startFinished, this, &EngineBackend::onStarted);
        connect(link, &Engine::ConnectionManager::startDispatching, this, [this](quint64, int id) {
            m_target = id;
            m_stopAsked = false;
            emit statusChanged();
        }, Qt::DirectConnection);
        connect(link, &Engine::ConnectionManager::stopFinished, this, [this] { QTimer::singleShot(0, this, [this] { pump(); }); });
        connect(link, &Engine::ConnectionManager::connectionStateChanged, this, [this] { onState(); });
        connect(link, &Engine::ConnectionManager::statusChanged, this, [this] {
            onModes();
            onState();
        });
        connect(link, &Engine::ConnectionManager::restartReasonsChanged, this, [this] { emit statusChanged(); });
        connect(link, &Engine::ConnectionManager::profileRowsChanged, this, [this](const QList<int> &ids) {
            emit serversChanged(ids);
            emit statusChanged();
        });
        connect(Engine::host()->supervisor(), &Engine::CoreSupervisor::coreGaveUp, this, [this](const QString &reason) {
            m_error = tr("Ядро не запускается: %1").arg(reason);
            emit statusChanged();
        });
        connect(Engine::host()->stats(), &Engine::StatsService::trafficSampled, this, &EngineBackend::onTraffic);

        // The server shown while nothing was picked is the first of the list.
        connect(this, &Backend::serversReset, this, &Backend::statusChanged);
        auto *events = Engine::EngineEvents::instance();
        connect(::Subscription::updater(), &::Subscription::GroupUpdater::refreshStateChanged, this,
                [this](int) { emit subscriptionsChanged(); }, Qt::QueuedConnection);
        connect(events, &Engine::EngineEvents::groupsChanged, this, [this] { reset(); });
        connect(events, &Engine::EngineEvents::groupOrderChanged, this, [this](const QList<int> &gids) {
            if (gids.contains(subscription())) emit serversReset();
        });
        connect(events, &Engine::EngineEvents::subscriptionGroupChanged, this, [this](int gid) {
            emit subscriptionsChanged();
            if (gid == subscription()) emit serversReset();
        });
        // An import has put servers somewhere, maybe into the list that is shown. An update says above which one it has changed.
        connect(events, &Engine::EngineEvents::subscriptionFinished, this, [this](int imported) {
            emit subscriptionsChanged();
            if (imported > 0) emit serversReset();
        });
        connect(events, &Engine::EngineEvents::profilesChanged, this, [this](const QList<int> &ids) { emit serversChanged(ids); });
        connect(events, &Engine::EngineEvents::profilesRemoved, this, [this](const QList<int> &ids) {
            if (ids.contains(m_chosen)) m_chosen = -1;
            if (ids.contains(m_wanted)) m_wanted = -1;
            reset();
            emit statusChanged();
        });
        connect(events, &Engine::EngineEvents::settingsChanged, this, [this] {
            setAnimationsEnabled(Motion::allowed());
            emit shieldChanged();
            emit statusChanged();
        });
        connect(Sys::KillSwitch::instance(), &Sys::KillSwitch::stateChanged, this, [this] {
            emit shieldChanged();
            emit statusChanged();
        });
    }

    void EngineBackend::reset() {
        emit subscriptionsChanged();
        emit serversReset();
    }

    // ---- Subscriptions ----

    QList<Subscription> EngineBackend::subscriptions() const {
        QList<Subscription> list;
        for (const int gid : groups().GetGroupsTabOrder()) {
            const auto group = groups().GetGroup(gid);
            if (group == nullptr || group->archive) continue;
            const qsizetype count = group->Profiles().size();
            // The engine always keeps one group; empty and without a link it is nothing to show.
            if (group->url.isEmpty() && count == 0) continue;
            Subscription item;
            item.id = gid;
            item.name = subscriptionLabel(*group);
            item.remote = !group->url.isEmpty();
            item.servers = static_cast<int>(count);
            if (group->sub_info.has_quota) {
                item.used = group->sub_info.used();
                item.total = group->sub_info.total;
            }
            item.expires = group->sub_info.expire;
            item.updated = group->sub_last_update;
            item.sendsDeviceId = sendsId(*group);
            const auto &options = group->sub_options;
            const auto plan = ::Subscription::ResolveAutoUpdate(*group);
            item.schedule.enabled = plan.interval > 0;
            if (plan.interval > 0) item.schedule.minutes = static_cast<int>(std::clamp<qint64>(plan.interval / 60, 5, 525600));
            else if (options.update_interval > 0) item.schedule.minutes = std::clamp(options.update_interval, 5, 525600);
            item.schedule.refreshOnStart = options.refresh_on_start;
            item.schedule.pingOnStart = options.ping_on_start;
            item.schedule.pingAfterRefresh = options.url_test;
            item.schedule.removesUnavailable = options.remove_unavailable;
            item.schedule.importRules = group->import_sub_route;
            item.updating = m_updating.contains(gid) || ::Subscription::updater()->IsBusy(gid);
            list.append(item);
        }
        return list;
    }

    int EngineBackend::subscription() const {
        const int current = settings().current_group;
        int first = -1;
        for (const auto &item : subscriptions()) {
            if (item.id == current) return current;
            if (first < 0) first = item.id;
        }
        return first;
    }

    void EngineBackend::showSubscription(int id) {
        m_fastestGroup = -1;
        if (groups().GetGroup(id) == nullptr) return;
        if (settings().current_group != id) {
            settings().current_group = id;
            settings().Save();
        }
        reset();
    }

    void EngineBackend::addSubscription(const QString &link) { addSubscription(link, {}); }

    void EngineBackend::pasteSubscription(const QString &link) {
        if (!link.trimmed().isEmpty()) addSubscription(link.trimmed(), {}, true);
    }

    void EngineBackend::addSubscription(const QString &link, const QString &name, bool pasted) {
        auto loading = std::make_shared<int>(-1);
        fenosaAddSubscription(m_window, link, name,
            [this, loading](int gid) {
                *loading = gid;
                m_updating.insert(gid);
                showSubscription(gid);
            },
            [this, loading](int gid, const QString &text) {
                m_updating.remove(*loading);
                reset();
                if (!text.isEmpty()) emit notice(text, gid >= 0 ? Tone::Good : Tone::Bad);
            }, pasted);
    }

    void EngineBackend::refreshSubscription(int id) {
        const auto group = groups().GetGroup(id);
        if (group == nullptr) return;
        if (group->url.isEmpty()) return emit notice(tr("Здесь серверы, добавленные вручную. Обновлять нечего."), Tone::Neutral);
        if (m_updating.contains(id)) return;
        m_updating.insert(id);
        emit subscriptionsChanged();
        fenosaRefreshSubscription(id, m_window, [this, id](int gid, const QString &text) {
            m_updating.remove(id);
            reset();
            if (!text.isEmpty()) emit notice(text, gid >= 0 ? Tone::Good : Tone::Bad);
        });
    }

    static bool editable(EngineBackend *backend, int id) {
        if (!::Subscription::updater()->IsBusy(id)) return true;
        emit backend->notice(EngineBackend::tr("Подписка сейчас занята. Дождитесь обновления и повторите."), Tone::Bad);
        return false;
    }

    void EngineBackend::setUpdateSchedule(int id, const UpdateSchedule &schedule) {
        const auto group = groups().GetGroup(id);
        if (!group || group->url.isEmpty() || !editable(this, id)) return;
        const auto plan = ::Subscription::ResolveAutoUpdate(*group);
        const bool skipped = group->skip_auto_update;
        auto &options = group->sub_options;
        const auto before = options;
        // Preserve inherited server/global schedules when only changing startup actions.
        if (schedule.enabled && (!plan.interval || plan.interval / 60 != schedule.minutes)) {
            group->skip_auto_update = false;
            options.update_interval = std::clamp(schedule.minutes, 5, 525600);
            options.respect_server_interval = false;
        } else if (!schedule.enabled && plan.interval > 0) {
            group->skip_auto_update = true;
        }
        options.refresh_on_start = schedule.refreshOnStart;
        options.ping_on_start = schedule.pingOnStart;
        options.url_test = schedule.pingAfterRefresh;
        const bool imported = std::exchange(group->import_sub_route, schedule.importRules);
        if (Engine::GroupService::Save(group)) {
            options = before;
            group->skip_auto_update = skipped;
            group->import_sub_route = imported;
            return emit notice(tr("Не удалось сохранить расписание."), Tone::Bad);
        }
        if (!imported && schedule.importRules) ::Subscription::updater()->LoadProviderRules(id);
        emit subscriptionsChanged();
        emit notice(tr("Настройки обновления сохранены."), Tone::Good);
    }

    void EngineBackend::renameSubscription(int id, const QString &name) {
        const auto group = groups().GetGroup(id);
        if (group == nullptr || !editable(this, id)) return;
        const QString before = std::exchange(group->name, name.trimmed());
        if (Engine::GroupService::Save(group)) {
            group->name = before;
            emit notice(tr("Не удалось сохранить название."), Tone::Bad);
        }
    }

    void EngineBackend::setSendsDeviceId(int id, bool on) {
        const auto group = groups().GetGroup(id);
        if (group == nullptr || !editable(this, id)) return;
        const auto before = std::exchange(group->sub_options.send_hwid, on ? Configs::sendHwid::on : Configs::sendHwid::off);
        if (Engine::GroupService::Save(group)) {
            group->sub_options.send_hwid = before;
            emit notice(tr("Не удалось сохранить настройку."), Tone::Bad);
            return;
        }
        emit notice(on ? tr("При следующем обновлении провайдер получит ID устройства.") : tr("ID устройства больше не отправляется."), Tone::Good);
    }

    void EngineBackend::removeSubscription(int id) {
        const auto group = groups().GetGroup(id);
        if (group == nullptr || !editable(this, id)) return;
        const auto running = connection()->runningSnapshot();
        QString text = tr("«%1» и её серверы исчезнут из Feno. У провайдера ничего не изменится, ссылку можно добавить снова.").arg(subscriptionLabel(*group));
        if (running != nullptr && running->gid == id) text += QStringLiteral("\n\n") + tr("Сейчас вы подключены через неё, соединение остановится.");
        ask(m_window, tr("Удалить подписку?"), text, tr("Удалить"), true, [this, id] {
            if (groups().GetGroup(id) == nullptr) return;
            auto refusal = Engine::GroupService::CheckDelete(id);
            if (!refusal) {
                if (const auto running = connection()->runningSnapshot(); running != nullptr && running->gid == id) {
                    m_stopAsked = true;
                    connection()->stop({.block = true});
                }
                refusal = Engine::GroupService::Delete(id);
            }
            if (refusal) emit notice(refusalText(*refusal, tr("Не удалось удалить подписку.")), Tone::Bad);
            reset();
        });
    }

    // ---- Servers ----

    QList<Server> EngineBackend::servers() const {
        const auto group = groups().GetGroup(subscription());
        if (group == nullptr) return {};
        const auto pinned = QSet<int>(group->pinned.cbegin(), group->pinned.cend());
        QList<Server> list;
        const auto briefs = profiles().GetProfileBriefs(group->DisplayedProfiles());
        list.reserve(briefs.size());
        for (const auto &brief : briefs) list.append(toServer(brief, pinned.contains(brief.id)));
        return list;
    }

    QList<Server> EngineBackend::serversById(const QList<int> &ids) const {
        QList<Server> list;
        for (const auto &brief : profiles().GetProfileBriefs(ids)) {
            const auto group = groups().GetGroup(brief.gid);
            list.append(toServer(brief, group != nullptr && group->pinned.contains(brief.id)));
        }
        return list;
    }

    QList<ServerTag> EngineBackend::serverTags(int id) const {
        const auto profile = profiles().GetProfile(id);
        return profile == nullptr ? QList<ServerTag>() : Fenosa::serverTags(*profile);
    }

    void EngineBackend::showServerConfig(int id) {
        const auto profile = profiles().GetProfile(id);
        if (!profile) return emit notice(tr("Этого сервера уже нет в списке."), Tone::Bad);
        // All that would run for this server: sing-box, and Xray when it needs it. One-time codes are not spent on it.
        const auto result = [&profile] {
            const Session::NoOtpCodes otpSuppression;
            return Configs::BuildSingBoxConfig(profile);
        }();
        if (!result || !result->error.isEmpty())
            return emit notice(tr("Не удалось собрать конфигурацию: %1").arg(result ? result->error : tr("неизвестная ошибка")), Tone::Bad);

        QList<ConfigPart> parts{{QStringLiteral("sing-box"), QJsonObject2QString(result->coreConfig, false)}};
        QStringList xray = result->xrayFullConfigs;
        if (!result->xrayConfig.isEmpty()) xray.prepend(QJsonObject2QString(result->xrayConfig, false));
        for (qsizetype i = 0; i < xray.size(); ++i)
            parts.append({xray.size() == 1 ? QStringLiteral("Xray") : tr("Xray %1").arg(i + 1), xray.at(i)});
        showConfig(m_window, profile->name + QStringLiteral(" · ") + profile->type, parts);
    }

    void EngineBackend::setFavorite(int id, bool on) {
        const auto profile = profiles().GetProfile(id);
        const auto group = profile == nullptr ? nullptr : groups().GetGroup(profile->gid);
        if (group == nullptr) return;
        if (on ? !group->PinProfiles({id}) : group->UnpinProfiles({id}).isEmpty()) return;
        groups().Save(group);
        emit serversReset();
    }

    // ---- Connection ----

    Status EngineBackend::status() const {
        Status s;
        auto *link = connection();
        switch (link->connectionState()) {
            case Engine::ConnectionState::Idle: s.link = Link::Off; break;
            case Engine::ConnectionState::Connecting: s.link = Link::Connecting; break;
            case Engine::ConnectionState::Running: s.link = Link::On; break;
            case Engine::ConnectionState::Stopping: s.link = Link::Stopping; break;
        }
        const auto running = link->runningSnapshot();
        // A click that waits for the engine already shows as the new server.
        if (m_wanted >= 0) s.link = Link::Connecting;
        int id = chosen();
        if (s.link == Link::Connecting) id = m_wanted >= 0 ? m_wanted : m_target >= 0 ? m_target : id;
        else if (running != nullptr) id = running->id;
        if (const auto found = serversById({id}); !found.isEmpty()) {
            s.serverId = id;
            s.server = found.first().name;
            s.flag = found.first().flag;
        }
        if (const auto profile = profiles().GetProfile(id)) {
            if (const auto group = groups().GetGroup(profile->gid)) s.subscription = subscriptionLabel(*group);
        }
        if (s.link == Link::On) {
            s.proof = m_proof;
            // Only what this connection has answered: a figure in the list may be from another day.
            s.latency = m_latency;
            s.since = m_since;
            s.restartNeeded = link->restartPending();
            // What runs, not what the lists say by now: a change waits for a reconnect.
            if (const auto route = Configs::dataManager->routesRepo->GetRouteProfile(Session::RunningRouteId()))
                s.selectedOnly = route->defaultOutboundID == Configs::directID && !route->useAllWhenEmpty() && !s.restartNeeded;
        }
        s.mode = m_mode;
        s.port = settings().disable_mixed_inbound ? tr("порт выключен") : DisplayAddress(LocalNetwork::InboundConnectHost(), settings().inbound_socks_port);
        s.error = m_error;
        const auto guard = Sys::KillSwitch::instance()->state();
        s.blocked = settings().kill_switch && guard == Sys::KillSwitch::State::Armed && s.link != Link::On;
        return s;
    }

    int EngineBackend::chosen() const {
        if (const auto running = connection()->runningSnapshot()) return running->id;
        const auto group = groups().GetGroup(subscription());
        if (!group) return -1;
        const auto rows = group->DisplayedProfiles();
        for (const int id : {m_chosen, connection()->lastProfileId(), settings().remember_id}) {
            if (id >= 0 && rows.contains(id)) return id;
        }
        return rows.isEmpty() ? -1 : rows.first();
    }

    void EngineBackend::choose(int id) {
        m_fastestGroup = -1;
        const auto state = connection()->connectionState();
        if (m_wanted < 0 && (state == Engine::ConnectionState::Idle || (state == Engine::ConnectionState::Stopping && m_stopAsked))) {
            m_chosen = id;
            m_error.clear();
            emit statusChanged();
            return;
        }
        connectTo(id);
    }

    void EngineBackend::connectTo(int id) {
        m_fastestGroup = -1;
        if (profiles().GetProfileBriefs({id}).isEmpty()) return emit notice(tr("Этого сервера уже нет в списке."), Tone::Bad);
        m_chosen = id;
        m_error.clear();
        m_stopAsked = false;
        if (!prepareMode()) return emit statusChanged();
        m_wanted = id;
        emit statusChanged();
        pump();
    }

    void EngineBackend::pump() {
        if (m_wanted < 0 || m_retryQueued) return;
        auto *link = connection();
        const auto state = link->connectionState();
        // Its end comes back here.
        if (state == Engine::ConnectionState::Connecting || state == Engine::ConnectionState::Stopping) return;
        const int id = std::exchange(m_wanted, -1);
        if (const auto running = link->runningSnapshot(); running != nullptr && running->id == id && !link->restartPending()) {
            emit statusChanged();
            return;
        }
        m_target = id;
        m_serial = link->nextStartSerial();
        link->start({id, true, m_serial});
    }

    void EngineBackend::onStarted(quint64 serial, int id, Engine::StartOutcome outcome, const QString &error) {
        using Outcome = Engine::StartOutcome;
        if (outcome == Outcome::Busy) {
            // Something else took the engine first; ask again shortly unless a newer click replaced this one.
            if (serial == m_serial && !m_retryQueued) {
                if (m_wanted < 0 && !m_stopAsked) m_wanted = id;
                m_retryQueued = true;
                QTimer::singleShot(200, this, [this] {
                    m_retryQueued = false;
                    pump();
                });
            }
            return;
        }
        if (outcome == Outcome::GeoAssetsMissing && !Engine::AssetUpdates::ClassifyGeoError(error).missingCategory)
            emit notice(tr("Загружаем списки адресов для этого сервера, потом Feno подключится сама."), Tone::Neutral);
        if (outcome == Outcome::Started) m_error.clear();
        else if (outcome != Outcome::Superseded && outcome != Outcome::Exiting && m_wanted < 0) m_error = explain(outcome, error);
        emit statusChanged();
        QTimer::singleShot(0, this, [this] { pump(); });
    }

    QString EngineBackend::explain(Engine::StartOutcome outcome, const QString &error) {
        using Outcome = Engine::StartOutcome;
        QString detail = error.trimmed().section('\n', 0, 0).simplified();
        if (detail.size() > 220) detail = detail.left(220) + QStringLiteral("…");
        const auto with = [&detail](const QString &text) { return detail.isEmpty() ? text : text + ' ' + detail; };
        switch (outcome) {
            case Outcome::NotFound: return tr("Этого сервера уже нет. Выберите другой.");
            case Outcome::GroupUnavailable: return tr("Подписка этого сервера в архиве. Выберите другой сервер.");
            case Outcome::KillSwitchInactive: return with(tr("Защита от обрыва не включилась, поэтому подключение остановлено."));
            case Outcome::CoreUnavailable: return tr("Ядро не отвечает. Попробуйте ещё раз через пару секунд.");
            case Outcome::BuildFailed: return with(tr("Настройки сервера не подошли."));
            case Outcome::ExtraCoreBlocked: return tr("Защита от обрыва не пропустила дополнительное ядро.");
            case Outcome::GeoAssetsMissing: return tr("Для правил этого сервера нужны файлы geoip и geosite.");
            case Outcome::StrictRouteUnavailable: return tr("Windows не включила защиту от утечки DNS. Её можно выключить на странице «Настройки».");
            case Outcome::TunFailed: return with(tr("Не удалось создать сетевой адаптер."));
            default: return with(tr("Сервер не запустился."));
        }
    }

    void EngineBackend::disconnectNow() {
        m_fastestGroup = -1;
        m_wanted = -1;
        m_stopAsked = true;
        m_error.clear();
        connection()->stop({.manual = true});
        emit statusChanged();
    }

    void EngineBackend::applyRestart() { connection()->applyPendingRestart(); }

    void EngineBackend::onState() {
        const auto state = connection()->connectionState();
        const auto running = connection()->runningSnapshot();
        const bool on = state == Engine::ConnectionState::Running && running != nullptr;
        if (on && (!m_wasOn || running->id != m_onId)) {
            m_wasOn = true;
            m_onId = running->id;
            m_since = QDateTime::currentSecsSinceEpoch();
            m_proof = Proof::Checking;
            m_latency = 0;
            m_probeTries = 0;
            m_setupWaits = 0;
            m_error.clear();
            forgetResults(m_onId);
            // The mixed port and the first handshake settle a moment after the start returns.
            QTimer::singleShot(250, this, [this, token = ++m_probe] {
                if (token == m_probe) probe();
            });
        } else if (!on && state != Engine::ConnectionState::Running) {
            if (m_wasOn && state == Engine::ConnectionState::Idle && !m_stopAsked && m_wanted < 0 && !settings().prepare_exit)
                m_error = tr("Соединение оборвалось.");
            if (m_wasOn) emit traffic(0, 0);
            m_wasOn = false;
            m_onId = -1;
            m_proof = Proof::None;
            ++m_probe;
        }
        emit statusChanged();
        if (m_wanted >= 0) QTimer::singleShot(0, this, [this] { pump(); });
    }

    // What was measured before this connection says nothing about it. The probe brings a new latency in a moment, the speed waits for a test.
    void EngineBackend::forgetResults(int id) {
        const auto profile = profiles().GetProfile(id);
        if (profile == nullptr) return;
        profile->SetLatency(0);
        profile->dl_speed.clear();
        profile->ul_speed.clear();
        using Column = Configs::ProfileColumn;
        profiles().SaveColumns({profile}, Configs::ProfileColumns(Column::Latency) | Column::Speed);
        emit serversChanged({id});
    }

    // One small request through the running server: only its answer proves that the connection works.
    void EngineBackend::probe() {
        const quint64 token = ++m_probe;
        if (m_proof != Proof::Answered) {
            m_proof = m_probeTries == 0 ? Proof::Checking : m_proof;
            emit statusChanged();
        }
        const QString url = settings().test_latency_url;
        const bool proxy = usesProxy(m_mode);
        using Setup = Engine::ConnectionManager::ProxySetup;
        const auto setup = connection()->proxySetup();
        // OS proxy configuration is asynchronous, especially on macOS.
        if (proxy && setup == Setup::Pending && m_setupWaits++ < 15) {
            QTimer::singleShot(1000, this, [this, token] {
                if (token == m_probe && m_wasOn) probe();
            });
            return;
        }
        m_setupWaits = 0;
        runOnNewThread([this, guard = QPointer<EngineBackend>(this), token, url, proxy, setup] {
            libcore::TestReq req;
            req.test_current = true;
            req.url = url.toStdString();
            bool ok = false;
            const auto reply = API::defaultClient->Test(&ok, req);
            int ms = ok && !reply.results.empty() ? reply.results[0].latency_ms.value() : 0;
            // Testing the outbound alone misses broken proxy configuration and a dead local port.
            if (proxy && ms > 0) {
                if (setup != Setup::Applied) ms = 0;
                else {
                    Http::Options options;
                    options.useProxy = true;
                    options.strictTls = true;
                    options.maxBytes = 1024 * 1024;
                    const auto response = Http::Get(url, options);
                    if (!response.error.isEmpty() || response.status < 200 || response.status >= 400) ms = 0;
                }
            }
            runOnUiThread([this, guard, token, ms, proxy] {
                if (!guard || token != m_probe || !m_wasOn) return;
                int next = 0;
                if (ms > 0) {
                    m_proof = Proof::Answered;
                    m_latency = ms;
                    m_probeTries = 0;
                    if (const auto profile = profiles().GetProfile(m_onId)) {
                        profile->SetLatency(ms);
                        profiles().SaveColumns({profile}, Configs::ProfileColumn::Latency);
                        emit serversChanged({m_onId});
                    }
                    if (proxy) next = 90000;
                } else {
                    // Ignore a single transient failure. Never claim a successful initial connection.
                    if (++m_probeTries >= 2) m_proof = Proof::Silent;
                    next = m_probeTries == 1 ? 3000 : m_probeTries == 2 ? 8000 : 30000;
                }
                if (next) QTimer::singleShot(next, this, [this, token] {
                    if (token == m_probe && m_wasOn) probe();
                });
                emit statusChanged();
            });
        });
    }

    void EngineBackend::onTraffic(const Stats::TrafficSample &sample) {
        if (!sample.coreRunning || !m_wasOn) return;
        emit traffic(sample.proxyDown, sample.proxyUp);
    }

    // ---- Mode ----

    void EngineBackend::storeMode(Mode mode) {
        m_mode = mode;
        if (settings().fenosa_mode == static_cast<int>(mode)) return;
        settings().fenosa_mode = static_cast<int>(mode);
        settings().Save();
    }

    // Something other than this window has changed the mode: a restart with rights, another program over the API.
    void EngineBackend::onModes() {
        const bool tun = settings().spmode_vpn, proxy = settings().spmode_system_proxy;
        if (m_applyingMode || (tun == m_seenTun && proxy == m_seenProxy)) return;
        m_seenTun = tun;
        m_seenProxy = proxy;
        storeMode(connectionMode(tun, proxy));
        if (m_wasOn) {
            m_proof = Proof::Checking;
            m_probeTries = 0;
            probe();
        }
        emit shieldChanged();
    }

    // A password no other program knows on the local port. Only where nothing has to type it in: Windows cannot pass one to a
    // system proxy, and a hand-configured program would need it.
    void EngineBackend::syncProxyPassword(Mode mode) {
        auto &s = settings();
        const bool ours = s.inbound_user.startsWith(QLatin1String(passwordOwner));
        if (s.inbound_auth && !ours) return;
        const bool want = s.fenosa_proxy_password && mode == Mode::WholePc;
        if (want == s.inbound_auth) return;
        Engine::SettingsService::Update([want](Configs::SettingsValues &values) {
            values.inbound_auth = want;
            values.inbound_user = want ? passwordOwner + QString::fromLatin1(RemoteApi::RandomBytes(6).toHex()) : QString();
            values.inbound_pass = want ? QString::fromLatin1(RemoteApi::RandomBytes(24).toHex()) : QString();
        });
    }

    bool EngineBackend::applyMode(Mode mode, bool reconnect) {
        auto *link = connection();
        m_applyingMode = true;
        const auto running = link->runningSnapshot();
        const Engine::ModeChange quiet{.save = true, .interactive = true, .restart = false};
        bool done = true;
        const bool tunBefore = settings().spmode_vpn;
        if (usesProxy(mode) && settings().disable_mixed_inbound) {
            link->setSystemProxy(true, quiet); // show the engine's disabled-port explanation
            done = false;
        } else {
            if (tunBefore != usesTun(mode)) link->setTun(usesTun(mode), quiet);
            done = settings().spmode_vpn == usesTun(mode);
            if (done && settings().spmode_system_proxy != usesProxy(mode))
                link->setSystemProxy(usesProxy(mode), quiet);
            done = done && settings().spmode_system_proxy == usesProxy(mode);
        }
        if (done) syncProxyPassword(mode);
        m_seenTun = settings().spmode_vpn;
        m_seenProxy = settings().spmode_system_proxy;
        m_applyingMode = false;
        // The system proxy switches on the spot; the network adapter belongs to the running configuration.
        if (done && reconnect && running != nullptr && (tunBefore != settings().spmode_vpn || link->restartPending())) {
            m_wanted = -1;
            m_target = running->id;
            m_serial = link->nextStartSerial();
            link->start({running->id, true, m_serial});
        }
        return done;
    }

    bool EngineBackend::prepareMode() {
        const bool ready = settings().spmode_vpn == usesTun(m_mode) &&
                           settings().spmode_system_proxy == usesProxy(m_mode) &&
                           !(usesProxy(m_mode) && settings().disable_mixed_inbound);
        if (ready) {
            if (connection()->connectionState() == Engine::ConnectionState::Idle) syncProxyPassword(m_mode);
            return true;
        }
        if (applyMode(m_mode, false)) return true;
        if (!settings().prepare_exit) m_error = usesProxy(m_mode) && settings().disable_mixed_inbound
            ? tr("Локальный порт выключен, поэтому работают только «Все приложения».")
            : tr("Не удалось включить «Все приложения». Проверьте права на создание сетевого адаптера.");
        return false;
    }

    void EngineBackend::setMode(Mode mode) {
        m_fastestGroup = -1;
        if (mode == m_mode) return;
        const Mode before = m_mode;
        // Stored first: the rights may come with a restart of the program, which then opens in the new mode.
        storeMode(mode);
        if (!applyMode(mode, true) && !settings().prepare_exit) {
            storeMode(before);
            emit notice(tr("Не удалось применить режим. Сохранены прежние настройки."), Tone::Bad);
        } else if (m_wasOn) {
            m_proof = Proof::Checking;
            m_probeTries = 0;
            probe();
        }
        emit statusChanged();
        emit shieldChanged();
    }

    // ---- Tests ----

    void EngineBackend::testLatency(const QList<int> &ids, bool connectFastest) {
        if (ids.isEmpty()) return;
        auto *tests = Engine::host()->tests();
        if (m_test.kind != Test::Kind::None || tests->isRunning()) return emit notice(tr("Другая проверка ещё идёт."), Tone::Neutral);
        m_fastestGroup = connectFastest ? subscription() : -1;
        const auto fresh = std::make_shared<QSet<int>>();
        m_test = {Test::Kind::Latency, 0, static_cast<int>(ids.size()), {}, {}, false};
        emit testChanged();
        tests->runUrlTests(ids, [guard = QPointer<EngineBackend>(this), ids, fresh] {
            runOnUiThread([guard, ids, fresh] {
                if (guard) guard->finishTest(Test::Kind::Latency, ids, *fresh);
            });
        }, false, [fresh](const auto &profile) { fresh->insert(profile->id); });
    }

    void EngineBackend::testSpeed(int id) {
        const auto found = serversById({id});
        if (found.isEmpty()) return;
        auto *tests = Engine::host()->tests();
        if (m_test.kind != Test::Kind::None || tests->isRunning()) return emit notice(tr("Другая проверка ещё идёт."), Tone::Neutral);
        const auto fresh = std::make_shared<QSet<int>>();
        m_test = {Test::Kind::Speed, 0, 1, found.first().name, {}, false};
        emit testChanged();
        const auto running = connection()->runningSnapshot();
        const bool current = running != nullptr && running->id == id;
        tests->runSpeedTests(current ? QList<int>{} : QList<int>{id}, current, [guard = QPointer<EngineBackend>(this), id, fresh] {
            runOnUiThread([guard, id, fresh] {
                if (guard) guard->finishTest(Test::Kind::Speed, {id}, *fresh);
            });
        }, false, [fresh](const auto &profile) { fresh->insert(profile->id); });
    }

    void EngineBackend::finishTest(Test::Kind kind, const QList<int> &ids, const QSet<int> &fresh) {
        const bool stopped = m_test.stopping || Engine::host()->tests()->stopRequested();
        const int autoGroup = std::exchange(m_fastestGroup, -1);
        m_test = {};
        {
            QMutexLocker lock(&m_liveLock);
            m_live = {};
        }
        emit testChanged();
        emit serversChanged(ids);
        if (kind == Test::Kind::Speed) {
            const auto found = serversById(ids);
            if (stopped) emit notice(tr("Проверка скорости остановлена."), Tone::Neutral);
            else if (!fresh.contains(ids.first())) emit notice(tr("Замер не завершён. Выберите доступный сервер и повторите проверку."), Tone::Bad);
            else if (found.isEmpty() || found.first().speed.isEmpty()) emit notice(tr("Нет данных о скорости. Проверьте пинг или выберите другой сервер."), Tone::Bad);
            else emit notice(tr("%1: %2").arg(found.first().name, found.first().speed), Tone::Good);
            return;
        }
        if (stopped) return emit notice(tr("Проверка задержки остановлена."), Tone::Neutral);
        int answered = 0, offline = 0, silent = 0;
        int best = -1, lowest = 0;
        for (const auto &brief : profiles().GetProfileBriefs(ids)) {
            // A skipped or cancelled probe can still have a low ping saved from a previous run.
            if (brief.latency == Configs::kLatencyInconclusive) { ++offline; continue; }
            if (!fresh.contains(brief.id)) continue;
            if (brief.gid == autoGroup && brief.latency > 0 && (best < 0 || brief.latency < lowest)) {
                lowest = brief.latency;
                best = brief.id;
            }
            if (brief.latency > 0 || brief.latency == Configs::kLatencyConnectOnly) ++answered;
            else if (brief.latency < 0) ++silent;
        }
        if (autoGroup >= 0 && subscription() == autoGroup) {
            if (best < 0) return emit notice(tr("Не удалось измерить пинг ни одного сервера. Подключение не изменено."), Tone::Bad);
            connectTo(best);
            return;
        }
        if (answered + silent + offline == 0) emit notice(tr("Проверка не запустилась. Попробуйте ещё раз."), Tone::Bad);
        else if (offline > 0 && answered == 0) emit notice(tr("Похоже, нет интернета: проверить серверы не вышло."), Tone::Bad);
        else emit notice(tr("Ответили %1 из %2").arg(answered).arg(ids.size()), answered > 0 ? Tone::Good : Tone::Bad);
    }

    void EngineBackend::stopTest() {
        m_fastestGroup = -1;
        if (m_test.kind == Test::Kind::None || m_test.stopping) return;
        m_test.stopping = true;
        emit testChanged();
        // Waits for the core's answer.
        runOnNewThread([] { Engine::host()->tests()->stop(); });
    }

    void EngineBackend::testPassStarted(Engine::TestKind kind, int total, const QList<int> &latencyIds) {
        emit latencyPending(latencyIds);
        {
            QMutexLocker lock(&m_liveLock);
            m_live = {};
            m_live.kind = kind == Engine::TestKind::Latency ? Test::Kind::Latency : kind == Engine::TestKind::Speed ? Test::Kind::Speed : Test::Kind::None;
            m_live.total = total;
        }
        queueTestUpdate();
    }

    void EngineBackend::testAnswered() {
        {
            QMutexLocker lock(&m_liveLock);
            ++m_live.done;
        }
        queueTestUpdate();
    }

    void EngineBackend::testEnded() {
        emit latencyPending({});
        {
            QMutexLocker lock(&m_liveLock);
            m_live = {};
        }
        queueTestUpdate();
    }

    void EngineBackend::queueTestUpdate() {
        if (m_flushQueued.exchange(true)) return;
        QMetaObject::invokeMethod(this, [this] {
            QTimer::singleShot(80, this, [this] {
                m_flushQueued = false;
                flushTest();
            });
        }, Qt::QueuedConnection);
    }

    void EngineBackend::flushTest() {
        Test live;
        {
            QMutexLocker lock(&m_liveLock);
            live = m_live;
        }
        // Ours ends in finishTest(); one started elsewhere has only these calls.
        if (live.kind == Test::Kind::None) {
            if (Engine::host()->tests()->isRunning() || m_test.kind == Test::Kind::None) return;
            m_test = {};
        } else {
            live.target = m_test.target;
            live.live = m_test.live;
            live.stopping = m_test.stopping;
            // A speed test counts its server when it begins.
            if (live.kind == Test::Kind::Speed) live.done = std::max(0, live.done - 1);
            m_test = live;
        }
        emit testChanged();
    }

    void EngineBackend::speedSampled(const libcore::SpeedTestResult &result) {
        if (m_test.kind != Test::Kind::Speed) return;
        const QString live = speeds(QString::fromStdString(result.dl_speed.value()), QString::fromStdString(result.ul_speed.value()));
        if (live.isEmpty() || live == m_test.live) return;
        m_test.live = live;
        emit testChanged();
    }

    void EngineBackend::testedProfilesChanged(const QList<int> &ids) {
        emit latencySettled(ids);
        emit serversChanged(ids);
    }

    // ---- Protection ----

    CheckOptions EngineBackend::checkOptions() const {
        const auto &s = settings();
        CheckOptions options;
        options.url = s.test_latency_url;
        options.timeoutMs = s.url_test_timeout_ms;
        options.parallel = s.test_concurrent;
        options.speedMs = s.speed_test_timeout_ms;
        options.autoUpdate = s.sub_auto_update >= 5;
        options.updateMinutes = std::clamp(std::abs(s.sub_auto_update), 5, 525600);
        options.respectServerInterval = s.sub_respect_server_interval;
        return options;
    }

    QString EngineBackend::saveCheckOptions(const CheckOptions &options) {
        const QUrl target(options.url.trimmed(), QUrl::StrictMode);
        if (!target.isValid() || target.host().isEmpty() || !target.userInfo().isEmpty()
            || (target.scheme() != "http" && target.scheme() != "https"))
            return tr("Введите полный адрес сайта с http:// или https:// без логина и пароля.");
        if (options.timeoutMs < 0 || options.timeoutMs > 60000)
            return tr("Введите время ожидания от 0 до 60 000 мс.");
        if (options.parallel < 0 || options.parallel > 499)
            return tr("Введите число серверов от 0 до 499.");
        if (options.speedMs < 1 || options.speedMs > 3600000)
            return tr("Введите таймаут замера скорости от 1 до 3 600 000 мс.");
        if (options.updateMinutes < 5 || options.updateMinutes > 525600)
            return tr("Введите интервал автообновления от 5 до 525 600 минут.");
        const auto refusal = Engine::SettingsService::Update([&options](Configs::SettingsValues &v) {
            v.test_latency_url = options.url.trimmed();
            v.url_test_timeout_ms = options.timeoutMs;
            v.test_concurrent = options.parallel;
            v.speed_test_timeout_ms = options.speedMs;
            v.sub_auto_update = options.autoUpdate ? options.updateMinutes : -options.updateMinutes;
            v.sub_respect_server_interval = options.respectServerInterval;
        });
        if (refusal) return refusalText(*refusal, tr("Не удалось сохранить параметры проверки."));
        return {};
    }

    Shield EngineBackend::shield() const {
        const auto &s = settings();
        Shield shield;
        shield.killSwitch = s.kill_switch;
        if (s.kill_switch && Sys::KillSwitch::instance()->state() == Sys::KillSwitch::State::Failed)
            shield.killSwitchProblem = tr("Не включилась: %1").arg(Sys::KillSwitch::instance()->failureText());
        shield.dnsGuard = s.vpn_strict_route;
        shield.randomPort = s.random_inbound_port;
        shield.proxyPassword = s.fenosa_proxy_password || s.inbound_auth;
        shield.lanOpen = s.inbound_address != QLatin1String("127.0.0.1") && s.inbound_address != QLatin1String("::1");
        shield.blockAds = s.adblock_enable;
        shield.httpsOnly = s.fenosa_https_only;
        shield.checkCertificates = !s.net_insecure && !s.skip_cert;
        shield.remoteControl = s.remote_api_enable;
        if (m_autoRun < 0) m_autoRun = AutoRun_IsEnabled() ? 1 : 0;
        shield.startWithSystem = m_autoRun == 1;
        shield.desktopPossible = DesktopShortcut::isPossible();
        shield.desktopShortcut = shield.desktopPossible && DesktopShortcut::exists();
        shield.resume = s.remember_enable;
        shield.ipv6 = s.vpn_ipv6;
        shield.startHidden = s.start_minimal;
        shield.animations = s.ui_animations;
        shield.trayAvailable = !s.disable_tray && QSystemTrayIcon::isSystemTrayAvailable();
        return shield;
    }

    void EngineBackend::setShield(ShieldItem item, bool on) {
        const auto store = [this](const std::function<void(Configs::SettingsValues &)> &edit) {
            if (const auto refusal = Engine::SettingsService::Update(edit)) {
                emit notice(refusalText(*refusal, tr("Не удалось сохранить настройку.")), Tone::Bad);
            } else {
                return;
            }
            emit shieldChanged();
        };
        switch (item) {
            case ShieldItem::KillSwitch:
                if (!on) return store([](auto &v) { v.kill_switch = false; });
                return ask(m_window, tr("Включить защиту от обрыва?"),
                           tr("Пока она включена, интернет на этом компьютере работает только через Feno. Если вы отключитесь, сеть остановится, пока вы не выключите защиту.\n\n"
                              "Нужны права администратора."),
                           tr("Включить"), false,
                           [this, store] {
                               if (!connection()->ensureTunPrivileges(true)) {
                                   emit notice(tr("Разрешите права администратора и включите защиту ещё раз."), Tone::Neutral);
                                   emit shieldChanged();
                                   return;
                               }
                               store([](auto &v) { v.kill_switch = true; });
                           },
                           [this] { emit shieldChanged(); });
            case ShieldItem::DnsGuard: return store([on](auto &v) { v.vpn_strict_route = on; });
            case ShieldItem::RandomPort: return store([on](auto &v) { v.random_inbound_port = on; });
            case ShieldItem::ProxyPassword:
                store([on](auto &v) {
                    v.fenosa_proxy_password = on;
                    if (on) return;
                    v.inbound_auth = false;
                    v.inbound_user.clear();
                    v.inbound_pass.clear();
                });
                if (on) syncProxyPassword(m_mode);
                return;
            case ShieldItem::LanOpen: return store([on](auto &v) { v.inbound_address = on ? QStringLiteral("::") : QStringLiteral("127.0.0.1"); });
            case ShieldItem::BlockAds: return store([on](auto &v) { v.adblock_enable = on; });
            case ShieldItem::HttpsOnly: return store([on](auto &v) { v.fenosa_https_only = on; });
            case ShieldItem::CheckCertificates:
                return store([on](auto &v) {
                    v.net_insecure = !on;
                    if (on) v.skip_cert = false;
                });
            case ShieldItem::RemoteControl:
                return store([on](auto &v) {
                    v.remote_api_enable = on;
                    if (on && RemoteApi::KeyFromText(v.remote_api_key).isEmpty()) v.remote_api_key = RemoteApi::KeyToText(RemoteApi::GenerateKey());
                });
            case ShieldItem::StartWithSystem: {
                QString error;
                if (!AutoRun_SetEnabled(on, &error)) emit notice(tr("Система не сохранила автозапуск. %1").arg(error), Tone::Bad);
                m_autoRun = -1;
                emit shieldChanged();
                return;
            }
            case ShieldItem::DesktopShortcut: {
                const auto error = on ? DesktopShortcut::create() : DesktopShortcut::remove();
                if (!error.isEmpty()) emit notice((on ? tr("Не удалось создать ярлык. %1") : tr("Не удалось убрать ярлык. %1")).arg(error), Tone::Bad);
                emit shieldChanged();
                return;
            }
            case ShieldItem::Resume: return store([on](auto &v) { v.remember_enable = on; });
            case ShieldItem::Animations: return store([on](auto &v) { v.ui_animations = on; });
            case ShieldItem::StartHidden:
                if (on && (settings().disable_tray || !QSystemTrayIcon::isSystemTrayAvailable())) {
                    emit notice(tr("Для запуска в фоне нужен значок Feno в области уведомлений."), Tone::Neutral);
                    emit shieldChanged();
                    return;
                }
                return store([on](auto &v) { v.start_minimal = on; });
            case ShieldItem::Ipv6: return store([on](auto &v) { v.vpn_ipv6 = on; });
        }
    }

    // ---- The rest ----

    int EngineBackend::scheme() const { return std::clamp(settings().fenosa_scheme, 0, 2); }

    void EngineBackend::setScheme(int scheme) {
        static constexpr Qt::ColorScheme schemes[] = {Qt::ColorScheme::Unknown, Qt::ColorScheme::Light, Qt::ColorScheme::Dark};
        scheme = std::clamp(scheme, 0, 2);
        if (settings().fenosa_scheme != scheme) {
            settings().fenosa_scheme = scheme;
            settings().Save();
        }
        // The title bar and the dialogs of the system follow it too.
        QGuiApplication::styleHints()->setColorScheme(schemes[scheme]);
    }

    QWidget *EngineBackend::makeRoutes(bool viaVpn, QWidget *parent) { return makeFenosaRoutes(viaVpn, parent); }

    void EngineBackend::openSection(Section section) {
        switch (section) {
            case Section::Rules: return openRulesAndDns(m_window);
            case Section::Performance: return openPerformance(m_window);
            case Section::LocalAccess: return openLocalAccess(m_window);
            case Section::Codes: return openCodes(m_window);
            case Section::Backups: return openBackups(m_window);
            case Section::Diagnostics: return openDiagnostics(m_window);
        }
    }

    QString EngineBackend::version() const { return QStringLiteral(FENOSA_VERSION); }
} // namespace Fenosa
