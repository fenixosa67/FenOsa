// FenOsa · 2026-12-25 · GPL-3.0
#include "include/sys/macos/MacOS.h"

#include <Security/Authorization.h>
#include <Security/AuthorizationTags.h>

#include <cstdio>
#include <vector>

// AuthorizationExecuteWithPrivileges. Apple calls it obsolete because a program should bring a helper that is signed with a paid
// certificate instead. Feno has none, and this is what still shows the usual window with the name of the program.
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace {
    // Returns once the program has ended: it closes its output only then.
    OSStatus runAsRoot(AuthorizationRef session, const QStringList &command) {
        QList<QByteArray> texts;
        for (const auto &part : command) texts << part.toUtf8();
        std::vector<char *> arguments;
        for (qsizetype i = 1; i < texts.size(); ++i) arguments.push_back(texts[i].data());
        arguments.push_back(nullptr);
        FILE *output = nullptr;
        const OSStatus status = AuthorizationExecuteWithPrivileges(session, texts.first().constData(), kAuthorizationFlagDefaults, arguments.data(), &output);
        if (status != errAuthorizationSuccess || output == nullptr) return status;
        char ignored[256];
        while (std::fread(ignored, 1, sizeof(ignored), output) > 0) {}
        std::fclose(output);
        return status;
    }
} // namespace

int Mac_RunAsAdministrator(const QString &why, const QList<QStringList> &commands) {
    AuthorizationRef session = nullptr;
    OSStatus status = AuthorizationCreate(nullptr, kAuthorizationEmptyEnvironment, kAuthorizationFlagDefaults, &session);
    if (status != errAuthorizationSuccess) return status;

    AuthorizationItem right{kAuthorizationRightExecute, 0, nullptr, 0};
    const AuthorizationRights rights{1, &right};
    QByteArray text = why.toUtf8();
    AuthorizationItem prompt{kAuthorizationEnvironmentPrompt, static_cast<size_t>(text.size()), text.data(), 0};
    const AuthorizationEnvironment environment{1, &prompt};
    // The window of macOS asks for the password; Feno never sees it.
    status = AuthorizationCopyRights(session, &rights, &environment,
                                     kAuthorizationFlagInteractionAllowed | kAuthorizationFlagPreAuthorize | kAuthorizationFlagExtendRights, nullptr);
    for (const auto &command : commands) {
        if (status == errAuthorizationSuccess) status = runAsRoot(session, command);
    }
    // Nothing else may use this permission.
    AuthorizationFree(session, kAuthorizationFlagDestroyRights);
    return status == errAuthorizationCanceled ? Mac_AdministratorDeclined : status;
}
