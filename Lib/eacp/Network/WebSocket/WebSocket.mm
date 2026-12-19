#import <Foundation/Foundation.h>
#import <Network/Network.h>

#include "Backend.h"
#include "Protocol.h"
#include <eacp/Core/ObjC/AutoReleasePool.h>
#include <eacp/Core/ObjC/CFRef.h>
#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Strings.h>

#include <memory>
#include <stdexcept>
#include <string_view>

namespace eacp::WebSocket
{
namespace
{

constexpr auto webSocketReceivesInFlight = 2;
constexpr auto webSocketEmptyClose = 1005;
constexpr auto webSocketAbnormalClose = 1006;

bool webSocketIsSecureUrl(const std::string& url)
{
    return Strings::startsWithCaseInsensitive(url, "wss://");
}

std::string webSocketErrorText(nw_error_t error)
{
    if (error == nullptr)
        return {};

    auto cfError = CFRef<CFErrorRef> {nw_error_copy_cf_error(error)};
    return Strings::toStdString((__bridge NSError*) cfError.get());
}

std::string webSocketBytesOf(dispatch_data_t content)
{
    __block auto bytes = std::string();

    if (content == nullptr)
        return bytes;

    dispatch_data_apply(content,
                        ^(dispatch_data_t, size_t, const void* buffer, size_t size) {
                          bytes.append((const char*) buffer, size);
                          return true;
                        });

    return bytes;
}

// Retained, or null when empty.
dispatch_data_t webSocketDataOf(const std::string& bytes)
{
    if (bytes.empty())
        return nullptr;

    return dispatch_data_create(
        bytes.data(), bytes.size(), nullptr, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
}

nw_endpoint_t webSocketEndpointFor(const std::string& url)
{
    if (url.empty())
        throw std::invalid_argument("URL cannot be empty");

    auto endpoint = nw_endpoint_create_url(url.c_str());

    if (endpoint == nullptr)
        throw std::runtime_error("Malformed URL format");

    return endpoint;
}

uint32_t webSocketWholeSeconds(Time::MS timeout)
{
    return (uint32_t) ((timeout.count + 999) / 1000);
}

nw_parameters_t webSocketParametersFor(const std::string& url,
                                       const Options& options)
{
    auto seconds = webSocketWholeSeconds(options.connectTimeout);

    auto configureTcp = ^(nw_protocol_options_t tcp) {
      if (seconds > 0)
          nw_tcp_options_set_connection_timeout(tcp, seconds);
    };

    auto configureTls = webSocketIsSecureUrl(url) ? NW_PARAMETERS_DEFAULT_CONFIGURATION
                                                  : NW_PARAMETERS_DISABLE_PROTOCOL;

    auto parameters = nw_parameters_create_secure_tcp(configureTls, configureTcp);
    auto stack = nw_parameters_copy_default_protocol_stack(parameters);
    auto webSocket = nw_ws_create_options(nw_ws_version_13);

    nw_ws_options_set_auto_reply_ping(webSocket, true);
    nw_ws_options_set_maximum_message_size(webSocket,
                                           (size_t) options.maxMessageSize);

    for (const auto& [name, value]: Protocol::sendableHeaders(options.headers))
        nw_ws_options_add_additional_header(webSocket, name.c_str(), value.c_str());

    for (const auto& protocol: options.protocols)
        nw_ws_options_add_subprotocol(webSocket, protocol.c_str());

    nw_protocol_stack_prepend_application_protocol(stack, webSocket);

    nw_release(webSocket);
    nw_release(stack);
    return parameters;
}

// Held by shared_ptr from every handler block, so it outlives the backend.
class WebSocketContext : public std::enable_shared_from_this<WebSocketContext>
{
public:
    WebSocketContext(std::shared_ptr<Sink> sinkToUse, Time::MS connectTimeoutToUse)
        : sink(std::move(sinkToUse))
        , connectTimeout(connectTimeoutToUse)
        , queue(dispatch_queue_create("eacp.websocket", DISPATCH_QUEUE_SERIAL))
        , webSocketDefinition(nw_protocol_copy_ws_definition())
    {
    }

    ~WebSocketContext()
    {
        nw_release(webSocketDefinition);
        dispatch_release(queue);
    }

    // Takes the connection, retained, and starts it.
    void start(nw_connection_t connectionToUse)
    {
        auto lock = Threads::ScopedLock(mutex);
        auto self = shared_from_this();

        connection = connectionToUse;

        nw_connection_set_queue(connection, queue);
        nw_connection_set_state_changed_handler(
            connection, ^(nw_connection_state_t state, nw_error_t error) {
              self->stateChanged(state, error);
            });
        nw_connection_start(connection);

        for (auto pending = 0; pending < webSocketReceivesInFlight; ++pending)
            armReceive();

        scheduleConnectTimeout();
    }

    void send(const Message& message)
    {
        auto lock = Threads::ScopedLock(mutex);

        if (finished || !opened || closeSent)
            return;

        if (message.type == MessageType::text
            && !Strings::isValidUtf8(message.data))
        {
            streamEnded("Text message is not valid UTF-8");
            return;
        }

        auto opcode = message.type == MessageType::text ? nw_ws_opcode_text
                                                        : nw_ws_opcode_binary;

        auto metadata = nw_ws_create_metadata(opcode);
        sendFrame(metadata, message.data);
        nw_release(metadata);
    }

    void close(int code, const std::string& reason)
    {
        auto lock = Threads::ScopedLock(mutex);

        if (finished || closeSent)
            return;

        if (!opened)
        {
            reportClosed(webSocketAbnormalClose, {});
            cancel();
            return;
        }

        sendClose(code, std::string(Protocol::fittingCloseReason(reason)));
    }

    void detach()
    {
        auto lock = Threads::ScopedLock(mutex);

        finished = true;
        cancel();

        if (connection != nullptr)
        {
            nw_release(connection);
            connection = nullptr;
        }
    }

private:
    void stateChanged(nw_connection_state_t state, nw_error_t error)
    {
        auto pool = ObjC::AutoReleasePool();
        auto lock = Threads::ScopedLock(mutex);

        if (finished)
            return;

        switch (state)
        {
            case nw_connection_state_ready:
                becomeReady();
                return;

            case nw_connection_state_waiting:
                if (error != nullptr)
                    streamEnded(webSocketErrorText(error));
                return;

            case nw_connection_state_failed:
            case nw_connection_state_cancelled:
                if (!opened)
                    streamEnded(webSocketErrorText(error));
                return;

            default:
                return;
        }
    }

    void received(dispatch_data_t content,
                  nw_content_context_t context,
                  bool isComplete,
                  nw_error_t error)
    {
        auto pool = ObjC::AutoReleasePool();
        auto lock = Threads::ScopedLock(mutex);

        if (finished)
            return;

        auto metadata = context != nullptr
                            ? nw_content_context_copy_protocol_metadata(
                                context, webSocketDefinition)
                            : nullptr;

        auto streamHasEnded = metadata == nullptr;

        if (streamHasEnded)
        {
            streamEnded(webSocketErrorText(error));
            return;
        }

        auto opcode = nw_ws_metadata_get_opcode(metadata);
        auto closeCode = (int) nw_ws_metadata_get_close_code(metadata);
        nw_release(metadata);

        switch (opcode)
        {
            case nw_ws_opcode_close:
                peerClosed(closeCode, webSocketBytesOf(content));
                return;

            case nw_ws_opcode_text:
            case nw_ws_opcode_binary:
            case nw_ws_opcode_cont:
                armReceive();
                collect(opcode, webSocketBytesOf(content), isComplete);
                return;

            case nw_ws_opcode_ping:
            case nw_ws_opcode_pong:
                armReceive();
                return;

            default:
                streamEnded({});
                return;
        }
    }

    void connectTimedOut()
    {
        auto lock = Threads::ScopedLock(mutex);

        if (finished || opened)
            return;

        streamEnded("Connecting timed out");
    }

    void sendFailed(const std::string& error)
    {
        auto lock = Threads::ScopedLock(mutex);

        if (finished)
            return;

        streamEnded(error);
    }

    void closeAnswered()
    {
        auto lock = Threads::ScopedLock(mutex);
        cancel();
    }

    void becomeReady()
    {
        if (opened)
            return;

        auto response = serverResponse();

        if (response != nullptr
            && nw_ws_response_get_status(response) == nw_ws_response_status_reject)
        {
            nw_release(response);
            streamEnded("The server rejected the WebSocket handshake");
            return;
        }

        auto* chosen = response != nullptr
                           ? nw_ws_response_get_selected_subprotocol(response)
                           : nullptr;

        auto protocol = chosen != nullptr ? std::string(chosen) : std::string();

        if (response != nullptr)
            nw_release(response);

        opened = true;
        sink->opened(protocol);
    }

    nw_ws_response_t serverResponse()
    {
        auto metadata =
            nw_connection_copy_protocol_metadata(connection, webSocketDefinition);

        if (metadata == nullptr)
            return nullptr;

        auto response = nw_ws_metadata_copy_server_response(metadata);
        nw_release(metadata);
        return response;
    }

    void armReceive()
    {
        auto self = shared_from_this();

        nw_connection_receive_message(
            connection,
            ^(dispatch_data_t content,
              nw_content_context_t context,
              bool isComplete,
              nw_error_t error) {
              self->received(content, context, isComplete, error);
            });
    }

    void collect(nw_ws_opcode_t opcode, std::string bytes, bool isComplete)
    {
        if (!assembling)
        {
            assembling = true;
            assembly.clear();
            assemblyType = opcode == nw_ws_opcode_binary ? MessageType::binary
                                                         : MessageType::text;
        }

        assembly += bytes;

        if (!isComplete)
            return;

        assembling = false;
        sink->received({std::move(assembly), assemblyType});
        assembly.clear();
    }

    void peerClosed(int code, const std::string& reason)
    {
        auto status = code > 0 ? code : webSocketEmptyClose;

        if (closeSent)
        {
            reportClosed(status, reason);
            cancel();
            return;
        }

        auto self = shared_from_this();

        sendClose(Protocol::echoableCloseCode(status), reason, ^(nw_error_t) {
          self->closeAnswered();
        });

        reportClosed(status, reason);
    }

    void streamEnded(const std::string& error)
    {
        if (closeSent)
            reportClosed(webSocketAbnormalClose, {});
        else if (!error.empty())
            reportFailed(error);
        else
            reportFailed("The connection ended without a close frame");

        cancel();
    }

    void sendClose(int code,
                   const std::string& reason,
                   nw_connection_send_completion_t completion = nullptr)
    {
        closeSent = true;

        auto metadata = nw_ws_create_metadata(nw_ws_opcode_close);
        nw_ws_metadata_set_close_code(metadata, (nw_ws_close_code_t) code);
        sendFrame(metadata, reason, completion);
        nw_release(metadata);
    }

    void sendFrame(nw_protocol_metadata_t metadata,
                   const std::string& bytes,
                   nw_connection_send_completion_t completion = nullptr)
    {
        auto self = shared_from_this();

        auto context = nw_content_context_create("eacp.websocket.frame");
        nw_content_context_set_metadata_for_protocol(context, metadata);

        auto data = webSocketDataOf(bytes);

        nw_connection_send(connection, data, context, true, ^(nw_error_t error) {
          if (error != nullptr)
              self->sendFailed(webSocketErrorText(error));

          if (completion != nullptr)
              completion(error);
        });

        if (data != nullptr)
            dispatch_release(data);

        nw_release(context);
    }

    void scheduleConnectTimeout()
    {
        if (connectTimeout.count <= 0)
            return;

        auto weak = std::weak_ptr<WebSocketContext>(shared_from_this());
        auto delay = dispatch_time(DISPATCH_TIME_NOW,
                                   (int64_t) connectTimeout.count * NSEC_PER_MSEC);

        dispatch_after(delay, queue, ^{
          if (auto self = weak.lock())
              self->connectTimedOut();
        });
    }

    void cancel()
    {
        if (connection == nullptr || cancelled)
            return;

        cancelled = true;
        nw_connection_cancel(connection);
    }

    void reportClosed(int code, const std::string& reason)
    {
        finished = true;
        sink->closed(code, reason);
    }

    void reportFailed(const std::string& error)
    {
        finished = true;
        sink->failed(error);
    }

    Threads::Mutex mutex;
    std::shared_ptr<Sink> sink;
    Time::MS connectTimeout;
    dispatch_queue_t queue;
    nw_protocol_definition_t webSocketDefinition;
    nw_connection_t connection = nullptr;

    bool opened = false;
    bool finished = false;
    bool closeSent = false;
    bool cancelled = false;

    bool assembling = false;
    std::string assembly;
    MessageType assemblyType = MessageType::text;
};

class WebSocketNetworkBackend final : public Backend
{
public:
    WebSocketNetworkBackend(const std::string& url,
                            const Options& options,
                            std::shared_ptr<Sink> sink)
        : context(std::make_shared<WebSocketContext>(std::move(sink),
                                                     options.connectTimeout))
    {
        auto pool = ObjC::AutoReleasePool();

        auto endpoint = webSocketEndpointFor(url);
        auto parameters = webSocketParametersFor(url, options);
        auto connection = nw_connection_create(endpoint, parameters);

        nw_release(parameters);
        nw_release(endpoint);

        if (connection == nullptr)
            throw std::runtime_error("Could not create the WebSocket connection");

        context->start(connection);
    }

    ~WebSocketNetworkBackend() override
    {
        auto pool = ObjC::AutoReleasePool();
        context->detach();
    }

    void send(const Message& message) override
    {
        auto pool = ObjC::AutoReleasePool();
        context->send(message);
    }

    void close(int code, const std::string& reason) override
    {
        auto pool = ObjC::AutoReleasePool();
        context->close(code, reason);
    }

private:
    std::shared_ptr<WebSocketContext> context;
};

} // namespace

std::unique_ptr<Backend> makeBackend(const std::string& url,
                                     const Options& options,
                                     std::shared_ptr<Sink> sink)
{
    return std::make_unique<WebSocketNetworkBackend>(url, options, std::move(sink));
}

bool backendIsSupported()
{
    return true;
}

} // namespace eacp::WebSocket
