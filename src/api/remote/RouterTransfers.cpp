// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterTransfers.hpp"

#include "include/engine/services/BackupArchive.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include <algorithm>

namespace RemoteApi {
    namespace {
        constexpr int sweepEveryMs = 60 * 1000;
        constexpr qint64 keptUnusedMs = 10 * 60 * 1000;

        qint64 msNow() { return QDateTime::currentMSecsSinceEpoch(); }
    }

    Transfers::Transfers(QObject *owner) : owner(owner), sweep(new QTimer(owner)) {
        sweep->setInterval(sweepEveryMs);
        QObject::connect(sweep, &QTimer::timeout, owner, [this] { sweepOld(); });
    }

    // ---- Coming and going ----

    bool Transfers::isFull(Transfer::Kind kind) const {
        return std::count_if(all.begin(), all.end(), [kind](const TransferPtr &transfer) { return transfer->kind == kind; }) >= limit;
    }

    QString Transfers::newPath(Transfer::Kind kind) {
        const bool isBackup = kind == Transfer::Kind::Backup;
        const auto path = Engine::BackupArchive::TempPath(isBackup ? QStringLiteral("api-backup") : QStringLiteral("api-restore"));
        QDir().mkpath(QFileInfo(path).absolutePath());
        return path;
    }

    TransferPtr Transfers::add(Transfer::Kind kind, const QString &path) {
        const auto transfer = std::make_shared<Transfer>();
        transfer->kind = kind;
        transfer->id = ++lastId;
        transfer->path = path;
        transfer->usedAt = msNow();
        all << transfer;
        if (!sweep->isActive()) sweep->start();
        return transfer;
    }

    void Transfers::remove(const TransferPtr &transfer) {
        all.removeAll(transfer);
        QFile::remove(transfer->path);
    }

    bool Transfers::cancel(Transfer::Kind kind, int id, const Response &answer) {
        const auto transfer = find(kind, id);
        if (transfer == nullptr) return false;
        if (transfer->pending != nullptr) transfer->pending->answer(answer);
        remove(transfer);
        return true;
    }

    void Transfers::sweepOld() {
        const auto oldest = msNow() - keptUnusedMs;
        const auto now = all;
        for (const auto &transfer : now) {
            if (!transfer->isWorking && transfer->usedAt <= oldest) remove(transfer);
        }
        if (all.isEmpty()) sweep->stop();
    }

    // ---- Working with one ----

    TransferPtr Transfers::find(Transfer::Kind kind, int id) const {
        const auto isIt = [=](const TransferPtr &transfer) { return transfer->kind == kind && transfer->id == id; };
        const auto found = std::find_if(all.begin(), all.end(), isIt);
        return found == all.end() ? nullptr : *found;
    }

    TransferPtr Transfers::use(Transfer::Kind kind, int id) const {
        const auto transfer = find(kind, id);
        if (transfer != nullptr) transfer->usedAt = msNow();
        return transfer;
    }

    TransferPtr Transfers::finished(Transfer::Kind kind, int id) const {
        const auto transfer = use(kind, id);
        if (transfer != nullptr) transfer->isWorking = false;
        return transfer;
    }
}
