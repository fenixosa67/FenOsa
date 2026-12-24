// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RouteDns.h"

#include "include/configs/DnsAddress.h"
#include "include/database/DatabaseManager.h"
#include "include/database/RoutesRepo.h"
#include "include/session/Running.h"
#include "include/validation/ValidationText.h"

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        template<typename Dns, typename Visit>
        void eachDnsField(Dns &dns, Visit &&visit) {
            visit("remote_dns"_L1, dns.remote_dns);
            visit("remote_dns_disable_ipv6"_L1, dns.remote_dns_disable_ipv6);
            visit("direct_dns"_L1, dns.direct_dns);
            visit("direct_dns_disable_ipv6"_L1, dns.direct_dns_disable_ipv6);
            visit("dns_final_out"_L1, dns.dns_final_out);
            visit("enable_dns_routing"_L1, dns.enable_dns_routing);
            visit("fake_dns"_L1, dns.fake_dns);
            visit("fakeip_disable_ipv6"_L1, dns.fakeip_disable_ipv6);
        }

        struct DnsReader {
            const QJsonObject &json;

            void operator()(QLatin1StringView key, QString &value) const { value = json[key].toString(value).trimmed(); }
            void operator()(QLatin1StringView key, bool &value) const { value = json[key].toBool(value); }
        };
    }

    RouteDns RouteDns::Global() {
        const auto &settings = Settings();
        return {
            .remote_dns = settings.remote_dns,
            .remote_dns_disable_ipv6 = settings.remote_dns_disable_ipv6,
            .direct_dns = settings.direct_dns,
            .direct_dns_disable_ipv6 = settings.direct_dns_disable_ipv6,
            .dns_final_out = settings.dns_final_out,
            .enable_dns_routing = settings.enable_dns_routing,
            .fake_dns = settings.fake_dns,
            .fakeip_disable_ipv6 = settings.fakeip_disable_ipv6,
        };
    }

    RouteDns RouteDns::OfRoute(int routeId, bool *own) {
        const auto custom = dataManager->routesRepo->GetCustomDns(routeId);
        if (own) *own = custom.has_value();
        return custom ? *custom : Global();
    }

    RouteDns RouteDns::Current(bool *own) {
        return OfRoute(Session::ActiveRouteId(), own);
    }

    RouteDns RouteDns::FromJson(const QJsonObject &json) {
        RouteDns dns;
        eachDnsField(dns, DnsReader{json});
        return dns;
    }

    QJsonObject RouteDns::ToJson() const {
        QJsonObject json;
        eachDnsField(*this, [&json](QLatin1StringView key, const auto &value) { json[key] = value; });
        return json;
    }

    QString RouteDns::Problem() const {
        if (const auto why = DnsAddressListProblem(remote_dns); !why.isEmpty()) return ValidationText::tr("Remote DNS \"%1\": %2").arg(remote_dns, why);
        if (const auto why = DnsAddressListProblem(direct_dns); !why.isEmpty()) return ValidationText::tr("Direct DNS \"%1\": %2").arg(direct_dns, why);
        if (dns_final_out == "remote"_L1 || dns_final_out == "direct"_L1) return {};
        return ValidationText::tr("The default DNS server must be remote or direct, not \"%1\".").arg(dns_final_out);
    }
}
