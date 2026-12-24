// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Engine {
    // Why a service did not do what it was asked for; nothing has changed then. The control API answers with all three, the
    // window shows the message.
    struct ServiceError {
        int status = 400;
        QString code;
        QString message;
    };
}
