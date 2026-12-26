// FenOsa · 2026-12-26 · GPL-3.0
#include "include/ui/fenosa/Settings.h"

#include "include/database/DatabaseManager.h"
#include "include/engine/services/SettingsService.h"
#include "include/ui/fenosa/Refusal.h"
#include "include/ui/fenosa/Sheet.h"
#include "include/ui/fenosa/Widgets.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace Fenosa {
    namespace {
        // «−  300  +» through a list of values. One that is not in the list, saved by another program, takes its place there.
        class Stepper final : public QWidget {
        public:
            Stepper(const QString &name, QList<int> values, int current, std::function<QString(int)> words, QWidget *parent)
                : QWidget(parent), m_values(std::move(values)), m_words(std::move(words)) {
                if (!m_values.contains(current)) m_values.append(current);
                std::ranges::sort(m_values);
                auto *cells = new QHBoxLayout(this);
                cells->setContentsMargins(0, 0, 0, 0);
                cells->setSpacing(8);
                m_less = step(QStringLiteral("−"), QObject::tr("%1: меньше").arg(name), -1);
                m_amount = makeLabel({}, "amount", this);
                m_amount->setAlignment(Qt::AlignCenter);
                m_amount->setMinimumWidth(86);
                m_more = step(QStringLiteral("+"), QObject::tr("%1: больше").arg(name), 1);
                cells->addWidget(m_less);
                cells->addWidget(m_amount);
                cells->addWidget(m_more);
                setValue(current);
            }

            [[nodiscard]] int value() const { return m_values.at(m_at); }

            void setValue(int value) {
                m_at = std::max<qsizetype>(0, m_values.indexOf(value));
                const auto text = m_words(m_values.at(m_at));
                m_amount->setText(text);
                for (auto *button : {m_less, m_more}) button->setAccessibleDescription(text);
                m_less->setEnabled(m_at > 0);
                m_more->setEnabled(m_at + 1 < m_values.size());
            }

        private:
            QPushButton *step(const QString &sign, const QString &name, int by) {
                auto *button = new QPushButton(sign, this);
                button->setObjectName("step");
                button->setAccessibleName(name);
                button->setAutoDefault(false);
                button->setAutoRepeat(true);
                button->setAutoRepeatDelay(400);
                button->setAutoRepeatInterval(60);
                connect(button, &QPushButton::clicked, this, [this, by] { setValue(m_values.at(std::clamp<qsizetype>(m_at + by, 0, m_values.size() - 1))); });
                return button;
            }

            QList<int> m_values;
            std::function<QString(int)> m_words;
            qsizetype m_at = 0;
            QPushButton *m_less;
            QPushButton *m_more;
            QLabel *m_amount;
        };

        // A card of rows: what it is and what it does on the left, the control on the right.
        class Card final {
        public:
            Card(Sheet *sheet, const QString &title) {
                sheet->group(title);
                auto *frame = new QFrame(sheet);
                frame->setObjectName("card");
                m_rows = new QVBoxLayout(frame);
                m_rows->setContentsMargins(0, 4, 0, 4);
                m_rows->setSpacing(0);
                sheet->add(frame);
                m_frame = frame;
            }

            void row(const QString &title, const QString &text, QWidget *control) {
                divide();
                auto *cells = new QHBoxLayout;
                cells->setContentsMargins(14, 9, 14, 9);
                cells->setSpacing(14);
                auto *words = new QVBoxLayout;
                words->setSpacing(2);
                words->addWidget(makeLabel(title, "strong", m_frame));
                auto *detail = makeLabel(text, "muted", m_frame);
                detail->setWordWrap(true);
                words->addWidget(detail);
                cells->addLayout(words, 1);
                cells->addWidget(control, 0, Qt::AlignVCenter);
                m_rows->addLayout(cells);
            }

            // The slider has the whole width, with its ends written below it.
            void slider(const QString &title, const QString &text, QLabel *amount, QSlider *slider, const QString &least, const QString &most) {
                divide();
                auto *cells = new QVBoxLayout;
                cells->setContentsMargins(14, 9, 14, 9);
                cells->setSpacing(2);
                const auto line = [&](QWidget *left, QWidget *right) {
                    auto *pair = new QHBoxLayout;
                    pair->addWidget(left);
                    pair->addStretch(1);
                    pair->addWidget(right);
                    cells->addLayout(pair);
                };
                line(makeLabel(title, "strong", m_frame), amount);
                cells->addWidget(slider);
                line(makeLabel(least, "faint", m_frame), makeLabel(most, "faint", m_frame));
                auto *detail = makeLabel(text, "muted", m_frame);
                detail->setWordWrap(true);
                cells->addWidget(detail);
                m_rows->addLayout(cells);
            }

            Toggle *toggle(const QString &title, const QString &text, bool on) {
                auto *control = new Toggle(title, m_frame);
                control->setAccessibleDescription(text);
                control->settle(on);
                row(title, text, control);
                return control;
            }

            Stepper *stepper(const QString &title, const QString &text, const QList<int> &values, int current, std::function<QString(int)> words) {
                auto *control = new Stepper(title, values, current, std::move(words), m_frame);
                row(title, text, control);
                return control;
            }

        private:
            void divide() {
                if (m_rows->count() == 0) return;
                auto *rule = new QFrame(m_frame);
                rule->setObjectName("rule");
                rule->setFixedHeight(1);
                m_rows->addWidget(rule);
            }

            QFrame *m_frame;
            QVBoxLayout *m_rows;
        };

        QList<int> steps(int first, int last, int by) {
            QList<int> values;
            for (int value = first; value <= last; value += by) values << value;
            return values;
        }

        QString connections(int limit) { return limit > 0 ? QString::number(limit) : QObject::tr("Без лимита"); }

        constexpr int memoryStep = 128;
    } // namespace

    void openPerformance(QWidget *window) {
        const auto &now = Configs::Settings();
        const Configs::SettingsValues usual;
        auto *sheet = new Sheet(window, QObject::tr("Производительность"),
                                QObject::tr("Настройки ядра Xray. Обычно менять их не нужно: они помогают на слабом компьютере и в капризной сети."));

        Card memory(sheet, QObject::tr("Память"));
        auto *amount = makeLabel({}, "amount", sheet);
        auto *slider = new QSlider(Qt::Horizontal, sheet);
        slider->setAccessibleName(QObject::tr("Лимит памяти ядра"));
        slider->setRange(1, usual.core_memory_mib / memoryStep);
        slider->setPageStep(2);
        const auto megabytes = [](int steps) { return QObject::tr("%1 МБ").arg(steps * memoryStep); };
        const auto showAmount = [=] {
            const auto text = megabytes(slider->value());
            amount->setText(text);
            slider->setAccessibleDescription(text);
        };
        QObject::connect(slider, &QSlider::valueChanged, sheet, showAmount);
        slider->setValue((now.core_memory_mib + memoryStep / 2) / memoryStep);
        showAmount();
        memory.slider(QObject::tr("Лимит памяти ядра"),
                      QObject::tr("Мягкий лимит: ближе к нему ядро чаще освобождает память. По умолчанию 2048 МБ, на слабом компьютере хватит 256."),
                      amount, slider, megabytes(slider->minimum()), megabytes(slider->maximum()));
        auto *unlimited = memory.toggle(QObject::tr("Режим «Без лимита»"),
                                        QObject::tr("Ядро берёт столько памяти, сколько нужно, и не перезапускается из-за неё. Помогает, если под большой нагрузкой рвётся связь."),
                                        now.core_memory_unlimited);
        const auto follow = [=](bool on) {
            slider->setEnabled(!on);
            amount->setEnabled(!on);
        };
        QObject::connect(unlimited, &QAbstractButton::toggled, sheet, follow);
        follow(now.core_memory_unlimited);

        Card links(sheet, QObject::tr("Соединения"));
        auto *idle = links.stepper(QObject::tr("Таймаут простоя"), QObject::tr("Через сколько закрывать соединение, по которому ничего не идёт."),
                                   steps(30, 3600, 30), now.connection_idle_seconds, [](int seconds) { return QObject::tr("%1 с").arg(seconds); });
        const auto limits = steps(0, 4096, 64);
        auto *tcp = links.stepper(QObject::tr("TCP соединений"), QObject::tr("Сколько держать сразу. Сверх лимита закрываются те, что дольше всех молчат."),
                                  limits, now.tcp_connection_limit, connections);
        auto *udp = links.stepper(QObject::tr("UDP соединений"), QObject::tr("То же для звонков, игр и QUIC."), limits, now.udp_connection_limit, connections);

        Card network(sheet, QObject::tr("Сеть"));
        auto *sniffing = network.toggle(QObject::tr("Анализ трафика"),
                                        QObject::tr("Sniffing: ядро узнаёт сайт и протокол по началу соединения. Без него правила по сайтам в режиме «Все приложения» могут не сработать."),
                                        now.traffic_sniffing);
        auto *mtu = network.stepper(QObject::tr("MTU туннеля"),
                                    QObject::tr("Для режима «Все приложения», а не для протокола сервера. Меняйте только при подвисаниях: 1420, затем 1380, затем 1280."),
                                    {1280, 1380, 1420, Configs::defaultTunMtu}, now.vpn_mtu,
                                    [](int value) { return value == Configs::defaultTunMtu ? QObject::tr("Авто") : QString::number(value); });

        QObject::connect(sheet->footerButton(QObject::tr("По умолчанию")), &QPushButton::clicked, sheet, [=] {
            slider->setValue(usual.core_memory_mib / memoryStep);
            unlimited->setChecked(usual.core_memory_unlimited);
            idle->setValue(usual.connection_idle_seconds);
            tcp->setValue(usual.tcp_connection_limit);
            udp->setValue(usual.udp_connection_limit);
            sniffing->setChecked(usual.traffic_sniffing);
            mtu->setValue(usual.vpn_mtu);
        });
        sheet->saveWith([=]() -> QString {
            const auto refusal = Engine::SettingsService::Update(
                [=](Configs::SettingsValues &values) {
                    values.core_memory_mib = slider->value() * memoryStep;
                    values.core_memory_unlimited = unlimited->isChecked();
                    values.connection_idle_seconds = idle->value();
                    values.tcp_connection_limit = tcp->value();
                    values.udp_connection_limit = udp->value();
                    values.traffic_sniffing = sniffing->isChecked();
                    values.vpn_mtu = mtu->value();
                },
                {.interactive = true});
            if (refusal) return refusalText(*refusal, QObject::tr("Не удалось сохранить настройки."));
            return {};
        });
        sheet->present({560, 0});
    }
} // namespace Fenosa
