// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Questions.h"

#include "include/base/App.h"
#include "include/base/Dialogs.h"
#include "include/base/Log.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/engine/EngineHost.h"
#include "include/engine/app/ExitController.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/session/Core.h"
#include "include/sys/KillSwitch.hpp"
#include "include/ui/fenosa/SignIn.h"

#include <QTimer>

#include <utility>

#if defined(Q_OS_WIN)
#include "include/sys/CoreElevation.hpp"
#elif defined(Q_OS_MACOS)
#include "include/sys/macos/MacOS.h"
#else
#include "include/sys/linux/LinuxCap.h"
#endif

namespace Fenosa {
    using Engine::ExitReason;

    namespace {
        QString withError(const QString &text, const QString &error) {
            return error.isEmpty() ? text : text + QStringLiteral("\n\n") + Questions::tr("Ошибка: %1").arg(error);
        }

        // It runs with the new rights, and what was connected connects again.
        void restartCore() { Engine::host()->supervisor()->killForPrivilegeChange(); }
    }

    Questions::Questions(QWidget *window, Exit exit) : m_window(window), m_exit(std::move(exit)) {}

    void Questions::ask(const QString &kind, const Question::Text &text, std::function<void(bool agreed)> answered) {
        if (const auto &open = m_open[kind]; open != nullptr && open->isVisible()) {
            answered(false);
            return;
        }
        auto *question = new Question(m_window, text, [answered = std::move(answered)](Question::Answer answer) {
            answered(answer == Question::Answer::Yes);
        });
        m_open[kind] = question;
        question->present();
    }

    void Questions::tell(const QString &kind, const QString &title, const QString &body) const { Fenosa::tell(m_window, kind, title, body); }

    void Questions::geoAssetMissingCategory(const QString &contextName, const QString &needed, const QString &whichFile) {
        tell(QStringLiteral("geoCategory"), tr("В базе адресов нет нужного списка"),
             tr("Серверу «%1» нужен список «%2», а в файле %3 его нет.\n\n"
                "Загрузить тот же файл ещё раз не поможет: в нём просто нет этого списка. Сообщите об этом тому, кто дал вам подписку.")
                 .arg(contextName, needed, whichFile));
    }

    void Questions::confirmGeoAssetDownload(const QString &contextName, std::function<void(bool download)> answered) {
        ask(QStringLiteral("geoDownload"),
            {.title = tr("Загрузить базу адресов?"),
             .body = tr("Серверу «%1» нужны списки адресов по странам и сайтам: файлы geoip.dat и geosite.dat. Их пока нет на этом компьютере.").arg(contextName),
             .yes = tr("Загрузить")},
            std::move(answered));
    }

    void Questions::geoAssetDownloadFinished(const QString &error) {
        if (error.isEmpty()) tell(QStringLiteral("geoDone"), tr("База адресов загружена"), tr("Теперь подключитесь ещё раз."));
        else tell(QStringLiteral("geoDone"), tr("Не удалось загрузить базу адресов"), error);
    }

