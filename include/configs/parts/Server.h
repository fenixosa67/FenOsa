// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/common/xrayMultiplex.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/configs/parts/Dial.h"
#include "include/configs/parts/Multiplex.h"
#include "include/configs/parts/Quic.h"
#include "include/configs/parts/Security.h"
#include "include/configs/parts/Tls.h"
#include "include/configs/parts/Transport.h"
#include "include/configs/parts/Wire.h"

namespace Configs {
    // The parts that a type of server is made of. Null is one that it does not have.
    struct ServerParts {
        TLS *tls = nullptr;
        Transport *transport = nullptr;
        Multiplex *multiplex = nullptr;
        Quic *quic = nullptr;
        // Xray has everything about the connection in one part.
        xrayStreamSetting *stream = nullptr;
        xrayMultiplex *xrayMux = nullptr;
    };

    // What sets a type of server apart from most of the others.
    struct ServerTraits {
        // Run by Xray, or by a program of its own, instead of sing-box.
        bool isOnXray = false;
        bool isWholeXrayConfig = false;
        bool isProgram = false;
        // The core keeps it among its endpoints, not its outbounds.
        bool isEndpoint = false;

        // Groups and the like have no address at all, others can do without one or without a port.
        bool hasAddress = true;
        bool needsAddress = true;
        bool needsPort = true;

        // TLS belongs to the protocol and is on whatever its switch says.
        bool isAlwaysTls = false;
        // Of TLS only the name, the certificate and ECH can be set.
        bool isLimitedTls = false;
        // The connection to it starts with TCP, so the dialer can cut the greeting of TLS.
        bool dialsTcp = true;
    };

    // A server, or something that takes the place of one: a chain, a group, an address of the local network.
    class Server {
    public:
        QString name;
        QString server;
        int server_port = 0;
        Dial dial;

        // Of a type that this version of the program does not know.
        bool invalid = false;
        // The profile it belongs to, set when that is loaded or saved. Not saved with the server.
        int profile_id = -1;

        virtual ~Server() = default;

        // What a type changes in these three starts with what is done here. False: this is no such server.
        virtual bool readLink(const Wire::LinkIn &link);
        virtual bool readSaved(const QJsonObject &object);
        virtual bool readClash(const clash::Entry &entry);

        // Empty for what cannot be shared by a link.
        [[nodiscard]] virtual QString link() const { return {}; }
        // As the database and copies of the program keep it.
        [[nodiscard]] virtual QJsonObject saved() const;
        // What tells it from other servers when a subscription is updated: keys and passwords may change.
        [[nodiscard]] virtual QJsonObject identity() const;
        // For the configuration of sing-box and of Xray.
        [[nodiscard]] virtual BuildResult build() const;
        [[nodiscard]] virtual BuildResult buildXray() const { return {}; }

        virtual void check(Validation::Issues &into) const;
        // Drops what only makes sense on the computer that a server was saved on, and says what it was.
        virtual void dropForeign(Validation::Issues &) {}
        // Goes to another address and keeps asking for the server by the name it has now. A port of 0 stays as it is.
        virtual void moveTo(const QString &address, int port);

        [[nodiscard]] virtual ServerTraits traits() const { return {}; }
        // They are the server's own: whoever has it for reading only does not change them either.
        [[nodiscard]] ServerParts parts() const { return const_cast<Server *>(this)->ownParts(); }

        [[nodiscard]] virtual QString address() const { return server; }
        [[nodiscard]] virtual QString portText() const { return QString::number(server_port); }
        virtual void setAddress(const QString &address) { server = address; }
        virtual void setPort(int port) { server_port = port; }

        [[nodiscard]] virtual QString typeName() const = 0;
        [[nodiscard]] virtual QString shownAddress() const;
        [[nodiscard]] QString shownName() const;
        // "[VLESS] Name", for the log.
        [[nodiscard]] QString titleWithType() const;

        // By itself, and with what the program's settings make of it.
        [[nodiscard]] virtual SecurityInfo security() const;
        [[nodiscard]] SecurityInfo effectiveSecurity() const;

        // The program's own kind of link, which holds the saved form and so exists for every type.
        [[nodiscard]] QString jsonLink(bool isNameless = false) const;

    protected:
        virtual ServerParts ownParts() { return {}; }
        // Goes to all places that the address itself is used for when nothing else is set there.
        virtual void keepName(const QString &name);
        // TLS while it is in use.
        [[nodiscard]] const TLS *activeTls() const;

    private:
        [[nodiscard]] bool isFragmentedByDialer() const;
        void checkAddress(Validation::Issues &into) const;
    };
} // namespace Configs
