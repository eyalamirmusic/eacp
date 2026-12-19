#pragma once

#include <eacp/Network/HTTPServer/HttpServer.h>

#include <Miro/Bridge.h>

namespace eacp::HTTP::Rpc
{

// Must outlive the HTTP::Server it is attached to.
class Server
{
public:
    Server(eacp::HTTP::Server& server,
           Miro::Bridge& bridge,
           std::string basePath = "/rpc");

    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

private:
    Response handle(const Request& req);

    Miro::Bridge& bridge;
    std::string basePath;
};

} // namespace eacp::HTTP::Rpc
