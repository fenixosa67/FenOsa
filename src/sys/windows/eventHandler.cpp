// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/windows/eventHandler.h"

#include <QDebug>

#include <windows.h>

bool SessionEndFilter::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) {
    if (eventType != "windows_generic_MSG") return false;
    const auto &event = *static_cast<const MSG *>(message);
    if (event.message == WM_QUERYENDSESSION) {
        qDebug() << "Windows asks whether the session may end";
        *result = TRUE; // nothing here is worth holding it up
        return true;
    }
    // Zero: another program has held it up.
    if (event.message != WM_ENDSESSION || event.wParam == 0) return false;
    qDebug() << "The session ends";
    m_finish();
    return true;
}
