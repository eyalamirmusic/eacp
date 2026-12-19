#pragma once

#include "ShaderLibrary.h"

#include <functional>
#include <memory>

namespace eacp::GPU
{
class Device;

// One per Device, destroyed with it. Libraries are released only on the
// Device's owning thread, through acquire(), or with the cache.
class ShaderLibraryCache
{
public:
    using LibraryPointer = std::shared_ptr<const ShaderLibrary>;

    struct Stats
    {
        // Failed and precompiled ones included.
        int compiles = 0;
        int hits = 0;

        // Also counted in hits when what was waited for is usable.
        int waits = 0;
        int entries = 0;
    };

    struct Warmed
    {
        bool valid = false;
        bool precompiled = false;

        // False when the library was already there or in flight elsewhere.
        bool compiledNow = false;

        CompilationInfo compilation;
    };

    ShaderLibraryCache();
    ~ShaderLibraryCache();

    ShaderLibraryCache(const ShaderLibraryCache&) = delete;
    ShaderLibraryCache& operator=(const ShaderLibraryCache&) = delete;

    static ShaderLibraryCache& of(Device& device);

    // On the Device's owning thread. Waits for a compile in flight elsewhere;
    // recompiles a failed library or one from an older backend generation.
    LibraryPointer acquire(Device& device, const ShaderSource& source);

    // From any thread. `whileInFlight` runs after the entry is claimed and
    // before the compile, with nothing locked.
    Warmed warm(
        Device& device,
        const ShaderSource& source,
        const std::function<void()>& whileInFlight = [] {});

    // On the Device's owning thread, before any warm(); otherwise acquire()
    // drops what warm() compiled.
    void followBackendGeneration(Device& device);

    // Null unless finished and valid. Never call off the owning thread on
    // Vulkan: the caller may release the last reference.
    LibraryPointer find(const ShaderSource& source) const;

    // Failed libraries included.
    bool contains(const ShaderSource& source) const;

    bool isInFlight(const ShaderSource& source) const;

    Stats stats() const;

private:
    struct State;
    Pimpl<State> state;
};
} // namespace eacp::GPU
