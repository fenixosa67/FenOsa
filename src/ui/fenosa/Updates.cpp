// FenOsa · 2026-12-25 · GPL-3.0
#include "include/ui/fenosa/Updates.h"

#include "FenOsaVersion.h"
#include "include/base/Dialogs.h"
#include "include/base/Log.h"
#include "include/net/Http.h"
#include "include/session/Core.h"
#include "include/ui/fenosa/Question.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QNetworkReply>
#include <QProcess>
#include <QProgressDialog>
#include <QTemporaryDir>
#include <QTimer>

#include <utility>

namespace Fenosa {
    namespace {
        constexpr int pauseMs = 6 * 60 * 60 * 1000;
        constexpr int afterStartMs = 5000;
        constexpr qint64 largestSums = 64 * 1024;
        constexpr qint64 largestPackage = 512 * 1024 * 1024;

        QString package() {
#if defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
            return QStringLiteral("Feno-macos-arm64.zip");
#elif defined(Q_OS_MACOS) && defined(Q_PROCESSOR_X86_64)
            return QStringLiteral("Feno-macos-amd64.zip");
#elif defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
            return QStringLiteral("Feno-windows-amd64.zip");
#elif defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64)
            return QStringLiteral("Feno-linux-amd64.zip");
#else
            return {};
#endif
        }

        // The checks of an update bring their own releases.
        QString releases() {
            const auto other = qEnvironmentVariable("FENOSA_RELEASES");
            return other.isEmpty() ? QStringLiteral("https://github.com/fenixosa67/Feno-VPN-client/releases") : other;
        }

        bool looksByItself() {
            if (package().isEmpty()) return false;
            if (qEnvironmentVariableIsSet("FENOSA_RELEASES")) return true;
            return QApplication::platformName() != QLatin1String("offscreen") && !QCoreApplication::arguments().contains(QStringLiteral("-appdata"));
        }

        QNetworkReply *get(QNetworkAccessManager &network, const QString &url) {
            // Through the connection of the program where the system does not lead there anyway.
            network.setProxy(Http::RouteFor(false, true).proxy.value_or(QNetworkProxy(QNetworkProxy::DefaultProxy)));
            QNetworkRequest request{QUrl(url)};
            request.setRawHeader("User-Agent", "FenOsa/" FENOSA_VERSION);
            request.setTransferTimeout(30000);
            auto *reply = network.get(request);
            QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
            return reply;
        }

#ifdef Q_OS_UNIX
        // The rights of an administrator belong to the file of the core, and the update brings another file. The core that has them
        // passes them on, once it has seen the signature of the release. See core/internal/renewal.
        void passRightsOn(const QString &core, const QString &list) {
            if (!Core::HasRightsOfItsOwn()) return;
            constexpr int limitMs = 20000;
            QProcess old;
            old.setProcessChannelMode(QProcess::MergedChannels);
            old.start(Core::ProgramPath(), {QStringLiteral("--renew"), core, list});
            if (!old.waitForFinished(limitMs)) old.kill();
            LOG_INFO(QStringLiteral("rights for the new core: ") + QString::fromUtf8(old.readAll()).trimmed());
        }
#endif
    } // namespace

