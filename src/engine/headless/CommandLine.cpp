// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/CommandLine.h"

#include <algorithm>
#include <utility>

namespace Headless {
    namespace {
        constexpr Word<RestartMode> restartWords[] = {{"auto", RestartMode::Auto}, {"exit", RestartMode::Exit}, {"exec", RestartMode::Exec}};

        constexpr Word<Logging::StdFormat> formatWords[] = {
            {"auto", Logging::StdFormat::Auto}, {"journal", Logging::StdFormat::Journal}, {"plain", Logging::StdFormat::Plain}};

        constexpr std::pair<const char *, Question> questions[] = {
            {Option::kHealth, Question::Health}, {Option::kPrintConnection, Question::Connection}, {Option::kCheck, Question::Check}};

        QString withDashes(const char *option) {
            return QStringLiteral("--") + QLatin1String(option);
        }

        // Finder adds the first to a program that it starts, and we add the second when the program starts itself again.
        bool isForSomebodyElse(const QString &argument) {
            return argument.startsWith(QLatin1String("-psn_")) || argument.startsWith(QLatin1String("-wait_pid="));
        }
    } // namespace

    CommandLine::CommandLine(const QProcessEnvironment &env, const QDir &startFolder) : m_env(env), m_startFolder(startFolder) {
        declare();
    }

    bool CommandLine::wrong(const QString &mistake) {
        m_mistake = mistake;
        return false;
    }

    std::optional<CommandLine::Given> CommandLine::given(const char *option, const char *variable, bool emptyCounts) const {
        if (has(option)) return Given{m_parser.value(QLatin1String(option)), withDashes(option), true};
        const QString name = QLatin1String(variable);
        const auto text = m_env.value(name);
        if (text.isEmpty() && !(emptyCounts && m_env.contains(name))) return std::nullopt;
        return Given{text, name, false};
    }

    CommandLine::Verdict CommandLine::read(const QStringList &arguments, const Fenosa::Launch &launch) {
        auto ours = arguments;
        // The first is the name of the program.
        if (!ours.isEmpty()) ours.erase(std::remove_if(ours.begin() + 1, ours.end(), isForSomebodyElse), ours.end());
        if (!m_parser.parse(ours)) {
            m_mistake = m_parser.errorText();
            return Verdict::Mistake;
        }
        if (has("help") || has("help-all")) return Verdict::Help;
        if (has("version")) return Verdict::Version;
        if (const auto others = m_parser.positionalArguments(); !others.isEmpty()) {
            m_mistake = QStringLiteral("unexpected argument \"%1\": links and files are imported with fenosactl").arg(others.first());
            return Verdict::Mistake;
        }

        m_options.debug = has(Option::kDebug);
        m_options.resume = !has(Option::kNoResume);
        m_options.killSwitchOff = has(Option::kNoKillSwitch);
        // The first mistake is the one that is reported.
        const bool fine = takeQuestion(launch.mode == Fenosa::LaunchMode::Client) && takeService(launch.service) && takeDataFolder() &&
                          takeWord(given(Option::kRestartMode, "FENOSA_RESTART_MODE"), restartWords, m_options.restart) &&
                          takeSwitch("FENOSA_RESUME", false, m_options.resume) &&
                          takeSwitch("FENOSA_KILL_SWITCH", true, m_options.killSwitchOff) &&
                          takeWord(given(Option::kLogFormat, "FENOSA_LOG_FORMAT"), formatWords, m_options.logFormat);
        if (!fine) return Verdict::Mistake;
        takeStarter();
        return Verdict::Run;
    }

    // ---- The single options ----

    bool CommandLine::takeQuestion(bool expected) {
        QStringList asked;
        for (const auto &[option, question] : questions) {
            if (!has(option)) continue;
            asked << withDashes(option);
            m_options.question = question;
        }
        if (asked.size() > 1) return wrong(asked.join(QStringLiteral(" and ")) + QStringLiteral(" cannot be combined"));
        // The look ahead takes any argument for an option, even when it is the value of the one before it.
        if (expected == !asked.isEmpty()) return true;
        return wrong(QStringLiteral("--health, --print-connection or --check appears as the value of another option"));
    }

    bool CommandLine::takeService([[maybe_unused]] bool startedAsService) {
#ifdef Q_OS_WIN
        m_options.service = startedAsService || has(Option::kService);
        if (!m_options.service || m_options.question == Question::None) return true;
        for (const auto &[option, question] : questions) {
            if (question == m_options.question) return wrong(QStringLiteral("--service cannot be combined with ") + withDashes(option));
        }
        return false;
#else
        if (!has(Option::kService)) return true;
        return wrong(QStringLiteral("--service is for Windows only (it runs FenOsa under the Windows Service Control Manager); here a systemd "
                                    "unit, a launchd plist or a container runs FenOsa headless"));
#endif
    }

    void CommandLine::takeStarter() {
        if (m_options.question != Question::None) {
            m_options.startedBy = QStringLiteral("client mode");
        } else if (has(Option::kHeadless)) {
            m_options.startedBy = withDashes(Option::kHeadless);
        } else {
            m_options.startedBy = m_options.service ? withDashes(Option::kService) : QStringLiteral("FENOSA_HEADLESS");
        }
    }

    bool CommandLine::takeDataFolder() {
        if (!has(Option::kDataFolder)) return true; // its variable is one of the many places where DataPlace looks
        const auto path = m_parser.value(QLatin1String(Option::kDataFolder));
        if (path.trimmed().isEmpty()) return wrong(QStringLiteral("--data-dir needs a directory"));
        m_options.dataFolder = absolute(path);
        return true;
    }

    template <typename Meaning, size_t N>
    bool CommandLine::takeWord(const std::optional<Given> &value, const Word<Meaning> (&words)[N], Meaning &target) {
        if (!value) return true;
        const auto meaning = meaningOf(value->text, words);
        if (!meaning) return wrong(QStringLiteral("%1 must be %2, not \"%3\"").arg(value->name, listOf(words), value->text));
        target = *meaning;
        return true;
    }

    // These variables switch something off. The option without a value does the same, and "on" does not undo it.
    bool CommandLine::takeSwitch(const char *name, bool meaning, bool &target) {
        const auto text = variable(name);
        bool on = true;
        if (!text.isEmpty() && !takeWord(Given{text, QLatin1String(name)}, kSwitchWords, on)) return false;
        if (!on) target = meaning;
        return true;
    }
} // namespace Headless
