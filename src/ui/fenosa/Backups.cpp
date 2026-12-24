// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Settings.h"

#include "include/base/App.h"
#include "include/base/Compatibility.h"
#include "include/base/Notice.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineHost.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/services/BackupArchive.h"
#include "include/engine/services/WebDavBackup.h"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Files.h"
#include "include/ui/fenosa/Question.h"
#include "include/ui/fenosa/Sheet.h"
#include "include/ui/fenosa/Widgets.h"

#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPointer>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <memory>

namespace Fenosa {
    namespace {
        namespace Archive = Engine::BackupArchive;
        namespace Cloud = Engine::WebDavBackup;
        using Configs::BackupParts;

        // The archive code answers in English, always with one of these texts.
        struct ArchiveError {
            const char *said;
            const char *shown;
        };
        constexpr ArchiveError kArchiveErrors[] = {
            {"Failed to create database snapshot: %1", QT_TR_NOOP("Не удалось прочитать базу данных: %1")},
            {"Failed to read database snapshot.", QT_TR_NOOP("Не удалось прочитать базу данных.")},
            {"Cannot write to: %1", QT_TR_NOOP("Не удалось записать файл: %1")},
            {"Cannot open backup file: %1", QT_TR_NOOP("Не удалось открыть файл: %1")},
            {"Not a valid FenOsa backup file.", QT_TR_NOOP("Это не резервная копия FenOsa.")},
            {"Unsupported backup format version: %1.\nThis backup may have been created with a newer version of the application.",
             QT_TR_NOOP("Копия сделана более новой версией FenOsa (формат %1). Обновите программу.")},
            {"The backup file is damaged or incomplete.", QT_TR_NOOP("Файл копии повреждён или записан не до конца.")},
            {"This backup file does not contain any restorable data.", QT_TR_NOOP("В этой копии нечего восстанавливать.")},
            {"Failed to create temporary file for restore.", QT_TR_NOOP("Не удалось создать временный файл.")},
            {"The backup's database is damaged: %1", QT_TR_NOOP("Данные в копии повреждены: %1")},
            {"Failed to restore database: %1", QT_TR_NOOP("Не удалось восстановить данные: %1")},
            {"There is nothing to back up", QT_TR_NOOP("Копировать нечего.")},
            {"A subscription update is running; try again when it finishes.", QT_TR_NOOP("Сейчас обновляются подписки. Повторите, когда обновление закончится.")},
        };

        QString inRussian(const QString &error) {
            for (const auto &known : kArchiveErrors) {
                const auto said = QString::fromLatin1(known.said);
                const auto at = said.indexOf(QLatin1String("%1"));
                if (at < 0) {
                    if (error == said) return QObject::tr(known.shown);
                    continue;
                }
                const auto before = said.left(at), after = said.mid(at + 2);
                if (error.size() >= before.size() + after.size() && error.startsWith(before) && error.endsWith(after))
                    return QObject::tr(known.shown).arg(error.mid(before.size(), error.size() - before.size() - after.size()));
            }
            return error;
        }

        // Written by a server or another computer.
        QString foreign(const QString &text) { return text.simplified().left(120); }

        // What the user can choose. Own icons belong to the settings; address lists of the former scanner are left out.
        struct PartTicks {
            QCheckBox *profiles = nullptr;
            QCheckBox *routes = nullptr;
            QCheckBox *settings = nullptr;
            QCheckBox *codes = nullptr;

            PartTicks() = default;
            PartTicks(Sheet *sheet, const BackupParts &available, const BackupParts &chosen) {
                const auto tick = [&](const QString &text, bool there, bool on) -> QCheckBox * {
                    return there ? sheet->tick(text, on) : nullptr;
                };
                profiles = tick(QObject::tr("Серверы и подписки"), available.profiles, chosen.profiles);
                routes = tick(QObject::tr("Правила для приложений и сайтов"), available.routes, chosen.routes);
                settings = tick(QObject::tr("Настройки"), available.settings, chosen.settings);
                codes = tick(QObject::tr("Одноразовые коды"), available.otp, chosen.otp);
            }

            [[nodiscard]] BackupParts parts() const {
                const auto on = [](const QCheckBox *box) { return box != nullptr && box->isChecked(); };
                return {.profiles = on(profiles), .routes = on(routes), .settings = on(settings), .otp = on(codes), .icons = on(settings)};
            }
        };

