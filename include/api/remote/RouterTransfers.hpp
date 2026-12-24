// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/RouterPending.hpp"
#include "include/base/Threads.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <memory>
#include <utility>

namespace RemoteApi {
    // A backup on its way to a client or an archive on its way from one: a file in FenOsa's temporary folder, known by a number.
    struct Transfer {
        enum class Kind { Backup, Restore };

        Kind kind = Kind::Backup;
        int id = 0;
        QString path;
        qint64 size = 0; // of an upload: what the client has announced
        QString sha256;  // likewise; in lower case
        bool isWorking = false;  // another thread has the file
        bool isComplete = false; // built, or received and checked
        QStringList parts;       // what it holds, once it is complete
        PendingPtr pending;      // the request that waits for the other thread
        qint64 usedAt = 0;       // the sweep takes what no client has asked for in a long time

        // ---- Uploads ----
        qint64 received = 0;
        QCryptographicHash hash{QCryptographicHash::Sha256}; // of the bytes received so far
        QJsonObject archive; // what clients hear about it, once it is complete
        QString refusal;     // what is wrong with the archive, when no request was there to hear it
    };
    using TransferPtr = std::shared_ptr<Transfer>;

    // The transfers of all clients. Main thread.
    class Transfers {
    public:
        static constexpr int limit = 2; // of each kind: they may be big

        explicit Transfers(QObject *owner);

        // ---- Coming and going ----
        [[nodiscard]] bool isFull(Transfer::Kind kind) const;
        static QString newPath(Transfer::Kind kind); // its folder is there
        TransferPtr add(Transfer::Kind kind, const QString &path);
        void remove(const TransferPtr &transfer);
        // For a client that deletes it; a request that still waits gets `answer`. False when there is no such transfer.
        bool cancel(Transfer::Kind kind, int id, const Response &answer);

        // ---- Working with one ----
        [[nodiscard]] TransferPtr find(Transfer::Kind kind, int id) const; // null when there is none
        TransferPtr use(Transfer::Kind kind, int id) const;                // the same for a request: keeps it from the sweep

        // `work(path)` on another thread, then `done(transfer, pending, result)` here, unless the transfer has gone by then.
        template<typename Work, typename Done>
        void inBackground(const TransferPtr &transfer, const PendingPtr &pending, Work work, Done done) {
            transfer->isWorking = true;
            transfer->pending = pending;
            const auto path = transfer->path;
            const auto finish = [this, here = QPointer(owner), kind = transfer->kind, id = transfer->id, path, done](const auto &result) {
                const auto worked = here == nullptr ? nullptr : finished(kind, id);
                if (worked == nullptr) QFile::remove(path); // could not go while the other thread had it open
                else done(worked, std::exchange(worked->pending, nullptr), result);
            };
            runOnNewThread([path, work, finish] { runOnUiThread([finish, result = work(path)] { finish(result); }); });
        }

    private:
        TransferPtr finished(Transfer::Kind kind, int id) const;
        void sweepOld();

        QObject *owner;
        QTimer *sweep;
        QList<TransferPtr> all;
        int lastId = 0; // counts both kinds
    };
}
