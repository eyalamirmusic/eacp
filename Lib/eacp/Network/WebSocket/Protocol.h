#pragma once

#include "WebSocket.h"

#include <optional>
#include <stdexcept>

// RFC 6455's framing and handshake arithmetic - what a server speaks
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

// §5.5: a control frame's 125 bytes less the two of the close code
constexpr auto maxCloseReason = 123;

// A frame header at its longest: two bytes, eight of length, four of mask
constexpr auto maxFrameHeader = 14;

struct Error : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

// §4.2.2: base64(SHA-1(key + GUID))
std::string acceptKeyFor(std::string_view clientKey);

// §5.2. A masked frame is what a client sends; the mask is random.
std::string encode(const Frame& frame, bool masked = false);

// One frame off the front of buffer, nullopt while bytes are still missing;
// throws Error on a header no peer may send.
std::optional<Decoded> decode(std::string_view buffer);

// §5.5.1's close payload, both ways; an empty payload reads as 1005
std::string encodeClose(int code, std::string_view reason);
CloseStatus decodeClose(std::string_view payload);

// The longest prefix of reason that fits a close frame and splits no UTF-8
// sequence
std::string_view fittingCloseReason(std::string_view reason);

// 1005 and 1006 are never put on the wire, so an echo of either is a 1000
int echoableCloseCode(int code);

// Which end of the connection is reading: §5.1 has a client mask every frame
// and a server mask none, and each fails the connection over the other.
enum class Role
{
    client,
    server,
};

// One thing a FrameReader settled. A message is whole; ping, pong and close
// carry the frame's payload; a close carries the peer's status as well. A
// failure is the code to close with (1002 or 1009) and why.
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

// The inbound half of §5: bytes in, messages and control frames out, with
// fragments reassembled and every rule a peer can break checked. After a close
// or a failure it settles nothing more.
class FrameReader
{
public:
    FrameReader(Role readingAs, std::int64_t maxMessageSizeToUse);

    void append(std::string_view bytes);

    // The next thing settled from what has arrived, nullopt until more does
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

// Options::headers less those the handshake writes itself and any whose name
// or value would break the header block
std::map<std::string, std::string>
    sendableHeaders(const std::map<std::string, std::string>& headers);

// Sec-WebSocket-Protocol's value for the offers, empty for none
std::string protocolHeaderValue(const Vector<std::string>& protocols);

// Whether a comma-separated header value holds token, whole and ignoring case
bool listHasToken(std::string_view list, std::string_view token);

// A ws:// or wss:// URL taken apart. The host is bare, an IPv6 literal without
// its brackets; target is the path and query, "/" when the URL has neither.
struct Address
{
    bool secure = false;
    std::string host;
    int port = 0;
    std::string target = "/";
};

std::optional<Address> parseUrl(std::string_view url);

// §4.1: sixteen random bytes, base64
std::string randomClientKey();

// The client's upgrade request, header block and blank line included
std::string clientHandshakeRequest(const Address& address,
                                   std::string_view key,
                                   const Options& options);

struct HandshakeResult
{
    bool ok = false;
    std::string error;
    std::string protocol;
};

// §4.1's checks on the server's answer, given its header block - the status
// line through the blank line, or without it.
HandshakeResult validateHandshakeResponse(std::string_view head,
                                          std::string_view key,
                                          const Vector<std::string>& offered);

} // namespace eacp::WebSocket::Protocol
