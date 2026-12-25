// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/Shell.h"
#include "include/ui/fenosa/Home.h"
#include "include/ui/fenosa/Protection.h"
#include "include/ui/fenosa/Widgets.h"

#ifdef Q_OS_MACOS
#include "include/sys/macos/MacOS.h"
#endif

#include <QTimer>
#include <QButtonGroup>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyleHints>
#include <QVBoxLayout>

namespace Fenosa {
    namespace {
        constexpr int foldBelow = 900;

        class Rail final : public QWidget {
        public:
            explicit Rail(QWidget *parent) : QWidget(parent) {}
            bool folded = false;

        protected:
            void paintEvent(QPaintEvent *) override {
                const auto &c = colors();
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing);
                // Fade the sidebar into the window colour at the native title bar.
                QLinearGradient backdrop(0, 0, 0, 120);
                backdrop.setColorAt(0, c.window);
                backdrop.setColorAt(1, c.side);
                p.fillRect(rect(), backdrop);
                p.fillRect(QRect(width() - 1, 16, 1, height() - 32), c.stroke);
                const QRectF badge(folded ? (width() - 36) / 2.0 : 24, 18, 36, 36);
                p.setPen(Qt::NoPen);
                p.setBrush(wingBrush(badge));
                p.drawRoundedRect(badge, 11, 11);
                p.fillPath(wingMark(badge.adjusted(6, 6, -6, -6)), c.onAccent);
                if (folded) return;
                p.setPen(c.text);
                p.setFont(Fenosa::font(21, QFont::Bold));
                p.drawText(QRectF(71, 18, width() - 76, 36), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Feno"));
            }
        };
    } // namespace

