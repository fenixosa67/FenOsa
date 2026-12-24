// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/snell.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const QStringList snellDisguises{u""_s, u"none"_s, u"http"_s, u"tls"_s};

        // The core counts bytes, not letters.
        QString snellUserKeyProblem(const QString &key) {
            const auto bytes = key.toUtf8().size();
            return bytes <= 255 ? QString() : ValidationText::tr("Must be at most 255 bytes; this one is %1 bytes.").arg(bytes);
        }

        // Other programs may write a list.
        QString snellNetwork(const QJsonValue &value) {
            return value.isArray() ? ImportOutboundNetwork(value) : Wire::NetworkFromJson(value);
        }

        // The core refuses to start with a setting of the other version.
        const Wire::Table<snell> &snellSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const auto lowered = [](const QString &text) { return text.trimmed().toLower(); };
            static const auto isDisguised = [](const snell &server) { return server.version != 6; };
            static const auto hasModes = [](const snell &server) { return server.version == 6; };
            static const Wire::Table<snell> table{
                Setting("psk", &snell::psk).onlyInJson().must(Rules::Required()).secret(),
                Setting("userkey", &snell::userkey).must(&snellUserKeyProblem).secret(),
                Setting("reuse", &snell::reuse).asDigit(),
                Setting("network", &snell::network).taken(&snellNetwork).must(Rules::OneOf(outboundNetworks)),
                Setting("obfs_mode", &snell::obfs_mode).inLinks("obfs").tidied(lowered).when(isDisguised),
                Setting("obfs_host", &snell::obfs_host).inLinks("obfs-host").trimmed().when(isDisguised),
                Setting("mode", &snell::mode).trimmed().when(hasModes),
            };
            return table;
        }

        // There is no client for versions 1 to 3.
        bool isSnellVersion(int version) {
            if (version >= 4 && version <= 6) return true;
            ParseDiag::Error(u"version"_s, ValidationText::tr("Only Snell versions 4, 5 and 6 are supported."), QString::number(version));
            return false;
        }
    }

    bool snell::readLink(const Wire::LinkIn &from) {
        if (!from.isValid() || from.url().host().isEmpty()) return false;
        Server::readLink(from);
        if (from.has(u"version"_s)) version = from.text(u"version"_s).toInt();
        if (!isSnellVersion(version)) return false;
        snellSettings().read(*this, from);
        psk = from.url().userName();
        if (psk.isEmpty()) psk = from.text(u"psk"_s);
        if (from.has(u"network"_s)) network = ImportOutboundNetwork(from.text(u"network"_s));
        // The bare word turns it on too.
        if (from.has(u"reuse"_s)) {
            const auto word = from.text(u"reuse"_s).toLower();
            reuse = word != "0"_L1 && word != "false"_L1;
        }
        return true;
    }

    bool snell::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "snell"_L1) return false;
        Server::readSaved(object);
        if (object.contains("version"_L1)) version = object.value("version"_L1).toInt();
        if (!isSnellVersion(version)) return false;
        snellSettings().read(*this, object);
        return true;
    }

    bool snell::readClash(const clash::Entry &entry) {
        if (entry.type != "snell") return false;
        Server::readClash(entry);
        psk = QString::fromStdString(entry.psk);
        // The oldest servers come without a version there.
        if (entry.version > 0) version = entry.version;
        if (!isSnellVersion(version)) return false;

        obfs_mode = QString::fromStdString(entry.obfs_opts.mode).trimmed().toLower();
        obfs_host = QString::fromStdString(entry.obfs_opts.host).trimmed();
        // Clash also has shadow-tls, restls and jls here.
        if (!snellDisguises.contains(obfs_mode)) {
            ParseDiag::Error(u"obfs"_s, ValidationText::tr("Unsupported obfuscation; Snell can use only none, http or tls."), obfs_mode);
            return false;
        }
        mode = QString::fromStdString(entry.mode).trimmed();
        if (!mode.isEmpty() && !hasModes()) {
            ParseDiag::Error(u"mode"_s, ValidationText::tr("The mode is used only by Snell v6; set the version to 6 or remove the mode."), mode);
            return false;
        }
        reuse = entry.reuse;
        if (!entry.udp) network = u"tcp"_s;
        return true;
    }

    QString snell::link() const {
        Wire::LinkOut out(u"snell"_s, *this);
        out.user(psk);
        out.add(u"version"_s, QString::number(version));
        snellSettings().write(*this, out.query());
        return out.text();
    }

    QJsonObject snell::saved() const {
        auto object = Wire::Typed(u"snell"_s, Server::saved());
        object.insert("version"_L1, version);
        snellSettings().write(*this, object);
        return object;
    }

    BuildResult snell::build() const {
        Wire::CoreObject core(u"snell"_s, Server::build());
        core.fields().insert("version"_L1, version == 5 ? 4 : version);
        snellSettings().build(*this, core.fields());
        return core.result();
    }

    QString snell::typeName() const {
        return u"Snell"_s;
    }

    SecurityInfo snell::security() const {
        if (hasModes() && mode == "unsafe-raw"_L1) return {.label = QObject::tr("Raw"), .level = SecurityLevel::None};
        return {.label = QObject::tr("Encrypted"), .level = SecurityLevel::Secure};
    }

    void snell::check(Validation::Issues &into) const {
        using Validation::Severity;
        const auto report = [&into](Severity severity, const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({severity, field, message, value});
        };
        const auto ignored = [&report](const QString &field, const QString &message, const QString &value = {}) { report(Severity::Warning, field, message, value); };
        Server::check(into);
        snellSettings().check(*this, into);

        const auto disguise = obfs_mode.trimmed().toLower();
        const bool isPlain = disguise.isEmpty() || disguise == "none"_L1;
        if (hasModes()) {
            static const QStringList modes{u""_s, u"default"_s, u"unshaped"_s, u"unsafe-raw"_s};
            report(Severity::Error, u"mode"_s, Validation::OneOf(mode, modes), mode);
            if (!isPlain || !obfs_host.isEmpty()) ignored(u"obfs_mode"_s, ValidationText::tr("Snell v6 has no obfuscation, so these settings are ignored."));
            return;
        }
        report(Severity::Error, u"obfs_mode"_s, Validation::OneOf(disguise, snellDisguises), obfs_mode);
        if (isPlain && !obfs_host.trimmed().isEmpty()) {
            ignored(u"obfs_host"_s, ValidationText::tr("The obfuscation host is used only with http or tls obfuscation, so it is ignored."), obfs_host);
        }
        if (!mode.isEmpty()) ignored(u"mode"_s, ValidationText::tr("The mode is used only by Snell v6, so it is ignored."), mode);
    }
} // namespace Configs
