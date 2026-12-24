// FenOsa · 2026-12-22 · GPL-3.0
#include "include/startup/CommandLine.h"

#include <QFileInfo>
#include <QUrl>

#include <algorithm>
#include <array>
#include <utility>

#include "include/base/Compatibility.h"

namespace Fenosa {
    namespace {
        // Options whose value is the next argument. "--option=value" carries its own.
        constexpr std::array kOptionsWithValue{
            QLatin1String("appdata"), QLatin1String("data-dir"), QLatin1String("dump-configs"), QLatin1String("log-format"),
            QLatin1String("api-allow"), QLatin1String("api-key-file"), QLatin1String("api-listen"), QLatin1String("restart-mode"),
        };

        bool isOption(const QString &argument) {
            return argument.startsWith(u'-');
        }

        bool expectsValue(QStringView option) {
            const auto name = option.sliced(option.startsWith(QLatin1String("--")) ? 2 : 1);
            return std::any_of(kOptionsWithValue.begin(), kOptionsWithValue.end(), [name](QLatin1String known) { return name == known; });
        }
    } // namespace

    void LaunchRequest::add(const LaunchRequest &other) {
        links += other.links;
        files += other.files;
    }

    QStringList LaunchRequest::toLines() const {
        QStringList lines = links;
        for (const auto &file : files) lines << QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded);
        return lines;
    }

    LaunchRequest LaunchRequest::fromLine(const QString &line) {
        const auto text = line.trimmed();
        if (Compat::isLink(text)) return {.links = {text}, .files = {}};
        if (const QUrl url(text); url.isLocalFile()) return {.links = {}, .files = {url.toLocalFile()}};
        return {};
    }

    CommandLine CommandLine::parse(const QStringList &arguments, const QDir &folder) {
        CommandLine line;
        line.program = arguments.value(0);
        for (qsizetype i = 1; i < arguments.size(); ++i) {
            const auto &argument = arguments.at(i);
            if (isOption(argument)) {
                line.options << argument;
                const bool valueFollows = i + 1 < arguments.size() && !isOption(arguments.at(i + 1));
                if (valueFollows && expectsValue(argument)) line.options << arguments.at(++i);
                continue;
            }
            const auto url = LaunchRequest::fromLine(argument);
            if (!url.links.isEmpty()) {
                line.request.add(url);
                continue;
            }
            const auto path = url.files.isEmpty() ? argument : url.files.first();
            // An empty path would mean the folder itself.
            if (const QFileInfo file(folder, path); !path.isEmpty() && file.isFile()) line.request.files << file.absoluteFilePath();
        }
        return line;
    }

    void LaunchInbox::put(const LaunchRequest &request) {
        m_waiting.add(request);
        deliver();
    }

    void LaunchInbox::deliverTo(Receiver receiver) {
        m_receiver = std::move(receiver);
        deliver();
    }

    void LaunchInbox::deliver() {
        if (m_delivering) return;
        m_delivering = true;
        while (m_receiver && !m_waiting.isEmpty()) m_receiver(takeAll());
        m_delivering = false;
    }

    LaunchRequest LaunchInbox::takeAll() {
        return std::exchange(m_waiting, {});
    }
} // namespace Fenosa
