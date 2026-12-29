#include "Http.h"
#include "HttpProtocol.h"

#include <eacp/Core/Utils/File.h>
#include <eacp/Core/Utils/Strings.h>

#include <curl/curl.h>

#include <cstdio>
#include <stdexcept>

namespace eacp::HTTP
{

namespace
{

void initCurlOnce()
{
    static auto once = []
    {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        return 0;
    }();
    (void) once;
}

class TransferWatch
{
public:
    TransferWatch(DownloadProgress* progressToReport, Time::MS idleLimitToUse)
        : progress(progressToReport)
        , idleLimit(idleLimitToUse)
    {
    }

    bool update(curl_off_t total, curl_off_t received, curl_off_t sent)
    {
        reportProgress(total, received);
        return isCancelled() || hasBeenIdleTooLong(received + sent);
    }

    bool needsWatching() const { return progress != nullptr || idleLimit.count > 0; }

    bool isCancelled() const
    {
        return progress != nullptr && progress->cancel.load();
    }

    bool wentIdle() const { return idleExpired; }

    void waitForTheResponse() { reporting = false; }

    void reportNothing() { reporting = false; }

    void startReporting(std::int64_t bytesAlreadyOnDisk)
    {
        offset = bytesAlreadyOnDisk;
        reporting = true;
    }

private:
    void reportProgress(curl_off_t total, curl_off_t received)
    {
        if (progress == nullptr || !reporting)
            return;

        progress->bytesReceived.store(offset + received);
        progress->totalBytes.store(total == 0 ? -1 : offset + total);
    }

    bool hasBeenIdleTooLong(curl_off_t moved)
    {
        if (idleLimit.count <= 0)
            return false;

        auto now = Time::Instant::now();

        if (moved != lastMoved)
        {
            lastMoved = moved;
            lastActivity = now;
            return false;
        }

        idleExpired = now >= lastActivity + idleLimit;
        return idleExpired;
    }

    DownloadProgress* progress = nullptr;
    Time::MS idleLimit;
    std::int64_t offset = 0;
    bool reporting = true;
    curl_off_t lastMoved = 0;
    Time::Instant lastActivity = Time::Instant::now();
    bool idleExpired = false;
};

int progressCallback(
    void* userp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t ulnow)
{
    auto* watch = static_cast<TransferWatch*>(userp);
    return watch->update(dltotal, dlnow, ulnow) ? 1 : 0;
}

struct BodyFromFile
{
    explicit BodyFromFile(const std::string& filePath)
        : path(filePath)
        , file(FilePath(filePath))
    {
    }

    std::string path;
    File file;
    std::uint64_t offset = 0;
};

size_t readFromFile(char* buffer, size_t size, size_t nitems, void* userp)
{
    auto* source = static_cast<BodyFromFile*>(userp);
    auto* bytes = reinterpret_cast<std::uint8_t*>(buffer);
    auto readCount = source->file.read(
        source->offset, Span<std::uint8_t>(bytes, (int) (size * nitems)));

    if (readCount < 0)
        return CURL_READFUNC_ABORT;

    source->offset += (std::uint64_t) readCount;
    return (size_t) readCount;
}

void streamBodyFromFile(CURL* curl, BodyFromFile& source)
{
    if (!source.file.isRegularFile())
        throw std::runtime_error("Cannot read the body file " + source.path);

    curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(
        curl, CURLOPT_INFILESIZE_LARGE, (curl_off_t) source.file.size());
    curl_easy_setopt(curl, CURLOPT_READFUNCTION, readFromFile);
    curl_easy_setopt(curl, CURLOPT_READDATA, &source);
}

struct BodyToString
{
    std::string* body = nullptr;
    ResponseSizeLimit limit;
    bool tooLarge = false;
};

struct BodyToFile
{
    ~BodyToFile() { close(); }

    void close()
    {
        if (file != nullptr)
            std::fclose(file);

        file = nullptr;
    }

    bool decide()
    {
        if (decided)
            return !openFailed;

        decided = true;

        auto status = 0L;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        write = downloadWriteFor((int) status, *headers, resumeFrom);

        if (write == DownloadWrite::Keep)
            return true;

        watch->startReporting(write == DownloadWrite::Append ? resumeFrom : 0);

        file =
            std::fopen(path.c_str(), write == DownloadWrite::Append ? "ab" : "wb");
        openFailed = file == nullptr;
        return !openFailed;
    }

