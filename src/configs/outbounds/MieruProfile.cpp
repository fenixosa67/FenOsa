// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/MieruProfile.h"

#include <algorithm>

namespace Configs {
    using namespace Qt::StringLiterals;

    // In the order of the numbers that protobuf writes.
    const QStringList mieruMultiplexingNames{u""_s, u"MULTIPLEXING_OFF"_s, u"MULTIPLEXING_LOW"_s, u"MULTIPLEXING_MIDDLE"_s, u"MULTIPLEXING_HIGH"_s};
    const QStringList mieruHandshakeNames{u""_s, u"HANDSHAKE_STANDARD"_s, u"HANDSHAKE_NO_WAIT"_s};

    namespace {
        // As much of protobuf as this needs: numbers, texts and messages within messages.
        class ProtoMessage {
        public:
            // Nothing when the bytes end too early or are something else.
            static std::optional<ProtoMessage> Read(QByteArrayView data) {
                ProtoMessage message;
                while (!data.isEmpty()) {
                    const auto key = takeNumber(data);
                    if (!key) return {};
                    const quint64 field = *key >> 3;
                    const auto kind = static_cast<Kind>(*key & 7);
                    if (kind == Kind::Number) {
                        const auto value = takeNumber(data);
                        if (!value) return {};
                        message.numbers.append({field, *value});
                        continue;
                    }
                    const auto size = kind == Kind::Bytes ? takeNumber(data) : kind == Kind::EightBytes ? 8 : kind == Kind::FourBytes ? 4 : std::optional<quint64>();
                    if (!size || *size > static_cast<quint64>(data.size())) return {};
                    if (kind == Kind::Bytes) message.contents.append({field, data.first(static_cast<qsizetype>(*size)).toByteArray()});
                    data = data.sliced(static_cast<qsizetype>(*size));
                }
                return message;
            }

            [[nodiscard]] QList<QByteArray> all(quint64 field) const {
                QList<QByteArray> found;
                for (const auto &[number, content] : contents) {
                    if (number == field) found << content;
                }
                return found;
            }

            // Of a field that is there several times the last one counts.
            [[nodiscard]] QByteArray bytes(quint64 field) const {
                const auto found = all(field);
                return found.isEmpty() ? QByteArray() : found.last();
            }

            [[nodiscard]] QString text(quint64 field) const { return QString::fromUtf8(bytes(field)); }

            [[nodiscard]] std::optional<quint64> number(quint64 field) const {
                const auto found = std::find_if(numbers.rbegin(), numbers.rend(), [field](const auto &entry) { return entry.first == field; });
                return found == numbers.rend() ? std::nullopt : std::optional(found->second);
            }

            // Empty when it is missing: that is protobuf's way to leave out a zero.
            [[nodiscard]] QString decimal(quint64 field) const {
                const auto value = number(field);
                return value ? QString::number(static_cast<qint32>(*value)) : QString();
            }

            [[nodiscard]] QString named(quint64 field, const QStringList &names) const {
                const auto value = number(field).value_or(0);
                return value < static_cast<quint64>(names.size()) ? names.at(static_cast<qsizetype>(value)) : QString::number(value);
            }

        private:
            enum class Kind { Number = 0, EightBytes = 1, Bytes = 2, FourBytes = 5 };

            QList<std::pair<quint64, quint64>> numbers;
            QList<std::pair<quint64, QByteArray>> contents;

            // Seven bits in each byte, the lowest first; the eighth says that more follow.
            static std::optional<quint64> takeNumber(QByteArrayView &data) {
                quint64 value = 0;
                for (int shift = 0; shift < 64 && !data.isEmpty(); shift += 7) {
                    const auto byte = static_cast<quint8>(data.front());
                    data = data.sliced(1);
                    value |= static_cast<quint64>(byte & 0x7f) << shift;
                    if ((byte & 0x80) == 0) return value;
                }
                return {};
            }
        };

        // The fields have the numbers of mieru's clientcfg.proto and base.proto.
        bool readMieruUser(const QByteArray &data, MieruProfile &into) {
            const auto user = ProtoMessage::Read(data);
            if (!user) return false;
            into.username = user->text(1);
            into.password = user->text(2);
            into.isPasswordHashed = !user->bytes(3).isEmpty();
            return true;
        }

        std::optional<MieruPort> readMieruPort(const QByteArray &data) {
            const auto binding = ProtoMessage::Read(data);
            if (!binding) return {};
            const auto range = binding->text(3).trimmed();
            const auto protocol = binding->number(2) ? binding->named(2, {u"UNKNOWN_TRANSPORT_PROTOCOL"_s, u"UDP"_s, u"TCP"_s}) : QString();
            return MieruPort{range.isEmpty() ? binding->decimal(1) : range, protocol};
        }

        bool readMieruServer(const QByteArray &data, MieruProfile &into) {
            const auto server = ProtoMessage::Read(data);
            if (!server) return false;
            // mieru itself does not look at the address when there is a name.
            const auto domain = server->text(2).trimmed();
            into.server = domain.isEmpty() ? server->text(1).trimmed() : domain;
            for (const auto &binding : server->all(3)) {
                const auto port = readMieruPort(binding);
                if (!port) return false;
                into.ports << *port;
            }
            return true;
        }

        QByteArray activeMieruProfile(const QList<QByteArray> &profiles, const QString &active) {
            const auto isActive = [&active](const QByteArray &profile) {
                const auto fields = ProtoMessage::Read(profile);
                return fields && fields->text(1) == active;
            };
            const auto found = active.isEmpty() ? profiles.rend() : std::find_if(profiles.rbegin(), profiles.rend(), isActive);
            return found == profiles.rend() ? profiles.first() : *found;
        }
    }

    std::optional<MieruProfile> MieruProfile::Read(const QByteArray &configuration) {
        const auto whole = ProtoMessage::Read(configuration);
        const auto profiles = whole ? whole->all(1) : QList<QByteArray>();
        if (profiles.isEmpty()) return {};
        const auto chosen = ProtoMessage::Read(activeMieruProfile(profiles, whole->text(2)));
        const auto servers = chosen ? chosen->all(3) : QList<QByteArray>();
        const auto multiplex = chosen ? ProtoMessage::Read(chosen->bytes(5)) : std::nullopt;
        if (servers.isEmpty() || !multiplex) return {};

        MieruProfile profile;
        if (!readMieruUser(chosen->bytes(2), profile) || !readMieruServer(servers.first(), profile)) return {};
        profile.name = chosen->text(1);
        profile.mtu = chosen->decimal(4);
        profile.multiplexing = multiplex->named(1, mieruMultiplexingNames);
        profile.handshake = chosen->named(6, mieruHandshakeNames);
        profile.trafficPattern = chosen->bytes(7);
        profile.otherProfiles = static_cast<int>(profiles.size() - 1);
        profile.otherServers = static_cast<int>(servers.size() - 1);
        profile.hasDialer = !chosen->all(8).isEmpty();
        return profile;
    }
} // namespace Configs
