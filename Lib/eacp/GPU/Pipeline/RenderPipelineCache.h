#pragma once

namespace eacp::GPU
{
class Device;
struct RenderPipelineDescriptor;

// Only D3D12 keeps one; elsewhere every call does nothing.
namespace RenderPipelineCache
{
struct Stats
{
    int builds = 0;
    int hits = 0;

    // Requests that waited for a build in flight on another thread.
    int waits = 0;

    int entries = 0;
};

bool isSupported();

// On the Device's owning thread, before warm() from another thread.
void follow(Device& device);

// From any thread. Waits for a build already in flight.
bool warm(Device& device, const RenderPipelineDescriptor& descriptor);

Stats stats(Device& device);
} // namespace RenderPipelineCache
} // namespace eacp::GPU
