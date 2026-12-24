// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// A computer has room for one FenOsa with Tun: the interface's name, its address and the port of the core's DNS server exist once.
namespace Sys::HostTun {
    inline constexpr char kTunName[] = "fenosa-tun";

    // Who is in the way of starting Tun, in plain English and with the name of the setting that helps; empty when nobody is. The
    // answer means something only as long as this process runs no Tun itself. dnsInPort 0: the port is ours already, do not try it.
    // Main thread.
    QString Conflict(const QString &tunIPv4Cidr, int dnsInPort);
}
