#pragma once

#include "../Threads/Mutex.h"

#include <atomic>
#include <optional>

namespace eacp
{
// Built on first use from any thread; only release() destroys it, and the next
// use builds it again.
template <typename T>
class ReleasableShared
{
public:
    // make(std::optional<T>&) emplaces the object, under the lock.
    template <typename Make>
    T& get(Make&& make)
    {
        if (auto* object = current.load(std::memory_order_acquire))
            return *object;

        auto lock = Threads::ScopedLock(mutex);

        if (!storage)
        {
            make(storage);
            current.store(&*storage, std::memory_order_release);
        }

        return *storage;
    }

    T* find() const { return current.load(std::memory_order_acquire); }

    void release()
    {
        auto lock = Threads::ScopedLock(mutex);
        current.store(nullptr, std::memory_order_release);
        storage.reset();
    }

private:
    Threads::Mutex mutex;
    std::optional<T> storage;
    std::atomic<T*> current {nullptr};
};
} // namespace eacp
