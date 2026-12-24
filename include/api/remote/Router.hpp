// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Message.hpp"

#include <QJsonObject>
#include <QObject>

#include <memory>

namespace Engine {
    class EngineControl;
}

namespace RemoteApi {
    struct Desk;

    // Answers the API's requests: finds the endpoint, checks whether the client may use it, and lets its handler do the rest.
    // The endpoints are in RouterEndpoints.cpp. Main thread.
    class Router : public QObject {
        Q_OBJECT

    public:
        Router(Engine::EngineControl *engine, QObject *parent);
        ~Router() override;

        // `respond` gets one answer: at once, or later when the request waits for something.
        void dispatch(const Request &request, const Responder &respond);

        // The body of GET /v1/status, which the headless mode shows as well.
        [[nodiscard]] QJsonObject statusJson() const;

    private:
        [[nodiscard]] std::optional<Response> answer(const Request &request, const Responder &respond);

        std::unique_ptr<Desk> desk;
    };
}
