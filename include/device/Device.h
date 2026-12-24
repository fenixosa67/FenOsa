// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// What a provider that limits the number of devices is told about this one, when the subscription asks for it.
struct DeviceDetails {
    QString hwid; // empty: this device has no lasting ID, and none is sent
    QString os;
    QString osVersion;
    QString model;
};

namespace Device {
    // Found out once, on the first call; that takes a moment.
    const DeviceDetails &Details();

    // Where an ID made up by the program is kept, if the system has none. To be set before the first Details().
    void SetIdFolder(const QString &folder);

    // The ID from the system's file of the /etc/machine-id kind; empty when the file has no real one.
    QString IdFromFile(const QString &path);
    // The ID made up earlier, or a new one saved there for good; empty when it cannot be saved.
    QString MadeUpId(const QString &folder);
}