        BackupParts rememberedParts() {
            constexpr BackupParts everything{.profiles = true, .routes = true, .settings = true, .otp = true, .icons = true};
            BackupParts parts;
            const auto &saved = Configs::Settings().backup_parts;
            return !saved.isEmpty() && Archive::PartsFromNames(saved, &parts, nullptr) && parts.any() ? parts : everything;
        }

        void rememberParts(const BackupParts &parts) {
            const auto names = Archive::PartNames(parts);
            if (Configs::Settings().backup_parts == names) return;
            Configs::Settings().backup_parts = names;
            Configs::Settings().Save();
        }

        // Stops the connection first if there is one: its data is about to be replaced.
        void whenDisconnected(QObject *owner, const std::function<void(bool stopped)> &then) {
            auto *connection = Engine::host()->connection();
            if (connection->connectionState() == Engine::ConnectionState::Idle) return then(true);
            connection->stop({.block = true});
            auto *timer = new QTimer(owner);
            QElapsedTimer since;
            since.start();
            QObject::connect(timer, &QTimer::timeout, owner, [=] {
                const bool idle = connection->connectionState() == Engine::ConnectionState::Idle;
                if (!idle && since.elapsed() < 20'000) return;
                timer->stop();
                timer->deleteLater();
                then(idle);
            });
            timer->start(100);
        }

        // ---- Restoring ----

        // `temporary`: the file was downloaded for this and is not needed afterwards.
        void restoreFrom(Sheet *parent, const QString &path, bool temporary) {
            std::shared_ptr<void> cleanup(nullptr, [path, temporary](void *) {
                if (temporary) QFile::remove(path);
            });
            Archive::Info info;
            if (const auto error = Archive::Inspect(path, &info); !error.isEmpty()) return parent->say(inRussian(error));

            const auto created = QLocale::c().toDateTime(info.createdAt.simplified(), QStringLiteral("ddd MMM d HH:mm:ss yyyy"));
            QStringList origin{created.isValid() ? QObject::tr("Копия от %1.").arg(QLocale(QLocale::Russian).toString(created, QStringLiteral("d MMMM yyyy, HH:mm")))
                                                 : QObject::tr("Когда сделана копия, неизвестно.")};
            if (!info.deviceName.isEmpty()) origin << QObject::tr("Устройство: %1.").arg(foreign(info.deviceName));

            auto *sheet = new Sheet(parent, QObject::tr("Восстановить из копии"), origin.join(u' '));
            sheet->group(QObject::tr("Что восстановить"));
            const PartTicks ticks(sheet, info.available, info.available);
            sheet->hint(QObject::tr("Отмеченное заменит то, что есть сейчас, и вернуть прежнее будет нельзя. VPN отключится, а FenOsa перезапустится."));
            auto *restore = sheet->footerButton(QObject::tr("Восстановить"));
            restore->setObjectName("danger");
            sheet->closeOnly();
            QObject::connect(restore, &QPushButton::clicked, sheet, [=] {
                auto parts = ticks.parts();
                if (!parts.any()) return sheet->say(QObject::tr("Отметьте, что восстановить."));
                parts.icons = parts.icons && info.available.icons;
                restore->setEnabled(false);
                sheet->say(QObject::tr("Восстанавливаю…"), false);
                whenDisconnected(sheet, [=](bool stopped) {
                    restore->setEnabled(true);
                    if (!stopped) return sheet->say(QObject::tr("VPN не отключился. Отключите его на странице «Подключение» и повторите."));
                    Archive::ApplyResult result;
                    if (const auto error = Archive::Apply(path, parts, {}, &result); !error.isEmpty()) return sheet->say(inRussian(error));
                    (void) cleanup; // keeps the file until now

                    auto done = QObject::tr("FenOsa сейчас перезапустится, чтобы прочитать восстановленное.");
                    if (result.skippedRules > 0)
                        done += u'\n' + QObject::tr("Пропущено: %1. Эта версия FenOsa не знает их условий.")
                                            .arg(plural(result.skippedRules, QObject::tr("правило"), QObject::tr("правила"), QObject::tr("правил")));
                    auto *question = new Question(sheet, {.title = QObject::tr("Готово"), .body = done, .yes = QObject::tr("Перезапустить"), .onlyTell = true},
                                                  [](Question::Answer) { AskWindow(WindowRequest::RestartProgram, {}); });
                    question->present();
                });
            });
            sheet->present();
        }

        // ---- WebDAV ----

        void openCloudSettings(QWidget *parent, const std::function<void()> &saved = {}) {
            const auto &now = Configs::Settings();
            auto *sheet = new Sheet(parent, QObject::tr("Облако WebDAV"),
                                    QObject::tr("Подойдёт Nextcloud, ownCloud, Яндекс Диск и любое другое хранилище с WebDAV. Для Яндекс Диска создайте пароль приложения."));
            auto *server = sheet->field(QObject::tr("Адрес"), now.webdav_server, QStringLiteral("https://cloud.example.com/remote.php/dav/files/me/"));
            auto *user = sheet->field(QObject::tr("Логин"), now.webdav_user);
            auto *pass = sheet->password(QObject::tr("Пароль"), now.webdav_pass);
            auto *folder = sheet->field(QObject::tr("Папка"), now.webdav_path, QStringLiteral("FenOsa"));
            auto *device = sheet->field(QObject::tr("Имя этого устройства"), now.device_name, QSysInfo::machineHostName());
            auto *proxy = sheet->tick(QObject::tr("Подключаться к облаку через VPN"), now.webdav_use_proxy);

            const auto entered = [=] {
                Cloud::Config config;
                config.server = server->text().trimmed();
                config.user = user->text().trimmed();
                config.pass = pass->text();
                config.path = folder->text().trimmed();
                config.useProxy = proxy->isChecked();
                return config;
            };
            const auto problemOf = [](const Cloud::Config &config) -> QString {
                const auto scheme = QUrl(config.server).scheme().toLower();
                if (config.server.isEmpty() || scheme == QLatin1String("https") || scheme == QLatin1String("http")) return {};
                return QObject::tr("Адрес должен начинаться с https:// или http://.");
            };
            auto *test = sheet->footerButton(QObject::tr("Проверить"));
            QObject::connect(test, &QPushButton::clicked, sheet, [=] {
                const auto config = entered();
                if (config.server.isEmpty()) return sheet->say(QObject::tr("Укажите адрес облака."));
                if (const auto problem = problemOf(config); !problem.isEmpty()) return sheet->say(problem);
                test->setEnabled(false);
                sheet->say(QObject::tr("Проверяю…"), false);
                runOnNewThread([config, sheet = QPointer(sheet), test = QPointer(test)] {
                    const auto error = Cloud::Test(config);
                    runOnUiThread([=] {
                        if (!sheet) return;
                        test->setEnabled(true);
                        sheet->say(error.isEmpty() ? QObject::tr("Облако отвечает, папка для копий готова.") : error, !error.isEmpty());
                    });
                });
            });
            sheet->saveWith([=]() -> QString {
                const auto config = entered();
                if (const auto problem = problemOf(config); !problem.isEmpty()) return problem;
                auto &settings = Configs::Settings();
                settings.webdav_server = config.server;
                settings.webdav_user = config.user;
                settings.webdav_pass = config.pass;
                settings.webdav_path = config.path;
                settings.webdav_use_proxy = config.useProxy;
                settings.device_name = device->text().trimmed();
                settings.Save();
                if (saved && !config.server.isEmpty()) QTimer::singleShot(0, parent, saved);
                return {};
            });
            sheet->present({560, 0});
        }

        // The backups on the server.
        class CloudList final : public QObject {
        public:
            explicit CloudList(QWidget *parent) : m_sheet(new Sheet(parent, QObject::tr("Копии в облаке"))) {
                setParent(m_sheet);
                m_list = new QListWidget(m_sheet);
                m_list->setAccessibleName(QObject::tr("Копии в облаке"));
                m_list->setMinimumHeight(220);
                m_sheet->add(m_list, 1);
                m_remove = m_sheet->footerButton(QObject::tr("Удалить"));
                m_restore = m_sheet->footerButton(QObject::tr("Восстановить…"));
                connect(m_list, &QListWidget::currentRowChanged, this, [this] { showButtons(); });
                connect(m_list, &QListWidget::itemActivated, this, [this] { download(); });
                connect(m_restore, &QPushButton::clicked, this, [this] { download(); });
                connect(m_remove, &QPushButton::clicked, this, [this] { askToRemove(); });
                m_sheet->closeOnly();
                m_sheet->present({620, 460});
                load();
            }

        private:
            void showButtons() {
                const bool can = !m_busy && m_list->currentRow() >= 0;
                m_restore->setEnabled(can);
                m_remove->setEnabled(can);
            }

            // Runs `work` elsewhere and `then` here, if the dialog is still open.
            template<typename Result>
            void inBackground(const QString &what, std::function<Result()> work, std::function<void(const Result &)> then) {
                m_busy = true;
                showButtons();
                m_sheet->say(what, false);
                runOnNewThread([self = QPointer(this), work = std::move(work), then = std::move(then)] {
                    const Result result = work();
                    runOnUiThread([self, then, result] {
                        if (!self) return;
                        self->m_busy = false;
                        self->m_sheet->say({});
                        then(result);
                        self->showButtons();
                    });
                });
            }

            struct Listing {
                QString error;
                QString warning;
                QList<Cloud::Entry> entries;
            };

            void load(const QString &note = {}) {
                inBackground<Listing>(
                    QObject::tr("Читаю список копий…"),
                    [config = Cloud::FromSettings()] {
                        Listing listing;
                        listing.error = Cloud::List(config, &listing.entries, &listing.warning);
                        return listing;
                    },
                    [this, note](const Listing &listing) { show(listing, note); });
            }

            void show(const Listing &listing, const QString &note) {
                m_entries = listing.entries;
                m_list->clear();
                const auto here = Archive::ThisDevice().id;
                const QLocale russian(QLocale::Russian);
                for (const auto &entry : m_entries) {
                    QStringList about{entry.createdAt.isValid() ? russian.toString(entry.createdAt.toLocalTime(), QStringLiteral("d MMMM yyyy, HH:mm"))
                                                                : QObject::tr("Дата неизвестна")};
                    auto device = foreign(entry.deviceName);
                    if (!entry.deviceId.isEmpty() && entry.deviceId == here) device = QObject::tr("это устройство");
                    if (!device.isEmpty()) about << device;
                    if (entry.size >= 0) about << dataSize(entry.size);
                    m_list->addItem(about.join(QStringLiteral(" · ")));
                }
                if (!m_entries.isEmpty()) m_list->setCurrentRow(0);
                QStringList story;
                if (!note.isEmpty()) story << note;
                if (!listing.error.isEmpty()) story << listing.error;
                else if (m_entries.isEmpty()) story << QObject::tr("В облаке пока нет копий.");
                if (!listing.warning.isEmpty()) story << listing.warning;
                m_sheet->say(story.join(u'\n'), !listing.error.isEmpty() || !listing.warning.isEmpty());
            }

            void download() {
                const int row = m_list->currentRow();
                if (m_busy || row < 0 || row >= m_entries.size()) return;
                const auto path = Archive::TempPath(QStringLiteral("webdav-"));
                inBackground<QString>(
                    QObject::tr("Скачиваю копию…"), [config = Cloud::FromSettings(), entry = m_entries[row], path] { return Cloud::Download(config, entry, path); },
                    [this, path](const QString &error) {
                        if (error.isEmpty()) restoreFrom(m_sheet, path, true);
                        else m_sheet->say(error);
                    });
            }

            void askToRemove() {
                const int row = m_list->currentRow();
                if (m_busy || row < 0 || row >= m_entries.size()) return;
                ask(m_sheet, QObject::tr("Удалить копию из облака?"), m_list->item(row)->text() + u'\n' + QObject::tr("Вернуть её будет нельзя."), QObject::tr("Удалить"),
                    true, [this, entry = m_entries[row]] {
                        struct Outcome {
                            QString error, warning;
                        };
                        inBackground<Outcome>(
                            QObject::tr("Удаляю копию…"),
                            [config = Cloud::FromSettings(), entry] {
                                Outcome outcome;
                                outcome.error = Cloud::Delete(config, entry, &outcome.warning);
                                return outcome;
                            },
                            [this](const Outcome &outcome) {
                                if (!outcome.error.isEmpty()) m_sheet->say(outcome.error);
                                else load(outcome.warning.isEmpty() ? QObject::tr("Копия удалена.") : outcome.warning);
                            });
                    });
            }

            Sheet *m_sheet;
            QListWidget *m_list;
            QPushButton *m_restore;
            QPushButton *m_remove;
            QList<Cloud::Entry> m_entries;
            bool m_busy = false;
        };
    } // namespace

