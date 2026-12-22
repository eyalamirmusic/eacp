#pragma once

#include <memory>

namespace eacp::GPU
{
class Device;

// Only the web builds pipelines asynchronously; elsewhere every call does
// nothing. On the Device's owning thread.
namespace AsyncPipelines
{
// Distinct pipelines, however many objects share each.
struct Stats
{
    // Asked for so far, in a Scope or out of one.
    int requested = 0;

    int ready = 0;
    int failed = 0;

    int pending() const { return requested - ready - failed; }
};

bool isSupported();

Stats stats(Device& device);

// While one is open, a pipeline the device has not built yet is requested in
// the background, and draws and dispatches that need it are skipped. Open it
// around the rendering alone: whatever else renders meanwhile skips too.
class Scope
{
public:
    explicit Scope(Device& device);
    ~Scope();

    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    std::shared_ptr<int> openScopes;
};
} // namespace AsyncPipelines
} // namespace eacp::GPU
