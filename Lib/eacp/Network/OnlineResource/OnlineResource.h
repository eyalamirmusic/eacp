#pragma once

#include "../Common.h"

#include <eacp/Core/Threads/Async.h>
#include <eacp/Core/Utils/FilePath.h>

namespace eacp
{
// A file fetched once and kept on disk; see Docs/Architecture.md. Destroying
// it cancels a transfer in flight and abandons its Async.
class OnlineResource
{
public:
    struct Info
    {
        // For messages; the file name when empty.
        std::string name {};
        std::string url {};

        // Empty takes the URL's last path segment. Ends in .zip to unpack.
        std::string fileName {};

        // Bumping it forces a download regardless of what the server says.
        std::string version {};

        // Zero leaves the platform's own limit in place.
        Time::MS timeout {0};
    };

    enum class Freshness
    {
        // One conditional GET when the server sent an ETag or Last-Modified.
        check,
        trust
    };

    struct Result
    {
        const FilePath* operator->() const;
        const FilePath& operator*() const;

        bool ok = false;
        bool cancelled = false;

        // False when the local copy was kept. Only meaningful when ok.
        bool downloaded = false;

        // Empty unless !ok && !cancelled.
        std::string error;

        // The file, or the unpacked directory for a zip. Valid when ok.
        FilePath path;
    };

    struct Progress
    {
        enum class Stage
        {
            idle,
            downloading,
            extracting,
            done
        };

        Stage stage = Stage::idle;
        std::int64_t bytesReceived = 0;

        // -1 when the server declared nothing.
        std::int64_t totalBytes = -1;

        // 0..1, -1 while the total is unknown.
        float fraction = -1.0f;
    };

    static FilePath defaultDirectory();

    // Both callbacks run on the main thread: onProgress every
    // progressInterval and once at the end, onFinished exactly once.
    struct Options
    {
        Info info {};

        FilePath directory = defaultDirectory();
        Freshness freshness = Freshness::check;

        std::function<void(const Progress&)> onProgress = [](const Progress&) {};
        std::function<void(const Result&)> onFinished = [](const Result&) {};
        Time::MS progressInterval {100};
    };

    // Resolves on the main thread.
    static Threads::Async<Result> fetchAsync(Options options);

    // Main thread only, not from inside an event-loop callback. Throws
    // std::runtime_error when the resource could not be had.
    static Result fetch(Options options);

    explicit OnlineResource(Info info,
                            FilePath directory = defaultDirectory(),
                            Freshness freshness = Freshness::check);
    ~OnlineResource();

    OnlineResource(const OnlineResource&) = delete;
    OnlineResource& operator=(const OnlineResource&) = delete;

    const Info& info() const;
    const FilePath& directory() const;

    FilePath path() const;

    // Checks the disk only; start() may still ask the server.
    bool isAvailable() const;

    // Resolves on the main thread, once, unless this is destroyed first.
    // A second start() while running resolves !ok.
    Threads::Async<Result> start();

    // Still resolves, with cancelled set, at the next byte or Info::timeout.
    void cancel();

    bool isRunning() const;

    // Any thread.
    Progress progress() const;

    // Deletes the local copy and its sidecar. Not while running.
    bool remove();

private:
    struct Job;

    Info resource;
    FilePath folder;
    Freshness freshness;
    std::shared_ptr<Job> job;
};
} // namespace eacp
