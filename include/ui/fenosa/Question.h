// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QDialog>
#include <QString>
#include <functional>

class QCheckBox;
class QLabel;

namespace Fenosa {
    // A question that does not stop the program: the answer comes to a function, once, also when the dialog is destroyed
    // without one. Text is shown as it is, never as HTML, because parts of it come from servers and files.
    class Question final : public QDialog {
        Q_OBJECT

    public:
        enum class Answer { No, Yes, Other };

        struct Text {
            QString title;
            QString body;
            QString yes;       // the button that does it
            QString no;        // empty: «Отмена»
            QString other;     // a third button; empty: none
            QString option;    // a tick box; empty: none
            bool optionOn = false;
            bool danger = false; // Enter means no
            bool onlyTell = false; // nothing to decide: one button
        };

        Question(QWidget *parent, const Text &text, std::function<void(Answer)> answered = {});
        ~Question() override;

        void setText(const QString &title, const QString &body);
        QString body() const;
        bool optionChecked() const;

        // Shows it, in front of everything if there is no window that it could belong to.
        void present();

    private:
        void give(Answer answer);

        QLabel *m_title;
        QLabel *m_body;
        QCheckBox *m_option = nullptr;
        Answer m_answer = Answer::No;
        std::function<void(Answer)> m_answered;
    };

    // One button. The second one of the same kind replaces the text of the first.
    void tell(QWidget *parent, const QString &kind, const QString &title, const QString &body);
} // namespace Fenosa
