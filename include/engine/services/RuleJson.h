// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <memory>

namespace Configs {
    class RouteRule;
}

// Rules of a routing profile as the control API shows and takes them.
namespace Engine::RuleJson {
    // What a client needs to build an editor: the attributes, the types of rules and the outbounds that are always there.
    QJsonObject Schema();

    QJsonObject Write(const Configs::RouteRule &rule);

    // None if it cannot be a rule, with the reason in *problem.
    std::shared_ptr<Configs::RouteRule> Read(const QJsonValue &json, QString *problem);
}
