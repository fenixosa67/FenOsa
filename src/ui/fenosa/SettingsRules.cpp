// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Settings.h"

#include "include/configs/DnsAddress.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/services/GroupService.h"
#include "include/engine/services/RouteService.h"
#include "include/engine/services/SettingsService.h"
#include "include/routing/RemoteRoutes.h"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Refusal.h"
#include "include/ui/fenosa/Sheet.h"

#include <QCheckBox>
#include <QLineEdit>

namespace Fenosa {
    namespace {
        // The sets of rules, and which of them is in use.
        class RuleSets final : public QObject {
        public:
            explicit RuleSets(Sheet *sheet) : QObject(sheet), m_sheet(sheet) {
                sheet->group(tr("Набор правил"));
                sheet->hint(tr("Набор решает, что идёт через VPN, а что напрямую. Правила со страниц «Через VPN» и «Без VPN» записываются в тот набор, "
                               "который сейчас используется."));
                m_choice = sheet->choice(tr("Использовать"), {}, -1);

                const auto group = Configs::dataManager->groupsRepo->GetGroup(Configs::Settings().current_group);
                if (group != nullptr && group->route_id >= 0) {
                    if (const auto own = Configs::dataManager->routesRepo->GetRouteProfile(group->route_id); own != nullptr) {
                        m_ownGroup = group->id;
                        m_own = sheet->tick(tr("У подписки «%1» свои правила").arg(group->name), true,
                                            tr("Сейчас для неё действует набор «%1». Снимите отметку, чтобы и для неё действовал выбранный выше.").arg(titleOf(*own)));
                    }
                }

                m_refresh = sheet->button(tr("Обновить из интернета"));
                m_remove = sheet->button(tr("Удалить набор"));
                connect(m_refresh, &QPushButton::clicked, this, [this] {
                    Routing::UpdateAllFromWeb();
                    m_sheet->say(tr("Наборы обновляются. Чем это закончилось, видно в журнале на странице «Диагностика»."), false);
                });
                connect(m_remove, &QPushButton::clicked, this, [this] { askToRemove(); });
                connect(m_choice, &Choice::picked, this, [this] { showButtons(); });
                connect(Engine::EngineEvents::instance(), &Engine::EngineEvents::routesChanged, this, [this] { read(chosen()); });
                read(Configs::Settings().current_route_id);
            }

            QString save() {
                const int id = chosen();
                if (Configs::dataManager->routesRepo->GetRouteProfile(id) == nullptr) return tr("Этого набора правил больше нет. Выберите другой.");
                if (m_own != nullptr && !m_own->isChecked()) {
                    const auto group = Configs::dataManager->groupsRepo->GetGroup(m_ownGroup);
                    if (group != nullptr && group->route_id >= 0) {
                        group->route_id = -1;
                        // Otherwise the next update of the subscription would bring them back.
                        group->import_sub_route = false;
                        if (const auto refusal = Engine::GroupService::Save(group)) return refusalText(*refusal);
                    }
                }
                Engine::host()->connection()->chooseRoute(id);
                return {};
            }

        private:
            // The set every installation starts with has an English name in the database.
            static QString titleOf(const Configs::RouteProfile &route) {
                if (route.name.isEmpty()) return tr("Без названия");
                return route.name == QLatin1String("Default") ? tr("Обычный") : route.name;
            }

            [[nodiscard]] int chosen() const { return m_ids.value(m_choice->current(), -1); }

            void read(int wanted) {
                m_ids.clear();
                QStringList names;
                for (const auto &route : Configs::dataManager->routesRepo->GetAllRouteProfiles()) {
                    m_ids << route->id;
                    names << titleOf(*route);
                }
                const auto at = m_ids.indexOf(wanted);
                m_choice->setItems(names, int(at < 0 && !m_ids.isEmpty() ? 0 : at));
                showButtons();
            }

