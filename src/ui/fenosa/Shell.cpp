// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/Shell.h"
#include "include/ui/fenosa/Home.h"
#include "include/ui/fenosa/Protection.h"
#include "include/ui/fenosa/Widgets.h"

#ifdef Q_OS_MACOS
#include "include/sys/macos/MacOS.h"
#endif

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif
#include <QTimer>
#include <QButtonGroup>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QFontMetrics>
#include <QPainter>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyleHints>
#include <QVBoxLayout>

namespace Fenosa {
    namespace {
#ifdef Q_OS_WIN
        void syncCaption(WId id) {
            const HWND hwnd = reinterpret_cast<HWND>(id);
            const auto &c = colors();
            const BOOL dark = c.dark;
            const auto rgb = [](QColor v) { return RGB(v.red(), v.green(), v.blue()); };
            const COLORREF background = rgb(c.window), foreground = rgb(c.text);
            // Older Windows SDKs lack these enum names. Unsupported attributes leave native defaults.
            DwmSetWindowAttribute(hwnd, 20 /* immersive dark mode */, &dark, sizeof(dark));
            DwmSetWindowAttribute(hwnd, 35 /* caption color */, &background, sizeof(background));
            DwmSetWindowAttribute(hwnd, 36 /* text color */, &foreground, sizeof(foreground));
        }
#endif
        constexpr int foldBelow = 940;

        class Rail final : public QWidget {
        public:
            explicit Rail(QWidget *parent) : QWidget(parent) {}
            bool folded = false;

        protected:
            void paintEvent(QPaintEvent *) override {
                const auto &c = colors();
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing);
                QLinearGradient backdrop(0, 0, 0, height());
                backdrop.setColorAt(0, c.window);
                backdrop.setColorAt(1, c.side);
                p.fillRect(rect(), backdrop);
                p.fillRect(QRect(0, height() - 1, width(), 1), c.stroke);
                const QRectF badge(18, (height() - 32) / 2.0, 32, 32);
                p.fillPath(wingMark(badge), wingBrush(badge));
                if (folded) return;
                p.setPen(c.text);
                p.setFont(Fenosa::font(21, QFont::Bold));
                p.drawText(QRectF(58, 0, 65, height()), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Feno"));
                p.fillRect(QRect(124, 17, 1, height() - 34), c.stroke);
            }
        };

        class ThemeChoice final : public QAbstractButton {
        public:
            ThemeChoice(int scheme, const QString &label, QWidget *parent) : QAbstractButton(parent), m_scheme(scheme) {
                setText(label);
                setAccessibleName(label);
                setCheckable(true);
                setCursor(Qt::PointingHandCursor);
                setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            }

            QSize sizeHint() const override { return {96, 98}; }

        protected:
            void paintEvent(QPaintEvent *) override {
                const auto &c = colors();
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing);
                const QRectF panel(2, 2, width() - 4, height() - 29);
                QPainterPath clip;
                clip.addRoundedRect(panel, 9, 9);
                p.save();
                p.setClipPath(clip);
                const QColor light(229, 239, 255), dark(16, 29, 49);
                p.fillRect(panel, m_scheme == 2 ? dark : light);
                if (m_scheme == 0) {
                    QPainterPath half;
                    half.moveTo(panel.topRight());
                    half.lineTo(panel.bottomLeft());
                    half.lineTo(panel.bottomRight());
                    p.fillPath(half, dark);
                }
                p.setPen(QPen(QColor(48, 132, 238, 120), 0.9));
                for (int y = 16; y < height(); y += 6) {
                    QPainterPath curve;
                    curve.moveTo(0, y + 15);
                    curve.cubicTo(width() * .42, y + 16, width() * .48, y - 18, width(), y - 7);
                    p.drawPath(curve);
                }
                p.restore();
                p.setPen(QPen(isChecked() || hasFocus() ? c.accent : underMouse() ? c.accentText : c.stroke, isChecked() ? 2 : 1));
                p.drawPath(clip);
                if (isChecked()) {
                    const QRectF dot(width() - 26, 7, 18, 18);
                    p.setPen(Qt::NoPen);
                    p.setBrush(c.accent);
                    p.drawEllipse(dot);
                    drawGlyph(p, Glyph::Check, dot.adjusted(3, 3, -3, -3), c.onAccent);
                }
                p.setPen(isChecked() ? c.accentText : c.text);
                p.setFont(Fenosa::font(13, QFont::Medium));
                p.drawText(QRect(0, height() - 24, width(), 24), Qt::AlignCenter, text());
            }

