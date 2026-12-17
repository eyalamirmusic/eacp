#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Core/Utils/File.h>
#include <eacp/Core/Utils/UniqueHandle-Windows.h>

#include "Http.h"
#include "HttpProtocol.h"

#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <stdexcept>

// WinHTTP (classic Win32) rather than Windows.Web.Http (WinRT): no apartment
// requirement, no cppwinrt include cost, and bodies travel as raw bytes both
// ways — the WinRT backend routed them through UTF-8 *string* content, which
// corrupted binary payloads (e.g. multipart file uploads).
namespace eacp::HTTP
{

namespace
{

[[noreturn]] void throwLastError(const std::string& what)
{
    auto code = GetLastError();

    // WinHTTP error strings live in winhttp.dll's message table, not the
    // system's, so search both.
    wchar_t text[512] {};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_FROM_HMODULE
                       | FORMAT_MESSAGE_IGNORE_INSERTS,
                   GetModuleHandleW(L"winhttp.dll"),
                   code,
                   0,
                   text,
                   static_cast<DWORD>(std::size(text)),
                   nullptr);

    auto message = Strings::trim(Strings::narrow(text));
    if (message.empty())
        message = what + " failed (error " + std::to_string(code) + ")";

    throw std::runtime_error(message);
}

struct Handle
{
    Handle() = default;

    explicit Handle(HINTERNET handleToUse)
        : handle(handleToUse)
    {
    }

    Handle(Handle&& other) noexcept
        : handle(std::exchange(other.handle, nullptr))
    {
    }

    Handle& operator=(Handle&& other) noexcept
    {
        std::swap(handle, other.handle);
        return *this;
    }

    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    ~Handle()
    {
        if (handle)
            WinHttpCloseHandle(handle);
    }

    explicit operator bool() const { return handle != nullptr; }

    HINTERNET handle = nullptr;
};

// One process-wide session, never closed: WinHTTP session handles are
// thread-safe and cheap to share. AUTOMATIC_PROXY honours the system proxy
// configuration (as Windows.Web.Http did); the fallback covers systems
// predating it (Win8.0). The session outlives any setDefaultUserAgent call,
// so each request adds its User-Agent as a header, which overrides the agent
// named here.
HINTERNET session()
{
    static auto handle = []
    {
        auto agent = Strings::widen(eacpUserAgent());

        auto opened = WinHttpOpen(agent.c_str(),
                                  WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS,
                                  0);
        if (!opened)
            opened = WinHttpOpen(agent.c_str(),
                                 WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                 WINHTTP_NO_PROXY_NAME,
                                 WINHTTP_NO_PROXY_BYPASS,
                                 0);
        return opened;
    }();

    return handle;
}

// WinHTTP bounds each phase of a request separately - resolving,
// connecting, sending, receiving - so four full-length phases, or a slow
// drip of small reads, can outlive all of them. The read loops check this
// too, which makes the limit cover the whole request the way the curl and
// NSURLSession backends do.
class RequestTimeout
{
public:
    explicit RequestTimeout(const Request& req)
        : limited(req.timeout.count > 0)
        , deadline(req.timeout)
    {
    }

