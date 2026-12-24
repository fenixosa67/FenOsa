// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <functional>

class QWidget;

// Callbacks run on the GUI thread while parent lives. started: the subscription was saved and is loading. done: the group and a
// summary, or -1 and what went wrong; an empty message means cancellation.
void fenosaAddSubscription(QWidget *parent, const QString &link, const QString &name, std::function<void(int)> started,
                           std::function<void(int, QString)> done, bool pasted = false);
// Why this link may not be loaded, or empty.
QString fenosaLinkProblem(const QString &link);
void fenosaRefreshSubscription(int groupId, QWidget *parent, std::function<void(int, QString)> done);
