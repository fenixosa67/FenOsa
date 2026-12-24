// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/Quic.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/parts/Wire.h"
#include "include/database/DatabaseManager.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Links hold the settings of all parts side by side.
        const auto kInLinks = u"quic_"_s;

        // Saved as text; other clients and the core's own files hold a number of bytes.
        QString windowFromJson(const QString &key, const QJsonValue &value) {
            if (!value.isDouble()) return value.toString();
            if (const auto bytes = value.toInteger(-1); bytes >= 0) return QString::number(bytes);
            ParseDiag::Warn(key, ValidationText::tr("The receive window must be a whole number of bytes or a size such as 8m, so it was ignored."));
            return {};
        }

        // The core takes a text only with a unit ("8m"), bytes have to be a number.
        QJsonValue windowForCore(const QString &text) {
            bool isNumber = false;
            const auto bytes = text.toLongLong(&isNumber);
            return isNumber && text.front().isDigit() ? QJsonValue(bytes) : QJsonValue(text);
        }

        const Wire::Table<Quic> &quicSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<Quic> table{
                Setting("idle_timeout", &Quic::idle_timeout).trimmed().may(Rules::Duration()),
                Setting("keep_alive_period", &Quic::keep_alive_period).trimmed().may(Rules::Duration()),
                Setting("stream_receive_window", &Quic::stream_receive_window).taken(std::bind_front(&windowFromJson, u"stream_receive_window"_s)).trimmed().may(Rules::MemoryBytes(true)),
                Setting("connection_receive_window", &Quic::connection_receive_window).taken(std::bind_front(&windowFromJson, u"connection_receive_window"_s)).trimmed().may(Rules::MemoryBytes(true)),
                Setting("max_concurrent_streams", &Quic::max_concurrent_streams),
                Setting("initial_packet_size", &Quic::initial_packet_size).may(&Checks::QuicInitialPacketSize),
                Setting("disable_path_mtu_discovery", &Quic::disable_path_mtu_discovery),
            };
            return table;
        }
    }

    namespace Checks {
        QString QuicInitialPacketSize(const QString &text) {
            if (text.trimmed().isEmpty()) return {};
            const auto size = Validation::ToInt(text);
            const bool isUsable = size && (*size == 0 || (*size >= 1200 && *size <= 1452));
            return isUsable ? QString() : ValidationText::tr("Must be 0 (the default) or from 1200 to 1452.");
        }
    }

    void Quic::readLink(const Wire::LinkIn &link) {
        quicSettings().read(*this, link, kInLinks);
    }

    void Quic::readSaved(const QJsonObject &object) {
        quicSettings().read(*this, object);
    }

    void Quic::writeLink(QUrlQuery &into) const {
        quicSettings().write(*this, into, kInLinks);
    }

    QJsonObject Quic::saved() const {
        QJsonObject object;
        quicSettings().write(*this, object);
        return object;
    }

    BuildResult Quic::build() const {
        const auto &common = Settings();
        auto used = *this;
        const auto fill = [](QString &own, const QString &shared) {
            if (own.isEmpty()) own = shared.trimmed();
        };
        fill(used.idle_timeout, common.h2_idle_timeout);
        fill(used.keep_alive_period, common.h2_keep_alive_period);
        fill(used.stream_receive_window, common.h2_stream_receive_window);
        fill(used.connection_receive_window, common.h2_connection_receive_window);
        if (used.max_concurrent_streams <= 0) used.max_concurrent_streams = common.h2_max_concurrent_streams;
        if (used.initial_packet_size <= 0) used.initial_packet_size = common.quic_initial_packet_size;
        if (!used.disable_path_mtu_discovery && common.quic_disable_path_mtu_discovery) used.disable_path_mtu_discovery = true;

        QJsonObject object;
        quicSettings().build(used, object);
        for (const auto key : {"stream_receive_window"_L1, "connection_receive_window"_L1}) {
            if (const auto window = object.value(key).toString(); !window.isEmpty()) object.insert(key, windowForCore(window));
        }
        return {object, {}};
    }

    void Quic::check(Validation::Issues &into) const {
        quicSettings().check(*this, into);
    }
} // namespace Configs
