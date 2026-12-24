// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include <memory>
#include <optional>

// The scheduled tasks of FenOsa: one starts it when the user signs in, one starts the core with administrator rights.
namespace Sys::Tasks {
    enum class Kind { AutoRun, Core };

    // The description Task Scheduler takes: a task of this user, started with the user's own session.
    struct Description {
        Kind kind = Kind::AutoRun;
        QString author;
        QString userSid;
        bool administrator = false;
        QString program;
        QString arguments;

        [[nodiscard]] QString xml() const;
    };

    // What Windows said to one step.
    struct Answer {
        long code = 0; // an HRESULT

        [[nodiscard]] bool ok() const { return code >= 0; }
        [[nodiscard]] bool denied() const;
        [[nodiscard]] QString text() const;
    };

    // A task that is there. Only as much is filled in as Windows let us read.
    struct Existing {
        QString author;
        bool startsAtLogon = false;
        std::optional<bool> administrator;
        std::optional<int> priority;
    };

    // The top folder of Task Scheduler. Every call needs an opened() that is ok.
    class Folder {
    public:
        Folder();
        ~Folder();
        Folder(const Folder &) = delete;
        Folder &operator=(const Folder &) = delete;

        [[nodiscard]] Answer opened() const { return m_opened; }
        [[nodiscard]] bool contains(const QString &name) const;
        [[nodiscard]] std::optional<Existing> read(const QString &name) const;
        [[nodiscard]] Answer save(const QString &name, const QString &xml) const; // replaces a task of the same name
        Answer remove(const QString &name) const;

    private:
        struct Connection;
        std::unique_ptr<Connection> m_connection;
        Answer m_opened;
    };
}
