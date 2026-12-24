// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/SettingsService.h"

#include "include/base/Log.h"
#include "include/base/Net.h"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsSchema.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/services/SettingsRegistry.h"

using namespace Qt::StringLiterals;

namespace Engine::SettingsService {
    namespace {
        namespace Schema = Configs::SettingsSchema;
        using Configs::SettingsValues;

        bool needsRestart(quint32 effects) {
            const auto *engine = host();
            if (engine == nullptr || engine->runningSnapshot() == nullptr) return false;
            if (effects & (Schema::RestartProfile | Schema::RestartRouting)) return true;
            return (effects & Schema::RestartTun) && Configs::Settings().spmode_vpn;
        }
    }

    ServiceError Exiting() { return {503, u"exiting"_s, u"FenOsa is shutting down"_s}; }

    std::optional<ServiceError> Apply(const SettingsValues &proposed, const QStringList &keys, const ApplyOptions &options, ApplyResult *result) {
        ENGINE_CHECK_MAIN_THREAD();
        if (result != nullptr) *result = {};
        auto &settings = Configs::Settings();
        if (settings.prepare_exit || settings.noSave) return Exiting();

        SettingsValues next = settings;
        Schema::Copy(proposed, next, keys);
        // Now, not at the next launch.
        if (next.random_inbound_port && !settings.random_inbound_port) next.inbound_socks_port = MkPort(next.inbound_address);
        if (auto conflict = SettingsRegistry::PortConflict(settings, next, false)) return conflict;

        const auto changed = Schema::Diff(settings, next);
        if (changed.isEmpty()) return std::nullopt;
        Schema::Copy(next, settings, changed);
        settings.Save();

        const auto effects = Schema::EffectsOf(changed);
        if (result != nullptr) *result = {.changed = changed, .effects = effects, .restartNeeded = needsRestart(effects)};
        if (auto *engine = host()) engine->applySettingsEffects(changed, effects, options.interactive);
        EngineEvents::SettingsChanged(changed);
        LOG_INFO(u"Settings changed: %1"_s.arg(changed.join(", "_L1)));
        return std::nullopt;
    }

    std::optional<ServiceError> ApplyEdit(const SettingsValues &snapshot, const SettingsValues &proposed, const ApplyOptions &options,
                                          ApplyResult *result) {
        return Apply(proposed, Schema::Diff(snapshot, proposed), options, result);
    }

    std::optional<ServiceError> Update(const std::function<void(SettingsValues &)> &edit, const ApplyOptions &options, ApplyResult *result) {
        const SettingsValues before = Configs::Settings();
        auto edited = before;
        edit(edited);
        return ApplyEdit(before, edited, options, result);
    }
}
