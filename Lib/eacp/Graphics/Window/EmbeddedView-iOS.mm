#include "EmbeddedView.h"
#include "../Primitives/GraphicUtils.h"

#include <eacp/Core/ObjC/ObjC.h>

#import <UIKit/UIKit.h>

namespace eacp::Graphics
{

struct EmbeddedView::Native
{
    Native(void* hostParentHandle, const Rect& initialBounds)
    {
        container = [[UIView alloc] initWithFrame:toCGRect(initialBounds)];
        container.get().opaque = NO;
        container.get().backgroundColor = UIColor.clearColor;
        container.get().autoresizingMask =
            UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;

        [(__bridge UIView*) hostParentHandle addSubview:container.get()];
    }

    ~Native() { [container.get() removeFromSuperview]; }

    void setContentView(void* contentViewHandle)
    {
        auto* v = (__bridge UIView*) contentViewHandle;
        v.frame = container.get().bounds;
        v.autoresizingMask =
            UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        [container.get() addSubview:v];
    }

    void setBounds(const Rect& bounds) { container.get().frame = toCGRect(bounds); }

    void stopFollowingHost()
    {
        container.get().autoresizingMask = UIViewAutoresizingNone;
    }

    void setVisible(bool shouldBeVisible)
    {
        container.get().hidden = !shouldBeVisible;
    }

    ObjC::Ptr<UIView> container;
};

EmbeddedView::EmbeddedView(void* hostParentHandle,
                           const EmbeddedViewOptions& optionsToUse)
    : bounds(0.f, 0.f, (float) optionsToUse.width, (float) optionsToUse.height)
    , impl(hostParentHandle, bounds)
{
}

EmbeddedView::~EmbeddedView() = default;

void EmbeddedView::setContentView(View& view)
{
    impl->setContentView(view.getHandle());
}

void EmbeddedView::setBounds(const Rect& newBounds)
{
    bounds = newBounds;

    impl->stopFollowingHost();
    impl->setBounds(bounds);
}

void EmbeddedView::setSize(int width, int height)
{
    bounds = bounds.withSize((float) width, (float) height);
    impl->setBounds(bounds);
}

void EmbeddedView::setVisible(bool shouldBeVisible)
{
    visible = shouldBeVisible;
    impl->setVisible(shouldBeVisible);
}

void EmbeddedView::setPixelsPerPoint(float) {}

void* EmbeddedView::getHandle()
{
    return (__bridge void*) impl->container.get();
}

} // namespace eacp::Graphics
