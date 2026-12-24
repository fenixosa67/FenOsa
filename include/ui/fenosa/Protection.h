// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include "include/ui/fenosa/Backend.h"

#include <QHash>
#include <QWidget>

class QLabel;

namespace Fenosa {
    class Toggle;

    // The settings: every switch with what it does in plain words and what it costs, and the way to those with a dialog of their own.
    class Protection final : public QWidget {
        Q_OBJECT

    public:
        explicit Protection(Backend *backend, QWidget *parent = nullptr);

    private:
        void openCheckOptions();

        struct Row {
            Toggle *toggle = nullptr;
            QLabel *note = nullptr;
        };

        void sync();

        Backend *m_backend;
        QHash<int, Row> m_rows;
    };
} // namespace Fenosa