    Updates::Updates(QWidget *window, std::function<bool()> quit) : QObject(window), m_window(window), m_quit(std::move(quit)) {
        if (!looksByItself()) return;
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, &Updates::look);
        timer->start(pauseMs);
        QTimer::singleShot(afterStartMs, this, &Updates::look);
    }

    void Updates::setBusy(bool busy) {
        if (!busy) m_isInstalling = false;
        if (std::exchange(m_isBusy, busy) != busy) emit busyChanged(busy);
    }

    void Updates::lookNow() {
        if (m_question != nullptr) {
            m_question->present();
            return ActivateWindow(m_question);
        }
        if (m_isInstalling) return;
        m_isAsked = true;
        look();
    }

    void Updates::look() {
        if (m_isBusy || m_question != nullptr) return;
        if (!m_isAsked && (m_wasOffered || !m_window->isVisible() || m_window->isMinimized())) return;
        if (package().isEmpty()) return finish({}, tr("Для этой системы готовых сборок нет."));
        setBusy(true);
        const auto place = releases();
        auto *reply = get(m_network, place + QStringLiteral("/latest/download/SHA256SUMS"));
        const auto tag = std::make_shared<QString>();
        connect(reply, &QNetworkReply::redirected, this, [place, tag](const QUrl &address) {
            if (tag->isEmpty()) *tag = tagIn(address, place);
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, place, tag] {
            setBusy(false);
            const auto sums = reply->read(largestSums);
            if (reply->error() != QNetworkReply::NoError || tag->isEmpty()) {
                LOG_INFO(QStringLiteral("looking for a new version: ") + (tag->isEmpty() ? QStringLiteral("no release, ") : QString()) + reply->errorString());
                return finish({}, tr("Проверьте интернет и попробуйте ещё раз."));
            }
            finish(newerRelease(*tag, sums, QStringLiteral(FENOSA_VERSION), package(), place), {});
        });
    }

    void Updates::finish(const Release &found, const QString &problem) {
        const bool isAsked = std::exchange(m_isAsked, false);
        // Asked from the menu of the icon, the window may be behind others, and its answer with it.
        if (isAsked && m_window->isVisible()) ActivateWindow(m_window);
        if (!found.version.isEmpty()) {
            if (isAsked || m_window->isVisible()) offer(found);
        } else if (isAsked) {
            const bool isLatest = problem.isEmpty();
            tell(m_window, QStringLiteral("updates"), isLatest ? tr("У вас последняя версия") : tr("Не удалось проверить обновления"),
                 isLatest ? tr("Установлена Feno %1.").arg(QStringLiteral(FENOSA_VERSION)) : problem);
        }
    }

    void Updates::offer(const Release &release) {
        m_wasOffered = true;
        m_question = new Question(m_window,
                                  {.title = tr("Доступна Feno %1").arg(release.version),
                                   .body = tr("Загрузить обновление с GitHub? Приложение перезапустится, соединение на время прервётся. "
                                              "Настройки сохранятся."),
                                   .yes = tr("Обновить"),
                                   .no = tr("Позже")},
                                  [this, release](Question::Answer answer) {
                                      if (answer == Question::Answer::Yes) download(release);
                                  });
        m_question->present();
    }

    void Updates::failed() {
        setBusy(false);
        tell(m_window, QStringLiteral("updates"), tr("Не удалось обновить Feno"),
             tr("Проверьте соединение и права на запись в папку приложения. Текущая версия сохранена."));
    }

    void Updates::download(const Release &release) {
        setBusy(true);
        m_isInstalling = true;
        auto target = QCoreApplication::applicationDirPath();
#ifdef Q_OS_MACOS
        target = QDir::cleanPath(target + QStringLiteral("/../.."));
        if (!target.endsWith(QLatin1String(".app"))) return failed();
        const auto parent = QFileInfo(target).absolutePath();
#else
        const auto parent = target;
#endif
        const auto stage = std::make_shared<QTemporaryDir>(parent + QStringLiteral("/.fenosa-update-XXXXXX"));
        if (!stage->isValid()) return failed();
        const auto file = std::make_shared<QFile>(stage->filePath(QStringLiteral("update.zip")));
        if (!file->open(QIODevice::WriteOnly)) return failed();
        auto *progress = new QProgressDialog(tr("Загрузка Feno %1…").arg(release.version), tr("Отмена"), 0, 0, m_window);
        progress->setWindowModality(Qt::WindowModal);
        progress->setAutoClose(false);
        progress->setAutoReset(false);
        progress->show();
        auto *reply = get(m_network, release.url);
        connect(progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
        connect(reply, &QNetworkReply::downloadProgress, progress, [progress](qint64, qint64 total) {
            if (total > 0 && total <= largestPackage) progress->setMaximum(int(total));
        });
        const auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
        connect(reply, &QNetworkReply::readyRead, this, [=] {
            const auto bytes = reply->readAll();
            if (file->pos() + bytes.size() > largestPackage || file->write(bytes) != bytes.size()) return reply->abort();
            hash->addData(bytes);
            if (progress->maximum() > 0) progress->setValue(int(file->pos()));
        });
        connect(reply, &QNetworkReply::finished, this, [=, this] {
            progress->deleteLater();
            const bool isWritten = file->flush();
            file->close(); // or Windows would not let the folder go
            if (progress->wasCanceled()) return setBusy(false);
            if (reply->error() != QNetworkReply::NoError || !isWritten || hash->result().toHex() != release.sha256) return failed();
            unpack(stage, target);
        });
    }

    void Updates::unpack(const std::shared_ptr<QTemporaryDir> &stage, const QString &target) {
        auto *process = new QProcess(this);
        process->setWorkingDirectory(stage->path());
        connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart) return;
            process->deleteLater();
            failed();
        });
        connect(process, &QProcess::finished, this, [=, this](int code, QProcess::ExitStatus status) {
            process->deleteLater();
            if (code != 0 || status != QProcess::NormalExit) return failed();
            install(stage, target, process->program());
        });
