// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/UrlScheme.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

#include <windows.h>
#include <shlobj.h>

namespace {
    // Everything is written for the current user only. The names do not say which copy of FenOsa wrote them: the last one wins.
    constexpr char kClassesKey[] = "HKEY_CURRENT_USER\\Software\\Classes\\";
    constexpr char kProfileClass[] = "FenOsa.Config";
    constexpr char kOpenCommand[] = "\\shell\\open\\command";

    constexpr const char *kProfileFiles[] = {".json", ".conf", ".yaml", ".yml"};
    // Up to version 1.2 these were ours too.
    constexpr const char *kFormerProfileFiles[] = {".ini", ".txt"};

    // One text of the registry. Without a name it is the key's own text, which QSettings calls "Default".
    struct ClassText {
        QString key;
        QString name;
        QString text;
    };

    QString programPath() { return QDir::toNativeSeparators(QCoreApplication::applicationFilePath()); }

    QString openWithUs() { return QStringLiteral("\"%1\" \"%2\"").arg(programPath(), QStringLiteral("%1")); }

    // Windows looks here for "Open with > Choose another app", the only way to open a file without an extension.
    QString programKey() { return QStringLiteral("Applications\\") + QFileInfo(QCoreApplication::applicationFilePath()).fileName(); }

    QString openWithKey(const char *extension) { return QString::fromLatin1(extension) + QStringLiteral("\\OpenWithProgids"); }

    QList<ClassText> classTexts(Association what) {
        const QString command = openWithUs();
        if (what == Association::Links) {
            const auto scheme = QStringLiteral("fenosa");
            return {{scheme, {}, QStringLiteral("URL:FenOsa Protocol")},
                    {scheme, QStringLiteral("URL Protocol"), {}},
                    {scheme + kOpenCommand, {}, command}};
        }
        const QString profile = QString::fromLatin1(kProfileClass);
        const QString program = programKey();
        QList<ClassText> texts{{profile, {}, QStringLiteral("FenOsa profile")},
                               {profile + QStringLiteral("\\DefaultIcon"), {}, programPath() + QStringLiteral(",0")},
                               {profile + kOpenCommand, {}, command},
                               {program, QStringLiteral("FriendlyAppName"), QStringLiteral("FenOsa")},
                               {program + kOpenCommand, {}, command}};
        for (const auto *extension : kProfileFiles) {
            // Adds us to the list of programs that open such files. Which one opens them by default stays the user's choice.
            texts << ClassText{openWithKey(extension), profile, {}};
            texts << ClassText{program + QStringLiteral("\\SupportedTypes"), QString::fromLatin1(extension), {}};
        }
        return texts;
    }

    QString valueName(const ClassText &text) { return text.name.isEmpty() ? QStringLiteral("Default") : text.name; }

    QString fullKey(const QString &key) { return QString::fromLatin1(kClassesKey) + key; }

    void forgetFormerFiles() {
        for (const auto *extension : kFormerProfileFiles) {
            QSettings(fullKey(openWithKey(extension)), QSettings::NativeFormat).remove(QString::fromLatin1(kProfileClass));
        }
        QSettings(fullKey(programKey()), QSettings::NativeFormat).remove(QStringLiteral("SupportedTypes"));
    }
}

namespace Sys::Registration {
    QString state(Association what) {
        return (what == Association::Links ? QStringLiteral("v2|") : QStringLiteral("v1|")) + openWithUs();
    }

    bool inPlace(Association what) {
        for (const auto &wanted : classTexts(what)) {
            if (!wanted.key.endsWith(QLatin1String(kOpenCommand))) continue;
            if (QSettings(fullKey(wanted.key), QSettings::NativeFormat).value(valueName(wanted)).toString() != wanted.text) return false;
        }
        return true;
    }

    void write(Association what) {
        if (what == Association::ConfigFiles) forgetFormerFiles();
        for (const auto &wanted : classTexts(what)) {
            QSettings key(fullKey(wanted.key), QSettings::NativeFormat);
            key.setValue(valueName(wanted), wanted.text.isEmpty() ? QStringLiteral("") : wanted.text);
        }
        // Each QSettings has written its text when it was destroyed, so Explorer reads the new ones now.
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
}

// The installer notes its folder, for one user or for all. A copy that was only unpacked is not in it.
bool UrlScheme_AutoRegisterByDefault() {
    const QString own = QDir(QCoreApplication::applicationDirPath()).canonicalPath();
    for (const auto *root : {"HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE"}) {
        const QSettings installer(QString::fromLatin1(root) + QStringLiteral("\\Software\\FenOsa"), QSettings::NativeFormat);
        const QString folder = installer.value(QStringLiteral("InstallPath")).toString();
        if (!folder.isEmpty() && QDir(folder).canonicalPath().compare(own, Qt::CaseInsensitive) == 0) return true;
    }
    return false;
}