    CURL* curl = nullptr;
    const std::map<std::string, std::string>* headers = nullptr;
    TransferWatch* watch = nullptr;
    std::string path;
    std::int64_t resumeFrom = 0;
    std::FILE* file = nullptr;
    ResponseSizeLimit limit;
    DownloadWrite write = DownloadWrite::Replace;
    bool decided = false;
    bool openFailed = false;
    bool tooLarge = false;
};

size_t writeToString(void* contents, size_t size, size_t nmemb, void* userp)
{
    auto total = size * nmemb;
    auto& sink = *static_cast<BodyToString*>(userp);

    if (!sink.limit.add((int64_t) total))
    {
        sink.tooLarge = true;
        return 0;
    }

    sink.body->append(static_cast<char*>(contents), total);
    return total;
}

size_t writeToFile(void* contents, size_t size, size_t nmemb, void* userp)
{
    auto total = size * nmemb;
    auto& sink = *static_cast<BodyToFile*>(userp);

    if (!sink.decide())
        return 0;

    if (!sink.limit.add((int64_t) total))
    {
        sink.tooLarge = true;
        return 0;
    }

    if (sink.file == nullptr)
        return total;

    return std::fwrite(contents, 1, total, sink.file);
}

struct TransferFailure
{
    bool tooLarge = false;
    bool wentIdle = false;
    bool couldNotOpenFile = false;
};

[[noreturn]] void throwTransferError(CURLcode rc,
                                     const TransferFailure& failure,
                                     const Request& req)
{
    if (failure.tooLarge)
        throw std::runtime_error(responseTooLargeError(req.maxResponseSize));

    if (failure.wentIdle || rc == CURLE_OPERATION_TIMEDOUT)
        throw std::runtime_error(timedOutError());

    if (failure.couldNotOpenFile)
        throw std::runtime_error("Failed to open destination file");

    if (rc == CURLE_TOO_MANY_REDIRECTS)
        throw std::runtime_error(tooManyRedirectsError(req.maxRedirects));

    throw std::runtime_error(curl_easy_strerror(rc));
}

size_t headerCallback(char* buffer, size_t size, size_t nitems, void* userp)
{
    auto total = size * nitems;
    auto& headers = *static_cast<std::map<std::string, std::string>*>(userp);

    addHeaderLine(std::string_view {buffer, total}, headers);

    return total;
}

struct CurlSlist
{
    ~CurlSlist()
    {
        if (list)
            curl_slist_free_all(list);
    }
    curl_slist* list = nullptr;
};

struct CurlEasy
{
    CurlEasy()
        : handle(curl_easy_init())
    {
    }
    ~CurlEasy()
    {
        if (handle)
            curl_easy_cleanup(handle);
    }
    CURL* handle = nullptr;
};

void detachStalledLookups([[maybe_unused]] CURL* easy)
{
#if LIBCURL_VERSION_NUM >= 0x075700
    curl_easy_setopt(easy, CURLOPT_QUICK_EXIT, 1L);
#endif
}

void detachStalledMultiLookups([[maybe_unused]] CURLM* multi)
{
#if LIBCURL_VERSION_NUM >= 0x081400
    curl_multi_setopt(multi, CURLMOPT_QUICK_EXIT, 1L);
#endif
}

void applyTimeouts(CURL* curl, const Request& req)
{
    if (req.timeout.count > 0)
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long) req.timeout.count);

    auto connect = connectLimit(req);

    if (connect.count > 0)
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long) connect.count);
}

void applyRedirectPolicy(CURL* curl, const Request& req)
{
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, req.followRedirects ? 1L : 0L);

    if (req.followRedirects && req.maxRedirects >= 0)
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, (long) req.maxRedirects);
}

constexpr auto noExpectContinue = "Expect:";

void applyCommonOptions(CURL* curl, const Request& req, CurlSlist& headers)
{
    if (req.url.empty())
        throw std::invalid_argument("URL cannot be empty");

    curl_easy_setopt(curl, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, req.type.c_str());
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    applyRedirectPolicy(curl, req);
    applyTimeouts(curl, req);
    detachStalledLookups(curl);

    if (auto agent = userAgentToAdd(req); !agent.empty())
        curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.c_str());

    if (req.type == "HEAD")
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);

    if (!req.body.empty())
    {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long) req.body.size());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.data());
    }

    for (const auto& [k, v]: req.headers)
    {
        auto line = k;
        line.append(": ").append(v);
        headers.list = curl_slist_append(headers.list, line.c_str());
    }

    if (!req.hasHeader("Expect"))
        headers.list = curl_slist_append(headers.list, noExpectContinue);

    if (headers.list)
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.list);
}

void watchTransfer(CURL* curl, TransferWatch& watch)
{
    if (!watch.needsWatching())
        return;

    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progressCallback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &watch);
}

struct CurlMulti
{
    CurlMulti(CURL* easyToRun)
        : handle(curl_multi_init())
        , easy(easyToRun)
    {
        if (!handle)
            throw std::runtime_error("Failed to initialise curl");

        detachStalledMultiLookups(handle);
        curl_multi_add_handle(handle, easy);
    }

