#pragma once

#include "HttpStream.h"

#include <optional>

namespace eacp::HTTP
{

std::string findHeaderIgnoringCase(const std::map<std::string, std::string>& headers,
                                   const std::string& key);

struct HeaderLine
{
    std::string name;
    std::string value;
};

// Splits one "Name: value" line on its first colon into its trimmed halves.
// A line with no colon, or with an empty name, is nullopt - both are what a
// status line or a stray CRLF looks like.
std::optional<HeaderLine> parseHeaderLine(std::string_view line);

// Stores what parseHeaderLine reads, ignoring what it refuses. Every backend
// reads its header block from somewhere different (curl callback, WinHTTP raw
// block, our own socket parser) but they all arrive at this one line format.
void addHeaderLine(std::string_view line,
                   std::map<std::string, std::string>& headers);

// A Content-Length or byte offset: digits alone, after trimming space and tab.
std::optional<std::int64_t> parseByteCount(std::string_view text);

bool acceptsByteRanges(const std::string& acceptRangesHeaderValue);

struct ResponseSizeLimit
{
    int64_t maxBytes = 0;
    int64_t received = 0;

    bool exceeds(int64_t bytes) const;
    bool add(int64_t more);
};

std::string responseTooLargeError(int64_t maxBytes);
std::string timedOutError();
std::string tooManyRedirectsError(int maxRedirects);

// The limits each backend applies for Request::connectTimeout and
// idleTimeout: the field itself, else the whole-request timeout, else zero
// for the backend's own default.
Time::MS connectLimit(const Request& req);
Time::MS idleLimit(const Request& req);

// The User-Agent a backend adds to the request: defaultUserAgent(), or empty
// when the request carries its own or there is nothing to add because the
// platform sends its own.
std::string userAgentToAdd(const Request& req);

// A byte range names offsets in the representation the server sends, so a
// ranged request asks for it unencoded - unless the caller chose an
// Accept-Encoding - and a backend that would otherwise decode transparently
// leaves it alone.
void preferIdentityEncoding(Request& req);
bool asksForIdentityEncoding(const Request& req);

// An https URL redirecting to plain http, which a backend that follows
// redirects itself refuses as HttpURLConnection does.
bool isSchemeDowngrade(const std::string& from, const std::string& to);

bool isRedirectStatus(int statusCode);

// Where a Location header points, read against the URL that answered with it:
// absolute, scheme-relative, host-relative or path-relative.
std::string resolveRedirectLocation(const std::string& from,
                                    const std::string& location);

// The request a redirect leads to, for a backend that follows them itself:
// a 303, and a 301 or 302 answering a POST, become a GET without the body,
// and Authorization, Cookie and Proxy-Authorization are dropped when the
// redirect leaves the origin.
Request redirectedRequest(const Request& from,
                          int statusCode,
                          const std::string& location);

struct ContentRange
{
    std::int64_t first = -1;
    std::int64_t last = -1;
    std::int64_t total = -1;
};

// "bytes 100-199/1000", "bytes 100-199/*" or "bytes */1000"; anything
// unreadable is left at -1.
ContentRange parseContentRange(const std::string& value);

// What a download does with the file already at its destination, once the
// final status is known. resumeFrom is the size of the file when the request
// asked for its remainder, and zero for a fresh download, which always
// replaces it.
enum class DownloadWrite
{
    Replace,
    Append,
    Keep
};

DownloadWrite downloadWriteFor(int statusCode,
                               const std::map<std::string, std::string>& headers,
                               std::int64_t resumeFrom);

// Each backend's single-stream download. resumeFrom is the number of bytes
// already in the file - the request then carries the matching Range header -
// and the backend decides through downloadWriteFor whether the body replaces
// the file, is appended to it or is dropped. Progress counts resumeFrom in
// when the body is appended. Never sets DownloadProgress::done; downloadFile
// does that.
Response downloadFileFrom(const Request& req,
                          const std::string& filePath,
                          std::int64_t resumeFrom);

// Request::downloadTo for parallelChunks > 1 on a fresh file: ranged chunks,
// one thread each, where the server allows it (HttpParallel.cpp); without
// threads, the backend's single stream.
Response downloadFileParallel(const Request& req, const std::string& filePath);

// Request::perform's preparation: a request with form or file fields gets its
// multipart body and the Content-Type naming its boundary.
void buildMultipartBody(Request& req);

// The bytes already at filePath that a resuming download asks the remainder
// of: zero unless Request::resumeDownload is set and the caller named no Range.
std::int64_t bytesToResumeFrom(const Request& req, const std::string& filePath);

// The request asking for everything from offset on, unencoded.
Request withRangeFrom(const Request& req, std::int64_t offset);

// What the response to withRangeFrom(req, offset) means for the file it
// landed in: the final response, or nullopt when the download must start over
// without the Range (the progress block is reset for it).
std::optional<Response> settleResumedDownload(const Request& req,
                                              const std::string& filePath,
                                              std::int64_t offset,
                                              Response response);

std::string serializeResponse(const Response& response);

// The status line and headers of a reply whose body follows as it is
// written: in chunks when isChunked, else up to the connection's close.
std::string serializeStreamedResponseHead(const ResponseHead& head, bool isChunked);

// 1xx, 204 and 304, whose replies end with their headers.
bool statusHasNoBody(int statusCode);

// Each backend's performStreaming, which performStreaming prepares the
// request for and turns an exception from into the Response's error.
Response streamResponseFrom(const Request& req,
                            const ResponseStreamCallbacks& callbacks);

class RequestParser
{
public:
    enum class State
    {
        NeedMore,
        Ready,
        Invalid
    };

    State feed(const char* data, int length);
    Request& request();

    // True once the request line and headers are in, whatever the body's state.
    bool hasHeaders() const;

    // The bytes received past the blank line ending the headers.
    std::string takeBytesAfterHeaders();

private:
    State tryParseHeaders();
    void readContentLengthFromHeaders();
    bool isBodyComplete() const;
    State finishIfBodyComplete();

    std::string buffer;
    Request parsed;
    int bodyStart = 0;
    int bodyExpected = 0;
    bool headersParsed = false;
};

} // namespace eacp::HTTP
