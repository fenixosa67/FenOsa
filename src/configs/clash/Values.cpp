// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/clash/Values.h"

#include <QString>

#include "include/configs/ParseDiagnostics.h"
#include "include/validation/ValidationText.h"

namespace clash {
    namespace {
        QString explanationOf(Wanted wanted) {
            switch (wanted) {
                case Wanted::TrueOrFalse: return ValidationText::tr("Expected true or false; ignored.");
                case Wanted::WholeNumber: return ValidationText::tr("Expected a whole number; ignored.");
                case Wanted::Text: break;
            }
            return ValidationText::tr("Expected text; ignored.");
        }
    } // namespace

    void Faults::tell() {
        if (told || !Configs::ParseDiag::Active()) return;
        told = true;
        for (const auto &fault : list) {
            Configs::ParseDiag::Warn(QString::fromStdString(fault.key), explanationOf(fault.wanted), QString::fromStdString(fault.text));
        }
    }
} // namespace clash
