// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/Protection.h"
#include "include/ui/fenosa/Widgets.h"

#include <QCheckBox>
#include <QDialog>
#include <QFormLayout>
#include <QIntValidator>
#include <QLineEdit>
#include <QPushButton>
#include <QUrl>
#include <QHBoxLayout>
#include <QAbstractButton>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace Fenosa {
    namespace {
        class GlyphTile final : public QWidget {
        public:
            GlyphTile(Glyph glyph, QWidget *parent) : QWidget(parent), m_glyph(glyph) { setFixedSize(38, 38); }

        protected:
            void paintEvent(QPaintEvent *) override {
                const auto &c = colors();
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing);
                p.setPen(Qt::NoPen);
                p.setBrush(c.accentSoft);
                p.drawRoundedRect(rect(), 11, 11);
                drawGlyph(p, m_glyph, QRectF(9, 9, 20, 20), c.accentText);
            }

        private:
            Glyph m_glyph;
        };

        // The whole row switches, not just the small toggle.
        class SwitchRow final : public QWidget {
        public:
            SwitchRow(Toggle *toggle, QWidget *parent) : QWidget(parent), m_toggle(toggle) { setCursor(Qt::PointingHandCursor); }

        protected:
            void mouseReleaseEvent(QMouseEvent *event) override {
                if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()) && m_toggle->isEnabled()) m_toggle->click();
            }

        private:
            Toggle *m_toggle;
        };

        // Leads to a dialog of its own.
        class SectionRow final : public QAbstractButton {
        public:
            SectionRow(Glyph glyph, const QString &title, const QString &text, QWidget *parent) : QAbstractButton(parent) {
                setAccessibleName(title);
                setAccessibleDescription(text);
                setCursor(Qt::PointingHandCursor);
                setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
                auto *cells = new QHBoxLayout(this);
                cells->setContentsMargins(14, 8, 44, 8);
                cells->setSpacing(14);
                cells->addWidget(new GlyphTile(glyph, this), 0, Qt::AlignVCenter);
                auto *words = new QVBoxLayout;
                words->setSpacing(2);
                words->addWidget(makeLabel(title, "strong", this));
                auto *detail = makeLabel(text, "muted", this);
                detail->setWordWrap(true);
                words->addWidget(detail);
                cells->addLayout(words, 1);
                // A click on the words is a click on the row.
                for (auto *part : findChildren<QWidget *>()) part->setAttribute(Qt::WA_TransparentForMouseEvents);
            }

            [[nodiscard]] QSize sizeHint() const override { return layout()->sizeHint(); }

        protected:
            void enterEvent(QEnterEvent *event) override {
                QAbstractButton::enterEvent(event);
                update();
            }
            void leaveEvent(QEvent *event) override {
                QAbstractButton::leaveEvent(event);
                update();
            }
            void paintEvent(QPaintEvent *) override {
                const auto &c = colors();
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing);
                const QRectF area = QRectF(rect()).adjusted(5, 1, -5, -1);
                if (underMouse() || isDown()) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(isDown() ? c.hover : c.raised);
                    p.drawRoundedRect(area, 10, 10);
                }
                if (hasFocus()) {
                    p.setPen(QPen(c.accent, 1.5));
                    p.setBrush(Qt::NoBrush);
                    p.drawRoundedRect(area.adjusted(1, 1, -1, -1), 10, 10);
                }
                const QPointF tip(width() - 20, height() / 2.0);
                p.setPen(QPen(c.faint, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.drawPolyline(QPolygonF{tip + QPointF(-5, -5), tip, tip + QPointF(-5, 5)});
            }
        };
    } // namespace

    Protection::Protection(Backend *backend, QWidget *parent) : QWidget(parent), m_backend(backend) {
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        outer->addWidget(scroll);
        auto *page = new QWidget;
        auto *box = new QVBoxLayout(page);
        box->setContentsMargins(24, 16, 20, 20);
        box->setSpacing(8);
        auto *header = new QHBoxLayout;
        header->addWidget(makeLabel(tr("Настройки"), "title", page), 1);
        auto *probes = new PillButton(Glyph::Signal, tr("Проверки и обновления"), false, page);
        probes->setObjectName("probeOptions");
        header->addWidget(probes);
        box->addLayout(header);
        connect(probes, &QAbstractButton::clicked, this, &Protection::openCheckOptions);

        QVBoxLayout *group = nullptr;
        bool first = true;
        const auto begin = [&](const QString &title) {
            box->addSpacing(5);
            box->addWidget(makeLabel(title, "strong", page));
            auto *card = new QFrame(page);
            card->setObjectName("card");
            group = new QVBoxLayout(card);
            group->setContentsMargins(0, 4, 0, 4);
            group->setSpacing(0);
            box->addWidget(card);
            first = true;
        };
        const auto separate = [&] {
            if (!std::exchange(first, false)) {
                auto *rule = new QFrame(page);
                rule->setObjectName("rule");
                rule->setFixedHeight(1);
                group->addWidget(rule);
            }
        };
        const auto section = [&](Section which, Glyph glyph, const QString &title, const QString &text) {
            auto *line = new SectionRow(glyph, title, text, page);
            separate();
            group->addWidget(line);
            connect(line, &QAbstractButton::clicked, this, [this, which] { m_backend->openSection(which); });
        };
        const auto row = [&](ShieldItem item, Glyph glyph, const QString &title, const QString &text) {
            auto *toggle = new Toggle(title, page);
            toggle->setAccessibleDescription(text);
            auto *line = new SwitchRow(toggle, page);
            auto *cells = new QHBoxLayout(line);
            cells->setContentsMargins(14, 8, 14, 8);
            cells->setSpacing(14);
            cells->addWidget(new GlyphTile(glyph, line), 0, Qt::AlignVCenter);
            auto *words = new QVBoxLayout;
            words->setSpacing(2);
            words->addWidget(makeLabel(title, "strong", line));
            auto *detail = makeLabel(text, "muted", line);
            detail->setWordWrap(true);
            words->addWidget(detail);
            auto *note = makeLabel({}, "note", line);
            note->setWordWrap(true);
            note->hide();
            words->addWidget(note);
            cells->addLayout(words, 1);
            cells->addWidget(toggle, 0, Qt::AlignVCenter);
            separate();
            group->addWidget(line);
            m_rows.insert(static_cast<int>(item), {toggle, note});
            connect(toggle, &QAbstractButton::toggled, this, [this, item](bool on) { m_backend->setShield(item, on); });
        };

        begin(tr("Соединение"));
        row(ShieldItem::DnsGuard, Glyph::Drop, tr("Защита от утечки DNS"),
            tr("В режиме «Все приложения» запросы адресов сайтов идут через Feno."));
        row(ShieldItem::BlockAds, Glyph::Block, tr("Блокировать рекламу и трекеры"),
            tr("Отсекает запросы к известным рекламным сетям и службам отслеживания."));
        row(ShieldItem::KillSwitch, Glyph::Lock, tr("Блокировать интернет без VPN"),
            tr("Интернет отключится и при обрыве связи, и при ручном отключении VPN."));
        section(Section::Rules, Glyph::Globe, tr("Правила и DNS"),
                tr("Набор правил, что идёт через VPN, а что напрямую, и серверы DNS."));
        section(Section::Performance, Glyph::Gauge, tr("Производительность"),
                tr("Память и соединения ядра Xray, анализ трафика и MTU."));

        begin(tr("Запуск"));
        row(ShieldItem::StartWithSystem, Glyph::Power, tr("Запускать при входе в систему"),
            tr("Feno будет запускаться вместе с компьютером."));
#ifdef Q_OS_WIN
        row(ShieldItem::DesktopShortcut, Glyph::Link, tr("Ярлык на рабочем столе"),
            tr("Открывает Feno из её папки. Сам файл Feno.exe отдельно от папки не работает."));
#endif
        row(ShieldItem::StartHidden, Glyph::Screen, tr("Запускать в фоне"),
            tr("Окно можно открыть через значок Feno в области уведомлений."));
        row(ShieldItem::Resume, Glyph::Refresh, tr("Восстанавливать подключение"),
            tr("При запуске Feno подключится к последнему активному серверу."));

        begin(tr("Интерфейс"));
        row(ShieldItem::Animations, Glyph::Bolt, tr("Плавные анимации"),
            tr("Отключите, чтобы снизить нагрузку на слабый компьютер."));

        begin(tr("Данные и помощь"));
        section(Section::Codes, Glyph::Key, tr("Одноразовые коды"),
                tr("Коды для входа на серверы и в сервисы, как в приложении-аутентификаторе."));
        section(Section::Backups, Glyph::Folder, tr("Резервные копии"),
                tr("Сохраняют подписки, правила и настройки в файл или в облако."));
        section(Section::Diagnostics, Glyph::Info, tr("Диагностика"),
                tr("Журнал работы и перезапуск ядра, если что-то не подключается."));

        auto *more = new PillButton(Glyph::Sliders, tr("Дополнительно"), false, page);
        more->setObjectName("moreProtection");
        more->setCheckable(true);
        more->setAccessibleDescription(tr("Подписки, IPv6 и локальный доступ"));
        box->addSpacing(4);
        box->addWidget(more, 0, Qt::AlignLeft);
        auto *details = new QWidget(page);
        box->addWidget(details);
        box->addStretch(1);
        box = new QVBoxLayout(details);
        box->setContentsMargins(0, 0, 0, 0);
        box->setSpacing(8);
        details->hide();
        connect(more, &QAbstractButton::toggled, this, [details, more](bool open) {
            details->setVisible(open);
            more->setText(open ? tr("Скрыть дополнительные настройки") : tr("Дополнительно"));
            more->setAccessibleName(more->text());
            more->updateGeometry();
        });

        begin(tr("Подписки и сеть"));
        row(ShieldItem::HttpsOnly, Glyph::Link, tr("Только защищённые подписки"),
            tr("Разрешает загружать подписки только по HTTPS."));
        row(ShieldItem::CheckCertificates, Glyph::Check, tr("Проверять сертификаты"),
            tr("Проверяет подлинность сервера при загрузке подписки."));
        row(ShieldItem::Ipv6, Glyph::Globe, tr("IPv6 через Feno"),
            tr("Для сетей с адресами IPv6. Сервер должен поддерживать этот протокол."));

        begin(tr("Локальный доступ"));
        row(ShieldItem::RandomPort, Glyph::Dice, tr("Новый порт при каждом запуске"),
            tr("Приложения с ручной настройкой прокси потребуют обновления порта."));
        row(ShieldItem::ProxyPassword, Glyph::Key, tr("Пароль на локальный прокси"),
            tr("Требует пароль для доступа к прокси в режиме «Все приложения»."));
        row(ShieldItem::LanOpen, Glyph::Lan, tr("Открыть прокси для домашней сети"),
            tr("Разрешает устройствам в локальной сети использовать этот прокси."));
        row(ShieldItem::RemoteControl, Glyph::Screen, tr("Управление из других программ"),
            tr("Программы на этом компьютере смогут управлять Feno по ключу."));
        section(Section::LocalAccess, Glyph::Plug, tr("Порты и ключи"),
                tr("Порт прокси, логин и пароль, доступ из домашней сети, ключ для других программ."));

        scroll->setWidget(page);

        connect(m_backend, &Backend::shieldChanged, this, &Protection::sync);
        connect(m_backend, &Backend::statusChanged, this, &Protection::sync);
        connect(Theme::instance(), &Theme::changed, this, &Protection::sync);
        sync();
    }

    void Protection::openCheckOptions() {
        auto *dialog = new QDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(tr("Проверки и обновления"));
        dialog->setObjectName("fenosaDialog");
        dialog->setMinimumWidth(510);
        auto *outer = new QVBoxLayout(dialog);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);
        auto *scroll = new QScrollArea(dialog);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *content = new QWidget(scroll);
        auto *layout = new QVBoxLayout(content);
        layout->setContentsMargins(24, 20, 24, 8);
        layout->setSpacing(9);
        layout->addWidget(makeLabel(tr("Проверки и обновления"), "heading", dialog));
        auto *intro = makeLabel(tr("Общие настройки для всех подписок и серверов."), "muted", dialog);
        intro->setWordWrap(true);
        layout->addWidget(intro);

        const CheckOptions initial = m_backend->checkOptions();
        layout->addSpacing(3);
        layout->addWidget(makeLabel(tr("Проверка задержки"), "strong", dialog));
        auto *form = new QFormLayout;
        form->setVerticalSpacing(9);
        form->setHorizontalSpacing(16);
        layout->addLayout(form);
        auto *method = makeLabel(tr("HTTP GET через сервер"), "strong", dialog);
        method->setToolTip(tr("Feno запрашивает небольшой сайт через каждый сервер и измеряет полное время до ответа. "
                              "ICMP-пинг проверяет только адрес и не подтверждает, что через сервер работает интернет."));
        method->setAccessibleDescription(method->toolTip());
        form->addRow(tr("Способ"), method);
        auto *url = new QLineEdit(initial.url, dialog);
        url->setAccessibleName(tr("Адрес для проверки"));
        url->setPlaceholderText(tr("Адрес сайта для проверки"));
        form->addRow(tr("Адрес проверки"), url);
        const auto number = [dialog, form](const QString &title, int value, int lo, int hi) {
            auto *edit = new QLineEdit(QString::number(value), dialog);
            edit->setAccessibleName(title);
            edit->setValidator(new QIntValidator(lo, hi, edit));
            form->addRow(title, edit);
            return edit;
        };
        auto *timeout = number(tr("Ждать ответ, мс"), initial.timeoutMs, 0, 60000);
        auto *parallel = number(tr("Серверов одновременно"), initial.parallel, 0, 499);
        auto *probeHint = makeLabel(tr("0 — автоматически: 5 секунд ожидания и до 100 серверов одновременно. "
                                       "HTTP GET показывает реальную задержку до сайта через выбранный сервер."), "muted", dialog);
        probeHint->setWordWrap(true);
        layout->addWidget(probeHint);

        layout->addSpacing(3);
        layout->addWidget(makeLabel(tr("Проверка скорости"), "strong", dialog));
        auto *speedForm = new QFormLayout;
        speedForm->setVerticalSpacing(9);
        speedForm->setHorizontalSpacing(16);
        layout->addLayout(speedForm);
        auto *speed = new QLineEdit(QString::number(initial.speedMs), dialog);
        speed->setAccessibleName(tr("Таймаут замера скорости, мс"));
        speed->setValidator(new QIntValidator(1, 3600000, speed));
        speedForm->addRow(tr("Таймаут замера, мс"), speed);
        auto *speedHint = makeLabel(tr("Ограничивает ожидание загрузки и отдачи по отдельности. "
                                       "Чем больше скорость сервера, тем больше трафика успеет пройти за это время."), "muted", dialog);
        speedHint->setWordWrap(true);
        layout->addWidget(speedHint);

        layout->addSpacing(3);
        layout->addWidget(makeLabel(tr("Автообновление подписок"), "strong", dialog));
        auto *autoUpdate = new QCheckBox(tr("Обновлять все подписки автоматически"), dialog);
        autoUpdate->setChecked(initial.autoUpdate);
        layout->addWidget(autoUpdate);
        auto *intervalRow = new QHBoxLayout;
        intervalRow->setSpacing(8);
        intervalRow->addWidget(makeLabel(tr("Каждые"), "muted", dialog));
        auto *minutes = new QLineEdit(QString::number(initial.updateMinutes), dialog);
        minutes->setAccessibleName(tr("Интервал автообновления в минутах"));
        minutes->setValidator(new QIntValidator(5, 525600, minutes));
        minutes->setFixedWidth(90);
        intervalRow->addWidget(minutes);
        intervalRow->addWidget(makeLabel(tr("минут"), "muted", dialog));
        intervalRow->addStretch();
        layout->addLayout(intervalRow);
        auto *respect = new QCheckBox(tr("Учитывать интервал, который сообщает провайдер"), dialog);
        respect->setChecked(initial.respectServerInterval);
        respect->setToolTip(tr("Если подписка сообщает свой profile-update-interval, он заменит общий интервал."));
        layout->addWidget(respect);
        auto *updateHint = makeLabel(tr("По умолчанию — каждые 5 минут. Для отдельной подписки своё расписание "
                                        "можно задать в её меню «…»."), "muted", dialog);
        updateHint->setWordWrap(true);
        layout->addWidget(updateHint);
        const auto syncEnabled = [autoUpdate, minutes, respect] {
            minutes->setEnabled(autoUpdate->isChecked());
            respect->setEnabled(autoUpdate->isChecked());
        };
        QObject::connect(autoUpdate, &QCheckBox::toggled, dialog, syncEnabled);
        syncEnabled();
        scroll->setWidget(content);
        outer->addWidget(scroll, 1);
        auto *footer = new QWidget(dialog);
        auto *footerLayout = new QVBoxLayout(footer);
        footerLayout->setContentsMargins(24, 0, 24, 20);
        footerLayout->setSpacing(9);

        auto *error = makeLabel({}, "muted", dialog);
        error->setWordWrap(true);
        error->setTextFormat(Qt::PlainText);
        error->hide();
        footerLayout->addWidget(error);
        auto *buttons = new QHBoxLayout;
        auto *reset = new QPushButton(tr("По умолчанию"), dialog);
        auto *cancel = new QPushButton(tr("Отмена"), dialog);
        auto *save = new QPushButton(tr("Сохранить"), dialog);
        save->setObjectName("primary");
        save->setDefault(true);
        buttons->addWidget(reset);
        buttons->addStretch();
        buttons->addWidget(cancel);
        buttons->addWidget(save);
        footerLayout->addLayout(buttons);
        outer->addWidget(footer);
        connect(reset, &QPushButton::clicked, dialog, [=] {
            url->setText(QStringLiteral("http://cp.cloudflare.com/"));
            timeout->setText(QStringLiteral("5000"));
            parallel->setText(QStringLiteral("20"));
            speed->setText(QStringLiteral("5000"));
            autoUpdate->setChecked(true);
            minutes->setText(QStringLiteral("5"));
            respect->setChecked(false);
            error->hide();
        });
        connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
        connect(save, &QPushButton::clicked, dialog, [=, this] {
            const auto address = url->text().trimmed();
            const QUrl target(address, QUrl::StrictMode);
            QString problem;
            if (!target.isValid() || target.host().isEmpty() || !target.userInfo().isEmpty()
                || (target.scheme() != "http" && target.scheme() != "https"))
                problem = tr("Введите полный адрес сайта с http:// или https:// без логина и пароля.");
            else if (!timeout->hasAcceptableInput()) problem = tr("Введите время ожидания от 0 до 60 000 мс.");
            else if (!parallel->hasAcceptableInput()) problem = tr("Введите число серверов от 0 до 499.");
            else if (!speed->hasAcceptableInput()) problem = tr("Введите таймаут замера от 1 до 3 600 000 мс.");
            else if (autoUpdate->isChecked() && !minutes->hasAcceptableInput())
                problem = tr("Введите интервал автообновления от 5 до 525 600 минут.");
            else {
                CheckOptions edited = initial;
                edited.url = address;
                edited.timeoutMs = timeout->validator()->locale().toInt(timeout->text());
                edited.parallel = parallel->validator()->locale().toInt(parallel->text());
                edited.speedMs = speed->validator()->locale().toInt(speed->text());
                edited.autoUpdate = autoUpdate->isChecked();
                if (edited.autoUpdate) edited.updateMinutes = minutes->validator()->locale().toInt(minutes->text());
                edited.respectServerInterval = respect->isChecked();
                problem = m_backend->saveCheckOptions(edited);
            }
            if (problem.isEmpty()) return dialog->accept();
            error->setText(problem);
            error->show();
        });
        // Apply the sheet after the widgets exist so their style-based size hints include the field padding.
        dialog->setStyleSheet(Theme::instance()->sheet());
        dialog->open();
        // Qt polishes style-based field height only when the window is shown; resize once the event loop runs.
        QTimer::singleShot(0, dialog, [dialog, content, footer] {
            QSize target = dialog->sizeHint();
            target.setWidth(std::max(target.width(), dialog->minimumWidth()));
            const int wanted = content->sizeHint().height() + footer->sizeHint().height();
            const int room = std::max(360, dialog->screen()->availableGeometry().height() - 80);
            target.setHeight(std::clamp(std::max(target.height(), wanted), 360, room));
            dialog->resize(target);
        });
    }

    void Protection::sync() {
        const Shield s = m_backend->shield();
        const Mode mode = m_backend->status().mode;
        const auto put = [this](ShieldItem item, bool on, const QString &note = {}, bool risk = false) {
            const auto &row = m_rows[static_cast<int>(item)];
            if (row.toggle->isChecked() != on) row.toggle->settle(on);
            row.note->setVisible(!note.isEmpty());
            if (note.isEmpty()) return;
            row.note->setText(note);
            row.note->setStyleSheet(QStringLiteral("color: %1; font-size: 13px;").arg((risk ? colors().fair : colors().accentText).name()));
        };
        const bool whole = usesTun(mode);
        const bool passwordActive = mode == Mode::WholePc && s.proxyPassword;
        const QString asleep = tr("Сейчас выбран другой режим.");
        put(ShieldItem::KillSwitch, s.killSwitch, !s.killSwitchProblem.isEmpty() ? s.killSwitchProblem : s.killSwitch && !whole
                ? tr("Приложения без прокси останутся без доступа к сети.") : QString(), true);
        put(ShieldItem::DnsGuard, s.dnsGuard, s.dnsGuard && !whole ? asleep : QString(), true);
        put(ShieldItem::Ipv6, s.ipv6);
        put(ShieldItem::HttpsOnly, s.httpsOnly);
        put(ShieldItem::CheckCertificates, s.checkCertificates, s.checkCertificates ? QString() : tr("Проверка подлинности отключена."), true);
        put(ShieldItem::BlockAds, s.blockAds);
        put(ShieldItem::RandomPort, s.randomPort);
        put(ShieldItem::ProxyPassword, s.proxyPassword,
            s.proxyPassword && usesProxy(mode) ? tr("Для пароля отключите системный прокси и включите «Все приложения».")
                                               : s.proxyPassword && !whole ? asleep : QString(), true);
        put(ShieldItem::LanOpen, s.lanOpen, s.lanOpen && !passwordActive ? tr("Устройства в сети могут подключаться без пароля.") : QString(), true);
        put(ShieldItem::RemoteControl, s.remoteControl);
        put(ShieldItem::StartWithSystem, s.startWithSystem);
#ifdef Q_OS_WIN
        put(ShieldItem::DesktopShortcut, s.desktopShortcut);
        m_rows[static_cast<int>(ShieldItem::DesktopShortcut)].toggle->setEnabled(s.desktopPossible);
#endif
        put(ShieldItem::Resume, s.resume);
        put(ShieldItem::StartHidden, s.startHidden, s.trayAvailable ? QString() : tr("Значок Feno недоступен."), true);
        put(ShieldItem::Animations, s.animations);
        m_rows[static_cast<int>(ShieldItem::StartHidden)].toggle->setEnabled(s.trayAvailable || s.startHidden);
    }
} // namespace Fenosa
