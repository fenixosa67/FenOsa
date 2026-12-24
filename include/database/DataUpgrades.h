// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

namespace Configs {
    class DatabaseManager;

    // Brings the data of older versions up to date. Every step runs once in the life of a database, so what the user changes
    // afterwards stays as it is.
    void UpgradeData(DatabaseManager &data);
}
