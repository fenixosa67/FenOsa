#include "include/ui/fenosa/Question.h"
#include "include/ui/fenosa/Release.h"
#include "FenOsaVersion.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QProgressDialog>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>

namespace Fenosa {
namespace {
    QString package() {
#if defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
        return QStringLiteral("FenOsa-macos-arm64.zip");
#elif defined(Q_OS_MACOS) && defined(Q_PROCESSOR_X86_64)
        return QStringLiteral("FenOsa-macos-amd64.zip");
#elif defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
        return QStringLiteral("FenOsa-windows-amd64.zip");
#elif defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64)
        return QStringLiteral("FenOsa-linux-amd64.zip");
#else
        return {};
#endif
    }

    class Updates final : public QObject {
        QWidget *window;
        std::function<bool()> quit;
        QNetworkAccessManager network;
        bool offered = false;

        void failed() {
            tell(window, "updateError", tr("Не удалось обновить FenOsa"),
                 tr("Проверьте соединение и права на запись в папку приложения. Текущая версия сохранена."));
        }

        QNetworkReply *get(const QString &url) {
            QNetworkRequest request{QUrl(url)};
            request.setRawHeader("User-Agent", "FenOsa/" FENOSA_VERSION);
            request.setTransferTimeout(30000);
            auto *reply = network.get(request);
            connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
            return reply;
        }

        void check() {
            if (!window->isVisible() || window->isMinimized() || offered) return;
            auto *reply = get("https://api.github.com/repos/fenixosa67/FenOsa/releases/latest");
            connect(reply, &QNetworkReply::finished, this, [this, reply] {
                if (reply->error() || !window->isVisible()) return;
                const auto release = newerRelease(QJsonDocument::fromJson(reply->readAll()).object(), FENOSA_VERSION, package());
                if (release.version.isEmpty()) return;
                offered = true;
                auto *ask = new Question(window, {.title = tr("Доступна FenOsa %1").arg(release.version),
                    .body = tr("Загрузить обновление с GitHub? Приложение перезапустится, соединение на время прервётся. Настройки сохранятся."),
                    .yes = tr("Обновить"), .no = tr("Позже")}, [this, release](Question::Answer answer) {
                        if (answer == Question::Answer::Yes) download(release);
                    });
                ask->present();
            });
        }

        void download(const Release &release) {
            auto target = QCoreApplication::applicationDirPath();
#ifdef Q_OS_MACOS
            target = QDir::cleanPath(target + "/../..");
            if (!target.endsWith(".app")) return failed();
            const auto parent = QFileInfo(target).absolutePath();
#else
            const auto parent = target;
#endif
            auto stage = std::make_shared<QTemporaryDir>(parent + "/.fenosa-update-XXXXXX");
            if (!stage->isValid()) return failed();
            auto file = std::make_shared<QFile>(stage->filePath("update.zip"));
            if (!file->open(QIODevice::WriteOnly)) return failed();
            auto *progress = new QProgressDialog(tr("Загрузка FenOsa %1…").arg(release.version), tr("Отмена"), 0, int(release.size), window);
            progress->setWindowModality(Qt::WindowModal);
            progress->setAutoClose(false);
            progress->setAutoReset(false);
            progress->show();
            auto *reply = get(release.url);
            connect(progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
            auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
            connect(reply, &QNetworkReply::readyRead, this, [=] {
                const auto bytes = reply->readAll();
                if (file->pos() + bytes.size() > release.size || file->write(bytes) != bytes.size()) return reply->abort();
                hash->addData(bytes);
                progress->setValue(int(file->pos()));
            });
            connect(reply, &QNetworkReply::finished, this, [=, this] {
                progress->deleteLater();
                if (progress->wasCanceled()) return;
                if (reply->error() || file->pos() != release.size || !file->flush() || hash->result().toHex() != release.sha256) return failed();
                file->close();
                unpack(stage, target);
            });
        }

        void unpack(const std::shared_ptr<QTemporaryDir> &stage, const QString &target) {
            auto *process = new QProcess(this);
            process->setWorkingDirectory(stage->path());
            connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart) { process->deleteLater(); failed(); }
            });
            connect(process, &QProcess::finished, this, [=, this](int code, QProcess::ExitStatus status) {
                process->deleteLater();
                if (code || status != QProcess::NormalExit) return failed();
                QProcess helper;
                helper.setWorkingDirectory(stage->path());
                const auto pid = QString::number(QCoreApplication::applicationPid());
#ifdef Q_OS_WIN
                if (!QFile::exists(stage->filePath("FenOsa/FenOsa.exe")) || !QFile::exists(stage->filePath("FenOsa/FenOsaCore.exe"))) return failed();
                auto env = QProcessEnvironment::systemEnvironment();
                env.insert("FENOSA_PID", pid);
                helper.setProcessEnvironment(env);
                QFile script(":/fenosa/update.ps1");
                if (!script.open(QIODevice::ReadOnly)) return failed();
                helper.setProgram(process->program());
                helper.setArguments({"-NoProfile", "-NonInteractive", "-Command", QString::fromUtf8(script.readAll())});
#else
#ifdef Q_OS_MACOS
                const auto base = stage->filePath("FenOsa.app/Contents/MacOS/");
#else
                const auto base = stage->filePath("FenOsa/");
#endif
                if (!QFileInfo(base + "FenOsa").isExecutable() || !QFileInfo(base + "FenOsaCore").isExecutable()) return failed();
                if (!QFile::copy(":/fenosa/update.sh", stage->filePath("update.sh"))) return failed();
                helper.setProgram("/bin/sh");
                helper.setArguments({"update.sh", target, pid});
#endif
                if (!helper.startDetached()) return failed();
                if (quit()) stage->setAutoRemove(false);
            });
#ifdef Q_OS_WIN
            process->start(qEnvironmentVariable("SystemRoot") + "/System32/WindowsPowerShell/v1.0/powershell.exe",
                           {"-NoProfile", "-NonInteractive", "-Command", "Expand-Archive -LiteralPath update.zip -DestinationPath . -ErrorAction Stop"});
#elif defined(Q_OS_MACOS)
            process->start("/usr/bin/ditto", {"-x", "-k", "update.zip", "."});
#else
            process->start("/usr/bin/unzip", {"-q", "update.zip"});
#endif
        }
    public:
        Updates(QWidget *parent, std::function<bool()> exit) : QObject(parent), window(parent), quit(std::move(exit)) {
            auto *timer = new QTimer(this);
            connect(timer, &QTimer::timeout, this, &Updates::check);
            timer->start(6 * 60 * 60 * 1000);
            QTimer::singleShot(5000, this, &Updates::check);
        }
    };
}

    void watchReleases(QWidget *window, std::function<bool()> quit) {
        if (package().isEmpty() || QApplication::platformName() == "offscreen" ||
            QCoreApplication::arguments().contains("-appdata")) return;
        new Updates(window, std::move(quit));
    }
}
