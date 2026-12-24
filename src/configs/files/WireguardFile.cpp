// FenOsa · 2026-12-23 · GPL-3.0
#include <algorithm>

#include "include/base/Net.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/wireguard.h"
#include "include/validation/ValidationText.h"

// Files of wg-quick, also with the settings of AmneziaWG and the reserved bytes that generators of WARP profiles add.
namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        struct ConfPeer {
            WireguardPeer settings;
            QString host;
            int port = 0;
            QStringList allowed;
        };

        struct ConfLine {
            QString name; // as the file has it
            QString key;  // in small letters and without '_'
            QString value;
        };

        bool isSection(QStringView line, QLatin1String name) {
            return line.compare(name, Qt::CaseInsensitive) == 0;
        }

        // The lines without their remarks. Empty when a section is missing: such a text is no profile and gets no notes.
        QStringList linesOf(const QString &text) {
            QStringList lines;
            for (const auto &raw : text.split(u'\n')) lines << raw.section(u'#', 0, 0).trimmed();
            const auto has = [&](QLatin1String name) { return std::ranges::any_of(lines, [&](const auto &line) { return isSection(line, name); }); };
            return has("[Interface]"_L1) && has("[Peer]"_L1) ? lines : QStringList();
        }

        void readEndpoint(const ConfLine &line, ConfPeer &into) {
            const auto colon = line.value.lastIndexOf(u':');
            if (colon < 0) return;
            const auto port = line.value.sliced(colon + 1).trimmed();
            if (const auto problem = Validation::Port(port); !problem.isEmpty()) ParseDiag::Error(line.name, problem, line.value);
            auto host = line.value.first(colon).trimmed();
            UnwrapIPV6Host(host);
            // The core does not turn a name with other letters into its ASCII form.
            into.host = toAceHost(host);
            into.port = port.toInt() > 0 ? port.toInt() : 51820;
        }

        bool readPeerLine(const ConfLine &line, ConfPeer &into) {
            auto &settings = into.settings;
            if (line.key == "publickey"_L1) settings.public_key = line.value;
            else if (line.key == "presharedkey"_L1 || line.key == "psk"_L1) settings.pre_shared_key = line.value;
            else if (line.key == "persistentkeepalive"_L1) Wireguard::PeerSettings().take(settings, u"persistent_keepalive_interval"_s, line.value, line.name);
            else if (line.key == "endpoint"_L1) readEndpoint(line, into);
            else if (line.key == "reserved"_L1) settings.reserved = Wireguard::ReadReserved(line.value, line.name);
            else if (line.key == "allowedips"_L1) into.allowed << Wireguard::SplitAddresses(line.value);
            else return false;
            return true;
        }

        bool readInterfaceLine(const ConfLine &line, wireguard &into) {
            // Of the system: this program has DNS and routes of its own and runs no commands of a profile.
            static const QStringList ignored{u"dns"_s, u"listenport"_s, u"table"_s, u"fwmark"_s, u"saveconfig"_s, u"preup"_s, u"postup"_s, u"predown"_s, u"postdown"_s};
            if (line.key == "privatekey"_L1) {
                into.private_key = line.value;
            } else if (line.key == "address"_L1) {
                // One line for each family, or all in one.
                into.address << Wireguard::SplitAddresses(line.value);
            } else if (line.key == "mtu"_L1) {
                const bool isGood = AcceptOptional(line.name, Validation::Int(line.value, 0, INT_MAX), line.value);
                if (isGood && !line.value.isEmpty()) into.mtu = line.value.toInt();
            } else if (const auto name = AmneziaWg::amneziaName(line.key); !name.isEmpty()) {
                into.takeAmnezia(name, line.value, line.name);
            } else {
                return ignored.contains(line.key);
            }
            return true;
        }
    }

    bool wireguard::readFile(const QString &text) {
        const auto lines = linesOf(text);
        if (lines.isEmpty()) return false;

        // What stands before the first [Peer] and belongs to a peer is taken for the first one's.
        QList<ConfPeer> peers(1);
        bool hasPeer = false;
        for (const auto &line : lines) {
            if (isSection(line, "[Peer]"_L1) && std::exchange(hasPeer, true)) peers.append(ConfPeer());
            const auto equals = line.indexOf(u'=');
            if (equals < 0 || line.startsWith(u';')) continue;
            const auto name = line.first(equals).trimmed();
            const ConfLine item{name, name.toLower().remove(u'_'), line.sliced(equals + 1).trimmed()};
            if (readPeerLine(item, peers.last()) || readInterfaceLine(item, *this)) continue;
            ParseDiag::Warn(name, ValidationText::tr("Unknown setting, ignored."));
        }

        // Only one is used: the first that can be connected to. If there is none, the last one shows what is missing.
        const auto usable = std::ranges::find_if(peers, [](const ConfPeer &item) { return !item.settings.public_key.isEmpty() && !item.host.isEmpty(); });
        const auto &used = usable == peers.end() ? peers.constLast() : *usable;
        peer = used.settings;
        server = used.host;
        server_port = used.port;
        if (peers.size() > 1) {
            ParseDiag::Warn(u"[Peer]"_s, ValidationText::tr("Only one of the %1 [Peer] sections is used.").arg(peers.size()), server.isEmpty() ? QString() : shownAddress());
        }
        Wireguard::WarnOfSplitTunnel(u"AllowedIPs"_s, used.allowed);
        tidyAddresses();
        replaceCounterTags({});

        if (private_key.isEmpty() || peer.public_key.isEmpty()) return false;
        if (server.isEmpty()) ParseDiag::Error(u"Endpoint"_s, ValidationText::tr("The [Peer] section has no Endpoint such as vpn.example.com:51820."));
        return isComplete();
    }
} // namespace Configs
