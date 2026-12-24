// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/ServiceAnswers.h"

#include "include/engine/EngineEvents.h"
#include "include/validation/Validation.h"

#include <QMetaObject>

namespace Engine {
    void AnswerLater(const std::function<void()> &answer) {
        QMetaObject::invokeMethod(EngineEvents::instance(), answer, Qt::QueuedConnection);
    }

    bool IsWebUrl(const QString &text) {
        return Validation::Url(text, {QStringLiteral("http"), QStringLiteral("https")}, Validation::Empty::Required).isEmpty();
    }

    ServiceError BadRequest(const QString &message) {
        return {400, QStringLiteral("bad_request"), message};
    }

    ServiceError UnknownGroup(int id) {
        return {404, QStringLiteral("not_found"), QStringLiteral("Unknown group %1").arg(id)};
    }

    ServiceError ArchivedGroup() {
        return {409, QStringLiteral("group_archived"), QStringLiteral("The group is archived")};
    }
}
