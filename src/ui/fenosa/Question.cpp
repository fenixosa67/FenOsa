// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Question.h"

#include "include/base/Dialogs.h"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Widgets.h"

#include <QCheckBox>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace Fenosa {
    namespace {
        constexpr int kWidth = 492;
        constexpr int kTextWidth = 440;
        // Longer texts scroll: an error of the engine may be a page long.
        constexpr int kTallest = 320;
    }

    Question::Question(QWidget *parent, const Text &text, std::function<void(Answer)> answered)
        : QDialog(parent), m_answered(std::move(answered)) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(QStringLiteral("FenOsa"));
        dressDialog(this);

        auto *box = new QVBoxLayout(this);
        box->setContentsMargins(26, 24, 26, 22);
        box->setSpacing(10);
        m_title = makeLabel({}, "heading", this);
        m_title->setWordWrap(true);
        box->addWidget(m_title);

        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setObjectName("questionText");
        m_body = makeLabel({}, nullptr, scroll);
        m_body->setWordWrap(true);
        m_body->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        m_body->setTextInteractionFlags(Qt::TextSelectableByMouse);
        scroll->setWidget(m_body);
        box->addWidget(scroll);

        if (!text.option.isEmpty()) {
            m_option = new QCheckBox(text.option, this);
            m_option->setChecked(text.optionOn);
            box->addWidget(m_option);
        }
        box->addSpacing(12);

        auto *row = new QHBoxLayout;
        row->setSpacing(10);
        const auto button = [this, row](const QString &title, Answer answer) {
            auto *made = new QPushButton(title, this);
            made->setAutoDefault(false);
            connect(made, &QPushButton::clicked, this, [this, answer] { give(answer); });
            row->addWidget(made);
            return made;
        };
        if (!text.other.isEmpty()) button(text.other, Answer::Other);
        row->addStretch(1);
        QPushButton *no = nullptr;
        if (!text.onlyTell) no = button(text.no.isEmpty() ? tr("Отмена") : text.no, Answer::No);
        auto *yes = button(text.yes.isEmpty() ? tr("Понятно") : text.yes, Answer::Yes);
        yes->setObjectName(text.danger ? "danger" : "primary");
        auto *first = text.danger && no != nullptr ? no : yes;
        first->setDefault(true);
        box->addLayout(row);

        setFixedWidth(kWidth);
        setText(text.title, text.body);
        first->setFocus();
        connect(this, &QDialog::finished, this, [this] {
            if (const auto answer = std::exchange(m_answered, {})) answer(m_answer);
        });
    }

    Question::~Question() {
        if (const auto answer = std::exchange(m_answered, {})) answer(Answer::No);
    }

    void Question::setText(const QString &title, const QString &body) {
        m_title->setText(title);
        m_title->setMinimumHeight(m_title->heightForWidth(kTextWidth));
        m_body->setText(body);
        const int wanted = m_body->heightForWidth(kTextWidth - 12) + 4;
        findChild<QScrollArea *>(QStringLiteral("questionText"))->setFixedHeight(std::clamp(wanted, 22, kTallest));
        adjustSize();
    }

    QString Question::body() const { return m_body->text(); }

    bool Question::optionChecked() const { return m_option != nullptr && m_option->isChecked(); }

    void Question::present() {
        open();
        // A window in the tray cannot lead its dialogs to the front.
        if (parentWidget() == nullptr || !parentWidget()->isVisible() || parentWidget()->isMinimized()) ActivateWindow(this);
    }

    void Question::give(Answer answer) {
        m_answer = answer;
        done(answer == Answer::No ? Rejected : Accepted);
    }

    void tell(QWidget *parent, const QString &kind, const QString &title, const QString &body) {
        static QHash<QString, QPointer<Question>> open;
        if (const auto same = open.value(kind); same != nullptr && same->isVisible()) {
            same->setText(title, body);
            return;
        }
        auto *question = new Question(parent, {.title = title, .body = body, .onlyTell = true});
        open.insert(kind, question);
        question->present();
    }
} // namespace Fenosa
