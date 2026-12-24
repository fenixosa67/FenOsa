// FenOsa · 2026-12-21 · GPL-3.0
#pragma once

class QWidget;

// Both pages edit the same effective routing profile, including a running group's override.
QWidget *makeFenosaRoutes(bool viaVpn, QWidget *parent);
