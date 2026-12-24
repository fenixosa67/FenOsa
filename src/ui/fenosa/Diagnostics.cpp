// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Settings.h"

#include "include/base/Log.h"
#include "include/base/LogBuffer.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineHost.h"
#include "include/engine/services/SettingsService.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/sys/CoreElevation.hpp"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Refusal.h"
#include "include/ui/fenosa/Sheet.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScrollBar>
#include <QTimer>
#include <QUrl>

#include <array>

namespace Fenosa {
    namespace {
        constexpr int kShownLines = 1000;

        // How much the engine tells, from little to much. Other stored values are shown as the nearest one.
        constexpr std::array kLogLevels{"error", "warn", "info", "debug"};

        int logLevelIndex(const QString &level) {
            for (int i = 0; i < int(kLogLevels.size()); ++i)
                if (level == QLatin1String(kLogLevels[size_t(i)])) return i;
            return level == QLatin1String("trace") ? int(kLogLevels.size()) - 1 : 0;
        }

        class LiveLog final : public QObject {
        public:
            explicit LiveLog(QPlainTextEdit *view) : QObject(view), m_view(view) {
                m_view->setReadOnly(true);
                m_view->setMaximumBlockCount(kShownLines);
                m_view->setLineWrapMode(QPlainTextEdit::WidgetWidth);
                m_view->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
                auto *timer = new QTimer(this);
                connect(timer, &QTimer::timeout, this, [this] { showNew(); });
                timer->start(300);
                showNew();
            }

        private:
            void showNew() {
                const auto slice = m_seen == 0 ? Logging::BufferedTail(kShownLines) : Logging::BufferedLinesAfter(m_seen, kShownLines);
                if (slice.lines.isEmpty()) return;
                m_seen = slice.lines.last().seq;
                QStringList lines;
                lines.reserve(slice.lines.size());
                for (const auto &line : slice.lines) lines << QDateTime::fromSecsSinceEpoch(line.time).toString(u"HH:mm:ss  ") + line.text;
                // Whoever has scrolled up is reading.
                auto *bar = m_view->verticalScrollBar();
                const bool atEnd = bar->value() >= bar->maximum() - 4;
                m_view->appendPlainText(lines.join(u'\n'));
                if (atEnd) bar->setValue(bar->maximum());
            }

            QPlainTextEdit *m_view;
            quint64 m_seen = 0;
        };

#ifdef Q_OS_WIN
        // Rights once given to the core would otherwise stay for good.
        void offerToTakeRightsBack(Sheet *sheet) {
            using Sys::CoreElevation::Status;
            const auto status = Sys::CoreElevation::CurrentStatus();
            if (status != Status::Granted && status != Status::Stale) return;
            auto *takeBack = sheet->footerButton(QObject::tr("Отозвать права ядра"));
            QObject::connect(takeBack, &QPushButton::clicked, sheet, [sheet, takeBack] {
                ask(sheet, QObject::tr("Отозвать права администратора?"),
                    QObject::tr("Ядро перезапустится и VPN отключится. VPN для всего компьютера и защита от обрыва перестанут работать, пока вы снова не дадите права. Windows спросит подтверждение."),
                    QObject::tr("Отозвать"), true, [sheet, takeBack] {
                        takeBack->setEnabled(false);
                        // The core has to give them up even if this window is closed meanwhile.
                        Sys::CoreElevation::RevokeAsync(qApp, [open = QPointer(sheet), takeBack](int code) {
                            const bool isDone = code == Sys::CoreElevation::HelperOk;
                            if (isDone) Engine::host()->supervisor()->resetCore();
                            if (!open) return;
                            takeBack->setEnabled(!isDone);
                            open->say(isDone ? QObject::tr("Права отозваны.") : Sys::CoreElevation::ResultText(code), !isDone);
                        });
                    });
            });
        }
#endif
    } // namespace

    void openDiagnostics(QWidget *window) {
        auto *sheet = new Sheet(window, QObject::tr("Диагностика"),
                                QObject::tr("Журнал рассказывает, что делает программа. В нём могут быть адреса сайтов и серверов: проверьте его, прежде чем кому-то отправлять."));

        auto *level = sheet->choice(QObject::tr("Подробность"),
                                    {QObject::tr("Только ошибки"), QObject::tr("Ошибки и предупреждения"), QObject::tr("Обычная"), QObject::tr("Для разбора неполадок")},
                                    logLevelIndex(Configs::Settings().log_level));
        QObject::connect(level, &Choice::picked, sheet, [sheet, level](int index) {
            const auto name = QString::fromLatin1(kLogLevels[size_t(index)]);
            Engine::SettingsService::ApplyResult result;
            const auto refusal = Engine::SettingsService::Update([&](Configs::SettingsValues &values) { values.log_level = name; }, {.interactive = true}, &result);
            if (refusal) {
                level->setCurrent(logLevelIndex(Configs::Settings().log_level));
                sheet->say(refusalText(*refusal));
            } else {
                sheet->say(result.restartNeeded ? QObject::tr("Подробность изменится при следующем подключении.") : QString(), false);
            }
        });

        auto *view = new QPlainTextEdit(sheet);
        view->setAccessibleName(QObject::tr("Журнал"));
        view->setMinimumHeight(180);
        sheet->add(view, 1);
        new LiveLog(view);

        QObject::connect(sheet->button(QObject::tr("Копировать")), &QPushButton::clicked, sheet, [sheet, view] {
            const auto chosen = view->textCursor().selectedText().replace(QChar::ParagraphSeparator, u'\n');
            QGuiApplication::clipboard()->setText(chosen.isEmpty() ? view->toPlainText() : chosen);
            sheet->say(chosen.isEmpty() ? QObject::tr("Весь журнал скопирован.") : QObject::tr("Выделенное скопировано."), false);
        });
        QObject::connect(sheet->button(QObject::tr("Очистить")), &QPushButton::clicked, view, &QPlainTextEdit::clear);
        QObject::connect(sheet->button(QObject::tr("Папка с журналами")), &QPushButton::clicked, sheet, [sheet] {
            Logging::LogFiles(); // writes out what is still in memory
            if (!QDesktopServices::openUrl(QUrl::fromLocalFile(Logging::LogDir()))) sheet->say(QObject::tr("Папка с журналами: %1").arg(Logging::LogDir()));
        });

        QObject::connect(sheet->footerButton(QObject::tr("Перезапустить ядро")), &QPushButton::clicked, sheet, [sheet] {
            ask(sheet, QObject::tr("Перезапустить ядро?"),
                QObject::tr("Ядро держит соединение с сервером. VPN отключится, и подключиться нужно будет заново. Это помогает, когда программа перестала отвечать на кнопки."),
                QObject::tr("Перезапустить"), false, [sheet] {
                    auto *supervisor = Engine::host()->supervisor();
                    if (supervisor->resetCore()) sheet->say(QObject::tr("Ядро перезапускается."), false);
                    else sheet->say(QObject::tr("Ядро не запустилось. %1").arg(supervisor->lastFailure()));
                });
        });
#ifdef Q_OS_WIN
        offerToTakeRightsBack(sheet);
#endif
        sheet->closeOnly();
        sheet->present({760, 600});
    }
} // namespace Fenosa