            void showButtons() {
                bool anyRemote = false;
                for (const auto &route : Configs::dataManager->routesRepo->GetAllRouteProfiles())
                    anyRemote |= route->isRemote && !route->remoteURL.trimmed().isEmpty();
                m_refresh->setVisible(anyRemote);
                m_remove->setVisible(m_ids.size() > 1);
            }

            void askToRemove() {
                const int id = chosen();
                const auto route = Configs::dataManager->routesRepo->GetRouteProfile(id);
                if (route == nullptr) return;
                ask(m_sheet, tr("Удалить набор «%1»?").arg(titleOf(*route)),
                    tr("Вместе с ним удалятся его правила для приложений и сайтов. Вернуть их нельзя."), tr("Удалить"), true, [this, id] {
                        if (const auto refusal = Engine::RouteService::Delete(id)) m_sheet->say(refusalText(*refusal));
                        else m_sheet->say(tr("Набор удалён."), false);
                        read(Configs::Settings().current_route_id);
                    });
            }

            Sheet *m_sheet;
            Choice *m_choice;
            QCheckBox *m_own = nullptr;
            int m_ownGroup = -1;
            QPushButton *m_refresh;
            QPushButton *m_remove;
            QList<int> m_ids;
        };
    } // namespace

    void openRulesAndDns(QWidget *window) {
        const auto &now = Configs::Settings();
        auto *sheet = new Sheet(window, QObject::tr("Правила и DNS"));
        auto *sets = new RuleSets(sheet);

        sheet->group(QObject::tr("Серверы DNS"));
        sheet->hint(QObject::tr("DNS превращает имена сайтов в адреса. Можно указать несколько серверов через запятую: ответит самый быстрый."));
        auto *remote = sheet->field(QObject::tr("Через VPN"), now.remote_dns, QStringLiteral("https://8.8.8.8/dns-query"));
        auto *direct = sheet->field(QObject::tr("Напрямую"), now.direct_dns, QStringLiteral("localhost"));
        sheet->hint(QObject::tr("Подходят адреса вида 1.1.1.1, https://…, tls://…, quic://… и localhost: это DNS вашей сети."));

        auto *follow = sheet->tick(QObject::tr("DNS по правилам"), now.enable_dns_routing,
                                   QObject::tr("Имена сайтов, которые открываются напрямую, спрашиваются у DNS «Напрямую», остальные идут через VPN."));
        auto *fake = sheet->tick(QObject::tr("Подставные адреса (FakeIP)"), now.fake_dns,
                                 QObject::tr("Сайты открываются чуть быстрее в режиме «Все приложения», но некоторые программы и игры с этим не работают."));

        QObject::connect(sheet->footerButton(QObject::tr("По умолчанию")), &QPushButton::clicked, sheet, [=] {
            const Configs::SettingsValues fresh;
            remote->setText(fresh.remote_dns);
            direct->setText(fresh.direct_dns);
            follow->setChecked(fresh.enable_dns_routing);
            fake->setChecked(fresh.fake_dns);
        });
        sheet->saveWith([=]() -> QString {
            for (auto *field : {remote, direct}) {
                const auto problem = Configs::DnsAddressListProblem(field->text());
                if (problem.isEmpty()) continue;
                field->setFocus();
                return QStringLiteral("DNS «%1»: %2").arg(field->accessibleName(), problem);
            }
            const auto refusal = Engine::SettingsService::Update(
                [&](Configs::SettingsValues &values) {
                    values.remote_dns = Configs::NormalizeDnsAddressList(remote->text());
                    values.direct_dns = Configs::NormalizeDnsAddressList(direct->text());
                    values.enable_dns_routing = follow->isChecked();
                    values.fake_dns = fake->isChecked();
                },
                {.interactive = true});
            if (refusal) return refusalText(*refusal, QObject::tr("Не удалось сохранить настройки."));
            return sets->save();
        });
        sheet->present({560, 0});
    }
} // namespace Fenosa

