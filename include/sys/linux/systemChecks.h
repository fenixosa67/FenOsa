// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

// The computer asks systemd-resolved for names: /etc/resolv.conf names its address, 127.0.0.53.
bool isSystemdResolvedDefaultResolver();
