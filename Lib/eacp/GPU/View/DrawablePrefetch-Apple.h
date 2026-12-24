#pragma once

#import <QuartzCore/CAMetalLayer.h>

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Utils/Common.h>

#include <memory>

namespace eacp::GPU
{
using OwnedDrawable = ObjC::Ptr<NSObject<CAMetalDrawable>>;

// Asks a layer for its next drawable off the main thread, one at a time, so
// that taking it never waits. Main thread only.
class DrawablePrefetch
{
public:
    DrawablePrefetch();

    // `arrived` runs on a system thread, even after the prefetch is gone.
    void request(CAMetalLayer* layer, const Callback& arrived);

    // Null when none has arrived that suits the layer as it is now.
    OwnedDrawable take(CAMetalLayer* layer);

    void discard();

private:
    struct State;
    std::shared_ptr<State> state;
};
} // namespace eacp::GPU
