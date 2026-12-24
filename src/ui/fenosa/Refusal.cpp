// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Refusal.h"

#include "include/base/Log.h"

#include <QHash>
#include <QObject>

namespace Fenosa {
    QString refusalText(const Engine::ServiceError &refusal, const QString &otherwise) {
        static const QHash<QString, QString> known{
            {QStringLiteral("busy"), QObject::tr("Сейчас идёт обновление. Подождите, пока оно закончится.")},
            {QStringLiteral("exiting"), QObject::tr("Программа закрывается, изменения уже не сохранятся.")},
            {QStringLiteral("group_archived"), QObject::tr("Эта подписка в архиве.")},
            {QStringLiteral("internal"), QObject::tr("База данных не приняла изменения. Проверьте, есть ли место на диске.")},
            {QStringLiteral("last_group"), QObject::tr("Это единственный список серверов. Сначала добавьте другой.")},
            {QStringLiteral("last_route"), QObject::tr("Нужен хотя бы один набор правил. Сначала добавьте другой.")},
            {QStringLiteral("not_found"), QObject::tr("Этого уже нет в программе: удалено раньше.")},
            {QStringLiteral("port_conflict"), QObject::tr("Этот порт уже занят другой частью программы. Выберите другой.")},
        };
        // The exact reason is for whoever reads the log.
        LOG_WARN(QStringLiteral("The window was refused (%1): %2").arg(refusal.code, refusal.message));
        if (const auto text = known.value(refusal.code); !text.isEmpty()) return text;
        return otherwise.isEmpty() ? QObject::tr("Не удалось сохранить изменения.") : otherwise;
    }
} // namespace Fenosa