#if defined(Q_OS_WIN)
        process->start(qEnvironmentVariable("SystemRoot") + QStringLiteral("/System32/WindowsPowerShell/v1.0/powershell.exe"),
                       {"-NoProfile", "-NonInteractive", "-Command", "Expand-Archive -LiteralPath update.zip -DestinationPath . -ErrorAction Stop"});
#elif defined(Q_OS_MACOS)
        process->start(QStringLiteral("/usr/bin/ditto"), {"-x", "-k", "update.zip", "."});
#else
        process->start(QStringLiteral("/usr/bin/unzip"), {"-q", "update.zip"});
#endif
    }

    // A script does it, because the files of a running program cannot go. shell is what has unpacked the update.
    void Updates::install(const std::shared_ptr<QTemporaryDir> &stage, const QString &target, [[maybe_unused]] const QString &shell) {
        QProcess helper;
        helper.setWorkingDirectory(stage->path());
        const auto pid = QString::number(QCoreApplication::applicationPid());
#ifdef Q_OS_WIN
        if (!QFile::exists(stage->filePath("Feno/Feno.exe")) || !QFile::exists(stage->filePath("Feno/FenoCore.exe"))) return failed();
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("FENOSA_PID", pid);
        helper.setProcessEnvironment(env);
        QFile script(":/fenosa/update.ps1");
        if (!script.open(QIODevice::ReadOnly)) return failed();
        helper.setProgram(shell);
        helper.setArguments({"-NoProfile", "-NonInteractive", "-Command", QString::fromUtf8(script.readAll())});
#else
#ifdef Q_OS_MACOS
        const auto programs = stage->filePath("Feno.app/Contents/MacOS/"), list = stage->filePath("Feno.app/Contents/Resources/FenoCore.signed");
#else
        const auto programs = stage->filePath("Feno/"), list = programs + QStringLiteral("FenoCore.signed");
#endif
        const auto core = programs + QStringLiteral("FenoCore");
        if (!QFileInfo(programs + "Feno").isExecutable() || !QFileInfo(core).isExecutable()) return failed();
        if (!QFile::copy(":/fenosa/update.sh", stage->filePath("update.sh"))) return failed();
        passRightsOn(core, list);
        helper.setProgram("/bin/sh");
        helper.setArguments({"update.sh", target, pid});
#endif
        if (!helper.startDetached()) return failed();
        if (m_quit()) stage->setAutoRemove(false);
        setBusy(false);
    }
} // namespace Fenosa
