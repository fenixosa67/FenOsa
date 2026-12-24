// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

// pkexec is there: the desktop's own question for the administrator password.
bool Linux_HavePkexec();

// Runs a program as root, after the user has agreed, and waits for it. 0 when it worked; 126 and 127 are pkexec's own: refused, or
// not allowed. Arguments are passed on as they are, whatever stands in them.
int Linux_RunAsRoot(const QString &program, const QStringList &arguments);