    void throwIfExpired() const
    {
        if (limited && deadline.expired())
            throw std::runtime_error(timedOutError());
    }

private:
    bool limited = false;
    Time::Deadline deadline;
};

int clampedMilliseconds(Time::MS limit, int fallback)
{
    if (limit.count <= 0)
        return fallback;

    auto maxMilliseconds = std::numeric_limits<int>::max();
    return limit.count > maxMilliseconds ? maxMilliseconds
                                         : static_cast<int>(limit.count);
}

// WinHTTP's own defaults, used for whichever phase the request leaves unset:
// no resolve limit, 60s to connect, 30s to send and 30s for each receive.
constexpr auto defaultResolveTimeout = 0;
constexpr auto defaultConnectTimeout = 60000;
constexpr auto defaultSendTimeout = 30000;
constexpr auto defaultReceiveTimeout = 30000;
constexpr auto noReceiveTimeout = 0;

// The receive timeout bounds each wait for data, which is the idle limit. A
// streamed response with none waits through any silence, as curl's does.
void applyTimeouts(HINTERNET request, const Request& req, bool waitsThroughSilence)
{
    auto connect = connectLimit(req);
    auto idle = idleLimit(req);

    if (connect.count <= 0 && idle.count <= 0 && req.timeout.count <= 0
        && !waitsThroughSilence)
        return;

    auto receiveFallback =
        waitsThroughSilence ? noReceiveTimeout : defaultReceiveTimeout;

    WinHttpSetTimeouts(request,
                       clampedMilliseconds(connect, defaultResolveTimeout),
                       clampedMilliseconds(connect, defaultConnectTimeout),
                       clampedMilliseconds(req.timeout, defaultSendTimeout),
                       clampedMilliseconds(idle, receiveFallback));
}

// Those timeouts are recorded but never interrupt a call already in flight:
// against a server that accepts the connection and then goes quiet,
// WinHttpSendRequest stays blocked until the reply finally arrives, and the
// limit is only reported afterwards - far too late to be the wall-clock bound
// the curl and NSURLSession backends give. Closing the request handle is the
// one thing that does cut a blocked call short, so the handle lives here with
// a thread that closes it at the deadline - the whole request's, or the end
// of a silence longer than the idle limit, whichever comes first; the call
// then fails with ERROR_WINHTTP_OPERATION_CANCELLED and unwinds as a timeout.
// A request with a progress block has its cancel flag checked every few
// milliseconds the same way, so a cancel cuts a stalled call short too.
class TimedRequestHandle
{
    using Clock = std::chrono::steady_clock;

    static constexpr auto cancelPollInterval = std::chrono::milliseconds(25);

public:
    ~TimedRequestHandle()
    {
        stopWatchdog();
        closeOnce();
    }

    // Takes ownership of the handle and starts the clocks. Called before the
    // first blocking call, so the whole exchange sits inside the window.
    void adopt(HINTERNET requestToOwn,
               Time::MS timeout,
               Time::MS idleTimeout,
               const DownloadProgress* progressToWatch)
    {
        handle = requestToOwn;
        progress = progressToWatch;

        if (timeout.count <= 0 && idleTimeout.count <= 0 && progress == nullptr)
            return;

        // The deadline is pinned here rather than inside the watchdog: a
        // contended machine can take a while to schedule the thread, and that
        // delay would otherwise be added to the limit the caller asked for.
        auto now = Clock::now();
        auto due = timeout.count > 0 ? now + std::chrono::milliseconds(timeout.count)
                                     : Clock::time_point::max();

        idleLimit = std::chrono::milliseconds(idleTimeout.count);
        lastActivity = now;
        watchdog.start([this, due] { watch(due); });
    }

    // Data arrived: the silence the idle limit measures starts again.
    void noteActivity()
    {
        auto lock = Threads::ScopedLock(mutex);
        lastActivity = Clock::now();
    }

    HINTERNET get() const { return handle; }

    void throwIfCutShort() const
    {
        if (cancelled.load())
            throw std::runtime_error("Download cancelled");

        if (expired.load())
            throw std::runtime_error(timedOutError());
    }

private:
    Clock::time_point idleDue() const
    {
        if (idleLimit.count() <= 0)
            return Clock::time_point::max();

        return lastActivity + idleLimit;
    }

    Clock::time_point nextCancelCheck() const
    {
        if (progress == nullptr)
            return Clock::time_point::max();

        return Clock::now() + cancelPollInterval;
    }

    bool isCancelled() const
    {
        return progress != nullptr && progress->cancel.load();
    }

    static Threads::SteadyDeadline toSteadyDeadline(Clock::time_point due)
    {
        auto sinceEpoch = due.time_since_epoch();
        return {std::chrono::duration_cast<std::chrono::nanoseconds>(sinceEpoch)
                    .count()};
    }

    bool waitUntilFinished(Threads::ScopedLock& lock, Clock::time_point next)
    {
        auto isFinished = [this] { return finished; };

        if (next == Clock::time_point::max())
        {
            settled.wait(lock, isFinished);
            return true;
        }

        return settled.waitUntil(lock, toSteadyDeadline(next), isFinished);
    }

