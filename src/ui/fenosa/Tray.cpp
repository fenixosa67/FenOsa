// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Tray.h"

#include "include/base/Compatibility.h"
#include "include/database/DatabaseManager.h"
#include "include/database/OtpProfilesRepo.h"
#include "include/engine/EngineHost.h"
#include "include/engine/vpn/VpnAuthController.h"
#include "include/ui/fenosa/EngineBackend.h"
#include "include/ui/fenosa/Style.h"

#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QPixmap>

namespace Fenosa {
    namespace {
        constexpr int kMostServers = 15;

        // In a menu a single & would underline the next letter.
        QString asMenuText(QString name) { return name.replace(u'&', QStringLiteral("&&")); }

        // From the user's own set in the data folder.
        QIcon ownPicture(const QString &name) {
            // QIcon alone would also accept a damaged file.
            const QPixmap found(QStringLiteral("icons/") + name + QStringLiteral(".png"));
            return found.isNull() ? QIcon() : QIcon(found);
        }
    }

    Tray::Tray(EngineBackend *backend, QWidget *window) : QObject(window), m_backend(backend) {
        connect(backend, &Backend::statusChanged, this, &Tray::refresh);
        connect(Engine::host()->vpnAuth(), &Engine::VpnAuthController::exitStateChanged, this, &Tray::refresh);
        // Filled when it opens: codes and names are of that moment.
        connect(&m_menu, &QMenu::aboutToShow, this, &Tray::fillMenu);
        fillMenu(); // an empty menu does not open at all on some desktops
        m_icon.setContextMenu(&m_menu);
#ifndef Q_OS_MACOS // there a click opens the menu
        connect(&m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger) emit clicked();
        });