        private:
            int m_scheme;
        };
    } // namespace

    Shell::Shell(Backend *backend, QWidget *parent) : QWidget(parent), m_backend(backend) {
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        m_content = new QWidget(this);
        outer->addWidget(m_content);
        m_content->setObjectName("fenosa");
        m_content->setAttribute(Qt::WA_StyledBackground);
        auto *columns = new QVBoxLayout(m_content);
        columns->setContentsMargins(0, 0, 0, 0);
        columns->setSpacing(0);
        m_rail = new Rail(m_content);
        auto *rail = new QHBoxLayout(m_rail);
        m_rail->setFixedHeight(68);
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
        m_settings = new QWidget(m_content);
        m_settings->hide();
        m_settingsLayout = new QHBoxLayout(m_settings);
        m_settingsLayout->setContentsMargins(0, 0, 0, 0);
        m_appearance = new QVBoxLayout;
        m_appearance->addWidget(makeLabel(tr("Оформление"), "strong", m_settings));
        auto *choices = new QHBoxLayout;
        m_scheme = new QButtonGroup(this);
        const QStringList labels{tr("Системная"), tr("Светлая"), tr("Тёмная")};
        for (int i = 0; i < labels.size(); ++i) {
            auto *choice = new ThemeChoice(i, labels.at(i), m_settings);
            m_scheme->addButton(choice, i);
            choices->addWidget(choice);
        }
        m_appearance->addLayout(choices);
        m_update = new NavButton(Glyph::Update, tr("Проверить обновления"), m_settings);
        m_update->setObjectName("update");
        m_update->setCheckable(false);
        m_update->setMinimumWidth(222);
        m_appearance->addWidget(m_update);
        connect(m_update, &QAbstractButton::clicked, this, &Shell::updateAsked);
        m_settingsLayout->addLayout(m_appearance);
        columns->addWidget(m_rail);
        m_pages = new QStackedWidget(m_content);
        columns->addWidget(m_pages, 1);
        m_toast = new Toast(this);

        connect(m_nav, &QButtonGroup::idClicked, this, [this](int id) { open(static_cast<Page>(id)); });
        connect(m_scheme, &QButtonGroup::idClicked, this, &Shell::selectScheme);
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

        if (auto *choice = m_scheme->button(m_backend->scheme())) choice->setChecked(true);
        dress();
        open(Connection);
        rail->addWidget(m_home->subscriptionControls());
        fold();
        // Warm the application index after the first frame, before the tab is opened.
        QTimer::singleShot(350, this, [this] { pageAt(ViaVpn); });
    }

    void Shell::selectScheme(int index) {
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
#elif defined(Q_OS_WIN)
        if (isVisible()) syncCaption(window()->winId());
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
            case Shields:
                widget = m_settings;
                m_settingsLayout->insertWidget(0, new Protection(m_backend, m_settings), 1);
                break;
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
        m_rail->layout()->setContentsMargins(folded ? 60 : 138, 6, 12, 6);
        for (auto *button : m_buttons) {
            button->setCompact(folded);
            const int label = QFontMetrics(Fenosa::font(15, QFont::DemiBold)).horizontalAdvance(button->text());
            button->setFixedWidth(folded ? 48 : label + 58);
        }
        m_home->subscriptionControls()->setMaximumWidth(qBound(180, width() - (folded ? 300 : 760), 310));
        m_settingsLayout->setDirection(folded ? QBoxLayout::BottomToTop : QBoxLayout::LeftToRight);
        m_appearance->setContentsMargins(folded ? 6 : 14, 14, folded ? 6 : 20, 12);
        m_appearance->setDirection(folded ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
        for (auto *choice : m_scheme->buttons()) choice->setFixedSize(folded ? 82 : 96, folded ? 62 : 98);
        m_settingsLayout->setAlignment(m_appearance, folded ? Qt::AlignVCenter : Qt::AlignTop);
        m_rail->update();
    }

#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    void Shell::showEvent(QShowEvent *event) {
        QWidget::showEvent(event);
#ifdef Q_OS_WIN
        syncCaption(window()->winId());
#else
        Mac_SetTitleBarBackground(window()->winId(), colors().window);
#endif
    }
#endif

    void Shell::resizeEvent(QResizeEvent *event) {
        QWidget::resizeEvent(event);
        fold();
    }
} // namespace Fenosa