    void watch(Clock::time_point due)
    {
        auto lock = Threads::ScopedLock(mutex);

        while (true)
        {
            auto next = std::min({due, idleDue(), nextCancelCheck()});

            if (waitUntilFinished(lock, next))
                return;

            if (isCancelled())
            {
                cancelled.store(true);
                break;
            }

            auto now = Clock::now();

            if (now >= due || now >= idleDue())
            {
                expired.store(true);
                break;
            }
        }

        lock.unlock();
        closeOnce();
    }

    void stopWatchdog()
    {
        {
            auto lock = Threads::ScopedLock(mutex);
            finished = true;
        }

        settled.notifyAll();

        watchdog.join();
    }

    // Whichever of the watchdog and the destructor gets here first does the
    // close, so a cancelled handle is never closed twice.
    void closeOnce()
    {
        if (handle && !closed.exchange(true))
            WinHttpCloseHandle(handle);
    }

    HINTERNET handle = nullptr;
    const DownloadProgress* progress = nullptr;
    std::chrono::milliseconds idleLimit {0};
    Clock::time_point lastActivity;
    Threads::Thread watchdog {{.name = "HTTP Watchdog"}};
    Threads::Mutex mutex;
    Threads::ConditionVariable settled;
    std::atomic<bool> expired {false};
    std::atomic<bool> cancelled {false};
    std::atomic<bool> closed {false};
    bool finished = false;
};

struct CrackedUrl
{
    std::wstring host;
    std::wstring pathWithQuery;
    INTERNET_PORT port = 0;
    bool secure = false;
};

CrackedUrl crackUrl(const std::string& url)
{
    auto wide = Strings::widen(url);

    auto parts = URL_COMPONENTS {};
    parts.dwStructSize = sizeof(parts);
    parts.dwSchemeLength = static_cast<DWORD>(-1);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts))
        throwLastError("Parsing the URL");

    auto cracked = CrackedUrl {};
    cracked.host.assign(parts.lpszHostName, parts.dwHostNameLength);
    cracked.pathWithQuery.assign(parts.lpszUrlPath, parts.dwUrlPathLength);

    if (parts.lpszExtraInfo && parts.dwExtraInfoLength > 0)
        cracked.pathWithQuery.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

    if (cracked.pathWithQuery.empty())
        cracked.pathWithQuery = L"/";

    cracked.port = parts.nPort;
    cracked.secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    return cracked;
}

bool limitsRedirects(const Request& req)
{
    return req.followRedirects && req.maxRedirects >= 0;
}

void setRedirectPolicy(HINTERNET request, DWORD policy)
{
    WinHttpSetOption(
        request, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
}

// A limit of zero follows nothing, so the first redirect comes back as the
// response and throwIfRedirectLimitHit turns it into the error.
void applyRedirectPolicy(HINTERNET request, const Request& req)
{
    if (!req.followRedirects || req.maxRedirects == 0)
    {
        setRedirectPolicy(request, WINHTTP_OPTION_REDIRECT_POLICY_NEVER);
        return;
    }

    if (req.maxRedirects < 0)
        return;

    auto limit = static_cast<DWORD>(req.maxRedirects);
    WinHttpSetOption(
        request, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &limit, sizeof(limit));
}

// WinHTTP reports every redirect it follows through the status callback, which
// runs on the calling thread for a synchronous handle. The count tells a
// redirect left unfollowed because the limit was reached from one the
// redirect policy refused - an https to http downgrade, say - which comes
// back as the response, as on the other backends.
void CALLBACK
    countRedirect(HINTERNET, DWORD_PTR context, DWORD status, LPVOID, DWORD)
{
    if (status == WINHTTP_CALLBACK_STATUS_REDIRECT && context != 0)
        ++*reinterpret_cast<std::atomic<int>*>(context);
}

void countRedirects(HINTERNET request, std::atomic<int>& followed)
{
    auto context = reinterpret_cast<DWORD_PTR>(&followed);
    WinHttpSetOption(
        request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context));
    WinHttpSetStatusCallback(
        request, countRedirect, WINHTTP_CALLBACK_FLAG_REDIRECT, 0);
}

