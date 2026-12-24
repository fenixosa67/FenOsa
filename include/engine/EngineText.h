// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QCoreApplication>

// Texts for the user from parts of the engine that are no QObject: EngineText::tr("…"). In the translation they stand under «Engine».
struct EngineText {
    Q_DECLARE_TR_FUNCTIONS(Engine)
};
