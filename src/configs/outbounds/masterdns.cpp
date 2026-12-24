// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/masterdns.h"

#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;
    namespace Rules = Validation::Rules;

    const QStringList masterDnsMethods{u"none"_s, u"xor"_s, u"chacha20"_s, u"aes-128-gcm"_s, u"aes-192-gcm"_s, u"aes-256-gcm"_s};
    const QStringList masterDnsCompressions{u"off"_s, u"zstd"_s, u"lz4"_s, u"zlib"_s};
    // Its first and third are the same, and the last, a ranking by several scores, is not in the core.
    const QStringList masterDnsStrategies{u"round_robin"_s, u"random"_s, u"round_robin"_s, u"least_loss"_s, u"lowest_latency"_s, u"hybrid"_s,
                                          u"loss_then_latency"_s, u"least_loss_top_random"_s, u"least_loss_top_round_robin"_s, u"least_loss"_s};

    namespace {
        QStringList eachStrategyOnce() {
            auto names = masterDnsStrategies;
            names.removeDuplicates();
            return names;
        }

        const Wire::Table<masterdns> &masterDnsSettings() {
            using Wire::Setting;
            constexpr auto needed = Validation::Empty::Required;
            static const Wire::Table<masterdns> table{
                Setting("mode", &masterdns::mode).tidied(&LowerName).must(Rules::OneOf({u"socks5"_s, u"tcp"_s}, needed)),
                Setting("encryption_method", &masterdns::encryption_method).tidied(&LowerName).must(Rules::OneOf(masterDnsMethods, needed)),
                Setting("encryption_key", &masterdns::encryption_key),
                Setting("base64_response", &masterdns::base64_response),
                Setting("upload_compression", &masterdns::upload_compression).tidied(&LowerName).must(Rules::OneOf(masterDnsCompressions)),
                Setting("download_compression", &masterdns::download_compression).tidied(&LowerName).must(Rules::OneOf(masterDnsCompressions)),
                Setting("balancing_strategy", &masterdns::balancing_strategy).tidied(&LowerName).must(Rules::OneOf(eachStrategyOnce())),
                Setting("packet_duplication", &masterdns::packet_duplication).must(Rules::Int(0, 10)),
                // One below the other is raised to it by the core.
                Setting("setup_packet_duplication", &masterdns::setup_packet_duplication).must(Rules::Int(0, 12)),
            };
            return table;
        }

        // An object of its own.
        const Wire::Table<masterdns> &masterDnsMtu() {
            using Wire::Setting;
            static const Wire::Table<masterdns> table{
                Setting("min_upload", &masterdns::mtu_min_upload),
                Setting("max_upload", &masterdns::mtu_max_upload),
                Setting("min_download", &masterdns::mtu_min_download),
                Setting("max_download", &masterdns::mtu_max_download),
                Setting("test_retries", &masterdns::mtu_test_retries),
                Setting("test_timeout", &masterdns::mtu_test_timeout).trimmed(),
                Setting("test_parallelism", &masterdns::mtu_test_parallelism),
            };
            return table;
        }

        // The core's own limits stand where nothing is set.
        QString mtuRangeProblem(int least, int most, int usualLeast, int usualMost) {
            if (least < 0 || most < 0) return ValidationText::tr("Must not be negative.");
            const int low = least > 0 ? least : usualLeast, high = most > 0 ? most : usualMost;
            return low <= high ? QString() : ValidationText::tr("The minimum MTU %1 is above the maximum %2.").arg(low).arg(high);
        }

        // About the first bad one.
        std::pair<QString, QString> domainProblem(const QStringList &domains) {
            for (const auto &domain : domains.isEmpty() ? QStringList{QString()} : domains) {
                const auto message = Configs::Checks::DnsTunnelDomain(domain);
                if (!message.isEmpty()) return {message, domain};
            }
            return {};
        }
    }

    QStringList MasterDnsDomains(const QStringList &names) {
        QStringList domains;
        for (const auto &name : names) domains << toAceHost(name.trimmed());
        domains.removeAll(QString());
        domains.removeDuplicates();
        return domains;
    }

    bool masterdns::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "masterdns"_L1) return false;
        DnsTunnelServer::readSaved(object);
        masterDnsSettings().read(*this, object);
        if (mode.isEmpty()) mode = u"socks5"_s;
        if (encryption_method.isEmpty()) encryption_method = u"xor"_s;
        const auto listed = [&object](const QString &key) { return JsonStringList(object.value(key), key); };
        if (object.contains("domain"_L1)) domains = MasterDnsDomains(listed(u"domain"_s));
        if (object.contains("resolvers"_L1)) takeResolvers(listed(u"resolvers"_s), ResolverFlavor::MasterDns);
        const auto mtu = object.value("mtu"_L1).toObject();
        masterDnsMtu().read(*this, mtu);
        mtu_auto_remove_low = mtu.value("auto_remove_low"_L1).toBool(true);
        return true;
    }

    QString masterdns::link() const {
        DnstLink out;
        out.tag = name;
        out.domain = domains.value(0);
        out.transport = u"masterdns"_s;
        out.backend = mode == "tcp"_L1 ? u"custom"_s : u"socks"_s;
        const auto method = masterDnsMethods.indexOf(encryption_method);
        out.params = {{u"mkey"_s, encryption_key}, {u"encryption"_s, QString::number(method < 0 ? masterDnsMethods.indexOf("xor"_L1) : method)}};
        return EncodeDnstLink(out, false);
    }

    QJsonObject masterdns::settings(bool isForCore) const {
        const auto put = [&](const Wire::Table<masterdns> &table, QJsonObject &into) { isForCore ? table.build(*this, into) : table.write(*this, into); };
        QJsonObject object{{u"domain"_s, QJsonArray::fromStringList(domains)}}, mtu;
        put(masterDnsSettings(), object);
        put(masterDnsMtu(), mtu);
        if (!mtu_auto_remove_low) mtu.insert("auto_remove_low"_L1, false);
        Wire::WritePart(object, u"mtu"_s, mtu);
        return object;
    }

    QJsonObject masterdns::saved() const {
        auto object = Wire::Typed(u"masterdns"_s, DnsTunnelServer::saved());
        mergeJsonObjects(object, settings(false));
        return object;
    }

    QJsonObject masterdns::identity() const {
        QJsonArray names;
        for (const auto &domain : domains) names.append(domain.toLower());
        return {
            {u"type"_s, u"masterdns"_s},
            {u"domain"_s, names},
            {u"mode"_s, mode},
            {u"encryption_method"_s, encryption_method},
            {u"encryption_key"_s, encryption_key},
        };
    }

    BuildResult masterdns::build() const {
        Wire::CoreObject core(u"masterdns"_s, Server::build());
        core.merge({settings(true), {}});
        const auto built = builtResolvers(ResolverFlavor::MasterDns);
        core.merge({QJsonObject{{u"resolvers"_s, built.resolvers}}, built.error});
        return core.result();
    }

    QString masterdns::typeName() const {
        return u"MasterDNS"_s;
    }

    QString masterdns::shownAddress() const {
        const auto first = domains.value(0);
        return domains.size() < 2 ? first : "%1 +%2"_L1.arg(first, QString::number(domains.size() - 1));
    }

    SecurityInfo masterdns::security() const {
        if (encryption_method == "none"_L1) return {.label = QObject::tr("Raw"), .level = SecurityLevel::None};
        // With AES the server's own packets are left as they are.
        const bool isOneWay = encryption_method.startsWith("aes-"_L1);
        return {.label = isOneWay ? QObject::tr("Plaintext Replies") : QObject::tr("Weak Cipher"), .level = SecurityLevel::Weak};
    }

    void masterdns::check(Validation::Issues &into) const {
        const auto report = [&into](const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({Validation::Severity::Error, field, message, value});
        };
        DnsTunnelServer::check(into);
        masterDnsSettings().check(*this, into);
        const auto [message, domain] = domainProblem(domains);
        report(u"domain"_s, message, domain);
        if (encryption_key.isEmpty() && encryption_method != "none"_L1) {
            report(u"encryption_key"_s, ValidationText::tr("Enter the encryption key the server uses."));
        }
        report(u"mtu_min_upload"_s, mtuRangeProblem(mtu_min_upload, mtu_max_upload, 38, 150));
        report(u"mtu_min_download"_s, mtuRangeProblem(mtu_min_download, mtu_max_download, 200, 4000));
        const auto retries = QString::number(mtu_test_retries), parallel = QString::number(mtu_test_parallelism);
        report(u"mtu_test_retries"_s, Validation::Int(retries, 0, INT_MAX), retries);
        report(u"mtu_test_parallelism"_s, Validation::Int(parallel, 0, INT_MAX), parallel);
        report(u"mtu_test_timeout"_s, TunnelDuration()(mtu_test_timeout), mtu_test_timeout);
        checkResolvers(into, &Configs::Checks::MasterDnsResolverLine);
    }
} // namespace Configs
