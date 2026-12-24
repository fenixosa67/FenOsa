// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Import.h"

#include "include/base/Compatibility.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/entities/RouteSharing.h"
#include "include/engine/services/GroupService.h"
#include "include/engine/services/RouteService.h"
#include "include/routing/RemoteRoutes.h"
#include "include/subscription/AppLinks.h"
#include "include/ui/fenosa/Documents.h"
#include "include/ui/fenosa/EngineBackend.h"
#include "include/ui/fenosa/Refusal.h"
#include "include/ui/fenosa/Style.h"

#include <QMimeData>
#include <QPointer>
#include <QTimer>
#include <QUrl>

namespace Fenosa {
    namespace {
        bool looksLikeWebLink(const QString &text) {
            return text.startsWith(QLatin1String("https://"), Qt::CaseInsensitive) || text.startsWith(QLatin1String("http://"), Qt::CaseInsensitive);
        }

        bool isOneLine(const QString &text) { return !text.contains(u'\n'); }
    }

    Import::Import(QWidget *window, EngineBackend *backend, std::function<void()> toFront)
        : QObject(window), m_window(window), m_backend(backend), m_toFront(std::move(toFront)) {}

    void Import::open(const LaunchRequest &request) {
        for (const auto &one : request.links) link(one);
        if (!request.files.isEmpty()) files(request.files);
    }

    bool Import::canTake(const QMimeData &dropped) { return dropped.hasUrls() || dropped.hasText(); }

    void Import::drop(const QMimeData &dropped) {
        QStringList paths;
        for (const auto &url : dropped.urls())
            if (url.isLocalFile()) paths.append(url.toLocalFile());
        if (!paths.isEmpty()) files(paths);
        else if (dropped.hasText()) text(dropped.text());
    }

    void Import::link(const QString &link) {
        const QUrl url(link);
        const auto command = url.host().toLower();
        if (command == u"add") askAboutServers(link);
        else if (command == u"addsub") subscription(link);
        else if (command == u"remoteroute") askAboutRemoteRules(link);
        else if (command == u"route") askAboutRules(url.path().mid(1));
        else LogForUser(tr("Непонятная ссылка: %1").arg(command));
    }

    void Import::files(const QStringList &paths) {
        QStringList problems;
        QList<::Subscription::ImportFile> servers;
        for (const auto &path : paths) {
            const auto document = readDocument(path);
            if (!document.problem.isEmpty()) problems.append(document.problem);
            for (const auto &one : document.texts) {
                if (isOneLine(one) && Compat::isLink(one)) link(one);
                else if (!subscription(one)) servers.append({one, document.name});
            }
        }
        if (!servers.isEmpty()) addServers(servers);
        if (problems.isEmpty()) return;
        for (const auto &problem : std::as_const(problems)) LogForUser(problem);
        tell(m_window, QStringLiteral("files"), problems.size() == paths.size() ? tr("Ничего не добавлено") : tr("Добавлено не всё"),
             problems.join(u'\n'));
    }

    void Import::text(const QString &text, const QString &name) {
        const auto content = text.trimmed();
        if (content.isEmpty()) return;
        if (isOneLine(content) && Compat::isLink(content)) link(content);
        else if (!subscription(content)) addServers({{content, name}});
    }

    bool Import::subscription(const QString &text) {
        auto found = ::Subscription::OpenAppLink(text);
        if (found.isNone()) {
            if (!isOneLine(text) || !looksLikeWebLink(text)) return false;
            found.url = text;
        }
        m_toFront();
        if (found.url.isEmpty()) {
            tell(m_window, QStringLiteral("subscription"), tr("Подписка не добавлена"), found.refusal);
        } else {
            // Asks by itself, and downloads nothing before the answer.
            m_backend->addSubscription(found.url, found.name);
        }
        return true;
    }

    bool Import::showOwnServers() {
        auto &groups = *Configs::dataManager->groupsRepo;
        for (const int id : groups.GetGroupsTabOrder()) {
            const auto group = groups.GetGroup(id);
            if (group == nullptr || group->archive || !group->url.isEmpty()) continue;
            m_backend->showSubscription(id);
            return true;
        }
        int id = -1;
        if (const auto refusal = Engine::GroupService::Add({.name = tr("Мои серверы")}, &id)) {
            tell(m_window, QStringLiteral("servers"), tr("Серверы не добавлены"), refusalText(*refusal));
            return false;
        }
        m_backend->showSubscription(id);
        return true;
    }

    void Import::addServers(const QList<::Subscription::ImportFile> &files) {
        m_toFront();
        if (showOwnServers()) ::Subscription::updater()->ImportFiles(files);
    }