#endif
        refresh();
        applySettings();
    }

    bool Tray::isShown() const { return m_icon.isVisible() && QSystemTrayIcon::isSystemTrayAvailable(); }

    void Tray::applySettings() {
        m_icon.setVisible(!Configs::dataManager->settingsRepo->disable_tray);
        m_look = -1; // the pictures may be others
        refresh();
    }

    Tray::Look Tray::look() const {
        const auto status = m_backend->status();
        switch (status.link) {
            case Link::Off: return Look::Off;
            case Link::Connecting:
            case Link::Stopping: return Look::Connecting;
            case Link::On: break;
        }
        // What really is on, which may still differ from the mode that was picked.
        const auto &settings = *Configs::dataManager->settingsRepo;
        return settings.spmode_vpn ? Look::Tun : settings.spmode_system_proxy ? Look::Proxy : Look::Running;
    }

    QIcon Tray::picture(Look look, bool forTaskbar) const {
        static const QHash<Look, QString> names{{Look::Off, QStringLiteral("Off")},
                                                {Look::Connecting, QStringLiteral("Connecting")},
                                                {Look::Running, QStringLiteral("Feno")},
                                                {Look::Proxy, QStringLiteral("Proxy")},
                                                {Look::Tun, QStringLiteral("Tun")}};
        const auto &settings = *Configs::dataManager->settingsRepo;
        const auto name = names.value(look);
        if (settings.use_custom_icons) {
            if (forTaskbar && !settings.follow_status_in_taskbar) return QIcon(QStringLiteral(":/FenOsa/FenOsa.png"));
            QStringList candidates{name};
            // Sets made for an older version call this one differently, and may lack the one for connecting.
            if (look == Look::Running) candidates.append(QFileInfo(Compat::kOldRunningIcon).completeBaseName());
            if (look == Look::Connecting) candidates.append(names.value(Look::Off));
            for (const auto &candidate : std::as_const(candidates))
                if (const auto own = ownPicture(candidate); !own.isNull()) return own;
        }
#ifdef Q_OS_MACOS
        else if (settings.monochrome_tray_icon && !forTaskbar) {
            QIcon icon;
            icon.addFile(QStringLiteral(":/FenOsa/monochrome/%1.png").arg(name));
            icon.addFile(QStringLiteral(":/FenOsa/monochrome/%1@2x.png").arg(name));
            icon.setIsMask(true);
            return icon;
        }
#endif
        return QIcon(QStringLiteral(":/FenOsa/%1.png").arg(name));
    }

    void Tray::refresh() {
        // This is called several times a second during tests; the shell is told only about changes.
        if (const auto now = look(); m_look != int(now)) {
            m_look = int(now);
            m_icon.setIcon(picture(now, false));
#ifndef Q_OS_MACOS
            QApplication::setWindowIcon(picture(now, true));
#endif
        }

        const auto status = m_backend->status();
        QStringList lines{QStringLiteral("Feno")};
        if (status.blocked) lines[0] += tr(" · сеть заблокирована");
        else if (status.link == Link::Connecting) lines[0] += tr(" · подключаемся");
        else if (status.link == Link::Stopping) lines[0] += tr(" · отключаемся");
        else if (status.link == Link::On) lines[0] += usesTun(status.mode) ? tr(" · подключено, все приложения") : tr(" · подключено");
        else lines[0] += tr(" · отключено");
        if (status.link != Link::Off && !status.server.isEmpty()) lines.append(status.server);
        if (const auto exit = Engine::host()->vpnAuth()->exitStateText(); !exit.isEmpty()) lines.append(exit);
        if (const auto tip = lines.join(u'\n'); m_tip != tip) {
            m_tip = tip;
            m_icon.setToolTip(tip);
        }
    }

    void Tray::fillMenu() {
        m_menu.clear();
        for (auto *old : m_menu.findChildren<QMenu *>(Qt::FindDirectChildrenOnly)) old->deleteLater();

        const auto status = m_backend->status();
        if (status.link == Link::Off) {
            const int id = m_backend->chosen();
            auto *start = m_menu.addAction(status.server.isEmpty() ? tr("Подключиться") : tr("Подключиться: %1").arg(asMenuText(status.server)),
                                           this, [this, id] { m_backend->connectTo(id); });
            start->setEnabled(id >= 0);
        } else {
            auto *stop = m_menu.addAction(status.link == Link::On ? tr("Отключиться: %1").arg(asMenuText(status.server)) : tr("Отменить подключение"),
                                          this, [this] { m_backend->disconnectNow(); });
            stop->setEnabled(status.link != Link::Stopping);
        }
        if (status.restartNeeded) m_menu.addAction(tr("Применить изменения"), this, [this] { m_backend->applyRestart(); });
        addServers();

        m_menu.addSeparator();
        const auto addMode = [&](const QString &text, bool on, Mode other) {
            auto *action = m_menu.addAction(text, this, [this, other] { m_backend->setMode(other); });
            action->setCheckable(true);
            action->setChecked(on);
        };
        const bool proxy = usesProxy(status.mode), tun = usesTun(status.mode);
        addMode(tr("Системный прокси"), proxy, connectionMode(tun, !proxy));
        addMode(tr("Все приложения"), tun, connectionMode(!tun, proxy));

        m_menu.addSeparator();
        addCodes();
        m_menu.addAction(tr("Открыть Feno"), this, &Tray::showAsked);
        m_menu.addAction(tr("Проверить обновления…"), this, &Tray::updateAsked)->setObjectName("trayUpdate");
        m_menu.addAction(tr("Выйти из Feno"), this, &Tray::exitAsked);
    }

    void Tray::addServers() {
        const auto servers = m_backend->servers();
        if (servers.size() < 2) return;
        auto *list = m_menu.addMenu(tr("Сервер"));
        const int current = m_backend->chosen();
        // Favourites come first in the list, so they are here even when not everything fits.
        for (const auto &server : servers.first(std::min<qsizetype>(servers.size(), kMostServers))) {
            auto *action = list->addAction(asMenuText(server.name), this, [this, id = server.id] { m_backend->connectTo(id); });
            action->setCheckable(true);
            action->setChecked(server.id == current);
        }
        if (servers.size() <= kMostServers) return;
        list->addSeparator();
        list->addAction(tr("Весь список…"), this, &Tray::showAsked);
    }

    void Tray::addCodes() {
        const auto entries = Configs::dataManager->otpProfilesRepo->GetAllOtpProfiles();
        if (entries.isEmpty()) return;
        auto *codes = m_menu.addMenu(tr("Скопировать одноразовый код"));
        for (const auto &entry : entries) {
            // The code is made at the click: one written into the menu could be over by then.
            codes->addAction(asMenuText(entry->DisplayName()), this, [entry] { QGuiApplication::clipboard()->setText(entry->CurrentCode()); });
        }
        m_menu.addSeparator();
    }
} // namespace Fenosa
