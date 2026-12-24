// FenOsa · 2026-12-23 · GPL-3.0
// The small types that have no server of their own.
#include "include/base/Json.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/chain.h"
#include "include/configs/outbounds/direct.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    bool chain::readSaved(const QJsonObject &object) {
        if (object.isEmpty()) return false;
        if (object.contains("name"_L1)) name = object.value("name"_L1).toString();
        if (object.contains("list"_L1)) list = QJsonArray2QListInt(object.value("list"_L1).toArray());
        return true;
    }

    QJsonObject chain::saved() const {
        return {{u"name"_s, name}, {u"type"_s, u"chain"_s}, {u"list"_s, QListInt2QJsonArray(list)}};
    }

    BuildResult chain::build() const {
        return {{}, u"Cannot call Build on chain config"_s};
    }

    void chain::check(Validation::Issues &into) const {
        Server::check(into);
        if (list.isEmpty()) into.append({Validation::Severity::Error, u"list"_s, ValidationText::tr("Add at least one profile to the chain."), {}});
    }

    QString chain::typeName() const {
        return QObject::tr("Proxy Chain");
    }

    bool direct::readSaved(const QJsonObject &object) {
        if (object.isEmpty()) return false;
        if (object.contains("tag"_L1)) name = object.value("tag"_L1).toString();
        dial.readSaved(object);
        return true;
    }

    QJsonObject direct::saved() const {
        auto object = Wire::Typed(u"direct"_s, dial.saved());
        if (!name.isEmpty()) object.insert("tag"_L1, name);
        return object;
    }

    BuildResult direct::build() const {
        return {Wire::Typed(u"direct"_s, dial.build().object), {}};
    }

    QString direct::typeName() const {
        return QObject::tr("Direct");
    }

    QString direct::shownAddress() const {
        if (!dial.bind_interface.isEmpty()) return "Bind NIC: "_L1 + dial.bind_interface;
        if (!dial.inet4_bind_address.isEmpty()) return "Bind Addr4: "_L1 + dial.inet4_bind_address;
        if (!dial.inet6_bind_address.isEmpty()) return "Bind Addr6: "_L1 + dial.inet6_bind_address;
        return u"Empty"_s;
    }
} // namespace Configs
