#import <Cocoa/Cocoa.h>

#include "NativeChildSurface.h"
#include "KeyForwarding-macOS.h"
#include "../Primitives/GraphicUtils.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/ObjC/RuntimeClass.h>

namespace eacp::Graphics
{

namespace
{
NativeChildSurface*& surfaceOf(id container)
{
    return ObjC::getIvar<NativeChildSurface*>(container, "surface");
}

void offerUnhandledKey(id container, NSEvent* event, KeyEventType type)
{
    auto* surface = surfaceOf(container);
    if (surface != nullptr && surface->onUnhandledKey(nativeKeyEventFrom(event)))
        return;

    auto selector = type == KeyEventType::Down ? @selector(keyDown:) : @selector(keyUp:);
    ObjC::sendSuper<void>(container, [NSView class], selector, event);
}

void containerKeyDown(id self, SEL, NSEvent* event)
{
    offerUnhandledKey(self, event, KeyEventType::Down);
}

void containerKeyUp(id self, SEL, NSEvent* event)
{
    offerUnhandledKey(self, event, KeyEventType::Up);
}

Class getContainerClass()
{
    static auto instance = []
    {
        auto builder = new ObjC::RuntimeClass<NSView>("EacpNativeChildContainer");

        builder->addIvar<NativeChildSurface*>("surface");
        builder->addMethod(@selector(keyDown:), containerKeyDown);
        builder->addMethod(@selector(keyUp:), containerKeyUp);

        builder->registerClass();
        return builder;
    }();

    return instance->get();
}
} // namespace

struct NativeChildSurface::Native
{
    explicit Native(NativeChildSurface& owner)
    {
        auto* surface = (NSView*) owner.getHandle();

        container = [[getContainerClass() alloc] initWithFrame:surface.bounds];
        surfaceOf(container.get()) = &owner;
        container.get().autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;

        if (@available(macOS 14.0, *))
            container.get().clipsToBounds = YES;

        [surface addSubview:container.get()];
    }

    ~Native()
    {
        surfaceOf(container.get()) = nullptr;
        [container.get() removeFromSuperview];
    }

    void setBounds(const Rect& bounds)
    {
        [container.get() setFrame:toCGRect(bounds)];
    }

    ObjC::Ptr<NSView> container;
};

NativeChildSurface::NativeChildSurface()
    : impl(*this)
{
}

NativeChildSurface::~NativeChildSurface() = default;

void* NativeChildSurface::getNativeParentHandle()
{
    return impl->container.get();
}

void NativeChildSurface::refreshPlacement()
{
    impl->setBounds(getLocalBounds());
}

void NativeChildSurface::resized()
{
    View::resized();
    refreshPlacement();
}

void NativeChildSurface::visibilityChanged(bool) {}

void NativeChildSurface::backingScaleChanged()
{
    View::backingScaleChanged();
    reportBackingScale();
}

float NativeChildSurface::currentBackingScale() const
{
    auto* container = const_cast<NSView*>(impl->container.get());

    if (NSWindow* window = container.window)
        return (float) window.backingScaleFactor;

    return 1.f;
}

} // namespace eacp::Graphics
