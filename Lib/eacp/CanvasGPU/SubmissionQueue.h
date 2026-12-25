#pragma once

#include <eacp/GPU/GPU.h>

#include <cstdint>

namespace eacp::CanvasGPU
{
// A canvas's command buffers the GPU may still be running, oldest first.
class SubmissionQueue
{
public:
    static constexpr int mostInFlight = 8;
    static constexpr std::int64_t mostUploadBytes = std::int64_t {1} << 26;

    explicit SubmissionQueue(GPU::Device& deviceToUse);

    struct Submission
    {
        explicit Submission(GPU::Device& device)
            : commands(device)
        {
        }

        GPU::CommandBuffer commands;
        std::int64_t uploadBytes = 0;
    };

    // Before a write of `bytes` for the next submission: waits until those and the
    // bytes written for the submissions in flight are at most mostUploadBytes, or
    // none is in flight.
    void makeRoomFor(std::int64_t bytes);

    // Waits while mostInFlight submissions are in flight.
    void submit(OwningPointer<Submission> submission);

    // Waits for the oldest submission in flight.
    void waitForOldest();

    // Waits for every submission, which waits() leaves out.
    void finish();

    // Submissions made so far, and those of them the GPU has finished.
    std::int64_t submitted() const { return submissions; }
    std::int64_t completed();

    // How often the CPU has had to wait for the GPU.
    int waits() const { return waitCount; }
    void noteWait() { ++waitCount; }

    double gpuSeconds() const { return secondsOnGpu; }

private:
    void retireOldest();
    void retireCompleted();
    void dropThoseOfALostDevice();

    GPU::Device& device;
    std::uint64_t generation;
    OwnedVector<Submission> inFlight;
    std::int64_t submissions = 0;
    std::int64_t bytesInFlight = 0;
    std::int64_t bytesToSubmit = 0;
    int waitCount = 0;
    double secondsOnGpu = 0;
};

// A buffer that grows as needed and is otherwise reused.
struct GrowingBuffer
{
    explicit GrowingBuffer(GPU::Device& device)
        : buffer(device.makeBuffer(smallest))
    {
    }

    // A whole uint4, which a kernel may read at index 0.
    static constexpr std::int64_t smallest = 16;

    void reserve(GPU::Device& device, std::int64_t bytes);

    GPU::Buffer buffer;
    std::int64_t capacity = smallest;
};

// Memory the rotating buffers of one canvas hold beyond the buffer each uses.
struct SpareMemory
{
    static constexpr std::int64_t mostBytes = std::int64_t {1} << 26;

    bool isFull() const { return bytes > mostBytes; }

    std::int64_t bytes = 0;
};

// Words the CPU rewrites from submission to submission. A write goes to memory no
// submission in flight reads, waiting for one only where the spare memory is full.
class RotatingBuffer
{
public:
    // The `writesToKeep` writes before the last stay readable while the spare
    // memory is not full.
    RotatingBuffer(GPU::Device& deviceToUse,
                   SubmissionQueue& queueToUse,
                   SpareMemory& memoryToUse,
                   int writesToKeep = 0);

    // Nothing is written, and the words before kept, when there are none.
    template <typename T>
    void write(const Vector<T>& words)
    {
        static_assert(sizeof(T) == 4);
        writeBytes(words.data(), 4 * (std::int64_t) words.getSize());
    }

    void writeBytes(const void* data, std::int64_t bytes);

    const GPU::Buffer& get() const { return current.buffer; }

    // Writes are counted from 1; null once a write's memory is used again.
    std::int64_t lastWrite() const { return writes; }
    const GPU::Buffer* findWrite(std::int64_t write) const;

private:
    struct Spare
    {
        GrowingBuffer memory;
        std::int64_t write = 0;
        std::int64_t lastSubmission = 0;
    };

    bool mustRotate();
    void rotate(std::int64_t bytes);
    int findFreeSpare(std::int64_t bytes);
    GrowingBuffer takeSpare(int index);

    GPU::Device& device;
    SubmissionQueue& queue;
    SpareMemory& spareMemory;
    int writesKept;
    GrowingBuffer current;
    Vector<Spare> spares;
    std::int64_t writes = 0;
    std::int64_t submittedBeforeWrite = 0;
};
} // namespace eacp::CanvasGPU
