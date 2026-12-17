#pragma once

#include "HttpServer.h"

namespace eacp::HTTP
{

using SendResponseFn = std::function<void(const Response&)>;

struct DispatchTask
{
    Request request;
    RequestHandler handler;
    SendResponseFn sendResponse;
};

struct Dispatcher
{
    virtual ~Dispatcher() = default;
    virtual void dispatch(DispatchTask task) = 0;
    virtual void shutdown() = 0;
};

OwningPointer<Dispatcher> makeDispatcher(const ServerOptions& options);

// How a streaming body reaches the decoder: the bytes the header read already
// pulled past the blank line, then more from the socket on demand.
struct PeerStream
{
    std::string alreadyReceived;

    // The next bytes from the client, empty once it has closed its side.
    std::function<std::string()> receiveMore;

    // Throws once the client has gone.
    std::function<void(std::string_view)> send;

    // Readies the connection for a reply that may block for as long as the
    // client takes to drain it, sending each write without delay.
    std::function<void()> prepareToReply = [] {};
};

// Decodes a Content-Length or chunked body as the handler asks for it, and
// answers "Expect: 100-continue" on the first read, so a client that waits
// for it sends nothing until the handler has accepted the request.
struct StreamingBodyDecoder : RequestBodyReader
{
    // Throws Error with 400 for a Content-Length that is not a number.
    StreamingBodyDecoder(const Request& head, PeerStream peerToUse);

    std::optional<std::int64_t> getDeclaredLength() const override;
    std::string readSome(std::size_t maxBytes) override;

private:
    void sendContinueIfExpected();
    void receiveAtLeast(std::size_t byteCount);
    std::string takeBuffered(std::size_t byteCount);
    std::string readLine();
    std::string readSomeOfChunkedBody(std::size_t maxBytes);
    void beginNextChunk();

    PeerStream peer;
    std::string buffered;
    std::optional<std::int64_t> declaredLength;
    std::int64_t remainingInPiece = 0;
    bool isChunked = false;
    bool expectsContinue = false;
    bool isFinished = false;
};

// How a streamed reply's body reaches the client: in HTTP/1.1 chunks, as the
// bytes up to the connection's close for an HTTP/1.0 client, or not at all
// for a HEAD request or a status that has no body.
enum class StreamedBodyFraming
{
    Chunked,
    UntilClose,
    None
};

// Sends a streamed reply, framed as the request and its status allow.
struct StreamedResponseWriter : ResponseBodyWriter
{
    StreamedResponseWriter(const PeerStream& peerToUse, const Request& requestHead);

    void begin(const ResponseHead& head) override;
    bool write(std::string_view piece) override;

    bool hasBegun() const;

    // Sends the empty chunk that ends a chunked body.
    void finish();

    // Ends a chunked body with a line no client can read as a chunk, so the
    // client reports the body cut short.
    void abandon();

private:
    void sendUnlessGone(std::string_view bytes);

    std::function<void(std::string_view)> send;
    std::function<void()> prepareToReply;
    bool isHeadRequest = false;
    bool isHttp10 = false;
    StreamedBodyFraming framing = StreamedBodyFraming::Chunked;
    bool isBegun = false;
    bool hasClientGone = false;
};

// Runs a streaming handler over a request whose headers have been read. The
// Response is what is left to send, an Error the handler throws becoming its
// response and anything else 500; nullopt when the handler's writer has
// already sent the reply, or cut it short by throwing.
std::optional<Response> serveStreamingRequest(
    const StreamingExchangeHandler& handler, const Request& head, PeerStream peer);

// Sends the status line and headers, then the body: content, or the file at
// contentFilePath read in slices.
void sendResponse(const Response& response,
                  const std::function<void(std::string_view)>& send);

} // namespace eacp::HTTP