    void Questions::killSwitchProblem() {
        auto *guard = Sys::KillSwitch::instance();
        if (guard->state() != Sys::KillSwitch::State::Failed) return;
        const bool needsRights = guard->failedForPrivileges();
        // The guard blocks, and the core cannot join it: neither another try nor more rights would change that.
        const bool isBlocking = guard->failedForIdentity();
#ifdef Q_OS_WIN
        // Only an administrator's own account can grant the core, and a grant without effect is not cured by a second one.
        const bool asAdministrator = needsRights && (!Sys::CoreElevation::CanGrant() || Sys::CoreElevation::GrantIneffective());
#else
        const bool asAdministrator = false;
#endif
        const auto title = isBlocking ? tr("Защита от обрыва не пропускает интернет") : tr("Защита от обрыва не работает");
        const int kind = (needsRights ? 1 : 0) + (isBlocking ? 2 : 0);
        if (m_killSwitch != nullptr) {
            if (m_killSwitchKind == kind) {
                m_killSwitch->setText(title, guard->failureText());
                return;
            }
            m_killSwitch->close();
        }

        Question::Text text{.title = title, .body = guard->failureText()};
        const auto off = tr("Выключить защиту");
        if (isBlocking) {
            text.yes = off;
        } else {
            text.yes = !needsRights ? tr("Попробовать снова") : asAdministrator ? tr("Перезапустить с правами") : tr("Дать права");
            text.other = off;
        }
        m_killSwitchKind = kind;
        m_killSwitch = new Question(m_window, text, [=, this](Question::Answer answer) {
            if (answer == Question::Answer::No) return;
            auto *connection = Engine::host()->connection();
            if (isBlocking || answer == Question::Answer::Other) connection->disableKillSwitch();
            else if (!needsRights) Sys::KillSwitch::instance()->apply();
            else if (asAdministrator) m_exit(ExitReason::RestartElevated, false);
            // Without the rights yet, the core starts again once it has them, and the guard is tried again then.
            else if (connection->ensureTunPrivileges(true, true)) Sys::KillSwitch::instance()->apply();
        });
        m_killSwitch->present();
    }

    void Questions::killSwitchProblemResolved() {
        if (m_killSwitch != nullptr) m_killSwitch->close();
    }

    void Questions::extraCoreNotPermitted() {
        tell(QStringLiteral("extraCore"), tr("Сервер не запущен"),
             tr("Этому серверу нужна отдельная программа, а защита от обрыва не смогла её пропустить. Подробности есть в журнале."));
    }

    void Questions::startFailed(const Engine::StartRequest &, Engine::StartOutcome, const QString &title, const QString &error) {
        // The page says it next to the power button.
        if (m_window->isVisible() && !m_window->isMinimized()) return;
        tell(QStringLiteral("start"), title, error);
    }

    void Questions::strictRouteUnavailable(const QString &error) {
        tell(QStringLiteral("strictRoute"), tr("Windows не включила защиту от утечек DNS"),
             withError(tr("Поэтому Feno не подключилась. Перезагрузите компьютер и попробуйте ещё раз.\n\n"
                          "Если не поможет, выключите «Защиту от утечек DNS» в настройках. Тогда адреса сайтов, которые вы открываете, "
                          "может увидеть ваш провайдер."),
                       error));
    }

    void Questions::offerCoreReset(const QString &error, std::function<void(bool reset)> answered) {
        ask(QStringLiteral("coreReset"),
            {.title = tr("Не удалось включить VPN для всего компьютера"),
             .body = withError(tr("Можно перезапустить ядро и попробовать ещё раз. Открытые соединения при этом закроются."), error),
             .yes = tr("Перезапустить ядро"),
             .danger = true},
            std::move(answered));
    }

    void Questions::offerLeftoverTunAdapterRetry(const QString &error, std::function<void(bool retry)> answered) {
        ask(QStringLiteral("leftover"),
            {.title = tr("Windows ещё держит прошлое подключение"),
             .body = withError(tr("Оно закрылось не до конца. Обычно помогает подключиться ещё раз, а если нет, перезагрузите компьютер."), error),
             .yes = tr("Подключиться снова")},
            std::move(answered));
    }

    void Questions::stopFailed(const QString &error) { tell(QStringLiteral("stop"), tr("Не удалось отключиться"), error); }

    Engine::SlowOperation Questions::slowOperation(Engine::SlowOperationKind kind, int delayMs) {
        auto *clock = new QTimer(this);
        clock->setSingleShot(true);
        const auto question = std::make_shared<QPointer<Question>>();
        connect(clock, &QTimer::timeout, this, [this, kind, question] {
            const bool isStart = kind == Engine::SlowOperationKind::Start;
            *question = new Question(m_window,
                                     {.title = isStart ? tr("Подключение идёт слишком долго") : tr("Отключение идёт слишком долго"),
                                      .body = tr("Можно подождать ещё или перезапустить Feno."),
                                      .yes = tr("Перезапустить"),
                                      .no = tr("Подождать"),
                                      .danger = true},
                                     [](Question::Answer answer) {
                                         if (answer == Question::Answer::Yes) AskWindow(WindowRequest::RestartProgram, {});
                                     });
            (*question)->present();
        });
        clock->start(delayMs);
        return Engine::SlowOperation([timer = QPointer(clock), question] {
            if (timer != nullptr) timer->deleteLater();
            if (*question != nullptr) (*question)->close();
        });
    }

