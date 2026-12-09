#pragma once

#include "RetainedBuffers.h"

#include <type_traits>
#include <utility>

namespace eacp::GPU
{
// RetainedBuffers holding elements of type T: what it keeps and uploads is the
// bytes of each T, so T has to be one whose bytes are all of it.
template <typename T>
class RetainedInstances
{
public:
    static_assert(std::is_trivially_copyable_v<T>);

    explicit RetainedInstances(BufferUsage usageToUse = BufferUsage::Storage)
        : storage(sizeof(T), usageToUse)
    {
    }

    RetainedRun add(const T* elements, int count)
    {
        return storage.add(elements, count);
    }

    RetainedRun add(const T& element) { return add(&element, 1); }

    int write(int offset, const T* elements, int count)
    {
        return storage.write(offset, elements, count);
    }

    int replace(const RetainedRun& run, const T* elements)
    {
        return write(run.offset, elements, run.count);
    }

    void release(const RetainedRun& run) { storage.release(run); }
    void clear() { storage.clear(); }

    // See RetainedBuffers::setBlankOnRelease: `blank` is written over each
    // released element, a value-initialised T unless given.
    void setBlankOnRelease(bool shouldBlank, const T& blank = T {})
    {
        storage.setBlankOnRelease(shouldBlank, &blank);
    }

    bool blanksOnRelease() const { return storage.blanksOnRelease(); }

    int size() const { return storage.size(); }
    const T* data() const { return reinterpret_cast<const T*>(storage.data()); }
    const T& operator[](int index) const { return data()[index]; }
    int countFree() const { return storage.countFree(); }

    const Buffer* sync() { return storage.sync(); }
    int lastUploadCount() const { return storage.lastUploadCount(); }

    template <typename Visit>
    void forEachRunWrittenSince(std::uint64_t since, Visit&& visit) const
    {
        storage.forEachRunWrittenSince(since, std::forward<Visit>(visit));
    }

    std::uint64_t getLatestWrite() const { return storage.getLatestWrite(); }

    static constexpr int framesInFlight = RetainedBuffers::framesInFlight;
    static constexpr int bridgedGap = RetainedBuffers::bridgedGap;

private:
    RetainedBuffers storage;
};
} // namespace eacp::GPU
