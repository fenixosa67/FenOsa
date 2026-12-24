// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/VpnSettings.h"

#include <algorithm>

#include "include/configs/parts/Server.h"
#include "include/session/Credentials.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    QStringList FilledLines(const QStringList &lines) {
        QStringList filled;
        for (const auto &line : lines) {
            if (const auto text = line.trimmed(); !text.isEmpty()) filled << text;
        }
        return filled;
    }

    void ReadTunnelDns(const QJsonObject &saved, QString &mode) {
        if (saved.contains("tunnel_dns"_L1)) mode = saved.value("tunnel_dns"_L1).toString();
        else if (saved.value("block_outside_dns"_L1).toBool()) mode = kTunnelDnsStrict;
        else if (saved.contains("use_tunnel_dns"_L1) && !saved.value("use_tunnel_dns"_L1).toBool()) mode = kTunnelDnsNone;
    }

    void ReportProblem(Validation::Issues &into, const QString &field, const QString &message, const QString &value) {
        if (!message.isEmpty()) into.append({Validation::Severity::Error, field, message, value});
    }

    void ReportWarning(Validation::Issues &into, const QString &field, const QString &message, const QString &value) {
        if (!message.isEmpty()) into.append({Validation::Severity::Warning, field, message, value});
    }

    void ReportFirst(Validation::Issues &into, const QString &field, const QStringList &items, const Validation::Rule &rule,
                     Validation::Severity severity) {
        const auto bad = std::ranges::find_if(items, [&rule](const QString &item) { return !rule(item).isEmpty(); });
        if (bad != items.end()) into.append({severity, field, rule(*bad), *bad});
    }

    void DropOtpLink(int &otpProfileId, Validation::Issues &issues) {
        if (otpProfileId < 0) return;
        otpProfileId = -1;
        ReportWarning(issues, u"otp_profile_id"_s, ValidationText::tr("Removed the link to an OTP entry; it belongs to the computer that the profile comes from."));
    }

    namespace Checks {
        QString SparePort(const QString &port) {
            return port == "0"_L1 ? QString() : Validation::Port(port);
        }

        QString VpnMaterialConflict(const QStringList &pasted, const QString &path) {
            const bool isTwice = !pasted.isEmpty() && !path.trimmed().isEmpty();
            return isTwice ? ValidationText::tr("Set both pasted and as a file; keep only one of them.") : QString();
        }

        QString OtpPlaceholderUnbound(const QString &text, int otpProfileId) {
            const QString mark = Session::OtpPlaceholder;
            if (otpProfileId >= 0 || !text.contains(mark)) return {};
            return ValidationText::tr("%1 is replaced by a one-time code only when an OTP entry is selected.").arg(mark);
        }
    }
} // namespace Configs
