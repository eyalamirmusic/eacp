#pragma once

#include "../Common.h"

#include <atomic>
#include <map>

namespace eacp::HTTP
{

struct Response
{
    void setContent(const std::string& contentToUse, const std::string& contentType);
    void setHeader(const std::string& key, const std::string& value);
    void setRedirect(const std::string& url, int status = 302);

    std::string content;

    // Server only: sent as the body in slices; content is then ignored.
    std::string contentFilePath;

    std::string error;
    std::map<std::string, std::string> headers;
    int statusCode = 0;
};

struct DownloadProgress
{
    std::atomic<std::int64_t> bytesReceived {0};
    std::atomic<std::int64_t> totalBytes {-1};

    // Settable from any thread; the request then returns an error.
    std::atomic<bool> cancel {false};
    std::atomic<bool> done {false};
};

struct FormField
{
    std::string name;
    std::string value;
};

struct FileField
{
    static FileField
        fromBytes(const std::string& fieldName,
                  const std::string& fileName,
                  std::string bytes,
                  const std::string& contentType = "application/octet-stream");

    std::string fieldName;
    std::string filePath;
    std::string contentType = "application/octet-stream";
    std::string fileName;
    std::string content;
    bool inMemory = false;
};

enum class CachePolicy
{
    IgnoreLocalCache,
    UseLocalCache
};

// perform() and downloadTo() block: on the web only in an executable linking
// eacp-core-nested-pump, else they fail at once (use HttpAsync.h there).
struct Request
{
    Request(const std::string& urlToUse = "");

    static Request post(const std::string& urlToUse = "",
                        const std::string& bodyToUse = {});

    Request& addFormField(const std::string& name, const std::string& value);
    Request&
        addFileField(const std::string& fieldName,
                     const std::string& filePath,
                     const std::string& contentType = "application/octet-stream");
    Request&
        addFileBytes(const std::string& fieldName,
                     const std::string& fileName,
                     std::string bytes,
                     const std::string& contentType = "application/octet-stream");

    Response perform() const;
    Response downloadTo(const std::string& filePath) const;

    bool hasHeader(const std::string& key) const;
    std::string getHeader(const std::string& key) const;

    bool hasParam(const std::string& key) const;
    std::string getParam(const std::string& key) const;

    std::string pathWithoutQuery() const;

    std::string url;
    std::string type = "GET";
    std::string body;

    // Sent in slices from this file; body must be empty.
    std::string bodyFilePath;

    std::map<std::string, std::string> headers;

    // Whole request, per chunk in a parallel download; zero: backend default.
    Time::MS timeout {0};

    // Zero falls back to timeout, then to the backend.
    Time::MS connectTimeout {0};

    // Longest gap with no bytes, not a cap on the total; zero falls back to
    // timeout, then to the backend.
    Time::MS idleTimeout {0};

    // Off returns the 3xx itself (an error on the web).
    bool followRedirects = true;

    // Negative: the backend's limit; zero fails on the first redirect.
    int maxRedirects = -1;

    CachePolicy cachePolicy = CachePolicy::IgnoreLocalCache;

    // Downloads only: continues a partial file at the destination with a
    // Range request.
    bool resumeDownload = false;

    // Bytes of body; zero for no limit. Past it the request fails with no status.
    int64_t maxResponseSize = 0;

    Vector<FormField> formFields;
    Vector<FileField> fileFields;

    std::map<std::string, std::string> params;
    std::string remoteAddr;
    int remotePort = -1;

    // Server only: "HTTP/1.1", say.
    std::string httpVersion;

    DownloadProgress* progress = nullptr;

    // Downloads only: ranged chunks, one thread each, when the server allows it.
    int parallelChunks = 1;
};

Response httpRequest(const Request& req);
Response downloadFile(const Request& req, const std::string& filePath);

std::string eacpUserAgent();

// Callable from any thread. A request's own User-Agent header wins; empty
// restores the platform default.
void setDefaultUserAgent(const std::string& agent);

// Empty on Apple, Android and the web unless set: the system sends its own.
std::string defaultUserAgent();

// Keeps only RFC 3986 unreserved bytes; a space becomes %20.
std::string urlEncode(const std::string& text);

// Reads %XX escapes and '+' as a space.
std::string urlDecode(const std::string& encoded);

struct QueryParameter
{
    std::string name;
    std::string value;

    bool operator==(const QueryParameter&) const = default;
};

// In order, repeats kept.
Vector<QueryParameter> parseQueryParameters(const std::string& query);

// A repeated name keeps its last value.
std::map<std::string, std::string> parseQueryString(const std::string& query);

// Parameters are held unencoded and encoded by toString; base is taken verbatim.
struct URL
{
    URL(const std::string& text = {});

    // Decodes '+' as a space, so a literal plus must arrive as %2B.
    static URL parse(const std::string& text);

    URL& addParameter(const std::string& name, const std::string& value);

    std::string getParameter(const std::string& name) const;
    bool hasParameter(const std::string& name) const;

    std::string query() const;
    std::string toString() const;

    bool operator==(const URL&) const = default;

    std::string base;
    Vector<QueryParameter> parameters;
    std::string fragment;
};
} // namespace eacp::HTTP
