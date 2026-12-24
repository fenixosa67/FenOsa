// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/DocumentReader.h"

#include <functional>
#include <memory>

namespace Subscription::Reading {
    using Server = std::shared_ptr<Configs::Profile>;

    // Built only for entries that get into the report; a big subscription has thousands that do not.
    using Label = std::function<QString()>;

    // An entry of the document after its format was read.
    struct Candidate {
        Server server;
        // False when the entry makes no sense; the reason is among the issues.
        bool isReadable = true;
        Validation::Issues issues;
        // Where the entry says more servers can be had.
        QList<LinkedSubscription> subscriptions;
    };

    Validation::Issue ErrorNote(const QString &message, const QString &field = {});
    Validation::Issue WarningNote(const QString &message, const QString &field = {});

    // Runs a reader of one entry and collects what the server types remark meanwhile. No callback of the sink may run inside.
    bool ReadNoting(Validation::Issues &issues, const std::function<bool()> &read);

    // Takes what the readers of the single formats find, checks it and passes it on.
    class Collector {
    public:
        Collector(const ReadingSink &sink, QString fileName) : sink(sink), fileName(std::move(fileName)) {}

        // A server that fails its checks is reported instead of passed on.
        void add(Candidate candidate, const Label &label);

        // An entry without a server.
        void refuse(const Label &label, Validation::Issues issues);

        // About the document as a whole; its errors are the reasons of a failed import.
        void remark(const QString &label, Validation::Issues issues, QList<LinkedSubscription> subscriptions = {});

        // Grows with each server and each report: unchanged means that nothing came out of a piece of text.
        [[nodiscard]] int count() const { return servers + reports; }

        [[nodiscard]] const QString &nameOfFile() const { return fileName; }

        // Nothing more will come.
        void finish();

    private:
        const ReadingSink &sink;
        const QString fileName;
        // The first server of a file, until it is known whether it is the only one.
        Server waiting;
        int servers = 0;
        int reports = 0;

        void pass(Server server);
        void passWaiting();
        void send(ParseReport report);
    };

    // Unless it has a name already.
    void NameServer(Configs::Profile &server, const QString &name);

    // A server of the type Custom that holds the text of a config.
    Server CustomServer(const QString &kind, const QString &config, const QString &name = {});
}
