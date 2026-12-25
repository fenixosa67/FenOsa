// FenOsa · 2026-12-26 · GPL-3.0
#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QString>

// The lists that come with the program: rule-sets of sing-box (*.srs), and geoip.dat and geosite.dat of Xray.
// An installed Feno updates itself by a fixed list of names, and this folder is on it: a file elsewhere would not arrive.
inline QString BundledListsFolder() {
#ifdef Q_OS_MACOS
    const auto folder = QStringLiteral("/../Resources/rule-sets");
#else
    const auto folder = QStringLiteral("/rule-sets");
#endif
    return QDir::cleanPath(QCoreApplication::applicationDirPath() + folder);
}
