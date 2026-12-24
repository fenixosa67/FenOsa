// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/WireguardNoise.h"

#include <algorithm>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/AmneziaWg.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        struct NoiseRange {
            qint64 from = 0;
            qint64 to = 0;
        };

        // "n", or "a-b" in either order. What cannot be read leaves the usual range.
        NoiseRange noiseRange(const QString &text, NoiseRange usual, qint64 most) {
            const auto ends = text.split(u'-');
            const auto from = Validation::ToInt(ends.first()), to = Validation::ToInt(ends.last());
            if (ends.size() <= 2 && from && to && *from >= 0 && *to >= 0) usual = {std::min(*from, *to), std::max(*from, *to)};
            return {std::min(usual.from, most), std::min(usual.to, most)};
        }

        void sendJunk(AmneziaWg &server, qint64 count, NoiseRange size) {
            server.enable_amnezia = true;
            server.jc = static_cast<int>(count);
            server.jmin = static_cast<int>(size.from);
            server.jmax = static_cast<int>(size.to);
        }

        // Xray takes any other kind for the first bytes of the noise, written as hexadecimal digits, and sends nothing if it is not.
        bool isXrayNoiseKind(const QString &kind) {
            static const QStringList presets{u"quic"_s, u"quicv1"_s, u"quicinit"_s, u"random"_s};
            return presets.contains(kind) || Validation::Hex(kind.left(100), 0, 0, false, Validation::Empty::Required).isEmpty();
        }
    }

    bool XrayNoise::applyTo(AmneziaWg &server, bool hasJunk) const {
        const auto packets = noiseRange(count, {1, 2}, 50).to;
        if (!isXrayNoiseKind(kind) || packets == 0) return false;
        if (!hasJunk) sendJunk(server, packets, noiseRange(size, {5, 10}, 100));
        return kind == "quicinit"_L1;
    }

    void HiddifyNoise::applyTo(AmneziaWg &server) const {
        // The first two are the noise of Xray. The rest imitate a protocol, which random bytes do not.
        static const QStringList randoms{u"random"_s, u"xray-random"_s};
        static const QStringList imitations{u"quic"_s, u"dns"_s, u"dns-google"_s, u"dns-cloudflare"_s, u"dns-www-cloudflare"_s, u"quic-mimic"_s, u"sip"_s, u"stun"_s};
        const auto preset = mode.trimmed().toLower();
        const bool isRandom = randoms.contains(preset);
        if (imitations.contains(preset)) ParseDiag::Warn(modeField, ValidationText::tr("This noise mode is not available, so it was ignored."), mode);

        auto places = server.signatures();
        places.removeIf([](const QString *pattern) { return !pattern->isEmpty(); });
        bool isTooMany = false;
        for (const auto &packet : packets) {
            const auto pattern = packet.trimmed();
            // The server does without a packet that the core cannot make.
            if (pattern.isEmpty() || !AcceptOptional(packetsField, AmneziaWg::signatureProblem(pattern), pattern)) continue;
            if (places.isEmpty()) {
                isTooMany = true;
                continue;
            }
            *places.takeFirst() = pattern;
            server.enable_amnezia = true;
        }
        if (isTooMany) ParseDiag::Warn(packetsField, ValidationText::tr("FenOsa sends at most five special packets, as I1 to I5; the rest were ignored."));

        // Only the random preset has a count and a size of its own.
        const auto orUsual = [isRandom](const QString &given, const QString &usual) { return isRandom && given.trimmed().isEmpty() ? usual : given; };
        const auto junk = noiseRange(orUsual(count, u"5"_s), {}, 50).to;
        const auto sizes = noiseRange(orUsual(size, u"5-10"_s), {}, 1280);
        const bool hasJunk = server.jc > 0 || server.jmin > 0 || server.jmax > 0;
        if (junk > 0 && sizes.to > 0 && !hasJunk) sendJunk(server, junk, sizes);
    }
} // namespace Configs
