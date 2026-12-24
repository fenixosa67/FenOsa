// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/RuleSetMirror.h"

#include <QStringList>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace Configs {
    QString OnMirror(const QString &url, Mirror mirror) {
        const QUrl source(url);
        if (mirror == Mirror::GitHub || source.host() != "raw.githubusercontent.com"_L1) return url;
        // /owner/repository/branch/file there is /owner/repository@branch/file here.
        const auto path = source.path(QUrl::FullyEncoded).split(u'/', Qt::SkipEmptyParts);
        if (path.size() < 4) return url;

        auto server = u"testingcf"_s;
        switch (mirror) {
            case Mirror::GCore: server = u"gcore"_s; break;
            case Mirror::Quantil: server = u"quantil"_s; break;
            case Mirror::Fastly: server = u"fastly"_s; break;
            case Mirror::Cdn: server = u"cdn"_s; break;
            case Mirror::GitHub:
            case Mirror::Cloudflare: break;
        }
        return u"https://%1.jsdelivr.net/gh/%2/%3@%4"_s.arg(server, path[0], path[1], path.sliced(2).join(u'/'));
    }
}
