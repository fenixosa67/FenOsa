// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/DocumentReader.h"

#include "include/subscription/AppLinks.h"
#include "include/subscription/DocumentText.h"
#include "include/subscription/reading/AmneziaExport.h"
#include "include/subscription/reading/Importers.h"
#include "include/subscription/reading/JsonText.h"
#include "include/subscription/reading/Labels.h"

#include <QCoreApplication>

namespace Subscription::Reading {
namespace {
    // A document can hold others: a list holds links, a link a whole config, and any of them may be in Base64.
    class NestedReader {
    public:
        explicit NestedReader(Collector &collector) : collector(collector) {}

        void readWhole(std::string_view text) { read(text, {.isWhole = true}); }

    private:
        struct Place {
            int depth = 0;
            // A document of its own, which may consist of several lines, not one entry of a list.
            bool isWhole = false;
            // For a server without a name; comes from the link that the text was in.
            QString name;
        };

        Collector &collector;

        void read(std::string_view text, const Place &place) {
            constexpr int deepest = 16;
            text = Text::trimmed(text);
            if (text.empty() || place.depth > deepest) return;
            // The whole of a document has been through this before.
            if (!place.isWhole && readBase64(text, place)) return;
            if (!readJson(text, place)) readText(text, place);
        }

        bool readBase64(std::string_view text, const Place &place) {
            QByteArray decoded;
            if (Text::isBase64(text)) decoded = Text::fromBase64(text);
            else if (Text::isUrlSafeBase64(text)) decoded = Text::fromBase64(text, QByteArray::Base64UrlEncoding);
            if (decoded.isEmpty()) return false;
            read(Text::bytes(decoded), {place.depth + 1, true, place.name});
            return true;
        }

        bool readJson(std::string_view text, const Place &place) {
            const auto mayBegin = [](std::string_view part) { return !part.empty() && (part.front() == '{' || part.front() == '['); };
            if (!mayBegin(text) && text.front() != '/') return false;
            const auto bare = Text::withoutJsonComments(text);
            const auto body = Text::trimmed(Text::bytes(bare));
            if (!mayBegin(body)) return false;
            QJsonParseError error{};
            const auto json = QJsonDocument::fromJson(bare, &error);
            if (error.error == QJsonParseError::NoError) {
                importJson(json, body);
                return true;
            }
            // In a list every line of a damaged config would come here, and one report about it is enough.
            if (!place.isWhole || !IsMeantAsJson(body)) return false;
            const int before = collector.count();
            readText(text, place);
            if (collector.count() == before) collector.remark({}, {ErrorNote(JsonProblem(Text::bytes(bare), error))});
            return true;
        }

        void importJson(const QJsonDocument &json, std::string_view text) {
            switch (const auto format = FormatOf(json)) {
            case JsonFormat::XrayConfig:
            case JsonFormat::XrayConfigs:
            case JsonFormat::XrayOutbounds:
            case JsonFormat::XrayOutbound: return ImportXray(json, format, collector);
            case JsonFormat::SingBoxConfig:
            case JsonFormat::SingBoxOutbounds: return ImportSingBox(json, collector);
            case JsonFormat::SingBoxOutbound: return ImportSingBoxOutbound(json.object(), text, collector);
            case JsonFormat::Sip008: return ImportSip008(json.object()["servers"].toArray(), collector);
            case JsonFormat::Sip008Servers: return ImportSip008(json.array(), collector);
            case JsonFormat::TrustTunnel: return ImportTrustTunnel(json.object(), collector);
            case JsonFormat::Clash: return ImportClash(text, collector);
            case JsonFormat::Unknown: break;
            }
            collector.remark({}, {ErrorNote(QCoreApplication::translate("Validation", "Not a sing-box, Xray, SIP008 or Clash config."))});
        }

        void readText(std::string_view text, const Place &place) {
            // Only a file that is one config as a whole gives it its name.
            const auto nameOfFile = place.depth == 0 ? collector.nameOfFile() : QString();
            switch (FormatOf(text)) {
            case TextFormat::Clash: return ImportClash(text, collector);
            case TextFormat::WireGuard: return ImportWireGuard(text, place.name, collector);
            case TextFormat::OpenVpn: return ImportOpenVpn(text, nameOfFile, collector);
            case TextFormat::AnyConnectXml: return ImportAnyConnectXml(text, collector);
            case TextFormat::OpenConnect: return ImportOpenConnect(text, nameOfFile, collector);
            case TextFormat::Links: break;
            }
            const bool isList = place.isWhole && text.find('\n') != std::string_view::npos;
            if (!isList) return readLink(text, place);
            Text::Entries entries(text);
            while (const auto entry = entries.next()) read(*entry, {place.depth + 1, false, place.name});
        }

        void readLink(std::string_view line, const Place &place) {
            if (Text::startsWith(line, "vpn://")) readAmneziaLink(AsText(line), place);
            else ImportLink(line, place.name, collector);
        }

        void readAmneziaLink(const QString &link, const Place &place) {
            const auto opened = OpenAmneziaLink(link);
            const Label label = [&] { return FileLabel(QStringLiteral("vpn://"), opened.name); };
            if (!opened.problem.isEmpty()) return collector.refuse(label, {ErrorNote(opened.problem)});
            const int before = collector.count();
            for (const auto &config : opened.configs) read(Text::bytes(config.text), {place.depth + 1, true, config.name});
            if (collector.count() > before) return;
            collector.refuse(label, {ErrorNote(QCoreApplication::translate("Validation", "No importable profile was found in the vpn:// link."))});
        }
    };

    QByteArray opened(QByteArray document) {
        Text::trim(document);
        return document.isEmpty() ? document : WithoutBase64(std::move(document));
    }
}
}

namespace Subscription {
    void ReadDocument(QByteArray document, const ReadingSink &sink, const QString &fileName) {
        const auto text = Reading::opened(std::move(document));
        Reading::Collector collector(sink, fileName);
        Reading::NestedReader(collector).readWhole(Text::bytes(text));
        collector.finish();
    }

    QString RoutingLinkIn(QByteArray document) {
        const auto text = Reading::opened(std::move(document));
        Text::Lines lines(Text::bytes(text));
        while (const auto line = lines.next()) {
            if (const auto link = Text::trimmed(*line); IsRoutingLink(link)) return Reading::AsText(link);
        }
        return {};
    }
}
