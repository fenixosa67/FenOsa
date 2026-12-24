// FenOsa · 2026-12-22 · GPL-3.0
#include <QtTest>

#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include "include/ui/fenosa/Quit.h"

namespace {
    // Like the route editor with unsaved changes: closes only when the user agrees.
    class Editor : public QDialog {
    public:
        explicit Editor(QWidget *parent = nullptr) : QDialog(parent), field(new QLineEdit(this)) {
            (new QVBoxLayout(this))->addWidget(field);
        }

        QLineEdit *field;
        bool agree = true;
        int asked = 0;

    protected:
        void closeEvent(QCloseEvent *event) override {
            ++asked;
            if (agree) QDialog::closeEvent(event);
            else event->ignore();
        }
    };

    void press(QWidget *on) {
        on->window()->activateWindow();
        on->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(on->window()));
        QTest::keyClick(on, Qt::Key_Q, Qt::ControlModifier);
    }
} // namespace

class TestQuit : public QObject {
    Q_OBJECT

private:
    QMainWindow *m_window = nullptr;
    QLineEdit *m_field = nullptr;
    Fenosa::QuitKey *m_key = nullptr;
    int m_pressed = 0;

private slots:
    void init() {
        m_key = new Fenosa::QuitKey(this);
        connect(m_key, &Fenosa::QuitKey::pressed, this, [this] { ++m_pressed; });
        m_window = new QMainWindow;
        m_field = new QLineEdit(m_window);
        m_window->setCentralWidget(m_field);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window));
        m_pressed = 0;
    }

    void cleanup() {
        delete m_window;
        delete m_key;
    }

    void worksInTheMainWindow() {
        press(m_field);
        QCOMPARE(m_pressed, 1);
        // Shown again from the tray: still one shortcut, not two that cancel each other out.
        m_window->hide();
        m_window->show();
        press(m_field);
        QCOMPARE(m_pressed, 2);
    }

    void worksInDialogs_data() {
        QTest::addColumn<int>("modality");
        QTest::newRow("beside the window") << int(Qt::NonModal);
        QTest::newRow("blocks its window") << int(Qt::WindowModal);
        QTest::newRow("blocks everything") << int(Qt::ApplicationModal);
    }

    void worksInDialogs() {
        QFETCH(int, modality);
        Editor dialog(m_window);
        dialog.setWindowModality(Qt::WindowModality(modality));
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        press(dialog.field);
        QCOMPARE(m_pressed, 1);
    }

    void worksWhileTheMainWindowIsInTheTray() {
        m_window->hide();
        Editor dialog;
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        press(dialog.field);
        QCOMPARE(m_pressed, 1);
    }

    void closesNestedDialogs() {
        Editor outer(m_window);
        outer.open();
        Editor inner(&outer);
        inner.open();
        Editor beside(m_window);
        beside.show();
        QVERIFY(Fenosa::closeDialogs());
        QVERIFY(!outer.isVisible() && !inner.isVisible() && !beside.isVisible());
        QVERIFY(m_window->isVisible());
    }

    void keepEditingStopsTheExit() {
        Editor outer(m_window);
        outer.open();
        Editor inner(&outer);
        inner.agree = false;
        inner.open();
        QVERIFY(!Fenosa::closeDialogs());
        QCOMPARE(inner.asked, 1);
        QCOMPARE(outer.asked, 0);
        QVERIFY(outer.isVisible() && inner.isVisible());
        inner.agree = true;
    }

    void questionWithoutCancelDoesNotStopTheExit() {
        Editor dialog(m_window);
        dialog.open();
        QMessageBox box(&dialog);
        box.addButton("A", QMessageBox::AcceptRole);
        box.addButton("B", QMessageBox::AcceptRole);
        box.open();
        QVERIFY(Fenosa::closeDialogs());
        QVERIFY(!dialog.isVisible());
    }

    void deletedOnClose() {
        QPointer<Editor> dialog = new Editor(m_window);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
        QVERIFY(Fenosa::closeDialogs());
        QTRY_VERIFY(dialog.isNull());
    }

    // Why the program ends with exit() and not quit(): quit() asks every window, and one refusal leaves a running process
    // whose core is already stopped. The inner loop stands for a dialog's exec().
    void exitCannotBeRefused() {
        Editor dialog(m_window);
        dialog.agree = false;
        dialog.open();
        bool innerEnded = false, aliveAfterQuit = false;
        QTimer::singleShot(0, this, [&innerEnded] {
            QEventLoop inner;
            inner.exec();
            innerEnded = true;
        });
        QTimer::singleShot(50, this, [] { QCoreApplication::quit(); });
        QTimer::singleShot(400, this, [&] {
            aliveAfterQuit = !innerEnded;
            QCoreApplication::exit(7);
        });
        const int code = QApplication::exec();
        QVERIFY(dialog.asked > 0);
        QVERIFY(aliveAfterQuit);
        QCOMPARE(code, 7);
        QVERIFY(innerEnded);
        dialog.agree = true;
    }
};

QTEST_MAIN(TestQuit)
#include "tst_quit.moc"
