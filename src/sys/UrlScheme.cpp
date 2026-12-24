// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/UrlScheme.hpp"

#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"

namespace {
    // One association: whether the user wants it kept, and the state last written to the system.
    struct AssociationSettings {
        Association what;
        const char *name;
        bool Configs::SettingsRepo::*wanted;
        QString Configs::SettingsRepo::*written;
    };

    constexpr AssociationSettings kAssociations[] = {
        {Association::Links, "url scheme", &Configs::SettingsRepo::url_scheme_auto_register, &Configs::SettingsRepo::url_scheme_mirror},
        {Association::ConfigFiles, "config file", &Configs::SettingsRepo::file_assoc_auto_register, &Configs::SettingsRepo::file_assoc_mirror},
    };

    void registerAssociation(const AssociationSettings &association, Configs::SettingsRepo &settings) {
        if (!(settings.*association.wanted)) return;
        const QString state = Sys::Registration::state(association.what);
        if (state.isEmpty()) return;
        QString &written = settings.*association.written;
        if (written == state) {
            if (Sys::Registration::inPlace(association.what)) return;
            LOG_WARN(QString::fromLatin1(association.name) + QStringLiteral(" registration points elsewhere (another install?), reclaiming it"));
        }
        Sys::Registration::write(association.what);
        written = state;
        settings.Save();
    }
}

void UrlScheme_RegisterIfNeeded() {
    for (const auto &association : kAssociations) registerAssociation(association, Configs::Settings());
}
