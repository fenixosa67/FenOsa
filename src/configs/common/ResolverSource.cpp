// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/ResolverSource.h"

#include <QHash>
#include <QHostAddress>
#include <QSet>

#include <algorithm>
#include <map>
#include <optional>

#include "include/base/Json.h"
#include "include/base/UserLog.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/ResolverLine.h"
#include "include/configs/common/utils.h"
#include "include/database/DatabaseManager.h"
#include "include/database/IpListsRepo.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        constexpr int mostResolverEntries = 65536;
        constexpr int mostImportedResolvers = 4096;

        struct ResolverIpList {
            bool isFound = false;
            bool isCut = false;
            QString name;
            QList<IpListEntry> entries;
        };

        ResolverIpList loadResolverIpList(int id) {
            if (dataManager == nullptr || dataManager->ipListsRepo == nullptr) return {};
            const auto header = dataManager->ipListsRepo->GetIpListHeader(id);
            if (!header || header->IsHidden()) return {};
            ResolverIpList list{.isFound = true, .name = header->name, .entries = dataManager->ipListsRepo->GetEntries(id, mostResolverEntries + 1)};
            list.isCut = list.entries.size() > mostResolverEntries;
            if (list.isCut) list.entries.resize(mostResolverEntries);
            return list;
        }
    }

    struct ResolverSourceCache {
        QHash<int, ResolverIpList> lists;
        QSet<int> mentioned;
    };

    namespace {
        thread_local ResolverSourceCache *resolverCache = nullptr;

        ResolverIpList resolverIpList(int id) {
            if (resolverCache == nullptr) return loadResolverIpList(id);
            if (!resolverCache->lists.contains(id)) resolverCache->lists.insert(id, loadResolverIpList(id));
            return resolverCache->lists.value(id);
        }

        void logAboutIpList(int id, const QString &owner, const ResolverIpList &list, qint64 leftOut) {
            if (resolverCache == nullptr) return;
            QString text;
            if (!list.isFound) {
                text = QObject::tr("the resolver IP list no longer exists");
            } else if (list.entries.isEmpty()) {
                text = QObject::tr("the resolver IP list \"%1\" is empty").arg(list.name);
            } else if (list.isCut) {
                text = QObject::tr("the resolver IP list \"%1\" holds more than %2 entries; the rest were skipped").arg(list.name, QString::number(mostResolverEntries));
            } else if (leftOut > 0) {
                text = QObject::tr("%n entries of the resolver IP list \"%1\" were skipped: ranges too large or past the resolver limit", nullptr, static_cast<int>(leftOut)).arg(list.name);
            }
            if (text.isEmpty() || resolverCache->mentioned.contains(id)) return;
            resolverCache->mentioned.insert(id);
            LogForUser(owner + ": "_L1 + text);
        }

        // Counts the different addresses of a MasterDNS server the way the core does: by address, whatever the port, and IPv4 written
        // as IPv6 is IPv4.
        class AddressTally {
        public:
            void add(const ResolverLine &line) {
                const QHostAddress address(line.host);
                if (address.isNull()) return;
                const auto bytes = address.toIPv6Address();
                quint64 network = 0, first = 0;
                for (int i = 0; i < 8; ++i) {
                    network = network << 8 | bytes[i];
                    first = first << 8 | bytes[i + 8];
                }
                const bool isV4 = network == 0 && first >> 32 == 0xFFFF;
                const int free = line.kind == ResolverLine::Kind::Range ? (line.isV6 ? 128 : 32) - line.bits : 0;
                const quint64 rest = (quint64(1) << free) - 1;
                const quint64 last = first | rest;
                const bool isNetwork = free > 1;
                spans[network].append({(first & ~rest) + (isNetwork ? 1 : 0), last - (isNetwork && isV4 ? 1 : 0)});
            }

            [[nodiscard]] qint64 count() const {
                qint64 sum = 0;
                for (auto [network, list] : spans) {
                    std::sort(list.begin(), list.end());
                    std::optional<quint64> counted;
                    for (const auto &[first, last] : list) {
                        if (counted && last <= *counted) continue;
                        sum += static_cast<qint64>(last - (counted ? std::max(first, *counted + 1) : first)) + 1;
                        counted = last;
                    }
                }
                return sum;
            }

        private:
            // By the upper half of the address.
            std::map<quint64, QList<std::pair<quint64, quint64>>> spans;
        };

        class ResolverCollector {
        public:
            explicit ResolverCollector(ResolverFlavor flavor) : flavor(flavor) {}

            void take(const ResolverLine &line) {
                if (line.kind == ResolverLine::Kind::Nothing) return;
                // The core of MasterDNS unfolds ranges itself and keeps to its limit too.
                if (flavor == ResolverFlavor::MasterDns) {
                    add(line);
                    if (line.kind != ResolverLine::Kind::System) tally.add(line);
                } else if (line.kind == ResolverLine::Kind::Range && isFull()) {
                    left += line.addressCount();
                } else {
                    const auto addresses = line.addresses();
                    for (const auto &address : addresses) add(address);
                }
            }

            // How many did not fit so far.
            [[nodiscard]] qint64 leftOut() const { return left; }

            [[nodiscard]] ResolverBuild result(int domains) const {
                ResolverBuild build{.resolvers = resolvers, .skipped = left};
                if (flavor == ResolverFlavor::MasterDns) build.skipped = std::max<qint64>(tally.count() - ResolverLimit(flavor, domains), 0);
                if (resolvers.isEmpty() && flavor != ResolverFlavor::Xdns) {
                    build.resolvers.append(ResolverLine{.kind = ResolverLine::Kind::System}.built(flavor));
                }
                return build;
            }

        private:
            [[nodiscard]] bool isFull() const { return flavor != ResolverFlavor::MasterDns && resolvers.size() >= ResolverLimit(flavor); }

            void add(const ResolverLine &line) {
                const auto resolver = line.built(flavor);
                const auto key = resolver.isObject() ? QJsonObject2QString(resolver.toObject(), true) : resolver.toString();
                if (known.contains(key)) return;
                if (isFull()) {
                    ++left;
                    return;
                }
                known.insert(key);
                resolvers.append(resolver);
            }

            const ResolverFlavor flavor;
            QJsonArray resolvers;
            QSet<QString> known;
            AddressTally tally;
            qint64 left = 0;
        };
    }

    bool ResolverSource::IsEmpty() const {
        const auto isNothing = [](const QString &line) { return line.trimmed().isEmpty() || line.trimmed().startsWith(u'#'); };
        return ipListId < 0 && std::all_of(lines.begin(), lines.end(), isNothing);
    }

    int ResolverLimit(ResolverFlavor flavor, int domains) {
        switch (flavor) {
            case ResolverFlavor::Dnstt: return 4096;
            // The core makes a connection for each pair of a domain and a resolver.
            case ResolverFlavor::MasterDns: return std::max(65536 / std::max(domains, 1), 1);
            // Up to 100 workers for every resolver.
            case ResolverFlavor::VayDns:
            // A socket for every resolver, opened at the start.
            case ResolverFlavor::Xdns: break;
        }
        return 256;
    }

    ResolverBuild BuildResolvers(const ResolverSource &source, ResolverFlavor flavor, const QString &owner, int domains) {
        ResolverCollector collector(flavor);
        for (const auto &text : source.lines) {
            const auto line = ResolverLine::read(text, flavor);
            if (!line.problem.isEmpty()) {
                return {.error = QObject::tr("%1: the resolver \"%2\" is invalid: %3").arg(owner, text.trimmed(), line.problem)};
            }
            collector.take(line);
        }
        if (source.ipListId >= 0) {
            const auto list = resolverIpList(source.ipListId);
            const auto before = collector.leftOut();
            qint64 useless = 0;
            for (const auto &entry : list.entries) {
                ResolverLine line;
                if (line.readEntry(entry.cidr, entry.port, flavor)) collector.take(line);
                else ++useless;
            }
            logAboutIpList(source.ipListId, owner, list, useless + collector.leftOut() - before);
        }
        return collector.result(domains);
    }

    QString XdnsResolverAddress(const QString &line) {
        const auto resolver = ResolverLine::read(line, ResolverFlavor::Xdns);
        const bool isAddress = resolver.problem.isEmpty() && resolver.kind == ResolverLine::Kind::Url;
        return isAddress ? resolver.built(ResolverFlavor::Xdns).toString() : QString();
    }

    QStringList ImportResolverLines(const QStringList &lines, ResolverFlavor flavor, const QString &field) {
        if (!ParseDiag::Active()) return lines;
        QStringList kept;
        for (const auto &text : lines) {
            const auto line = text.trimmed();
            if (line.isEmpty()) continue;
            if (kept.size() >= mostImportedResolvers) {
                ParseDiag::Warn(field, ValidationText::tr("Only the first %1 resolvers were kept.").arg(mostImportedResolvers));
                break;
            }
            if (AcceptOptional(field, ResolverLine::read(line, flavor).problem, line)) kept << line;
        }
        return kept;
    }

    ResolverSourceScope::ResolverSourceScope() {
        if (resolverCache != nullptr) return;
        own = std::make_unique<ResolverSourceCache>();
        resolverCache = own.get();
    }

    ResolverSourceScope::~ResolverSourceScope() {
        if (own) resolverCache = nullptr;
    }

    namespace Checks {
        QString DnsttResolverLine(const QString &line) {
            return ResolverLine::read(line, ResolverFlavor::Dnstt).problem;
        }

        QString MasterDnsResolverLine(const QString &line) {
            return ResolverLine::read(line, ResolverFlavor::MasterDns).problem;
        }

        QString XdnsResolverLine(const QString &line) {
            return ResolverLine::read(line, ResolverFlavor::Xdns).problem;
        }
    }
}
