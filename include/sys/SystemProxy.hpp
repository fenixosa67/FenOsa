// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// The proxy setting of the system, for all programs that follow it. Both functions return what went wrong and may be called from
// any thread.

// windowsFormat is the setting proxy_scheme, "{ip}:{port}" or "socks={ip}:{port}" for example. Only Windows has a use for it.
QString SystemProxy_Apply(const QString &host, int port, const QString &windowsFormat);

// Takes back what Apply has set. Without an Apply before, it leaves everything alone: the proxy is somebody else's then.
QString SystemProxy_Clear();

#ifdef Q_OS_WIN
// For the start of the program, with the data folder current. After a crash or a power cut Windows still sends every program to a
// port where nobody answers. This takes the setting back, if it is still the one that FenOsa made.
void SystemProxy_RecoverAfterCrash();
#endif
