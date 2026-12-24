// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>

#include "include/validation/Validation.h"

// Configurations that come from others may ask the cores for more than a way to a server: to start programs, to write files, to
// open ports. That is taken out before they are kept, with a remark for each. True when there was any of it.
// `at` is the path of the object for the remarks, empty or with a dot at the end.
namespace Configs {
    // Endpoints too.
    bool CleanSingBoxOutbound(QJsonObject &outbound, const QString &at, Validation::Issues &into);
    bool CleanSingBoxConfig(QJsonObject &config, Validation::Issues &into);

    bool CleanXrayOutbound(QJsonObject &outbound, const QString &at, Validation::Issues &into);
    bool CleanXrayConfig(QJsonObject &config, Validation::Issues &into);

    // The keys of TLS connections, which Xray writes into the file that masterKeyLog names: for a stream with its download legs and
    // masks, and for the masks alone.
    bool StripXrayStreamKeyLog(QJsonObject &stream, const QString &at, Validation::Issues &into);
    bool StripXrayFinalmaskKeyLog(QJsonObject &finalmask, const QString &at, Validation::Issues &into);
}
