#pragma once

#include "../IPC/Messenger.h"
#include "../Rpc/AsyncCommand.h"

#include <unordered_map>

namespace eacp::IPC
{
using AsyncValue = Threads::Async<Miro::Json::Value>;

// Main thread only. Calls may start before the connection lands; calls in
// flight when it ends are rejected.
class RpcClient
{
public:
    explicit RpcClient(std::string_view name, Time::MS timeout = Time::MS {5000});

    RpcClient(const RpcClient&) = delete;
    RpcClient& operator=(const RpcClient&) = delete;
    RpcClient(RpcClient&&) = delete;
    RpcClient& operator=(RpcClient&&) = delete;

    bool isConnected() const;

    // Resolves on the main thread.
    AsyncValue call(const std::string& command, const Miro::Json::Value& payload);

    AsyncValue call(const std::string& command);

    template <typename Res, typename Req>
    Threads::Async<Res> call(const std::string& command, const Req& request)
    {
        return Rpc::mapJson<Res>(call(command, Miro::toJSON(request)));
    }

    template <typename Res>
    Threads::Async<Res> call(const std::string& command)
    {
        return Rpc::mapJson<Res>(call(command, Miro::Json::Value {}));
    }

    // One handler per event; a later one replaces it. Drops an event whose
    // payload does not deserialize.
    template <typename T>
    void on(const std::string& event, std::function<void(const T&)> handler)
    {
        events[event] =
            [typedHandler = std::move(handler)](const Miro::Json::Value& payload)
        {
            try
            {
                typedHandler(Miro::createFromJSON<T>(payload));
            }
            catch (const std::exception&)
            {
            }
        };
    }

    void on(const std::string& event, const Callback& handler);

    Callback onConnected = [] {};
    Callback onDisconnected = [] {};

private:
    void handle(const std::string& body);
    void settle(double id, const Miro::Json::Object& message);
    void rejectPending(const std::string& reason);

    double callCounter = 0;
    std::unordered_map<double, Threads::AsyncPromise<Miro::Json::Value>>
        pendingCalls;
    std::unordered_map<std::string, std::function<void(const Miro::Json::Value&)>>
        events;

    Vector<std::string> outboxUntilConnected;

    Messenger messenger;
};

} // namespace eacp::IPC
