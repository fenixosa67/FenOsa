// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/windows/Account.h"

#include "include/sys/windows/Trust.h"

namespace Sys::Account {
    namespace {
        Win::Handle ownToken() {
            Win::Handle token;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, token.fill())) return {};
            return token;
        }

        // The answers that are one number.
        template <typename T>
        T aboutThisProcess(TOKEN_INFORMATION_CLASS what) {
            const Win::Handle token = ownToken();
            T value{};
            DWORD size = 0;
            if (!token || !GetTokenInformation(token.get(), what, &value, sizeof(value), &size)) return T{};
            return value;
        }
    }

    const QString &sid() {
        static const QString own = [] {
            const Win::Handle token = ownToken();
            return token ? Trust::userOf(token.get()) : QString();
        }();
        return own;
    }

    QString name() {
        return qEnvironmentVariable("USERDOMAIN") + u'\\' + qEnvironmentVariable("USERNAME");
    }

    bool elevated() {
        return aboutThisProcess<TOKEN_ELEVATION>(TokenElevation).TokenIsElevated != 0;
    }

    bool canBeElevated() {
        return aboutThisProcess<TOKEN_ELEVATION_TYPE>(TokenElevationType) == TokenElevationTypeLimited;
    }
}
