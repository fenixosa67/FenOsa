// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// What FenOsa opens for other programs: its own fenosa:// links, and "Open with" for files with profiles. The system is told where
// the program is. A portable copy may have moved since the last start, so this is checked again at every start.
enum class Association { Links, ConfigFiles };

void UrlScheme_RegisterIfNeeded();

// The default of the setting url_scheme_auto_register: false for a copy nobody installed, whose entries would outlive its folder.
bool UrlScheme_AutoRegisterByDefault();

// The half of each platform; only UrlScheme.cpp calls it.
namespace Sys::Registration {
    // What the entries depend on, with a number in front that changes when their form does. Empty: nothing can be registered here.
    QString state(Association what);

    // The entries are there and still lead to this program, not to another copy of it.
    bool inPlace(Association what);

    void write(Association what);
}