bool reachedRedirectLimit(const Request& req, const std::atomic<int>& followed)
{
    return limitsRedirects(req) && followed.load() >= req.maxRedirects;
}

[[noreturn]] void throwReceiveError(const Request& req,
                                    const std::atomic<int>& followed)
{
    auto error = GetLastError();

    if (error == ERROR_WINHTTP_REDIRECT_FAILED
        && reachedRedirectLimit(req, followed))
        throw std::runtime_error(tooManyRedirectsError(req.maxRedirects));

    SetLastError(error);
    throwLastError("Receiving the response");
}

bool hasLocationHeader(HINTERNET request)
{
    auto size = DWORD {0};
    WinHttpQueryHeaders(request,
                        WINHTTP_QUERY_LOCATION,
                        WINHTTP_HEADER_NAME_BY_INDEX,
                        WINHTTP_NO_OUTPUT_BUFFER,
                        &size,
                        WINHTTP_NO_HEADER_INDEX);
    return GetLastError() == ERROR_INSUFFICIENT_BUFFER && size > 0;
}

int queryStatusCode(HINTERNET request);

// WinHTTP stops following once the limit is reached and hands back the
// redirect it did not follow, so a final answer that is still a redirect,
// after as many redirects as the limit allows, is the limit being hit.
void throwIfRedirectLimitHit(HINTERNET request,
                             const Request& req,
                             const std::atomic<int>& followed)
{
    if (!reachedRedirectLimit(req, followed))
        return;

    if (isRedirectStatus(queryStatusCode(request)) && hasLocationHeader(request))
        throw std::runtime_error(tooManyRedirectsError(req.maxRedirects));
}

// The request is declared last so it is destroyed first: the watchdog gets
// joined and the request closed before the connection it hangs off, and
// before the count its status callback writes to.
struct OpenedRequest
{
    std::atomic<int> redirectsFollowed {0};
    Handle connection;
    TimedRequestHandle request;
    bool waitsThroughSilence = false;
};

// Under an idle limit a body larger than one slice goes out a slice at a time
// rather than inside WinHttpSendRequest, so each slice counts as activity and
// an upload that takes longer than the idle limit, while still moving, is not
// cut short. Anything else is sent in the one call, as before.
constexpr auto uploadSliceSize = std::size_t {64 * 1024};

bool sendsBodyInSlices(const Request& req)
{
    if (!req.bodyFilePath.empty())
        return true;

    return req.idleTimeout.count > 0 && req.body.size() > uploadSliceSize;
}

// WinHttpSendRequest takes the total length as a DWORD.
DWORD getBodyFileSize(const Request& req)
{
    auto file = File(FilePath(req.bodyFilePath));

    if (!file.isRegularFile())
        throw std::runtime_error("Cannot read the body file " + req.bodyFilePath);

    auto size = file.size();

    if (size > std::numeric_limits<DWORD>::max())
        throw std::runtime_error("Body files of 4 GiB or more are not supported");

    return static_cast<DWORD>(size);
}

void writeBodyFromFile(const Request& req, TimedRequestHandle& request)
{
    auto file = File(FilePath(req.bodyFilePath));
    auto slice = std::vector<std::uint8_t>(uploadSliceSize);
    auto offset = std::uint64_t {0};

    while (true)
    {
        auto readCount = file.read(offset, Span<std::uint8_t>(slice));

        if (readCount <= 0)
            return;

        auto written = DWORD {0};

        if (!WinHttpWriteData(request.get(),
                              slice.data(),
                              static_cast<DWORD>(readCount),
                              &written))
        {
            request.throwIfCutShort();
            throwLastError("Sending the request");
        }

        offset += written;
        request.noteActivity();
    }
}

