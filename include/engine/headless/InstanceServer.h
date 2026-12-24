// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>

#include <functional>
#include <memory>

class QDir;
class QString;

namespace Fenosa {
    class InstanceChannel;
}

namespace Headless {
    // Listens under the name of the data folder, or under the spare one. Only while the folder is claimed: a Unix socket simply
    // takes the place of the one that was there. Nothing: the program must not go on; problem says why, unless the log does.
    // Windows: another account may hold the name. Then the channel is closed, and the program goes on without it.
    std::unique_ptr<Fenosa::InstanceChannel> openChannel(const QDir &dataFolder, QString &problem);

    // Answers whoever visits the channel: one line in, one line out, and the visit is over.
    //
    //   HEALTH                       the health as JSON
    //   HELLO <client>               HEADLESS pid=<pid> version=<version>
    //   fenosa://… or file://…       REJECT headless: links are for the version with a window
    //   anything else                ERR unknown
    //
    // A Windows service answers only administrators and the system itself, everybody else gets "ERR forbidden".
    void answerVisitors(Fenosa::InstanceChannel &channel, std::function<QJsonObject()> health);

    inline constexpr char kForbidden[] = "ERR forbidden";
} // namespace Headless
