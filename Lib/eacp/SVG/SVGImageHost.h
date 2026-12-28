#pragma once

#include <eacp/UI/Host/ComponentHost.h>

namespace eacp::SVG::Detail
{
// A host to draw one picture of the given size in: the process's kept one, or
// one of its own off the main thread, while the kept one is out, and for a
// large picture. The picture's component must not outlive the lease.
class ImageHostLease
{
public:
    ImageHostLease(int width, int height);
    ~ImageHostLease();

    ImageHostLease(const ImageHostLease&) = delete;
    ImageHostLease& operator=(const ImageHostLease&) = delete;

    UI::ComponentHost& getHost();

    // Without this the host is destroyed with the lease.
    void keepHost();

private:
    const bool canKeep;
    bool keeping = false;
    OwningPointer<UI::ComponentHost> host;
};

// Main thread only. Null while no host is kept, or while it is out on a lease.
UI::ComponentHost* findKeptImageHost();
void releaseKeptImageHost();
} // namespace eacp::SVG::Detail
