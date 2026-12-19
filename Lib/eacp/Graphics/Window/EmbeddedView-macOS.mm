#include "EmbeddedView.h"

#include <eacp/Core/ObjC/ObjC.h>

#import <Cocoa/Cocoa.h>

namespace eacp::Graphics
{

struct EmbeddedView::Native
{
    Native(void* hostParentHandle, const Rect& initialBounds)
    {
        container = [[NSView alloc]
            initWithFrame:NSMakeRect(0, 0, initialBounds.w, initialBounds.h)];
        container.get().autoresizingMask =
            NSViewWidthSizable | NSViewHeightSizable;

        [(NSView*) hostParentHandle addSubview:container.get()];
        setBounds(initialBounds);
    }

    ~Native() { [container.get() removeFromSuperview]; }

    void setContentView(void* contentViewHandle)
    {
        auto* v = (NSView*) contentViewHandle;
        [v setFrame:container.get().bounds];
        [v setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
        [container.get() addSubview:v];
    }

    void setBounds(const Rect& bounds)
    {
        [container.get() setFrame:toSuperviewFrame(bounds)];
    }

    NSRect toSuperviewFrame(const Rect& bounds)
    {
        auto* superview = container.get().superview;
        auto y = bounds.y;

        if (superview != nil && !superview.isFlipped)
            y = (float) superview.bounds.size.height - bounds.y - bounds.h;

        return NSMakeRect(bounds.x, y, bounds.w, bounds.h);
    }

    void stopFollowingHost()
    {
        container.get().autoresizingMask = NSViewNotSizable;
    }

    void setVisible(bool shouldBeVisible)
    {
        container.get().hidden = !shouldBeVisible;
    }

    ObjC::Ptr<NSView> container;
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
    return impl->container.get();
}

} // namespace eacp::Graphics
