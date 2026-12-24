// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/SettingsRegistry.h"

#include "include/database/DatabaseManager.h"
#include "include/database/SettingsSchema.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/services/ApiSettings.h"
#include "include/engine/services/ServiceAnswers.h"
#include "include/engine/services/SettingsService.h"

#include <QHostAddress>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace Engine::SettingsRegistry {
    namespace {
        using Configs::SettingsValues;

        bool isOnlyThisComputer(const QString &address) {
            if (address.isEmpty() || address.compare("localhost"_L1, Qt::CaseInsensitive) == 0) return true;
            return QHostAddress(address).isLoopback();
        }

        // The Clash API controls the core. Its secret cannot be set through our API, so without one a client must not open it to the
        // network; if it was open there before, it may move to another port.
        QString clashApiProblem(const SettingsValues &current, const SettingsValues &next) {
            const bool isSame = next.core_box_clash_api == current.core_box_clash_api &&
                                next.core_box_clash_listen_addr == current.core_box_clash_listen_addr;
            const bool wasOpenThere = current.core_box_clash_api > 0 && next.core_box_clash_listen_addr == current.core_box_clash_listen_addr;
            if (isSame || wasOpenThere || next.core_box_clash_api <= 0 || !current.core_box_clash_api_secret.isEmpty()) return {};
            auto address = next.core_box_clash_listen_addr;
            if (address.startsWith(u'[') && address.endsWith(u']')) address = address.sliced(1).chopped(1);
            if (isOnlyThisComputer(address)) return {};
            return u"\"clash_listen_addr\" %1 would open the Clash API to other hosts without a secret; keep it on 127.0.0.1"_s.arg(address);
        }

        // The core does not start with NTP and no interval.
        void completeNtp(const SettingsValues &current, SettingsValues &next) {
            const bool isTouched = next.enable_ntp != current.enable_ntp || next.ntp_interval != current.ntp_interval;
            if (isTouched && next.enable_ntp && next.ntp_interval.isEmpty()) next.ntp_interval = u"30m"_s;
        }

        QStringList apiNames(const QStringList &saved) {
            QStringList names;
            for (const auto &setting : ApiSettings()) {
                if (std::ranges::any_of(setting.saved, [&saved](const QString &name) { return saved.contains(name); })) names << setting.name;
            }
            names.sort();
            return names;
        }
    }

    QJsonObject Values() {
        const SettingsValues &current = Configs::Settings();
        QJsonObject values;
        for (const auto &setting : ApiSettings()) values.insert(setting.name, setting.read(current));
        return values;
    }

    std::optional<ServiceError> Put(const QJsonObject &patch, const Context &context, PutResult *result) {
        ENGINE_CHECK_MAIN_THREAD();
        if (result != nullptr) *result = {};
        if (Configs::Settings().prepare_exit || Configs::Settings().noSave) return SettingsService::Exiting();

        const SettingsValues current = Configs::Settings();
        auto next = current;
        for (auto it = patch.begin(); it != patch.end(); ++it) {
            const auto *setting = FindApiSetting(it.key());
            if (setting == nullptr) return BadRequest(u"Unknown setting \"%1\""_s.arg(it.key()));
            // What was read can be sent back, even if it would not be accepted as a new value.
            if (it.value().isNull() || it.value() == setting->read(current)) continue;
            if (const auto why = setting->problem(it.value()); !why.isEmpty()) return BadRequest(why);
            setting->write(next, it.value());
        }

        if (auto conflict = PortConflict(current, next, true)) return conflict;
        if (const auto why = clashApiProblem(current, next); !why.isEmpty()) return BadRequest(why);
        if (context.systemProxyOn && next.disable_mixed_inbound && !current.disable_mixed_inbound) {
            return ServiceError{409, u"mixed_inbound_disabled"_s,
                                u"The system proxy needs FenOsa's mixed inbound; turn the system proxy off first"_s};
        }
        completeNtp(current, next);

        SettingsService::ApplyResult applied;
        if (auto refusal = SettingsService::ApplyEdit(current, next, {}, &applied)) return refusal;
        if (result != nullptr) result->changed = apiNames(applied.changed);
        return std::nullopt;
    }

    const QStringList &HostKeys() {
        static const auto keys = Configs::SettingsSchema::KeysIn(Configs::SettingsSchema::Scope::Host);
        return keys;
    }
}
