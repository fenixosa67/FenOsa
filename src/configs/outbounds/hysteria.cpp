// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/hysteria.h"

#include <QJsonArray>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/HysteriaRules.h"
#include "include/configs/outbounds/HysteriaSettings.h"
#include "include/configs/outbounds/HysteriaSpeed.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // The core refuses the first version without a speed.
        constexpr int usualUpMbps = 10, usualDownMbps = 50;

        QString hysteriaType(bool isFirst) {
            return isFirst ? u"hysteria"_s : u"hysteria2"_s;
        }

        QJsonArray hysteriaPortsToJson(const QStringList &ports) {
            return QJsonArray::fromStringList(HysteriaPorts(ports));
        }

        void addHysteriaIssue(Validation::Issues &into, const QString &field, const QString &message, Validation::Severity severity = Validation::Severity::Error) {
            if (!message.isEmpty()) into.append({severity, field, message, {}});
        }
    }

    bool hysteria::readSaved(const QJsonObject &object) {
        const auto type = object.value("type"_L1).toString();
        if (type != hysteriaType(true) && type != hysteriaType(false)) return false;
        protocol_version = type == hysteriaType(true) ? u"1"_s : u"2"_s;
        Server::readSaved(object);
        if (const auto key = u"server_ports"_s; object.contains(key)) server_ports = JsonStringList(object.value(key), key);
        HysteriaSettings(isFirst()).read(*this, object);
        Wire::ReadPart(object, u"tls"_s, tls);
        quic.readSaved(object);
        if (isFirst()) readFirstSaved(object);
        else readSecondSaved(object);
        dropBadHops(HysteriaHopText(object.value("hop_interval"_L1)), HysteriaHopText(object.value("hop_interval_max"_L1)), u"hop_interval"_s);
        return true;
    }

    void hysteria::readFirstSaved(const QJsonObject &object) {
        // The core's other two settings of the speed, which it looks at first.
        const auto readSpeed = [&object](const QString &key, int &into) {
            if (!object.contains(key)) return;
            const auto speed = object.value(key);
            const auto mbps = MbpsFromCore(speed);
            if (mbps.value_or(0) > 0) into = *mbps;
            if (mbps) return;
            ParseDiag::Warn(key, ValidationText::tr("Not a speed such as 100 Mbps or 12 MBps, so it was ignored."),
                            speed.isString() ? speed.toString() : QString::number(speed.toDouble()));
        };
        readSpeed(u"up"_s, up_mbps);
        readSpeed(u"down"_s, down_mbps);
        for (const auto &form : HysteriaAuthForms()) {
            if (!object.contains(form.inJson)) continue;
            auth = object.value(form.inJson).toString();
            auth_type = form.type;
        }
        const auto window = [&object](QLatin1StringView key) { return QString::number(object.value(key).toInteger()); };
        TakeFirstQuic(quic, window("recv_window_conn"_L1), window("recv_window"_L1), object.value("disable_mtu_discovery"_L1).toBool());
    }

    void hysteria::readSecondSaved(const QJsonObject &object) {
        HysteriaDisguise().read(*this, object.value("obfs"_L1).toObject());
        dropBadPacketSizes();
        // Early versions kept it here.
        if (const auto old = object.value("obfsPassword"_L1); !old.isUndefined()) obfs = old.toString();

        const auto given = object.value("realm"_L1);
        if (!given.isObject()) return;
        realm_enabled = true;
        const auto realm = given.toObject();
        HysteriaRealm().read(*this, realm);
        HysteriaPortMapping().read(*this, realm.value("port_mapping"_L1).toObject());
        realm_http_client = realm.value("http_client"_L1).toObject();
        for (const auto &server : JsonStringList(realm.value("stun_servers"_L1), u"realm.stun_servers"_s)) realm_stun_servers << server.trimmed();
        realm_stun_servers.removeAll(QString());
    }

    void hysteria::dropBadPacketSizes() {
        if (obfs_type != "gecko"_L1 || !ParseDiag::Active()) return;
        const auto sizes = "%1/%2"_L1.arg(QString::number(min_packet_size), QString::number(max_packet_size));
        if (!AcceptOptional(u"obfs.min_packet_size"_s, Checks::HysteriaPacketSizes(min_packet_size, max_packet_size), sizes)) min_packet_size = max_packet_size = 0;
    }

    // Only plain numbers: they come from clients that put up with any. A time with a unit was meant for the core, so it stays and fails.
    void hysteria::dropBadHops(const QString &interval, const QString &longest, const QString &field) {
        const bool isBare = IsBareHysteriaHop(interval), isLongestBare = IsBareHysteriaHop(longest);
        if (!ParseDiag::Active() || !isHopping()) return;
        if (isBare && !AcceptOptional(field, Checks::HysteriaHopLeast(hop_interval), interval)) hop_interval.clear();
        if (isFirst() || !(isBare || isLongestBare)) return;
        const auto message = Checks::HysteriaHopOrder(hop_interval, hop_interval_max);
        if (message.isEmpty()) return;
        AcceptOptional(isLongestBare ? u"hop_interval_max"_s : field, message, isLongestBare ? longest : interval);
        (isLongestBare ? hop_interval_max : hop_interval).clear();
    }

    QString hysteria::link() const {
        // No kind of link has all that there is to a meeting place.
        if (RealmActive()) return {};
        Wire::LinkOut out(hysteriaType(isFirst()), *this);
        HysteriaSettings(isFirst()).write(*this, out.query());
        if (up_mbps > 0) out.add(u"upmbps"_s, QString::number(up_mbps));
        if (down_mbps > 0) out.add(u"downmbps"_s, QString::number(down_mbps));
        auto common = quic;
        if (isFirst()) {
            for (const auto &form : HysteriaAuthForms()) {
                if (auth_type == form.type) out.add(form.inLinks, auth);
            }
            const auto rename = [&out](QString &window, const QString &key) {
                const auto bytes = WindowInBytes(window);
                out.add(key, bytes);
                if (!bytes.isEmpty()) window.clear();
            };
            rename(common.connection_receive_window, u"recv_window_conn"_s);
            rename(common.stream_receive_window, u"recv_window"_s);
            if (common.disable_path_mtu_discovery.value_or(false)) {
                out.add(u"disable_mtu_discovery"_s, u"true"_s);
                common.disable_path_mtu_discovery.reset();
            }
        } else {
            const auto colon = password.indexOf(u':');
            out.user(password.left(colon), colon < 0 ? QString() : password.sliced(colon + 1));
            if (isDisguised()) HysteriaDisguise().write(*this, out.query());
        }
        tls.writeLink(out.query());
        common.writeLink(out.query());
        if (server_ports.isEmpty()) return out.text();

        // QUrl knows no lists of ports.
        out.url().setPort(-1);
        auto text = out.text();
        const auto host = text.indexOf("//"_L1);
        if (host < 0) return text;
        return text.insert(host + 2 + out.url().authority(QUrl::FullyEncoded).size(), u':' + server_ports.join(u',').replace(u':', u'-'));
    }

    void hysteria::writeAuth(QJsonObject &into) const {
        for (const auto &form : HysteriaAuthForms()) {
            if (auth_type == form.type && !auth.isEmpty()) into.insert(form.inJson, auth);
        }
    }

    // Takes the place of the address: the core refuses the two together.
    void hysteria::writeRealm(QJsonObject &into) const {
        for (const auto key : {"server"_L1, "server_port"_L1, "server_ports"_L1}) into.remove(key);
        // The first two are there even when they are empty, for the check that finds it.
        QJsonObject realm{{u"server_url"_s, realm_server_url}, {u"realm_id"_s, realm_id}}, mapping;
        HysteriaRealm().write(*this, realm);
        if (!realm_stun_servers.isEmpty()) realm.insert("stun_servers"_L1, QJsonArray::fromStringList(realm_stun_servers));
        // There is nothing to map with IPv6, and the core refuses to try.
        if (realm_port_mapping && realm_ip_version != 6) HysteriaPortMapping().write(*this, mapping);
        Wire::WritePart(realm, u"port_mapping"_s, mapping);
        Wire::WritePart(realm, u"http_client"_s, realm_http_client);
        into.insert("realm"_L1, realm);
    }

    QJsonObject hysteria::saved() const {
        auto object = Wire::Typed(hysteriaType(isFirst()), Server::saved());
        HysteriaSettings(isFirst()).write(*this, object);
        if (!server_ports.isEmpty()) object.insert("server_ports"_L1, hysteriaPortsToJson(server_ports));
        if (isFirst()) {
            writeAuth(object);
        } else if (!obfs.isEmpty()) {
            // An empty type says that the disguise is off, so it has to be there.
            object.insert("obfs"_L1, QJsonObject{{u"type"_s, obfs_type}, {u"password"_s, obfs},
                                                 {u"min_packet_size"_s, min_packet_size}, {u"max_packet_size"_s, max_packet_size}});
        }
        if (RealmActive()) writeRealm(object);
        object.insert("tls"_L1, tls.saved());
        mergeJsonObjects(object, quic.saved());
        return object;
    }

    QJsonObject hysteria::identity() const {
        if (RealmActive()) {
            QJsonObject object{{u"protocol_version"_s, protocol_version}, {u"realm_server_url"_s, realm_server_url}, {u"realm_id"_s, realm_id}};
            Wire::WritePart(object, u"tls"_s, tls.identity());
            return object;
        }
        auto object = Server::identity();
        object.insert("protocol_version"_L1, protocol_version);
        if (!server_ports.isEmpty()) object.insert("server_ports"_L1, server_ports.join(u','));
        if (isFirst() ? !obfs.isEmpty() : isDisguised()) object.insert("obfs"_L1, true);
        return object;
    }

    BuildResult hysteria::build() const {
        Wire::CoreObject core(hysteriaType(isFirst()), Server::build());
        auto &fields = core.fields();
        HysteriaSettings(isFirst()).build(*this, fields);
        if (!server_ports.isEmpty()) fields.insert("server_ports"_L1, hysteriaPortsToJson(server_ports));
        // The core refuses the longest time without the other one. A meeting place needs neither.
        if (hop_interval.isEmpty() || RealmActive()) {
            fields.remove("hop_interval"_L1);
            fields.remove("hop_interval_max"_L1);
        }
        if (isFirst()) {
            fields.insert("up_mbps"_L1, up_mbps > 0 ? up_mbps : usualUpMbps);
            fields.insert("down_mbps"_L1, down_mbps > 0 ? down_mbps : usualDownMbps);
            writeAuth(fields);
        } else {
            // With a profile it does not know the core would not start.
            if (!hysteriaProfiles.contains(bbr_profile)) fields.remove("bbr_profile"_L1);
            const bool isGecko = obfs_type.trimmed().toLower() == "gecko"_L1;
            QJsonObject disguise{{u"type"_s, hysteriaDisguises.at(isGecko ? 1 : 0)}, {u"password"_s, obfs}};
            if (isGecko) mergeJsonObjects(disguise, {{u"min_packet_size"_s, min_packet_size}, {u"max_packet_size"_s, max_packet_size}});
            if (isDisguised()) fields.insert("obfs"_L1, disguise);
        }
        if (RealmActive()) writeRealm(fields);
        const auto security = tls.build();
        core.merge({QJsonObject{{u"tls"_s, security.object}}, security.error});
        core.merge(quic.build());
        return core.result();
    }

    void hysteria::moveTo(const QString &address, int port) {
        Server::moveTo(address, port);
        if (port <= 0) return;
        // The new address has the one port that was asked for.
        server_ports.clear();
        hop_interval.clear();
        hop_interval_max.clear();
    }

    ServerTraits hysteria::traits() const {
        return {.needsAddress = !RealmActive(), .needsPort = !RealmActive() && server_ports.isEmpty(), .isAlwaysTls = true, .dialsTcp = false};
    }

    QString hysteria::typeName() const {
        return u"Hysteria"_s;
    }

    QString hysteria::shownAddress() const {
        if (!RealmActive()) return Server::shownAddress();
        const auto host = QUrl(realm_server_url).host();
        const auto place = host.isEmpty() ? realm_server_url : host;
        return realm_id.isEmpty() ? place : realm_id + u'@' + place;
    }

    SecurityInfo hysteria::security() const {
        return SecurityOf(activeTls(), u"QUIC"_s);
    }

    void hysteria::check(Validation::Issues &into) const {
        using Validation::Severity;
        Server::check(into);
        if (!RealmActive()) {
            checkPorts(into);
            checkHops(into);
        }
        if (!isFirst()) {
            checkDisguise(into);
            if (RealmActive()) addHysteriaIssue(into, u"realm"_s, realmProblem());
            return;
        }
        if (up_mbps <= 0 || down_mbps <= 0) {
            const auto message = ValidationText::tr("Hysteria v1 needs both Up Mbps and Down Mbps; %1 up and %2 down is used for a missing one. Set your real line speed for the best results.");
            addHysteriaIssue(into, u"up_mbps"_s, message.arg(usualUpMbps).arg(usualDownMbps), Severity::Warning);
        }
        addHysteriaIssue(into, u"auth"_s, Checks::HysteriaAuth(auth_type, auth));
        if (auth_type.isEmpty() && !auth.isEmpty()) {
            addHysteriaIssue(into, u"auth"_s, ValidationText::tr("Choose an authentication type; without one the payload is not sent."), Severity::Warning);
        }
    }

    void hysteria::checkPorts(Validation::Issues &into) const {
        using Validation::Severity;
        for (qsizetype i = 0; i < server_ports.size(); ++i) {
            const auto item = server_ports.at(i).trimmed();
            const auto wrong = Checks::HysteriaPort(item), message = wrong.isEmpty() ? Checks::HysteriaPortOrder(item) : wrong;
            if (message.isEmpty()) continue;
            const auto numbered = ValidationText::tr("Item %1 (\"%2\"): %3").arg(QString::number(i + 1), item, message);
            addHysteriaIssue(into, u"server_ports"_s, numbered, wrong.isEmpty() ? Severity::Warning : Severity::Error);
        }
    }

    void hysteria::checkHops(Validation::Issues &into) const {
        const auto interval = u"hop_interval"_s, longest = u"hop_interval_max"_s;
        addHysteriaIssue(into, interval, Validation::Duration(HysteriaHop(hop_interval)));
        if (!isFirst()) addHysteriaIssue(into, longest, Validation::Duration(HysteriaHop(hop_interval_max)));
        if (!isHopping()) return;
        addHysteriaIssue(into, interval, Checks::HysteriaHopLeast(hop_interval));
        if (isFirst()) return;
        addHysteriaIssue(into, longest, Checks::HysteriaHopOrder(hop_interval, hop_interval_max));
        addHysteriaIssue(into, longest, Checks::HysteriaHopIgnored(hop_interval, hop_interval_max), Validation::Severity::Warning);
    }

    void hysteria::checkDisguise(Validation::Issues &into) const {
        if (!isDisguised()) return;
        const auto type = obfs_type.trimmed().toLower();
        if (const auto message = Validation::OneOf(type, hysteriaDisguises); !message.isEmpty()) {
            into.append({Validation::Severity::Error, u"obfs.type"_s, message, obfs_type});
        } else if (type == "gecko"_L1) {
            addHysteriaIssue(into, u"obfs.min_packet_size"_s, Checks::HysteriaPacketSizes(min_packet_size, max_packet_size));
        }
    }

    QString hysteria::realmProblem() const {
        if (realm_server_url.trimmed().isEmpty() || realm_id.trimmed().isEmpty() || realm_stun_servers.isEmpty()) {
            return ValidationText::tr("Realm needs a URL, an ID and at least one STUN server.");
        }
        const auto url = Validation::Url(realm_server_url, {u"http"_s, u"https"_s}, Validation::Empty::Required);
        if (!url.isEmpty()) return ValidationText::tr("Realm URL: %1").arg(url);
        const auto servers = Validation::EachItem(realm_stun_servers.join(u','), Validation::Split::Comma, Validation::Rules::HostPort(false));
        if (!servers.isEmpty()) return ValidationText::tr("STUN Servers: %1").arg(servers);
        if (!realm_port_mapping || realm_ip_version == 6) return {};
        const auto timeout = Validation::Duration(realm_port_mapping_timeout), lifetime = Validation::Duration(realm_port_mapping_lifetime);
        if (!timeout.isEmpty()) return ValidationText::tr("Mapping Timeout: %1").arg(timeout);
        return lifetime.isEmpty() ? QString() : ValidationText::tr("Mapping Lifetime: %1").arg(lifetime);
    }
} // namespace Configs
