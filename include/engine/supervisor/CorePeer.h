// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QtTypes>

class QLocalSocket;

namespace Engine {
    // The other end of the connection is this process, as the operating system tells it. The name of the socket is no secret,
    // so whoever connects first could otherwise pass for the core.
    bool IsConnectedTo(const QLocalSocket &socket, qint64 pid);
}