void writeBody(const Request& req, TimedRequestHandle& request)
{
    auto offset = std::size_t {0};

    while (offset < req.body.size())
    {
        auto slice = std::min(uploadSliceSize, req.body.size() - offset);
        auto written = DWORD {0};

        if (!WinHttpWriteData(request.get(),
                              req.body.data() + offset,
                              static_cast<DWORD>(slice),
                              &written))
        {
            request.throwIfCutShort();
            throwLastError("Sending the request");
        }

        offset += written;
        request.noteActivity();
    }
}

void sendRequest(const Request& req, OpenedRequest& opened)
{
    if (req.url.empty())
        throw std::invalid_argument("URL cannot be empty");

    if (!session())
        throwLastError("Opening the WinHTTP session");

    auto cracked = crackUrl(req.url);

    opened.connection =
        Handle(WinHttpConnect(session(), cracked.host.c_str(), cracked.port, 0));

    if (!opened.connection)
        throwLastError("Connecting");

    auto* request = WinHttpOpenRequest(opened.connection.handle,
                                       Strings::widen(req.type).c_str(),
                                       cracked.pathWithQuery.c_str(),
                                       nullptr,
                                       WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       cracked.secure ? WINHTTP_FLAG_SECURE : 0);

    if (!request)
        throwLastError("Opening the request");

    applyTimeouts(request, req, opened.waitsThroughSilence);
    opened.request.adopt(request, req.timeout, req.idleTimeout, req.progress);

    // Responses arrive decompressed, matching NSURLSession and the previous
    // backend. Best-effort: unsupported systems just skip Accept-Encoding.
    // Not for a request that names its own Accept-Encoding - a ranged one asks
    // for the identity encoding, its byte offsets being the representation's
    // own - since WinHTTP would replace the caller's header with its own.
    if (!req.hasHeader("Accept-Encoding"))
    {
        auto decompression = DWORD {WINHTTP_DECOMPRESSION_FLAG_ALL};
        WinHttpSetOption(opened.request.get(),
                         WINHTTP_OPTION_DECOMPRESSION,
                         &decompression,
                         sizeof(decompression));
    }

    applyRedirectPolicy(opened.request.get(), req);
    countRedirects(opened.request.get(), opened.redirectsFollowed);

    auto headerLines = std::string();

    if (auto agent = userAgentToAdd(req); !agent.empty())
        headerLines.append("User-Agent: " + agent + "\r\n");

    for (const auto& [key, value]: req.headers)
    {
        headerLines.append(key);
        headerLines.append(": ");
        headerLines.append(value);
        headerLines.append("\r\n");
    }

    auto headerBlock = Strings::widen(headerLines);

    if (!headerBlock.empty())
        WinHttpAddRequestHeaders(opened.request.get(),
                                 headerBlock.c_str(),
                                 static_cast<DWORD>(headerBlock.size()),
                                 WINHTTP_ADDREQ_FLAG_ADD);

    auto bodySize = req.bodyFilePath.empty() ? static_cast<DWORD>(req.body.size())
                                             : getBodyFileSize(req);
    auto sliced = sendsBodyInSlices(req);
    auto* bodyData = sliced || req.body.empty() ? WINHTTP_NO_REQUEST_DATA
                                                : const_cast<char*>(req.body.data());

    if (!WinHttpSendRequest(opened.request.get(),
                            WINHTTP_NO_ADDITIONAL_HEADERS,
                            0,
                            bodyData,
                            sliced ? 0 : bodySize,
                            bodySize,
                            0))
    {
        opened.request.throwIfCutShort();
        throwLastError("Sending the request");
    }

    opened.request.noteActivity();

    if (!req.bodyFilePath.empty())
        writeBodyFromFile(req, opened.request);
    else if (sliced)
        writeBody(req, opened.request);

    if (!WinHttpReceiveResponse(opened.request.get(), nullptr))
    {
        opened.request.throwIfCutShort();
        throwReceiveError(req, opened.redirectsFollowed);
    }

    opened.request.noteActivity();
    throwIfRedirectLimitHit(opened.request.get(), req, opened.redirectsFollowed);
}

