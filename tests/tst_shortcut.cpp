// FenOsa · 2026-12-24 · GPL-3.0
// The shortcut that Feno puts on the desktop of Windows: it leads to the program, and starts it in its own folder.
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "include/sys/windows/Handles.h"
#include "include/sys/windows/Shortcut.h"

#include <shlobj.h>

class TestShortcut : public QObject {
    Q_OBJECT

private slots:
    void leadsToTheProgram() {
        const QTemporaryDir folder;
        // Folders of users have spaces and letters of other alphabets.
        const auto home = folder.filePath(QStringLiteral("Мои программы/Feno 日本"));
        QVERIFY(QDir().mkpath(home));
        const auto program = home + QStringLiteral("/Feno.exe");
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), program));
        const auto file = folder.filePath(QStringLiteral("Feno.lnk"));

        QCOMPARE(Sys::Shortcut::Write(file, program, QStringLiteral("Открыть Feno")), QString());
        QCOMPARE(Sys::Shortcut::TargetOf(file).value_or(QString()), program);

        const Sys::Win::ComThread com;
        IShellLinkW *raw = nullptr;
        QVERIFY(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&raw))));
        const Sys::Win::Com<IShellLinkW> link(raw);
        IPersistFile *stored = nullptr;
        QVERIFY(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&stored))));
        const Sys::Win::Com<IPersistFile> hold(stored);
        QVERIFY(SUCCEEDED(stored->Load(QDir::toNativeSeparators(file).toStdWString().c_str(), STGM_READ)));
        wchar_t text[1024] = {};
        QVERIFY(SUCCEEDED(link->GetWorkingDirectory(text, 1024)));
        QCOMPARE(QDir::fromNativeSeparators(QString::fromWCharArray(text)), home);
        int icon = -1;
        QVERIFY(SUCCEEDED(link->GetIconLocation(text, 1024, &icon)));
        QCOMPARE(QDir::fromNativeSeparators(QString::fromWCharArray(text)), program);
        QCOMPARE(icon, 0);
    }

    // The folder has been moved: the old place is told as it was, and the file can be written over.
    void movedProgram() {
        const QTemporaryDir folder;
        const auto file = folder.filePath(QStringLiteral("Feno.lnk"));
        const auto before = folder.filePath(QStringLiteral("old/Feno.exe")), after = folder.filePath(QStringLiteral("new/Feno.exe"));
        QCOMPARE(Sys::Shortcut::Write(file, before, {}), QString());
        QCOMPARE(Sys::Shortcut::TargetOf(file).value_or(QString()), before);
        QCOMPARE(Sys::Shortcut::Write(file, after, {}), QString());
        QCOMPARE(Sys::Shortcut::TargetOf(file).value_or(QString()), after);
    }

    void notAShortcut() {
        const QTemporaryDir folder;
        const auto file = folder.filePath(QStringLiteral("text.lnk"));
        QFile text(file);
        QVERIFY(text.open(QIODevice::WriteOnly));
        text.write("nothing");
        text.close();
        QVERIFY(!Sys::Shortcut::TargetOf(file));
        QVERIFY(!Sys::Shortcut::TargetOf(folder.filePath(QStringLiteral("missing.lnk"))));
    }

    void refusal() { QVERIFY(!Sys::Shortcut::Write(QStringLiteral("Z:/no such disk/Feno.lnk"), QStringLiteral("C:/Feno.exe"), {}).isEmpty()); }
};

QTEST_GUILESS_MAIN(TestShortcut)
#include "tst_shortcut.moc"
