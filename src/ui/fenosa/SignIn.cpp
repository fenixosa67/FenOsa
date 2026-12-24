// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/SignIn.h"

#include "include/engine/vpn/VpnAuthController.h"
#include "include/engine/vpn/VpnEndpoints.h"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Sheet.h"
#include "include/ui/fenosa/Widgets.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace Fenosa {
    namespace {
        constexpr int kFormWidth = 492;

        bool isWebAddress(const QString &address) {
            const auto scheme = QUrl(address).scheme();
            return scheme == QLatin1String("https") || scheme == QLatin1String("http");
        }
    }

    SignIn::SignIn(QWidget *parent, Engine::VpnAuthController *auth, const VpnAuthChallenge &challenge, Retry retry)
        : QDialog(parent), m_auth(auth), m_challenge(challenge), m_retry(std::move(retry)) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(tr("Вход в VPN"));
        dressDialog(this);
        setFixedWidth(kFormWidth);

        auto *box = new QVBoxLayout(this);
        box->setContentsMargins(26, 24, 26, 22);
        box->setSpacing(10);
        const auto line = [this, box](const char *role) {
            auto *label = makeLabel({}, role, this);
            label->setWordWrap(true);
            label->setTextInteractionFlags(Qt::TextSelectableByMouse);
            label->hide();
            box->addWidget(label);
            return label;
        };
        say(line("heading"), tr("Вход в %1").arg(Stats::VpnEndpointDisplayName(challenge.endpointTag)));
        auto *refused = line(nullptr);
        refused->setStyleSheet(QStringLiteral("color: %1;").arg(colors().bad.name()));
        say(refused, challenge.error);
        say(line("muted"), challenge.banner);
        m_message = line(nullptr);
        say(m_message, challenge.message);
        auto *address = line("muted");

        m_fields = new QWidget(this);
        auto *form = new QFormLayout(m_fields);
        form->setContentsMargins(0, 4, 0, 0);
        form->setVerticalSpacing(9);
        form->setHorizontalSpacing(16);
        box->addWidget(m_fields);
        m_state = line("muted");
        m_left = line("faint");
        box->addSpacing(8);

        auto *row = new QHBoxLayout;
        row->setSpacing(10);
        const auto button = [this, row](const QString &title) {
            auto *made = new QPushButton(title, this);
            made->setAutoDefault(false);
            row->addWidget(made);
            return made;
        };

        const auto &kind = challenge.kind;
        if (kind == u"credentials" || kind == u"secret" || kind == u"form") {
            if (kind == u"credentials") addCredentials(form);
            else if (kind == u"form") addForm(form);
            else m_code = addField(form, tr("Ответ"), {}, !challenge.echo);
            row->addStretch(1);
            connect(button(tr("Отмена")), &QPushButton::clicked, this, &QDialog::reject);
            m_send = button(m_retry ? tr("Подключиться снова") : tr("Войти"));
            m_send->setObjectName("primary");
            m_send->setDefault(true);
            connect(m_send, &QPushButton::clicked, this, &SignIn::send);
            // Nothing waits for an answer that has already been refused.
            if (m_retry) m_farewell = Farewell::Nothing;
        } else if (kind == u"message") {
            if (challenge.message.isEmpty() && challenge.banner.isEmpty()) say(m_message, tr("Сервер прислал сообщение без текста."));
            m_farewell = Farewell::Confirm;
            row->addStretch(1);
            auto *read = button(tr("Понятно"));
            read->setObjectName("primary");
            read->setDefault(true);
            connect(read, &QPushButton::clicked, this, &QDialog::accept);
        } else if (kind == u"open-url") {
            say(address, challenge.url);
            if (challenge.message.isEmpty())
                say(m_message, tr("Войдите на странице по этому адресу. Когда сервер примет вход, соединение продолжится само."));
            // The server learns of it by itself, so the window may go.
            m_farewell = Farewell::Nothing;
            auto *cancel = button(tr("Отменить вход"));
            connect(cancel, &QPushButton::clicked, this, [this] {
                m_farewell = Farewell::Cancel;
                reject();
            });
            row->addStretch(1);
            connect(button(tr("Закрыть")), &QPushButton::clicked, this, &QDialog::reject);
            if (isWebAddress(challenge.url)) {
                auto *open = button(tr("Открыть в браузере"));
                open->setObjectName("primary");
                open->setDefault(true);
                connect(open, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(QUrl(m_challenge.url)); });
            }
        } else {
            say(address, challenge.url);
            say(m_message, kind == u"browser" ? tr("Этот сервер пускает только через вход в браузере, а FenOsa так пока не умеет. "
                                                  "Попросите у администратора вход по имени и паролю.")
                                              : tr("Сервер просит то, чего FenOsa не умеет: %1").arg(kind));
            row->addStretch(1);
            connect(button(tr("Отмена")), &QPushButton::clicked, this, &QDialog::reject);
        }
        m_fields->setVisible(form->rowCount() > 0);
        box->addLayout(row);

        if (challenge.deadline > 0) {
            connect(&m_clock, &QTimer::timeout, this, &SignIn::tick);
            m_clock.start(1000);
            tick();
        }
    }

    void SignIn::say(QLabel *label, const QString &text) {
        label->setText(text);
        label->setVisible(!text.isEmpty());
        if (!text.isEmpty()) label->setMinimumHeight(label->heightForWidth(kFormWidth - 52));
    }

    QLineEdit *SignIn::addField(QFormLayout *form, const QString &title, const QString &value, bool isSecret) {
        auto *field = new QLineEdit(value, m_fields);
        field->setAccessibleName(title);
        if (isSecret) field->setEchoMode(QLineEdit::Password);
        if (form->rowCount() == 0 || (value.isEmpty() && qobject_cast<QLineEdit *>(focusWidget()) != nullptr
                                      && !qobject_cast<QLineEdit *>(focusWidget())->text().isEmpty()))
            field->setFocus();
        form->addRow(title, field);
        return field;
    }

    void SignIn::addCredentials(QFormLayout *form) {
        m_user = addField(form, tr("Имя"), m_challenge.username, false);
        m_password = addField(form, tr("Пароль"), {}, true);
        if (m_retry) return;
        // The answer to the message goes with the password, and without it the sign-in fails.
        m_code = addField(form, m_challenge.message.isEmpty() ? tr("Ответ") : m_challenge.message, {}, !m_challenge.echo);
        say(m_message, {});
    }

    void SignIn::addForm(QFormLayout *form) {
        for (const auto &field : std::as_const(m_challenge.fields)) {
            const auto title = field.label.isEmpty() ? field.submissionKey : field.label;
            if (field.kind != u"select") {
                auto *edit = addField(form, title, field.value, field.kind == u"password");
                m_answers.append({field.submissionKey, [edit] { return edit->text(); }});
                continue;
            }
            QStringList labels, values;
            for (const auto &[value, label] : field.options) {
                values.append(value);
                labels.append(label.isEmpty() ? value : label);
            }
            auto *choice = new Choice(title, labels, std::max(0, int(values.indexOf(field.value))), m_fields);
            form->addRow(title, choice);
            m_answers.append({field.submissionKey, [choice, values] { return values.value(choice->current()); }});
        }
    }

    void SignIn::send() {
        if (m_isSending) return;
        if (m_retry) {
            accept();
            return;
        }
        VpnAuthAnswer reply;
        if (m_user != nullptr) reply.username = m_user->text();
        if (m_password != nullptr) reply.password = m_password->text();
        if (m_code != nullptr) reply.secret = m_code->text();
        for (const auto &[key, value] : std::as_const(m_answers)) reply.formValues.insert(key, value());

        const auto wait = [this](bool isSending) {
            m_isSending = isSending;
            m_fields->setEnabled(!isSending);
            m_send->setEnabled(!isSending);
        };
        wait(true);
        say(m_state, tr("Отправляем…"));
        m_auth->answer(m_challenge.endpointTag, m_challenge.id, reply, [self = QPointer(this), wait](const QString &error) {
            if (self == nullptr) return;
            wait(false);
            self->say(self->m_state, error);
            if (!error.isEmpty()) return;
            self->m_farewell = Farewell::Nothing;
            self->accept();
        });
    }

    void SignIn::tick() {
        const qint64 left = m_challenge.deadline - QDateTime::currentSecsSinceEpoch();
        if (left <= 0) {
            // The core has forgotten the question by now.
            m_clock.stop();
            m_farewell = Farewell::Nothing;
            QTimer::singleShot(0, this, &QDialog::reject);
            return;
        }
        say(m_left, tr("Осталось %1:%2").arg(left / 60).arg(left % 60, 2, 10, QChar(u'0')));
    }

    void SignIn::done(int result) {
        const auto farewell = std::exchange(m_farewell, Farewell::Nothing);
        if (farewell == Farewell::Cancel) m_auth->cancel(m_challenge.endpointTag, m_challenge.id);
        else if (farewell == Farewell::Confirm) m_auth->answer(m_challenge.endpointTag, m_challenge.id, {});
        const auto retry = std::exchange(m_retry, {});
        QDialog::done(result);
        if (retry && result == Accepted) retry(m_user->text(), m_password->text());
    }
} // namespace Fenosa
