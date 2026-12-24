// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/vpn/VpnAuth.h"

#include <QDialog>
#include <QTimer>
#include <functional>
#include <utility>

class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace Engine {
    class VpnAuthController;
}

namespace Fenosa {
    // What a VPN server asks before it lets somebody in: a name and a password, a code, a form, or just to read something.
    // Closing the window without an answer tells the server that there will be none.
    class SignIn final : public QDialog {
        Q_OBJECT

    public:
        using Retry = std::function<void(const QString &user, const QString &password)>;

        // auth outlives it. With retry nothing is sent: the server has refused the sign-in, and what is entered goes there.
        SignIn(QWidget *parent, Engine::VpnAuthController *auth, const VpnAuthChallenge &challenge, Retry retry = {});

        void done(int result) override;

    private:
        // What the server learns when the window closes without an answer.
        enum class Farewell { Cancel, Confirm, Nothing };

        void addCredentials(QFormLayout *form);
        void addForm(QFormLayout *form);
        QLineEdit *addField(QFormLayout *form, const QString &title, const QString &value, bool isSecret);
        void send();
        void tick();
        void say(QLabel *label, const QString &text);

        Engine::VpnAuthController *m_auth;
        VpnAuthChallenge m_challenge;
        Retry m_retry;
        Farewell m_farewell = Farewell::Cancel;
        bool m_isSending = false;

        QWidget *m_fields;
        QLineEdit *m_user = nullptr;
        QLineEdit *m_password = nullptr;
        QLineEdit *m_code = nullptr;
        QList<std::pair<QString, std::function<QString()>>> m_answers; // of a form, by submissionKey
        QLabel *m_message;
        QLabel *m_left;
        QLabel *m_state;
        QPushButton *m_send = nullptr;
        QTimer m_clock;
    };
} // namespace Fenosa
