// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Sheet.h"

#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Widgets.h"

#include <QCheckBox>
#include <QClipboard>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QScreen>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace Fenosa {
    // ---- Choice ----

    Choice::Choice(const QString &name, const QStringList &items, int current, QWidget *parent) : QPushButton(parent) {
        setAccessibleName(name);
        setObjectName("choice");
        setAutoDefault(false);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMinimumWidth(160);
        setItems(items, current);
        connect(this, &QPushButton::clicked, this, &Choice::openMenu);
    }

    void Choice::setItems(const QStringList &items, int current) {
        m_items = items;
        setCurrent(current);
    }

    void Choice::setCurrent(int index) {
        m_current = index >= 0 && index < m_items.size() ? index : -1;
        showText();
    }

    void Choice::showText() {
        const auto whole = m_items.value(m_current);
        auto shown = fontMetrics().elidedText(whole, Qt::ElideRight, std::max(80, width() - 62));
        setText(shown.replace(u'&', QStringLiteral("&&")));
        setAccessibleDescription(whole);
    }

    void Choice::resizeEvent(QResizeEvent *event) {
        QPushButton::resizeEvent(event);
        showText();
    }

    void Choice::paintEvent(QPaintEvent *event) {
        QPushButton::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        drawGlyph(p, Glyph::Down, QRectF(width() - 28, (height() - 16) / 2.0, 16, 16), isEnabled() ? colors().muted : colors().faint);
    }

    void Choice::openMenu() {
        auto *menu = makeMenu(this);
        for (int i = 0; i < m_items.size(); ++i) {
            auto text = m_items[i];
            auto *action = menu->addAction(text.replace(u'&', QStringLiteral("&&")), this, [this, i] {
                if (i == m_current) return;
                setCurrent(i);
                emit picked(i);
            });
            action->setCheckable(true);
            action->setChecked(i == m_current);
        }
        menu->setMinimumWidth(width());
        menu->popup(mapToGlobal(QPoint(0, height() + 4)));
    }

    // ---- Sheet ----

    Sheet::Sheet(QWidget *parent, const QString &title, const QString &intro) : QDialog(parent) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(title);
        setMinimumWidth(520);
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);

        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_content = new QWidget(scroll);
        m_layout = new QVBoxLayout(m_content);
        m_layout->setContentsMargins(24, 20, 24, 12);
        m_layout->setSpacing(9);
        m_layout->addWidget(makeLabel(title, "heading", m_content));
        if (!intro.isEmpty()) hint(intro);
        scroll->setWidget(m_content);
        outer->addWidget(scroll, 1);

        m_footer = new QWidget(this);
        auto *below = new QVBoxLayout(m_footer);
        below->setContentsMargins(24, 4, 24, 20);
        below->setSpacing(9);
        m_message = makeLabel({}, "muted", m_footer);
        m_message->setWordWrap(true);
        m_message->setTextFormat(Qt::PlainText);
        m_message->hide();
        below->addWidget(m_message);
        m_footerButtons = new QHBoxLayout;
        m_footerButtons->addStretch(1);
        below->addLayout(m_footerButtons);
        outer->addWidget(m_footer);
    }

    void Sheet::end() {
        m_form = nullptr;
        m_buttons = nullptr;
    }

    void Sheet::add(QWidget *widget, int stretch) {
        end();
        m_layout->addWidget(widget, stretch);
    }

    void Sheet::group(const QString &title) {
        m_layout->addSpacing(6);
        add(makeLabel(title, "strong", m_content));
    }

    QLabel *Sheet::hint(const QString &text) {
        auto *label = makeLabel(text, "muted", m_content);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        add(label);
        return label;
    }

    QCheckBox *Sheet::tick(const QString &text, bool on, const QString &explanation) {
        auto *box = new QCheckBox(text, m_content);
        box->setChecked(on);
        add(box);
        if (explanation.isEmpty()) return box;
        box->setAccessibleDescription(explanation);
        auto *label = makeLabel(explanation, "faint", m_content);
        label->setWordWrap(true);
        label->setIndent(28); // under the words, not under the box
        m_layout->addWidget(label);
        return box;
    }

    void Sheet::addRow(const QString &title, QWidget *widget) {
        if (m_form == nullptr) {
            end();
            m_form = new QFormLayout;
            m_form->setVerticalSpacing(9);
            m_form->setHorizontalSpacing(16);
            m_form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
            m_layout->addLayout(m_form);
        }
        m_form->addRow(title, widget);
    }

    QLineEdit *Sheet::field(const QString &title, const QString &value, const QString &example) {
        auto *edit = new QLineEdit(value, m_content);
        edit->setAccessibleName(title);
        edit->setPlaceholderText(example);
        edit->setCursorPosition(0);
        addRow(title, edit);
        return edit;
    }

    QLineEdit *Sheet::number(const QString &title, int value, int least, int most) {
        auto *edit = field(title, QString::number(value));
        edit->setValidator(new QIntValidator(least, most, edit));
        return edit;
    }

    int Sheet::valueOf(const QLineEdit *number) { return number->validator()->locale().toInt(number->text()); }

    QLineEdit *Sheet::password(const QString &title, const QString &value) {
        auto *edit = field(title, value);
        edit->setEchoMode(QLineEdit::Password);
        return edit;
    }

    QLineEdit *Sheet::readable(const QString &title, const QString &value) {
        auto *line = new QWidget(m_content);
        auto *cells = new QHBoxLayout(line);
        cells->setContentsMargins(0, 0, 0, 0);
        cells->setSpacing(8);
        auto *edit = new QLineEdit(value, line);
        edit->setReadOnly(true);
        edit->setAccessibleName(title);
        edit->setCursorPosition(0);
        cells->addWidget(edit, 1);
        auto *copy = new QPushButton(tr("Копировать"), line);
        copy->setAccessibleName(tr("Копировать: %1").arg(title));
        copy->setAutoDefault(false);
        cells->addWidget(copy);
        connect(copy, &QPushButton::clicked, edit, [this, edit] {
            QGuiApplication::clipboard()->setText(edit->text());
            say(tr("Скопировано."), false);
        });
        addRow(title, line);
        return edit;
    }

    Choice *Sheet::choice(const QString &title, const QStringList &items, int current) {
        auto *choice = new Choice(title, items, current, m_content);
        addRow(title, choice);
        return choice;
    }

    QPushButton *Sheet::button(const QString &text) {
        if (m_buttons == nullptr) {
            end();
            m_buttons = new QHBoxLayout;
            m_buttons->setSpacing(8);
            m_buttons->addStretch(1);
            m_layout->addLayout(m_buttons);
        }
        auto *button = new QPushButton(text, m_content);
        button->setAutoDefault(false);
        m_buttons->insertWidget(m_buttons->count() - 1, button);
        return button;
    }

    QPushButton *Sheet::footerButton(const QString &text) {
        auto *button = new QPushButton(text, m_footer);
        button->setAutoDefault(false);
        int left = 0; // before the space that keeps the other buttons on the right
        while (m_footerButtons->itemAt(left)->spacerItem() == nullptr) ++left;
        m_footerButtons->insertWidget(left, button);
        return button;
    }

    void Sheet::saveWith(std::function<QString()> save) {
        auto *cancel = new QPushButton(tr("Отмена"), m_footer);
        auto *accept = new QPushButton(tr("Сохранить"), m_footer);
        accept->setObjectName("primary");
        accept->setDefault(true);
        m_footerButtons->addWidget(cancel);
        m_footerButtons->addWidget(accept);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(accept, &QPushButton::clicked, this, [this, save = std::move(save)] {
            if (const auto problem = save(); problem.isEmpty()) this->accept();
            else say(problem);
        });
    }

    void Sheet::closeOnly() {
        auto *close = new QPushButton(tr("Закрыть"), m_footer);
        close->setDefault(true);
        m_footerButtons->addWidget(close);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
    }

    void Sheet::say(const QString &text, bool isProblem) {
        m_message->setText(text);
        m_message->setStyleSheet(isProblem ? QStringLiteral("color: %1;").arg(colors().bad.name()) : QString());
        m_message->setVisible(!text.isEmpty());
    }

    void Sheet::present(QSize wanted) {
        // Rows of a list or a log take the room that is left; without one the fields stay together at the top.
        bool hasStretch = false;
        for (int i = 0; i < m_layout->count(); ++i) hasStretch |= m_layout->stretch(i) > 0;
        if (!hasStretch) m_layout->addStretch(1);

        // Only now: the size of a field comes from the sheet, so the widgets have to exist before it.
        dressDialog(this);

        // Every field of the sheet begins at the same place.
        QList<QWidget *> titles;
        for (const auto *form : m_content->findChildren<QFormLayout *>())
            for (int row = 0; row < form->rowCount(); ++row)
                if (const auto *item = form->itemAt(row, QFormLayout::LabelRole); item != nullptr && item->widget() != nullptr) titles << item->widget();
        int widest = 0;
        for (const auto *title : titles) widest = std::max(widest, title->sizeHint().width());
        for (auto *title : titles) title->setMinimumWidth(widest);
        open();
        // The final heights are known after the window has been shown.
        QTimer::singleShot(0, this, [this, wanted] {
            const auto room = screen()->availableSize() - QSize(48, 80);
            const int width = std::max({minimumWidth(), sizeHint().width(), wanted.width()});
            const auto heightAt = [](QWidget *part, int width) {
                return part->layout()->hasHeightForWidth() ? part->layout()->totalHeightForWidth(width) : part->sizeHint().height();
            };
            const int height = std::max(heightAt(m_content, width) + heightAt(m_footer, width), wanted.height());
            resize(QSize(width, std::max(300, height)).boundedTo(room));
        });
    }
} // namespace Fenosa
