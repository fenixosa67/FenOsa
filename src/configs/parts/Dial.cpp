// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/Dial.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/parts/Wire.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    namespace {
        const Wire::Table<Dial> &dialSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<Dial> table{
                Setting("reuse_addr", &Dial::reuse_addr),
                Setting("connect_timeout", &Dial::connect_timeout).trimmed().may(Rules::Duration()),
                Setting("tcp_fast_open", &Dial::tcp_fast_open),
                Setting("tcp_multi_path", &Dial::tcp_multi_path),
                Setting("udp_fragment", &Dial::udp_fragment),
                Setting("quic_opener", &Dial::quic_opener),
                Setting("bind_interface", &Dial::bind_interface),
                Setting("inet4_bind_address", &Dial::inet4_bind_address).trimmed().may(Rules::Ip(Validation::Family::V4, Validation::Empty::Allowed)),
                Setting("inet6_bind_address", &Dial::inet6_bind_address).trimmed().may(&Checks::BindAddress6),
            };
            return table;
        }

        // Of the options without a field only these change how the server is reached. The core ignores the case of keys.
        void reportForeignDialing(const QJsonObject &object) {
            QStringList names;
            for (const auto &key : object.keys()) {
                const auto name = key.toLower();
                if (name == QLatin1String("detour") || name == QLatin1String("tls_fragment")) names << name;
            }
            if (names.isEmpty()) return;
            auto message = ValidationText::tr("These dial options are not supported and were ignored: %1.").arg(names.join(", "));
            if (names.contains("detour")) {
                message += u' ' + ValidationText::tr("The server is connected to directly, not through another one.");
            }
            ParseDiag::Warn({}, message);
        }
    }

    namespace Checks {
        QString BindAddress6(const QString &text) {
            const auto address = text.trimmed();
            const auto zone = address.indexOf(u'%');
            const bool hasZone = zone > 0 && zone + 1 < address.size() && !address.mid(zone + 1).contains(u':');
            return Validation::Ip(hasZone ? address.left(zone) : address, Validation::Family::V6, Validation::Empty::Allowed);
        }
    }

    void Dial::readLink(const Wire::LinkIn &link) {
        dialSettings().read(*this, link);
    }

    void Dial::readSaved(const QJsonObject &object) {
        dialSettings().read(*this, object);
        if (ParseDiag::Active()) reportForeignDialing(object);
    }

    void Dial::writeLink(QUrlQuery &into) const {
        dialSettings().write(*this, into);
    }

    QJsonObject Dial::saved() const {
        QJsonObject object;
        dialSettings().write(*this, object);
        return object;
    }

    BuildResult Dial::build() const {
        QJsonObject object;
        dialSettings().build(*this, object);
        return {object, {}};
    }

    void Dial::check(Validation::Issues &into) const {
        dialSettings().check(*this, into);
    }
} // namespace Configs
