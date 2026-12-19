#pragma once

#include "OnlineResource.h"

#include <eacp/Core/Threads/Mutex.h>

#include <functional>
#include <optional>

namespace eacp
{
// Mutate on the main thread; entries() and find() from any thread. Listeners
// run on the main thread once per loop turn after a change, not on progress.
class OnlineResources
{
public:
    // Independent of Entry::available: a failed fetch keeps the old copy.
    enum class Status
    {
        idle,
        fetching,
        fetched,
        failed,
        cancelled
    };

    struct Entry
    {
        OnlineResource::Info info;
        FilePath directory;
        FilePath path;

        bool available = false;

        // Bytes, summed over an unpacked folder. Zero while not available.
        std::int64_t sizeOnDisk = 0;

        Status status = Status::idle;

        // Live while fetching; the last seen values afterwards.
        OnlineResource::Progress progress;

        // Empty unless status is failed.
        std::string error;

        bool isFetching() const;
    };

    OnlineResources();

    static OnlineResources& get();

    // FilePath::appSupportDirectory() / "Resources" until set. Moves no
    // entries already listed.
    void setDirectory(FilePath newDirectory);
    FilePath getDirectory() const;

    // Lists a resource without fetching it. Idempotent.
    void declare(OnlineResource::Info info);

    // Resolves at once, not ok, for a path never declared or fetched.
    Threads::Async<OnlineResource::Result> fetch(const FilePath& path);

    void cancel(const FilePath& path);

    // Deletes the copy on disk and keeps the entry. Refused while fetching.
    bool remove(const FilePath& path);

    // Drops the entry; nothing on disk changes.
    void forget(const FilePath& path);

    // Deletes the directory. Refused while anything under it is fetching.
    bool clear();

    bool isAnythingFetching() const;

    Vector<Entry> entries() const;
    std::optional<Entry> find(const FilePath& path) const;

    using ListenerId = int;
    ListenerId addListener(std::function<void()> listener);
    void removeListener(ListenerId id);

private:
    friend class OnlineResource;

    struct Record
    {
        Entry entry;
        std::function<OnlineResource::Progress()> liveProgress;
        std::function<void()> cancelLive;
        OwningPointer<OnlineResource> ownedResource;
    };

    struct Listener
    {
        ListenerId id = 0;
        std::function<void()> callback;
    };

    Record& recordFor(const OnlineResource& resource);
    Record* findRecord(const FilePath& path);
    void refreshFromDisk(Record& record);
    void notify();
    void deliverNotification();

    void reportStarted(const OnlineResource& resource,
                       std::function<OnlineResource::Progress()> liveProgress,
                       std::function<void()> cancelLive);
    void reportFinished(const FilePath& path, const OnlineResource::Result& result);
    void reportRemoved(const FilePath& path);

    mutable Threads::Mutex mutex;
    FilePath directory;
    Vector<Record> records;
    Vector<Listener> listeners;
    ListenerId nextListenerId = 1;
    bool notificationPending = false;
};
} // namespace eacp