    ~CurlMulti()
    {
        curl_multi_remove_handle(handle, easy);
        curl_multi_cleanup(handle);
    }

    CURLM* handle = nullptr;
    CURL* easy = nullptr;
};

constexpr auto cancelPollMilliseconds = 25;

CURLcode finishedTransferResult(CURLM* multi)
{
    auto queued = 0;

    while (auto* message = curl_multi_info_read(multi, &queued))
    {
        if (message->msg == CURLMSG_DONE)
            return message->data.result;
    }

    return CURLE_OK;
}

CURLcode performWatched(CURL* easy, const TransferWatch& watch)
{
    if (!watch.needsWatching())
        return curl_easy_perform(easy);

    auto multi = CurlMulti(easy);

    while (true)
    {
        auto running = 0;
        auto rc = curl_multi_perform(multi.handle, &running);

        if (rc != CURLM_OK)
            throw std::runtime_error(curl_multi_strerror(rc));

        if (running == 0)
            return finishedTransferResult(multi.handle);

        if (watch.isCancelled())
            return CURLE_ABORTED_BY_CALLBACK;

        curl_multi_poll(multi.handle, nullptr, 0, cancelPollMilliseconds, nullptr);
    }
}

int responseCode(CURL* curl)
{
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    return (int) status;
}

Response httpRequestInternal(const Request& req)
{
    initCurlOnce();

    auto curl = CurlEasy();
    if (!curl.handle)
        throw std::runtime_error("Failed to initialise curl");

    auto headers = CurlSlist();
    applyCommonOptions(curl.handle, req, headers);

    auto bodyFromFile = std::optional<BodyFromFile>();

    if (!req.bodyFilePath.empty())
        streamBodyFromFile(curl.handle, bodyFromFile.emplace(req.bodyFilePath));

    auto response = Response();
    auto sink = BodyToString {};
    sink.body = &response.content;
    sink.limit.maxBytes = req.maxResponseSize;
    curl_easy_setopt(curl.handle, CURLOPT_WRITEFUNCTION, writeToString);
    curl_easy_setopt(curl.handle, CURLOPT_WRITEDATA, &sink);

    curl_easy_setopt(curl.handle, CURLOPT_HEADERFUNCTION, headerCallback);
    curl_easy_setopt(curl.handle, CURLOPT_HEADERDATA, &response.headers);

    auto watch = TransferWatch(req.progress, req.idleTimeout);
    watch.reportNothing();
    watchTransfer(curl.handle, watch);

    auto rc = performWatched(curl.handle, watch);
    if (rc != CURLE_OK)
        throwTransferError(rc, {sink.tooLarge, watch.wentIdle(), false}, req);

    response.statusCode = responseCode(curl.handle);
    return response;
}

bool isInterimStatus(int statusCode)
{
    constexpr auto firstFinalStatus = 200;
    return statusCode < firstFinalStatus;
}

struct BodyToCallbacks
{
    BodyToCallbacks(CURL* curlToRead,
                    const Request& req,
                    const ResponseStreamCallbacks& callbacksToUse)
        : curl(curlToRead)
        , callbacks(callbacksToUse)
        , followsRedirects(req.followRedirects)
        , isHeadRequest(req.type == "HEAD")
    {
        limit.maxBytes = req.maxResponseSize;
    }

    bool addHeaderLine(std::string_view line)
    {
        if (line.starts_with("HTTP/"))
        {
            head.headers.clear();
            return true;
        }

        if (Strings::trimmedView(line).empty())
            return passOnHeadIfFinal();

        HTTP::addHeaderLine(line, head.headers);
        return true;
    }

    bool passOnHeadIfFinal()
    {
        auto status = responseCode(curl);

        if (isInterimStatus(status))
            return true;

        if (isRedirectStatus(status) && followsRedirects)
            return true;

        if (declaresTooLargeABody())
        {
            tooLarge = true;
            return false;
        }

        passOnHead();
        return true;
    }

    bool declaresTooLargeABody() const
    {
        if (isHeadRequest)
            return false;

        auto declared = findHeaderIgnoringCase(head.headers, "Content-Length");
        return limit.exceeds(parseByteCount(declared).value_or(-1));
    }

    void passOnHead()
    {
        if (hasPassedOnHead)
            return;

        hasPassedOnHead = true;
        head.statusCode = responseCode(curl);
        callbacks.onHead(head);
    }

    bool passOnBodyPiece(std::string_view piece)
    {
        if (!limit.add((int64_t) piece.size()))
        {
            tooLarge = true;
            return false;
        }

        passOnHead();
        callbacks.onBodyPiece(piece);
        return true;
    }