int queryStatusCode(HINTERNET request)
{
    auto status = DWORD {0};
    auto size = DWORD {sizeof(status)};
    WinHttpQueryHeaders(request,
                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX,
                        &status,
                        &size,
                        WINHTTP_NO_HEADER_INDEX);
    return static_cast<int>(status);
}

// Same line handling as the curl backend: one entry per "Key: Value" line,
// keys kept verbatim, values trimmed. The status line has no colon and skips
// itself.
void copyResponseHeaders(HINTERNET request, Response& response)
{
    auto size = DWORD {0};
    WinHttpQueryHeaders(request,
                        WINHTTP_QUERY_RAW_HEADERS_CRLF,
                        WINHTTP_HEADER_NAME_BY_INDEX,
                        WINHTTP_NO_OUTPUT_BUFFER,
                        &size,
                        WINHTTP_NO_HEADER_INDEX);

    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0)
        return;

    auto raw = std::wstring(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(request,
                             WINHTTP_QUERY_RAW_HEADERS_CRLF,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             raw.data(),
                             &size,
                             WINHTTP_NO_HEADER_INDEX))
        return;

    Strings::forEachLine(Strings::narrow(raw),
                         [&](std::string_view line)
                         { addHeaderLine(line, response.headers); });
}

std::int64_t queryContentLength(HINTERNET request)
{
    wchar_t text[32] {};
    auto size = DWORD {sizeof(text)};

    if (!WinHttpQueryHeaders(request,
                             WINHTTP_QUERY_CONTENT_LENGTH,
                             WINHTTP_HEADER_NAME_BY_INDEX,
                             text,
                             &size,
                             WINHTTP_NO_HEADER_INDEX))
        return -1;

    return parseByteCount(Strings::narrow(text)).value_or(-1);
}

void throwIfTooLarge(ResponseSizeLimit& limit, std::int64_t more)
{
    if (!limit.add(more))
        throw std::runtime_error(responseTooLargeError(limit.maxBytes));
}

void throwIfDeclaredTooLarge(HINTERNET request,
                             const Request& req,
                             const ResponseSizeLimit& limit)
{
    if (req.type == "HEAD")
        return;

    if (limit.exceeds(queryContentLength(request)))
        throw std::runtime_error(responseTooLargeError(limit.maxBytes));
}

// Hands each read to onPiece as it arrives: a stream's pieces, or the parts
// of a body kept whole.
void readBodyPieces(TimedRequestHandle& request,
                    const RequestTimeout& timeout,
                    ResponseSizeLimit& limit,
                    const std::function<void(std::string_view)>& onPiece)
{
    auto piece = std::string();

    while (true)
    {
        timeout.throwIfExpired();

        auto available = DWORD {0};
        if (!WinHttpQueryDataAvailable(request.get(), &available))
        {
            request.throwIfCutShort();
            throwLastError("Reading the response");
        }

        if (available == 0)
            return;

        request.noteActivity();
        throwIfTooLarge(limit, available);

        piece.resize(available);

        auto read = DWORD {0};
        if (!WinHttpReadData(request.get(), piece.data(), available, &read))
        {
            request.throwIfCutShort();
            throwLastError("Reading the response");
        }

        if (read == 0)
            return;

        onPiece(std::string_view(piece.data(), read));
    }
}

std::string readBodyToString(TimedRequestHandle& request,
                             const RequestTimeout& timeout,
                             ResponseSizeLimit& limit)
{
    auto body = std::string();
    auto append = [&body](std::string_view piece) { body.append(piece); };
    readBodyPieces(request, timeout, limit, append);
    return body;
}

Windows::UniqueHandle openDestinationFile(const std::string& filePath,
                                          DownloadWrite write)
{
    auto appending = write == DownloadWrite::Append;
    auto handle = Windows::UniqueHandle {
        CreateFileW(Strings::widen(filePath).c_str(),
                    appending ? FILE_APPEND_DATA : GENERIC_WRITE,
                    0,
                    nullptr,
                    appending ? OPEN_ALWAYS : CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr)};

    if (!handle)
        throw std::runtime_error("Failed to create file: " + filePath);

    return handle;
}

