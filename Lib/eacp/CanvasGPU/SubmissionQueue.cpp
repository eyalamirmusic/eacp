#include "SubmissionQueue.h"

#include <utility>

namespace eacp::CanvasGPU
{
SubmissionQueue::SubmissionQueue(GPU::Device& deviceToUse)
    : device(deviceToUse)
    , generation(device.backendGeneration())
{
}

void SubmissionQueue::makeRoomFor(std::int64_t bytes)
{
    retireCompleted();

    while (!inFlight.empty()
           && bytesInFlight + bytesToSubmit + bytes > mostUploadBytes)
        waitForOldest();

    bytesToSubmit += bytes;
}

void SubmissionQueue::submit(OwningPointer<Submission> submission)
{
    retireCompleted();

    while (inFlight.size() >= mostInFlight)
        waitForOldest();

    submission->uploadBytes = std::exchange(bytesToSubmit, 0);

    if (!submission->commands.isValid())
        return;

    submission->commands.submit();
    ++submissions;
    bytesInFlight += submission->uploadBytes;
    inFlight.add(std::move(submission));
}

void SubmissionQueue::waitForOldest()
{
    if (inFlight.empty())
        return;

    auto& commands = inFlight.front()->commands;

    if (!commands.isComplete())
    {
        noteWait();
        commands.wait();
    }

    retireOldest();
}

void SubmissionQueue::finish()
{
    retireCompleted();

    if (inFlight.empty())
        return;

    inFlight.back()->commands.wait();

    while (!inFlight.empty())
        retireOldest();
}

std::int64_t SubmissionQueue::completed()
{
    retireCompleted();
    return submissions - inFlight.size();
}

void SubmissionQueue::retireOldest()
{
    auto& oldest = *inFlight.front();
    secondsOnGpu += oldest.commands.timings().milliseconds / 1000;
    bytesInFlight -= oldest.uploadBytes;
    inFlight.removeAt(0);
}

void SubmissionQueue::dropThoseOfALostDevice()
{
    auto now = device.backendGeneration();

    if (now == generation)
        return;

    generation = now;
    inFlight.clear();
    bytesInFlight = 0;
}

void SubmissionQueue::retireCompleted()
{
    dropThoseOfALostDevice();

    while (!inFlight.empty() && inFlight.front()->commands.isComplete())
        retireOldest();
}

void GrowingBuffer::reserve(GPU::Device& device, std::int64_t bytes)
{
    if (bytes > capacity)
    {
        buffer = device.makeBuffer(bytes);
        capacity = bytes;
    }
}

RotatingBuffer::RotatingBuffer(GPU::Device& deviceToUse,
                               SubmissionQueue& queueToUse,
                               SpareMemory& memoryToUse,
                               int writesToKeep)
    : device(deviceToUse)
    , queue(queueToUse)
    , spareMemory(memoryToUse)
    , writesKept(writesToKeep)
    , current(deviceToUse)
{
}

void RotatingBuffer::writeBytes(const void* data, std::int64_t bytes)
{
    if (bytes == 0)
        return;

    queue.makeRoomFor(bytes);

    if (mustRotate())
        rotate(bytes);

    current.reserve(device, bytes);
    current.buffer.updateUnordered(data, bytes);
    ++writes;
    submittedBeforeWrite = queue.submitted();
}

const GPU::Buffer* RotatingBuffer::findWrite(std::int64_t write) const
{
    if (write == writes)
        return &current.buffer;

    for (const auto& spare: spares)
        if (spare.write == write)
            return &spare.memory.buffer;

    return nullptr;
}

bool RotatingBuffer::mustRotate()
{
    if (queue.submitted() == submittedBeforeWrite)
        return false;

    return writesKept > 0 || queue.completed() < queue.submitted();
}

void RotatingBuffer::rotate(std::int64_t bytes)
{
    spareMemory.bytes += current.capacity;
    spares.add({std::move(current), writes, queue.submitted()});

    while (true)
    {
        auto free = findFreeSpare(bytes);

        if (free >= 0 && (spareMemory.isFull() || spares.size() > writesKept))
        {
            current = takeSpare(free);
            break;
        }

        if (!spareMemory.isFull())
        {
            current = GrowingBuffer {device};
            break;
        }

        queue.waitForOldest();
    }

    for (auto free = findFreeSpare(0); free >= 0 && spareMemory.isFull();
         free = findFreeSpare(0))
        takeSpare(free);
}

// The oldest that holds `bytes`, or else the oldest; the oldest where writes are
// kept.
int RotatingBuffer::findFreeSpare(std::int64_t bytes)
{
    auto finished = queue.completed();
    auto oldest = -1;

    for (auto i = 0; i < spares.size(); ++i)
    {
        if (spares[i].lastSubmission > finished)
            continue;

        if (writesKept > 0 || spares[i].memory.capacity >= bytes)
            return i;

        if (oldest < 0)
            oldest = i;
    }

    return oldest;
}

GrowingBuffer RotatingBuffer::takeSpare(int index)
{
    auto taken = std::move(spares[index].memory);
    spareMemory.bytes -= taken.capacity;
    spares.removeAt(index);
    return taken;
}
} // namespace eacp::CanvasGPU
