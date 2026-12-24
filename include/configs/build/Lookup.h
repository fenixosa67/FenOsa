// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QSet>
#include <QString>

#include "include/configs/EndpointOverride.h"
#include "include/configs/build/Draft.h"
#include "include/configs/common/ResolverSource.h"

namespace Configs::Building {
    // One build. While it lasts, a server that is reached at another address is moved there once, and
    // the ids of all profiles that were looked up are collected. A build inside a build shares the
    // memory of the outer one. Belongs to its thread: tests build theirs next to a connection.
    class BuildScope {
    public:
        explicit BuildScope(QSet<int> *involved = nullptr);
        ~BuildScope();
        BuildScope(const BuildScope &) = delete;
        BuildScope &operator=(const BuildScope &) = delete;

    private:
        friend ProfilePtr FindProfile(int id);
        friend ProfilePtr OriginalOf(const ProfilePtr &profile);
        friend EndpointResolution Configs::ResolveEndpointSource(const EndpointSource &source);
        struct Moved {
            ProfilePtr original;
            ProfilePtr copy; // null when the server stays where it is
        };

        ProfilePtr moved(const ProfilePtr &profile);
        static ProfilePtr movedCopy(const ProfilePtr &profile, QSet<int> *mentionedLists);

        static thread_local BuildScope *current_;

        BuildScope *const outer_;
        BuildScope *const memory_; // the outermost scope
        QSet<int> *const involved_;
        QHash<int, Moved> profiles_;
        QHash<int, EndpointResolution> lists_;
        QSet<int> mentionedLists_;
        const ResolverSourceScope resolvers_;
    };

    // The profile as the build should see it: already moved to the address it is reached at.
    ProfilePtr FindProfile(int id);

    // The profile itself again. Traffic is counted on it, not on the moved copy.
    ProfilePtr OriginalOf(const ProfilePtr &profile);

    // The profile has one server with one address.
    bool HasSingleServer(const ProfilePtr &profile);

    // The profile brings a whole sing-box or Xray configuration of its own.
    bool IsWholeConfig(const ProfilePtr &profile);
    bool IsWholeXrayConfig(const ProfilePtr &profile);

    bool RunsOnXray(const ProfilePtr &profile);
    QString NameOf(const ProfilePtr &profile);

    // The servers behind a profile, the one next to the open internet first. A chain is stored the
    // other way round, everything else is a server itself. Empty when the profile is gone.
    QList<int> HopsOf(int id);

    // The selector a chain leads through, if there is one.
    ProfilePtr SelectorInChain(const ProfilePtr &profile);

    // The server that needs a helper program: the profile itself, or the first hop of a chain.
    ProfilePtr ExtraCoreOf(const ProfilePtr &profile);
} // namespace Configs::Building