    void openBackups(QWidget *window) {
        auto *sheet = new Sheet(window, QObject::tr("Резервные копии"),
                                QObject::tr("Копия пригодится при переезде на другой компьютер. В ней лежат ключи серверов, поэтому храните её там, куда нет доступа другим."));
        sheet->group(QObject::tr("Что сохранять"));
        constexpr BackupParts all{.profiles = true, .routes = true, .settings = true, .otp = true, .icons = true};
        const PartTicks ticks(sheet, all, rememberedParts());
        const auto chosen = [sheet, ticks]() -> std::optional<BackupParts> {
            const auto parts = ticks.parts();
            if (!parts.any()) {
                sheet->say(QObject::tr("Отметьте, что сохранить."));
                return {};
            }
            rememberParts(parts);
            Archive::Prepare(parts);
            return parts;
        };

        sheet->group(QObject::tr("В файл"));
        auto *save = sheet->button(QObject::tr("Сохранить копию…"));
        auto *restore = sheet->button(QObject::tr("Восстановить из файла…"));
        QObject::connect(save, &QPushButton::clicked, sheet, [=] {
            const auto parts = chosen();
            if (!parts) return;
            const auto folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            chooseNewFile(sheet, QObject::tr("Сохранить копию"), QObject::tr("Копия FenOsa (*.fenosabackup)"),
                          QDir(folder).filePath(QStringLiteral("FenOsa-backup.fenosabackup")), [=](const QString &path) {
                              save->setEnabled(false);
                              sheet->say(QObject::tr("Сохраняю…"), false);
                              runOnNewThread([=, sheet = QPointer(sheet), save = QPointer(save)] {
                                  const auto error = Archive::Build(*parts, path);
                                  runOnUiThread([=] {
                                      if (!sheet) return;
                                      save->setEnabled(true);
                                      if (error.isEmpty()) sheet->say(QObject::tr("Копия сохранена: %1").arg(QDir::toNativeSeparators(path)), false);
                                      else sheet->say(inRussian(error));
                                  });
                              });
                          });
        });
        QObject::connect(restore, &QPushButton::clicked, sheet, [sheet] {
            chooseFiles(sheet, QObject::tr("Выберите копию"), QObject::tr("Копия FenOsa (*.fenosabackup *.thrbackup)"), false,
                        [sheet](const QStringList &files) { restoreFrom(sheet, files.first(), false); });
        });

        sheet->group(QObject::tr("В облако"));
        auto *upload = sheet->button(QObject::tr("Отправить копию"));
        auto *list = sheet->button(QObject::tr("Копии в облаке…"));
        auto *setup = sheet->button(QObject::tr("Настроить…"));
        // Without an address it is asked for first, and then the button does what it says.
        const auto withCloud = [sheet](const std::function<void()> &then) {
            if (Configs::Settings().webdav_server.trimmed().isEmpty()) openCloudSettings(sheet, then);
            else then();
        };
        QObject::connect(setup, &QPushButton::clicked, sheet, [sheet] { openCloudSettings(sheet); });
        QObject::connect(list, &QPushButton::clicked, sheet, [=] { withCloud([sheet] { new CloudList(sheet); }); });
        QObject::connect(upload, &QPushButton::clicked, sheet, [=] {
            withCloud([=] {
                const auto parts = chosen();
                if (!parts) return;
                upload->setEnabled(false);
                sheet->say(QObject::tr("Отправляю копию…"), false);
                runOnNewThread([parts = *parts, config = Cloud::FromSettings(), path = Archive::TempPath(QStringLiteral("webdav-")), sheet = QPointer(sheet),
                                upload = QPointer(upload)] {
                    BackupParts written;
                    QString name, warning;
                    auto error = inRussian(Archive::Build(parts, path, &written));
                    if (error.isEmpty()) error = Cloud::Upload(config, path, Archive::PartNames(written), &name, &warning);
                    QFile::remove(path);
                    runOnUiThread([=] {
                        if (!sheet) return;
                        upload->setEnabled(true);
                        if (!error.isEmpty()) sheet->say(error);
                        else if (!warning.isEmpty()) sheet->say(QObject::tr("Копия отправлена, но список копий в облаке не обновился. %1").arg(warning));
                        else sheet->say(QObject::tr("Копия отправлена: %1").arg(name), false);
                    });
                });
            });
        });
        sheet->closeOnly();
        sheet->present({560, 0});
    }
} // namespace Fenosa
