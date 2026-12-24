// FenOsa · 2026-12-23 · GPL-3.0
#include "include/net/LocalNetwork.h"

#include "include/database/DatabaseManager.h"

#include <QSet>
#include <QUdpSocket>

#include <chrono>
#include <mutex>
#include <optional>

using namespace Qt::StringLiterals;

namespace LocalNetwork {
    namespace {
        // An answer that is asked for often and changes seldom. The thread that lists the connections runs to the very end of the
        // process, so none of these is ever destroyed.
        template <class T>
        class Remembered {
        public:
            explicit Remembered(std::chrono::seconds lifetime) : lifetime(lifetime) {}

            template <class Find>
            T get(Find find) {
                const std::lock_guard hold(lock);
                const auto now = std::chrono::steady_clock::now();
                if (!value || now - since >= lifetime) {
                    value = find();
                    since = now;
                }
                return *value;
            }

        private:
            const std::chrono::seconds lifetime;
            std::mutex lock;
            std::optional<T> value;
            std::chrono::steady_clock::time_point since;
        };

        // Connecting a UDP socket sends nothing, it only makes the system choose the address to send from.
        QString outgoingAddress() {
            QUdpSocket socket;
            socket.connectToHost(QHostAddress(u"1.1.1.1"_s), 53);
            if (socket.state() != QAbstractSocket::ConnectedState && !socket.waitForConnected(50)) return {};
            return PlainAddress(socket.localAddress());
        }

        const Configs::SettingsRepo *settings() {
            return Configs::dataManager == nullptr ? nullptr : Configs::dataManager->settingsRepo.get();
        }

        QHostAddress inboundAddress() {
            return QHostAddress(settings() == nullptr ? QString() : settings()->inbound_address);
        }

        bool isWildcard(const QHostAddress &address) {
            return address == QHostAddress(QHostAddress::AnyIPv4) || address == QHostAddress(QHostAddress::AnyIPv6);
        }
    }

    bool LanInboundEnabled() {
        const auto address = inboundAddress();
        return !address.isNull() && !address.isLoopback() && !settings()->disable_mixed_inbound;
    }

    QString InboundConnectHost() {
        const auto address = inboundAddress();
        return address.isNull() || isWildcard(address) ? u"127.0.0.1"_s : address.toString(); // Windows does not connect to 0.0.0.0
    }

    QString LanAddress() {
        static auto &known = *new Remembered<QString>(std::chrono::seconds(30));
        static auto &last = *new QString; // only touched inside get()
        return known.get([] {
            QList<Adapter> adapters;
            for (const auto &device : QNetworkInterface::allInterfaces()) {
                Adapter adapter{device.name(), device.humanReadableName(), device.type(), device.flags(), device.index(), {}};
                for (const auto &entry : device.addressEntries()) adapter.addresses << entry.ip();
                adapters << adapter;
            }
            return PickLanAddress(adapters, outgoingAddress(), last);
        });
    }

    bool IsOwnAddress(const QString &host) {
        auto text = host.trimmed();
        text.remove(u'[').remove(u']');
        const QHostAddress address(text);
        if (address.isNull()) return false;
        if (address.isLoopback()) return true;
        static auto &known = *new Remembered<QSet<QString>>(std::chrono::seconds(10));
        return known.get([] {
            QSet<QString> own;
            for (const auto &each : QNetworkInterface::allAddresses()) own << PlainAddress(each);
            return own;
        }).contains(PlainAddress(address));
    }
}