    void Questions::offerRestartAsAdministrator(const QString &why) {
        ask(QStringLiteral("administrator"),
            {.title = tr("Перезапустить от имени администратора?"), .body = why, .yes = tr("Перезапустить")}, [this](bool agreed) {
                if (agreed) m_exit(ExitReason::RestartWithTun, false);
            });
    }

    bool Questions::requestCorePrivileges(bool confirmed) {
#if defined(FENOSA_ELEVATION_HINT)
        Q_UNUSED(confirmed)
        tell(QStringLiteral("rights"), tr("Нужны права администратора"),
             tr("Эта установка не может дать их сама.") + QStringLiteral("\n\n") + QString::fromUtf8(FENOSA_ELEVATION_HINT));
        return false;
#else
        QString why = tr("VPN для всего компьютера и защита от обрыва работают, только когда у ядра есть права администратора.");
#if defined(Q_OS_WIN)
        if (Sys::CoreElevation::GrantIneffective()) {
            offerRestartAsAdministrator(tr("Права ядру выданы, но не подействовали. Причина есть в журнале."));
            return false;
        }
        if (!Sys::CoreElevation::CanGrant()) {
            offerRestartAsAdministrator(why);
            return false;
        }
        why += tr(" Их нужно дать один раз, Windows спросит подтверждение. Сама Feno останется без них.");
#elif defined(Q_OS_MACOS)
        if (Core::HasRightsOfItsOwn()) {
            restartCore();
            return true;
        }
        why += tr(" Их нужно дать один раз: macOS спросит пароль от вашего Мака. Feno его не видит.");
#else
        if (!Linux_HavePkexec()) {
            tell(QStringLiteral("rights"), tr("Нужны права администратора"), tr("Установите pkexec: Feno просит права через него."));
            return false;
        }
        why += tr(" Их нужно дать один раз.");
#endif
        if (confirmed) {
            grantRights();
            return false;
        }
        ask(QStringLiteral("rights"), {.title = tr("Дать ядру права администратора?"), .body = why, .yes = tr("Дать права")}, [this](bool agreed) {
            if (agreed) grantRights();
        });
        return false;
#endif
    }

    void Questions::grantRights() {
#if defined(Q_OS_WIN)
        Sys::CoreElevation::GrantAsync(this, [this](int code) {
            const auto result = Sys::CoreElevation::ResultText(code);
            const auto line = QStringLiteral("rights for the core: ") + result;
            if (code == Sys::CoreElevation::HelperOk) {
                LOG_INFO(line);
                rightsGiven();
            } else if (code == -1) { // the user said no to Windows
                LOG_INFO(line);
            } else {
                LOG_WARN(line);
                offerRestartAsAdministrator(result);
            }
        });
#elif defined(Q_OS_MACOS)
        // The first answer decides: a second window with the password would only confuse.
        if (std::exchange(m_isAskingMacOS, true)) return;
        runOnNewThread([self = QPointer(this)] {
            const auto core = Core::ProgramPath();
            // The order matters: a change of the owner takes the second right away.
            const int code = Mac_RunAsAdministrator(tr("Feno просит права администратора для своего ядра. Они нужны, чтобы направить через VPN весь компьютер."),
                                                    {{QStringLiteral("/usr/sbin/chown"), QStringLiteral("root:wheel"), core},
                                                     {QStringLiteral("/bin/chmod"), QStringLiteral("u+s"), core}});
            const bool isGiven = code == 0 && Core::HasRightsOfItsOwn();
            runOnUiThread([self, code, isGiven] {
                if (self == nullptr) return;
                self->m_isAskingMacOS = false;
                if (isGiven) return self->rightsGiven();
                if (code == Mac_AdministratorDeclined) return;
                LogForUser(tr("Не удалось дать права ядру: код %1").arg(code));
                self->tell(QStringLiteral("rights"), tr("Не удалось дать права"),
                     tr("macOS не разрешила изменить ядро Feno. Проверьте, что программа лежит в папке «Программы» и что у вашей учётной записи есть права администратора."));
            });
        });
#else
        runOnNewThread([self = QPointer(this)] {
            const auto run = [](const QString &program, const QStringList &arguments) {
                const int code = Linux_RunAsRoot(program, arguments);
                if (code != 0) LogForUser(tr("Не удалось дать права ядру: %1 %2, код %3").arg(program, arguments.join(u' ')).arg(code));
                return code == 0;
            };
            // The order matters: a change of the owner takes the second right away.
            run(QStringLiteral("chown"), {QStringLiteral("root:root"), Core::ProgramPath()});
            if (run(QStringLiteral("chmod"), {QStringLiteral("u+s"), Core::ProgramPath()})) runOnUiThread([self] {
                if (self != nullptr) self->rightsGiven();
            });
        });
#endif
    }