    CURL* curl;
    const ResponseStreamCallbacks& callbacks;
    ResponseHead head;
    ResponseSizeLimit limit;
    bool followsRedirects;
    bool isHeadRequest;
    bool hasPassedOnHead = false;
    bool tooLarge = false;
};

size_t streamHeaderLine(char* buffer, size_t size, size_t nitems, void* userp)
{
    auto total = size * nitems;

    if (!static_cast<BodyToCallbacks*>(userp)->addHeaderLine({buffer, total}))
        return 0;

    return total;
}

size_t streamBodyPiece(void* contents, size_t size, size_t nmemb, void* userp)
{
    auto total = size * nmemb;
    auto piece = std::string_view(static_cast<char*>(contents), total);

    if (!static_cast<BodyToCallbacks*>(userp)->passOnBodyPiece(piece))
        return 0;

    return total;
}

Response streamResponseInternal(const Request& req,
                                const ResponseStreamCallbacks& callbacks)
{
    initCurlOnce();

    auto curl = CurlEasy();
    if (!curl.handle)
        throw std::runtime_error("Failed to initialise curl");

    auto headers = CurlSlist();
    applyCommonOptions(curl.handle, req, headers);

    auto bodyFromFile = std::optional<BodyFromFile>();

    if (!req.bodyFilePath.empty())
        streamBodyFromFile(curl.handle, bodyFromFile.emplace(req.bodyFilePath));

    auto sink = BodyToCallbacks(curl.handle, req, callbacks);
    curl_easy_setopt(curl.handle, CURLOPT_WRITEFUNCTION, streamBodyPiece);
    curl_easy_setopt(curl.handle, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl.handle, CURLOPT_HEADERFUNCTION, streamHeaderLine);
    curl_easy_setopt(curl.handle, CURLOPT_HEADERDATA, &sink);

    auto watch = TransferWatch(req.progress, req.idleTimeout);
    watch.reportNothing();
    watchTransfer(curl.handle, watch);

    auto rc = performWatched(curl.handle, watch);
    if (rc != CURLE_OK)
        throwTransferError(rc, {sink.tooLarge, watch.wentIdle(), false}, req);

    sink.passOnHead();

    auto response = Response();
    response.statusCode = sink.head.statusCode;
    response.headers = sink.head.headers;
    return response;
}

Response downloadFileInternal(const Request& req,
                              const std::string& filePath,
                              std::int64_t resumeFrom)
{
    initCurlOnce();

    auto curl = CurlEasy();
    if (!curl.handle)
        throw std::runtime_error("Failed to initialise curl");

    auto headers = CurlSlist();
    applyCommonOptions(curl.handle, req, headers);

    auto response = Response();
    curl_easy_setopt(curl.handle, CURLOPT_HEADERFUNCTION, headerCallback);
    curl_easy_setopt(curl.handle, CURLOPT_HEADERDATA, &response.headers);

    auto watch = TransferWatch(req.progress, req.idleTimeout);
    watchTransfer(curl.handle, watch);

    if (resumeFrom > 0)
        watch.waitForTheResponse();

    auto sink = BodyToFile {};
    sink.curl = curl.handle;
    sink.headers = &response.headers;
    sink.watch = &watch;
    sink.path = filePath;
    sink.resumeFrom = resumeFrom;
    sink.limit.maxBytes = req.maxResponseSize;
    curl_easy_setopt(curl.handle, CURLOPT_WRITEFUNCTION, writeToFile);
    curl_easy_setopt(curl.handle, CURLOPT_WRITEDATA, &sink);

    auto rc = performWatched(curl.handle, watch);

    if (rc == CURLE_OK && !sink.decide())
        rc = CURLE_WRITE_ERROR;

    sink.close();

    if (rc != CURLE_OK)
        throwTransferError(
            rc, {sink.tooLarge, watch.wentIdle(), sink.openFailed}, req);

    response.statusCode = responseCode(curl.handle);
    return response;
}

} // namespace

Response httpRequest(const Request& req)
{
    auto res = Response();
    try
    {
        return httpRequestInternal(req);
    }
    catch (const std::exception& e)
    {
        res.error = e.what();
        res.statusCode = 0;
    }
    return res;
}

Response streamResponseFrom(const Request& req,
                            const ResponseStreamCallbacks& callbacks)
{
    return streamResponseInternal(req, callbacks);
}

bool streamsResponseBodies()
{
    return true;
}

Response downloadFileFrom(const Request& req,
                          const std::string& filePath,
                          std::int64_t resumeFrom)
{
    auto res = Response();
    try
    {
        res = downloadFileInternal(req, filePath, resumeFrom);
    }
    catch (const std::exception& e)
    {
        res.error = e.what();
        res.statusCode = 0;
    }

    return res;
}

} // namespace eacp::HTTP
