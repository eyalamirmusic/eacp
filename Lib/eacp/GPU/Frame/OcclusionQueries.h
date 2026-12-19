#pragma once

#include <eacp/Core/Utils/Pimpl.h>

#include <cstdint>
#include <span>

namespace eacp::GPU
{
class Device;

enum class OcclusionMode
{
    // Exact only where Device::supportsOcclusionSampleCounts().
    SampleCount,

    // Zero or non-zero; the non-zero value is not a count.
    AnySamples
};

// Results are readable once the GPU has finished the frame that wrote them.
// Usage: GPU/README.md, "Occlusion queries".
class OcclusionQueries
{
public:
    OcclusionQueries(Device& device, int count);
    ~OcclusionQueries();

    OcclusionQueries(const OcclusionQueries&) = delete;
    OcclusionQueries& operator=(const OcclusionQueries&) = delete;

    bool isValid() const;
    int size() const;

    // Never blocks.
    bool isComplete() const;

    // Blocks until the last submitted frame that wrote the set has finished.
    void read(std::span<std::uint64_t> results, int first = 0) const;

    // Blocks as read() does.
    std::uint64_t result(int index) const;

    void* nativeResults() const;
    void* nativeQueries() const;

    void notePass(void* nativeRecording);

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