    void Questions::rightsGiven() {
        restartCore();
        tell(QStringLiteral("rights"), tr("Права выданы"), tr("Теперь подключитесь ещё раз."));
    }

    void Questions::systemProxyNeedsMixedInbound() {
        tell(QStringLiteral("proxy"), tr("Системный прокси не включён"), tr("Для него нужен локальный порт, а он выключен."));
    }

    bool Questions::vpnPromptOpen() const { return m_signIn != nullptr; }

    void Questions::openSignIn(SignIn *dialog) {
        m_signIn = dialog;
        dialog->show();
        // Somebody waits for the answer, and the time for it is short.
        ActivateWindow(dialog);
    }

    void Questions::vpnChallenge(const VpnAuthChallenge &challenge) {
        openSignIn(new SignIn(m_window, Engine::host()->vpnAuth(), challenge));
    }

    void Questions::vpnCredentialsRejected(int, const VpnAuthChallenge &challenge,
                                           const std::function<void(const QString &username, const QString &password)> &retryWith) {
        openSignIn(new SignIn(m_window, Engine::host()->vpnAuth(), challenge, retryWith));
    }

    void Questions::offerVpnSignInRestart(const QString &endpointName, const QString &error, std::function<void(bool restart)> answered) {
        ask(QStringLiteral("signInAgain"),
            {.title = tr("%1 не принял вход").arg(endpointName),
             .body = withError(tr("Всё, что идёт через него, не работает. Если подключиться заново, Feno войдёт с новым кодом, "
                                  "но открытые соединения закроются."),
                               error),
             .yes = tr("Подключиться заново"),
             .no = tr("Не сейчас"),
             // It can come up while somebody is typing.
             .danger = true},
            std::move(answered));
    }

    void Questions::vpnChallengesCleared() {
        if (m_signIn != nullptr) m_signIn->close();
        if (const auto &question = m_open[QStringLiteral("signInAgain")]; question != nullptr) question->close();
    }

    void Questions::settingsNeedTunRestart() {
        tell(QStringLiteral("tunSettings"), tr("Настройки сохранены"), tr("Они заработают после нового подключения."));
    }

    bool Questions::confirmRestartProgram() {
        ask(QStringLiteral("restart"),
            {.title = tr("Перезапустить Feno?"), .body = tr("Новые настройки заработают после перезапуска."), .yes = tr("Перезапустить"), .no = tr("Позже")},
            [](bool agreed) {
                if (agreed) AskWindow(WindowRequest::RestartProgram, {});
            });
        return false; // the answer comes later, and takes the same way as every other restart
    }

    void Questions::testSessionBusy(const QString &text) { tell(QStringLiteral("test"), tr("Проверка уже идёт"), text); }

    void Questions::exitProgram(ExitReason reason, bool unattended) { m_exit(reason, unattended); }
} // namespace Fenosa
