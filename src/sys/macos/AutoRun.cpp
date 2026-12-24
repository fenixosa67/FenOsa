// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/AutoRun.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>

#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>

#include <memory>
#include <type_traits>

// The bundle stands in the user's list of login items.

namespace {
    struct ReleaseCf {
        void operator()(const void *object) const { CFRelease(object); }
    };

    template <typename Ref>
    using Held = std::unique_ptr<std::remove_pointer_t<Ref>, ReleaseCf>;

    Held<CFURLRef> bundleUrl() {
        const QByteArray path = QFile::encodeName(QDir(QCoreApplication::applicationDirPath() + QStringLiteral("/../..")).absolutePath());
        return Held<CFURLRef>(CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.constData()), path.size(), true));
    }

    Held<LSSharedFileListRef> loginItems() {
        return Held<LSSharedFileListRef>(LSSharedFileListCreate(nullptr, kLSSharedFileListSessionLoginItems, nullptr));
    }

    bool pointsTo(LSSharedFileListItemRef item, CFURLRef wanted) {
        CFURLRef url = nullptr;
        const OSStatus result = LSSharedFileListItemResolve(item, 0, &url, nullptr);
        const Held<CFURLRef> hold(url);
        return result == noErr && url != nullptr && CFEqual(CFURLGetString(url), CFURLGetString(wanted));
    }

    // Calls use for each item that is this bundle; there may be several.
    template <typename Use>
    void forOwnItems(LSSharedFileListRef list, CFURLRef bundle, Use use) {
        UInt32 seed = 0;
        const Held<CFArrayRef> items(LSSharedFileListCopySnapshot(list, &seed));
        const CFIndex count = items ? CFArrayGetCount(items.get()) : 0;
        for (CFIndex i = 0; i < count; ++i) {
            const auto item = static_cast<LSSharedFileListItemRef>(const_cast<void *>(CFArrayGetValueAtIndex(items.get(), i)));
            if (pointsTo(item, bundle)) use(item);
        }
    }

    bool addToLogin(LSSharedFileListRef list, CFURLRef bundle) {
        const Held<LSSharedFileListItemRef> added(
            LSSharedFileListInsertItemURL(list, kLSSharedFileListItemLast, nullptr, nullptr, bundle, nullptr, nullptr));
        return added != nullptr;
    }
}

bool AutoRun_IsEnabled() {
    const auto bundle = bundleUrl();
    const auto list = loginItems();
    bool found = false;
    if (bundle && list) forOwnItems(list.get(), bundle.get(), [&found](LSSharedFileListItemRef) { found = true; });
    return found;
}

bool AutoRun_SetEnabled(bool enable, QString *error) {
    const auto bundle = bundleUrl();
    const auto list = loginItems();
    bool done = bundle && list;
    if (done && enable) done = addToLogin(list.get(), bundle.get());
    else if (done) forOwnItems(list.get(), bundle.get(), [&list](LSSharedFileListItemRef item) { LSSharedFileListItemRemove(list.get(), item); });
    if (!done && error != nullptr) *error = QStringLiteral("Could not update the login items");
    return done;
}

void AutoRun_FixTaskIfNeeded() {}

void AutoRun_MigrateIfNeeded() {}