    void Import::askAboutServers(const QString &link) {
        ask({.title = tr("Добавить сервер?"),
             .body = tr("Его предлагает ссылка, которую вы открыли. Через этот сервер пойдёт ваш интернет, поэтому добавляйте его, "
                        "только если доверяете тому, кто дал ссылку."),
             .yes = tr("Добавить")},
            [this, link](bool) { addServers({{link, {}}}); });
    }

    void Import::askAboutRules(const QString &encoded) {
        using namespace Configs;
        const auto found = ImportRoute(encoded, SharedEndpoints::Count);
        if (found.profile == nullptr) {
            m_toFront();
            tell(m_window, QStringLiteral("rules"), tr("Правила не добавлены"), tr("Ссылку не удалось прочитать.") + u'\n' + found.error);
            return;
        }
        auto name = found.profile->name.trimmed();
        if (name.isEmpty()) name = tr("Правила из ссылки");
        auto body = tr("Набор «%1» решает, что идёт через VPN, а что напрямую. Выбрать его можно в настройках: «Правила и DNS».").arg(name);
        if (found.newEndpoints > 0)
            body += QStringLiteral("\n\n") + tr("Вместе с ним в ваш список серверов добавятся %1.")
                                                 .arg(plural(found.newEndpoints, tr("сервер"), tr("сервера"), tr("серверов")));
        if (!found.notes.isEmpty()) body += QStringLiteral("\n\n") + found.notes;
        ask({.title = tr("Добавить набор правил?"), .body = body, .yes = tr("Добавить правила")},
            [this, encoded, name, servers = found.newEndpoints, profile = found.profile](bool) {
                auto rules = profile;
                if (servers > 0) {
                    if (!showOwnServers()) return;
                    rules = ImportRoute(encoded, SharedEndpoints::Create).profile;
                    m_backend->reset();
                }
                if (rules == nullptr) return;
                rules->name = name;
                if (const auto refusal = Engine::RouteService::Add(rules))
                    tell(m_window, QStringLiteral("rules"), tr("Правила не добавлены"), refusalText(*refusal));
            });
    }

    void Import::askAboutRemoteRules(const QString &link) {
        const auto found = Configs::ImportRemoteRoutes(link);
        if (found.profiles.isEmpty()) {
            m_toFront();
            tell(m_window, QStringLiteral("rules"), tr("Правила не добавлены"),
                 found.error.isEmpty() ? tr("В ссылке нет ни одного адреса с правилами.") : found.error);
            return;
        }
        QStringList addresses;
        for (const auto &profile : found.profiles) addresses.append(profile->remoteURL);
        ask({.title = tr("Добавить наборы правил?"),
             .body = tr("Они решают, что идёт через VPN, а что напрямую, и загрузятся с этих адресов:") + QStringLiteral("\n\n") + addresses.join(u'\n'),
             .yes = tr("Добавить правила"),
             .option = tr("Обновлять их автоматически"),
             .optionOn = true},
            [profiles = found.profiles](bool update) {
                QList<std::shared_ptr<Configs::RouteProfile>> copies;
                for (const auto &profile : profiles) {
                    profile->autoUpdate = update;
                    if (const auto refusal = Engine::RouteService::Add(profile)) LogForUser(refusalText(*refusal));
                    // The profile itself is in use from now on, so the download fills a copy.
                    else copies.append(std::make_shared<Configs::RouteProfile>(*profile));
                }
                if (copies.isEmpty()) return;
                runOnNewThread([copies] {
                    for (const auto &copy : copies) {
                        const auto failed = [copy](const QString &why) { LogForUser(tr("Правила %1 не загружены: %2").arg(copy->remoteURL, why)); };
                        QString notes;
                        if (const auto error = Routing::UpdateFromWeb(copy, &notes); !error.isEmpty()) {
                            failed(error);
                            continue;
                        }
                        runOnUiThread([copy, failed] {
                            if (const auto refusal = Engine::RouteService::Save(copy)) failed(refusalText(*refusal));
                        });
                    }
                });
            });
    }

    void Import::ask(const Question::Text &question, std::function<void(bool option)> agreed) {
        m_questions.enqueue({question, std::move(agreed)});
        if (!m_isAsking) askNext();
    }

    void Import::askNext() {
        m_isAsking = !m_questions.isEmpty();
        if (!m_isAsking) return;
        m_toFront();
        const auto next = m_questions.dequeue();
        const auto dialog = std::make_shared<QPointer<Question>>();
        *dialog = new Question(m_window, next.text, [this, dialog, agreed = next.agreed](Question::Answer answer) {
            const bool option = *dialog != nullptr && (*dialog)->optionChecked();
            if (answer == Question::Answer::Yes) agreed(option);
            // The next one comes when this one is gone.
            QTimer::singleShot(0, this, &Import::askNext);
        });
        (*dialog)->present();
    }
} // namespace Fenosa
