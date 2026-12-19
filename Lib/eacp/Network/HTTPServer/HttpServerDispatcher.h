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

struct PeerStream
{
    std::string alreadyReceived;

    // Empty once the client has closed its side.
    std::function<std::string()> receiveMore;

    // Throws once the client has gone.
    std::function<void(std::string_view)> send;

    std::function<void()> prepareToReply = [] {};
};

// Answers "Expect: 100-continue" on the first read.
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

enum class StreamedBodyFraming
{
    Chunked,
    UntilClose,
    None
};

struct StreamedResponseWriter : ResponseBodyWriter
{
    StreamedResponseWriter(const PeerStream& peerToUse, const Request& requestHead);

    void begin(const ResponseHead& head) override;
    bool write(std::string_view piece) override;

    bool hasBegun() const;

    void finish();

    // The client reports the body cut short.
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

// Nullopt when the handler's writer has already sent the reply or cut it
// short.
std::optional<Response> serveStreamingRequest(
    const StreamingExchangeHandler& handler, const Request& head, PeerStream peer);

void sendResponse(const Response& response,
                  const std::function<void(std::string_view)>& send);

} // namespace eacp::HTTP
