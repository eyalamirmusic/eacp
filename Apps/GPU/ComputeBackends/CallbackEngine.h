#pragma once

#include "Agreement.h"
#include "PreciseSleeper.h"

#include <eacp/Core/Threads/BlockRing.h>
#include <eacp/Core/Threads/Thread.h>

#include <atomic>
#include <cstring>
#include <optional>

namespace ComputeBackendsDemo
{
struct Selection
{
    KernelKind kernel = KernelKind::Saturation;
    BackendChoice backend;
    BlockFormat format;
    std::uint32_t cost = 8;
};

// What became of a selection.
struct SessionReport
{
    std::uint32_t session = 0;
    bool isRunning = false;
    bool isCallbackRealtime = false;
    int latencyBlocks = 0;
    Time::Nanoseconds period;
    std::string path {};
    std::string plan = "-";
    Agreement agreement;
};

// One callback. Times are from its start.
struct BlockRecord
{
    std::uint32_t session = 0;
    std::uint32_t cost = 0;
    BackendKind backend {};
    double periodMs = 0.0;

    // Of the session so far.
    std::uint64_t missedDeadlines = 0;
    std::uint64_t missedBlocks = 0;

    double callbackMs = 0.0;

    // From when the callback was due to when its thread woke.
    double wakeLatenessMs = 0.0;

    // When the block's own result was finished. Unset when it failed or was not
    // there by the next callback.
    bool isReadySeen = false;
    double readyMs = 0.0;
};

struct CallbackEngineOptions
{
    // One such engine at a time.
    bool watchesAllocations = false;
};

// Calls a backend once a period from a realtime thread, as an audio device
// would, and switches backends without stopping it.
class CallbackEngine
{
public:
    explicit CallbackEngine(const CallbackEngineOptions& optionsToUse = {});
    ~CallbackEngine();

    CallbackEngine(const CallbackEngine&) = delete;
    CallbackEngine& operator=(const CallbackEngine&) = delete;

    // One preparing thread, which this blocks until the callback has taken the
    // new session; the old one is destroyed on it.
    SessionReport apply(const Selection& selection);

    // Any thread; from the next callback on.
    void setCost(std::uint32_t newCost);

    // Any thread. Allocations and frees on the callback thread so far, in and
    // between callbacks; zero unless it watchesAllocations.
    std::uint64_t callbackHeapCalls() const;

    // One reading thread.
    template <typename Visit>
    void readRecords(Visit&& visit)
    {
        for (auto bytes = records.nextReadable(); !bytes.empty();
             bytes = records.nextReadable())
        {
            auto record = BlockRecord {};
            std::memcpy(&record, bytes.data(), sizeof(record));
            records.commitRead();
            visit(record);
        }
    }

private:
    struct Session
    {
        std::uint32_t id = 0;
        BackendKind backendKind {};
        BlockFormat format;
        OwningPointer<Backend> backend;
        Vector<float> input;
        Vector<float> output;
        std::uint64_t missedDeadlines = 0;
    };

    void publish(OwningPointer<Session> next);
    void start(const BlockFormat& format);
    void stop();

    // A block whose result the next callback is given.
    struct AwaitedBlock
    {
        BlockRecord record;
        Time::Instant began;
    };

    void runCallbacks();
    void takeIncoming();

    // Whether the backend gave the result that was due.
    bool runBlock(BlockRecord& record);
    void pushAwaited(std::optional<Time::Instant> finished);
    void push(const BlockRecord& record);

    CallbackEngineOptions options;
    Threads::BlockRing records;
    std::atomic<std::uint64_t> heapCalls {0};
    std::atomic<std::uint32_t> cost {1};
    std::atomic<Session*> incoming {nullptr};
    std::atomic<bool> stopping {false};

    // The callback thread's while it runs.
    Session* current = nullptr;
    std::optional<AwaitedBlock> awaited;
    PreciseSleeper sleeper;

    // The preparing thread's.
    OwningPointer<Session> live;
    std::uint32_t lastSession = 0;
    Threads::Thread thread;
};
} // namespace ComputeBackendsDemo
