// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/startup/DataFolder.h"

#include <QProcessEnvironment>
#include <QString>

namespace Headless {
    // Where the data of a run without a window lives. It is never the folder of the program.
    class DataPlace {
    public:
        // chosen: from the command line, may be empty. service: Windows has started the program as a service.
        DataPlace(const QString &chosen, bool service, const QProcessEnvironment &env);

        // Each of these returns false when the folder cannot be used; then problem() says why.

        // Decides which folder it is. While the current folder is still the one that the program was started in.
        bool find();
        // Creates it if necessary, and makes sure that nobody else can plant settings in it.
        bool prepare() const;
        // Looks at it without changing anything.
        bool inspect() const;

        [[nodiscard]] Fenosa::DataFolder folder() const;
        [[nodiscard]] const QString &source() const { return m_source; } // for the log: "--data-dir", "STATE_DIRECTORY" …
        [[nodiscard]] const QString &problem() const { return m_problem; }

    private:
        bool take(const QString &path, const QString &source);
        bool takeVariable(const char *variable, const QString &value);
        bool takeSystemFolder();
        bool takeUserFolder();
        bool prepareOne(const QString &path) const;
        bool isNoFile(const QString &path) const;
        bool wrong(const QString &problem) const;

        QString m_chosen;
        [[maybe_unused]] bool m_service; // Windows
        QProcessEnvironment m_env;
        QString m_path;
        QString m_source;
        [[maybe_unused]] bool m_isSystemFolder = false; // Windows: ProgramData, which starts out open to every user
        mutable QString m_problem;
    };
} // namespace Headless
