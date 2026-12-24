#import <Metal/Metal.h>

#include "DrawablePrefetch-Apple.h"

#include <eacp/Core/Threads/Mutex.h>

#include <utility>

namespace eacp::GPU
{
struct DrawablePrefetch::State
{
    bool beginFetch()
    {
        auto lock = Threads::ScopedLock {mutex};
        const auto isNeeded = !fetching && ready.get() == nil;
        fetching = fetching || isNeeded;
        return isNeeded;
    }

    void endFetch(id<CAMetalDrawable> drawable)
    {
        auto lock = Threads::ScopedLock {mutex};
        ready.reset((NSObject<CAMetalDrawable>*) drawable);
        fetching = false;
    }

    OwnedDrawable takeReady()
    {
        auto lock = Threads::ScopedLock {mutex};
        return std::exchange(ready, OwnedDrawable {});
    }

    Threads::Mutex mutex;
    OwnedDrawable ready;
    bool fetching = false;
};

namespace
{
bool suitsLayer(id<CAMetalDrawable> drawable, CAMetalLayer* layer)
{
    auto texture = drawable.texture;
    const auto size = layer.drawableSize;

    return texture.width == (NSUInteger) size.width
           && texture.height == (NSUInteger) size.height
           && texture.framebufferOnly == layer.framebufferOnly;
}
} // namespace

DrawablePrefetch::DrawablePrefetch()
    : state(std::make_shared<State>())
{
}

void DrawablePrefetch::request(CAMetalLayer* layer, const Callback& arrived)
{
    if (!state->beginFetch())
        return;

    auto fetchState = state;
    auto notify = arrived;

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
      @autoreleasepool
      {
          fetchState->endFetch([layer nextDrawable]);
      }

      notify();
    });
}

OwnedDrawable DrawablePrefetch::take(CAMetalLayer* layer)
{
    auto drawable = state->takeReady();

    if (drawable.get() == nil
        || !suitsLayer((id<CAMetalDrawable>) drawable.get(), layer))
        return {};

    return drawable;
}

void DrawablePrefetch::discard()
{
    state->takeReady();
}
} // namespace eacp::GPU
