// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Settings.h"

#include "include/api/remote/Protocol.hpp"
#include "include/database/DatabaseManager.h"
#include "include/engine/services/SettingsService.h"
#include "include/net/LocalNetwork.h"
#include "include/ui/fenosa/Refusal.h"
#include "include/ui/fenosa/Sheet.h"
#include "include/validation/Validation.h"

#include <QCheckBox>
#include <QLineEdit>

namespace Fenosa {
    namespace {
        QString withPort(const QString &host, int port) { return QStringLiteral("%1:%2").arg(host, QString::number(port)); }

        QString localAddress() {
            const auto host = LocalNetwork::InboundConnectHost();
            return host.contains(u':') && !host.startsWith(u'[') ? u'[' + host + u']' : host;
        }
    } // namespace

    // Which of these doors are open at all is decided by the switches on the page; here is what they look like from outside.
    void openLocalAccess(QWidget *window) {
        const auto &now = Configs::Settings();
        auto *sheet = new Sheet(window, QObject::tr("Локальный доступ"),
                                QObject::tr("Программы на этом компьютере могут ходить через FenOsa сами, если указать им этот адрес прокси. Он подходит и для SOCKS5, и для HTTP."));

        sheet->group(QObject::tr("Прокси FenOsa"));
        sheet->readable(QObject::tr("На этом компьютере"), withPort(localAddress(), now.inbound_socks_port));
        if (LocalNetwork::LanInboundEnabled()) {
            if (const auto lan = LocalNetwork::LanAddress(); !lan.isEmpty())
                sheet->readable(QObject::tr("Для других устройств"), withPort(lan, now.inbound_socks_port));
        }
        QLineEdit *port = nullptr;
        if (now.random_inbound_port) sheet->hint(QObject::tr("Порт меняется при каждом запуске: так решает «Случайный порт»."));
        else port = sheet->number(QObject::tr("Порт"), now.inbound_socks_port, 1, 65535);

        auto *auth = sheet->tick(QObject::tr("Спрашивать логин и пароль"), now.inbound_auth,
                                 QObject::tr("Без них прокси не пустит ни одну программу. Когда включён системный прокси, их будут спрашивать и браузеры."));
        auto *user = sheet->field(QObject::tr("Логин"), now.inbound_user);
        auto *pass = sheet->field(QObject::tr("Пароль"), now.inbound_pass);
        const auto follow = [=](bool on) {
            user->setEnabled(on);
            pass->setEnabled(on);
        };
        QObject::connect(auth, &QCheckBox::toggled, sheet, [=](bool on) {
            follow(on);
            if (!on) return;
            if (user->text().isEmpty()) user->setText(QStringLiteral("fenosa"));
            if (pass->text().isEmpty()) pass->setText(QString::fromLatin1(RemoteApi::RandomBytes(12).toHex()));
        });
        follow(now.inbound_auth);

        QLineEdit *apiPort = nullptr;
        QCheckBox *apiLan = nullptr;
        if (now.remote_api_enable) {
            sheet->group(QObject::tr("Управление из других программ"));
            sheet->hint(QObject::tr("Программа, которая знает адрес и ключ, может включать и выключать VPN и менять настройки. Не показывайте ключ тем, кому не доверяете."));
            sheet->readable(QObject::tr("Ключ"), now.remote_api_key);
            apiPort = sheet->number(QObject::tr("Порт управления"), now.remote_api_port, 1, 65535);
            apiLan = sheet->tick(QObject::tr("Управлять и с других устройств сети"), now.remote_api_lan);
            QObject::connect(sheet->button(QObject::tr("Сменить ключ")), &QPushButton::clicked, sheet, [sheet, window] {
                const auto refusal = Engine::SettingsService::Update(
                    [](Configs::SettingsValues &values) { values.remote_api_key = RemoteApi::KeyToText(RemoteApi::GenerateKey()); }, {.interactive = true});
                if (refusal) return sheet->say(refusalText(*refusal));
                sheet->reject();
                openLocalAccess(window);
            });
        }

        sheet->saveWith([=]() -> QString {
            const auto &now = Configs::Settings();
            for (auto *field : {port, apiPort}) {
                if (field == nullptr || field->hasAcceptableInput()) continue;
                field->setFocus();
                return QObject::tr("%1: нужно число от 1 до 65535.").arg(field->accessibleName());
            }
            const int proxyPort = port != nullptr ? Sheet::valueOf(port) : now.inbound_socks_port;
            const int controlPort = apiPort != nullptr ? Sheet::valueOf(apiPort) : now.remote_api_port;
            if (apiPort != nullptr && proxyPort == controlPort) return QObject::tr("Прокси и управлению нужны разные порты.");
            if (auth->isChecked() && (user->text().isEmpty() || pass->text().isEmpty())) return QObject::tr("Укажите логин и пароль.");

            const auto refusal = Engine::SettingsService::Update(
                [&](Configs::SettingsValues &values) {
                    values.inbound_socks_port = proxyPort;
                    values.inbound_auth = auth->isChecked();
                    values.inbound_user = auth->isChecked() ? user->text() : QString();
                    values.inbound_pass = auth->isChecked() ? pass->text() : QString();
                    // The page's switch means both, so it must not stay on when there is no password.
                    if (!auth->isChecked() && now.inbound_auth) values.fenosa_proxy_password = false;
                    if (apiPort == nullptr) return;
                    values.remote_api_port = controlPort;
                    values.remote_api_lan = apiLan->isChecked();
                },
                {.interactive = true});
            if (refusal) return refusalText(*refusal, QObject::tr("Не удалось сохранить настройки."));
            return {};
        });
        sheet->present({540, 0});
    }
} // namespace Fenosa