    Shell::Shell(Backend *backend, QWidget *parent) : QWidget(parent), m_backend(backend) {
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        m_content = new QWidget(this);
        outer->addWidget(m_content);
        m_content->setObjectName("fenosa");
        m_content->setAttribute(Qt::WA_StyledBackground);
        auto *columns = new QHBoxLayout(m_content);
        columns->setContentsMargins(0, 0, 0, 0);
        columns->setSpacing(0);
        m_rail = new Rail(m_content);
        auto *rail = new QVBoxLayout(m_rail);
        rail->setContentsMargins(12, 80, 13, 18);
        rail->setSpacing(5);
        m_nav = new QButtonGroup(this);
        const struct {
            Glyph glyph;
            QString text;
            Page page;
        } entries[] = {
            {Glyph::Plug, tr("Подключение"), Connection},
            {Glyph::Shield, tr("Через VPN"), ViaVpn},
            {Glyph::Globe, tr("Без VPN"), Bypass},
            {Glyph::Sliders, tr("Настройки"), Shields},
        };
        for (const auto &[glyph, text, page] : entries) {
            auto *button = new NavButton(glyph, text, m_rail);
            m_nav->addButton(button, page);
            m_buttons.append(button);
            rail->addWidget(button);
        }
        rail->addStretch(1);
        m_update = new NavButton(Glyph::Update, tr("Проверить обновления"), m_rail);
        m_update->setObjectName("update");
        m_update->setCheckable(false);
        rail->addWidget(m_update);
        rail->addSpacing(4);
        connect(m_update, &QAbstractButton::clicked, this, &Shell::updateAsked);
        m_scheme = new Segments({{Glyph::Screen, tr("Как в системе"), tr("Тема как в системе")}, {Glyph::Sun, tr("Светлая"), tr("Светлая тема (по умолчанию)")}, {Glyph::Moon, tr("Тёмная"), tr("Тёмная тема")}},
                                tr("Тема"), true, m_rail);
        m_themeRow = new QWidget(m_rail);
        auto *themeRow = new QHBoxLayout(m_themeRow);
        themeRow->setContentsMargins(14, 0, 10, 0);
        themeRow->addWidget(makeLabel(tr("Тема"), "muted", m_themeRow));
        themeRow->addStretch();
        themeRow->addWidget(m_scheme);
        rail->addWidget(m_themeRow);
        m_compactTheme = new GlyphButton(Glyph::Sun, tr("Тема"), m_rail);
        rail->addWidget(m_compactTheme, 0, Qt::AlignHCenter);
        connect(m_compactTheme, &QAbstractButton::clicked, this, [this] {
            auto *menu = makeMenu(m_compactTheme);
            const QStringList labels{tr("Как в системе"), tr("Светлая"), tr("Тёмная")};
            for (int i = 0; i < labels.size(); ++i) {
                QAction *action = menu->addAction(labels.at(i));
                action->setCheckable(true);
                action->setChecked(i == m_scheme->current());
                connect(action, &QAction::triggered, this, [this, i] { selectScheme(i); });
            }
            menu->popup(m_compactTheme->mapToGlobal(QPoint(m_compactTheme->width(), 0)));
        });
        columns->addWidget(m_rail);
        m_pages = new QStackedWidget(m_content);
        columns->addWidget(m_pages, 1);
        m_toast = new Toast(this);

        connect(m_nav, &QButtonGroup::idClicked, this, [this](int id) { open(static_cast<Page>(id)); });
        connect(m_scheme, &Segments::picked, this, &Shell::selectScheme);
        connect(m_backend, &Backend::notice, m_toast, &Toast::say);
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] { dress(); });

        const auto shortcut = [this](const QKeySequence &keys, auto &&act) {
            auto *s = new QShortcut(keys, m_content);
            s->setContext(Qt::WidgetWithChildrenShortcut);
            connect(s, &QShortcut::activated, this, act);
        };
        shortcut(QKeySequence::Find, [this] {
            open(Connection);
            m_home->focusSearch();
        });
        for (int i = 0; i < 4; ++i) shortcut(QKeySequence(Qt::ALT | static_cast<Qt::Key>(Qt::Key_1 + i)), [this, i] { open(static_cast<Page>(i)); });

        m_scheme->setCurrent(m_backend->scheme());
        dress();
        open(Connection);
        fold();
        // Warm the application index after the first frame, before the tab is opened.
        QTimer::singleShot(350, this, [this] { pageAt(ViaVpn); });
    }

    void Shell::selectScheme(int index) {
        m_scheme->setCurrent(index);
        m_backend->setScheme(index);
        dress();
    }

    void Shell::dress() {
        const int scheme = m_backend->scheme();
        const bool dark = scheme == 2 || (scheme == 0 && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
        Theme::instance()->setDark(dark);
        const QString sheet = Theme::instance()->sheet() + QStringLiteral("#fenosa QFrame#rule { background: %1; border: 0; margin-left: 68px; }").arg(colors().stroke.name());
        if (m_content->styleSheet() != sheet) m_content->setStyleSheet(sheet);
#ifdef Q_OS_MACOS
        if (isVisible()) Mac_SetTitleBarBackground(window()->winId(), colors().window);
#endif
        update();
    }

    QWidget *Shell::pageAt(Page page) {
        // Pages other than the first are built when first opened.
        if (m_lazy[page] != nullptr) return m_lazy[page];
        QWidget *widget = nullptr;
        switch (page) {
            case Connection: widget = m_home = new Home(m_backend, m_pages); break;
            case ViaVpn: widget = m_backend->makeRoutes(true, m_pages); break;
            case Bypass: widget = m_backend->makeRoutes(false, m_pages); break;
            case Shields: widget = new Protection(m_backend, m_pages); break;
        }
        m_pages->addWidget(widget);
        return m_lazy[page] = widget;
    }

    void Shell::open(Page page) {
        m_page = page;
        m_pages->setCurrentWidget(pageAt(page));
        m_nav->button(page)->setChecked(true);
        m_toast->raise();
        emit pageChanged(page);
    }

    void Shell::showUpdateCheck(bool isRunning) {
        m_update->setEnabled(!isRunning);
        m_update->setText(isRunning ? tr("Проверяем…") : tr("Проверить обновления"));
        m_update->update();
    }

    void Shell::fold() {
        const bool folded = width() < foldBelow;
        static_cast<Rail *>(m_rail)->folded = folded;
        m_rail->setFixedWidth(folded ? 73 : 228);
        for (auto *button : m_buttons) button->setCompact(folded);
        m_update->setCompact(folded);
        m_themeRow->setVisible(!folded);
        m_compactTheme->setVisible(folded);
        m_rail->update();
    }

#ifdef Q_OS_MACOS
    void Shell::showEvent(QShowEvent *event) {
        QWidget::showEvent(event);
        Mac_SetTitleBarBackground(window()->winId(), colors().window);
    }
#endif

    void Shell::resizeEvent(QResizeEvent *event) {
        QWidget::resizeEvent(event);
        fold();
    }
} // namespace Fenosa
