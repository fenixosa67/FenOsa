// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterReaders.hpp"

#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"

#include <QJsonArray>
#include <QSet>

#include <cmath>
#include <limits>

namespace RemoteApi {
    namespace {
        constexpr int longestWaitSeconds = 300;
        constexpr double largestExactInteger = 9007199254740992.0; // 2^53

        bool isWhole(double number) { return std::trunc(number) == number; }

        QList<int> readSelectedIds(BodyReader &body) {
            const auto list = body.raw(QStringLiteral("profiles"));
            if (!list.isArray() || body.has(QStringLiteral("name"))) {
                body.fail(Answers::badRequest(QStringLiteral("\"profiles\" must be an array of profile ids, and \"name\" goes with \"group\"")));
                return {};
            }
            QList<int> ids;
            QSet<int> seen;
            for (const auto &item : list.toArray()) {
                const double number = item.toDouble(-1);
                if (!isWhole(number) || number < 0 || number > std::numeric_limits<int>::max()) {
                    body.fail(Answers::badRequest(QStringLiteral("\"profiles\" must be an array of profile ids")));
                    return {};
                }
                const int id = static_cast<int>(number);
                if (!seen.contains(id)) ids << id;
                seen << id;
            }
            for (const auto &brief : Configs::dataManager->profilesRepo->GetProfileBriefs(ids)) seen.remove(brief.id);
            for (const int id : ids) {
                if (!seen.contains(id)) continue;
                body.fail(Answers::notFound(QStringLiteral("Unknown profile %1").arg(id)));
                return {};
            }
            return ids;
        }

        QList<int> readSelectedGroup(BodyReader &body) {
            const auto groupId = body.id(QStringLiteral("group"));
            const auto filter = body.nameFilter(QStringLiteral("name"));
            if (body.failed()) return {};
            const auto group = Configs::dataManager->groupsRepo->GetGroup(*groupId);
            if (group == nullptr) {
                body.fail(Answers::notFound(QStringLiteral("Unknown group %1").arg(*groupId)));
                return {};
            }
            QList<int> ids;
            if (filter.isEmpty()) {
                for (const auto &brief : Configs::dataManager->profilesRepo->GetProfileBriefs(Views::shownProfiles(*group))) ids << brief.id;
            } else {
                for (const auto &profile : Views::profilesNamed(filter, Views::shownProfiles(*group))) ids << profile->id;
            }
            return ids;
        }
    }

    QString NameFilter::set(const QString &text) {
        pattern = QRegularExpression(text, QRegularExpression::CaseInsensitiveOption);
        return pattern.isValid() ? QString() : QStringLiteral("\"name\" is not a valid regular expression: %1").arg(pattern.errorString());
    }

    BodyReader::BodyReader(const Request &request, Body kind) {
        const auto &sent = request.body;
        if (sent.isObject()) {
            body = sent.toObject();
        } else if (kind == Body::Required) {
            fail(Answers::badRequest(QStringLiteral("The request needs a JSON object body")));
        } else if (!sent.isNull() && !sent.isUndefined()) {
            fail(Answers::badRequest(QStringLiteral("The body must be a JSON object")));
        }
    }

    void BodyReader::fail(const Response &answer) {
        if (!problem) problem = answer;
    }

    // ---- The fields ----

    bool BodyReader::has(const QString &key) const {
        const auto value = body.value(key);
        return !value.isUndefined() && !value.isNull();
    }

    QJsonValue BodyReader::raw(const QString &key) const { return failed() ? QJsonValue(QJsonValue::Undefined) : body.value(key); }

    std::optional<QJsonValue> BodyReader::field(const QString &key) const {
        if (failed() || !has(key)) return std::nullopt;
        return body.value(key);
    }

    std::optional<bool> BodyReader::boolean(const QString &key) {
        const auto value = field(key);
        if (!value) return std::nullopt;
        if (value->isBool()) return value->toBool();
        fail(Answers::badRequest(QStringLiteral("\"%1\" must be true or false").arg(key)));
        return std::nullopt;
    }

    std::optional<double> BodyReader::number(const QString &key) {
        const auto value = field(key);
        if (!value) return std::nullopt;
        if (value->isDouble() && std::isfinite(value->toDouble())) return value->toDouble();
        fail(Answers::badRequest(QStringLiteral("\"%1\" must be a number").arg(key)));
        return std::nullopt;
    }

    std::optional<qint64> BodyReader::integer(const QString &key) {
        const auto value = field(key);
        if (!value) return std::nullopt;
        const double number = value->toDouble();
        if (value->isDouble() && isWhole(number) && std::abs(number) <= largestExactInteger) return static_cast<qint64>(number);
        fail(Answers::badRequest(QStringLiteral("\"%1\" must be an integer").arg(key)));
        return std::nullopt;
    }

    std::optional<int> BodyReader::id(const QString &key) {
        const auto number = integer(key);
        if (!number) return std::nullopt;
        if (*number >= std::numeric_limits<int>::min() && *number <= std::numeric_limits<int>::max()) return static_cast<int>(*number);
        fail(Answers::badRequest(QStringLiteral("\"%1\" is out of range").arg(key)));
        return std::nullopt;
    }

    std::optional<QString> BodyReader::text(const QString &key) {
        const auto value = field(key);
        if (!value) return std::nullopt;
        if (value->isString()) return value->toString();
        fail(Answers::badRequest(QStringLiteral("\"%1\" must be a string").arg(key)));
        return std::nullopt;
    }

    NameFilter BodyReader::nameFilter(const QString &key) {
        NameFilter filter;
        const auto pattern = text(key).value_or(QString());
        if (failed()) return filter;
        if (const auto wrong = filter.set(pattern); !wrong.isEmpty()) fail(Answers::badRequest(wrong));
        return filter;
    }

    Patience BodyReader::patience(bool waitByDefault, int defaultSeconds) {
        const auto wait = boolean(QStringLiteral("wait"));
        const auto seconds = number(QStringLiteral("timeout")).value_or(defaultSeconds);
        if (seconds < 1 || seconds > longestWaitSeconds) {
            fail(Answers::badRequest(QStringLiteral("\"timeout\" must be from 1 to %1 seconds").arg(longestWaitSeconds)));
            return {};
        }
        return {.wait = wait.value_or(waitByDefault), .timeoutMs = static_cast<int>(std::lround(seconds * 1000))};
    }

    // ---- More than one field ----

    QList<int> readSelection(BodyReader &body) {
        if (body.failed()) return {};
        const bool byList = body.has(QStringLiteral("profiles"));
        if (byList == body.has(QStringLiteral("group"))) {
            body.fail(Answers::badRequest(QStringLiteral("Select the profiles with either \"profiles\" or \"group\"")));
            return {};
        }
        return byList ? readSelectedIds(body) : readSelectedGroup(body);
    }

    std::optional<qint64> queryInteger(const Request &request, const QString &key, qint64 fallback, qint64 least, qint64 most) {
        const auto written = request.query.constFind(key);
        if (written == request.query.constEnd()) return fallback;
        bool isNumber = false;
        const auto number = written->toLongLong(&isNumber);
        if (!isNumber || number < least || number > most) return std::nullopt;
        return number;
    }
}
