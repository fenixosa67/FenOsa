// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QDialog>
#include <QPushButton>
#include <QStringList>
#include <functional>

class QCheckBox;
class QFormLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QVBoxLayout;

namespace Fenosa {
    // One of several, picked from a menu in the program's own look.
    class Choice final : public QPushButton {
        Q_OBJECT

    public:
        Choice(const QString &name, const QStringList &items, int current, QWidget *parent);

        [[nodiscard]] int current() const { return m_current; }
        void setCurrent(int index); // without picked()
        void setItems(const QStringList &items, int current);

    signals:
        void picked(int index);

    protected:
        void paintEvent(QPaintEvent *event) override;
        void resizeEvent(QResizeEvent *event) override;

    private:
        void openMenu();
        void showText();

        QStringList m_items;
        int m_current = -1;
    };

    // A dialog with settings: groups of fields that scroll when there is no room for them, and buttons that are always in sight.
    // Fill it from top to bottom, then call present().
    class Sheet final : public QDialog {
        Q_OBJECT

    public:
        Sheet(QWidget *parent, const QString &title, const QString &intro = {});

        // --- What goes into it, each below the one before
        void group(const QString &title);
        QLabel *hint(const QString &text);
        QCheckBox *tick(const QString &text, bool on, const QString &explanation = {});
        QLineEdit *field(const QString &title, const QString &value, const QString &example = {});
        QLineEdit *number(const QString &title, int value, int least, int most);
        QLineEdit *password(const QString &title, const QString &value);
        // Only to read, with a button that copies it.
        QLineEdit *readable(const QString &title, const QString &value);
        Choice *choice(const QString &title, const QStringList &items, int current);
        QPushButton *button(const QString &text); // in a row with the buttons right before it
        void add(QWidget *widget, int stretch = 0);

        // --- Below
        QPushButton *footerButton(const QString &text);
        // «Отмена» and «Сохранить». save returns what is wrong, or nothing, and then the dialog closes.
        void saveWith(std::function<QString()> save);
        void closeOnly();

        // What went wrong, or how it went, above the buttons. Empty: nothing.
        void say(const QString &text, bool isProblem = true);
        void present(QSize wanted = {});

        // The number in a field made by number().
        static int valueOf(const QLineEdit *number);

    private:
        void addRow(const QString &title, QWidget *widget);
        void end(); // the row of fields or buttons; the next one is on its own

        QWidget *m_content;
        QVBoxLayout *m_layout;
        QFormLayout *m_form = nullptr;
        QHBoxLayout *m_buttons = nullptr;
        QWidget *m_footer;
        QLabel *m_message;
        QHBoxLayout *m_footerButtons;
    };
} // namespace Fenosa
