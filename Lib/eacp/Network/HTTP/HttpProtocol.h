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

// nullopt for a line with no colon or an empty name.
std::optional<HeaderLine> parseHeaderLine(std::string_view line);

// Ignores what parseHeaderLine refuses.
void addHeaderLine(std::string_view line,
                   std::map<std::string, std::string>& headers);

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

// Zero means the backend's own default.
Time::MS connectLimit(const Request& req);
Time::MS idleLimit(const Request& req);

// Empty when there is nothing to add.
std::string userAgentToAdd(const Request& req);

void preferIdentityEncoding(Request& req);
bool asksForIdentityEncoding(const Request& req);

bool isSchemeDowngrade(const std::string& from, const std::string& to);

bool isRedirectStatus(int statusCode);

std::string resolveRedirectLocation(const std::string& from,
                                    const std::string& location);

Request redirectedRequest(const Request& from,
                          int statusCode,
                          const std::string& location);

struct ContentRange
{
    std::int64_t first = -1;
    std::int64_t last = -1;
    std::int64_t total = -1;
};

// Fields it cannot read stay -1.
ContentRange parseContentRange(const std::string& value);

enum class DownloadWrite
{
    Replace,
    Append,
    Keep
};

DownloadWrite downloadWriteFor(int statusCode,
                               const std::map<std::string, std::string>& headers,
                               std::int64_t resumeFrom);

// Never sets DownloadProgress::done; downloadFile does.
Response downloadFileFrom(const Request& req,
                          const std::string& filePath,
                          std::int64_t resumeFrom);

Response downloadFileParallel(const Request& req, const std::string& filePath);

void buildMultipartBody(Request& req);

std::int64_t bytesToResumeFrom(const Request& req, const std::string& filePath);

Request withRangeFrom(const Request& req, std::int64_t offset);

// nullopt when the download must start over without the Range; the progress
// block is then reset.
std::optional<Response> settleResumedDownload(const Request& req,
                                              const std::string& filePath,
                                              std::int64_t offset,
                                              Response response);

std::string serializeResponse(const Response& response);

std::string serializeStreamedResponseHead(const ResponseHead& head, bool isChunked);

bool statusHasNoBody(int statusCode);

// Each backend's performStreaming.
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

    bool hasHeaders() const;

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
