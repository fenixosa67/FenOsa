// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayXDrive.h"

#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <array>
#include <climits>

#include "include/base/Json.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        struct DriveTuning {
            const char *key;
            qint64 xrayXDrive::*field;
        };

        constexpr std::array<DriveTuning, 8> driveTuning{{
            {"segmentBytes", &xrayXDrive::segmentBytes},
            {"flushIntervalMs", &xrayXDrive::flushIntervalMs},
            {"pollIntervalMs", &xrayXDrive::pollIntervalMs},
            {"maxPollIntervalMs", &xrayXDrive::maxPollIntervalMs},
            {"sessionTtlSeconds", &xrayXDrive::sessionTtlSeconds},
            {"concurrency", &xrayXDrive::concurrency},
            {"eagerWindowMs", &xrayXDrive::eagerWindowMs},
            {"holeTimeoutMs", &xrayXDrive::holeTimeoutMs},
        }};

        bool isControlLetter(QChar letter) {
            return letter.unicode() < 0x20 || letter.unicode() == 0x7f;
        }

        // The keys and the region become part of a header, where Go allows a tab.
        bool fitsHeader(const QString &text) {
            return std::none_of(text.begin(), text.end(), [](QChar letter) { return isControlLetter(letter) && letter != u'\t'; });
        }

        bool hasDivider(const QString &text) {
            return std::any_of(text.begin(), text.end(), [](QChar letter) { return u"/ ,\t"_s.contains(letter); });
        }

        // What Xray takes for the name of an object, or for the start of one.
        bool isObjectName(const QString &name) {
            if (std::any_of(name.begin(), name.end(), [](QChar letter) { return isControlLetter(letter) || letter == u'\\'; })) return false;
            const auto parts = name.split(u'/');
            return std::none_of(parts.begin(), parts.end(), [](const QString &part) { return part.isEmpty() || part == "."_L1 || part == ".."_L1; });
        }

        bool isBlank(const QString &text) {
            return text.trimmed().isEmpty();
        }
    }

    void xrayXDrive::readSaved(const QJsonObject &object) {
        if (const auto name = object["service"_L1]; !name.isUndefined()) {
            service = name.toString();
            if (service == "Google Drive"_L1) service = u"google-drive"_s;
        }
        if (object.contains("remoteFolder"_L1)) remoteFolder = object["remoteFolder"_L1].toString();
        if (object.contains("secrets"_L1)) secrets = JsonStringList(object["secrets"_L1], u"xdriveSettings.secrets"_s);
        if (object["template"_L1].isObject()) templateSpec = object["template"_L1].toObject();
        if (object["xmux"_L1].isObject()) xmux = object["xmux"_L1].toObject();
        if (object["s3"_L1].isObject()) {
            const auto s3 = object["s3"_L1].toObject();
            s3Endpoint = s3["endpoint"_L1].toString();
            s3Region = s3["region"_L1].toString();
            s3Bucket = s3["bucket"_L1].toString();
            s3PathStyle = s3["pathStyle"_L1].toBool(true);
        }
        for (const auto &[key, field] : driveTuning) {
            if (const auto number = object[QLatin1StringView(key)]; !number.isUndefined()) this->*field = number.toInteger();
        }
    }

    QJsonObject xrayXDrive::saved() const {
        QJsonObject object{{u"service"_s, service}};
        if (!remoteFolder.isEmpty()) object.insert("remoteFolder"_L1, remoteFolder);
        if (!secrets.isEmpty()) object.insert("secrets"_L1, QListStr2QJsonArray(secrets));
        if (!templateSpec.isEmpty()) object.insert("template"_L1, templateSpec);
        if (!xmux.isEmpty()) object.insert("xmux"_L1, xmux);
        if (service == "s3"_L1) {
            QJsonObject s3{{u"endpoint"_s, s3Endpoint}, {u"bucket"_s, s3Bucket}};
            if (!s3Region.isEmpty()) s3.insert("region"_L1, s3Region);
            if (!s3PathStyle) s3.insert("pathStyle"_L1, false);
            object.insert("s3"_L1, s3);
        }
        for (const auto &[key, field] : driveTuning) {
            if (this->*field != 0) object.insert(QLatin1StringView(key), this->*field);
        }
        return object;
    }

    void xrayXDrive::addIdentity(QJsonObject &into) const {
        into.insert("service"_L1, service);
        if (!remoteFolder.isEmpty()) into.insert("folder"_L1, remoteFolder);
        if (service != "s3"_L1) return;
        into.insert("endpoint"_L1, s3Endpoint);
        into.insert("bucket"_L1, s3Bucket);
    }

    void xrayXDrive::check(const XrayReport &report, const XrayReport &stream) const {
        const auto kind = service.trimmed();
        report.error(u"service"_s, XrayXDriveServices.contains(kind) ? QString() : ValidationText::tr("Must be google-drive, s3, template or local."), service);
        report.error(u"remoteFolder"_s, folderProblem());
        report.error(u"secrets"_s, secretsProblem());
        if (kind == "template"_L1 && templateSpec.isEmpty()) {
            report.error(u"template"_s, ValidationText::tr("The template service needs a template describing the storage API."));
        }
        if (kind == "s3"_L1) {
            report.error(u"s3.endpoint"_s, endpointProblem(), s3Endpoint);
            report.error(u"s3.region"_s, regionProblem(), s3Region);
            report.error(u"s3.bucket"_s, bucketProblem(), s3Bucket);
        }
        for (const auto &[key, field] : driveTuning) {
            const auto text = QString::number(this->*field);
            report.error(QString::fromLatin1(key), Validation::Int(text, 0, UINT32_MAX), text);
        }

        if (frontPort == 0) return;
        const auto port = QString::number(frontPort);
        stream.error(u"port"_s, Validation::Port(port, Validation::Empty::Allowed), port);
        if (isBlank(frontAddress)) stream.warning(u"port"_s, ValidationText::tr("The front port is used only together with a front address."), port);
    }

    QString xrayXDrive::folderProblem() const {
        const auto kind = service.trimmed();
        auto folder = remoteFolder.trimmed();
        if (kind == "s3"_L1) {
            if (folder.isEmpty()) return ValidationText::tr("Enter the key prefix both ends share in the bucket.");
            if (folder.endsWith(u'/')) folder.chop(1);
            if (isObjectName(folder)) return {};
            return ValidationText::tr("The key prefix must be relative, without empty, \".\" or \"..\" parts, backslashes or control characters.");
        }
        if (!folder.isEmpty()) return {};
        if (kind == "local"_L1) return ValidationText::tr("Enter the directory both ends share.");
        if (kind == "google-drive"_L1) return ValidationText::tr("Enter the ID of the Google Drive folder both ends share.");
        return {};
    }

    QString xrayXDrive::secretsProblem() const {
        const auto kind = service.trimmed();
        if (kind == "google-drive"_L1) {
            if (secrets.size() == 3 && std::none_of(secrets.begin(), secrets.end(), &isBlank)) return {};
            return ValidationText::tr("Google Drive needs the client ID, client secret and refresh token.");
        }
        if (kind != "s3"_L1) return {};
        if (secrets.size() < 2 || secrets.size() > 3 || isBlank(secrets[0]) || isBlank(secrets[1])) {
            return ValidationText::tr("S3 needs the access key ID and the secret access key; the session token is optional.");
        }
        if (!std::all_of(secrets.begin(), secrets.end(), &fitsHeader)) return ValidationText::tr("The S3 keys cannot contain control characters.");
        return hasDivider(secrets[0]) ? ValidationText::tr("The access key ID cannot contain spaces, commas or slashes.") : QString();
    }

    QString xrayXDrive::endpointProblem() const {
        const auto text = s3Endpoint.trimmed();
        if (text.isEmpty()) return ValidationText::tr("Enter the S3 endpoint URL, such as https://s3.example.com.");
        const QUrl url(text, QUrl::StrictMode);
        const auto scheme = url.scheme().toLower();
        const bool isWeb = url.isValid() && (scheme == "https"_L1 || scheme == "http"_L1) && !url.host().isEmpty();
        if (isWeb && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment()) return {};
        return ValidationText::tr("The endpoint must be an http or https URL without credentials, query or fragment.");
    }

    QString xrayXDrive::regionProblem() const {
        if (fitsHeader(s3Region) && !hasDivider(s3Region)) return {};
        return ValidationText::tr("The signing region cannot contain spaces, commas, slashes or control characters.");
    }

    QString xrayXDrive::bucketProblem() const {
        const auto &name = s3Bucket;
        if (name.isEmpty()) return ValidationText::tr("Enter the bucket both ends share.");
        if (name.contains(u'/') || !isObjectName(name)) {
            return ValidationText::tr("The bucket name cannot be \".\" or \"..\", nor contain slashes, backslashes or control characters.");
        }
        if (s3PathStyle) return {};
        // Otherwise the bucket becomes a part of the domain name.
        static const QRegularExpression domainLetters(u"^[a-z0-9.-]+$"_s);
        if (!domainLetters.match(name).hasMatch() || name.contains(".."_L1) || name.startsWith(u'.') || name.endsWith(u'.')) {
            return ValidationText::tr("Virtual-hosted addressing needs a DNS-compatible bucket name: lowercase letters, digits, dots and hyphens.");
        }
        if (!Validation::Ip(QUrl(s3Endpoint.trimmed()).host()).isEmpty()) return {};
        return ValidationText::tr("Virtual-hosted addressing needs a DNS endpoint, not an IP address. Turn on path-style addressing instead.");
    }
}