void streamBodyToFile(TimedRequestHandle& request,
                      HANDLE file,
                      const Request& req,
                      const std::string& filePath,
                      std::int64_t alreadyOnDisk,
                      const RequestTimeout& timeout,
                      ResponseSizeLimit& limit)
{
    auto buffer = std::string(64 * 1024, '\0');
    auto received = std::int64_t {0};

    while (true)
    {
        timeout.throwIfExpired();

        if (req.progress && req.progress->cancel.load())
            throw std::runtime_error("Download cancelled");

        auto available = DWORD {0};
        if (!WinHttpQueryDataAvailable(request.get(), &available))
        {
            request.throwIfCutShort();
            throwLastError("Reading the response");
        }

        if (available == 0)
            return;

        request.noteActivity();

        auto toRead = std::min(available, static_cast<DWORD>(buffer.size()));
        auto read = DWORD {0};
        if (!WinHttpReadData(request.get(), buffer.data(), toRead, &read))
        {
            request.throwIfCutShort();
            throwLastError("Reading the response");
        }

        if (read == 0)
            return;

        throwIfTooLarge(limit, read);

        auto written = DWORD {0};
        if (!WriteFile(file, buffer.data(), read, &written, nullptr))
            throw std::runtime_error("Failed to write file: " + filePath);

        received += read;
        if (req.progress)
            req.progress->bytesReceived.store(alreadyOnDisk + received);
    }
}

void reportExpectedSize(const Request& req,
                        std::int64_t contentLength,
                        std::int64_t alreadyOnDisk)
{
    if (req.progress == nullptr)
        return;

    req.progress->totalBytes.store(contentLength >= 0 ? alreadyOnDisk + contentLength
                                                      : -1);
}

Response httpRequestInternal(const Request& req)
{
    auto timeout = RequestTimeout(req);

    auto opened = OpenedRequest {};
    sendRequest(req, opened);

    auto response = Response();
    response.statusCode = queryStatusCode(opened.request.get());
    copyResponseHeaders(opened.request.get(), response);

    auto limit = ResponseSizeLimit {};
    limit.maxBytes = req.maxResponseSize;
    throwIfDeclaredTooLarge(opened.request.get(), req, limit);

    response.content = readBodyToString(opened.request, timeout, limit);
    return response;
}

Response streamResponseInternal(const Request& req,
                                const ResponseStreamCallbacks& callbacks)
{
    auto timeout = RequestTimeout(req);

    auto opened = OpenedRequest {};
    opened.waitsThroughSilence = true;
    sendRequest(req, opened);

    auto response = Response();
    response.statusCode = queryStatusCode(opened.request.get());
    copyResponseHeaders(opened.request.get(), response);

    auto limit = ResponseSizeLimit {};
    limit.maxBytes = req.maxResponseSize;
    throwIfDeclaredTooLarge(opened.request.get(), req, limit);

    callbacks.onHead(ResponseHead {.statusCode = response.statusCode,
                                   .headers = response.headers});
    readBodyPieces(opened.request, timeout, limit, callbacks.onBodyPiece);
    return response;
}

Response downloadFileInternal(const Request& req,
                              const std::string& filePath,
                              std::int64_t resumeFrom)
{
    auto timeout = RequestTimeout(req);

    auto opened = OpenedRequest {};
    sendRequest(req, opened);

    auto response = Response();
    response.statusCode = queryStatusCode(opened.request.get());
    copyResponseHeaders(opened.request.get(), response);

    auto write = downloadWriteFor(response.statusCode, response.headers, resumeFrom);

    if (write == DownloadWrite::Keep)
        return response;

    auto alreadyOnDisk = write == DownloadWrite::Append ? resumeFrom : 0;

    auto limit = ResponseSizeLimit {};
    limit.maxBytes = req.maxResponseSize;
    throwIfDeclaredTooLarge(opened.request.get(), req, limit);

    reportExpectedSize(req, queryContentLength(opened.request.get()), alreadyOnDisk);

    const auto file = openDestinationFile(filePath, write);

    streamBodyToFile(
        opened.request, file.get(), req, filePath, alreadyOnDisk, timeout, limit);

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
