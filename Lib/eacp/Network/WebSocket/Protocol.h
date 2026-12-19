#pragma once

#include "WebSocket.h"

#include <optional>
#include <stdexcept>

namespace eacp::WebSocket::Protocol
{

enum class Opcode : std::uint8_t
{
    continuation = 0x0,
    text = 0x1,
    binary = 0x2,
    close = 0x8,
    ping = 0x9,
    pong = 0xA,
};

struct Frame
{
    Opcode opcode = Opcode::text;
    bool fin = true;
    std::string payload;
};

struct Decoded
{
    Frame frame;
    int consumed = 0;
    bool masked = false;
};

constexpr auto maxCloseReason = 123;
constexpr auto maxFrameHeader = 14;

struct Error : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

std::string acceptKeyFor(std::string_view clientKey);

std::string encode(const Frame& frame, bool masked = false);

// nullopt while bytes are still missing; throws Error on an invalid header.
std::optional<Decoded> decode(std::string_view buffer);

// An empty payload decodes as 1005.
std::string encodeClose(int code, std::string_view reason);
CloseStatus decodeClose(std::string_view payload);

// Splits no UTF-8 sequence.
std::string_view fittingCloseReason(std::string_view reason);

// 1005 and 1006 become 1000.
int echoableCloseCode(int code);

enum class Role
{
    client,
    server,
};

// A failure's status is the code to close with (1002 or 1009) and why.
struct Inbound
{
    enum class Kind
    {
        message,
        ping,
        pong,
        close,
        failure,
    };

    Kind kind = Kind::message;
    Message message;
    std::string payload;
    CloseStatus status;
};

// Settles nothing more after a close or a failure.
class FrameReader
{
public:
    FrameReader(Role readingAs, std::int64_t maxMessageSizeToUse);

    void append(std::string_view bytes);

    // nullopt until more bytes arrive.
    std::optional<Inbound> next();

private:
    std::optional<Inbound> settle(Frame& frame);
    std::optional<Inbound> collect(Frame& frame);
    Inbound fail(int code, std::string reason);
    void checkMasking(bool masked) const;

    Role role;
    std::int64_t maxMessageSize;
    std::string buffer;
    std::string assembled;
    MessageType assembledType = MessageType::text;
    bool messageInProgress = false;
    bool finished = false;
};

// Drops the headers the handshake writes and any that would break it.
std::map<std::string, std::string>
    sendableHeaders(const std::map<std::string, std::string>& headers);

std::string protocolHeaderValue(const Vector<std::string>& protocols);

// Whole tokens of a comma-separated value, ignoring case.
bool listHasToken(std::string_view list, std::string_view token);

struct Address
{
    bool secure = false;

    // An IPv6 literal comes without its brackets.
    std::string host;
    int port = 0;

    // Path and query.
    std::string target = "/";
};

std::optional<Address> parseUrl(std::string_view url);

std::string randomClientKey();

// Ends with the blank line.
std::string clientHandshakeRequest(const Address& address,
                                   std::string_view key,
                                   const Options& options);

struct HandshakeResult
{
    bool ok = false;
    std::string error;
    std::string protocol;
};

// head runs from the status line, with or without the blank line.
HandshakeResult validateHandshakeResponse(std::string_view head,
                                          std::string_view key,
                                          const Vector<std::string>& offered);

} // namespace eacp::WebSocket::Protocol
