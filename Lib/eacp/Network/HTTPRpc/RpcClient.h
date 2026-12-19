#pragma once

#include <eacp/Core/Utils/Common.h>

#include <Miro/Reflect.h>

namespace eacp::HTTP::Rpc
{

using Invoke =
    std::function<Miro::JSON(const std::string& command, const Miro::JSON& payload)>;

// As on HTTP::Request. Zero keeps the backend's limit, which can be under a
// minute: set timeout for a long command.
struct ClientOptions
{
    Time::MS timeout {0};
    Time::MS connectTimeout {0};
    Time::MS idleTimeout {0};
};

// Throws HTTP::Error, with status 0 when no reply arrived.
class Client
{
public:
    explicit Client(std::string baseUrlToUse, ClientOptions optionsToUse = {});

    template <typename Res, typename Req>
    Res invoke(const std::string& command, const Req& req)
    {
        auto result = invokeRaw(command, Miro::toJSON(req));
        auto out = Res {};
        Miro::fromJSON(out, result);
        return out;
    }

    template <typename Res>
    Res invoke(const std::string& command)
    {
        auto result = invokeRaw(command, Miro::Json::Object());
        auto out = Res {};
        Miro::fromJSON(out, result);
        return out;
    }

    Miro::JSON invokeRaw(const std::string& command,
                         const Miro::JSON& payload) const;

    Invoke asInvoker() const;

private:
    std::string baseUrl;
    ClientOptions options;
};

} // namespace eacp::HTTP::Rpc
