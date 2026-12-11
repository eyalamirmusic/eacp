#pragma once

#include "Common.h"

#include <memory>
#include <string>

constexpr auto webSocketOpenTimeout = eacp::Time::MS {10000};

// Everything a WebSocket::Connection said, in the order it said it, and
// whether any of it arrived somewhere other than the message thread.
struct WebSocketRecord
{
    eacp::WebSocket::Callbacks callbacks()
    {
        auto result = eacp::WebSocket::Callbacks();

        result.onOpen = [this](const std::string& selected)
        {
            noteThread();
            ++opens;
            protocol = selected;
            order.emplace_back("open");
        };

        result.onMessage = [this](const eacp::WebSocket::Message& message)
        {
            noteThread();
            messages.push_back(message);
            order.emplace_back("message");
        };

        result.onClose = [this](const eacp::WebSocket::CloseStatus& status)
        {
            noteThread();
            ++closes;
            close = status;
            order.emplace_back("close");
        };

        result.onError = [this](const std::string& text)
        {
            noteThread();
            ++errors;
            error = text;
            order.emplace_back("error");
        };

        return result;
    }

    void noteThread()
    {
        if (!eacp::Threads::isMainThread())
            offMessageThread = true;
    }

    int opens = 0;
    int closes = 0;
    int errors = 0;
    std::string protocol;
    std::string error;
    eacp::WebSocket::CloseStatus close;
    eacp::Vector<eacp::WebSocket::Message> messages;
    eacp::Vector<std::string> order;
    bool offMessageThread = false;
};

// A libcurl built without the protocol answers false, and every case that
// needs a client socket would never see it open there.
inline bool webSocketSkipped()
{
    return !eacp::WebSocket::Connection::isSupported();
}

inline std::unique_ptr<eacp::WebSocket::Connection>
    webSocketConnect(const std::string& url,
                     WebSocketRecord& record,
                     const eacp::WebSocket::Options& options = {})
{
    return std::make_unique<eacp::WebSocket::Connection>(
        url, record.callbacks(), options);
}

inline bool webSocketOpened(WebSocketRecord& record)
{
    auto settled = [&] { return record.opens > 0 || record.closes > 0; };
    return eacp::Threads::runEventLoopUntil(settled, webSocketOpenTimeout)
           && record.opens == 1;
}
